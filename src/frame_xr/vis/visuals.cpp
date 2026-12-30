// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <thread>

#include <fmt/format.h>
#include "common/file_util.h"
#include "common/logging/log.h"
#include "common/settings.h"
#include "frame_xr/frame_xr.h"
#include "frame_xr/input/controller_choice.h" // AzaharVR pchelp
#include "frame_xr/input/geometry.h"
#include "core/steam_pad_model.h" // AzaharVR padmodel
#include "frame_xr/session.h"
#include "frame_xr/vis/controls_picture.h"
#include "frame_xr/vis/async_overlay.h"
#include "frame_xr/vis/controller_models.h"
#include "frame_xr/vis/frame_gen_logic.h"
#include "frame_xr/vis/help_content.h"
#include "frame_xr/vis/layer_plan.h" // AzaharFrame vis
#include "frame_xr/vis/panels.h"
#include "frame_xr/vis/stats_place.h"
#include "frame_xr/vis/thermal_stats.h"
#include "frame_xr/vis/visuals.h"
#include "frame_xr/layer_slots.h" // AzaharVR: LayerLimitFor
#include "frame_xr/xr_loader.h"
#include "video_core/vr_dynamic_resolution.h" // AzaharVR statsorder: the factor drawn

namespace FrameXr::Vis {

namespace {

using Input::Posef;
using Input::Vec3f;

// ---- What other threads hand over ---------------------------------------------------------

struct Shared {
    std::mutex mutex;
    EmuStats emu;
    uint64_t emu_seq = 0;
    XrSecond xr;
    uint64_t xr_seq = 0;
    HelpBindings bindings;
    uint64_t bindings_seq = 0;
    std::atomic<int> help_request{-1}; ///< -1 none, 0 hide, 1 show, 2 toggle
    std::atomic<bool> stats_recentre{false}; ///< AzaharFrame statspos (RecentreStats)
};
Shared g_shared;

// ---- Placement ------------------------------------------------------------------------------

// The help panel: 0.8 window widths wide, left of the window, turned 35 degrees toward you.
constexpr float kHelpWidth = 0.8f;
constexpr float kHelpTurn = 0.6108652f;
constexpr float kHelpGap = 0.04f; ///< window widths
// The buttons: 0.3 window widths wide, over the window's top left corner.
constexpr float kStripWidth = 0.3f;
constexpr float kStripGap = 0.012f;
// The stats: where they go is in stats_place.h (AzaharFrame statspos). The wrist panel fades
// in kStatsLevels steps of alpha, each a copy of the art.
constexpr float kStatsAspect = static_cast<float>(kStatsHeight) / static_cast<float>(kStatsWidth);
constexpr int kStatsLevels = 8;
// The grip on the stats, as the mapper's.
constexpr float kGripPress = 0.60f, kGripLetGo = 0.40f;
// Beams.
constexpr float kBeamWidth = 0.008f;
constexpr float kStubLength = 0.35f;
constexpr float kStubStrength = 0.4f;
constexpr float kDotNear = 0.03f; ///< a dot this close to a ray is that ray's
// Trigger hysteresis, as the mapper's.
constexpr float kPress = 0.55f, kLetGo = 0.40f;

const char* kSeenFile = "frame-vr-controls-shown";

Posef ToInput(const XrPosef& p) {
    return {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
            {p.position.x, p.position.y, p.position.z}};
}

XrPosef ToXr(const Posef& p) {
    return {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
            {p.position.x, p.position.y, p.position.z}};
}

Posef Compose(const Posef& a, const Posef& b) {
    return {Input::Normalized(Input::Multiply(a.orientation, b.orientation)),
            Input::Transform(a, b.position)};
}

Input::Quatf YawQuat(float angle) {
    return {0.0f, std::sin(angle * 0.5f), 0.0f, std::cos(angle * 0.5f)};
}

Quad AtlasQuad(XrSwapchain chain, const AtlasRect& r, const Posef& pose, float w, float h) {
    Quad q;
    q.swapchain = chain;
    q.image_rect = {{r.x, r.y}, {r.w, r.h}};
    q.pose = ToXr(pose);
    q.size = {w, h};
    q.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    return q;
}

// System-wide CPU use since the last call, from /proc/stat (0..100), or -1.
struct CpuSampler {
    uint64_t busy = 0, total = 0;
    float Sample() {
        std::ifstream f("/proc/stat");
        std::string cpu;
        uint64_t v[8]{};
        if (!(f >> cpu) || cpu != "cpu") {
            return -1.0f;
        }
        for (auto& x : v) {
            f >> x;
        }
        const uint64_t t = v[0] + v[1] + v[2] + v[3] + v[4] + v[5] + v[6] + v[7];
        const uint64_t b = t - v[3] - v[4]; // without idle and iowait
        const uint64_t dt = t - total, db = b - busy;
        const bool first = total == 0;
        total = t;
        busy = b;
        return first || dt == 0 ? -1.0f : 100.0f * static_cast<float>(db) / static_cast<float>(dt);
    }
};

// The GPU's clock (devfreq), in MHz, or -1.
int GpuClockMhz() {
    static std::string path = [] {
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator("/sys/class/devfreq", ec)) {
            if (e.path().filename().string().find("gpu") != std::string::npos) {
                return (e.path() / "cur_freq").string();
            }
        }
        return std::string{};
    }();
    if (path.empty()) {
        return -1;
    }
    std::ifstream f(path);
    uint64_t hz = 0;
    return f >> hz ? static_cast<int>(hz / 1'000'000) : -1;
}

// Fallback sysfs GPU utilization % (Adreno KGSL on Quest/Android), or -1.
float GpuBusySysfsPct() {
    std::ifstream f("/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage");
    float pct = -1.0f;
    if (f >> pct && pct >= 0.0f && pct <= 100.0f) {
        return pct;
    }
    return -1.0f;
}

// Asynchronous sysfs poller for CPU/GPU thermals and devfreq clock so the OpenXR render thread
// never blocks on 2-3 ms of /sys/class/thermal reads during 120 Hz frames.
class SysStatsPoller {
public:
    struct Snapshot {
        ThermalReading thermal{};
        int gpu_clock_mhz = -1;
        float gpu_busy_sysfs_pct = -1.0f;
    };

    ~SysStatsPoller() {
        Stop();
    }

    Snapshot Sample() {
        StartIfNeeded();
        std::scoped_lock lock{mutex};
        return latest;
    }

    void Stop() {
        {
            std::scoped_lock lock{mutex};
            if (!started) {
                return;
            }
            stopping = true;
        }
        cv.notify_all();
        if (worker.joinable()) {
            worker.join();
        }
        started = false;
        stopping = false;
    }

private:
    void StartIfNeeded() {
        if (started) {
            return;
        }
        started = true;
        stopping = false;
        worker = std::thread([this] { Run(); });
    }

    void Run() {
        ThermalSampler thermal;
        for (;;) {
            Snapshot next;
            next.thermal = thermal.Sample();
            next.gpu_clock_mhz = GpuClockMhz();
            next.gpu_busy_sysfs_pct = GpuBusySysfsPct();
            {
                std::unique_lock lock{mutex};
                latest = next;
                if (cv.wait_for(lock, std::chrono::milliseconds(1500),
                                [this] { return stopping; })) {
                    return;
                }
            }
        }
    }

