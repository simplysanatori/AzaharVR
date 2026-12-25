// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR sidepanel: the PokeDaisy Companion's Side Panel moved and sized by a grip.

#include <cmath>
#include <cstdint>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "frame_xr/side_panel_place.h"

using Catch::Approx;
using namespace FrameXr;
using Input::Posef;
using Input::Quatf;
using Input::Ray;
using Input::Vec3f;

namespace {

constexpr float kRad = 0.01745329f;
const Vec3f kEye{0.1f, 1.6f, 0.2f};

Posef Primary(float yaw_deg = 0.0f, Vec3f at = {0.0f, 1.5f, -2.0f}) {
    return {{0.0f, std::sin(yaw_deg * kRad * 0.5f), 0.0f, std::cos(yaw_deg * kRad * 0.5f)}, at};
}

// The beam of a hand below the eyes, through `target`.
Ray HandAt(const Vec3f& target) {
    const Vec3f hand = kEye + Vec3f{0.2f, -0.5f, -0.2f};
    return {hand, Input::Normalized(target - hand)};
}

void CheckNear(const Vec3f& a, const Vec3f& b, float margin = 0.002f) {
    CHECK(a.x == Approx(b.x).margin(margin));
    CHECK(a.y == Approx(b.y).margin(margin));
    CHECK(a.z == Approx(b.z).margin(margin));
}

void CheckSamePose(const Posef& a, const Posef& b, float margin = 0.002f) {
    CheckNear(a.position, b.position, margin);
    for (const Vec3f axis : {Vec3f{1, 0, 0}, Vec3f{0, 1, 0}, Vec3f{0, 0, 1}}) {
        CheckNear(Input::Rotate(a.orientation, axis), Input::Rotate(b.orientation, axis), margin);
    }
}

// The point of the panel at u, v (from its left and top edges).
Vec3f PointAt(const Input::PanelQuad& q, float u, float v) {
    return Input::Transform(q.pose, {(u - 0.5f) * q.width_m, (0.5f - v) * q.height_m, 0.0f});
}

} // namespace

TEST_CASE("Side Panel: beside the Primary Screen by default", "[frame_xr][sidepanel]") {
    const Input::PanelQuad q = SidePanel::QuadFor(Primary(), 1.6f, 0.96f, std::nullopt);
    CHECK(q.visible);
    CHECK(q.height_m == Approx(0.624f));
    CHECK(q.width_m == Approx(0.832f));
    // Its left edge 5 cm right of the screen's right one, its right edge towards you.
    CheckNear(PointAt(q, 0.0f, 0.5f), {0.85f, 1.5f, -2.0f});
    CHECK(PointAt(q, 1.0f, 0.5f).z > -1.9f);
    // Its size has limits whatever the Primary Screen's.
    CHECK(SidePanel::QuadFor(Primary(), 0.2f, 0.12f, std::nullopt).height_m == Approx(0.28f));
    CHECK(SidePanel::QuadFor(Primary(), 9.0f, 5.4f, std::nullopt).height_m == Approx(1.10f));
}

TEST_CASE("Side Panel: a grip that only closes moves nothing", "[frame_xr][sidepanel]") {
    const Input::PanelQuad q = SidePanel::QuadFor(Primary(), 1.6f, 0.96f, std::nullopt);
    const Vec3f on = PointAt(q, 0.3f, 0.6f);
    SidePanel::Grab g;
    g.Begin(q.pose, 100.0f, kEye, HandAt(on));
    for (int i = 0; i < 90; i++) { // the hand's shake, and the stick near its middle
        const Vec3f shake{0.02f * std::sin(i * 0.4f), 0.01f * std::cos(i * 0.3f), 0.0f};
        const Posef p = g.Update(HandAt(on + shake), {0.2f, -0.3f}, 1 / 90.f);
        CHECK(p.position.x == q.pose.position.x);
        CHECK(p.position.y == q.pose.position.y);
        CHECK(p.position.z == q.pose.position.z);
    }
    CHECK_FALSE(g.Changed());
    CHECK(g.Percent() == 100.0f);
}

