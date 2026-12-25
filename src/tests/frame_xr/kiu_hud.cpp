// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <algorithm>
#include <array>
#include <cmath>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "video_core/kiu_hud.h"
#include "video_core/kiu_hud_fade.h"
#include "video_core/vr_view_matrix.h"

using Catch::Approx;
using namespace VideoCore::KiuHud;

namespace {
constexpr float kRad = 3.14159265f / 180.0f;
/// First person's screen on the Frame: 126 x 112 degrees, 5 degrees down.
const float kTanX = std::tan(63.0f * kRad), kTanY = std::tan(56.0f * kRad);
Place At(const Wanted& w = {}) {
    return PlaceFor(w, kTanX, kTanY, -5.0f * kRad);
}
/// Where a vertex of the game's frame is seen (degrees across and up from straight ahead), after
/// the shader's division by the factors.
struct Seen {
    float across, up;
};
Seen See(float across, float up, const Place& p, float f = 1.0f, float fy = 1.0f) {
    // A small triangle about the point, so the point's own group decides.
    // `across` to the right: clip's y is to the left.
    Vertex t[3] = {{up, -across, 0.2f, 1.0f},
                   {up + 1e-4f, -across, 0.2f, 1.0f},
                   {up, -across + 1e-4f, 0.2f, 1.0f}};
    Move(t, 3, p, f, fy);
    REQUIRE(t[0].w == 2.0f);
    REQUIRE(t[0].z / t[0].w == Approx(0.2f));
    return {std::atan(-t[0].y / t[0].w / f * kTanX) / kRad,
            std::atan(t[0].x / t[0].w / fy * kTanY) / kRad - 5.0f};
}
} // namespace

TEST_CASE("Kid Icarus HUD: which draws", "[frame_xr][kiu140]") {
    Draw d{true, false, true, true, 0x218D1300, 18};
    REQUIRE(MayBeHud(d));
    Draw x = d;
    x.top_viewport = false; // the bottom screen
    REQUIRE_FALSE(MayBeHud(x));
    x = d;
    x.depth_test = true; // the world and its sprites
    REQUIRE_FALSE(MayBeHud(x));
    x = d;
    x.blended = false;
    REQUIRE_FALSE(MayBeHud(x));
    x = d;
    x.texture = 0x18328000; // a copy of a picture
    REQUIRE_FALSE(MayBeHud(x));
    x = d;
    x.vertices = 4000;
    REQUIRE_FALSE(MayBeHud(x));

    const Vertex whole[3] = {{-1, -1, 0, 1}, {1, -1, 0, 1}, {-1, 1, 0, 1}};
    REQUIRE_FALSE(Movable(whole, 3)); // a fade
    const Vertex bar[3] = {{0.8f, -1, 0, 1}, {0.9f, -1, 0, 1}, {0.8f, -0.3f, 0, 1}};
    REQUIRE(Movable(bar, 3)); // on the frame's edge: still moved whole
    const Vertex world[3] = {{0.8f, -1, 0, 1}, {0.9f, -1, 0, 1}, {0.8f, -0.3f, 0, 12}};
    REQUIRE_FALSE(Movable(world, 3));
}

TEST_CASE("Kid Icarus HUD: in view, in its own shape", "[frame_xr][kiu140]") {
    const Place p = At();
    REQUIRE(p.on);
    // All of the game's frame within 31 degrees aside and 33 up and down.
    for (const float a : {-1.0f, -0.33f, 0.0f, 0.58f, 1.0f}) {
        for (const float u : {-1.0f, 0.0f, 0.95f}) {
            const Seen s = See(a, u, p);
            INFO(a << ", " << u << ": " << s.across << ", " << s.up);
            REQUIRE(std::abs(s.across) < 31.0f);
            REQUIRE(std::abs(s.up) < 33.0f);
        }
    }
    REQUIRE(See(-0.7f, -0.85f, p).up < -18.0f); // the practice counters: well under the reticle
    // Square stays square: 0.1 of the frame's height is 24 px, across 24 px is 0.12.
    const float tall = p.half_up * 0.2f * kTanY, wide = p.half_across * 0.12f * kTanX;
    REQUIRE(tall == Approx(wide).epsilon(0.01));
    Wanted w;
    w.size = 50;
    REQUIRE(At(w).half_across < 0.6f * p.half_across);
    // The game drawing past its frame (outside battles): the same place.
    const Seen a = See(-0.67f, 0.85f, p), b = See(-0.67f, 0.85f, p, 3.96f, 5.0f);
    REQUIRE(a.across == Approx(b.across).margin(0.01));
    REQUIRE(a.up == Approx(b.up).margin(0.01));
    REQUIRE_FALSE(PlaceFor({}, 0.0f, 1.0f, 0.0f).on);
}

