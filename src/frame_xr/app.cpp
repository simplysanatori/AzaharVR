// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// The frame loop thread and the public API of frame_xr.h.
//
// The loop re-submits the latest released image of each swapchain every display
// frame (the renderer releases at 60 Hz, the display runs at 90 / 120 Hz); it does
// no GPU work of its own. It holds the renderer's queue lock only around
// xrBeginFrame / xrEndFrame (XR_KHR_vulkan_enable2: the runtime may use the queue).

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <fstream> // AzaharFrame bfidr: the perf line
#include <map>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#ifndef _WIN32 // AzaharVR: /proc is Linux's; on Windows the perf line has no per-thread CPU
#include <dirent.h> // AzaharFrame bfidr: the perf line
#include <unistd.h>
#endif

#include <fmt/format.h>
#include "common/logging/log.h"
#include "common/frame_flat.h"
#include "common/frame_vr_depth.h" // AzaharFrame vrsize
#include "common/diorama_layers.h"
#include "common/layer_depth.h"
#include "common/settings.h"
#include "common/test_hooks.h" // AzaharFrame vrqol: Background
#include "common/stall_telemetry.h"
#include "common/thread.h"
#include "core/file_sys/kiu_60fps.h" // AzaharFrame kiuhs3a
#include "frame_xr/hang_watch.h" // AzaharFrame hangwatch
#include "frame_xr/frame_ends.h"
#include "frame_xr/kiu_first_person.h" // AzaharFrame kiuview
#include "frame_xr/auto_shape.h" // AzaharFrame fixes7
#include "common/file_util.h" // AzaharVR ptguard
#include "frame_xr/controls.h"
#include "frame_xr/dynamic_resolution.h" // AzaharFrame menuux
#include "frame_xr/optimize_probe.h"     // AzaharVR: Optimize
#include "frame_xr/gaze_dimmer.h"        // Gaze-aware secondary screen / PokeDaisy peek
#include "frame_xr/immersive.h" // AzaharFrame immersive mode
#include "frame_xr/input/geometry.h"     // 3D gaze-ray screen intersection
#include "frame_xr/input/reticle.h" // AzaharFrame mouse
#include "frame_xr/input/screen_rig.h" // AzaharFrame vrsize
#include "frame_xr/layer_slots.h"     // AzaharFrame flash
#include "frame_xr/retired_swapchains.h" // AzaharFrame projdef
#include "frame_xr/motion_clarity.h"   // AzaharFrame flash
#include "frame_xr/passthrough_guard.h" // AzaharVR ptguard
#include "frame_xr/perf_line.h"        // AzaharFrame bfidr
#include "frame_xr/session.h"
#include "frame_xr/test_switches.h" // AzaharFrame integ9: the switch file, live
#include "frame_xr/toast_depth.h"   // AzaharFrame integ9: ScreenUse
#include "frame_xr/ui_sound.h" // AzaharFrame menuux
#include "frame_xr/vis/diorama_draw.h"
#include "frame_xr/vis/frame_gen_logic.h"
#include "video_core/vr_depth_shift.h" // AzaharVR holo
#include "frame_xr/vis/layer_plan.h" // AzaharFrame vis
#include "frame_xr/vis/proj_path.h"   // AzaharFrame projdef
#include "frame_xr/vis/proj_screen.h" // AzaharFrame projscreen
#include "frame_xr/vis/proj_screen_layer.h"
#include "frame_xr/stall_watch.h" // AzaharVR stallwatch
#include "frame_xr/watchdog.h"
#include "frame_xr/xr_loader.h"
#include "video_core/vr_gaze.h" // Eye-tracked top-screen gaze UV & dimmer
#include "video_core/vr_hud_spacing.h" // Next-gen 3D: 3D Convergence
#include "video_core/draw_savings.h" // AzaharVR
#include "video_core/kiu_powers.h" // AzaharFrame kiupowers
#include "video_core/kiu_talk.h" // AzaharFrame kiutalk
#include "video_core/vr_content_repeat.h" // AzaharFrame bfikit
#include "video_core/vr_dynamic_resolution.h" // AzaharFrame menuux
#include "video_core/vr_immersive.h"
#include "video_core/xr_layer_limit.h"
#include "video_core/vr_see_through.h"         // AzaharVR passthrough
#include "video_core/xr_screen_cover.h"
#include "input_common/main.h" // AzaharFrame flat: SDL pump count

