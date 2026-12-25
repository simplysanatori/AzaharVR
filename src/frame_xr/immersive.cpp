// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame: CitraVR's immersive mode (vr_main.cpp UpdateImmersiveModeIfNeeded and
// GameSurfaceLayer.cpp FrameTopPanel) for SteamVR, which has no cylinder layers: the top screen
// is a quad, head-locked in VIEW space for modes 2 and 3, fixed in the room for mode 1. See
// IMMERSIVE.md for the behaviour and the differences from CitraVR.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

#include <fmt/format.h>
#include "common/layer_depth.h"
#include "common/test_hooks.h"
#include "common/atomic_file.h"
#include "common/file_util.h"
#include "common/logging/log.h"
#include "common/frame_log_gate.h" // AzaharFrame integ8
#include "common/frame_test_switches.h" // AzaharFrame dbl
#include "common/frame_vr_depth.h" // AzaharFrame stereo
#include "common/settings.h"
#include "frame_xr/auto_shape.h" // AzaharFrame fixes7
#include "frame_xr/immersive.h"
#include "frame_xr/immersive_layout.h"
#include "frame_xr/immersive_names.h" // AzaharFrame kiu
#include "frame_xr/sm3dl_hooks.h"     // AzaharVR sm3dl
#include "frame_xr/cull_turn.h"       // AzaharVR dq8
#include "frame_xr/ipd_smoother.h" // AzaharFrame ipd
#include "frame_xr/kiu_first_person.h" // AzaharFrame kiuvr
#include "frame_xr/kiu_powers_live.h" // AzaharFrame kiupowers
#include "frame_xr/kiu_talk.h" // AzaharFrame kiutalk
#include "frame_xr/input/input_frame.h"
#include "frame_xr/presets.h" // AzaharFrame immersive: preset screen sizes
#include "frame_xr/render_margin.h" // AzaharFrame fovaxis
#include "frame_xr/test_switches.h" // AzaharFrame integ9
#include "frame_xr/vis/wrist_screen.h" // AzaharFrame kiu1s: the off hand
#include "video_core/kiu_hud.h" // AzaharFrame kiu140
#include "video_core/vr_gaze.h" // AzaharVR foveation
#include "video_core/kiu_hud_fade.h" // AzaharFrame kiuhs3a
#include "video_core/kiu_view_tap.h" // AzaharFrame kiu140
#include "video_core/vr_immersive.h"

