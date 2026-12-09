// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR xrlimit: SteamVR on the Frame. Its compositor fell over with a layer image higher than
// 3458 px (Kid Icarus at 5x, the bottom image 1600x3624 with the powers', talk and HUD strips:
// the session ended a second later, 2026-12-07); 3376 px held. Each XR image gets the highest
// scale, up to the game's, that keeps it at kMostHigh or lower. The game still draws at its own
// scale: only the image handed to the runtime is smaller.

#pragma once

#include <atomic>
#include <cstdint>

#include "video_core/kiu_hud2.h"
#include "video_core/kiu_powers.h"
#include "video_core/kiu_talk.h"
#include "video_core/xr_content_pose.h"

namespace VideoCore::XrLayerLimit {

inline constexpr uint32_t kMostHigh = 3456;
inline constexpr uint32_t kScreenHigh = 240;

/// The top screen's image: both eyes one above the other (packed) or one eye.
constexpr uint32_t TopHeight(uint32_t scale, bool packed) {
    return packed ? 2 * kScreenHigh * scale + kXrPackedGap : kScreenHigh * scale;
}

/// The bottom screen's image with every strip that is on (none of them dropped).
constexpr uint32_t BottomHeight(uint32_t scale, bool powers, bool talk, bool hud) {
    return KiuPowers::ImageHeight(scale, powers) + (talk ? KiuTalk::ExtraHeight(scale) : 0) +
           (hud ? KiuHud2::ExtraHeight(scale) : 0);
}

constexpr uint32_t TopScale(uint32_t scale, bool packed) {
    while (scale > 1 && TopHeight(scale, packed) > kMostHigh) {
        scale--;
    }
    return scale;
}

constexpr uint32_t BottomScale(uint32_t scale, bool powers, bool talk, bool hud) {
    while (scale > 1 && BottomHeight(scale, powers, talk, hud) > kMostHigh) {
        scale--;
    }
    return scale;
}

/// AzaharVR Optimize: the top image was packed at the last frame drawn (the renderer writes it).
inline std::atomic<bool> g_packed{false};

/// The highest game scale (up to `most`) whose top image is not made smaller.
constexpr uint32_t MostTopScale(bool packed, uint32_t most = 8) {
    while (most > 1 && TopScale(most, packed) != most) {
        most--;
    }
    return most;
}

} // namespace VideoCore::XrLayerLimit
