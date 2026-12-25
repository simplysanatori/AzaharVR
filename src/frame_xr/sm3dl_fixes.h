// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR sm3dl: two fixes to Super Mario 3D Land's own code, built in (no menu row: two entries
// in the Mods tab's Cheats list, frame_xr/menu/cheats_tab.h, CheatSource::BuiltIn).
//
//   Wider Culling     The game culls models at the sides with its camera's angle (getFovy's
//                     degrees, one call in the cull pass). Through a stub that multiplies that
//                     angle by k, the sides of a wider drawn view (Immersive's Render Margin, or
//                     the scales as field of view) fill in; the picture drawn is the same.
//                     k = atan(m tan(fovy/2)) / (fovy/2), m the margin drawn (the larger axis),
//                     fovy 45 (1-1's camera). In Immersive mode 3 the picture also turns with
//                     the head (the renderer multiplies the game's view by the head's rotation,
//                     immersive.cpp FillInverseView); the cull pass's call that builds the frustum
//                     from the game's view matrix goes through a second stub that turns that view
//                     by the same rotation first (a 3x3 block the host writes each VBlank, the
//                     identity when not in mode 3). Only the culling turns: the game's camera, Mario and the
//                     controls stay as they are. m 1 and not mode 3 (or no Immersive): no patch.
//   No Cutscene Bars  The CinemaFrame layout is the letterbox: two black pictures, PicTopFrame
//                     and PicBottomFrame, at the top and bottom of the 3DS picture; with a margin
//                     they float inside the scene. A stub runs the layout's constructor, then the
//                     game's hide-pane-by-name on both. Its animations move and fade the two
//                     pictures but switch only the parent's visibility, so they stay hidden.
//
// Nothing is at a fixed address: each spot is found in the loaded code by its instructions (a
// branch's offset left out, since it moves with the code), the stubs go at the end of the code
// segment's zero padding, and every word is checked before it is written. A spot not found, or a
// word that is neither the game's nor ours: that fix is left out and the log says why.
// Pure; the emulation thread's side is sm3dl_hooks.cpp. Tests: src/tests/frame_xr/sm3dl_fixes.cpp.

#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "frame_xr/menu/cheats_tab.h"