namespace FrameXr::Immersive {

namespace {

namespace L = Layout;

// CitraVR vr_main.cpp:84 immersiveScaleFactor: 3.0 for mode 1; modes 2 and 3 use 1.0 to 1.4
// (CitraVR's 1.4), see immersive_layout.h.
constexpr float kWideFactor = L::kWideFactor;
// CitraVR put the screen 0.5 m ahead (vr_main.cpp:413, GameSurfaceLayer.cpp
// kSuperImmersiveRadius); here 0.75 m, and the grips move it (immersive_layout.h).
constexpr float kDefaultDistance = L::kDefaultDistance;
// The vertical field of view a game's camera is assumed to have (Ocarina of Time uses 60
// degrees); "Immersive Game FOV" (vr_immersive_game_fov) replaces it per game.
constexpr float kDefaultGameFovY = 60.0f;
// The file the placement is saved in, per game, in the user directory.
constexpr const char* kPlacementFile = "immersive-placement.txt";
// Half of rasterizer_accelerated.cpp's VR_IPD, used until the headset's IPD is known (Ipd).
constexpr float kDefaultHalfIpd = Ipd::kFallbackM / 2.0f;
// The top screen's width over its height: the 3DS's 400x240, and the other shapes of "VR
// Screen Shape" (vr_top_aspect 0 to 5).
constexpr float kAspect3ds = 400.0f / 240.0f;
constexpr float kAspectWide = 16.0f / 9.0f;
constexpr float kAspectUltrawide = 21.0f / 9.0f;
constexpr float kAspect4x3 = 4.0f / 3.0f;
constexpr float kAspect3x2 = 3.0f / 2.0f;
constexpr float kAspect16x10 = 16.0f / 10.0f;

// The aspect in use (TopAspect). Outside State: it is read from other threads.
std::atomic<float> g_top_aspect{kAspect3ds};
std::atomic<bool> g_focus_bottom{false}; ///< State::focus_bottom, for any thread

float AspectFor(u32 shape) {
    switch (shape) {
    case 1:
        return kAspectWide;
    case 2:
        return kAspectUltrawide;
    case 3:
        return kAspect4x3;
    case 4:
        return kAspect3x2;
    case 5:
        return kAspect16x10;
    case AutoShape::kAutomatic: // AzaharFrame fixes7: the measured shape (auto_shape.h)
        return AutoShape::Aspect();
    default:
        return kAspect3ds;
    }
}

struct Tuning {
    float distance = kDefaultDistance; ///< the default distance (a saved placement wins), mode 1
    /// AzaharFrame immersive2: modes 2 and 3 (L::kDefaultHeadDistance; the variable sets both).
    float head_distance = L::kDefaultHeadDistance;
    float game_fov_y_deg = kDefaultGameFovY;
    bool fov_from_env = false; ///< AZAHARFRAME_IMMERSIVE_FOV is set: it wins over the setting
    bool local_space = false; ///< head-locked screen placed in LOCAL from the head pose
    /// AzaharFrame depth: size the head-locked screen with the game's measured projection when
    /// Match Game Camera is on (AZAHARFRAME_IMMERSIVE_MEASURE=0 forces it off; the FOV variable
    /// wins over it too).
    bool measure = true;
    /// AzaharFrame immersive: AZAHARFRAME_IMMERSIVE_WIDER (0 to 4) wins over the Wider View
    /// setting (-1: unset), for comparing levels without changing a game's settings.
    int wider_level = -1;
    /// AzaharFrame doubling: AZAHARFRAME_IMMERSIVE_ANCHOR (default 1): the head-locked screen of
    /// modes 2 and 3 is placed where the head was when its picture was drawn (LOCAL space), not
    /// where the head is at display time. 0: VIEW space as before (or LOCAL from the newest head
    /// pose with AZAHARFRAME_IMMERSIVE_LOCAL=1).
    bool anchor = true;
    /// AZAHARFRAME_IMMERSIVE_ANCHOR_MAX_MS (default 250, 50..2000): a picture older than this
    /// (the game stopped drawing: loading, a stall) goes back to the head, so the screen never
    /// stays behind out of view.
    float anchor_max_ms = 250.0f;
    /// AzaharFrame turns: AZAHARFRAME_IMMERSIVE_ANCHOR_EYE (default 1): the anchored screen keeps
    /// the picture's orientation about where the eye is now (L::AnchoredQuadPose), so the eyes
    /// moving with a head turn (about the neck) no longer slide it against the scenery; 0: at the
    /// picture's head pose, position too.
    bool anchor_eye = true;
    /// AzaharFrame dbl: AZAHARFRAME_IMMERSIVE_ANCHOR_DEPTH (a test switch): the depth whose
    /// scenery the anchored screen keeps still while a picture is shown again as the eyes move
    /// (L::AnchorFollow): "far" (default, as ANCHOR_EYE on), "screen" (as ANCHOR_EYE off),
    /// "focus" (the game's zero-parallax plane, measured: Mario Kart 7's kart, Link), "mid"
    /// (halfway between far and focus: each steps by half), or metres.
    /// anchor_depth_m: -1 far, 0 screen, -2 focus, -3 mid, else metres.
    float anchor_depth_m = -1.0f;
    /// AzaharFrame fovonce: AZAHARFRAME_IMMERSIVE_FOV_TRACE=1 logs each frame's camera angles
    /// while they move (a measurement, the angle followed, the eased ones), for mocks.
    bool fov_trace = false;
    /// AzaharFrame oot: AZAHARFRAME_IMMERSIVE_MENU_EXACT (default 1): mode 2 shows a screen of
    /// the game's own in front of its world (an item screen) without the Render Margin
    /// (L::MenuExact); 0: always with it, as before.
    bool menu_exact = true;
    /// AzaharFrame integ9: AZAHARFRAME_IMMERSIVE_TAG_OFFSET (a test switch, live): the picture's
    /// pose tag one latch earlier (-1) or later (+1) (ContentTrack::SetTagOffset).
    int tag_offset = 0;
    /// AzaharFrame integ9: AZAHARFRAME_IMMERSIVE_POSITION_SCALE (a test switch, live): the head
    /// position's move in the game camera times this (0: the camera turns only), 3D Depth and the
    /// game's two eyes unchanged.
    float position_scale = 1.0f;
    /// AzaharFrame integ9: AZAHARFRAME_IMMERSIVE_WORLD_TAG (0: tag by the latch, as up to 1.2).
    bool world_tag = true;
    /// AzaharFrame heldquad: AZAHARFRAME_IMMERSIVE_HOLD (a test switch, live): "warp" (default)
    /// holds a picture shown again as the game would draw it now (L::HeldQuad), "rigid" fixed in
    /// the room where it was drawn (L::AnchoredQuadPose), as up to 1.2.
    bool hold_warp = true;
};

// AzaharFrame integ9: through the live test-switch file (common/frame_test_switches.h), so a
// switch changed in the file while running is read with its new value.
std::optional<std::string> Switch(const char* name) {
    return Common::FrameTestSwitches::Value(name);
}

bool SwitchIs(const char* name, const char* value) {
    const std::optional<std::string> v = Switch(name);
    return v && *v == value;
}

float EnvFloat(const char* name, float fallback, float lo, float hi) {
    const std::optional<std::string> s = Switch(name);
    if (!s || s->empty()) {
        return fallback;
    }
    const char* v = s->c_str();
    char* end = nullptr;
    const float f = std::strtof(v, &end);
    if (end == v || !std::isfinite(f)) {
        LOG_WARNING(Frontend, "xr: immersive: {}={} is not a number; using {}", name, v, fallback);
        return fallback;
    }
    return std::clamp(f, lo, hi);
}

// Headset tuning without a rebuild (IMMERSIVE.md).
Tuning ReadTuning() {
    Tuning t;
    t.distance = EnvFloat("AZAHARFRAME_IMMERSIVE_DISTANCE", kDefaultDistance, L::kMinDistance,
                          L::kMaxDistance);
    t.head_distance = EnvFloat("AZAHARFRAME_IMMERSIVE_DISTANCE", L::kDefaultHeadDistance,
                               L::kMinDistance, L::kMaxDistance);
    const std::optional<std::string> fov_env = Switch("AZAHARFRAME_IMMERSIVE_FOV");
    t.fov_from_env = fov_env && !fov_env->empty();
    t.game_fov_y_deg = EnvFloat("AZAHARFRAME_IMMERSIVE_FOV", kDefaultGameFovY, 20.0f, 120.0f);
    t.local_space = SwitchIs("AZAHARFRAME_IMMERSIVE_LOCAL", "1");
    t.measure = !SwitchIs("AZAHARFRAME_IMMERSIVE_MEASURE", "0");
    t.anchor = !SwitchIs("AZAHARFRAME_IMMERSIVE_ANCHOR", "0");
    t.anchor_max_ms = EnvFloat("AZAHARFRAME_IMMERSIVE_ANCHOR_MAX_MS", 250.0f, 50.0f, 2000.0f);
    t.anchor_eye = !SwitchIs("AZAHARFRAME_IMMERSIVE_ANCHOR_EYE", "0");
    if (const std::optional<std::string> depth = Switch("AZAHARFRAME_IMMERSIVE_ANCHOR_DEPTH");
        depth && !depth->empty()) {
        const std::string& v = *depth;
        t.anchor_depth_m = v == "far"    ? -1.0f
                           : v == "screen" ? 0.0f
                           : v == "focus"  ? -2.0f
                           : v == "mid"    ? -3.0f
                                           : std::clamp(static_cast<float>(std::atof(v.c_str())),
                                                        0.05f, 1000.0f);
    }
    t.fov_trace = SwitchIs("AZAHARFRAME_IMMERSIVE_FOV_TRACE", "1");
    t.menu_exact = !SwitchIs("AZAHARFRAME_IMMERSIVE_MENU_EXACT", "0");
    if (const std::optional<std::string> wider = Switch("AZAHARFRAME_IMMERSIVE_WIDER");
        wider && !wider->empty()) {
        t.wider_level = static_cast<int>(EnvFloat("AZAHARFRAME_IMMERSIVE_WIDER", 0.0f, 0.0f,
                                                  static_cast<float>(L::kMaxWiderLevel)));
    }
    t.tag_offset = TestSwitches::TagOffsetFrom(Switch("AZAHARFRAME_IMMERSIVE_TAG_OFFSET"));
    t.position_scale =
        TestSwitches::PositionScaleFrom(Switch("AZAHARFRAME_IMMERSIVE_POSITION_SCALE"));
    const std::optional<std::string> world_tag = Switch("AZAHARFRAME_IMMERSIVE_WORLD_TAG");
    t.world_tag = !(world_tag && !world_tag->empty() && (*world_tag)[0] == '0');
    t.hold_warp = TestSwitches::HoldWarpFrom(Switch("AZAHARFRAME_IMMERSIVE_HOLD"));
    return t;
}

// ---- Pose math (OpenXR conventions: -Z forward, +Y up) ----------------------------------

XrQuaternionf Mul(const XrQuaternionf& a, const XrQuaternionf& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

XrQuaternionf Conj(const XrQuaternionf& q) {
    return {-q.x, -q.y, -q.z, q.w};
}

XrQuaternionf Normalized(const XrQuaternionf& q) {
    const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n < 1e-6f) {
        return {0, 0, 0, 1};
    }
    return {q.x / n, q.y / n, q.z / n, q.w / n};
}

// v' = q v q* (as CitraVR's XrMath::Quatf::Rotate).
XrVector3f Rotate(const XrQuaternionf& q, const XrVector3f& v) {
    const float vx = 2 * (q.y * v.z - q.z * v.y);
    const float vy = 2 * (q.z * v.x - q.x * v.z);
    const float vz = 2 * (q.x * v.y - q.y * v.x);
    return {v.x + q.w * vx + (q.y * vz - q.z * vy), v.y + q.w * vy + (q.z * vx - q.x * vz),
            v.z + q.w * vz + (q.x * vy - q.y * vx)};
}

XrVector3f Sub(const XrVector3f& a, const XrVector3f& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

XrVector3f Add(const XrVector3f& a, const XrVector3f& b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

/// The heading of a pose: rotation about +Y only.
XrQuaternionf YawOnly(const XrQuaternionf& q) {
    const XrVector3f f = Rotate(q, {0.0f, 0.0f, -1.0f});
    const float yaw = std::atan2(-f.x, -f.z);
    return {0.0f, std::sin(yaw / 2), 0.0f, std::cos(yaw / 2)};
}

XrPosef Compose(const XrPosef& a, const XrPosef& b) {
    return {Normalized(Mul(a.orientation, b.orientation)),
            Add(a.position, Rotate(a.orientation, b.position))};
}

// AzaharFrame doubling: the head pose a picture was drawn with, as an XrPosef.
XrPosef ToXr(const VideoCore::XrContentPose& c) {
    return {{c.orientation[0], c.orientation[1], c.orientation[2], c.orientation[3]},
            {c.position[0], c.position[1], c.position[2]}};
}

/// The angle between two orientations, in degrees.
float AngleDeg(const XrQuaternionf& a, const XrQuaternionf& b) {
    const float d = std::abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
    return 2.0f * std::acos(std::min(d, 1.0f)) * 57.29578f;
}

/// CitraVR's UpdateImmersiveModeIfNeeded (vr_main.cpp:1310-1360) for a head pose relative to
/// the reference: the inverse head rotation (CitraVR's ToRotationMatrix + ToInverse; the
/// inverse of a rotation is its transpose) with the inverse head position, rotated into the
/// head frame and scaled, in elements 12..14.
void FillInverseView(const XrQuaternionf& q, const XrVector3f& position, float scaler,
                     std::array<float, 16>& inv, float pullback_units = 0.0f) {
    const float x2 = q.x + q.x, y2 = q.y + q.y, z2 = q.z + q.z;
    const float xx2 = q.x * x2, xy2 = q.x * y2, xz2 = q.x * z2;
    const float yy2 = q.y * y2, yz2 = q.y * z2, zz2 = q.z * z2;
    const float sx2 = q.w * x2, sy2 = q.w * y2, sz2 = q.w * z2;
    // XrMath::Quatf::ToRotationMatrix, element order kept.
    const float r[16] = {1 - (yy2 + zz2), xy2 + sz2,       xz2 - sy2,       0.f,
                         xy2 - sz2,       1 - (xx2 + zz2), yz2 + sx2,       0.f,
                         xz2 + sy2,       yz2 - sx2,       1 - (xx2 + yy2), 0.f,
                         0.f,             0.f,             0.f,             1.f};
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            inv[i * 4 + j] = r[j * 4 + i];
        }
    }
    const XrVector3f p = Rotate(Conj(q), position);
    const XrVector3f pb = pullback_units != 0.0f ? Rotate(Conj(q), {0.0f, 0.0f, pullback_units})
                                                 : XrVector3f{0.0f, 0.0f, 0.0f};
    inv[12] = -p.x * scaler - pb.x;
    inv[13] = -p.y * scaler - pb.y;
    inv[14] = -p.z * scaler - pb.z;
}

Input::Posef ToIn(const XrPosef& p) {
    return {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
            {p.position.x, p.position.y, p.position.z}};
}

XrPosef ToXr(const Input::Posef& p) {
    return {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
            {p.position.x, p.position.y, p.position.z}};
}

/// The eye's FOV in head angles: its own angles plus how far the eye is turned (canted displays).
L::EyeFov EyeInHead(const XrPosef& head, const XrPosef& eye, const XrFovf& fov) {
    const XrVector3f f = Rotate(Conj(head.orientation), Rotate(eye.orientation, {0.0f, 0.0f, -1.0f}));
    L::EyeFov e{fov.angleLeft, fov.angleRight, fov.angleUp, fov.angleDown};
    e.yaw = std::atan2(-f.x, -f.z);
    e.pitch = std::atan2(f.y, std::hypot(f.x, f.z));
    return e;
}

std::string PlacementPath() {
    return FileUtil::GetUserPath(FileUtil::UserPath::UserDir) + kPlacementFile;
}

float Deg(float rad) {
    return rad / L::kDegToRad;
}

// AzaharFrame doubling: the picture's head pose when the immersive screen may be anchored to it
// now: a Full mode is engaged, the picture was drawn in it, after the last recenter, and it is
// not older than the limit (`display` is this frame's display time). AzaharFrame heldquad:
// `held`, when given, gets that pose's game camera from the pose ring (nullptr: not in it).
bool AnchorPose(XrTime display, XrPosef& head, const Layout::HeldPose** held = nullptr);

// The title id of the game being started (SetGameTitleId, GUI thread).
std::atomic<uint64_t> g_title_id{0};
// AzaharFrame fovonce: Set Once chosen again (MeasureCameraAgain, any thread), and the angle Set
// Once wrote, for the game's file (TakeMeasuredFov; 0 = none).
std::atomic<uint32_t> g_remeasure{0};
std::atomic<int> g_fov_written{0};

// ---- State --------------------------------------------------------------------------

struct State {
    int callback_id = 0;
    Tuning tuning;
    // XR thread from here on.
    u32 mode = 0;
    bool live = false;           ///< a game shows its screens and the session is visible
    bool engaged = false;        ///< immersive this frame
    bool menu_place = false; ///< AzaharFrame kiu1s: the menu panel goes where the head is now
    bool pause_place = false; ///< AzaharFrame kiu1s: the pause panel too
    bool pause_seen = false;  ///< AzaharFrame kiu1s: the pause panel was asked for last frame
    XrPosef pause_head{{0, 0, 0, 1}, {0, 0, 0}}; ///< where it is: the head then, upright
    bool bottom_toggled = false; ///< the bottom screen's visibility flipped (the bumper chord)
    bool focus_bottom = false;   ///< the bottom screen is in focus (SetBottomFocused)
    bool menu_open = false;      ///< the in-game menu shows (immersive modes 2 and 3 pause)
    bool place_preview = false;  ///< AzaharFrame kiuaim: SetPlacePreview
    bool hide_bottom = false;    ///< "Hide Bottom Screen" (per game), read when the game starts
    /// AzaharFrame kiuwrist: the wrist screen (SetWristScreen) and the display frame it is for;
    /// `display_time`: this frame's (OnFrame).
    bool wrist_layout = false; ///< AzaharVR: SetWristLayout
    bool wrist_shown = false;
    XrPosef wrist_pose{{0, 0, 0, 1}, {0, 0, 0}};
    XrExtent2Df wrist_size{0.0f, 0.0f};
    XrTime wrist_time = 0;
    XrTime display_time = 0;
    float game_fov_y_deg = kDefaultGameFovY; ///< "Immersive Game FOV" (per game), every frame
    u32 shape = 0;             ///< "Screen Shape" (per game), every frame (g_top_aspect)
    /// AzaharFrame depth: the game camera as measured from its projection (modes 2 and 3);
    /// AzaharFrame immersive: split into the screen's camera and the live angle (CameraFilter).
    L::CameraFilter camera;
    int64_t camera_stamp = 0; ///< when the last measurement read was made
    /// AzaharFrame fovonce: Match Game Camera's Set Once (the estimate, its measuring time) and
    /// Always (the angle followed); both eased (the screen's camera and the live angle).
    L::FovEstimate estimate;
    int64_t estimate_tick_ms = 0;
    u32 match_seen = 0;          ///< the choice last frame (Set Once chosen: measure anew)
    uint32_t remeasure_seen = 0; ///< g_remeasure handled
    L::FovFollow follow;
    L::CameraAngles angles; ///< what the solver gets: Off as is, Set Once eased, Always slewed
    float traced[4]{}; ///< the trace's last line (AZAHARFRAME_IMMERSIVE_FOV_TRACE)
    int64_t game_start_ms = 0;
    bool shape_logged = false; ///< both logged for this game
    /// Render Margin (was Wider View), Horizontal Scale and Vertical Scale (AzaharFrame kiu: were
    /// Narrow Screen and Narrow Height), per game, every frame.
    L::Options options;
    u32 wider_level = 0; ///< AzaharFrame widerview: the level options.wider comes from
    u32 wider_level_y = 0; ///< AzaharFrame fovaxis: and options.wider_y (Render Margin up and down)
    /// AzaharFrame fovaxis: what the last head-locked solve had, for Fill View (FillView).
    struct FillInputs {
        bool valid = false;
        float screen_fov = 60.0f;
        float aspect = 5.0f / 3.0f;
        float eye_shift = 0.0f;
    } fill;
    int scale_x = 0;     ///< AzaharFrame kiu: the scales (percent) options.squeeze(_y) are
    int scale_y = 0;
    /// AzaharFrame fovscale: Stretch or Field of View (vr_immersive_scale_mode), per game, every
    /// frame; the split last logged (drawn factor and stretch left per axis, -1: not yet).
    L::ScaleMode scale_mode = L::ScaleMode::FieldOfView;
    float split_logged[4]{-1.0f, -1.0f, -1.0f, -1.0f};
    /// AzaharFrame fovscale: the gains last logged, with when (hold.py reads them).
    float gains_logged[2]{-1.0f, -1.0f};
    int64_t gains_logged_ms = 0;
    bool game_was_on = false;
    /// AzaharFrame immersive: when `ref` is taken (Layout::RestPose; SteamVR's recenter moves the
    /// LOCAL space at its change time, and a head pose located before it is still in the old
    /// space).
    L::RestPose rest;
    XrPosef ref{{0, 0, 0, 1}, {0, 0, 0}}; ///< head position and heading when immersive began
    ViewPose view;
    float half_ipd = kDefaultHalfIpd;
    /// AzaharFrame ipd: the headset's IPD, from the located eyes; half_ipd is half of it.
    Ipd::Smoother ipd;
    Ipd::Notice ipd_notice;
    bool ipd_started = false;   ///< the saved IPD read (the first frame)
    bool ipd_had_saved = false; ///< an IPD was saved before this run: never a toast
    Ipd::Saver ipd_saver;
    bool ipd_saved_now = false; ///< TakeIpdSaved
    bool hw_shader_warned = false;
    // The placement (immersive_layout.h): per game, head-locked (modes 2, 3) and wide (mode 1).
    uint64_t title_id = 0;
    L::Store store;
    bool store_loaded = false;
    L::Placement head_place;
    L::Placement wide_place;
    L::ViewFov view_fov;
    /// AzaharFrame jump: the view the screen is fitted to, held steady (ViewSettle); view_fov
    /// and half_ipd are its values.
    L::ViewSettle view_settle;
    L::ViewFov view_raw; ///< this frame's view as the runtime located it
    bool view_raw_valid = false;
    int view_fov_changes = 0; ///< the settled view's changes (the log line's note)
    L::HeadLocked solved;
    /// AzaharFrame stereo: mode 2's cap on the game's 3D slider (replaced by natural 3D).
    L::StereoCap stereo_cap;
    /// AzaharFrame natural: mode 2's slider (3D Depth x the natural limit); the game's K in use
    /// (eased); the Full modes' screen distance from World Scale (eased, at most a factor 4 a
    /// second); the leaning made from both; mode 3's own stereo.
    L::NaturalSlider natural;
    /// AzaharFrame overshoot: the game's far scenery per slider unit as mode 2's limit uses it
    /// (held at its highest, with a margin from its own noise).
    L::FarMeasureHold far_hold;
    L::EyePerFarInUse eye_k;
    L::RatioRamp full_distance{1.3862944f}; // ln 4
    float full_distance_target = -1.0f; ///< where full_distance is going (m)
    float leaning = -1.0f; ///< game units per metre, this frame
    float pullback_ref_leaning = -1.0f; ///< normal 3rd-person leaning baseline for Camera Pullback
    float pullback_units = 0.0f;        ///< eased Camera Pullback offset in game units
    int64_t pullback_last_ms = 0;       ///< steady clock ms for pullback smoothing
    /// World Scale's migration from 1.2.0 this game run: 0 not looked at yet, 1 done (or not
    /// needed), 2 mode 3 waiting for the game's eyes (the saved distance and 1.2.0's scale hold).
    int world_migration = 0;
    bool k_saved = false;        ///< the game's K went to its file this run
    bool grab_active = false;    ///< the grips hold the immersive screen
    float grab_size = -1.0f;     ///< the screen's size when they took it
    long world_toasted = -1;     ///< the grip changed World Scale (the whole percent it reached)
    /// 1.2.0 fix lane B: the resize's toast (Names::ScreenSizeToast) at a readable rate, keyed by
    /// the whole percent and "May Feel Locked" (Names::ScreenSizeWhole x 2 + locked).
    L::WorldScaleToastGate size_toast;
    L::WorldScaleToastGate world_toast; ///< what the grip's toast shows, and when
    L::Mode3Stereo mode3;
    float quad_half = L::kQuadsOnEyes; ///< mode 3's eye quads from the middle (NaN: on the eyes)
    float natural_logged_limit = -1.0f;
    uint32_t natural_logged_depth = 1000;
    int natural_logged_source = -1; ///< L::EyePerFarInUse::Source
    float natural_logged_leaning = -1.0f;
    float natural_logged_world = -1.0f;
    /// AzaharFrame oot: mode 2's menu rule (L::MenuExact), and whether it was last on (the log).
    L::MenuExact menu_exact;
    bool menu_exact_on = false;
    float stereo_cap_logged = -1.0f; ///< the cap last logged (below 0: none)
    /// AzaharFrame integ8: the "stereo far" line, on a meaningful change, else every 10 s: what it
    /// last said, and the far angle's range over the seconds since.
    Common::FrameLog::ChangeGate far_gate;
    float far_said_deg = -1.0f, far_said_allow = -1.0f;
    bool far_said_diverges = false;
    float far_min_deg = 0.0f, far_max_deg = 0.0f;
    int far_secs = 0;
    /// AzaharFrame overshoot: mode 2's slider over the same seconds: how often it moved and its
    /// range (the line says so: hunting shows).
    int slider_moves = 0;
    float slider_sent = -1.0f, slider_min = 0.0f, slider_max = 0.0f;
    /// And the far scenery of the frames on view (the game's last frames, FarPerSlider::Drawn, on
    /// the screen as it is that XR frame), every XR frame: the worst, and how many were past
    /// parallel. The line's own figure is the median of the game's last second on the screen as
    /// it is now, which is a second behind while the screen moves.
    float view_worst_deg = 1e9f;
    int view_frames = 0, view_past = 0;
    L::Adjuster adjuster;
    /// AzaharFrame aa6dof2: the grips while Angel's Aim keeps the screen fixed (OnGameInput).
    L::FixedScreenGrip fixed_grip;
    bool grip_on_fixed = false; ///< a grip is down on the fixed screen (GripOnFixedScreen)
    /// The global Immersive Offset (vr_immersive_offset_x, _y), read every frame.
    L::LensOffset offset;
    bool offset_logged = false;
    int64_t last_input_ns = 0;
    /// AzaharFrame doubling: SteamVR's last recenter (the LOCAL space moved then): a picture
    /// drawn with a head pose located before it is not anchored.
    XrTime recentre_time = 0;
    /// AzaharFrame doubling: per second, while a Full mode is engaged: how old the picture on
    /// view is against this frame's display time, how far the head turned since it was drawn
    /// (what a head-locked screen shows as the world swinging with the head), and how many
    /// frames the screen was anchored.
    struct AgeStats {
        int64_t since_ns = 0;
        uint32_t frames = 0, anchored = 0, no_pose = 0;
        double age_sum_ms = 0, age_max_ms = 0, turn_sum_deg = 0, turn_max_deg = 0;
        uint32_t pictures = 0; ///< different pictures seen (by their pose time)
        int64_t last_picture = 0;
        uint32_t run = 0;           ///< display frames the current picture has been on view
        uint32_t runs[4]{};         ///< pictures on view for 1, 2, 3, 4 or more display frames
        /// AzaharFrame jump: the middle of the view as located each frame (lowest, highest),
        /// and the frames whose view was more than kViewSettleChangeDeg from the fitted one.
        float mid_min_deg = 1e9f, mid_max_deg = -1e9f;
        uint32_t view_off = 0;
        /// AzaharFrame turns: in the anchored frames, how far the screen's middle is, seen from
        /// the eye now, from the direction its picture was drawn in (what scenery far away is
        /// off by), and how far that moved since the frame before (a double image's spacing).
        uint32_t slip_frames = 0, step_frames = 0;
        double slip_sum_deg = 0, slip_max_deg = 0, step_sum_deg = 0, step_max_deg = 0;
        /// AzaharFrame turns: the head from the rest pose (yaw, pitch) and the game camera given
        /// (yaw, pitch), lowest and highest, degrees.
        float head_yaw[2]{1e9f, -1e9f}, head_pitch[2]{1e9f, -1e9f};
        float cam_yaw[2]{1e9f, -1e9f}, cam_pitch[2]{1e9f, -1e9f};
        uint32_t cam_frames = 0;
        /// AzaharFrame heldquad: anchored frames whose picture's camera was in the pose ring
        /// (held as the game would draw it now), and those whose was not (held rigid).
        uint32_t held = 0, held_missed = 0;
        /// AzaharFrame imglag: frames whose picture on view was the one the last xrEndFrame
        /// carried, the newest because that frame had no top screen (or the one sent was no
        /// longer kept), and the pictures never on view (released and replaced within a refresh).
        uint32_t by_sent = 0, no_sent = 0, gone = 0, never_on_view = 0;
    } age;
    /// AzaharFrame turns: the last anchored frame's offsets (degrees across, up; per eye).
    bool slip_prev_valid = false;
    float slip_prev[2][2]{};
    /// AzaharFrame heldquad: each display frame's head pose and game camera (OnFrame), for
    /// holding a picture shown again as the game would draw it now (Screens, L::HeldQuad).
    L::PoseRing poses;
    /// AzaharFrame imglag: the picture on view's serial at the last per-frame look (OnFrame),
    /// for the count of pictures never on view.
    uint64_t on_view_serial = 0;
    /// AzaharFrame imglag: the counts at the last per-second line (it says the change since).
    ImageLag::Counts lag_counts;
};

State g;

bool IsViewMode(u32 mode) {
    return mode >= 2;
}

// AzaharFrame depth: the game camera's projection, measured on the emulation thread
// (vr_view_matrix.h) every quarter second, in the last second and since this game started.
// AzaharFrame immersive: CameraFilter splits it into the camera the screen is sized and shaped
// with (it changes only for a new scene, never for a zoom) and the live angle the gain follows.
// Gone for a second (a menu, the bottom screen in focus), the last one is kept until the next.
// AzaharFrame widerview: the level in use (the setting, or AZAHARFRAME_IMMERSIVE_WIDER).
// AzaharFrame fovaxis: per axis (frame_xr/render_margin.h); the variable sets both.
u32 WiderLevel(Margin::Axis axis = Margin::Axis::Horizontal) {
    if (!GetCoreCapabilities().has_render_margin) {
        return 0;
    }
    if (g.tuning.wider_level >= 0) {
        return static_cast<u32>(g.tuning.wider_level);
    }
    return std::min(Margin::Level(axis), L::kMaxWiderLevel);
}

// AzaharFrame fovaxis: options.wider and wider_y from the levels (wider_y 0, "the same", when
// equal: every build before's numbers).
// AzaharFrame fovaxis: Render Margin applies with Stretch only (Layout::MarginFactor): in Field
// of View both factors are 1.0x and the scales alone decide what is drawn. Again on a mode change.
void ApplyMarginOptions() {
    const float x = L::MarginFactor(g.wider_level, g.scale_mode);
    const float y = L::MarginFactor(g.wider_level_y, g.scale_mode);
    g.options.wider = x;
    g.options.wider_y = x == y ? 0.0f : y;
}

void SetMarginOptions(u32 x, u32 y) {
    g.wider_level = x;
    g.wider_level_y = y;
    ApplyMarginOptions();
}

// "Render Margin 1.4x" or "Render Margin 1.4x across, 1.2x up and down" (the log); in Field of
// View with "(applies with Stretch)": not drawn then.
std::string MarginLog() {
    const char* note = g.scale_mode == L::ScaleMode::Stretch ? "" : " (applies with Stretch)";
    if (g.wider_level == g.wider_level_y) {
        return fmt::format("{} {:.1f}x{}", Names::kRenderMargin, L::WiderFactor(g.wider_level),
                           note);
    }
    return fmt::format("{} {:.1f}x across, {:.1f}x up and down{}", Names::kRenderMargin,
                       L::WiderFactor(g.wider_level), L::WiderFactor(g.wider_level_y), note);
}

// AzaharFrame fovscale: Horizontal and Vertical Scale as Stretch or Field of View (any value
// past 1 is Field of View, the default).
L::ScaleMode ScaleModeSetting() {
    return Settings::values.vr_immersive_scale_mode.GetValue() == 0 ? L::ScaleMode::Stretch
                                                                     : L::ScaleMode::FieldOfView;
}

// AzaharFrame fovscale: what each scale draws and what is left as a stretch, when it changes
// (not while mode 2's menu rule eases in or out); and the gains, to 4 decimals, when they move
// by more than 0.1 % (at most once a second, so a Detect Game FOV slew is a line a second and
// the settled value is always logged), for hold.py.
void LogScaleSplit(float menu_weight) {
    const L::HeadLocked& s = g.solved;
    if (menu_weight == 0.0f || menu_weight == 1.0f) {
        const float now[4]{s.factor, s.stretch_x, s.factor_y, s.stretch_y};
        bool moved = false;
        for (int i = 0; i < 4; i++) {
            moved |= std::abs(now[i] - g.split_logged[i]) > 0.005f;
        }
        if (moved) {
            std::copy(now, now + 4, g.split_logged);
            LOG_INFO(Frontend,
                     "xr: immersive: {} {}%: draws {:.2f}x, stretch {:.2f}; {} {}%: draws "
                     "{:.2f}x, stretch {:.2f} ({}{})",
                     Names::kHorizontalScale, g.scale_x, s.factor, s.stretch_x,
                     Names::kVerticalScale, g.scale_y, s.factor_y, s.stretch_y,
                     L::ScaleModeName(g.scale_mode),
                     menu_weight == 1.0f ? ", the game's own screen: stretched" : "");
        }
    }
    const int64_t now_ms = VideoCore::Immersive::SteadyMs();
    const auto off = [](float a, float b) { return std::abs(a - b) > 0.001f * std::abs(b); };
    if ((off(s.gain_x, g.gains_logged[0]) || off(s.gain, g.gains_logged[1])) &&
        now_ms - g.gains_logged_ms >= 1000) {
        g.gains_logged[0] = s.gain_x;
        g.gains_logged[1] = s.gain;
        g.gains_logged_ms = now_ms;
        LOG_INFO(Frontend, "xr: immersive: gains {:.4f} across, {:.4f} up and down", s.gain_x,
                 s.gain);
    }
}

// AzaharFrame fovonce: Match Game Camera's choice in effect (the environment variables win:
// AZAHARFRAME_IMMERSIVE_MEASURE=0 or AZAHARFRAME_IMMERSIVE_FOV make it Off).
Settings::MatchGameCamera MatchMode() {
    if (!g.tuning.measure || g.tuning.fov_from_env) {
        return Settings::MatchGameCamera::Off;
    }
    return static_cast<Settings::MatchGameCamera>(
        std::min<u32>(Settings::values.vr_immersive_match_camera_mode.GetValue(), 2));
}

// Always: the screen and the gain follow the measured camera. Off and Set Once: the settings.
bool MatchCamera() {
    return MatchMode() == Settings::MatchGameCamera::Always;
}

// AzaharFrame fovonce: whether the game camera is measured: Always, or Set Once until it has a
// value for this game (or gave up for this run).
bool Measuring() {
    switch (MatchMode()) {
    case Settings::MatchGameCamera::Always:
        return true;
    case Settings::MatchGameCamera::SetOnce:
        return !Settings::values.vr_immersive_fov_measured.GetValue() &&
               g.estimate.GetState() == L::FovEstimate::State::Measuring;
    default:
        return false;
    }
}

float DegFromTan(float tan_half_y) {
    return std::clamp(2.0f * std::atan(tan_half_y) / L::kDegToRad, 30.0f, 110.0f);
}

// AzaharFrame fovonce: Set Once has a value (or none came): written into this game's own
// Immersive Game FOV, which is used from then on; the Qt side saves it (TakeMeasuredFov).
void FinishSetOnce() {
    const int64_t secs = g.estimate.MeasuringMs() / 1000;
    if (g.estimate.GetState() == L::FovEstimate::State::Done) {
        const int fov = g.estimate.Value();
        auto& game_fov = Settings::values.vr_immersive_game_fov;
        game_fov.SetGlobal(false);
        game_fov.SetValue(fov);
        auto& measured = Settings::values.vr_immersive_fov_measured;
        measured.SetGlobal(false);
        measured.SetValue(true);
        g_fov_written = fov;
        LOG_INFO(Frontend,
                 "xr: immersive: Detect Game FOV Once: the game camera is {} degrees high "
                 "({:.0f} % of {:.1f} s that held, after {} s); Immersive Game FOV set to {} "
                 "for this game, nothing measured from now on",
                 fov, 100.0f * g.estimate.Share(), g.estimate.CountedMs() / 1000.0, secs, fov);
        ShowToastText(fmt::format("Game FOV Detected: {}°", fov), ToastTime::Long);
    } else {
        const int fov = static_cast<int>(std::lround(g.game_fov_y_deg));
        LOG_INFO(Frontend,
                 "xr: immersive: Detect Game FOV Once: no steady game camera in {} s "
                 "({:.1f} s held, the most at one angle {:.0f} %); Immersive Game FOV stays {}",
                 secs, g.estimate.CountedMs() / 1000.0, 100.0f * g.estimate.Share(), fov);
        ShowToastText(fmt::format("Couldn't Detect Game FOV \u00b7 Kept {}°", fov),
                      ToastTime::Long);
    }
}

void UpdateMeasuredCamera() {
    const Settings::MatchGameCamera match = MatchMode();
    const u32 match_now = static_cast<u32>(match);
    const uint32_t remeasure = g_remeasure.load();
    // Set Once chosen (from another choice, or again): this game measures anew.
    if ((match == Settings::MatchGameCamera::SetOnce && g.match_seen != match_now) ||
        remeasure != g.remeasure_seen) {
        g.estimate.Reset();
    }
    g.match_seen = match_now;
    g.remeasure_seen = remeasure;
    const int64_t now = VideoCore::Immersive::SteadyMs();
    if (!Measuring()) { // AzaharFrame depth: Match Game Camera off, the settings as they are
        g.camera.Reset();
        g.follow.Reset();
        return;
    }
    if (match == Settings::MatchGameCamera::SetOnce) {
        // Only the time a game in a Full mode is on view counts (not the menu, not a pause).
        const int64_t dt = g.engaged ? std::clamp<int64_t>(now - g.estimate_tick_ms, 0, 100) : 0;
        g.estimate.Tick(dt);
    }
    g.estimate_tick_ms = now;
    float tan_half_y = 0.0f, aspect = 0.0f;
    int64_t stamp = 0;
    if (VideoCore::Immersive::g_measured_projection.Read(std::max(now - 1000, g.game_start_ms),
                                                        tan_half_y, aspect, stamp) &&
        stamp != g.camera_stamp) {
        g.camera_stamp = stamp;
        const bool first = g.camera.ScreenFovDeg() <= 0.0f;
        const unsigned change = g.camera.Add(tan_half_y, aspect);
        if (change & L::CameraFilter::Screen) {
            LOG_INFO(Frontend,
                     "xr: immersive: game camera measured {:.1f} degrees high, {:.3f} wide{}",
                     g.camera.ScreenFovDeg(), g.camera.ScreenAspect(), first ? "" : " (changed)");
        } else if (change & L::CameraFilter::Live) {
            LOG_DEBUG(Frontend,
                      "xr: immersive: game camera now {:.1f} degrees high (the screen keeps "
                      "its size and shape)",
                      g.camera.LiveFovDeg());
        }
        if (std::isfinite(tan_half_y) && tan_half_y > 0.0f) {
            const float deg = 2.0f * std::atan(tan_half_y) / L::kDegToRad;
            if (match == Settings::MatchGameCamera::Always) {
                g.follow.Add(stamp, DegFromTan(tan_half_y));
            } else if (g.engaged) {
                g.estimate.Add(stamp, deg);
            }
            if (g.tuning.fov_trace) {
                LOG_INFO(Frontend, "xr: immersive: fov trace: measured {:.2f} at {} ms", deg,
                         stamp - g.game_start_ms);
            }
        }
    }
    if (match == Settings::MatchGameCamera::SetOnce &&
        g.estimate.GetState() != L::FovEstimate::State::Measuring) {
        FinishSetOnce();
    }
}

// AzaharFrame kiuvr: Kid Icarus: Uprising's first person test switch is on for the game on view
// (kiu_first_person.h).
bool KiuFirstPerson() {
    return Kiu::FirstPerson::ForTitle(g_title_id.load(std::memory_order_relaxed));
}

// AzaharFrame kiufov: first person's screen (Layout::SolveKiuFirstPerson) when it changes by
// more than half a percent, at most once a second, and the first time.
void LogKiuFirstPersonScreen(float fov_deg, bool from_scene, float aspect, float factor_max) {
    static float logged[4]{};
    static int64_t logged_ms = 0;
    const L::HeadLocked& s = g.solved;
    const float now[4]{s.factor, s.factor_y, fov_deg, aspect};
    bool moved = false;
    for (int i = 0; i < 4; i++) {
        moved |= std::abs(now[i] - logged[i]) > 0.005f * std::abs(now[i]);
    }
    const int64_t now_ms = VideoCore::Immersive::SteadyMs();
    if (!moved || (logged_ms != 0 && now_ms - logged_ms < 1000)) {
        return;
    }
    std::copy(now, now + 4, logged);
    logged_ms = now_ms;
    const float across = 2.0f * Deg(std::atan(s.tan_half_y * s.aspect));
    const float high = 2.0f * Deg(std::atan(s.tan_half_y));
    LOG_INFO(Frontend,
             "xr: Kid Icarus first person: the screen at true size (gains {:.4f} across, {:.4f} "
             "up and down): the game draws {:.2f}x across, {:.2f}x up and down (at most {:.1f}x), "
             "its angle {:.2f} degrees high ({}), shape {:.3f}; the screen {:.0f} x {:.0f} "
             "degrees at {:.1f} degrees (the view's middle)",
             s.gain_x, s.gain, s.factor, s.factor_y, factor_max, fov_deg,
             from_scene ? "the scene's projection" : "the live angle", aspect, across, high,
             Deg(s.pitch_rad));
}

// AzaharFrame kiuvr: what mode 3 draws with this frame (the rest pose, the head, the rotation
// given to the game, the leaning scale), for the first person switch's room <-> game transform.
void KiuFirstPersonFrame(u32 mode) {
    if (!KiuFirstPerson() || !g.engaged || !IsViewMode(mode) || !g.view.valid) {
        return;
    }
    const auto in = [](const XrPosef& p) {
        return Input::KiuRoom::Pose{
            {p.position.x, p.position.y, p.position.z},
            {p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w}};
    };
    const XrQuaternionf rel = Normalized(Mul(Conj(g.ref.orientation), g.view.head.orientation));
    const Input::Quatf given = L::GameCameraRotation({rel.x, rel.y, rel.z, rel.w}, g.solved);
    Kiu::FirstPerson::View view;
    view.valid = true;
    view.rest = {in(g.ref).p, in(g.ref).q};
    view.head = in(g.view.head);
    view.given = {given.x, given.y, given.z, given.w};
    view.units_per_metre = std::max(g.leaning, 0.0f) * g.tuning.position_scale;
    view.gain_x = g.solved.gain_x;
    view.gain_y = g.solved.gain;
    view.screen_pitch = g.solved.pitch_rad;
    view.screen_yaw = g.solved.yaw_rad;
    view.measured_aspect = g.camera.ScreenFovDeg() > 0.0f ? g.camera.ScreenAspect() : 0.0f;
    Kiu::FirstPerson::PublishView(view);
}

// AzaharFrame immersive: the immersive mode in use, the setting's (every game can turn it on).
// AzaharFrame kiumode: as drawn: Angel's Aim (4) is mode 3 here and for the renderer (data.mode).
u32 ModeInUse() {
    if (!GetCoreCapabilities().has_immersive_modes) {
        return 0;
    }
    return Settings::ImmersiveRenderMode();
}

L::ScreenDecision Decision() {
    L::ScreenState s;
    s.mode = g.mode;
    s.live = g.live;
    s.hide_bottom = g.hide_bottom;
    s.bottom_toggled = g.bottom_toggled;
    s.bottom_focused = g.focus_bottom;
    s.menu_open = g.menu_open;
    s.cutscene = KiuFirstPerson() && Kiu::FirstPerson::Cutscene() &&
                 Kiu::FirstPerson::CutscenesOnScreen(); // AzaharFrame kiu140
    s.game_menu = GameMenu(); // AzaharFrame kiu1s
    s.view_valid = g.view.valid;
    return L::Decide(s);
}

bool BottomShown() {
    return Decision().show_bottom;
}

L::Placement DefaultPlacement() {
    L::Placement p;
    p.distance = g.tuning.distance;
    return p;
}

// AzaharFrame immersive2: the head-locked default is the world at its own scale (gain 1), 3 m
// ahead, and grows with Wider View; a preset can make a game's screen a little bigger or smaller
// (presets.h screen_size).
L::Placement DefaultHeadPlacement() {
    L::Placement p;
    p.distance = g.tuning.head_distance;
    if (const ImmersivePreset* preset = FindImmersivePreset(g.title_id)) {
        if (preset->screen_size > 0.0f) {
            p.size = preset->screen_size;
        }
        if (preset->own_placement) { // AzaharFrame presets: the owner's tuned pitch and distance
            p.pitch_deg = preset->place_pitch_deg;
            p.distance = preset->place_distance;
        }
    }
    return L::Clamped(p);
}

void LoadStore() {
    if (g.store_loaded) {
        return;
    }
    g.store_loaded = true;
    std::string text;
    if (FileUtil::ReadFileToString(true, PlacementPath(), text) > 0) {
        g.store.Parse(text);
    }
}

void SaveStore() {
    const std::string path = PlacementPath();
    const std::string text = g.store.Format();
    if (!Common::WriteFileAtomic(path, text)) { // AzaharFrame harden: fsynced, atomic
        LOG_WARNING(Frontend, "xr: immersive: could not save the screen placement");
    }
}

void LogPlacement(const char* what, const L::Placement& p, bool wide) {
    LOG_INFO(Frontend, "xr: immersive {} placement ({}): {:.1f} degrees from the view's middle, "
                       "{:.2f} m, size {:.2f}",
             wide ? "wide" : "head-locked", what, p.pitch_deg, p.distance, p.size);
}

// AzaharFrame immersive: AZAHARFRAME_TEST_RESOLUTION="<seconds>:<factor>" sets Internal
// Resolution that long after the game started, once, as the menu does (mock runs that check a
// resolution change mid-game).
void TestResolutionHook() {
    static const char* env = Common::TestHookEnv("AZAHARFRAME_TEST_RESOLUTION");
    static bool done = false;
    if (!env || done || g.game_start_ms == 0) {
        return;
    }
    float at = 0.0f;
    unsigned factor = 0;
    if (std::sscanf(env, "%f:%u", &at, &factor) != 2 || factor < 1 || factor > 10) {
        done = true;
        return;
    }
    if (VideoCore::Immersive::SteadyMs() - g.game_start_ms >= static_cast<int64_t>(at * 1000)) {
        done = true;
        Settings::RunningGraphics().resolution_factor.SetValue(factor);
        LOG_INFO(Frontend, "xr: immersive: test: Internal Resolution {}x", factor);
    }
}

// AzaharFrame imglag: the picture the screen is anchored to on this display frame: the one the
// compositor shows on it (PictureOnView: with the runtime's image lag, the one the last
// xrEndFrame carried, found by its release serial). Its pose is the anchor, its time the pose
// ring's key for the held quad and what the 250 ms limit is judged on. A picture without a pose
// (drawn outside the Full modes, before a recentre) is shown as before: not anchored.
VideoCore::XrContentPose AnchorContent() {
    return PictureOnView().picture.content;
}

bool AnchorPose(XrTime display, XrPosef& head, const Layout::HeldPose** held) {
    if (held) {
        *held = nullptr;
    }
    if (!g.engaged || !IsViewMode(g.mode)) {
        return false;
    }
    const VideoCore::XrContentPose shown = AnchorContent();
    if (!ImageLag::AnchorUsable(shown, display, g.recentre_time, g.tuning.anchor_max_ms)) {
        return false;
    }
    head = ToXr(shown);
    if (held) {
        *held = g.poses.Find(shown.time);
    }
    return true;
}

// AzaharFrame stereo: no cap (another mode, 3D Depth 0, no game): the game sees the user's
// slider again.
void StopStereoCap() {
    if (g.stereo_cap_logged >= 0.0f) {
        LOG_INFO(Frontend, "xr: 3D Depth {} % no longer limited",
                 Settings::values.factor_3d.GetValue());
    }
    g.stereo_cap.Reset();
    g.stereo_cap_logged = -1.0f;
    Settings::frame_vr_stereo_cap.store(-1.0f, std::memory_order_relaxed);
}

// AzaharFrame natural: 3D Depth in the Full modes, percent of the natural 3D.
uint32_t NaturalDepth() {
    const auto& v = Settings::values;
    return L::NaturalDepthPercent(!v.vr_immersive_depth.UsingGlobal(), v.vr_immersive_depth.GetValue(),
                                  !v.factor_3d.UsingGlobal(), v.factor_3d.GetValue());
}

// AzaharFrame natural: what goes to the game's file while it plays (TakeWorldScaleSave).
std::mutex g_world_save_mutex;
std::optional<WorldScaleSave> g_world_save;

void QueueWorldScaleSave(const WorldScaleSave& save) {
    std::scoped_lock lock{g_world_save_mutex};
    if (g_world_save) { // one waiting already: merge
        if (save.world_scale > 0.0f) {
            g_world_save->world_scale = save.world_scale;
            g_world_save->migrated = g_world_save->migrated || save.migrated;
        }
        if (save.eye_per_far > 0.0f) {
            g_world_save->eye_per_far = save.eye_per_far;
        }
        return;
    }
    g_world_save = save;
}

// AzaharFrame natural: World Scale, percent (10 to 400; 100 Automatic).
float WorldScaleSetting() {
    return L::ClampWorldScale(Settings::values.vr_immersive_world_scale.GetValue());
}

// AzaharFrame natural: World Scale set while the game plays (the grips, the migration): this
// game's own value at once, its file through Qt.
void SetWorldScale(float percent, bool migrated) {
    auto& s = Settings::values.vr_immersive_world_scale;
    const float p = L::ClampWorldScale(percent);
    if (g.title_id) {
        s.SetGlobal(false);
    }
    s.SetValue(p);
    if (g.title_id) {
        Settings::values.vr_immersive_world_set.SetGlobal(false);
        Settings::values.vr_immersive_world_set.SetValue(true);
        QueueWorldScaleSave({p, -1.0f, migrated});
    }
}

// AzaharFrame natural: 1.2.0's head-motion scale from the old settings: the fallback where the
// game's 3D cannot be read, and what the migration reproduces in mode 3.
float OldLeaning() {
    const auto& v = Settings::values;
    return L::GamePositionScale(
        static_cast<int>(std::min<u32>(v.vr_immersive_positional_game_scaler.GetValue(), 2)),
        v.factor_3d.GetValue());
}

// AzaharFrame natural: World Scale's migration, once a game (immersive_layout.h, design: the
// look and the head movement as in 1.2.0). Mode 2 keeps the saved distance; mode 3 waits for
// the game's eyes and keeps 1.2.0's leaning and eye offset (the screen's distance changes, on
// the eyes, so the picture does not).
void MigrateWorldScale(u32 mode) {
    const auto& v = Settings::values;
    if (g.world_migration == 1) {
        return;
    }
    const bool follow = v.vr_immersive_follow_screen.GetValue();
    const float size = L::Clamped(g.head_place).size;
    if (g.world_migration == 0) {
        const bool done =
            !g.title_id || !L::WorldScaleToMigrate(!v.vr_immersive_world_scale.UsingGlobal(),
                                                   v.vr_immersive_world_set.GetValue() &&
                                                       !v.vr_immersive_world_set.UsingGlobal());
        if (done) {
            g.world_migration = 1;
            return;
        }
        if (mode == 2) {
            const float p =
                L::MigrateWorldScaleMode2(L::Clamped(g.head_place).distance, size, follow);
            LOG_INFO(Frontend,
                     "xr: World Scale migrated for mode 2: {:.1f} % keeps the screen at {:.2f} m "
                     "(1.2.0 leaned {:.1f} game units per metre; now matched to the game's 3D)",
                     p, L::Clamped(g.head_place).distance, OldLeaning());
            SetWorldScale(p, true);
            g.world_migration = 1;
            return;
        }
        LOG_INFO(Frontend, "xr: World Scale: migrating mode 3 once the game's eyes are read; "
                           "until then 1.2.0's {:.1f} game units per metre at {:.2f} m",
                 OldLeaning(), L::Clamped(g.head_place).distance);
        g.world_migration = 2;
        return;
    }
    // Mode 3 waiting: the game's own eyes, read.
    if (mode != 3) {
        return; // mode 2 now: its own rule on the next game start
    }
    const float k = VideoCore::Immersive::g_stereo_eye_per_far.load(std::memory_order_relaxed);
    const int samples = VideoCore::Immersive::g_stereo_eye_samples.load(std::memory_order_relaxed);
    if (!(k > 0.0f) || samples < L::EyePerFarInUse::kSaveAfter) {
        return;
    }
    const float old = OldLeaning();
    bool exact = false;
    const float p = L::MigrateWorldScaleMode3(g.solved, k, old, size, follow, &exact);
    if (exact) {
        // At once, both: the leaning and our eyes stay exactly as they were (the screen moves on
        // the eyes, so the picture does not).
        g.full_distance.Set(L::FullDistance(p, size, follow));
        g.eye_k.Set(k);
        LOG_INFO(Frontend,
                 "xr: World Scale migrated for mode 3: {:.1f} % (the screen from {:.2f} to {:.2f} "
                 "m) keeps 1.2.0's {:.1f} game units per metre (game K {:.1f})",
                 p, L::Clamped(g.head_place).distance, L::FullDistance(p, size, follow), old, k);
    } else {
        // Clamped to World Scale's range, or Automatic (1.2.0 did not move the camera): the
        // leaning and our eyes change, so the distance and K ease there (their ramps).
        LOG_INFO(Frontend,
                 "xr: World Scale migrated for mode 3: {:.1f} % (the screen from {:.2f} to {:.2f} "
                 "m, eased); {} (game K {:.1f})",
                 p, L::Clamped(g.head_place).distance, L::FullDistance(p, size, follow),
                 old > 0.0f ? fmt::format("1.2.0's {:.1f} game units per metre is out of World "
                                          "Scale's range, so the nearest end",
                                          old)
                            : std::string("1.2.0 did not move the camera, so Automatic"),
                 k);
    }
    SetWorldScale(p, true);
    g.world_migration = 1;
}

// AzaharFrame natural: the Full modes' screen distance: World Scale's (eased), or the saved one
// while mode 3's migration waits.
float FullScreenDistance(u32 mode) {
    const auto& v = Settings::values;
    const L::Placement p = L::Clamped(g.head_place);
    const float target = g.world_migration == 2 && mode == 3
                             ? p.distance
                             : L::FullDistance(WorldScaleSetting(), p.size,
                                               v.vr_immersive_follow_screen.GetValue());
    g.full_distance_target = target;
    // AzaharFrame overshoot: in mode 2 the screen goes no farther than the game's far scenery as
    // drawn now allows (with the margin in use): it waits for the game to draw with the lower
    // slider sent for where it is going (UpdateNatural), so not even the frames of the game's
    // lag go past parallel.
    float ceiling = std::numeric_limits<float>::infinity();
    if (mode == 2) {
        const float drawn =
            VideoCore::Immersive::g_stereo_far_drawn.load(std::memory_order_relaxed);
        if (drawn > 0.0f) {
            ceiling =
                L::ParallelDistance(g.solved, g.half_ipd, drawn * (1.0f + g.far_hold.Margin()));
        }
    }
    return g.full_distance.Update(target, VideoCore::Immersive::SteadyMs(), ceiling);
}

// AzaharFrame natural: the leaning scale in game units per metre: the game's K (measured, saved
// from an earlier run, or 1.2.0's scale at the screen as saved; L::EyePerFarInUse, eased) over
// the picture's width at the World Scale distance. The game's K goes to its file once measured.
float NaturalLeaningNow() {
    const auto& v = Settings::values;
    const float measured =
        VideoCore::Immersive::g_stereo_eye_per_far.load(std::memory_order_relaxed);
    const int samples = VideoCore::Immersive::g_stereo_eye_samples.load(std::memory_order_relaxed);
    const float saved = v.vr_immersive_eye_per_far.UsingGlobal()
                            ? -1.0f
                            : v.vr_immersive_eye_per_far.GetValue();
    L::HeadLocked at_saved = g.solved;
    at_saved.distance = L::Clamped(g.head_place).distance;
    const float k = g.eye_k.Update(measured, samples, saved, L::EyePerFarFor(at_saved, OldLeaning()),
                                   VideoCore::Immersive::SteadyMs());
    if (g.eye_k.From() == L::EyePerFarInUse::kMeasured && !g.k_saved && g.title_id &&
        g.world_migration != 2) {
        g.k_saved = true;
        if (!(saved > 0.0f) || std::abs(g.eye_k.Target() / saved - 1.0f) > 0.02f) {
            Settings::values.vr_immersive_eye_per_far.SetGlobal(false);
            Settings::values.vr_immersive_eye_per_far.SetValue(g.eye_k.Target());
            QueueWorldScaleSave({-1.0f, g.eye_k.Target(), false});
        }
    }
    return L::NaturalLeaning(g.solved, k);
}

// AzaharFrame natural: mode 2 shows the game 3D Depth x the natural limit (the slider at which its
// far scenery is parallel on this screen, from its far width per slider unit measured live, the
// screen's size, distance and factor and the IPD, every frame); mode 3 makes the same with its
// own eyes (L::Mode3Natural). Both lean by the same scale. While the in-game menu shows (not
// engaged) the slider holds as it is.
void UpdateNatural(u32 mode) {
    if (mode != 2 && mode != 3) {
        if (Settings::frame_vr_natural_slider.load(std::memory_order_relaxed) >= 0.0f) {
            Settings::frame_vr_natural_slider.store(-1.0f, std::memory_order_relaxed);
        }
        g.natural.Reset();
        g.far_hold.Reset();
        g.slider_sent = -1.0f;
        g.slider_moves = g.view_frames = g.view_past = 0;
        g.view_worst_deg = 1e9f;
        g.quad_half = L::kQuadsOnEyes;
        g.natural_logged_limit = -1.0f;
        g.natural_logged_depth = 1000;
        return;
    }
    Settings::frame_vr_stereo_cap.store(-1.0f, std::memory_order_relaxed); // replaced by this
    const u32 depth = NaturalDepth();
    const float f = static_cast<float>(depth) / 100.0f;
    // AzaharFrame kiuvr: first person leans by its own scale (life size); the game's K is
    // neither read nor saved meanwhile.
    const float leaning =
        KiuFirstPerson() ? Kiu::FirstPerson::UnitsPerMetre() : NaturalLeaningNow();
    g.leaning = leaning;
    const int source = static_cast<int>(g.eye_k.From());
    if (mode == 2) {
        if (g.engaged) {
            // AzaharFrame overshoot: the game's far scenery per slider unit as measured lately,
            // held at its highest with a margin from its own noise (L::FarMeasureHold): the far
            // scenery exactly at parallel with no fixed margin, and no hunting with the scene.
            const int64_t now = VideoCore::Immersive::SteadyMs();
            const float per = g.far_hold.Update(
                VideoCore::Immersive::g_stereo_far_per_slider_recent.load(
                    std::memory_order_relaxed),
                VideoCore::Immersive::g_stereo_far_taken.load(std::memory_order_relaxed), now);
            // The screen moving farther (World Scale eased up) makes the far scenery wider
            // apart on it before the game draws with a lower slider: the limit at the distance
            // it is going to as well, so it never goes past parallel on the way.
            L::HeadLocked going = g.solved;
            going.distance = std::max(g.solved.distance, g.full_distance_target);
            const float limit =
                std::min(L::StereoSliderLimit(g.solved, g.half_ipd, per, L::kNaturalMarginDeg),
                         L::StereoSliderLimit(going, g.half_ipd, per, L::kNaturalMarginDeg));
            // While the far scenery on view is at parallel already (the game ahead of its
            // measure, which waits while the slider moves) the slider goes no higher.
            const float drawn =
                VideoCore::Immersive::g_stereo_far_drawn.load(std::memory_order_relaxed);
            const float view_deg =
                drawn > 0.0f ? L::StereoFarOnQuad(g.solved, 2, g.half_ipd, drawn).vergence_deg
                             : 1e9f;
            const bool no_higher = view_deg <= 0.0f;
            if (drawn > 0.0f) {
                g.view_worst_deg = std::min(g.view_worst_deg, view_deg);
                ++g.view_frames;
                g.view_past += view_deg < -0.01f ? 1 : 0;
            }
            const float sent = g.natural.Update(f, limit, now, no_higher);
            Settings::frame_vr_natural_slider.store(sent, std::memory_order_relaxed);
            if (sent != g.slider_sent) {
                const bool first = g.slider_sent < 0.0f;
                g.slider_moves += first ? 0 : 1;
                g.slider_min = first ? sent : std::min(g.slider_min, sent);
                g.slider_max = first ? sent : std::max(g.slider_max, sent);
                g.slider_sent = sent;
            }
        }
        g.quad_half = L::kQuadsOnEyes;
    } else {
        Settings::frame_vr_natural_slider.store(-1.0f, std::memory_order_relaxed);
        const float far_width =
            VideoCore::Immersive::g_stereo_far_width.load(std::memory_order_relaxed);
        g.mode3 = L::Mode3Natural(f, leaning, g.half_ipd, L::GameFarOnQuad(g.solved, far_width));
        g.quad_half = g.mode3.quad_half;
    }
    // The log: a new 3D Depth, World Scale or source, the limit 2 % or the leaning 10 % away.
    const float limit = g.natural.Limit();
    const float world = WorldScaleSetting();
    const bool limit_moved =
        mode == 2 && limit >= 0.0f &&
        (g.natural_logged_limit < 0.0f || std::abs(limit - g.natural_logged_limit) > 0.02f * limit);
    const bool leaning_moved =
        leaning > 0.0f &&
        (g.natural_logged_leaning < 0.0f ||
         std::abs(leaning - g.natural_logged_leaning) > 0.1f * g.natural_logged_leaning);
    if (depth != g.natural_logged_depth || source != g.natural_logged_source || limit_moved ||
        leaning_moved || std::abs(world - g.natural_logged_world) > 0.5f) {
        g.natural_logged_depth = depth;
        g.natural_logged_source = source;
        g.natural_logged_leaning = leaning;
        g.natural_logged_world = world;
        if (mode == 2) {
            g.natural_logged_limit = limit;
        }
        static constexpr const char* kSource[] = {
            "from the game's own 3D", "from the game's own 3D as measured in an earlier run",
            "1.2.0's scale (the game's eyes not read yet)", "none yet"};
        const float screen_deg = Deg(2 * std::atan(g.solved.tan_half_y * g.solved.aspect));
        const std::string world_text = fmt::format(
            "World Scale {:.1f} %{} (screen at {:.2f} m, Follow Screen Size {})", world,
            g.world_migration == 2 ? " waiting for the migration" : "", g.solved.distance,
            Settings::values.vr_immersive_follow_screen.GetValue() ? "on" : "off");
        if (mode == 2) {
            LOG_INFO(Frontend,
                     "xr: natural 3D: 3D Depth {} % = the game's 3D at {} (natural {} for the "
                     "screen {:.0f} degrees wide at {:.2f} m, factor {:.2f}, IPD {:.1f} mm{}; "
                     "the game's far scenery taken at its highest of late and {:.1f} % over, "
                     "for its own noise); {}: the head moves the camera {:.1f} game units per "
                     "metre, {}",
                     depth,
                     limit >= 0.0f
                         ? fmt::format("{:.2f} %", 100.0f * std::min(f * limit, 1.0f))
                         : fmt::format("{:.2f} % (probing)", 100.0f * f * L::NaturalSlider::kProbe),
                     limit >= 0.0f ? fmt::format("{:.2f} %", 100.0f * limit)
                                   : std::string("not measured yet"),
                     screen_deg, g.solved.distance, g.solved.factor, 2000.0f * g.half_ipd,
                     g.natural.Clamped() ? "; above the 3DS's full 3D, so 100 % of it" : "",
                     100.0f * g.far_hold.Margin(), world_text, leaning, kSource[source]);
        } else {
            LOG_INFO(Frontend,
                     "xr: natural 3D: 3D Depth {} %, mode 3's eyes {:.4f} game units apart "
                     "({:.1f} per metre of IPD), eye quads {:.1f} mm from the middle (the screen "
                     "{:.0f} degrees wide at {:.2f} m, factor {:.2f}, IPD {:.1f} mm); {}: the "
                     "head moves the camera {:.1f} game units per metre, {}",
                     depth, g.mode3.eye_scaler * 2.0f * g.half_ipd, g.mode3.eye_scaler,
                     1000.0f * g.mode3.quad_half, screen_deg, g.solved.distance, g.solved.factor,
                     2000.0f * g.half_ipd, world_text, leaning, kSource[source]);
        }
    }
}

void OnFrame(const FrameInfo& info) {
    const u32 mode = ModeInUse(); // AzaharFrame immersive
    TestResolutionHook();
    const bool visible =
        info.state == XR_SESSION_STATE_VISIBLE || info.state == XR_SESSION_STATE_FOCUSED;
    if (!info.game_on) {
        // No game: the next one starts with the bottom screen hidden, as in CitraVR.
        g.bottom_toggled = false;
        g.focus_bottom = false;
        g.rest.Forget();
        g.adjuster.Cancel();
    } else if (!g.game_was_on) {
        // A game just started: its per-game settings are loaded; read "Hide Bottom Screen" now.
        g.game_start_ms = VideoCore::Immersive::SteadyMs(); // AzaharFrame depth
        // AzaharFrame stereo: another game's 3D is measured afresh and its cap starts from
        // nothing. A quick save loaded in the same game (the screens go off for a moment) keeps
        // both, so the cap never lifts for the frames it takes to measure again. AzaharFrame oot:
        // the menu rule's "two eyes earlier" likewise.
        if (g_title_id.load() != g.title_id) {
            VideoCore::Immersive::g_stereo_generation.fetch_add(1, std::memory_order_relaxed);
            VideoCore::Immersive::g_stereo_far_per_slider.store(-1.0f, std::memory_order_relaxed);
            // AzaharFrame overshoot: and its recent measure and the far scenery as drawn.
            VideoCore::Immersive::g_stereo_far_per_slider_recent.store(-1.0f,
                                                                       std::memory_order_relaxed);
            VideoCore::Immersive::g_stereo_far_drawn.store(-1.0f, std::memory_order_relaxed);
            // AzaharFrame mk7flat: and the far scenery's width, which mode 3's eye quads use.
            VideoCore::Immersive::g_stereo_far_width.store(-1.0f, std::memory_order_relaxed);
            StopStereoCap();
            // AzaharFrame natural: the game's eyes are measured afresh, the slider and leaning too.
            VideoCore::Immersive::g_stereo_eye_per_far.store(-1.0f, std::memory_order_relaxed);
            VideoCore::Immersive::g_stereo_eye_samples.store(0, std::memory_order_relaxed);
            g.natural.Reset();
            g.far_hold.Reset();
            g.slider_sent = -1.0f;
            g.slider_moves = g.view_frames = g.view_past = 0;
            g.view_worst_deg = 1e9f;
            g.eye_k.Reset();
            g.full_distance.Reset();
            g.pullback_ref_leaning = -1.0f;
            g.pullback_units = 0.0f;
            g.pullback_last_ms = 0;
            g.full_distance_target = -1.0f;
            g.leaning = -1.0f;
            g.world_migration = 0;
            g.k_saved = false;
            g.natural_logged_leaning = -1.0f;
            g.natural_logged_world = -1.0f;
        }
        VideoCore::Immersive::g_world_once.store(false, std::memory_order_relaxed); // AzaharFrame oot
        g.menu_exact.Reset(); // AzaharFrame oot
        g.menu_exact_on = false;
        g.camera.Reset();
        g.estimate.Reset(); // AzaharFrame fovonce
        g.follow.Reset();
        g.angles.Reset();
        g.hide_bottom = Settings::RunningGraphics().hide_bottom_screen.GetValue();
        LOG_INFO(Frontend, "xr: bottom screen {} at start", g.hide_bottom ? "hidden" : "shown");
        // The screen shape and the game camera's angle (per game as well) are read below.
        g.shape_logged = false;
        g.scale_mode = ScaleModeSetting(); // AzaharFrame fovaxis: before the margins
        SetMarginOptions(WiderLevel(Margin::Axis::Horizontal),
                         WiderLevel(Margin::Axis::Vertical)); // AzaharFrame fovaxis
        g.fill.valid = false;
        g.scale_x = L::ScalePercent(Settings::values.vr_immersive_scale_x.GetValue());
        g.scale_y = L::ScalePercent(Settings::values.vr_immersive_scale_y.GetValue());
        g.options.squeeze = L::SqueezeForScale(g.scale_x);
        g.options.squeeze_y = L::SqueezeForScale(g.scale_y);
        std::fill(std::begin(g.split_logged), std::end(g.split_logged), -1.0f);
        g.gains_logged[0] = g.gains_logged[1] = -1.0f;
        LOG_INFO(Frontend, "xr: immersive: {}, Horizontal Scale {}%, Vertical Scale {}% ({})",
                 MarginLog(), g.scale_x, g.scale_y, L::ScaleModeName(g.scale_mode));
        // The saved placement of this game.
        g.title_id = g_title_id.load();
        LoadStore();
        const auto head = g.title_id ? g.store.Get(g.title_id, false) : std::nullopt;
        const auto wide = g.title_id ? g.store.Get(g.title_id, true) : std::nullopt;
        g.head_place = head.value_or(DefaultHeadPlacement());
        g.wide_place = wide.value_or(DefaultPlacement());
        if (head && g.store.OldSize(g.title_id)) {
            // AzaharFrame immersive: saved by an earlier build, against another default: the
            // pitch and distance stay, the size is this build's default (true scale).
            g.head_place.size = DefaultHeadPlacement().size;
            g.store.Set(g.title_id, false, g.head_place);
            SaveStore();
            LogPlacement("earlier build's size replaced by the default", g.head_place, false);
        }
        if (mode != 0) {
            const bool is_wide = !IsViewMode(mode);
            LogPlacement((is_wide ? wide : head) ? "saved" : "default",
                         is_wide ? g.wide_place : g.head_place, is_wide);
        }
    }
    g.game_was_on = info.game_on;
    {
        // AzaharFrame vrsize: global (the player's lenses), every frame, so a reset in Configure
        // shows at once. NudgeOffset writes it on this thread.
        const L::LensOffset offset = L::ClampedOffset(
            {Settings::values.vr_immersive_offset_x.GetValue(),
             Settings::values.vr_immersive_offset_y.GetValue()});
        if (!g.offset_logged || !(offset == g.offset)) {
            LOG_INFO(Frontend, "xr: immersive offset {:.1f} degrees right, {:.1f} up{}",
                     offset.right_deg, offset.up_deg, g.offset_logged ? " (changed)" : "");
            g.offset = offset;
            g.offset_logged = true;
        }
    }
    if (info.screens_live) {
        // AzaharFrame widerview: every frame too (Properties, or the D-pad in StepWiderView).
        // AzaharFrame fovaxis: both axes.
        const u32 wider = WiderLevel(Margin::Axis::Horizontal);
        const u32 wider_y = WiderLevel(Margin::Axis::Vertical);
        if (wider != g.wider_level || wider_y != g.wider_level_y) {
            SetMarginOptions(wider, wider_y);
            LOG_INFO(Frontend, "xr: immersive: {} (changed)", MarginLog());
        }
        // AzaharFrame immersive2: Narrow Screen and Narrow Height are live too (the menu, the
        // game's Properties, or both grips and the D-pad in StepScale): only the quad's shape
        // and the gains change, nothing in the game.
        const int scale_x = L::ScalePercent(Settings::values.vr_immersive_scale_x.GetValue());
        const int scale_y = L::ScalePercent(Settings::values.vr_immersive_scale_y.GetValue());
        if (scale_x != g.scale_x || scale_y != g.scale_y) {
            g.scale_x = scale_x;
            g.scale_y = scale_y;
            g.options.squeeze = L::SqueezeForScale(scale_x);
            g.options.squeeze_y = L::SqueezeForScale(scale_y);
            LOG_INFO(Frontend, "xr: immersive: Horizontal Scale {}%, Vertical Scale {}% (changed)",
                     scale_x, scale_y);
        }
        // AzaharFrame fovscale: Stretch or Field of View, live too (the quad stays; the game
        // draws the new factors from its next frame).
        const L::ScaleMode scale_mode = ScaleModeSetting();
        if (scale_mode != g.scale_mode) {
            g.scale_mode = scale_mode;
            ApplyMarginOptions(); // AzaharFrame fovaxis: Render Margin with Stretch only
            LOG_INFO(Frontend, "xr: immersive: Horizontal and Vertical Scale as {} (changed), {}",
                     L::ScaleModeName(scale_mode), MarginLog());
        }
    }
    if (info.screens_live) {
        // Every frame, so that a change in Configure or a game's Properties shows at once.
        const u32 shape = Settings::values.vr_top_aspect.GetValue();
        const float fov = g.tuning.fov_from_env
                              ? g.tuning.game_fov_y_deg
                              : static_cast<float>(Settings::values.vr_immersive_game_fov.GetValue());
        if (!g.shape_logged || shape != g.shape || fov != g.game_fov_y_deg) {
            g.shape = shape;
            g_top_aspect = AspectFor(shape);
            g.game_fov_y_deg = fov;
            LOG_INFO(Frontend, "xr: top screen shape {} ({:.3f}), game camera {:.0f} degrees high{}",
                     shape, g_top_aspect.load(), g.game_fov_y_deg,
                     g.shape_logged ? " (changed)" : "");
            g.shape_logged = true;
        }
        if (shape == AutoShape::kAutomatic) { // AzaharFrame fixes7: eased, every frame
            g_top_aspect = AutoShape::Aspect();
        }
    }
    g.mode = mode;
    g.live = info.screens_live && visible;
    g.display_time = info.display_time; // AzaharFrame kiuwrist
    // AzaharFrame depth: the emulation thread measures the game camera only while this is set
    // (Match Game Camera on, a game in a Full mode); off, it does no work at all.
    // AzaharFrame fovonce: Always, or Set Once until it has a value.
    VideoCore::Immersive::g_measure_camera.store(info.screens_live && IsViewMode(mode) &&
                                                     Measuring(),
                                                 std::memory_order_relaxed);
    g.view = LatestViewPose();
    // AzaharFrame ipd: the IPD from the eyes SteamVR located (the dial), for the screens and the
    // game's eyes alike; frames whose eye positions are not tracked are ignored.
    {
        if (!g.ipd_started) { // the last IPD read (an earlier run) until the headset's is
            g.ipd_started = true;
            const float saved = Ipd::SavedM(Settings::values.vr_last_ipd_mm.GetValue());
            g.ipd_had_saved = saved > 0.0f;
            g.ipd_saver = Ipd::Saver(saved);
            g.ipd.SetFallback(saved);
            LOG_INFO(Frontend, "xr: IPD {:.1f} mm until the headset's is read ({})",
                     g.ipd.Value() * 1000.0f, g.ipd_had_saved ? "saved" : "default");
        }
        const XrVector3f d = Sub(g.view.eye[1].position, g.view.eye[0].position);
        g.half_ipd = g.ipd.Add(g.view.time, std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z),
                               g.view.views_valid && g.view.eye_positions_tracked) /
                     2.0f;
        float ipd_m = 0.0f;
        if (g.ipd.TakeLog(ipd_m)) {
            LOG_INFO(Frontend, "xr: IPD {:.1f} mm (from the headset)", ipd_m * 1000.0f);
        }
        if (g.ipd_saver.Want(g.ipd, ipd_m)) { // the first value, then moves over 0.5 mm
            Settings::values.vr_last_ipd_mm.SetValue(ipd_m * 1000.0f);
            g.ipd_saved_now = true;
        }
        // Only when no IPD was ever saved and SteamVR gave no eye positions for 10 s: say so,
        // then say when it did.
        const std::string toast = g.ipd_notice.Update(g.view.time, g.ipd, g.ipd_had_saved);
        if (!toast.empty()) {
            LOG_INFO(Frontend, "xr: IPD toast \"{}\"", toast);
            ShowToastText(toast, ToastTime::Long);
        }
    }

