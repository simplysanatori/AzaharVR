// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR pcfloor: the scene at the eyes on PC runtimes whose LOCAL space begins on the floor
// (frame_xr/local_origin.h), as the frame loop drives it.

#include <cmath>
#include <cstdint>
#include <optional>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "frame_xr/local_origin.h"

using namespace FrameXr;
using Catch::Approx;

namespace {

constexpr std::int64_t kFrameNs = 11'111'111; // 90 Hz

// A PC session, all heights over the real floor: the runtime's LOCAL origin, its STAGE's (none: it
// has no STAGE), and the head. The scene's eye level is where the frame loop's `local_space` is.
struct Pc {
    LocalOrigin origin;
    float local = 0.0f;
    std::optional<float> stage = 0.0f;
    float head = 1.6f;
    bool tracked = true;
    bool worn = true; ///< the head sways a little; else the headset lies still
    float up = 1.0f;
    std::int64_t time = 1'000'000'000;
    int moves = 0;

    Pc() {
        origin.Measure(0); // CreateSession
    }
    float SceneEyeLevel() const {
        return local + origin.Raise();
    }
    void Frame() {
        time += kFrameNs;
        if (!origin.Measuring()) {
            return;
        }
        LocalOrigin::Head h;
        h.time = time;
        h.tracked = tracked;
        const float sway =
            worn ? 0.008f * static_cast<float>(std::sin(static_cast<double>(time) * 4e-9)) : 0.0f;
        h.at = {sway, head - local, 0.0f};
        h.up = up;
        if (stage) {
            h.origin_above_floor = local - *stage;
        }
        if (origin.Update(h) == LocalOrigin::Result::Moved) {
            moves++;
        }
    }
    void Seconds(double s) {
        for (int n = static_cast<int>(s * 90.0); n > 0; n--) {
            Frame();
        }
    }
    /// The head goes to `to` in half a second.
    void HeadTo(float to) {
        const float step = (to - head) / 45.0f;
        for (int i = 0; i < 45; i++) {
            head += step;
            Frame();
        }
        head = to;
    }
    /// XrEventDataReferenceSpaceChangePending: LOCAL's origin is at `height` from now on.
    void Recentred(float height) {
        origin.Measure(time + kFrameNs);
        local = height;
    }
};

} // namespace

TEST_CASE("OriginOnFloor: the head well over LOCAL's origin, and the origin on the floor",
          "[frame_xr]") {
    // At the eyes, wherever the floor is and with none known.
    REQUIRE_FALSE(OriginOnFloor(0.0f, 1.6f));
    REQUIRE_FALSE(OriginOnFloor(0.05f, std::nullopt));
    REQUIRE_FALSE(OriginOnFloor(-0.9f, 1.6f)); // sat or lay down since
    // On the floor: standing and sitting.
    REQUIRE(OriginOnFloor(1.7f, 0.0f));
    REQUIRE(OriginOnFloor(1.15f, 0.0f));
    REQUIRE(OriginOnFloor(1.15f, std::nullopt));
    // STAGE a set eye height under LOCAL, wherever LOCAL is (VDXR's with its origin at the eyes).
    REQUIRE(OriginOnFloor(1.6f, 1.675f));
    // Low over an origin on the floor, or stood up from where the origin was set.
    REQUIRE(OriginOnFloor(0.74f, 0.02f));
    REQUIRE(OriginOnFloor(0.74f, 0.36f)); // the runtime's floor a little under it
    REQUIRE_FALSE(OriginOnFloor(0.7f, 1.0f));
    REQUIRE_FALSE(OriginOnFloor(0.7f, std::nullopt)); // not known: as it is
    // A headset on the floor, or no number.
    REQUIRE_FALSE(OriginOnFloor(0.3f, 0.0f));
    REQUIRE_FALSE(OriginOnFloor(std::nanf(""), 0.0f));
}

