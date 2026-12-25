// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Next-gen 3D: which draws are the sky in True 3D (video_core/vr_sky_draw.h).

#include <catch2/catch_test_macros.hpp>
#include "video_core/vr_sky_draw.h"

namespace {

using VideoCore::SkyDraw::Pictures;
using VideoCore::SkyDraw::Wanted;

constexpr std::uint32_t kColor = 0x18000000, kDepth = 0x18300000, kEnd = 0x18400000;

/// The picture is shown, then the depth buffer cleared for the next.
void Next(Pictures& p) {
    p.Sent(kColor);
    p.Cleared(kDepth, kEnd);
}

void World(Pictures& p, std::uint32_t depth = kDepth) {
    p.Draw(kColor, depth, true, 453);
    p.Draw(kColor, depth, true, 5298);
}

TEST_CASE("SkyDraw: on unless the switch is 0", "[video_core]") {
    CHECK(Wanted(nullptr));
    CHECK(Wanted("1"));
    CHECK_FALSE(Wanted("0"));
}

TEST_CASE("SkyDraw: drawn first without the depth test, before a world", "[video_core]") {
    Pictures p;
    CHECK_FALSE(p.Draw(kColor, kDepth, false, 288)); // the first picture: not known yet
    World(p);
    Next(p);
    // Dragon Quest XI: the dome, then its cloud layers
    CHECK(p.Draw(kColor, kDepth, false, 288));
    CHECK(p.Draw(kColor, kDepth, false, 216));
    CHECK(p.Draw(kColor, kDepth, false, 72));
    CHECK_FALSE(p.Draw(kColor, kDepth, true, 453)); // the land
    CHECK_FALSE(p.Draw(kColor, kDepth, false, 48)); // the HUD, after it
}

TEST_CASE("SkyDraw: both screens in turn in the same buffers", "[video_core]") {
    Pictures p;
    for (int i = 0; i < 3; i++) {
        Next(p);
        p.Draw(kColor, kDepth, false, 288);
        World(p);
        Next(p);
        p.Draw(kColor, kDepth, false, 6); // the bottom screen: flat
    }
    Next(p);
    CHECK(p.Draw(kColor, kDepth, false, 288));
}

TEST_CASE("SkyDraw: flat pictures have no sky", "[video_core]") {
    Pictures p;
    World(p);
    for (int i = 0; i < 2; i++) { // a menu over the whole screen, two pictures on
        Next(p);
        p.Draw(kColor, kDepth, false, 48);
    }
    Next(p);
    CHECK_FALSE(p.Draw(kColor, kDepth, false, 48));

    Pictures quads; // quads with depth are not a world
    for (int i = 0; i < 3; i++) {
        Next(quads);
        CHECK_FALSE(quads.Draw(kColor, kDepth, false, 48));
        quads.Draw(kColor, kDepth, true, 6);
    }
}

TEST_CASE("SkyDraw: a clear of another buffer, or none, starts no picture", "[video_core]") {
    Pictures p;
    World(p);
    p.Sent(kColor);
    p.Cleared(0x18000000, kDepth); // the colour buffer before it: its end is not in it
    CHECK_FALSE(p.Draw(kColor, kDepth, false, 288));
    p.Cleared(0x18000000, kEnd); // both at once
    CHECK(p.Draw(kColor, kDepth, false, 288));
    CHECK_FALSE(p.Draw(kColor, 0, false, 288)); // no depth buffer
}

TEST_CASE("SkyDraw: a depth clear halfway starts no picture", "[video_core]") {
    Pictures p;
    World(p);
    Next(p);
    CHECK(p.Draw(kColor, kDepth, false, 288)); // the sky
    World(p);
    p.Cleared(kDepth, kEnd); // depth again, for a HUD of models
    CHECK_FALSE(p.Draw(kColor, kDepth, false, 120));
    p.Sent(0x18100000); // another picture
    p.Cleared(kDepth, kEnd);
    CHECK_FALSE(p.Draw(kColor, kDepth, false, 120));
}

TEST_CASE("SkyDraw: more buffers than it holds", "[video_core]") {
    Pictures p;
    World(p);
    for (std::uint32_t i = 1; i <= 8; i++) {
        p.Draw(kColor, kDepth + i * 0x100000, true, 100);
    }
    Next(p);
    CHECK_FALSE(p.Draw(kColor, kDepth, false, 288)); // forgotten: as an unknown one
}

} // namespace
