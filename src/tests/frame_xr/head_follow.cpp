// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <cmath>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "frame_xr/input/head_follow.h"

// Lock to Head (frame_xr/input/head_follow.h).
using Catch::Approx;
using namespace FrameXr::Input;

namespace {

constexpr float kFrame = 1.0f / 90.0f;

Posef Head(float yaw_deg, Vec3f at = {}) {
    const float half = yaw_deg / 57.29578f * 0.5f;
    return {Quatf{0.0f, std::sin(half), 0.0f, std::cos(half)}, at};
}

float Yaw(const Posef& p) {
    const Vec3f f = Rotate(p.orientation, {0.0f, 0.0f, -1.0f});
    return std::atan2(-f.x, -f.z) * 57.29578f;
}

} // namespace

TEST_CASE("Lock to Head: off, the screens keep their place in the room", "[frame_xr][headlock]") {
    HeadFollow f;
    f.Update(false, true, Head(70.0f, {1.0f, 0.2f, 0.0f}), kFrame, 0);
    CHECK_FALSE(f.on);
    CHECK_FALSE(f.rigid);
    CHECK(f.at.orientation.w == 1.0f);
    CHECK(Length(f.at.position) == 0.0f);
    // on and off again: back in the room at once
    f.Update(true, true, Head(30.0f), kFrame, 0);
    CHECK(f.on);
    f.Update(false, true, Head(30.0f), kFrame, 0);
    CHECK_FALSE(f.on);
    CHECK(f.at.orientation.w == 1.0f);
}

TEST_CASE("Lock to Head: no smoothing is exactly the head", "[frame_xr][headlock]") {
    HeadFollow f;
    const Posef head = Head(25.0f, {0.1f, -0.2f, 0.3f});
    f.Update(true, true, head, kFrame, 0);
    CHECK(f.rigid);
    CHECK(Yaw(f.at) == Approx(25.0f).margin(0.01));
    // a screen 2 m ahead is 2 m ahead of the head, facing it
    const Posef screen = ComposePoses(f.at, {Quatf{}, {0.0f, 0.0f, -2.0f}});
    CHECK(Length(screen.position - head.position) == Approx(2.0f));
    const Vec3f ahead = head.position + Rotate(head.orientation, {0.0f, 0.0f, -2.0f});
    CHECK(Length(screen.position - ahead) < 1e-4f);
    // and back: the stored place comes out of the drawn one
    const Posef stored = ComposePoses(Inverse(f.at), screen);
    CHECK(stored.position.z == Approx(-2.0f));
    CHECK(std::abs(stored.position.x) < 1e-4f);
}

TEST_CASE("Lock to Head: smoothing follows later, and gets there", "[frame_xr][headlock]") {
    const auto after = [](unsigned smoothing, int frames, float dt) {
        HeadFollow f;
        f.Update(true, true, Head(0.0f), dt, smoothing);
        for (int i = 0; i < frames; i++) {
            f.Update(true, true, Head(30.0f, {0.2f, 0.0f, 0.0f}), dt, smoothing);
        }
        CHECK_FALSE(f.rigid);
        return f;
    };
    const float gentle = Yaw(after(100, 18, kFrame).at); // 0.2 s
    const float middle = Yaw(after(50, 18, kFrame).at);
    const float quick = Yaw(after(20, 18, kFrame).at);
    CHECK(gentle > 1.0f);
    CHECK(gentle < middle);
    CHECK(middle < quick);
    CHECK(quick < 30.01f);
    // never past the head, there in the end
    const HeadFollow done = after(100, 900, kFrame);
    CHECK(Yaw(done.at) == Approx(30.0f).margin(0.1));
    CHECK(done.at.position.x == Approx(0.2f).margin(0.001));
    // the same at any display rate
    CHECK(Yaw(after(50, 24, 1.0f / 120.0f).at) == Approx(middle).margin(0.1));
}

TEST_CASE("Lock to Head: a recentre jumps with it, a lost head waits", "[frame_xr][headlock]") {
    HeadFollow f;
    f.Update(true, true, Head(0.0f), kFrame, 100);
    f.Update(true, true, Head(90.0f), kFrame, 100); // 90 degrees in one frame: no head turn
    CHECK(Yaw(f.at) == Approx(90.0f).margin(0.01));
    f.Update(true, true, Head(90.0f, {0.0f, 0.0f, 1.0f}), kFrame, 100);
    CHECK(f.at.position.z == Approx(1.0f));
    f.Update(true, false, Posef{}, kFrame, 100);
    CHECK(f.on);
    CHECK(Yaw(f.at) == Approx(90.0f).margin(0.01));
    CHECK(f.at.position.z == Approx(1.0f));
}

TEST_CASE("Lock to Head: turns take the short way round", "[frame_xr][headlock]") {
    HeadFollow f;
    f.Update(true, true, Head(170.0f), kFrame, 0);
    f.Update(true, true, Head(190.0f), kFrame, 50);
    f.Update(true, true, Head(190.0f), 0.1f, 50);
    const float yaw = Yaw(f.at);
    CHECK((yaw > 170.0f || yaw < -170.0f + 0.01f));
}
