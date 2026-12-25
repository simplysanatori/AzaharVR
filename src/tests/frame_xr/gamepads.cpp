// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <cmath>
#include <string>
#include <vector>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "common/frame_product.h" // AzaharVR pchelp
#include "frame_xr/input/controller_choice.h" // AzaharVR pchelp
#include "frame_xr/input/gamepads.h"
#include "frame_xr/input/mapper.h" // AzaharVR scframe

// AzaharFrame pads
using Catch::Approx;
using namespace FrameXr::Input;
using NB = Settings::NativeButton::Values;
using NA = Settings::NativeAnalog::Values;

namespace {

constexpr int64_t kMs = 1'000'000;
constexpr int P(PadInput i) {
    return static_cast<int>(i);
}
constexpr std::size_t C(Control c) {
    return static_cast<std::size_t>(c);
}

// SDL as the hub sees it.
struct FakeSource final : GamepadSource {
    uint64_t generation = 1;
    std::vector<InputCommon::SDLPadInfo> infos;
    std::vector<InputCommon::SDLPadState> states;
    std::string devices;
    int info_reads = 0;

    uint64_t Generation() override {
        return generation;
    }
    void Infos(std::vector<InputCommon::SDLPadInfo>& out) override {
        info_reads++;
        out = infos;
    }
    void States(std::vector<InputCommon::SDLPadState>& out) override {
        out = states;
    }
    std::string InputDevices() override {
        return devices;
    }
    MouseRaw mouse; // AzaharFrame padsui
    MouseRaw Mouse() override {
        return mouse;
    }

    void Add(int id, std::string guid, std::string name, PadType type, uint16_t vendor,
             uint16_t product, bool touchpad = false, bool steam = false) {
        InputCommon::SDLPadInfo info;
        info.id = id;
        info.guid = std::move(guid);
        info.name = std::move(name);
        info.type = static_cast<int>(type);
        info.vendor = vendor;
        info.product = product;
        info.has_touchpad = touchpad;
        info.steam_virtual = steam;
        infos.push_back(info);
        InputCommon::SDLPadState state;
        state.id = id;
        state.touchpad.present = touchpad;
        states.push_back(state);
        generation++;
    }
    void Remove(int id) {
        std::erase_if(infos, [id](const auto& i) { return i.id == id; });
        std::erase_if(states, [id](const auto& s) { return s.id == id; });
        generation++;
    }
    InputCommon::SDLPadState& State(int id) {
        for (auto& s : states) {
            if (s.id == id) {
                return s;
            }
        }
        FAIL("no pad " << id);
        return states.front();
    }
};

struct FakeStorage {
    std::string text;
    int saves = 0;
    GamepadStorage Get() {
        return {[this] { return text; },
                [this](const std::string& t) {
                    text = t;
                    saves++;
                    return true;
                }};
    }
};

ProfileRoutes DefaultRoutes() {
    ProfileRoutes r;
    r.buttons.fill(-1);
    r.analogs.fill(-1);
    for (const auto& b : kDefaultButtonBindings) {
        r.buttons[b.button] = static_cast<int8_t>(b.control);
    }
    for (const auto& a : kDefaultAnalogBindings) {
        r.analogs[a.analog] = static_cast<int8_t>(a.control);
    }
    return r;
}

const char* kDs4Guid = "050000004c050000cc09000000810000";
const char* k8BitDoGuid = "05000000c82d00000660000000010000";

struct Rig {
    FakeSource source;
    FakeStorage storage;
    GamepadHub hub{source, storage.Get()};
    ProfileRoutes routes = DefaultRoutes();
    int64_t now = 1'000 * kMs;
    InputFrame frame;

    ControlState Step(bool merge = true, int64_t dt = 11 * kMs) {
        now += dt;
        frame.time_ns = now;
        ControlState controls;
        hub.Merge(frame, routes, controls, merge);
        return controls;
    }
    // Presses until the echo guard took the pad for a real one (three presses of its own).
    void MakeReal(int id) {
        for (int i = 0; i < EchoGuard::kVerdictPresses; i++) {
            source.State(id).buttons[P(PadInput::Misc1)] = true;
            Step();
            Step(true, 100 * kMs);
            source.State(id).buttons[P(PadInput::Misc1)] = false;
            Step();
        }
    }
};

} // namespace

TEST_CASE("Gamepads: raw SDL state as inputs by position", "[frame_xr]") {
    InputCommon::SDLPadState raw;
    raw.buttons[0] = true; // SDL's A
    raw.buttons[2] = true; // SDL's X
    raw.axes = {0.5f, -1.0f, 0.1f, 0.0f, 0.6f, 0.3f};
    PadInputs xbox = PadInputsFromRaw(raw, {}, false);
    REQUIRE(xbox.Get(PadInput::South));
    REQUIRE(xbox.Get(PadInput::West));
    REQUIRE_FALSE(xbox.Get(PadInput::East));
    // A Nintendo pad reports by label: its A is the right button, its X the top one.
    PadInputs nin = PadInputsFromRaw(raw, {}, true);
    REQUIRE(nin.Get(PadInput::East));
    REQUIRE(nin.Get(PadInput::North));
    REQUIRE_FALSE(nin.Get(PadInput::South));
    // Triggers: pressed past 0.55, held down to 0.40.
    REQUIRE(xbox.Get(PadInput::LeftTrigger));
    REQUIRE_FALSE(xbox.Get(PadInput::RightTrigger));
    raw.axes[4] = 0.45f;
    REQUIRE(PadInputsFromRaw(raw, xbox, false).Get(PadInput::LeftTrigger));
    REQUIRE_FALSE(PadInputsFromRaw(raw, {}, false).Get(PadInput::LeftTrigger));
    // Sticks: up positive, a dead zone that keeps full tilt.
    REQUIRE(xbox.sticks[0].y == Approx(0.894f).margin(0.01f));
    REQUIRE(xbox.sticks[0].x > 0.4f);
    REQUIRE(xbox.sticks[1].x == 0.0f);
    REQUIRE(ReportsByLabel(PadType::SwitchPro, false));
    REQUIRE_FALSE(ReportsByLabel(PadType::SwitchPro, true));
    REQUIRE_FALSE(ReportsByLabel(PadType::PS4, false));
}

TEST_CASE("Gamepads: default mapping", "[frame_xr]") {
    const GamepadMapping pos = DefaultGamepadMapping(PadType::XboxOne, true);
    REQUIRE(pos.buttons[NB::A] == P(PadInput::East));
    REQUIRE(pos.buttons[NB::B] == P(PadInput::South));
    REQUIRE(pos.buttons[NB::X] == P(PadInput::North));
    REQUIRE(pos.buttons[NB::Y] == P(PadInput::West));
    REQUIRE(pos.buttons[NB::L] == P(PadInput::LeftShoulder));
    REQUIRE(pos.buttons[NB::ZR] == P(PadInput::RightTrigger));
    REQUIRE(pos.buttons[NB::Start] == P(PadInput::Start));
    REQUIRE(pos.buttons[NB::Select] == P(PadInput::Back));
    REQUIRE(pos.buttons[NB::Up] == P(PadInput::DpadUp));
    REQUIRE(pos.buttons[NB::Home] == -1);
    REQUIRE(pos.analogs[NA::CirclePad] == 0);
    REQUIRE(pos.analogs[NA::CStick] == 1);
    const GamepadMapping label = DefaultGamepadMapping(PadType::XboxOne, false);
    REQUIRE(label.buttons[NB::A] == P(PadInput::South));
    REQUIRE(label.buttons[NB::X] == P(PadInput::West));
    // A Nintendo pad's A is on the right either way.
    REQUIRE(DefaultGamepadMapping(PadType::SwitchPro, false) == pos);
    REQUIRE(std::string{PadInputName(PadType::PS4, P(PadInput::South))} == "Cross");
    REQUIRE(std::string{PadInputName(PadType::SwitchPro, P(PadInput::South))} == "B");
    REQUIRE(std::string{PadInputName(PadType::PS5, P(PadInput::LeftTrigger))} == "L2");
    REQUIRE(std::string{PadInputName(PadType::Steam, P(PadInput::Paddle2))} == "L4");
    REQUIRE(std::string{PadInputName(PadType::XboxOne, 99)}.empty());
}

