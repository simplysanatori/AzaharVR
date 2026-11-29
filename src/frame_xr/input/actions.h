// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include "frame_xr/xr_includes.h" // AzaharFrame: OpenXR without prototypes
#include "frame_xr/input/input_frame.h"

// AzaharFrame
// The OpenXR side of the controller input: one action set with the Steam Frame controller
// bindings, read once per display frame into a plain InputFrame. Everything here must run on the
// XR thread (the one that calls xrWaitFrame / xrSyncActions).
namespace FrameXr::Input {

class Actions {
public:
    /// Instance extension that provides /interaction_profiles/valve/frame_controller. The XR core
    /// enables it at xrCreateInstance when the runtime lists it (without it the Frame controllers
    /// are translated into another profile and the D-pad, View and bumpers are missing).
    static constexpr const char* kFrameControllerExtension =
        "XR_VALVE_frame_controller_interaction";

    Actions() = default;
    ~Actions();
    Actions(const Actions&) = delete;
    Actions& operator=(const Actions&) = delete;

    /// Creates the action set and actions and suggests the bindings. Call after xrCreateInstance
    /// and before xrAttachSessionActionSets (Attach does that). `has_frame_controller` is whether
    /// kFrameControllerExtension was enabled. Returns false when an action could not be made.
    /// AzaharVR: `has_focus3` is whether XR_HTC_vive_focus3_controller_interaction was enabled,
    /// and `has_touch_plus` is whether XR_META_touch_controller_plus was enabled.
    /// PC builds (AZAHARVR_PC) also suggest the Index and Vive Focus 3 bindings and read the
    /// Index trackpads; standalone Quest builds (AZAHARVR_QUEST) also suggest Touch Plus and
    /// Focus 3; the Frame's build makes exactly the actions and suggestions it did.
    bool Create(XrInstance instance, bool has_frame_controller, bool has_focus3 = false,
                bool has_touch_plus = false);

    /// AzaharVR: the interaction profile the runtime uses for the right controller (else the left
    /// one), as a path ("/interaction_profiles/oculus/touch_controller"); empty for none. Call
    /// after the session's action sets are attached (after InteractionProfileChanged).
    std::string CurrentProfile(XrSession session) const;

    /// Creates the aim spaces and attaches the action set to the session. The session may attach
    /// action sets only once: if the XR core has its own action sets, attach them all in one call using
    /// action_set() instead and call CreateSpaces().
    bool Attach(XrSession session);

    /// Only the aim spaces (when the XR core attaches the action sets itself).
    bool CreateSpaces(XrSession session);

    /// The action set, for a caller that attaches several action sets in one call.
    XrActionSet action_set() const {
        return action_set_;
    }

    /// xrSyncActions for the action set (skip with sync = false if the caller synced already, with
    /// action_set() among the active sets), then reads every action and locates the aim spaces
    /// relative to `base` at `time`. Returns false when the sync failed; `out` is then left
    /// unchanged. AzaharFrame ctrlglitch: with `ahead` above 0, also at `time + ahead`
    /// (HandInput::aim_ahead).
    bool Sync(XrSession session, XrSpace base, XrTime time, InputFrame& out, bool sync = true,
              XrDuration ahead = 0);

    void Destroy();

    /// AzaharVR foveation: make the eye gaze pose action (XR_EXT_eye_gaze_interaction) in Create.
    /// Set before Create, only with that extension enabled.
    bool gaze_wanted = false;

    /// AzaharVR foveation: where the eyes look in `view_space` at `time`, as the tangents of the
    /// gaze direction (x / -z, y / -z). False when there is no valid gaze this frame.
    bool LocateGaze(XrSession session, XrSpace view_space, XrTime time, float& tan_x,
                    float& tan_y);

    /// AzaharFrame kiugyro: a haptic pulse on one controller (0 left, 1 right): Light Gun's recoil.
    /// The frequency is the runtime's. False when the runtime has no haptics bound.
    bool Pulse(XrSession session, int hand, int64_t duration_ns, float amplitude);

    /// Stops any active haptic feedback on one controller (0 left, 1 right).
    bool StopHaptic(XrSession session, int hand);

private:
    struct Impl;
    Impl* impl_ = nullptr;
    XrActionSet action_set_ = XR_NULL_HANDLE;
};

} // namespace FrameXr::Input
