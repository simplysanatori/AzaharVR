// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#if defined(__linux__) && !defined(__ANDROID__)
#include <cerrno>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif
#include "common/atomic_file.h"
#include "common/file_util.h"
#include "common/logging/log.h"
#include "frame_xr/input/devices.h"
#include "frame_xr/input/mouse_feed.h"
#include "common/settings.h" // AzaharFrame qtfit: Face Buttons
#include "input_common/frame_xr.h"
#include "input_common/main.h"

// AzaharFrame pads
namespace FrameXr::Input::Devices {

namespace {

constexpr const char* kMappingFile = "controller-mappings.txt";

std::string MappingPath() {
    return FileUtil::GetUserPath(FileUtil::UserPath::UserDir) + kMappingFile;
}

int64_t NowNs();

std::string ReadInputDevices() {
#if defined(__linux__) && !defined(__ANDROID__)
    std::ifstream in("/proc/bus/input/devices");
    if (!in) {
        return {};
    }
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
#else
    return {};
#endif
}

/// AzaharFrame padsui: the mice, read from their event nodes (not the window's pointer: a
/// relative mouse needs the counts, and works with no window under it). Every real mouse adds
/// in; so does Frametop's relay mouse, but only while no real mouse reports (Frametop holds the
/// real mice with EVIOCGRAB and, paused for a VR game, feeds them into its virtual mouse; when
/// it does not hold them, the real ones report and its mouse would count twice). Nothing is
/// grabbed: the desktop keeps the mouse.
/// AzaharFrame mouse: the mice are found by their capabilities (ClassifyInputDevices), so a
/// Bluetooth mouse with no mouseN handler counts. A keyboard's mouse interface is read too, but
/// counts (and its clicks reach anything) only once it reports motion; that is kept for the run,
/// so a mouse that sleeps and comes back (a new event node) needs no new motion. The list is read
/// again every 2 s and when a node stops reading (unplugged, gone to sleep).
class MouseReader {
public:
    ~MouseReader() {
        for (Node& n : nodes_) {
            Close(n);
        }
        MouseFeed::Stop();
    }

    MouseRaw Read() {
#if !defined(__linux__) || defined(__ANDROID__)
        return MouseFeed::Read(); // AzaharVR: Windows and the standalone headsets
#endif
        const int64_t now = NowNs();
        ScanIfDue(now);
#if defined(__linux__) && !defined(__ANDROID__)
        bool real_seen = false;
        int64_t relay_dx = 0, relay_dy = 0, relay_up = 0, relay_down = 0;
        for (Node& n : nodes_) {
            if (n.fd < 0) {
                continue;
            }
            input_event ev[64];
            while (true) {
                const ssize_t got = ::read(n.fd, ev, sizeof(ev));
                if (got <= 0) {
                    if (got < 0 && errno != EAGAIN && errno != EINTR) {
                        LOG_INFO(Frontend, "xr: mouse: \"{}\" ({}) stopped reading: gone",
                                 n.name, n.event);
                        Close(n); // unplugged, or a Bluetooth mouse gone to sleep
                        rescan_ = true;
                    }
                    break;
                }
                const std::size_t count = static_cast<std::size_t>(got) / sizeof(input_event);
                for (std::size_t i = 0; i < count; i++) {
                    const input_event& e = ev[i];
                    if (e.type == EV_SYN && e.code == SYN_DROPPED) {
                        RefreshButtons(n);
                        continue;
                    }
                    if (e.type == EV_KEY && e.code >= BTN_LEFT && e.code <= BTN_EXTRA) {
                        n.buttons[static_cast<std::size_t>(e.code - BTN_LEFT)] = e.value != 0;
                    }
                    if (!Counts(n)) {
                        // A keyboard's mouse interface: its first motion makes it a mouse.
                        if (e.type == EV_REL && (e.code == REL_X || e.code == REL_Y) &&
                            e.value != 0) {
                            moved_groups_.push_back(n.group);
                            LOG_INFO(Frontend, "xr: mouse: \"{}\" ({}) moved: used as a mouse",
                                     n.name, n.event);
                        } else {
                            continue;
                        }
                    }
                    if (!n.relay && (e.type == EV_REL || e.type == EV_KEY)) {
                        real_seen = true;
                    }
                    if (e.type == EV_REL) {
                        int64_t& dx = n.relay ? relay_dx : raw_.x;
                        int64_t& dy = n.relay ? relay_dy : raw_.y;
                        int64_t& up = n.relay ? relay_up : raw_.wheel_up;
                        int64_t& down = n.relay ? relay_down : raw_.wheel_down;
                        if (e.code == REL_X) {
                            dx += e.value;
                        } else if (e.code == REL_Y) {
                            dy += e.value;
                        } else if (e.code == REL_WHEEL && e.value != 0) {
                            if (e.value > 0) {
                                up += e.value;
                            } else {
                                down -= e.value;
                            }
                        }
                    }
                }
            }
        }
        if (real_seen) {
            real_until_ = now + 500'000'000;
        }
        const bool use_relay = now >= real_until_;
        if (use_relay) {
            raw_.x += relay_dx;
            raw_.y += relay_dy;
            raw_.wheel_up += relay_up;
            raw_.wheel_down += relay_down;
        }
        raw_.buttons = {};
        bool present = false;
        for (const Node& n : nodes_) {
            if (n.fd < 0 || (n.relay && !use_relay) || !Counts(n)) {
                continue;
            }
            present = present || !n.relay;
            for (std::size_t b = 0; b < raw_.buttons.size(); b++) {
                raw_.buttons[b] = raw_.buttons[b] || n.buttons[b];
            }
        }
        raw_.present = present;
#endif
        return raw_;
    }

