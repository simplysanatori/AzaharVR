// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <chrono> // AzaharVR foveation
#include "frame_xr/xr_loader.h"
#include <cmath>
#include <cstdlib>
#include "video_core/renderer_vulkan/vk_foveation.h"
#include "video_core/vr_gaze.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio> // AzaharFrame memguard
#include <cstdlib>
#include <filesystem> // AzaharFrame kiufix: Calibrate Aim's file (kiuaim2: Check Aim's)
#include <iterator>   // AzaharFrame kiuaim2
#include <fstream>
#include <utility>

#include "common/test_hooks.h"
#include "common/atomic_file.h"
#include "common/file_util.h" // AzaharFrame move
#include "common/logging/log.h"
#include "common/settings.h" // AzaharFrame curve
#include "frame_xr/controls.h"
#include "frame_xr/vis/controller_models.h" // AzaharVR
#include "frame_xr/kiu_first_person.h" // AzaharFrame kiuvr
#include "frame_xr/kiu_powers_live.h" // AzaharFrame kiupowers
#include "frame_xr/kiu_probe.h"     // AzaharFrame kiugyro: Light Gun
#include "frame_xr/kiu_scan.h"      // AzaharFrame kiuguns: IsKidIcarus
#include "frame_xr/kiu_weapon.h"    // AzaharFrame kiuguns: the weapon in hand, the shots
#include "core/frame_weapon_models.h" // AzaharFrame kiuguns
#include "common/frame_test_switches.h" // AzaharFrame kiuguns
#include "frame_xr/test_switches.h" // AzaharFrame kiugyro: AZAHARFRAME_CSTICK_EDGE
#include "frame_xr/vis/see_through.h" // AzaharFrame kiuopacity
#include "frame_xr/immersive.h"
#include "frame_xr/immersive_layout.h" // AzaharFrame immersive2: kGripPress
#include "frame_xr/input/controller_choice.h" // AzaharVR pchelp
#include "frame_xr/input/devices.h"    // AzaharFrame padsui
#include "frame_xr/input/geometry.h"
#include "frame_xr/picker/library.h"
#include "frame_xr/picker/library_loader.h"
#include "frame_xr/picker/logo_loader.h"
#include "frame_xr/picker/picker.h"
#include "frame_xr/session.h"
#include "frame_xr/watchdog.h" // AzaharFrame flatfix
#include "frame_xr/vis/beam.h" // AzaharFrame kiuaim2: Check Aim's target size
#include "input_common/frame_xr.h" // AzaharFrame padsui
#include "common/frame_crash.h" // AzaharFrame crashreport
#include "common/frame_product.h" // AzaharVR
#include "video_core/vr_see_through.h" // AzaharVR pcpt: kBackgroundChromaKey

namespace FrameXr {

namespace {
// AzaharFrame kiuaim2: Check Aim's file for a game: config/custom/<title id>.aim (beside the
// game's settings file). Its "v1" line is the old Calibrate Aim's (an older build reads only its
// first line), kept as it was; the "v2" line is Check Aim's map (input/gyro_aim.h AimMap).
std::string AimFilePath(uint64_t title) {
    return FileUtil::GetUserPath(FileUtil::UserPath::ConfigDir) + "custom/" +
           fmt::format("{:016X}", title) + ".aim";
}

std::string ReadAimFile(uint64_t title) {
    std::ifstream f(AimFilePath(title));
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

Input::AimMap LoadAimMap(uint64_t title) {
    if (title == 0) {
        return {};
    }
    bool old = false, bad = false;
    const Input::AimMap m = Input::AimMapFromFile(ReadAimFile(title), &old, &bad);
    if (m.set) {
        LOG_INFO(Frontend, "xr: Check Aim: this game's: {}", Input::AimMapText(m));
    } else if (bad) {
        LOG_WARNING(Frontend, "xr: Check Aim: this game's map is out of range, not used");
    } else if (old) {
        LOG_INFO(Frontend, "xr: Check Aim: this game's Calibrate Aim (an older build's) is not "
                           "used: Direct Aim needs none");
    }
    return m;
}

void SaveAimMap(uint64_t title, const Input::AimMap& m) {
    if (title == 0) {
        return;
    }
    const std::string path = AimFilePath(title);
    const std::string text = Input::AimFileText(ReadAimFile(title), m);
    if (text.empty()) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        LOG_INFO(Frontend, "xr: Check Aim: reset for this game");
        return;
    }
    if (!Common::WriteFileAtomic(path, text)) {
        LOG_WARNING(Frontend, "xr: Check Aim: could not write {}", path);
        return;
    }
    LOG_INFO(Frontend, "xr: Check Aim: saved for this game: {}",
             m.set ? Input::AimMapText(m) : std::string{"reset (an older build's line kept)"});
}
// AzaharVR: the left stick's D-pad mode (Touch, Vive Focus 3), per game: config/custom/<title
// id>.dpad, "1" for the D-pad (beside Check Aim's file). No file: the Circle Pad.
std::string DpadModePath(uint64_t title) {
    return FileUtil::GetUserPath(FileUtil::UserPath::ConfigDir) + "custom/" +
           fmt::format("{:016X}", title) + ".dpad";
}

bool LoadDpadMode(uint64_t title) {
    if (title == 0) {
        return false;
    }
    std::ifstream f(DpadModePath(title));
    std::string line;
    return std::getline(f, line) && line == "1";
}

void SaveDpadMode(uint64_t title, bool dpad) {
    if (title == 0) {
        return;
    }
    const std::string path = DpadModePath(title);
    if (!dpad) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        return;
    }
    if (!Common::WriteFileAtomic(path, "1\n")) {
        LOG_WARNING(Frontend, "xr: could not write {}", path);
    }
}
} // namespace


namespace {

namespace picker = frame_xr::picker;

// The picker panel: 1.6 m wide (1536 x 1024 texels), 2 m ahead at eye height.
constexpr float kPickerWidth = 1.6f;
constexpr float kPickerHeight = kPickerWidth * 1024.0f / 1536.0f;
// The bottom screen follows the top one (input/screen_rig.h: at size 1, 0.75 m lower, 0.5 m
// nearer, tilted 45 degrees back, as CitraVR). The top screen stays at least 1 m ahead.
namespace Rig = Input::ScreenRig;
constexpr float kNearestTopZ = Rig::kNearestTopZ;
// The pointer dot texture.
constexpr uint32_t kDotSize = 64;
// The in-game menu: the panel this far ahead (nearer than the screens), as wide as the home
// panel looks (1.6 m at 2 m), and a dark quad (alpha kDimAlpha) behind it over the game.
constexpr float kMenuDistance = 1.2f;
constexpr float kMenuNearest = 0.6f;
constexpr float kMenuGrabFarthest = 3.0f; ///< AzaharVR menugrab: the farthest a grip takes the menu
constexpr float kMenuWidthPerMetre = 0.8f;
constexpr uint32_t kDimSize = 16; ///< AzaharVR xrept: >= 16 so VIVE WAVE's 16x16 TQ grid builds
// AzaharFrame controls: the View hold's label, and the grip hint chip (shown once per grab, not
// again within kHintQuietNs; "↕" and "↔" are drawn as arrows by the HUD).
constexpr const char* kStoppingText = "Stopping...";
constexpr const char* kHintNormal = "D-Pad \xE2\x86\x95 Curve   \xE2\x86\x94 Nudge\nStick: Size, Distance";
constexpr const char* kHintSecond = "D-Pad \xE2\x86\x94 Nudge\nStick: Size, Distance"; // AzaharFrame move
// AzaharFrame kiu: Render Margin was Wider View (Immersive::Names::kRenderMargin; keep in step).
constexpr const char* kHintImmersive =
    "D-Pad \xE2\x86\x95 Render Margin   \xE2\x86\x94 Offset\nStick: Size, Distance";
// AzaharFrame fovaxis: with Field of View, up and down are 3D Depth (Immersive::Names::kDepth3d).
constexpr const char* kHintImmersiveDepth =
    "D-Pad \xE2\x86\x95 3D Depth   \xE2\x86\x94 Offset\nStick: Size, Distance";
constexpr int64_t kHintQuietNs = 10'000'000'000;
constexpr uint8_t kDimAlpha = 150;
// AzaharVR pcpt: no dim round the menu over Chroma Key's colour on PC: Virtual Desktop and ALVR
// key that colour on the headset, and a dimmed key (alpha kDimAlpha black over it) no longer
// matched, so the room gave way to a dark rectangle whenever the menu was open.
bool DimOverBackground() {
    return !(Common::FrameProduct::kPc && Settings::values.vr_background.GetValue() ==
                                              VideoCore::SeeThrough::kBackgroundChromaKey);
}
constexpr XrTime kMenuHoldNs = 1'000'000'000;
constexpr XrTime kStopHoldNs = 1'500'000'000;
constexpr float kStickPage = 0.6f;

Input::Posef ToInput(const XrPosef& p) {
    return {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
            {p.position.x, p.position.y, p.position.z}};
}

XrPosef ToXr(const Input::Posef& p) {
    return {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
            {p.position.x, p.position.y, p.position.z}};
}

XrPosef BottomFromTop(const XrPosef& top, float scale) {
    return ToXr(Rig::BottomFromTop(ToInput(top), scale));
}

// AzaharFrame move: Detach Screens. The placement's slots (input/screen_rig.h Slots), and the
// per-game file in the user directory.
constexpr const char* kScreenPlacementFile = "screen-placement.txt";
constexpr const char* kSidePanelFile = "side-panel.txt"; // AzaharVR sidepanel

Rig::Slots SlotsOf(const ScreenPlacement& p) {
    Rig::Slots s;
    s.main = ToInput(p.top_pose);
    s.main_scale = p.top_scale;
    s.second_free = p.second_free;
    s.second = ToInput(p.second_pose);
    s.second_scale = p.second_scale;
    return s;
}

void PutSlots(ScreenPlacement& p, const Rig::Slots& s) {
    p.top_pose = ToXr(s.main);
    p.top_scale = s.main_scale;
    p.top_size = NormalTopSize(s.main_scale);
    p.second_free = s.second_free;
    p.second_pose = ToXr(s.second);
    p.second_scale = s.second_scale;
}

uint32_t DetachMode() {
    return Rig::ClampDetach(Settings::values.vr_move_screens.GetValue());
}

void LogSlots(const char* what, const Rig::Slots& s) {
    LOG_INFO(Frontend, "xr: screens {}: main at {:.2f}, {:.2f}, {:.2f} size {:.2f}; second {}", what,
             s.main.position.x, s.main.position.y, s.main.position.z, s.main_scale,
             s.second_free ? fmt::format("at {:.2f}, {:.2f}, {:.2f} size {:.2f}",
                                         s.second.position.x, s.second.position.y,
                                         s.second.position.z, s.second_scale)
                           : std::string("linked"));
}

// A white dot with a dark rim, premultiplied alpha, sRGB values.
std::vector<uint8_t> MakeDot() {
    std::vector<uint8_t> px(kDotSize * kDotSize * 4);
    const float c = (kDotSize - 1) / 2.0f;
    const float r = kDotSize / 2.0f - 1.0f;
    for (uint32_t y = 0; y < kDotSize; y++) {
        for (uint32_t x = 0; x < kDotSize; x++) {
            const float d = std::hypot(x - c, y - c);
            const float alpha = std::clamp(r - d, 0.0f, 1.0f);
            const float white = std::clamp(r * 0.72f - d, 0.0f, 1.0f);
            const float v = white * 255.0f + (1.0f - white) * 40.0f;
            uint8_t* p = &px[(y * kDotSize + x) * 4];
            p[0] = p[1] = p[2] = static_cast<uint8_t>(v * alpha);
            p[3] = static_cast<uint8_t>(alpha * 255.0f);
        }
    }
    return px;
}

// AzaharFrame padsui: the ring that fills while Left and Right Click are held (the mouse's mode
// switch): kRingFrames pictures side by side, the n-th filled (n + 1) / kRingFrames of the way
// round from the top, clockwise; premultiplied, as the dot.
constexpr uint32_t kRingSize = 64;
constexpr uint32_t kRingFrames = 16;

std::vector<uint8_t> MakeRingAtlas() {
    const uint32_t w = kRingSize * kRingFrames;
    std::vector<uint8_t> px(w * kRingSize * 4, 0);
    const float c = (kRingSize - 1) / 2.0f;
    const float outer = kRingSize / 2.0f - 2.0f, inner = outer - 7.0f;
    for (uint32_t f = 0; f < kRingFrames; f++) {
        const float fill = static_cast<float>(f + 1) / static_cast<float>(kRingFrames);
        for (uint32_t y = 0; y < kRingSize; y++) {
            for (uint32_t x = 0; x < kRingSize; x++) {
                const float dx = x - c, dy = y - c;
                const float d = std::hypot(dx, dy);
                const float a = std::clamp(outer - d, 0.0f, 1.0f) * std::clamp(d - inner, 0.0f, 1.0f);
                if (a <= 0.0f) {
                    continue;
                }
                // 0 at the top, growing clockwise.
                float turn = std::atan2(dx, -dy) / 6.2831853f;
                if (turn < 0.0f) {
                    turn += 1.0f;
                }
                const bool done = turn <= fill;
                // Done: Material's primary on dark (#A8C7FA); to go: a faint white track.
                const float alpha = a * (done ? 1.0f : 0.35f);
                const float r = done ? 168.0f : 255.0f, g = done ? 199.0f : 255.0f,
                            b = done ? 250.0f : 255.0f;
                uint8_t* p = &px[(y * w + f * kRingSize + x) * 4];
                p[0] = static_cast<uint8_t>(r * alpha);
                p[1] = static_cast<uint8_t>(g * alpha);
                p[2] = static_cast<uint8_t>(b * alpha);
                p[3] = static_cast<uint8_t>(alpha * 255.0f);
            }
        }
    }
    return px;
}

} // namespace

VrUi::VrUi() = default;
VrUi::~VrUi() = default;

void VrUi::Init() {
    library = std::make_shared<picker::Library>(picker::ReadMetadataWithLoader,
                                                picker::DefaultIconCacheDir());
    picker = std::make_unique<picker::Picker>(library);
    { // AzaharFrame: the "Azahar for Frame" lockup for the picker's header (text when missing).
        std::vector<uint8_t> logo;
        int logo_w = 0, logo_h = 0;
        const std::string logo_path = picker::FindArtFile("logo.png");
        if (!logo_path.empty() && picker::LoadPngFile(logo_path, logo, logo_w, logo_h)) {
            picker->SetLogo(logo, logo_w, logo_h);
        } else {
            LOG_WARNING(Frontend, "xr: art/logo.png not found, the picker shows the name as text");
        }
    }
}

bool VrUi::Create(Runtime& rt) {
    menu_shown = false;
    flat_menu_shown = false; // AzaharFrame flat4: a Flat menu open before VR closes with it
    flat_vr_hold.Reset();    // AzaharFrame flat: back in Flat, Menu counts once it was let go
    picker_shown = false;
    if (bridge_live) {
        bridge.Release(); // AzaharFrame flat: nothing flat held stays held into VR
    }
    bridge_live = false;
    chord_down = false;
    SwallowHeld(); // the buttons of the chord that made this session are still held
    mode_latch.Arm();
    // AzaharVR foveation: the eye gaze action, when its extension is on and the gaze is wanted.
    actions.gaze_wanted = rt.HasExtension("XR_EXT_eye_gaze_interaction");
    {
        const char* g = std::getenv("AZAHARFRAME_XR_FOVEATION_GAZE");
        const bool gaze_allowed = !(g && g[0] == '0');
        VideoCore::Gaze::g_available.store(
            gaze_allowed && (rt.HasExtension("XR_EXT_eye_gaze_interaction") ||
                             rt.HasExtension("XR_META_foveation_eye_tracked")),
            std::memory_order_relaxed);
    }
    actions_ok = actions.Create(rt.instance, rt.HasExtension(Input::Actions::kFrameControllerExtension),
                                rt.HasExtension("XR_HTC_vive_focus3_controller_interaction"),
                                rt.HasExtension(XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME)); // AzaharVR
    cylinder_ok = rt.HasExtension(XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME); // AzaharFrame curve
    if (actions_ok) {
        actions_ok = actions.Attach(rt.session);
    }
    if (!actions_ok) {
        LOG_ERROR(Frontend, "xr: controller actions unavailable; no VR input");
    }
    if (rt.HasExtension(XR_EXT_HAND_TRACKING_EXTENSION_NAME)) { // AzaharFrame kiu140
        hand_joints.Create(rt.instance, rt.system, rt.session,
                           rt.HasExtension(XR_EXT_HAND_TRACKING_DATA_SOURCE_EXTENSION_NAME),
                           rt.HasExtension(XR_EXT_HAND_JOINTS_MOTION_RANGE_EXTENSION_NAME));
    }

    uploader.Init(rt.vulkan->Device(), rt.vulkan->PhysicalDevice(), rt.vulkan->QueueFamily(),
                  rt.queue_lock);
    if (uploader.CreateChain(rt.session, rt.swapchain_format, kDotSize, kDotSize, cursor_chain)) {
        const auto dot = MakeDot();
        uploader.Upload(cursor_chain, dot.data());
    }

    // AzaharFrame padsui: the mouse's mode-switch ring.
    if (uploader.CreateChain(rt.session, rt.swapchain_format, kRingSize * kRingFrames, kRingSize,
                             ring_chain)) {
        const auto ring = MakeRingAtlas();
        uploader.Upload(ring_chain, ring.data());
    }
    visuals.SetMousePointer(&mouse_pointer);

    if (uploader.CreateChain(rt.session, rt.swapchain_format, kDimSize, kDimSize, dim_chain)) {
        std::vector<uint8_t> dim(kDimSize * kDimSize * 4, 0); // premultiplied black
        for (std::size_t i = 3; i < dim.size(); i += 4) {
            dim[i] = kDimAlpha;
        }
        uploader.Upload(dim_chain, dim.data());
    }
    visuals.Create(rt); // AzaharFrame vrvis
    tab_menu.Create(rt); // AzaharFrame tabmenu
    swkbd.Create();      // AzaharFrame kbd
    swkbd_shown = false;
    return true;
}

void VrUi::DestroyXr() {
    visuals.DestroyXr(); // AzaharFrame vrvis
    tab_menu.DestroyXr(); // AzaharFrame tabmenu
    swkbd.DestroyXr();    // AzaharFrame kbd: an open keyboard goes back to Azahar's dialog
    if (swkbd_shown) {
        Immersive::SetMenuOpen(false);
        swkbd_shown = false;
    }
    if (bridge_live) {
        bridge.Release();
        bridge_live = false;
    }
    if (menu_shown) {
        mirror.SetPlacement(home_place);
        Immersive::SetMenuOpen(false);
        menu_shown = false;
    }
    mirror.Destroy(uploader);
    keyboard.Destroy(uploader); // AzaharFrame keyboard
    uploader.DestroyChain(dim_chain);
    uploader.DestroyChain(picker_chain);
    uploader.DestroyChain(cursor_chain);
    uploader.DestroyChain(ring_chain); // AzaharFrame padsui
    mouse_pointer.Reset();
    InputCommon::FrameXr::SetVrMouseOwned(false);
    uploader.Shutdown();
    hand_joints.Destroy(); // AzaharFrame kiu140: before the session goes
    actions.Destroy();
    actions_ok = false;
    rumble_active = false;
    rumble_last_ns = 0;
    picker_shown = false;
    chord_down = false;
    SwallowHeld(); // flat starts with the chord still held
    mode_latch.Arm(); // and its gamepad may first report the chord up, then held again
}

void VrUi::Destroy() {
    DestroyXr();
    picker.reset();
    library.reset();
}

void VrUi::SetFlatInput(FlatInputSource source) {
    std::scoped_lock lock{flat_mutex};
    flat_input = std::move(source);
}

// AzaharFrame mouse: the config is written half a second later (citra_qt's vr_setting_changed).
void VrUi::SaveVrSettingSoon() {
    std::scoped_lock lock{hooks_mutex};
    if (hooks.vr_setting_changed) {
        hooks.vr_setting_changed();
    }
}

void VrUi::NotifyVr(bool vr) {
    std::scoped_lock lock{hooks_mutex};
    if (hooks.vr_changed) {
        hooks.vr_changed(vr);
    }
}

// AzaharFrame padsui: the mouse, once a frame: its frame from the hub (the game gets its buttons
// and, in Bottom Screen mode, its touch through the bridge); the toast when the chord switched
// the mode; Open Menu; in Pointer mode its ray in place of the right controller's.
void VrUi::MouseTick(const FrameInfo& info, Input::InputFrame& in, bool have_input) {
    mouse_frame = Input::Devices::Hub().PollMouse(info.display_time);
    if (mouse_frame.present && !Settings::values.vr_hint_mouse_shown.GetValue()) {
        // AzaharFrame mouse: once per install, the first mouse found.
        Settings::values.vr_hint_mouse_shown.SetValue(true);
        ShowToastText(Input::kMouseHint, ToastTime::Long); // AzaharFrame ui3: once
        SaveVrSettingSoon();
    }
    // The window gets the mouse's clicks too: it leaves them alone while we read the mouse.
    InputCommon::FrameXr::SetVrMouseOwned(mouse_frame.present);
    const bool pointer_mode = mouse_frame.mode == Input::MouseMode::Pointer;
    if (mouse_frame.switch_mode) {
        LOG_INFO(Frontend, "xr: mouse: Left and Right Click held: Mouse Mode {}",
                 pointer_mode ? "Pointer" : "Bottom Screen or Trackball");
        ShowToastText(Input::MouseModeToast(mouse_frame.mode));
        if (bridge_live) {
            bridge.Release(); // no touch carries over into the other mode
            bridge_live = false;
        }
    }
    if (mouse_frame.open_menu && game_running) {
        std::scoped_lock lock{hooks_mutex};
        if (hooks.toggle_menu) {
            LOG_INFO(Frontend, "xr: mouse: Open Menu");
            hooks.toggle_menu();
        }
    }
    const ViewPose view = LatestViewPose();
    // The hand whose slot the ray takes: one with no controller awake if there is one, so a
    // controller in the other hand keeps its own ray (Input::MousePointerHand).
    const std::size_t slot = static_cast<std::size_t>(Input::MousePointerHand(in));
    const auto ray = mouse_pointer.Update(mouse_frame, pointer_mode, in.hand[slot],
                                          ToInput(view.head), view.valid, info.display_time);
    if (ray.took) {
        LOG_INFO(Frontend, "xr: mouse: the pointer has the right hand's ray");
    } else if (ray.gave_back) {
        LOG_INFO(Frontend, "xr: mouse: the right controller has its ray back");
    }
    if (ray.active && have_input) {
        // The wheel scrolls the menu's lists (as a stick); in a game it is the game's.
        const bool lists = menu_shown || !game_running;
        const auto& held = mouse_frame.held;
        const float wheel =
            !lists ? 0.0f
            : held[static_cast<std::size_t>(Input::MouseInput::WheelUp)]   ? 1.0f
            : held[static_cast<std::size_t>(Input::MouseInput::WheelDown)] ? -1.0f
                                                                           : 0.0f;
        Input::ApplyMousePointer(in, static_cast<int>(slot), ray.aim, mouse_frame.Touch(), wheel);
    }
    mouse_mark_valid = false; // set again by whoever draws the cursor this frame
}

// AzaharFrame keys: the keyboard, once a frame: its frame from the hub (the game gets its 3DS
// buttons and sticks through the bridge), and Open Menu. While the game's keyboard is open the
// keys type into it (swkbd_panel.cpp) and reach neither the game nor Open Menu (Esc is its
// cancel there).
void VrUi::KeyboardTick(const FrameInfo& info) {
    const bool typing = swkbd_shown || GameKeyboardReadsKeyboards();
    keyboard_frame = Input::Devices::Hub().PollKeyboard(info.display_time, typing);
    if (keyboard_frame.open_menu && game_running) {
        std::scoped_lock lock{hooks_mutex};
        if (hooks.toggle_menu) {
            LOG_INFO(Frontend, "xr: keyboard: Open Menu");
            hooks.toggle_menu();
        }
    }
}

