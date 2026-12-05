// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Synthetic Stereo 3D for 2D-only (1-eye) Nintendo 3DS games (inspired by PCSX2 Stereoscopic).
//
// Activates ONLY when:
//   1. The player opts in (`vr_synthetic_3d` per-game switch), AND
//   2. `FrameTrace` confirms the game is drawing a single monoscopic world eye (`eyes == 1`), AND
//   3. 3D Depth > 0.
//
// Never interferes with 3DS titles that already render native 2-eye stereo.
// Uses Common::StereoProjection for multi-projection alignment, VideoCore::HudSpacing for 2D/UI
// & full-screen-pass protection + independent HUD Depth, and half-texel UV clamping for packed
// side-by-side PostFX targets.

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string_view>

#include "common/diorama_layers.h"
#include "common/stereo_projection.h"
#include "video_core/vr_hud_spacing.h"

namespace VideoCore::SyntheticStereo {

/// Default maximum horizontal clip-space shift per eye (prevents uncomfortable wall-eyed stereo).
inline constexpr float kDefaultIpdCapNdc = 0.065f;
/// Maximum separation scale at 100% 3D Depth.
inline constexpr float kMaxSeparationNdc = 0.055f;

/// Runtime parameters for one synthetic stereo pass.
struct Params {
    float separation_ndc = 0.0f;  ///< Base horizontal separation (half-screen NDC units)
    float convergence_w = 4.0f;   ///< Zero-parallax clip w
    float ipd_cap_ndc = kDefaultIpdCapNdc;
    int hud_depth = 0;            ///< Independent HUD Depth (-50..+50)
    bool far_plane_hud = false;   ///< True when preset marks far-plane HUD
    bool right_eye = false;       ///< False = left eye (-), True = right eye (+)
};

/// Returns true only when Synthetic 3D should engage (never overrides native 2-eye 3DS games).
constexpr bool ShouldEngage(bool opt_in, int detected_eyes, uint32_t depth_pct) {
    return opt_in && detected_eyes == 1 && depth_pct > 0;
}

/// Converts 3D Depth percentage [0..100] into base per-eye separation in NDC.
constexpr float SeparationFromDepthPct(uint32_t depth_pct) {
    const uint32_t clamped = depth_pct > 100u ? 100u : depth_pct;
    return kMaxSeparationNdc * (static_cast<float>(clamped) / 100.0f);
}

/// Applies synthetic stereo vertex displacement to a 3DS PICA200 clip-space vertex.
/// Note: the 3DS top screen framebuffer is drawn rotated 90 degrees, so `p.y` is horizontal across
/// and `p.x` is vertical up/down (matching `vr_hud_spacing.h` and `glsl_shader_gen.cpp`).
///
/// - 2D/HUD vertices (`|w - 1| < kFlatW` or far-plane HUD) skip world parallax and instead apply
///   independent `hud_depth` (leaving full-screen masks/PostFX passes completely untouched).
/// - 3D perspective vertices (`w > 0`) align via `ref_proj` (when valid) and shift horizontally:
///   `p.y += clamp(eye_sign * sep * (1 - convergence / eff_w), -ipd_cap, +ipd_cap) * p.w`.
HudSpacing::Clip ApplyVertex(HudSpacing::Clip p, const Params& params,
                             const Common::StereoProjection::ProjectionLine* ref_proj = nullptr);

/// Half-texel UV clamp for packed side-by-side stereo render targets (inspired by PCSX2's
/// GSPackedStereo). Prevents bloom/blur/outline PostFX from bleeding across the center seam.
inline float ClampPackedStereoU(float u, bool right_eye, uint32_t full_width_px) {
    if (full_width_px < 4u || !std::isfinite(u)) {
        return std::clamp(u, 0.0f, 1.0f);
    }
    const float half_texel = 0.5f / static_cast<float>(full_width_px);
    const float lo = right_eye ? (0.5f + half_texel) : half_texel;
    const float hi = right_eye ? (1.0f - half_texel) : (0.5f - half_texel);
    return std::clamp(u, lo, hi);
}

/// Smooth auto-convergence tracker (log-w mean minus 1 std dev, EMA slew-limited per frame).
class AutoConvergence {
public:
    static constexpr float kMinW = 0.5f;
    static constexpr float kMaxW = 4095.0f;
    static constexpr float kSlewAlpha = 0.08f;

    void Reset();
    void BeginFrame();
    void AddVertexW(float w);
    float EndFrame();

    float Current() const {
        return smoothed;
    }

private:
    uint64_t count = 0;
    double sum_log = 0.0;
    double sum_sq = 0.0;
    float smoothed = 4.0f;
    bool initialized = false;
};

/// Comma-separated convergence preset cycler (0 = Auto, >0 = fixed w).
struct ConvergencePresets {
    static constexpr std::size_t kMax = 12;
    std::array<float, kMax> values{0.0f, 2.0f, 4.0f, 8.0f, 16.0f};
    std::size_t count = 5;
    std::size_t index = 0;

    void Parse(std::string_view csv);
    float Current() const {
        return count > 0 ? values[index % count] : 0.0f;
    }
    float Next() {
        if (count == 0) {
            return 0.0f;
        }
        index = (index + 1) % count;
        return values[index];
    }
};

/// Lock-free state shared between FrameTrace (emulation thread), VR menu (XR thread), and
/// Vulkan rasterizer.
struct Shared {
    std::atomic<uint32_t> mode{0}; ///< vr_synthetic_3d: 0 Off, 1 Depth Shift, 2 True 3D
    std::atomic<int> detected_eyes{0}; ///< Updated by FrameTrace::Latch (0, 1, or 2)
    std::atomic<uint32_t> depth_pct{50};
    std::atomic<int> hud_depth{0};
    std::atomic<float> fixed_convergence{0.0f}; ///< 0 = Auto
    std::atomic<Common::Diorama::DebugTint> debug_tint{Common::Diorama::DebugTint::Off};

    bool IsEngaged() const {
        return ShouldEngage(mode.load(std::memory_order_relaxed) != 0,
                            detected_eyes.load(std::memory_order_relaxed),
                            depth_pct.load(std::memory_order_relaxed));
    }
};

inline Shared& Get() {
    static Shared shared;
    return shared;
}

} // namespace VideoCore::SyntheticStereo