TEST_CASE("Kid Icarus HUD: the bar and the score, linked and apart", "[frame_xr][kiu140]") {
    const auto bar_l = [](const Place& p) { return See(-0.99f, 0.86f, p).across; };
    const auto bar_r = [](const Place& p) { return See(-0.34f, 0.86f, p).across; };
    const auto score_l = [](const Place& p) { return See(0.585f, 0.86f, p).across; };
    const auto score_r = [](const Place& p) { return See(0.99f, 0.86f, p).across; };
    for (const int size : {40, 100, 200}) {
        for (const float at : {-20.0f, 0.0f, 15.0f}) {
            Wanted w;
            w.size = size;
            w.across = at;
            w.height = 10.0f;
            const Place p = At(w);
            INFO(size << " at " << at);
            // Side by side, never on each other, and one unit about where it is asked for.
            REQUIRE(bar_r(p) < score_l(p));
            REQUIRE(score_l(p) - bar_r(p) < 0.1f * (score_r(p) - bar_l(p)));
            REQUIRE(bar_l(p) < at);
            REQUIRE(score_r(p) > at);
            REQUIRE(See(-0.665f, 0.86f, p).up == Approx(10.0f).margin(0.2));
            REQUIRE(See(0.79f, 0.86f, p).up == Approx(10.0f).margin(0.2));
        }
    }
    REQUIRE(bar_l(At()) == Approx(-score_r(At())).margin(0.7)); // in the middle
    // Apart: each where it is asked for, the other not moved.
    Wanted w;
    w.linked = false;
    w.bar_across = -25.0f;
    w.bar_height = -12.0f;
    w.score_across = 30.0f;
    w.score_height = 25.0f;
    const Place p = At(w);
    REQUIRE(See(-0.665f, 0.86f, p).across == Approx(-25.0f).margin(0.2));
    REQUIRE(See(-0.665f, 0.86f, p).up == Approx(-12.0f).margin(0.2));
    REQUIRE(See(0.79f, 0.86f, p).across == Approx(30.0f).margin(0.2));
    REQUIRE(See(0.79f, 0.86f, p).up == Approx(25.0f).margin(0.2));
    // The rest of the HUD does not move with them.
    REQUIRE(See(0.0f, 0.0f, p).up == Approx(6.0f).margin(0.2));
    REQUIRE(See(0.0f, 0.0f, At()).up == Approx(6.0f).margin(0.2));
}

TEST_CASE("Kid Icarus HUD: the subtitles, where they are asked for", "[frame_xr][kiu140]") {
    Draw d{true, false, true, true, 0x181A8000, 12, 512, 128, 0};
    REQUIRE(IsSubtitle(d));
    for (const auto change : {0, 1, 2, 3}) {
        Draw x = d;
        x.width = change == 0 ? 256 : x.width;
        x.texture = change == 1 ? 0x2188B680 : x.texture;
        x.vertices = change == 2 ? 6 : x.vertices;
        x.top_viewport = change != 3;
        REQUIRE_FALSE(IsSubtitle(x));
    }
    for (const float height : {-30.0f, -18.0f, 10.0f}) {
        for (const int size : {50, 130, 250}) {
            Wanted w;
            w.subtitle_height = height;
            w.subtitle_size = size;
            const Place p = At(w);
            // At two depths of w, the game drawing past its frame or not: the line left of the
            // middle (a draw log's numbers), its middle straight ahead after.
            for (const float q : {1.0f, 3.0f}) {
                for (const float f : {1.0f, 3.96f}) {
                    Vertex v[4] = {{-0.53f * q, 0.80f * q, 0.2f * q, q},
                                   {-0.53f * q, -0.15f * q, 0.2f * q, q},
                                   {-0.77f * q, 0.80f * q, 0.2f * q, q},
                                   {-0.77f * q, -0.15f * q, 0.2f * q, q}};
                    REQUIRE(MoveSubtitle(v, 4, p, f, f));
                    const auto up = [&](int i) { return std::atan(v[i].x / v[i].w / f * kTanY) / kRad - 5.0f; };
                    const auto side = [&](int i) { return std::atan(v[i].y / v[i].w / f * kTanX) / kRad; };
                    REQUIRE(0.5f * (up(0) + up(2)) == Approx(height).margin(0.6));
                    REQUIRE(side(0) == Approx(-side(1)).margin(0.01));
                    REQUIRE(v[2].z / v[2].w == Approx(0.2f));
                    // As wide as its share of the frame, the frame 60 degrees at 100.
                    REQUIRE(std::tan(side(0) * kRad) ==
                            Approx(0.475f * std::tan(30.0f * kRad) * static_cast<float>(size) / 100.0f).margin(0.002));
                }
            }
        }
    }
    Vertex world[3] = {{0, 0, 0, 1}, {0, 1, 0, 4}, {1, 1, 0, 1}};
    REQUIRE_FALSE(MoveSubtitle(world, 3, At(), 1.0f, 1.0f));
}

TEST_CASE("Kid Icarus HUD: a page outside a battle keeps its layout", "[kiu140]") {
    using namespace VideoCore::KiuHud;
    const Place p = PagePlace(4.0f, 5.0f);
    REQUIRE(p.on);
    REQUIRE(p.page);
    // Pieces at a top corner, the middle and the foot: each over the game's own frame.
    for (const float up : {0.9f, 0.0f, -0.9f}) {
        for (const float across : {-0.9f, 0.0f, 0.9f}) {
            Vertex v[3] = {{up, across, 0, 1}, {up + 0.02f, across, 0, 1}, {up, across + 0.02f, 0, 1}};
            Move(v, 3, p, 4.0f, 5.0f);
            REQUIRE(std::abs(v[0].x / v[0].w - up) < 1e-5f);
            REQUIRE(std::abs(v[0].y / v[0].w - across) < 1e-5f);
            REQUIRE(v[0].w == 2.0f);
        }
    }
    Live live;
    live.Set(p);
    REQUIRE(live.Get().page);
    REQUIRE_FALSE(PagePlace(0.5f, 1.0f).on);
}