    const bool was_engaged = g.engaged;
    g.engaged = Decision().immersive;

    // AzaharFrame immersive: the rest pose at the start, after each pause and after a re-centre
    // (from a head pose located in the re-centred space), never from the render size.
    if (g.rest.Update(g.engaged, g.view.valid, g.view.time)) {
        g.ref = {YawOnly(g.view.head.orientation), g.view.head.position};
        if (was_engaged) {
            LOG_INFO(Frontend, "xr: immersive: view re-centred");
        }
    }
    // AzaharFrame heldquad: the poses kept are about this mode and rest pose only.
    g.poses.Keep(mode, ToIn(g.ref));

    if (g.view.valid) {
        const XrVector3f between = Rotate(Conj(g.view.head.orientation),
                                          Sub(g.view.eye[1].position, g.view.eye[0].position));
        const float half = std::abs(between.x) / 2;
        g.view_raw = L::BothEyes(EyeInHead(g.view.head, g.view.eye[0], g.view.fov[0]),
                                 EyeInHead(g.view.head, g.view.eye[1], g.view.fov[1]));
        g.view_raw_valid = g.view.views_valid;
        // AzaharFrame jump: the screen is fitted to a settled view, not to each frame's: the
        // runtime's per-frame eye views moved the screen and the game's camera up and down.
        if (g.view_raw_valid && g.view_settle.Add(g.view_raw, (half > 0.02f && half < 0.045f) ? half
                                                                            : kDefaultHalfIpd)) {
            g.view_fov = g.view_settle.View();
            LOG_INFO(Frontend,
                     "xr: immersive: both eyes see {:.1f} to {:.1f} degrees across, {:.1f} to "
                     "{:.1f} up, either eye {:.1f} to {:.1f} across, {:.1f} to {:.1f} up, eyes "
                     "{:.1f} mm apart (left eye now {:.1f}/{:.1f}/{:.1f}/{:.1f}); the screen is "
                     "fitted to this{}",
                     Deg(g.view_fov.left), Deg(g.view_fov.right), Deg(g.view_fov.down),
                     Deg(g.view_fov.up), Deg(g.view_fov.outer_left), Deg(g.view_fov.outer_right),
                     Deg(g.view_fov.outer_down), Deg(g.view_fov.outer_up),
                     2000.0f * g.half_ipd, Deg(g.view.fov[0].angleLeft),
                     Deg(g.view.fov[0].angleRight), Deg(g.view.fov[0].angleDown),
                     Deg(g.view.fov[0].angleUp),
                     g.view_fov_changes++ == 0 ? " (first frame)"
                     : g.view_fov_changes == 2 ? " (mean of the first frames)"
                                               : " (changed for good)");
        }
    } else {
        g.view_raw_valid = false;
    }
    if (IsViewMode(mode)) {
        // Mode 2 shows one quad to both eyes: each eye sees it from half the IPD to the side.
        // AzaharFrame natural: at World Scale's distance (last frame's, eased).
        const float eye_shift =
            mode == 2 && g.full_distance.Value() > 0.0f
                ? g.half_ipd / g.full_distance.Value()
                : L::SharedQuadEyeShift(mode, g.head_place, g.half_ipd);
        // AzaharFrame depth: the game's own angle and shape when its projection was found
        // (each change logged), else the settings. AzaharFrame immersive: the screen is sized
        // and shaped with the settled camera; a zoom only changes the gain.
        UpdateMeasuredCamera();
        const L::CameraShape cam =
            L::CameraInUse(MatchCamera(), g.camera.ScreenFovDeg(), g.camera.ScreenAspect(),
                           g.game_fov_y_deg, TopAspect());
        L::Options options = g.options;
        // AzaharFrame fovonce: Always follows the angle that held half a second (FovFollow),
        // not each measurement.
        options.live_fov_y_deg = MatchCamera() && g.follow.Target() > 0.0f ? g.follow.Target()
                                                                           : cam.fov_y_deg;
        // AzaharFrame immersive2: the screen's size follows the camera angle at true scale, so a
        // game with its own Immersive Game FOV (a preset's measured play camera, or the player's)
        // is sized with that: the screen keeps one size through cutscenes and menus, and the
        // gain follows the measured angle. Otherwise the settled measurement (or the setting).
        const bool own_fov =
            g.tuning.fov_from_env || !Settings::values.vr_immersive_game_fov.UsingGlobal();
        float screen_fov = own_fov ? g.game_fov_y_deg : cam.fov_y_deg;
        // AzaharFrame fovonce: never in one step: Always moves both angles at most 12 degrees a
        // second, timed by the frames' display times and ramped at both ends (FovSlew); Set Once
        // eases in the value it wrote; Off uses the settings exactly as they are
        // (L::CameraAngles).
        const int64_t now = VideoCore::Immersive::SteadyMs();
        const L::CameraAngles::Out angles =
            g.angles.Update(static_cast<unsigned>(MatchMode()), screen_fov,
                            options.live_fov_y_deg, now, static_cast<int64_t>(g.view.time));
        screen_fov = angles.screen_deg;
        options.live_fov_y_deg = angles.live_deg;
        // AzaharFrame oot: mode 2's menu rule: a screen of the game's own in front of its world
        // (its world drawn once after two eyes) is drawn without the Render Margin.
        const bool menu = g.tuning.menu_exact && mode == 2 &&
                          VideoCore::Immersive::g_world_once.load(std::memory_order_relaxed);
        if (menu != g.menu_exact_on) {
            g.menu_exact_on = menu;
            if (menu) {
                LOG_INFO(Frontend,
                         "xr: immersive: the game shows a screen of its own (its world drawn "
                         "once): at its own size, {} {:.1f}x eased to 1.0x",
                         Names::kRenderMargin, options.wider);
            } else {
                LOG_INFO(Frontend,
                         "xr: immersive: the game's world in both eyes again: {} {:.1f}x",
                         Names::kRenderMargin, options.wider);
            }
        }
        // AzaharFrame kiu2: the screen keeps the padded size meanwhile, so the game's own frame
        // (the menu) fills the same area, as big as gameplay; eased with the factor.
        // AzaharFrame fovaxis: with the axes' margins unequal, the smaller one on both
        // (MenuSizeFactors), so that frame is not stretched; equal, the padded size as before.
        const float menu_weight = g.menu_exact.Update(menu, now);
        const float margin_x = options.wider;
        const float margin_y = options.wider_y > 0.0f ? options.wider_y : options.wider;
        const L::SizeFactors sized = L::MenuSizeFactors(margin_x, margin_y, menu_weight);
        options.size_wider = sized.x;
        options.size_wider_y = options.wider_y > 0.0f ? sized.y : 0.0f;
        options.wider = L::MenuExact::Factor(margin_x, menu_weight);
        if (options.wider_y > 0.0f) {
            options.wider_y = L::MenuExact::Factor(margin_y, menu_weight);
        }
        // AzaharFrame fovaxis: the caps against warping, eased off with the menu rule's factor
        // (its full-screen 2D needs equal factors).
        options.caps = 1.0f - menu_weight;
        // AzaharFrame fovscale: the scales as field of view, but not in mode 2's menu rule: its
        // full-screen 2D (pinned to the edges) and the icons on it keep one scale only with equal
        // factors. Eased with the factor, so nothing jumps.
        options.scale_fov =
            g.scale_mode == L::ScaleMode::FieldOfView ? 1.0f - menu_weight : 0.0f;
        if (MatchMode() != Settings::MatchGameCamera::Off) {
            if (g.tuning.fov_trace) {
                const float row[4]{g.follow.Target(), screen_fov, options.live_fov_y_deg,
                                   cam.fov_y_deg};
                if (!std::equal(row, row + 4, g.traced)) {
                    std::copy(row, row + 4, g.traced);
                    LOG_INFO(Frontend,
                             "xr: immersive: fov trace: at {} ms followed {:.4f}, screen {:.4f}, "
                             "live {:.4f} (settled camera {:.2f})",
                             now - g.game_start_ms, row[0], row[1], row[2], row[3]);
                }
            }
        }
        if (KiuFirstPerson()) {
            // AzaharFrame kiufov: first person's own screen, at true size whatever this game's
            // screen settings are (they stay saved for the normal view), the game drawing what
            // fills the view (Layout::SolveKiuFirstPerson). Sized with the angle and shape the
            // game draws its world with right now: the scene projection's as read at the last
            // VBlank (the camera measured from the draws takes other draws too: 1.333 and
            // 2.333 wide were seen without a mod), its shape the mod's when a widescreen build
            // of the mod is installed (AutoShape's hint: the projection's field stays 5:3
            // there); else the live angle and the shape as above.
            float fp_fov = options.live_fov_y_deg, fp_aspect = cam.aspect;
            const bool scene = Kiu::FirstPerson::SceneProjection(fp_fov, fp_aspect);
            // AzaharFrame kiuwide: what the mod widens the field by (the shape it draws over the
            // game's own field: 1 without a mod), so the shape drawn is the field (the game's,
            // or the one the app gave it) times that.
            float widen = 1.0f;
            if (!scene) {
                fp_fov = options.live_fov_y_deg;
                fp_aspect = cam.aspect;
            } else {
                const float game_field = Kiu::FirstPerson::GameAspect() > 0.1f
                                             ? Kiu::FirstPerson::GameAspect()
                                             : fp_aspect;
                if (AutoShape::Hint() > 0.0f) {
                    widen = AutoShape::Hint() / game_field;
                } else if (g.shape != AutoShape::kAutomatic) {
                    widen = TopAspect() / game_field; // a Screen Shape chosen for the game
                }
                fp_aspect *= widen;
                // AzaharFrame kiuwide: the game's own camera as wide as the view
                // (AZAHARFRAME_KIU_FP_WIDE): the angle and the field the hooks give the scene
                // camera, the mod's widening taken out of the shape; the screen below is then
                // sized from the camera as the game has it (factor 1 once it is in).
                if (const int wide = Kiu::FirstPerson::WideMode(); wide != 0) {
                    const L::KiuWide w = L::KiuWideCamera(g.view_fov, eye_shift,
                                                          wide == 2 ? game_field * widen : 0.0f,
                                                          Kiu::FirstPerson::FieldShare());
                    if (w.ok) {
                        Kiu::FirstPerson::PublishWideTarget(w.fov_y_deg, w.aspect / widen);
                    }
                }
            }
            Kiu::FirstPerson::PublishDrawnShape(fp_aspect);
            // AzaharFrame kiu140: a cutscene with a camera of its own, in the view.
            if (const float cut = Kiu::FirstPerson::CutsceneAngleDeg(); cut > 0.0f) {
                fp_fov = cut;
                if (Kiu::FirstPerson::GameAspect() > 0.1f) {
                    fp_aspect = Kiu::FirstPerson::GameAspect();
                }
            }
            const float fp_max = Kiu::FirstPerson::FactorMax();
            // AzaharFrame kiu140: no edge of the picture in a close shot.
            if (Kiu::FirstPerson::Cutscene() || !Kiu::FirstPerson::Battle()) {
                fp_fov = std::max(fp_fov, L::KiuNarrowestDeg(fp_aspect, g.view_fov, eye_shift, fp_max,
                                                             Kiu::FirstPerson::FieldShare()));
            }
            // AzaharFrame kiuview: AZAHARFRAME_KIU_FP_FIELD, the share of the view covered.
            g.solved = L::SolveKiuFirstPerson(fp_fov, fp_aspect, g.view_fov, eye_shift, fp_max,
                                              g.head_place.distance,
                                              Kiu::FirstPerson::FieldShare());
            LogKiuFirstPersonScreen(fp_fov, scene, fp_aspect, fp_max);
        } else {
            g.solved = L::SolveHeadLocked(g.head_place, screen_fov, cam.aspect, g.view_fov,
                                          eye_shift, options, g.offset);
        }
        g.fill = {true, screen_fov, cam.aspect, eye_shift}; // AzaharFrame fovaxis: Fill View
        // AzaharVR sm3dl: the margin drawn, for Super Mario 3D Land's Wider Culling (it counts as
        // 1 when this stops for 120 VBlanks: Flat, or a mode that draws none).
        Sm3dl::PublishDrawFactor(g.engaged ? std::max(g.solved.factor, g.solved.factor_y) : 1.0f);
        if (info.screens_live) {
            LogScaleSplit(menu_weight);
        }
        // AzaharFrame natural: World Scale is the screen's distance at the angle as set (eased),
        // so the game's own 3D, its natural limit and the leaning all follow it.
        if (info.screens_live) {
            if (!KiuFirstPerson()) { // AzaharFrame kiuvr: its own scale, nothing saved
                MigrateWorldScale(mode);
            }
            g.solved.distance = FullScreenDistance(mode);
        }
    }
    // AzaharFrame stereo: without a game on view the slider holds (a quick save loading); another
    // game resets it as it starts (above). AzaharFrame natural: UpdateNatural (was UpdateStereoCap).
    if (info.screens_live) {
        UpdateNatural(mode);
    }