    std::mutex mutex;
    std::condition_variable cv;
    Snapshot latest{};
    std::thread worker;
    bool started = false;
    bool stopping = false;
};

bool HandUsed(const Input::InputFrame& in, int h) {
    const Input::HandInput& hand = in.hand[static_cast<std::size_t>(h)];
    bool used = hand.trigger > 0.1f || hand.grip > 0.1f || hand.bumper || hand.stick_click ||
                std::abs(hand.stick.x) > 0.2f || std::abs(hand.stick.y) > 0.2f;
    if (h == 1) {
        used = used || in.a || in.b || in.x || in.y || in.menu;
    } else {
        used = used || in.view || in.dpad_up || in.dpad_down || in.dpad_left || in.dpad_right;
    }
    return used;
}

ModelInputs ModelInputsFor(const Input::InputFrame& in, int h) {
    const Input::HandInput& hand = in.hand[static_cast<std::size_t>(h)];
    ModelInputs m{};
    m[kInTrigger] = hand.trigger;
    m[kInGrip] = hand.grip;
    m[kInStickX] = hand.stick.x;
    m[kInStickY] = hand.stick.y;
    m[kInStickClick] = hand.stick_click ? 1.0f : 0.0f;
    m[kInBumper] = hand.bumper ? 1.0f : 0.0f;
    const auto f = [](bool b) { return b ? 1.0f : 0.0f; };
    if (h == 1) {
        m[kInA] = f(in.a);
        m[kInB] = f(in.b);
        m[kInX] = f(in.x);
        m[kInY] = f(in.y);
        m[kInMenu] = f(in.menu);
    } else {
        m[kInView] = f(in.view);
        m[kInDpadUp] = f(in.dpad_up);
        m[kInDpadDown] = f(in.dpad_down);
        m[kInDpadLeft] = f(in.dpad_left);
        m[kInDpadRight] = f(in.dpad_right);
    }
    return m;
}

/// AzaharFrame kiu140: what the runtime says the fingers do on the controller, for the log (Pit's
/// arm, finger joints on): each finger's bend and side turn as read, the trigger and grip with
/// them, and where the tracked wrist is in the controller's aim space. A line when a finger moved.
void LogFingers(int h, const Input::HandInput& held, const Input::TrackedJoints& joints,
                std::span<const PitJointPose, kPitXrJoints> pit) {
    static std::array<PitFingerAngles, 2> last{};
    static std::array<int64_t, 2> last_ms{};
    static int lines = 0;
    const auto i = static_cast<std::size_t>(h);
    const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now().time_since_epoch())
                            .count();
    if (lines >= 300 || now - last_ms[i] < 250) {
        return;
    }
    const PitFingerAngles a = PitFingerAnglesOf(pit);
    float most = last_ms[i] == 0 ? 360.0f : 0.0f;
    for (std::size_t f = 0; f < a.bend.size(); f++) {
        most = std::max(most, std::abs(a.bend[f] - last[i].bend[f]));
    }
    if (most < 12.0f) {
        return;
    }
    last[i] = a;
    last_ms[i] = now;
    lines++;
    const Input::Quatf back{-held.aim.orientation.x, -held.aim.orientation.y,
                            -held.aim.orientation.z, held.aim.orientation.w};
    const Input::Posef& wrist = joints.joint[kPitWrist];
    const Input::Vec3f at = Input::Rotate(back, wrist.position - held.aim.position);
    const Input::Quatf turn = Input::Normalized(Input::Multiply(back, wrist.orientation));
    const Input::Vec3f ahead = Input::Rotate(turn, {0.0f, 0.0f, -1.0f});
    const Input::Vec3f up = Input::Rotate(turn, {0.0f, 1.0f, 0.0f});
    LOG_INFO(Frontend,
             "xr: fingers: {} hand bend {:.0f} {:.0f} {:.0f} {:.0f} {:.0f}, side {:.0f} {:.0f} "
             "{:.0f} {:.0f} {:.0f} (thumb to little), trigger {:.2f}{} grip {:.2f}{}; wrist at "
             "{:.3f} {:.3f} {:.3f}, ahead {:.2f} {:.2f} {:.2f}, up {:.2f} {:.2f} {:.2f} of the aim",
             h == 0 ? "left" : "right", a.bend[0], a.bend[1], a.bend[2], a.bend[3], a.bend[4],
             a.side[0], a.side[1], a.side[2], a.side[3], a.side[4], held.trigger,
             held.trigger_touch ? " touched" : "", held.grip, held.grip_touch ? " touched" : "",
             at.x, at.y, at.z, ahead.x, ahead.y, ahead.z, up.x, up.y, up.z);
}

} // namespace

void NoteXrSecond(const XrSecond& second) {
    std::scoped_lock lock{g_shared.mutex};
    g_shared.xr = second;
    g_shared.xr_seq++;
}

void RecentreStats() {
    g_shared.stats_recentre = true;
}

/// AzaharFrame padsui: the pointer dot's picture (controls.cpp's kDotSize).
constexpr int32_t kMouseDotPixels = 64;

struct Visuals::Impl {
    Runtime* rt = nullptr;
    Input::MousePointer* mouse_pointer = nullptr; // AzaharFrame padsui
    Visuals::Mark mouse_dot;
    AsyncOverlay atlas;
    AsyncOverlay stats_chain;
    PanelArt atlas_art;
    PanelArt stats_art;
    ControllerModels models;
    bool atlas_dirty = false;

    // The help panel and the buttons.
    bool help_open = false;
    bool help_user_off = false; ///< the player closed it: the in-game menu does not open it
    bool help_auto = false;     ///< the in-game menu opened it: it closes with the menu
    Where prev_where = Where::Home;
    /// A choice of the player's (Controls button, close button, request from the window).
    void UserSetHelp(bool on) {
        help_open = on;
        help_user_off = !on;
        help_auto = false;
    }
    bool help_shown = false;  ///< last frame
    bool strip_shown = false; ///< last frame
    Posef help_pose{}, strip_pose{};
    float help_w = 0, help_h = 0, strip_w = 0, strip_h = 0;
    bool close_hot = false;
    bool help_drawn = false;
    StripView strip_view{};       ///< what the strip should show (hover from TakeInput)
    StripView strip_drawn_view{}; ///< what the atlas holds
    bool strip_drawn = false;
    struct HelpKey {
        uint64_t bindings_seq = 0;
        bool face = true, in_menu = false, game = false;
        int pc_faces = 0; ///< AzaharVR
        Common::AltCore::CoreKind console = Common::AltCore::CoreKind::N3DS;
        bool diagram = false; ///< the diagram, else the list
        DiagramPageId page = DiagramPageId::Game;
        Input::ControllerScheme scheme = Input::ControllerScheme::Frame; ///< AzaharVR pchelp
        bool operator==(const HelpKey&) const = default;
    };
    HelpKey help_key{};
    bool help_close_hot_drawn = false;

    // AzaharFrame ctrldiag: the controls help as a diagram. Its drawings are made once a run on
    // a thread from the controller model files; without them the help is the list.
    std::thread help_art_thread;
    std::atomic<int> help_art_state{0}; ///< 0 not started, 1 being made, 2 ready, 3 no models
    std::unique_ptr<HelpArt> help_art;
    std::chrono::steady_clock::time_point help_art_started{};
    /// AzaharVR pchelp: the controllers the drawings are (being) made of; made again for others.
    Input::ControllerScheme help_art_scheme = Input::ControllerScheme::Frame;
    DiagramPageId help_page = DiagramPageId::Game;
    bool help_page_chosen = false; ///< a tab was pressed since the help opened
    bool help_was_open = false;
    int tab_hot = -1, tab_hot_drawn = -1;
    HelpDiagram help_diagram; ///< what the atlas shows (its tab names)
    void StartHelpArt(Input::ControllerScheme scheme);
    /// The drawings of `scheme`'s controllers, once made (XR thread).
    const HelpArt* HelpArtReady(Input::ControllerScheme scheme);
    ~Impl() {
        if (help_art_thread.joinable()) {
            help_art_thread.join();
        }
    }
    std::array<bool, 2> trigger_down{};
    std::array<bool, 2> ours{}; ///< the hand is on our panels (taken from the window)

    // Stats.
    bool stats_on = false;
    bool stats_setting_seen = false;
    uint64_t stats_xr_seq = 0;
    // AzaharFrame statspos: the art drawn (0 In Front, 1 On Wrist, -1 none) and whether the
    // swapchain has it yet; the image queued and the one shown, as (art, alpha level).
    int stats_art_mode = -1;
    bool stats_art_dirty = false;
    struct StatsImage {
        int mode = -1;
        int level = 0;
    };
    StatsImage stats_queued{}, stats_shown{};
    std::vector<uint8_t> stats_faded;
    uint32_t stats_position_seen = 0;
    // In Front: placed when it next shows (pending), then where it stays.
    bool front_pending = true;
    bool front_shown = false; ///< submitted last frame (the beam stops at it)
    Posef front_pose{};
    float front_wanted = kStatsFrontDistance; ///< the distance asked for (the stick)
    float front_scale = 1.0f;
    int grab_hand = -1;
    StatsGrab grab;
    int64_t grab_last_ns = 0;
    std::array<bool, 2> stats_grip_down{};
    std::vector<Input::PanelQuad> obstacles; ///< the screens and panels, last frame
    // On Wrist.
    bool wrist_facing = false;
    float wrist_fade = 0.0f;
    int64_t wrist_last_ns = 0;
    int wrist_logs = 0;
    float FrontWidth() const {
        return kStatsFrontWidth * front_scale;
    }
    Input::PanelQuad FrontQuad() const {
        return {front_pose, FrontWidth(), FrontWidth() * kStatsAspect, front_shown};
    }
    // AzaharVR statsmenu: beside the in-game menu (last frame), where and how wide.
    bool front_beside = false;
    bool beside_logged = false;
    Posef beside_pose{};
    float beside_w = 0.0f;
    /// As shown last frame: beside the menu, else in front.
    Input::PanelQuad ShownQuad() const {
        return front_beside
                   ? Input::PanelQuad{beside_pose, beside_w, beside_w * kStatsAspect, front_shown}
                   : FrontQuad();
    }
    void EndGrab(const char* why);
    CpuSampler cpu;
    std::mutex hook_mutex;
    std::function<void(bool)> stats_changed;