// AzaharFrame padsui: Left and Right Click held: the ring fills round the cursor (or, with none
// drawn, in front of you).
void VrUi::AddMouseRing(const FrameInfo& info, std::vector<Quad>& layers) {
    if (mouse_frame.chord <= 0.0f || !ring_chain.has_image || !info.should_render) {
        return;
    }
    XrPosef pose{};
    float size = 0.0f;
    if (mouse_mark_valid) {
        pose = mouse_mark;
        size = mouse_mark_size * 3.0f;
    } else if (Vis::Visuals::Mark mark = visuals.MouseDot(); mark.shown) {
        pose = mark.pose;
        size = mark.size_m * 3.0f;
    } else {
        const ViewPose view = LatestViewPose();
        if (!view.valid) {
            return;
        }
        const Input::Posef head = ToInput(view.head);
        const Input::Vec3f at = Input::Transform(head, {0.0f, 0.0f, -1.0f});
        pose = ToXr(Input::Posef{head.orientation, at});
        size = 0.05f;
    }
    const uint32_t frame = std::min<uint32_t>(
        kRingFrames - 1, static_cast<uint32_t>(mouse_frame.chord * static_cast<float>(kRingFrames)));
    Quad q;
    q.swapchain = ring_chain.handle;
    q.image_rect = {{static_cast<int32_t>(frame * kRingSize), 0},
                    {static_cast<int32_t>(kRingSize), static_cast<int32_t>(kRingSize)}};
    q.pose = pose;
    q.size = {size, size};
    q.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    layers.push_back(q);
}

void VrUi::SwallowHeld() {
    swallow = {true, true, true, true, true, true, {true, true}, {true, true}, {true, true}};
}

bool VrUi::ModeChord(const Input::InputFrame& in) {
    const bool all = in.hand[0].bumper && in.hand[1].bumper && in.view && in.menu;
    const bool edge = all && !chord_down;
    chord_down = all;
    return edge;
}

void VrUi::RequestToggleVr(const char* where) {
    mode_latch.Arm(); // once per chord, whatever the input says until it is let go
    std::scoped_lock lock{hooks_mutex};
    if (hooks.toggle_vr) {
        LOG_INFO(Frontend, "xr: both bumpers + View + Menu ({}): switching VR / flat", where);
        hooks.toggle_vr();
    }
}

void VrUi::RequestFastForward(const Input::PanelCommands& cmd, const char* where) {
    if (!cmd.toggle_fast_forward) {
        return;
    }
    std::scoped_lock lock{hooks_mutex};
    if (hooks.toggle_fast_forward) {
        LOG_INFO(Frontend, "xr: {}: {}: fast forward on / off", where, // AzaharVR pchelp
                 Input::ChordLogName(bridge.pc().scheme(), 1, true));
        hooks.toggle_fast_forward();
    }
}

void VrUi::RequestQuick(const Input::PanelCommands& cmd, const char* where) {
    if (!cmd.quick_save && !cmd.quick_load) {
        return;
    }
    std::scoped_lock lock{hooks_mutex};
    auto& hook = cmd.quick_save ? hooks.quick_save : hooks.quick_load;
    if (hook) {
        LOG_INFO(Frontend, "xr: {}: {}: Quick {}", where, // AzaharVR pchelp
                 Input::ChordLogName(bridge.pc().scheme(), cmd.quick_save ? 1 : 0, false),
                 cmd.quick_save ? "Save" : "Load");
        hook();
    }
}

void VrUi::FlatFrame(int64_t now_ns) {
    Input::InputFrame in;
    bool have = false;
    {
        Watchdog::FlatPhase("reading the gamepad"); // AzaharFrame flatfix
        std::scoped_lock lock{flat_mutex};
        have = flat_input && flat_input(in);
    }
    Watchdog::FlatPhase("the gamepad's controls"); // AzaharFrame flatfix
    in.time_ns = now_ns;
    if (have) {
        // AzaharFrame flat: counted before the latch, for the summary line (the input arrives).
        const auto& p = flat_prev;
        bool same = in.a == p.a && in.b == p.b && in.x == p.x && in.y == p.y &&
                    in.menu == p.menu && in.view == p.view && in.dpad_up == p.dpad_up &&
                    in.dpad_down == p.dpad_down && in.dpad_left == p.dpad_left &&
                    in.dpad_right == p.dpad_right;
        for (int h = 0; h < Input::kNumHands && same; h++) {
            const auto& a = in.hand[h];
            const auto& b = p.hand[h];
            same = a.bumper == b.bumper && a.stick_click == b.stick_click &&
                   a.stick.x == b.stick.x && a.stick.y == b.stick.y && a.trigger == b.trigger;
        }
        if (!same) {
            flat_changes++;
        }
        flat_prev = in;
        mode_latch.Filter(in);
    }
    if (have != flat_had_input) {
        flat_had_input = have;
        LOG_INFO(Frontend, "xr: flat: {}", have ? "gamepad input" : "no gamepad");
    }
    // AzaharFrame flat: Menu held 3 s asks "Switch to VR?" (game list, game, Flat menu; in a
    // game the mapper's 1 s hold opens the Flat menu first, which leaves Fullscreen). In the
    // Flat menu a 1-3 s press closes it on release. Never a switch without the question.
    if (have) {
        const bool chord_part = in.hand[0].bumper || in.hand[1].bumper || in.view;
        const bool in_flat_menu = game_running && menu_open;
        switch (flat_vr_hold.Update(in.menu, chord_part, in_flat_menu, flat_prompt, now_ns)) {
        case Input::FlatVrHold::Event::AskVr: {
            flat_prompt = true;
            prompt_a_down = in.a; // held from before: no answer
            prompt_b_down = in.b;
            std::scoped_lock lock{hooks_mutex};
            if (hooks.flat_vr_prompt) {
                const bool from_game = game_running && !flat_vr_hold.StartedInFlatMenu();
                LOG_INFO(Frontend, "xr: flat: Menu held 3 s: asking Switch to VR?{}",
                         from_game ? " (No: back to the game)" : "");
                hooks.flat_vr_prompt(from_game ? FlatVrPrompt::OpenFromGame
                                               : FlatVrPrompt::Open);
            }
            break;
        }
        case Input::FlatVrHold::Event::CloseFlatMenu: {
            std::scoped_lock lock{hooks_mutex};
            if (hooks.toggle_menu) {
                LOG_INFO(Frontend, "xr: flat: Menu held 1 s in the Flat menu and let go: closing it");
                hooks.toggle_menu();
            }
            break;
        }
        case Input::FlatVrHold::Event::None:
            break;
        }
    }
    if (flat_prompt) {
        // AzaharFrame flat: the question takes the controller: the game and the game list see
        // nothing (the Flat menu holds the game paused under it).
        if (bridge_live) {
            bridge.Release();
            bridge_live = false;
        }
        flat_list_nav.Reset();
        if (have) {
            FlatPromptFrame(in);
        }
        return;
    }
    if (!have || !game_running) {
        Input::Devices::Hub().SetFlatDriver(-1); // AzaharFrame qtfit
        if (bridge_live) {
            bridge.Release();
            bridge_live = false;
        }
        if (have && ModeChord(in)) {
            RequestToggleVr("flat, no game");
        }
        if (!have) {
            chord_down = false;
        }
        // AzaharFrame gamelist: the game list with the D-pad, the left stick and A's double tap,
        // as on VR's window (there is no beam: one A does nothing here).
        if (have && !game_running) {
            Watchdog::FlatPhase("the game list"); // AzaharFrame flatfix
            const Input::ListNav::Result list =
                flat_list_nav.Update(mirror.Enabled() && mirror.ListNavEnabled(), in.dpad_up,
                                     in.dpad_down, in.hand[0].stick.y, in.a, now_ns);
            if (list.step != 0) {
                HomePanelEvent e{HomePanelEvent::Type::ListStep};
                e.step = list.step;
                mirror.Send(e);
            }
            if (list.activate) {
                mirror.Send({HomePanelEvent::Type::ListStart});
            }
        } else {
            flat_list_nav.Reset();
        }
        return;
    }
    flat_list_nav.Reset(); // AzaharFrame gamelist: a game runs; buttons held now are no press
    // AzaharFrame flat4: the Flat menu, Azahar's window over the paused game (Menu held 1 s).
    if (menu_open) {
        FlatMenuFrame(in, now_ns);
        return;
    }
    if (flat_menu_shown) {
        // Closed: what is still held stays away from the game until let go, as after VR's menu.
        flat_menu_shown = false;
        swallow = {in.a,
                   in.b,
                   in.x,
                   in.y,
                   in.menu,
                   in.view,
                   {in.hand[0].AnyTrigger() > 0.40f, in.hand[1].AnyTrigger() > 0.40f},
                   {in.hand[0].grip > 0.40f, in.hand[1].grip > 0.40f},
                   {in.hand[0].bumper, in.hand[1].bumper}};
        LOG_INFO(Frontend, "xr: flat: Flat menu closed, the game gets the buttons again");
        Input::Devices::Hub().Release(); // AzaharFrame qtfit: the other pads' held buttons too
    }
    for (auto& hand : in.hand) {
        // Flat has no aim: a default ray and no screens to hit (below), so the triggers are
        // ZL and ZR and the grips grab nothing. Active, or the mapper ignores the triggers.
        hand.active = true;
        hand.aim = {};
    }
    FilterAfterMenu(in);
    Input::PanelGeometry panels;
    panels.top.visible = false;
    panels.bottom.visible = false;
    panels.bottom_toggle_enabled = false; // the stick clicks lay out the window instead
    panels.grip_dpad_cycles_layout = true; // AzaharFrame layout: grip + D-pad left or right
    {
        const ViewPose view = LatestViewPose(); // the head drives Motion Controls: Headset
        in.head_active = view.valid;
        in.head = ToInput(view.head);
    }
    Watchdog::FlatPhase("the game's controls"); // AzaharFrame flatfix
    bridge.pc().SetScheme(Input::ControllerScheme::Frame); // AzaharVR: gamepads, not a scheme
    // AzaharFrame qtfit: every pad but the Frame's own controllers plays through its own mapping
    // (Configure > Controls > Gamepads, Edit Controls), as in VR. When one of them drives Flat,
    // its frame keeps only Flat's gestures (Menu: Start, or held the Flat menu; View; the stick
    // clicks: the window's layout) and the hub has the rest; nothing is told apart from it.
    // When the Frame's controllers drive, the other pads are told apart from them, as in VR.
    Input::InputFrame game_in = in;
    Input::InputFrame no_frame;
    const Input::InputFrame* tell_apart = &in;
    if (!in.flat_pad_is_frame) {
        game_in.a = game_in.b = game_in.x = game_in.y = false;
        game_in.dpad_up = game_in.dpad_down = game_in.dpad_left = game_in.dpad_right = false;
        for (auto& hand : game_in.hand) {
            hand.bumper = false;
            hand.stick = {};
            hand.trigger = 0.0f;
            hand.grip = 0.0f;
        }
        no_frame.time_ns = in.time_ns;
        tell_apart = &no_frame;
    }
    Input::Devices::Hub().SetFlatDriver(in.flat_pad_is_frame ? -1 : in.flat_pad);
    const Input::MapperOutput& out = bridge.Process(game_in, panels, tell_apart);
    bridge_live = true;
    LogFlatGameButtons(out.controls);
    const auto& cmd = out.commands;
    if (cmd.toggle_vr) {
        RequestToggleVr("flat");
    }
    RequestQuick(cmd, "flat"); // AzaharFrame vrqol
    RequestFastForward(cmd, "flat");
    // AzaharFrame flat3: the stick clicks change the window's screen layout, as they change the
    // screens in VR (swap, hide the other one, reset).
    const auto flat_screens = [this](bool fired, FlatScreens what, const char* name) {
        if (!fired) {
            return;
        }
        std::scoped_lock lock{hooks_mutex};
        if (hooks.flat_screens) {
            LOG_INFO(Frontend, "xr: flat: {}", name);
            hooks.flat_screens(what);
        }
    };
    flat_screens(cmd.swap_screens, FlatScreens::Swap, "right stick click: Swap Screens");
    flat_screens(cmd.reset_panels, FlatScreens::Reset, "right stick click held: flat layout");
    flat_screens(cmd.toggle_other_screen, FlatScreens::ToggleOther,
                 "left stick click: Single Screen on / off");
    // AzaharFrame layout: left stick click held, or a grip + D-pad right (next) or left.
    flat_screens(cmd.cycle_layout > 0, FlatScreens::CycleLayout, "next layout");
    flat_screens(cmd.cycle_layout < 0, FlatScreens::PreviousLayout, "previous layout");
    if (cmd.menu_toggle) {
        std::scoped_lock lock{hooks_mutex};
        if (hooks.toggle_menu) {
            LOG_INFO(Frontend, "xr: flat: Menu held, opening the Flat menu");
            hooks.toggle_menu();
        }
    }
    if (cmd.stop_game) {
        std::scoped_lock lock{hooks_mutex};
        if (hooks.stop_game) {
            LOG_INFO(Frontend, "xr: flat: View held, stopping the game");
            hooks.stop_game();
        }
    }
}

std::string VrUi::TakeFlatInputSummary() { // AzaharFrame flat
    const uint32_t changes = std::exchange(flat_changes, 0);
    if (!flat_had_input) {
        return "no gamepad";
    }
    return fmt::format("gamepad, {} changes{}", changes,
                       mode_latch.latched() ? ", chord buttons held back" : "");
}

// AzaharFrame flat4: the Flat menu. The game sees no button; Menu held 1 s again and let go
// closes the menu (and the game continues; held on to 3 s it asks "Switch to VR?" instead), B goes back (closes a menu or dialog that is open, else the Flat
// menu), View held stops the game, the four-button chord switches to VR.
void VrUi::FlatMenuFrame(const Input::InputFrame& in, int64_t now_ns) {
    if (!flat_menu_shown) {
        flat_menu_shown = true;
        if (bridge_live) {
            bridge.Release(); // nothing stays held for the game while the menu shows
            bridge_live = false;
        }
        view_hold = {};
        flat_back_down = in.b; // a B held from before is no press
        LOG_INFO(Frontend, "xr: flat: Flat menu shown, the game gets no buttons");
    }
    if (Input::Devices::Hub().Listening()) {
        // AzaharFrame qtfit: the Gamepads page waits for a press: B and View are its, not Back
        // (which would close Configure) or the stop hold
        flat_back_down = in.b;
        view_hold = {};
        return;
    }
    if (ModeChord(in)) {
        RequestToggleVr("Flat menu");
    }
    const bool bumper = in.hand[0].bumper || in.hand[1].bumper;
    // Menu here (closing on release after 1 s, or the 3 s question) is FlatFrame's flat_vr_hold.
    if (in.view && (bumper || in.menu)) {
        view_hold.armed = false;
        view_hold.down = false;
    }
    if (view_hold.Update(in.view, now_ns, kStopHoldNs)) {
        std::scoped_lock lock{hooks_mutex};
        if (hooks.stop_game) {
            LOG_INFO(Frontend, "xr: flat: View held in the Flat menu, stopping the game");
            hooks.stop_game();
        }
    }
    const bool back = in.b && !flat_back_down;
    flat_back_down = in.b;
    if (back) {
        std::scoped_lock lock{hooks_mutex};
        if (hooks.menu_back) {
            LOG_INFO(Frontend, "xr: flat: B in the Flat menu");
            hooks.menu_back();
        }
    }
}

// AzaharFrame flat: while "Switch to VR?" shows, A answers Yes and B No (the Qt side closes the
// question and calls SetFlatVrPrompt(false)). A button held when it opened is no answer.
void VrUi::FlatPromptFrame(const Input::InputFrame& in) {
    const bool yes = in.a && !prompt_a_down;
    const bool no = in.b && !prompt_b_down;
    prompt_a_down = in.a;
    prompt_b_down = in.b;
    if (!yes && !no) {
        return;
    }
    std::scoped_lock lock{hooks_mutex};
    if (hooks.flat_vr_prompt) {
        LOG_INFO(Frontend, "xr: flat: Switch to VR? {}", yes ? "A: Yes" : "B: No");
        hooks.flat_vr_prompt(yes ? FlatVrPrompt::Yes : FlatVrPrompt::No);
    }
}

void VrUi::SetFlatVrPrompt(bool open) {
    flat_prompt = open;
}

// Test driver (with AZAHARFRAME_TEST_FLAT_PAD, citra_qt/frame_mode.cpp): what the game is sent
// in flat, one line per change, so a mock run can check what reaches it.
void VrUi::LogFlatGameButtons(const Input::ControlState& controls) {
    static const bool enabled = Common::TestHookEnv("AZAHARFRAME_TEST_FLAT_PAD") != nullptr;
    if (!enabled) {
        return;
    }
    static constexpr std::array<const char*, Input::kNumControls> kNames{
        "A",  "B",  "X",    "Y",      "Up",  "Down",   "Left",        "Right",       "GripL",
        "GripR", "ZL", "ZR", "L", "R", "Start", "Select", "StickClickL", "StickClickR"};
    for (int i = 0; i < Input::kNumControls; i++) {
        const bool now = controls.buttons[static_cast<std::size_t>(i)];
        if (now != flat_sent[static_cast<std::size_t>(i)]) {
            flat_sent[static_cast<std::size_t>(i)] = now;
            LOG_INFO(Frontend, "xr test: flat: the game sees {} {}", kNames[i], now ? "down" : "up");
        }
    }
}

void VrUi::SetFrontendHooks(FrontendHooks new_hooks) {
    visuals.SetStatsChanged(new_hooks.show_stats_changed); // AzaharFrame vrvis
    std::scoped_lock lock{hooks_mutex};
    hooks = std::move(new_hooks);
}

void VrUi::SetGameRunning(bool running) {
    game_running = running;
    launch_pending = false;
}

void VrUi::SetHomePanel(std::function<void(const HomePanelEvent&)> on_event) {
    mirror.SetHandler(std::move(on_event));
}

void VrUi::SetHomePanelImage(std::shared_ptr<const HomePanelImage> image) {
    mirror.SetImage(std::move(image));
}

void VrUi::SetInGameMenu(bool open) {
    if (!open) {
        menu_window = false; // the next one opens on the menu
    }
    menu_open = open;
}

void VrUi::SetInGameMenuWindow(bool window) {
    menu_window = window;
}

void VrUi::SetInGameMenuInfo(const std::string& title, const std::vector<MenuSaveSlot>& slots,
                             bool per_game) {
    tab_menu.SetInfo(title, slots, per_game);
}

bool VrUi::Hold::Update(bool pressed, XrTime now, XrTime need) {
    if (!pressed) {
        armed = true;
        down = false;
        return false;
    }
    if (!armed) {
        return false;
    }
    if (!down) {
        down = true;
        since = now;
        fired = false;
    }
    if (!fired && now - since >= need) {
        fired = true;
        return true;
    }
    return false;
}

void VrUi::EnterMenu() {
    check_flow.Stop(); // AzaharFrame kiuaim2: Check Aim stops where it is (nothing saved)
    if (bridge_live) {
        bridge.Release(); // the game sees nothing held while the menu shows
        bridge_live = false;
    }
    home_place = mirror.GetPlacement();
    mirror.Hide();
    keyboard.Hide(); // AzaharFrame keyboard
    // In front of the head (level), nearer than the game screens.
    const ViewPose view = LatestViewPose();
    const Input::Vec3f head = view.valid ? ToInput(view.head).position : Input::Vec3f{0, 0, 0};
    Input::Vec3f forward = view.valid ? Input::Rotate(ToInput(view.head).orientation, {0, 0, -1})
                                      : Input::Vec3f{0, 0, -1};
    forward.y = 0.0f;
    forward = Input::Length(forward) > 1e-3f ? Input::Normalized(forward) : Input::Vec3f{0, 0, -1};
    const ScreenPlacement place = DrawnScreenPlacement();
    const float top = Input::Length(ToInput(place.top_pose).position - head);
    const float bottom = Input::Length(ToInput(place.bottom_pose).position - head);
    const float d =
        std::clamp(std::min({kMenuDistance, top - 0.2f, bottom - 0.2f}), kMenuNearest, kMenuDistance);
    const Input::Vec3f at = head + forward * d;
    const Input::Posef pose{Input::FaceViewer(at, head, {0, 1, 0}), at};
    mirror.Place(ToXr(pose), kMenuWidthPerMetre * d);
    tab_menu.Open(ToXr(pose), kMenuWidthPerMetre * d, visuals.MenuStats()); // AzaharFrame tabmenu
    if (std::exchange(menu_on_settings, false)) {
        tab_menu.ShowSettings();
    }
    menu_hold = {}; // Menu is still held from opening: a new hold closes the menu
    view_hold = {};
    menu_grab_hand = -1; // AzaharVR menugrab
    menu_grip_was = {true, true};
    Immersive::SetMenuOpen(true);
    menu_shown = true;
    LOG_INFO(Frontend, "xr: in-game menu shown {:.2f} m ahead", d);
}

void VrUi::LeaveMenu(const Input::InputFrame& in) {
    CancelMenuKeyboard(); // AzaharFrame ui2: a keyboard over the menu (a cheat's) goes with it
    tab_menu.Close(); // AzaharFrame tabmenu
    EndMoveScreens(false); // AzaharVR: the game goes on
    mirror.Hide();
    keyboard.Hide(); // AzaharFrame keyboard
    mirror.SetPlacement(home_place);
    Immersive::SetMenuOpen(false);
    menu_shown = false;
    swallow = {in.a,
               in.b,
               in.x,
               in.y,
               in.menu,
               in.view,
               {in.hand[0].AnyTrigger() > 0.40f, in.hand[1].AnyTrigger() > 0.40f},
               {in.hand[0].grip > 0.40f, in.hand[1].grip > 0.40f},
               {in.hand[0].bumper, in.hand[1].bumper}};
    LOG_INFO(Frontend, "xr: in-game menu hidden");
}

// AzaharFrame kbd: the game's keyboard shows in front of the head as the in-game menu does, with
// the screens out of immersive mode (Immersive::SetMenuOpen) until it closes.
void VrUi::EnterSwkbd() {
    EndMoveScreens(true); // AzaharVR: the keyboard first, then the menu again
    if (bridge_live) {
        bridge.Release(); // the game sees nothing held while it waits
        bridge_live = false;
    }
    const ViewPose view = LatestViewPose();
    const Input::Vec3f head = view.valid ? ToInput(view.head).position : Input::Vec3f{0, 0, 0};
    Input::Vec3f forward = view.valid ? Input::Rotate(ToInput(view.head).orientation, {0, 0, -1})
                                      : Input::Vec3f{0, 0, -1};
    forward.y = 0.0f;
    forward = Input::Length(forward) > 1e-3f ? Input::Normalized(forward) : Input::Vec3f{0, 0, -1};
    const ScreenPlacement place = DrawnScreenPlacement();
    const float top = Input::Length(ToInput(place.top_pose).position - head);
    const float bottom = Input::Length(ToInput(place.bottom_pose).position - head);
    const float d =
        std::clamp(std::min({kMenuDistance, top - 0.2f, bottom - 0.2f}), kMenuNearest, kMenuDistance);
    if (SwkbdUnderWindow()) {
        // AzaharFrame crashreport: a dialog of Azahar's window asked ("What Were You Doing?",
        // "What Happened?"): the keyboard goes under the window, a little nearer and turned up to the
        // head, so the dialog stays in view above it.
        const Input::Posef win = ToInput(mirror.Pose());
        const float w = mirror.Width();
        const float kb_w = w * 0.8f;
        const float kb_h = kb_w * (Swkbd::kPanelH / Swkbd::kPanelW);
        const Input::Vec3f at =
            win.position +
            Input::Rotate(win.orientation, {0.0f, -mirror.HeightFor(w) * 0.5f - kb_h * 0.35f, 0.25f});
        const Input::Posef pose{Input::FaceViewer(at, head, {0, 1, 0}), at};
        swkbd.Place(ToXr(pose), kb_w);
        swkbd_shown = true;
        LOG_INFO(Frontend, "xr: keyboard shown under Azahar's window");
        return;
    }
    const Input::Vec3f at = head + forward * d;
    const Input::Posef pose{Input::FaceViewer(at, head, {0, 1, 0}), at};
    swkbd.Place(ToXr(pose), kMenuWidthPerMetre * d);
    Immersive::SetMenuOpen(true);
    swkbd_shown = true;
    LOG_INFO(Frontend, "xr: game keyboard shown {:.2f} m ahead", d);
}

