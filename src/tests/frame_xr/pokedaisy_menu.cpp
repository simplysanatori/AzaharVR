// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <vector>

#include "common/alt_core_types.h"
#include "frame_xr/menu/core_rows.h"
#include "frame_xr/menu/mods_tab.h"
#include "frame_xr/menu/tab_menu.h"

namespace M = FrameXr::Menu;

TEST_CASE("PokeDaisy 3DS Mods segment appears only for supported Pokémon titles and draws rows",
          "[pokedaisy3ds][menu]") {
    M::MenuModel model;
    model.mods.pokedaisy.shown = false;

    const auto hidden = M::ModsSegmentsShown(model.mods);
    CHECK(std::find(hidden.begin(), hidden.end(), M::ModsSegment::PokeDaisy) == hidden.end());
    CHECK(M::ShownSegment(model.mods, M::ModsSegment::PokeDaisy) == M::ModsSegment::Cheats);

    model.mods.pokedaisy.shown = true;
    const auto visible = M::ModsSegmentsShown(model.mods);
    CHECK(std::find(visible.begin(), visible.end(), M::ModsSegment::PokeDaisy) != visible.end());
    CHECK(M::ShownSegment(model.mods, M::ModsSegment::PokeDaisy) == M::ModsSegment::PokeDaisy);

    CHECK(M::PerGameSetting(M::Id::Pd3dsCamera));
    CHECK(M::PerGameSetting(M::Id::Pd3dsZoom));
    CHECK(M::OptionsFor(M::Id::Pd3dsCamera) == std::vector<std::string>{"Off", "On"});
    CHECK(M::OptionsFor(M::Id::Pd3dsZoom) == std::vector<std::string>{"1x", "1.35x", "1.75x"});
    CHECK(M::LabelFor(M::Id::Pd3dsCamera) == M::kPd3dsCameraRow);
    CHECK(M::LabelFor(M::Id::Pd3dsZoom) == M::kPd3dsZoomRow);

    // Draw the Mods > PokeDaisy segment into a panel canvas and verify both controls register hits.
    M::MenuView view;
    view.tab = M::Tab::Mods;
    view.mods_segment = M::ModsSegment::PokeDaisy;
    M::TabMenu menu;
    M::Kit kit(1.0f);
    M::Canvas canvas;
    canvas.Init(static_cast<int>(M::kPanelW), static_cast<int>(M::kPanelH));
    kit.Begin(canvas);
    menu.Draw(kit, model, view);

    bool has_camera = false;
    bool has_zoom = false;
    for (const auto& h : menu.Layout().hits) {
        if (h.t.id == M::Id::Pd3dsCamera) {
            has_camera = true;
        }
        if (h.t.id == M::Id::Pd3dsZoom) {
            has_zoom = true;
        }
    }
    CHECK(has_camera);
    CHECK(has_zoom);
}

TEST_CASE("PokeDaisy's segment for a DS game: the Companion's shared rows, no field camera",
          "[pokedaisy3ds][menu]") {
    M::MenuModel model;
    model.core = Common::AltCore::Capabilities::ForNDS(false);
    model.mods.pokedaisy.shown = true;
    model.mods.pokedaisy.nds = true;
    model.pd3ds_companion = 1;

    CHECK(M::RowApplies(M::Id::Pd3dsCompanion, model.core));
    CHECK(M::RowApplies(M::Id::Pd3dsCompanionLocation, model.core));
    CHECK(M::RowApplies(M::Id::PdCompanionFlat, model.core));
    CHECK_FALSE(M::RowApplies(M::Id::Pd3dsCamera, model.core));
    // The 3DS has no Show in Flat yet.
    CHECK_FALSE(M::RowApplies(M::Id::PdCompanionFlat, Common::AltCore::Capabilities::ForN3DS()));
    CHECK(M::OptionsFor(M::Id::PdCompanionFlat) == std::vector<std::string>{"Off", "On"});
    CHECK(M::LabelFor(M::Id::PdCompanionFlat) == M::kPdCompanionFlatRow);
    CHECK(M::PerGameSetting(M::Id::PdCompanionFlat));

    M::MenuView view;
    view.tab = M::Tab::Mods;
    view.mods_segment = M::ModsSegment::PokeDaisy;
    M::TabMenu menu;
    M::Kit kit(1.0f);
    M::Canvas canvas;
    canvas.Init(static_cast<int>(M::kPanelW), static_cast<int>(M::kPanelH));
    kit.Begin(canvas);
    menu.Draw(kit, model, view);

    bool companion = false, location = false, flat = false, camera = false, segment = false;
    for (const auto& h : menu.Layout().hits) {
        companion |= h.t.id == M::Id::Pd3dsCompanion;
        location |= h.t.id == M::Id::Pd3dsCompanionLocation;
        flat |= h.t.id == M::Id::PdCompanionFlat;
        camera |= h.t.id == M::Id::Pd3dsCamera || h.t.id == M::Id::Pd3dsZoom;
        segment |= h.t.id == M::Id::ModsSegment &&
                   h.t.index == static_cast<int>(M::ModsSegment::PokeDaisy);
    }
    CHECK(segment);
    CHECK(companion);
    CHECK(location);
    CHECK(flat);
    CHECK_FALSE(camera);
}

TEST_CASE("PokeDaisy's segment for a DS game with no mods: Cheats, then PokeDaisy",
          "[pokedaisy3ds][menu]") {
    M::MenuModel model;
    model.core = Common::AltCore::Capabilities::ForNDS(false);
    model.core.has_mods = false;
    model.mods.pokedaisy.shown = true;
    model.mods.pokedaisy.nds = true;
    model.pd3ds_companion = 1;

    M::MenuView view;
    view.tab = M::Tab::Mods;
    view.mods_segment = M::ModsSegment::PokeDaisy;
    M::TabMenu menu;
    M::Kit kit(1.0f);
    M::Canvas canvas;
    canvas.Init(static_cast<int>(M::kPanelW), static_cast<int>(M::kPanelH));
    kit.Begin(canvas);
    menu.Draw(kit, model, view);

    std::vector<int> segments;
    bool companion = false;
    for (const auto& h : menu.Layout().hits) {
        if (h.t.id == M::Id::ModsSegment) {
            segments.push_back(h.t.index);
        }
        companion |= h.t.id == M::Id::Pd3dsCompanion;
    }
    CHECK(segments == std::vector<int>{static_cast<int>(M::ModsSegment::Cheats),
                                       static_cast<int>(M::ModsSegment::PokeDaisy)});
    CHECK(companion);
}