    // Beams, dots, models.
    std::array<HandActivity, 2> activity{};
    std::vector<Quad> top_beams, top_dots;
    int weapon_hand = -1;      ///< AzaharFrame kiuguns: the weapon in hand, this frame
    int weapon_id = -1;
    float weapon_opacity = 1.0f; ///< AzaharFrame kiuopacity
    int pit_hand = -1;           ///< AzaharFrame kiu140: Pit's hand
    bool hide_controllers = false; ///< AzaharFrame kiu140: this frame
    SteamPadModel::Client steam_pad; ///< AzaharVR padmodel: the model Controller Utils draws
    int hidden_hand = -1;        ///< AzaharFrame kiuhands: Hide Off Hand's
    FlashFrame flash;          ///< AzaharFrame kiuflash: its muzzle flash, this frame
    int shots_hand = -1;       ///< AzaharFrame kiuflash: the projectiles' hand and signal
    ShotSignal shots;
    int hide_hand = -1;        ///< AzaharFrame kiuguns: no beam over `hide_over`, this frame
    Input::PanelQuad hide_over;
    int laser_hand = -1;       ///< AzaharFrame kiugyro: Light Gun's laser sight, this frame
    Vec3f laser_point{};
    bool aim_target = false;   ///< AzaharFrame kiuaim2: Check Aim's target, this frame
    Vec3f aim_target_point{};
    float aim_target_size = 0.0f;
    const XrCompositionLayerBaseHeader* models_layer = nullptr;
    // AzaharFrame ctrlfront: the models as the eye quads (any choice but Off), and what the
    // next picture is drawn against.
    ControllerModels::EyeQuadSet model_quads{}; ///< AzaharFrame ctrl2: two or four
    bool model_quads_ready = false;
    std::vector<Occluder> occluders;
    std::size_t max_layers = 16;

    void LoadSeen();
    void ToggleStats();
    std::vector<StatsRow> StatsRows();
    SysStatsPoller sys_stats;
};

Visuals::Visuals() : impl(std::make_unique<Impl>()) {}
Visuals::~Visuals() {
    DestroyXr();
}

void Visuals::SetStatsChanged(std::function<void(bool)> callback) {
    std::scoped_lock lock{impl->hook_mutex};
    impl->stats_changed = std::move(callback);
}

void Visuals::Impl::LoadSeen() {
    const std::string path = FileUtil::GetUserPath(FileUtil::UserPath::UserDir) + kSeenFile;
    if (FileUtil::Exists(path)) {
        return;
    }
    help_open = true; // the first time VR starts
    std::ofstream f(path);
    f << "The controls help was shown in VR once.\n";
    LOG_INFO(Frontend, "xr: first VR start: the controls help is shown");
}

void Visuals::Impl::StartHelpArt(Input::ControllerScheme scheme) {
    // AzaharVR pchelp: one scheme's drawings at a time; another scheme's once these are made.
    if (help_art_state == 1 || (help_art_state != 0 && help_art_scheme == scheme)) {
        return;
    }
    if (help_art_thread.joinable()) {
        help_art_thread.join();
    }
    help_art.reset();
    help_art_scheme = scheme;
    help_art_state = 1;
    help_art_started = std::chrono::steady_clock::now();
    help_art_thread = std::thread([this, scheme] {
        std::array<ModelFile, 2> files;
        std::string error;
        // AzaharVR pchelp: lane/pc-diagrams' models of the scheme (the Frame's as before)
        if (!ReadSchemeModels(scheme, files, error)) {
            LOG_WARNING(Frontend, "xr: controls help: {}: the list is shown", error);
            help_art_state = 3;
            return;
        }
        const auto t0 = std::chrono::steady_clock::now();
        help_art = std::make_unique<HelpArt>(MakeHelpArt(files[0], files[1], scheme));
        LOG_INFO(Frontend, "xr: controls help: controller drawings made in {} ms",
                 std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now() - t0)
                     .count());
        help_art_state = 2;
    });
}

const HelpArt* Visuals::Impl::HelpArtReady(Input::ControllerScheme scheme) {
    if (help_art_state != 2 || help_art_scheme != scheme) {
        return nullptr;
    }
    if (help_art_thread.joinable()) {
        help_art_thread.join();
    }
    return help_art.get();
}

void Visuals::Create(Runtime& rt) {
    Impl& m = *impl;
    m.rt = &rt;
    m.StartHelpArt(Input::g_active_scheme.load(std::memory_order_relaxed)); // AzaharVR pchelp
    const VkDevice device = rt.vulkan->Device();
    const VkPhysicalDevice physical = rt.vulkan->PhysicalDevice();
    const uint32_t family = rt.vulkan->QueueFamily();
    m.atlas.Create(rt.session, device, physical, family, rt.queue_lock, rt.swapchain_format,
                   kAtlasWidth, kAtlasHeight);
    m.stats_chain.Create(rt.session, device, physical, family, rt.queue_lock, rt.swapchain_format,
                         kStatsWidth, kStatsHeight);
    m.atlas_art.Resize(kAtlasWidth, kAtlasHeight);
    m.stats_art.Resize(kStatsWidth, kStatsHeight);
    DrawBeam(m.atlas_art);
    m.help_drawn = m.strip_drawn = false;
    m.atlas_dirty = true;
    m.stats_xr_seq = 0;
    m.stats_setting_seen = Settings::values.vr_show_stats.GetValue();
    m.stats_on = m.stats_setting_seen;
    // AzaharFrame statspos: each VR start places the stats in front of you again.
    m.stats_art_mode = -1;
    m.stats_queued = m.stats_shown = {};
    m.front_pending = true;
    m.front_shown = false;
    m.grab_hand = -1;
    m.stats_grip_down = {};
    m.wrist_facing = false;
    m.wrist_fade = 0.0f;
    m.stats_position_seen = std::min<uint32_t>(Settings::values.vr_stats_position.GetValue(), 1);
    m.LoadSeen();
    XrSystemProperties sys{XR_TYPE_SYSTEM_PROPERTIES};
    if (XR_SUCCEEDED(Xr().xrGetSystemProperties(rt.instance, rt.system, &sys)) &&
        sys.graphicsProperties.maxLayerCount > 0) {
        m.max_layers = LayerSlots::LayerLimitFor(sys.systemName, sys.graphicsProperties.maxLayerCount);
        if (m.max_layers != sys.graphicsProperties.maxLayerCount) {
            LOG_INFO(Frontend, "xr: vis: {} layers a frame (the runtime says {}, takes {})",
                     m.max_layers, sys.graphicsProperties.maxLayerCount, m.max_layers);
        }
    }
    LOG_INFO(Frontend, "xr: vis: 2 swapchains (help, buttons and beams; stats), and 1 for the "
                       "controller models once they show");
}

void Visuals::DestroyXr() {
    Impl& m = *impl;
    m.sys_stats.Stop();
    m.models.DestroyXr();
    m.steam_pad.Stop(); // AzaharVR padmodel
    m.atlas.Destroy();
    m.stats_chain.Destroy();
    m.models_layer = nullptr;
    m.top_beams.clear();
    m.top_dots.clear();
    m.help_shown = m.strip_shown = false;
    m.front_shown = false;
    m.grab_hand = -1;
    m.ours = {};
    m.trigger_down = {};
    m.rt = nullptr;
}

void Visuals::Impl::EndGrab(const char* why) {
    if (grab_hand < 0) {
        return;
    }
    grab_hand = -1;
    LOG_INFO(Frontend, "xr: stats moved ({}): at {:.2f}, {:.2f}, {:.2f}, {:.2f} m wide", why,
             front_pose.position.x, front_pose.position.y, front_pose.position.z, FrontWidth());
}

Input::PanelQuad Visuals::StatsOccluder() const {
    return impl->ShownQuad();
}

bool Visuals::StatsOnWrist() const { // AzaharFrame kiuwrist
    return impl->stats_on && Settings::values.vr_stats_position.GetValue() == 1;
}

void Visuals::Impl::ToggleStats() {
    stats_on = !stats_on;
    LOG_INFO(Frontend, "xr: Stats button: {}", stats_on ? "on" : "off");
    std::scoped_lock lock{hook_mutex};
    if (stats_changed) {
        stats_changed(stats_on);
    }
}

