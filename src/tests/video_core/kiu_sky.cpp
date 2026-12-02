// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR: the sky kept in Angel's Aim's First Person (video_core/kiu_sky.h): which draws are the
// sky, and the colour held for the clear.

#include <cmath>
#include <vector>
#include <catch2/catch_test_macros.hpp>
#include "video_core/kiu_sky.h"

namespace {

using VideoCore::KiuSky::Hold;
using VideoCore::KiuSky::Wanted;

TEST_CASE("KiuSky: on in First Person unless the switch is 0", "[video_core][kiu]") {
    CHECK(Wanted(true, nullptr));
    CHECK(Wanted(true, "1"));
    CHECK(Wanted(true, ""));
    CHECK_FALSE(Wanted(true, "0"));
    CHECK_FALSE(Wanted(false, nullptr));
    CHECK_FALSE(Wanted(false, "1"));
}

TEST_CASE("KiuSky: a candidate is the world's opaque textured mesh writing depth",
          "[video_core][kiu]") {
    using VideoCore::KiuSky::Candidate;
    CHECK(Candidate(true, 1440, true, true, true)); // Chapter 1's domes
    CHECK(Candidate(true, 180, true, true, true));  // the terrain first in the game's gap: its shape tells
    CHECK_FALSE(Candidate(false, 1440, true, true, true)); // not through the world's camera
    CHECK_FALSE(Candidate(true, 6, true, true, true));     // a quad
    CHECK_FALSE(Candidate(true, 1440, false, true, true));
    CHECK_FALSE(Candidate(true, 1440, true, false, true)); // blended
    CHECK_FALSE(Candidate(true, 1440, true, true, false));
}

namespace KS = VideoCore::KiuSky;

// Kid Icarus: Uprising's world projection (the probe's rows: no far plane, near 10), and clip
// positions of view-space points through it.
struct Scene {
    float p[4][4] = {{1.2f, 0, 0, 0}, {0, 2.0f, 0, 0}, {0, 0, 1.0f, 10.0f}, {0, 0, -1.0f, 0}};
    std::vector<std::array<float, 4>> clip;
    void Add(float x, float y, float z) {
        const float v[4] = {x, y, z, 1.0f};
        std::array<float, 4> c{};
        for (int i = 0; i < 4; ++i) {
            c[i] = p[i][0] * v[0] + p[i][1] * v[1] + p[i][2] * v[2] + p[i][3] * v[3];
        }
        clip.push_back(c);
    }
    // A dome of rings (upper half and a little below), centre c, radius r, sampled as a mesh's
    // vertices would be spread over its indices: ring after ring.
    void Dome(float cx, float cy, float cz, float r, int rings = 8, int around = 4) {
        for (int i = 0; i < rings; ++i) {
            const float up = -0.2f + 1.6f * static_cast<float>(i) / static_cast<float>(rings);
            for (int j = 0; j < around; ++j) {
                const float a = 6.2831853f * (static_cast<float>(j) + 0.5f * (i % 2)) / around;
                Add(cx + r * std::cos(up) * std::cos(a), cy + r * std::sin(up),
                    cz + r * std::cos(up) * std::sin(a));
            }
        }
    }
    KS::Shape Shape() const {
        return KS::ShapeOf(p, clip.data(), static_cast<u32>(clip.size()));
    }
};

TEST_CASE("KiuSky: a layer candidate is the world's textured, depth tested mesh, any blend",
          "[video_core][kiu]") {
    using VideoCore::KiuSky::LayerCandidate;
    CHECK(LayerCandidate(true, 1056, true, true)); // Chapter 1's clouds, blended
    CHECK_FALSE(LayerCandidate(false, 1056, true, true));
    CHECK_FALSE(LayerCandidate(true, 30, true, true));
    CHECK_FALSE(LayerCandidate(true, 22371, true, true)); // the town's houses: not shaped
    CHECK_FALSE(LayerCandidate(true, 1056, false, true));
    CHECK_FALSE(LayerCandidate(true, 1056, true, false)); // 2D
}

TEST_CASE("KiuSky: each mesh shaped once as a layer or not", "[video_core][kiu]") {
    using VideoCore::KiuSky::Seen;
    Seen seen;
    const u64 clouds = Seen::Key(0x1846CF80, 1056, 0x18400000, 0x1200);
    const u64 hill = Seen::Key(0x184A5980, 3888, 0x18400000, 0x3400);
    CHECK(clouds != hill);
    CHECK(clouds != 0);
    CHECK(seen.Find(clouds) == -1);
    seen.Note(clouds, true);
    seen.Note(hill, false);
    CHECK(seen.Find(clouds) == 1);
    CHECK(seen.Find(hill) == 0);
    for (u32 i = 0; i < Seen::kSize; ++i) { // the oldest replaced first
        seen.Note(Seen::Key(0x22000000 + i, 100, 0, 0), false);
    }
    CHECK(seen.Find(clouds) == -1);
    seen.Note(clouds, true);
    seen.Reset();
    CHECK(seen.Find(clouds) == -1);
}

TEST_CASE("KiuSky: a matrix's inverse", "[video_core][kiu]") {
    Scene s;
    float inv[4][4];
    REQUIRE(KS::Invert(s.p, inv));
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            float v = 0;
            for (int k = 0; k < 4; ++k) {
                v += s.p[i][k] * inv[k][j];
            }
            CHECK(std::fabs(v - (i == j ? 1.0f : 0.0f)) < 1e-5f);
        }
    }
    const float singular[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 1}};
    CHECK_FALSE(KS::Invert(singular, inv));
}

