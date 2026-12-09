// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Next-gen 3D: Synthetic 3D's Depth Shift (vr_synthetic_3d = 1). A 3DS game that shows one picture
// to both eyes gets two from it: at the top screen's display transfer, a pass per eye reads the
// colour buffer the game drew and its depth, and moves each pixel sideways by how far it is
// (vk_depth_shift.h). The present pass then gives each eye its own picture.
//
// How far: with z/w depth and a far plane well past the near one, 1 - d (d the depth value, 1
// far) grows as 1/w; with reversed depth (0 far) d does. So q = 1/w up to a scale, and a point's
// shift is sep * (1 - q / q_c): 0 at the convergence depth q_c (the greatest q of the middle of the
// picture: the subject at the screen), sep at the far plane and the sky (q = 0), negative (out of the screen) nearer, held
// at kNearLimit * sep. Cleared depth (the sky, sky_clear_depth) says which way the depth runs.
//
// Each eye gets half the shift, the other way: the 3DS's own 3D, without the second draw.

#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>

namespace VideoCore::DepthShift {

/// The most a pixel moves, per eye, at 100% 3D Depth: a fraction of the picture's width.
/// 2.2% per eye (4.4% total at 100%, 2.2% at 50% default) matches DS 3D pop while staying within
/// comfortable VR disparity limits.
inline constexpr float kMaxShiftPerEye = 0.022f;
/// How far out of the screen a near pixel may come, in shifts (comfort).
inline constexpr float kNearLimit = 1.5f;

/// True when the 3DS screen's horizontal width runs along the Y axis of the display transfer.
/// Always determined from the destination LCD rect (240x400 rotated 90° -> dst_h >= dst_w), never
/// from the source surface's aspect ratio: games using 2x vertical anti-aliasing (e.g., Dragon
/// Quest VIII's 480x400 -> 240x400 transfer) have src_w > src_h even though the screen width still
/// runs along Y.
constexpr bool ScreenWidthAlongY(uint32_t dst_w, uint32_t dst_h) {
    return dst_h >= dst_w;
}

/// The shift per eye, in pixels along a picture `width_px` wide, at 3D Depth `depth_pct`.
constexpr float ShiftPixels(uint32_t depth_pct, float width_px) {
    const uint32_t pct = depth_pct > 100u ? 100u : depth_pct;
    return kMaxShiftPerEye * (static_cast<float>(pct) / 100.0f) * width_px;
}

/// True when the depth runs the other way (0 far): the sky was cleared nearer 0 than 1.
constexpr bool Reversed(float clear_depth) {
    return clear_depth < 0.5f;
}

/// q (1/w up to a scale) of a depth value; 0 at the far plane.
constexpr float Nearness(float depth, bool reversed) {
    return reversed ? depth : 1.0f - depth;
}

/// A point's shift in units of the full shift: 1 far, 0 at the convergence depth `q_c`,
/// negative nearer (held at -kNearLimit). With no convergence depth (`q_c` <= 0, the middle all
/// sky) everything is far.
constexpr float ShiftOf(float q, float q_c) {
    if (!(q_c > 0.0f)) {
        return 1.0f;
    }
    return std::clamp(1.0f - q / q_c, -kNearLimit, 1.0f);
}

/// At the near plane (within `tolerance`, the sky's): a flat layer the game draws over the
/// scene (a 2D picture, text). Kept at the screen and left out of the convergence; no 3D point
/// sits exactly there.
constexpr bool IsLayer(float q, float tolerance) {
    return q >= 1.0f - tolerance;
}

/// A pixel's shift (Depth Shift's shader): a layer none, else ShiftOf.
constexpr float PixelShift(float q, float q_c, float tolerance) {
    return IsLayer(q, tolerance) ? 0.0f : ShiftOf(q, q_c);
}

/// W-buffering (linear eye depth, u = z / far, 0 near, 1 far): points at or below this threshold
/// are flat 2D layers at the exact near plane (d = 0), kept at the screen plane.
inline constexpr float kWBufferLayerEps = 1.0e-5f;

/// Linear distance u (0 near, 1 far) of a W-buffered depth value.
constexpr float LinearDepth(float depth, bool reversed) {
    return reversed ? 1.0f - depth : depth;
}

/// True when a W-buffered depth value sits at the exact near plane (a flat 2D layer).
constexpr bool IsLayerW(float u) {
    return u <= kWBufferLayerEps;
}

/// A W-buffered point's stereoscopic shift in units of the full shift: since linear depth u is
/// proportional to eye distance z (not 1/z), pinhole stereo disparity is 1 - u_c / u (0 at
/// convergence u_c, negative nearer clamped to -kNearLimit, approaching +1 toward far/sky).
constexpr float ShiftOfW(float u, float u_c) {
    if (!(u_c > 0.0f) || !(u > kWBufferLayerEps)) {
        return 1.0f;
    }
    return std::clamp(1.0f - u_c / u, -kNearLimit, 1.0f);
}

/// A W-buffered pixel's shift: flat 2D layers stay at 0, otherwise ShiftOfW.
constexpr float PixelShiftW(float u, float u_c) {
    return IsLayerW(u) ? 0.0f : ShiftOfW(u, u_c);
}

/// The convergence depth of samples of the middle of the picture: the nearest that is neither
/// sky (q 0) nor a layer, so the subject sits at the screen and the rest behind it; 0 if none.
template <typename Range>
constexpr float NearestOf(const Range& samples, float tolerance) {
    float best = 0.0f;
    for (const float q : samples) {
        if (q > 0.0f && !IsLayer(q, tolerance)) {
            best = std::max(best, q);
        }
    }
    return best;
}

/// Converts the Eye Convergence Speed slider (5..100 %) into a per-frame exponential easing
/// factor: slow/gentle at low values (smooth human-like accommodation) up to snappy at 100%.
constexpr float EyeConvergenceEase(uint32_t speed_pct) {
    const float t = static_cast<float>(std::clamp(speed_pct, 5u, 100u)) / 100.0f;
    return 0.01f + t * t * 0.24f;
}

/// The convergence over frames: eased, so a cut moves the 3D over a few frames; after
/// kEmptyFrames with nothing in the middle (all sky or layers) it lets go (0: all far) instead
/// of keeping the last scene's.
struct ConvergenceEase {
    static constexpr int kEmptyFrames = 30;
    static constexpr float kEase = 0.15f;
    float value = 0.0f;
    int empty = 0;