void Visuals::TakeInput(const FrameInfo& info, Where where, Input::InputFrame& in,
                        bool have_input) {
    Impl& m = *impl;
    static_cast<void>(info);
    m.laser_hand = -1; // AzaharFrame kiugyro: GameFrame sets it again for this frame
    m.aim_target = false; // AzaharFrame kiuaim2: the same
    m.weapon_hand = -1; // AzaharFrame kiuguns: the same
    m.pit_hand = -1;    // AzaharFrame kiu140: the same
    m.hide_controllers = false; // the same
    m.hidden_hand = -1; // AzaharFrame kiuhands: the same
    m.flash = {};       // AzaharFrame kiuflash: the same
    m.shots_hand = -1;
    m.hide_hand = -1;
    // AzaharFrame statspos: a grip with the beam on the stats (In Front) holds them; the hand's
    // grip and stick then move them and reach neither the screens nor the game.
    const ViewPose view = LatestViewPose();
    const Vec3f eye = ToInput(view.head).position;
    for (int h = 0; h < Input::kNumHands; h++) {
        auto& hand = in.hand[static_cast<std::size_t>(h)];
        const bool grip = hand.grip > (m.stats_grip_down[h] ? kGripLetGo : kGripPress);
        const bool grip_edge = grip && !m.stats_grip_down[h];
        m.stats_grip_down[h] = grip;
        const Input::Ray ray = Input::RayFromPose(hand.aim);
        if (m.grab_hand == h) {
            if (!grip || !have_input || !hand.active || !m.front_shown || m.front_beside ||
                where == Where::Menu || !view.valid) {
                m.EndGrab(grip ? "lost" : "let go");
                continue;
            }
            const float dt = std::clamp(static_cast<float>(in.time_ns - m.grab_last_ns) * 1e-9f,
                                        0.0f, 0.1f);
            m.grab_last_ns = in.time_ns;
            bool pushed = false;
            if (std::abs(hand.stick.y) > kStatsStickThreshold) {
                m.front_wanted = std::clamp(m.front_wanted + hand.stick.y * kStatsDepthSpeed * dt,
                                            kStatsMinDistance, kStatsMaxDistance);
                pushed = true;
            }
            if (std::abs(hand.stick.x) > kStatsStickThreshold) {
                m.front_scale = std::clamp(m.front_scale * std::exp(hand.stick.x * kStatsScaleRate * dt),
                                           kStatsMinScale, kStatsMaxScale);
            }
            const float now = Input::Length(m.front_pose.position - eye);
            const Vec3f dir = m.grab.Direction(eye, ray, now);
            const float w = m.FrontWidth();
            const float d = StatsClearDistance(eye, dir, m.front_wanted, w, w * kStatsAspect,
                                               m.obstacles);
            if (pushed && d < m.front_wanted) {
                m.front_wanted = d; // not pushed on through a screen
            }
            m.front_pose = StatsPoseAt(eye, dir, d);
            hand.grip = 0.0f;
            hand.stick = {};
        } else if (m.grab_hand < 0 && grip_edge && have_input && hand.active && !hand.reticle &&
                   m.front_shown && !m.front_beside && where != Where::Menu &&
                   view.valid) { // AzaharFrame polish: its grip re-zeroes
            const auto hit = Input::IntersectQuad(ray, m.FrontQuad());
            if (hit.in_bounds) {
                m.grab_hand = h;
                m.grab_last_ns = in.time_ns;
                m.grab.Begin(eye, m.front_pose, hit.point_world);
                m.front_wanted = Input::Length(m.front_pose.position - eye);
                LOG_INFO(Frontend, "xr: stats held ({} hand)", h == 0 ? "left" : "right");
                hand.grip = 0.0f;
                hand.stick = {};
            }
        }
    }
    int hover = -1;
    int tab_hot = -1;
    bool close_hot = false;
    for (int h = 0; h < Input::kNumHands; h++) {
        auto& hand = in.hand[static_cast<std::size_t>(h)];
        const bool pressed = hand.trigger > (m.trigger_down[h] ? kLetGo : kPress);
        const bool edge = pressed && !m.trigger_down[h];
        if (!have_input || where == Where::Game || !hand.active) {
            m.trigger_down[h] = pressed;
            m.ours[h] = false;
            continue;
        }
        const Input::Ray ray = Input::RayFromPose(hand.aim);
        std::optional<Input::QuadHit> strip_hit, help_hit;
        if (m.strip_shown) {
            const auto hit = Input::IntersectQuad(ray, {m.strip_pose, m.strip_w, m.strip_h, true});
            if (hit.in_bounds) {
                strip_hit = hit;
            }
        }
        if (m.help_shown) {
            const auto hit = Input::IntersectQuad(ray, {m.help_pose, m.help_w, m.help_h, true});
            if (hit.in_bounds && (!strip_hit || hit.t < strip_hit->t)) {
                help_hit = hit;
                strip_hit.reset();
            }
        }
        // A trigger held down from Azahar's window stays the window's.
        const bool on_us = (strip_hit || help_hit) && (!m.trigger_down[h] || m.ours[h]);
        if (on_us) {
            if (strip_hit) {
                const float x = strip_hit->u * kStripRect.w;
                const int b = x < (kStripControls1 + kStripStats0) * 0.5f ? 0 : 1;
                hover = b;
                if (edge) {
                    if (b == 0) {
                        m.UserSetHelp(!m.help_open);
                        LOG_INFO(Frontend, "xr: Controls button: help {}",
                                 m.help_open ? "shown" : "hidden");
                    } else {
                        m.ToggleStats();
                    }
                }
            } else {
                const float px = help_hit->u * kHelpRect.w, py = help_hit->v * kHelpRect.h;
                const bool on_close =
                    std::hypot(px - kCloseX, py - kCloseY) < kCloseR + 8.0f;
                close_hot = close_hot || on_close;
                if (edge && on_close) {
                    m.UserSetHelp(false);
                    LOG_INFO(Frontend, "xr: controls help closed");
                }
                // AzaharFrame ctrldiag: the diagram's tabs.
                if (const int tab = m.help_key.diagram ? HelpTabAt(px, py) : -1; tab >= 0) {
                    tab_hot = tab;
                    if (edge) {
                        m.help_page = static_cast<DiagramPageId>(tab);
                        m.help_page_chosen = true;
                        LOG_INFO(Frontend, "xr: controls help: page {}", tab);
                    }
                }
            }
            hand.active = false; // the window and the keyboard do not see this hand
            hand.trigger = 0.0f;
            hand.grip = 0.0f;
            hand.stick = {};
            hand.stick_click = false;
        }
        m.ours[h] = on_us || (m.ours[h] && pressed);
        m.trigger_down[h] = pressed;
    }
    m.strip_view.hover = hover;
    m.close_hot = close_hot;
    m.tab_hot = tab_hot;
}

std::vector<StatsRow> Visuals::Impl::StatsRows() {
    EmuStats e;
    XrSecond x;
    {
        std::scoped_lock lock{g_shared.mutex};
        e = g_shared.emu;
        x = g_shared.xr;
    }
    // AzaharVR statsorder: the numbers here, the rows and their order in stats_rows.h.
    StatsInput in;
    in.game_fps = e.game_fps;
    in.emulation_speed = e.emulation_speed;
    in.frame_ms = e.frame_ms;
    in.frame_peak_ms = e.frame_peak_ms;
    in.slow_frames = e.slow_frames;
    in.display_hz = x.seconds > 0.0 ? x.display_frames / x.seconds : -1.0;
    in.late_frames = x.late;
    in.factor = VideoCore::DynamicResolution::g_drawn.load(std::memory_order_relaxed);
    in.dynamic = Settings::values.vr_dynamic_resolution.GetValue() &&
                 GetCoreCapabilities().has_dynamic_resolution;
    in.super_res = Settings::RunningGraphics().super_resolution.GetValue();
    in.meta_super_res = HasExtension("XR_FB_composition_layer_settings")
                            ? Settings::values.vr_meta_super_resolution.GetValue()
                            : 0u;
    in.frame_gen_mode =
        FrameGenModeIn(Settings::values.vr_frame_gen.GetValue(), FrameGenOfferedHere());
    in.frame_gen_state = GetFrameGenState();
    in.frame_gen_fps = GetFrameGenLiveStats();
    in.cpu_pct = cpu.Sample();
    const SysStatsPoller::Snapshot sys = sys_stats.Sample();
    in.gpu_pct = x.gpu_busy_pct >= 0.0f ? x.gpu_busy_pct : sys.gpu_busy_sysfs_pct;
    in.gpu_mhz = sys.gpu_clock_mhz;
    in.heat = sys.thermal;
    in.limit = ClassifyLimitingFactor(BottleneckInput{
        .cpu_pct = in.cpu_pct,
        .gpu_pct = in.gpu_pct,
        .thermal = in.heat,
        .emulation_speed = e.emulation_speed,
        .game_fps = e.game_fps,
        .slow_frames = e.slow_frames,
        .late_frames = x.late,
    });
    return BuildStatsRows(in);
}