void VrUi::LeaveSwkbd(const Input::InputFrame& in) {
    Immersive::SetMenuOpen(menu_shown); // AzaharFrame ui2: over the menu: the menu again
    swkbd_shown = false;
    tab_menu.Forget(); // the menu's swapchain holds the keyboard now
    if (menu_shown) {
        tab_menu.Resume(); // what is held from the keyboard clicks nothing in the menu
    }
    swallow = {in.a,
               in.b,
               in.x,
               in.y,
               in.menu,
               in.view,
               {in.hand[0].AnyTrigger() > 0.40f, in.hand[1].AnyTrigger() > 0.40f},
               {in.hand[0].grip > 0.40f, in.hand[1].grip > 0.40f},
               {in.hand[0].bumper, in.hand[1].bumper}};
    LOG_INFO(Frontend, "xr: game keyboard hidden");
}

bool VrUi::SwkbdUnderWindow() const { // AzaharFrame crashreport
    // no game (the crash dialog at start), or the in-game menu showing Azahar's window (Report a
    // Problem's dialog): the window stays in view over the keyboard
    return mirror.Enabled() && (!game_running || (menu_shown && menu_window));
}

void VrUi::SwkbdFrame(Runtime& rt, const FrameInfo& info, const Input::InputFrame& in,
                      bool have_input,
                      std::vector<Quad>& layers) {
    if (have_input && ModeChord(in)) {
        RequestToggleVr("game keyboard"); // to flat: Azahar's dialog takes over
    }
    keyboard.Hide();
    if (SwkbdUnderWindow()) {
        // AzaharFrame crashreport: Azahar's window (the dialog) stays, without input, behind the
        // keyboard under it; no dim.
        std::vector<Quad> window_layers;
        std::optional<XrPosef> no_cursor;
        mirror.Frame(rt.session, rt.swapchain_format, uploader, info, in, false, window_layers,
                     no_cursor);
        layers.insert(layers.end(), window_layers.begin(), window_layers.end());
        std::optional<XrPosef> cursor;
        swkbd.Frame(info, in, have_input, tab_menu.Chain(), layers, cursor);
        if (cursor) {
            AddCursor(*cursor, 0.02f * swkbd.Width() / 1.6f, layers);
        }
        return;
    }
    Immersive::SetMenuOpen(true);
    mirror.Hide();
    if (info.should_render && dim_chain.has_image && !rt.HtcPassthroughActive() &&
        DimOverBackground()) {
        Quad dim;
        dim.swapchain = dim_chain.handle;
        dim.image_rect = {{0, 0}, {static_cast<int32_t>(kDimSize), static_cast<int32_t>(kDimSize)}};
        dim.pose = swkbd.Pose();
        const Input::Vec3f behind = Input::Rotate(ToInput(dim.pose).orientation, {0, 0, -0.02f});
        dim.pose.position.x += behind.x;
        dim.pose.position.y += behind.y;
        dim.pose.position.z += behind.z;
        dim.size = {swkbd.Width() * 6.0f, swkbd.Width() * 5.0f};
        dim.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        layers.push_back(dim);
        dim_pushed = true;
    }
    std::optional<XrPosef> cursor;
    swkbd.Frame(info, in, have_input, tab_menu.Chain(), layers, cursor);
    if (cursor) {
        AddCursor(*cursor, 0.02f * swkbd.Width() / 1.6f, layers);
    }
}

void VrUi::FilterAfterMenu(Input::InputFrame& in) {
    const auto button = [](bool& swallowed, bool& pressed) {
        if (swallowed && !pressed) {
            swallowed = false;
        }
        if (swallowed) {
            pressed = false;
        }
    };
    button(swallow.a, in.a);
    button(swallow.b, in.b);
    button(swallow.x, in.x);
    button(swallow.y, in.y);
    button(swallow.menu, in.menu);
    button(swallow.view, in.view);
    for (int h = 0; h < Input::kNumHands; h++) {
        const auto axis = [](bool& swallowed, float& value) {
            if (swallowed && value <= 0.40f) {
                swallowed = false;
            }
            if (swallowed) {
                value = 0.0f;
            }
        };
        // AzaharVR scframe: the Frame's trigger and a Steam Controller's as one.
        if (swallow.trigger[h] && in.hand[h].AnyTrigger() <= 0.40f) {
            swallow.trigger[h] = false;
        }
        if (swallow.trigger[h]) {
            in.hand[h].trigger = 0.0f;
            in.hand[h].pad_trigger = 0.0f;
        }
        axis(swallow.grip[h], in.hand[h].grip);
        button(swallow.bumper[h], in.hand[h].bumper);
    }
}

void VrUi::MenuFrame(Runtime& rt, const FrameInfo& info, const Input::InputFrame& in,
                     bool have_input, std::vector<Quad>& layers) {
    if (have_input && ModeChord(in)) {
        RequestToggleVr("in-game menu");
    }
    if (have_input) {
        if (in.menu && (in.hand[0].bumper || in.hand[1].bumper || in.view)) {
            // A chord being formed (VR / flat): no close; a new Menu press starts a new hold.
            menu_hold.armed = false;
            menu_hold.down = false;
        }
        if (menu_hold.Update(in.menu, info.display_time, kMenuHoldNs)) {
            std::scoped_lock lock{hooks_mutex};
            if (hooks.toggle_menu) {
                LOG_INFO(Frontend, "xr: Menu held, closing the in-game menu");
                hooks.toggle_menu();
            }
        }
        if (view_hold.Update(in.view, info.display_time, kStopHoldNs)) {
            std::scoped_lock lock{hooks_mutex};
            if (hooks.stop_game) {
                LOG_INFO(Frontend, "xr: View held, stopping the game");
                hooks.stop_game();
            }
        }
    }
    const bool window = menu_window; // AzaharFrame tabmenu: Azahar's window, else the menu
    // AzaharVR: Menu Pauses Game off: the game plays on in full view
    if (info.should_render && dim_chain.has_image &&
        Settings::values.vr_menu_pauses_game.GetValue() && !rt.HtcPassthroughActive() &&
        DimOverBackground()) {
        Quad dim;
        dim.swapchain = dim_chain.handle;
        dim.image_rect = {{0, 0}, {static_cast<int32_t>(kDimSize), static_cast<int32_t>(kDimSize)}};
        dim.pose = window ? mirror.Pose() : tab_menu.Pose();
        // AzaharFrame vrqol: 2 cm behind the window. SteamVR depth-sorts quad layers (Frame
        // port notes), and a dim quad in the window's own plane would fight it.
        const Input::Vec3f behind = Input::Rotate(ToInput(dim.pose).orientation, {0, 0, -0.02f});
        dim.pose.position.x += behind.x;
        dim.pose.position.y += behind.y;
        dim.pose.position.z += behind.z;
        const float w = window ? mirror.Width() : tab_menu.Width();
        dim.size = {w * 6.0f, w * 5.0f};
        dim.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        layers.push_back(dim);
        dim_pushed = true;
    }
    if (window) {
        tab_menu.Close();
        WindowFrame(rt, info, in, have_input, layers, 0.02f * mirror.Width() / 1.6f); // AzaharFrame keyboard
    } else {
        mirror.Hide();
        keyboard.Hide();
        TabMenuFrame(rt, info, in, have_input, layers);
    }
}

// AzaharFrame tabmenu: the menu panel; the screens' part of its buttons is done here.
void VrUi::TabMenuFrame(Runtime& rt, const FrameInfo& info, const Input::InputFrame& in,
                        bool have_input, std::vector<Quad>& layers) {
    // AzaharFrame kiuaim: with the Bottom Screen's page open the real one stays on view: on the
    // wrist it is placed here as in play (the page as last drawn: a frame behind at most).
    // (The switch at 2: with any of the menu's pages, for a mock run, which presses no row.)
    const auto preview = Common::FrameTestSwitches::Value(Immersive::Layout::kKiuPlacePreviewSwitch);
    if (have_input && info.screens_live && Vis::WristHoldSwitchOn(preview) && // on unless off
        (tab_menu.AimBottomPageOpen() || (preview && *preview == "2"))) {
        Immersive::SetPlacePreview(true);
        PlaceWristScreen(info, in);
    } else if (have_input && info.screens_live && !Kiu::FirstPerson::AngelsAim()) {
        PlaceWristScreen(info, in); // AzaharVR: Screen Layout: Wrist, while its rows change it
    } else {
        Immersive::SetWristLayout(false); // AzaharVR: no hands to place it by: Stacked's place
    }
    MenuPanel::Host host;
    host.curve_ok = cylinder_ok;
    host.passthrough_ok = PassthroughSupported();
    if constexpr (Common::FrameProduct::kPc) {
        host.streamer = Menu::StreamerOf(RuntimeName());
    }
    const ScreenPlacement current_place = GetScreenPlacement();
    host.second_free =
        current_place.second_free &&
        Rig::ClampDetach(Settings::values.vr_move_screens.GetValue()) != Rig::kDetachOff;
    host.primary_size_pct =
        std::clamp(static_cast<int>(std::lround(current_place.top_scale * 100.0f)), 50, 1000);
    host.secondary_size_pct =
        std::clamp(static_cast<int>(std::lround(current_place.second_scale * 100.0f)), 25, 1000);
    host.set_primary_size = [this](int pct) {
        ScreenPlacement p = GetScreenPlacement();
        p.top_scale = Rig::ClampScale(static_cast<float>(std::clamp(pct, 50, 1000)) * 0.01f);
        p.top_size = NormalTopSize(p.top_scale);
        if (!p.second_free) {
            p.bottom_pose = BottomFromTop(p.top_pose, p.top_scale);
        }
        SetScreenPlacement(p);
        SavePlacement("resized");
    };
    host.set_secondary_size = [this](int pct) {
        ScreenPlacement p = GetScreenPlacement();
        if (p.second_free) {
            p.second_scale =
                std::clamp(static_cast<float>(std::clamp(pct, 25, 1000)) * 0.01f, 0.25f, 10.0f);
            SetScreenPlacement(p);
            SavePlacement("resized");
        }
    };
    host.request = [this](const MenuRequest& r) {
        std::scoped_lock lock{hooks_mutex};
        if (hooks.menu_request) {
            hooks.menu_request(r);
        }
    };
    host.reset_position = [this, &rt] {
        ResetPlacement(rt);
        if (Immersive::OnResetPanels(false)) { // AzaharFrame immersive: the offset too
            std::scoped_lock lock{hooks_mutex};
            if (hooks.vr_setting_changed) {
                hooks.vr_setting_changed();
            }
        }
        Vis::RecentreStats(); // AzaharFrame statspos
        ShowToastText("Position Reset");
    };
    host.fill_view = [this] { // AzaharFrame fovaxis: once; the values are ordinary after
        if (Immersive::FillView()) {
            std::scoped_lock lock{hooks_mutex};
            if (hooks.game_setting_changed) { // the scales, set for this game
                hooks.game_setting_changed();
            }
        }
    };
    // AzaharFrame kiuaim2: Check Aim (was Calibrate Aim), from the Angel's Aim page's Aiming rows:
    // with Direct Aim on in a game whose reticle has been read (its targets go where the reticle
    // can reach).
    host.aim_calibrated = aim_map.set && aim_map_title == GameTitleId();
    host.aim_calibration_ok =
        GameTitleId() != 0 &&
        Input::GyroAimModeFrom(Settings::values.vr_gyro_aim.GetValue()) ==
            Input::GyroAimMode::LightGun &&
        Kiu::LastReading().valid;
    host.calibrate_aim = [this] {
        const Input::ReticleReading r = Kiu::LastReading();
        if (!r.valid) {
            return;
        }
        check_flow.Start(Input::ReachableRegion(r), r.w, r.h);
        check_trigger.Reset();
        check_trigger_was = true; // a trigger held as it starts is no pull
        check_prompt = true;
        LOG_INFO(Frontend, "xr: Check Aim: started ({}, {:.0f}x{:.0f})",
                 r.ground ? "ground: the aim box" : "air: the whole screen", r.w, r.h);
    };
    host.reset_aim_calibration = [this] {
        aim_map = {};
        SaveAimMap(aim_map_title, aim_map);
        ShowToastText(Input::kAimCheckResetToast);
    };
    host.move_screens = [this] { move_screens_pending = true; }; // AzaharVR
    host.swap_screens = [this] {
        const bool managed = Immersive::CanToggleBottom();
        const Input::ScreenView::Effect effect = screen_view.Swap(managed);
        if (effect.toggle_immersive_bottom) {
            Immersive::ToggleBottom();
        }
        Immersive::SetBottomFocused(screen_view.bottom_focus());
        LOG_INFO(Frontend, "xr: in-game menu: {} screen in focus",
                 screen_view.bottom_focus() ? "bottom" : "top");
    };
    if (!tab_menu.IsOpen()) {
        tab_menu.Resume(); // back from Azahar's window
    }
    if (have_input) { // AzaharVR menugrab: grips move the menu (or a screen behind it) on all headsets
        MoveMenuByGrip(in);
    }
    std::optional<XrPosef> cursor;
    tab_menu.Frame(info, in, have_input, host, layers, cursor);
    // AzaharVR test switch: AZAHARFRAME_TEST_MOVE_SCREENS=1 presses Move Screens the first time
    // the in-game menu shows with a PC scheme (mock runs script the grips from there).
    static const bool test_move_screens = std::getenv("AZAHARFRAME_TEST_MOVE_SCREENS") != nullptr;
    static bool test_move_screens_done = false;
    if (test_move_screens && !test_move_screens_done && bridge.pc().active()) {
        test_move_screens_done = true;
        move_screens_pending = true;
    }
    if (move_screens_pending) { // AzaharVR: from the next frame on
        StartMoveScreens(std::exchange(move_screens_grip_start, false));
        return;
    }
    if (cursor) {
        AddCursor(*cursor, 0.02f * tab_menu.Width() / 1.6f, layers);
    }
}

// AzaharVR menugrab: a grip pressed while its beam is on the menu holds the menu, which then
// keeps its place in that hand's space and turns to the head, until the grip is let go. A PC
// scheme's grips are L and R (pc_scheme.h): there the menu stays put.
void VrUi::MoveMenuByGrip(const Input::InputFrame& in) {
    namespace Layout = Immersive::Layout;
    std::array<bool, 2> down{};
    for (std::size_t h = 0; h < 2; ++h) {
        const Input::HandInput& hand = in.hand[h];
        down[h] = hand.active &&
                  hand.grip > (menu_grip_was[h] ? Layout::kGripRelease : Layout::kGripPress);
    }
    if (menu_grab_hand >= 0 && !down[static_cast<std::size_t>(menu_grab_hand)]) {
        LOG_INFO(Frontend, "xr: in-game menu let go");
        menu_grab_hand = -1;
    }
    if (menu_grab_hand < 0) {
        const Input::PanelQuad quad{ToInput(tab_menu.Pose()), tab_menu.Width(),
                                    tab_menu.Height(), true};
        for (std::size_t h = 0; h < 2; ++h) {
            if (!down[h] || menu_grip_was[h]) {
                continue;
            }
            const Input::Posef aim = in.hand[h].aim;
            const Input::Ray ray = Input::RayFromPose(aim);
            if (!Input::IntersectQuad(ray, quad).in_bounds) {
                // A screen behind the menu: held as in a game, the menu away until let go.
                const ScreenPlacement place = DrawnScreenPlacement();
                const auto on = [&ray](const XrPosef& pose, const XrExtent2Df& size) {
                    return Input::IntersectQuad(ray, {ToInput(pose), size.width * 1.1f,
                                                      size.height * 1.1f, true})
                        .in_bounds;
                };
                if (on(place.top_pose, place.top_size) ||
                    on(place.bottom_pose, place.bottom_size)) {
                    move_screens_pending = true;
                    move_screens_grip_start = true;
                    menu_grip_was = down;
                    return;
                }
                continue;
            }
            menu_grab_hand = static_cast<int>(h);
            menu_grab_local = Input::Transform(Input::Inverse(aim), quad.pose.position);
            LOG_INFO(Frontend, "xr: in-game menu grabbed ({} hand)", h == 0 ? "left" : "right");
            break;
        }
    }
    menu_grip_was = down;
    if (menu_grab_hand < 0) {
        return;
    }
    const ViewPose view = LatestViewPose();
    if (!view.valid) {
        return;
    }
    const Input::Vec3f head = ToInput(view.head).position;
    Input::Vec3f at =
        Input::Transform(in.hand[static_cast<std::size_t>(menu_grab_hand)].aim, menu_grab_local);
    // Not into the head, nor out of reach of the beams' clicks.
    const Input::Vec3f from_head = at - head;
    const float d = Input::Length(from_head);
    if (d > 1e-3f) {
        at = head + from_head * (std::clamp(d, kMenuNearest, kMenuGrabFarthest) / d);
    }
    tab_menu.Move(ToXr(Input::Posef{Input::FaceViewer(at, head, {0, 1, 0}), at}));
}

// AzaharFrame keyboard: the window and the headset keyboard under it. The keyboard takes its
// input first and hides the hands it has from the window; its quads go over the window's, and
// only once the window shows.
void VrUi::WindowFrame(Runtime& rt, const FrameInfo& info, const Input::InputFrame& in,
                       bool have_input, std::vector<Quad>& layers, float dot_m) {
    Input::InputFrame window_in = in;
    std::vector<Quad> keyboard_layers;
    std::optional<XrPosef> keyboard_cursor;
    const float width = mirror.Width();
    keyboard.Frame(rt.session, rt.swapchain_format, uploader, info, in, have_input,
                   {mirror.Pose(), width, mirror.HeightFor(width)}, window_in, keyboard_layers,
                   keyboard_cursor);
    const std::size_t before = layers.size();
    std::optional<XrPosef> cursor;
    mirror.Frame(rt.session, rt.swapchain_format, uploader, info, window_in, have_input, layers,
                 cursor);
    if (layers.size() == before) {
        return; // no window yet (no image), nor a keyboard
    }
    layers.insert(layers.end(), keyboard_layers.begin(), keyboard_layers.end());
    if (cursor) {
        AddCursor(*cursor, dot_m, layers);
    }
    if (keyboard_cursor) {
        AddCursor(*keyboard_cursor, dot_m, layers);
    }
}

void VrUi::SetLibraryDirs(const std::vector<LibraryDir>& dirs) {
    if (!library || mirror.Enabled()) {
        return; // the mirrored Qt window has its own game list
    }
    std::vector<picker::GameDir> out;
    for (const auto& d : dirs) {
        out.push_back({d.path, d.deep_scan, d.max_depth});
    }
    library->SetDirs(std::move(out));
    library->Rescan();
}

void VrUi::ResetPlacement(Runtime& rt) {
    // AzaharFrame move: both slots linked at 1.0x, Detach Screens as it is; forgotten for this game.
    SetScreenPlacement(DefaultScreenPlacement());
    free_rebase = true;
    placement_from_floor = false;
    linked_secondary_dirty = false;
    linked_secondary_scale = 1.0f;
    if (Settings::values.vr_secondary_screen_scale.GetValue() != 100u) {
        MenuRequest req;
        req.command = MenuCommand::SetSetting;
        req.setting = MenuSetting::SecondaryScreenSize;
        req.value = 100;
        req.per_game = true;
        std::scoped_lock lock{hooks_mutex};
        if (hooks.menu_request) {
            hooks.menu_request(req);
        }
    }
    ErasePlacement();
    // AzaharVR sidepanel: the Side Panel beside the Primary Screen again, at its default size.
    side_hand = -1;
    if (side_place) {
        side_place.reset();
        SaveSidePanel();
        LOG_INFO(Frontend, "xr: the PokeDaisy Side Panel is beside the Primary Screen again");
    }
    rt.pokedaisy_layer.SetSidePanelPlace(side_place);
}

void VrUi::SaveSidePanel() {
    if (placement_title == 0 || !placement_live) {
        return;
    }
    if (side_place) {
        side_file.Set(placement_title, *side_place);
    } else if (!side_file.Erase(placement_title)) {
        return;
    }
    if (!Common::WriteFileAtomic(FileUtil::GetUserPath(FileUtil::UserPath::UserDir) +
                                     kSidePanelFile,
                                 side_file.Format())) {
        LOG_WARNING(Frontend, "xr: could not save the Side Panel's place");
    }
}

void VrUi::HoldSidePanel(Runtime& rt, const FrameInfo& info, Input::InputFrame& in) {
    const Input::PanelQuad panel = rt.pokedaisy_layer.SidePanelQuad();
    const ViewPose view = LatestViewPose();
    const auto give_up = [&] {
        LOG_INFO(Frontend, "xr: the PokeDaisy Side Panel let go (moved {}, size {:.0f}%)",
                 side_grab.Moved(), side_grab.Percent());
        side_hand = -1;
        if (side_grab.Changed()) {
            SaveSidePanel();
        }
    };
    for (int h = 0; h < 2; h++) {
        const std::size_t i = static_cast<std::size_t>(h);
        const Input::HandInput& hand = in.hand[i];
        const bool was = side_grip_down[i];
        side_grip_down[i] = hand.active && hand.grip > (was ? Immersive::Layout::kGripRelease
                                                            : Immersive::Layout::kGripPress);
        if (!side_grip_down[i]) {
            side_grip_taken[i] = false;
        }
        // The Reticle's grip re-zeroes it, a Steam Controller's back button has no aim (scframe),
        // and a grip that holds something else closed before its beam came here.
        if (side_hand < 0 && side_grip_down[i] && !was && panel.visible && view.valid &&
            !hand.reticle && !hand.grip_from_pad) {
            const Input::Ray ray = Input::RayFromPose(hand.aim);
            if (Input::IntersectQuad(ray, panel).in_bounds) {
                side_grab.Begin(panel.pose, side_place ? side_place->percent : 100.0f,
                                ToInput(view.head).position, ray);
                side_hand = h;
                side_grip_taken[i] = true;
                LOG_INFO(Frontend, "xr: the PokeDaisy Side Panel held by the {} grip",
                         h == 0 ? "left" : "right");
            }
        }
    }
    if (side_hand >= 0) {
        const std::size_t i = static_cast<std::size_t>(side_hand);
        if (!side_grip_down[i] || !panel.visible || !view.valid) {
            give_up();
        } else {
            const float dt =
                last_time ? static_cast<float>(info.display_time - last_time) * 1e-9f : 0.0f;
            const Input::Posef pose =
                side_grab.Update(Input::RayFromPose(in.hand[i].aim), in.hand[i].stick, dt);
            if (side_grab.Changed()) {
                side_place = rt.pokedaisy_layer.SidePanelPlaceAt(pose, side_grab.Percent());
            }
        }
    }
    for (std::size_t i = 0; i < side_grip_taken.size(); i++) {
        if (side_grip_taken[i]) {
            in.hand[i].grip = 0.0f;
            in.hand[i].stick = {};
        }
    }
    rt.pokedaisy_layer.SetSidePanelPlace(side_place);
}