TEST_CASE("LocalOrigin: an origin on the floor, the scene at the eyes from the first frame",
          "[frame_xr]") {
    Pc pc;
    pc.Frame();
    REQUIRE(pc.SceneEyeLevel() == Approx(1.6f));
    pc.Seconds(3.0);
    REQUIRE_FALSE(pc.origin.Measuring());
    // It stays there in play, whatever the player does.
    pc.HeadTo(1.1f);
    pc.Seconds(5.0);
    pc.HeadTo(1.7f);
    pc.Seconds(5.0);
    REQUIRE(pc.SceneEyeLevel() == Approx(1.6f));
    REQUIRE(pc.moves == 1);
}

TEST_CASE("LocalOrigin: an origin at the eyes is left alone", "[frame_xr]") {
    const auto leaves_it = [](std::optional<float> stage, float first_head, bool worn) {
        Pc pc;
        pc.stage = stage;
        pc.local = 1.05f; // set on the sofa, some other day
        pc.head = first_head;
        pc.worn = worn;
        pc.Seconds(3.0);
        pc.worn = true;
        pc.HeadTo(1.1f);
        pc.Seconds(5.0);
        pc.Recentred(pc.head); // the runtime's recentre
        pc.Seconds(5.0);
        return pc.moves == 0 && pc.origin.Raise() == 0.0f && !pc.origin.Measuring();
    };
    for (const std::optional<float> stage : {std::optional<float>{0.0f}, std::optional<float>{}}) {
        REQUIRE(leaves_it(stage, 1.0f, true));  // on the sofa again
        REQUIRE(leaves_it(stage, 1.75f, true)); // standing as the session starts
        REQUIRE(leaves_it(stage, 0.1f, false)); // the headset on the floor at first
    }
}

TEST_CASE("LocalOrigin: standing up or sitting down never moves the scene in play", "[frame_xr]") {
    for (const std::optional<float> stage : {std::optional<float>{0.0f}, std::optional<float>{}}) {
        // The origin at the eyes of someone sitting, low or high, and with no STAGE.
        for (const float seat_eyes : {0.8f, 1.15f}) {
            Pc pc;
            pc.stage = stage;
            pc.local = pc.head = seat_eyes;
            pc.Frame();
            pc.HeadTo(1.7f); // stands up before the first steady second
            pc.Seconds(3.0);
            pc.HeadTo(seat_eyes);
            pc.Seconds(3.0);
            REQUIRE(pc.moves == 0);
            REQUIRE(pc.origin.Raise() == 0.0f);
        }
        // The origin on the floor: at the eyes from the start, then only a recentre moves it.
        Pc pc;
        pc.stage = stage;
        pc.head = 1.15f;
        pc.Seconds(3.0);
        for (const float to : {1.7f, 0.7f, 1.15f}) {
            pc.HeadTo(to);
            pc.Seconds(3.0);
        }
        REQUIRE(pc.moves == 1);
        REQUIRE(pc.SceneEyeLevel() == Approx(1.15f));
    }
}

TEST_CASE("LocalOrigin: nothing until the head is tracked", "[frame_xr]") {
    Pc pc;
    pc.tracked = false;
    pc.head = 0.0f; // what a runtime without a pose may say
    pc.Seconds(4.0);
    REQUIRE(pc.moves == 0);
    REQUIRE(pc.origin.Measuring());
    pc.tracked = true;
    pc.head = 1.6f;
    pc.Frame();
    REQUIRE(pc.SceneEyeLevel() == Approx(1.6f));
}

TEST_CASE("LocalOrigin: a headset that lies on a desk is measured again when it is worn",
          "[frame_xr]") {
    Pc pc;
    pc.worn = false;
    SECTION("on its front") {
        pc.up = 0.05f;
    }
    SECTION("upright") {}
    pc.head = 0.75f;
    pc.Seconds(60.0);
    REQUIRE(pc.SceneEyeLevel() == Approx(0.75f));
    REQUIRE(pc.origin.Measuring()); // it has not been worn yet
    pc.worn = true;
    pc.up = 0.3f; // in the hands
    pc.HeadTo(1.1f);
    pc.Seconds(2.0);
    REQUIRE(pc.SceneEyeLevel() == Approx(0.75f));
    pc.up = 0.98f;
    pc.HeadTo(1.65f);
    pc.Seconds(2.5);
    REQUIRE(pc.SceneEyeLevel() == Approx(1.65f));
    REQUIRE_FALSE(pc.origin.Measuring());
    REQUIRE(pc.moves == 2);
}

