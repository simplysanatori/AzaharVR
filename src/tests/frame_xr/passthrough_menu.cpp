// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR passthrough: the menu's Background, Key Color and See-Through Sky rows.

#include <algorithm>
#include <string>
#include <vector>
#include <catch2/catch_test_macros.hpp>
#include "frame_xr/menu/tab_menu.h"

using namespace FrameXr::Menu;

TEST_CASE("Passthrough: Background's choices", "[passthrough]") {
    CHECK(BackgroundOptions(true) ==
          std::vector<std::string>{"Black", "Passthrough", "Chroma Key"});
    CHECK(BackgroundOptions(false) == std::vector<std::string>{"Black", "Chroma Key"});
    for (int v = 0; v < 3; v++) {
        CHECK(BackgroundValue(true, BackgroundIndex(true, v)) == v);
    }
    CHECK(BackgroundIndex(false, 0) == 0);
    CHECK(BackgroundIndex(false, 1) == 0); // Passthrough where it is not offered: black
    CHECK(BackgroundIndex(false, 2) == 1);
    CHECK(BackgroundValue(false, 0) == 0);
    CHECK(BackgroundValue(false, 1) == 2);
    CHECK(BackgroundValue(false, 5) == 2);
}

TEST_CASE("Passthrough: the rows, their words and locks", "[passthrough]") {
    CHECK(LabelFor(Id::Background) == "Background");
    CHECK(ExplainFor(Id::Background) == "What shows behind the screens.");
    CHECK(LabelFor(Id::KeyColor) == "Key Color");
    CHECK(OptionsFor(Id::KeyColor) == std::vector<std::string>{"Green", "Blue", "Magenta"});
    CHECK(ExplainFor(Id::KeyColor) ==
          "The colour Virtual Desktop or OBS removes to show your room.");
    CHECK(LabelFor(Id::SeeThroughSky) == "See-Through Sky");
    CHECK(ExplainFor(Id::SeeThroughSky) == "Shows the Background where the game draws only its "
                                           "sky, so its world sits in your room.");
    CHECK(ExplainLock(Lock::BackgroundBlack) ==
          "Choose Passthrough or Chroma Key for the Background.");
    CHECK(PerGameSetting(Id::SeeThroughSky));
    CHECK(PerGameSetting(Id::KeyColor));
    CHECK(PerGameSetting(Id::Background));
    CHECK(SectionOf(Id::SeeThroughSky) == SettingsSection::Graphics);
    CHECK(SectionOf(Id::KeyColor) == SettingsSection::General);

    CHECK(SeeThroughSkyLock(true, 0) == Lock::BackgroundBlack);
    CHECK(SeeThroughSkyLock(true, 1) == Lock::None);
    CHECK(SeeThroughSkyLock(true, 2) == Lock::None);
    CHECK(SeeThroughSkyLock(false, 1) == Lock::BackgroundBlack);
    CHECK(SeeThroughSkyLock(false, 2) == Lock::None);

    MenuModel m;
    const auto has = [&](SettingsSection section, Id id) {
        const auto ids = RowIds(Tab::Settings, m, section);
        return std::find(ids.begin(), ids.end(), id) != ids.end();
    };
    m.background = 0;
    CHECK(has(SettingsSection::General, Id::Background));
    CHECK_FALSE(has(SettingsSection::General, Id::KeyColor));
    m.background = 1;
    CHECK_FALSE(has(SettingsSection::General, Id::KeyColor));
    m.background = 2;
    CHECK(has(SettingsSection::General, Id::KeyColor)); // only while Chroma Key
    CHECK(has(SettingsSection::Graphics, Id::SeeThroughSky));
    CHECK_FALSE(has(SettingsSection::Immersive, Id::SeeThroughSky));
    m.immersive_mode = 0;
    CHECK(has(SettingsSection::Graphics, Id::SeeThroughSky)); // in every mode
    CHECK_FALSE(has(SettingsSection::Immersive, Id::SeeThroughSky));
}

TEST_CASE("Menu Pauses Game: a global switch in General", "[frame_xr]") {
    CHECK(LabelFor(Id::MenuPausesGame) == "Menu Pauses Game");
    CHECK(ExplainFor(Id::MenuPausesGame) == "Pauses the game while this menu is open.");
    CHECK_FALSE(PerGameSetting(Id::MenuPausesGame));
    CHECK(SectionOf(Id::MenuPausesGame) == SettingsSection::General);
}
