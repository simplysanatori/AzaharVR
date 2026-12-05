// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// VR Laser Layer Picker & per-game 3D Diorama profile persistence.
// Lets the player point a VR controller beam directly at any game layer on screen, highlights
// that layer live in the headset, adjusts its depth with the thumbstick, and saves per-game
// overrides cleanly beside the game's settings.

#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

#include "common/diorama_layers.h"

namespace FrameXr::Vis {

/// Result of pointing the VR beam at normalized screen coordinates `(u, v)` in [0, 1] x [0, 1]
/// (origin top-left, matching screen UV space).
struct DioramaPickHit {
    bool hit = false;
    uint32_t layer_index = 0;
    uint8_t layer_id = 0;
    uint16_t owner_id = Common::Diorama::kOwnerNone;
    uint32_t pixel_x = 0;
    uint32_t pixel_y = 0;
};

/// Persisted per-game 3D Diorama profile (simple human-readable key=value file).
struct DioramaProfile {
    Common::Diorama::StereoStyle style = Common::Diorama::StereoStyle::FlatStereo;
    Common::Diorama::VolumeMode volume = Common::Diorama::VolumeMode::Flat;
    Common::Diorama::AutoDepthMode auto_depth = Common::Diorama::AutoDepthMode::Off;
    bool invert_depth = false;
    std::array<float, Common::Diorama::kMaxLayers> layer_bias{};
};

/// Walks `stack` front-to-back at normalized screen coordinates `(u, v)` in [0, 1] and returns
/// the topmost opaque layer hit (skipping backdrop when `see_through_sky` is true).
DioramaPickHit PickDioramaLayer(const Common::Diorama::OwnedStack& stack, float u, float v,
                                bool see_through_sky = false);

/// Interactive VR Laser Picker session controller.
class DioramaPicker {
public:
    static constexpr float kMinBias = -0.50f;
    static constexpr float kMaxBias = 0.50f;
    static constexpr float kDeadzone = 0.18f;
    static constexpr float kSpeedPerSec = 0.45f;

    /// Updates hover state from current beam UV `(u, v)`.
    DioramaPickHit Hover(const Common::Diorama::OwnedStack& stack, float u, float v,
                         bool see_through_sky = false);

    /// Locks/unlocks the currently hovered layer for thumbstick depth adjustment.
    void SetLocked(bool lock);
    bool IsLocked() const {
        return locked && selected.hit;
    }
    const DioramaPickHit& Selected() const {
        return selected;
    }

    /// Nudges the selected layer's depth bias by `stick_y` in [-1, 1] over `dt_sec`.
    /// Returns the updated bias value, and mirrors it into `Common::Diorama::Get().layer_depth_bias`.
    float NudgeDepth(float stick_y, float dt_sec,
                     std::array<float, Common::Diorama::kMaxLayers>& biases) const;

    /// Resets all layer depth biases to 0.
    static void ResetBiases(std::array<float, Common::Diorama::kMaxLayers>& biases);

    /// Writes `profile` atomically as a compact key=value file.
    static bool SaveProfile(const std::filesystem::path& path, const DioramaProfile& profile);

    /// Loads `profile` from disk (returns false if absent/unreadable; leaves defaults intact).
    static bool LoadProfile(const std::filesystem::path& path, DioramaProfile& profile);

private:
    DioramaPickHit selected{};
    bool locked = false;
};

} // namespace FrameXr::Vis
