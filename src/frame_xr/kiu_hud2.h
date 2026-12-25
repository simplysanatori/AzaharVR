// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame kiuhud2: Kid Icarus: Uprising's bottom-screen battle HUD (the heart count, the item
// box, the power icon, the item held and the "You got treasure!" pop-up) for Angel's Aim with the
// Bottom Screen Off (OnFor; test switch AZAHARFRAME_KIU_HUD2 0 or 1 over it; KIU_HOOKS.md
// "Bottom-screen HUD"). Read each VBlank from the game's memory, never written:
//
// - whether a piece is drawn: the tests its call in the bottom screen's UI drawing makes (EUR
//   0xA181F4: the hearts' 0xA18450, the pop-up's 0xA185EC with the item held, the item box's
//   0xA18684, the power icon's 0xA186B4), and the pop-up's own (its alpha, the item held);
// - where: the 2D batch's list of flushes (context +0x44, +0x4C long; only the top pass's buffer
//   flip at 0x60D4E8 empties it), each run of quads with the texture it is drawn with, and the
//   quads' corners in the context's vertex buffer of this frame (+0x30 or +0x34, by +0x14). A run
//   is the bottom pass's when it starts at or past the top pass's end (+0x128).
//
// Which piece and when (the calls, their objects) was learnt from UprisingHack's notes, a PC port
// of the game (https://github.com/patricksmill/UprisingHack, GPL-3.0-or-later); every address was
// found again in each build by its code. No code or layout of it is used.
//
// Pure, unit tested (src/tests/frame_xr/kiu_hud2.cpp).

#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

#include "frame_xr/input/kiu_turn.h"
#include "frame_xr/kiu_first_person.h"
#include "frame_xr/kiu_ui.h"
#include "video_core/kiu_hud2.h"

