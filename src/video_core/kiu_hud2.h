// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame kiuhud2: Kid Icarus: Uprising's bottom-screen battle HUD in Angel's Aim's view, with
// its Bottom Screen Off (frame_xr/kiu_hud2.h OnFor, which reads what the game draws).
// The pieces are cut out of the bottom screen's picture, which is drawn whatever is shown of it,
// and drawn together into one transparent part of the bottom screen's XR image, under everything
// else in it (the powers' strip, the talk's). That part is one layer (an eye's, in the words'
// plane), placed in the plane of first person's screen with the HUD: the heart count under the
// score, the item box or the power icon under the health bar and the item held under those, the
// pop-up under the HUD's row in the middle (below the powers when they are there).
//
// Pure but for the live state (unit tested: src/tests/frame_xr/kiu_hud2.cpp).

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>

#include "video_core/kiu_hud.h"

namespace VideoCore::KiuHud2 {

enum class Piece : uint8_t { Hearts, Item, Power, Held, Popup, Boss };
inline constexpr std::size_t kPieces = 6;
inline constexpr std::array<const char*, kPieces> kNames{"hearts", "item", "power", "held",
                                                          "popup", "boss"};

inline constexpr uint32_t kScreenWide = 320, kScreenHigh = 240;
/// The part in the XR image: as wide as the image, this high a step, under a gap.
inline constexpr uint32_t kHigh = 160, kGapPx = 8;
/// No part in an image that would be higher (stays under SteamVR on the Frame's 3458 px layer
/// downsample limit so 5x bottom swapchains do not hit 3624 px and crash vrcompositor).
inline constexpr uint32_t kMostHigh = 3456;
constexpr uint32_t ExtraHeight(uint32_t scale) {
    return kGapPx + kHigh * scale;
}
constexpr uint32_t ImageHeight(uint32_t without, uint32_t scale, bool on) {
    const uint32_t high = without + ExtraHeight(scale);
    return on && high <= kMostHigh ? high : without;
}
struct PixelRect {
    uint32_t x = 0, y = 0, width = 0, height = 0;
    bool operator==(const PixelRect&) const = default;
};
/// The heights the image has without the part: the picture (240 a step), with the powers' strip
/// (80 a step and a gap of 8), the talk's (240 and 8), or both.
constexpr bool KnownWithout(uint32_t scale, uint32_t height) {
    const uint32_t p = kScreenHigh * scale;
    return height == p || height == p + 8 + 80 * scale || height == p + 8 + 240 * scale ||
           height == p + 16 + 320 * scale;
}
/// The part is the image's lowest. Zero size: the image has none.
constexpr PixelRect PartIn(uint32_t width, uint32_t height) {
    const uint32_t scale = width / kScreenWide;
    if (scale == 0 || width % kScreenWide != 0 || height <= ExtraHeight(scale) ||
        !KnownWithout(scale, height - ExtraHeight(scale))) {
        return {};
    }
    return {0, height - kHigh * scale, width, kHigh * scale};
}
/// The image's height without the part.
constexpr uint32_t Without(uint32_t width, uint32_t height) {
    const PixelRect part = PartIn(width, height);
    return part.width != 0 ? part.y - kGapPx : height;
}

/// In the bottom screen's pixels, from the top left; or in the part, 0 to 1 from its top left.
struct Box {
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    constexpr bool Empty() const {
        return !(x1 > x0) || !(y1 > y0);
    }
    constexpr float Width() const {
        return x1 - x0;
    }
    constexpr float Height() const {
        return y1 - y0;
    }
    constexpr bool operator==(const Box&) const = default;
};

/// AzaharFrame kiubosscard: a boss: none, being shown (no HUD on view), fought.
enum class Boss : uint8_t { None, Shown, Fight };

/// What the game draws, from the emulation thread: each piece's place on the bottom screen and how
/// much of it shows (0: not drawn).
struct Pieces {
    std::array<Box, kPieces> at{};
    std::array<float, kPieces> alpha{};
    Boss boss = Boss::None; ///< AzaharFrame kiubosscard: which room a boss's card has
    bool operator==(const Pieces&) const = default;
};

/// A rectangle on first person's screen, in its own coordinates (-1 to 1, up positive), as
/// Vis::Powers::Rect.
struct ScreenRect {
    float left = 0.0f, right = 0.0f, down = 0.0f, up = 0.0f;
    constexpr bool Empty() const {
        return !(right > left) || !(up > down);
    }
    constexpr bool operator==(const ScreenRect&) const = default;
};

/// Where each piece goes in the part: its room (0 to 1 of the part, from the top left), which side
/// of it it keeps to, and how much of the part a pixel of the bottom screen is.
enum class Align : uint8_t { Left, Right, Middle };
struct Room {
    Box box;
    Align align = Align::Left;
    bool operator==(const Room&) const = default;
};
struct Layout {
    bool on = false;
    ScreenRect part; ///< the part's place on the screen
    std::array<Room, kPieces> room{};
    float per_px_x = 0.0f, per_px_y = 0.0f; ///< a bottom screen pixel at a size of 1, in the part
    std::array<float, kPieces> size{};      ///< each piece's size
    float opacity = 1.0f;                   ///< HUD Opacity
    bool operator==(const Layout&) const = default;
};

/// How large a pixel of the bottom screen is in the HUD's (as the powers', Vis::Powers::kHudScale),
/// and the item held larger.
inline constexpr float kScale = 0.7f, kHeldScale = 1.0f;
/// The most each piece covers on the bottom screen (its room in the part).
inline constexpr std::array<Box, kPieces> kMost{{
    {0.0f, 0.0f, 120.0f, 56.0f},  // hearts: the strip (215..320 x 0..50 in census c1)
    {0.0f, 0.0f, 140.0f, 82.0f},  // item box: on land the powers' panel (0..136 x 176..240)
    {0.0f, 0.0f, 100.0f, 52.0f},  // power icon: in the air the special attack (5..93 x 192..240)
    {0.0f, 0.0f, 40.0f, 40.0f},   // item held
    {0.0f, 0.0f, 290.0f, 80.0f},  // pop-up
    {0.0f, 0.0f, 320.0f, 240.0f}, // a boss's card (kBossCardScale)
}};
/// AzaharFrame kiubosscard: a boss's card: the art with their name over it, the whole bottom screen
/// in two tiles. Whole, under where the HUD's row is, as they are shown (before the battle's health bar
/// is there); in the fight its top, the name, above the row: away from where one aims. How large a
/// pixel of it is in the HUD's.
inline constexpr float kBossTitleHigh = 64.0f;
inline constexpr float kBossCardScale = 0.4f, kBossTitleScale = 0.5f;
constexpr Box BossCut(bool fight) {
    return {0.0f, 0.0f, 320.0f, fight ? kBossTitleHigh : 240.0f};
}
constexpr float BossScale(const Box& at) {
    return at.Height() > kBossTitleHigh + 0.5f ? kBossCardScale : kBossTitleScale;
}
/// Between the HUD and a piece and between pieces, in the HUD's pixels (of its 400 x 240).
inline constexpr float kGap = 4.0f;
/// AzaharFrame kiubosscard: between the row and a boss's name: the top direction mark goes there.
inline constexpr float kBossGap = 12.0f;
/// The HUD's groups' bottom edges in their frame (desktop pictures: as Vis::Powers).
inline constexpr float kGroupBottom = 0.72f;

/// The part's layout for the HUD where it is. `powers`: where the powers' strip is (empty: none),
/// which the pieces keep below. `boss`: a room for a boss's card in the middle, under the row or
/// (the name) above it (without one the layout is as it was).
inline Layout LayoutFor(const KiuHud::Place& hud, const ScreenRect& powers, float opacity,
                        Boss boss = Boss::None) {
    Layout l;
    if (!(hud.half_across > 0.0f) || !(hud.half_up > 0.0f)) {
        return l;
    }
    const float px_x = hud.half_across / 200.0f, px_y = hud.half_up / 120.0f; // a HUD pixel
    const float gap_y = kGap * px_y;
    const float bar_left = hud.bar_across + hud.half_across * KiuHud::kBarLeft;
    const float bar_foot = hud.bar_up + hud.half_up * kGroupBottom;
    const float score_right = hud.score_across + hud.half_across * KiuHud::kScoreRight;
    const float score_foot = hud.score_up + hud.half_up * kGroupBottom;
    const float bar_right = hud.bar_across + hud.half_across * KiuHud::kBarRight;
    const float score_left = hud.score_across + hud.half_across * KiuHud::kScoreLeft;
    const auto wide = [&](Piece p, float k) {
        return kMost[static_cast<std::size_t>(p)].Width() * k * px_x;
    };
    const auto high = [&](Piece p, float k) {
        return kMost[static_cast<std::size_t>(p)].Height() * k * px_y;
    };
    // Below the powers where a piece would cover them.
    const auto clear_of_powers = [&](ScreenRect r) {
        if (!powers.Empty() && r.left < powers.right && powers.left < r.right &&
            r.down < powers.up && powers.down < r.up) {
            const float h = r.up - r.down;
            r.up = powers.down - gap_y;
            r.down = r.up - h;
        }
        return r;
    };
    std::array<ScreenRect, kPieces> at{};
    const auto put = [&](Piece p, ScreenRect r) { at[static_cast<std::size_t>(p)] = r; };
    {
        const float w = wide(Piece::Hearts, kScale), h = high(Piece::Hearts, kScale);
        const float top = score_foot - gap_y;
        put(Piece::Hearts, clear_of_powers({score_right - w, score_right, top - h, top}));
    }
    float column = bar_foot - gap_y; // the bar's column, top down
    {
        // The item box and the power icon are never both drawn (the game's own choice).
        const ScreenRect item = clear_of_powers(
            {bar_left, bar_left + wide(Piece::Item, kScale), column - high(Piece::Item, kScale),
             column});
        const ScreenRect power = clear_of_powers(
            {bar_left, bar_left + wide(Piece::Power, kScale), column - high(Piece::Power, kScale),
             column});
        put(Piece::Item, item);
        put(Piece::Power, power);
        column = std::min(item.down, power.down) - gap_y;
    }
    put(Piece::Held,
        clear_of_powers({bar_left, bar_left + wide(Piece::Held, kHeldScale),
                         column - high(Piece::Held, kHeldScale), column}));
    {
        // In the middle of the two, under the row's lower foot.
        const float middle = 0.5f * (std::min(bar_left, score_left) + std::max(bar_right, score_right));
        const float w = wide(Piece::Popup, kScale), h = high(Piece::Popup, kScale);
        const float top = std::min(bar_foot, score_foot) - gap_y;
        if (boss == Boss::Shown) { // AzaharFrame kiubosscard: the powers are not on view
            const float half = 0.5f * 320.0f * kBossCardScale * px_x;
            put(Piece::Boss,
                {middle - half, middle + half, top - 240.0f * kBossCardScale * px_y, top});
        } else if (boss == Boss::Fight) {
            const float half = 0.5f * 320.0f * kBossTitleScale * px_x;
            const float foot =
                std::max(hud.bar_up, hud.score_up) + hud.half_up + kBossGap * px_y;
            put(Piece::Boss,
                {middle - half, middle + half, foot, foot + kBossTitleHigh * kBossTitleScale * px_y});
        }
        put(Piece::Popup, clear_of_powers({middle - 0.5f * w, middle + 0.5f * w, top - h, top}));
    }
    ScreenRect part = at[0];
    for (const ScreenRect& r : at) {
        if (r.Empty()) {
            continue;
        }
        part = {std::min(part.left, r.left), std::max(part.right, r.right),
                std::min(part.down, r.down), std::max(part.up, r.up)};
    }
    if (part.Empty()) {
        return l;
    }
    l.on = true;
    l.part = part;
    l.opacity = std::clamp(opacity, 0.0f, 1.0f);
    const float pw = part.right - part.left, ph = part.up - part.down;
    for (std::size_t i = 0; i < kPieces; ++i) {
        const ScreenRect& r = at[i];
        if (r.Empty()) {
            continue;
        }
        l.room[i].box = {(r.left - part.left) / pw, (part.up - r.up) / ph,
                         (r.right - part.left) / pw, (part.up - r.down) / ph};
    }
    l.room[static_cast<std::size_t>(Piece::Hearts)].align = Align::Right;
    l.room[static_cast<std::size_t>(Piece::Popup)].align = Align::Middle;
    l.room[static_cast<std::size_t>(Piece::Boss)].align = Align::Middle;
    l.per_px_x = px_x / pw;
    l.per_px_y = px_y / ph;
    l.size = {kScale, kScale, kScale, kHeldScale, kScale, kBossCardScale};
    return l;
}

/// Where a piece's cut goes in the part (0 to 1), from its place on the bottom screen: its size,
/// at its room's top, on its side; what is beyond the room is left out (`src` cut the same).
struct Cut {
    Box src, dst;
};
inline Cut CutFor(const Layout& l, Piece p, const Box& at) {
    const std::size_t i = static_cast<std::size_t>(p);
    const Room& room = l.room[i];
    Cut c;
    if (!l.on || at.Empty() || room.box.Empty()) {
        return c;
    }
    const float size = p == Piece::Boss ? BossScale(at) : l.size[i];
    const float kx = l.per_px_x * size, ky = l.per_px_y * size;
    const float w = at.Width() * kx, h = at.Height() * ky;
    const float x0 = room.align == Align::Left    ? room.box.x0
                     : room.align == Align::Right ? room.box.x1 - w
                                                  : 0.5f * (room.box.x0 + room.box.x1 - w);
    Box d{x0, room.box.y0, x0 + w, room.box.y0 + h};
    Box s = at;
    // Held to the room, the source cut by as much.
    if (d.x0 < room.box.x0) {
        s.x0 += (room.box.x0 - d.x0) / kx;
        d.x0 = room.box.x0;
    }
    if (d.x1 > room.box.x1) {
        s.x1 -= (d.x1 - room.box.x1) / kx;
        d.x1 = room.box.x1;
    }
    if (d.y1 > room.box.y1) {
        s.y1 -= (d.y1 - room.box.y1) / ky;
        d.y1 = room.box.y1;
    }
    if (d.Empty() || s.Empty()) {
        return {};
    }
    c.src = s;
    c.dst = d;
    return c;
}

/// The live state: the emulation thread's pieces, the XR thread's layout; the renderer reads both.
/// Where a draw of the bottom pass is (its quads' bounds in the bottom screen's pixels), to keep
/// the pieces' own sprites with the game's alpha and leave the backdrop out (census c1 and the
/// owner's states): the hearts' strip, the bottom left corner (item box or special attack), the
/// item held, the pop-up's card. The backdrop, pictures, portraits and bands are larger.
enum class Region : uint8_t { Hearts, Corner, Held, Popup, Boss, None };
/// AzaharFrame kiubosscard: one of the two tiles of a boss's card (nothing else in the bottom pass has
/// their bounds: runs of the Chapter 1 and 2 bosses).
constexpr bool IsBossTile(float x0, float y0, float x1, float y1) {
    const auto near = [](float a, float b) { return a - b < 1.0f && b - a < 1.0f; };
    return near(y0, 0.0f) && near(y1, 240.0f) &&
           ((near(x0, 0.0f) && near(x1, 256.0f)) || (near(x0, 256.0f) && near(x1, 320.0f)));
}
constexpr Region RegionOf(float x0, float y0, float x1, float y1) {
    if (IsBossTile(x0, y0, x1, y1)) {
        return Region::Boss;
    }
    if (!(x1 > x0 && y1 > y0) || x1 - x0 > 300.0f || y1 - y0 > 120.0f || x1 > 330.0f ||
        y1 > 250.0f || y0 < -8.0f) {
        return Region::None;
    }
    if (x0 >= 276.0f && y0 >= 196.0f) {
        return Region::Held;
    }
    if (x0 >= 200.0f && y1 <= 56.0f) {
        return Region::Hearts;
    }
    if (x1 <= 140.0f && y0 >= 170.0f) {
        return Region::Corner;
    }
    if (x0 < 260.0f && y0 >= 100.0f && y1 <= 202.0f) { // it slides in from the left
        return Region::Popup;
    }
    return Region::None;
}
/// The hearts' card's colour as the game draws it (ABGR: white at 0.8); drawn opaque (owner).
inline constexpr uint32_t kHeartsCard = 0xCCFFFFFFu;
/// The region a piece's sprites are in.
constexpr Region RegionFor(Piece p) {
    switch (p) {
    case Piece::Hearts:
        return Region::Hearts;
    case Piece::Item:
    case Piece::Power:
        return Region::Corner;
    case Piece::Held:
        return Region::Held;
    case Piece::Popup:
        return Region::Popup;
    case Piece::Boss:
        return Region::Boss;
    }
    return Region::None;
}

struct Live {
    std::atomic<bool> part{false}; ///< the image has the part: the switch on and the game running
    std::atomic<bool> shown{false}; ///< the XR thread: its layer is on view
    std::atomic<bool> trace{false}; ///< log the draws kept
    /// The battle UI's quads (kiu_hud.h Batch), for the rasterizer to know its draws.
    std::atomic<uint32_t> vertex_base{0}, index_offset{0}, quads{0};
    void SetBatch(const KiuHud::Batch& b) {
        vertex_base.store(b.vertex_base, std::memory_order_relaxed);
        index_offset.store(b.index_offset, std::memory_order_relaxed);
        quads.store(b.quads, std::memory_order_relaxed);
    }
    KiuHud::Batch GetBatch() const {
        return {vertex_base.load(std::memory_order_relaxed),
                index_offset.load(std::memory_order_relaxed), quads.load(std::memory_order_relaxed)};
    }
    void SetPieces(const Pieces& p) {
        std::scoped_lock lock{mutex};
        pieces = p;
    }
    Pieces GetPieces() const {
        std::scoped_lock lock{mutex};
        return pieces;
    }
    void SetLayout(const Layout& l) {
        std::scoped_lock lock{mutex};
        layout = l;
    }
    Layout GetLayout() const {
        std::scoped_lock lock{mutex};
        return layout;
    }

private:
    mutable std::mutex mutex;
    Pieces pieces;
    Layout layout;
};
inline Live g_live;

} // namespace VideoCore::KiuHud2