TEST_CASE("Kid Icarus HUD: the text texture's other draws are pieces; text targets are wide",
          "[frame_xr][kiu140]") {
    using namespace VideoCore::KiuHud;
    Draw d;
    d.top_viewport = d.blended = d.textured = true;
    d.texture = 0x181A8000;
    d.vertices = 24;
    d.width = 512;
    d.height = 128;
    REQUIRE(IsText(d));
    REQUIRE_FALSE(IsSubtitle(d));
    d.vertices = 12;
    REQUIRE(IsText(d));
    REQUIRE(IsSubtitle(d));
    d.width = 256; // a picture of the world
    REQUIRE_FALSE(IsText(d));
    REQUIRE(IsTextTarget(512.0f, 128.0f));
    REQUIRE_FALSE(IsTextTarget(240.0f, 400.0f));
    REQUIRE_FALSE(IsTextTarget(240.0f, 320.0f));
    REQUIRE_FALSE(IsTextTarget(128.0f, 256.0f));
}

TEST_CASE("Kid Icarus HUD: what a draw is, by what is known of the game's 2D",
          "[frame_xr][kiuhud]") {
    const Draw piece{true, false, true, true, 0x218D1300, 42, 256, 256, 9};
    const Draw battery{true, false, true, true, 0x2188B680, 6, 256, 128, 9};
    const Draw subtitle{true, false, true, true, 0x181A8000, 12, 512, 128, 0};
    const Draw list{true, false, true, true, 0x181A8000, 24, 512, 128, 0};
    Draw line{true, false, true, false, 0, 12}; // a page's rule: no texture
    Draw mark{true, false, false, true, 0x18400000, 30, 256, 256, 12}; // added light, from VRAM
    Draw glyphs{true, false, true, true, 0x27C06080, 60, 128, 32, 11}; // a menu's words

    SECTION("the batch not known (another build, the code differs): the old way") {
        CHECK(Decide(piece, false, false, false, false) == As::Guess);
        CHECK(Decide(battery, false, false, false, false) == As::WithScore);
        CHECK(Decide(subtitle, false, false, false, false) == As::Subtitle);
        CHECK(Decide(list, false, false, false, false) == As::Guess);
        CHECK(Decide(line, false, false, false, false) == As::Not);
        CHECK(Decide(mark, false, false, false, false) == As::Not);
        CHECK(Decide(piece, false, false, false, true) == As::Not); // the reticle
    }
    SECTION("a battle whose batch is known: its draws and the battery, no others") {
        CHECK(Decide(piece, true, true, false, false) == As::Piece);
        CHECK(Decide(line, true, true, false, false) == As::Piece); // whatever its state
        CHECK(Decide(subtitle, true, true, false, false) == As::Subtitle);
        CHECK(Decide(list, true, true, false, false) == As::Piece);
        CHECK(Decide(battery, false, true, false, false) == As::WithScore);
        CHECK(Decide(piece, false, true, false, false) == As::Not); // another context's
        CHECK(Decide(mark, false, true, false, false) == As::Not);
        CHECK(Decide(piece, true, true, false, true) == As::Not);
    }
    SECTION("a page: the battle UI's draws whatever their state, the others by the guess") {
        CHECK(Decide(line, true, true, true, false) == As::Page);
        CHECK(Decide(piece, true, true, true, false) == As::Page);
        CHECK(Decide(list, false, true, true, false) == As::Page);
        CHECK(Decide(battery, false, true, true, false) == As::Page);
        CHECK(Decide(glyphs, false, false, true, false) == As::Page); // the hub: no battle UI
        CHECK(Decide(battery, false, false, true, false) == As::Page);
        CHECK(Decide(line, false, false, true, false) == As::Not);
        CHECK(Decide(mark, false, false, true, false) == As::Not);
    }
}

TEST_CASE("Kid Icarus HUD: the battery and the health bar's ornament, as the census has them",
          "[frame_xr][kiuhud]") {
    // Clip's y is to the left: the health bar 0.3 to 1, the score and the battery -1 to -0.6.
    const auto quad = [](Vertex* v, float u0, float u1, float y0, float y1) {
        const float up[6] = {u0, u1, u0, u1, u1, u0};
        const float at[6] = {y0, y0, y1, y0, y1, y1};
        for (int i = 0; i < 6; ++i) {
            v[i] = {up[i], at[i], 0.1f, 1.0f};
        }
    };
    const Place p = At();
    Vertex end[6], wing[6], score[6], battery[6], whole[6];
    quad(end, 0.8f, 0.95f, 0.3f, 0.45f); // the ornament's right end: it was left behind
    quad(wing, 0.7f, 0.9f, 0.8f, 1.0f);
    quad(score, 0.6f, 1.0f, -1.0f, -0.6f);
    quad(battery, 0.9f, 1.0f, -1.0f, -0.9f);
    quad(whole, 0.9f, 1.0f, -1.0f, -0.9f);
    CHECK(GroupAt(0.875f, -0.375f) == Group::Bar);
    CHECK(GroupAt(0.8f, 0.8f) == Group::Score);
    Move(end, 6, p, 1.0f, 1.0f);
    Move(wing, 6, p, 1.0f, 1.0f);
    MovePiece(score, 6, p, 1.0f, 1.0f);
    Move(battery, 6, p, 1.0f, 1.0f);
    MoveAs(whole, 6, p, 1.0f, 1.0f, Group::Score);
    // Their places on view are theirs in the game's frame, to one another.
    CHECK(wing[2].y / 2.0f - end[0].y / 2.0f == Approx(p.half_across * 0.7f).margin(1e-4));
    CHECK(wing[0].x / 2.0f - end[0].x / 2.0f == Approx(p.half_up * -0.1f).margin(1e-4));
    CHECK(battery[0].y / 2.0f == Approx(score[0].y / 2.0f).margin(1e-4));
    CHECK(battery[1].x / 2.0f == Approx(score[1].x / 2.0f).margin(1e-4));
    for (int i = 0; i < 6; ++i) {
        CHECK(whole[i].x == battery[i].x);
        CHECK(whole[i].y == battery[i].y);
    }
    // The bar left of the score.
    CHECK(end[0].y > score[2].y);
}