    /// The mice that count now (the device list's).
    std::vector<MouseInfo> Mice() {
#if !defined(__linux__) || defined(__ANDROID__)
        if (MouseFeed::Read().present) { // AzaharVR
            MouseInfo mouse;
            mouse.name = MouseFeed::Name();
            return {mouse};
        }
        return {};
#endif
        ScanIfDue(NowNs());
        return UsableMice(real_, moved_groups_);
    }

private:
    struct Node {
        std::string event;
        bool relay = false;
        bool companion = false;
        std::string group;
        std::string name;
        int fd = -1;
        std::array<bool, kNumMouseButtons> buttons{};
    };

    bool Counts(const Node& n) const {
        return !n.companion ||
               std::find(moved_groups_.begin(), moved_groups_.end(), n.group) != moved_groups_.end();
    }

    void ScanIfDue(int64_t now) {
        if (!scanned_ || now - scanned_ns_ >= 2'000'000'000 || now < scanned_ns_ || rescan_) {
            Scan(now);
        }
    }

    static void Close(Node& n) {
#if defined(__linux__) && !defined(__ANDROID__)
        if (n.fd >= 0) {
            ::close(n.fd);
        }
#endif
        n.fd = -1;
        n.buttons = {};
    }

    static void RefreshButtons(Node& n) {
#if defined(__linux__) && !defined(__ANDROID__)
        unsigned long keys[(KEY_MAX + 1) / (8 * sizeof(unsigned long)) + 1] = {};
        if (::ioctl(n.fd, EVIOCGKEY(sizeof(keys)), keys) >= 0) {
            for (int b = 0; b < kNumMouseButtons; b++) {
                const int code = BTN_LEFT + b;
                const unsigned long word = keys[code / (8 * sizeof(unsigned long))];
                n.buttons[static_cast<std::size_t>(b)] =
                    (word >> (code % (8 * sizeof(unsigned long)))) & 1UL;
            }
        }
#endif
    }

    /// One line per pointer-like device whenever the list changes (names and ids only).
    void LogChanges(const std::vector<MouseCandidate>& all) {
        std::string signature;
        for (const MouseCandidate& c : all) {
            signature += c.info.event + '\n' + c.info.name + '\n' +
                         std::to_string(static_cast<int>(c.verdict)) + '\n';
        }
        if (logged_once_ && signature == logged_) {
            return;
        }
        logged_once_ = true;
        logged_ = std::move(signature);
        if (all.empty()) {
            LOG_INFO(Frontend, "xr: mouse: no pointer devices");
        }
        for (const MouseCandidate& c : all) {
            LOG_INFO(Frontend, "xr: mouse: \"{}\" ({} {:04x}:{:04x}, {}): {}", c.info.name,
                     BusName(c.info.bus), c.info.vendor, c.info.product,
                     c.info.event.empty() ? "no event node" : c.info.event,
                     MouseVerdictText(c.verdict));
        }
    }