void Visuals::Frame(Runtime& rt, const FrameInfo& info, Where where, const Window& window,
                    const std::vector<Input::PanelQuad>& screens, const Input::InputFrame& in,
                    bool have_input, std::vector<Quad>& layers, XrSwapchain dot, XrSwapchain dim) {
    Impl& m = *impl;
    m.top_beams.clear();
    m.top_dots.clear();
    m.models_layer = nullptr;
    m.model_quads_ready = false; // AzaharFrame ctrlfront
    m.atlas.Poll();
    m.stats_chain.Poll();

    // ---- Requests from other threads, the settings ----
    if (const int req = g_shared.help_request.exchange(-1); req >= 0) {
        m.UserSetHelp(req == 2 ? !m.help_open : req == 1);
    }
    // AzaharFrame tabmenu: the in-game menu has its own Controls tab, so it no longer opens the
    // help beside the window; help it opened before still closes with it.
    if (where != Where::Menu && m.prev_where == Where::Menu) {
        if (m.help_auto && m.help_open) {
            m.help_open = false;
            LOG_INFO(Frontend, "xr: in-game menu closed: controls help hidden");
        }
        m.help_auto = false;
    }
    m.prev_where = where;
    const bool stats_setting = Settings::values.vr_show_stats.GetValue();
    if (stats_setting != m.stats_setting_seen) {
        m.stats_setting_seen = stats_setting;
        m.stats_on = stats_setting;
    }

    // ---- The help panel and the buttons, next to Azahar's window ----
    if (!m.help_open) {
        m.help_was_open = false;
    }
    const bool with_window = window.shown && where != Where::Game;
    m.strip_shown = m.help_shown = false;
    if (with_window && m.atlas.Valid()) {
        const Posef wp = ToInput(window.pose);
        const float W = window.width, H = window.height;
        m.strip_w = kStripWidth * W;
        m.strip_h = m.strip_w * kStripRect.h / kStripRect.w;
        m.strip_pose = Compose(wp, {{0, 0, 0, 1},
                                    {-W * 0.5f + m.strip_w * 0.5f,
                                     H * 0.5f + kStripGap * W + m.strip_h * 0.5f, 0.0f}});
        m.help_w = kHelpWidth * W;
        m.help_h = m.help_w * kHelpRect.h / kHelpRect.w;
        const Input::Quatf turn = YawQuat(kHelpTurn);
        const Vec3f edge{-W * 0.5f - kHelpGap * W, H * 0.5f - m.help_h * 0.5f, 0.0f};
        const Vec3f centre = edge + Input::Rotate(turn, {-m.help_w * 0.5f, 0.0f, 0.0f});
        m.help_pose = Compose(wp, {turn, centre});

        m.strip_view.help_on = m.help_open;
        m.strip_view.stats_on = m.stats_on;
        if (!m.strip_drawn || !(m.strip_drawn_view == m.strip_view)) {
            DrawStrip(m.atlas_art, m.strip_view);
            m.strip_drawn_view = m.strip_view;
            m.strip_drawn = true;
            m.atlas_dirty = true;
        }
        if (m.help_open) {
            Impl::HelpKey key;
            HelpBindings bindings;
            {
                std::scoped_lock lock{g_shared.mutex};
                key.bindings_seq = g_shared.bindings_seq;
                bindings = g_shared.bindings;
            }
            key.face = Settings::values.vr_face_buttons.GetValue() == 0;
            key.in_menu = where == Where::Menu;
            key.game = where != Where::Home;
            HelpContext ctx;
            ctx.face_by_position = key.face;
            ctx.pc_faces = key.pc_faces =
                static_cast<int>(Settings::values.vr_pc_face_buttons.GetValue());
            ctx.in_menu = key.in_menu;
            ctx.game_running = key.game;
            ctx.console = key.console = GetCoreCapabilities().kind;
            // AzaharVR pchelp: the controllers in use (or the Controllers setting's).
            ctx.scheme = key.scheme = Input::g_active_scheme.load(std::memory_order_relaxed);
            // AzaharFrame ctrldiag: the diagram once its drawings are made (a fraction of a
            // second after VR starts; until then the panel waits, at most 3 s), else the list.
            // AzaharVR pchelp: the drawings of the scheme's controllers (made again when the
            // controllers change); none for them: the list.
            m.StartHelpArt(ctx.scheme);
            const HelpArt* art = ForceControlsPicture() && ControlsPictureFor(ctx.scheme)
                                     ? nullptr
                                     : m.HelpArtReady(ctx.scheme);
            const bool waiting = m.help_art_scheme == ctx.scheme && m.help_art_state == 1 &&
                                 std::chrono::steady_clock::now() - m.help_art_started <
                                     std::chrono::seconds(3);
            key.diagram = art != nullptr;
            if (!m.help_was_open) {
                m.help_page_chosen = false; // each time it opens, the page for where you are
            }
            m.help_was_open = true;
            if (key.diagram) {
                if (!m.help_page_chosen) {
                    m.help_page = HelpDiagramPageFor(ctx);
                }
                key.page = m.help_page;
            }
            if (waiting) {
                // Nothing yet: the panel shows once the drawings are made.
            } else if (!m.help_drawn || !(key == m.help_key)) {
                // A few milliseconds of drawing, only when what it says changes.
                // AzaharVR ctlpng: no models of these controllers: in a game, the README's
                // picture of them (the list at Azahar's window, whose controls it lacks).
                const ControlsPicture* picture =
                    key.diagram || !key.game ? nullptr : ControlsPictureFor(ctx.scheme);
                if (key.diagram) {
                    m.help_diagram = BuildHelpDiagram(bindings, ctx);
                    DrawHelpDiagram(m.atlas_art, m.help_diagram, key.page, *art);
                } else if (picture != nullptr) {
                    DrawHelpPicture(m.atlas_art, *picture);
                } else {
                    DrawHelp(m.atlas_art, BuildHelp(bindings, ctx));
                }
                m.help_key = key;
                m.help_close_hot_drawn = false;
                m.tab_hot_drawn = -1;
                m.help_drawn = true;
                m.atlas_dirty = true;
            }
            if (m.help_drawn && m.close_hot != m.help_close_hot_drawn) {
                DrawHelpClose(m.atlas_art, m.close_hot);
                m.help_close_hot_drawn = m.close_hot;
                m.atlas_dirty = true;
            }
            if (m.help_drawn && m.help_key.diagram && m.tab_hot != m.tab_hot_drawn) {
                DrawHelpTabs(m.atlas_art, m.help_diagram, m.help_key.page, m.tab_hot);
                m.tab_hot_drawn = m.tab_hot;
                m.atlas_dirty = true;
            }
        }
        if (m.atlas_dirty) {
            m.atlas.Upload(m.atlas_art.Pixels());
            m.atlas_dirty = false;
        }
        if (m.atlas.HasImage() && info.should_render) {
            if (m.help_open && m.help_drawn) {
                layers.push_back(
                    AtlasQuad(m.atlas.Handle(), kHelpRect, m.help_pose, m.help_w, m.help_h));
                m.help_shown = true;
            }
            layers.push_back(
                AtlasQuad(m.atlas.Handle(), kStripRect, m.strip_pose, m.strip_w, m.strip_h));
            m.strip_shown = true;
        }
    } else if (m.atlas.Valid() && m.atlas_dirty) {
        m.atlas.Upload(m.atlas_art.Pixels()); // the beam art, before any window shows
        m.atlas_dirty = false;
    }

    // ---- Each controller's activity (the beams, the models and the wrist stats) ----
    const ViewPose view = LatestViewPose();
    const Posef head = ToInput(view.head);
    std::array<std::optional<Vec3f>, 2> beam_end{};
    std::array<bool, 2> stub{};
    for (int h = 0; h < Input::kNumHands; h++) {
        const Input::HandInput& hand = in.hand[static_cast<std::size_t>(h)];
        Input::HandInput tracked = hand;
        tracked.active = have_input && hand.active;
        m.activity[h].Update(info.display_time, tracked, have_input && HandUsed(in, h));
    }

    // ---- Stats (AzaharFrame statspos: In Front or On Wrist, stats_place.h), while a game runs --
    const uint32_t position = std::min<uint32_t>(Settings::values.vr_stats_position.GetValue(), 1);
    if (position != m.stats_position_seen) {
        m.stats_position_seen = position;
        m.front_pending = true; // back to In Front: in front of you again
        m.EndGrab("Stats Position changed");
        LOG_INFO(Frontend, "xr: Stats Position: {}", position == 0 ? "In Front" : "On Wrist");
    }
    if (g_shared.stats_recentre.exchange(false)) {
        m.front_pending = true;
        m.EndGrab("re-centred");
    }
    if (!m.stats_on || where == Where::Home) {
        m.front_pending = true; // off, or no game: placed again when they next show
    }
    // What the stats may not go behind: the screens and the panels drawn so far.
    m.obstacles = screens;
    for (const Quad& q : layers) {
        if (q.swapchain != dot && q.swapchain != dim && q.swapchain != m.stats_chain.Handle()) {
            m.obstacles.push_back({ToInput(q.pose), q.size.width, q.size.height, true});
        }
    }
    const bool stats_live = m.stats_on && where != Where::Home && info.screens_live &&
                            m.stats_chain.Valid() && view.valid;
    // In Front: in a game where they were placed; AzaharVR statsmenu: while the in-game menu (or
    // Azahar's window as the menu) shows, beside it, placed each frame (it can be moved), their
    // place in the game kept for when it closes. Not with the game's keyboard or Move Screens
    // (no menu panel).
    const bool beside = stats_live && position == 0 && where == Where::Menu && window.menu.shown &&
                        window.menu.width > 0.0f && window.menu.height > 0.0f;
    const bool front = stats_live && position == 0 && (where == Where::Game || beside);
    if (beside) {
        m.EndGrab("in-game menu");
        m.beside_w = StatsBesideWidth(window.menu.width, window.menu.height, m.front_scale,
                                      kStatsAspect);
        m.beside_pose = StatsBesidePose(ToInput(window.menu.pose), window.menu.width,
                                        window.menu.height, m.beside_w,
                                        m.beside_w * kStatsAspect, head.position);
    }
    if (beside != m.beside_logged) {
        m.beside_logged = beside;
        LOG_INFO(Frontend, "xr: stats {}", beside ? "beside the in-game menu" : "back in place");
    }
    if (front && !beside && m.front_pending) {
        const Vec3f dir = StatsFrontDirection(head);
        m.front_scale = 1.0f;
        m.front_wanted = StatsClearDistance(head.position, dir, kStatsFrontDistance,
                                            kStatsFrontWidth, kStatsFrontWidth * kStatsAspect,
                                            m.obstacles);
        m.front_pose = StatsPoseAt(head.position, dir, m.front_wanted);
        m.front_pending = false;
        LOG_INFO(Frontend, "xr: stats placed in front: {:.2f} m from you, at {:.2f}, {:.2f}, {:.2f}",
                 m.front_wanted, m.front_pose.position.x, m.front_pose.position.y,
                 m.front_pose.position.z);
    }
    // On Wrist: on the left controller while it is tracked, faded in while it faces your eyes.
    const bool wrist_tracked = stats_live && position == 1 && have_input && m.activity[0].Tracked();
    Posef wrist_pose{};
    {
        const float dt = m.wrist_last_ns != 0
                             ? std::clamp(static_cast<float>(info.display_time - m.wrist_last_ns) *
                                              1e-9f,
                                          0.0f, 0.1f)
                             : 0.0f;
        m.wrist_last_ns = info.display_time;
        bool facing = false;
        if (wrist_tracked) {
            // AzaharFrame kiu131: on the Wrist Side chosen (Back by default).
            wrist_pose = WristStatsPose(m.activity[0].Pose(),
                                        WristSideFrom(Settings::values.vr_wrist_side.GetValue()));
            facing = WristShown(WristFacingDeg(wrist_pose, head.position), m.wrist_facing);
        }
        if (facing != m.wrist_facing && m.wrist_logs < 40) {
            m.wrist_logs++;
            LOG_INFO(Frontend, "xr: wrist stats {}", facing ? "turned to you" : "turned away");
        }
        m.wrist_facing = facing;
        m.wrist_fade = wrist_tracked
                           ? std::clamp(m.wrist_fade + (facing ? dt : -dt) / kWristFadeSeconds,
                                        0.0f, 1.0f)
                           : 0.0f; // lost or hidden: gone at once
    }
    const int mode = front ? 0 : wrist_tracked ? 1 : -1;
    if (mode != 0) {
        m.EndGrab("hidden");
    }
    if (!m.stats_chain.Busy()) {
        m.stats_shown = m.stats_queued;
    }
    m.front_shown = false;
    m.front_beside = beside;
    if (mode >= 0) {
        uint64_t seq;
        {
            std::scoped_lock lock{g_shared.mutex};
            seq = g_shared.xr_seq;
        }
        if (seq != m.stats_xr_seq || mode != m.stats_art_mode) {
            m.stats_xr_seq = seq;
            m.stats_art_mode = mode;
            const auto rows = m.StatsRows();
            if (mode == 0) {
                DrawStats(m.stats_art, rows);
            } else {
                DrawStatsWrist(m.stats_art, rows);
            }
            m.stats_art_dirty = true;
        }
        const int level = mode == 0 ? kStatsLevels
                                    : static_cast<int>(std::lround(m.wrist_fade * kStatsLevels));
        const bool changed = m.stats_queued.mode != mode || m.stats_queued.level != level;
        // Nothing new to show while it stays hidden: the art waits for the next fade in.
        if ((m.stats_art_dirty || changed) && !(level == 0 && m.stats_queued.level == 0)) {
            const uint8_t* px = m.stats_art.Pixels();
            if (level < kStatsLevels) {
                const std::size_t n = static_cast<std::size_t>(kStatsWidth) * kStatsHeight * 4;
                m.stats_faded.resize(n);
                const uint32_t k = static_cast<uint32_t>(level * 256 / kStatsLevels);
                for (std::size_t i = 0; i < n; i++) {
                    m.stats_faded[i] = static_cast<uint8_t>((px[i] * k) >> 8); // premultiplied
                }
                px = m.stats_faded.data();
            }
            m.stats_chain.Upload(px); // never waits (async_overlay.h)
            m.stats_queued = {mode, level};
            m.stats_art_dirty = false;
        }
        if (m.stats_chain.HasImage() && info.should_render && m.stats_shown.mode == mode &&
            m.stats_shown.level > 0) {
            const float w = mode == 0 ? (beside ? m.beside_w : m.FrontWidth()) : kWristWidth;
            Quad q;
            q.swapchain = m.stats_chain.Handle();
            q.image_rect = {{0, 0}, {kStatsWidth, kStatsHeight}};
            q.pose = ToXr(mode == 0 ? (beside ? m.beside_pose : m.front_pose) : wrist_pose);
            q.size = {w, w * kStatsAspect};
            q.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
            // After the screens and the menu: drawn over them (beside the menu, over none of it).
            layers.push_back(q);
            m.front_shown = mode == 0;
        }
    }

    // Where each ray ends: a pointer dot on it, else (by the window) the nearest panel it hits.
    std::vector<Quad> dots;
    std::vector<Quad> kept;
    kept.reserve(layers.size());
    for (const Quad& q : layers) {
        (q.swapchain == dot ? dots : kept).push_back(q);
    }
    std::array<int, 16> dot_hand{};
    dot_hand.fill(-1);
    std::array<bool, Input::kNumHands> no_dot{}; // AzaharFrame kiuguns: the weapon's hand
    for (int h = 0; h < Input::kNumHands; h++) {
        const Input::HandInput& hand = in.hand[static_cast<std::size_t>(h)];
        // AzaharFrame polish: the Bottom Screen Reticle's controller (in a game only) has no beam.
        if (!have_input || !hand.active || hand.reticle) {
            continue;
        }
        const Input::Ray ray = Input::RayFromPose(hand.aim);
        float best = 1e9f;
        for (std::size_t d = 0; d < dots.size() && d < dot_hand.size(); d++) {
            const Vec3f p{dots[d].pose.position.x, dots[d].pose.position.y,
                          dots[d].pose.position.z};
            const Vec3f to = p - ray.origin;
            const float t = Input::Dot(to, ray.direction);
            if (t > 0.0f && Input::Length(to - ray.direction * t) < kDotNear && t < best) {
                best = t;
                beam_end[h] = p;
                dot_hand[d] = h;
            }
        }
        // AzaharFrame statspos: the stats in front (also in a game: what a grip there holds).
        if (m.front_shown) {
            const auto hit = Input::IntersectQuad(ray, m.ShownQuad());
            if ((hit.in_bounds || (m.grab_hand == h && hit.on_plane)) && hit.t < best) {
                best = hit.t;
                beam_end[h] = hit.point_world;
            }
        }
        // AzaharFrame kiugyro: Light Gun's laser sight: to where the ray meets the top screen.
        if (h == m.laser_hand && where == Where::Game) {
            beam_end[h] = m.laser_point;
        }
        // AzaharFrame kiuguns: the weapon in hand aims at the top screen without a beam (the
        // game's reticle shows where); the bottom screen, menus and the room keep it.
        if (h == m.hide_hand && h != m.laser_hand && where == Where::Game &&
            m.hide_over.visible && beam_end[h]) {
            const auto hit = Input::IntersectQuad(ray, m.hide_over);
            if (hit.in_bounds && hit.t <= best + 0.01f &&
                Input::Length(hit.point_world - *beam_end[h]) < 0.03f) {
                beam_end[h].reset();
                no_dot[static_cast<std::size_t>(h)] = true;
            }
        }
        if (where != Where::Game) {
            for (const Quad& q : kept) {
                if (q.swapchain == dim || q.swapchain == m.stats_chain.Handle()) {
                    continue;
                }
                const auto hit = Input::IntersectQuad(
                    ray, {ToInput(q.pose), q.size.width, q.size.height, true});
                if (hit.in_bounds && hit.t < best) {
                    best = hit.t;
                    beam_end[h] = hit.point_world;
                }
            }
            if (!beam_end[h]) {
                beam_end[h] = ray.origin + ray.direction * kStubLength;
                stub[h] = true;
            }
        }
    }
    // AzaharFrame padsui: the mouse's ray: a dot only, on what it hits (a panel's own dot when
    // the panel draws one), on the plane of the panel it just left, or out in the room.
    m.mouse_dot = {};
    for (int h = 0; h < Input::kNumHands; h++) {
        const Input::HandInput& hand = in.hand[static_cast<std::size_t>(h)];
        if (!have_input || !hand.active || !hand.mouse || !m.mouse_pointer || !view.valid) {
            continue;
        }
        const Input::Ray ray = Input::RayFromPose(hand.aim);
        float hit_t = -1.0f;
        Vec3f normal{0.0f, 0.0f, 1.0f};
        const auto consider = [&](const Input::PanelQuad& q) {
            const auto hit = Input::IntersectQuad(ray, q);
            if (hit.in_bounds && hit.t > 0.05f && (hit_t < 0.0f || hit.t < hit_t)) {
                hit_t = hit.t;
                normal = Input::Rotate(q.pose.orientation, {0.0f, 0.0f, 1.0f});
            }
        };
        for (const Quad& q : kept) {
            if (q.swapchain != dim) {
                consider({ToInput(q.pose), q.size.width, q.size.height, true});
            }
        }
        for (const Input::PanelQuad& q : screens) {
            if (q.visible) {
                consider(q);
            }
        }
        const bool panel_dot = beam_end[h] && !stub[h];
        const Input::MousePointer::Dot md =
            m.mouse_pointer->PlaceDot(hit_t, normal, hand.trigger > 0.5f, head.position);
        beam_end[h].reset(); // no beam for the mouse
        stub[h] = false;
        if (!md.shown) {
            continue;
        }
        Quad q;
        q.swapchain = dot;
        q.image_rect = {{0, 0}, {kMouseDotPixels, kMouseDotPixels}};
        q.pose = ToXr({Input::FaceViewer(md.position, head.position, {0.0f, 1.0f, 0.0f}),
                       md.position});
        q.size = {md.size_m, md.size_m};
        q.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        m.mouse_dot = {true, q.pose, md.size_m};
        if (!panel_dot && info.should_render) {
            m.top_dots.push_back(q);
        }
    }
    layers = std::move(kept);
    if (info.should_render && view.valid) {
        for (int h = 0; h < Input::kNumHands; h++) {
            // AzaharFrame kiugyro: the laser sight stays at full strength while the hand aims
            // still.
            const bool laser = h == m.laser_hand && where == Where::Game;
            const float strength =
                laser ? 1.0f : m.activity[h].Beam() * (stub[h] ? kStubStrength : 1.0f);
            const auto level = BeamLevel(strength);
            if (!beam_end[h] || !level || !m.atlas.HasImage()) {
                continue;
            }
            Vec3f start = in.hand[static_cast<std::size_t>(h)].aim.position;
            // AzaharFrame kiuguns: the laser from the weapon's muzzle when it is drawn.
            if (laser) {
                if (const auto mz = m.models.WeaponMuzzle(h)) {
                    const Input::Posef& aim = in.hand[static_cast<std::size_t>(h)].aim;
                    start = aim.position + Input::Rotate(aim.orientation, {(*mz)[0], (*mz)[1], (*mz)[2]});
                }
            }
            if (const auto b = PlaceBeam(start, *beam_end[h], head, kBeamWidth)) {
                const AtlasRect& art = laser ? kLaserBeamRect : kBeamRect;
                const AtlasRect r{art.x + *level * kBeamTexWidth, art.y, kBeamTexWidth,
                                  kBeamTexHeight};
                m.top_beams.push_back(
                    AtlasQuad(m.atlas.Handle(), r, b->pose, b->width, b->length));
            }
            if (laser) {
                const float size = LaserDotSize(Input::Length(*beam_end[h] - head.position));
                const Input::Posef dot_pose{
                    Input::FaceViewer(*beam_end[h], head.position, {0.0f, 1.0f, 0.0f}),
                    *beam_end[h]};
                m.top_dots.push_back(
                    AtlasQuad(m.atlas.Handle(), kLaserDotRect, dot_pose, size, size));
            }
        }
        // AzaharFrame kiuaim2: Check Aim's target, on the top screen, over the beams.
        if (m.aim_target && m.aim_target_size > 0.0f) {
            const Input::Posef pose{
                Input::FaceViewer(m.aim_target_point, head.position, {0.0f, 1.0f, 0.0f}),
                m.aim_target_point};
            m.top_dots.push_back(AtlasQuad(m.atlas.Handle(), kAimTargetRect, pose,
                                           m.aim_target_size, m.aim_target_size));
        }
        // The dots, over the beams; a dot of an idle controller goes with its beam.
        for (std::size_t d = 0; d < dots.size(); d++) {
            const int h = d < dot_hand.size() ? dot_hand[d] : -1;
            if (h >= 0 && m.activity[h].Beam() <= 0.02f) {
                continue;
            }
            if (h >= 0 && no_dot[static_cast<std::size_t>(h)]) {
                continue; // AzaharFrame kiuguns
            }
            m.top_dots.push_back(dots[d]);
        }
    } else {
        m.top_dots = dots;
    }

    // ---- The controllers ----
    std::array<ControllerModels::Hand, 2> hands{};
    // AzaharFrame vis: none in passthrough (layer_plan.h), read every frame so it is live.
    const bool passthrough_shown =
        Settings::values.vr_background.GetValue() == 1 && rt.alpha_blend_supported;
#ifdef AZAHARVR_QUEST
    // Show Controllers is for the controllers: the weapon in hand has its own setting.
    const bool frame_models = g_frame_controller_models.load(std::memory_order_relaxed);
    const bool show_controllers = Settings::values.vr_show_controllers.GetValue() || !frame_models;
#else
    const bool show_controllers = Settings::values.vr_show_controllers.GetValue();
#endif
    // AzaharVR padmodel: the Steam Controller's goes with them. Only while the app has the focus:
    // over the Steam menu it is Controller Utils' own again.
    m.steam_pad.Want(info.state == XR_SESSION_STATE_FOCUSED &&
                     (m.hide_controllers ||
                      !ControllerModelsWanted(show_controllers, passthrough_shown)));
    if (ControllerModelsWanted(show_controllers, passthrough_shown) && info.should_render) {
        for (int h = 0; h < Input::kNumHands; h++) {
            auto& out = hands[static_cast<std::size_t>(h)];
            out.shown = !m.hide_controllers && m.activity[h].Tracked() &&
                        m.activity[h].Model() > 0.02f &&
                        !in.hand[static_cast<std::size_t>(h)].mouse; // AzaharFrame padsui
            out.tracked = m.activity[h].Tracked(); // AzaharFrame fixc: the flicker count
            out.aim = m.activity[h].PoseAhead(); // AzaharFrame ctrlglitch: when it is on view
            out.fade = m.activity[h].Model();
            out.input = ModelInputsFor(in, h);
            out.weapon = h == m.weapon_hand ? m.weapon_id : -1; // AzaharFrame kiuguns
            out.weapon_opacity = h == m.weapon_hand ? m.weapon_opacity : 1.0f; // kiuopacity
            out.flash = h == m.weapon_hand ? m.flash : FlashFrame{}; // AzaharFrame kiuflash
            out.shots = h == m.shots_hand ? m.shots : ShotSignal{};
            if (h == m.hidden_hand) { // AzaharFrame kiuhands
                out.hidden = out.shown;
                out.shown = false;
            }
            // AzaharFrame kiu140
            const Input::HandInput& held = in.hand[static_cast<std::size_t>(h)];
            out.pit_arm = h == m.pit_hand;
#ifdef AZAHARVR_QUEST
            // Only the hand with something in it: no pass for a controller that is not drawn.
            out.shown = out.shown && (frame_models || out.weapon >= 0 || out.pit_arm);
#endif
            // A pulled trigger or grip is touched, on controllers that do not say so too.
            out.pit = {.trigger_touch = held.trigger_touch || held.trigger > 0.05f,
                       .trigger = held.trigger,
                       .grip_touch = held.grip_touch || held.grip > 0.05f,
                       .grip = held.grip,
                       .thumb_stick = std::hypot(held.stick.x, held.stick.y) > 0.1f ||
                                      held.stick_click,
                       .thumb_rest = held.thumb_touch};
            // The runtime's own finger joints go before them.
            const Input::TrackedJoints& joints = in.joints[static_cast<std::size_t>(h)];
            out.pit_tracked = out.pit_arm && joints.active;
            out.pit_placed = out.pit_tracked && joints.placed;
            for (std::size_t j = 0; out.pit_tracked && j < joints.joint.size(); j++) {
                const Input::Posef& p = joints.joint[j];
                out.pit_joints[j] = {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
                                     {p.position.x, p.position.y, p.position.z}};
            }
            if (out.pit_tracked) {
                LogFingers(h, held, joints, out.pit_joints);
            }
        }
    } else if (ControllerModelsWanted(show_controllers, passthrough_shown)) {
        // AzaharFrame fixc: a refresh the runtime does not draw still carries the shots' signal
        // (nothing is shown): without it the projectiles in flight were cleared and the next
        // shot was taken as already seen.
        for (int h = 0; h < Input::kNumHands; h++) {
            hands[static_cast<std::size_t>(h)].shots = h == m.shots_hand ? m.shots : ShotSignal{};
        }
    }
    // AzaharFrame ctrlfront: "Controllers in Front of Screen", read every frame (model_plane.h).
    const ControllersInFront choice = ControllersInFrontFor(
        ControllersInFrontFrom(Settings::values.vr_controllers_in_front.GetValue()),
        rt.quads_ignore_eye);
    if (info.display_period > 0) {
        m.models.SetDisplayHz(1.0e9f / static_cast<float>(info.display_period));
    }
    m.models.Frame(rt, view, hands, choice, m.occluders);
    m.models_layer = m.models.Layer();
    m.model_quads_ready = m.models.EyeQuads(m.model_quads);
}