TEST_CASE("Kid Icarus HUD: a page's draw, quad by quad the same way; the dim stays whole",
          "[frame_xr][kiuhud]") {
    const auto quad = [](Vertex* v, float u0, float u1, float a0, float a1) {
        const float up[6] = {u0, u1, u0, u1, u1, u0};
        const float at[6] = {a0, a0, a1, a0, a1, a1};
        for (int i = 0; i < 6; ++i) {
            v[i] = {up[i], at[i], 0.3f, 1.0f};
        }
    };
    const Place p = PagePlaceInBattle(kTanX, kTanY);
    REQUIRE(p.page);
    Vertex v[18];
    quad(v, -0.96f, 1.0f, -1.0f, 1.02f);   // the dim over the picture
    quad(v + 6, 0.6f, 0.9f, -1.0f, -0.3f); // where the bar's group would be
    quad(v + 12, -0.9f, -0.6f, 0.5f, 1.0f); // the frame's lower part
    CHECK(MovePage(v, 18, p, 1.0f, 1.0f) == 18);
    for (int i = 0; i < 6; ++i) { // the shader keeps it over the whole view
        CHECK(v[i].w == 1.0f);
        CHECK(std::abs(v[i].x) == 1.0f);
        CHECK(std::abs(v[i].y) == 1.0f);
    }
    for (int i = 6; i < 18; ++i) {
        CHECK(v[i].w == 2.0f);
    }
    // One scale and one middle for all of it: the layout is the game's.
    CHECK(v[6].x / 2.0f == Approx(p.half_up * 0.6f));
    CHECK(v[6].y / 2.0f == Approx(p.half_across * -1.0f));
    CHECK(v[12].x / 2.0f == Approx(p.half_up * -0.9f));
    CHECK(v[12].y / 2.0f == Approx(p.half_across * 0.5f));
    Vertex world[6];
    quad(world, 0.0f, 0.2f, 0.0f, 0.2f);
    world[3].w = 7.0f;
    CHECK(MovePage(world, 6, p, 1.0f, 1.0f) == 0);
}

TEST_CASE("Kid Icarus HUD: a menu's 2D in the view, in the HUD's frame", "[frame_xr][kiuhud]") {
    Wanted w;
    const Place hud = At(w), p = PageInView(w, kTanX, kTanY);
    REQUIRE(p.on);
    REQUIRE(p.page);
    CHECK(p.half_across == hud.half_across);
    CHECK(p.half_up == hud.half_up);
    // The frame's corners: 30 degrees aside at HUD Size 100 %, whatever the game draws past it.
    for (const float f : {1.0f, 2.8f, 5.0f}) {
        Vertex v[3] = {{-0.8f, 1.0f, 0, 1}, {-0.7f, 1.0f, 0, 1}, {-0.8f, 0.9f, 0, 1}};
        CHECK(MovePage(v, 3, p, f, f) == 3);
        CHECK(std::atan(v[0].y / v[0].w / f * kTanX) / kRad == Approx(30.0f).margin(0.01f));
        const float up = std::atan(v[0].x / v[0].w / f * kTanY) / kRad; // in the game camera's frame
        CHECK(up < kMiddleDeg);
        CHECK(up > kMiddleDeg - 20.0f);
    }
    w.size = 150;
    CHECK(PageInView(w, kTanX, kTanY).half_across > p.half_across);
    CHECK_FALSE(PageInView(w, 0.0f, kTanY).on);
}