void VrUi::WatchPlacement(bool game_on) {
    if (!game_on) {
        placement_live = false; // the next game loads its own
        placement_from_floor = false;
        normal_dragging = false; // a game that ended mid-grip leaves nothing to the next one
        linked_secondary_dirty = false;
        return;
    }
    const uint32_t detach = DetachMode();
    const uint32_t layout = Settings::RunningGraphics().screen_layout.GetValue();
    const bool free_pos = Settings::values.vr_free_screen_position.GetValue();
    ScreenPlacement place = GetScreenPlacement();
    const auto for_mode_keeping_free = [&](Rig::Slots s) {
        const Input::Posef saved_main = s.main;
        s = Rig::ForMode(s, detach);
        if (free_pos) {
            s.main = saved_main;
        }
        return s;
    };
    if (!placement_live) {
        placement_live = true;
        placement_title = GameTitleId();
        seen_detach = detach;
        seen_layout = layout;
        seen_free_pos = free_pos;
        free_held = false;
        side_hand = -1; // AzaharVR sidepanel: this game's own place, or beside the Primary Screen
        side_place.reset();
        if (placement_title == 0) {
            PutSlots(place, for_mode_keeping_free(SlotsOf(place))); // no title id: nothing saved
            SetScreenPlacement(place);
            return;
        }
        if (!placement_file_read) {
            placement_file_read = true;
            std::string text;
            const std::string path =
                FileUtil::GetUserPath(FileUtil::UserPath::UserDir) + kScreenPlacementFile;
            if (FileUtil::ReadFileToString(true, path, text) > 0) {
                placement_file.Parse(text);
            }
            if (text.clear(); FileUtil::ReadFileToString(
                                  true,
                                  FileUtil::GetUserPath(FileUtil::UserPath::UserDir) +
                                      kSidePanelFile,
                                  text) > 0) {
                side_file.Parse(text); // AzaharVR sidepanel
            }
        }
        side_place = side_file.Get(placement_title);
        auto saved = placement_file.Get(placement_title);
        if (const auto* rt = GetRuntime();
            rt && saved && !placement_file.FromEyes(placement_title)) { // AzaharVR pcfloor
            placement_from_floor = rt->local_origin.Measuring(); // VR started into a game: below
            if (!placement_from_floor) {
                saved = Rig::FromFloor(*saved, rt->local_origin.Raise());
            }
        }
        const Rig::Slots slots = for_mode_keeping_free(saved.value_or(Rig::Slots{}));
        PutSlots(place, slots);
        SetScreenPlacement(place);
        LogSlots(saved ? "saved for this game" : "at the defaults (none saved for this game)",
                 slots);
        return;
    }
    if (const auto* rt = GetRuntime();
        placement_from_floor && rt && !rt->local_origin.Measuring()) {
        placement_from_floor = false;
        PutSlots(place, Rig::FromFloor(SlotsOf(place), rt->local_origin.Raise()));
        SetScreenPlacement(place);
        bridge.mapper().ReanchorDrag();
    }
    if (detach == seen_detach && layout == seen_layout && free_pos == seen_free_pos) {
        return;
    }
    Rig::Slots slots = SlotsOf(place);
    if (detach != seen_detach) {
        LOG_INFO(Frontend, "xr: {}", Rig::DetachToast(detach));
        slots = for_mode_keeping_free(slots); // Off: second slot back, keep free Primary if enabled
        free_held = false;
    }
    if (!free_pos && seen_free_pos) {
        // Free Screen Position turned OFF: re-home Primary if left past the normal track limit.
        slots = Rig::ForMode(slots, detach);
        free_held = false;
    }
    if (layout != seen_layout) {
        Rig::Relink(slots); // a new Screen Layout re-places the second slot
    }
    seen_detach = detach;
    seen_layout = layout;
    seen_free_pos = free_pos;
    PutSlots(place, slots);
    SetScreenPlacement(place);
    bridge.mapper().ReanchorDrag();
    SavePlacement("Detach Screens or Screen Layout changed");
}

void VrUi::SavePlacement(const char* why) {
    if (placement_title == 0 || !placement_live) {
        return;
    }
    const Rig::Slots slots = SlotsOf(GetScreenPlacement());
    // AzaharVR pcfloor: "eyes" once this session's origin is measured.
    const auto* rt = GetRuntime();
    placement_file.Set(placement_title, slots,
                       Common::FrameProduct::kPc && rt && !rt->local_origin.Measuring());
    WritePlacementFile();
    LogSlots(why, slots);
}

void VrUi::SaveLinkedSecondary() {
    if (!linked_secondary_dirty) {
        return;
    }
    linked_secondary_dirty = false;
    MenuRequest req;
    req.command = MenuCommand::SetSetting;
    req.setting = MenuSetting::SecondaryScreenSize;
    req.value = static_cast<int>(std::clamp<u32>(
        static_cast<u32>(std::lround(linked_secondary_scale * 100.0f)), 25u, 1000u));
    req.per_game = true;
    std::scoped_lock lock{hooks_mutex};
    if (hooks.menu_request) {
        hooks.menu_request(req);
    }
}

void VrUi::ErasePlacement() {
    if (placement_title == 0 || !placement_live || !placement_file.Get(placement_title)) {
        return;
    }
    placement_file.Erase(placement_title);
    WritePlacementFile();
}

void VrUi::WritePlacementFile() {
    const std::string path =
        FileUtil::GetUserPath(FileUtil::UserPath::UserDir) + kScreenPlacementFile;
    const std::string text = placement_file.Format();
    if (!Common::WriteFileAtomic(path, text)) { // AzaharFrame harden: fsynced, atomic
        LOG_WARNING(Frontend, "xr: could not save the screen placement");
    }
}

void VrUi::RequestSetting(MenuSetting setting, int value) {
    MenuRequest r;
    r.command = MenuCommand::SetSetting;
    r.setting = setting;
    r.value = value;
    std::scoped_lock lock{hooks_mutex};
    if (hooks.menu_request) {
        hooks.menu_request(r);
    }
}

void VrUi::AddCursor(const XrPosef& pose, float size_m, std::vector<Quad>& layers) {
    if (!cursor_chain.has_image) {
        return;
    }
    // AzaharVR xredot: a report of a huge dot filling the view on the XR Elite. The test switch
    // AZAHARFRAME_NO_POINTER_DOT=1 draws none (a circle still there is the runtime's own), and
    // a dot that would look large (wide, or near the eyes) is logged, a few times a run.
    if (Common::FrameTestSwitches::Value("AZAHARFRAME_NO_POINTER_DOT") == "1") {
        return;
    }
    if (const ViewPose view = LatestViewPose(); view.valid) {
        const float dx = pose.position.x - view.head.position.x;
        const float dy = pose.position.y - view.head.position.y;
        const float dz = pose.position.z - view.head.position.z;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        static int said = 0;
        if ((size_m > 0.06f || dist < 0.25f || !std::isfinite(dist)) && said < 8) {
            said++;
            LOG_WARNING(Frontend,
                        "xr: pointer dot {:.3f} m wide, {:.3f} m from the head at ({:.2f}, "
                        "{:.2f}, {:.2f}), head ({:.2f}, {:.2f}, {:.2f})",
                        size_m, dist, pose.position.x, pose.position.y, pose.position.z,
                        view.head.position.x, view.head.position.y, view.head.position.z);
        }
    }
    Quad q;
    q.swapchain = cursor_chain.handle;
    q.image_rect = {{0, 0}, {static_cast<int32_t>(kDotSize), static_cast<int32_t>(kDotSize)}};
    q.pose = pose;
    // A hair in front of the panel so it is not hidden by it.
    const Input::Vec3f forward = Input::Rotate(ToInput(pose).orientation, {0, 0, 0.005f});
    q.pose.position.x += forward.x;
    q.pose.position.y += forward.y;
    q.pose.position.z += forward.z;
    q.size = {size_m, size_m};
    q.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    layers.push_back(q);
}

uint32_t VrUi::CurveFor(const Immersive::ScreenLayers& shown) const {
    if (!cylinder_ok || !shown.top_pointable || shown.screens_fixed || // kiu1s: the menu panel
        GetCoreCapabilities().screens.rotation_deg != 0) {
        return 0; // the runtime has no cylinder, the immersive screen is on view, or rotated
    }
    return std::min(Settings::RunningGraphics().screen_curve.GetValue(), Rig::kMaxCurveDeg);
}

void VrUi::BendScreens(Input::ScreenQuads& quads, const Immersive::ScreenLayers& shown) const {
    Input::PanelQuad& main = screen_view.bottom_focus() ? quads.bottom : quads.top;
    Input::PanelQuad& second = screen_view.bottom_focus() ? quads.top : quads.bottom;
    const uint32_t deg = CurveFor(shown);
    Rig::ApplyCurve(main, second, deg);
    if (deg != 0) {
        second.curve_radius = shown.bottom_curve;
    }
}

void VrUi::ShowGripHint(bool immersive, const Input::ScreenQuads& quads, bool swapped,
                        const Input::PanelQuad* held, bool curve) {
    const ViewPose view = LatestViewPose();
    if (!view.valid) {
        return;
    }
    const Input::Vec3f head = ToInput(view.head).position;
    Input::Vec3f at;
    if (immersive) {
        // Head-locked or wide, the immersive screen fills the middle of the view: the chip goes
        // low in front of you, under where the toasts show.
        Input::Vec3f forward = Input::Rotate(ToInput(view.head).orientation, {0, 0, -1});
        forward.y = 0.0f;
        forward =
            Input::Length(forward) > 1e-3f ? Input::Normalized(forward) : Input::Vec3f{0, 0, -1};
        at = head + forward * 0.9f + Input::Vec3f{0.0f, -0.45f, 0.0f};
    } else {
        // Under the screen whose bottom edge is lower (Stacked: the one in the second slot; Side
        // by Side: the main one), a little below that edge. A hidden one does not count.
        const auto bottom_edge = [](const Input::PanelQuad& q) {
            return q.pose.position.y -
                   std::abs(Input::Rotate(q.pose.orientation, {0.0f, q.height_m * 0.5f, 0.0f}).y);
        };
        const Input::PanelQuad& in_main = swapped ? quads.bottom : quads.top;
        const Input::PanelQuad& second = swapped ? quads.top : quads.bottom;
        const bool use_second =
            second.visible && (!in_main.visible || bottom_edge(second) < bottom_edge(in_main));
        // AzaharFrame move: Detach Screens: under the screen that is held.
        const Input::PanelQuad& under = held ? *held : use_second ? second : in_main;
        at = under.pose.position +
             Input::Rotate(under.pose.orientation, {0.0f, -under.height_m * 0.5f - 0.05f, 0.0f});
    }
    const float distance = std::max(Input::Length(at - head), 0.3f);
    // Below the screen and a little nearer, so it never hides inside a curved one.
    at = at + Input::Normalized(head - at) * std::min(0.1f, distance * 0.1f);
    const Input::Posef pose{Input::FaceViewer(at, head, {0, 1, 0}), at};
    const char* immersive_hint =
        Immersive::GripUpDownSteps3dDepth() ? kHintImmersiveDepth : kHintImmersive;
    std::string hint = immersive ? immersive_hint : curve ? kHintNormal : kHintSecond;
    // AzaharVR: Move Screens with Touch or Focus 3: the other hand's stick is the D-pad.
    if (move_screens_mode && bridge.pc().active() &&
        Input::SchemeTable(bridge.pc().scheme()).dpad == Input::DpadSource::LeftStickToggle &&
        hint.rfind("D-Pad", 0) == 0) {
        hint.replace(0, 5, "Other Stick");
    }
    ShowHint(hint, ToXr(pose), 0.32f * distance);
    LOG_INFO(Frontend, "xr: grip hint shown ({})", immersive ? "immersive" : "screens");
}

void VrUi::CycleScreenLayout() {
    const uint32_t after = Rig::NextLayout(Settings::RunningGraphics().screen_layout.GetValue());
    Settings::RunningGraphics().screen_layout.SetValue(after);
    bridge.mapper().ReanchorDrag(); // the second screen moved under a hand that holds it
    ShowToastText(Rig::LayoutToast(after));
    LOG_INFO(Frontend, "xr: screen layout {}", Rig::LayoutName(after));
    std::scoped_lock lock{hooks_mutex};
    // AzaharVR: the game's own layout goes to its file
    const auto& changed = Settings::RunningGraphics().screen_layout.UsingGlobal()
                              ? hooks.vr_setting_changed
                              : hooks.game_setting_changed;
    if (changed) {
        changed();
    }
}

void VrUi::SwitchCamera(int view) {
    if (GameTitleId() == 0 || !Kiu::FirstPerson::On()) {
        return; // stopped meanwhile: the settings are the global ones again
    }
    const auto apply = [](Settings::SwitchableSetting<bool>& s, bool value) {
        s.SetGlobal(false);
        s.SetValue(value);
    };
    apply(Settings::values.vr_kiu_over_shoulder, Kiu::FirstPerson::ViewOverShoulder(view));
    apply(Settings::values.vr_kiu_game_camera, Kiu::FirstPerson::ViewGameCamera(view));
    const std::string name = Menu::OptionsFor(Menu::Id::KiuOverShoulder)[static_cast<size_t>(view)];
    ShowToastText(Menu::LabelFor(Menu::Id::KiuOverShoulder) + ": " + name);
    LOG_INFO(Frontend, "xr: Angel's Aim: right stick click: {}", name);
    // Its file is written by the Qt side, as after the menu's row.
    MenuRequest r;
    r.command = MenuCommand::SetSetting;
    r.setting = MenuSetting::KiuOverShoulder;
    r.value = view;
    r.per_game = true;
    std::scoped_lock lock{hooks_mutex};
    if (hooks.menu_request) {
        hooks.menu_request(r);
    }
}

void VrUi::StepScreenCurve(int dir) {
    if (!cylinder_ok) {
        ShowToastText("Screen Curve: Not Available", ToastTime::Long);
        LOG_INFO(Frontend, "xr: screen curve: the runtime has no cylinder layers");
        return;
    }
    const uint32_t before = Settings::RunningGraphics().screen_curve.GetValue();
    const uint32_t after = Rig::StepCurve(before, dir);
    ShowToastText(Rig::CurveToast(after)); // also at the ends, so the press shows
    if (after == before) {
        return;
    }
    Settings::RunningGraphics().screen_curve.SetValue(after);
    bridge.mapper().ReanchorDrag(); // the surface under the hand moved
    // Only the screen in the main slot bends; the second one stays flat.
    const ScreenPlacement now = GetScreenPlacement();
    LOG_INFO(Frontend, "xr: screen curve {} degrees (main slot radius {:.2f} m at the top size)",
             after, Rig::CurveRadius(now.top_size.width, after));
    std::scoped_lock lock{hooks_mutex};
    // the game's own curve goes to its file, as Screen Layout's does
    const auto& changed = Settings::RunningGraphics().screen_curve.UsingGlobal()
                              ? hooks.vr_setting_changed
                              : hooks.game_setting_changed;
    if (changed) {
        changed();
    }
}

VrUi::ScreenDraw VrUi::ScreenDrawFor(const Immersive::ScreenLayers& shown) const {
    // The slots as immersive.cpp draws them (only their visibility matters when not swapped;
    // swapped, immersive is paused and both are in the LOCAL space).
    const Input::PanelQuad main_slot{ToInput(shown.top_pose[0]), shown.top_size[0].width,
                                     shown.top_size[0].height, shown.show_top};
    const Input::PanelQuad secondary_slot{ToInput(shown.bottom_pose), shown.bottom_size.width,
                                          shown.bottom_size.height, shown.show_bottom};
    Input::ScreenQuads quads =
        screen_view.Layout(main_slot, secondary_slot, Immersive::CanToggleBottom());
    BendScreens(quads, shown); // AzaharFrame curve
    ScreenDraw draw;
    draw.swapped = screen_view.bottom_focus();
    draw.top_visible = quads.top.visible;
    draw.bottom_visible = quads.bottom.visible;
    draw.top_pose = ToXr(quads.top.pose);
    draw.top_size = {quads.top.width_m, quads.top.height_m};
    draw.bottom_pose = ToXr(quads.bottom.pose);
    draw.bottom_size = {quads.bottom.width_m, quads.bottom.height_m};
    draw.top_curve = quads.top.curve_radius;
    draw.bottom_curve = quads.bottom.curve_radius;
    return draw;
}

// AzaharVR foveation: where the eyes look this frame, for the full rate centre of the eye picture
// (video_core/vr_gaze.h). In order: XR_META_foveation_eye_tracked's state, XR_EXT_eye_gaze_interaction's
// pose, then nothing (the renderer keeps the fixed centre). The source is logged once, and the
// share of frames with a valid gaze every 10 seconds.
static void SampleFoveationGaze(Runtime& rt, const FrameInfo& info, Input::Actions& actions,
                                bool actions_ok) {
    using namespace VideoCore::Gaze;
    static int last_wanted = -1;
    static int last_source = -1;
    static std::chrono::steady_clock::time_point last_log{};
    static uint32_t logged_samples = 0, logged_valid = 0;
    const bool available = g_available.load(std::memory_order_relaxed);
    const int level = VideoCore::Foveation::EffectiveLevel(
        Settings::values.vr_foveated_rendering.GetValue(), available);
    const bool foveation_wanted = level > 0 && available;
    const bool other_gaze_wanted =
        available &&
        (Settings::values.vr_eye_tracked_convergence.GetValue() ||
         Settings::values.vr_gaze_dim_secondary.GetValue() ||
         Settings::values.vr_bottom_screen_reticle.GetValue() == 4u);
    const bool wanted = foveation_wanted || other_gaze_wanted;
    g_wanted.store(foveation_wanted, std::memory_order_relaxed);
    if (last_wanted < 0 ? wanted : (wanted != (last_wanted != 0))) {
        last_wanted = wanted ? 1 : 0;
        if (!wanted) {
            g_valid.store(false, std::memory_order_relaxed);
            g_top_valid.store(false, std::memory_order_relaxed);
        }
        LOG_INFO(Frontend, "xr: eye gaze {}: foveation {}, eye gaze interaction {}, eye tracked foveation {}",
                 wanted ? "on" : "off", foveation_wanted ? "on" : "off",
                 rt.HasExtension("XR_EXT_eye_gaze_interaction") ? "enabled" : "not enabled",
                 rt.HasExtension("XR_META_foveation_eye_tracked") ? "enabled" : "not enabled");
    }
    if (!wanted) {
        return;
    }
    float tx = 0.0f, ty = 0.0f;
    bool valid = false;
    Source source = Source::None;
    const ViewPose vp = LatestViewPose();
    auto& fn = FrameXr::Xr();
    // AzaharVR: SteamVR's eye gaze (Valve's eye tracking path) first; the eye tracked
    // foveation state only when it gives none
    if (actions_ok && actions.LocateGaze(info.session, info.view_space, info.display_time, tx, ty)) {
        valid = true;
        source = Source::Ext;
    }
    if (!valid && fn.xrGetFoveationEyeTrackedStateMETA && rt.HasExtension("XR_META_foveation_eye_tracked")) {
        XrFoveationEyeTrackedStateMETA state{XR_TYPE_FOVEATION_EYE_TRACKED_STATE_META};
        if (XR_SUCCEEDED(fn.xrGetFoveationEyeTrackedStateMETA(info.session, &state)) &&
            (state.flags & XR_FOVEATION_EYE_TRACKED_STATE_VALID_BIT_META)) {
            float sx = 0.0f, sy = 0.0f;
            for (int e = 0; e < 2; ++e) { // the centre is in NDC of each eye's own view
                const XrFovf& f = vp.fov[e];
                const float l = std::tan(f.angleLeft), r = std::tan(f.angleRight);
                const float d = std::tan(f.angleDown), u = std::tan(f.angleUp);
                sx += l + (state.foveationCenter[e].x * 0.5f + 0.5f) * (r - l);
                sy += d + (state.foveationCenter[e].y * 0.5f + 0.5f) * (u - d);
            }
            tx = sx * 0.5f;
            ty = sy * 0.5f;
            valid = true;
            source = Source::Meta;
        }
    }
    Publish(valid, tx, ty, source);
    if (valid && static_cast<int>(source) != last_source) {
        last_source = static_cast<int>(source);
        LOG_INFO(Frontend, "xr: foveation gaze source: {}",
                 source == Source::Meta ? "XR_META_foveation_eye_tracked"
                                        : "XR_EXT_eye_gaze_interaction");
    }
    const auto now = std::chrono::steady_clock::now();
    if (now - last_log > std::chrono::seconds(10)) {
        const uint32_t s = g_samples.load(), v = g_valid_samples.load();
        if (last_log.time_since_epoch().count() != 0 && s > logged_samples) {
            LOG_INFO(Frontend, "xr: foveation gaze valid {}% of {} frames (centre {:.2f}, {:.2f})",
                     100 * (v - logged_valid) / (s - logged_samples), s - logged_samples,
                     g_u.load(), g_v.load());
        }
        last_log = now;
        logged_samples = s;
        logged_valid = v;
    }
}