    // AzaharFrame kiu140: HUD: In View (video_core/kiu_hud.h).
    VideoCore::KiuHud::Place hud_place;
    if (g.engaged && IsViewMode(mode)) {
        VideoCore::Gaze::SetScreen(g.solved.tan_half_y * g.solved.aspect, g.solved.tan_half_y,
                                   g.solved.pitch_rad);
    }
    if (g.engaged && IsViewMode(mode) && KiuFirstPerson() && Kiu::FirstPerson::HudInView()) {
        auto& v = Settings::values;
        VideoCore::KiuHud::Wanted wanted;
        wanted.size = static_cast<int>(v.vr_kiu_hud_size.GetValue());
        wanted.linked = v.vr_kiu_hud_linked.GetValue() != 0;
        wanted.across = static_cast<float>(v.vr_kiu_hud_across.GetValue());
        wanted.height = static_cast<float>(v.vr_kiu_hud_height.GetValue());
        wanted.bar_across = static_cast<float>(v.vr_kiu_bar_across.GetValue());
        wanted.bar_height = static_cast<float>(v.vr_kiu_bar_height.GetValue());
        wanted.score_across = static_cast<float>(v.vr_kiu_score_across.GetValue());
        wanted.score_height = static_cast<float>(v.vr_kiu_score_height.GetValue());
        wanted.link_gap = Kiu::Powers::HudGapNow(); // AzaharFrame kiupowers
        wanted.subtitle_size = static_cast<int>(v.vr_kiu_subtitle_size.GetValue());
        wanted.subtitle_height = static_cast<float>(v.vr_kiu_subtitle_height.GetValue());
        const float tan_x = g.solved.tan_half_y * g.solved.aspect, tan_y = g.solved.tan_half_y;
        const bool battle = Kiu::FirstPerson::Battle(), page = Kiu::FirstPerson::BattlePage();
        const VideoCore::KiuHud::Place in_battle =
            VideoCore::KiuHud::PlaceFor(wanted, tan_x, tan_y, g.solved.pitch_rad);
        // AzaharFrame kiutip: WithWords: a page's tip is where the battle's words are.
        if (battle && page) { // AzaharFrame kiu1s: the results as they start
            hud_place = VideoCore::KiuHud::WithWords(
                VideoCore::KiuHud::PagePlaceInBattle(tan_x, tan_y), in_battle);
        } else if (Kiu::FirstPerson::MenuPage()) { // AzaharFrame kiuhud: the hub: in its room
            hud_place = VideoCore::KiuHud::PageInView(wanted, tan_x, tan_y);
            hud_place.words = false;
        } else if (!battle) { // a page, over the game's own frame
            hud_place = VideoCore::KiuHud::WithWords(
                VideoCore::KiuHud::PagePlace(g.solved.factor, g.solved.factor_y), in_battle);
        } else {
            hud_place = in_battle;
        }
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOG_INFO(Frontend,
                     "xr: Kid Icarus first person: the HUD in view: {:.2f} x {:.2f} of the screen, "
                     "the health bar and score {}",
                     hud_place.half_across, hud_place.half_up,
                     wanted.linked ? "linked" : "separate");
        }
    }
    VideoCore::KiuHud::g_live.Set(hud_place);
    { // AzaharFrame kiuhs3a: HUD Opacity (test switch AZAHARFRAME_KIU_HUD_OPACITY: percent, from 0)
        const bool hud = hud_place.on && !hud_place.page;
        float opacity = VideoCore::KiuHudFade::OpacityFor(
            static_cast<int>(Settings::values.vr_kiu_hud_opacity.GetValue()), hud);
        if (const auto text = Common::FrameTestSwitches::Value("AZAHARFRAME_KIU_HUD_OPACITY")) {
            opacity = hud ? std::clamp(std::atoi(text->c_str()), 0, 100) / 100.0f : 1.0f;
        }
        VideoCore::KiuHudFade::g_opacity.store(opacity, std::memory_order_relaxed);
    }
    VideoCore::Immersive::g_text_as_drawn.store(KiuFirstPerson(), std::memory_order_relaxed);