    /// One probe's result: `q` its convergence depth, `found` false when it had none.
    constexpr float Add(float q, bool found, float ease = kEase) {
        if (!found || !(q > 0.0f)) {
            if (++empty >= kEmptyFrames) {
                value = 0.0f;
            }
            return value;
        }
        empty = 0;
        const float k = std::clamp(ease, 0.005f, 0.5f);
        value = value > 0.0f ? value * (1.0f - k) + q * k : q;
        return value;
    }
};

/// The screen shows one picture to both eyes: no right eye address, or the left one again.
constexpr bool IsMono(uint32_t left, uint32_t right) {
    return right == 0 || right == left;
}

/// The top screen's last present showed one picture (IsMono): True 3D draws a right eye only then.
inline std::atomic<bool> g_top_mono{true};
/// Which way a shift along the drawn picture's clip y shows on the screen (+1 or -1): the sign
/// of the top screen's last display transfer along the screen's width (a game that draws upside
/// down flips it). True 3D's and HUD Depth's vertex shifts take it.
inline std::atomic<float> g_top_axis_sign{1.0f};
/// AzaharVR holo (Window Parallax): the head's sideways move from its rest, in half eye distances
/// (-1..1, the XR thread's), added to both eyes' Depth Shift. 0: off or not the floating screen.
inline std::atomic<float> g_holo_x{0.0f};
/// g_holo_x taken once a game frame, at the top screen's display transfer (DepthShift::PublishAxis,
/// the emulation thread): every draw of the next frame and its Depth Shift use the same move.
inline std::atomic<float> g_holo_frame{0.0f};

/// Window Parallax's smoothing: the rest follows the head slowly (sitting off centre leaves no
/// lasting shift), the offset quickly; the result is clamped to one eye's shift.
struct HoloFollow {
    float rest = 0.0f;
    float value = 0.0f;
    bool started = false;
    float Step(float dx_m, float half_ipd_m) {
        if (!started) {
            rest = dx_m;
            started = true;
        }
        rest += (dx_m - rest) * 0.006f;
        const float raw = half_ipd_m > 0.001f ? (dx_m - rest) / half_ipd_m : 0.0f;
        value += (std::clamp(raw, -1.0f, 1.0f) - value) * 0.35f;
        return value;
    }
    void Reset() {
        started = false;
        value = 0.0f;
    }
};
/// The top screen's eye pictures' addresses (both buffers of each eye), from the last present: a
/// transfer into one says which eye the buffer it reads is (HUD Depth).
inline std::atomic<uint32_t> g_top_left1{0}, g_top_left2{0}, g_top_right1{0}, g_top_right2{0};

/// The eye of a transfer into `addr`: 0 left, 1 right, -1 neither.
inline int EyeOfAddress(uint32_t addr) {
    if (addr == 0) {
        return -1;
    }
    if (addr == g_top_right1.load(std::memory_order_relaxed) ||
        addr == g_top_right2.load(std::memory_order_relaxed)) {
        return 1;
    }
    if (addr == g_top_left1.load(std::memory_order_relaxed) ||
        addr == g_top_left2.load(std::memory_order_relaxed)) {
        return 0;
    }
    return -1;
}

} // namespace VideoCore::DepthShift