void VrUi::Frame(Runtime& rt, const FrameInfo& info, std::vector<Quad>& layers) {
    if (!info.game_on) {
        // No game: the next one starts with the top screen in focus and the bottom screen as its
        // settings say (immersive.cpp forgets its half of the state at the same moment).
        screen_view.Reset();
        ds_follow.Reset(); // AzaharVR ds-follow3d
        Immersive::SetBottomFocused(false);
    }
    WatchPlacement(info.game_on); // AzaharFrame move
    rt.pokedaisy_layer.SetSidePanelPlace(side_place); // AzaharVR sidepanel: the menu open too
    if (const auto plan = Optimize::TakePlan()) { // AzaharVR: Optimize's result, applied here
        MenuPanel::Host apply_host;
        apply_host.request = [this](const MenuRequest& r) {
            std::scoped_lock lock{hooks_mutex};
            if (hooks.menu_request) {
                hooks.menu_request(r);
            }
        };
        tab_menu.ApplyOptimize(*plan, apply_host);
    }
    if (camera_switch.Due(info.display_time)) { // AzaharFrame kiucam
        SwitchCamera(camera_switch.View());
    }
    if (Immersive::TakeIpdSaved()) {   // AzaharFrame ipd
        SaveVrSettingSoon();
    }
    const bool focused = info.state == XR_SESSION_STATE_FOCUSED;
    // AzaharVR xreblue: where this frame's time goes (split_ms; app.cpp PhasesText).
    using SplitClock = std::chrono::steady_clock;
    const auto since_ms = [](SplitClock::time_point from) {
        return std::chrono::duration<double, std::milli>(SplitClock::now() - from).count();
    };
    auto split_mark = SplitClock::now();
    Input::InputFrame in;
    in.time_ns = info.display_time;
    const bool have_input = focused && actions_ok &&
                            actions.Sync(info.session, info.local_space, info.display_time, in, true,
                                         info.display_period); // AzaharFrame ctrlglitch
    if (have_input && pit_arm_hand >= 0) { // AzaharFrame kiu140: the arm's fingers
        hand_joints.Locate(pit_arm_hand, info.local_space, info.display_time,
                           in.joints[static_cast<std::size_t>(pit_arm_hand)]);
        hand_joints.LogRaw(pit_arm_hand, info.local_space, info.display_time,
                           in.hand[static_cast<std::size_t>(pit_arm_hand)]);
    }
    SampleFoveationGaze(rt, info, actions, actions_ok && focused); // AzaharVR foveation
    this->split_ms[0] = since_ms(split_mark);
    split_mark = SplitClock::now();
    // AzaharVR: the controller scheme of the profile in use, looked up when it changes (PC
    // builds; the Frame's build keeps the Frame's scheme whatever the profile).
    if (rt.profile_changes != profile_changes_seen) {
        profile_changes_seen = rt.profile_changes;
        const std::string profile = actions_ok ? actions.CurrentProfile(info.session) : std::string{};
        if (!profile.empty()) {
            Input::g_profile_seen.store(true, std::memory_order_relaxed); // AzaharVR
        }
        detected_scheme = Common::FrameProduct::kHasControllerSchemes
                              ? (profile.empty() && Common::FrameProduct::kQuest
                                     ? Input::ControllerScheme::Touch
                                     : Input::SchemeForProfile(profile))
                              : Input::ControllerScheme::Frame;
        LOG_INFO(Frontend, "xr: controllers: {} -> the {} scheme",
                 profile.empty() ? std::string{"none"} : profile,
                 Input::SchemeTable(detected_scheme).name);
        controller_type_seen = ~0u; // choose again (below)
    }
    // AzaharVR pchelp: the Controllers setting (PC and Quest builds) over the profile's scheme,
    // for the input, the controls help and Edit Controls.
    if (const uint32_t type = Settings::values.vr_controller_type.GetValue();
        type != controller_type_seen) {
        controller_type_seen = type;
        const Input::ControllerScheme scheme =
            Input::ChosenScheme(type, detected_scheme, Common::FrameProduct::kHasControllerSchemes);
        if (Common::FrameProduct::kHasControllerSchemes) {
            LOG_INFO(Frontend, "xr: controllers: Controllers {}: the {} scheme",
                     Input::ControllerTypeName(type), Input::SchemeTable(scheme).name);
        }
        controller_scheme = scheme;
        Input::g_active_scheme.store(scheme, std::memory_order_relaxed);
        Input::g_pc_scheme_active.store(scheme != Input::ControllerScheme::Frame,
                                        std::memory_order_relaxed);
        // AzaharVR: no Steam Frame controller models in other controllers' place
        Vis::g_frame_controller_models.store(scheme == Input::ControllerScheme::Frame,
                                             std::memory_order_relaxed);
    }
    bridge.pc().SetScheme(controller_scheme);
    tab_menu.scheme = controller_scheme; // AzaharVR: Edit Controls listens as the game reads
    // AzaharVR scframe: a Steam Controller (2026) presses the Frame controls themselves, so
    // every gesture, the controls profile and Share Buttons work on it (gamepads.h
    // AddFramePads). Before anything reads `in`: the latch and the menus' filters see it too.
    if (have_input && controller_scheme == Input::ControllerScheme::Frame) {
        Input::Devices::Hub().AddFramePads(in);
    }
    if (have_input) {
        bridge.pc().Normalize(in); // AzaharVR: nothing with the Frame's scheme
        mode_latch.Filter(in); // the chord that made this session stays away until let go
    }
    MouseTick(info, in, have_input); // AzaharFrame padsui
    KeyboardTick(info);              // AzaharFrame keys

    if (launch_pending && info.display_time - launch_time > 10'000'000'000LL) {
        launch_pending = false; // the boot failed or was refused; allow another pick
    }

    StartupEscapeTick(info, in, have_input); // AzaharFrame memguard

    const bool want_menu = game_running && menu_open && mirror.Enabled();
    if (want_menu && !menu_shown) {
        EnterMenu();
    } else if (!want_menu && menu_shown) {
        LeaveMenu(in);
    }
    // AzaharFrame kbd: the game's keyboard while the game waits for it (the menu goes first).
    const bool want_swkbd = swkbd.Poll();
    // AzaharFrame ui2: one the menu asked for (a cheat's name and code) shows over it instead.
    const bool swkbd_first = want_swkbd && GameKeyboardOverMenu();
    if (menu_shown && swkbd_shown && !swkbd_first) {
        swkbd_shown = false; // placed again once the menu closes
        tab_menu.Forget();
    } else if ((!menu_shown || swkbd_first) && want_swkbd && !swkbd_shown) {
        EnterSwkbd();
    } else if (swkbd_shown && !want_swkbd) {
        LeaveSwkbd(in);
    }
    // AzaharFrame vrvis: a hand on the help panel or the buttons is taken from the window.
    const Vis::Where where = menu_shown || swkbd_shown ? Vis::Where::Menu
                             : game_running            ? Vis::Where::Game
                                                       : Vis::Where::Home;
    Input::InputFrame window_in = in;
    // AzaharFrame polish: the Bottom Screen Reticle's controller, while it aims the bottom screen
    // in a game: no beam, no pointer, no stats grab. Anywhere else a normal pointer.
    // AzaharFrame kiugyro: not while Gyro Aim is on (the reticle steps aside; Light Gun's beam
    // shows where it points).
    const Common::AltCore::Capabilities core_caps = GetCoreCapabilities();
    const bool allow_touch =
        Common::AltCore::TouchEnabled(core_caps, Settings::values.ds_touch_enabled.GetValue());
    const int reticle_hand = Input::ReticleDrivingHand(
        (!allow_touch || (core_caps.has_gyro && Settings::values.vr_gyro_aim.GetValue() != 0))
            ? Input::ReticleHand::Off
            : Input::ReticleHandFrom(Settings::values.vr_bottom_screen_reticle.GetValue()),
        where == Vis::Where::Game && have_input && info.screens_live, in);
    if (reticle_hand >= 0) {
        window_in.hand[static_cast<std::size_t>(reticle_hand)].reticle = true;
    }
    if (reticle_hand != reticle_hand_shown) {
        reticle_hand_shown = reticle_hand;
        LOG_INFO(Frontend, "xr: Bottom Screen Reticle: {}",
                 reticle_hand < 0 ? "every controller points"
                                  : reticle_hand == 0 ? "the left controller aims, no beam"
                                                      : "the right controller aims, no beam");
    }
    visuals.TakeInput(info, where, window_in, have_input);
    const std::size_t layers_before = layers.size();
    dim_pushed = false;
    stats_screens.clear(); // AzaharFrame statspos: GameFrame fills it
    Immersive::SetPlacePreview(false); // AzaharFrame kiuaim: TabMenuFrame says when
    if (menu_shown && move_screens_mode && !swkbd_shown) {
        MoveScreensFrame(rt, info, window_in, have_input, layers); // AzaharVR
    } else if (menu_shown && !(swkbd_shown && swkbd_first)) {
        MenuFrame(rt, info, window_in, have_input, layers);
    } else if (swkbd_shown) {
        SwkbdFrame(rt, info, window_in, have_input, layers); // AzaharFrame kbd
    } else if (game_running) {
        if (picker_shown) {
            picker_shown = false;
        }
        mirror.Hide();
        keyboard.Hide(); // AzaharFrame keyboard
        Input::InputFrame game_in = window_in; // AzaharFrame statspos: without a stats grab
        FilterAfterMenu(game_in);
        // AzaharVR: a PC scheme's grips are L and R: nothing on the way grabs with them (the
        // screens, the immersive screen, the scale chord, Grip Frees Aim); the bridge gets them back.
        pc_grips = {};
        if (bridge.pc().active()) {
            for (int h = 0; h < Input::kNumHands; h++) {
                pc_grips[static_cast<std::size_t>(h)] = game_in.hand[static_cast<std::size_t>(h)].grip;
                game_in.hand[static_cast<std::size_t>(h)].grip = 0.0f;
            }
        }
        GameFrame(rt, info, game_in, have_input, layers);
    } else {
        if (bridge_live) {
            bridge.Release();
            bridge_live = false;
        }
        if (have_input && ModeChord(in)) {
            RequestToggleVr("home");
        }
        if (mirror.Enabled()) {
            WindowFrame(rt, info, window_in, have_input, layers, 0.02f); // AzaharFrame keyboard
        } else {
            PickerFrame(rt, info, window_in, have_input, layers);
        }
    }
    // AzaharFrame vrvis: the help, the buttons and the stats; the beams, dots and models.
    Vis::Window window;
    if (where != Vis::Where::Game) {
        if (where == Vis::Where::Menu && !menu_window) {
            window.shown = false; // AzaharFrame tabmenu: the menu, no help or buttons beside it
        } else if (mirror.Enabled()) {
            const std::size_t dim = dim_pushed ? 1 : 0;
            window.shown = layers.size() > layers_before + dim;
            window.pose = mirror.Pose();
            window.width = mirror.Width();
            window.height = mirror.HeightFor(window.width);
        } else {
            window.shown = picker_shown && picker_chain.has_image;
            window.pose = picker_pose;
            window.width = kPickerWidth;
            window.height = kPickerHeight;
        }
    }
    // AzaharVR statsmenu: the menu's panel (Azahar's window when that is the menu): the stats In
    // Front show beside it. Not the game's keyboard or Move Screens.
    if (where == Vis::Where::Menu && menu_shown && !move_screens_mode &&
        !(swkbd_shown && swkbd_first)) {
        if (!menu_window && tab_menu.IsOpen()) {
            window.menu = {true, tab_menu.Pose(), tab_menu.Width(), tab_menu.Height()};
        } else if (menu_window && window.shown) {
            window.menu = {true, window.pose, window.width, window.height};
        }
    }
    Input::InputFrame vis_in = in; // AzaharFrame polish: the reticle's controller has no beam
    if (reticle_hand >= 0) {
        vis_in.hand[static_cast<std::size_t>(reticle_hand)].reticle = true;
    }
    this->split_ms[1] = since_ms(split_mark);
    split_mark = SplitClock::now();
    GuardDrawnPoses(info, vis_in, have_input); // AzaharFrame ctrlglitch
    visuals.Frame(rt, info, where, window, stats_screens, vis_in, have_input, layers,
                  cursor_chain.handle, dim_chain.handle);
    this->split_ms[2] = since_ms(split_mark);
    AddMouseRing(info, layers); // AzaharFrame padsui
    // Continuous controller rumble for cores that request it (GBA rumble cart / DS Rumble Pak);
    // suppressed whenever the menu or keyboard is open, focus is lost, or no game is running.
    const float rumble_want =
        (game_running && !menu_shown && !swkbd_shown && focused && actions_ok)
            ? GetRumbleStrength()
            : 0.0f;
    if (rumble_want > 0.001f) {
        if (!rumble_active || info.display_time - rumble_last_ns >= 30'000'000) {
            actions.Pulse(info.session, 0, 60'000'000, rumble_want);
            actions.Pulse(info.session, 1, 60'000'000, rumble_want);
            rumble_active = true;
            rumble_last_ns = info.display_time;
        }
    } else if (rumble_active) {
        actions.StopHaptic(info.session, 0);
        actions.StopHaptic(info.session, 1);
        rumble_active = false;
    }
    last_time = info.display_time;
}

// AzaharFrame ctrlglitch: what is drawn of a controller (its model, the weapon in hand, its beam)
// keeps off single-refresh tracking spikes, and the models get the pose for the refresh their
// image is on view (input/pose_guard.h). The pointing and aiming read the poses as reported.
// AZAHARFRAME_XR_POSE_GUARD=0 (live) draws them as reported again, for an A/B; the counts are
// kept and logged either way.
void VrUi::GuardDrawnPoses(const FrameInfo& info, Input::InputFrame& vis_in, bool have_input) {
    const bool guard_on = Common::FrameTestSwitches::Value("AZAHARFRAME_XR_POSE_GUARD").value_or("1") != "0";
    for (std::size_t i = 0; i < pose_guards.size(); i++) {
        Input::HandInput& hand = vis_in.hand[i];
        const bool active = have_input && hand.active;
        const Input::PoseGuard::Out out = pose_guards[i].Step(
            info.display_time, active, hand.track, hand.aim, hand.aim_ahead, hand.ahead_valid);
        if (!active) {
            continue;
        }
        if (guard_on) {
            hand.aim = out.pose;
            hand.aim_ahead = out.ahead;
            hand.ahead_valid = true;
        } else if (!hand.ahead_valid) {
            hand.aim_ahead = hand.aim;
            hand.ahead_valid = true;
        }
    }
    if (pose_guard_log_ns == 0) {
        pose_guard_log_ns = info.display_time;
    }
    if (info.display_time - pose_guard_log_ns < 10'000'000'000LL) {
        return;
    }
    const double seconds = static_cast<double>(info.display_time - pose_guard_log_ns) / 1e9;
    pose_guard_log_ns = info.display_time;
    std::string line;
    bool any = false;
    for (std::size_t i = 0; i < pose_guards.size(); i++) {
        const Input::PoseGuardStats& st = pose_guards[i].Stats();
        any = any || st.tracked + st.inferred > 0;
        line += fmt::format(
            "{}{}: tracked {}, inferred {}, lost {}; off course <0.5/1/2/4/more cm {}/{}/{}/{}/{} "
            "(max {:.1f} cm, {:.1f} deg); held {} ({} refreshes): dropped {}, moved {}",
            i ? "; " : "", i == 0 ? "left" : "right", st.tracked, st.inferred, st.lost,
            st.off_cm[0], st.off_cm[1], st.off_cm[2], st.off_cm[3], st.off_cm[4],
            st.off_max_m * 100.0f, st.off_max_deg, st.holds, st.held_frames, st.dropped, st.jumps);
        pose_guards[i].ResetStats();
    }
    if (any) {
        LOG_INFO(Frontend, "xr: controller tracking over {:.0f} s ({}): {}", seconds,
                 guard_on ? "guard on" : "guard off, AZAHARFRAME_XR_POSE_GUARD=0", line);
    }
}

// AzaharFrame memguard: until a game's screens are live GameFrame does nothing (no mapper), so a
// long or stuck start (a big texture preload) had no way out. Menu or View held 3 s stops the
// game; still running 10 s later (stuck), Azahar quits. frame_xr/startup_escape.h.
void VrUi::StartupEscapeTick(const FrameInfo& info, const Input::InputFrame& in, bool have_input) {
    const bool running = game_running;
    const bool bumper = in.hand[0].bumper || in.hand[1].bumper;
    const bool held = have_input && !menu_shown && (in.menu || in.view) && !bumper;
    const bool starting = running && !info.screens_live;
    switch (startup_escape.Update(starting, running, held, info.display_time)) {
    case StartupEscape::Action::None:
        break;
    case StartupEscape::Action::ShowStopping:
        LOG_INFO(Frontend, "xr: {} held while the game starts (it stops at 3 s)",
                 in.menu ? "Menu" : "View");
        ShowToastText(kStoppingText);
        break;
    case StartupEscape::Action::HideStopping:
        HideToastText(kStoppingText);
        break;
    case StartupEscape::Action::Stop: {
        LOG_WARNING(Frontend, "xr: {} held 3 s while the game starts: stopping the game",
                    in.menu ? "Menu" : "View");
        ShowToastText(kStoppingText);
        std::scoped_lock lock{hooks_mutex};
        if (hooks.stop_game) {
            hooks.stop_game();
        }
        break;
    }
    case StartupEscape::Action::Quit:
        LOG_CRITICAL(Frontend, "xr: the game did not stop within 10 s of the request: quitting");
        Common::FrameCrash::NoteCause(Common::FrameCrash::Cause::Stuck, // AzaharFrame crashreport
                                      "The game didn't stop within 10 s of Menu held");
        std::fprintf(stderr, "azahar: the game did not stop within 10 s of the stop held in VR, "
                             "quitting\n");
        std::fflush(stderr);
        std::_Exit(3);
    }
}

// AzaharFrame kiuwrist: Angel's Aim's Secondary Screen on the off hand's wrist (test switch
// AZAHARFRAME_KIU_WRIST_SCREEN=1; vis/wrist_screen.h), shown while it faces the eyes. Set before
// the screens are asked for: they put the bottom screen there for this frame.
// AzaharFrame kiutoggles: or its setting (vr_kiu_wrist_screen); the switch, when set, wins.
// AzaharFrame kiuaim: a function of its own, for the game's frame and for the menu's while its
// Bottom Screen page is open (Immersive::SetPlacePreview).
void VrUi::PlaceWristScreen(const FrameInfo& info, const Input::InputFrame& in) {
    const ViewPose head_view = LatestViewPose();
    // AzaharFrame kiu131: Bottom Screen: Wrist (or its old setting, or the switch), on the
    // Wrist Side chosen, at Bottom Screen Size.
    const Kiu::FirstPerson::BottomNow bottom = Kiu::FirstPerson::BottomScreenNow();
    // AzaharVR: Screen Layout: Wrist, for any game, and in Immersive Mode whatever the layout;
    // Angel's Aim has its own.
    // No tracked hand for 2 s (a gamepad, or the controller put down): Stacked's place until
    // it is back.
    const Input::Hand hand =
        Vis::WristScreenHand(Settings::values.vr_motion_controls.GetValue());
    const Input::HandInput& off = in.hand[static_cast<std::size_t>(Input::HandIndex(hand))];
    if (off.active) {
        wrist_hand_seen = info.display_time;
    }
    constexpr int64_t kNoHandNs = 2'000'000'000;
    const bool is_wrist_setting =
        Settings::RunningGraphics().screen_layout.GetValue() == Rig::kLayoutWrist;
    const bool layout_wrist =
        !Kiu::FirstPerson::AngelsAim() &&
        (is_wrist_setting || (!screen_view.bottom_focus() && Immersive::Engaged())) &&
        wrist_hand_seen != 0 && info.display_time - wrist_hand_seen < kNoHandNs;
    Immersive::SetWristLayout(layout_wrist);
    const bool wanted =
        head_view.valid &&
        (layout_wrist || (Kiu::FirstPerson::AngelsAim() &&
                          bottom.mode == Kiu::FirstPerson::BottomScreen::Wrist));
    const float scale =
        layout_wrist
            ? Kiu::FirstPerson::BottomScaleFor(Settings::values.vr_wrist_screen_size.GetValue())
            : bottom.scale;
    // AzaharFrame kiuaim: from the back of the wrist, whatever Wrist Side is.
    const Vis::WristStart start = Vis::WristStartFor(
        static_cast<int>(layout_wrist ? Settings::values.vr_wrist_screen_angle.GetValue()
                                      : Settings::values.vr_kiu_wrist_angle.GetValue()),
        Vis::WristSideFrom(Settings::values.vr_wrist_side.GetValue()),
        Vis::WristAbsSwitchOn(Common::FrameTestSwitches::Value(Vis::kKiuWristAbsSwitch)));
    const Vis::WristSide side = start.side;
    const float wrist_w = Vis::kWristScreenWidth * scale;
    const float wrist_h = Vis::kWristScreenHeight * scale;
    const bool beside_stats = hand == Input::Hand::Left && visuals.StatsOnWrist();
    // AzaharFrame kiu140: past Pit's Arm, where it was drawn on that hand last frame.
    Vis::WristAt at =
        Vis::WristAtFor(start.angle_deg,
                        layout_wrist
                            ? Vis::WristAlongFromArm(Settings::values.vr_wrist_screen_arm.GetValue())
                            : Settings::values.vr_kiu_wrist_along.GetValue());
    if (float radius = 0.0f;
        pit_arm_hand == Input::HandIndex(hand) &&
        visuals.PitForearm(Input::HandIndex(hand), &at.wrist, &at.elbow, &radius)) {
        at.arm = true;
        at.out_m = Vis::WristOutFor(radius);
    }
    const Vis::WristScreen::Out w =
        wrist_screen.Update(wanted, off.active, off.aim, hand, beside_stats,
                            ToInput(head_view.head).position, side, wrist_w,
                            at, // AzaharFrame kiu140
                            Input::Rotate(ToInput(head_view.head).orientation, {0, 1, 0}));
    wrist_on = w.shown;
    { // AzaharFrame kiupowers: the hands the powers go over and stay clear of
        const Input::HandInput& aiming =
            in.hand[static_cast<std::size_t>(Input::HandIndex(Input::OtherHand(hand)))];
        Kiu::Powers::SetHands({off.active, off.aim, aiming.active, aiming.aim});
    }
    wrist_wanted = wanted; // AzaharFrame kiupanel
    Immersive::SetWristScreen(w.shown, ToXr(w.pose), {wrist_w, wrist_h}, info.display_time);
    if (w.changed && wrist_logs < 200) {
        wrist_logs++;
        const Input::Vec3f to = Input::Normalized(ToInput(head_view.head).position - w.pose.position);
        LOG_INFO(Frontend,
                 "xr: the Secondary Screen on the {} wrist {} (facing {:.1f} "
                 "deg, {:.2f} m from the eyes, {:.1f} x {:.1f} deg; at {:.3f}, {:.3f}, {:.3f}, "
                 "to the eyes {:.2f}, {:.2f}, {:.2f}; {} of the wrist, {:.2f} m wide{})",
                 hand == Input::Hand::Left ? "left" : "right",
                 w.shown ? "shown" : "hidden", w.facing_deg, w.distance_m,
                 w.distance_m > 0.0f
                     ? 2.0f * std::atan(0.5f * wrist_w / w.distance_m) * 57.2958f
                     : 0.0f,
                 w.distance_m > 0.0f
                     ? 2.0f * std::atan(0.5f * wrist_h / w.distance_m) * 57.2958f
                     : 0.0f,
                 w.pose.position.x, w.pose.position.y, w.pose.position.z, to.x, to.y, to.z,
                 side == Vis::WristSide::Back ? "back" : "inside", wrist_w,
                 beside_stats ? "; beside the wrist stats" : "");
    }
}