TEST_CASE("Gamepads: mapping and merge into the Frame's pad", "[frame_xr]") {
    const ProfileRoutes routes = DefaultRoutes();
    PadInputs pad;
    pad.pressed[P(PadInput::East)] = true;
    pad.pressed[P(PadInput::LeftTrigger)] = true;
    pad.sticks[0] = {0.2f, 0.0f};
    pad.sticks[1] = {0.0f, 0.9f};
    const ThreeDsPadState three =
        ApplyGamepadMapping(pad, DefaultGamepadMapping(PadType::XboxOne, true));
    REQUIRE(three.buttons[NB::A]);
    REQUIRE(three.buttons[NB::ZL]);
    REQUIRE_FALSE(three.buttons[NB::B]);

    ControlState controls;
    controls.Set(Control::B, true);                          // the Frame presses B
    controls.SetStick(AnalogControl::StickL, {0.0f, 0.5f}); // and pushes its left stick further
    MergeIntoFrame(three, routes, controls);
    REQUIRE(controls.Get(Control::A));
    REQUIRE(controls.Get(Control::B)); // OR
    REQUIRE(controls.Get(Control::TriggerL));
    REQUIRE(controls.GetStick(AnalogControl::StickL).y == Approx(0.5f)); // the Frame's wins
    REQUIRE(controls.GetStick(AnalogControl::StickR).y == Approx(0.9f)); // the pad's wins

    // A 3DS button the profile does not route to a Frame control is not reachable.
    ProfileRoutes no_zl = routes;
    no_zl.buttons[NB::ZL] = -1;
    ControlState c2;
    MergeIntoFrame(three, no_zl, c2);
    REQUIRE_FALSE(c2.Get(Control::TriggerL));
    // A remapped profile: the 3DS's A on the Frame's X; the pad's A follows.
    ProfileRoutes moved = routes;
    moved.buttons[NB::A] = static_cast<int8_t>(Control::X);
    ControlState c3;
    MergeIntoFrame(three, moved, c3);
    REQUIRE(c3.Get(Control::X));
    REQUIRE_FALSE(c3.Get(Control::A));
    REQUIRE(MappingOfRoutes(routes).buttons[NB::Start] == static_cast<int>(Control::Menu));
}

TEST_CASE("Gamepads: keys and the Frame's own pad", "[frame_xr]") {
    InputCommon::SDLPadInfo info;
    info.guid = kDs4Guid;
    info.vendor = 0x054c;
    info.product = 0x09cc;
    REQUIRE(GamepadKey(info) == kDs4Guid);
    info.steam_virtual = true;
    REQUIRE(GamepadKey(info) == "steam:054c:09cc");
    REQUIRE_FALSE(IsFrameOwnPad(info));
    info.vendor = kValveVendor;
    info.product = 0x1205; // Steam Deck
    REQUIRE_FALSE(IsFrameOwnPad(info));
    REQUIRE(PadTypeOf(info) == PadType::Steam);
    info.product = 0x1302; // Steam Controller (2026)
    REQUIRE_FALSE(IsFrameOwnPad(info));
    info.product = 0x11ff; // Steam's virtual pad, nothing said: unknown, the echo guard decides
    REQUIRE_FALSE(IsFrameOwnPad(info));
    info.product = 0x2300; // any other Valve device: the Frame's controllers
    REQUIRE(IsFrameOwnPad(info));
}

TEST_CASE("Gamepads: mice in /proc/bus/input/devices", "[frame_xr]") {
    const std::string text = R"(I: Bus=0005 Vendor=046d Product=b034 Version=0001
N: Name="MX Master 3S"
H: Handlers=sysrq kbd event5 mouse0
B: EV=17
B: KEY=1f0000 0 0 0 0
B: REL=1943

I: Bus=0003 Vendor=28de Product=1205 Version=0111
N: Name="Valve Software Steam Deck Controller"
H: Handlers=event6 mouse1
B: REL=103

I: Bus=0018 Vendor=0000 Product=0000 Version=0000
N: Name="Touchpad"
H: Handlers=event7 mouse2
B: ABS=260800000000003

I: Bus=0003 Vendor=045e Product=0b13 Version=0509
N: Name="Microsoft Xbox Controller"
H: Handlers=event8 js0
B: ABS=3003f
)";
    const std::vector<MouseInfo> mice = ParseInputDevices(text);
    REQUIRE(mice.size() == 1);
    REQUIRE(mice[0].name == "MX Master 3S");
    REQUIRE(mice[0].bus == 5);
    REQUIRE(mice[0].vendor == 0x046d);
    REQUIRE(ParseInputDevices("").empty());
}

TEST_CASE("Gamepads: mapping file", "[frame_xr]") {
    MappingFile file;
    GamepadMapping m = DefaultGamepadMapping(PadType::PS4, true);
    m.buttons[NB::A] = P(PadInput::South);
    file.Set(kDs4Guid, {m, 0x054c, 0x09cc, "Wireless Controller"});
    file.Set("steam:2dc8:6006", {EmptyMapping(), 0x2dc8, 0x6006, "8BitDo Pro 2 = name"});
    const std::string text = file.Format();
    MappingFile back;
    back.Parse(text + "garbage line\n" + "x buttons=1,2 analogs=0,1 name=short\n");
    REQUIRE(back.size() == 2);
    const MappingEntry* e = back.Find(kDs4Guid, 0, 0, "");
    REQUIRE(e);
    REQUIRE(e->mapping == m);
    REQUIRE(e->name == "Wireless Controller");
    // The same model through Steam Input (another key) finds it by vendor, product and name.
    REQUIRE(back.Find("steam:054c:09cc", 0x054c, 0x09cc, "Wireless Controller") == e);
    REQUIRE_FALSE(back.Find("steam:054c:09cc", 0x054c, 0x09cc, "Other"));
    const MappingEntry* named = back.Find("steam:2dc8:6006", 0, 0, "");
    REQUIRE(named);
    REQUIRE(named->name == "8BitDo Pro 2 = name");
    REQUIRE(back.Remove("steam:054c:09cc", 0x054c, 0x09cc, "Wireless Controller"));
    REQUIRE(back.size() == 1);
    // Out-of-range values make a line invalid.
    MappingFile bad;
    bad.Parse("k buttons=99,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1 analogs=0,1 "
              "vendor=0 product=0 name=x\n");
    REQUIRE(bad.size() == 0);
}