TEST_CASE("Kid Icarus HUD: the hub's cards go with its words; the veil has no border",
          "[frame_xr][kiuhud]") {
    Draw d;
    d.top_viewport = d.depth_test = d.blended = d.textured = true;
    d.vertices = 6;
    d.width = d.height = 64;
    d.format = 4;
    CHECK(MayBeCard(d));
    Draw room = d;
    room.vertices = 24;
    CHECK_FALSE(MayBeCard(room));
    room = d;
    room.depth_test = false;
    CHECK_FALSE(MayBeCard(room));

    const Place p = PageInView(Wanted{}, kTanX, kTanY);
    REQUIRE(p.page);
    REQUIRE(p.cards);
    CHECK_FALSE(PagePlace(4.0f, 4.0f).cards);
    CHECK_FALSE(PagePlaceInBattle(kTanX, kTanY).cards);

    // The bag's middle and a digit at the same place of the frame land on the same place.
    const float w = 40.0f;
    Vertex bag[3] = {{-0.65f * w, -0.8f * w, -0.5f * w, w},
                     {-0.80f * w, -1.0f * w, -0.5f * w, w},
                     {-0.10f * w, -0.6f * w, -0.5f * w, w}};
    REQUIRE(IsCard(bag, 3));
    MoveCard(bag, 3, p, 3.0f, 4.0f, -1.0f);
    Vertex digit[6] = {{-0.65f, -0.8f, 0, 1}, {-0.6f, -0.8f, 0, 1}, {-0.65f, -0.7f, 0, 1},
                       {-0.6f, -0.8f, 0, 1},  {-0.6f, -0.7f, 0, 1}, {-0.65f, -0.7f, 0, 1}};
    REQUIRE(MovePage(digit, 6, p, 3.0f, 4.0f) == 6);
    CHECK(bag[0].x / bag[0].w == Approx(digit[0].x / digit[0].w));
    CHECK(bag[0].y / bag[0].w == Approx(digit[0].y / digit[0].w));
    CHECK(bag[0].w == w);
    CHECK(bag[0].z / w == Approx(-1.0f + 0.5f * kCardDepth)); // in front of the room

    Vertex room_quad[2] = {{0, 0, 0, 131.0f}, {0, 0, 0, 206.0f}};
    CHECK_FALSE(IsCard(room_quad, 2)); // not at one distance
    Vertex flat_quad[2] = {{0, 0, 0, 1.0f}, {0, 0, 0, 1.0f}};
    CHECK_FALSE(IsCard(flat_quad, 2));

    Vertex veil[12];
    for (int i = 0; i < 12; ++i) {
        veil[i] = {(i % 2 ? -0.67f : -1.32f) * w, (i % 3 ? 1.24f : -1.36f) * w, -0.5f * w, w};
    }
    REQUIRE(IsVeil(veil, 12));
    CHECK_FALSE(IsVeil(bag, 3));
    const auto soft = SoftVeil(veil, 12);
    float inside = 0.0f, dark_low = 1e9f, dark_high = -1e9f;
    for (const auto& q : soft) {
        const float up = q.v.x / w, at = q.v.y / w;
        const bool rim = up < -1.049f || up > -0.551f || at < -1.359f || at > 1.239f;
        CHECK(q.alpha == (rim ? 0.0f : 1.0f));
        inside += q.alpha;
        if (!rim) {
            dark_low = std::min(dark_low, up);
            dark_high = std::max(dark_high, up);
        }
    }
    CHECK(dark_low == Approx(-0.9f)); // the words, 0.7 to 0.9 down, are over its dark part
    CHECK(dark_high == Approx(-0.7f));
    CHECK(inside == 6.0f + 4 * 3.0f + 4 * 2.0f); // the middle, the sides, two a corner
}

// AzaharFrame kiuhs3a: HUD Opacity (video_core/kiu_hud_fade.h).
TEST_CASE("Kid Icarus HUD: HUD Opacity is the bar's and the score's only",
          "[frame_xr][kiuhud][kiuhs3a]") {
    namespace F = VideoCore::KiuHudFade;
    CHECK(F::OpacityFor(100, true) == 1.0f);
    CHECK(F::OpacityFor(50, true) == 0.5f);
    CHECK(F::OpacityFor(0, true) == 0.2f);
    CHECK(F::OpacityFor(250, true) == 1.0f);
    CHECK(F::OpacityFor(50, false) == 1.0f); // a page, the hub, Game's Own
    const auto quad = [](Vertex* v, float u0, float u1, float y0, float y1) {
        const float up[6] = {u0, u1, u0, u1, u1, u0};
        const float at[6] = {y0, y0, y1, y0, y1, y1};
        for (int i = 0; i < 6; ++i) {
            v[i] = {up[i], at[i], 0.1f, 1.0f};
        }
    };
    const Place p = At();
    const auto piece = [&](float opacity, const Place& place, float u0, float u1, float y0,
                           float y1) {
        Vertex v[6];
        quad(v, u0, u1, y0, y1);
        const Group g = MovePiece(v, 6, place, 2.5f, 1.5f);
        return F::PieceFor(opacity, place, g, v, 6, 2.5f, 1.5f);
    };
    CHECK(piece(0.5f, p, 0.7f, 1.0f, 0.3f, 1.0f).Fades());   // the bar
    CHECK(piece(0.5f, p, 0.6f, 1.0f, -1.0f, -0.6f).Fades()); // the score
    CHECK_FALSE(piece(1.0f, p, 0.7f, 1.0f, 0.3f, 1.0f).Fades());
    CHECK_FALSE(piece(0.5f, p, -0.2f, 0.3f, -0.3f, 0.3f).Fades());  // the middle's
    CHECK_FALSE(piece(0.5f, p, -1.0f, -0.6f, -0.3f, 0.3f).Fades()); // the lower part's
    CHECK_FALSE(piece(0.5f, PagePlace(2.0f, 2.0f), 0.7f, 1.0f, 0.3f, 1.0f).Fades());

    // What is kept holds every piece, wherever the HUD is put.
    for (const int size : {40, 100, 200}) {
        for (const bool linked : {true, false}) {
            for (const float height : {-30.0f, 0.0f, 22.0f, 40.0f}) {
                Wanted w;
                w.size = size;
                w.linked = linked;
                w.height = w.bar_height = height;
                w.score_height = -height;
                const Place at = PlaceFor(w, 1.9f, 1.15f, -0.09f);
                for (const auto& q : {std::array{0.7f, 1.0f, 0.28f, 1.02f}, // the bar
                                      std::array{0.55f, 1.05f, -1.02f, -0.55f}}) {
                    const F::Piece got = piece(0.5f, at, q[0], q[1], q[2], q[3]);
                    REQUIRE(got.Fades());
                    const F::Box& in = got.groups[got.group == Group::Bar ? 0 : 1];
                    CHECK(in.x0 < got.box.x0);
                    CHECK(in.x1 > got.box.x1);
                    CHECK(in.y0 < got.box.y0);
                    CHECK(in.y1 > got.box.y1);
                }
            }
        }
    }
}

