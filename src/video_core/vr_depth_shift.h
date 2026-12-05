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
inline constexpr float kMaxShiftPerEye = 0.0125f;
/// How far out of the screen a near pixel may come, in shifts (comfort).
inline constexpr float kNearLimit = 1.5f;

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

/// The screen shows one picture to both eyes: no right eye address, or the left one again.
constexpr bool IsMono(uint32_t left, uint32_t right) {
    return right == 0 || right == left;
}

/// The top screen's last present showed one picture (IsMono): True 3D draws a right eye only then.
inline std::atomic<bool> g_top_mono{true};

} // namespace VideoCore::DepthShift