namespace FrameXr {

namespace {

std::unique_ptr<Runtime> g_runtime;

std::mutex g_caps_mutex;
Common::AltCore::Capabilities g_caps = Common::AltCore::Capabilities::ForN3DS();

std::mutex g_alt_input_mutex;
Common::AltCore::InputSink g_alt_input_sink;

std::atomic<float> g_rumble_strength{0.0f};

std::mutex g_ds_held_mutex;
DsHeld g_ds_held{};

using Clock = std::chrono::steady_clock;

double Ms(Clock::duration d) {
    return std::chrono::duration<double, std::milli>(d).count();
}

std::string PhasesText(const LoopPhases& p) {
    return fmt::format("waitFrame {:.1f}, beginFrame {:.1f} + queue lock {:.1f}, frame work {:.1f}, "
                       "(views {:.1f}, callbacks {:.1f}, input {:.1f}, screens {:.1f}, visuals "
                       "{:.1f}), screens lock {:.1f}, layers {:.1f}, endFrame {:.1f} + queue lock "
                       "{:.1f}, events {:.1f}",
                       p.wait_ms, p.begin_ms, p.begin_lock_ms, p.frame_ms, p.views_ms,
                       p.callbacks_ms, p.ui_input_ms, p.ui_screens_ms, p.ui_visuals_ms,
                       p.screens_lock_ms, p.layers_ms, p.end_ms, p.end_lock_ms, p.poll_ms);
}

const char* StateName(XrSessionState s) {
    switch (s) {
    case XR_SESSION_STATE_IDLE:
        return "IDLE";
    case XR_SESSION_STATE_READY:
        return "READY";
    case XR_SESSION_STATE_SYNCHRONIZED:
        return "SYNCHRONIZED";
    case XR_SESSION_STATE_VISIBLE:
        return "VISIBLE";
    case XR_SESSION_STATE_FOCUSED:
        return "FOCUSED";
    case XR_SESSION_STATE_STOPPING:
        return "STOPPING";
    case XR_SESSION_STATE_LOSS_PENDING:
        return "LOSS_PENDING";
    case XR_SESSION_STATE_EXITING:
        return "EXITING";
    default:
        return "UNKNOWN";
    }
}

XrCompositionLayerQuad MakeQuad(XrSpace space, const Quad& q) {
    XrCompositionLayerQuad layer{XR_TYPE_COMPOSITION_LAYER_QUAD};
    layer.layerFlags = q.flags;
    layer.space = space;
    layer.eyeVisibility = q.eye;
    layer.subImage.swapchain = q.swapchain;
    layer.subImage.imageRect = q.image_rect;
    layer.subImage.imageArrayIndex = 0;
    layer.pose = q.pose;
    layer.size = q.size;
    return layer;
}

// AzaharFrame curve: a game screen may be a cylinder layer; the rest are quads. Both start with
// the base header, so the list of layers points into this.
union ScreenOrQuadLayer {
    XrCompositionLayerQuad quad;
    XrCompositionLayerCylinderKHR cylinder;
    ScreenOrQuadLayer(const XrCompositionLayerQuad& q) : quad(q) {}
    ScreenOrQuadLayer(const XrCompositionLayerCylinderKHR& c) : cylinder(c) {}
    const XrCompositionLayerBaseHeader* Header() const {
        return reinterpret_cast<const XrCompositionLayerBaseHeader*>(this);
    }
};

/// The quad `q` bent as a section of a cylinder of `radius` (input/screen_rig.h CylinderFor).
XrCompositionLayerCylinderKHR MakeCylinder(XrSpace space, const Quad& q, float radius) {
    const Input::ScreenRig::Cylinder c = Input::ScreenRig::CylinderFor(
        {{q.pose.orientation.x, q.pose.orientation.y, q.pose.orientation.z, q.pose.orientation.w},
         {q.pose.position.x, q.pose.position.y, q.pose.position.z}},
        q.size.width, q.size.height, radius);
    XrCompositionLayerCylinderKHR layer{XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR};
    layer.layerFlags = q.flags;
    layer.space = space;
    layer.eyeVisibility = q.eye;
    layer.subImage.swapchain = q.swapchain;
    layer.subImage.imageRect = q.image_rect;
    layer.subImage.imageArrayIndex = 0;
    layer.pose = {{c.pose.orientation.x, c.pose.orientation.y, c.pose.orientation.z,
                   c.pose.orientation.w},
                  {c.pose.position.x, c.pose.position.y, c.pose.position.z}};
    layer.radius = c.radius;
    layer.centralAngle = c.central_angle;
    layer.aspectRatio = c.aspect_ratio;
    return layer;
}

XrPosef AlongScreen(const XrPosef& pose, float right, float curve) {
    const Input::Posef at = Input::ScreenRig::Along(
        {{pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w},
         {pose.position.x, pose.position.y, pose.position.z}},
        right, curve);
    return {{at.orientation.x, at.orientation.y, at.orientation.z, at.orientation.w},
            {at.position.x, at.position.y, at.position.z}};
}

// AzaharFrame flash: a quad after the screens and its space, for the fixed layer positions.
struct SlotQuad {
    XrSpace space = XR_NULL_HANDLE;
    Quad quad;
};

} // namespace

Runtime* GetRuntime() {
    return g_runtime.get();
}

// ---- Placement --------------------------------------------------------------

XrExtent2Df NormalTopSize(float scale) {
    // AzaharFrame: 240 px of the native screen per metre, so the top screen is 1 m high; its width
    // follows "VR Screen Shape" (Immersive::TopAspect, 5:3 = the 400x240 of the 3DS). vrsize:
    // times the scale the grip and the stick gave it.
    constexpr float kDensity = 240.0f;
    constexpr float kTopHeightPx = 240.0f;
    const float height = kTopHeightPx / kDensity * Input::ScreenRig::ClampScale(scale);
    const Common::AltCore::Capabilities caps = GetCoreCapabilities();
    if (caps.kind != Common::AltCore::CoreKind::N3DS) {
        const float aspect =
            caps.screens.top_aspect > 0.0f ? caps.screens.top_aspect : (4.0f / 3.0f);
        return {height * aspect, height};
    }
    return {height * Immersive::TopAspect(), height};
}

ScreenPlacement DefaultScreenPlacement() {
    // As CitraVR (GameSurfaceLayer.cpp): 240 px of the native screen per metre,
    // the top screen 2 m ahead at eye height; the bottom one 0.75 m lower, 0.5 m
    // nearer, 0.75^2 the scale, tilted 45 degrees back.
    constexpr float kPitch = -0.785398163f; // -45 degrees about +X
    ScreenPlacement p{};
    p.top_pose = {{0, 0, 0, 1}, {0.0f, 0.0f, -2.0f}};
    p.top_size = NormalTopSize(); // AzaharFrame: 400 / 240 m for the 3DS shape, wider otherwise
    p.bottom_pose = {{std::sin(kPitch / 2), 0, 0, std::cos(kPitch / 2)}, {0.0f, -0.75f, -1.5f}};
    p.bottom_size = NormalBottomSize();
    return p;
}

XrExtent2Df NormalBottomSize(float scale) {
    // CitraVR: 240 px per metre, 0.75^2 the scale. AzaharFrame move: times the second slot's
    // own scale (Detach Screens).
    constexpr float kDensity = 240.0f;
    const Common::AltCore::Capabilities caps = GetCoreCapabilities();
    if (caps.kind != Common::AltCore::CoreKind::N3DS) {
        const float base_scale = caps.screens.equal_screens ? 1.0f : (0.75f * 0.75f);
        const float height = base_scale * Input::ScreenRig::ClampScale(scale);
        const float aspect =
            caps.screens.bottom_aspect > 0.0f ? caps.screens.bottom_aspect : (4.0f / 3.0f);
        return {height * aspect, height};
    }
    const float s = 0.75f * 0.75f * Input::ScreenRig::ClampScale(scale);
    return {320.0f / kDensity * s, 240.0f / kDensity * s};
}

namespace {
/// The top screen is drawn into the projection layer (set by the frame loop).
std::atomic<bool> g_top_projected{false};

/// Screen Gap under its default: the second slot, at `apart` without it, on its way into the main
/// screen's plane or cylinder. The screens' shapes as they are drawn, swapped ones too
/// (Input::ScreenView::Layout keeps the slots' heights).
void JoinSecond(ScreenPlacement& place, const Input::Posef& apart, uint32_t layout,
                const Common::AltCore::ScreenMetrics& screens) {
    const XrExtent2Df top = place.top_size, bottom = place.bottom_size;
    XrExtent2Df main = top, second = bottom;
    if (Immersive::BottomFocused()) {
        main.width = top.height * bottom.width / bottom.height;
        second.width = bottom.height * top.width / top.height;
    }
    const bool turned = screens.rotation_deg % 180 != 0;
    const auto* rt = GetRuntime();
    const bool bent = screens.rotation_deg == 0 && rt &&
                      rt->HasExtension(XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME);
    const XrPosef& t = place.top_pose;
    Input::ScreenRig::LinkedIn in;
    in.main = {{t.orientation.x, t.orientation.y, t.orientation.z, t.orientation.w},
               {t.position.x, t.position.y, t.position.z}};
    in.main_width = turned ? main.height : main.width;
    in.main_height = turned ? main.width : main.height;
    in.main_curve_radius =
        bent ? Input::ScreenRig::CurveRadius(
                   main.width, std::min(Settings::RunningGraphics().screen_curve.GetValue(),
                                        Input::ScreenRig::kMaxCurveDeg))
             : 0.0f;
    in.apart = apart;
    in.apart_width = turned ? second.height : second.width;
    in.apart_height = turned ? second.width : second.height;
    // As high as the main one: a 3DS or DS game's pixels are then the same size in both.
    in.join_size = main.height / second.height;
    if (g_top_projected.load(std::memory_order_relaxed)) {
        in.overlap = std::max(in.overlap, Input::ScreenRig::kJoinOverlapProjected *
                                              Input::Length(in.main.position));
    }
    in.layout = layout;
    in.share = place.join_share;
    const Input::ScreenRig::Linked linked = Input::ScreenRig::PlaceLinked(in);
    const Input::Posef& p = linked.pose;
    place.bottom_pose = {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
                         {p.position.x, p.position.y, p.position.z}};
    place.bottom_size = {bottom.width * linked.size, bottom.height * linked.size};
    place.bottom_curve = linked.curve_radius;
}

// AzaharFrame layout: the second slot always follows the main one by the Screen Layout setting,
// so a switch, a grip move, a nudge, a size change and the reset all keep the layout.
// AzaharFrame move: unless it has a pose of its own (Detach Screens Secondary or Both, after a grab).
ScreenPlacement WithSecondSlot(ScreenPlacement place) {
    const uint32_t detach =
        Input::ScreenRig::ClampDetach(Settings::values.vr_move_screens.GetValue());
    place.join_share = 0.0f;
    place.bottom_curve = 0.0f;
    if (place.second_free && detach != Input::ScreenRig::kDetachOff) {
        place.bottom_pose = place.second_pose;
        place.bottom_size = NormalBottomSize(place.second_scale);
        return place;
    }
    const uint32_t layout = Settings::RunningGraphics().screen_layout.GetValue();
    const float gap = static_cast<float>(Settings::RunningGraphics().screen_gap.GetValue());
    place.join_share = Input::ScreenRig::JoinShare(gap);
    const Common::AltCore::ScreenMetrics screens = GetCoreCapabilities().screens;
    const float secondary_mult =
        static_cast<float>(std::clamp(Settings::values.vr_secondary_screen_scale.GetValue(), 25u,
                                      1000u)) *
        0.01f;
    place.bottom_size = NormalBottomSize(
        Input::ScreenRig::LinkedScale(screens.equal_screens, layout) * secondary_mult);
    // As they stand: a DS game's screens may be turned on their sides (Screen Rotation).
    XrExtent2Df main = place.top_size;
    XrExtent2Df second = place.bottom_size;
    if (screens.rotation_deg % 180 != 0) {
        std::swap(main.width, main.height);
        std::swap(second.width, second.height);
    }
    const XrPosef& t = place.top_pose;
    const Input::Posef top{{t.orientation.x, t.orientation.y, t.orientation.z, t.orientation.w},
                           {t.position.x, t.position.y, t.position.z}};
    const Input::Posef b = Input::ScreenRig::SecondFromMain(
        top, place.top_scale, main.width, second.width, layout,
        main.height / Input::ScreenRig::ClampScale(place.top_scale), second.height,
        Input::ScreenRig::GapTurnDeg(gap));
    place.bottom_pose = {{b.orientation.x, b.orientation.y, b.orientation.z, b.orientation.w},
                         {b.position.x, b.position.y, b.position.z}};
    if (place.join_share > 0.0f) {
        JoinSecond(place, b, layout, screens);
    }
    return place;
}
} // namespace

ScreenPlacement GetScreenPlacement() {
    if (auto* rt = GetRuntime()) {
        std::scoped_lock lock{rt->placement_mutex};
        ScreenPlacement place = rt->placement;
        // The shape is per game; the stored size may be stale.
        place.top_size = NormalTopSize(place.top_scale);
        return WithSecondSlot(place);
    }
    return WithSecondSlot(DefaultScreenPlacement());
}

namespace {
Input::Posef PoseOf(const XrPosef& p) {
    return {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
            {p.position.x, p.position.y, p.position.z}};
}

XrPosef PoseOf(const Input::Posef& p) {
    return {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
            {p.position.x, p.position.y, p.position.z}};
}
} // namespace

std::optional<XrPosef> HeadLockedAt() {
    const auto* rt = GetRuntime();
    if (!rt || !rt->head_follow.on || Immersive::Engaged()) {
        return std::nullopt;
    }
    return PoseOf(rt->head_follow.at);
}

ScreenPlacement DrawnScreenPlacement() {
    ScreenPlacement place = GetScreenPlacement();
    if (const auto at = HeadLockedAt()) {
        for (XrPosef* pose : {&place.top_pose, &place.bottom_pose, &place.second_pose}) {
            *pose = PoseOf(Input::ComposePoses(PoseOf(*at), PoseOf(*pose)));
        }
    }
    return place;
}

void SetScreenPlacement(const ScreenPlacement& placement) {
    if (auto* rt = GetRuntime()) {
        std::scoped_lock lock{rt->placement_mutex};
        rt->placement = placement;
    }
}

// ---- Thread -----------------------------------------------------------------

void Runtime::StartThread() {
    stop = false;
    loop_alive = true; // SetVr works from now on
    Watchdog::Start();
    thread = std::thread([this] { FrameLoop(); });
}

void Runtime::StopThread() {
    stop = true;
    if (thread.joinable()) {
        // AzaharFrame flat2: a loop stuck in a runtime call never answers a stop, and a join
        // here kept the program from quitting until Steam killed it (2026-11-11, 23:26). Wait 6 s
        // (a session's end may take 3), say where it is, and leave it behind (Shutdown then leaves
        // what it may still use).
        const auto give_up = Clock::now() + std::chrono::seconds(6);
        while (loop_alive && Clock::now() < give_up) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (loop_alive) {
            LOG_ERROR(Frontend, "xr: the frame loop did not stop within 6 s ({}); left behind",
                      loop_phase.load());
            thread.detach();
            loop_abandoned = true;
        } else {
            thread.join();
        }
    }
    Watchdog::Stop();
}

void Runtime::OnState(XrSessionState new_state) {
    auto& xr = Xr();
    const XrSessionState old_state = state.exchange(new_state);
    LOG_INFO(Frontend, "xr: session {} -> {}", StateName(old_state), StateName(new_state));
    StallWatch::NoteState(StateName(new_state)); // AzaharVR stallwatch
    switch (new_state) {
    case XR_SESSION_STATE_READY: {
        XrSessionBeginInfo bi{XR_TYPE_SESSION_BEGIN_INFO};
        bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        const XrResult r = xr.xrBeginSession(session, &bi);
        if (XR_FAILED(r)) {
            LOG_ERROR(Frontend, "xr: xrBeginSession: {}", ResultName(r));
        } else {
            running = true;
        }
        break;
    }
    case XR_SESSION_STATE_STOPPING: {
        running = false;
        // AzaharVR xrept: VIVE WAVE's XR_HTC_passthrough handle can go stale across sleep/wake
        // (STOPPING -> READY); tear it down before ending the session so wake recreates it cleanly.
        if (htc_passthrough && xr.xrDestroyPassthroughHTC) {
            queue_lock.With([&] { return xr.xrDestroyPassthroughHTC(htc_passthrough); });
            htc_passthrough = XR_NULL_HANDLE;
            LOG_INFO(Frontend, "xr: XR_HTC_passthrough stopped (session stopping)");
        }
        htc_wanted_frames = 0;
        const XrResult r = xr.xrEndSession(session);
        if (XR_FAILED(r)) {
            LOG_ERROR(Frontend, "xr: xrEndSession: {}", ResultName(r));
        }
        break;
    }
    case XR_SESSION_STATE_EXITING:
    case XR_SESSION_STATE_LOSS_PENDING:
        // The session is over (asked for, or the runtime ended it): the frame loop destroys it
        // and carries on flat. The instance stays.
        running = false;
        session_ended = true;
        break;
    default:
        break;
    }
    std::vector<StateCallback> callbacks;
    {
        std::scoped_lock lock{callbacks_mutex};
        for (auto& [id, cb] : state_callbacks) {
            callbacks.push_back(cb);
        }
    }
    for (auto& cb : callbacks) {
        cb(new_state);
    }
}

// Returns false once the instance is lost.
bool Runtime::PollEvents() {
    auto& xr = Xr();
    while (true) {
        XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
        const XrResult r = xr.xrPollEvent(instance, &event);
        if (r == XR_EVENT_UNAVAILABLE) {
            return true;
        }
        if (XR_FAILED(r)) {
            LOG_ERROR(Frontend, "xr: xrPollEvent: {}", ResultName(r));
            lost = true;
            return false;
        }
        switch (event.type) {
        case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED: {
            const auto& e = reinterpret_cast<const XrEventDataSessionStateChanged&>(event);
            OnState(e.state);
            break;
        }
        case XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING:
            LOG_ERROR(Frontend, "xr: instance loss pending (the runtime is going away)");
            running = false;
            lost = true;
            return false;
        case XR_TYPE_EVENT_DATA_EVENTS_LOST:
            LOG_WARNING(Frontend, "xr: events lost");
            break;
        case XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING: {
            // SteamVR's recenter (hold the Steam button) moves the LOCAL space. Re-centre the
            // immersive view with it; AzaharFrame immersive: its screen keeps its placement.
            const auto& e =
                reinterpret_cast<const XrEventDataReferenceSpaceChangePending&>(event);
            if (e.referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL) {
                LOG_INFO(Frontend, "xr: SteamVR recentred, re-centring the immersive view");
                Immersive::OnRecentred(e.changeTime);
                Vis::RecentreStats(); // AzaharFrame statspos: the stats in front of you again
                Input::RequestReticleRezero(); // AzaharFrame mouse: Bottom Screen Reticle
                if constexpr (Common::FrameProduct::kPc) {
                    local_origin.Measure(e.changeTime); // AzaharVR pcfloor
                }
            }
            break;
        }
        case XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED: // AzaharVR
            // The controls look the profile up (xrGetCurrentInteractionProfile) at their next
            // frame and pick the controller scheme from it.
            profile_changes++;
            break;
        default:
            // Interaction profile changes and the like: for the input code's
            // state callbacks to look up with their own calls.
            break;
        }
    }
}

// AzaharVR pcfloor (local_origin.h): before the frame's first use of `local_space`.
void Runtime::LevelLocalSpace(XrTime time) {
    if (!local_origin.Measuring()) {
        return; // measured, or not a PC
    }
    auto& xr = Xr();
    const auto locate = [&](XrSpace space, XrSpace base, XrSpaceLocationFlags flags,
                            XrPosef& pose) {
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        if (!base || XR_FAILED(xr.xrLocateSpace(space, base, time, &loc)) ||
            (loc.locationFlags & flags) != flags) {
            return false;
        }
        pose = loc.pose;
        return true;
    };
    constexpr XrSpaceLocationFlags kValid =
        XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
    constexpr XrSpaceLocationFlags kTracked =
        kValid | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    const float was = local_origin.Raise(); // `local_space` is this much over the runtime's LOCAL
    LocalOrigin::Head head;
    head.time = time;
    XrPosef pose{};
    if (locate(view_space, local_space, kTracked, pose)) {
        head.tracked = true;
        head.at = {pose.position.x, pose.position.y + was, pose.position.z};
        head.up = 1.0f - 2.0f * (pose.orientation.x * pose.orientation.x +
                                 pose.orientation.z * pose.orientation.z);
    }
    XrPosef origin{};
    if (locate(local_space, stage_space, kValid, origin)) {
        head.origin_above_floor = origin.position.y - was;
    }
    const LocalOrigin::Result result = local_origin.Update(head);
    if (result == LocalOrigin::Result::None) {
        return;
    }
    const XrQuaternionf& q = pose.orientation;
    LOG_INFO(Frontend,
             "xr: LOCAL space: the head is at {:.2f}, {:.2f}, {:.2f}, turned {:.0f} degrees to the "
             "left; its origin is {} over the runtime's floor; the scene's eye level is {:.2f} m "
             "over its origin{}",
             head.at[0], head.at[1], head.at[2],
             std::atan2(2.0f * (q.x * q.z + q.w * q.y), 1.0f - 2.0f * (q.x * q.x + q.y * q.y)) *
                 Immersive::Layout::kRadToDeg,
             head.origin_above_floor ? fmt::format("{:.2f} m", *head.origin_above_floor)
                                     : std::string{"(not known)"},
             local_origin.Raise(), result == LocalOrigin::Result::Moved ? " from now on" : "");
    if (result != LocalOrigin::Result::Moved) {
        return;
    }
    XrReferenceSpaceCreateInfo rs{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    rs.poseInReferenceSpace = {{0, 0, 0, 1}, {0, local_origin.Raise(), 0}};
    XrSpace raised = XR_NULL_HANDLE;
    if (const XrResult r = xr.xrCreateReferenceSpace(session, &rs, &raised); XR_FAILED(r)) {
        LOG_ERROR(Frontend, "xr: xrCreateReferenceSpace: {}", ResultName(r));
        local_origin.Settle(was);
        return;
    }
    // The old space stays until the session ends: a layer built on it may still be sent.
    retired_local_spaces.push_back(local_space);
    local_space = raised;
    // For the rest of the frontend this is a recentre, as of this frame.
    Immersive::OnRecentred(time);
    Vis::RecentreStats();
    Input::RequestReticleRezero();
}

void Runtime::LocateViews(XrTime time) {
    auto& xr = Xr();
    ViewPose pose;
    pose.time = time;
    XrViewLocateInfo li{XR_TYPE_VIEW_LOCATE_INFO};
    li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime = time;
    li.space = local_space;
    XrViewState vs{XR_TYPE_VIEW_STATE};
    XrView views[2]{{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
    uint32_t count = 0;
    const auto views_start = Clock::now(); // AzaharFrame hangwatch
    const bool located = XR_SUCCEEDED(xr.xrLocateViews(session, &li, &vs, 2, &count, views));
    HangWatch::Call("xrLocateViews", Ms(Clock::now() - views_start));
    if (located && count == 2) {
        for (int e = 0; e < 2; e++) {
            pose.eye[e] = views[e].pose;
            pose.fov[e] = views[e].fov;
        }
        // AzaharFrame jump: views without a valid orientation are not a view to fit a screen to.
        pose.views_valid = (vs.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) != 0;
        constexpr XrViewStateFlags kTracked =
            XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_POSITION_TRACKED_BIT;
        pose.eye_positions_tracked = (vs.viewStateFlags & kTracked) == kTracked;
    }
    XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
    if (XR_SUCCEEDED(xr.xrLocateSpace(view_space, local_space, time, &loc)) &&
        (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
        pose.head = loc.pose;
        pose.valid = true;
    }
    std::scoped_lock lock{pose_mutex};
    view_pose = pose;
}

void Runtime::NoteLoopPeriod(const LoopPhases& phases, LoopPhases& worst, XrDuration period_ns) {
    if (phases.period_ms > worst.period_ms) {
        worst = phases;
    }
    // A frame that took more than three display periods: where it went, at once (at most a few
    // lines a second; a stall shows as one long frame).
    const double period_ms = period_ns > 0 ? period_ns / 1e6 : 8.33;
    if (phases.period_ms > 3.0 * period_ms + 2.0) {
        static auto window = Clock::time_point{};
        static int in_window = 0;
        const auto now = Clock::now();
        if (now - window > std::chrono::seconds(1)) {
            window = now;
            in_window = 0;
        }
        if (in_window++ < 3) {
            LOG_WARNING(Frontend, "xr: display frame took {:.1f} ms: {}", phases.period_ms,
                        PhasesText(phases));
        }
    }
}

namespace {

// AzaharFrame bfidr: the perf line's CPU per thread (perf_line.h), read off the frame loop: a
// short thread reads /proc/self/task/*/stat, works the shares out against the last read and
// writes the line.
std::mutex g_perf_mutex;
std::map<int, PerfLine::TaskTimes> g_perf_tasks;
std::chrono::steady_clock::time_point g_perf_at{};

std::map<int, PerfLine::TaskTimes> ReadTasks() {
    std::map<int, PerfLine::TaskTimes> out;
#ifndef _WIN32 // AzaharVR
    if (DIR* d = opendir("/proc/self/task")) {
        while (dirent* e = readdir(d)) {
            const int tid = std::atoi(e->d_name);
            if (tid <= 0) {
                continue;
            }
            std::ifstream f(fmt::format("/proc/self/task/{}/stat", tid));
            std::string line;
            std::getline(f, line);
            if (auto t = PerfLine::ParseTaskStat(line)) {
                out[tid] = std::move(*t);
            }
        }
        closedir(d);
    }
#endif
    return out;
}

/// Clock ticks per second of /proc's times (unused on Windows, where there are none).
long ClockTicks() {
#ifdef _WIN32
    return 100; // AzaharVR
#else
    return sysconf(_SC_CLK_TCK);
#endif
}

} // namespace

void Runtime::PerfRead(std::optional<PerfLine::Window> window) {
    // On while a timer runs, or when the window holds its numbers (a renderer made again before
    // the old one went: the old one's destructor said off).
    const bool gpu_on = Common::StallTelemetry::Get().gpu_busy_on.load() ||
                        (window && window->emu_buffers > 0);
    try {
        std::thread([window, gpu_on] {
            std::map<int, PerfLine::TaskTimes> tasks = ReadTasks();
            const auto now = std::chrono::steady_clock::now();
            std::scoped_lock lock{g_perf_mutex};
            if (window && g_perf_at != std::chrono::steady_clock::time_point{}) {
                const double secs = std::chrono::duration<double>(now - g_perf_at).count();
                const PerfLine::CpuShares cpu =
                    PerfLine::Shares(g_perf_tasks, tasks, secs, ClockTicks());
                const auto slurp = [](const char* path) {
                    std::string text;
                    if (std::FILE* f = std::fopen(path, "r")) {
                        char chunk[4096];
                        std::size_t n;
                        while ((n = std::fread(chunk, 1, sizeof(chunk), f)) > 0) {
                            text.append(chunk, n);
                        }
                        std::fclose(f);
                    }
                    return text;
                };
                LOG_INFO(Frontend, "xr: {}{}", PerfLine::Format(*window, gpu_on, cpu),
                         PerfLine::MemoryNote(slurp("/proc/self/status"),
                                              slurp("/proc/meminfo")));
            }
            g_perf_tasks = std::move(tasks);
            g_perf_at = now;
        }).detach();
    } catch (const std::system_error&) {
        // No thread now: no line this time (never on the frame loop).
    }
}

void Runtime::LogSummary(double seconds, double wait_avg_ms, double wait_max_ms,
                         const LoopPhases& worst) {
    HangWatch::Second(); // AzaharFrame hangwatch
    const auto take = [](std::atomic<uint32_t>& a) { return a.exchange(0); };
    const uint32_t frames = take(stats.display_frames);
    uint32_t rel[kScreens], late[kScreens], unfinished[kScreens];
    for (std::size_t i = 0; i < kScreens; i++) {
        rel[i] = take(stats.releases[i]);
        late[i] = take(stats.late[i]);
        unfinished[i] = take(stats.unfinished[i]);
    }
    const uint32_t spill_shown = take(stats.spill_shown);
    const uint32_t spill_replaced = take(stats.spill_replaced);
    const uint32_t emu_waits = take(stats.emu_waits);
    const double emu_wait_ms = take(stats.emu_wait_us_max) / 1000.0;
    const uint32_t skipped = take(stats.skipped_acquires);
    const uint32_t end_errors = take(stats.end_frame_errors);
    const uint32_t eyes_mixed = take(stats.eyes_mixed); // AzaharFrame doubling
    // AzaharFrame frameblack: the FrameEnds rule (frame_ends.h).
    uint32_t unsent[kScreens];
    for (std::size_t i = 0; i < kScreens; i++) {
        unsent[i] = take(stats.unsent_releases[i]);
    }
    const uint32_t end_waits = take(stats.end_waits);
    const uint32_t end_wait_timeouts = take(stats.end_wait_timeouts);
    const std::string frame_ends = fmt::format(
        ", releases with no xrEndFrame call (any, carried or not) since the one before TL/B "
        "{}/{}, acquires that waited for one {} (ran out {}; {} {})",
        unsent[0], unsent[2], end_waits, end_wait_timeouts, kFrameEndsSwitch,
        FrameEndsName(FrameEndsFrom(Common::FrameTestSwitches::Value(kFrameEndsSwitch))));
    const uint32_t emu_frames = take(stats.emu_frames);
    const uint64_t emu_sum_us = stats.emu_frame_us_sum.exchange(0);
    const uint32_t emu_max_us = take(stats.emu_frame_us_max);
    const uint32_t window_presents = take(stats.window_presents);
    // The queue: the XR thread's longest wait for it, and the emulator's longest submit holding it.
    auto& telemetry = Common::StallTelemetry::Get();
    const double queue_wait_ms = queue_lock.TakeMaxWaitUs() / 1000.0;
    const double emu_submit_ms = telemetry.queue_submit_max_us.exchange(0) / 1000.0;
    const double emu_submit_wait_ms = telemetry.queue_submit_wait_max_us.exchange(0) / 1000.0;
    const double window_present_ms = telemetry.window_present_max_us.exchange(0) / 1000.0;
    const double alloc_ms = telemetry.device_alloc_max_us.exchange(0) / 1000.0;
    const double alloc_mib = telemetry.device_alloc_max_bytes.exchange(0) / 1048576.0;
    // AzaharFrame flash3: shaders and pipelines queued and built in this second (the boot's
    // backlog and misses in play), the backlog left, and draws left out for a pipeline still
    // being built.
    static uint64_t builds_queued_seen = 0, builds_done_seen = 0, skips_seen = 0;
    const uint64_t builds_queued = telemetry.shader_builds_queued.load(std::memory_order_relaxed);
    const uint64_t builds_done = telemetry.shader_builds_done.load(std::memory_order_relaxed);
    const uint64_t skips = telemetry.draws_skipped.load(std::memory_order_relaxed);
    const std::string builds = fmt::format(
        ", shader and pipeline builds {} queued, {} done ({} waiting), draws skipped {}",
        builds_queued - std::min(builds_queued, builds_queued_seen),
        builds_done - std::min(builds_done, builds_done_seen),
        builds_queued - std::min(builds_queued, builds_done), skips - std::min(skips, skips_seen));
    builds_queued_seen = builds_queued;
    builds_done_seen = builds_done;
    skips_seen = skips;
    // AzaharFrame projdef: the GPU's real busy time a refresh (timestamps): the renderer's command
    // buffers (the game, vk_gpu_busy.h) and the XR thread's controller and projection pass, against
    // the refresh period (SteamVR's own work is not in it).
    const uint64_t emu_ns = telemetry.gpu_busy_ns.exchange(0);
    const uint64_t emu_n = telemetry.gpu_busy_buffers.exchange(0);
    const uint64_t pass_ns = telemetry.xr_pass_gpu_ns.exchange(0);
    const uint64_t pass_n = telemetry.xr_pass_gpu_n.exchange(0);
    float gpu_busy_pct = -1.0f;
    const std::string busy = [&] {
        if (frames == 0 || (emu_n == 0 && pass_n == 0)) {
            return std::string{};
        }
        const double per = 1e6 * static_cast<double>(frames);
        const double emu_ms = static_cast<double>(emu_ns) / per;
        const double pass_ms = static_cast<double>(pass_ns) / per;
        const double period_ms = display_period_ns / 1e6;
        const double pct = period_ms > 0.0 ? 100.0 * (emu_ms + pass_ms) / period_ms : 0.0;
        if (period_ms > 0.0) {
            gpu_busy_pct = static_cast<float>(std::clamp(pct, 0.0, 100.0));
        }
        return fmt::format(", GPU busy {:.2f} ms a refresh (emulator {:.2f} in {} command buffers, "
                           "XR pass {:.2f} in {} draws; {:.0f} % of {:.2f} ms)",
                           emu_ms + pass_ms, emu_ms, emu_n, pass_ms, pass_n, pct, period_ms);
    }();
    // AzaharVR: a DS game over 1x, its own GPU work (frame_cores ds_gl), which `busy` does not
    // see: passes and what they store a game frame, its command buffers' GPU time, and how often
    // the game's own picture was left out for the eyes'. Dynamic Resolution judges by that time on
    // the standalone headsets (JudgeByDsTime).
    const uint32_t ds_gl_frames = telemetry.ds_gl_frames.exchange(0);
    const uint64_t ds_gl_ns = telemetry.ds_gl_gpu_ns.exchange(0);
    const uint64_t ds_gl_timed = telemetry.ds_gl_gpu_buffers.exchange(0);
    // Of them, drawn without the eyes' pictures and not shown (NdsDepth::SkipUnseen)
    const uint32_t ds_gl_skipped = telemetry.ds_gl_skipped.exchange(0);
    const std::string ds_gl = [&] {
        const uint32_t n = ds_gl_frames;
        const uint64_t passes = telemetry.ds_gl_passes.exchange(0);
        const uint64_t stored = telemetry.ds_gl_store_bytes.exchange(0);
        const uint64_t gpu_ns = ds_gl_ns;
        const uint64_t gpu_n = ds_gl_timed;
        const uint32_t eyes = telemetry.ds_gl_eyes_frames.exchange(0);
        const uint32_t left_out = telemetry.ds_gl_flat_left_out.exchange(0);
        if (n == 0) {
            return std::string{};
        }
        const double per = static_cast<double>(n);
        return fmt::format(
            ", DS {}x a game frame: {:.1f} passes, {:.1f} MB stored, GPU {} over {} frames, own "
            "picture's final pass left out in {} of {} frames with Layer Depth, {} left out unseen "
            "(no eyes' pictures, not shown)",
            telemetry.ds_gl_scale.load(), passes / per, stored / per / 1048576.0,
            gpu_n ? fmt::format("{:.2f} ms ({} command buffers timed)", gpu_ns / 1e6 / per, gpu_n)
                  : std::string{"not timed"},
            n, left_out, eyes, ds_gl_skipped);
    }();
    Vis::NoteXrSecond({seconds, frames, late[0], wait_max_ms, gpu_busy_pct}); // AzaharFrame vrvis
    // AzaharFrame menuux: Dynamic Resolution judges the second (the headset's frames).
    const auto gpu = VideoCore::DynamicResolution::TakeGpuSecond();
    DynamicResolution::Second dr_second{seconds,     frames,     display_period_ns / 1e6,
                                        emu_frames,  gpu.frames, gpu.avg_ms,
                                        screens_state.Live()};
    // AzaharFrame bfidr: and Black Frame Insertion's symptoms, while it flashed most of the second.
    dr_second.bfi = frames > 0 && bfi_second.flashing * 2 >= frames;
    dr_second.late_releases = std::max(late[0], late[1]);
    DynamicResolution::CountSkipped(dr_second, ds_gl_skipped); // as if they had been shown
    dr_second.late_lit = bfi_second.late_lit;
    dr_second.end_frame_max_ms = bfi_second.end_max_ms;
    dr_second.screen_factor =
        bfi_second.screen_n ? bfi_second.screen_sum / bfi_second.screen_n : 0.0;
    dr_second.bfi_asked = frames > 0 && bfi_second.asked * 2 >= frames;
    // AzaharFrame frameblack: the XR side (DynamicResolution::XrRules): the projection screens'
    // refreshes drawn and shown again, the emulator's GPU time a game frame (AZAHARFRAME_GPU_BUSY=1
    // only) and the pass's a draw.
    dr_second.xr_draws = telemetry.xr_pass_draws.exchange(0);
    dr_second.xr_repeats = telemetry.xr_pass_repeats.exchange(0);
    dr_second.emu_gpu_ms =
        emu_n > 0 && emu_frames > 0 ? static_cast<double>(emu_ns) / 1e6 / emu_frames : 0.0;
    dr_second.xr_pass_ms = pass_n > 0 ? static_cast<double>(pass_ns) / 1e6 / pass_n : 0.0;
    // A game that stays slow (DynamicResolution::SlowRules).
    dr_second.gpu_load =
        seconds > 0.0 && emu_n > 0 ? static_cast<double>(emu_ns + pass_ns) / 1e9 / seconds : 0.0;
    const double speed_limit = Settings::GetFrameLimit();
    dr_second.speed = speed_limit > 0.0 ? std::min(speed_limit / 100.0, 1.0) : 1.0;
    // AzaharFrame kiuhs3a: its floor (g_run is Kid Icarus's, as its last run had it).
    dr_second.sixty_fps = FileSys::Kiu60::BuildFor(GameTitleId()) != nullptr &&
                          FileSys::Kiu60::g_run.load(std::memory_order_relaxed) ==
                              FileSys::Kiu60::Run::At60;
    if constexpr (DynamicResolution::kFastSteps) { // standalone headsets
        const auto kind = GetCoreCapabilities().kind;
        dr_second.n3ds = kind == Common::AltCore::CoreKind::N3DS;
        dr_second.ds =
            kind == Common::AltCore::CoreKind::NDS || kind == Common::AltCore::CoreKind::DSi;
        dr_second.depth = dr_second.ds && Settings::values.ds_layer_depth.GetValue() > 0;
        DynamicResolution::JudgeByDsTime(dr_second, ds_gl_frames, ds_gl_timed, ds_gl_ns,
                                         ds_gl_skipped);
    }
    // AzaharFrame bfidr: the perf line's window, from the values taken above.
    const bool flashed = dr_second.bfi;
    const uint32_t late_lit = bfi_second.late_lit;
    bfi_second = {};
    // AzaharVR: Optimize's seconds (optimize_probe.h). The GPU timer it turns on stays out of
    // Dynamic Resolution's judging: it sees the emulator's GPU time only where it would anyway.
    {
        namespace VDR = VideoCore::DynamicResolution;
        Optimize::Sample os;
        os.seconds = seconds;
        os.display_frames = frames;
        os.period_ms = dr_second.period_ms;
        os.emu_frames = dr_second.emu_frames; // with those left out unseen, as late_releases
        os.emu_gpu_ms = dr_second.emu_gpu_ms;
        os.xr_pass_ms = dr_second.xr_pass_ms;
        os.xr_draws = dr_second.xr_draws;
        os.xr_repeats = dr_second.xr_repeats;
        os.late_releases = dr_second.late_releases;
        os.live = dr_second.live;
        const uint32_t base = VDR::g_base.load(std::memory_order_relaxed);
        os.factor = base > 0 ? std::max(1, static_cast<int>(base) - DynamicResolution::Drop()) : 0;
        static uint32_t live_seconds = 0; // AZAHARFRAME_TEST_OPTIMIZE_AT=<seconds of play>
        static const char* const test_at = std::getenv("AZAHARFRAME_TEST_OPTIMIZE_AT");
        if (os.live && emu_frames > 0 && test_at != nullptr &&
            ++live_seconds == static_cast<uint32_t>(std::atoi(test_at))) {
            LOG_INFO(Frontend, "optimize: started by AZAHARFRAME_TEST_OPTIMIZE_AT");
            Optimize::Ask();
        }
        Optimize::NoteSecond(
            os, GameTitleId(), static_cast<int>(VideoCore::Immersive::AdjustResolution(4)) - 4,
            static_cast<int>(VideoCore::XrLayerLimit::MostTopScale(
                VideoCore::XrLayerLimit::g_packed.load(std::memory_order_relaxed))));
        static const VDR::GpuBusySwitch busy_switch =
            VDR::GpuBusySwitchFrom(std::getenv("AZAHARFRAME_GPU_BUSY"));
        const bool timer_anyway =
            VDR::GpuBusyJudged(busy_switch, VDR::g_on.load(std::memory_order_relaxed)) ||
            (busy_switch == VDR::GpuBusySwitch::Unset && Settings::values.vr_show_stats.GetValue());
        if (!timer_anyway) {
            dr_second.emu_gpu_ms = 0.0;
        }
    }
    if (GetCoreCapabilities().has_dynamic_resolution) {
        DynamicResolution::NoteSecond(dr_second);
    } else if (DynamicResolution::Drop() != 0) {
        DynamicResolution::Reset();
    }
    if (screens_state.Live()) {
        PerfLine::Window& w = perf_window;
        w.seconds += seconds;
        w.display_frames += frames;
        w.game_frames += emu_frames;
        w.emu_gpu_ns += emu_ns;
        w.emu_buffers += emu_n;
        w.pass_gpu_ns += pass_ns;
        w.pass_draws += pass_n;
        w.late_releases += dr_second.late_releases;
        w.late_lit += late_lit;
        w.end_frame_max_ms = std::max(w.end_frame_max_ms, dr_second.end_frame_max_ms);
        w.bfi_seconds += flashed ? 1 : 0;
        const uint32_t base = VideoCore::DynamicResolution::g_base.load(std::memory_order_relaxed);
        const int drop = DynamicResolution::Drop();
        w.factor = base > 0 ? std::max(1, static_cast<int>(base) - drop) : 0;
        w.screen_factor = static_cast<int>(dr_second.screen_factor);
        const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   Clock::now().time_since_epoch())
                                   .count();
        // The first second only reads the threads' times (the start of the CPU shares); a line
        // every ChangeGate::kSummaryMs after.
        const auto say = perf_gate.Update(now_ms, false);
        if (say == Common::FrameLog::ChangeGate::Say::First) {
            PerfRead(std::nullopt);
            w = {};
        } else if (say == Common::FrameLog::ChangeGate::Say::Summary) {
            // AzaharFrame bfikit: the game's new pictures against its swaps over the window.
            const VideoCore::Immersive::ContentCounts c = VideoCore::Immersive::TakeContentCounts();
            w.swaps = c.swaps;
            w.swaps_uncopied = c.uncopied;
            w.swaps_uncopied_alt = c.uncopied_alt;
            w.swaps_read = c.read;
            w.swaps_same = c.same;
            w.swaps_same_alt = c.same_alt;
            w.swaps_scene_same = c.scene_same;
            w.swaps_scene_same_alt = c.scene_same_alt;
            PerfRead(w);
            w = {};
            // AzaharVR: how the draws got their depth (video_core/draw_savings.h)
            LOG_INFO(Frontend, "xr: perf draws: {}; without colour {}",
                     VideoCore::DrawSavings::Line(VideoCore::DrawSavings::TakeDepthDraws()),
                     VideoCore::DrawSavings::g_colorless_draws.exchange(0));
        }
        if (say == Common::FrameLog::ChangeGate::Say::First) {
            VideoCore::Immersive::TakeContentCounts(); // bfikit: the window starts here
            VideoCore::DrawSavings::TakeDepthDraws();
            VideoCore::DrawSavings::g_colorless_draws.store(0);
        }
    } else {
        perf_gate.Reset(); // no game on view: the next line starts afresh
        perf_window = {};
    }
    stats.window_us_sum.exchange(0);
    take(stats.window_us_max);
    // AzaharFrame ui2: and what Dynamic Resolution judged it by, every second (the logs of report
    // 14 had it only on a step).
    const std::string emu =
        (emu_frames ? fmt::format("emu frame {:.1f} ms avg ({:.1f} max)",
                                  emu_sum_us / 1000.0 / emu_frames, emu_max_us / 1000.0)
                    : std::string{"emu frame -"}) +
        fmt::format(", GPU behind {:.1f} ms avg ({:.1f} max) over {} frames, resolution -{}",
                    gpu.avg_ms, gpu.max_ms, gpu.frames, DynamicResolution::Drop());
    LOG_INFO(Frontend,
             "xr: {:.1f}s display {} frames, waitFrame period {:.2f} ms (max {:.2f}), releases "
             "TL/TR/B {}/{}/{}, late {}/{}/{} (copied in {}, replaced {}), emu waited on XR {} (max "
             "{:.2f} ms), before GPU done {}/{}/{}, acquire timeouts {}, "
             "endFrame errors {}, state {}, screens {}, {}, window presents {}, XR queue lock wait "
             "max {:.2f} ms, emu submit max {:.2f} ms (lock wait {:.2f}), window present max "
             "{:.2f} ms, vkAllocateMemory max {:.1f} ms (largest {:.0f} MiB), slowest frame "
             "{:.1f} ms ({}), eyes from different game frames {}{}",
             seconds, frames, wait_avg_ms, wait_max_ms, rel[0], rel[1], rel[2], late[0], late[1],
             late[2], spill_shown, spill_replaced, emu_waits, emu_wait_ms,
             unfinished[0], unfinished[1], unfinished[2], skipped, end_errors,
             StateName(state.load()), screens_state.Live() ? "live" : "off", emu, window_presents,
             queue_wait_ms, emu_submit_ms, emu_submit_wait_ms, window_present_ms, alloc_ms, alloc_mib,
             worst.period_ms,
             PhasesText(worst), eyes_mixed, frame_ends + builds + busy + ds_gl);
}

void Runtime::LogFlatSummary(double seconds) {
    const auto take = [](std::atomic<uint32_t>& a) { return a.exchange(0); };
    if (DynamicResolution::Drop() != 0) { // AzaharFrame menuux: flat draws at the setting
        DynamicResolution::Reset();
    }
    const uint32_t presents = take(stats.window_presents);
    const uint64_t us_sum = stats.window_us_sum.exchange(0);
    const uint32_t us_max = take(stats.window_us_max);
    // AzaharFrame flat: what reaches the program from the gamepad, and whether input_common's
    // SDL thread still pumps SDL's events (no pumps: no controller state changes at all).
    static uint64_t last_pumps = 0;
    const uint64_t pumps = InputCommon::GetSDLPumpCount();
    const uint64_t pumped = pumps - std::exchange(last_pumps, pumps);
    LOG_INFO(Frontend,
             "xr: flat {:.1f}s, window presents {} ({:.2f} ms avg, {:.2f} max on the emu thread), "
             "screens {}, {}, SDL pumped {} times{}",
             seconds, presents, presents ? us_sum / 1000.0 / presents : 0.0, us_max / 1000.0,
             screens_state.Live() ? "live" : "off",
             ui ? ui->TakeFlatInputSummary() : std::string{"no input"}, pumped,
             lost ? ", OpenXR gone" : "");
}

// Flat: no session. The gamepad (FlatFrame) about 120 times a second, a line a second.
void Runtime::FlatStep(double& log_seconds) {
    constexpr auto kPeriod = std::chrono::milliseconds(8);
    const auto now = Clock::now();
    Watchdog::FlatTick(); // AzaharFrame flatfix: a loop that stops here for 3 s is logged
    if (ui) {
        ui->FlatFrame(std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch())
                          .count());
    }
    log_seconds += std::chrono::duration<double>(kPeriod).count();
    if (log_seconds >= 1.0) {
        Watchdog::FlatPhase("the flat summary line");
        LogFlatSummary(log_seconds);
        log_seconds = 0.0;
    }
    Watchdog::FlatPhase("the sleep between Flat passes");
    std::this_thread::sleep_for(kPeriod);
}

void Runtime::FrameLoop() {
    HangWatch::Start(); // AzaharFrame hangwatch (AZAHARFRAME_HANG_EVENTS only)
    Common::SetCurrentThreadName("FrameXR");
    QueueLock::MarkXrThread();
    auto& xr = Xr();
    auto last_log = Clock::now();
    auto last_wait = Clock::time_point{};
    double wait_sum_ms = 0.0, wait_max_ms = 0.0;
    uint32_t wait_count = 0;
    // Where the time between two xrWaitFrame returns went: `phases` fills during a frame,
    // `worst` keeps the slowest period of the second for the summary line.
    LoopPhases phases, worst;
    auto loop_top = Clock::now();
    bool exit_requested = false;
    auto exit_deadline = Clock::time_point::max();
    double flat_seconds = 0.0;
    XrTime follow_time = 0; // Lock to Head: the last display time
    std::vector<ScreenOrQuadLayer> quad_layers; // AzaharFrame curve: the screens may be cylinders
    std::vector<Input::PanelQuad> toast_screens; // AzaharFrame kiu2: the screens, for the toast
    std::vector<Quad> ui_quads;
    std::vector<const XrCompositionLayerBaseHeader*> layer_ptrs;
    std::vector<Quad> top_quads; // AzaharFrame vrvis: over the controller models
    // AzaharFrame ctrlfront: the screens and panels under the models, for the next picture of
    // them (vis/model_plane.h).
    std::vector<Vis::Occluder> occluders;
    // AzaharFrame flash: every quad after the screens keeps its position in the list
    // (layer_slots.h), absent ones collapsed in place, so SteamVR never gives an overlay another
    // quad's texture.
    LayerSlots::Map<SlotQuad> layer_slots;
    std::vector<LayerSlots::Map<SlotQuad>::Out> slot_out;
    uint64_t slots_logged_added = 0, slots_logged_dropped = 0, slots_logged_resets = 0;
    // flash2: the most layers a frame carried (and its screens' layers) in the last second, and
    // the most logged for the list now in use.
    std::size_t layers_most = 0, layers_most_screens = 0, layers_logged_most = 0;
    // AzaharFrame flash: Motion Clarity (motion_clarity.h): the settings (fixa: the Full modes'
    // vr_motion_clarity_immersive, the Off and Wide modes' vr_motion_clarity_normal) with
    // AZAHARFRAME_XR_SINGLE_FLASH as their override, AZAHARFRAME_XR_FLASH_SLOW for slow games and
    // AZAHARFRAME_XR_FLASH_BACKING for an A/B of the backing, all live (test_switches.h).
    MotionClarity::Scheduler clarity;
    MotionClarity::Log clarity_log;
    MotionClarity::RateGate clarity_rate; // AzaharFrame bfidr: only at 120 Hz, said once
    std::optional<bool> clarity_override;
    bool flash_backing = true;
    MotionClarity::ContentKey clarity_key = MotionClarity::ContentKey::Swap; // bfikit
    const auto read_clarity_switches = [&] {
        clarity_override = MotionClarity::OverrideFrom(
            Common::FrameTestSwitches::Value("AZAHARFRAME_XR_SINGLE_FLASH"));
        clarity.SetSlow(
            MotionClarity::SlowFrom(Common::FrameTestSwitches::Value("AZAHARFRAME_XR_FLASH_SLOW")));
        flash_backing = TestSwitches::BackingFrom(
            Common::FrameTestSwitches::Value("AZAHARFRAME_XR_FLASH_BACKING"));
        // AzaharFrame bfikit: a new picture by the game's uniforms, not by its swaps (the A/B).
        const MotionClarity::ContentKey key = MotionClarity::ContentKeyFrom(
            Common::FrameTestSwitches::Value("AZAHARFRAME_XR_FLASH_BY_CONTENT"));
        if (key != clarity_key) {
            clarity_key = key;
            LOG_INFO(Frontend, "xr: Motion Clarity: {} (AZAHARFRAME_XR_FLASH_BY_CONTENT)",
                     MotionClarity::ContentKeyName(key));
        }
    };
    read_clarity_switches();
    // fixa: Match Bottom Screen Brightness (vr_motion_clarity_match_bottom): the bottom screen
    // dimmed while the top one flashes (MotionClarity::BottomDim), by its layer's colour scale
    // (the struct chained to its layers; it is only read, so one serves both) when the runtime
    // has XR_KHR_composition_layer_color_scale_bias, else by the shader that draws its pictures
    // (shader_dim_bottom, XrScreenSink::ScreenDim). The method is logged at each session's start,
    // the dim when it changes.
    const MotionClarity::DimMethod dim_method = MotionClarity::DimMethodFor(
        HasExtension(XR_KHR_COMPOSITION_LAYER_COLOR_SCALE_BIAS_EXTENSION_NAME));
    XrCompositionLayerColorScaleBiasKHR bottom_scale{XR_TYPE_COMPOSITION_LAYER_COLOR_SCALE_BIAS_KHR};
    bottom_scale.colorScale = {1.0f, 1.0f, 1.0f, 1.0f};
    bottom_scale.colorBias = {0.0f, 0.0f, 0.0f, 0.0f};
#ifdef XR_FB_composition_layer_settings
    const bool has_meta_sr = HasExtension(XR_FB_COMPOSITION_LAYER_SETTINGS_EXTENSION_NAME);
    if (has_meta_sr) {
        LOG_INFO(Frontend, "xr: Meta Quest Super Resolution (XR_FB_composition_layer_settings) available");
    }
    XrCompositionLayerSettingsFB mqsr_settings{XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB};
    XrCompositionLayerSettingsFB mqsr_bottom_settings{XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB};
    mqsr_bottom_settings.next = &bottom_scale;
    u32 mqsr_logged = 0;
#endif
    float bottom_dim = 1.0f;
    int32_t bottom_dim_logged = 0;
    XrSession dim_session_logged = XR_NULL_HANDLE;
    GazeDimmer gaze_dimmer;
    // fixa: room for the backing under the runtime's limit (BackingRoom), from the last frame's
    // present slots and projection layer.
    MotionClarity::BackingRoom backing_room;
    uint32_t backing_room_logged = 0;
    std::size_t slots_present_last = 0;
    bool projection_last = false;
    // AzaharFrame projscreen: the top screen drawn into the projection layer, not sent as a quad
    // (vis/proj_screen.h). projdef: the default in the Full modes with Motion Clarity off
    // (vis/proj_path.h); AZAHARFRAME_XR_SCREENS_IN_PROJECTION (live) forces it on (1) or off (0)
    // for an A/B; AZAHARFRAME_XR_PROJ_SCALE (live) sizes the pass.
    const auto read_proj = [] {
        return Vis::ProjForcedFrom(
            Common::FrameTestSwitches::Value(Vis::kScreensInProjectionSwitch));
    };
    std::optional<bool> proj_forced = read_proj();
    float test_proj_scale =
        Vis::ProjScaleFrom(Common::FrameTestSwitches::Value(Vis::kProjScaleSwitch));
    if (proj_forced) {
        LOG_INFO(Frontend, "xr: projection screens forced {} at start (scale {:.2f})",
                 *proj_forced ? "on" : "off", test_proj_scale);
    }
    Vis::PathChoice proj_choice; // AzaharFrame projdef
    Vis::SayOnChange<std::pair<bool, bool>> diorama_said; ///< set, and with layers
    bool frame_gen_game_on = false;        ///< a game ran at the last frame (look for the DLL again)
    Vis::SayOnChange<bool> frame_gen_said; ///< AzaharVR: a stored mode where it isn't offered
    Vis::ProjScreens proj;
    // The top screen's quads, sent instead while the projection layer has no image with it yet.
    struct TopFallback {
        ScreenOrQuadLayer layer;
        uint64_t serial;
    };
    std::vector<TopFallback> proj_fallback;
    // AzaharFrame integ9: the test-switch file read again when it changed (once a second, after
    // xrEndFrame): the live switches applied, each change logged and shown in a toast.
    const auto poll_test_switches = [&] {
        const std::vector<Common::FrameTestSwitches::Change> changes =
            Common::FrameTestSwitches::Live().Poll();
        if (changes.empty()) {
            return;
        }
        bool immersive = false;
        for (const Common::FrameTestSwitches::Change& c : changes) {
            LOG_INFO(Frontend, "xr: {}", TestSwitches::LogLine(c));
            if (c.env_wins || TestSwitches::ApplyFor(c.name) != TestSwitches::Apply::Live) {
                continue;
            }
            if (c.name == "AZAHARFRAME_XR_SINGLE_FLASH" || c.name == "AZAHARFRAME_XR_FLASH_SLOW" ||
                c.name == "AZAHARFRAME_XR_FLASH_BACKING" ||
                c.name == "AZAHARFRAME_XR_FLASH_BY_CONTENT") { // bfikit
                read_clarity_switches(); // AzaharFrame flash
            } else if (c.name == Vis::kScreensInProjectionSwitch ||
                       c.name == Vis::kProjScaleSwitch) { // AzaharFrame projscreen
                proj_forced = read_proj();
                test_proj_scale =
                    Vis::ProjScaleFrom(Common::FrameTestSwitches::Value(Vis::kProjScaleSwitch));
                LOG_INFO(Frontend, "xr: projection screens {} (scale {:.2f})",
                         proj_forced ? (*proj_forced ? "forced on" : "forced off")
                                     : "by the settings",
                         test_proj_scale);
            } else if (c.name == Vis::kProjMarksSwitch || c.name == Vis::kProjAlsoQuadsSwitch ||
                       c.name == Vis::kProjFilterSwitch) { // projdef: the filter too
                // read by the pass every frame
            } else if (c.name == "AZAHARFRAME_XR_IMAGE_LAG") {
                UpdateImageLag("test switch changed"); // AzaharFrame imglag
            } else if (c.name == "AZAHARFRAME_XR_REFRESH_RATE") {
                RequestRefreshRate();
            } else {
                immersive = true;
            }
        }
        if (immersive) {
            Immersive::ReloadTestSwitches();
        }
        const std::string toast = TestSwitches::ToastText(changes);
        if (!toast.empty()) {
            hud.ShowToastText(toast, ToastTime::Long);
        }
    };

    while (true) {
        loop_top = Clock::now();
        Watchdog::Beat("events");
        loop_phase = "xrPollEvent";
        if (instance && !lost && !PollEvents()) { // AzaharFrame flat2: no instance while flat
            // AzaharFrame flat: the runtime is gone (SteamVR quit or crashed). This loop used to
            // end here, which left the game holding whatever the controllers held last, flat
            // with no input at all and no way back. Now any session ends, the game gets nothing
            // held, and the loop carries on flat (the gamepad), with VR refused from here on.
            LOG_ERROR(Frontend, "xr: the OpenXR runtime is gone; flat from now on");
            want_vr = false;
            if (session) {
                exit_requested = false;
                DestroySession();
                flat_seconds = 0.0;
                if (ui) {
                    ui->NotifyVr(false);
                }
            }
            if (instance_sessions.EndInstanceAfterSession()) {
                DestroyXrInstance(); // AzaharFrame flat2: VR may ask for a new one later
            }
        }

        // ---- Flat: no session ----
        if (!session) {
            Watchdog::Idle();
            if (stop) {
                Watchdog::FlatEnd(); // AzaharFrame flatfix
                break;
            }
            if (want_vr) {
                Watchdog::FlatEnd(); // AzaharFrame flatfix: making a session may take a while
                LOG_INFO(Frontend, "xr: VR again: making a session");
                // AzaharFrame flat2: on a new XR instance (instance_policy.h).
                loop_phase = "a new XR instance and session";
                const bool made = RenewInstance() && CreateSession();
                if (!made) {
                    LOG_ERROR(Frontend, "xr: no session, staying flat");
                    want_vr = false;
                    if (instance_sessions.EndInstanceAfterSession()) {
                        DestroyXrInstance();
                    }
                }
                if (ui) {
                    ui->NotifyVr(made);
                }
                last_wait = Clock::time_point{};
                last_log = Clock::now();
                continue;
            }
            loop_phase = "flat";
            FlatStep(flat_seconds);
            continue;
        }

        // ---- Ending the session: shutdown, or flat asked for ----
        const bool end_wanted = stop || !want_vr;
        if (end_wanted && !exit_requested) {
            // Let the runtime take the session through STOPPING (xrEndSession) and EXITING, so
            // it ends cleanly. From here the renderer starts no new swapchain image.
            exit_requested = true;
            detaching = true;
            exit_deadline = Clock::now() + std::chrono::seconds(3);
            LOG_INFO(Frontend, "xr: ending the session ({})", stop ? "shutdown" : "flat");
            if (running) {
                const XrResult r = xr.xrRequestExitSession(session);
                LOG_INFO(Frontend, "xr: xrRequestExitSession: {}", ResultName(r));
                if (XR_FAILED(r)) {
                    exit_deadline = Clock::now(); // destroy it right away
                }
            } else {
                exit_deadline = Clock::now(); // not begun (idle): nothing to end first
            }
        }
        const bool timed_out = exit_requested && Clock::now() >= exit_deadline;
        if (session_ended || timed_out) {
            if (timed_out && !session_ended && running) {
                LOG_WARNING(Frontend, "xr: the runtime did not end the session in time");
            }
            const bool asked = exit_requested;
            exit_requested = false;
            exit_deadline = Clock::time_point::max();
            loop_phase = "destroying the session";
            Watchdog::Beat("destroying the session"); // AzaharVR stallwatch: not "events"
            DestroySession();
            if (stop) {
                break;
            }
            if (instance_sessions.EndInstanceAfterSession()) {
                // AzaharFrame flat2: the instance goes with its session; VR again makes a new one,
                // whose first session SteamVR gives the controllers to.
                loop_phase = "destroying the XR instance";
                Watchdog::Beat("destroying the XR instance"); // AzaharVR stallwatch
                DestroyXrInstance();
            }
            if (!asked) {
                // SteamVR ended it (quit from its dashboard, the headset gone): carry on flat.
                LOG_WARNING(Frontend, "xr: the runtime ended the session; flat now");
                HangWatch::Event("lost"); // AzaharFrame hangwatch
                want_vr = false;
            }
            flat_seconds = 0.0;
            if (ui) {
                ui->NotifyVr(false);
            }
            continue;
        }
        if (!running) {
            sent_serial = 0; // AzaharFrame imglag: nothing of ours in the pipeline meanwhile
            last_display_time = 0;
            last_wait = Clock::time_point{}; // the time not running is not a frame's period
            Watchdog::Idle();
            loop_phase = "waiting for the session to run or end";
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        loop_phase = "VR frames";

        XrFrameState fs{XR_TYPE_FRAME_STATE};
        const auto wait_start = Clock::now();
        phases.poll_ms = Ms(wait_start - loop_top);
        Watchdog::Beat("xrWaitFrame");
        XrResult r = xr.xrWaitFrame(session, nullptr, &fs);
        if (XR_FAILED(r)) {
            LOG_ERROR(Frontend, "xr: xrWaitFrame: {}", ResultName(r));
            NoEndFrame(); // AzaharFrame imglag
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        // AzaharFrame imglag: refreshes the loop missed (the compositor showed the last frame's
        // layers again: its image with the pose meant for the picture before it).
        missed_refreshes += ImageLag::MissedRefreshes(last_display_time, fs.predictedDisplayTime,
                                                      fs.predictedDisplayPeriod);
        last_display_time = fs.predictedDisplayTime;
        const auto now = Clock::now();
        phases.wait_ms = Ms(now - wait_start);
        HangWatch::Call("xrWaitFrame", phases.wait_ms); // AzaharFrame hangwatch
        if (last_wait != Clock::time_point{}) {
            const double ms = Ms(now - last_wait);
            wait_sum_ms += ms;
            wait_max_ms = std::max(wait_max_ms, ms);
            wait_count++;
            phases.period_ms = ms;
            NoteLoopPeriod(phases, worst, fs.predictedDisplayPeriod);
        }
        last_wait = now;
        phases = {};
        {
            const double refresh_dt = fs.predictedDisplayPeriod > 0
                                          ? static_cast<double>(fs.predictedDisplayPeriod) * 1e-9
                                          : 0.011;
            const bool bfi_on = Settings::values.vr_motion_clarity_normal.GetValue() ||
                                Settings::values.vr_motion_clarity_immersive.GetValue();
            FollowRefreshRate(screens_state.Live(), bfi_on, refresh_dt); // AzaharVR
        }
        display_period_ns = fs.predictedDisplayPeriod; // AzaharFrame menuux
        // AzaharFrame bfidr: the display's rate for Black Frame Insertion's rows ("Needs 120 Hz").
        Common::StallTelemetry::Get().display_period_ns.store(fs.predictedDisplayPeriod,
                                                             std::memory_order_relaxed);

        auto mark = Clock::now();
        Watchdog::Beat("xrBeginFrame (with the queue lock)");
        r = queue_lock.With([&] { return xr.xrBeginFrame(session, nullptr); });
        phases.begin_lock_ms = QueueLock::LastWaitUs() / 1000.0;
        phases.begin_ms = Ms(Clock::now() - mark) - phases.begin_lock_ms;
        if (XR_FAILED(r)) {
            LOG_ERROR(Frontend, "xr: xrBeginFrame: {}", ResultName(r));
            NoEndFrame(); // AzaharFrame imglag
            continue;
        }
        mark = Clock::now();
        Watchdog::Beat("frame work (views, callbacks, controls, panels)");

        LevelLocalSpace(fs.predictedDisplayTime); // AzaharVR pcfloor
        LocateViews(fs.predictedDisplayTime);
        {
            const ViewPose view = LatestViewPose();
            const double dt_s = follow_time ? (fs.predictedDisplayTime - follow_time) * 1e-9 : 0.0;
            follow_time = fs.predictedDisplayTime;
            head_follow.Update(Settings::values.vr_lock_to_head.GetValue(),
                               view.valid, PoseOf(view.head),
                               static_cast<float>(std::clamp(dt_s, 0.0, 1.0)),
                               Settings::values.vr_lock_to_head_smoothing.GetValue());
        }
        phases.views_ms = Ms(Clock::now() - mark); // AzaharVR xreblue

        FrameInfo info{instance,
                       session,
                       local_space,
                       view_space,
                       fs.predictedDisplayTime,
                       fs.predictedDisplayPeriod,
                       state.load(),
                       fs.shouldRender == XR_TRUE,
                       screens_state.Live(),
                       screens_state.GameOn()};
        const Common::AltCore::Capabilities core_caps = GetCoreCapabilities();
        const bool top_is_stereo = top_stereo.load(std::memory_order_relaxed);
        const bool packed_now = packed_top && top_is_stereo;
        // AzaharFrame fixes7: Screen Shape: Automatic, before the callbacks read the shape.
        if (core_caps.kind == Common::AltCore::CoreKind::N3DS) {
            AutoShape::Frame(info.screens_live,
                             Settings::values.vr_top_aspect.GetValue() == AutoShape::kAutomatic);
        }
        {
            std::vector<FrameCallback> callbacks;
            {
                std::scoped_lock lock{callbacks_mutex};
                for (auto& [id, cb] : frame_callbacks) {
                    callbacks.push_back(cb);
                }
            }
            const auto cb_mark = Clock::now(); // AzaharVR xreblue
            for (auto& cb : callbacks) {
                cb(info);
            }
            phases.callbacks_ms = Ms(Clock::now() - cb_mark);
        }
        ui_quads.clear();
        // AzaharFrame projdef: the top screen's path from the settings (vis/proj_path.h), after the
        // callbacks (Immersive's state for this frame), before the panels and the models' pass.
        bool want_proj = false;
        const bool diorama_on =
            Common::Diorama::Get().IsDioramaActive() && Common::Diorama::Get().mailbox.HasFrame();
        // AzaharVR: Frame Generation takes the projection path only while it can run (no
        // Lossless.dll or an unsupported GPU keeps the screens' own path). Turned off, its state
        // goes back to Off, so turning it on again looks for the DLL again. Where it isn't
        // offered (the standalone headsets, frame_gen_logic.h) a stored mode is Off.
        const uint32_t frame_gen_stored = Settings::values.vr_frame_gen.GetValue();
        const bool frame_gen_setting =
            Vis::FrameGenModeIn(frame_gen_stored, Vis::FrameGenOfferedHere()) != 0;
        const bool frame_gen_ignored = frame_gen_stored != 0 && !frame_gen_setting;
        if (frame_gen_said.Take(frame_gen_ignored) && frame_gen_ignored) {
            LOG_INFO(Frontend, "xr: lsfg: Frame Generation is set ({}) but not offered on this "
                     "headset ({}=1 offers it): off", frame_gen_stored,
                     Vis::kFrameGenStandaloneSwitch);
        }
        // Another game: a Lossless.dll put there since is found (a missing one ends the looking)
        const bool game_on_now = screens_state.GameOn();
        if (game_on_now && !frame_gen_game_on &&
            Vis::GetFrameGenState() == Vis::FrameGenState::MissingDll) {
            Vis::RequestFrameGenRecheck();
        }
        frame_gen_game_on = game_on_now;
        const Vis::FrameGenState fg_state = Vis::GetFrameGenState();
        if (!frame_gen_setting && fg_state != Vis::FrameGenState::Off) {
            Vis::SetFrameGenState(Vis::FrameGenState::Off);
        }
        const bool frame_gen_on = frame_gen_setting &&
                                  fg_state != Vis::FrameGenState::MissingDll &&
                                  fg_state != Vis::FrameGenState::UnsupportedGpu;
        {
            const Immersive::PathState ps = Immersive::ScreensPathState();
            Vis::PathInputs pin;
            pin.forced = proj_forced;
            pin.game_on_view = (ps.game_on_view && core_caps.has_immersive_modes) || diorama_on ||
                               (frame_gen_on && screens_state.Live());
            pin.full_mode = ps.full_mode && core_caps.has_immersive_modes;
            pin.diorama = diorama_on;
            pin.frame_gen = frame_gen_on;
            // AzaharVR: a 3D picture where the runtime shows each eye's quad to both eyes.
            pin.no_eye_quads = top_is_stereo && quads_ignore_eye && screens_state.Live();
            pin.game_on_view = pin.game_on_view || pin.no_eye_quads;
            // AZAHARFRAME_XR_SINGLE_FLASH (Motion Clarity's override) counts as the setting.
            // fixa: the Full modes' own Motion Clarity, read alone.
            pin.clarity = clarity_override.value_or(
                pin.full_mode ? Settings::values.vr_motion_clarity_immersive.GetValue()
                              : Settings::values.vr_motion_clarity_normal.GetValue());
            pin.in_projection = Settings::values.vr_screens_in_projection.GetValue();
            pin.now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                             Clock::now().time_since_epoch())
                             .count();
            want_proj = proj_choice.Next(pin);
            if (proj_choice.TakeChanged()) {
                LOG_INFO(Frontend, "xr: top screen path: {} ({})",
                         want_proj ? "the projection layer" : "quads",
                         Vis::PathWhyText(proj_choice.Why()));
            }
            // AzaharVR: the Diorama's setting and whether the game's core gives it layers (the
            // models' pass logs what it draws, controller_models.cpp).
            const bool diorama_set = Common::Diorama::Get().IsDioramaActive() &&
                                     core_caps.kind != Common::AltCore::CoreKind::N3DS;
            if (diorama_said.Take({diorama_set, diorama_set && diorama_on})) {
                LOG_INFO(Frontend,
                         "xr: 3D Diorama: {} (the core {} layers, Internal Resolution {}x)",
                         !diorama_set ? "off"
                         : diorama_on ? "on, with the game's layers"
                                      : "on, no layers from the game yet: the picture is flat",
                         core_caps.layer_depth ? "can give" : "gives no",
                         Settings::RunningGraphics().resolution_factor.GetValue());
            }
        }
        if (ui) {
            ui->SetScreensInProjection(
                want_proj,
                Vis::ProjScaleFor(test_proj_scale, diorama_on,
                                  Settings::RunningGraphics().resolution_factor.GetValue(),
                                  Common::FrameProduct::kQuest),
                proj_choice.ChosenFor() == Vis::PathWhy::Diorama,
                proj_choice.ChosenFor() == Vis::PathWhy::FrameGen);
            ui->Frame(*this, info, ui_quads);
            phases.ui_input_ms = ui->split_ms[0]; // AzaharVR xreblue
            phases.ui_screens_ms = ui->split_ms[1];
            phases.ui_visuals_ms = ui->split_ms[2];
        }

        // Layers. screens_mutex keeps the swapchains alive through xrEndFrame.
        phases.frame_ms = Ms(Clock::now() - mark);
        mark = Clock::now();
        Watchdog::Beat("the screens lock");
        std::scoped_lock screens_lock{screens_mutex};
        DropOldScreens(false); // AzaharFrame flash3: a replaced swapchain kept until the new one shows
        pacing.NoteLatchTime(); // AzaharFrame pacing: releases from now on are for the next frame
        phases.screens_lock_ms = Ms(Clock::now() - mark);
        mark = Clock::now();
        Watchdog::Beat("layers");
        quad_layers.clear();
        toast_screens.clear();
        occluders.clear();
#ifdef XR_FB_composition_layer_settings
        const u32 mqsr_mode =
            has_meta_sr ? Settings::values.vr_meta_super_resolution.GetValue() : 0u;
        const bool mqsr_active = mqsr_mode > 0u;
        if (mqsr_active) {
            const XrCompositionLayerSettingsFlagsFB flags =
                mqsr_mode >= 2u
                    ? (XR_COMPOSITION_LAYER_SETTINGS_QUALITY_SUPER_SAMPLING_BIT_FB |
                       XR_COMPOSITION_LAYER_SETTINGS_QUALITY_SHARPENING_BIT_FB)
                    : (XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SUPER_SAMPLING_BIT_FB |
                       XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SHARPENING_BIT_FB);
            mqsr_settings.layerFlags = flags;
            mqsr_bottom_settings.layerFlags = flags;
        }
        if (mqsr_mode != mqsr_logged) {
            mqsr_logged = mqsr_mode;
            LOG_INFO(Frontend, "xr: Meta Quest Super Resolution = {}",
                     mqsr_mode == 0u ? "Off" : mqsr_mode == 1u ? "Normal" : "Quality");
        }
#endif
        // AzaharFrame ctrlfront: a layer that hides the parts of a controller behind it, in LOCAL
        // space (a VIEW one placed with this frame's head); `always`: wherever they are (a
        // screen "Controllers in Front of Screen" leaves out).
        const auto add_occluder = [&](XrSpace space, const XrPosef& pose, XrExtent2Df size,
                                      float curve, XrEyeVisibility eye, bool always) {
            Input::Posef p{{pose.orientation.x, pose.orientation.y, pose.orientation.z,
                            pose.orientation.w},
                           {pose.position.x, pose.position.y, pose.position.z}};
            if (space == view_space) {
                const XrPosef h = LatestViewPose().head;
                const Input::Posef head{
                    {h.orientation.x, h.orientation.y, h.orientation.z, h.orientation.w},
                    {h.position.x, h.position.y, h.position.z}};
                p = {Input::Multiply(head.orientation, p.orientation),
                     Input::Transform(head, p.position)};
            } else if (space != local_space) {
                return;
            }
            const uint8_t eyes = eye == XR_EYE_VISIBILITY_LEFT    ? 1
                                 : eye == XR_EYE_VISIBILITY_RIGHT ? 2
                                                                  : 3;
            // 1.2.0 RC2 (the owner's video: the top screen cut the top of the cannon held up to
            // it, and the bottom screen, about as far as the hand, flickered over and under it):
            // a screen hides a controller only past kOccluderBehindM behind it. Its occluder is
            // moved that much further from the head and scaled with it (a curved one's radius
            // too), so it covers the same part of the view, deeper. `always` ones stay (they hide
            // at the nearest depth anyway). Live test switch AZAHARFRAME_XR_OCCLUDER_BIAS_M (0 to 2).
            float width = size.width, height = size.height;
            if (!always) {
                float bias = 0.3f;
                if (const auto v = Common::FrameTestSwitches::Value("AZAHARFRAME_XR_OCCLUDER_BIAS_M")) {
                    char* end = nullptr;
                    const float f = std::strtof(v->c_str(), &end);
                    if (end != v->c_str() && f >= 0.0f && f <= 2.0f) {
                        bias = f;
                    }
                }
                const XrPosef h = LatestViewPose().head;
                const Input::Vec3f eye_at{h.position.x, h.position.y, h.position.z};
                const Input::Vec3f to = p.position - eye_at;
                const float d = Input::Length(to);
                if (bias > 0.0f && d > 0.05f) {
                    const float k = (d + bias) / d;
                    p.position = eye_at + to * k;
                    width *= k;
                    height *= k;
                    curve *= k;
                }
            }
            occluders.push_back({p, width, height, curve, eyes, always});
        };
        const Vis::ControllersInFront in_front = Vis::ControllersInFrontFor(
            Vis::ControllersInFrontFrom(Settings::values.vr_controllers_in_front.GetValue()),
            quads_ignore_eye);
        // The immersive top screen, when the controllers may go in front of it, hides nothing:
        // what it shows is far away (or all round).
        bool top_immersive = false;
        bool screens_swapped = false;
        // AzaharFrame doubling: the two eyes' top images of separate swapchains from different
        // game frames (a release of the set came between); never with set releases or packed.
        if (!packed_top && top_is_stereo && screens_state.Live()) {
            const ScreenChain& l = screens[static_cast<std::size_t>(VideoCore::XrScreen::TopLeft)];
            const ScreenChain& r = screens[static_cast<std::size_t>(VideoCore::XrScreen::TopRight)];
            if (l.has_image && r.has_image && l.frame_serial != r.frame_serial) {
                stats.eyes_mixed++;
            }
        }
        // AzaharFrame autosave: the normal top screen, for the "Autosaved" label over its corner
        bool label_top_ok = false;
        XrPosef label_top_pose{{0, 0, 0, 1}, {0, 0, 0}};
        XrExtent2Df label_top_size{0.0f, 0.0f};
        Hud::BadgeAnchor badge_anchor; // AzaharFrame shaderbadge: the main screen, if any
        // AzaharFrame imglag: whether this frame's layers carry the top screen, and its picture's
        // serial (what the compositor shows on the next refresh, with the image lag).
        bool top_carried = false;
        uint64_t top_serial = 0;
        // AzaharFrame projscreen: the top screen for the projection layer, and where in the list
        // of layers its quads would have gone.
        proj = {};
        proj_fallback.clear();
        // AzaharFrame kiuaim: Angel's Aim's Bottom Screen kept on view with the menu's Bottom
        // Screen page: its quad, added after the menu's (below).
        Quad preview_quad;
        bool preview_take = false, preview_have = false;
        std::size_t proj_at = 0;
        bool proj_placed = false;
        PowerLayers::In powers_in; // AzaharFrame kiupowers
        PokeDaisyLayer::Out pd_out; // Optional PokeDaisy 3DS companion
        const bool proj_mode = want_proj && ui && fs.shouldRender; // AzaharFrame projdef
        g_top_projected.store(proj_mode, std::memory_order_relaxed);
        // Extension passthrough (XR_FB_passthrough on Meta Quest, XR_HTC_passthrough on VIVE XR
        // Elite) takes precedence over alpha_blend environment mode (Quest advertises alpha_blend
        // but requires XR_FB_passthrough for actual camera passthrough).
        // AzaharVR ptguard: the last run ended while it started: Background back to its default,
        // so a crash there doesn't come back at every start (passthrough_guard.h).
        const std::string& guard_dir = FileUtil::GetUserPath(FileUtil::UserPath::UserDir);
        if (!pt_guard_checked && ExtensionPassthroughAvailable()) {
            pt_guard_checked = true;
            // On the XR Elite (XR_HTC_passthrough) a saved Passthrough is never started on its
            // own: there it has stopped the GPU at every start (issue #9), and a run that dies
            // before the marker is written would come back to it each time.
            const bool htc_only = !fb_passthrough_supported && htc_passthrough_supported;
            if ((PassthroughGuard::TakeLastRunCrashed(guard_dir) || htc_only) &&
                Settings::values.vr_background.GetValue() == 1) {
                LOG_WARNING(Frontend, "xr: Background set back to its default at start ({})",
                            htc_only ? "XR_HTC_passthrough is only started when picked"
                                     : "the last run ended while passthrough started");
                Settings::values.vr_background.SetValue(0);
                if (ui) {
                    ui->RequestSetting(MenuSetting::Background, 0);
                }
            }
        }
        // Test driver (AzaharVR xremock): AZAHARFRAME_TEST_BACKGROUND="SECONDS:VALUE" sets
        // Background that long after the first frame, as picking it in the menu does (the XR
        // Elite never starts a saved Passthrough on its own, so a mock run picks it here).
        if constexpr (Common::kTestHooks) {
            static const char* bg_test = Common::TestHookEnv("AZAHARFRAME_TEST_BACKGROUND");
            static const auto bg_start = std::chrono::steady_clock::now();
            static bool bg_done = false;
            if (bg_test && !bg_done) {
                const double secs = std::atof(bg_test);
                const char* colon = std::strchr(bg_test, ':');
                if (colon && std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                                           bg_start)
                                     .count() >= secs) {
                    bg_done = true;
                    const u32 v = static_cast<u32>(std::atoi(colon + 1));
                    LOG_INFO(Frontend, "xr test: Background {}", v);
                    Settings::values.vr_background.SetValue(v);
                    if (ui) {
                        ui->RequestSetting(MenuSetting::Background, v);
                    }
                }
            }
        }
        const bool ext_passthrough =
            fs.shouldRender && ExtensionPassthroughAvailable() &&
            SyncExtensionPassthrough(Settings::values.vr_background.GetValue() == 1);
        if (fs.shouldRender && ext_passthrough != pt_guard_on) {
            pt_guard_on = ext_passthrough;
            pt_guard_proven = !ext_passthrough;
            if (ext_passthrough) {
                pt_guard_since = std::chrono::steady_clock::now();
                PassthroughGuard::Started(guard_dir);
            } else {
                PassthroughGuard::Proven(guard_dir);
            }
        } else if (pt_guard_on && !pt_guard_proven &&
                   std::chrono::steady_clock::now() - pt_guard_since >
                       std::chrono::duration<double>(PassthroughGuard::kProvenSeconds)) {
            pt_guard_proven = true;
            PassthroughGuard::Proven(guard_dir);
        }
        // AzaharVR passthrough: See-Through Sky's mode, for the renderer's next pictures and for
        // the top screen's layers here (video_core/vr_see_through.h).
        namespace ST = VideoCore::SeeThrough;
        const ST::Mode see_through =
            ST::ModeFor(Settings::values.vr_see_through_sky.GetValue(),
                        Settings::values.vr_background.GetValue(),
                        hud.PassthroughActive(*this) || ext_passthrough);
        ST::g_mode.store(static_cast<int>(see_through), std::memory_order_relaxed);
        ST::g_key_color.store(static_cast<int>(Settings::values.vr_chroma_key_color.GetValue()),
                              std::memory_order_relaxed);
        const bool proj_also_quads = // AzaharFrame projscreen: a mock check only
            proj_mode && TestSwitches::OnFrom(Common::FrameTestSwitches::Value(Vis::kProjAlsoQuadsSwitch));
        bool wrist_layer = false; // a screen on the wrist among the layers: it goes with the hand
        if (fs.shouldRender && screens_state.Live()) {
            const ScreenPlacement place = DrawnScreenPlacement();
            // Immersive mode (immersive.cpp) may move the top screen and hide the bottom one.
            const Immersive::ScreenLayers shown = Immersive::Screens(local_space, view_space, place);
            wrist_layer = shown.bottom_on_wrist;
            // AzaharFrame kiu131: Bottom Screen Opacity, for the bottom screen's next pictures
            // (opaque when swapped into the Primary slot).
            shader_alpha_bottom.store(
                (shown.show_bottom && !(ui && ui->BottomFocused())) ? shown.bottom_alpha : 1.0f);
            const auto ask_eye_pixels = [&] {
                if (eye_px_w == 0) {
                    uint32_t n = 0;
                    XrViewConfigurationView v[2]{{XR_TYPE_VIEW_CONFIGURATION_VIEW},
                                                 {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
                    if (XR_SUCCEEDED(xr.xrEnumerateViewConfigurationViews(
                            instance, system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &n,
                            v)) &&
                        n >= 1) {
                        eye_px_w = v[0].recommendedImageRectWidth;
                        eye_px_h = v[0].recommendedImageRectHeight;
                        LOG_INFO(Frontend, "xr: the runtime's eye image is {}x{} (for Dynamic "
                                           "Resolution's screen ceiling)",
                                 eye_px_w, eye_px_h);
                    } else {
                        eye_px_w = 1; // not known: asked once (ScreenFactor then says 0)
                        eye_px_h = 0;
                    }
                }
            };
            // AzaharFrame bfidr: what the head-driven top screen can show (Dynamic Resolution's
            // ceiling in the Full modes): its size over its distance from the left eye,
            // against the eye's field of view and recommended image, averaged over the second.
            if (shown.full_mode && shown.head_driven && shown.show_top) {
                ask_eye_pixels();
                const ViewPose vp = LatestViewPose();
                const XrVector3f at = shown.top_pose[0].position;
                const XrVector3f eye =
                    shown.top_space == view_space ? XrVector3f{0, 0, 0} : vp.eye[0].position;
                const float dist = std::sqrt((at.x - eye.x) * (at.x - eye.x) +
                                             (at.y - eye.y) * (at.y - eye.y) +
                                             (at.z - eye.z) * (at.z - eye.z));
                const XrFovf& fov = vp.fov[0];
                const double cover =
                    vp.views_valid && dist > 0.01f
                        ? DynamicResolution::ScreenCoverage(
                              {shown.top_size[0].width / dist, shown.top_size[0].height / dist,
                               std::tan(fov.angleRight) - std::tan(fov.angleLeft),
                               std::tan(fov.angleUp) - std::tan(fov.angleDown), eye_px_w,
                               eye_px_h})
                        : 0.0;
                if (cover > 0.0) { // the second's average (the held quad moves with the head)
                    bfi_second.screen_sum += cover;
                    bfi_second.screen_n++;
                }
            }
            // AzaharFrame flash: Motion Clarity (motion_clarity.h; it began as the test switch
            // AZAHARFRAME_XR_SINGLE_FLASH): each game picture of the top screen on one display
            // refresh only, in the Full modes while the game is played, at its full rate. Judged
            // on the picture this refresh would show (with the image lag, the one the last frame
            // carried), so no picture is seen on two refreshes. Held (as without it) for a game
            // under the full rate. flash2: with the VR menu, the game's keyboard, a pause or the
            // bottom screen in focus (immersive paused, the game still in a Full mode), while the
            // rate is learnt and for a picture late past its time, the newest picture is lit on
            // the same beat, so the brightness never steps; the backing stays all that time.
            const VrUi::ScreenDraw draw = ui ? ui->ScreenDrawFor(shown) : VrUi::ScreenDraw{};
            bool hide_top = false;
            MotionClarity::TopLayers top_layers;
            Quad backing; // AzaharFrame flash: the backing's image (Hud::BackingImage)
            {
                // AzaharFrame flash3: the swapchain the layer shows (the old one while a new one
                // has no picture: the same picture again, a late one, not a gap).
                const ScreenChain& t =
                    LayerChain(static_cast<std::size_t>(VideoCore::XrScreen::TopLeft));
                MotionClarity::Refresh rf;
                // projb: not with the top screen in the projection layer (projection screens):
                // it is drawn there every refresh at that refresh's own views, so a held picture
                // never reaches the display with another picture's pose, which is what the
                // flashing hid; nor would a flashed picture stay one: a refresh the pass is late
                // shows the image before again.
                // fixa: each mode's own setting, read alone (the Immersive section's row in the
                // Full modes, the Graphics section's in the Off and Wide modes); in the Off and
                // Wide modes held while the top screen is swapped out of the Primary slot
                // (HeldForSwap: only the top screen flashes, and only as the Primary one).
                const bool asked =
                    core_caps.has_bfi &&
                    MotionClarity::InEffect(Settings::values.vr_motion_clarity_immersive.GetValue(),
                                            Settings::values.vr_motion_clarity_normal.GetValue(),
                                            clarity_override, shown.full_mode) &&
                    !MotionClarity::HeldForSwap(shown.full_mode, draw.swapped) && !proj_mode;
                // AzaharFrame bfidr: only at a whole number of refreshes a picture (120 Hz):
                // elsewhere shown without flashing, and said once.
                const MotionClarity::RateGate::Out rate =
                    clarity_rate.Next(asked, fs.predictedDisplayPeriod);
                const bool wanted = rate.on;
                if (wanted && shown.full_mode) { // bfidr: Dynamic Resolution's level in use
                    bfi_second.asked++;
                }
                if (rate.say == MotionClarity::RateGate::Say::Held) {
                    LOG_INFO(Frontend,
                             "xr: Black Frame Insertion not in effect: the display runs at {:.0f} "
                             "Hz, {:.2f} refreshes a 60 fps picture; it flashes only at a whole "
                             "number of 2 or more (120 Hz)",
                             fs.predictedDisplayPeriod > 0
                                 ? 1e9 / static_cast<double>(fs.predictedDisplayPeriod)
                                 : 0.0,
                             MotionClarity::RefreshesPerPicture(fs.predictedDisplayPeriod));
                } else if (rate.say == MotionClarity::RateGate::Say::Again) {
                    LOG_INFO(Frontend, "xr: Black Frame Insertion: the display's rate allows it "
                                       "again");
                }
                // fixa: the backing only while its layers fit under the runtime's limit (the
                // last frame's other layers); held while they don't (BackingRoom).
                const bool top_shown = draw.swapped ? draw.top_visible : shown.show_top;
                const bool bottom_shown =
                    draw.swapped || (shown.show_bottom && draw.bottom_visible);
                // AzaharFrame kiuhs3a: the portraits are a layer an eye.
                const bool bottom_two =
                    LayerChain(static_cast<std::size_t>(VideoCore::XrScreen::Bottom)).both_eyes ||
                    (shown.bottom_per_eye && !shown.bottom_preview && !draw.swapped);
                const std::size_t screens_now = (top_shown ? (top_is_stereo ? 2 : 1) : 0) +
                                                (bottom_shown ? (bottom_two ? 2 : 1) : 0);
                const bool room =
                    !wanted || !ui ||
                    backing_room.Next(MotionClarity::BackingRoom::Fits(
                        ui->MaxLayers(),
                        screens_now + (projection_last ? 1 : 0) + slots_present_last,
                        2));
                if (!room && backing_room.TimesOut() != backing_room_logged) {
                    backing_room_logged = backing_room.TimesOut();
                    LOG_INFO(Frontend,
                             "xr: Motion Clarity held: its backing would go over the runtime's {} "
                             "layers ({} screens, {} panels and controllers)",
                             ui->MaxLayers(), screens_now, slots_present_last);
                }
                rf.on = wanted && room;
                // flash2: in a Full mode, played only while immersive is engaged (paused, the
                // top screen is not the head-driven one: on the beat).
                rf.steady = ui && ui->PlayOnView() && !draw.swapped && shown.show_top &&
                            (shown.head_driven || !shown.full_mode);
                rf.time_ns = fs.predictedDisplayTime; // flash2: how long a gap lasts
                rf.period_ns = fs.predictedDisplayPeriod; // flash2: the beat while learning
                if (t.handle != XR_NULL_HANDLE && t.has_image) {
                    const uint64_t on_view = ImageLag::SerialOnView(
                        t.frame_serial, sent_serial.load(), image_lag.load());
                    const std::array<ShownPicture, kShownPictures> pics = ShownPictures();
                    const ShownPicture* p = ImageLag::FindPicture(pics, on_view);
                    // AzaharFrame bfikit: or by the game's new pictures (vr_content_repeat.h):
                    // the picture's swap is game_swaps + 1 - 1.
                    uint64_t picture = p ? p->picture : 0;
                    if (clarity_key != MotionClarity::ContentKey::Swap && picture != 0) {
                        picture = MotionClarity::KeyedPicture(
                            clarity_key, picture,
                            VideoCore::Immersive::g_content_ring.Get(
                                picture - 1, clarity_key == MotionClarity::ContentKey::All
                                                 ? VideoCore::Immersive::ContentBy::All
                                                 : VideoCore::Immersive::ContentBy::Scene));
                    }
                    rf.picture = MotionClarity::PictureId(picture, on_view);
                }
                const MotionClarity::Decision d = clarity.Next(rf);
                // AzaharFrame flash: SteamVR makes each quad layer the overlay of its index and
                // sets its texture, bounds, transform and size in separate calls; leaving the
                // screens out hid and showed their overlays 60 times a second with nothing of ours
                // over the view, and borrowing another swapchain for the dark refreshes showed
                // that swapchain's other content in the screen's place. So the backing is a layer
                // of its own under each eye's screen while Motion Clarity is in effect, and on a
                // dark refresh the screen is only shrunk to nothing (TopLayersFor).
                top_layers = MotionClarity::TopLayersFor(rf.on, flash_backing,
                                                         hud.BackingImage(backing), !d.show);
                hide_top = top_layers.omit || top_layers.collapse;
                // AzaharFrame bfidr: for Dynamic Resolution's rules: flashing in a Full mode (not
                // held for a slow game), and a late picture lit again (as clarity_log counts it).
                if (rf.on && shown.full_mode && d.why != MotionClarity::Why::Slow &&
                    d.why != MotionClarity::Why::Off) {
                    bfi_second.flashing++;
                    if (!hide_top && d.show && d.why == MotionClarity::Why::Late) {
                        bfi_second.late_lit++;
                    }
                }
                // fixa: Match Bottom Screen Brightness: the bottom screen's dim while the top one
                // flashes (not while it is held for a slow game, or without its backing).
                bottom_dim = MotionClarity::BottomDim(
                    Settings::values.vr_motion_clarity_match_bottom.GetValue(),
                    rf.on && (top_layers.backing || !flash_backing) &&
                        d.why != MotionClarity::Why::Slow,
                    fs.predictedDisplayPeriod);
                // Eye gaze ray vs top & secondary screen quads (eye-tracked auto-convergence,
                // floating-screen foveation, and gaze-aware secondary screen / PokeDaisy peek).
                {
                    const auto to_pose = [](const XrPosef& p) -> Input::Posef {
                        return {{p.orientation.x, p.orientation.y, p.orientation.z,
                                 p.orientation.w},
                                {p.position.x, p.position.y, p.position.z}};
                    };
                    float gtx = 0.0f, gty = 0.0f;
                    const bool gaze_ok = VideoCore::Gaze::Tangents(gtx, gty);
                    const ViewPose vp = LatestViewPose();
                    const Input::Vec3f view_dir = Input::Normalized(Input::Vec3f{gtx, gty, -1.0f});
                    // 1) Top screen gaze UV (supports both head-locked VIEW and floating LOCAL quads)
                    if (gaze_ok && shown.show_top && (draw.swapped ? draw.top_visible : true)) {
                        const bool top_in_view = !draw.swapped && shown.top_space == view_space;
                        if (top_in_view || vp.valid) {
                            const Input::Ray top_ray =
                                top_in_view
                                    ? Input::Ray{{0.0f, 0.0f, 0.0f}, view_dir}
                                    : Input::Ray{to_pose(vp.head).position,
                                                 Input::Rotate(to_pose(vp.head).orientation,
                                                               view_dir)};
                            const XrPosef tp = draw.swapped ? draw.top_pose : shown.top_pose[0];
                            const XrExtent2Df ts = draw.swapped ? draw.top_size : shown.top_size[0];
                            const Input::PanelQuad tq{to_pose(tp), ts.width, ts.height, true,
                                                      draw.top_curve};
                            const Input::QuadHit hit = Input::IntersectQuad(top_ray, tq);
                            VideoCore::Gaze::PublishTopUv(hit.in_bounds, hit.u, hit.v);
                        } else {
                            VideoCore::Gaze::PublishTopUv(false, 0.5f, 0.5f);
                        }
                    } else {
                        VideoCore::Gaze::PublishTopUv(false, 0.5f, 0.5f);
                    }
                    // 2) Gaze-aware secondary screen / PokeDaisy dimming
                    const bool gaze_dim_on = Settings::values.vr_gaze_dim_secondary.GetValue() &&
                                             VideoCore::Gaze::g_available.load(
                                                 std::memory_order_relaxed);
                    const bool force_bright =
                        draw.swapped || (ui && ui->LayerContext() != VrUi::kGameContext);
                    bool looking_at_bottom = false;
                    if (gaze_dim_on && gaze_ok && vp.valid && !force_bright &&
                        shown.show_bottom && draw.bottom_visible) {
                        const Input::Posef hp = to_pose(vp.head);
                        const Input::Ray local_ray{hp.position,
                                                   Input::Rotate(hp.orientation, view_dir)};
                        const Input::PanelQuad bq{to_pose(shown.bottom_pose),
                                                  shown.bottom_size.width,
                                                  shown.bottom_size.height, true,
                                                  draw.bottom_curve};
                        const Input::QuadHit bhit = Input::IntersectQuad(local_ray, bq);
                        looking_at_bottom =
                            GazeDimmer::WithinLookMargin(bhit.on_plane, bhit.u, bhit.v);
                    }
                    const float dt_sec =
                        fs.predictedDisplayPeriod > 0
                            ? static_cast<float>(fs.predictedDisplayPeriod) * 1e-9f
                            : 0.011f;
                    const float gaze_factor = gaze_dimmer.Update(
                        gaze_dim_on, looking_at_bottom, gaze_ok, force_bright, dt_sec,
                        GazeDimmer::DimBrightnessFor(
                            Settings::values.vr_gaze_dim_amount.GetValue()));
                    bottom_dim *= gaze_factor;
                }
                bottom_scale.colorScale = {bottom_dim, bottom_dim, bottom_dim, 1.0f};
                shader_dim_bottom.store(dim_method == MotionClarity::DimMethod::Shader ? bottom_dim
                                                                                       : 1.0f);
                if (session != dim_session_logged) {
                    dim_session_logged = session;
                    LOG_INFO(Frontend, "xr: Match Bottom Screen Brightness dims by {}",
                             MotionClarity::DimMethodName(dim_method));
                }
                const int32_t dim_permille = MotionClarity::DimPermille(bottom_dim);
                if (dim_permille != bottom_dim_logged) {
                    bottom_dim_logged = dim_permille;
                    if (dim_permille > 0) {
                        LOG_INFO(Frontend, "xr: the bottom screen dimmed to {:.2f} to match the top "
                                           "one's flashing ({})",
                                 bottom_dim, MotionClarity::DimMethodName(dim_method));
                    } else {
                        LOG_INFO(Frontend, "xr: the bottom screen no longer dimmed");
                    }
                }
                clarity_log.Note(hide_top ? MotionClarity::Why::Dark
                                 : d.show ? d.why
                                          : MotionClarity::Why::Off);
            }
            const auto add_screen = [&](VideoCore::XrScreen s, XrSpace space, XrPosef pose,
                                        XrExtent2Df size, XrEyeVisibility eye, float curve) {
                // AzaharFrame doubling: a packed top screen is one swapchain, the left eye in
                // the upper half and the right eye in the lower one (kXrPackedGap between).
                const bool top = s != VideoCore::XrScreen::Bottom;
                // AzaharFrame flash3: LayerChain: while a swapchain made anew has no picture, the
                // old one with its last picture (no blink of the compositor's background).
                const ScreenChain& chain = LayerChain(static_cast<std::size_t>(
                    packed_now && top ? VideoCore::XrScreen::TopLeft : s));
                const bool right_eye = eye == XR_EYE_VISIBILITY_RIGHT;
                const XrPosef whole_pose = pose;
                const XrExtent2Df whole_size = size;
                if (chain.layer_shift != 0.0f) { // Layer Depth: a part of the picture
                    const float offset =
                        top ? Common::LayerDepth::Offset(right_eye, chain.layer_shift)
                            : Common::LayerDepth::OffsetInPlace(right_eye, chain.layer_shift);
                    pose = AlongScreen(pose, size.width * offset, curve);
                    size.width *= 1.0f - Common::LayerDepth::Cut(chain.layer_shift);
                }
                if (core_caps.kind != Common::AltCore::CoreKind::N3DS) {
                    ask_eye_pixels();
                    const ViewPose vp = LatestViewPose();
                    const XrVector3f eye =
                        space == view_space ? XrVector3f{0, 0, 0} : vp.eye[0].position;
                    const XrFovf& fov = vp.fov[0];
                    VideoCore::XrScreenCover::Note(
                        s, VideoCore::XrScreenCover::Across(
                               vp.views_valid ? size.width : 0.0f,
                               std::hypot(pose.position.x - eye.x, pose.position.y - eye.y,
                                          pose.position.z - eye.z),
                               std::tan(fov.angleRight) - std::tan(fov.angleLeft),
                               eye_px_h > 0 ? static_cast<float>(eye_px_w) : 0.0f));
                }
                // AzaharFrame integ9: the toast's inputs take the screen whether or not its layer
                // is left out this refresh (SINGLE_FLASH), so the toast's depth holds still.
                const ToastDepth::ScreenUse use =
                    ToastDepth::UseOf(chain.handle != XR_NULL_HANDLE && chain.has_image,
                                      top && top_layers.omit);
                // AzaharFrame kiuwrist: Angel's Aim's wrist screen is no screen the toast keeps
                // in front of (it is on the hand, under the view).
                // AzaharFrame kiu1s: nor are the portraits while their layer is shrunk to nothing.
                const bool shrunk = !top && size.width < 0.001f;
                // The bottom screen's two layers are one screen, which the first one's notes are
                // of.
                const bool noted = top || eye != XR_EYE_VISIBILITY_RIGHT;
                const XrPosef& note_pose = top ? pose : whole_pose;
                const XrExtent2Df& note_size = top ? size : whole_size;
                if (use.toast_input && noted && !shrunk && !(!top && shown.bottom_on_wrist)) {
                    // AzaharFrame kiu2: where it is in LOCAL space, for the toast (toast_depth.h).
                    Input::PanelQuad tq;
                    tq.pose = {{note_pose.orientation.x, note_pose.orientation.y,
                                note_pose.orientation.z, note_pose.orientation.w},
                               {note_pose.position.x, note_pose.position.y, note_pose.position.z}};
                    if (space == view_space) {
                        const XrPosef h = LatestViewPose().head;
                        const Input::Posef head{
                            {h.orientation.x, h.orientation.y, h.orientation.z, h.orientation.w},
                            {h.position.x, h.position.y, h.position.z}};
                        tq.pose = {Input::Multiply(head.orientation, tq.pose.orientation),
                                   Input::Transform(head, tq.pose.position)};
                    }
                    tq.width_m = note_size.width;
                    tq.height_m = note_size.height;
                    tq.visible = space == view_space || space == local_space;
                    tq.curve_radius = curve;
                    toast_screens.push_back(tq);
                }
                // AzaharFrame ctrlfront: the screen hides the controllers behind it whether or
                // not its layer is left out or shrunk this refresh (Motion Clarity: the backing
                // is in its place), as the toast's input: the next picture of the controllers is
                // drawn against it, and one drawn without it showed through the screen every
                // other picture. By depth when the choice
                // includes this screen's slot (Primary: the top screen, or the bottom one swapped
                // in), else in front of the controllers wherever they are.
                if (use.toast_input && noted && !shrunk) {
                    const bool by_depth = Vis::InFrontOfScreen(in_front, top != screens_swapped);
                    if (!by_depth || !top || !top_immersive) {
                        add_occluder(space, note_pose, note_size, curve,
                                     top ? eye : XR_EYE_VISIBILITY_BOTH, !by_depth);
                    }
                }
                if (!use.layer) {
                    // projb: the top screen's swapchain made again (Dynamic Resolution, a new
                    // size) and no picture in it yet: the projection layer keeps its last image a
                    // few refreshes rather than show the room (proj_screen_layer.h `gap`).
                    if (proj_mode && top && chain.handle != XR_NULL_HANDLE && !chain.has_image) {
                        proj.gap = true;
                    }
                    return; // no picture, or (AZAHARFRAME_XR_FLASH_BACKING=0) shown once already
                }
                // AzaharFrame projscreen: the top screen into the projection layer, at the pose
                // its quad would have had (LOCAL; a VIEW-space quad through this frame's head).
                const bool to_proj = proj_mode && top && (space == local_space || space == view_space) &&
                                     chain.shown_index < chain.images.size();
                if (!to_proj && s == VideoCore::XrScreen::TopLeft) { // AzaharFrame imglag
                    top_carried = true;
                    top_serial = chain.frame_serial;
                }
                // AzaharFrame flash: the black backing, a layer of its own under the screen, the
                // same pose, size, shape and eye, on every refresh while Motion Clarity is on.
                // AzaharVR passthrough: none under a see-through top screen (the room or key
                // colour shows).
                if (top && top_layers.backing && !(to_proj && !proj_also_quads) &&
                    see_through == ST::Mode::Off) {
                    Quad b = backing;
                    b.pose = pose;
                    b.size = size;
                    b.eye = eye;
                    if (curve > 0.0f) {
                        quad_layers.push_back(MakeCylinder(space, b, curve));
                    } else {
                        quad_layers.push_back(MakeQuad(space, b));
                    }
                }
                Quad q;
                q.swapchain = chain.handle;
                q.image_rect = {{0, 0},
                                {static_cast<int32_t>(chain.width),
                                 static_cast<int32_t>(chain.height)}};
                if (!top) { // AzaharFrame kiupowers: the picture, not the strip under it
                    q.image_rect.extent.height = static_cast<int32_t>(
                        VideoCore::KiuPowers::PictureHeight(chain.width, chain.height));
                }
                if ((packed_now && top) || chain.both_eyes) {
                    const int32_t half =
                        static_cast<int32_t>((chain.height - VideoCore::kXrPackedGap) / 2);
                    q.image_rect.extent.height = half;
                    if (eye == XR_EYE_VISIBILITY_RIGHT) {
                        q.image_rect.offset.y =
                            half + static_cast<int32_t>(VideoCore::kXrPackedGap);
                    }
                }
                const VideoCore::KiuTalk::PixelRect talk = // AzaharFrame kiutalk
                    !top && shown.bottom_talk
                        ? VideoCore::KiuTalk::StripIn(chain.width, chain.height)
                        : VideoCore::KiuTalk::PixelRect{};
                if (!top && shown.bottom_talk && shown.bottom_talk_cell > 0.0f &&
                    talk.width == 0) {
                    return; // AzaharFrame kiutalkplace: both sides are the strip's only (not made yet)
                }
                if (!top && !shown.bottom_cut.Whole()) { // AzaharFrame kiu1s
                    const Kiu::FirstPerson::CutRect r =
                        Kiu::FirstPerson::CutIn(shown.bottom_cut, static_cast<int>(chain.width),
                                                q.image_rect.extent.height);
                    q.image_rect = {{r.x, r.y}, {r.width, r.height}};
                }
                q.pose = pose;
                q.size = size;
                if (top && top_layers.collapse) { // AzaharFrame flash: a dark refresh
                    if (!LayerSlots::KeepAbsentSlotsFor(runtime_name)) {
                        return; // AzaharVR xrept: never send 1e-5-sized quads to VIVE WAVE
                    }
                    q.size = {size.width * MotionClarity::kCollapse,
                              size.height * MotionClarity::kCollapse};
                }
                if (talk.width != 0) { // AzaharFrame kiutalk: the characters alone, all their rows
                    const auto grown = VideoCore::KiuTalk::GrownFrom(size.height);
                    q.image_rect = {{static_cast<int32_t>(talk.x), static_cast<int32_t>(talk.y)},
                                    {static_cast<int32_t>(talk.width),
                                     static_cast<int32_t>(talk.height)}};
                    q.pose = Vis::ComposePose(pose, {{0.0f, 0.0f, 0.0f, 1.0f},
                                                     {0.0f, grown.up, 0.0f}});
                    q.size.height = grown.height;
                }
                q.eye = eye;
                // Next-gen 3D: 3D Convergence: each eye's picture of a top screen with two moves
                // sideways (vr_hud_spacing.h), the whole picture nearer or farther
                if (top && ((packed_now && top) || chain.both_eyes) &&
                    (eye == XR_EYE_VISIBILITY_LEFT || eye == XR_EYE_VISIBILITY_RIGHT)) {
                    const int conv = Settings::RunningGraphics().convergence.GetValue();
                    if (conv != 0) {
                        const float dx = VideoCore::HudSpacing::ConvergenceOffset(
                            conv, q.size.width, eye == XR_EYE_VISIBILITY_RIGHT);
                        q.pose = Vis::ComposePose(q.pose, {{0.0f, 0.0f, 0.0f, 1.0f},
                                                           {dx, 0.0f, 0.0f}});
                    }
                }
                // AzaharFrame kiu131: Bottom Screen Opacity: blended by the picture's alpha.
                if (!top && !draw.swapped && (shown.bottom_alpha < 1.0f || talk.width != 0)) {
                    q.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
                }
                // AzaharVR passthrough: See-Through Sky: the top screen's picture has the mask
                // as its alpha, premultiplied.
                if (top && see_through == ST::Mode::Alpha) {
                    q.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
                }
                if (to_proj) {
                    const auto fill_proj_eye = [&](std::size_t idx) {
                        Vis::ProjScreenEye& pe = proj.eye[idx];
                        pe.shown = true;
                        pe.image = chain.images[chain.shown_index];
                        pe.image_width = chain.width;
                        pe.image_height = chain.height;
                        pe.rect = q.image_rect;
                        pe.pose = space == view_space
                                      ? Vis::ComposePose(LatestViewPose().head, q.pose)
                                      : q.pose; // q.pose: 3D Convergence's move
                        pe.size = size;
                        pe.curve = curve;
                        pe.serial = chain.frame_serial;
                        const uint64_t pic_serial = pacing.PictureSerial(chain.frame_serial);
                        pe.content_serial = pic_serial != 0 ? pic_serial : chain.frame_serial;
                        // AzaharFrame kiuview: first person's soft edge (the top screen only).
                        pe.soft_edge = top_immersive ? Kiu::FirstPerson::EdgeShare() : 0.0f;
                        pe.darker = // AzaharFrame kiucam
                            top_immersive ? 1.0f - ui->CameraBrightness(fs.predictedDisplayTime)
                                          : 0.0f;
                        // projb: "Controllers in Front of Screen" as on the quad path (ctrlfront's
                        // occluders above): by depth when the choice takes this screen's slot (the
                        // immersive screen then never hides them: what it shows is far away), else
                        // the screen covers the controllers wherever they are.
                        const bool by_depth =
                            Vis::InFrontOfScreen(in_front, top != screens_swapped);
                        pe.depth = !by_depth       ? Vis::ProjDepth::Front
                                   : top_immersive ? Vis::ProjDepth::Back
                                                   : Vis::ProjDepth::Real;
                    };
                    if (eye == XR_EYE_VISIBILITY_BOTH) {
                        fill_proj_eye(0);
                        fill_proj_eye(1);
                    } else {
                        fill_proj_eye(eye == XR_EYE_VISIBILITY_RIGHT ? 1 : 0);
                    }
                    if (!proj_placed) {
                        proj_placed = true;
                        proj_at = quad_layers.size();
                    }
                    if (curve > 0.0f) {
                        XrCompositionLayerCylinderKHR fb = MakeCylinder(space, q, curve);
#ifdef XR_FB_composition_layer_settings
                        if (mqsr_active) {
                            fb.next = &mqsr_settings;
                        }
#endif
                        proj_fallback.push_back(
                            {ScreenOrQuadLayer(fb),
                             s == VideoCore::XrScreen::TopLeft ? chain.frame_serial : 0});
                    } else {
                        XrCompositionLayerQuad fb = MakeQuad(space, q);
#ifdef XR_FB_composition_layer_settings
                        if (mqsr_active) {
                            fb.next = &mqsr_settings;
                        }
#endif
                        proj_fallback.push_back(
                            {ScreenOrQuadLayer(fb),
                             s == VideoCore::XrScreen::TopLeft ? chain.frame_serial : 0});
                    }
                    if (!proj_also_quads) {
                        return;
                    }
                }
                if (preview_take) { // AzaharFrame kiuaim: after the menu's layers
                    preview_quad = q;
                    preview_have = true;
                    return;
                }
                // fixa: Match Bottom Screen Brightness by the layer's colour scale.
                const bool dimmed = !top && bottom_dim < 1.0f &&
                                    dim_method == MotionClarity::DimMethod::ColorScale;
#ifdef XR_FB_composition_layer_settings
                const void* layer_next =
                    mqsr_active ? (dimmed ? static_cast<const void*>(&mqsr_bottom_settings)
                                          : static_cast<const void*>(&mqsr_settings))
                                : (dimmed ? static_cast<const void*>(&bottom_scale) : nullptr);
#else
                const void* layer_next = dimmed ? static_cast<const void*>(&bottom_scale) : nullptr;
#endif
                if (curve > 0.0f) {
                    XrCompositionLayerCylinderKHR layer = MakeCylinder(space, q, curve); // curve
                    layer.next = layer_next;
                    quad_layers.push_back(layer);
                } else {
                    XrCompositionLayerQuad layer = MakeQuad(space, q);
                    layer.next = layer_next;
                    quad_layers.push_back(layer);
                }
            };
            // Optional PokeDaisy 3DS companion: evaluated before screens so Secondary Screen mode
            // replaces the 3DS Secondary Screen in place (zero extra layer); Side Panel submits
            // below in the UI slot group.
            {
                PokeDaisyLayer::In pd_in;
                pd_in.playing = !draw.swapped || shown.show_bottom;
                pd_in.bottom_shown = shown.show_bottom && draw.bottom_visible;
                pd_in.bottom_pose = draw.swapped ? draw.bottom_pose : shown.bottom_pose;
                pd_in.bottom_size = draw.swapped ? draw.bottom_size : shown.bottom_size;
                pd_in.top_valid = shown.show_top && (draw.swapped || shown.top_space == local_space);
                // AzaharVR sidepanel: the Primary Screen's slot, whichever screen is in it: a swap
                // of the screens leaves the Side Panel where it is.
                pd_in.top_pose = shown.top_pose[0];
                pd_in.top_size = shown.top_size[0];
                pd_out = pokedaisy_layer.Update(*this, pd_in);
            }
            // Each eye sees its own picture where the bottom screen's has both, as the top one's.
            const auto add_bottom_screen = [&](XrPosef pose, XrExtent2Df size, float curve) {
                if (pd_out.replace_secondary && !preview_take) {
                    Quad q = pd_out.quad;
                    q.pose = pose;
                    q.size = size;
                    const bool dimmed = bottom_dim < 1.0f &&
                                        dim_method == MotionClarity::DimMethod::ColorScale;
                    const void* layer_next =
                        dimmed ? static_cast<const void*>(&bottom_scale) : nullptr;
                    if (curve > 0.0f) {
                        XrCompositionLayerCylinderKHR layer = MakeCylinder(local_space, q, curve);
                        layer.next = layer_next;
                        quad_layers.push_back(layer);
                    } else {
                        XrCompositionLayerQuad layer = MakeQuad(local_space, q);
                        layer.next = layer_next;
                        quad_layers.push_back(layer);
                    }
                    return;
                }
                const auto s = VideoCore::XrScreen::Bottom;
                if (LayerChain(static_cast<std::size_t>(s)).both_eyes) {
                    add_screen(s, local_space, pose, size, XR_EYE_VISIBILITY_LEFT, curve);
                    add_screen(s, local_space, pose, size, XR_EYE_VISIBILITY_RIGHT, curve);
                } else {
                    add_screen(s, local_space, pose, size, XR_EYE_VISIBILITY_BOTH, curve);
                }
            };
            VideoCore::KiuTalk::g_live.cell.store(
                shown.bottom_talk ? shown.bottom_talk_cell : 0.0f, std::memory_order_relaxed);
            VideoCore::KiuTalk::g_live.off_right.store(shown.bottom_talk_right,
                                                       std::memory_order_relaxed);
            VideoCore::KiuTalk::g_live.shown.store(shown.bottom_talk, std::memory_order_relaxed);
            { // AzaharFrame kiupowers
                powers_in.playing = !draw.swapped && shown.head_driven && shown.show_top;
                // (kiutalk: the talk card without its backdrop has no power bar)
                powers_in.bottom_shown =
                    shown.show_bottom && draw.bottom_visible && !shown.bottom_talk;
                powers_in.bottom_persistent = shown.bottom_persistent;
                // AzaharFrame kiuhud2: the Secondary Screen whole on view (not the portraits' card)
                powers_in.bottom_whole =
                    shown.show_bottom && draw.bottom_visible && shown.bottom_cut.Whole();
                powers_in.top_pose[0] = shown.top_pose[0];
                powers_in.top_pose[1] = shown.top_pose[1];
                powers_in.top_size[0] = shown.top_size[0];
                powers_in.top_size[1] = shown.top_size[1];
                powers_in.top_in_view = shown.top_space == view_space;
                const ScreenChain& chain =
                    LayerChain(static_cast<std::size_t>(VideoCore::XrScreen::Bottom));
                if (chain.handle != XR_NULL_HANDLE && chain.has_image) {
                    powers_in.bottom = chain.handle;
                    powers_in.bottom_width = chain.width;
                    powers_in.bottom_height = chain.height;
                }
            }
            // AzaharFrame screenswap: with the bottom screen in focus the screens trade places
            // (immersive is paused then); a hidden screen is not added. (AzaharFrame flash: `draw`
            // is taken above, for Motion Clarity.)
            top_immersive = !draw.swapped && !shown.top_pointable; // AzaharFrame ctrlfront
            const float top_cut = Common::LayerDepth::Cut(
                LayerChain(static_cast<std::size_t>(VideoCore::XrScreen::TopLeft)).layer_shift);
            screens_swapped = draw.swapped;
            label_top_ok = !draw.swapped && shown.show_top && shown.top_pointable &&
                           shown.top_space == local_space;
            label_top_pose = shown.top_pose[0];
            label_top_size = shown.top_size[0];
            // AzaharVR holo: Window Parallax, the head's sideways move against the floating top
            // screen (its own right axis), for Z-Buffer 3D and Geometry 3D
            {
                static VideoCore::DepthShift::HoloFollow holo;
                const ViewPose vp = LatestViewPose();
                float holo_x = 0.0f;
                if (label_top_ok && vp.valid && Settings::values.vr_holo_window.GetValue()) {
                    const XrQuaternionf& o = shown.top_pose[0].orientation;
                    const float rx = 1.0f - 2.0f * (o.y * o.y + o.z * o.z);
                    const float ry = 2.0f * (o.x * o.y + o.w * o.z);
                    const float rz = 2.0f * (o.x * o.z - o.w * o.y);
                    const XrVector3f& h = vp.head.position;
                    const XrVector3f& c = shown.top_pose[0].position;
                    const float dx = (h.x - c.x) * rx + (h.y - c.y) * ry + (h.z - c.z) * rz;
                    const float ex = vp.eye[1].position.x - vp.eye[0].position.x;
                    const float ey = vp.eye[1].position.y - vp.eye[0].position.y;
                    const float ez = vp.eye[1].position.z - vp.eye[0].position.z;
                    const float ipd = std::sqrt(ex * ex + ey * ey + ez * ez);
                    holo_x = holo.Step(dx, 0.5f * (ipd >= 0.045f && ipd <= 0.085f ? ipd : 0.064f));
                } else {
                    holo.Reset();
                }
                // Test driver: AZAHARVR_TEST_HOLO_X=-1..1[@seconds] holds the move there (from
                // that many seconds after the first frame), setting or not (the mock's head
                // stays still)
                static const char* test_holo = Common::TestHookEnv("AZAHARVR_TEST_HOLO_X");
                static const auto test_holo_start = std::chrono::steady_clock::now();
                if (test_holo && *test_holo) {
                    const char* at = std::strchr(test_holo, '@');
                    const double from = at ? std::atof(at + 1) : 0.0;
                    if (std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                                      test_holo_start)
                            .count() >= from) {
                        holo_x = std::clamp(static_cast<float>(std::atof(test_holo)), -1.0f, 1.0f);
                    }
                }
                VideoCore::DepthShift::g_holo_x.store(holo_x, std::memory_order_relaxed);
            }
            label_top_size.width *= 1.0f - top_cut;
            // AzaharFrame shaderbadge: the screen in the main slot (the bottom one while it is in
            // focus), else the immersive top screen.
            // AzaharFrame fixes7: and whether that screen is on view with a picture (the badge
            // waits for it, never floating in a black view at boot).
            const auto has_picture = [&](VideoCore::XrScreen s) {
                const bool top = s != VideoCore::XrScreen::Bottom;
                const ScreenChain& chain = LayerChain(static_cast<std::size_t>( // flash3
                    packed_now && top ? VideoCore::XrScreen::TopLeft : s));
                return chain.handle != XR_NULL_HANDLE && chain.has_image;
            };
            badge_anchor.live = true;
            if (draw.swapped) {
                badge_anchor.pictures = has_picture(VideoCore::XrScreen::Bottom);
                badge_anchor.screen = true;
                badge_anchor.screen_pose = draw.bottom_pose;
                badge_anchor.screen_size = draw.bottom_size;
                badge_anchor.curve = draw.bottom_curve;
            } else if (shown.show_top && shown.top_pointable && shown.top_space == local_space) {
                badge_anchor.pictures = has_picture(VideoCore::XrScreen::TopLeft);
                badge_anchor.screen = true;
                badge_anchor.screen_pose = shown.top_pose[0];
                badge_anchor.screen_size = label_top_size;
                badge_anchor.curve = draw.top_curve;
            } else if (shown.show_top) {
                badge_anchor.pictures = has_picture(VideoCore::XrScreen::TopLeft);
                badge_anchor.immersive = true;
                badge_anchor.immersive_in_view = shown.top_space == view_space;
                badge_anchor.immersive_pose[0] = shown.top_pose[0];
                badge_anchor.immersive_pose[1] = shown.top_pose[1];
                badge_anchor.immersive_size = shown.top_size[0]; // AzaharFrame heldquad: eye 0
            }
            // AzaharFrame vrsize: a normal top screen bigger than its normal size gets that much
            // less 3D depth (common/frame_vr_depth.h); the immersive and the swapped one do not.
            // AzaharFrame move: swapped, the top screen is in the second slot at its own scale.
            Settings::frame_vr_depth_scale =
                !core_caps.has_stereo_3d || !shown.top_pointable ? 1.0f
                : draw.swapped
                    ? Input::ScreenRig::DepthScale(place.second_free ? place.second_scale
                                                               : draw.top_size.height)
                    : Input::ScreenRig::DepthScale(place.top_scale);
            if (!core_caps.has_stereo_3d) { // Layer Depth
                float width = draw.swapped ? draw.top_size.width : shown.top_size[0].width;
                if (LayerChain(static_cast<std::size_t>(VideoCore::XrScreen::Bottom)).both_eyes) {
                    const float bottom =
                        draw.swapped ? draw.bottom_size.width : shown.bottom_size.width;
                    width = top_is_stereo ? std::max(width, bottom) : bottom;
                }
                Common::LayerDepth::Get().max_shift.store(
                    Common::LayerDepth::MaxShift(Immersive::IpdM(), width),
                    std::memory_order_relaxed);
            }
            // Quad layers are drawn in the order they are submitted, with no depth test: the
            // farther screen goes first, so the nearer one is never drawn through.
            if (draw.swapped) {
                // The bottom screen in the main slot, the top one in the nearer secondary slot.
                add_bottom_screen(draw.bottom_pose, draw.bottom_size, draw.bottom_curve);
                if (draw.top_visible) {
                    if (top_is_stereo) {
                        add_screen(VideoCore::XrScreen::TopLeft, local_space, draw.top_pose,
                                   draw.top_size, XR_EYE_VISIBILITY_LEFT, draw.top_curve);
                        add_screen(VideoCore::XrScreen::TopRight, local_space, draw.top_pose,
                                   draw.top_size, XR_EYE_VISIBILITY_RIGHT, draw.top_curve);
                    } else {
                        add_screen(VideoCore::XrScreen::TopLeft, local_space, draw.top_pose,
                                   draw.top_size, XR_EYE_VISIBILITY_BOTH, draw.top_curve);
                    }
                }
            } else {
                // Each eye sees its own top image on the same quad (or both eyes share TopLeft for mono cores).
                const auto add_bottom = [&] {
                    if (shown.show_bottom && draw.bottom_visible) {
                        preview_take = shown.bottom_preview; // AzaharFrame kiuaim
                        const float curve = shown.bottom_preview ? 0.0f : draw.bottom_curve;
                        if (shown.bottom_per_eye && !shown.bottom_preview) {
                            // AzaharFrame kiuhs3a: the portraits: a layer an eye.
                            add_screen(VideoCore::XrScreen::Bottom, local_space, shown.bottom_pose,
                                       shown.bottom_size, XR_EYE_VISIBILITY_LEFT, curve);
                            add_screen(VideoCore::XrScreen::Bottom, local_space,
                                       shown.bottom_pose_right, shown.bottom_size_right,
                                       XR_EYE_VISIBILITY_RIGHT, curve);
                        } else {
                            add_bottom_screen(shown.bottom_pose, shown.bottom_size, curve);
                        }
                        preview_take = false;
                    }
                };
                if (shown.bottom_first) {
                    add_bottom();
                }
                if (shown.show_top) {
                    // AzaharFrame curve: draw.top_curve is 0 for the immersive screen.
                    // AzaharFrame heldquad: each eye's pose and size (a held picture is resized
                    // about each eye); the toast takes eye 0's first.
                    if (top_is_stereo) {
                        add_screen(VideoCore::XrScreen::TopLeft, shown.top_space, shown.top_pose[0],
                                   shown.top_size[0], XR_EYE_VISIBILITY_LEFT, draw.top_curve);
                        add_screen(VideoCore::XrScreen::TopRight, shown.top_space,
                                   shown.top_pose[1], shown.top_size[1], XR_EYE_VISIBILITY_RIGHT,
                                   draw.top_curve);
                    } else {
                        add_screen(VideoCore::XrScreen::TopLeft, shown.top_space, shown.top_pose[0],
                                   shown.top_size[0], XR_EYE_VISIBILITY_BOTH, draw.top_curve);
                    }
                }
                if (!shown.bottom_first) {
                    add_bottom();
                }
            }
        }
        // AzaharFrame projscreen: the top screen drawn into the models' projection layer, which
        // then takes the top screen's place in the order (SteamVR draws every quad over the
        // projection layer anyway). Until the layer's image has the screen, its quads go instead.
        // projb: here, before the screens' layers are counted (the slots and the layer budget
        // after them, flash2), so fallback quads count as screens.
        Vis::ProjLayer proj_layer;
        const bool chroma_key = Settings::values.vr_background.GetValue() == ST::kBackgroundChromaKey;
        const int key_color = static_cast<int>(Settings::values.vr_chroma_key_color.GetValue());
        if (proj_mode) {
            if (Vis::PassCarriesKey(chroma_key, ImageLag::SteamVrRuntime(runtime_name))) {
                proj.key = ST::KeyColor(key_color);
            }
            proj_layer = ui->ProjectionScreens(*this, proj);
            if (proj.Any()) {
                proj_screens_used = true; // projb: EnsureSwapchain waits for the pass
            }
            if (proj_placed && !proj_also_quads && !(proj_layer.layer && proj_layer.has_screen)) {
                std::vector<ScreenOrQuadLayer> fallback;
                for (const TopFallback& f : proj_fallback) {
                    fallback.push_back(f.layer);
                    if (f.serial) {
                        top_carried = true;
                        top_serial = f.serial;
                    }
                }
                quad_layers.insert(quad_layers.begin() + static_cast<std::ptrdiff_t>(proj_at),
                                   fallback.begin(), fallback.end());
                proj_placed = false;
            }
        }
        // Lock to Head without smoothing: the screens' layers in the head's own space, so the
        // compositor keeps them on it with the pose of the moment they show, not this frame's.
        if (head_follow.rigid && !Immersive::Engaged() && !wrist_layer) {
            const Input::Posef from_room = Input::Inverse(PoseOf(LatestViewPose().head));
            for (ScreenOrQuadLayer& l : quad_layers) {
                const bool bent =
                    l.Header()->type == XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR;
                XrSpace& space = bent ? l.cylinder.space : l.quad.space;
                XrPosef& pose = bent ? l.cylinder.pose : l.quad.pose;
                if (space == local_space) {
                    space = view_space;
                    pose = PoseOf(Input::ComposePoses(from_room, PoseOf(pose)));
                }
            }
        }
        // AzaharFrame flash: the quads after the screens go through the slot map.
        const std::size_t screen_layers = quad_layers.size();
        const auto slot_add = [&](LayerSlots::Group group, XrSpace space, const Quad& q) {
            // The rect's size tells an atlas's regions apart (the vis atlas: help, buttons,
            // beams); the toast, the hint chip, the label and the badge are one quad each whose
            // rect changes with its text, so they key on their group alone.
            const bool one = group != LayerSlots::Group::Ui && group != LayerSlots::Group::Top &&
                             group != LayerSlots::Group::Extra;
            layer_slots.Add(group, reinterpret_cast<uint64_t>(q.swapchain),
                            one ? 0 : q.image_rect.extent.width,
                            one ? 0 : q.image_rect.extent.height, SlotQuad{space, q});
        };
        {
            // AzaharFrame projdef: no slot keeps a destroyed swapchain (retired_swapchains.h):
            // with the screens' layers the same in number the list lives on, and a collapsed
            // placeholder of the models' old eye quads made xrEndFrame fail (HANDLE_INVALID).
            for (const uint64_t h : RetiredSwapchains::Take()) {
                if (const std::size_t n = layer_slots.Forget(h)) {
                    LOG_INFO(Frontend, "xr: layer slots: {} dropped with their destroyed swapchain",
                             n);
                }
            }
        }
        if (fs.shouldRender) {
            // AzaharVR xrept: VIVE WAVE has no OpenVR overlay-index race, hangs at 9+ layers with
            // passthrough, and chokes on 1e-5-sized collapsed quads; emit only present quads there.
            layer_slots.SetKeepAbsent(LayerSlots::KeepAbsentSlotsFor(runtime_name));
            // A new list when the panels' context changes, the screens' layers change in number,
            // or (projdef) the top screen's path changes (LayerSlots::ContextKey).
            layer_slots.Begin(LayerSlots::ContextKey(ui ? ui->LayerContext() : 0,
                                                     screens_state.Live(), want_proj,
                                                     screen_layers));
            // integ13: the HUD's quads have their slots from the start of the list, in their draw
            // order (as slot_add keys them: their group and the HUD's one swapchain), so a toast
            // or a label that first shows mid-game fills its own slot and never moves the Top
            // group (the controllers' eye quads, beams, dots) to other overlays.
            // flash2: the hint chip only in the game's list: it shows when a grip takes a screen
            // in play, never in the VR menu or the keyboard, whose lists keep that layer for
            // Motion Clarity's backing (16 in all with both controllers pointing at the menu).
            Quad hud_stand_in;
            if (hud.HudPlaceholder(hud_stand_in)) {
                const uint64_t hud_chain = reinterpret_cast<uint64_t>(hud_stand_in.swapchain);
                const bool in_game = !ui || ui->LayerContext() == VrUi::kGameContext;
                for (const LayerSlots::Group g : {LayerSlots::Group::Toast, LayerSlots::Group::Hint,
                                                  LayerSlots::Group::Label,
                                                  LayerSlots::Group::Badge}) {
                    if (g == LayerSlots::Group::Hint && !in_game) {
                        continue;
                    }
                    layer_slots.Reserve(g, hud_chain, 0, 0, SlotQuad{local_space, hud_stand_in});
                }
            }
        }
        if (fs.shouldRender) {
            std::scoped_lock lock{quads_mutex};
            std::vector<const Quad*> extra;
            for (const auto& [id, q] : quads) {
                if (q.visible && q.swapchain && (q.with_game || !screens_state.Live())) {
                    extra.push_back(&q);
                }
            }
            std::stable_sort(extra.begin(), extra.end(),
                             [](const Quad* a, const Quad* b) { return a->order < b->order; });
            // AzaharFrame ctrlfront: every panel hides a controller behind it but the
            // see-through ones (the dim quad, the pointer dots, the mouse ring). The toast, the
            // hint chip, the Autosaved label and the shader badge below never do: small, brief,
            // with clear margins round their art, and in front of everything anyway.
            const auto panel_occluder = [&](const Quad& q) {
                if (!ui || ui->HidesControllers(q.swapchain)) {
                    add_occluder(local_space, q.pose, q.size, 0.0f, q.eye, false);
                }
            };
            // AzaharFrame kiupowers: the powers and the dots, over the screens and under the rest;
            // their places in the list from the first frame they may show on.
            powers_in.head = LatestViewPose();
            powers_in.time = fs.predictedDisplayTime;
            for (const Quad& q : power_layers.Update(*this, powers_in)) {
                const uint64_t chain = reinterpret_cast<uint64_t>(q.swapchain);
                // AzaharFrame kiuhs3a: with the HUD a quad an eye, the right's a place of its own.
                const int32_t kind = q.eye == XR_EYE_VISIBILITY_RIGHT ? 1 : 0;
                Quad stand_in = q;
                stand_in.visible = true;
                layer_slots.Reserve(LayerSlots::Group::Extra, chain, kind, 0,
                                    SlotQuad{local_space, stand_in});
                if (q.visible) {
                    layer_slots.Add(LayerSlots::Group::Extra, chain, kind, 0,
                                    SlotQuad{local_space, q});
                }
            }
            // AzaharFrame kiuhud2: the bottom screen's HUD pieces, one quad (an eye's in the words'
            // plane) of the bottom screen's image, its place in the list kept as the powers' are.
            for (const Quad& q : power_layers.UpdateHud2(powers_in)) {
                const uint64_t chain = reinterpret_cast<uint64_t>(q.swapchain);
                const int32_t kind = q.eye == XR_EYE_VISIBILITY_RIGHT ? 3 : 2;
                Quad stand_in = q;
                stand_in.visible = true;
                layer_slots.Reserve(LayerSlots::Group::Extra, chain, kind, 0,
                                    SlotQuad{local_space, stand_in});
                if (q.visible) {
                    layer_slots.Add(LayerSlots::Group::Extra, chain, kind, 0,
                                    SlotQuad{local_space, q});
                }
            }
            if (pd_out.show_side_panel) {
                slot_add(LayerSlots::Group::Ui, local_space, pd_out.quad);
                panel_occluder(pd_out.quad);
            }
            for (const Quad* q : extra) {
                slot_add(LayerSlots::Group::Extra, local_space, *q);
                panel_occluder(*q);
            }
            // The picker and the pointer dot last (the dot on top of everything).
            for (const Quad& q : ui_quads) {
                slot_add(LayerSlots::Group::Ui, local_space, q);
                panel_occluder(q);
            }
            if (preview_have) { // AzaharFrame kiuaim: over the menu (and its dim quad), as it is nearer
                slot_add(LayerSlots::Group::Ui, local_space, preview_quad);
            }
            // AzaharFrame vrqol: a toast (Quick Saved ...) in front of everything.
            Quad toast;
            if (hud.ToastQuad(LatestViewPose(), fs.predictedDisplayTime, toast, badge_anchor,
                              &toast_screens)) {
                slot_add(LayerSlots::Group::Toast, local_space, toast);
            }
            // AzaharFrame controls: the grip hint chip under the held screen.
            Quad hint;
            if (hud.HintQuad(fs.predictedDisplayTime, hint, LatestViewPose(), &toast_screens)) {
                slot_add(LayerSlots::Group::Hint, local_space, hint);
            }
            // AzaharFrame autosave: "Autosaved" over the top screen's corner
            Quad label;
            if (hud.LabelQuad(LatestViewPose(), label_top_ok, label_top_pose, label_top_size,
                              fs.predictedDisplayTime, label)) {
                slot_add(LayerSlots::Group::Label, local_space, label);
            }
            // AzaharFrame shaderbadge: "Preparing Shaders 3 / 9" in the main screen's corner
            Quad badge;
            bool badge_in_view = false;
            if (hud.BadgeQuad(LatestViewPose(), badge_anchor, fs.predictedDisplayTime, badge,
                              badge_in_view)) {
                slot_add(LayerSlots::Group::Badge, badge_in_view ? view_space : local_space, badge);
            }
        }
        // AzaharFrame vrqol: "Background: Passthrough". The room shows behind a transparent
        // projection layer when the frame is ended with the alpha blend mode.
        // AzaharVR xrept: XR_HTC_passthrough works with OPAQUE and no extra projection layer
        // (saving a precious layer in VIVE WAVE's 8-layer passthrough budget, and never passing
        // unsupported ALPHA_BLEND to an opaque-only runtime).
        XrCompositionLayerProjection passthrough_layer{};
        XrCompositionLayerProjectionView passthrough_views[2]{};
        bool passthrough = false;
        const bool htc_pt_on = ext_passthrough && htc_passthrough != XR_NULL_HANDLE;
        if (fs.shouldRender && hud.PassthroughActive(*this)) {
            passthrough = hud.PassthroughLayer(LatestViewPose(), local_space, passthrough_layer,
                                               passthrough_views);
        }
        // AzaharFrame vrvis: the controller models' projection layer over all that, and the
        // beams and pointer dots over the models (frame_xr/vis/visuals.h).
        const XrCompositionLayerBaseHeader* models_layer = nullptr;
        std::size_t models_at = quad_layers.size();
        top_quads.clear();
        if (ui) {
            ui->SetOccluders(std::move(occluders)); // AzaharFrame ctrlfront: for the next picture
        }
        const std::size_t max_layers = ui ? ui->MaxLayers() : 64;
        const std::size_t frame_limit =
            LayerSlots::PassthroughLayerLimitFor(runtime_name, htc_pt_on, max_layers);
        if (fs.shouldRender && ui) {
            // flash2: what comes before the Top group (its own slots from earlier frames are its
            // room, not in use).
            // projb: the projection screens' layer is the one projection layer (the models are
            // in it), counted as the passthrough square is.
            // AzaharVR xrept: count extension passthrough and any tighter passthrough cap so
            // TopLayers preserves the pointer dot first and drops spare beams before resizing.
            const bool proj_counted = proj_mode && proj_layer.layer && !passthrough;
            const std::size_t cap_reserve = max_layers > frame_limit ? max_layers - frame_limit : 0;
            const std::size_t before_top = htc_pt_on
                                               ? layer_slots.EssentialBefore(LayerSlots::Group::Top)
                                               : layer_slots.SizeBefore(LayerSlots::Group::Top);
            models_layer = ui->TopLayers(
                top_quads, screen_layers + before_top + (passthrough ? 1 : 0) +
                               (proj_counted ? 1 : 0) + (ext_passthrough ? 1 : 0) + cap_reserve);
            for (const Quad& q : top_quads) {
                slot_add(LayerSlots::Group::Top, local_space, q);
            }
        }
        if (proj_mode && proj_layer.layer) { // AzaharFrame projscreen (projb: before the budget)
            models_layer = proj_layer.layer;
        }
#ifdef XR_FB_composition_layer_settings
        XrCompositionLayerProjection mqsr_proj_layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        XrCompositionLayerSettingsFB mqsr_proj_settings = mqsr_settings;
        if (mqsr_active && models_layer &&
            models_layer->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
            mqsr_proj_layer = *reinterpret_cast<const XrCompositionLayerProjection*>(models_layer);
            mqsr_proj_settings.next = mqsr_proj_layer.next;
            mqsr_proj_layer.next = &mqsr_proj_settings;
            models_layer = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&mqsr_proj_layer);
        }
#endif
        // AzaharVR passthrough: "Background: Chroma Key": a key-coloured quad behind everything
        // (Virtual Desktop or OBS removes that colour), the first layer. Not where the projection
        // layer has the colour itself (proj_path.h PassCarriesKey).
        Quad key_quad;
        const bool key_in_layer = proj_layer.layer && proj_layer.keyed;
        const bool key_shown = fs.shouldRender && Vis::KeyQuadWanted(chroma_key, key_in_layer) &&
                               hud.KeyQuad(*this, key_color, key_quad);
        const XrCompositionLayerQuad key_layer =
            key_shown ? MakeQuad(view_space, key_quad) : XrCompositionLayerQuad{};
        if (fs.shouldRender) {
            // AzaharFrame flash: the slots in their fixed order, absent quads collapsed in place
            // (their own swapchain and rect, size ~0: the compositor draws nothing of them). The
            // models' layer goes before the first Top slot. Within the runtime's limit, less the
            // screens and the one projection layer.
            const std::size_t projection = models_layer || passthrough ? 1 : 0;
            const std::size_t taken =
                screen_layers + projection + (key_shown ? 1 : 0) + (ext_passthrough ? 1 : 0);
            const std::size_t room = frame_limit > taken ? frame_limit - taken : 0;
            layer_slots.End(room, slot_out, [](SlotQuad& s) {
                s.quad.size = {s.quad.size.width * LayerSlots::kCollapse,
                               s.quad.size.height * LayerSlots::kCollapse};
            });
            models_at = screen_layers;
            slots_present_last = 0; // fixa: for Motion Clarity's backing room (BackingRoom)
            projection_last = projection != 0;
            for (const auto& o : slot_out) {
                quad_layers.push_back(MakeQuad(o.quad.space, o.quad.quad));
                if (o.group < LayerSlots::Group::Top) {
                    models_at++;
                }
                if (o.present) {
                    slots_present_last++;
                }
            }
        }
        if (proj_mode && proj_layer.layer && proj_placed) { // AzaharFrame projscreen
            models_at = proj_at; // in the top screen's place
        }
        // AzaharFrame vis: one projection layer a frame (vis/layer_plan.h). With the models
        // showing, their layer stands in for the passthrough square; the blend mode stays.
        Vis::AssembleLayers(
            layer_ptrs,
            passthrough ? reinterpret_cast<const XrCompositionLayerBaseHeader*>(&passthrough_layer)
                        : nullptr,
            models_layer, models_at, quad_layers.size(),
            [&](std::size_t i) { return quad_layers[i].Header(); });
        XrCompositionLayerPassthroughFB fb_pt_layer{XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB};
        XrCompositionLayerPassthroughHTC htc_pt_layer{XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_HTC};
        if (ext_passthrough) {
            if (fb_passthrough_layer) {
                fb_pt_layer.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
                fb_pt_layer.space = XR_NULL_HANDLE;
                fb_pt_layer.layerHandle = fb_passthrough_layer;
                layer_ptrs.insert(
                    layer_ptrs.begin(),
                    reinterpret_cast<const XrCompositionLayerBaseHeader*>(&fb_pt_layer));
            } else if (htc_passthrough) {
                // AzaharVR xrept: no flags, as WiVRn's client has it on Vive headsets (with the
                // alpha bit the XR Elite's GPU stopped about a second in, issue #7's logs).
                htc_pt_layer.layerFlags = 0;
                htc_pt_layer.space = XR_NULL_HANDLE;
                htc_pt_layer.passthrough = htc_passthrough;
                htc_pt_layer.color = {XR_TYPE_PASSTHROUGH_COLOR_HTC, nullptr, 1.0f};
                layer_ptrs.insert(
                    layer_ptrs.begin(),
                    reinterpret_cast<const XrCompositionLayerBaseHeader*>(&htc_pt_layer));
            }
        } else if (key_shown) { // AzaharVR passthrough: under every other layer
            layer_ptrs.insert(layer_ptrs.begin(),
                              reinterpret_cast<const XrCompositionLayerBaseHeader*>(&key_layer));
        }
        if (quads_ignore_eye) {
            // AzaharVR: what is left with a quad for each eye (the bottom screen's 3D, Kid
            // Icarus's powers): the left eye's alone, which this runtime shows to both eyes. Sent
            // with the right eye's as well, each eye would see the two over each other.
            std::erase_if(layer_ptrs, [](const XrCompositionLayerBaseHeader* l) {
                if (l->type == XR_TYPE_COMPOSITION_LAYER_QUAD) {
                    return reinterpret_cast<const XrCompositionLayerQuad*>(l)->eyeVisibility ==
                           XR_EYE_VISIBILITY_RIGHT;
                }
                if (l->type == XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR) {
                    return reinterpret_cast<const XrCompositionLayerCylinderKHR*>(l)
                               ->eyeVisibility == XR_EYE_VISIBILITY_RIGHT;
                }
                return false;
            });
        }
        if (layer_ptrs.size() > frame_limit) {
            // Never more than the runtime takes: xrEndFrame would drop the whole frame.
            static int said = 0;
            if (said++ < 5) {
                LOG_WARNING(Frontend, "xr: {} layers, the runtime takes {}: the last ones dropped",
                            layer_ptrs.size(), frame_limit);
            }
            layer_ptrs.resize(frame_limit);
        }
        if (fs.shouldRender && layer_ptrs.size() >= layers_most) { // flash2: for the log
            layers_most = layer_ptrs.size();
            layers_most_screens = screen_layers;
        }
        XrFrameEndInfo ei{XR_TYPE_FRAME_END_INFO};
        ei.displayTime = fs.predictedDisplayTime;
        const bool alpha_blend = alpha_blend_supported && passthrough;
        ei.environmentBlendMode = alpha_blend ? XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND
                                              : XR_ENVIRONMENT_BLEND_MODE_OPAQUE; // AzaharFrame vrqol
        // AzaharVR passthrough fix: what the room gets, once per change (owner's black-screen report).
        if (fs.shouldRender) {
            static int logged_pt = -1;
            // AzaharVR pcpt: the square and the key quad count too (the square under the opaque
            // blend mode: AZAHARFRAME_XR_PASSTHROUGH_ALPHA), and Chroma Key is named.
            const int pt = (alpha_blend ? 1 : 0) + (models_layer ? 2 : 0) + (htc_pt_on ? 4 : 0) +
                           (passthrough ? 8 : 0) + (key_shown ? 16 : 0) + (key_in_layer ? 32 : 0);
            if (pt != logged_pt) {
                logged_pt = pt;
                const u32 bg = Settings::values.vr_background.GetValue();
                LOG_INFO(Frontend,
                         "xr: background: {}, blend mode {}, projection layer: {}{}{}",
                         bg == ST::kBackgroundPassthrough ? "Passthrough"
                         : bg == ST::kBackgroundChromaKey ? "Chroma Key"
                                                          : "Black",
                         alpha_blend ? "alpha_blend" : "opaque",
                         models_layer ? "the models/screens layer"
                         : passthrough ? "the transparent square" : "none",
                         key_shown      ? ", key quad first"
                         : key_in_layer ? ", with the key colour in it"
                                        : "",
                         passthrough && !alpha_blend ? " (alpha under the opaque blend mode)" : "");
            }
        }
        ei.layerCount = static_cast<uint32_t>(layer_ptrs.size());
        ei.layers = layer_ptrs.empty() ? nullptr : layer_ptrs.data();
        phases.layers_ms = Ms(Clock::now() - mark);
        mark = Clock::now();
        Watchdog::Beat("xrEndFrame (with the queue lock)");
        r = queue_lock.With([&] { return xr.xrEndFrame(session, &ei); });
        FrameEnds::Get().Note(); // AzaharVR
        phases.end_lock_ms = QueueLock::LastWaitUs() / 1000.0;
        phases.end_ms = Ms(Clock::now() - mark) - phases.end_lock_ms;
        HangWatch::Call("xrEndFrame", phases.end_ms + phases.end_lock_ms); // AzaharFrame hangwatch
        bfi_second.end_max_ms = std::max(bfi_second.end_max_ms, phases.end_ms); // AzaharFrame bfidr
        if (XR_FAILED(r)) {
            stats.end_frame_errors++;
            static int logged = 0;
            if (logged++ < 10) {
                LOG_ERROR(Frontend, "xr: xrEndFrame: {}", ResultName(r));
            }
        }
        stats.display_frames++;
        // AzaharFrame imglag: what this xrEndFrame carried (still under the screens lock, so no
        // release came between): with the image lag, the picture on view on the next refresh.
        sent_serial =
            ImageLag::SentAfterEnd(top_carried, fs.shouldRender, XR_SUCCEEDED(r), top_serial);
        if (sent_serial == 0 && screens_state.Live()) { // counted while a game is on view
            none_sent[static_cast<std::size_t>(
                ImageLag::WhyNoneSent(fs.shouldRender, XR_SUCCEEDED(r)))]++;
        }
        if (!set_release && releasing.load() > 0) {
            serial_trailing++; // a release outside the lock was in progress
        }
        {
            // AzaharFrame pacing: the game frame this frame showed (the parity gate, the log).
            uint64_t shown_serial = 0;
            for (std::size_t i = 0; i < kScreens; i++) {
                const ScreenChain& chain = LayerChain(i); // AzaharFrame flash3: as the layers
                if (chain.handle && chain.has_image) {
                    shown_serial = std::max(shown_serial, chain.frame_serial);
                }
            }
            pacing.NoteLatch(shown_serial, fs.predictedDisplayPeriod,
                             fs.shouldRender && screens_state.Live() && XR_SUCCEEDED(r));
        }

        const auto log_now = Clock::now();
        const double since = std::chrono::duration<double>(log_now - last_log).count();
        if (since >= 1.0) {
            LogSummary(since, wait_count ? wait_sum_ms / wait_count : 0.0, wait_max_ms, worst);
            pacing.Second(since); // AzaharFrame pacing
            if (layer_slots.Resets() != slots_logged_resets) {
                layers_logged_most = 0; // flash2: a new list
            }
            if (layer_slots.Added() != slots_logged_added ||
                layer_slots.Dropped() != slots_logged_dropped ||
                layer_slots.Resets() != slots_logged_resets ||
                layers_most > layers_logged_most) { // AzaharFrame flash
                // flash2: and the most layers a frame carried in the last second (the screens
                // with Motion Clarity's backing, the slots, the controllers' projection layer)
                // against the runtime's limit; again when a list carries more than it said.
                LOG_INFO(Frontend,
                         "xr: layer slots: {} after the screens ({} made, {} dropped over the "
                         "runtime's limit, {} lists since the start); at most {} layers of {} "
                         "({} of them screens) in the last second",
                         layer_slots.Size(), layer_slots.Added(), layer_slots.Dropped(),
                         layer_slots.Resets(), layers_most, ui ? ui->MaxLayers() : 0,
                         layers_most_screens);
                slots_logged_added = layer_slots.Added();
                slots_logged_dropped = layer_slots.Dropped();
                slots_logged_resets = layer_slots.Resets();
                layers_logged_most = std::max(layers_logged_most, layers_most);
            }
            layers_most = layers_most_screens = 0;
            if (const std::string line = clarity_log.Second(
                    clarity.Mean(), fs.predictedDisplayPeriod, flash_backing,
                    clarity.Hitches()); // AzaharFrame flash3
                !line.empty()) {
                LOG_INFO(Frontend, "xr: {}", line); // AzaharFrame flash
            }
            poll_test_switches(); // AzaharFrame integ9
            last_log = log_now;
            wait_sum_ms = wait_max_ms = 0.0;
            wait_count = 0;
            worst = {};
        }
    }
    Watchdog::Idle();
    running = false;
    loop_alive = false;
    LOG_INFO(Frontend, "xr: frame loop ended (state {})", StateName(state.load()));
}

// ---- Public API ------------------------------------------------------------

namespace {
StartProblem g_start_problem = StartProblem::None; // AzaharVR
} // namespace

StartProblem LastStartProblem() {
    return g_start_problem;
}

bool Start(const StartOptions& options) {
    if (g_runtime) {
        return true;
    }
    auto rt = std::make_unique<Runtime>();
    g_start_problem = StartProblem::None;
    if (!rt->CreateInstance(options)) {
        g_start_problem = rt->start_problem; // AzaharVR
        LOG_ERROR(Frontend, "xr: no XR instance; running flat");
        return false;
    }
    if (options.vr && !rt->CreateSession()) {
        LOG_ERROR(Frontend, "xr: no VR session now; flat (the VR / flat chord tries again)");
        rt->want_vr = false;
    } else if (!options.vr) {
        LOG_INFO(Frontend, "xr: starting flat (instance and device made, no session)");
    }
    if (!rt->has_session) {
        Settings::frame_flat_mono = true; // games draw one eye for the window
    }
    g_runtime = std::move(rt);
    VideoCore::SetXrScreenSink(g_runtime.get());
    Immersive::Install(); // AzaharFrame immersive mode; before the XR thread reads its state
    DynamicResolution::Install(); // AzaharFrame menuux
    g_runtime->StartThread();
    LOG_INFO(Frontend, "xr: started");
    return true;
}

void Shutdown() {
    if (!g_runtime) {
        return;
    }
    LOG_INFO(Frontend, "xr: shutting down");
    VideoCore::SetXrScreenSink(nullptr);
    g_runtime->StopThread();
    if (g_runtime->loop_abandoned) {
        // AzaharFrame flat2: the stuck loop may still use all of it: left as it is (the process
        // is ending).
        static_cast<void>(g_runtime.release());
        Settings::frame_flat_mono = false;
        return;
    }
    Immersive::Uninstall(); // AzaharFrame immersive mode
    DynamicResolution::Uninstall(); // AzaharFrame menuux
    Optimize::Cancel(); // AzaharVR
    UiSound::Shutdown();
    g_runtime->Destroy();
    g_runtime.reset();
    Settings::frame_flat_mono = false;
}

bool IsStarted() {
    return g_runtime != nullptr;
}

bool HasExtension(const char* name) {
    return g_runtime && g_runtime->HasExtension(name);
}

bool SetVr(bool vr) {
    auto* rt = GetRuntime();
    if (!rt || !rt->loop_alive || (vr && rt->lost)) { // AzaharFrame flat: no runtime, no VR
        return false;
    }
    if (rt->want_vr.exchange(vr) != vr) {
        LOG_INFO(Frontend, "xr: {} asked for", vr ? "VR" : "flat");
    } else if (vr && !rt->has_session) {
        // AzaharFrame flatfix: asked again before the loop made the session: say why it waits.
        const double stalled = Watchdog::FlatStalledSeconds();
        if (stalled >= 3.0) {
            LOG_ERROR(Frontend, "xr: VR asked for again, but the frame loop has not ticked for "
                                "{:.1f} s ({})",
                      stalled, rt->loop_phase.load());
        } else {
            LOG_INFO(Frontend, "xr: VR asked for again; the frame loop is making the session ({})",
                     rt->loop_phase.load());
        }
    }
    return true;
}

bool WantsVr() {
    auto* rt = GetRuntime();
    return rt && rt->want_vr;
}

bool VrShowing() {
    auto* rt = GetRuntime();
    return rt && rt->loop_alive && rt->has_session;
}

void SetFlatInput(FlatInputSource source) {
    if (auto* rt = GetRuntime(); rt && rt->ui) {
        rt->ui->SetFlatInput(std::move(source));
    }
}

int AddFrameCallback(FrameCallback callback) {
    auto* rt = GetRuntime();
    if (!rt) {
        return 0;
    }
    std::scoped_lock lock{rt->callbacks_mutex};
    const int id = rt->next_id++;
    rt->frame_callbacks.emplace(id, std::move(callback));
    return id;
}

void RemoveFrameCallback(int id) {
    if (auto* rt = GetRuntime()) {
        std::scoped_lock lock{rt->callbacks_mutex};
        rt->frame_callbacks.erase(id);
    }
}

int AddStateCallback(StateCallback callback) {
    auto* rt = GetRuntime();
    if (!rt) {
        return 0;
    }
    std::scoped_lock lock{rt->callbacks_mutex};
    const int id = rt->next_id++;
    rt->state_callbacks.emplace(id, std::move(callback));
    return id;
}

void RemoveStateCallback(int id) {
    if (auto* rt = GetRuntime()) {
        std::scoped_lock lock{rt->callbacks_mutex};
        rt->state_callbacks.erase(id);
    }
}

int AddQuad(const Quad& quad) {
    auto* rt = GetRuntime();
    if (!rt) {
        return 0;
    }
    std::scoped_lock lock{rt->quads_mutex};
    static int next = 1;
    const int id = next++;
    rt->quads.emplace(id, quad);
    return id;
}

bool SetQuad(int id, const Quad& quad) {
    auto* rt = GetRuntime();
    if (!rt) {
        return false;
    }
    std::scoped_lock lock{rt->quads_mutex};
    auto it = rt->quads.find(id);
    if (it == rt->quads.end()) {
        return false;
    }
    it->second = quad;
    return true;
}

void RemoveQuad(int id) {
    if (auto* rt = GetRuntime()) {
        std::scoped_lock lock{rt->quads_mutex};
        rt->quads.erase(id);
    }
}

VideoCore::XrContentPose ShownContentPose() {
    if (auto* rt = GetRuntime()) {
        std::scoped_lock lock{rt->content_mutex};
        return rt->shown_content;
    }
    return {};
}

ImageLag::OnView PictureOnView() { // AzaharFrame imglag
    if (auto* rt = GetRuntime()) {
        return ImageLag::PictureOnView(ShownPictures(), rt->sent_serial.load(),
                                       rt->image_lag.load());
    }
    return {};
}

ImageLag::Counts ImageLagCounts() { // AzaharFrame imglag
    ImageLag::Counts c;
    if (auto* rt = GetRuntime()) {
        for (std::size_t i = 0; i < ImageLag::kNoneSentKinds; i++) {
            c.none_sent[i] = rt->none_sent[i].load();
        }
        c.missed_refreshes = rt->missed_refreshes.load();
        c.serial_trailing = rt->serial_trailing.load();
    }
    return c;
}

uint32_t ImageLagInEffect() { // AzaharFrame imglag
    if (auto* rt = GetRuntime()) {
        return rt->image_lag.load();
    }
    return ImageLag::kDefaultLag;
}

std::array<ShownPicture, kShownPictures> ShownPictures() { // AzaharFrame heldquad
    std::array<ShownPicture, kShownPictures> out{};
    if (auto* rt = GetRuntime()) {
        std::scoped_lock lock{rt->content_mutex};
        for (std::size_t i = 0; i < kShownPictures; i++) {
            out[i] = rt->shown_pictures[(rt->shown_next + kShownPictures - 1 - i) % kShownPictures];
        }
    }
    return out;
}

ViewPose LatestViewPose() {
    if (auto* rt = GetRuntime()) {
        std::scoped_lock lock{rt->pose_mutex};
        return rt->view_pose;
    }
    return {};
}

void ShowToast(Toast kind) {
    if (auto* rt = GetRuntime()) {
        rt->hud.ShowToast(kind);
    }
}

void ShowAutosaved() { // AzaharFrame autosave
    if (auto* rt = GetRuntime()) {
        rt->hud.ShowAutosaved();
    }
}

void SetShaderBadge(const std::string& text, float progress) { // AzaharFrame shaderbadge
    if (auto* rt = GetRuntime()) {
        rt->hud.SetShaderBadge(text, progress);
    }
}

void ShowToastText(const std::string& text, ToastTime time) {
    if (auto* rt = GetRuntime()) {
        rt->hud.ShowToastText(text, time);
    }
}

void HideToastText(const std::string& text) {
    if (auto* rt = GetRuntime()) {
        rt->hud.HideToastText(text);
    }
}

void ShowHint(const std::string& text, const XrPosef& pose, float width_m) {
    if (auto* rt = GetRuntime()) {
        rt->hud.ShowHint(text, pose, width_m);
    }
}

void SetFastForwardShown(bool on) {
    if (auto* rt = GetRuntime()) {
        rt->hud.ShowToast(on ? Toast::FastForward : Toast::NormalSpeed);
    }
}

bool PassthroughSupported() {
    auto* rt = GetRuntime();
    return rt && rt->PassthroughSupported();
}

std::string RuntimeName() {
    auto* rt = GetRuntime();
    return rt ? rt->runtime_name : std::string{};
}

void SetFrontendHooks(FrontendHooks hooks) {
    if (auto* rt = GetRuntime(); rt && rt->ui) {
        rt->ui->SetFrontendHooks(std::move(hooks));
    }
}

void SetGameRunning(bool running) {
    // AzaharFrame ui2: each game (Restart too, which never stops the screens) starts from the
    // setting, without what the last one learnt.
    DynamicResolution::Reset();
    if (!running) {
        SetRumble(0.0f);
    }
    if (auto* rt = GetRuntime(); rt && rt->ui) {
        rt->ui->SetGameRunning(running);
    }
}

void SetLibraryDirs(const std::vector<LibraryDir>& dirs) {
    if (auto* rt = GetRuntime(); rt && rt->ui) {
        rt->ui->SetLibraryDirs(dirs);
    }
}

void SetHomePanel(std::function<void(const HomePanelEvent&)> on_event) {
    if (auto* rt = GetRuntime(); rt && rt->ui) {
        rt->ui->SetHomePanel(std::move(on_event));
    }
}

void SetHomePanelImage(std::shared_ptr<const HomePanelImage> image) {
    if (auto* rt = GetRuntime(); rt && rt->ui) {
        rt->ui->SetHomePanelImage(std::move(image));
    }
}

void SetHomePanelListNav(bool enabled) { // AzaharFrame gamelist
    if (auto* rt = GetRuntime(); rt && rt->ui) {
        rt->ui->SetHomePanelListNav(enabled);
    }
}

void SetInGameMenu(bool open) {
    if (auto* rt = GetRuntime(); rt && rt->ui) {
        rt->ui->SetInGameMenu(open);
    }
}

void SetFlatVrPrompt(bool open) { // AzaharFrame flat
    if (auto* rt = GetRuntime(); rt && rt->ui) {
        rt->ui->SetFlatVrPrompt(open);
    }
}

void SetInGameMenuWindow(bool window) { // AzaharFrame tabmenu
    if (auto* rt = GetRuntime(); rt && rt->ui) {
        rt->ui->SetInGameMenuWindow(window);
    }
}

void SetInGameMenuInfo(const std::string& title, const std::vector<MenuSaveSlot>& slots,
                       bool per_game) {
    if (auto* rt = GetRuntime(); rt && rt->ui) {
        rt->ui->SetInGameMenuInfo(title, slots, per_game);
    }
}

XrInstance Instance() {
    return g_runtime ? g_runtime->instance : XR_NULL_HANDLE;
}

XrSystemId System() {
    return g_runtime ? g_runtime->system : XR_NULL_SYSTEM_ID;
}

XrSession Session() {
    return g_runtime ? g_runtime->session : XR_NULL_HANDLE;
}

XrSwapchain ScreenSwapchain(VideoCore::XrScreen screen) {
    if (auto* rt = GetRuntime()) {
        std::scoped_lock lock{rt->screens_mutex};
        return rt->screens[static_cast<std::size_t>(screen)].handle;
    }
    return XR_NULL_HANDLE;
}

void SetCoreCapabilities(const Common::AltCore::Capabilities& caps) {
    {
        std::scoped_lock lock{g_caps_mutex};
        g_caps = caps;
    }
    if (auto* rt = GetRuntime()) {
        rt->SetTopStereo(caps.screens.top_stereo);
    }
    if (!caps.has_dynamic_resolution) {
        DynamicResolution::Reset();
    }
    if (caps.kind == Common::AltCore::CoreKind::N3DS) {
        SetDsHeld({}); // the game stopped
    }
}

Common::AltCore::Capabilities GetCoreCapabilities() {
    std::scoped_lock lock{g_caps_mutex};
    return g_caps;
}

void UpdateCoreScreenMetrics(const Common::AltCore::ScreenMetrics& metrics) {
    {
        std::scoped_lock lock{g_caps_mutex};
        g_caps.screens = metrics;
    }
    // SetTopStereo is AltXrRenderer's while a game runs (Layer Depth)
}

void SetAltInputSink(Common::AltCore::InputSink sink) {
    std::scoped_lock lock{g_alt_input_mutex};
    g_alt_input_sink = std::move(sink);
}

bool HasAltInputSink() {
    std::scoped_lock lock{g_alt_input_mutex};
    return static_cast<bool>(g_alt_input_sink);
}

void DeliverAltInput(const Common::AltCore::InputState& state) {
    Common::AltCore::InputSink sink;
    {
        std::scoped_lock lock{g_alt_input_mutex};
        sink = g_alt_input_sink;
    }
    if (sink) {
        sink(state);
    }
}

void SetRumble(float strength) {
    const float clamped = std::isfinite(strength) ? std::clamp(strength, 0.0f, 1.0f) : 0.0f;
    g_rumble_strength.store(clamped, std::memory_order_relaxed);
}

float GetRumbleStrength() {
    return g_rumble_strength.load(std::memory_order_relaxed);
}

void SetDsHeld(const DsHeld& held) {
    std::scoped_lock lock{g_ds_held_mutex};
    g_ds_held = held;
}

DsHeld GetDsHeld() {
    std::scoped_lock lock{g_ds_held_mutex};
    return g_ds_held;
}

} // namespace FrameXr