void VrUi::GameFrame(Runtime& rt, const FrameInfo& info, const Input::InputFrame& input,
                     bool have_input, std::vector<Quad>& layers) {
    if (!have_input || !info.screens_live) {
        Immersive::SetWristLayout(false); // AzaharVR: Screen Layout: Wrist: Stacked's place
        if (bridge_live) {
            bridge.Release();
            bridge_live = false;
        }
        nudger.Reset(); // AzaharFrame vrsize
        was_holding = false;
        recoil.Reset(); // AzaharFrame kiugyro
        shot_recoil.Reset(); // AzaharFrame kiuguns
        muzzle_flash.Reset(); // AzaharFrame kiuflash
        Kiu::SetWanted(false, false);
        return;
    }
    // AzaharVR sidepanel: without the grip and the stick that hold the Side Panel, for all below.
    Input::InputFrame in = input;
    HoldSidePanel(rt, info, in);
    PlaceWristScreen(info, in); // AzaharFrame kiuwrist, before the screens are asked for
    ScreenPlacement place = GetScreenPlacement();
    // The screens where they are drawn this frame (immersive.cpp) are the two slots (main,
    // secondary; AzaharFrame screenswap): the focus says which screen is in which, and the
    // pointer and the touch follow them. A hidden screen or the immersive screen is not a target.
    const bool managed = Immersive::CanToggleBottom();
    const Immersive::ScreenLayers shown =
        Immersive::Screens(info.local_space, info.view_space, DrawnScreenPlacement());
    // Lock to Head: the stored place (`place`) is relative to this; the grip moves that one.
    const std::optional<XrPosef> locked_at = HeadLockedAt();
    const bool head_locked = locked_at.has_value();
    const Input::Posef to_stored =
        head_locked ? Input::Inverse(ToInput(*locked_at)) : Input::Posef{};
    const Input::PanelQuad main_slot{ToInput(shown.top_pose[0]), shown.top_size[0].width,
                                     shown.top_size[0].height, shown.show_top && shown.top_pointable};
    // AzaharFrame kiupanel: a bottom screen for reading only (Angel's Aim's talk panel) is no
    // target either.
    const Input::PanelQuad secondary_slot{ToInput(shown.bottom_pose), shown.bottom_size.width,
                                          shown.bottom_size.height,
                                          shown.show_bottom && shown.bottom_pointable};
    Input::ScreenQuads quads = screen_view.Layout(main_slot, secondary_slot, managed);
    // AzaharFrame curve: the pointer, the touch and the drag hit the screens as they are drawn.
    BendScreens(quads, shown);
    Input::PanelGeometry panels;
    panels.top = quads.top;
    panels.bottom = quads.bottom;
    panels.bottom_toggle_enabled = managed;
    // AzaharFrame kiuwrist: the wrist screen is touched, never grabbed (it goes with the hand).
    // AzaharVR ds-follow3d: when swapped, the top screen occupies the Secondary (wrist) slot.
    panels.bottom_fixed = shown.bottom_on_wrist && !screen_view.bottom_focus();
    panels.top_fixed = shown.bottom_on_wrist && screen_view.bottom_focus();
    panels.no_drag = shown.screens_fixed; // AzaharFrame kiu1s
    panels.head_locked = head_locked;
    // AzaharFrame statspos: the beam stops at the stats in front of the screens; the stats are
    // never placed behind the screens as drawn, the immersive one too.
    panels.occluder = visuals.StatsOccluder();
    stats_screens = {quads.top, quads.bottom};
    if (shown.bottom_on_wrist) {
        (screen_view.bottom_focus() ? stats_screens.front() : stats_screens.back()).visible =
            false; // AzaharFrame kiuwrist: it goes with the hand
    }
    if (shown.show_top && !shown.top_pointable) {
        Input::Posef top = ToInput(shown.top_pose[0]);
        if (shown.top_space == info.view_space) {
            const Input::Posef head = ToInput(LatestViewPose().head);
            top = {Input::Normalized(Input::Multiply(head.orientation, top.orientation)),
                   Input::Transform(head, top.position)};
        }
        stats_screens.push_back({top, shown.top_size[0].width, shown.top_size[0].height, true});
    }
    if (const Input::PanelQuad side = rt.pokedaisy_layer.SidePanelQuad(); side.visible) {
        stats_screens.push_back(side);
    }
    // While the immersive screen is on view the grips move it, not the mapper. The bottom
    // screen in focus pauses immersive mode (SetBottomFocused below), so the grips move the
    // normal screens then.
    Input::InputFrame game_in = in;
    // AzaharFrame kiu131: Bottom Screen: Persistent. A grip closed with that hand's beam on it
    // holds it: it follows the beam about the eyes, in the view's frame (it goes with the head),
    // and is saved for the game when let go. That grip is taken out of the game's input while it
    // holds (neither Grip Frees Aim nor the fixed screen's toast sees it); a grip closed anywhere
    // else keeps its meaning.
    // AzaharFrame kiu140: the off hand's grip holds it from anywhere, no beam needed, and while
    // either hand holds it that hand's stick sizes it (Bottom Screen Size; the stick does not reach
    // the game). A grip that only closes moves nothing (vis/panel_hold.h).
    bool bottom_held = false;
    {
        const ViewPose view = LatestViewPose();
        const Input::PanelQuad panel{ToInput(shown.bottom_pose), shown.bottom_size.width,
                                     shown.bottom_size.height,
                                     shown.show_bottom && shown.bottom_persistent};
        const Input::Posef head = ToInput(view.head);
        const Input::Posef to_head = Input::Inverse(head);
        const auto in_head = [&](const Input::Ray& r) {
            return Input::Ray{Input::Transform(to_head, r.origin),
                              Input::Rotate(to_head.orientation, r.direction)};
        };
        for (int h = 0; h < 2; h++) {
            const Input::HandInput& hand = in.hand[static_cast<std::size_t>(h)];
            const bool was = bottom_grip_down[h];
            bottom_grip_down[h] = was ? hand.grip > Immersive::Layout::kGripRelease
                                      : hand.grip > Immersive::Layout::kGripPress;
            if (bottom_grab_hand < 0 && bottom_grip_down[h] && !was && panel.visible &&
                hand.active && view.valid) {
                const Input::Ray ray = Input::RayFromPose(hand.aim);
                const Input::QuadHit hit = Input::IntersectQuad(ray, panel);
                const bool off_hand =
                    h == Input::HandIndex(Vis::WristScreenHand(
                             Settings::values.vr_motion_controls.GetValue()));
                if (hit.in_bounds || off_hand) {
                    const Input::Posef local{Input::Normalized(Input::Multiply(
                                                 to_head.orientation, panel.pose.orientation)),
                                             Input::Transform(to_head, panel.pose.position)};
                    const Kiu::FirstPerson::BottomNow b = Kiu::FirstPerson::BottomScreenNow();
                    bottom_hold.Begin(local, in_head(ray), Kiu::FirstPerson::kTalkDistanceM,
                                      b.scale * 100.0f);
                    bottom_grab_hand = h;
                    bottom_grab_right = b.right_deg;
                    bottom_grab_down = b.down_deg;
                    LOG_INFO(Frontend, "xr: Angel's Aim: the Bottom Screen held by the {} grip{}",
                             h == 0 ? "left" : "right", hit.in_bounds ? "" : " (the off hand)");
                }
            }
        }
        if (bottom_grab_hand >= 0) {
            const std::size_t h = static_cast<std::size_t>(bottom_grab_hand);
            const Kiu::FirstPerson::BottomNow b = Kiu::FirstPerson::BottomScreenNow();
            if (!bottom_grip_down[h] || !panel.visible || !in.hand[h].active || !view.valid) {
                // Let go (or gone): what changed is saved for this game.
                MenuRequest r;
                r.command = MenuCommand::SetSetting;
                r.per_game = GameTitleId() != 0;
                {
                    std::scoped_lock lock{hooks_mutex};
                    if (hooks.menu_request && bottom_hold.moved()) {
                        r.setting = MenuSetting::KiuBottomX;
                        r.value = static_cast<int>(std::lround(bottom_grab_right * 10.0f));
                        hooks.menu_request(r);
                        r.setting = MenuSetting::KiuBottomY;
                        r.value = static_cast<int>(std::lround(bottom_grab_down * 10.0f));
                        hooks.menu_request(r);
                    }
                    if (hooks.menu_request && bottom_hold.sized()) {
                        r.setting = MenuSetting::KiuBottomSize;
                        r.value = static_cast<int>(bottom_hold.SizePercent());
                        hooks.menu_request(r);
                    }
                }
                LOG_INFO(Frontend,
                         "xr: Angel's Aim: the Bottom Screen let go at {:.1f} deg right, {:.1f} "
                         "deg down of its place, {}% (moved {}, sized {})",
                         bottom_grab_right, bottom_grab_down, bottom_hold.SizePercent(),
                         bottom_hold.moved(), bottom_hold.sized());
                bottom_grab_hand = -1;
            } else {
                const Input::Vec3f dir = bottom_hold.Update(
                    in_head(Input::RayFromPose(in.hand[h].aim)), in.hand[h].stick.x,
                    in.hand[h].stick.y,
                    last_time ? static_cast<float>(info.display_time - last_time) * 1e-9f : 0.0f);
                constexpr float kToDeg = 57.29578f;
                if (bottom_hold.moved()) {
                    bottom_grab_right = std::clamp(-Vis::YawOf(dir) * kToDeg,
                                                   -Kiu::FirstPerson::kBottomMaxRightDeg,
                                                   Kiu::FirstPerson::kBottomMaxRightDeg);
                    bottom_grab_down = std::clamp(-Vis::PitchOf(dir) * kToDeg - b.place.down_deg,
                                                  -Kiu::FirstPerson::kBottomMaxUpDeg,
                                                  Kiu::FirstPerson::kBottomMaxDownDeg);
                }
                // Live (this thread draws it); per game, as the menu's rows are.
                auto& v = Settings::values;
                if (GameTitleId() != 0) {
                    v.vr_kiu_bottom_x.SetGlobal(false);
                    v.vr_kiu_bottom_y.SetGlobal(false);
                }
                v.vr_kiu_bottom_x.SetValue(bottom_grab_right);
                v.vr_kiu_bottom_y.SetValue(bottom_grab_down);
                if (bottom_hold.sized()) {
                    if (GameTitleId() != 0) {
                        v.vr_kiu_bottom_size.SetGlobal(false);
                    }
                    v.vr_kiu_bottom_size.SetValue(bottom_hold.SizePercent());
                }
                game_in.hand[h].grip = 0.0f;
                game_in.hand[h].stick = {};
                bottom_held = true;
            }
        }
    }
    // AzaharFrame mouse: Bottom Screen Reticle: the chosen controller aims the bottom screen and
    // its trigger touches there; its trigger and grip reach neither the mapper (no ZL or ZR, no
    // beam touch, no grab) nor the immersive screen. Its grip re-zeroes (reticle.h).
    // AzaharFrame input2: Headset: the head aims, either trigger touches (both triggers are the
    // reticle's then), the grips keep their jobs; Recentre re-zeroes.
    Input::ReticleSample reticle_sample;
    // AzaharFrame kiugyro: Gyro Aim (input/gyro_aim.h). Its controller's grip pauses it and
    // grabs nothing (as the reticle's grip; the other controller still grabs, moves and sizes
    // the screens); the Bottom Screen Reticle steps aside meanwhile (its setting is kept), so the
    // trigger is ZL/ZR (the mod fires with them) and never a touch, which would stop the mod's
    // aim.
    Input::GyroAimFrame gyro_aim_frame;
    int gyro_aim_hand = -1; // its controller (not the headset), while on
    Input::LightGunTarget aim_hit; // AzaharFrame kiuaim2: Direct Aim's ray on the top screen
    {
        gyro_aim_frame.mode = GetCoreCapabilities().has_gyro
                                  ? Input::GyroAimModeFrom(Settings::values.vr_gyro_aim.GetValue())
                                  : Input::GyroAimMode::Off;
        // AzaharFrame kiufire: Trigger Layout, Kid Icarus: Uprising only.
        gyro_aim_frame.kiu_fire_and_power =
            Settings::values.vr_kiu_trigger_layout.GetValue() == Input::KiuTriggers::kFireAndPower &&
            Kiu::IsKidIcarus(GameTitleId());
        // AzaharFrame kiupowers: in an air battle the bumpers send nothing.
        gyro_aim_frame.kiu_air = gyro_aim_frame.kiu_fire_and_power && Kiu::Powers::AirNoBumpers();
        const uint32_t aim_source =
            Input::GyroAimSource(Settings::values.vr_motion_controls.GetValue());
        const bool on = gyro_aim_frame.mode != Input::GyroAimMode::Off;
        const int logged = on ? static_cast<int>(gyro_aim_frame.mode) * 4 +
                                    static_cast<int>(aim_source)
                              : 0;
        if (logged != gyro_aim_logged) {
            gyro_aim_logged = logged;
            static constexpr const char* kModes[] = {"off", "Gyro", "Light Gun"};
            static constexpr const char* kSources[] = {"", "right controller", "left controller",
                                                       "headset"};
            LOG_INFO(Frontend, "xr: Gyro Aim: {}{}{}", kModes[static_cast<int>(gyro_aim_frame.mode)],
                     on ? ", " : "", on ? kSources[aim_source & 3u] : "");
        }
        if (on && aim_source != 3) {
            gyro_aim_hand = Input::HandIndex(aim_source == 2 ? Input::Hand::Left : Input::Hand::Right);
            // AzaharFrame fixc: the aiming controller's grip alone (the other keeps its own).
            // 1.2.0 RC2 (the owner): while the other controller's grip is held (moving a
            // screen), the aiming controller is free: its grip is left to the screens (both
            // grips, a second hand on the screen) and its aim unlocked.
            // AzaharFrame kiu140: the off hand's grip on the Bottom Screen leaves the aim locked.
            const bool other_holds = other_grip_clutch.Update(
                bottom_held ? game_in.hand[static_cast<std::size_t>(1 - gyro_aim_hand)].grip
                            : in.hand[static_cast<std::size_t>(1 - gyro_aim_hand)].grip);
            const float aim_grip_value =
                Input::TakeAimGrip(game_in, gyro_aim_hand, /*leave=*/other_holds);
            if (gyro_aim_frame.mode == Input::GyroAimMode::LightGun) {
                // AzaharFrame kiuaim3: Grip Frees Aim: Hold (free while held, as the pause was)
                // or Toggle (a press frees, the next locks; a short toast each time). A press
                // with the other controller's grip down keeps both grips' own meaning (the
                // immersive screen's shape): it toggles nothing. Check Aim keeps the aim locked.
                const float other =
                    in.hand[static_cast<std::size_t>(1 - gyro_aim_hand)].grip;
                const Input::AimGrip::Out g = aim_grip.Update(
                    aim_grip_value, other > Immersive::Layout::kGripPress,
                    Input::AimGripModeFrom(Settings::values.vr_light_gun_grip.GetValue()),
                    check_flow.active());
                gyro_aim_frame.clutch = g.free || other_holds;
                if (g.toggled) {
                    ShowToastText(g.free ? Input::kAimUnlockedToast : Input::kAimLockedToast);
                    LOG_INFO(Frontend, "xr: Direct Aim: {} (Grip Frees Aim: Toggle)",
                             g.free ? "unlocked" : "locked");
                }
                gyro_clutch.Reset();
            } else {
                gyro_aim_frame.clutch = gyro_clutch.Update(aim_grip_value);
                aim_grip.Reset();
            }
        } else {
            gyro_clutch.Reset();
            aim_grip.Reset();
            other_grip_clutch.Reset();
        }
        if (gyro_aim_frame.clutch != gyro_clutch_logged) {
            gyro_clutch_logged = gyro_aim_frame.clutch;
            LOG_DEBUG(Frontend, "xr: Gyro Aim: {}", gyro_clutch_logged ? "paused" : "resumed");
        }
        // AzaharFrame kiuaim2: Direct Aim's one ray (input/gyro_aim.h AimRay): from the weapon's
        // muzzle while it is drawn in the hand, else the controller's aim pose (the head's with
        // Headset), along the pose's pointing direction. The laser sight is drawn along it and
        // the reticle goes where it hits the top screen; the bottom screen takes it for touches.
        if (gyro_aim_frame.mode == Input::GyroAimMode::LightGun) {
            if (gyro_aim_hand >= 0) {
                const Input::HandInput& hand = in.hand[static_cast<std::size_t>(gyro_aim_hand)];
                // AzaharFrame kiuaim3: Keep Reticle on Screen while the aim is locked (not freed
                // by the grip): off the top screen, its nearest edge (input/gyro_aim.h
                // LockedTargetFor); the bottom screen is not touched by this controller then.
                const bool lock =
                    Settings::values.vr_light_gun_lock.GetValue() && !gyro_aim_frame.clutch &&
                    !Immersive::GameMenu() && // AzaharFrame kiu1s: no aim to hold, it points
                    !shown.pause_panel;
                if (hand.active) {
                    // AzaharFrame kiuinteg: along the weapon's own axis as held (the owner's
                    // option A), or the controller's line with AZAHARFRAME_ANGELS_AIM_RAY=hand.
                    const Input::Ray ray = Input::AngelsAimRay(
                        hand.aim, visuals.WeaponMuzzle(gyro_aim_hand),
                        visuals.WeaponAxis(gyro_aim_hand),
                        Input::AimRayFromSwitch(
                            Common::FrameTestSwitches::Value(Input::kAimRaySwitch)));
                    aim_hit = lock ? Input::LockedTargetFor(ray, panels.top)
                                   : Input::LightGunTargetFor(ray, panels.top, &panels.bottom);
                }
                Input::LockAim(game_in, gyro_aim_hand, lock && panels.top.visible);
                const bool resting = aim_hit.valid && aim_hit.resting;
                if (resting != aim_rest_logged) {
                    aim_rest_logged = resting;
                    LOG_INFO(Frontend,
                             "xr: Direct Aim: {} ({:.0f} deg past the top screen's edge; no turn "
                             "past {:.0f} deg)",
                             resting ? "resting at the edge" : "aiming again", aim_hit.past_deg,
                             Input::kRestingPastDeg);
                }
            } else if (aim_source == 3) {
                const ViewPose head_view = LatestViewPose();
                if (head_view.valid) {
                    aim_hit = Input::LightGunTargetFor(
                        Input::RayFromPose(ToInput(head_view.head)), panels.top, &panels.bottom);
                }
            }
        }
        // AzaharFrame kiuvr: Kid Icarus: Uprising's first person test switch: the aiming hand's
        // ray in the room (the same one ray, from the weapon's muzzle along its axis while it is
        // drawn; the right hand's when no controller aims), for the emulation thread's
        // room <-> game transform (kiu_first_person.h).
        if (Kiu::FirstPerson::ForTitle(GameTitleId())) {
            const int fp_hand = gyro_aim_hand >= 0 ? gyro_aim_hand
                                                   : Input::HandIndex(Input::Hand::Right);
            const Input::HandInput& hand = in.hand[static_cast<std::size_t>(fp_hand)];
            Kiu::FirstPerson::Hand fp;
            if (hand.active) {
                const auto muzzle = visuals.WeaponMuzzle(fp_hand);
                const Input::Ray ray = Input::AngelsAimRay(
                    hand.aim, muzzle, visuals.WeaponAxis(fp_hand),
                    Input::AimRayFromSwitch(
                        Common::FrameTestSwitches::Value(Input::kAimRaySwitch)));
                fp.valid = true;
                fp.origin = {ray.origin.x, ray.origin.y, ray.origin.z};
                fp.direction = {ray.direction.x, ray.direction.y, ray.direction.z};
                fp.muzzle = muzzle.has_value();
            }
            // AzaharFrame kiupanel: the beam on Angel's Aim's wrist screen (the hit its touch
            // takes) holds the aim, the reticle and the shots on the ray from before it got there
            // (vis/wrist_screen.h WristAimHold, AZAHARFRAME_KIU_WRIST_HOLD).
            const bool on_wrist =
                shown.bottom_on_wrist && hand.active &&
                Input::PanelUnderRay(Input::RayFromPose(hand.aim), panels) == Input::Panel::Bottom &&
                Vis::WristHoldSwitchOn(Common::FrameTestSwitches::Value(Vis::kKiuWristHoldSwitch));
            const Vis::WristAimHold::Out held =
                wrist_aim_hold.Update(on_wrist, static_cast<int64_t>(info.display_time));
            if (held.changed && wrist_logs < 200) {
                wrist_logs++;
                LOG_INFO(Frontend, "xr: Angel's Aim: the aim {} (the beam {} the wrist screen)",
                         held.hold ? "held" : "free again", on_wrist ? "on" : "off");
            }
            if (held.hold && wrist_held_hand.valid) {
                Kiu::FirstPerson::PublishHand(wrist_held_hand);
            } else {
                Kiu::FirstPerson::PublishHand(fp);
                wrist_held_hand = fp;
            }
        }
        // AzaharFrame kiuaim2: Check Aim (input/gyro_aim.h AimMap): the game's own map, read and
        // checked once per game, and its steps (a target over the top screen, the aiming
        // controller's trigger with the reticle on it; that trigger fires nothing meanwhile).
        const uint64_t title = GameTitleId();
        if (title != aim_map_title) {
            aim_map_title = title;
            aim_map = LoadAimMap(title);
            check_flow.Stop();
        }
        if (check_flow.active() && gyro_aim_frame.mode != Input::GyroAimMode::LightGun) {
            check_flow.Stop();
            LOG_INFO(Frontend, "xr: Check Aim: stopped (Direct Aim is off)");
        }
        if (check_flow.active()) {
            gyro_aim_frame.checking = true;
            float trigger = 0.0f;
            for (int h = 0; h < Input::kNumHands; h++) {
                if (gyro_aim_hand < 0 || h == gyro_aim_hand) {
                    trigger = std::max(trigger, in.hand[static_cast<std::size_t>(h)].trigger);
                    game_in.hand[static_cast<std::size_t>(h)].trigger = 0.0f;
                }
            }
            const bool held = check_trigger.Update(trigger);
            const bool pulled = held && !check_trigger_was;
            check_trigger_was = held;
            // Where Direct Aim writes the reticle now (no map meanwhile): the hit, kept where
            // the reticle can go.
            Input::LightGunTarget written = aim_hit;
            const Input::ReticleReading reading = Kiu::LastReading();
            if (written.valid && reading.valid) {
                const Input::AimRegion reach = Input::ReachableRegion(reading);
                written.u = std::clamp(written.u, reach.u0, reach.u1);
                written.v = std::clamp(written.v, reach.v0, reach.v1);
            }
            const int at = check_flow.step();
            const Input::AimCheckFlow::Out step = check_flow.Update(pulled, written);
            if (pulled) {
                LOG_INFO(Frontend, "xr: Check Aim: target {} at {:.4f}, {:.4f}: written {:.4f}, "
                                   "{:.4f}{}",
                         at + 1, check_flow.targets()[static_cast<std::size_t>(at)].x,
                         check_flow.targets()[static_cast<std::size_t>(at)].y, written.u,
                         written.v, step.retry ? " (asked again)" : step.restart ? " (from the start)" : "");
            }
            if (step.done) {
                if (step.result) {
                    aim_map = *step.result;
                    SaveAimMap(title, aim_map);
                    ShowToastText(Input::AimCheckedToast(aim_map.error_px), ToastTime::Long);
                } else {
                    LOG_INFO(Frontend, "xr: Check Aim: the points did not fit, nothing saved");
                    ShowToastText(Input::kAimCheckFailedToast, ToastTime::Long);
                }
            } else if (check_prompt) {
                check_prompt = false;
                ShowToastText(Input::kAimCheckStartToast, ToastTime::Long);
            } else if (step.changed) {
                ShowToastText(Input::AimCheckStepToast(check_flow.step()));
            } else if (step.retry) {
                ShowToastText(Input::kAimCheckRetryToast, ToastTime::Long);
            } else if (step.restart) {
                ShowToastText(Input::kAimCheckFailedToast, ToastTime::Long);
            }
            if (check_flow.active()) {
                const Input::Vec2f t = check_flow.targets()[static_cast<std::size_t>(check_flow.step())];
                visuals.SetAimTarget(Input::PointOnQuad(panels.top, t.x, t.y),
                                     Vis::AimTargetSize(panels.top.width_m));
            }
        }
        gyro_aim_frame.target =
            gyro_aim_frame.checking ? aim_hit : Input::ApplyAimMap(aim_map, aim_hit);
    }
    {
        Input::ReticleHand source =
            Input::ReticleHandFrom(Settings::values.vr_bottom_screen_reticle.GetValue());
        if (gyro_aim_frame.mode != Input::GyroAimMode::Off) {
            source = Input::ReticleHand::Off; // AzaharFrame kiugyro: steps aside, setting kept
        }
        const int rs = static_cast<int>(source);
        if (rs != reticle_hand_logged) {
            reticle_hand_logged = rs;
            static constexpr const char* kNames[] = {"off", "left", "right", "headset", "eye_gaze"};
            LOG_INFO(Frontend, "xr: Bottom Screen Reticle: {}",
                     kNames[std::clamp(rs, 0, 4)]);
            if (source != Input::ReticleHand::Off &&
                !Settings::values.vr_hint_reticle_shown.GetValue()) {
                // Once per install: what the controller does now.
                Settings::values.vr_hint_reticle_shown.SetValue(true);
                ShowToastText(source == Input::ReticleHand::EyeGaze   ? Input::kReticleEyeGazeHint
                              : source == Input::ReticleHand::Headset ? Input::kReticleHeadHint
                                                                      : Input::kReticleHint,
                              ToastTime::Long); // AzaharFrame ui3
                SaveVrSettingSoon();
            }
        }
        if (Input::TakeReticleRezero()) {
            reticle.Rezero();
        }
        const int rh = Input::ReticleHandIndex(source);
        if (source == Input::ReticleHand::EyeGaze) {
            reticle.Reset();
            const ViewPose head_view = LatestViewPose();
            float tx = 0.0f, ty = 0.0f;
            bool on_bottom = false;
            const bool eyes_seen = head_view.valid && VideoCore::Gaze::Tangents(tx, ty);
            if (eyes_seen && panels.bottom.visible) {
                const Input::Posef hp = ToInput(head_view.head);
                const Input::Ray gaze_ray{
                    hp.position,
                    Input::Rotate(hp.orientation, Input::Normalized(Input::Vec3f{tx, ty, -1.0f}))};
                const Input::QuadHit hit = Input::IntersectQuad(gaze_ray, panels.bottom);
                if (hit.on_plane && hit.u >= -0.05f && hit.u <= 1.05f && hit.v >= -0.05f &&
                    hit.v <= 1.05f) {
                    eye_reticle_pt = {std::clamp(hit.u, 0.0f, 1.0f),
                                      std::clamp(hit.v, 0.0f, 1.0f)};
                    eye_reticle_seen_ns = in.time_ns;
                    on_bottom = true;
                }
            }
            // Brief 150 ms blink hold while actively touching so a blink mid-click never drops.
            constexpr int64_t kBlinkHoldNs = 150'000'000;
            const bool recent =
                eye_reticle_seen_ns > 0 && (in.time_ns - eye_reticle_seen_ns) <= kBlinkHoldNs;
            const bool active = on_bottom || (eye_reticle_down && recent);
            // Pulled in a blink: it's where the eyes were (for a blink's time, no longer)
            constexpr int64_t kBlinkNs = 500'000'000;
            if (eyes_seen) {
                eye_on_bottom = on_bottom;
            } else if (in.time_ns - eye_reticle_seen_ns > kBlinkNs || !panels.bottom.visible) {
                eye_on_bottom = false;
            }
            // The triggers are the game's while the eyes are on the top screen; one already held
            // stays whose it was.
            const Input::GazeTriggers::Out held = gaze_triggers.Update(
                {game_in.hand[0].trigger, game_in.hand[1].trigger},
                {game_in.hand[0].trackpad_force, game_in.hand[1].trackpad_force}, active,
                active || eye_on_bottom);
            eye_reticle_down = held.touch;
            if (active) {
                reticle_sample = {true, eye_reticle_pt, eye_reticle_down};
            }
            for (std::size_t h = 0; h < held.swallow.size(); h++) {
                if (held.swallow[h]) {
                    game_in.hand[h].trigger = 0.0f;
                }
            }
        } else if (source != Input::ReticleHand::Off) {
            eye_reticle_down = false;
            gaze_triggers.Reset();
            const ViewPose head_view = LatestViewPose();
            const Input::Quatf head = ToInput(head_view.head).orientation;
            Input::ReticleAim aim =
                rh >= 0 ? Input::ReticleAimOf(game_in.hand[static_cast<std::size_t>(rh)])
                        : Input::ReticleHeadAim(head_view.valid, head, game_in.hand[0],
                                                game_in.hand[1]);
            // AzaharFrame fixes7: Aim Only While Pressed, Right Stick Moves Touch (reticle.h).
            // The right stick is the reticle's then, not the C-Stick; not while a grip holds a
            // screen (the stick moves and sizes it then). AzaharFrame kiu: off, the C-Stick is
            // the stick as it is (SplitReticleStick).
            Input::ReticleModes modes;
            modes.center_until_pressed = Settings::values.vr_reticle_center_until_pressed.GetValue();
            const bool holding = Immersive::HoldingScreen() || bridge.mapper().DragActive();
            const bool stick_on = Settings::values.vr_reticle_stick_moves.GetValue();
            modes.stick_moves = stick_on && !holding;
            // AzaharFrame kiu: C-Stick at Edge (reticle.h); not while a grip holds a screen.
            // AzaharFrame kiu2: while it is on the point follows the edges (Follow) whatever At
            // Edge says, so Snap to Middle never pulls it out of the band; the setting is kept.
            // AzaharFrame kiugyro: shelved: only with AZAHARFRAME_CSTICK_EDGE=1 (test_switches.h).
            const bool edge_on = TestSwitches::CStickEdgeOn(
                Common::FrameTestSwitches::Value(TestSwitches::kCStickEdgeSwitch),
                Settings::values.vr_reticle_edge_cstick.GetValue());
            const Input::ReticleEdge at_edge =
                edge_on ? Input::ReticleEdge::Follow
                        : Input::ReticleEdgeFrom(Settings::values.vr_reticle_at_edge.GetValue());
            Input::HandInput& right = game_in.hand[static_cast<std::size_t>(
                Input::HandIndex(Input::Hand::Right))];
            aim.stick = Input::SplitReticleStick(modes.stick_moves, true, right.stick).to_reticle;
            const float half_width = Input::ReticleHalfWidthDeg(
                source, Settings::values.vr_reticle_speed.GetValue()); // AzaharFrame reticle
            const Input::ReticleFrame rf = reticle.Update(
                aim, true, half_width, in.time_ns, at_edge, modes);
            right.stick = Input::SplitReticleStick(modes.stick_moves, rf.on, right.stick).to_game;
            const int modes_now =
                (modes.center_until_pressed ? 1 : 0) | (stick_on ? 2 : 0) | (edge_on ? 4 : 0);
            if (modes_now != reticle_modes_logged) {
                reticle_modes_logged = modes_now;
                LOG_INFO(Frontend,
                         "xr: Bottom Screen Reticle: Aim Only While Pressed {}, Right Stick Moves "
                         "Touch {}, C-Stick at Edge {}",
                         modes.center_until_pressed ? "on" : "off", stick_on ? "on" : "off",
                         edge_on ? "on" : "off");
            }
            if (rf.rezeroed) {
                LOG_INFO(Frontend, "xr: Bottom Screen Reticle: re-zeroed");
            }
            reticle_sample = {rf.on, rf.point, rf.down};
            if (edge_on && !holding) {
                reticle_sample.edge_band = Input::ReticleEdgeBandFor(half_width);
            }
            if (rf.on && rh >= 0) {
                Input::HandInput& hand = game_in.hand[static_cast<std::size_t>(rh)];
                hand.trigger = 0.0f;
                hand.grip = 0.0f;
            } else if (rf.on) {
                for (Input::HandInput& hand : game_in.hand) {
                    hand.trigger = 0.0f;
                }
            }
        } else {
            reticle.Reset();
        }
    }
    rt.pokedaisy_layer.HandleSidePanelInput(game_in, have_input);
    Immersive::OnGameInput(game_in); // immersive.cpp
    // AzaharFrame fovonce: Set Once wrote the game's Immersive Game FOV: its file gets it.
    if (const std::optional<int> fov = Immersive::TakeMeasuredFov()) {
        MenuRequest r;
        r.command = MenuCommand::SetSetting;
        r.setting = MenuSetting::MeasuredGameFov;
        r.value = *fov;
        r.per_game = true;
        std::scoped_lock lock{hooks_mutex};
        if (hooks.menu_request) {
            hooks.menu_request(r);
        }
    }
    // AzaharFrame natural: World Scale set by the grips or the migration, and the game's own 3D
    // once measured: its file gets them.
    if (const std::optional<Immersive::WorldScaleSave> ws = Immersive::TakeWorldScaleSave()) {
        MenuRequest r;
        r.command = MenuCommand::SetSetting;
        r.setting = MenuSetting::WorldScaleSaved;
        r.value = ws->world_scale > 0.0f ? static_cast<int>(std::lround(ws->world_scale * 100.0f))
                                         : -1;
        r.text = ws->migrated ? "migrated" : "";
        if (ws->eye_per_far > 0.0f) {
            r.text += fmt::format(" k={:.5f}", ws->eye_per_far);
        }
        r.per_game = true;
        std::scoped_lock lock{hooks_mutex};
        if (hooks.menu_request) {
            hooks.menu_request(r);
        }
    }
    // AzaharFrame vrsize: while a grip holds a screen the D-pad nudges it (the immersive screen:
    // the global Immersive Offset; the normal pair: a step about the head) and never reaches
    // the game. The normal pair's drag is the mapper's, as of the last frame.
    const bool holding_immersive = Immersive::HoldingScreen();
    const bool holding_normal = !holding_immersive && bridge.mapper().DragActive();
    // AzaharFrame aa6dof2: a grip on Angel's Aim's fixed screen: the D-pad under it stays off the
    // game, as under a held screen, and its steps show the toast (Immersive::GripOnFixedScreen).
    const bool holding_fixed = Immersive::GripOnFixedScreen();
    // AzaharFrame immersive2: both grips down while one holds the immersive screen: the D-pad
    // shapes the screen (AzaharFrame kiu: Horizontal Scale, Vertical Scale) instead of the offset
    // and Render Margin. The raw grips: a Bottom Screen Reticle hand's grip is taken out of
    // game_in. AzaharFrame kiu2: with the Adjuster's hysteresis (down past kGripPress, up only
    // under kGripRelease). 1.2.0 fix lane B (triage item 6): latched until both grips are up
    // (Layout::ScaleChord), and the D-pad stays off the game meanwhile.
    const bool both_grips =
        scale_chord.Update(in.hand[0].grip, in.hand[1].grip, holding_immersive || holding_fixed);
    const Rig::DpadNudger::Steps nudge = nudger.Filter(
        game_in, holding_immersive || holding_normal || both_grips || holding_fixed);
    // AzaharFrame move: Detach Screens: a grip moves the slot under it (main or second).
    const uint32_t detach = DetachMode();
    // AzaharFrame controls: a grab starts: the hint chip, unless one showed in the last 10 s.
    if ((holding_immersive || holding_normal) && !was_holding &&
        (last_hint_ns == 0 || in.time_ns - last_hint_ns >= kHintQuietNs)) {
        last_hint_ns = in.time_ns;
        const Input::Panel held = bridge.mapper().DragPanel();
        if (holding_normal && detach != Rig::kDetachOff && held != Input::Panel::None) {
            const bool main = screen_view.InMainSlot(held == Input::Panel::Top);
            ShowGripHint(false, quads, screen_view.bottom_focus(),
                         held == Input::Panel::Top ? &quads.top : &quads.bottom, main);
        } else {
            ShowGripHint(holding_immersive, quads, screen_view.bottom_focus());
        }
    }
    was_holding = holding_immersive || holding_normal;
    {
        const ViewPose view = LatestViewPose(); // the head drives Motion Controls: Headset
        game_in.head_active = view.valid;
        game_in.head = ToInput(view.head);
    }
    // AzaharVR: a PC scheme: its grips back (L and R), and this game's left-stick D-pad mode.
    // Not in Move Screens: the grips are the gestures' there, as on the Frame.
    if (bridge.pc().active() && !move_screens_mode) {
        for (int h = 0; h < Input::kNumHands; h++) {
            game_in.hand[static_cast<std::size_t>(h)].grip = pc_grips[static_cast<std::size_t>(h)];
        }
        if (dpad_mode_title != GameTitleId()) {
            dpad_mode_title = GameTitleId();
            bridge.pc().SetDpadMode(LoadDpadMode(dpad_mode_title));
        }
    }
    // AzaharFrame kiucam: what the right stick click does in Angel's Aim.
    const Kiu::CameraTap::Now tap_now{
        .first_person = Kiu::FirstPerson::On(),
        .battle = Kiu::FirstPerson::Battle(),
        .cutscene = Kiu::FirstPerson::Cutscene(),
        .paused = Kiu::CameraTap::g_ui.paused.load(std::memory_order_relaxed),
        .game_menu = Kiu::CameraTap::g_ui.menu.load(std::memory_order_relaxed),
        .swapped = screen_view.bottom_focus(),
        .setting = Settings::values.vr_kiu_stick_click.GetValue()};
    if (bridge.pc().active()) {
        bridge.pc().SetAngelsAim(tap_now.first_person, Kiu::CameraTap::IsR3(tap_now));
    }
    gyro_aim_frame.kiu_dodge = tap_now.first_person && tap_now.battle && !tap_now.cutscene &&
                               !tap_now.paused && !tap_now.game_menu;
    // AzaharFrame pads: the other gamepads play too (the raw `in` tells Steam's echo of the Frame).
    Input::Devices::Hub().SetFlatDriver(-1); // AzaharFrame qtfit: no Flat driver in VR
    const Input::MapperOutput& out =
        bridge.Process(game_in, panels, &in, &mouse_frame, &reticle_sample, &gyro_aim_frame);
    bridge_live = true;
    if (bridge.pc_out().dpad_mode_changed) { // AzaharVR: the left stick click (Touch, Focus 3)
        const bool dpad = bridge.pc().dpad_mode();
        SaveDpadMode(dpad_mode_title, dpad);
        ShowToast(dpad ? Toast::LeftStickDpad : Toast::LeftStickCirclePad);
        LOG_INFO(Frontend, "xr: the left stick is the {} now", dpad ? "D-pad" : "Circle Pad");
    }
    // AzaharFrame kiuwrist: each touch of the wrist screen, where it lands in the Secondary
    // Screen's 320 x 240 pixels and whether a trigger reached the game with it (it never should).
    // AzaharFrame kiupanel: also once it is hidden (a touch it ends).
    // AzaharFrame kiu1s: and of the menu panel.
    if (shown.bottom_on_wrist || wrist_wanted || shown.screens_fixed || shown.pause_panel) {
        for (int i = 0; i < out.touch_event_count; i++) {
            const Input::TouchEvent& e = out.touch_events[static_cast<std::size_t>(i)];
            if (e.type != Input::TouchEventType::Moved && wrist_logs < 200) {
                wrist_logs++;
                LOG_INFO(Frontend,
                         "xr: Angel's Aim: {} touch {} at {:.1f}, {:.1f} (ZL {}, ZR {}, L {})",
                         shown.bottom_on_wrist  ? "wrist screen"
                         : shown.screens_fixed ? "menu panel"
                         : shown.pause_panel   ? "pause panel"
                                               : "wrist screen",
                         e.type == Input::TouchEventType::Pressed ? "pressed" : "released", e.x,
                         e.y, out.controls.Get(Input::Control::TriggerL) ? 1 : 0,
                         out.controls.Get(Input::Control::TriggerR) ? 1 : 0,
                         out.controls.Get(Input::Control::BumperL) ? 1 : 0);
            }
        }
    }
    // AzaharFrame kiuguns: what Kid Icarus: Uprising's memory is read for (kiu_weapon.h): the
    // weapon in hand and the shots, only while Gyro Aim steers in the game.
    const bool kiu = gyro_aim_hand >= 0 && Kiu::IsKidIcarus(GameTitleId());
    const bool recoil_on =
        Input::RecoilActive(gyro_aim_hand, Settings::values.vr_light_gun_recoil.GetValue());
    const bool weapon_on = kiu && Settings::values.vr_light_gun_weapon.GetValue();
    // AzaharFrame kiuflash: Muzzle Flash, with the weapon in hand; its shots are read for it
    // too (Recoil keeps its own switch).
    const bool flash_on = weapon_on && Settings::values.vr_light_gun_flash.GetValue();
    // AzaharFrame kiuflash: Projectiles, the same way (each shot flies into the screen).
    const bool projectiles_on = weapon_on && Settings::values.vr_light_gun_projectile.GetValue();
    bool weapon_shown = false;
    pit_arm_hand = -1; // AzaharFrame kiu140
    Kiu::SetWanted(weapon_on, kiu && (recoil_on || flash_on || projectiles_on), kiu);
    // AzaharFrame kiu140: no controllers over a cutscene; with the menu open they are to point.
    visuals.HideControllers(Kiu::FirstPerson::Cutscene() && !menu_open);
    if (kiu && Kiu::FirstPerson::AngelsAim() &&
        Settings::values.vr_kiu_hide_off_hand.GetValue()) { // AzaharFrame kiuhands
        visuals.SetHiddenHand(gyro_aim_hand ^ 1);
    }
    if (weapon_on) {
        FrameWeapons::Request(); // made the first time they are wanted (once a boot)
        // AZAHARFRAME_KIU_WEAPON=<id> (live): that weapon, for tuning its class's fit.
        int id = Kiu::EquippedWeapon();
        if (const auto forced = Common::FrameTestSwitches::Value("AZAHARFRAME_KIU_WEAPON")) {
            char* end = nullptr;
            const long v = std::strtol(forced->c_str(), &end, 10);
            if (end != forced->c_str() && v >= -1 && v < FrameWeapons::kWeapons) {
                id = static_cast<int>(v);
            }
        }
        // AzaharFrame kiu140: no weapon over a cutscene (nor a controller, below).
        // AzaharFrame kiu1s: nor in the game's menus (the arm and the effects go with it).
        if (id >= 0 && !Kiu::FirstPerson::Cutscene() && !Kiu::FirstPerson::WeaponHidden()) {
            // AzaharFrame kiuopacity: Weapon Opacity, or AZAHARFRAME_KIU_OPACITY's (live).
            const Vis::OpacityTune see = Vis::ParseOpacityTune(
                Common::FrameTestSwitches::Value("AZAHARFRAME_KIU_OPACITY"));
            visuals.SetWeapon(
                gyro_aim_hand, id,
                Vis::OpacityOf(
                    static_cast<int>(Settings::values.vr_light_gun_weapon_opacity.GetValue()),
                    see.weapon));
            weapon_shown = true;
            // AzaharFrame kiu140: Pit's Arm on the free hand, in first person.
            if (const auto arm = Common::FrameTestSwitches::Value("AZAHARFRAME_KIU_PIT_ARM");
                (Menu::kPitArmOffered || (arm && *arm == "1")) &&
                Settings::values.vr_kiu_arm.GetValue() != 0 && Kiu::FirstPerson::AngelsAim() &&
                !Kiu::FirstPerson::OutsideViewOn()) {
                visuals.SetPitArm(gyro_aim_hand ^ 1);
                pit_arm_hand = gyro_aim_hand ^ 1;
            }
        }
    }
    // AzaharFrame kiuflash: a flash at the weapon's muzzle on each of the game's own shots.
    // AzaharFrame kiuflash: the same shots fire the projectiles (ShotSignal; the target is set
    // with Laser Sight's point below).
    {
        const bool active = (flash_on || projectiles_on) && weapon_shown;
        const bool readable = Kiu::ShotsReadable();
        muzzle_flash.SetDurationMs(
            active ? Vis::ParseFlashTune(Common::FrameTestSwitches::Value("AZAHARFRAME_KIU_FLASH"))
                         .duration_ms
                   : 0);
        muzzle_flash.Update(in.time_ns, Kiu::ShotTotal(), readable, active);
        if (active && readable != muzzle_flash_logged) {
            muzzle_flash_logged = readable;
            LOG_INFO(Frontend, "xr: muzzle flash and projectiles: {}",
                     readable ? "on the game's own shots" : "waiting for the shots record");
        }
        Vis::FlashFrame flash = muzzle_flash.Current(in.time_ns);
        // AzaharFrame kiuweap2: Muzzle Flash Size (per game).
        flash.size = Vis::FlashSizeFactor(
            static_cast<int>(Settings::values.vr_light_gun_muzzle_flash_size.GetValue()));
        if (active && flash_on && flash.shown) {
            visuals.SetMuzzleFlash(flash);
        }
        shot_signal = {};
        // AzaharFrame aa6dof2: in first person with the shots from the hand the game's own shots
        // leave the weapon in the hand, so the app's stand-in projectiles are not drawn (they
        // would double them; they aim at the Primary Screen, which first person has none of:
        // every one was logged as skipped, "no point on the Primary Screen").
        const bool game_shots_from_hand = Kiu::FirstPerson::Shots6DofOn();
        if (game_shots_from_hand != projectiles_hand_logged) {
            projectiles_hand_logged = game_shots_from_hand;
            if (projectiles_on) {
                LOG_INFO(Frontend, "xr: projectiles: {}",
                         game_shots_from_hand
                             ? "the game's own shots leave the weapon (first person): none drawn"
                             : "drawn on the game's shots");
            }
        }
        if (active && projectiles_on && readable && !game_shots_from_hand) {
            const Vis::ShotTune tune =
                Vis::ParseShotTune(Common::FrameTestSwitches::Value("AZAHARFRAME_KIU_SHOT"));
            shot_signal.on = true;
            shot_signal.shots = muzzle_flash.Shots();
            shot_signal.charged = muzzle_flash.LastCharged();
            shot_signal.speed =
                static_cast<float>(Settings::values.vr_light_gun_projectile_speed.GetValue()) /
                100.0f * tune.speed;
            shot_signal.size =
                static_cast<float>(Settings::values.vr_light_gun_projectile_size.GetValue()) /
                100.0f * tune.size;
            // AzaharFrame kiuopacity: Projectile Opacity, or AZAHARFRAME_KIU_OPACITY's (live).
            shot_signal.opacity = Vis::OpacityOf(
                static_cast<int>(Settings::values.vr_light_gun_projectile_opacity.GetValue()),
                Vis::ParseOpacityTune(Common::FrameTestSwitches::Value("AZAHARFRAME_KIU_OPACITY"))
                    .projectile);
        }
    }
    // AzaharFrame kiugyro: Recoil: a buzz in the aiming controller on each shot while Gyro Aim
    // steers (input/gyro_aim.h Recoil; the shot is the fire press, then a pace while held).
    // AzaharFrame kiuguns: on Kid Icarus: Uprising's own shots while its shots record is read
    // (ShotRecoil), the timed pulses otherwise.
    {
        const bool real = kiu && Kiu::ShotsReadable();
        const Input::RecoilPulse timed =
            recoil.Update(in.time_ns, bridge.gyro_fire(), recoil_on && !real);
        const Input::RecoilPulse shot =
            shot_recoil.Update(in.time_ns, Kiu::ShotTotal(), real, recoil_on);
        if (real != recoil_real_logged) {
            recoil_real_logged = real;
            if (recoil_on) {
                LOG_INFO(Frontend, "xr: Recoil: {}", real ? "on the game's own shots"
                                                          : "on the fire button (timed)");
            }
        }
        const Input::RecoilPulse& pulse = real ? shot : timed;
        // AzaharFrame kiufix: Charged Shot's and Rapid Fire's strengths (per game)
        const float amplitude = Input::RecoilAmplitude(
            pulse, static_cast<int>(Settings::values.vr_light_gun_recoil_charged.GetValue()),
            static_cast<int>(Settings::values.vr_light_gun_recoil_rapid.GetValue()));
        if (pulse.fire && amplitude > 0.0f) {
            actions.Pulse(info.session, gyro_aim_hand, pulse.duration_ns,
                          Input::Recoil::kAmplitude * amplitude);
        }
    }
    // AzaharFrame kiugyro: Light Gun's laser sight (red beam and dot).
    // AzaharFrame kiuguns: only with Laser Sight on (from the weapon's muzzle when it is shown);
    // off, no beam over the top screen with Direct Aim or the weapon in hand.
    // AzaharFrame kiufix: whether or not the reticle is read from the game (it never was in the
    // owner's session: the laser never showed).
    if (gyro_aim_hand >= 0) {
        // AzaharFrame kiuaim2: the laser along Direct Aim's one ray, to where it hits the top
        // screen, which is where the reticle is put. During Check Aim the laser shows whether or
        // not Laser Sight is on (the owner, 1.2.0 RC2: the ray must come out while checking), and
        // no other beam over the top screen.
        Input::AimBeam beam =
            Input::AimBeamFor(gyro_aim_frame.mode, Settings::values.vr_light_gun_laser.GetValue(),
                              weapon_shown, aim_hit);
        if (gyro_aim_frame.checking) {
            beam = {Input::LaserSight(gyro_aim_frame.mode, true, aim_hit), true};
        } else if ((gyro_aim_frame.clutch || Immersive::GameMenu() ||
                    shown.pause_panel) && // AzaharFrame kiu1s
                   gyro_aim_frame.mode == Input::GyroAimMode::LightGun) {
            beam = {}; // AzaharFrame kiuaim3: aim freed: the usual beam, to point anywhere
        }
        if (Kiu::FirstPerson::Cutscene()) {
            beam = {false, true}; // AzaharFrame kiu140: no laser and no beam over a cutscene
        }
        const bool laser_now = Settings::values.vr_light_gun_laser.GetValue() &&
                               gyro_aim_frame.mode == Input::GyroAimMode::LightGun;
        if (laser_now != laser_logged) {
            laser_logged = laser_now;
            LOG_INFO(Frontend, "xr: Laser Sight: {}{}", laser_now ? "on" : "off",
                     laser_now ? " (shown while the ray is on the top screen)" : "");
        }
        if (beam.laser) {
            visuals.SetLaser(gyro_aim_hand, aim_hit.point);
        }
        // AzaharFrame kiuflash: the projectiles fly to where the reticle is put, held on the top
        // screen (the game's reticle stops at its edge too). kiuinteg: with Direct Aim, the
        // point Direct Aim writes (kiuaim2: the ray's hit through the game's Check Aim map; Keep
        // Reticle on Screen's edge point); with Gyro Aim, the aim pose's own ray, as before.
        // AzaharFrame fixc: a cannon's with Gyro Aim, its ray from the mouth along the barrel
        // (the way its shots leave it).
        const Input::HandInput& shot_hand = game_in.hand[static_cast<std::size_t>(gyro_aim_hand)];
        const Input::LightGunTarget target =
            gyro_aim_frame.mode == Input::GyroAimMode::LightGun
                ? gyro_aim_frame.target
            : visuals.WeaponAlongBarrel(gyro_aim_hand) && shot_hand.active
                ? Input::LightGunTargetFor(
                      Input::AngelsAimRay(shot_hand.aim, visuals.WeaponMuzzle(gyro_aim_hand),
                                          visuals.WeaponAxis(gyro_aim_hand),
                                          Input::AimRayFromSwitch(Common::FrameTestSwitches::Value(
                                              Input::kAimRaySwitch))),
                      panels.top)
                : Input::LightGunTargetFor(shot_hand, panels.top);
        if (shot_signal.on && target.valid) {
            const Input::Vec3f p = Input::PointOnQuad(panels.top, std::clamp(target.u, 0.0f, 1.0f),
                                                      std::clamp(target.v, 0.0f, 1.0f));
            shot_signal.target_valid = true;
            shot_signal.target = {p.x, p.y, p.z};
        }
        if (beam.hide_top) {
            visuals.SetBeamHidden(gyro_aim_hand, panels.top);
        }
    }
    if (shot_signal.on) { // AzaharFrame kiuflash
        visuals.SetShots(gyro_aim_hand, shot_signal);
    }
    {
        // AzaharFrame kiu: C-Stick at Edge starts and stops (one line each). AzaharFrame kiu2:
        // the touch is handed to the C-Stick and back.
        // Logged on entering Stick (the touch lifted) and on getting back to Touch, with the point.
        const bool stick = bridge.edge_state() == Input::ReticleEdgeHandoff::State::Stick;
        const bool touch = bridge.edge_state() == Input::ReticleEdgeHandoff::State::Touch;
        if ((stick && !edge_stick_logged) || (touch && edge_stick_logged)) {
            edge_stick_logged = stick;
            const Input::Vec2f e = bridge.edge_stick();
            LOG_INFO(Frontend, "xr: C-Stick at Edge: {} at {:.3f}, {:.3f} (C-Stick {:+.2f}, {:+.2f})",
                     stick ? "stick" : "touch", reticle_sample.point.x, reticle_sample.point.y,
                     e.x, e.y);
        }
    }

    const auto& cmd = out.commands;
    {
        Input::ScreenView::Effect effect;
        // AzaharFrame kiu1s: in one of Kid Icarus's menus both screens are shown and stay so.
        const bool shown_by_menu = Immersive::GameMenu() && !screen_view.bottom_focus();
        if (shown_by_menu && (cmd.toggle_bottom || cmd.toggle_other_screen)) {
            LOG_INFO(Frontend, "xr: the bottom screen stays shown in the game's menus");
        } else if (cmd.toggle_bottom) {
            effect = screen_view.ToggleBottom(managed); // Left Bumper + Right Bumper + View
        } else if (Immersive::HoldingScreen()) {
            // A grip holds the immersive screen: no swap or hide meanwhile (a swap would cancel
            // the move). The reset is the 1 s hold, as everywhere (AzaharFrame controls).
        } else if (cmd.swap_screens && shown.screens_fixed && !screen_view.bottom_focus()) {
            // AzaharFrame kiu1s: the menu panel's large screen is the one to touch: no swap.
            LOG_INFO(Frontend, "xr: no swap on the game's menu panel");
        } else if (cmd.swap_screens && Kiu::CameraTap::Nothing(tap_now)) {
            LOG_INFO(Frontend, "xr: right stick click: nothing in a cutscene");
        } else if (cmd.swap_screens && Kiu::CameraTap::Switches(tap_now)) {
            // AzaharFrame kiucam: Angel's Aim, in a battle.
            const auto& v = Settings::values;
            camera_switch.Begin(Kiu::CameraTap::NextView(Kiu::FirstPerson::ViewFor(
                                    v.vr_kiu_over_shoulder.GetValue(),
                                    v.vr_kiu_game_camera.GetValue())),
                                info.display_time, in_projection);
        } else if (cmd.swap_screens) {
            effect = screen_view.Swap(managed); // right stick click, tap
            LOG_INFO(Frontend, "xr: {} screen in focus",
                     screen_view.bottom_focus() ? "bottom" : "top");
        } else if (cmd.toggle_other_screen) {
            effect = screen_view.ToggleOther(managed); // left stick click, tap
            LOG_INFO(Frontend, "xr: {} screen {}", screen_view.bottom_focus() ? "top" : "bottom",
                     (screen_view.bottom_focus() ? !screen_view.top_hidden()
                                                 : screen_view.BottomShown(managed))
                         ? "shown"
                         : "hidden");
        } else if (!bridge.mapper().TouchActive()) {
            // AzaharVR ds-follow3d: DS Primary Screen: 3D Screen, the screen with the 3D picture
            // in the Primary slot. Not in a frame with a screen command, a held screen or a
            // touch down: the change waits for the next frame without them.
            const auto caps = GetCoreCapabilities();
            const bool follow =
                Common::AltCore::IsDs(caps.kind) && caps.screens.has_bottom &&
                Settings::values.ds_primary_screen.GetValue() ==
                    static_cast<u32>(Input::DsPrimaryScreen::ThreeD);
            const std::optional<bool> wanted = ds_follow.Update(
                follow, Common::DsThreeD::Get().screen.load(std::memory_order_relaxed));
            if (wanted && *wanted != screen_view.bottom_focus()) {
                effect = screen_view.Follow(*wanted, managed);
                LOG_INFO(Frontend, "xr: DS Primary Screen: the {} screen is the Primary Screen",
                         *wanted ? "bottom" : "top");
            }
        }
        if (effect.toggle_immersive_bottom) {
            Immersive::ToggleBottom();
        }
        Immersive::SetBottomFocused(screen_view.bottom_focus());
    }
    if (cmd.cycle_layout && GetCoreCapabilities().screens.has_bottom) { // AzaharVR: two screens
        CycleScreenLayout(); // AzaharFrame layout: left stick click held 1 s
    }
    // AzaharFrame move: the slot the grip holds this frame, and whether it moves freely.
    const bool free_pos = Settings::values.vr_free_screen_position.GetValue();
    const bool drag_main = cmd.drag_panel != Input::Panel::None &&
                           screen_view.InMainSlot(cmd.drag_panel == Input::Panel::Top);
    if (!cmd.top_drag_active) {
        free_held = false;
    }
    if (cmd.top_drag_active && detach != Rig::kDetachOff && !place.second_free) {
        // Detached: from the first grab the second slot stays where it is drawn now and no
        // longer follows the main one.
        Rig::Slots slots = SlotsOf(place);
        const float sec_mult =
            static_cast<float>(std::clamp(Settings::values.vr_secondary_screen_scale.GetValue(),
                                          25u, 1000u)) *
            0.01f;
        const float linked_scale =
            place.join_share > 0.0f
                ? place.bottom_size.height / NormalBottomSize().height
                : Rig::LinkedScale(GetCoreCapabilities().screens.equal_screens,
                                   Settings::RunningGraphics().screen_layout.GetValue()) *
                      sec_mult;
        if (Rig::Detach(slots, detach, ToInput(place.bottom_pose), linked_scale)) {
            PutSlots(place, slots);
            SetScreenPlacement(place);
            place = GetScreenPlacement();
        }
    }
    const bool move_second_slot = !drag_main && place.second_free;
    const bool drag_free =
        cmd.top_drag_active &&
        (move_second_slot ? Rig::SlotFree(detach, false) : (free_pos || Rig::SlotFree(detach, true)));
    // Smoothly scale the linked Secondary Screen when gripping it with stick sideways.
    const auto scale_linked_secondary = [&](float stick_x, float dt_s) {
        if (!linked_secondary_dirty) {
            linked_secondary_scale =
                static_cast<float>(std::clamp(Settings::values.vr_secondary_screen_scale.GetValue(),
                                              25u, 1000u)) *
                0.01f;
        }
        const float dt_clamped = std::clamp(dt_s, 0.0f, 0.1f);
        linked_secondary_scale = std::clamp(
            linked_secondary_scale * std::exp(Rig::kScaleRate * stick_x * dt_clamped), 0.25f,
            Rig::kMaxScale);
        const u32 pct =
            std::clamp<u32>(static_cast<u32>(std::lround(linked_secondary_scale * 100.0f)), 25u,
                            1000u);
        // Set per-game locally during drag so Global is never corrupted; persisted cleanly on
        // release via hooks.menu_request on the Qt thread.
        Settings::values.vr_secondary_screen_scale.SetGlobal(false);
        Settings::values.vr_secondary_screen_scale.SetValue(pct);
        linked_secondary_dirty = true;
    };
    const ViewPose head_view = LatestViewPose();
    const Input::Vec3f eye_room =
        head_view.valid ? ToInput(head_view.head).position : Input::Vec3f{};
    const Input::Vec3f eye = Input::Transform(to_stored, eye_room); // as the stored place
    if (cmd.reset_panels) {
        ResetPlacement(rt);
        // AzaharFrame controls: the 1 s hold resets the screens and re-centres, in every mode; a
        // tap never does. AzaharFrame immersive: the immersive screen keeps its size unless a
        // grip holds it (Immersive::OnResetPanels).
        Immersive::OnResetPanels(true);
        reticle.Rezero(); // AzaharFrame mouse
        Vis::RecentreStats(); // AzaharFrame statspos: the stats in front of you again
    } else if (drag_free && cmd.drag_hand >= 0) {
        // AzaharFrame move: a free slot, as the stats panel In Front: round you with the beam,
        // facing you; the stick sets its distance and size.
        const Input::Ray ray = Input::RayFromPose(Input::ComposePoses(
            to_stored, game_in.hand[static_cast<std::size_t>(cmd.drag_hand)].aim));
        XrPosef& pose_xr = move_second_slot ? place.second_pose : place.top_pose;
        Input::Posef pose = ToInput(pose_xr);
        if (!free_held || free_held_main != !move_second_slot || free_rebase) {
            free_grab.Begin(eye, pose, ray);
            free_distance = Rig::FreeDistance(Input::Length(pose.position - eye), 0.0f);
            free_held = true;
            free_held_main = !move_second_slot;
            free_rebase = false;
        }
        free_distance = Rig::FreeDistance(free_distance, cmd.top_depth_delta_z);
        pose = Rig::FreePose(eye, free_grab.Direction(eye, ray, free_distance), free_distance);
        pose_xr = ToXr(pose);
        if (cmd.top_scale_stick != 0.0f) {
            if (move_second_slot) {
                const float dt_clamped = std::clamp(cmd.top_scale_dt, 0.0f, 0.1f);
                place.second_scale = std::clamp(
                    place.second_scale *
                        std::exp(Rig::kScaleRate * cmd.top_scale_stick * dt_clamped),
                    0.25f, Rig::kMaxScale);
            } else if (drag_main) {
                place.top_scale = Rig::ScaleWithStick(place.top_scale, cmd.top_scale_stick,
                                                      cmd.top_scale_dt, 0.0f);
            } else {
                scale_linked_secondary(cmd.top_scale_stick, cmd.top_scale_dt);
            }
        }
        place.top_size = NormalTopSize(place.top_scale);
        if (!move_second_slot && !place.second_free) {
            place.bottom_pose = BottomFromTop(place.top_pose, place.top_scale);
        }
        SetScreenPlacement(place);
    } else if (cmd.top_drag_active || cmd.top_depth_delta_z != 0.0f ||
               cmd.top_scale_stick != 0.0f) {
        Input::Posef top = ToInput(place.top_pose);
        if (cmd.top_drag_active) {
            Input::DragLimits limits;
            limits.max_z = kNearestTopZ;
            // The target is for the mapper's top screen as drawn (panels.top), which sits in
            // the secondary slot while the bottom one is in focus. Move the stored top placement
            // (the main slot) by the same amount.
            const Input::Vec3f main_target =
                screen_view.MainDragTarget(cmd.top_drag_target, quads.top, main_slot);
            Input::Vec3f by = main_target - main_slot.pose.position;
            if (head_locked) { // in the head's frame, on its centre line
                by = Input::Rotate(to_stored.orientation, by);
                by.x = 0.0f;
            }
            const Input::Vec3f target = top.position + by;
            // The bottom screen follows the top one: no distance check between them.
            if (auto moved = Input::SolveSphereDrag(top, target, {0, 0, 0}, nullptr, limits)) {
                top = *moved;
            }
        }
        if (cmd.top_depth_delta_z != 0.0f) {
            top.position.z =
                Input::ApplyDepth(top.position.z, cmd.top_depth_delta_z, kNearestTopZ, -30.0f);
        }
        // AzaharFrame vrsize: the stick sideways makes the held screen bigger or smaller.
        if (cmd.top_scale_stick != 0.0f) {
            if (drag_main || cmd.drag_panel == Input::Panel::None) {
                place.top_scale = Rig::ScaleWithStick(place.top_scale, cmd.top_scale_stick,
                                                      cmd.top_scale_dt, 0.0f);
                place.top_size = NormalTopSize(place.top_scale);
            } else {
                scale_linked_secondary(cmd.top_scale_stick, cmd.top_scale_dt);
            }
        }
        place.top_pose = ToXr(top);
        place.bottom_pose = BottomFromTop(place.top_pose, place.top_scale);
        SetScreenPlacement(place);
    }
    // Both grips: the scales (latched above, until both grips are up).
    if (both_grips != both_grips_logged) {
        both_grips_logged = both_grips;
        LOG_INFO(Frontend, "xr: immersive: both grips {}",
                 both_grips ? "down" : "up (both released)");
    }
    if (nudge.Any() && both_grips) {
        // Right wider, left narrower; up taller, down shorter. Held, they repeat. A diagonal
        // steps both, in one toast (1.2.0 fix lane B).
        const bool changed =
            Immersive::StepScale(nudge.right, nudge.up) == Immersive::WiderStep::Changed;
        if (changed) {
            std::scoped_lock lock{hooks_mutex};
            if (hooks.game_setting_changed) {
                hooks.game_setting_changed();
            }
        }
    } else if (nudge.Any()) {
        if (holding_immersive || holding_fixed) {
            // Left and right: the lens offset; up and down: Render Margin (AzaharFrame widerview;
            // the vertical offset stays in the settings). Both show their own toast.
            // AzaharFrame fovaxis: with Field of View (Full modes) up and down are 3D Depth
            // instead, held to repeat as the scales; Render Margin is Stretch's.
            if (nudge.right != 0 && Immersive::NudgeOffset(nudge.right, 0)) {
                std::scoped_lock lock{hooks_mutex};
                if (hooks.vr_setting_changed) {
                    hooks.vr_setting_changed();
                }
            }
            const bool depth = Immersive::GripUpDownSteps3dDepth();
            const bool stepped =
                depth ? nudge.up != 0 &&
                            Immersive::StepDepth3d(nudge.up) == Immersive::WiderStep::Changed
                      : nudge.up_presses != 0 && Immersive::StepWiderView(nudge.up_presses) ==
                                                     Immersive::WiderStep::Changed;
            if (stepped) {
                std::scoped_lock lock{hooks_mutex};
                if (hooks.game_setting_changed) {
                    hooks.game_setting_changed();
                }
            }
        } else if (holding_normal && bridge.mapper().DragActive() && drag_free) {
            // AzaharFrame move: a free slot turns about you; up and down are the Screen Curve
            // only while the main slot is held.
            if (nudge.right != 0) {
                ScreenPlacement now = GetScreenPlacement();
                const bool nudge_second = !drag_main && now.second_free;
                XrPosef& pose_xr = nudge_second ? now.second_pose : now.top_pose;
                pose_xr = ToXr(Rig::NudgeFree(ToInput(pose_xr), eye, nudge.right));
                if (!nudge_second && !now.second_free) {
                    now.bottom_pose = BottomFromTop(now.top_pose, now.top_scale);
                }
                SetScreenPlacement(now);
                free_rebase = true; // the hand carries on from the new place
                bridge.mapper().ReanchorDrag();
                ShowToastText(Rig::MovedToast(nudge.right, 0));
            }
            if (nudge.up_presses != 0 && (drag_main || !GetScreenPlacement().second_free)) {
                StepScreenCurve(nudge.up_presses > 0 ? 1 : -1);
            }
        } else if (holding_normal && bridge.mapper().DragActive()) {
            // Left and right turn the pair about you; up and down step the Screen Curve
            // (AzaharFrame curve; the hand moves the pair up and down).
            // AzaharFrame move: detached (Secondary), only the main slot moves this way.
            ScreenPlacement now = GetScreenPlacement();
            const auto moved = nudge.right != 0
                                   ? Rig::NudgeTop(ToInput(now.top_pose), nudge.right, 0)
                                   : std::nullopt;
            if (moved) {
                now.top_pose = ToXr(*moved);
                now.bottom_pose = BottomFromTop(now.top_pose, now.top_scale);
                SetScreenPlacement(now);
                bridge.mapper().ReanchorDrag(); // the hand carries on from the new place
                ShowToastText(Rig::MovedToast(nudge.right, 0));
                LOG_INFO(Frontend, "xr: screens nudged {}: top at {:.2f}, {:.2f}, {:.2f}",
                         nudge.right, moved->position.x, moved->position.y, moved->position.z);
            }
            if (nudge.up_presses != 0 && (detach == Rig::kDetachOff || drag_main)) {
                StepScreenCurve(nudge.up_presses > 0 ? 1 : -1);
            }
        }
    }
    // AzaharFrame vrsize: where a move of the normal screens ended.
    if (cmd.top_drag_active != normal_dragging) {
        normal_dragging = cmd.top_drag_active;
        if (!normal_dragging) {
            const ScreenPlacement now = GetScreenPlacement();
            LOG_INFO(Frontend,
                     "xr: screens moved: top at {:.2f}, {:.2f}, {:.2f}, size {:.2f} ({:.2f} x {:.2f} m, "
                     "3D depth x{:.2f})",
                     now.top_pose.position.x, now.top_pose.position.y, now.top_pose.position.z,
                     now.top_scale, now.top_size.width, now.top_size.height,
                     Rig::DepthScale(now.top_scale));
            SavePlacement("moved"); // AzaharFrame move: per game
            SaveLinkedSecondary();
        }
    }
    // From 20 % on, so a short View press (Select) logs nothing.
    if (cmd.stop_hold_progress > 0.2f && !stop_hold_logged) {
        stop_hold_logged = true;
        LOG_INFO(Frontend, "xr: View hold started (the game stops when it completes)");
    } else if (cmd.stop_hold_progress <= 0.0f && stop_hold_logged && !cmd.stop_game) {
        stop_hold_logged = false;
        LOG_INFO(Frontend, "xr: View hold let go before the stop");
    }
    // AzaharFrame controls: "Stopping..." from half the hold (0.75 s of 1.5 s), taken back if
    // View is let go first.
    if (cmd.stop_hold_progress >= 0.5f && !stopping_shown) {
        stopping_shown = true;
        ShowToastText(kStoppingText);
    } else if (cmd.stop_hold_progress <= 0.0f && stopping_shown && !cmd.stop_game) {
        stopping_shown = false;
        HideToastText(kStoppingText);
    }
    if (cmd.toggle_vr) {
        RequestToggleVr("game");
    }
    RequestQuick(cmd, "game"); // AzaharFrame vrqol
    RequestFastForward(cmd, "game");
    if (cmd.menu_toggle) {
        std::scoped_lock lock{hooks_mutex};
        if (hooks.toggle_menu) {
            const bool settings = bridge.pc_out().open_settings;
            menu_on_settings = settings;
            LOG_INFO(Frontend, "xr: {} held, opening the in-game menu",
                     settings ? "right stick click" : "Menu");
            hooks.toggle_menu();
        }
    }
    if (cmd.stop_game) {
        stop_hold_logged = false;
        stopping_shown = false;
        std::scoped_lock lock{hooks_mutex};
        if (hooks.stop_game) {
            LOG_INFO(Frontend, "xr: View held, stopping the game");
            hooks.stop_game();
        }
    }
    // AzaharFrame touchpad: the dot of the touchpad or the mouse on the bottom screen.
    if (const Input::TouchpadCursor& pad_dot = bridge.touchpad_cursor(); pad_dot.visible) {
        const Input::DotPose dot = Input::DotOnQuad(panels.bottom, pad_dot.u, pad_dot.v, eye_room);
        const XrPosef pose{{dot.orientation.x, dot.orientation.y, dot.orientation.z,
                            dot.orientation.w},
                           {dot.position.x, dot.position.y, dot.position.z}};
        AddCursor(pose, dot.size_m, layers);
        if (pad_dot.source == Input::TouchSource::Cursor) {
            // AzaharFrame padsui: the mouse's ring goes round its cursor.
            mouse_mark_valid = true;
            mouse_mark = pose;
            mouse_mark_size = dot.size_m;
        }
    }
    if (out.cursor.visible) {
        const XrPosef pose{{out.cursor.orientation.x, out.cursor.orientation.y,
                            out.cursor.orientation.z, out.cursor.orientation.w},
                           {out.cursor.position.x, out.cursor.position.y, out.cursor.position.z}};
        AddCursor(pose, out.cursor.scale_m, layers);
    }
}