TEST_CASE("Kid Icarus HUD: HUD Opacity's pixels", "[frame_xr][kiuhud][kiuhs3a]") {
    namespace F = VideoCore::KiuHudFade;
    const F::Pixels all{0, 0, 1600, 3200};
    const F::Box b{-0.5f, -0.25f, 0.5f, 0.75f};
    CHECK(F::ToPixels(b, 0, 0, 1600, 3200, all) == F::Pixels{400, 1200, 800, 1600});
    CHECK(F::ToPixels(b, 0, 3200, 1600, -3200, all) == F::Pixels{400, 400, 800, 1600}); // turned
    CHECK(F::ToPixels({-3.0f, -3.0f, 3.0f, 3.0f}, 0, 0, 1600, 3200, all) == all);
    CHECK(F::ToPixels({1.5f, 0.0f, 2.0f, 1.0f}, 0, 0, 1600, 3200, all).Empty()); // out of the view
    CHECK(F::ToPixels(F::Box{}, 0, 0, 1600, 3200, all).Empty());
    const F::Pixels l{0, 0, 10, 10}, r{8, 4, 10, 10}, apart{30, 0, 5, 5};
    CHECK(F::Intersect(l, r) == F::Pixels{8, 4, 2, 6});
    CHECK(F::Intersect(l, apart).Empty());
    CHECK(F::Union(l, r) == F::Pixels{0, 0, 18, 14});
    CHECK(F::Union(F::Pixels{}, r) == r);
}

TEST_CASE("Kid Icarus HUD: the direction marks stay whole, at the edges of the game's own frame",
          "[frame_xr][kiuhs3]") {
    // The game's table (EUR 0x92F374): two corners of each place, pixels from the top left, and the
    // atlas there. The corners' and the sides' go 8 pixels past the frame.
    struct Mark {
        float x0, y0, x1, y1, s0, t0, s1, t1;
    };
    constexpr Mark kMarks[8] = {
        {112, 0, 288, 7, 0.0f, 0.96484375f, 0.6875f, 0.9375f},             // top
        {283, 0, 408, 59, 0.45703125f, 0.54296875f, -0.03125f, 0.7734375f}, // top right
        {392, 63, 408, 177, 0.0f, 0.96875f, 0.4453125f, 1.03125f},         // right
        {283, 181, 408, 240, 0.45703125f, 0.54296875f, -0.03125f, 0.7734375f},
        {112, 233, 288, 240, 0.0f, 0.9375f, 0.6875f, 0.96484375f}, // bottom
        {-8, 181, 117, 240, -0.03125f, 0.7734375f, 0.45703125f, 0.54296875f},
        {-8, 63, 8, 177, 0.0f, 1.03125f, 0.4453125f, 0.96875f}, // left
        {-8, 0, 117, 59, -0.03125f, 0.7734375f, 0.45703125f, 0.54296875f}};
    Wanted low;
    low.height = 0.0f; // the health bar and the score clear of the frame's top
    const Place p = At(low);
    const auto quad = [](const Mark& m, MarkVertex* out) {
        const auto at = [&](bool right, bool low) {
            const float x = right ? m.x1 : m.x0, y = low ? m.y1 : m.y0;
            return MarkVertex{{1.0f - y / 120.0f, 1.0f - x / 200.0f, 0.1f, 1.0f},
                              right ? m.s1 : m.s0,
                              low ? m.t1 : m.t0};
        };
        const MarkVertex c[4] = {at(false, false), at(true, false), at(false, true), at(true, true)};
        const int order[6] = {0, 1, 2, 1, 3, 2};
        for (int k = 0; k < 6; ++k) {
            out[k] = c[order[k]];
        }
    };
    MarkVertex all[48];
    for (int i = 0; i < 8; ++i) {
        quad(kMarks[i], all + 6 * i);
    }
    REQUIRE(MoveMarks(all, 48, p, 1.3f, 1.2f));
    for (int i = 0; i < 8; ++i) {
        MarkVertex one[6];
        quad(kMarks[i], one);
        REQUIRE(MoveMarks(one, 6, p, 1.3f, 1.2f)); // alone or with the others: the same place
        for (int k = 0; k < 6; ++k) {
            const auto& m = one[k];
            REQUIRE(m.v.x == all[6 * i + k].v.x);
            REQUIRE(m.v.y == all[6 * i + k].v.y);
            REQUIRE(m.s == all[6 * i + k].s);
            REQUIRE(m.v.w == 2.0f);
            const Mark& g = kMarks[i];
            const float x = std::clamp(k == 1 || k == 3 || k == 4 ? g.x1 : g.x0, 0.0f, 400.0f);
            const float y = k == 2 || k == 4 || k == 5 ? g.y1 : g.y0;
            // Its degrees are those of the game's own frame: 45 high, 5:3, straight ahead.
            const float up = std::tan(22.5f * kRad) * (1.0f - y / 120.0f);
            const float aside = std::tan(22.5f * kRad) * (400.0f / 240.0f) * (x / 200.0f - 1.0f);
            REQUIRE(-m.v.y / 2.0f / 1.3f * kTanX == Approx(aside).margin(1e-4));
            REQUIRE(m.v.x / 2.0f / 1.2f * kTanY - std::tan(5.0f * kRad) == Approx(up).margin(1e-4));
            // The picture is cut with the place, nothing squeezed.
            const float along = (x - g.x0) / (g.x1 - g.x0);
            REQUIRE(m.s == Approx(g.s0 + (g.s1 - g.s0) * along).margin(1e-4));
            REQUIRE(m.v.z == 0.2f);
        }
    }
    REQUIRE(MayBeMarks({true, false, true, true, 0x218E1300, 12, 256, 256, 9}));
    REQUIRE_FALSE(MayBeMarks({true, false, true, true, 0x218B1300, 12, 256, 256, 13}));
    REQUIRE_FALSE(MayBeMarks({true, false, true, true, 0x218E1300, 54, 256, 256, 9}));
    REQUIRE(IsMarkColor(242 / 255.0f, 132 / 255.0f, 35 / 255.0f));
    REQUIRE_FALSE(IsMarkColor(1.0f, 1.0f, 1.0f));
    MarkVertex deep[6];
    quad(kMarks[0], deep);
    deep[3].v.w = deep[1].v.w = 2.0f;
    REQUIRE_FALSE(MoveMarks(deep, 6, p, 1.0f, 1.0f));
    quad(kMarks[0], deep);
    deep[3].v.x += 0.1f; // not two triangles of one quad
    REQUIRE_FALSE(MoveMarks(deep, 6, p, 1.0f, 1.0f));
    // The HUD at the frame's top (its default height): the top mark clear of it, the rest as before.
    for (const float height : {16.0f, 20.0f, 22.0f, 24.0f}) {
        Wanted w;
        w.height = height;
        const Place up = At(w);
        MarkVertex top[6];
        quad(kMarks[0], top);
        REQUIRE(MoveMarks(top, 6, up, 1.0f, 1.0f));
        CHECK((top[2].v.x / 2.0f > up.bar_up + up.half_up || // above the bar, or under it
               top[0].v.x / 2.0f <= up.bar_up + up.half_up * (2.0f * kGroupUp - 1.0f)));
        CHECK(top[0].v.x / 2.0f <= 1.0f);
        CHECK(up.edge_up - up.edge_half_up == Approx(p.edge_up - p.edge_half_up));
        CHECK(up.edge_half_across == p.edge_half_across);
    }
    Wanted above;
    above.height = 40.0f; // over the frame's top, not across it
    CHECK(At(above).edge_half_up == Approx(p.edge_half_up));
    Live live;
    live.Set(p);
    REQUIRE(live.Get().edge_half_up == p.edge_half_up);
    REQUIRE(live.Get().edge_up == p.edge_up);
}