    void Scan(int64_t now) {
        scanned_ = true;
        scanned_ns_ = now;
        rescan_ = false;
        const std::vector<MouseCandidate> all = ClassifyInputDevices(ReadInputDevices());
        LogChanges(all);
        std::vector<Node> want;
        real_.clear();
        for (const MouseCandidate& c : all) {
            const bool relay = c.verdict == MouseVerdict::Relay;
            if (c.verdict == MouseVerdict::Mouse || c.verdict == MouseVerdict::Companion) {
                real_.push_back(c.info);
            } else if (!relay) {
                continue;
            }
            if (!c.info.event.empty()) {
                want.push_back({c.info.event, relay, c.info.companion, c.info.group, c.info.name});
            }
        }
        std::vector<Node> kept;
        for (Node& n : nodes_) {
            const bool still = std::any_of(want.begin(), want.end(), [&n](const Node& w) {
                return w.event == n.event && w.relay == n.relay && w.group == n.group;
            });
            if (still && n.fd >= 0) {
                kept.push_back(n);
            } else {
                Close(n);
            }
        }
        for (Node& w : want) {
            const bool have = std::any_of(kept.begin(), kept.end(),
                                          [&w](const Node& k) { return k.event == w.event; });
            if (have) {
                continue;
            }
#if defined(__linux__) && !defined(__ANDROID__)
            const std::string path = "/dev/input/" + w.event;
            w.fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (w.fd < 0) {
                if (std::find(failed_.begin(), failed_.end(), path) == failed_.end()) {
                    failed_.push_back(path); // once per node, not every 2 s
                    LOG_WARNING(Frontend, "xr: mouse: cannot read {} ({})", path,
                                std::strerror(errno));
                }
                continue;
            }
            failed_.erase(std::remove(failed_.begin(), failed_.end(), path), failed_.end());
            RefreshButtons(w);
            LOG_INFO(Frontend, "xr: mouse: reading {} \"{}\"{}", path, w.name,
                     w.relay       ? " (Frametop's relay)"
                     : Counts(w)   ? ""
                                   : " (waiting for it to move)");
#endif
            kept.push_back(w);
        }
        nodes_ = std::move(kept);
    }

    std::vector<Node> nodes_;
    std::vector<MouseInfo> real_;
    std::vector<std::string> moved_groups_;
    std::vector<std::string> failed_;
    std::string logged_;
    bool logged_once_ = false;
    bool scanned_ = false;
    bool rescan_ = false;
    int64_t scanned_ns_ = 0;
    int64_t real_until_ = 0;
    MouseRaw raw_;
};

/// AzaharFrame keys: the keyboards, read from their event nodes as the mice are (no window of the
/// app has the keyboard focus in VR). Every keyboard adds in; one with no LEDs (a mouse's own
/// keyboard node) counts only once a key goes down on it, kept for the run. Nothing is grabbed
/// (the desktop keeps the keyboard) and no key is ever logged. The list is read again every 2 s
/// and when a node stops reading (unplugged, a Bluetooth keyboard gone to sleep).
class KeyboardReader {
public:
    ~KeyboardReader() {
        for (Node& n : nodes_) {
            Close(n);
        }
    }

    KeyboardRaw Read() {
        ScanIfDue(NowNs());
#if defined(__linux__) && !defined(__ANDROID__)
        for (Node& n : nodes_) {
            if (n.fd < 0) {
                continue;
            }
            input_event ev[64];
            while (true) {
                const ssize_t got = ::read(n.fd, ev, sizeof(ev));
                if (got <= 0) {
                    if (got < 0 && errno != EAGAIN && errno != EINTR) {
                        LOG_INFO(Frontend, "xr: keyboard: \"{}\" ({}) stopped reading: gone",
                                 n.name, n.event);
                        Close(n);
                        rescan_ = true;
                    }
                    break;
                }
                const std::size_t count = static_cast<std::size_t>(got) / sizeof(input_event);
                for (std::size_t i = 0; i < count; i++) {
                    const input_event& e = ev[i];
                    if (e.type == EV_SYN && e.code == SYN_DROPPED) {
                        RefreshKeys(n);
                        continue;
                    }
                    if (e.type != EV_KEY || e.code == 0 || e.code >= kNumKeys || e.value == 2) {
                        continue;
                    }
                    const std::size_t k = e.code;
                    n.down[k] = e.value != 0;
                    if (e.value == 0) {
                        continue;
                    }
                    if (!Counts(n)) {
                        pressed_groups_.push_back(n.group);
                        LOG_INFO(Frontend, "xr: keyboard: \"{}\" ({}) typed: used as a keyboard",
                                 n.name, n.event);
                    }
                    raw_.presses[k]++;
                }
            }
        }
        raw_.down = {};
        bool present = false;
        for (const Node& n : nodes_) {
            if (n.fd < 0 || !Counts(n)) {
                continue;
            }
            present = true;
            for (std::size_t k = 0; k < raw_.down.size(); k++) {
                raw_.down[k] = raw_.down[k] || n.down[k];
            }
        }
        raw_.present = present;
#endif
        return raw_;
    }