// AzaharVR: Move Screens (Position's button, PC schemes; docs/PCVR_PLAN.md section 3.4). The
// menu goes and the game stays paused (the Qt side's menu is still open); the controllers do
// what the Frame's grips do in a game, through the Frame's own code (GameFrame: the Mapper's
// drag, Detach Screens, grip + D-pad, both grips, the immersive screen's grab, the placement
// saved on release), on MoveScreensInput's frame and with the bridge screens-only, so the game
// gets nothing. B or Menu: the menu again, on the Position tab.
void VrUi::StartMoveScreens(bool by_grip) {
    move_screens_pending = false;
    move_screens_by_grip = by_grip;
    tab_menu.Close();
    bridge.Release();
    bridge_live = false;
    nudger.Reset();
    was_holding = false;
    move_input.Reset(); // the trigger that pressed the button, a grip, B or Menu held: let go first
    Immersive::SetMenuOpen(false); // the immersive screen on view, to be grabbed as in a game
    move_screens_mode = true;
    if (by_grip) { // AzaharVR menugrab
        LOG_INFO(Frontend, "xr: in-game menu: a grip holds a screen (the menu again when let go)");
        return;
    }
    ShowToastText(Input::kMoveScreensHint, ToastTime::Long);
    LOG_INFO(Frontend, "xr: Move Screens: the grips grab the screens (B or Menu to finish)");
}