TEST_CASE("Kid Icarus HUD: the hub's 2D is a point of its room", "[frame_xr][kiuhs3]") {
    // The game's projection (45 degrees high, 5:3, the top screen turned, near 10 as its sprites
    // have it) and a view; the patched one turns and leans.
    const float t = std::tan(22.5f * kRad);
    const float proj[4][4] = {{0, 1 / t, 0, 0}, {-0.6f / t, 0, 0, 0}, {0, 0, 0.001f, 10.0f}, {0, 0, -1, 0}};
    const float c = std::cos(0.4f), s = std::sin(0.4f);
    const float view[3][4] = {{c, 0, s, 3}, {0, 1, 0, -12}, {-s, 0, c, 40}};
    const auto turned = [&](float yaw, float lean, float (&out)[3][4]) {
        const float a = std::cos(yaw), b = std::sin(yaw);
        for (int j = 0; j < 4; ++j) {
            out[0][j] = a * view[0][j] + b * view[2][j];
            out[1][j] = view[1][j];
            out[2][j] = -b * view[0][j] + a * view[2][j];
        }
        out[0][3] += lean;
    };
    const auto at = [&](float yaw, float lean, const Vertex& placed) {
        float patched[3][4], h[4][4];
        turned(yaw, lean, patched);
        REQUIRE(VideoCore::Immersive::ClipCorrection(proj, view, patched, h));
        return InRoom(placed, h, proj[2][2], proj[2][3]);
    };
    const Vertex placed{0.2f, -0.6f, -1.0f, 2.0f}; // w 2, as MovePage puts it; x up, y to the left
    const Vertex still = at(0.0f, 0.0f, placed);
    CHECK(still.x / still.w == Approx(0.1f).margin(1e-4));
    CHECK(still.y / still.w == Approx(-0.3f).margin(1e-4));
    CHECK(still.w == Approx(kRoomDistance));
    CHECK(still.z / still.w == Approx(-0.5f));
    // Its place is that of a point of the room there, whatever the turn and the lean.
    for (const float yaw : {-0.5f, 0.0f, 0.7f}) {
        for (const float lean : {-4.0f, 0.0f, 2.5f}) {
            const Vertex v = at(yaw, lean, placed);
            const float d = kRoomDistance;
            const float x = 0.3f * t / 0.6f * d, y = 0.1f * t * d, z = -d; // in the game's camera
            const float a = std::cos(yaw), b = std::sin(yaw);
            const float cx = a * x + b * z + lean, cz = -b * x + a * z;
            CHECK(v.w == Approx(-cz).margin(1e-3));
            CHECK(v.x == Approx(y / t).margin(1e-2));
            CHECK(v.y == Approx(-0.6f / t * cx).margin(1e-2));
        }
    }
    // A vertex whose depth comes out 1 is not one the shader takes for the game's flat ones.
    const float one[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1.0f / kRoomDistance}};
    const Vertex v = InRoom(placed, one, 0.001f, 10.0f);
    CHECK(std::abs(v.w - 1.0f) > 1e-3f);
    CHECK(v.x / v.w == Approx(0.1f * kRoomDistance));
    CHECK(PageInView(Wanted{}, kTanX, kTanY).room);
    CHECK_FALSE(PagePlaceInBattle(kTanX, kTanY).room);
    CHECK_FALSE(PagePlace(4.0f, 4.0f).room);
    CHECK_FALSE(At().room); // a battle's HUD stays with the head
}