namespace FrameXr::Kiu::Hud2 {

using Input::KiuTurn::CodeWord;

/// The code that says what the fields and the list are; any other word and nothing is read.
inline constexpr std::array<CodeWord, 22> kCodeEur{{
    {0xA18450, 0xEB000402}, // bl 0xA19460 (the hearts' strip)
    {0xA19474, 0xE5900000}, // ldr r0, [r0] (its flags)
    {0xA19478, 0xE31000A0}, // tst r0, #0xA0 (none drawn)
    {0xA18288, 0xE59400DC}, // ldr r0, [r4, #0xDC] (the pop-up)
    {0xA185EC, 0xEBFF4704}, // bl 0x9EA204 (the pop-up and the item held)
    {0xB52758, 0xE5901100}, // ldr r1, [r0, #0x100] (its alpha)
    {0xB52768, 0xE5900114}, // ldr r0, [r0, #0x114] (the item held)
    {0x9EACC8, 0xED96AA46}, // vldr s20, [r6, #0x118] (its alpha)
    {0xA18610, 0xE3550000}, // cmp r5, #0 (the item box, else the power icon)
    {0xA18684, 0xEBFFDF2A}, // bl 0xA10334 (the item box)
    {0xA18698, 0xE3100901}, // tst r0, #0x4000 (the power icon)
    {0xA186B4, 0xEBFFEBB3}, // bl 0xA13588 (the power icon)
    {0x60DB98, 0xE1A02009}, // mov r2, r9 (r9: [ctx+0x31C4] set)
    {0x60D514, 0xE0841100}, // add r1, r4, r0, lsl #2 (the buffer flip)
    {0x60D51C, 0xE5911030}, // ldr r1, [r1, #0x30] (this frame's vertices)
    {0x60D520, 0xE584003C}, // str r0, [r4, #0x3C] (no quads)
    {0x60D52C, 0xE584004C}, // str r0, [r4, #0x4C] (an empty list)
    {0x92F608, 0xE59040F4}, // ldr r4, [r0, #0xF4] (the flush: the texture)
    {0x92F640, 0xE78C1103}, // str r1, [r12, r3, lsl #2] (a state word)
    {0x92F6B8, 0xE1855406}, // orr r5, r5, r6, lsl #8 (a run: its first quad)
    {0x92F6C4, 0xE78C1103}, // str r1, [r12, r3, lsl #2] (the run)
    {0x92EF4C, 0xEC810A02}, // vstmia r1, {s0, s1} (a quad's corner: x, y)
}};
inline constexpr std::array<CodeWord, 22> kCodeUsaRev1{{
    {0xA181CC, 0xEB000402},
    {0xA191F0, 0xE5900000},
    {0xA191F4, 0xE31000A0},
    {0xA18004, 0xE59400DC},
    {0xA18368, 0xEBFF473F},
    {0xB524D8, 0xE5901100},
    {0xB524E8, 0xE5900114},
    {0x9EAB30, 0xED96AA46},
    {0xA1838C, 0xE3550000},
    {0xA18400, 0xEBFFDF2A},
    {0xA18414, 0xE3100901},
    {0xA18430, 0xEBFFEBB3},
    {0x60DA4C, 0xE1A02009},
    {0x60D3C8, 0xE0841100},
    {0x60D3D0, 0xE5911030},
    {0x60D3D4, 0xE584003C},
    {0x60D3E0, 0xE584004C},
    {0x92F470, 0xE59040F4},
    {0x92F4A8, 0xE78C1103},
    {0x92F520, 0xE1855406},
    {0x92F52C, 0xE78C1103},
    {0x92EDB4, 0xEC810A02},
}};
template <class Reader>
bool CodeMatches(const Reader& m, bool usa) {
    for (const CodeWord& c : usa ? kCodeUsaRev1 : kCodeEur) {
        uint32_t w = 0;
        if (!m.Read32(c.addr, w) || w != c.word) {
            return false;
        }
    }
    return true;
}

// The context (Ui::kBattleUi's +0x140).
inline constexpr uint32_t kBufferIndex = 0x14, kBuffers = 0x30, kQuadsNow = 0x3C;
inline constexpr uint32_t kList = 0x44, kListLength = 0x4C, kTopEnd = 0x128;
inline constexpr uint32_t kPowersHere = 0x31C4; ///< a byte: the item box, else the power icon
// The bottom screen's UI (context + Ui::kBottom).
inline constexpr uint32_t kUiPopup = 0xDC, kUiItemAlpha = 0xFC, kUiPowerAlpha = 0x1B4;
inline constexpr uint32_t kUiBossArt = 0x294, kUiBossShare = 0x298;
inline constexpr uint32_t kFlagNoHearts = 0xA0, kFlagHeartsFade = 0x10, kFlagPowerIcon = 0x4000;
// The pop-up's object.
inline constexpr uint32_t kPopupAlpha = 0x100, kHeld = 0x114, kHeldAlpha = 0x118;
/// The least alpha the game draws (one step of 255).
inline constexpr float kLeastAlpha = 1.0f / 255.0f;

inline constexpr uint32_t kQuadBytes = 0x60, kVertexBytes = 24;
inline constexpr uint32_t kMostQuads = 1024, kMostWords = 4096;
inline constexpr uint32_t kNoTexture = 0xFFFFFFFFu;

// The list's words. A state word (bit 31) may name the texture of what follows (bits 4 to 13,
// with bit 27); a run (bit 31 clear): its first quad (bits 8 to 17), how many (bits 0 to 7),
// flags (bits 24 to 30) and how many words of its own follow it (bits 18 to 23: a matrix of 16
// floats for each of bits 24 and 25).
constexpr bool IsState(uint32_t w) {
    return (w >> 31) != 0;
}
constexpr uint32_t TextureOf(uint32_t w) {
    return (w & 0x08000000u) != 0 ? (w >> 4) & 0x3FFu : kNoTexture;
}
constexpr uint32_t RunFirst(uint32_t w) {
    return (w >> 8) & 0x3FFu;
}
constexpr uint32_t RunCount(uint32_t w) {
    return w & 0xFFu;
}
constexpr uint32_t RunExtra(uint32_t w) {
    return (w >> 18) & 0x3Fu;
}
constexpr uint32_t RunFlags(uint32_t w) {
    return (w >> 24) & 0x7Fu;
}
/// Bits 24 and 25: its quads are in a space of their own (not the screen's pixels).
constexpr bool RunMoved(uint32_t w) {
    return (w & 0x03000000u) != 0;
}

/// In the bottom screen's pixels, from the top left (x right, y down).
struct Rect {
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
    constexpr Rect Union(const Rect& o) const {
        if (o.Empty()) {
            return *this;
        }
        if (Empty()) {
            return o;
        }
        return {std::min(x0, o.x0), std::min(y0, o.y0), std::max(x1, o.x1), std::max(y1, o.y1)};
    }
    constexpr Rect Clipped(const Rect& o) const {
        const Rect r{std::max(x0, o.x0), std::max(y0, o.y0), std::min(x1, o.x1),
                     std::min(y1, o.y1)};
        return r.Empty() ? Rect{} : r;
    }
    constexpr bool operator==(const Rect&) const = default;
};
inline constexpr Rect kScreen{0.0f, 0.0f, 320.0f, 240.0f};

/// One run of the bottom pass.
struct Run {
    uint32_t first = 0, count = 0;
    uint32_t texture = kNoTexture; ///< the last state word's, before it
    uint32_t flags = 0;
    bool moved = false;
    Rect rect; ///< its quads' corners, all of them
    constexpr bool operator==(const Run&) const = default;
};

/// The bottom pass's runs of the last frame the game drew, in order. False: the context, its list
/// or its vertices are not as known (a frame half built reads as runs that are not all there,
/// which the caller does not take for absent pieces).
template <class Reader>
bool BottomRuns(const Reader& m, uint32_t ctx, std::vector<Run>& out) {
    out.clear();
    uint32_t list = 0, length = 0, top_end = 0, quads = 0, index = 0, buffer = 0;
    if (!m.Read32(ctx + kList, list) || !m.Read32(ctx + kListLength, length) ||
        !m.Read32(ctx + kTopEnd, top_end) || !m.Read32(ctx + kQuadsNow, quads) ||
        !m.Read32(ctx + kBufferIndex, index) || index > 1 ||
        !m.Read32(ctx + kBuffers + 4 * index, buffer) || list < 0x08000000u ||
        list >= 0x40000000u || (list & 3u) != 0 || buffer < 0x08000000u ||
        buffer >= 0x40000000u || (buffer & 3u) != 0 || length > kMostWords ||
        quads > kMostQuads || top_end > quads) {
        return false;
    }
    uint32_t texture = kNoTexture;
    for (uint32_t i = 0; i < length; ++i) {
        uint32_t w = 0;
        if (!m.Read32(list + 4 * i, w)) {
            return false;
        }
        if (IsState(w)) {
            if (TextureOf(w) != kNoTexture) {
                texture = TextureOf(w);
            }
            continue;
        }
        i += RunExtra(w);
        const uint32_t first = RunFirst(w), count = RunCount(w);
        if (count == 0 || first < top_end) {
            continue;
        }
        if (first + count > quads) {
            return false;
        }
        Run r;
        r.first = first;
        r.count = count;
        r.texture = texture;
        r.flags = RunFlags(w);
        r.moved = RunMoved(w);
        for (uint32_t q = first; q < first + count; ++q) {
            for (uint32_t k = 0; k < 4; ++k) {
                const uint32_t at = buffer + q * kQuadBytes + k * kVertexBytes;
                uint32_t x = 0, y = 0;
                if (!m.Read32(at, x) || !m.Read32(at + 4, y)) {
                    return false;
                }
                const float fx = std::bit_cast<float>(x), fy = std::bit_cast<float>(y);
                if (!(fx > -2048.0f && fx < 2048.0f && fy > -2048.0f && fy < 2048.0f)) {
                    return false;
                }
                r.rect.x0 = (q == first && k == 0) ? fx : std::min(r.rect.x0, fx);
                r.rect.y0 = (q == first && k == 0) ? fy : std::min(r.rect.y0, fy);
                r.rect.x1 = (q == first && k == 0) ? fx : std::max(r.rect.x1, fx);
                r.rect.y1 = (q == first && k == 0) ? fy : std::max(r.rect.y1, fy);
            }
        }
        out.push_back(r);
    }
    return true;
}

/// What the bottom screen's UI and the pop-up say is drawn (the calls' own tests).
struct Fields {
    bool known = false;
    uint32_t flags = 0;          ///< the bottom UI's +0
    bool powers_here = false;    ///< the item box's place, else the power icon's
    float item_alpha = 0.0f, power_alpha = 0.0f;
    bool boss = false;           ///< a boss's art instead of the strip
    float boss_share = 0.0f;     ///< how much of it shows
    uint32_t popup = 0;          ///< the pop-up's object
    float popup_alpha = 0.0f;
    uint32_t held = 0;           ///< the item held (0: none)
    float held_alpha = 0.0f;
    constexpr bool operator==(const Fields&) const = default;
};
template <class Reader>
Fields ReadFields(const Reader& m, uint32_t ctx) {
    Fields f;
    const uint32_t ui = ctx + Ui::kBottom;
    uint32_t here = 0, item = 0, power = 0, boss = 0, share = 0;
    if (!m.Read32(ui, f.flags) || !m.Read32(ctx + kPowersHere, here) ||
        !m.Read32(ui + kUiItemAlpha, item) || !m.Read32(ui + kUiPowerAlpha, power) ||
        !m.Read32(ui + kUiBossArt, boss) || !m.Read32(ui + kUiBossShare, share) ||
        !m.Read32(ui + kUiPopup, f.popup)) {
        return f;
    }
    f.powers_here = (here & 0xFFu) != 0;
    f.item_alpha = std::bit_cast<float>(item);
    f.power_alpha = std::bit_cast<float>(power);
    // The strip is left out for a boss's art (the game's test: an art and its share above 0.001).
    f.boss_share = std::bit_cast<float>(share);
    f.boss = static_cast<int32_t>(boss) >= 0 && f.boss_share > 0.001f;
    if (f.popup != 0) {
        uint32_t alpha = 0, held_alpha = 0;
        if (f.popup < 0x08000000u || f.popup >= 0x40000000u || (f.popup & 3u) != 0 ||
            !m.Read32(f.popup + kPopupAlpha, alpha) || !m.Read32(f.popup + kHeld, f.held) ||
            !m.Read32(f.popup + kHeldAlpha, held_alpha)) {
            return f;
        }
        f.popup_alpha = std::bit_cast<float>(alpha);
        f.held_alpha = std::bit_cast<float>(held_alpha);
        if (static_cast<int32_t>(f.held) <= 0) {
            f.held = 0;
        }
    }
    f.known = true;
    return f;
}

using VideoCore::KiuHud2::Box;
using VideoCore::KiuHud2::kPieces;
using VideoCore::KiuHud2::Piece;
using VideoCore::KiuHud2::Pieces;

/// Which piece a run of the bottom pass is part of, by where it is and its texture (census c1 of
/// the bottom pass's runs, EUR, KIU_HOOKS.md "Bottom-screen HUD"); none: kPieces.
/// - hearts: the strip at the top right (its frame 233..320 x 0..50, the heart and the count);
/// - the bottom left: on land the item box (the powers' panel, 0..136 x 176..240), in the air the
///   special attack's icon (5..93 x 192..240), by `powers_here`;
/// - held: the tab at the bottom right (286..320 x 206..240, by the reference, not seen);
/// - the pop-up: texture 2 across the middle (23..301 x 118..191, by the reference, not seen).
inline std::size_t PieceOf(const Run& r, bool powers_here) {
    const Rect& q = r.rect;
    if (!r.moved && VideoCore::KiuHud2::IsBossTile(q.x0, q.y0, q.x1, q.y1)) {
        return static_cast<std::size_t>(Piece::Boss); // AzaharFrame kiubosscard
    }
    if (r.moved || q.Empty() || q.x1 > 330.0f || q.y1 > 250.0f) {
        return kPieces; // the backdrop, the pictures
    }
    if (q.x0 >= 276.0f && q.y0 >= 196.0f) {
        return static_cast<std::size_t>(Piece::Held);
    }
    if (q.x0 >= 200.0f && q.y1 <= 56.0f) {
        return static_cast<std::size_t>(Piece::Hearts);
    }
    if (q.x1 <= 140.0f && q.y0 >= 170.0f) {
        return static_cast<std::size_t>(powers_here ? Piece::Item : Piece::Power);
    }
    if (r.texture == 2 && q.y0 >= 100.0f && q.y1 <= 200.0f && q.Width() >= 40.0f) {
        return static_cast<std::size_t>(Piece::Popup);
    }
    return kPieces;
}

/// Whether the HUD is drawn: AZAHARFRAME_KIU_HUD2 "0" never, "1" always (test overrides);
/// otherwise with Angel's Aim's first person on and its Bottom Screen Off (with the Bottom Screen
/// in view or on the wrist the game's own pieces are there: no doubles). `hud2`: the switch, null
/// unset.
inline bool OnFor(const char* hud2, bool first_person, FirstPerson::BottomScreen bottom) {
    if (hud2 && std::string_view{hud2} == "0") {
        return false;
    }
    if (hud2 && std::string_view{hud2} == "1") {
        return true;
    }
    return first_person && bottom == FirstPerson::BottomScreen::Off;
}

/// What is asked: OnFor, each piece by Bottom Screen HUD's rows unless its own switch is 0 or 1,
/// and the item box only without the Power Menu (which shows the same).
struct Asked {
    bool on = false;
    std::array<bool, kPieces> piece{true, true, true, true, true, true};
    bool power_menu = false; ///< the Power Menu shows the powers (the item box's)
    bool power_dots = false; ///< and the special attack's charge (the power icon's)
};

/// The pieces Bottom Screen HUD's settings ask for: Hearts and Intensity (the strip), Items (the item
/// box, the power icon, the item held), Treasure Pop-up. A boss's card has no row of its own
/// (AZAHARFRAME_KIU_HUD2_BOSS=0 leaves it out).
inline std::array<bool, kPieces> PiecesWanted(bool hearts, bool items, bool popup) {
    // AzaharFrame kiubosscard: a boss's card with any of them.
    return {hearts, items, items, items, popup, hearts || items || popup};
}

/// Each piece drawn by the game's own tests, where its runs are. A piece drawn whose runs are not
/// found this VBlank (a frame half built) keeps its last place for kHold VBlanks.
inline constexpr int kHold = 6;
class Tracker {
public:
    Pieces Update(const Asked& asked, bool battle, const Ui::State& ui, const Fields& f,
                  const std::vector<Run>& runs, bool runs_read) {
        Pieces out;
        std::array<Rect, kPieces> found{};
        if (runs_read) {
            for (const Run& r : runs) {
                const std::size_t i = PieceOf(r, f.powers_here);
                if (i < kPieces) {
                    found[i] = found[i].Union(r.rect.Clipped(kScreen));
                }
            }
        }
        const bool any = asked.on && battle && ui.known && ui.shown && !ui.page && !ui.paused &&
                         f.known && (f.flags & Ui::kBottomOther) == 0;
        std::array<float, kPieces> alpha{};
        if (any) {
            const auto at = [](Piece p) { return static_cast<std::size_t>(p); };
            alpha[at(Piece::Hearts)] =
                (f.flags & (kFlagNoHearts | kFlagHeartsFade)) == 0 && !f.boss &&
                        !ui.illustration && !ui.talk_below
                    ? 1.0f
                    : 0.0f;
            alpha[at(Piece::Item)] =
                f.powers_here && !asked.power_menu ? std::clamp(f.item_alpha, 0.0f, 1.0f) : 0.0f;
            alpha[at(Piece::Power)] = !f.powers_here && (f.flags & kFlagPowerIcon) != 0 &&
                                              !asked.power_dots
                                          ? std::clamp(f.power_alpha, 0.0f, 1.0f)
                                          : 0.0f;
            alpha[at(Piece::Held)] = f.held != 0 ? std::clamp(f.held_alpha, 0.0f, 1.0f) : 0.0f;
            alpha[at(Piece::Popup)] =
                f.popup_alpha >= kLeastAlpha ? std::clamp(f.popup_alpha, 0.0f, 1.0f) : 0.0f;
            alpha[at(Piece::Boss)] = f.boss ? std::clamp(f.boss_share, 0.0f, 1.0f) : 0.0f;
            out.boss = !f.boss || !asked.piece[at(Piece::Boss)] ? VideoCore::KiuHud2::Boss::None
                       : (ui.raw_parts & Ui::kPartHealth) != 0  ? VideoCore::KiuHud2::Boss::Fight
                                                                : VideoCore::KiuHud2::Boss::Shown;
        }
        for (std::size_t i = 0; i < kPieces; ++i) {
            if (!found[i].Empty()) {
                last_[i] = found[i];
                held_[i] = kHold;
            } else if (held_[i] > 0 && !(runs_read && alpha[i] == 0.0f)) {
                --held_[i];
            } else {
                held_[i] = 0;
            }
            const bool place = held_[i] > 0;
            if (asked.piece[i] && place && alpha[i] * 255.0f >= 1.0f) {
                out.at[i] = {last_[i].x0, last_[i].y0, last_[i].x1, last_[i].y1};
                out.alpha[i] = alpha[i];
                if (i == static_cast<std::size_t>(Piece::Boss)) { // AzaharFrame kiubosscard
                    out.at[i] = VideoCore::KiuHud2::BossCut(out.boss == VideoCore::KiuHud2::Boss::Fight);
                }
            }
        }
        return out;
    }

private:
    std::array<Rect, kPieces> last_{};
    std::array<int, kPieces> held_{};
};

/// Live, any thread: OnFor with Angel's Aim's first person and its Bottom Screen now
/// (FirstPerson::BottomScreenNow), the rows' settings, the switches (AZAHARFRAME_KIU_HUD2_HEARTS
/// and the rest) and the Power Menu's setting.
Asked AskedNow();
inline bool Wanted() {
    return AskedNow().on;
}
/// Each VBlank while the game runs: the part in the bottom screen's image, by OnFor alone (so the
/// image is not remade as battles come and go).
void Part(bool game);

} // namespace FrameXr::Kiu::Hud2
