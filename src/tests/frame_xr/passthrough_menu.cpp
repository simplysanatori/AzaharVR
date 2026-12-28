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
    CHECK(HasOptionTips(Id::Background));
    CHECK(ExplainOption(Id::Background, 0) == "A black space around the screens.");
    CHECK(ExplainOption(Id::Background, 1) ==
          "The headset's cameras show your room around the screens.");
    CHECK(ExplainOption(Id::Background, 2) ==
          "One flat colour around the screens, for Virtual Desktop or OBS to remove.");
    // Without passthrough the second segment is Chroma Key, and so is its tip.
    CHECK(BackgroundOptionTip(false, 1) == ExplainOption(Id::Background, 2));
    CHECK(BackgroundOptionTip(true, 1) == ExplainOption(Id::Background, 1));
    CHECK(BackgroundOptionTip(false, 0) == ExplainOption(Id::Background, 0));
    // On PC Chroma Key's tip names the switch to turn on, by the runtime; no other tip changes.
    CHECK(StreamerOf("VirtualDesktopXR 1.1.0") == Streamer::VirtualDesktop);
    CHECK(StreamerOf("SteamVR/OpenXR 2.19.6") == Streamer::SteamVr);
    CHECK(StreamerOf("Monado(XRT) 25.0.0") == Streamer::Other);
    CHECK(StreamerOf("") == Streamer::Other);
    for (const Streamer s : {Streamer::VirtualDesktop, Streamer::SteamVr}) {
        CHECK(BackgroundOptionTip(false, 1, s) != ExplainOption(Id::Background, 2));
        CHECK(BackgroundOptionTip(true, 2, s) == BackgroundOptionTip(false, 1, s));
        CHECK(BackgroundOptionTip(true, 1, s) == ExplainOption(Id::Background, 1));
        CHECK(BackgroundOptionTip(false, 0, s) == ExplainOption(Id::Background, 0));
    }
    CHECK(LabelFor(Id::KeyColor) == "Key Colour");
    CHECK(OptionsFor(Id::KeyColor) == std::vector<std::string>{"Green", "Blue", "Magenta"});
    CHECK(ExplainFor(Id::KeyColor) ==
          "The colour Virtual Desktop, SteamVR or OBS removes to show your room.");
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
