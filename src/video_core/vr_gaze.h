// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR foveation: where the eyes look, in the eye picture's own coordinates (0..1, v down),
// for the shading rate image's centre. The XR thread publishes it (frame_xr/controls.cpp), the
// renderer reads it. Pure (unit-tested).

#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>

namespace VideoCore::Gaze {

enum class Source : int { None = 0, Meta = 1, Ext = 2 };

/// The picture the game's top screen makes in the view: 126 x 112 degrees, its middle 5.1 degrees
/// below the headset's forward direction (immersive.cpp's log line).
inline constexpr float kHalfTanX = 1.9626f; // tan(63 degrees)
inline constexpr float kHalfTanY = 1.4826f; // tan(56 degrees)
inline constexpr float kMiddleTanY = -0.0892f; // tan(-5.1 degrees)
/// Where straight ahead lands in the picture (the fixed centre).
inline constexpr float kForwardU = 0.5f;
inline constexpr float kForwardV = 0.5f + kMiddleTanY / (2.0f * kHalfTanY); // 0.47

inline std::atomic<float> g_half_tan_x{kHalfTanX};
inline std::atomic<float> g_half_tan_y{kHalfTanY};
inline std::atomic<float> g_middle_tan_y{kMiddleTanY};

/// Updates the active immersive top screen's half-angle tangents and vertical centre tangent so
/// eye gaze lands accurately for any screen size or game.
inline void SetScreen(float half_tan_x, float half_tan_y, float pitch_rad) {
    if (std::isfinite(half_tan_x) && half_tan_x > 0.1f && std::isfinite(half_tan_y) &&
        half_tan_y > 0.1f && std::isfinite(pitch_rad)) {
        g_half_tan_x.store(half_tan_x, std::memory_order_relaxed);
        g_half_tan_y.store(half_tan_y, std::memory_order_relaxed);
        g_middle_tan_y.store(std::tan(pitch_rad), std::memory_order_relaxed);
    }
}

/// A view direction as its tangents (x / -z, y / -z) to the picture's (u, v), v down.
inline void TanToPicture(float tx, float ty, float& u, float& v) {
    const float hx = g_half_tan_x.load(std::memory_order_relaxed);
    const float hy = g_half_tan_y.load(std::memory_order_relaxed);
    const float my = g_middle_tan_y.load(std::memory_order_relaxed);
    u = 0.5f + tx / (2.0f * hx);
    v = 0.5f - (ty - my) / (2.0f * hy);
}

inline std::atomic<bool> g_valid{false};
inline std::atomic<float> g_u{kForwardU};
inline std::atomic<float> g_v{kForwardV};
inline std::atomic<float> g_tan_x{0.0f}; ///< smoothed view-space gaze tangent x / -z
inline std::atomic<float> g_tan_y{0.0f}; ///< smoothed view-space gaze tangent y / -z
inline std::atomic<bool> g_top_valid{false}; ///< 3D gaze ray hit on the active top screen
inline std::atomic<float> g_top_u{0.5f};     ///< 0..1 across top screen (left -> right)
inline std::atomic<float> g_top_v{0.5f};     ///< 0..1 down top screen (top -> bottom)
inline std::atomic<int> g_source{0};
inline std::atomic<std::uint32_t> g_samples{0};       ///< frames asked
inline std::atomic<std::uint32_t> g_valid_samples{0}; ///< of them with a valid gaze
inline std::atomic<bool> g_available{false};          ///< headset runtime offers eye tracking
inline std::atomic<bool> g_fixed{false};              ///< the device foveates without a gaze
inline std::atomic<bool> g_wanted{false};             ///< foveation with gaze is on

/// One frame's gaze (a view direction as tangents, valid or not). Smoothed a little: a saccade
/// should not show coarse pixels where the eyes land.
inline void Publish(bool valid, float tx, float ty, Source source) {
    g_samples.fetch_add(1, std::memory_order_relaxed);
    if (!valid || !std::isfinite(tx) || !std::isfinite(ty)) {
        g_valid.store(false, std::memory_order_relaxed);
        return;
    }
    g_valid_samples.fetch_add(1, std::memory_order_relaxed);
    float u, v;
    TanToPicture(tx, ty, u, v);
    u = std::fmin(std::fmax(u, -0.1f), 1.1f);
    v = std::fmin(std::fmax(v, -0.1f), 1.1f);
    float stx = tx;
    float sty = ty;
    if (g_valid.load(std::memory_order_relaxed)) { // exponential smoothing
        constexpr float kKeep = 0.5f;
        u = kKeep * g_u.load(std::memory_order_relaxed) + (1.0f - kKeep) * u;
        v = kKeep * g_v.load(std::memory_order_relaxed) + (1.0f - kKeep) * v;
        stx = kKeep * g_tan_x.load(std::memory_order_relaxed) + (1.0f - kKeep) * stx;
        sty = kKeep * g_tan_y.load(std::memory_order_relaxed) + (1.0f - kKeep) * sty;
    }
    g_u.store(u, std::memory_order_relaxed);
    g_v.store(v, std::memory_order_relaxed);
    g_tan_x.store(stx, std::memory_order_relaxed);
    g_tan_y.store(sty, std::memory_order_relaxed);
    g_source.store(static_cast<int>(source), std::memory_order_relaxed);
    g_valid.store(true, std::memory_order_relaxed);
}

/// Latest smoothed view-space gaze tangents (x / -z, y / -z); returns false when gaze is invalid.
inline bool Tangents(float& tx, float& ty) {
    if (!g_valid.load(std::memory_order_relaxed)) {
        return false;
    }
    tx = g_tan_x.load(std::memory_order_relaxed);
    ty = g_tan_y.load(std::memory_order_relaxed);
    return std::isfinite(tx) && std::isfinite(ty);
}

/// Publishes the 3D eye-gaze ray intersection (u, v; 0..1, v down) on the active top screen quad
/// (works in both floating-screen and head-locked Immersive modes).
inline void PublishTopUv(bool valid, float u, float v) {
    if (!valid || !std::isfinite(u) || !std::isfinite(v)) {
        g_top_valid.store(false, std::memory_order_relaxed);
        return;
    }
    g_top_u.store(std::fmin(std::fmax(u, -0.1f), 1.1f), std::memory_order_relaxed);
    g_top_v.store(std::fmin(std::fmax(v, -0.1f), 1.1f), std::memory_order_relaxed);
    g_top_valid.store(true, std::memory_order_relaxed);
}

/// Latest gaze point on the top screen (0..1, v down). Returns true when gaze is on-screen.
inline bool TopScreenPoint(float& u, float& v) {
    if (!g_top_valid.load(std::memory_order_relaxed)) {
        u = 0.5f;
        v = 0.5f;
        return false;
    }
    u = g_top_u.load(std::memory_order_relaxed);
    v = g_top_v.load(std::memory_order_relaxed);
    return true;
}

/// Builds a convergence-probe rectangle inside [x0, x1] x [y0, y1] centred on image-space
/// normalised gaze (cx, cy) with half-width/height `half_frac` of the rectangle, clamped inside.
inline void ProbeRectFor(float cx, float cy, float x0, float y0, float x1, float y1,
                         float half_frac, float& rx0, float& ry0, float& rx1, float& ry1) {
    const float h = std::fmin(std::fmax(half_frac, 0.05f), 0.45f);
    const float u = std::fmin(std::fmax(cx, h), 1.0f - h);
    const float v = std::fmin(std::fmax(cy, h), 1.0f - h);
    const float w = x1 - x0;
    const float ht = y1 - y0;
    rx0 = x0 + (u - h) * w;
    ry0 = y0 + (v - h) * ht;
    rx1 = x0 + (u + h) * w;
    ry1 = y0 + (v + h) * ht;
}

/// The centre to use now (the gaze, or straight ahead when there is none).
inline void Centre(float& u, float& v) {
    if (g_wanted.load(std::memory_order_relaxed) && g_valid.load(std::memory_order_relaxed)) {
        u = g_u.load(std::memory_order_relaxed);
        v = g_v.load(std::memory_order_relaxed);
    } else {
        u = kForwardU;
        v = kForwardV;
    }
}

/// A picture point (u, v; v down) in the rate image of a w x h framebuffer, as 0..1 along its
/// columns and rows. On the PICA's 90-degree rotated surface (240 x 400), +X goes up the screen
/// (bottom -> top) and +Y goes right-to-left (right -> left, see kiu_hud_fade.h). A 400 x 240
/// landscape surface is taken as it is. flip: 1 = reverse the rows, 2 = reverse the columns.
inline void PictureToImage(float u, float v, std::uint32_t w, std::uint32_t h, int flip, float& cx,
                           float& cy) {
    if (w < h) {
        cx = 1.0f - v;
        cy = 1.0f - u;
    } else {
        cx = u;
        cy = v;
    }
    if (flip & 1) {
        cy = 1.0f - cy;
    }
    if (flip & 2) {
        cx = 1.0f - cx;
    }
}

} // namespace VideoCore::Gaze