TEST_CASE("Side Panel: it follows the beam with no jump, at its distance", "[frame_xr][sidepanel]") {
    const Input::PanelQuad q = SidePanel::QuadFor(Primary(), 1.6f, 0.96f, std::nullopt);
    const float distance = Input::Length(q.pose.position - kEye);
    SidePanel::Grab g;
    g.Begin(q.pose, 100.0f, kEye, HandAt(q.pose.position));
    Posef last = q.pose;
    // From the right of the screen over to its left.
    for (int i = 1; i <= 200; i++) {
        const Vec3f to = q.pose.position + Vec3f{-0.012f * i, 0.002f * i, 0.0f};
        const Posef p = g.Update(HandAt(to), {}, 1 / 90.f);
        CHECK(Input::Length(p.position - last.position) < 0.12f);
        CHECK(Input::Length(p.position - kEye) == Approx(distance).margin(0.001f));
        // Seen from the angle it was seen from: turned with the way to it.
        const Vec3f away = Input::Normalized(p.position - kEye);
        const Vec3f was = Input::Normalized(q.pose.position - kEye);
        CHECK(Input::Dot(Input::Rotate(p.orientation, {0, 0, 1}), away) ==
              Approx(Input::Dot(Input::Rotate(q.pose.orientation, {0, 0, 1}), was)).margin(0.03f));
        // Upright: its sides never lean.
        CHECK(std::abs(Input::Rotate(p.orientation, {1, 0, 0}).y) < 0.001f);
        last = p;
    }
    CHECK(g.Moved());
    CHECK(last.position.x < -0.5f);
    CHECK(last.position.y > q.pose.position.y);
}

TEST_CASE("Side Panel: the stick sizes it about its middle", "[frame_xr][sidepanel]") {
    const Input::PanelQuad q = SidePanel::QuadFor(Primary(), 1.6f, 0.96f, std::nullopt);
    SidePanel::Grab g;
    g.Begin(q.pose, 100.0f, kEye, HandAt(q.pose.position));
    Posef p;
    for (int i = 0; i < 45; i++) {
        p = g.Update(HandAt(q.pose.position), {0.0f, 1.0f}, 1 / 90.f);
    }
    CHECK(g.Changed());
    CHECK_FALSE(g.Moved());
    CHECK(g.Percent() > 125.0f);
    const SidePanel::Place place = SidePanel::PlaceOf(p, Primary(), 0.96f, g.Percent());
    const Input::PanelQuad sized = SidePanel::QuadFor(Primary(), 1.6f, 0.96f, place);
    CheckSamePose(sized.pose, q.pose);
    CHECK(sized.height_m == Approx(q.height_m * g.Percent() * 0.01f));
    CHECK(sized.width_m == Approx(sized.height_m * 4.0f / 3.0f));
    for (int i = 0; i < 900; i++) {
        g.Update(HandAt(q.pose.position), {0.0f, -1.0f}, 1 / 90.f);
    }
    CHECK(g.Percent() == 50.0f);
}

TEST_CASE("Side Panel: its place goes with the Primary Screen", "[frame_xr][sidepanel]") {
    const Posef panel = Primary(-40.0f, {1.3f, 1.2f, -1.4f});
    const SidePanel::Place place = SidePanel::PlaceOf(panel, Primary(), 0.96f, 140.0f);
    // The same screen: the same place, in this session or after a recentre.
    CheckSamePose(SidePanel::QuadFor(Primary(), 1.6f, 0.96f, place).pose, panel);
    // The screen moved and turned: the panel as it was, seen from the screen.
    const Posef there = Primary(70.0f, {-3.0f, 0.9f, 1.0f});
    const Input::PanelQuad q = SidePanel::QuadFor(there, 1.6f, 0.96f, place);
    CheckNear(Input::Transform(Input::Inverse(there), q.pose.position),
              Input::Transform(Input::Inverse(Primary()), panel.position));
    // A screen twice the size: twice as far to its side, so still clear of it; no farther in depth.
    const Input::PanelQuad large = SidePanel::QuadFor(Primary(), 3.2f, 1.92f, place);
    CHECK(large.pose.position.x == Approx(2.6f).margin(0.002f));
    CHECK(large.pose.position.z == Approx(-1.4f).margin(0.002f));
}

