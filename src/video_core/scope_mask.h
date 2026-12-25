// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR: Super Mario 3D Land's binoculars. Black with two round holes is laid over the view:
// two quads through the game's 2D camera, 1.26 x the 3DS screen up and down and 1.53 x across,
// the holes repeating past the screen's sides. Immersive draws more than the 3DS screen (1.6 x
// and 1.5 x): made smaller by that, as all 2D is, the black ended inside the picture, with the
// scenery above and below it and a second pair of holes at the sides. So the black, and the 2D
// drawn on it, are made smaller by no more than what still covers the picture.

#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <optional>

namespace VideoCore::ScopeMask {

/// The running game has it (frame_xr/sm3dl_hooks.cpp, as a game boots).
inline std::atomic<bool> g_game{false};

/// The draw's vertices: two quads.
inline constexpr std::size_t kVertices = 12;
/// Its texture's sides.
inline constexpr unsigned kTexture = 64;

/// The black's opacity once it has faded in is a little over this.
inline constexpr float kNearlyBlack = 0.9f;

/// What the picture is widened by, up and down and across (clip x and y: the screen is drawn
/// turned).
struct Factors {
    float up = 1.0f;
    float across = 1.0f;
};

/// The mask's factors, or none if the vertices (clip x, y, w) are not a mask over the whole
/// screen. `all`: the picture's.
template <typename Get>
std::optional<Factors> Fit(std::size_t count, const Get& get, const Factors& all) {
    if (count != kVertices) {
        return std::nullopt;
    }
    float up0 = 1e9f, up1 = -1e9f, across0 = 1e9f, across1 = -1e9f;
    const float w = get(0).w;
    if (!(w > 1.5f)) { // w = 1: a flat piece, which keeps the edges' place itself (VrFactor)
        return std::nullopt;
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto v = get(i);
        if (std::abs(v.w - w) > w * 1e-3f) {
            return std::nullopt; // not parallel to the screen
        }
        up0 = std::min(up0, v.x / w);
        up1 = std::max(up1, v.x / w);
        across0 = std::min(across0, v.y / w);
        across1 = std::max(across1, v.y / w);
    }
    if (up0 > -1.1f || up1 < 1.1f || across0 > -1.3f || across1 < 1.3f) {
        return std::nullopt;
    }
    // A little to spare (0.97) for the 3D's shift across; the holes repeat from 0.87 of the
    // half width on.
    Factors f;
    f.up = std::clamp(0.97f * std::min(-up0, up1), 1.0f, std::max(all.up, 1.0f));
    // The holes keep their shape: both factors by the same part.
    f.across = std::clamp(
        std::min(f.up * all.across / std::max(all.up, 1.0f), 0.85f * std::min(-across0, across1)),
        1.0f, std::max(all.across, 1.0f));
    return f;
}

} // namespace VideoCore::ScopeMask