    VideoCore::Immersive::VRData data; // CitraVR's "off" values
    data.ipd = g.ipd.Value(); // AzaharFrame ipd
    // AzaharFrame doubling: the pose the game camera is made from goes with it (the immersive
    // screen is placed at it once the picture drawn with it is on view).
    if (g.engaged && IsViewMode(mode) && g.view.valid) {
        const XrPosef& h = g.view.head;
        data.pose.valid = true;
        data.pose.orientation[0] = h.orientation.x;
        data.pose.orientation[1] = h.orientation.y;
        data.pose.orientation[2] = h.orientation.z;
        data.pose.orientation[3] = h.orientation.w;
        data.pose.position[0] = h.position.x;
        data.pose.position[1] = h.position.y;
        data.pose.position[2] = h.position.z;
        data.pose.time = g.view.time;
    }
    if (g.engaged) {
        data.mode = static_cast<s32>(mode);
        data.factor = mode < 2 ? kWideFactor : g.solved.factor;
        data.factor_y = mode < 2 ? kWideFactor : g.solved.factor_y;
        // AzaharFrame hudmove: HUD Spacing, the Full modes only, eased off with mode 2's menu
        // rule (video_core/vr_hud_spacing.h); logged when the setting changes.
        {
            const int spacing_x = Settings::values.vr_immersive_hud_spacing_x.GetValue();
            const int spacing_y = Settings::values.vr_immersive_hud_spacing_y.GetValue();
            data.hud = VideoCore::HudSpacing::ForFrame(true, mode, spacing_x, spacing_y,
                                                       g.menu_exact.Weight());
            const ImmersivePreset* preset = FindImmersivePreset(g.title_id);
            data.hud.far_plane = !data.hud.IsIdentity() && preset && preset->hud_far_plane;
            if (hud_place.on) {
                data.hud = {}; // AzaharFrame kiu140: its pieces are placed whole instead
            }
            static int logged[2] = {VideoCore::HudSpacing::kDefaultSpacing,
                                    VideoCore::HudSpacing::kDefaultSpacing};
            if (spacing_x != logged[0] || spacing_y != logged[1]) {
                logged[0] = spacing_x;
                logged[1] = spacing_y;
                LOG_INFO(Frontend, "xr: immersive: {} {}%, {} {}% (2D scales {:.2f} / {:.2f})",
                         Names::kHudSpacingHorizontal, spacing_x, Names::kHudSpacingVertical,
                         spacing_y, VideoCore::HudSpacing::ScaleForSpacing(spacing_x),
                         VideoCore::HudSpacing::ScaleForSpacing(spacing_y));
            }
        }
        data.uoffset = -1;
        if (g.view.valid) {
            XrQuaternionf q = Normalized(Mul(Conj(g.ref.orientation), g.view.head.orientation));
            if (IsViewMode(mode)) {
                // The screen's pitch (and the gain of a resized screen) go into the game camera
                // too, so the world stays where it is (immersive_layout.h).
                const Input::Quatf c =
                    L::GameCameraRotation({q.x, q.y, q.z, q.w}, g.solved);
                // AzaharFrame turns: the head and the camera given, for the per-second line.
                const auto note = [](const XrQuaternionf& r, float (&yaw)[2], float (&pitch)[2]) {
                    const XrVector3f f = Rotate(r, {0.0f, 0.0f, -1.0f});
                    const float y = Deg(std::atan2(-f.x, -f.z));
                    const float pt = Deg(std::atan2(f.y, std::hypot(f.x, f.z)));
                    yaw[0] = std::min(yaw[0], y);
                    yaw[1] = std::max(yaw[1], y);
                    pitch[0] = std::min(pitch[0], pt);
                    pitch[1] = std::max(pitch[1], pt);
                };
                note(q, g.age.head_yaw, g.age.head_pitch);
                q = {c.x, c.y, c.z, c.w};
                note(q, g.age.cam_yaw, g.age.cam_pitch);
                g.age.cam_frames++;
                // AzaharFrame heldquad: this frame's camera, kept for the picture drawn with it
                // (keyed by the pose's time, which the picture carries back with it).
                if (data.pose.valid) {
                    g.poses.Push({data.pose.time, ToIn(g.view.head), c, g.solved});
                }
            }
            const XrVector3f p =
                Rotate(Conj(g.ref.orientation), Sub(g.view.head.position, g.ref.position));
            // AzaharFrame natural: leaning by the scale the 3D shows (UpdateNatural: the game's
            // own 3D over the picture's width at World Scale's distance, else 1.2.0's scale),
            // no longer 3D Depth's; mode 3's eyes 3D Depth x that.
            const float leaning = std::max(g.leaning, 0.0f);
            // Camera Pullback (Full 6DoF): use the live un-slewed game scale and drop rapidly to 0
            // during first-person aiming/zoom (e.g. OoT/MM slingshot/bow, where eye separation
            // shrinks sharply) so the camera never creeps slowly through the player model.
            const float pullback_m =
                static_cast<float>(std::clamp(Settings::values.vr_immersive_pullback.GetValue(),
                                              -100, 300)) *
                0.01f;
            const int64_t pb_now = VideoCore::Immersive::SteadyMs();
            const float pb_dt = g.pullback_last_ms != 0
                                    ? std::clamp(static_cast<float>(pb_now - g.pullback_last_ms) *
                                                     0.001f,
                                                 0.0f, 0.1f)
                                    : 0.0f;
            g.pullback_last_ms = pb_now;
            const float measured_k =
                VideoCore::Immersive::g_stereo_eye_per_far.load(std::memory_order_relaxed);
            const int eye_samples =
                VideoCore::Immersive::g_stereo_eye_samples.load(std::memory_order_relaxed);
            const float live_leaning =
                (measured_k > 0.0f && eye_samples >= L::EyePerFarInUse::kSaveAfter)
                    ? L::NaturalLeaning(g.solved, measured_k)
                    : leaning;
            if (live_leaning > 0.0f) {
                if (!(g.pullback_ref_leaning > 0.0f)) {
                    g.pullback_ref_leaning = live_leaning;
                } else if (live_leaning >= 0.6f * g.pullback_ref_leaning) {
                    // Normal gameplay tracking (fast 0.5 s convergence).
                    g.pullback_ref_leaning +=
                        (live_leaning - g.pullback_ref_leaning) * (1.0f - std::exp(-pb_dt / 0.5f));
                } else {
                    // Slow downward decay (6 s) prevents a transient cutscene/zoom spike from
                    // permanently latching first_person_zoom = true after returning to 3rd-person.
                    g.pullback_ref_leaning +=
                        (live_leaning - g.pullback_ref_leaning) * (1.0f - std::exp(-pb_dt / 6.0f));
                }
            }
            const bool first_person_zoom =
                g.pullback_ref_leaning > 0.0f && live_leaning < 0.35f * g.pullback_ref_leaning;
            const float target_pb =
                first_person_zoom ? 0.0f : pullback_m * live_leaning * g.tuning.position_scale;
            const float pb_tau =
                std::abs(target_pb) < std::abs(g.pullback_units) ? 0.06f : 0.14f;
            if (pb_dt <= 0.0f || std::abs(target_pb - g.pullback_units) < 1e-4f) {
                g.pullback_units = target_pb;
            } else {
                g.pullback_units +=
                    (target_pb - g.pullback_units) * (1.0f - std::exp(-pb_dt / pb_tau));
            }
            // AzaharFrame integ9: POSITION_SCALE moves the head position's share only; the
            // game's two eyes (game_pos_scaler, 3D Depth) stay as they are.
            FillInverseView(q, p, leaning * g.tuning.position_scale, data.inv_view,
                            g.pullback_units);
            data.game_pos_scaler = -(mode == 3 ? g.mode3.eye_scaler : leaning);
        }
    }
    VideoCore::Immersive::Publish(data);
    { // AzaharVR dq8: what the picture is drawn with, for a game's own culling (cull_turn.h):
      // the margins, and the turn mode 3 gives the game's view.
        const s32 matrix_mode = data.mode > 9 ? data.mode % 10 : data.mode;
        FrameXr::CullTurn::Publish(g.engaged ? data.factor : 1.0f, g.engaged ? data.factor_y : 1.0f,
                                   g.engaged && matrix_mode == 3 && g.view.valid ? &data.inv_view
                                                                                  : nullptr);
        Sm3dl::PublishTurn(g.engaged && matrix_mode == 3 && g.view.valid ? &data.inv_view
                                                                          : nullptr); // AzaharVR sm3dl
    }
    KiuFirstPersonFrame(mode); // AzaharFrame kiuvr