void Visuals::SetOccluders(std::vector<Occluder>&& occluders) {
    impl->occluders = std::move(occluders);
}

void Visuals::SetWeapon(int hand, int id, float opacity) {
    impl->weapon_hand = hand;
    impl->weapon_id = id;
    impl->weapon_opacity = opacity; // AzaharFrame kiuopacity
}

void Visuals::HideControllers(bool hide) {
    impl->hide_controllers = hide;
}

void Visuals::SetHiddenHand(int hand) { // AzaharFrame kiuhands
    impl->hidden_hand = hand;
}

void Visuals::SetPitArm(int hand) { // AzaharFrame kiu140
    impl->pit_hand = hand;
}

bool Visuals::PitForearm(int hand, Input::Vec3f* wrist, Input::Vec3f* elbow,
                         float* radius) const {
    return impl->models.PitForearm(hand, wrist, elbow, radius);
}

void Visuals::SetMuzzleFlash(const FlashFrame& flash) { // AzaharFrame kiuflash
    impl->flash = flash;
}

void Visuals::SetShots(int hand, const ShotSignal& shots) { // AzaharFrame kiuflash
    impl->shots_hand = hand;
    impl->shots = shots;
}

void Visuals::SetBeamHidden(int hand, const Input::PanelQuad& over) {
    impl->hide_hand = hand;
    impl->hide_over = over;
}

