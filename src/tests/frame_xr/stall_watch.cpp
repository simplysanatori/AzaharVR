// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR stallwatch: when the stall watch (frame_xr/stall_watch.h) reports the frame loop stuck
// in one phase, when it says the loop moves again, and when its own poll came late.

#include <catch2/catch_test_macros.hpp>
#include "frame_xr/stall_watch.h"

using namespace FrameXr::StallWatch;
using Kind = Verdict::Kind;

namespace {

constexpr int64_t kPollUs = 250'000;
constexpr int64_t kS = 1'000'000;

// Polls every 250 ms from `from` to `to` (inclusive) with the loop in one phase since `beat`;
// counts the Stuck verdicts.
int StuckBetween(Tracker& t, int64_t from, int64_t to, int64_t beat) {
    int stuck = 0;
    for (int64_t now = from; now <= to; now += kPollUs) {
        if (t.Check(now, beat, kPollUs).kind == Kind::Stuck) {
            stuck++;
        }
    }
    return stuck;
}

} // namespace

TEST_CASE("StallWatch: frames of normal length are never reported", "[frame_xr]") {
    Tracker t;
    // A new phase every poll, and a 1.9 s one (the longest first frame seen on SteamVR is 0.35 s).
    for (int64_t now = 10 * kS; now < 20 * kS; now += kPollUs) {
        REQUIRE(t.Check(now, now - 5'000, kPollUs).kind == Kind::None);
    }
    REQUIRE(StuckBetween(t, 30 * kS, 31 * kS + 900'000, 30 * kS) == 0);
    REQUIRE_FALSE(t.Stuck());
}

TEST_CASE("StallWatch: not in a frame is never stuck", "[frame_xr]") {
    Tracker t;
    REQUIRE(StuckBetween(t, 10 * kS, 100 * kS, 0) == 0);
}

TEST_CASE("StallWatch: a stuck phase is reported at 2 s, then as it doubles", "[frame_xr]") {
    Tracker t;
    const int64_t beat = 10 * kS;
    REQUIRE(t.Check(beat + 1'750'000, beat, kPollUs).kind == Kind::None);
    const Verdict first = t.Check(beat + 2'000'000, beat, kPollUs);
    REQUIRE(first.kind == Kind::Stuck);
    REQUIRE(first.stuck_us == 2 * kS);
    REQUIRE(t.Stuck());
    // Not again until 4 s, then 8 s.
    REQUIRE(StuckBetween(t, beat + 2'250'000, beat + 3'750'000, beat) == 0);
    REQUIRE(t.Check(beat + 4 * kS, beat, kPollUs).kind == Kind::Stuck);
    REQUIRE(StuckBetween(t, beat + 4'250'000, beat + 7'750'000, beat) == 0);
    REQUIRE(t.Check(beat + 8 * kS, beat, kPollUs).kind == Kind::Stuck);
}

TEST_CASE("StallWatch: a frozen loop goes quiet after six reports", "[frame_xr]") {
    Tracker t;
    const int64_t beat = 10 * kS;
    // 2, 4, 8, 16, 32 and 64 s; nothing over the next ten minutes.
    REQUIRE(StuckBetween(t, beat, beat + 600 * kS, beat) == Tracker::kMaxPerStall);
    REQUIRE(t.Stuck());
}

TEST_CASE("StallWatch: the end of a reported stall is said once, with its length", "[frame_xr]") {
    Tracker t;
    const int64_t beat = 10 * kS;
    REQUIRE(StuckBetween(t, beat, beat + 5 * kS, beat) == 2);
    // The loop came out at 5.09 s (the tester's xrWaitFrame) and is in its next phase.
    const int64_t next = beat + 5'090'000;
    const Verdict moving = t.Check(beat + 5'250'000, next, kPollUs);
    REQUIRE(moving.kind == Kind::Moving);
    REQUIRE(moving.stuck_us == 5'090'000);
    REQUIRE_FALSE(t.Stuck());
    REQUIRE(t.Check(beat + 5'500'000, next, kPollUs).kind == Kind::None);
    // A second stall later is reported from 2 s again.
    const int64_t later = 30 * kS;
    REQUIRE(t.Check(later + 2 * kS, later, kPollUs).kind == Kind::Stuck);
}

TEST_CASE("StallWatch: a stall that ends out of the frames is said to end", "[frame_xr]") {
    Tracker t;
    const int64_t beat = 10 * kS;
    REQUIRE(t.Check(beat + 2 * kS, beat, kPollUs).kind == Kind::Stuck);
    const Verdict moving = t.Check(beat + 3 * kS, 0, kPollUs);
    REQUIRE(moving.kind == Kind::Moving);
    REQUIRE(moving.stuck_us == 3 * kS);
}

TEST_CASE("StallWatch: a late poll means the whole process stood still", "[frame_xr]") {
    Tracker t;
    REQUIRE(t.Check(10 * kS, 0, kPollUs).overslept_us == 0); // the first poll has nothing to go by
    REQUIRE(t.Check(10 * kS + kPollUs, 0, kPollUs).overslept_us == 0);
    REQUIRE(t.Check(10 * kS + 2 * kPollUs + 900'000, 0, kPollUs).overslept_us == 0); // a slow wake
    const int64_t at = 10 * kS + 2 * kPollUs + 900'000;
    const Verdict late = t.Check(at + kPollUs + 5 * kS, 0, kPollUs);
    REQUIRE(late.overslept_us == 5 * kS);
    REQUIRE(late.kind == Kind::None);
}