TEST_CASE("KiuSky: the near plane of the world's projection", "[video_core][kiu]") {
    Scene s;
    CHECK(KS::NearOf(s.p) == 10.0f);
    const float ortho[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    CHECK(KS::NearOf(ortho) == 0.0f);
}

TEST_CASE("KiuSky: a draw's shape round the eye", "[video_core][kiu]") {
    Scene s;
    s.Add(0, 0, -100);  // ahead
    s.Add(100, 0, 0);   // right
    s.Add(0, 0, 300);   // behind
    s.Add(-100, 50, 0); // left, up
    const KS::Shape sh = s.Shape();
    CHECK(sh.n == 4);
    CHECK(std::fabs(sh.near - 100.0f) < 0.1f);
    CHECK(std::fabs(sh.far - 300.0f) < 0.1f);
    CHECK(sh.behind == 0.25f);
    CHECK(std::fabs(sh.gap - 90.0f) < 0.1f);
}

TEST_CASE("KiuSky: Chapter 1's domes are skies, the terrain is not", "[video_core][kiu]") {
    const float near = 10.0f;
    // The first section's dome: the eye inside it, its vertices 6,100 to 26,900 away (probe P1).
    Scene a;
    a.Dome(170, -9800, 10, 20000);
    CHECK(KS::LooksLikeSky(a.Shape(), near));
    // After the canyon: centred 48,000 ahead, 51,500 to 56,800 away, none of its first vertices
    // behind: round the eye all the same.
    Scene b;
    b.Dome(50, 0, -47300, 54000);
    CHECK(KS::LooksLikeSky(b.Shape(), near));
    // The terrain drawn first in the game's gap: ground ahead and below.
    Scene c;
    for (int i = 0; i < 32; ++i) {
        c.Add(-3000.0f + 200.0f * i, -80.0f, -100.0f - 190.0f * i);
    }
    CHECK_FALSE(KS::LooksLikeSky(c.Shape(), near));
    // Canyon walls all round, near.
    Scene d;
    d.Dome(0, 0, 0, 400);
    CHECK_FALSE(KS::LooksLikeSky(d.Shape(), near));
    // Far mountains, ahead only.
    Scene e;
    for (int i = 0; i < 32; ++i) {
        const float a2 = -0.6f + 1.2f * i / 31.0f;
        e.Add(15000.0f * std::sin(a2), 500.0f, -15000.0f * std::cos(a2));
    }
    CHECK_FALSE(KS::LooksLikeSky(e.Shape(), near));
    // Too few vertices to tell.
    Scene f;
    f.Dome(0, 0, 0, 20000, 1, 4);
    CHECK_FALSE(KS::LooksLikeSky(f.Shape(), near));
    CHECK_FALSE(KS::LooksLikeSky(a.Shape(), 0.0f)); // no perspective projection
}

TEST_CASE("KiuSky: keep the sky, else draw the kept one first if fresh", "[video_core][kiu]") {
    CHECK(KS::Decide(true, false) == KS::Step::Keep);
    CHECK(KS::Decide(true, true) == KS::Step::Keep);
    CHECK(KS::Decide(false, true) == KS::Step::Replay);
    CHECK(KS::Decide(false, false) == KS::Step::None);
}

TEST_CASE("KiuSky: each eye's sky kept apart and expired after 2 s of its pictures",
          "[video_core][kiu]") {
    KS::Ages ages;
    const u32 left = ages.Begin(0x18080000);
    const u32 right = ages.Begin(0x18100000);
    CHECK(left != right);
    CHECK_FALSE(ages.Fresh(left));
    ages.Kept(left);
    ages.Kept(right);
    CHECK(ages.AnyKept());
    // The game's gap: ten frames, both eyes, no sky.
    for (int i = 0; i < 10; ++i) {
        CHECK(ages.Begin(0x18080000) == left);
        CHECK(ages.Begin(0x18100000) == right);
        CHECK(ages.Fresh(left));
        CHECK(ages.Fresh(right));
    }
    CHECK(ages.Since(left) == 10);
    ages.Kept(left); // back for the left eye
    for (u32 i = 0; i < KS::Ages::kExpirePictures - 10; ++i) {
        ages.Begin(0x18100000);
    }
    CHECK(ages.Fresh(right));
    ages.Begin(0x18100000);
    CHECK_FALSE(ages.Fresh(right)); // 2 s without one: a new area
    CHECK(ages.Fresh(left));
    // More colour buffers than slots: the stalest is taken over, its sky dropped.
    for (u32 c = 1; c <= KS::Ages::kSlots; ++c) {
        ages.Begin(0x20000000 + c);
    }
    CHECK_FALSE(ages.Fresh(left));
    ages.Reset();
    CHECK_FALSE(ages.AnyKept());
}

TEST_CASE("KiuSky: the kept draw's camera is this picture's", "[video_core][kiu]") {
    float kept[96][4] = {};
    float now[96][4] = {};
    for (int r = 0; r < 96; ++r) {
        for (int c = 0; c < 4; ++c) {
            kept[r][c] = 1.0f;
            now[r][c] = 2.0f;
        }
    }
    KS::SpliceRows(kept, now, 86, 7); // the projection (86-89) and the view (90-92)
    CHECK(kept[85][3] == 1.0f);
    CHECK(kept[86][0] == 2.0f);
    CHECK(kept[92][3] == 2.0f);
    CHECK(kept[93][0] == 1.0f);
    CHECK(kept[29][0] == 1.0f); // the dome's own rows stay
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
