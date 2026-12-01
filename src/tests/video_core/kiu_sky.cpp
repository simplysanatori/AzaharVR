// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR: the sky kept in Angel's Aim's First Person (video_core/kiu_sky.h): which draws are the
// sky, and the colour held for the clear.

#include <catch2/catch_test_macros.hpp>
#include "video_core/kiu_sky.h"

namespace {

using VideoCore::KiuSky::Hold;
using VideoCore::KiuSky::SkyDraw;
using VideoCore::KiuSky::Wanted;

TEST_CASE("KiuSky: on in First Person unless the switch is 0", "[video_core][kiu]") {
    CHECK(Wanted(true, nullptr));
    CHECK(Wanted(true, "1"));
    CHECK(Wanted(true, ""));
    CHECK_FALSE(Wanted(true, "0"));
    CHECK_FALSE(Wanted(false, nullptr));
    CHECK_FALSE(Wanted(false, "1"));
}

TEST_CASE("KiuSky: the dome is the world's opaque textured 1440-index draw", "[video_core][kiu]") {
    CHECK(SkyDraw(true, 1440, true, true, true));
    CHECK_FALSE(SkyDraw(false, 1440, true, true, true)); // not through the world's camera
    CHECK_FALSE(SkyDraw(true, 180, true, true, true));   // the terrain first in the game's gap
    CHECK_FALSE(SkyDraw(true, 1056, true, true, true));  // the dome's texture, another mesh
    CHECK_FALSE(SkyDraw(true, 1440, false, true, true));
    CHECK_FALSE(SkyDraw(true, 1440, true, false, true)); // blended
    CHECK_FALSE(SkyDraw(true, 1440, true, true, false));
}

TEST_CASE("KiuSky: a test colour from the switch", "[video_core][kiu]") {
    using VideoCore::KiuSky::TestColour;
    CHECK(TestColour("ff00ff") == 0xFFFF00FFu);
    CHECK(TestColour("00FF7f") == 0xFF00FF7Fu);
    CHECK(TestColour(nullptr) == 0);
    CHECK(TestColour("1") == 0);
    CHECK(TestColour("0") == 0);
    CHECK(TestColour("ff00f") == 0);
    CHECK(TestColour("ff00ff0") == 0);
    CHECK(TestColour("gg00ff") == 0);
    // a colour is not "0": the sky is kept (Wanted) and shown in that colour
    CHECK(VideoCore::KiuSky::Wanted(true, "ff00ff"));
}

TEST_CASE("KiuSky: black until the sky is sampled, then its colour", "[video_core][kiu]") {
    Hold h;
    CHECK(h.ClearColour() == std::array<float, 4>{});
    h.Sampled({255, 0, 0, 255}); // no sky drawn yet: not held
    CHECK_FALSE(h.Held());
    CHECK(h.ClearColour() == std::array<float, 4>{});
    h.SkyDrawn();
    h.Sampled({51, 102, 204, 255});
    REQUIRE(h.Held());
    const auto c = h.ClearColour();
    CHECK(c[0] == 0.2f);
    CHECK(c[1] == 0.4f);
    CHECK(c[2] == 0.8f);
    CHECK(c[3] == 1.0f);
}

TEST_CASE("KiuSky: held through the game's gap, dropped after too long", "[video_core][kiu]") {
    Hold h;
    h.SkyDrawn();
    h.Sampled({51, 102, 204, 255});
    // Ten frames of both eyes with no sky: the colour stays.
    for (int i = 0; i < 20; ++i) {
        CHECK(h.ClearColour()[2] == 0.8f);
    }
    h.SkyDrawn(); // it is back
    for (u32 i = 0; i < Hold::kExpirePictures; ++i) {
        CHECK(h.ClearColour()[2] == 0.8f);
    }
    // Then black (a land room, a state loaded elsewhere).
    CHECK(h.ClearColour() == std::array<float, 4>{});
    CHECK_FALSE(h.Held());
    // A late sample from before does not bring it back without a sky.
    h.Sampled({51, 102, 204, 255});
    CHECK_FALSE(h.Held());
    h.SkyDrawn();
    h.Sampled({51, 102, 204, 255});
    CHECK(h.Held());
    h.Reset();
    CHECK_FALSE(h.Held());
}

TEST_CASE("KiuSky: sampled at most every quarter second", "[video_core][kiu]") {
    Hold h;
    CHECK(h.SampleDue(1'000'000'000));
    CHECK_FALSE(h.SampleDue(1'000'000'000 + Hold::kSampleNs - 1));
    CHECK(h.SampleDue(1'000'000'000 + Hold::kSampleNs));
    CHECK(h.SampleDue(5)); // the clock went back (a new run): at once
}

} // namespace