    // AzaharFrame doubling: the per-second picture age line (Full modes, engaged).
    if (g.engaged && IsViewMode(mode) && g.view.valid) {
        auto& a = g.age;
        // AzaharFrame imglag: the picture on view (with the image lag, the one the last
        // xrEndFrame carried), so the age, the turn since and the runs are of what is seen.
        const ImageLag::OnView on_view = PictureOnView();
        const VideoCore::XrContentPose& shown = on_view.picture.content;
        switch (on_view.source) {
        case ImageLag::Source::Sent:
            a.by_sent++;
            break;
        case ImageLag::Source::NoSent:
            a.no_sent++;
            break;
        case ImageLag::Source::Gone:
            a.gone++;
            break;
        default:
            break;
        }
        const uint64_t serial = on_view.picture.serial;
        if (serial > g.on_view_serial + 1 && g.on_view_serial != 0) {
            a.never_on_view += static_cast<uint32_t>(serial - g.on_view_serial - 1);
        }
        if (serial != 0) {
            g.on_view_serial = serial;
        }
        a.frames++;
        if (g.view_raw_valid) { // AzaharFrame jump: the view as located, against the fitted one
            const float mid = Deg(L::ViewMiddlePitch(g.view_raw));
            a.mid_min_deg = std::min(a.mid_min_deg, mid);
            a.mid_max_deg = std::max(a.mid_max_deg, mid);
            if (g.view_settle.Distance(g.view_raw) > L::kViewSettleChangeDeg * L::kDegToRad) {
                a.view_off++;
            }
        }
        if (shown.valid) {
            const double age_ms = (g.view.time - shown.time) / 1e6;
            const double turn = AngleDeg(g.view.head.orientation, ToXr(shown).orientation);
            a.age_sum_ms += age_ms;
            a.age_max_ms = std::max(a.age_max_ms, age_ms);
            a.turn_sum_deg += turn;
            a.turn_max_deg = std::max(a.turn_max_deg, turn);
            if (shown.time != a.last_picture) {
                if (a.run > 0) {
                    a.runs[std::min<uint32_t>(a.run, 4) - 1]++;
                }
                a.run = 0;
                a.last_picture = shown.time;
                a.pictures++;
            }
            a.run++;
            XrPosef unused;
            const L::HeldPose* held = nullptr;
            if (g.tuning.anchor && AnchorPose(g.view.time, unused, &held)) {
                a.anchored++;
                (held ? a.held : a.held_missed)++; // AzaharFrame heldquad
            }
        } else {
            a.no_pose++;
        }
        if (a.since_ns == 0) {
            a.since_ns = g.view.time;
        } else if (g.view.time - a.since_ns >= 1'000'000'000) {
            const uint32_t n = a.frames - a.no_pose;
            LOG_INFO(Frontend,
                     "xr: immersive: {} frames, {} pictures, picture drawn {:.1f} ms (max {:.1f}) "
                     "before display, head turned {:.2f} degrees (max {:.2f}) since it was drawn, "
                     "screen anchored to the picture in {} frames, {} without a pose ({}); "
                     "pictures on view 1/2/3/4+ frames {}/{}/{}/{}; view's middle as located "
                     "{:.1f} to {:.1f} degrees (screen fitted to {:.1f}), {} frames' view more "
                     "than {:.1f} degrees off",
                     a.frames, a.pictures, n ? a.age_sum_ms / n : 0.0, a.age_max_ms,
                     n ? a.turn_sum_deg / n : 0.0, a.turn_max_deg, a.anchored, a.no_pose,
                     g.tuning.anchor ? "AZAHARFRAME_IMMERSIVE_ANCHOR on" : "anchor off",
                     a.runs[0], a.runs[1], a.runs[2], a.runs[3],
                     a.mid_min_deg <= a.mid_max_deg ? a.mid_min_deg : 0.0f,
                     a.mid_min_deg <= a.mid_max_deg ? a.mid_max_deg : 0.0f,
                     Deg(L::ViewMiddlePitch(g.view_fov)), a.view_off, L::kViewSettleChangeDeg);
            if (a.anchored > 0) { // AzaharFrame heldquad
                LOG_INFO(Frontend,
                         "xr: immersive: a picture shown again held {} (AZAHARFRAME_IMMERSIVE_HOLD) "
                         "in {} anchored frames, its camera not found in {}",
                         g.tuning.hold_warp ? "as drawn for the head now" : "rigid", a.held,
                         a.held_missed);
            }
            {
                // AzaharFrame imglag: which rule chose the picture on view, and every case where
                // the pairing rests on an assumption or can be a picture off (image_lag.h).
                const ImageLag::Counts now_counts = ImageLagCounts();
                const ImageLag::Counts& was = g.lag_counts;
                const auto d = [](uint32_t now_v, uint32_t was_v) { return now_v - was_v; };
                const auto none = [&](ImageLag::NoneSent k) {
                    const auto i = static_cast<std::size_t>(k);
                    return d(now_counts.none_sent[i], was.none_sent[i]);
                };
                LOG_INFO(Frontend,
                         "xr: immersive: image lag {}: the picture on view the one sent in {} "
                         "frames, the newest in {} (no top screen sent before) and {} (the one "
                         "sent gone), {} pictures never on view; nothing sent by {} frames "
                         "without the top screen, {} not rendered, {} whose xrEndFrame failed, "
                         "{} without xrEndFrame; {} refreshes the loop missed; {} serials maybe "
                         "behind their image (set releases off)",
                         ImageLagInEffect(), a.by_sent, a.no_sent, a.gone, a.never_on_view,
                         none(ImageLag::NoneSent::NoTopLayer), none(ImageLag::NoneSent::NotRendered),
                         none(ImageLag::NoneSent::EndFailed), none(ImageLag::NoneSent::NoEndFrame),
                         d(now_counts.missed_refreshes, was.missed_refreshes),
                         d(now_counts.serial_trailing, was.serial_trailing));
                g.lag_counts = now_counts;
            }
            if (a.cam_frames > 0) {
                LOG_INFO(Frontend,
                         "xr: immersive: head {:.0f} to {:.0f} degrees across from straight "
                         "ahead, {:.0f} to {:.0f} up; game camera given {:.0f} to {:.0f} across, "
                         "{:.0f} to {:.0f} up",
                         a.head_yaw[0], a.head_yaw[1], a.head_pitch[0], a.head_pitch[1],
                         a.cam_yaw[0], a.cam_yaw[1], a.cam_pitch[0], a.cam_pitch[1]);
            }
            if (a.slip_frames > 0) {
                LOG_INFO(Frontend,
                         "xr: immersive: far scenery on the anchored screen {:.2f} degrees (max "
                         "{:.2f}) from where its picture was drawn, moving {:.3f} degrees (max "
                         "{:.3f}) from one frame to the next, {} frames (screen {})",
                         a.slip_sum_deg / a.slip_frames, a.slip_max_deg,
                         a.step_frames ? a.step_sum_deg / a.step_frames : 0.0, a.step_max_deg,
                         a.slip_frames,
                         g.tuning.anchor_eye ? "about the eye now, AZAHARFRAME_IMMERSIVE_ANCHOR_EYE on"
                                             : "at the picture's head pose, ANCHOR_EYE off");
            }
            // AzaharFrame stereo: the game's own 3D on this screen (no change, only the log).
            const float far_width =
                VideoCore::Immersive::g_stereo_far_width.load(std::memory_order_relaxed);
            if (far_width >= 0.0f) {
                const L::StereoFar st = L::StereoFarOnQuad(g.solved, mode, g.half_ipd, far_width,
                                                             g.quad_half);
                // AzaharFrame integ8: on a meaningful change (the far angle 0.1 degrees, what the
                // eyes allow 0.05 degrees, doubling or not), else every 10 s with the range since.
                if (g.far_secs == 0) {
                    g.far_min_deg = g.far_max_deg = st.far_deg;
                }
                g.far_min_deg = std::min(g.far_min_deg, st.far_deg);
                g.far_max_deg = std::max(g.far_max_deg, st.far_deg);
                ++g.far_secs;
                // AzaharFrame overshoot: in mode 2 doubling is the frames on view's (every XR
                // frame since the line was last said), not the median's: that is the game's last
                // second on the screen as it is now, a second behind while the screen moves.
                const bool by_view = mode == 2 && g.view_frames > 0;
                const float diverge_deg = by_view ? -g.view_worst_deg : -st.vergence_deg;
                const bool diverges = by_view ? diverge_deg > L::kDivergeToleranceDeg : st.diverges;
                using Common::FrameLog::Moved;
                const bool changed = Moved(g.far_said_deg, st.far_deg, 0.0f, 0.1f) ||
                                     Moved(g.far_said_allow, st.allow_deg, 0.0f, 0.05f) ||
                                     diverges != g.far_said_diverges;
                const auto say = g.far_gate.Update(g.view.time / 1'000'000, changed);
                if (say != Common::FrameLog::ChangeGate::Say::Nothing) {
                    // AzaharFrame overshoot: mode 2's slider and the frames on view since.
                    std::string slider_text;
                    if (mode == 2 && g.slider_sent >= 0.0f) {
                        slider_text = fmt::format("; the slider sent moved {} times, {:.2f} to "
                                                  "{:.2f} %",
                                                  g.slider_moves, 100.0f * g.slider_min,
                                                  100.0f * g.slider_max);
                        if (g.view_frames > 0) {
                            slider_text +=
                                fmt::format("; the frames on view: the eyes at worst "
                                            "{:.2f} degrees inwards, {} of {} past "
                                            "parallel",
                                            g.view_worst_deg, g.view_past, g.view_frames);
                        }
                    }
                    LOG_INFO(Frontend,
                             "xr: stereo far {:.2f} deg, eyes allow {:.2f} deg (the game's far "
                             "scenery {:.2f} % of its picture's width apart, {:.3f} m on the "
                             "screen {:.0f} degrees wide at {:.2f} m, factor {:.2f}, IPD {:.1f} "
                             "mm; the eyes {:.2f} degrees inwards; the game's 3D x {:.2f} would "
                             "be parallel) ({:.2f} to {:.2f} deg over {} s{}, {})",
                             st.far_deg, st.allow_deg, far_width * 100.0f, st.separation_m,
                             Deg(2 * std::atan(g.solved.tan_half_y * g.solved.aspect)),
                             g.solved.distance, g.solved.factor, 2000.0f * g.half_ipd,
                             st.vergence_deg, st.natural_scale, g.far_min_deg, g.far_max_deg,
                             g.far_secs, slider_text, Common::FrameLog::Why(say));
                    g.slider_moves = 0;
                    g.view_worst_deg = 1e9f;
                    g.view_frames = g.view_past = 0;
                    g.slider_min = g.slider_max = g.slider_sent;
                    g.far_said_deg = st.far_deg;
                    g.far_said_allow = st.allow_deg;
                    g.far_said_diverges = diverges;
                    g.far_secs = 0;
                }
                if (diverges) {
                    LOG_WARNING(Frontend,
                                "xr: stereo: the far scenery needs the eyes to diverge {:.2f} "
                                "degrees, which they cannot: it doubles (the game's 3D, 3D "
                                "Depth {} %, is too deep for this screen)",
                                diverge_deg, Settings::values.factor_3d.GetValue());
                }
            } else if (g.far_said_deg >= 0.0f) {
                g.far_gate.Reset(); // AzaharFrame integ8: not seen; logged at once when it is again
                g.far_said_deg = g.far_said_allow = -1.0f;
                g.far_said_diverges = false;
                g.far_secs = 0;
            }
            const int64_t keep_picture = a.last_picture;
            const uint32_t keep_run = a.run;
            a = {};
            a.since_ns = g.view.time;
            a.last_picture = keep_picture;
            a.run = keep_run;
        }
    } else {
        g.age = {};
        g.on_view_serial = 0; // AzaharFrame imglag: counted again from the next picture on view
        g.lag_counts = ImageLagCounts(); // the per-second line counts from here
    }

    if (g.engaged != was_engaged) {
        if (g.engaged) {
            if (IsViewMode(mode)) {
                LOG_INFO(Frontend,
                         "xr: immersive mode {} on (factor {:.2f} across, {:.2f} up and down, "
                         "head-locked top screen "
                         "{:.0f} x {:.0f} degrees, {:.1f} degrees from straight ahead, {:.1f} "
                         "to the right, gain {:.2f}, yaw gain {:.2f}, size {:.2f})",
                         mode, data.factor, data.factor_y,
                         Deg(2 * std::atan(g.solved.tan_half_y * g.solved.aspect)),
                         Deg(2 * std::atan(g.solved.tan_half_y)), Deg(g.solved.pitch_rad),
                         -Deg(g.solved.yaw_rad), g.solved.gain, g.solved.gain_x,
                         L::Clamped(g.head_place).size);
            } else {
                LOG_INFO(Frontend, "xr: immersive mode {} on (factor {:.1f}, wide top screen)",
                         mode, data.factor);
            }
            if (IsViewMode(mode) && !Settings::values.use_hw_shader.GetValue() &&
                !g.hw_shader_warned) {
                g.hw_shader_warned = true;
                LOG_WARNING(Frontend, "xr: immersive mode {} needs hardware shaders (Graphics, "
                                      "Enable Hardware Shader); the view will not follow the head",
                            mode);
            }
        } else {
            LOG_INFO(Frontend, "xr: immersive mode off ({})",
                     mode == 0      ? "setting off"
                     : !g.live      ? "no game on view"
                     : g.focus_bottom ? "bottom screen in focus"
                     : g.menu_open  ? "in-game menu"
                     : GameMenu()   ? "a menu of the game"
                     : Kiu::FirstPerson::Cutscene() ? "cutscene"
                                    : "bottom screen");
        }
    }
}

float DistanceTo(const XrPosef& pose) {
    const XrVector3f eye = g.view.valid ? g.view.head.position : XrVector3f{0, 0, 0};
    const XrVector3f d = Sub(pose.position, eye);
    return std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}

} // namespace

// AzaharFrame integ9: AZAHARFRAME_IMMERSIVE_POSITION_SCALE and what it gives now. AzaharFrame
// natural: the game camera's head position scale is the leaning scale (UpdateNatural), not known
// before a Full mode's first frame: the log says so.
static std::string PositionScaleLine() {
    const float base = g.leaning;
    if (!(base > 0.0f)) {
        return fmt::format("head position x{:.2f} (of the leaning scale, not known yet)",
                           g.tuning.position_scale);
    }
    return fmt::format("head position x{:.2f} (the game camera's head position scale {:.2f} x "
                       "{:.2f} = {:.2f})",
                       g.tuning.position_scale, base, g.tuning.position_scale,
                       base * g.tuning.position_scale);
}

void ReloadTestSwitches() {
    const Tuning t = ReadTuning();
    // Only the live ones (TestSwitches::ApplyFor); the distance, the FOV, Match Game Camera's
    // measure and the Wider level keep the values the screen was placed and sized with.
    g.tuning.anchor = t.anchor;
    g.tuning.anchor_max_ms = t.anchor_max_ms;
    g.tuning.anchor_eye = t.anchor_eye;
    g.tuning.anchor_depth_m = t.anchor_depth_m;
    g.tuning.fov_trace = t.fov_trace;
    g.tuning.menu_exact = t.menu_exact;
    g.tuning.local_space = t.local_space;
    g.tuning.tag_offset = t.tag_offset;
    g.tuning.position_scale = t.position_scale;
    g.tuning.world_tag = t.world_tag;
    g.tuning.hold_warp = t.hold_warp; // AzaharFrame heldquad
    VideoCore::Immersive::g_content.SetFollowWorld(t.world_tag);
    VideoCore::Immersive::g_content.SetTagOffset(t.tag_offset);
    LOG_INFO(Frontend,
             "xr: immersive: test switches now: anchor {}, max {:.0f} ms, about the eye {}, anchor "
             "depth {:.2f}, world tag {}, tag offset {:+d}, {}, hold {}, image lag {}",
             t.anchor ? "on" : "off", t.anchor_max_ms, t.anchor_eye ? "on" : "off",
             t.anchor_depth_m, t.world_tag ? "on" : "off", t.tag_offset, PositionScaleLine(),
             t.hold_warp ? "warp" : "rigid", ImageLagInEffect());
}

void Install() {
    g = State{};
    g_top_aspect = kAspect3ds;
    g.tuning = ReadTuning();
    // AzaharFrame dbl: the test switches in effect (common/frame_test_switches.h).
    for (const std::string& sw : Common::FrameTestSwitches::InEffect()) {
        LOG_INFO(Frontend, "xr: test switch {}", sw);
    }
    VideoCore::Immersive::g_content.SetFollowWorld(g.tuning.world_tag);
    VideoCore::Immersive::g_content.SetTagOffset(g.tuning.tag_offset); // AzaharFrame integ9
    if (g.tuning.tag_offset != 0 || g.tuning.position_scale != 1.0f) {
        LOG_INFO(Frontend, "xr: immersive: picture tag offset {:+d} latch, {}", g.tuning.tag_offset,
                 PositionScaleLine());
    }
    g.game_fov_y_deg = g.tuning.game_fov_y_deg;
    g.wide_place = DefaultPlacement();
    g.head_place = DefaultHeadPlacement();
    VideoCore::Immersive::g_xr_active = true;
    g.callback_id = AddFrameCallback(OnFrame);
    LOG_INFO(Frontend,
             "xr: immersive: screen {:.2f} m ahead by default ({:.2f} m in mode 1), game "
             "camera {}, {} space",
             g.tuning.head_distance, g.tuning.distance,
             g.tuning.fov_from_env
                 ? fmt::format("{:.0f} degrees high (environment)", g.tuning.game_fov_y_deg)
                 : std::string{"angle from the game's setting"},
             g.tuning.local_space ? "LOCAL" : "VIEW");
    LOG_INFO(Frontend,
             "xr: immersive: Full modes' screen {} (AZAHARFRAME_IMMERSIVE_ANCHOR), pictures older "
             "than {:.0f} ms go back to the head",
             g.tuning.anchor ? "placed where the head was when its picture was drawn"
                             : "locked to the head at display time",
             g.tuning.anchor_max_ms);
    LOG_INFO(Frontend,
             "xr: immersive: the anchored screen {} (AZAHARFRAME_IMMERSIVE_ANCHOR_EYE)",
             g.tuning.anchor_eye ? "keeps its picture's direction about where the eye is now"
                                 : "stays at its picture's head pose, position too");
    LOG_INFO(Frontend,
             "xr: immersive: a picture shown again is held {} (AZAHARFRAME_IMMERSIVE_HOLD), "
             "anchored to the picture on view (image lag, logged with the runtime)",
             g.tuning.hold_warp ? "as the game would draw it now, through the screen's gains"
                                : "rigid in the room where it was drawn");
    // AzaharFrame imglag: the old A/B switch is replaced by the image lag (AZAHARFRAME_XR_IMAGE_LAG).
    if (const std::optional<std::string> old = Switch("AZAHARFRAME_IMMERSIVE_ANCHOR_LAG")) {
        LOG_INFO(Frontend,
                 "xr: immersive: AZAHARFRAME_IMMERSIVE_ANCHOR_LAG={} is no longer read: the image "
                 "lag replaces it (setting vr_xr_image_lag, switch AZAHARFRAME_XR_IMAGE_LAG=0|1)",
                 *old);
    }
}

void Uninstall() {
    if (g.callback_id) {
        RemoveFrameCallback(g.callback_id);
        g.callback_id = 0;
    }
    // The XR thread has stopped: this thread is the only writer now.
    VideoCore::Immersive::Publish({});
    VideoCore::KiuHud::g_live.Set({}); // AzaharFrame kiu140: flat, the HUD is the game's again
    VideoCore::Immersive::g_text_as_drawn.store(false, std::memory_order_relaxed);
    VideoCore::Immersive::g_xr_active = false;
    VideoCore::Immersive::g_measure_camera = false; // AzaharFrame depth
}

float TopAspect() {
    return g_top_aspect.load();
}

// AzaharFrame turns: the per-second slip figures (AgeStats) for this frame's anchored screen
// (Screens, after OnFrame): for each eye as located, how far far scenery at the screen's middle is
// from where that eye saw it when the picture was drawn (AzaharFrame turns2: against the picture's
// own placement, so mode 2's shared quad, seen from half the IPD to the side, counts as 0 there).
void NoteSlip(bool anchored, const XrPosef& picture, const XrPosef (&top_pose)[2]) {
    auto& a = g.age;
    if (!anchored || !g.view.valid) {
        g.slip_prev_valid = false;
        return;
    }
    float err[2][2]{};
    float slip = 0.0f, step = 0.0f;
    for (int eye = 0; eye < 2; eye++) {
        const XrVector3f from =
            g.view.views_valid
                ? g.view.eye[eye].position
                : Add(g.view.head.position,
                      Rotate(g.view.head.orientation, {L::EyeX(eye, g.half_ipd), 0.0f, 0.0f}));
        const Input::Vec2f e =
            L::FarSceneryError(ToIn(picture), L::FullQuadInView(g.solved, g.mode, eye, g.half_ipd, g.quad_half),
                               L::EyeX(eye, g.half_ipd), ToIn(top_pose[eye]),
                               {from.x, from.y, from.z});
        err[eye][0] = Deg(e.x);
        err[eye][1] = Deg(e.y);
        slip = std::max(slip, std::hypot(err[eye][0], err[eye][1]));
        if (g.slip_prev_valid) {
            step = std::max(step, std::hypot(err[eye][0] - g.slip_prev[eye][0],
                                             err[eye][1] - g.slip_prev[eye][1]));
        }
    }
    a.slip_frames++;
    a.slip_sum_deg += slip;
    a.slip_max_deg = std::max<double>(a.slip_max_deg, slip);
    if (g.slip_prev_valid) {
        a.step_frames++;
        a.step_sum_deg += step;
        a.step_max_deg = std::max<double>(a.step_max_deg, step);
    }
    std::memcpy(g.slip_prev, err, sizeof(err));
    g.slip_prev_valid = true;
}

// AzaharFrame dbl: how much of the eyes' move the anchored screen follows while its picture is
// shown again (L::AnchorFollow), from AZAHARFRAME_IMMERSIVE_ANCHOR_DEPTH and the live terms.
float AnchorFollowNow(bool follow_eye) {
    if (!follow_eye) {
        return 0.0f;
    }
    const float depth = g.tuning.anchor_depth_m;
    if (depth == -1.0f) {
        return 1.0f;
    }
    if (depth >= 0.0f) {
        return depth == 0.0f ? 0.0f : std::clamp(1.0f - g.solved.distance / depth, -20.0f, 1.0f);
    }
    // AzaharFrame natural: the head moves the game camera by the leaning scale.
    const float scaler = std::max(g.leaning, 0.0f) * g.tuning.position_scale; // integ9
    const float focus = L::AnchorFollow(
        g.solved.distance, scaler,
        VideoCore::Immersive::g_stereo_zero_distance.load(std::memory_order_relaxed),
        g.solved.gain_x);
    // "mid": far scenery and the plane each step by half the plane's parallax.
    const float follow = depth == -3.0f ? 0.5f * (1.0f + focus) : focus;
    static float said = 2.0f;
    static int64_t said_ms = 0;
    const int64_t now = VideoCore::Immersive::SteadyMs();
    if (std::abs(follow - said) > 0.1f * std::max(1.0f, std::abs(said)) && now - said_ms > 5000) {
        said = follow;
        said_ms = now;
        LOG_INFO(Frontend,
                 "xr: anchor depth {}: the screen follows the eyes' move x{:.2f} (the game's "
                 "zero-parallax plane {:.1f} units ahead, head motion x{:.1f}, yaw gain {:.2f}, "
                 "screen at {:.2f} m)",
                 depth == -3.0f ? "mid" : "focus", follow,
                 VideoCore::Immersive::g_stereo_zero_distance.load(std::memory_order_relaxed),
                 scaler, g.solved.gain_x, g.solved.distance);
    }
    return follow;
}

