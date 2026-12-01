// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame frameblack: the FrameEnds rule for every runtime (frame_xr/frame_ends.h): a screen's
// next image only after an xrEndFrame carried the one released before it.

#include <chrono>
#include <thread>
#include <catch2/catch_test_macros.hpp>
#include "frame_xr/frame_ends.h"
#include "frame_xr/test_switches.h"

using namespace FrameXr;

TEST_CASE("FrameEnds: the switch, on unless 0", "[frame_xr][frameblack]") {
    CHECK(FrameEndsOn(std::nullopt));
    CHECK(FrameEndsOn(std::string{"1"}));
    CHECK_FALSE(FrameEndsOn(std::string{"0"}));
    CHECK(TestSwitches::ApplyFor(kFrameEndsSwitch) == TestSwitches::Apply::Live);
}

TEST_CASE("FrameEnds: when an acquire waits", "[frame_xr][frameblack]") {
    // An image released before, none acquired since, a running session: waits.
    CHECK(WaitsForEnd(true, true, false, true, false));
    CHECK_FALSE(WaitsForEnd(false, true, false, true, false)); // the switch off
    CHECK_FALSE(WaitsForEnd(true, false, false, true, false)); // a new swapchain's first image
    CHECK_FALSE(WaitsForEnd(true, true, true, true, false));   // acquired already (a retry)
    CHECK_FALSE(WaitsForEnd(true, true, false, false, false)); // no session running
    CHECK_FALSE(WaitsForEnd(true, true, false, true, true));   // the session being ended
}

TEST_CASE("FrameEnds: two releases between two xrEndFrames", "[frame_xr][frameblack]") {
    // Three images; count the releases with no xrEndFrame since the one before, as ReleaseFrame
    // does, for a release order with and without the rule's wait.
    uint64_t ends = 0, released_at = 0;
    bool has_image = false;
    int unsent = 0;
    const auto release = [&] {
        unsent += ReleaseUnsent(has_image, released_at, ends) ? 1 : 0;
        released_at = ends;
        has_image = true;
    };
    release(); // the first image
    ends++;
    release(); // one a refresh: never unsent
    ends++;
    release();
    CHECK(unsent == 0);
    release(); // a second release before the next xrEndFrame: the image before never went out
    CHECK(unsent == 1);
    ends++;
    release();
    CHECK(unsent == 1);
}

TEST_CASE("FrameEnds: the wait ends at the next xrEndFrame, or runs out", "[frame_xr][frameblack]") {
    FrameEnds ends;
    const uint64_t seen = ends.Count();
    std::thread loop{[&] {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
        ends.Note();
    }};
    CHECK(ends.WaitAfter(seen, std::chrono::milliseconds{2000}));
    loop.join();
    CHECK_FALSE(ends.WaitAfter(ends.Count(), std::chrono::milliseconds{5}));
}
