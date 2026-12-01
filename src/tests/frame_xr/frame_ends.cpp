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

TEST_CASE("FrameEnds: the switch and its strengths", "[frame_xr][frameblack]") {
    using M = FrameEndsMode;
    CHECK(FrameEndsFrom(std::nullopt, M::OnView) == M::OnView);
    CHECK(FrameEndsFrom(std::nullopt, M::OneRelease) == M::OneRelease);
    CHECK(FrameEndsFrom(std::string{"0"}) == M::Off);
    CHECK(FrameEndsFrom(std::string{"1"}) == M::OneRelease);
    CHECK(FrameEndsFrom(std::string{"2"}) == M::OnView);
    CHECK(FrameEndsFrom(std::string{"x"}, M::OnView) == M::OnView);
    CHECK(kFrameEndsDefault == M::OnView); // the tests build as the Frame and PC do
    CHECK(TestSwitches::ApplyFor(kFrameEndsSwitch) == TestSwitches::Apply::Live);
}

TEST_CASE("FrameEnds: when an acquire waits", "[frame_xr][frameblack]") {
    using M = FrameEndsMode;
    // One release an xrEndFrame: any release not gone out yet.
    CHECK(WaitsForEnd(M::OneRelease, true, false, true, false, 1, 3));
    CHECK_FALSE(WaitsForEnd(M::OneRelease, true, false, true, false, 0, 3));
    // Never the image on view: two of three images released with none gone out since.
    CHECK_FALSE(WaitsForEnd(M::OnView, true, false, true, false, 1, 3));
    CHECK(WaitsForEnd(M::OnView, true, false, true, false, 2, 3));
    CHECK_FALSE(WaitsForEnd(M::OnView, true, false, true, false, 2, 4));
    CHECK(WaitsForEnd(M::OnView, true, false, true, false, 1, 2));
    // Never: off, a new swapchain's first image, acquired already (a retry), no session running,
    // the session being ended.
    CHECK_FALSE(WaitsForEnd(M::Off, true, false, true, false, 5, 3));
    CHECK_FALSE(WaitsForEnd(M::OneRelease, false, false, true, false, 1, 3));
    CHECK_FALSE(WaitsForEnd(M::OneRelease, true, true, true, false, 1, 3));
    CHECK_FALSE(WaitsForEnd(M::OneRelease, true, false, false, false, 1, 3));
    CHECK_FALSE(WaitsForEnd(M::OneRelease, true, false, true, true, 1, 3));
}

TEST_CASE("FrameEnds: two releases between two xrEndFrames", "[frame_xr][frameblack]") {
    // Three images; count the releases with no xrEndFrame since the one before, as ReleaseFrame
    // does, for a release order with and without the rule's wait.
    uint64_t ends = 0, released_at = 0;
    bool has_image = false;
    int unsent = 0;
    uint32_t run = 0;
    const auto release = [&] {
        if (ReleaseUnsent(has_image, released_at, ends)) {
            unsent++;
            run++;
        } else {
            run = 1;
        }
        released_at = ends;
        has_image = true;
    };
    release(); // the first image
    ends++;
    release(); // one a refresh: never unsent
    ends++;
    release();
    CHECK(unsent == 0);
    CHECK(UnsentNow(run, released_at, ends) == 1);
    release(); // a second release before the next xrEndFrame: the image before never went out
    CHECK(unsent == 1);
    CHECK(UnsentNow(run, released_at, ends) == 2); // the next of three images is on view
    CHECK(WaitsForEnd(FrameEndsMode::OnView, true, false, true, false,
                      UnsentNow(run, released_at, ends), 3));
    ends++;
    CHECK(UnsentNow(run, released_at, ends) == 0);
    release();
    CHECK(unsent == 1);
    CHECK(UnsentNow(run, released_at, ends) == 1);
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