void VrUi::EndMoveScreens(bool to_menu) {
    if (!move_screens_mode) {
        move_screens_pending = false;
        return;
    }
    move_screens_mode = false;
    move_screens_pending = false;
    const bool by_grip = std::exchange(move_screens_by_grip, false);
    if (normal_dragging) { // let go mid-move: saved as at a release
        normal_dragging = false;
        SavePlacement("moved");
        SaveLinkedSecondary();
    }
    bridge.Release();
    bridge_live = false;
    nudger.Reset();
    was_holding = false;
    move_input.Reset();
    if (!by_grip) {
        HideToastText(Input::kMoveScreensHint);
    }
    if (to_menu) {
        Immersive::SetMenuOpen(true);
        menu_hold = {}; // Menu (or B) is held: the menu shows, a new hold closes it
        view_hold = {};
    }
    LOG_INFO(Frontend, "xr: Move Screens: finished ({})", to_menu ? "the menu again" : "menu closed");
}

void VrUi::MoveScreensFrame(Runtime& rt, const FrameInfo& info, const Input::InputFrame& in,
                            bool have_input, std::vector<Quad>& layers) {
    Input::InputFrame move_in = in;
    if (move_screens_by_grip) { // AzaharVR menugrab: the grips alone, until both are let go
        if (have_input && in.hand[0].grip <= Immersive::Layout::kGripRelease &&
            in.hand[1].grip <= Immersive::Layout::kGripRelease) {
            EndMoveScreens(true);
            return;
        }
        move_in.a = move_in.b = move_in.x = move_in.y = move_in.menu = move_in.view = false;
        for (auto& hand : move_in.hand) {
            hand.trigger = 0.0f;
            hand.bumper = false;
            hand.stick_click = false;
        }
    } else {
        const bool finish = have_input && move_input.Filter(move_in, bridge.drag_hand());
        if (finish || !bridge.pc().active()) {
            EndMoveScreens(true);
            return;
        }
    }
    mirror.Hide();
    keyboard.Hide();
    bridge.SetScreensOnly(true);
    GameFrame(rt, info, move_in, have_input, layers);
    bridge.SetScreensOnly(false);
}

void VrUi::PickerFrame(Runtime& rt, const FrameInfo& info, const Input::InputFrame& in,
                       bool have_input, std::vector<Quad>& layers) {
    if (!picker || !info.should_render) {
        return;
    }
    if (!picker_shown) {
        picker_shown = true;
        picker->Invalidate();
        prev_select = prev_back = true; // no select from a button already held
    }

    picker::PickerInput pin;
    pin.dt = last_time ? static_cast<float>(info.display_time - last_time) * 1e-9f : 0.0f;
    std::optional<XrPosef> cursor;
    if (have_input) {
        const Input::PanelQuad quad{ToInput(picker_pose), kPickerWidth, kPickerHeight, true};
        // The right hand first, then the left.
        for (int h : {1, 0}) {
            const Input::HandInput& hand = in.hand[h];
            if (!hand.active) {
                continue;
            }
            const Input::QuadHit hit = Input::IntersectQuad(Input::RayFromPose(hand.aim), quad);
            if (hit.in_bounds) {
                pin.hover = picker::Vec2{hit.u, hit.v};
                cursor = XrPosef{picker_pose.orientation,
                                 {hit.point_world.x, hit.point_world.y, hit.point_world.z}};
                break;
            }
        }
        const bool select = in.a || in.hand[0].trigger > 0.55f || in.hand[1].trigger > 0.55f;
        const bool back = in.b;
        pin.select = select && !prev_select;
        pin.back = back && !prev_back;
        prev_select = select;
        prev_back = back;
        const Input::Vec2f stick = std::abs(in.hand[1].stick.x) + std::abs(in.hand[1].stick.y) >
                                           std::abs(in.hand[0].stick.x) + std::abs(in.hand[0].stick.y)
                                       ? in.hand[1].stick
                                       : in.hand[0].stick;
        const float s = std::abs(stick.x) > std::abs(stick.y) ? stick.x : -stick.y;
        pin.scroll = std::abs(s) > kStickPage ? s : 0.0f;
    }

    // One log line per finished scan.
    if (library && !library->IsScanning() && library->Generation() != logged_generation) {
        logged_generation = library->Generation();
        const auto snapshot = library->Snapshot();
        LOG_INFO(Frontend, "xr: picker: {} games", snapshot ? snapshot->size() : 0);
    }

    const picker::PickerResult r = picker->Update(pin);
    if (!picker_chain.handle) {
        uploader.CreateChain(rt.session, rt.swapchain_format, picker->Width(), picker->Height(),
                             picker_chain);
        picker->Invalidate();
    }
    if (r.dirty || !picker_chain.has_image) {
        uploader.Upload(picker_chain, picker->Pixels());
    }
    if (r.launch_path && !launch_pending) {
        std::scoped_lock lock{hooks_mutex};
        if (hooks.launch_game) {
            LOG_INFO(Frontend, "xr: picker launches {}", *r.launch_path);
            launch_pending = true;
            launch_time = info.display_time;
            hooks.launch_game(*r.launch_path);
        }
    }

    if (picker_chain.has_image) {
        Quad q;
        q.swapchain = picker_chain.handle;
        q.image_rect = {{0, 0},
                        {static_cast<int32_t>(picker_chain.width),
                         static_cast<int32_t>(picker_chain.height)}};
        q.pose = picker_pose;
        q.size = {kPickerWidth, kPickerHeight};
        layers.push_back(q);
    }
    if (cursor) {
        AddCursor(*cursor, 0.02f, layers);
    }
}

} // namespace FrameXr
