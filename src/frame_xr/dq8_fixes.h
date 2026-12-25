// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR dq8: a fix to Dragon Quest VIII's own code, built in (an entry in the Mods tab's
// Cheats list, frame_xr/menu/cheats_tab.h, CheatSource::BuiltIn).
//
//   Culling Follows Head  The game culls on the CPU with a frustum (six world planes) it builds
//                         each frame from its cull camera: the view (camera +0x148, 3x4), the
//                         projection (+0x1a8, 4x4) and the near and far (the projection's
//                         parameters, +0x260). In Immersive mode the picture turns with the head
//                         (mode 3 multiplies the game's view by the head's rotation) and is drawn
//                         wider than the game's picture (the margins), so the sides and whatever
//                         the head turns to were left out. The scene's call to the frustum
//                         builder (a tail call, "b builder", in the scene update) goes through a
//                         stub that copies those three onto the stack, turns the view by the same
//                         rotation the renderer uses (V' = R V), divides the projection's rows by
//                         the margins drawn (row 0 by the one up and down, row 1 across: the 3DS
//                         picture lies on its side), and builds the frustum from the copy. The
//                         host writes R and the two factors into a block after the stub at each
//                         VBlank (cull_turn.h). The game's camera, the hero and the controls stay
//                         as they are; only what is culled changes.
//
// Nothing is at a fixed address: the call and the builder are found in the loaded code by their
// instructions (branch offsets left out), the stub goes at the end of the code segment's zero
// padding (after the Sharkive cheats' code there, which ends at 0x53be80 on EUR), and every word
// is checked before it is written. Pure; the emulation thread's side is dq8_hooks.cpp. Tests:
// src/tests/frame_xr/dq8_fixes.cpp.

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "frame_xr/cull_turn.h"
#include "frame_xr/menu/cheats_tab.h"
#include "frame_xr/sm3dl_fixes.h" // the code reading and word checks (Code, Pattern, Write, Decide)

namespace FrameXr::Dq8 {

using Sm3dl::Availability;
using Sm3dl::Code;
using Sm3dl::Decide;
using Sm3dl::Step;
using Sm3dl::Wanted;
using Sm3dl::Write;

inline constexpr uint64_t kEurTitle = 0x000400000018F200ULL;
inline constexpr uint64_t kUsaTitle = 0x000400000018F100ULL;
/// The build the fix was made with: Europe 1.0 (the owner's copy).
inline constexpr uint64_t kHomeTitle = kEurTitle;
/// Dragon Quest VIII: Journey of the Cursed King, Europe and USA.
bool IsTitle(uint64_t title);

// The words the player sees (drafts, to be approved).
struct FixText {
    const char* name;
    const char* tooltip;
    bool recommended; ///< the Recommended badge, first in the list: once tested and shipped
};
inline constexpr FixText kText{"Culling Follows Head",
                               "Draws what the game leaves out where you look.", false};

// ---- the spots ----

/// A B (always) from `from` to `to`.
uint32_t EncodeB(uint32_t from, uint32_t to);
bool IsB(uint32_t word);

inline constexpr uint32_t kCaveBytes = 0x100; ///< the stub and its block, at the segment's end
inline constexpr uint32_t kCaveSlack = 0x40;  ///< zero before it too
inline constexpr std::size_t kStubWords = 51;
inline constexpr std::size_t kStubCallIndex = 48; ///< the stub's BL to the builder
inline constexpr uint32_t kBlockOffset = 0xCC;    ///< from the stub: R (9 floats), a, b
inline constexpr std::size_t kBlockWords = 11;
/// The scene update's tail call to the builder, in its pattern.
inline constexpr std::size_t kCallIndex = 6;

struct Spots {
    uint32_t cave = 0;    ///< the stub; 0: no room
    uint32_t call = 0;    ///< the scene update's "b builder" (ours: "b stub")
    uint32_t builder = 0; ///< the frustum builder's entry (r0 the scene's +8, r1 the cull camera)
    std::string why;      ///< "" when found
    bool Ok() const {
        return why.empty();
    }
};

/// The spots in `code`; `segment_end`: the end of the code segment (page aligned). The game's
/// code as loaded, or with our patch in (a save state made with it on).
Spots Locate(const Code& code, uint32_t segment_end);

/// Whether every spot is where it is in the build the fix was made with: Europe 1.0.
bool HomeLayout(const Spots& s);

/// The stub at `at`, calling `builder`.
std::array<uint32_t, kStubWords> CullStub(uint32_t at, uint32_t builder);

/// The block for a view: R, then a = 1 / factor_y (the projection's row 0) and b = 1 / factor_x
/// (row 1).
std::array<float, kBlockWords> Block(const CullTurn::View& v);

/// What the stub hands the builder, for the tests: the view turned and the projection's rows
/// scaled as its instructions do.
struct CullCamera {
    std::array<float, 12> view;
    std::array<float, 16> projection;
};
CullCamera StubCamera(const std::array<float, 12>& view, const std::array<float, 16>& projection,
                      const std::array<float, kBlockWords>& block);

/// The fix's words: the stub, its block (`any`: whatever is there may be replaced), then the
/// call. Empty when its spots weren't found.
std::vector<Write> Words(const Spots& s, const std::array<float, kBlockWords>& block);
/// Whether `addr` is in the block (read as data only: no code cache to flush).
bool InBlock(const Spots& s, uint32_t addr);

// ---- the Cheats list ----

/// "for EUR, this game is USA": the version note of the fix in another build.
std::string VersionNote(uint64_t title);

/// The built-in entry for the Cheats list (none when `a` is Unknown or not this game).
std::vector<Menu::CheatItem> CheatItems(uint64_t title, Availability a, bool enabled);

} // namespace FrameXr::Dq8
