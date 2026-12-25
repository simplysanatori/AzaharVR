// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR dq8: Dragon Quest VIII's Culling Follows Head in the Cheats list (frame_xr/dq8_fixes.h
// CheatItems, frame_xr/menu/cheats_tab.h): where it sits, its mark, the question before it turns
// on for another version.

#include <catch2/catch_test_macros.hpp>
#include "frame_xr/dq8_fixes.h"
#include "frame_xr/menu/cheats_tab.h"
#include "frame_xr/menu/mods_segments.h"
#include "frame_xr/menu/name_chip.h"
#include "frame_xr/menu/tab_menu.h"

using namespace FrameXr::Menu;
namespace D = FrameXr::Dq8;
using A = D::Availability;

namespace {

CheatsModel WithBuiltIn(uint64_t title, A a, bool on) {
    CheatsModel m;
    m.cheats = {CheatItem{"Max Gold", CheatSource::Sharkive, false, ""},
                CheatItem{"Walk Through Walls", CheatSource::User, false, ""}};
    for (auto& c : D::CheatItems(title, a, on)) {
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

TEST_CASE("dq8 menu: on in the build it was made with, no chip", "[frame_xr][dq8]") {
    const CheatsModel m = WithBuiltIn(D::kHomeTitle, A::Home, true);
    CHECK(CheatIndices(CheatRows(m, false)) == std::vector<int>{0, 1, 2});
    CHECK(m.cheats[2].enabled);
    CHECK_FALSE(CheatForOtherVersion(m.cheats[2]));
    CHECK(static_cast<NameChip>(CheatChip(m.cheats[2])) == NameChip::None);
}

TEST_CASE("dq8 menu: the USA build's goes under For Another Version and asks first",
          "[frame_xr][dq8]") {
    const CheatsModel m = WithBuiltIn(D::kUsaTitle, A::Other, false);
    CHECK(CheatForOtherVersion(m.cheats[2]));
    CHECK(VersionChip(m.cheats[2].version_note) == "EUR");
    CHECK(CheatIndices(CheatRows(m, false)) == std::vector<int>{0, 1}); // the section closed
    CHECK(CheatIndices(CheatRows(m, true)) == std::vector<int>{0, 1, 2});

    MenuModel model;
    model.mods.cheats = m;
    MenuView v;
    v.confirm = {Id::Cheat, 2, "Culling Follows Head"};
    const ModsDialog d = CompatConfirmDialog(model, v);
    CHECK(d.kind == ModsDialogKind::Mismatch);
    CHECK(d.mod == "This cheat was made for another version of the game. It may not work.");
    CHECK(d.other == "Turn On Anyway");
}

TEST_CASE("dq8 menu: not found: shown, can't be turned on, says why", "[frame_xr][dq8]") {
    const CheatsModel m = WithBuiltIn(D::kEurTitle, A::NotFound, true);
    REQUIRE(m.cheats.size() == 3);
    CHECK(m.cheats[2].unavailable);
    CHECK_FALSE(m.cheats[2].enabled);
    CHECK(m.cheats[2].tooltip == std::string(FrameXr::Sm3dl::kNotFoundTip));
}