namespace FrameXr::Sm3dl {

/// Super Mario 3D Land's titles (as presets.cpp and hack_list.cpp list them).
bool IsTitle(uint64_t title);
/// The build the fixes were made with: USA (its Rev 0 and Rev 1 have the same code).
inline constexpr uint64_t kHomeTitle = 0x0004000000054000ULL;

enum class Fix : int { WiderCulling = 0, NoCutsceneBars = 1 };
inline constexpr int kFixCount = 2;

// The words the player sees, in one place (drafts, to be approved).
struct FixText {
    const char* name;
    const char* tooltip;
    bool recommended; ///< the Recommended badge, first in the list: once tested and shipped
};
inline constexpr std::array<FixText, kFixCount> kText{{
    {"Wider Culling", "Draws what the game leaves out at the sides of a wider view.", false},
    {"No Cutscene Bars", "Hides the black bars in cutscenes.", false},
}};
/// A fix whose spots this copy's code doesn't have.
inline constexpr const char* kNotFoundTip = "This copy's code is different, so it can't be used.";

// ---- ARM ----

/// A BL (always) from `from` to `to`.
uint32_t EncodeBl(uint32_t from, uint32_t to);
/// A B or BL with condition always.
bool IsBranch(uint32_t word);
bool IsBl(uint32_t word);
/// Where a B or BL at `at` goes.
uint32_t BranchTarget(uint32_t at, uint32_t word);
/// An ARM data-processing immediate (imm12: rotate and 8 bits).
uint32_t ArmImmediate(uint32_t imm12);

/// The game's code as loaded: `bytes` from `base`.
struct Code {
    uint32_t base = 0;
    std::span<const uint8_t> bytes;
    bool Has(uint32_t addr, uint32_t size = 4) const;
    uint32_t Word(uint32_t addr) const; ///< 0 outside
};

/// A pattern of words: where `branch` is true, any B/BL (its offset moves with the code);
/// elsewhere the word as it is.
struct Pattern {
    std::vector<uint32_t> words;
    std::vector<bool> branch;
};
/// Every address where `p` matches (word aligned).
std::vector<uint32_t> FindAll(const Code& code, const Pattern& p);

// ---- the spots ----

struct CallSite {
    uint32_t at = 0;
    uint32_t function = 0; ///< what the game's own BL there calls
    bool operator==(const CallSite&) const = default;
};

/// The cull pass's far distance: models further than this along its view aren't drawn. The game's
/// camera looks down at the course and never shows that far; a head turned along it does (1-1:
/// trees, crates and part of a house missing). Ours is the distance the game's own two other
/// frustums use.
inline constexpr float kGameFar = 2000.0f;
inline constexpr float kOurFar = 10000.0f;

inline constexpr uint32_t kCaveBytes = 0xC0;  ///< both stubs, at the end of the code segment
inline constexpr uint32_t kCaveSlack = 0x40;  ///< zero before it too
inline constexpr uint32_t kCullStubOffset = 0x00;
inline constexpr uint32_t kCinemaStubOffset = 0x20;
inline constexpr std::size_t kCullStubWords = 6;
inline constexpr std::size_t kCinemaStubWords = 29;
/// The head-turn stub and its block, just before the cave (and the zeros checked before that).
inline constexpr uint32_t kHeadBytes = 0xC0;
inline constexpr std::size_t kHeadStubWords = 31;
inline constexpr uint32_t kHeadBlockOffset = 0x7C; ///< from the stub: the turn, 9 floats
inline constexpr std::size_t kHeadBlockWords = 9;

/// A rotation for the cull pass's view, row-major 3x3 (R[i][k] at 3i+k), multiplied in from the
/// left (V' = R V) as the renderer does: the identity leaves it as it is.
using Turn = std::array<float, 9>;
inline constexpr Turn kNoTurn{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};

struct Spots {
    uint32_t cave = 0; ///< 0: no room
    uint32_t get_fovy = 0;
    CallSite cull;               ///< at 0: not found
    uint32_t frustum = 0;        ///< builds the cull frustum from the game's 3x4 view matrix
    CallSite frustum_call;       ///< the cull pass's call to it
    uint32_t far_word = 0;       ///< the cull pass's far distance (0: not the one known, left alone)
    uint32_t HeadStub() const { return cave - kHeadBytes; }
    uint32_t hide_pane = 0;
    std::vector<CallSite> cinema; ///< every BL that makes a "CinemaFrame" layout
    std::array<uint32_t, 2> ctors{}; ///< the constructors those call (one or two)
    std::string why_cull, why_bars; ///< "" when found
    bool CullOk() const { return why_cull.empty(); }
    bool BarsOk() const { return why_bars.empty(); }
};

/// The spots in `code`; `segment_end`: the end of the code segment (page aligned). The game's
/// code as loaded, or with our patches in (a save state made with them on).
Spots Locate(const Code& code, uint32_t segment_end);

/// Whether every spot is where it is in the build the fixes were made with: USA Rev 1.
bool HomeLayout(const Spots& s, Fix fix);

/// k for margin `m` and the camera's vertical angle (degrees): 1 for m <= 1.
float CullFactor(float margin, float fovy_deg = 45.0f);

std::array<uint32_t, kCullStubWords> CullStub(uint32_t at, uint32_t get_fovy, float k);
/// The head-turn stub at `at` (its block follows it, kHeadBlockOffset): r1's view matrix turned
/// by the block's rotation onto the stack, then `frustum` with it.
std::array<uint32_t, kHeadStubWords> HeadStub(uint32_t at, uint32_t frustum);
/// What the stub computes: V' = R V on all four columns (V row-major 3x4: world to camera; the
/// frustum builder inverts it into the camera's axes and position).
std::array<float, 12> TurnedView(const std::array<float, 12>& v, const Turn& r);
/// The renderer's mode 3 multiplies the game's view by inv_view's rotation part:
/// V' = R V, R[i][k] = inv_view[4k + i] (rasterizer_accelerated.cpp, translation zeroed).
Turn TurnFromInverseView(const std::array<float, 16>& inv_view);

std::array<uint32_t, kCinemaStubWords> CinemaStub(uint32_t at, uint32_t ctor_a, uint32_t ctor_b,
                                                  uint32_t hide_pane);

/// One word of a fix: what the game has there, and what the fix puts.
struct Write {
    uint32_t addr = 0;
    uint32_t original = 0;
    uint32_t patched = 0;
    bool any = false; ///< a value (Wider Culling's k): whatever is there may be replaced
    bool data = false; ///< read as data only (the turn's block): no code cache to flush
    bool operator==(const Write&) const = default;
};
/// The words of `fix` (stubs first, then the calls); `k` and `turn` for Wider Culling. Empty when
/// its spots weren't found.
std::vector<Write> Words(const Spots& s, Fix fix, float k = 1.0f, const Turn& turn = kNoTurn);

/// What to do with the words as they are now (`now[i]` at `words[i].addr`), to have the fix on
/// or off.
struct Step {
    enum class Kind : uint8_t { Nothing, Write, Refuse } kind = Kind::Nothing;
    std::vector<std::pair<uint32_t, uint32_t>> writes; ///< address, value
    std::string why; ///< Refuse: the first word that is neither
};
Step Decide(const std::vector<Write>& words, const std::vector<uint32_t>& now, bool on);

// ---- the Cheats list ----

enum class Availability : uint8_t {
    Unknown, ///< not this game, or its code not read yet
    Home,    ///< the build it was made with: on unless turned off
    Other,   ///< found in another build: off unless turned on (asks first)
    NotFound,
};

/// The setting (per game): 0 automatic (on in the home build), 1 on, 2 off.
bool Wanted(uint32_t setting, Availability a);

/// "for USA, this game is EUR": the version note of a fix in another build.
std::string VersionNote(uint64_t title);

/// The two built-in entries for the Cheats list (none when `a` is Unknown for both).
std::vector<Menu::CheatItem> CheatItems(uint64_t title, const std::array<Availability, 2>& a,
                                        const std::array<bool, 2>& enabled);

} // namespace FrameXr::Sm3dl
