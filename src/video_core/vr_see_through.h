// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR passthrough: See-Through Sky (vr_see_through_sky, issue #5). Where the game's top
// screen draws only its sky (its depth is still the depth buffer's clear value), the Background
// shows instead, so the game's world sits in the room.
//
//   - The mask is made at the display transfer that copies the game's colour buffer to the top
//     screen's framebuffer (RasterizerCache::AccelerateDisplayTransfer): the transfer drops depth,
//     so a pass reads the depth buffer last drawn with that colour buffer, right after the blit,
//     into an R8 image the size of the transfer's output (vk_sky_mask.h). The 3DS's fills are
//     applied lazily by the cache, so a fill for the next frame has not reached the depth yet.
//   - A game may clear its depth within the frame, after the world and before what it draws last
//     (Super Mario 3D Land: the HUD and Mario's silhouette behind a wall), or go on drawing into
//     the same colour buffer with another depth buffer. The depth is then kept first, merged into
//     the colour buffer's kept mask (its world: 1, R8, the depth's size), and the transfer's mask
//     counts as world what the depth or the kept mask holds (SkyTrack below). A fill of the whole
//     depth unregisters its surface at once (RasterizerCache::InvalidateRegion), so it is kept
//     there; a partial one when its clear is applied (CopySurface). The records outlive their
//     surfaces: a fill of a whole buffer each frame would otherwise start them anew.
//   - The XR present pass (vk_xr_target.cpp XR_PRESENT_FRAG) reads it with the screen's own
//     texture coordinates: Passthrough writes the colour premultiplied by the mask and the mask
//     as alpha (the top screen's layers blend by alpha); Chroma Key puts the key colour there,
//     opaque.
//   - Only colour buffers that a draw writing depth went into since their last transfer are keyed:
//     2D screens (menus) stay whole.
//   - Not keyed: skies the game writes into depth well short of the far plane (outside kSkyBand).
//     Keyed out with the sky: HUD or 2D drawn over it without writing depth.
//
// The XR thread publishes the mode each frame (frame_xr/app.cpp); the renderer reads it. Pure
// parts here, unit-tested ([passthrough]).

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace VideoCore::SeeThrough {

/// What keyed pixels become.
enum class Mode : int {
    Off = 0,    ///< no mask is made (Background Black, See-Through Sky off, or no XR)
    Alpha = 1,  ///< Background Passthrough: alpha 0, the room shows
    Chroma = 2, ///< Background Chroma Key: the key colour, opaque
};

/// Settings::values.vr_background's values.
inline constexpr std::uint32_t kBackgroundBlack = 0;
inline constexpr std::uint32_t kBackgroundPassthrough = 1;
inline constexpr std::uint32_t kBackgroundChromaKey = 2;

/// Settings::values.vr_chroma_key_color's values: Green, Blue, Magenta.
inline constexpr int kKeyColors = 3;

/// The key colour (0..1 RGB) of vr_chroma_key_color; out-of-range values are Green.
constexpr std::array<float, 3> KeyColor(int index) {
    switch (index) {
    case 1:
        return {0.0f, 0.0f, 1.0f};
    case 2:
        return {1.0f, 0.0f, 1.0f};
    default:
        return {0.0f, 1.0f, 0.0f};
    }
}

/// The key colour as 8-bit RGBA (opaque), for the background's image.
constexpr std::array<std::uint8_t, 4> KeyColorBytes(int index) {
    const auto c = KeyColor(index);
    return {static_cast<std::uint8_t>(c[0] * 255.0f), static_cast<std::uint8_t>(c[1] * 255.0f),
            static_cast<std::uint8_t>(c[2] * 255.0f), 255};
}

/// The mode the settings ask for. `passthrough_shown`: Background is Passthrough and the runtime
/// offers alpha blending (frame_xr Hud::PassthroughActive).
constexpr Mode ModeFor(bool see_through_sky, std::uint32_t background, bool passthrough_shown) {
    if (!see_through_sky) {
        return Mode::Off;
    }
    if (background == kBackgroundPassthrough) {
        return passthrough_shown ? Mode::Alpha : Mode::Off;
    }
    if (background == kBackgroundChromaKey) {
        return Mode::Chroma;
    }
    return Mode::Off;
}

/// The XR present shader's code for a screen (its push constant `reverse_interlaced`, unused
/// there otherwise): 0 none, 1 alpha, 2 + key colour for Chroma Key.
constexpr int PresentCode(Mode mode, int key_color) {
    switch (mode) {
    case Mode::Alpha:
        return 1;
    case Mode::Chroma:
        return 2 + std::clamp(key_color, 0, kKeyColors - 1);
    default:
        return 0;
    }
}

/// Added to the code where the mask is the picture's own alpha (premultiplied: DS, GBA and Game Boy
/// Layer Depth's backmost layer, alt_xr_renderer.cpp) instead of the depth mask.
inline constexpr int kFromPictureAlpha = 8;

/// Published by the XR thread, read by the renderer.
inline std::atomic<int> g_mode{static_cast<int>(Mode::Off)};
inline std::atomic<int> g_key_color{0};

inline Mode CurrentMode() {
    return static_cast<Mode>(g_mode.load(std::memory_order_relaxed));
}

/// Is a display transfer's output (unscaled, in the 3DS's pixels) the top screen's framebuffer?
/// 240 x 400 as the LCD stores it, or 400 x 240.
constexpr bool IsTopScreenSize(std::uint32_t width, std::uint32_t height) {
    return (width == 240 && height == 400) || (width == 400 && height == 240);
}

/// How close to the clear value a depth counts as the sky: 1/4096 of the depth range (at least
/// two steps of the format: D16 16 bits, D24 and D24S8 24). Kid Icarus: Uprising draws its sky
/// dome into depth 0.5 to 1.3 x 10^-4 short of the far clear value, its ground at the horizon
/// 4.5 x 10^-4 or more (the desktop mock, Training Range); with a perspective depth that band is
/// only the last stretch before the far plane.
inline constexpr float kSkyBand = 1.0f / 4096.0f;
constexpr float SkyTolerance(int depth_bits) {
    const double steps = depth_bits >= 24 ? 16777215.0 : 65535.0;
    const float two_steps = static_cast<float>(2.0 / steps);
    return two_steps > kSkyBand ? two_steps : kSkyBand;
}

/// A pixel whose depth is still (about) the clear value: nothing that writes depth was drawn
/// there, or only a sky at the far end.
constexpr bool IsSky(float depth, float clear, float tolerance) {
    const float d = depth - clear;
    return (d < 0.0f ? -d : d) <= tolerance;
}

/// The mask of a pixel: 0 on the sky; else (1 + its neighbours that are not sky, of 4) / 5, a
/// one-pixel soft edge inside the world's outline (never a fringe of sky colour outside it).
constexpr float MaskValue(bool sky, int world_neighbours) {
    if (sky) {
        return 0.0f;
    }
    return static_cast<float>(1 + std::clamp(world_neighbours, 0, 4)) / 5.0f;
}

/// Where a pixel of the transfer's output reads the colour buffer (and so its depth):
/// source = offset + scale * output, per axis, in pixels (vkCmdBlitImage's mapping of the
/// transfer: offsets[0] = (left, bottom), offsets[1] = (right, top), flips included).
struct Mapping {
    float offset_x = 0.0f;
    float scale_x = 1.0f;
    float offset_y = 0.0f;
    float scale_y = 1.0f;
};

struct Rect {
    std::uint32_t left = 0, top = 0, right = 0, bottom = 0; ///< Common::Rectangle's fields
};

constexpr Mapping MapTransfer(const Rect& src, const Rect& dst) {
    const float dw = static_cast<float>(dst.right) - static_cast<float>(dst.left);
    const float dh = static_cast<float>(dst.top) - static_cast<float>(dst.bottom);
    Mapping m;
    m.scale_x = dw != 0.0f ? (static_cast<float>(src.right) - static_cast<float>(src.left)) / dw
                           : 1.0f;
    m.scale_y = dh != 0.0f ? (static_cast<float>(src.top) - static_cast<float>(src.bottom)) / dh
                           : 1.0f;
    m.offset_x = static_cast<float>(src.left) - static_cast<float>(dst.left) * m.scale_x;
    m.offset_y = static_cast<float>(src.bottom) - static_cast<float>(dst.bottom) * m.scale_y;
    return m;
}

/// Where a transfer's mask comes from (the mask pass's `kept` code).
enum class MaskFrom : int {
    None = -1,       ///< no mask: no draw writing depth since the last transfer
    Depth = 0,       ///< the depth buffer
    DepthOrKept = 1, ///< world where the depth or the kept mask holds it
    Kept = 2,        ///< the kept mask only: the depth now holds another colour buffer's draws
};

/// At most this many keeps between a colour buffer's transfers (a full-screen pass each).
inline constexpr int kMostKeeps = 8;

/// A colour buffer's record between its display transfers (RasterizerCache's sky pairs).
struct SkyTrack {
    bool drawn = false;      ///< a draw writing depth since the last transfer
    bool since_loss = false; ///< ...into its depth since that depth was last cleared or left
    bool kept = false;       ///< its kept mask holds world kept since the last transfer
    bool keyed = false;      ///< its last transfer made a mask (an eye's picture)
    int keeps = 0;           ///< keeps since the last transfer
};

/// A draw writing depth into the colour buffer.
constexpr void NoteDraw(SkyTrack& t) {
    t.drawn = true;
    t.since_loss = true;
}

/// The colour buffer's depth is about to be lost (a fill clears it, or the colour buffer is next
/// drawn with another depth): keep it first? Only for a picture that is keyed, with draws of its
/// own in that depth since it was last cleared (one depth buffer shared by both eyes: the left eye
/// is kept at the clear before the right eye, never the right eye into the left).
constexpr bool ShouldKeep(Mode mode, const SkyTrack& t) {
    return mode != Mode::Off && t.keyed && t.drawn && t.since_loss && t.keeps < kMostKeeps;
}

/// After the loss: `kept_now`, the depth was merged into the kept mask.
constexpr void NoteLoss(SkyTrack& t, bool kept_now) {
    t.since_loss = false;
    if (kept_now) {
        t.kept = true;
        t.keeps++;
    }
}

/// Where the mask of a transfer of the colour buffer comes from.
constexpr MaskFrom MaskSource(const SkyTrack& t) {
    if (!t.drawn) {
        return MaskFrom::None;
    }
    if (!t.kept) {
        return MaskFrom::Depth;
    }
    return t.since_loss ? MaskFrom::DepthOrKept : MaskFrom::Kept;
}

/// At the colour buffer's transfer: a new frame's record (`keyed`: a mask was made).
constexpr void NoteTransfer(SkyTrack& t, bool keyed) {
    t = SkyTrack{};
    t.keyed = keyed;
}

/// A pixel of the transfer's mask is sky: `depth_sky` IsSky of its depth, `kept_world` its kept
/// mask holds world.
constexpr bool IsSkyFrom(MaskFrom from, bool depth_sky, bool kept_world) {
    switch (from) {
    case MaskFrom::DepthOrKept:
        return depth_sky && !kept_world;
    case MaskFrom::Kept:
        return !kept_world;
    default:
        return depth_sky;
    }
}

} // namespace VideoCore::SeeThrough