TEST_CASE("Kid Icarus HUD: Midstage Loading's tip is where the subtitles are", "[frame_xr][kiutip]") {
    using VideoCore::KiuHud::As;
    // The census of the one before the Chapter 2 boss.
    Draw bar;
    bar.top_viewport = bar.blended = true;
    bar.vertices = 6;
    CHECK(MayBeTip(bar));
    CHECK(Decide(bar, false, false, true, false) == As::Not); // any other page's
    Draw words = bar;
    words.textured = true;
    words.texture = 0x27C06080;
    words.width = 128;
    words.height = 32;
    words.format = 11;
    words.vertices = 78;
    CHECK(MayBeTip(words));
    Draw line = bar;
    line.textured = true;
    line.texture = 0x18100000;
    line.width = 512;
    line.height = 128;
    line.vertices = 12;
    CHECK_FALSE(MayBeTip(line)); // a line of talk is the subtitles'
    Draw world = bar;
    world.depth_test = true;
    CHECK_FALSE(MayBeTip(world));

    const float pitch = -5.25f * 3.14159265f / 180.0f;
    const float tan_x = std::tan(63.0f * 3.14159265f / 180.0f);
    const float tan_y = std::tan(55.8f * 3.14159265f / 180.0f);
    Wanted w;
    w.subtitle_height = -40.0f;
    w.subtitle_size = 100;
    const Place battle = PlaceFor(w, tan_x, tan_y, pitch);
    const Place p = WithWords(PagePlace(1.0f, 1.0f), battle);
    REQUIRE(p.on);
    CHECK(p.page);
    CHECK(p.words);
    CHECK(p.half_up == 1.0f); // the rest: the game's frame, as it was
    CHECK(p.subtitle_up == battle.subtitle_up);
    CHECK_FALSE(WithWords(PagePlace(1.0f, 1.0f), Place{}).words);
    CHECK_FALSE(WithWords(Place{}, battle).words);
    CHECK_FALSE(PagePlace(2.8f, 3.5f).words);

    const auto row = [](float y) { return -(y - 120.0f) / 120.0f; };
    const auto quad = [&](float x0, float y0, float x1, float y1) {
        const auto v = [&](float x, float y) {
            return Vertex{row(y), -(x - 200.0f) / 200.0f, -0.5f, 1.0f};
        };
        return std::array<Vertex, 6>{v(x0, y0), v(x1, y0), v(x0, y1), v(x1, y0), v(x1, y1), v(x0, y1)};
    };
    const auto deg = [&](const Vertex& v) {
        return (std::atan(v.x / v.w * tan_y) + pitch) * 180.0f / 3.14159265f;
    };
    auto tip = quad(0, 181, 400, 240);
    CHECK(deg(tip[0]) < -41.0f); // where it was: down to the view's foot
    CHECK(deg(tip[4]) < -60.0f);
    REQUIRE(MoveTip(tip.data(), 6, p, 1.0f, 1.0f));
    CHECK(deg(tip[0]) == Catch::Approx(-36.6f).margin(0.5));
    CHECK(deg(tip[4]) == Catch::Approx(-43.2f).margin(0.5));
    CHECK(0.5f * (deg(tip[0]) + deg(tip[4])) == Catch::Approx(-40.0f).margin(0.5));
    CHECK(std::abs(tip[0].y / tip[0].w) == Catch::Approx(battle.subtitle_half_across));
    // Its words keep their place in it.
    auto word = quad(100, 190, 110, 199);
    REQUIRE(MoveTip(word.data(), 6, p, 1.0f, 1.0f));
    CHECK(deg(word[0]) < deg(tip[0]));
    CHECK(deg(word[4]) > deg(tip[4]));
    // The orb, and anything through a camera, stays.
    auto orb = quad(165, 73, 229, 137);
    const auto before = orb;
    CHECK_FALSE(MoveTip(orb.data(), 6, p, 1.0f, 1.0f));
    CHECK(orb[0].x == before[0].x);
    auto deep = quad(0, 181, 400, 240);
    deep[3].w = 40.0f;
    CHECK_FALSE(MoveTip(deep.data(), 6, p, 1.0f, 1.0f));
}