void Visuals::SetLaser(int hand, const Input::Vec3f& point) {
    impl->laser_hand = hand;
    impl->laser_point = point;
}

void Visuals::SetAimTarget(const Input::Vec3f& point, float size_m) {
    impl->aim_target = true;
    impl->aim_target_point = point;
    impl->aim_target_size = size_m;
}

std::optional<Input::Vec3f> Visuals::WeaponAxis(int hand) const { // AzaharFrame kiuinteg
    const auto ax = impl->models.WeaponAxis(hand);
    if (!ax) {
        return std::nullopt;
    }
    return Input::Vec3f{(*ax)[0], (*ax)[1], (*ax)[2]};
}

bool Visuals::WeaponAlongBarrel(int hand) const { // AzaharFrame fixc
    return impl->models.WeaponAlongBarrel(hand);
}

std::optional<Input::Vec3f> Visuals::WeaponMuzzle(int hand) const {
    const auto mz = impl->models.WeaponMuzzle(hand);
    if (!mz) {
        return std::nullopt;
    }
    return Input::Vec3f{(*mz)[0], (*mz)[1], (*mz)[2]};
}

void Visuals::SetMousePointer(Input::MousePointer* pointer) {
    impl->mouse_pointer = pointer;
}

Visuals::Mark Visuals::MouseDot() const {
    return impl->mouse_dot;
}