TEST_CASE("LocalOrigin: an origin on the floor, the headset low or on a desk at first",
          "[frame_xr]") {
    for (const std::optional<float> stage : {std::optional<float>{0.0f}, std::optional<float>{}}) {
        for (const float first : {0.3f, 0.75f}) {
            Pc pc;
            pc.stage = stage;
            pc.worn = false;
            pc.head = first;
            pc.Seconds(5.0);
            REQUIRE(pc.origin.Measuring());
            pc.worn = true;
            pc.HeadTo(1.6f);
            pc.Seconds(3.0);
            REQUIRE(pc.SceneEyeLevel() == Approx(1.6f));
            REQUIRE_FALSE(pc.origin.Measuring());
        }
    }
}

TEST_CASE("LocalOrigin: found on the floor, the second measure only moves the height",
          "[frame_xr]") {
    for (const float then : {0.45f, 0.8f}) {
        Pc pc;
        pc.stage.reset();
        pc.worn = false; // first seen standing, the headset held still
        pc.head = 1.6f;
        pc.Frame();
        pc.worn = true;
        pc.HeadTo(then);
        pc.Seconds(3.0);
        REQUIRE(pc.SceneEyeLevel() == Approx(then));
        REQUIRE_FALSE(pc.origin.Measuring());
    }
}

TEST_CASE("LocalOrigin: a recentre is never added to the raise", "[frame_xr]") {
    Pc pc;
    pc.Seconds(3.0);
    REQUIRE(pc.SceneEyeLevel() == Approx(1.6f));

    SECTION("the runtime puts LOCAL at the head") {
        pc.Recentred(1.6f);
        pc.Frame();
        REQUIRE(pc.origin.Raise() == 0.0f);
        REQUIRE(pc.SceneEyeLevel() == Approx(1.6f));
        pc.Seconds(5.0);
        pc.Recentred(1.55f); // and again
        pc.Seconds(5.0);
        REQUIRE(pc.SceneEyeLevel() == Approx(1.55f));
        REQUIRE(pc.moves == 2);
    }
    SECTION("LOCAL stays on the floor: no jump for a head a little lower") {
        pc.head = 1.45f;
        pc.Recentred(0.0f);
        pc.Seconds(5.0);
        REQUIRE(pc.SceneEyeLevel() == Approx(1.6f));
        REQUIRE(pc.moves == 1);
    }
    SECTION("LOCAL stays on the floor: sat down since, at the eyes again") {
        pc.HeadTo(1.15f);
        pc.Recentred(0.0f);
        pc.Frame();
        REQUIRE(pc.SceneEyeLevel() == Approx(1.15f));
        pc.Seconds(5.0);
        REQUIRE(pc.moves == 2);
    }
    SECTION("told of ahead of time: as it was until then") {
        const std::int64_t change = pc.time + 10 * kFrameNs;
        pc.origin.Measure(change);
        while (pc.time < change - kFrameNs) {
            pc.Frame();
            REQUIRE(pc.SceneEyeLevel() == Approx(1.6f));
        }
        pc.local = 1.6f;
        pc.Frame();
        REQUIRE(pc.origin.Raise() == 0.0f);
    }
}

TEST_CASE("LocalOrigin: a new session measures for itself", "[frame_xr]") {
    Pc pc;
    pc.Seconds(3.0);
    REQUIRE(pc.origin.Raise() == Approx(1.6f));
    // CreateSession again: the new `local_space` is the runtime's as it is.
    pc.origin = {};
    REQUIRE_FALSE(pc.origin.Measuring()); // not on the Frame and the standalone headsets
    REQUIRE(pc.origin.Raise() == 0.0f);
    pc.origin.Measure(0);
    pc.head = 1.2f;
    pc.Frame();
    REQUIRE(pc.SceneEyeLevel() == Approx(1.2f));
}
