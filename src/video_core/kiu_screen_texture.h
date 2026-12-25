// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <atomic>
#include <cmath>
#include "video_core/vr_view_matrix.h"

/// AzaharVR: a texture the game lays over its screen through its own camera (Kid Icarus: Uprising:
/// the light over the Chapter 2 boss's scene, a cube round the camera, 21D6D880, added with no depth
/// test). Its texture matrix is the camera's projection, so the texture covers the game's frame
/// once. Immersive mode draws past that frame by a factor (glsl_shader_gen.cpp VrFactor), which
/// squeezed the texture into the middle of the view, its last column drawn on to the sides: a soft
/// light over the whole screen became a veil with a hard edge. Spread makes it cover all that is
/// drawn, as the passes over the whole picture do.
namespace VideoCore::KiuScreenTexture {

/// Set by frame_xr/kiu_hooks.cpp while the game runs, unless AZAHARFRAME_KIU_SCREEN_TEXTURE=0.
inline std::atomic<bool> g_on{false};

/// The vertex shader's texture matrices, three registers each (u, v and what divides them).
inline constexpr int kFirst = 11;
inline constexpr int kMatrices = 3;

/// `m` (rows u, v, w) made `across` and `up` times as large on the screen about its middle, when it
/// is such a matrix: w is the depth ahead of the camera `view` (rows as the game set them), and u and
/// v are 0.5 plus half the projection `proj`'s place, one across and one up, either way round.
/// A light's or a shadow's matrix has another camera, a plain one no depth: false, `m` untouched. The
/// row w tells most of them (two dot products), before the projection is read.
inline bool Spread(const float proj[4][4], const float view[3][4], float across, float up,
                   float m[3][4]) {
    constexpr float kNear = 0.01f; ///< of the row's own scale
    if (!(across >= 1.0f) || !(up >= 1.0f) || (across < 1.001f && up < 1.001f)) {
        return false;
    }
    const auto dot = [](const float* a, const float* b) {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    };
    const float ahead[3] = {proj[3][2] * view[2][0], proj[3][2] * view[2][1],
                            proj[3][2] * view[2][2]};
    const float scale = dot(m[2], ahead) / dot(ahead, ahead);
    if (!(scale > 1e-4f)) {
        return false;
    }
    for (int j = 0; j < 3; ++j) {
        if (!(std::abs(m[2][j] - scale * ahead[j]) < kNear * scale)) {
            return false;
        }
    }
    Immersive::Projection p;
    if (!Immersive::ProjectionFromRows(proj, p)) {
        return false;
    }
    const float half[2] = {0.5f / (p.tan_half_y * p.aspect), 0.5f / p.tan_half_y};
    int axis[2]; // 0 across, 1 up
    for (int i = 0; i < 2; ++i) {
        float off[3]; // from the middle, by the matrix's scale
        for (int j = 0; j < 3; ++j) {
            off[j] = (m[i][j] - 0.5f * m[2][j]) / scale;
        }
        axis[i] = std::abs(dot(off, view[0])) > std::abs(dot(off, view[1])) ? 0 : 1;
        const float* along = view[axis[i]];
        const float size = dot(off, along) / dot(along, along);
        if (!(std::abs(std::abs(size) - half[axis[i]]) < kNear * half[axis[i]])) {
            return false;
        }
        for (int j = 0; j < 3; ++j) {
            if (!(std::abs(off[j] - size * along[j]) < kNear * half[axis[i]])) {
                return false;
            }
        }
    }
    if (axis[0] == axis[1]) {
        return false;
    }
    for (int i = 0; i < 2; ++i) {
        const float by = axis[i] == 0 ? across : up;
        for (int j = 0; j < 4; ++j) {
            m[i][j] = 0.5f * m[2][j] + (m[i][j] - 0.5f * m[2][j]) / by;
        }
    }
    return true;
}

} // namespace VideoCore::KiuScreenTexture