TEST_CASE("Gamepads: the device registry and hot-plug", "[frame_xr]") {
    Rig rig;
    std::vector<DeviceInfo> list = rig.hub.Devices(rig.now);
    REQUIRE(list.size() == 1);
    REQUIRE(list[0].kind == DeviceKind::Frame);
    REQUIRE(list[0].id == kFrameDeviceId);
    // AzaharVR pchelp: on PC named after the scheme in use (Steam Frame's until one is known).
    REQUIRE(list[0].name == ControllersDeviceName(ControllerScheme::Frame, Common::FrameProduct::kPc));

    const uint32_t rev0 = rig.hub.Revision();
    rig.source.Add(1, kDs4Guid, "Wireless Controller", PadType::PS4, 0x054c, 0x09cc, true);
    rig.source.Add(2, k8BitDoGuid, "8BitDo Pro 2", PadType::SwitchPro, 0x2dc8, 0x6006);
    rig.source.Add(3, "03000000de2800000023000000000000", "Frame", PadType::Unknown, kValveVendor,
                   0x2300);
    REQUIRE(rig.hub.Revision() != rev0);
    list = rig.hub.Devices(rig.now);
    REQUIRE(list.size() == 3); // the Frame's own pad is not listed
    REQUIRE(list[1].name == "Wireless Controller");
    REQUIRE(list[1].type == PadType::PS4);
    REQUIRE(list[1].has_touchpad);
    REQUIRE(list[1].connected);
    REQUIRE(list[2].id == k8BitDoGuid);
    REQUIRE(list[2].type == PadType::SwitchPro);

    // No change: SDL's infos are not read again.
    const int reads = rig.source.info_reads;
    rig.hub.Devices(rig.now);
    rig.Step();
    REQUIRE(rig.source.info_reads == reads);

    // Unplugged: listed after the connected ones, not connected; back: its old entry.
    rig.source.Remove(1);
    list = rig.hub.Devices(rig.now);
    REQUIRE(list.size() == 3);
    REQUIRE(list[1].id == k8BitDoGuid);
    REQUIRE(list[2].id == kDs4Guid);
    REQUIRE_FALSE(list[2].connected);
    rig.source.Add(7, kDs4Guid, "Wireless Controller", PadType::PS4, 0x054c, 0x09cc, true);
    list = rig.hub.Devices(rig.now);
    REQUIRE(list.size() == 3);
    REQUIRE(list[1].id == kDs4Guid);
    REQUIRE(list[1].connected);

    // A second pad of the same model gets an id of its own.
    rig.source.Add(8, kDs4Guid, "Wireless Controller", PadType::PS4, 0x054c, 0x09cc, true);
    list = rig.hub.Devices(rig.now);
    REQUIRE(list.size() == 4);
    REQUIRE(list[3].id == std::string{kDs4Guid} + "#2");

    // A mouse shows (read again at most every 2 s).
    rig.source.devices = "I: Bus=0005 Vendor=046d Product=b034\nN: Name=\"MX Anywhere\"\n"
                         "H: Handlers=event5 mouse0\nB: KEY=70000 0 0 0 0\nB: REL=143\n";
    REQUIRE(rig.hub.Devices(rig.now).size() == 4);
    list = rig.hub.Devices(rig.now + 2'000 * kMs);
    REQUIRE(list.size() == 5);
    REQUIRE(list[4].kind == DeviceKind::Mouse);
    REQUIRE(list[4].id == kMouseDeviceId);
    REQUIRE(list[4].name == "MX Anywhere");
}

TEST_CASE("Gamepads: a pad plays alongside the Frame", "[frame_xr]") {
    Rig rig;
    rig.source.Add(1, k8BitDoGuid, "8BitDo Pro 2", PadType::XboxOne, 0x2dc8, 0x6006);
    rig.Step();
    auto& state = rig.source.State(1);

    // An unknown pad's press reaches the game once the Frame did not press with it (80 ms).
    state.buttons[P(PadInput::East)] = true;
    REQUIRE_FALSE(rig.Step().Get(Control::A));
    REQUIRE(rig.Step(true, 100 * kMs).Get(Control::A));
    state.buttons[P(PadInput::East)] = false;
    rig.Step();
    rig.MakeReal(1);

    // Real: at once, ORed with the Frame, sticks and triggers too.
    state.buttons[P(PadInput::South)] = true;
    state.axes[5] = 1.0f;
    state.axes[0] = -1.0f;
    ControlState c = rig.Step();
    REQUIRE(c.Get(Control::B));
    REQUIRE(c.Get(Control::TriggerR));
    REQUIRE(c.GetStick(AnalogControl::StickL).x == Approx(-1.0f));
    // Not in a game / the menu is open: nothing.
    ControlState off = rig.Step(false);
    REQUIRE_FALSE(off.Get(Control::B));
    REQUIRE(off.GetStick(AnalogControl::StickL).x == 0.0f);
    // The menu closed with B held: B stays away until let go.
    rig.hub.Release();
    REQUIRE_FALSE(rig.Step().Get(Control::B));
    REQUIRE(rig.Step().Get(Control::TriggerR) == false);
    state.buttons[P(PadInput::South)] = false;
    rig.Step();
    state.buttons[P(PadInput::South)] = true;
    REQUIRE(rig.Step().Get(Control::B));

    // Merge off (AZAHARFRAME_PADS=0).
    rig.hub.SetMergeEnabled(false);
    REQUIRE_FALSE(rig.Step().Get(Control::B));
}

TEST_CASE("Gamepads: a pad held as it connects waits for a release", "[frame_xr]") {
    Rig rig;
    rig.source.Add(1, k8BitDoGuid, "8BitDo Pro 2", PadType::XboxOne, 0x2dc8, 0x6006);
    rig.source.State(1).buttons[P(PadInput::Start)] = true;
    rig.Step();
    REQUIRE_FALSE(rig.Step(true, 200 * kMs).Get(Control::Menu));
    rig.source.State(1).buttons[P(PadInput::Start)] = false;
    rig.Step();
    rig.source.State(1).buttons[P(PadInput::Start)] = true;
    rig.Step();
    REQUIRE(rig.Step(true, 100 * kMs).Get(Control::Menu));
}

TEST_CASE("Gamepads: Steam's echo of the Frame never reaches the game", "[frame_xr]") {
    Rig rig;
    rig.source.Add(1, "03000000de280000ff11000001000000", "Steam Virtual Gamepad",
                   PadType::XboxOne, kValveVendor, 0x11ff, false, true);
    rig.Step();
    REQUIRE(rig.hub.Devices(rig.now).size() == 2);
    auto& state = rig.source.State(1);
    for (int i = 0; i < EchoGuard::kVerdictPresses; i++) {
        // The Frame's B is the trigger aimed at a screen: the mapper keeps it from the game;
        // the echo must not bring it back.
        rig.frame.b = true;
        state.buttons[P(PadInput::East)] = true;
        REQUIRE_FALSE(rig.Step().Get(Control::A));
        REQUIRE_FALSE(rig.Step(true, 100 * kMs).Get(Control::A));
        rig.frame.b = false;
        state.buttons[P(PadInput::East)] = false;
        rig.Step();
    }
    // The pad's press a frame before the Frame's is the same press too.
    state.buttons[P(PadInput::South)] = true;
    REQUIRE_FALSE(rig.Step().Get(Control::B));
    REQUIRE(rig.hub.Devices(rig.now).size() == 1); // an echo is not listed
    state.buttons[P(PadInput::South)] = false;
    rig.Step();
}

TEST_CASE("Gamepads: per-device mappings are saved", "[frame_xr]") {
    FakeStorage storage;
    {
        FakeSource source;
        GamepadHub hub(source, storage.Get());
        source.Add(1, kDs4Guid, "Wireless Controller", PadType::PS4, 0x054c, 0x09cc, true);
        REQUIRE_FALSE(hub.SetMapping(kFrameDeviceId, EmptyMapping()));
        REQUIRE_FALSE(hub.SetMapping("nope", EmptyMapping()));
        GamepadMapping m = hub.Mapping(kDs4Guid, DefaultRoutes());
        REQUIRE(m == DefaultGamepadMapping(PadType::PS4, true));
        m.buttons[NB::A] = P(PadInput::South);
        REQUIRE(hub.SetMapping(kDs4Guid, m));
        REQUIRE(storage.saves == 1);
        REQUIRE(hub.Devices(0)[1].custom);
        // The Frame's mapping is the profile's routes.
        REQUIRE(hub.Mapping(kFrameDeviceId, DefaultRoutes()).buttons[NB::A] ==
                static_cast<int>(Control::A));
    }
    {
        // A new run, the same pad through Steam Input: the saved mapping.
        FakeSource source;
        GamepadHub hub(source, storage.Get());
        source.Add(4, "03000000de280000ff11000001000000", "Wireless Controller", PadType::PS4,
                   0x054c, 0x09cc, true, true);
        const std::string id = "steam:054c:09cc";
        REQUIRE(hub.Devices(0)[1].id == id);
        REQUIRE(hub.Mapping(id, DefaultRoutes()).buttons[NB::A] == P(PadInput::South));
        REQUIRE(hub.ResetMapping(id));
        REQUIRE_FALSE(hub.ResetMapping(id));
        REQUIRE(hub.Mapping(id, DefaultRoutes()) == DefaultGamepadMapping(PadType::PS4, true));
        REQUIRE(storage.text.find("054c") == std::string::npos);
        // A mapping equal to the default saves nothing of its own.
        REQUIRE(hub.SetMapping(id, DefaultGamepadMapping(PadType::PS4, true)));
        REQUIRE_FALSE(hub.Devices(0)[1].custom);
        // Face Buttons by label changes the default.
        hub.SetFaceButtonsByPosition(false);
        REQUIRE(hub.DefaultMapping(id).buttons[NB::A] == P(PadInput::South));
    }
}

TEST_CASE("Gamepads: listening for the next input", "[frame_xr]") {
    Rig rig;
    rig.source.Add(1, k8BitDoGuid, "8BitDo Pro 2", PadType::SwitchPro, 0x2dc8, 0x6006);
    auto& state = rig.source.State(1);
    REQUIRE_FALSE(rig.hub.BeginListen(kFrameDeviceId));
    REQUIRE(rig.hub.PollListen().state == GamepadHub::ListenResult::State::Idle);
    state.buttons[P(PadInput::Start)] = true; // held as listening starts
    REQUIRE(rig.hub.BeginListen(k8BitDoGuid));
    REQUIRE(rig.hub.PollListen().state == GamepadHub::ListenResult::State::Listening);
    state.axes[4] = 0.3f;
    REQUIRE(rig.hub.PollListen().state == GamepadHub::ListenResult::State::Listening);
    // SDL's A on a Nintendo pad is the right button: East.
    state.buttons[0] = true;
    const auto got = rig.hub.PollListen();
    REQUIRE(got.state == GamepadHub::ListenResult::State::Pressed);
    REQUIRE(got.input == P(PadInput::East));
    REQUIRE(rig.hub.PollListen().state == GamepadHub::ListenResult::State::Idle);
    // The trigger counts as an input; Start, held from before, after a release.
    REQUIRE(rig.hub.BeginListen(k8BitDoGuid));
    state.buttons[P(PadInput::Start)] = false;
    REQUIRE(rig.hub.PollListen().state == GamepadHub::ListenResult::State::Listening);
    state.axes[4] = 0.9f;
    REQUIRE(rig.hub.PollListen().input == P(PadInput::LeftTrigger));
    // Gone.
    REQUIRE(rig.hub.BeginListen(k8BitDoGuid));
    rig.source.Remove(1);
    REQUIRE(rig.hub.PollListen().state == GamepadHub::ListenResult::State::Gone);
    REQUIRE_FALSE(rig.hub.BeginListen(k8BitDoGuid));
}

// AzaharFrame input2: the mouse listens past the pointer's select (Left Click in Pointer mode):
// it is never reported and never kept from the pointer, so the menu still clicks.
TEST_CASE("Gamepads: the mouse listens past the pointer's select", "[frame_xr]") {
    Rig rig;
    rig.source.mouse.present = true;
    rig.source.devices = "I: Bus=0003 Vendor=046d Product=c077 Version=0111\n"
                         "N: Name=\"USB Optical Mouse\"\nH: Handlers=mouse0 event7\n"
                         "B: KEY=70000 0 0 0 0\nB: REL=903\n\n";
    rig.hub.PollMouse(rig.now);
    using State = GamepadHub::ListenResult::State;
    const int left = static_cast<int>(MouseInput::LeftClick);
    // The click that chose the chip, still held as listening starts: never the answer.
    rig.source.mouse.buttons[0] = true;
    REQUIRE(rig.hub.BeginListen(kMouseDeviceId));
    CHECK(rig.hub.PollListen().state == State::Listening);
    rig.source.mouse.buttons[0] = false;
    CHECK(rig.hub.PollListen().state == State::Listening);
    rig.hub.CancelListen();
    // Pointer mode: Left Click is ignored, and reaches the pointer while listening.
    REQUIRE(rig.hub.BeginListen(kMouseDeviceId, left));
    rig.source.mouse.buttons[0] = true;
    CHECK(rig.hub.PollListen().state == State::Listening);
    rig.now += 11 * kMs;
    CHECK(rig.hub.PollMouse(rig.now).held[static_cast<std::size_t>(left)]);
    rig.source.mouse.buttons[0] = false;
    rig.now += 11 * kMs;
    rig.hub.PollMouse(rig.now);
    rig.source.mouse.buttons[1] = true; // Right Click answers
    const auto got = rig.hub.PollListen();
    CHECK(got.state == State::Pressed);
    CHECK(got.input == static_cast<int>(MouseInput::RightClick));
}

TEST_CASE("Gamepads: the touchpad for Touchpad Touch", "[frame_xr]") {
    Rig rig;
    ControlState c;
    REQUIRE_FALSE(rig.hub.Merge(rig.frame, rig.routes, c, false).touchpad.pad.present);
    rig.source.Add(1, kDs4Guid, "Wireless Controller", PadType::PS4, 0x054c, 0x09cc, true);
    rig.source.Add(2, "0300000028de00000211000000000000", "Steam Controller", PadType::Unknown,
                   kValveVendor, 0x1102, true);
    TouchpadPick pick = rig.hub.Merge(rig.frame, rig.routes, c, false).touchpad;
    REQUIRE(pick.pad.present);
    REQUIRE(pick.id == kDs4Guid); // the first with a touchpad
    // The one touched takes over, and stays after the finger left.
    rig.source.State(2).touchpad.contact = true;
    rig.source.State(2).touchpad.x = 0.25f;
    pick = rig.hub.Merge(rig.frame, rig.routes, c, false).touchpad;
    REQUIRE(pick.id == "0300000028de00000211000000000000");
    REQUIRE(pick.pad.contact);
    REQUIRE(pick.pad.x == Approx(0.25f));
    rig.source.State(2).touchpad.contact = false;
    REQUIRE(rig.hub.Merge(rig.frame, rig.routes, c, false).touchpad.id ==
            "0300000028de00000211000000000000");
    // The menu's choice wins.
    rig.hub.SetTouchpadDevice(kDs4Guid);
    REQUIRE(rig.hub.TouchpadDevice() == kDs4Guid);
    rig.source.State(2).touchpad.contact = true;
    REQUIRE(rig.hub.Merge(rig.frame, rig.routes, c, false).touchpad.id == kDs4Guid);
    REQUIRE(rig.hub.Touchpad("0300000028de00000211000000000000").pad.contact);
    REQUIRE_FALSE(rig.hub.Touchpad("nope").pad.present);
}

// AzaharVR input
TEST_CASE("Gamepads: two touchpads, the left, the right or both", "[frame_xr][input]") {
    Rig rig;
    ControlState c;
    const char* const kSc = "03000000de2800000213000000000000";
    rig.source.Add(1, kSc, "Steam Controller", PadType::Unknown, kValveVendor, 0x1302, true);
    CHECK_FALSE(rig.hub.TwoTouchpads());
    rig.source.infos[0].touchpads = 2;
    rig.source.State(1).touchpad_left.present = true;
    rig.source.generation++;
    CHECK(rig.hub.TwoTouchpads());
    rig.source.State(1).touchpad.x = 0.75f;
    rig.source.State(1).touchpad_left.contact = true;
    rig.source.State(1).touchpad_left.x = 0.25f;
    const TouchpadPick pick = rig.hub.Merge(rig.frame, rig.routes, c, false).touchpad;
    CHECK(pick.pad.x == Approx(0.75f));
    CHECK(pick.left.x == Approx(0.25f));
    CHECK(pick.left.contact);
    CHECK_FALSE(pick.recentre); // one to one unless Recentre at Edge is turned on
    TouchpadFrame f;
    PickTouchpads(pick, 0, TouchpadMode::Click, TouchpadMode::Touch, f); // Left
    CHECK_FALSE(f.pad.present);
    CHECK(f.left_pad.present);
    CHECK(f.left_mode == TouchpadMode::Click); // the Touchpad row is the one chosen
    PickTouchpads(pick, 1, TouchpadMode::Click, TouchpadMode::Touch, f); // Right
    CHECK(f.pad.present);
    CHECK_FALSE(f.left_pad.present);
    CHECK(f.mode == TouchpadMode::Click);
    PickTouchpads(pick, 2, TouchpadMode::Click, TouchpadMode::Touch, f); // Both, each its own
    CHECK(f.pad.present);
    CHECK(f.left_pad.present);
    CHECK(f.mode == TouchpadMode::Click);
    CHECK(f.left_mode == TouchpadMode::Touch);
    // One pad: whatever the choice was for another controller.
    TouchpadPick one = pick;
    one.left = {};
    PickTouchpads(one, 0, TouchpadMode::Touch, TouchpadMode::Click, f);
    CHECK(f.pad.present);
    CHECK_FALSE(f.left_pad.present);
}

TEST_CASE("Gamepads: from the pads to the Secondary Screen, one to one", "[frame_xr][input]") {
    // SDL's samples through the hub, Touchpad Side and the touch, as InputBridge has them.
    for (const uint32_t side : {0u, 1u, 2u}) {
        for (const bool left : {true, false}) {
            Rig rig;
            ControlState c;
            rig.source.Add(1, "03000000de2800000213000000000000", "Steam Controller",
                           PadType::Unknown, kValveVendor, 0x1302, true);
            rig.source.infos[0].touchpads = 2;
            rig.source.State(1).touchpad_left.present = true;
            TouchpadTouch touch;
            int64_t now = 1'000'000'000;
            const auto step = [&] {
                TouchpadFrame f;
                PickTouchpads(rig.hub.Merge(rig.frame, rig.routes, c, false).touchpad, side,
                              TouchpadMode::Touch, TouchpadMode::Touch, f);
                f.bottom_visible = true;
                f.time_ns = now += 8'000'000;
                return touch.Update(f);
            };
            step(); // nothing down at the start
            auto& state = rig.source.State(1);
            auto& finger = left ? state.touchpad_left : state.touchpad;
            const bool chosen = side == 2 || side == (left ? 0u : 1u);
            finger.contact = true;
            bool first = true;
            for (const auto& [x, y] : {std::pair{0.5f, 0.5f}, {0.0f, 0.0f}, {1.0f, 0.0f},
                                       {1.0f, 1.0f}, {0.0f, 1.0f}, {0.5f, 0.5f}}) {
                finger.x = x;
                finger.y = y;
                const TouchpadResult r = step();
                INFO("side " << side << (left ? ", left pad at " : ", right pad at ") << x << ", "
                             << y);
                REQUIRE(r.event_count == (chosen ? 1 : 0));
                CHECK(r.cursor.visible == chosen);
                if (chosen) {
                    CHECK(r.events[0].type ==
                          (first ? TouchEventType::Pressed : TouchEventType::Moved));
                    CHECK(r.events[0].x == Approx(x * 320.0f).margin(0.01f));
                    CHECK(r.events[0].y == Approx(y * 240.0f).margin(0.01f));
                    CHECK(r.cursor.u == Approx(x).margin(0.0001f));
                    CHECK(r.cursor.v == Approx(y).margin(0.0001f));
                    CHECK(touch.owner() == (left ? TouchSource::PadLeft : TouchSource::Pad));
                }
                first = false;
            }
        }
    }
}

TEST_CASE("Gamepads: each touchpad's own click", "[frame_xr][input]") {
    using InputCommon::TouchpadClicks;
    // SDL 3 on Valve's: its touchpad button is the left pad, Misc 2 the right one.
    CHECK(TouchpadClicks(2, 0x28de, true, false).left);
    CHECK_FALSE(TouchpadClicks(2, 0x28de, true, false).right);
    CHECK(TouchpadClicks(2, 0x28de, false, true).right);
    CHECK_FALSE(TouchpadClicks(2, 0x28de, false, true).left);
    // One pad (a DualSense): the touchpad button; Misc 2 is something else.
    CHECK(TouchpadClicks(1, 0x054c, true, false).right);
    CHECK_FALSE(TouchpadClicks(1, 0x054c, false, true).right);
    CHECK_FALSE(TouchpadClicks(1, 0x054c, true, false).left);
}

TEST_CASE("Gamepads: Recentre at Edge is off for a touchpad, a stored choice stays",
          "[frame_xr][input]") {
    CHECK_FALSE(DefaultGamepadMapping(PadType::PS4, true).recentre);
    CHECK(DefaultMouseMapping().recentre);
    const std::string kLine = " buttons=1,0,3,2,11,12,13,14,9,10,6,4,-1,-1,21,22,-1,-1 analogs=0,1";
    const std::string kEnd = " vendor=054c product=09cc name=Pad\n";
    MappingFile f;
    f.Parse("pad0" + kLine + " recentre=0" + kEnd + "pad1" + kLine + " recentre=1" + kEnd +
            "padn" + kLine + kEnd + "mouse" + kLine + " name=Mouse\n");
    const auto on = [&](const MappingFile& file, const char* key) {
        const MappingEntry* e = file.Find(key, 0, 0, "");
        REQUIRE(e);
        return e->mapping.recentre;
    };
    MappingFile again;
    again.Parse(f.Format());
    for (const MappingFile* file : {&f, &again}) {
        CHECK_FALSE(on(*file, "pad0")); // turned off by the player: off
        CHECK(on(*file, "pad1"));       // turned on
        CHECK_FALSE(on(*file, "padn")); // never said: the new default
        CHECK(on(*file, "mouse"));      // the mouse keeps its own
    }
    // Written only where it isn't the default, for each its own.
    CHECK(f.Format().find("recentre=0") == std::string::npos);
    CHECK(f.Format().find("recentre=1") != std::string::npos);
    GamepadMapping m = DefaultMouseMapping();
    m.recentre = false;
    MappingFile mouse;
    mouse.Set("mouse", {m, 0, 0, "Mouse"});
    CHECK(mouse.Format().find("recentre=0") != std::string::npos);
    again.Parse(mouse.Format());
    CHECK_FALSE(on(again, "mouse"));
}

TEST_CASE("Gamepads: the menu's terms", "[frame_xr]") {
    // Xbox-style: SDL's A (the bottom button) is Control::A.
    REQUIRE(ControlOfPadInput(P(PadInput::South), false) == static_cast<int>(Control::A));
    REQUIRE(ControlOfPadInput(P(PadInput::Start), false) == static_cast<int>(Control::Menu));
    REQUIRE(ControlOfPadInput(P(PadInput::Paddle4), false) == static_cast<int>(Control::GripL));
    REQUIRE(ControlOfPadInput(P(PadInput::Guide), false) == -1);
    // A Switch pad reported by label: SDL's A is the right button.
    REQUIRE(ControlOfPadInput(P(PadInput::East), true) == static_cast<int>(Control::A));
    for (int c = 0; c < kNumControls; c++) {
        for (const bool label : {false, true}) {
            REQUIRE(ControlOfPadInput(PadInputOfControl(c, label), label) == c);
        }
    }
    // The positional default in the menu's terms: the 3DS's A on SDL's B (Xbox) or A (Switch).
    const GamepadMapping def = DefaultGamepadMapping(PadType::XboxOne, true);
    REQUIRE(ControlTableOf(def, false)[NB::A] == static_cast<int>(Control::B));
    REQUIRE(ControlTableOf(DefaultGamepadMapping(PadType::SwitchPro, true), true)[NB::A] ==
            static_cast<int>(Control::A));
    // A change from the menu keeps the inputs it did not touch, Home on Guide included.
    GamepadMapping m = def;
    m.buttons[NB::Home] = P(PadInput::Guide);
    ButtonTable t = ControlTableOf(m, false);
    REQUIRE(t[NB::Home] == -1);
    t[NB::A] = static_cast<int8_t>(Control::A);
    const GamepadMapping after = WithControlTable(m, t, false);
    REQUIRE(after.buttons[NB::A] == P(PadInput::South));
    REQUIRE(after.buttons[NB::Home] == P(PadInput::Guide));
    REQUIRE(after.buttons[NB::B] == P(PadInput::South)); // the menu swaps; here only A changed
}

// AzaharFrame padsui: a 3DS stick on a gamepad stick with its axes as Edit Controls learnt them.
TEST_CASE("Gamepads: stick routes", "[frame_xr]") {
    PadInputs pad;
    pad.sticks[0] = {0.0f, 0.8f};
    pad.sticks[1] = {0.6f, 0.0f};
    GamepadMapping m = DefaultGamepadMapping(PadType::XboxOne, true);
    // The Circle Pad on the right stick with its X turned round, the C-Stick on the left stick
    // turned a quarter.
    m.analogs[NA::CirclePad] = EncodeStickRoute({1, false, true, false});
    m.analogs[NA::CStick] = EncodeStickRoute({0, true, false, false});
    const ThreeDsPadState three = ApplyGamepadMapping(pad, m);
    REQUIRE(three.analogs[NA::CirclePad].x == Approx(-0.6f));
    REQUIRE(three.analogs[NA::CStick].x == Approx(0.8f));
    REQUIRE(three.analogs[NA::CStick].y == Approx(0.0f));

    // The profile's own route on the Frame's stick: the pad's value goes in so that the route
    // gives it back.
    ProfileRoutes routes;
    routes.buttons.fill(-1);
    routes.analogs = {EncodeStickRoute({0, false, false, true}), -1};
    ControlState controls;
    MergeIntoFrame(three, routes, controls);
    const Vec2f raw = controls.GetStick(AnalogControl::StickL);
    const Vec2f seen = ApplyStickRoute(raw, DecodeStickRoute(routes.analogs[0]));
    REQUIRE(seen.x == Approx(three.analogs[NA::CirclePad].x));
    REQUIRE(seen.y == Approx(three.analogs[NA::CirclePad].y));

    // The file keeps them; older files' 0 and 1 read as before; a route on a third stick is none.
    MappingFile file;
    file.Set("k", {m, 1, 2, "Pad"});
    MappingFile back;
    back.Parse(file.Format());
    REQUIRE(back.Find("k", 0, 0, "")->mapping.analogs == m.analogs);
    MappingFile old;
    old.Parse("o buttons=-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1 analogs=1,0 "
              "vendor=0 product=0 name=x\n");
    REQUIRE(old.Find("o", 0, 0, "")->mapping.analogs == AnalogTable{1, 0});
    // AzaharVR: from before the quick menu and Turn Secondary Screen Page (19 values): both are
    // on nothing.
    MappingFile before;
    before.Parse("b buttons=1,0,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,4 analogs=1,0 "
                 "vendor=0 product=0 name=x\n");
    const ButtonTable kept = before.Find("b", 0, 0, "")->mapping.buttons;
    REQUIRE(kept[NB::A] == 1);
    REQUIRE(kept[NB::MicBlow] == 4);
    REQUIRE(kept[NB::QuickMenu] == -1);
    REQUIRE(kept[NB::TurnPage] == -1);
    REQUIRE(kept.size() == 21);
    // A pad's own press of it reaches the game without a Frame control.
    ThreeDsPadState quick{};
    quick.buttons[NB::QuickMenu] = true;
    ControlState pressed;
    MergeIntoFrame(quick, routes, pressed); // none to a control
    REQUIRE(pressed.quick_menu);
    REQUIRE_FALSE(pressed.mic_blow);
    REQUIRE_FALSE(pressed.turn_page);
    ThreeDsPadState turn{};
    turn.buttons[NB::TurnPage] = true;
    ControlState turned;
    MergeIntoFrame(turn, routes, turned);
    REQUIRE(turned.turn_page);
    REQUIRE_FALSE(turned.quick_menu);
    MappingFile third;
    third.Parse("t buttons=-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1 analogs=2,0 "
                "vendor=0 product=0 name=x\n");
    REQUIRE(third.Find("t", 0, 0, "")->mapping.analogs == AnalogTable{-1, 0});
}

TEST_CASE("Gamepads: listening shows the pad's sticks", "[frame_xr]") {
    Rig rig;
    rig.source.Add(1, k8BitDoGuid, "8BitDo Pro 2", PadType::SwitchPro, 0x2dc8, 0x6006);
    auto& state = rig.source.State(1);
    REQUIRE(rig.hub.BeginListen(k8BitDoGuid));
    state.axes[0] = 0.9f; // the left stick pushed sideways
    const auto r = rig.hub.PollListen();
    REQUIRE(r.state == GamepadHub::ListenResult::State::Listening);
    REQUIRE(std::fabs(r.sticks[0].x) > 0.5f);
    REQUIRE(r.sticks[1].x == Approx(0.0f));
}

// AzaharFrame padsui: every device feeds the game at once; Edit Controls' device row only picks
// which mapping is edited.
TEST_CASE("Devices: the Frame, the mouse and a gamepad press together", "[frame_xr]") {
    Rig rig;
    rig.source.Add(1, kDs4Guid, "Wireless Controller", PadType::PS4, 0x054c, 0x09cc, true);
    rig.MakeReal(1);
    rig.source.mouse.present = true;
    rig.source.devices = "I: Bus=0003 Vendor=046d Product=c077 Version=0111\n"
                         "N: Name=\"USB Optical Mouse\"\nH: Handlers=mouse0 event7\n"
                         "B: KEY=70000 0 0 0 0\nB: REL=903\n\n";
    // The owner's profile: the 3DS's A on the left controller's D-pad Left.
    rig.routes.buttons[NB::A] = static_cast<int8_t>(Control::DpadLeft);
    const auto step = [&](bool frame_dpad_left) {
        rig.now += 11 * kMs;
        rig.frame.time_ns = rig.now;
        rig.hub.PollMouse(rig.now);
        ControlState controls; // the Frame controllers' own, as the mapper gave them
        controls.buttons[C(Control::DpadLeft)] = frame_dpad_left;
        rig.hub.Merge(rig.frame, rig.routes, controls, true);
        return controls;
    };
    step(false);
    const GamepadMapping pad = rig.hub.Mapping(kDs4Guid, rig.routes);
    const int pad_b = pad.buttons[NB::B];
    REQUIRE(pad_b >= 0);
    const auto b_control = static_cast<std::size_t>(rig.routes.buttons[NB::B]);
    const auto l_control = static_cast<std::size_t>(rig.routes.buttons[NB::L]);

    // One frame: the Frame's D-pad Left (3DS A), the mouse's Right Click (3DS A too) and Back
    // (L), the gamepad's 3DS B and L.
    rig.source.mouse.buttons[1] = true; // Right Click
    rig.source.mouse.buttons[3] = true; // Back
    rig.source.State(1).buttons[pad_b] = true;
    rig.source.State(1).buttons[pad.buttons[NB::L]] = true;
    ControlState c = step(true);
    CHECK(c.buttons[C(Control::DpadLeft)]);
    CHECK(c.buttons[b_control]);
    CHECK(c.buttons[l_control]);
    // The Frame lets go: the mouse still holds the 3DS's A.
    c = step(false);
    CHECK(c.buttons[C(Control::DpadLeft)]);
    // The mouse lets go too, the gamepad still holds B and L.
    rig.source.mouse.buttons = {};
    c = step(false);
    CHECK_FALSE(c.buttons[C(Control::DpadLeft)]);
    CHECK(c.buttons[b_control]);
    CHECK(c.buttons[l_control]);

    // Use This Device off: that device reaches nothing, the others still do.
    GamepadMapping off = pad;
    off.enabled = false;
    REQUIRE(rig.hub.SetMapping(kDs4Guid, off));
    rig.source.mouse.buttons[1] = true;
    c = step(false);
    CHECK_FALSE(c.buttons[b_control]);
    CHECK(c.buttons[C(Control::DpadLeft)]); // the mouse's A
    CHECK(rig.storage.text.find(" use=0") != std::string::npos);
    GamepadMapping mouse_off = rig.hub.Mapping(kMouseDeviceId, rig.routes);
    mouse_off.enabled = false;
    REQUIRE(rig.hub.SetMapping(kMouseDeviceId, mouse_off));
    c = step(true);
    CHECK(c.buttons[C(Control::DpadLeft)]); // the Frame's own
    c = step(false);
    CHECK_FALSE(c.buttons[C(Control::DpadLeft)]);
    CHECK(rig.hub.LastMouse().disabled);
    CHECK_FALSE(rig.hub.LastMouse().present);
}

TEST_CASE("Gamepads: a desktop start's 3DS pad (DesktopPads)", "[frame_xr]") {
    // AzaharFrame qtfit
    namespace NB = Settings::NativeButton;
    namespace NA = Settings::NativeAnalog;
    Rig rig;
    REQUIRE_FALSE(rig.hub.DesktopPads().buttons[NB::A]); // no pad
    rig.source.Add(1, kDs4Guid, "DualShock 4", PadType::PS4, 0x054c, 0x09cc);
    GamepadMapping m = EmptyMapping();
    m.buttons[NB::A] = static_cast<int8_t>(P(PadInput::South));
    m.buttons[NB::ZL] = static_cast<int8_t>(P(PadInput::LeftTrigger));
    m.analogs = {0, 1}; // the left stick the Circle Pad, the right the C-Stick, as pushed
    REQUIRE(rig.hub.SetMapping(kDs4Guid, m));
    auto& state = rig.source.State(1);
    REQUIRE_FALSE(rig.hub.DesktopPads().buttons[NB::A]); // the hub sees it, nothing held

    state.buttons[0] = true; // SDL's A: the bottom button, South
    state.axes[4] = 0.9f;    // the left trigger
    state.axes[1] = -1.0f;   // SDL's up
    ThreeDsPadState pad = rig.hub.DesktopPads();
    REQUIRE(pad.buttons[NB::A]);
    REQUIRE_FALSE(pad.buttons[NB::B]);
    REQUIRE(pad.buttons[NB::ZL]);
    REQUIRE(pad.analogs[NA::CirclePad].y == Catch::Approx(1.0f).margin(0.01f)); // up is up
    REQUIRE(pad.analogs[NA::CirclePad].x == Catch::Approx(0.0f).margin(0.01f));

    // A stick barely off centre is nothing (the hub's dead zone)
    state.axes[1] = 0.0f;
    state.axes[2] = 0.03f;
    REQUIRE(std::hypot(rig.hub.DesktopPads().analogs[NA::CStick].x,
                       rig.hub.DesktopPads().analogs[NA::CStick].y) < 0.01f);

    // Use This Device off: nothing
    m.enabled = false;
    REQUIRE(rig.hub.SetMapping(kDs4Guid, m));
    REQUIRE_FALSE(rig.hub.DesktopPads().buttons[NB::A]);
    m.enabled = true;
    REQUIRE(rig.hub.SetMapping(kDs4Guid, m));
    REQUIRE(rig.hub.DesktopPads().buttons[NB::A]);

    // Edit Controls listening: nothing reaches the game, and the press it took stays away
    // until let go
    state.buttons[0] = false;
    REQUIRE(rig.hub.BeginListen(kDs4Guid));
    state.buttons[0] = true;
    REQUIRE_FALSE(rig.hub.DesktopPads().buttons[NB::A]);
    REQUIRE(rig.hub.PollListen().state == GamepadHub::ListenResult::State::Pressed);
    REQUIRE_FALSE(rig.hub.DesktopPads().buttons[NB::A]); // still held
    state.buttons[0] = false;
    REQUIRE_FALSE(rig.hub.DesktopPads().buttons[NB::A]);
    state.buttons[0] = true;
    REQUIRE(rig.hub.DesktopPads().buttons[NB::A]);

    // A second pad: both drive the 3DS
    rig.source.Add(2, k8BitDoGuid, "8BitDo Pro 2", PadType::SwitchPro, 0x2dc8, 0x6006);
    GamepadMapping m2 = EmptyMapping();
    m2.buttons[NB::B] = static_cast<int8_t>(P(PadInput::South));
    REQUIRE(rig.hub.SetMapping(k8BitDoGuid, m2));
    rig.source.State(1).buttons[0] = false; // a pad plugged in: what is held counts once
    rig.hub.DesktopPads();                  // let go (as Merge)
    rig.source.State(1).buttons[0] = true;
    rig.source.State(2).buttons[1] = true; // SDL's B on a Nintendo pad is the bottom one
    pad = rig.hub.DesktopPads();
    REQUIRE(pad.buttons[NB::A]);
    REQUIRE(pad.buttons[NB::B]);
}

TEST_CASE("Gamepads: Flat with another pad driving (SetFlatDriver)", "[frame_xr]") {
    // AzaharFrame qtfit: the pad that drives Flat keeps Menu, View and the stick clicks for
    // Flat's gestures; the rest of it plays through its own mapping, and with nothing to tell
    // it apart from (an empty frame) it never becomes an echo of itself.
    namespace NB = Settings::NativeButton;
    Rig rig;
    rig.source.Add(1, kDs4Guid, "DualShock 4", PadType::PS4, 0x054c, 0x09cc);
    GamepadMapping m = EmptyMapping();
    m.buttons[NB::A] = static_cast<int8_t>(P(PadInput::East));
    m.buttons[NB::Start] = static_cast<int8_t>(P(PadInput::Start));
    REQUIRE(rig.hub.SetMapping(kDs4Guid, m));
    rig.hub.SetFlatDriver(1);
    rig.Step(); // seen, nothing held
    const int a_control = rig.routes.buttons[NB::A];
    const int start_control = rig.routes.buttons[NB::Start];
    REQUIRE(a_control >= 0);
    REQUIRE(start_control >= 0);

    for (int i = 0; i < 6; i++) { // more presses than the echo verdict takes
        rig.source.State(1).buttons[1] = true; // SDL's B: East
        rig.source.State(1).buttons[6] = true; // Start
        rig.Step();
        const ControlState held = rig.Step(true, 100 * kMs); // a press is held a moment first
        REQUIRE(held.buttons[static_cast<std::size_t>(a_control)]);
        REQUIRE_FALSE(held.buttons[static_cast<std::size_t>(start_control)]); // Flat's Menu
        rig.source.State(1).buttons[1] = false;
        rig.source.State(1).buttons[6] = false;
        rig.Step(true, 100 * kMs);
    }
    bool listed = false;
    for (const auto& d : rig.hub.Devices(rig.now)) {
        listed = listed || d.id == kDs4Guid;
    }
    REQUIRE(listed); // not taken for an echo

    // Not the driver (VR, or the Frame's controllers drive Flat): its Start is the game's
    rig.hub.SetFlatDriver(-1);
    rig.source.State(1).buttons[6] = true;
    rig.Step();
    REQUIRE(rig.Step(true, 100 * kMs).buttons[static_cast<std::size_t>(start_control)]);
}

TEST_CASE("Gamepads: a pad button shared by two 3DS buttons survives the mapping file",
          "[frame_xr]") {
    // Share Buttons: the pad's south button drives the 3DS's A and D-pad down.
    GamepadMapping m = DefaultGamepadMapping(PadType::PS4, true);
    m.buttons[NB::A] = P(PadInput::South);
    m.buttons[NB::Down] = P(PadInput::South);
    MappingFile file;
    file.Set(kDs4Guid, {m, 0x054c, 0x09cc, "Wireless Controller"});
    MappingFile back;
    back.Parse(file.Format());
    const MappingEntry* e = back.Find(kDs4Guid, 0, 0, "");
    REQUIRE(e);
    REQUIRE(e->mapping == m);
    REQUIRE(e->mapping.buttons[NB::A] == P(PadInput::South));
    REQUIRE(e->mapping.buttons[NB::Down] == P(PadInput::South));
    // And the pad's one press reaches both 3DS buttons.
    PadInputs pad;
    pad.pressed[P(PadInput::South)] = true;
    const ThreeDsPadState three = ApplyGamepadMapping(pad, e->mapping);
    REQUIRE(three.buttons[NB::A]);
    REQUIRE(three.buttons[NB::Down]);
}

// ---- AzaharVR scframe: the Steam Controller (2026) drives the Frame controls --------------

namespace {
const char* kSc2026Guid = "03000000de2800000213000001000000";
const char* kSteamVirtualGuid = "03000000de280000ff11000001000000";
} // namespace

TEST_CASE("Gamepads: which pads drive the Frame controls", "[frame_xr]") {
    for (const uint16_t product : {0x1302, 0x1303, 0x1304, 0x1305}) {
        REQUIRE(DrivesFrameControls(kValveVendor, product));
    }
    // The older Steam Controller, the Steam Deck, Steam's virtual pad, the Frame's own pad.
    for (const uint16_t product : {0x1102, 0x1142, 0x1205, 0x11ff, 0x11e0}) {
        REQUIRE_FALSE(DrivesFrameControls(kValveVendor, product));
    }
    REQUIRE_FALSE(DrivesFrameControls(0x045e, 0x1302));
}

TEST_CASE("Gamepads: a Steam Controller's inputs as the Frame controls, by position",
          "[frame_xr]") {
    InputCommon::SDLPadState raw;
    const auto press = [&raw](PadInput input) { raw.buttons[static_cast<std::size_t>(P(input))] = true; };
    press(PadInput::South);
    press(PadInput::West);
    press(PadInput::Back);
    press(PadInput::Start);
    press(PadInput::LeftShoulder);
    press(PadInput::RightStick);
    press(PadInput::DpadLeft);
    press(PadInput::Paddle4); // lower left back button
    press(PadInput::Paddle1); // upper right
    raw.axes = {0.5f, -1.0f, 0.0f, 0.2f, 0.7f, 0.3f};

    InputFrame f;
    AddPadToFrame(raw, f, false);
    REQUIRE(f.a);       // SDL's A, the bottom button: the Frame's A (the mapper swaps)
    REQUIRE_FALSE(f.b);
    REQUIRE(f.x);
    REQUIRE_FALSE(f.y);
    REQUIRE(f.view);
    REQUIRE(f.menu);
    REQUIRE(f.hand[0].bumper);
    REQUIRE_FALSE(f.hand[1].bumper);
    REQUIRE_FALSE(f.hand[0].stick_click);
    REQUIRE(f.hand[1].stick_click);
    REQUIRE(f.dpad_left);
    REQUIRE_FALSE(f.dpad_up);
    REQUIRE(f.hand[0].grip == 1.0f);
    REQUIRE(f.hand[0].grip_from_pad);
    REQUIRE(f.hand[1].grip == 1.0f);
    REQUIRE(f.hand[0].stick.x == Approx(0.5f));
    REQUIRE(f.hand[0].stick.y == Approx(1.0f)); // SDL's up is negative
    REQUIRE(f.hand[1].stick.y == Approx(-0.2f));
    // The triggers never become the Frame's own (a beam's pull).
    REQUIRE(f.hand[0].trigger == 0.0f);
    REQUIRE(f.hand[0].pad_trigger == Approx(0.7f));
    REQUIRE(f.hand[1].pad_trigger == Approx(0.3f));

    // ORed with the Frame's own; the stick pushed further wins; a Frame grip held stays its own.
    InputFrame g;
    g.b = true;
    g.hand[0].stick = {0.0f, -1.0f};
    g.hand[1].stick = {0.9f, 0.0f};
    g.hand[0].grip = 1.0f;
    AddPadToFrame(raw, g, false);
    REQUIRE(g.a);
    REQUIRE(g.b);
    REQUIRE(g.hand[0].stick.x == Approx(0.5f)); // the pad's is further (1.12 against 1.0)
    REQUIRE(g.hand[1].stick.x == Approx(0.9f));
    REQUIRE_FALSE(g.hand[0].grip_from_pad);

    // Azahar's windows have the pads: only the gestures.
    InputFrame w;
    AddPadToFrame(raw, w, true);
    REQUIRE(w.menu);
    REQUIRE(w.view);
    REQUIRE(w.hand[0].bumper);
    REQUIRE(w.hand[1].stick_click);
    REQUIRE(w.hand[0].grip == 1.0f);
    REQUIRE_FALSE(w.a);
    REQUIRE_FALSE(w.x);
    REQUIRE_FALSE(w.dpad_left);
    REQUIRE(w.hand[0].stick.x == 0.0f);
    REQUIRE(w.hand[0].pad_trigger == 0.0f);
}

TEST_CASE("Gamepads: a Steam Controller presses the Frame controls, never twice", "[frame_xr]") {
    Rig rig;
    rig.source.Add(1, kSc2026Guid, "Steam Controller", PadType::Unknown, kValveVendor, 0x1302,
                   true, true);
    rig.Step();
    auto& sc = rig.source.State(1);
    const auto frame_now = [&rig] {
        InputFrame f;
        f.time_ns = rig.now;
        rig.hub.AddFramePads(f);
        return f;
    };

    // Its Menu is the Frame's Menu, and no 3DS mapping of its own presses Start as well.
    sc.buttons[P(PadInput::Start)] = true;
    sc.buttons[P(PadInput::East)] = true;
    REQUIRE(frame_now().menu);
    REQUIRE(frame_now().b);
    for (int i = 0; i < 4; i++) {
        frame_now(); // VR: added before the merge, every frame
        const ControlState c = rig.Step(true, 100 * kMs);
        REQUIRE_FALSE(c.Get(Control::Menu));
        REQUIRE_FALSE(c.Get(Control::A));
    }
    // Listed (Edit Controls, Use This Device), and never taken for an echo of its own presses.
    REQUIRE(rig.hub.Devices(rig.now).size() == 2);
    REQUIRE_FALSE(rig.hub.IsEchoPad(1));
    REQUIRE(rig.hub.DrivesFrame(1));

    // Azahar's windows have the pads: the gestures only (B is the windows' Back).
    rig.hub.SetWindowsHavePads(true);
    REQUIRE(frame_now().menu);
    REQUIRE_FALSE(frame_now().b);
    rig.hub.SetWindowsHavePads(false);

    // Use This Device off: nothing.
    const std::string id = rig.hub.Devices(rig.now)[1].id;
    GamepadMapping m = rig.hub.Mapping(id, rig.routes);
    m.enabled = false;
    REQUIRE(rig.hub.SetMapping(id, m));
    REQUIRE_FALSE(frame_now().menu);
    REQUIRE_FALSE(rig.hub.DrivesFrame(1));
    m.enabled = true;
    REQUIRE(rig.hub.SetMapping(id, m));
    REQUIRE(frame_now().menu);

    // Edit Controls listening to it: its presses are the listener's.
    REQUIRE(rig.hub.BeginListen(id));
    REQUIRE_FALSE(frame_now().menu);
    rig.hub.CancelListen();
    REQUIRE(frame_now().menu);

    // The merge off (AZAHARFRAME_PADS=0): nothing.
    rig.hub.SetMergeEnabled(false);
    REQUIRE_FALSE(frame_now().menu);
}

TEST_CASE("Gamepads: Steam's virtual pad echoing a Steam Controller never reaches the game",
          "[frame_xr]") {
    Rig rig;
    rig.source.Add(1, kSc2026Guid, "Steam Controller", PadType::Unknown, kValveVendor, 0x1302,
                   true, true);
    rig.source.Add(2, kSteamVirtualGuid, "Steam Virtual Gamepad", PadType::XboxOne, kValveVendor,
                   0x11ff, false, true);
    rig.Step();
    REQUIRE(rig.hub.Devices(rig.now).size() == 3);
    auto& sc = rig.source.State(1);
    auto& echo = rig.source.State(2);
    // One physical press shows on both pads; the frame (the Frame's and the controller's) has it.
    const auto step = [&rig](int64_t dt = 11 * kMs) {
        rig.now += dt;
        InputFrame f;
        f.time_ns = rig.now;
        rig.hub.AddFramePads(f);
        ControlState c;
        rig.hub.Merge(f, rig.routes, c, true);
        return c;
    };
    const auto both = [&](PadInput input, bool down) {
        sc.buttons[P(input)] = down;
        echo.buttons[P(input)] = down;
    };
    for (int i = 0; i < EchoGuard::kVerdictPresses; i++) {
        both(PadInput::East, true);
        REQUIRE_FALSE(step().Get(Control::A));
        REQUIRE_FALSE(step(100 * kMs).Get(Control::A));
        both(PadInput::East, false);
        step();
    }
    REQUIRE(rig.hub.IsEchoPad(2));
    REQUIRE_FALSE(rig.hub.IsEchoPad(1));
    REQUIRE(rig.hub.Devices(rig.now).size() == 2); // the echo leaves the list
    // Its triggers too: the controller's pull is in the frame, the echo's never merges.
    sc.axes[5] = 1.0f;
    echo.axes[5] = 1.0f;
    REQUIRE_FALSE(step().Get(Control::TriggerR));
}

TEST_CASE("Gamepads: a Steam Controller not in the frame keeps its 3DS mapping", "[frame_xr]") {
    // Another scheme (PC, Quest): AddFramePads is not called, so the pad plays as any other.
    Rig rig;
    rig.source.Add(1, kSc2026Guid, "Steam Controller", PadType::Unknown, kValveVendor, 0x1302,
                   true, true);
    rig.Step();
    rig.source.State(1).buttons[P(PadInput::East)] = true;
    rig.Step();
    REQUIRE(rig.Step(true, 100 * kMs).Get(Control::A));
}

TEST_CASE("Gamepads: a Steam Controller's press the windows had stays away until let go",
          "[frame_xr]") {
    Rig rig;
    rig.source.Add(1, kSc2026Guid, "Steam Controller", PadType::Unknown, kValveVendor, 0x1302,
                   true, true);
    rig.Step();
    auto& sc = rig.source.State(1);
    const auto frame_now = [&rig] {
        InputFrame f;
        rig.hub.AddFramePads(f);
        return f;
    };
    frame_now(); // read once with nothing held: the connect-time hold is over
    rig.hub.SetWindowsHavePads(true);
    sc.buttons[P(PadInput::East)] = true; // B closes a dialog
    sc.axes[5] = 1.0f;
    REQUIRE_FALSE(frame_now().b);
    rig.hub.SetWindowsHavePads(false); // the game has the pads again, B still held
    InputFrame f = frame_now();
    REQUIRE_FALSE(f.b);
    REQUIRE(f.hand[1].pad_trigger == 0.0f);
    sc.buttons[P(PadInput::East)] = false;
    sc.axes[5] = 0.0f;
    frame_now();
    sc.buttons[P(PadInput::East)] = true;
    REQUIRE(frame_now().b);
}

TEST_CASE("Gamepads: a Steam Controller's Menu held opens the in-game menu", "[frame_xr]") {
    // The composed path of a VR frame: AddFramePads, then the mapper.
    Rig rig;
    rig.source.Add(1, kSc2026Guid, "Steam Controller", PadType::Unknown, kValveVendor, 0x1302,
                   true, true);
    rig.Step();
    Mapper mapper;
    PanelGeometry panels;
    InputFrame idle;
    rig.hub.AddFramePads(idle);
    rig.source.State(1).buttons[P(PadInput::Start)] = true;
    bool opened = false;
    for (int64_t t = 0; t <= 1'100 * kMs; t += 11 * kMs) {
        InputFrame f;
        f.time_ns = 2'000 * kMs + t;
        rig.hub.AddFramePads(f);
        const MapperOutput out = mapper.Update(f, panels);
        REQUIRE_FALSE(out.controls.Get(Control::Menu)); // never Start
        opened = opened || out.commands.menu_toggle;
    }
    REQUIRE(opened);
}