const XrCompositionLayerBaseHeader* Visuals::TopLayers(std::vector<Quad>& top,
                                                       std::size_t used) const {
    const Impl& m = *impl;
    std::size_t room = m.max_layers > used ? m.max_layers - used : 0;
    const std::size_t dots = std::min(room, m.top_dots.size());
    room -= dots;
    // AzaharFrame ctrlfront: or the two eye quads, under the beams and dots. AzaharFrame
    // ctrlglitch: they come first; the projection layer goes with them only while their canvas
    // moves (controller_models.h), and a frame without room for it just shows the quads.
    // AzaharFrame ctrl2: both canvases' four quads, or, short of room, the pair on view alone
    // (the models go to one canvas for a while).
    const ControllerModels::EyeQuadSet& mq = m.model_quads;
    std::size_t model_from = 0, model_n = 0;
    if (m.model_quads_ready && room >= mq.count) {
        model_n = mq.count;
    } else if (m.model_quads_ready && mq.count > 2 && room >= 2) {
        model_from = mq.keep;
        model_n = 2;
    }
    const bool model_quads = model_n > 0;
    room -= model_n;
    const XrCompositionLayerBaseHeader* models = room > 0 ? m.models_layer : nullptr;
    room -= models ? 1 : 0;
    const std::size_t beams = std::min(room, m.top_beams.size());
    // AzaharFrame fixc: counted with the refreshes without the controllers' layer.
    impl->models.NoteNoRoom(m.model_quads_ready && !model_quads, m.models_layer && !models,
                            model_quads && model_n < mq.count);
    if (beams < m.top_beams.size() || dots < m.top_dots.size() || (m.models_layer && !models) ||
        (m.model_quads_ready && !model_quads)) {
        static int said = 0;
        if (said++ < 5) {
            LOG_WARNING(Frontend, "xr: vis: {} layers allowed, {} used: beams {}/{}, models {}",
                        m.max_layers, used, beams, m.top_beams.size(),
                        models || model_quads ? "on" : "off");
        }
    }
    if (model_quads) {
        top.insert(top.end(), mq.quad.begin() + static_cast<std::ptrdiff_t>(model_from),
                   mq.quad.begin() + static_cast<std::ptrdiff_t>(model_from + model_n));
    }
    top.insert(top.end(), m.top_beams.begin(), m.top_beams.begin() + beams);
    top.insert(top.end(), m.top_dots.begin(), m.top_dots.begin() + dots);
    return models;
}

std::size_t Visuals::MaxLayers() const {
    return impl->max_layers;
}

void Visuals::SetScreensInProjection(bool on, float scale, bool diorama,
                                     bool frame_gen) { // AzaharFrame projscreen
    impl->models.SetScreensMode(on, scale, diorama, frame_gen);
}

ProjLayer Visuals::ProjectionScreens(Runtime& rt, const ProjScreens& screens) {
    return impl->models.FrameScreens(rt, screens);
}

} // namespace FrameXr::Vis

// ---- frame_xr.h ---------------------------------------------------------------------------------

namespace FrameXr {

std::vector<std::vector<std::pair<std::string, std::string>>> Vis::Visuals::MenuStats() {
    std::vector<std::vector<std::pair<std::string, std::string>>> out;
    const std::vector<StatsRow> rows = impl->StatsRows();
    for (std::size_t i = 0; i < rows.size(); i++) {
        if (i == 0 || rows[i].group != rows[i - 1].group) {
            out.emplace_back();
        }
        out.back().emplace_back(rows[i].label, rows[i].value);
    }
    return out;
}

Vis::HelpBindings Vis::CurrentHelpBindings() {
    std::scoped_lock lock{Vis::g_shared.mutex};
    return Vis::g_shared.bindings;
}

void SetEmuStats(const EmuStats& stats) {
    std::scoped_lock lock{Vis::g_shared.mutex};
    Vis::g_shared.emu = stats;
    Vis::g_shared.emu_seq++;
}

void SetControlBindings(const std::vector<std::string>& buttons,
                        const std::vector<std::string>& analogs, const std::string& profile) {
    Vis::HelpBindings b;
    for (std::size_t i = 0; i < b.buttons.size() && i < buttons.size(); i++) {
        b.buttons[i] = buttons[i];
    }
    for (std::size_t i = 0; i < b.analogs.size() && i < analogs.size(); i++) {
        b.analogs[i] = analogs[i];
    }
    b.profile_name = profile;
    b.valid = true;
    std::scoped_lock lock{Vis::g_shared.mutex};
    Vis::g_shared.bindings = std::move(b);
    Vis::g_shared.bindings_seq++;
}

void ShowControlsHelp(bool show) {
    Vis::g_shared.help_request = show ? 1 : 0;
}

void ToggleControlsHelp() {
    Vis::g_shared.help_request = 2;
}

} // namespace FrameXr