    std::vector<KeyboardInfo> Keyboards() {
        ScanIfDue(NowNs());
        return UsableKeyboards(all_, pressed_groups_);
    }

private:
    struct Node {
        std::string event;
        std::string name;
        std::string group;
        bool needs_key = false;
        int fd = -1;
        std::array<bool, kNumKeys> down{};
    };

    bool Counts(const Node& n) const {
        return !n.needs_key || std::find(pressed_groups_.begin(), pressed_groups_.end(),
                                         n.group) != pressed_groups_.end();
    }

    void ScanIfDue(int64_t now) {
        if (!scanned_ || now - scanned_ns_ >= 2'000'000'000 || now < scanned_ns_ || rescan_) {
            Scan(now);
        }
    }

    static void Close(Node& n) {
#if defined(__linux__) && !defined(__ANDROID__)
        if (n.fd >= 0) {
            ::close(n.fd);
        }
#endif
        n.fd = -1;
        n.down = {};
    }

    static void RefreshKeys(Node& n) {
#if defined(__linux__) && !defined(__ANDROID__)
        unsigned long keys[(KEY_MAX + 1) / (8 * sizeof(unsigned long)) + 1] = {};
        if (::ioctl(n.fd, EVIOCGKEY(sizeof(keys)), keys) >= 0) {
            for (int k = 0; k < kNumKeys; k++) {
                const unsigned long word = keys[k / (8 * sizeof(unsigned long))];
                n.down[static_cast<std::size_t>(k)] = (word >> (k % (8 * sizeof(unsigned long)))) & 1UL;
            }
        }
#endif
    }

    void Scan(int64_t now) {
        scanned_ = true;
        scanned_ns_ = now;
        rescan_ = false;
        all_ = ClassifyKeyboards(ReadInputDevices());
        std::string signature;
        for (const KeyboardInfo& k : all_) {
            signature += k.event + '\n' + k.name + '\n';
        }
        if (!logged_once_ || signature != logged_) {
            logged_once_ = true;
            logged_ = signature;
            if (all_.empty()) {
                LOG_INFO(Frontend, "xr: keyboard: no keyboards");
            }
            for (const KeyboardInfo& k : all_) {
                LOG_INFO(Frontend, "xr: keyboard: \"{}\" ({} {:04x}:{:04x}, {}){}", k.name,
                         BusName(k.bus), k.vendor, k.product, k.event,
                         k.needs_key ? ": no LEDs, used once a key goes down on it" : "");
            }
        }
        std::vector<Node> kept;
        for (Node& n : nodes_) {
            const bool still = std::any_of(all_.begin(), all_.end(), [&n](const KeyboardInfo& k) {
                return k.event == n.event && k.group == n.group;
            });
            if (still && n.fd >= 0) {
                kept.push_back(n);
            } else {
                Close(n);
            }
        }
        for (const KeyboardInfo& k : all_) {
            if (std::any_of(kept.begin(), kept.end(),
                            [&k](const Node& n) { return n.event == k.event; })) {
                continue;
            }
            Node n{k.event, k.name, k.group, k.needs_key};
#if defined(__linux__) && !defined(__ANDROID__)
            const std::string path = "/dev/input/" + k.event;
            n.fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (n.fd < 0) {
                if (std::find(failed_.begin(), failed_.end(), path) == failed_.end()) {
                    failed_.push_back(path); // once per node, not every 2 s
                    LOG_WARNING(Frontend, "xr: keyboard: cannot read {} ({})", path,
                                std::strerror(errno));
                }
                continue;
            }
            failed_.erase(std::remove(failed_.begin(), failed_.end(), path), failed_.end());
            RefreshKeys(n); // held now: no press (KeyboardLogic keeps it from the game)
            LOG_INFO(Frontend, "xr: keyboard: reading {} \"{}\"{}", path, n.name,
                     Counts(n) ? "" : " (waiting for a key)");
#endif
            kept.push_back(std::move(n));
        }
        nodes_ = std::move(kept);
    }