ScreenLayers Screens(XrSpace local_space, XrSpace view_space, const ScreenPlacement& placement) {
    ScreenLayers out;
    bool bottom_as_drawn = false; // AzaharFrame kiu140
    bool in_plane = false; // AzaharFrame kiuhs3a: the portraits, each eye's own
    const bool wrist_up = g.wrist_shown && g.wrist_time == g.display_time; // AzaharFrame kiu1s
    out.top_space = local_space;
    out.top_pose[0] = out.top_pose[1] = placement.top_pose;
    out.top_size[0] = out.top_size[1] = placement.top_size;
    out.bottom_pose = placement.bottom_pose;
    out.bottom_size = placement.bottom_size;
    out.bottom_curve = placement.bottom_curve;
    const Common::AltCore::Capabilities core_caps = GetCoreCapabilities();
    out.show_bottom = BottomShown() && core_caps.screens.has_bottom;
    out.full_mode = g.live && IsViewMode(g.mode); // AzaharFrame flash2
    if (core_caps.screens.rotation_deg != 0 && !g.engaged) {
        // DS Book Mode: rotate each screen quad around its local +Z axis (clockwise degrees).
        const float half = -static_cast<float>(core_caps.screens.rotation_deg) * L::kDegToRad * 0.5f;
        const XrQuaternionf qz{0.0f, 0.0f, std::sin(half), std::cos(half)};
        out.top_pose[0].orientation = Normalized(Mul(out.top_pose[0].orientation, qz));
        out.top_pose[1].orientation = out.top_pose[0].orientation;
        out.bottom_pose.orientation = Normalized(Mul(out.bottom_pose.orientation, qz));
    }
    // AzaharFrame kiu1s: the pause panel is asked for (only in the view: outside it, a pause
    // that ends and another that starts are not taken for one).
    const bool pause_asked = g.engaged && IsViewMode(g.mode) && KiuFirstPerson() && g.view.valid &&
                             Kiu::FirstPerson::PausePanel();
    if (pause_asked && (!g.pause_seen || (g.pause_place && g.view.time >= g.recentre_time))) {
        const std::array<float, 4> q = Kiu::FirstPerson::NoRoll(
            g.view.head.orientation.x, g.view.head.orientation.y, g.view.head.orientation.z,
            g.view.head.orientation.w);
        g.pause_head = {{q[0], q[1], q[2], q[3]}, g.view.head.position};
        g.pause_place = false;
    }
    if (pause_asked != g.pause_seen) {
        g.pause_seen = pause_asked;
        LOG_INFO(Frontend, "xr: Angel's Aim: the pause panel {}", pause_asked ? "up" : "away");
    }
    // AzaharFrame kiu131: Bottom Screen: Persistent (the talk panel's place by default, moved by
    // the grip, sized and faded by its rows).
    const auto place_persistent = [&](const Kiu::FirstPerson::BottomNow& bottom) {
        const Kiu::FirstPerson::PanelInView p = Kiu::FirstPerson::PersistentInView(
            bottom.right_deg, bottom.place.down_deg + bottom.down_deg, bottom.place.width_deg,
            320.0f / 240.0f);
        const XrPosef in_view{{p.qx, p.qy, p.qz, p.qw}, {p.x, p.y, p.z}};
        out.bottom_pose = Compose(g.view.head, in_view);
        out.bottom_size = {p.width, p.height};
        out.show_bottom = true;
        out.bottom_pointable = false; // AzaharFrame kiupanel: for reading only
        out.bottom_persistent = true;
        out.bottom_alpha = bottom.alpha;
    };
    // AzaharFrame kiuwrist: on the off hand's wrist, as set for this display frame.
    const auto place_wrist = [&](const Kiu::FirstPerson::BottomNow& bottom) {
        out.show_bottom = true;
        out.bottom_on_wrist = true;
        out.bottom_pointable = true; // AzaharFrame kiupanel: over the talk panel
        out.bottom_pose = g.wrist_pose;
        out.bottom_size = g.wrist_size;
        out.bottom_curve = 0.0f; // AzaharVR: flat on the wrist, whatever Screen Curve and Gap are
        out.bottom_persistent = false;
        out.bottom_alpha = bottom.alpha; // AzaharFrame kiu131: Bottom Screen Opacity
    };

    // AzaharVR: Screen Layout: Wrist, at its own opacity; a hidden screen stays so.
    const bool wrist_layout =
        g.wrist_layout && core_caps.screens.has_bottom && !g.hide_bottom && !KiuFirstPerson();
    const auto place_wrist_layout = [&] {
        Kiu::FirstPerson::BottomNow bottom;
        bottom.alpha =
            Kiu::FirstPerson::BottomAlphaFor(Settings::values.vr_wrist_screen_opacity.GetValue());
        place_wrist(bottom);
    };
    if (g.engaged && !IsViewMode(g.mode)) {
        // Mode 1: fixed in the room, ahead of where the head was when the game started (or the
        // last re-centre). The game's own frame, the middle third, keeps the angular size of
        // the normal top screen (whatever its shape) times the size; the rest is the wider view.
        const L::Placement p = L::Clamped(g.wide_place);
        const ScreenPlacement normal = DefaultScreenPlacement();
        const float normal_tan = normal.top_size.width / 2 / std::abs(normal.top_pose.position.z);
        const float width = 2 * p.distance * kWideFactor * normal_tan * p.size;
        // The Immersive Offset turns it about the rest pose too (immersive_layout.h).
        const float pitch = L::ViewMiddlePitch(g.view_fov) +
                            (p.pitch_deg + g.offset.up_deg) * L::kDegToRad;
        const float yaw = -g.offset.right_deg * L::kDegToRad;
        const Input::Posef rest = ToIn(g.ref);
        out.top_pose[0] = out.top_pose[1] = ToXr(L::WideQuadPose(rest, pitch, p.distance, yaw));
        out.top_size[0] = out.top_size[1] = {width, width / TopAspect()};
        out.top_pointable = false;
        // The bottom screen (when shown) below the wide screen's middle and nearer than it,
        // so it is drawn over it and never through it.
        const L::BottomQuad b = L::WideBottomQuad(rest, pitch, p.distance, yaw);
        out.bottom_pose = ToXr(b.pose);
        out.bottom_size = {b.width, b.height};
    } else if (g.engaged) {
        // Modes 2 and 3: head-locked. Mode 3 centres each eye's screen on that eye (CitraVR
        // GameSurfaceLayer.cpp GetTopPanelFromHeadPose), mode 2 uses one pose for both. The
        // size, pitch and distance come from the placement (immersive_layout.h).
        out.top_size[0] = out.top_size[1] = {g.solved.width(), g.solved.height()};
        // AzaharFrame doubling: where the head was when the picture on view was drawn. The game
        // camera followed that pose, so the screen placed there keeps the world where it is
        // while the head moves on; head-locked, the world swung with the head until the next
        // picture (2 to 4 display frames, 25 to 70 ms old) and jumped back: a double image on
        // fast head turns. SteamVR re-projects the layer for the head at display time.
        // AzaharFrame turns: about the eye where it is now (AnchoredQuadPose), so the eyes moving
        // with a turn do not slide the screen against its scenery.
        XrPosef anchor_head{{0, 0, 0, 1}, {0, 0, 0}};
        const L::HeldPose* held = nullptr;
        const bool anchored = g.tuning.anchor && AnchorPose(g.view.time, anchor_head, &held);
        const bool follow_eye = g.tuning.anchor_eye && g.view.valid;
        const float follow = AnchorFollowNow(follow_eye);
        // AzaharFrame heldquad: held as the game would draw the picture for the head now (the
        // picture is magnified, so held rigid only its middle stays with the scenery: the rest
        // stepped at the next picture, a double image while turning). The game camera now with
        // the picture's own gains and screen (the pose ring), so only the head's turn counts;
        // not in the ring (or AZAHARFRAME_IMMERSIVE_HOLD=rigid): rigid, as before.
        const L::HeldPose* hold =
            anchored && g.tuning.hold_warp && g.view.valid ? held : nullptr;
        // Mode 2's pictures come from the game's own two cameras: their far scenery says where
        // on the quad each eye's rays come from (the eye at parallel, the middle at 3D Depth 0).
        // Mode 3: from the eye (also with its eye quads moved in, Mode3Natural).
        const float eye_share = L::EyeShareOnQuad(
            g.solved, g.mode, g.half_ipd,
            VideoCore::Immersive::g_stereo_far_width.load(std::memory_order_relaxed));
        for (int eye = 0; eye < 2; eye++) {
            const Input::Posef in_view =
                L::FullQuadInView(g.solved, g.mode, eye, g.half_ipd, g.quad_half);
            if (anchored) {
                out.top_space = local_space;
                const L::HeldScreen h = L::HeldFullQuad(
                    g.solved, g.mode, eye, g.half_ipd, ToIn(anchor_head), ToIn(g.view.head),
                    follow, hold, ToIn(g.ref).orientation, eye_share, g.quad_half);
                out.top_pose[eye] = ToXr(h.pose);
                out.top_size[eye] = {h.width, h.height};
            } else if (g.tuning.local_space && g.view.valid) {
                out.top_space = local_space;
                out.top_pose[eye] = Compose(g.view.head, ToXr(in_view));
            } else {
                out.top_space = view_space;
                out.top_pose[eye] = ToXr(in_view);
            }
        }
        NoteSlip(anchored, anchor_head, out.top_pose);
        out.top_pointable = false;
        out.show_bottom = false;
        // AzaharFrame kiuview: Kid Icarus first person's talk (portraits and words) is on the
        // Secondary Screen: a small panel with the head, below the view's middle and nearer
        // than the screen (AZAHARFRAME_KIU_FP_TALK; kiu_first_person.h).
        // AzaharFrame kiu131: Bottom Screen: Persistent (the talk panel's place by default,
        // moved by the grip, sized and faded by its rows).
        const Kiu::FirstPerson::BottomNow bottom =
            KiuFirstPerson() ? Kiu::FirstPerson::BottomScreenNow() : Kiu::FirstPerson::BottomNow{};
        if (KiuFirstPerson() && g.view.valid &&
            bottom.mode == Kiu::FirstPerson::BottomScreen::Persistent) {
            place_persistent(bottom);
        }
        bottom_as_drawn = bottom.mode != Kiu::FirstPerson::BottomScreen::Off; // kiu140
        // AzaharFrame kiu1s: paused (test switch): the Secondary Screen in front, to point at. It
        // stays where the head was as the game paused (upright: NoRoll), so it is still to read
        // and to point at; a re-centre brings it in front again.
        const bool pause = pause_asked;
        const bool pause_panel = Kiu::FirstPerson::PausePanelShown(pause, wrist_up);
        if (pause_panel) {
            const Kiu::FirstPerson::PanelInView p = Kiu::FirstPerson::PersistentInView(
                0.0f, Kiu::FirstPerson::kPauseDownDeg, Kiu::FirstPerson::kPauseWidthDeg,
                320.0f / 240.0f);
            out.bottom_pose = Compose(g.pause_head, XrPosef{{p.qx, p.qy, p.qz, p.qw},
                                                            {p.x, p.y, p.z}});
            out.bottom_size = {p.width, p.height};
            out.show_bottom = true;
            out.bottom_pointable = true;
            out.pause_panel = true;
            out.bottom_persistent = false; // the grips do not move it
            out.bottom_alpha = 1.0f;
            bottom_as_drawn = true;
        }
        // AzaharFrame kiu1s: the talk's portraits (test switch): that part of the Secondary
        // Screen, with the head, on the off hand's side below the middle, to look at only.
        const Kiu::FirstPerson::PortraitState portraits =
            KiuFirstPerson() && g.view.valid ? Kiu::FirstPerson::Portraits()
                                             : Kiu::FirstPerson::PortraitState::Off;
        const bool portraits_here = Kiu::FirstPerson::PortraitsHere(
            portraits, out.bottom_persistent, pause_panel, wrist_up);
        const bool portraits_up =
            portraits_here && portraits == Kiu::FirstPerson::PortraitState::Up;
        static bool portraits_seen = false;
        if (portraits_up != portraits_seen) {
            portraits_seen = portraits_up;
            LOG_INFO(Frontend, "xr: Angel's Aim: the portraits {}", portraits_up ? "up" : "away");
        }
        if (portraits_here) {
            const Kiu::FirstPerson::Cut& cut = Kiu::FirstPerson::kPortraitCut;
            const bool right = Vis::WristScreenHand(Settings::values.vr_motion_controls.GetValue()) ==
                               Input::Hand::Right;
            // Linked: with the subtitles (HUD: In View; the game's own place has no height).
            const auto& v = Settings::values;
            const bool linked =
                v.vr_kiu_portraits_linked.GetValue() && Kiu::FirstPerson::HudInView();
            const Kiu::FirstPerson::PanelInView p =
                linked ? Kiu::FirstPerson::PortraitPlace(
                             right, static_cast<float>(v.vr_kiu_subtitle_height.GetValue()))
                       : Kiu::FirstPerson::PortraitPlace(
                             right, Kiu::FirstPerson::kPortraitWordsDeg,
                             static_cast<float>(v.vr_kiu_portraits_across.GetValue()),
                             static_cast<float>(v.vr_kiu_portraits_height.GetValue()));
            const float size = portraits_up ? 1.0f : Kiu::FirstPerson::kPortraitShrunk;
            // AzaharFrame kiutalkplace: Portrait Side: Both Sides (the characters alone only).
            const bool cutout = Kiu::Talk::CutoutWanted();
            const bool both = cutout && Kiu::FirstPerson::PortraitsBoth();
            Kiu::FirstPerson::BothSides sides;
            if (both) {
                sides = Kiu::FirstPerson::PortraitsBothPlace(
                    Kiu::FirstPerson::PortraitAsideDeg(
                        right, linked ? 0.0f
                                      : static_cast<float>(v.vr_kiu_portraits_across.GetValue())),
                    linked ? static_cast<float>(v.vr_kiu_subtitle_height.GetValue())
                           : Kiu::FirstPerson::kPortraitWordsDeg,
                    linked ? 0.0f : static_cast<float>(v.vr_kiu_portraits_height.GetValue()),
                    g.solved.pitch_rad, g.solved.tan_half_y * g.solved.aspect,
                    g.solved.tan_half_y);
            }
            out.bottom_talk_cell = 0.0f;
            if (Kiu::FirstPerson::WordsPlane()) { // AzaharFrame kiuhs3a: where the words are
                const Kiu::FirstPerson::InPlane at =
                    both ? sides.plane
                         : Kiu::FirstPerson::ToPlane(p, g.solved.pitch_rad,
                                                     g.solved.tan_half_y * g.solved.aspect,
                                                     g.solved.tan_half_y);
                out.bottom_talk_cell = both ? sides.cell : 0.0f;
                for (int eye = 0; eye < 2; eye++) {
                    const XrPosef screen = out.top_space == view_space
                                               ? Compose(g.view.head, out.top_pose[eye])
                                               : out.top_pose[eye];
                    const float half_x = 0.5f * out.top_size[eye].width;
                    const float half_y = 0.5f * out.top_size[eye].height;
                    (eye ? out.bottom_pose_right : out.bottom_pose) = Compose(
                        screen, XrPosef{{0, 0, 0, 1}, {at.u * half_x, at.v * half_y, 0.0f}});
                    (eye ? out.bottom_size_right : out.bottom_size) = {
                        2.0f * at.half_u * half_x * size, 2.0f * at.half_v * half_y * size};
                }
                in_plane = true;
            } else {
                const Kiu::FirstPerson::PanelInView& at = both ? sides.panel : p;
                out.bottom_pose =
                    Compose(g.view.head, XrPosef{{at.qx, at.qy, at.qz, at.qw}, {at.x, at.y, at.z}});
                out.bottom_size = {at.width * size, at.height * size};
                out.bottom_talk_cell =
                    both ? Kiu::FirstPerson::PanelCell(sides, p.width) : 0.0f;
            }
            out.bottom_talk_right = right;
            out.bottom_cut = cut;
            out.bottom_talk = cutout; // AzaharFrame kiutalk
            out.show_bottom = true;
            out.bottom_pointable = false;
            out.bottom_alpha = Kiu::FirstPerson::PortraitAlpha(); // its own opacity
            bottom_as_drawn = true;
        }
        out.head_driven = true; // AzaharFrame flash
        // AzaharFrame kiuwrist: Angel's Aim's Secondary Screen on the off hand's wrist, set for
        // this display frame (the controls ask for this frame's screens after setting it).
        if (wrist_up && KiuFirstPerson()) {
            place_wrist(bottom);
        } else if (wrist_layout) { // AzaharVR
            // Its picture is drawn as the game draws it all along, so it is ready when shown.
            bottom_as_drawn = true;
            if (wrist_up) {
                place_wrist_layout();
            }
        }
    } else if (g.live && IsViewMode(g.mode) && KiuFirstPerson()) {
        // AzaharFrame kiuaim: paused by the menu with its Bottom Screen page open: the Bottom
        // Screen stays where it is in play (its last picture; the game is paused), after the
        // menu's layers, for looking only.
        const Kiu::FirstPerson::BottomNow bottom = Kiu::FirstPerson::BottomScreenNow();
        L::PlacePreviewState s;
        s.wanted = g.place_preview && !Kiu::FirstPerson::MenuPanel(); // kiu1s: its own place
        s.menu_open = g.menu_open;
        s.first_person = true;
        s.view_valid = g.view.valid;
        s.bottom_mode = static_cast<int>(bottom.mode);
        s.wrist_placed = wrist_up;
        const L::PlacePreview preview = L::PlacePreviewFor(s);
        if (preview == L::PlacePreview::Persistent) {
            place_persistent(bottom);
        } else if (preview == L::PlacePreview::Wrist) {
            place_wrist(bottom);
        }
        if (preview != L::PlacePreview::None) {
            out.bottom_pointable = false;
            out.bottom_preview = true;
            bottom_as_drawn = true; // as the picture on view was drawn
        }
        static L::PlacePreview said = L::PlacePreview::None;
        if (preview != said) {
            said = preview;
            LOG_INFO(Frontend,
                     "xr: Angel's Aim: the Bottom Screen {} with the menu's Bottom Screen page "
                     "({:.2f} x {:.2f} m at {:.2f}, {:.2f}, {:.2f}, opacity {:.2f})",
                     preview == L::PlacePreview::Persistent ? "stays in view"
                     : preview == L::PlacePreview::Wrist    ? "stays on the wrist"
                                                            : "is no longer kept on view",
                     out.bottom_size.width, out.bottom_size.height, out.bottom_pose.position.x,
                     out.bottom_pose.position.y, out.bottom_pose.position.z, out.bottom_alpha);
        }
    }
    if (wrist_layout && !(g.engaged && IsViewMode(g.mode))) { // AzaharVR: on the wrist or not shown
        if (wrist_up && (out.show_bottom || g.engaged)) {
            place_wrist_layout();
        } else {
            out.show_bottom = false;
        }
    }
    // AzaharVR: in Immersive Mode the Secondary Screen is on the wrist (above) or not shown: no
    // tracked controller, no screen over the game's view (Angel's Aim places its own).
    if (g.engaged && !wrist_layout && !KiuFirstPerson()) {
        out.show_bottom = false;
    }
    // AzaharFrame kiu1s: one of the game's menus (test switch): the Secondary Screen as a large
    // panel in front and the Primary Screen above it, where the head was as the first menu came up
    // (level: the way it was turned only), so both are still to read and to point at. The panel
    // stays the Secondary Screen while a wrist is turned up (the wrist screen is placed anew each
    // frame of a battle, so it is at its place again after).
    static bool menu_seen = false;
    static XrPosef menu_head{};
    const bool menu_panel =
        KiuFirstPerson() && g.live && g.view.valid && Kiu::FirstPerson::MenuPanel();
    if (menu_panel && (!menu_seen || (g.menu_place && g.view.time >= g.recentre_time))) {
        menu_head = {YawOnly(g.view.head.orientation), g.view.head.position};
        g.menu_place = false;
    }
    if (menu_panel != menu_seen) {
        menu_seen = menu_panel;
        LOG_INFO(Frontend, "xr: Angel's Aim: the menu panel {}", menu_panel ? "up" : "away");
    }
    if (menu_panel && !g.engaged) {
        const Kiu::FirstPerson::MenuPlace place =
            Kiu::FirstPerson::MenuPlaceFor(Kiu::FirstPerson::MenuUp());
        const auto at = [&](float down_deg, float width_deg, float aspect, XrPosef& pose,
                            XrExtent2Df& size) {
            const Kiu::FirstPerson::PanelInView p =
                Kiu::FirstPerson::PersistentInView(0.0f, down_deg, width_deg, aspect);
            pose = Compose(menu_head, XrPosef{{p.qx, p.qy, p.qz, p.qw}, {p.x, p.y, p.z}});
            size = {p.width, p.height};
        };
        at(-place.up_deg, place.top_width_deg, TopAspect(), out.top_pose[0], out.top_size[0]);
        out.top_pose[1] = out.top_pose[0];
        out.top_size[1] = out.top_size[0];
        out.screens_fixed = true;
        at(place.down_deg, place.width_deg, 320.0f / 240.0f, out.bottom_pose, out.bottom_size);
        out.bottom_pointable = true;
        out.bottom_alpha = 1.0f;
    }
    const float top_distance = out.top_space == view_space || (g.engaged && IsViewMode(g.mode))
                                   ? g.solved.distance
                                   : DistanceTo(out.top_pose[0]);
    // (the portraits in the screen's plane are over it, aside or not)
    out.bottom_first = !in_plane && DistanceTo(out.bottom_pose) > top_distance;
    if (g.engaged || out.bottom_preview || out.screens_fixed) {
        out.bottom_curve = 0.0f; // not at the second slot's own place
    }
    if (!in_plane) { // AzaharFrame kiuhs3a: the same for both eyes
        out.bottom_pose_right = out.bottom_pose;
        out.bottom_size_right = out.bottom_size;
    }
    out.bottom_per_eye = in_plane || (KiuFirstPerson() && g.live && IsViewMode(g.mode) &&
                                      g.view.valid && Kiu::FirstPerson::WordsPlane() &&
                                      Kiu::FirstPerson::Portraits() !=
                                          Kiu::FirstPerson::PortraitState::Off);
    VideoCore::Immersive::g_bottom_as_drawn.store(bottom_as_drawn, std::memory_order_relaxed);
    return out;
}

PathState ScreensPathState() { // AzaharFrame projdef
    return {g.live, IsViewMode(g.mode)};
}

bool CanToggleBottom() {
    return g.live && (g.mode != 0 || g.hide_bottom);
}

bool Engaged() { // AzaharVR
    return g.engaged;
}

void SetWristLayout(bool on) { // AzaharVR
    g.wrist_layout = on;
}

void SetWristScreen(bool shown, const XrPosef& pose, XrExtent2Df size, XrTime display_time) {
    g.wrist_shown = shown;
    g.wrist_pose = pose;
    g.wrist_size = size;
    g.wrist_time = display_time;
}

bool GameMenu() { // AzaharFrame kiu1s
    return KiuFirstPerson() && Kiu::FirstPerson::MenuUp() >= 0;
}

