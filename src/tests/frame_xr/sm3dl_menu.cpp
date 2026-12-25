// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR sm3dl: Super Mario 3D Land's built-in fixes in the Cheats list (frame_xr/sm3dl_fixes.h
// CheatItems, frame_xr/menu/cheats_tab.h): where they sit, their mark, the question before one
// for another version turns on.

#include <catch2/catch_test_macros.hpp>
#include "frame_xr/menu/cheats_tab.h"
#include "frame_xr/menu/mods_segments.h"
#include "frame_xr/menu/name_chip.h"
#include "frame_xr/menu/tab_menu.h"
#include "frame_xr/sm3dl_fixes.h"

using namespace FrameXr::Menu;
namespace S = FrameXr::Sm3dl;
using A = S::Availability;

namespace {

CheatsModel WithBuiltIns(uint64_t title, std::array<A, 2> a) {
    CheatsModel m;
    m.cheats = {CheatItem{"Infinite Lives", CheatSource::Sharkive, false, ""},
                CheatItem{"Moon Jump", CheatSource::User, false, ""}};
    for (auto& c : S::CheatItems(title, a, {true, false})) {
        m.cheats.push_back(c);
    }
    return m;
}

std::vector<int> CheatIndices(const std::vector<CheatRow>& rows) {
    std::vector<int> out;
    for (const CheatRow& r : rows) {
        if (r.kind == CheatRow::Kind::Cheat) {
            out.push_back(r.index);
        }
    }
    return out;
}

} // namespace

TEST_CASE("sm3dl menu: the home build's fixes are this version's cheats", "[frame_xr][sm3dl]") {
    const CheatsModel m = WithBuiltIns(S::kHomeTitle, {A::Home, A::Home});
    const auto rows = CheatRows(m, false);
    CHECK(CheatIndices(rows) == std::vector<int>{0, 1, 2, 3}); // in file order, none recommended
    CHECK(static_cast<NameChip>(CheatChip(m.cheats[2])) == NameChip::None); // a built-in, not recommended
    CHECK(static_cast<NameChip>(CheatChip(m.cheats[0])) == NameChip::None);
}

TEST_CASE("sm3dl menu: another build's fixes go under For Another Version", "[frame_xr][sm3dl]") {
    const CheatsModel m = WithBuiltIns(0x0004000000054100ULL, {A::Other, A::NotFound});
    CHECK(CheatForOtherVersion(m.cheats[2]));
    CHECK(VersionChip(m.cheats[2].version_note) == "USA");
    auto rows = CheatRows(m, false);
    CHECK(CheatIndices(rows) == std::vector<int>{0, 1}); // the section starts closed
    rows = CheatRows(m, true);
    CHECK(CheatIndices(rows) == std::vector<int>{0, 1, 2, 3});
    CHECK(m.cheats[3].unavailable);
    CHECK_FALSE(m.cheats[3].enabled);

    // Turning one on asks first, with the usual words.
    MenuModel model;
    model.mods.cheats = m;
    MenuView v;
    v.confirm = {Id::Cheat, 2, "Wider Culling"};
    const ModsDialog d = CompatConfirmDialog(model, v);
    CHECK(d.kind == ModsDialogKind::Mismatch);
    CHECK(d.mod == "This cheat was made for another version of the game. It may not work.");
    CHECK(d.other == "Turn On Anyway");
}

TEST_CASE("sm3dl menu: a recommended cheat comes first, with the badge", "[frame_xr][sm3dl]") {
    CheatsModel m = WithBuiltIns(S::kHomeTitle, {A::Home, A::Home});
    m.cheats[3].recommended = true; // No Cutscene Bars, once shipped
    auto rows = CheatRows(m, false);
    CHECK(CheatIndices(rows) == std::vector<int>{3, 0, 1, 2});
    CHECK(static_cast<NameChip>(CheatChip(m.cheats[3])) == NameChip::Recommended);

    // In For Another Version too.
    m = WithBuiltIns(0x0004000000053F00ULL, {A::Other, A::Other});
    m.cheats[3].recommended = true;
    rows = CheatRows(m, true);
    CHECK(CheatIndices(rows) == std::vector<int>{0, 1, 3, 2});
}