TEST_CASE("Side Panel: taps land where they point after a move and a resize",
          "[frame_xr][sidepanel]") {
    const Input::PanelQuad start = SidePanel::QuadFor(Primary(), 1.6f, 0.96f, std::nullopt);
    SidePanel::Grab g;
    g.Begin(start.pose, 100.0f, kEye, HandAt(start.pose.position));
    Posef p;
    for (int i = 1; i <= 90; i++) {
        p = g.Update(HandAt(start.pose.position + Vec3f{-0.02f * i, -0.005f * i, 0.0f}),
                     {-1.0f, 0.0f}, 1 / 90.f);
    }
    const Input::PanelQuad q = SidePanel::QuadFor(
        Primary(), 1.6f, 0.96f, SidePanel::PlaceOf(p, Primary(), 0.96f, g.Percent()));
    CheckSamePose(q.pose, p);
    CHECK(q.height_m < start.height_m);
    for (const auto& [u, v] : {std::pair{0.02f, 0.03f}, {0.5f, 0.5f}, {0.97f, 0.9f}, {0.1f, 0.8f}}) {
        const Input::QuadHit hit = Input::IntersectQuad(HandAt(PointAt(q, u, v)), q);
        CHECK(hit.in_bounds);
        CHECK(hit.u == Approx(u).margin(0.001f));
        CHECK(hit.v == Approx(v).margin(0.001f));
    }
    CHECK_FALSE(Input::IntersectQuad(HandAt(PointAt(q, 1.02f, 0.5f)), q).in_bounds);
    CHECK_FALSE(Input::IntersectQuad(HandAt(PointAt(start, 0.5f, 0.5f)), q).in_bounds);
}

TEST_CASE("Side Panel: side-panel.txt, a line a game", "[frame_xr][sidepanel]") {
    constexpr uint64_t k3ds = 0x0004000000055D00, kDs = 0x00048004414B5945;
    const SidePanel::Place a =
        SidePanel::PlaceOf(Primary(-40.0f, {1.3f, 1.2f, -1.4f}), Primary(), 0.96f, 140.0f);
    const SidePanel::Place b =
        SidePanel::PlaceOf(Primary(25.0f, {-1.1f, 1.9f, -1.8f}), Primary(), 0.96f, 60.0f);
    SidePanel::PlaceFile file;
    CHECK_FALSE(file.Get(k3ds));
    file.Set(k3ds, a);
    file.Set(kDs, b);
    SidePanel::PlaceFile back;
    back.Parse(file.Format());
    CHECK(back.Format() == file.Format());
    REQUIRE(back.Get(k3ds));
    REQUIRE(back.Get(kDs));
    CheckSamePose(back.Get(k3ds)->offset, a.offset);
    CheckSamePose(back.Get(kDs)->offset, b.offset);
    CHECK(back.Get(k3ds)->percent == 140.0f);
    CHECK(back.Get(kDs)->percent == 60.0f);
    // Reset Position: that game's line only.
    CHECK(back.Erase(k3ds));
    CHECK_FALSE(back.Erase(k3ds));
    CHECK_FALSE(back.Get(k3ds));
    CHECK(back.Get(kDs));
    // Broken lines are left out; a size out of range is brought in.
    back.Parse("0004000000055D00 1 2\n"
               "short 0 0 0 0 0 0 1 100\n"
               "0004000000055D01 0 0 0 0 0 0 0 100\n"
               "0004000000055D02 nan 0 0 0 0 0 1 100\n"
               "0004000000055D03 900 0 0 0 0 0 1 100\n"
               "0004000000055D04 1 0 0 0 0 0 1 900 # large\n");
    for (uint64_t id = 0x0004000000055D00; id < 0x0004000000055D04; id++) {
        CHECK_FALSE(back.Get(id));
    }
    REQUIRE(back.Get(0x0004000000055D04));
    CHECK(back.Get(0x0004000000055D04)->percent == 200.0f);
}