    std::vector<Node> nodes_;
    std::vector<KeyboardInfo> all_;
    std::vector<std::string> pressed_groups_;
    std::vector<std::string> failed_;
    std::string logged_;
    bool logged_once_ = false;
    bool scanned_ = false;
    bool rescan_ = false;
    int64_t scanned_ns_ = 0;
    KeyboardRaw raw_;
};

/// input_common's SDL, and the kernel's list of input devices.
class SystemSource final : public GamepadSource {
public:
    uint64_t Generation() override {
        return InputCommon::GetSDLPadGeneration();
    }
    void Infos(std::vector<InputCommon::SDLPadInfo>& out) override {
        InputCommon::GetSDLPadInfos(out);
        // Once per change: what came, for the owner's logs (no serials, names and ids only).
        for (const auto& info : out) {
            LOG_INFO(Frontend,
                     "xr: gamepad {:04x}:{:04x} \"{}\" type {} ({}){}, {} touchpad{}{}", info.vendor,
                     info.product, info.name, info.type, PadTypeName(PadTypeOf(info)),
                     info.steam_virtual ? ", Steam Input" : "",
                     info.touchpads, info.touchpads == 1 ? "" : "s", // AzaharVR input
                     IsFrameOwnPad(info) ? ", the Frame's own: not merged"
                     : DrivesFrameControls(info.vendor, info.product) // AzaharVR scframe
                         ? ", drives the Frame controls"
                         : "");
        }
        if (out.empty()) {
            LOG_INFO(Frontend, "xr: no gamepads");
        }
    }
    void States(std::vector<InputCommon::SDLPadState>& out) override {
        InputCommon::GetSDLPadStates(out);
    }
    std::string InputDevices() override {
        return ReadInputDevices();
    }
    MouseRaw Mouse() override {
        return mouse_.Read();
    }
    std::vector<MouseInfo> Mice() override {
        return mouse_.Mice();
    }
    KeyboardRaw Keyboard() override { // AzaharFrame keys
        return keyboard_.Read();
    }
    std::vector<KeyboardInfo> Keyboards() override {
        return keyboard_.Keyboards();
    }

private:
    MouseReader mouse_;
    KeyboardReader keyboard_;
};

GamepadStorage SystemStorage() {
    GamepadStorage s;
    s.load = [] {
        std::string text;
        FileUtil::ReadFileToString(true, MappingPath(), text);
        return text;
    };
    s.save = [](const std::string& text) {
        const std::string path = MappingPath();
        if (!Common::WriteFileAtomic(path, text)) { // AzaharFrame harden: fsynced, atomic
            LOG_ERROR(Frontend, "xr: could not save {}", kMappingFile);
            return false;
        }
        LOG_INFO(Frontend, "xr: saved {}", kMappingFile);
        return true;
    };
    return s;
}

int64_t NowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

} // namespace

GamepadHub& Hub() {
    static SystemSource source;
    static GamepadHub hub(source, SystemStorage());
    static const bool configured = [] {
        // AzaharFrame qtfit: Face Buttons from the start (VR's frames set it again; a desktop
        // start has none, and the defaults follow it)
        hub.SetFaceButtonsByPosition(Settings::values.vr_face_buttons.GetValue() == 0);
        const char* env = std::getenv("AZAHARFRAME_PADS");
        if (env && std::string{env} == "0") {
            hub.SetMergeEnabled(false);
            LOG_INFO(Frontend, "xr: gamepads in VR: off (AZAHARFRAME_PADS=0)");
        }
        return true;
    }();
    static_cast<void>(configured);
    return hub;
}

std::vector<DeviceInfo> List() {
    return Hub().Devices(NowNs());
}

uint32_t Revision() {
    return Hub().Revision();
}

GamepadMapping GetMapping(const std::string& id) {
    return Hub().Mapping(id, InputCommon::FrameXr::GetProfileRoutes());
}

GamepadMapping GetDefaultMapping(const std::string& id) {
    return Hub().DefaultMapping(id);
}

bool SetMapping(const std::string& id, const GamepadMapping& mapping) {
    return Hub().SetMapping(id, mapping);
}

bool SetButton(const std::string& id, int button, int input) {
    const int inputs = id == kMouseDeviceId      ? kNumMouseInputs
                       : id == kKeyboardDeviceId ? kNumKeys // AzaharFrame keys
                                                 : kNumPadInputs;
    if (button < 0 || button >= Settings::NativeButton::NumButtons || input < -1 ||
        input >= inputs || id == kFrameDeviceId) {
        return false;
    }
    GamepadMapping m = GetMapping(id);
    m.buttons[static_cast<std::size_t>(button)] = static_cast<int8_t>(input);
    return SetMapping(id, m);
}

bool ResetMapping(const std::string& id) {
    return Hub().ResetMapping(id);
}

bool BeginListen(const std::string& id, int ignore) {
    return Hub().BeginListen(id, ignore);
}

GamepadHub::ListenResult PollListen() {
    return Hub().PollListen();
}

void CancelListen() {
    Hub().CancelListen();
}

void SetTouchpadDevice(const std::string& id) {
    Hub().SetTouchpadDevice(id);
}

std::string TouchpadDevice() {
    return Hub().TouchpadDevice();
}

TouchpadPick GetTouchpad(const std::string& id) {
    return Hub().Touchpad(id);
}

} // namespace FrameXr::Input::Devices