void SetMenuOpen(bool open) {
    g.menu_open = open;
}

void SetPlacePreview(bool wanted) { // AzaharFrame kiuaim
    g.place_preview = wanted;
}

void ToggleBottom() {
    if (!CanToggleBottom()) {
        return;
    }
    g.bottom_toggled = !g.bottom_toggled;
    LOG_INFO(Frontend, "xr: bottom screen {}", BottomShown() ? "shown" : "hidden");
}

bool BottomFocused() {
    return g_focus_bottom.load(std::memory_order_relaxed);
}

void SetBottomFocused(bool focused) {
    g_focus_bottom.store(focused, std::memory_order_relaxed);
    Common::LayerDepth::Get().swapped.store(focused, std::memory_order_relaxed);
    if (focused != g.focus_bottom) {
        g.focus_bottom = focused;
        g.adjuster.Cancel();
    }
}

bool HoldingScreen() {
    return g.adjuster.Active();
}

// AzaharFrame aa6dof2: Angel's Aim keeps its screen at true size (Layout::GripOnScreen): what was
// asked, in the log, and the toast; nothing is changed or saved.
bool ScreenFixedNow() {
    return L::GripOnScreenFor(g.engaged && g.view.valid, KiuFirstPerson()) ==
           L::GripOnScreen::Fixed;
}

void NoteScreenFixed(const char* what) {
    ShowToastText(Names::kAngelsAimScreenFixed);
    LOG_INFO(Frontend,
             "xr: immersive: {} in Angel's Aim: the screen stays at true size, nothing changed "
             "or saved",
             what);
}

bool GripOnFixedScreen() {
    return g.grip_on_fixed;
}

bool NudgeOffset(int right_steps, int up_steps) {
    if (g.grip_on_fixed && (right_steps != 0 || up_steps != 0)) { // AzaharFrame aa6dof2
        NoteScreenFixed("grip + D-pad (Immersive Offset)");
        return false;
    }
    if (!g.adjuster.Active() || !g.engaged || (right_steps == 0 && up_steps == 0)) {
        return false;
    }
    const L::LensOffset before = g.offset;
    const L::LensOffset after = L::NudgedOffset(before, right_steps, up_steps);
    // The toast for the axis pressed, also at the limit (where nothing changes).
    ShowToastText(L::OffsetToast(after, right_steps != 0));
    if (after == before) {
        return false;
    }
    g.offset = after;
    Settings::values.vr_immersive_offset_x.SetValue(after.right_deg);
    Settings::values.vr_immersive_offset_y.SetValue(after.up_deg);
    LOG_INFO(Frontend, "xr: immersive offset nudged to {:.1f} degrees right, {:.1f} up",
             after.right_deg, after.up_deg);
    return true;
}

float IpdM() {
    return g.ipd.Value();
}

bool TakeIpdSaved() { // AzaharFrame ipd
    return std::exchange(g.ipd_saved_now, false);
}

WiderStep StepWiderView(int dir) {
    if (g.grip_on_fixed && dir != 0) { // AzaharFrame aa6dof2
        NoteScreenFixed("grip + D-pad (Render Margin)");
        return WiderStep::None;
    }
    if (!g.adjuster.Active() || !g.engaged || dir == 0) {
        return WiderStep::None;
    }
    if (!IsViewMode(g.mode)) {
        ShowToastText(std::string(Names::kRenderMargin) + ": Full Modes Only", ToastTime::Long);
        return WiderStep::None;
    }
    // AzaharFrame fovaxis: both axes one level (Render Margin's own key while both follow it, as
    // every build before; render_margin.h).
    const Margin::Stepped step = Margin::StepBoth(dir > 0 ? 1 : -1);
    ShowToastText(L::MarginToast(step.x, step.y)); // also at the ends, so the press shows
    if (!step.changed) {
        return WiderStep::None;
    }
    // AzaharFrame immersive2: the default size grows and shrinks with the view the game draws,
    // so the size stays: the picture keeps its scale.
    SetMarginOptions(step.x, step.y);
    LOG_INFO(Frontend, "xr: immersive: {} by the D-pad, size {:.2f}", MarginLog(),
             g.head_place.size);
    return WiderStep::Changed;
}

WiderStep StepScale(int wider_steps, int taller_steps) {
    if (wider_steps == 0 && taller_steps == 0) {
        return WiderStep::None;
    }
    if (ScreenFixedNow()) { // AzaharFrame aa6dof2: before "Hold the Screen First" (none can)
        NoteScreenFixed("both grips + D-pad (Horizontal or Vertical Scale)");
        return WiderStep::None;
    }
    // 1.2.0 fix lane B (triage item 6): never a silent drop. The chord is latched until both
    // grips are up (Layout::ScaleChord), so a press can come while no grip holds the screen.
    if (!g.adjuster.Active() || !g.engaged) {
        ShowToastText(Names::kHoldScreenFirst);
        LOG_INFO(Frontend, "xr: immersive: both grips + D-pad while no grip holds the screen ({})",
                 g.engaged ? "let go" : "the screen paused");
        return WiderStep::None;
    }
    if (!IsViewMode(g.mode)) {
        const bool vertical = wider_steps == 0;
        ShowToastText(std::string(vertical ? Names::kVerticalScale : Names::kHorizontalScale) +
                          ": Full Modes Only",
                      ToastTime::Long);
        return WiderStep::None;
    }
    // AzaharFrame kiu: both grips + D-pad: right wider, left narrower (Horizontal Scale); up
    // taller, down shorter (Vertical Scale). Per game, live (OnFrame reads them every frame).
    // 1.2.0 fix lane B: a diagonal steps both in one call and one toast shows both (toasts are
    // one a frame, the last wins, so two calls showed only Vertical Scale).
    bool changed = false;
    int shown[2]{L::ScalePercent(Settings::values.vr_immersive_scale_x.GetValue()),
                 L::ScalePercent(Settings::values.vr_immersive_scale_y.GetValue())};
    for (const bool vertical : {false, true}) {
        const int steps = vertical ? taller_steps : wider_steps;
        if (steps == 0) {
            continue;
        }
        auto& setting = vertical ? Settings::values.vr_immersive_scale_y
                                 : Settings::values.vr_immersive_scale_x;
        const int before = L::ScalePercent(setting.GetValue());
        const int after = L::SteppedScale(before, steps);
        shown[vertical ? 1 : 0] = after;
        if (after == before && setting.GetValue() == after) {
            LOG_INFO(Frontend, "xr: immersive: {} by the D-pad, at its limit", // AzaharFrame kiu2
                     L::ScaleToast(after, vertical));
            continue;
        }
        if (setting.UsingGlobal()) {
            setting.SetGlobal(false); // per game, as in the game's Properties
        }
        setting.SetValue(after);
        (vertical ? g.scale_y : g.scale_x) = after;
        (vertical ? g.options.squeeze_y : g.options.squeeze) = L::SqueezeForScale(after);
        LOG_INFO(Frontend, "xr: immersive: {} by the D-pad", L::ScaleToast(after, vertical));
        changed = true;
    }
    // Also at the ends ("(Max)", "(Min)"), so the press shows.
    ShowToastText(wider_steps != 0 && taller_steps != 0
                      ? L::ScaleToasts(shown[0], shown[1])
                      : L::ScaleToast(shown[taller_steps != 0 ? 1 : 0], taller_steps != 0));
    return changed ? WiderStep::Changed : WiderStep::None;
}

bool GripUpDownSteps3dDepth() {
    return IsViewMode(g.mode) && L::GripUpDownFor(g.scale_mode) == L::GripUpDown::Depth3d;
}

// AzaharFrame fovaxis: 3D Depth by grip + D-pad with Field of View: from what the Full modes show
// now (NaturalDepth: a game's own 3DS 3D Depth of 0 keeps them flat until a value of their own),
// one row step each, per game as the in-game menu writes it (it opens on Per-Game), live
// (OnFrame reads it every frame).
WiderStep StepDepth3d(int steps) {
    if (g.grip_on_fixed && steps != 0) { // AzaharFrame aa6dof2
        NoteScreenFixed("grip + D-pad (3D Depth)");
        return WiderStep::None;
    }
    if (!g.adjuster.Active() || !g.engaged || steps == 0) {
        return WiderStep::None;
    }
    auto& setting = Settings::values.vr_immersive_depth;
    const int before = static_cast<int>(NaturalDepth());
    const int after = L::SteppedDepth(before, steps);
    ShowToastText(Names::DepthToast(static_cast<unsigned>(after))); // also at the ends
    if (after == before) { // at 0 or 100 % already: nothing written
        LOG_INFO(Frontend, "xr: immersive: {} by the D-pad, at its limit",
                 Names::DepthToast(static_cast<unsigned>(after)));
        return WiderStep::None;
    }
    if (setting.UsingGlobal()) {
        setting.SetGlobal(false); // per game, as the in-game menu's row
    }
    setting.SetValue(static_cast<u32>(after));
    LOG_INFO(Frontend, "xr: immersive: {} by the D-pad",
             Names::DepthToast(static_cast<unsigned>(after)));
    return WiderStep::Changed;
}

// AzaharFrame fovaxis: Fill View, once: the size and Horizontal Scale from Layout::FillView
// (1.2.0: across only, at Layout::kFillAcrossShare of the view; Vertical Scale stays the
// player's), with the last solve's camera, shape and eye shift, the placement's pitch and
// distance, the margins and the mode as they are now. Per game, like the grip + stick and the
// D-pad. Nothing re-applies it: the values are ordinary from then on.
bool FillView() {
    if (ScreenFixedNow()) { // AzaharFrame aa6dof2
        NoteScreenFixed("Fill View");
        return false;
    }
    const std::string full_only = std::string(Names::kFillView) + ": Full Modes Only";
    if (!IsViewMode(g.mode) || !g.fill.valid) {
        ShowToastText(full_only, ToastTime::Long);
        return false;
    }
    L::Options o = g.options;
    o.scale_fov = g.scale_mode == L::ScaleMode::FieldOfView ? 1.0f : 0.0f;
    o.caps = 1.0f;
    o.live_fov_y_deg = 0.0f;
    const L::Filled f = L::FillView(g.head_place, g.fill.screen_fov, g.fill.aspect, g.view_fov,
                                    g.fill.eye_shift, g.scale_y, o, g.offset);
    const L::WarpAxes warp =
        L::ScalesMayWarp(g.wider_level, g.wider_level_y, f.scale_x, f.scale_y, g.scale_mode);
    const std::string toast = L::FillToast(f, warp.x || warp.y);
    ShowToastText(toast);
    g.head_place.size = f.size;
    if (g.title_id) {
        g.store.Set(g.title_id, false, g.head_place);
        SaveStore();
    }
    auto& setting = Settings::values.vr_immersive_scale_x;
    if (setting.UsingGlobal()) {
        setting.SetGlobal(false); // per game, as the D-pad
    }
    setting.SetValue(f.scale_x);
    g.scale_x = f.scale_x;
    g.options.squeeze = L::SqueezeForScale(f.scale_x);
    LOG_INFO(Frontend,
             "xr: immersive: Fill View: size {:.3f}, Horizontal Scale {}%, Vertical Scale {}% "
             "({}), across {:.0f}% of the view, Vertical Scale kept, the height {:.0f}% of the "
             "view's{}{}",
             f.size, f.scale_x, f.scale_y, L::ScaleModeName(g.scale_mode),
             L::kFillAcrossShare * 100.0f, f.share_y * 100.0f,
             f.covers ? "" : ", the size at the end of its range: the width not exact",
             warp.x || warp.y ? ", May Warp" : "");
    return true;
}

std::optional<float> SavedHeadSize(uint64_t title_id) {
    L::Store store;
    std::string text;
    if (title_id == 0 || FileUtil::ReadFileToString(true, PlacementPath(), text) == 0) {
        return std::nullopt;
    }
    store.Parse(text);
    const auto p = store.Get(title_id, false);
    if (!p || store.OldSize(title_id)) {
        return std::nullopt; // an earlier build's size is not comparable
    }
    return p->size;
}

void OnRecentred(XrTime change_time) {
    g.recentre_time = change_time; // AzaharFrame doubling: older pictures are not anchored
    g.poses.Clear();               // AzaharFrame heldquad
    // AzaharFrame immersive: SteamVR's recenter only re-centres. The screen keeps its size,
    // distance and pitch (the owner's report: each recenter after a resize put the screen back
    // to the default size, "farther away"); the rest pose is taken from the first head pose
    // located at or after the change.
    g.rest.Recentre(change_time);
    g.menu_place = g.pause_place = true; // AzaharFrame kiu1s
}

bool OnResetPanels(bool stick_hold) {
    // AzaharFrame controls: the view is re-centred. AzaharFrame immersive: the immersive screen
    // of this mode goes back to its default placement for Reset Position, and for the stick hold
    // only while a grip holds the screen; a plain stick hold keeps its size, distance and pitch,
    // as SteamVR's recenter does (the owner: a hold after a resize lost the size). Reset
    // Position also puts the Immersive Offset back to the middle: everything to the defaults.
    g.rest.Recentre(0);
    g.menu_place = g.pause_place = true; // AzaharFrame kiu1s
    g.poses.Clear(); // AzaharFrame heldquad
    // AzaharFrame aa6dof2: Angel's Aim draws the screen at true size whatever its placement and
    // offset are, so Reset Position only re-centres there; the game's saved placement and
    // Immersive Offset stay for the other modes (as the grip and the D-pad leave them).
    if (KiuFirstPerson()) {
        LOG_INFO(Frontend, "xr: immersive: Reset Position in Angel's Aim re-centres only");
        return false;
    }
    bool offset_changed = false;
    if (!stick_hold && !(g.offset == L::LensOffset{})) {
        g.offset = {};
        Settings::values.vr_immersive_offset_x.SetValue(0.0f);
        Settings::values.vr_immersive_offset_y.SetValue(0.0f);
        LOG_INFO(Frontend, "xr: immersive offset reset (Reset Position)");
        offset_changed = true;
    }
    if (g.mode == 0 || !g.live || (stick_hold && !g.adjuster.Active())) {
        return offset_changed;
    }
    g.adjuster.Cancel();
    const bool wide = !IsViewMode(g.mode);
    L::Placement& p = wide ? g.wide_place : g.head_place;
    p = wide ? DefaultPlacement() : DefaultHeadPlacement();
    if (g.title_id && g.store.Get(g.title_id, wide)) {
        g.store.Erase(g.title_id, wide);
        SaveStore();
    }
    LogPlacement("reset", p, wide);
    return offset_changed;
}

void OnGameInput(Input::InputFrame& in) {
    const float dt = g.last_input_ns && in.time_ns > g.last_input_ns
                         ? static_cast<float>(in.time_ns - g.last_input_ns) * 1e-9f
                         : 0.0f;
    g.last_input_ns = in.time_ns;
    // The immersive screen on view: the grips hold it (mode 1 with the bottom screen shown too,
    // whose place follows the wide screen). Not while it is paused: the normal screens are
    // grabbed as usual then.
    const bool enabled = g.engaged && g.view.valid;
    const bool wide = !IsViewMode(g.mode);
    L::Placement& place = wide ? g.wide_place : g.head_place;
    // Modes 2 and 3 move with the head; mode 1 is fixed around the rest pose.
    const Input::Posef frame = ToIn(wide ? g.ref : g.view.head);
    // AzaharFrame natural: in the Full modes the stick forward/back is World Scale (the screen's
    // distance at the same angle, and the world's size with it).
    float world_ratio = 1.0f;
    // AzaharFrame aa6dof2: in Angel's Aim the screen is at true size whatever its settings are,
    // so a grip holds nothing there: nothing is moved, resized, scaled or saved (the Adjuster
    // runs disabled), and the stick under it shows a toast instead (Layout::GripOnScreen).
    const bool fixed = L::GripOnScreenFor(enabled, KiuFirstPerson()) == L::GripOnScreen::Fixed;
    if (fixed) {
        const auto push = [&](std::size_t h) {
            return std::max(std::abs(in.hand[h].stick.x), std::abs(in.hand[h].stick.y));
        };
        if (g.fixed_grip.Update(in.hand[0].grip, in.hand[1].grip, push(0), push(1))) {
            NoteScreenFixed("grip + stick (Screen Size, World Scale)");
        }
    } else {
        g.fixed_grip.Reset();
    }
    g.grip_on_fixed = fixed && g.fixed_grip.Any();
    const L::Adjuster::Result r = g.adjuster.Update(in, frame, dt, enabled && !fixed, place,
                                                    wide ? nullptr : &world_ratio);
    if (!wide && r.active && world_ratio != 1.0f) {
        const L::Placement saved = L::Clamped(place);
        const float before =
            g.world_migration == 2
                ? L::ClampWorldScale(L::WorldScaleForDistance(
                      saved.distance, saved.size,
                      Settings::values.vr_immersive_follow_screen.GetValue()))
                : WorldScaleSetting();
        const float after = L::WorldScaleAfterGrip(before, world_ratio); // exact, not a stop
        if (after != before) {
            auto& ws = Settings::values.vr_immersive_world_scale;
            if (g.title_id) {
                ws.SetGlobal(false);
            }
            ws.SetValue(after);
            g.world_migration = 1; // the player's own value from now on
        }
        g.world_toasted = L::WorldScaleWhole(after);
    }
    // The toast follows the exact value at a readable rate (kWorldToastIntervalNs): a new text
    // each frame is an atlas upload each frame, which stalled the frames and the game.
    if (!wide && r.active && g.world_toasted >= 0) {
        const float now_value = WorldScaleSetting();
        if (g.world_toast.Due(L::WorldScaleWhole(now_value), in.time_ns)) {
            ShowToastText(L::WorldScaleToast(now_value));
        }
    }
    if (!wide && r.active && !g.grab_active) {
        g.grab_size = place.size;
        g.world_toasted = -1;
        g.world_toast.Reset();
        g.size_toast.Reset();
    }
    // 1.2.0 fix lane B (triage item 5): grip + stick sideways resizes the screen; its toast says
    // the size while it changes (at the World Scale toast's rate: each new text is an atlas
    // upload), with "May Feel Locked" while the gain is under Layout::kLockedGain. The gain is
    // the last frame's solve, one frame behind the size.
    const bool locked = L::MayFeelLocked(g.solved);
    const auto size_key = [&] {
        return Names::ScreenSizeWhole(place.size) * 2 + (locked ? 1 : 0);
    };
    const bool resized = g.grab_size > 0.0f && std::abs(place.size / g.grab_size - 1.0f) > 0.005f;
    if (!wide && r.active && g.world_toasted < 0 && resized &&
        g.size_toast.Due(size_key(), in.time_ns)) {
        ShowToastText(Names::ScreenSizeToast(place.size, false, locked));
    }
    const bool grabbed = g.grab_active;
    g.grab_active = r.active;
    if (!wide && r.released && grabbed) {
        if (g.world_toasted >= 0) {
            if (g.world_toast.Due(L::WorldScaleWhole(WorldScaleSetting()), in.time_ns, true)) {
                ShowToastText(L::WorldScaleToast(WorldScaleSetting())); // the final value
            }
            SetWorldScale(WorldScaleSetting(), false); // to the game's file
            LOG_INFO(Frontend, "xr: World Scale {:.1f} % by the grip (screen at {:.2f} m)",
                     WorldScaleSetting(), g.solved.distance);
        } else if (g.grab_size > 0.0f && std::abs(place.size / g.grab_size - 1.0f) > 0.02f) {
            // The final size, and what Follow Screen Size did with it (it was only "Follow
            // Screen Size: On", which read like a toggle).
            const bool follows = Settings::values.vr_immersive_follow_screen.GetValue();
            ShowToastText(Names::ScreenSizeToast(place.size, follows, locked));
            LOG_INFO(Frontend,
                     "xr: immersive: Screen Size {:.0f} % by the grip ({}), gains {:.2f} across, "
                     "{:.2f} up and down{}",
                     place.size * 100.0f,
                     follows ? "World Scale follows it" : "World Scale kept", g.solved.gain_x,
                     g.solved.gain, locked ? ": May Feel Locked" : "");
        }
        g.world_toasted = -1;
    }
    if (enabled) {
        for (auto& hand : in.hand) {
            hand.grip = 0.0f; // the mapper grabs nothing
        }
        if (r.active) {
            in.hand[static_cast<std::size_t>(r.hand)].stick = {};
        }
        // AzaharFrame aa6dof2: a grip on the fixed screen keeps its stick from the game too (the
        // gesture that would resize it does nothing, and turns nothing either).
        for (int h = 0; h < 2; h++) {
            if (g.grip_on_fixed && g.fixed_grip.down[h]) {
                in.hand[static_cast<std::size_t>(h)].stick = {};
            }
        }
    }
    if (r.released) {
        LogPlacement("moved", place, wide);
        if (g.title_id) {
            g.store.Set(g.title_id, wide, place);
            SaveStore();
        }
    }
}

void MeasureCameraAgain() { // AzaharFrame fovonce
    g_remeasure++;
}

std::optional<WorldScaleSave> TakeWorldScaleSave() { // AzaharFrame natural
    std::scoped_lock lock{g_world_save_mutex};
    std::optional<WorldScaleSave> out = g_world_save;
    g_world_save.reset();
    return out;
}

std::optional<int> TakeMeasuredFov() { // AzaharFrame fovonce
    const int fov = g_fov_written.exchange(0);
    return fov > 0 ? std::optional<int>{fov} : std::nullopt;
}

} // namespace FrameXr::Immersive

namespace FrameXr {

void SetGameTitleId(uint64_t title_id) {
    Immersive::g_title_id = title_id;
}

uint64_t GameTitleId() { // AzaharFrame move: the normal screens' per-game placement
    return Immersive::g_title_id.load();
}

} // namespace FrameXr
