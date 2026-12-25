// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

// The first case is from Azahar RF (rfandango/azahar-rf), src/tests/video_core/renderer_policies.cpp.

#include <catch2/catch_test_macros.hpp>

#include "video_core/heuristics/pacing_policy.h"

namespace {
constexpr PAddr fb0 = 0x18000000;
constexpr PAddr fb1 = 0x18100000;
constexpr PAddr fb2 = 0x18200000;
constexpr u32 fb_size = 240 * 400 * 3;

/// As GPU::HoldForVBlank and GPU::VBlankCallback use the policy. Returns whether it was held.
bool Finish(VideoCore::PacingPolicy& pace, PAddr start, u32 extent = fb_size) {
    const PAddr target = pace.FindShownTarget(start, extent, fb_size);
    if (pace.ShouldHold(target, true)) {
        pace.Hold(target, 1);
        return true;
    }
    pace.NoteFilled(target);
    return false;
}

void VBlank(VideoCore::PacingPolicy& pace) {
    pace.EndPeriod();
    if (pace.HasHeld()) {
        pace.ReleaseHeld();
    } else {
        pace.ClearFilled();
    }
}
} // namespace

TEST_CASE("PacingPolicy render-ahead detection and hold/release lifecycle", "[video_core]") {
    VideoCore::PacingPolicy pace;
    pace.NoteShown(fb0);
    pace.NoteShown(fb1);

    CHECK(pace.FindShownTarget(fb0, fb_size, fb_size) == fb0);
    CHECK(pace.FindShownTarget(fb1, fb_size, fb_size) == fb1);
    CHECK(pace.FindShownTarget(0x18400000, fb_size, fb_size) == 0);

    // First PERIODS_AHEAD periods that finish 2 images in 1 VBlank build history without holding.
    for (int i = 0; i < VideoCore::PacingPolicy::Thresholds::PERIODS_AHEAD; ++i) {
        pace.NoteFilled(fb0);
        CHECK_FALSE(pace.ShouldHold(fb1, true));
        pace.NoteFilled(fb1);
        pace.EndPeriod();
        pace.ClearFilled();
    }

    // Once history has PERIODS_AHEAD bits set, a second image in one period is held until VBlank.
    pace.NoteFilled(fb0);
    CHECK(pace.ShouldHold(fb1, true));
    CHECK_FALSE(pace.ShouldHold(fb1, false));
    pace.Hold(fb1, 12345);
    CHECK(pace.HasHeld());
    CHECK(pace.HeldDelay() == 12345);
    pace.EndPeriod();
    pace.ReleaseHeld();
    CHECK_FALSE(pace.HasHeld());

    // ResetTransient clears filled and history when nothing is held.
    pace.ResetTransient();
    pace.NoteFilled(fb0);
    CHECK_FALSE(pace.ShouldHold(fb1, true));
}

TEST_CASE("PacingPolicy leaves a game with one picture a VBlank alone", "[video_core]") {
    VideoCore::PacingPolicy pace;
    for (const PAddr fb : {fb0, fb1, fb2}) {
        pace.NoteShown(fb);
    }
    // One new picture a VBlank, copied in two parts, with the right eye's copy to a buffer that is
    // never the left eye's
    for (int i = 0; i < 200; i++) {
        const PAddr fb = i % 2 ? fb1 : fb0;
        CHECK_FALSE(Finish(pace, fb));
        CHECK_FALSE(Finish(pace, fb + 0x1000, 0x1000));
        CHECK_FALSE(Finish(pace, 0x18600000));
        VBlank(pace);
    }
    // Three slips in 32 VBlanks are not a habit
    for (int i = 0; i < 100; i++) {
        CHECK_FALSE(Finish(pace, fb0));
        if (i % 11 == 0) {
            CHECK_FALSE(Finish(pace, fb1));
        }
        VBlank(pace);
    }
}

TEST_CASE("PacingPolicy: four pictures in three VBlanks become one a VBlank", "[video_core]") {
    VideoCore::PacingPolicy pace;
    constexpr PAddr buffers[] = {fb0, fb1, fb2};
    for (const PAddr fb : buffers) {
        pace.NoteShown(fb);
    }
    // The game finishes a picture 3/4 of a VBlank after it was told the last one is done
    constexpr int kVBlanks = 400;
    int next = 3, finished = 0, last_100 = 0;
    bool waiting = false;
    int picture = 0;
    for (int quarter = 1; quarter <= kVBlanks * 4; quarter++) {
        if (!waiting && quarter == next) {
            finished++;
            last_100 += quarter > (kVBlanks - 100) * 4;
            waiting = Finish(pace, buffers[picture++ % 3]);
            next = quarter + 3;
        }
        if (quarter % 4 == 0) {
            const bool held = pace.HasHeld();
            VBlank(pace);
            if (held) {
                waiting = false;
                next = quarter + 3;
            }
            CHECK_FALSE(pace.HasHeld()); // never over two VBlanks
        }
    }
    CHECK(last_100 >= 99);
    CHECK(last_100 <= 112); // 133 unpaced
}

TEST_CASE("PacingPolicy: buffers back to back are told apart in either order", "[video_core]") {
    // Dragon Quest VIII's top screen
    constexpr u32 size = 240 * 400 * 3;
    constexpr PAddr a = 0x18300000;
    constexpr PAddr b = a + size;
    for (const bool b_first : {false, true}) {
        INFO(b_first);
        VideoCore::PacingPolicy pace;
        pace.NoteShown(b_first ? b : a);
        pace.NoteShown(b_first ? a : b);
        // a copy that ends past its buffer, one that starts before it, a part of one
        CHECK(pace.FindShownTarget(a, size + 0x1800, size) == a);
        CHECK(pace.FindShownTarget(b, size + 0x1800, size) == b);
        CHECK(pace.FindShownTarget(b - 0x1680, size + 0x2D00, size) == b);
        CHECK(pace.FindShownTarget(a - 0x1680, size + 0x2D00, size) == a);
        CHECK(pace.FindShownTarget(b + 0x3000, 0x1000, size) == b);
        // measured before scaling down by two each way
        CHECK(pace.FindShownTarget(a, size * 4, size) == a);
        CHECK(pace.FindShownTarget(b, size * 4, size) == b);
        CHECK(pace.FindShownTarget(b + size, size, size) == 0);
        CHECK(pace.FindShownTarget(a - size, size, size) == 0);
    }
}
