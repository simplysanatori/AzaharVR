// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame menuux: Dynamic Resolution's decisions (frame_xr/dynamic_resolution.h): only when
// the GPU is the limit, one step at a time, only after seconds in a row, never up and down.
// AzaharFrame fixd: up by the measured cost, longer cool-downs, the level remembered per game.

#include <cmath>
#include <cstddef>
#include <map>
#include <utility>
#include <vector>
#include <catch2/catch_test_macros.hpp>
#include "common/settings.h"
#include "frame_xr/dynamic_resolution.h"
#include "video_core/vr_dynamic_resolution.h" // AzaharFrame ui2

using namespace FrameXr::DynamicResolution;

// AzaharFrame fixd: the tests link dynamic_resolution.cpp without the frame loop; the title ID it
// asks for by default (frame_xr.h, immersive.cpp in the app) is none here. The remembered-level
// tests set a LevelStore with their own.
namespace FrameXr {
uint64_t GameTitleId() {
    return 0;
}
} // namespace FrameXr

namespace {

constexpr double kPeriod = 1000.0 / 120.0;

Second Fine() {
    return {1.0, 120, kPeriod, 60, 60, 2.0, true};
}
Second GpuBehind() {
    return {1.0, 120, kPeriod, 50, 50, 25.0, true};
}
Second CpuBound() { // frames missed, the GPU with room: the emulation thread is late
    return {1.0, 100, kPeriod, 45, 45, 3.0, true};
}
Second Neutral() {
    return {1.0, 120, kPeriod, 60, 60, 6.0, true};
}

int Run(Controller& c, const Second& s, int seconds, int max_drop = 3) {
    int d = c.Drop();
    for (int i = 0; i < seconds; i++) {
        d = c.Judge(s, max_drop);
    }
    return d;
}

} // namespace

TEST_CASE("Dynamic Resolution: what a bad and a good second are", "[frame_xr]") {
    CHECK(Controller::Bad(GpuBehind()));
    CHECK_FALSE(Controller::Bad(CpuBound())); // a lower resolution would not help
    // Near the budget (8.3 ms at 120 Hz) is the limit already.
    CHECK(Controller::Bad({1.0, 120, kPeriod, 60, 60, 7.6, true}));
    CHECK_FALSE(Controller::Bad({1.0, 120, kPeriod, 60, 60, 7.0, true}));
    CHECK_FALSE(Controller::Bad(Fine()));
    CHECK(Controller{}.Good(Fine(), 3));
    CHECK_FALSE(Controller{}.Good(Neutral(), 3));
    // AzaharFrame flash3: room is the next factor's predicted cost, the time now times its pixels
    // over this factor's, under three quarters of the bad line (5.6 ms at 120 Hz). Session 573's
    // MK7 at 3x: 3.0 ms predicts 5.3 ms at 4x (room), 4.5 ms (its median) 8.0 ms (none).
    CHECK(std::abs(Controller{}.PredictUp(3.0, 3) - 3.0 * 16.0 / 9.0) < 1e-9);
    CHECK(Controller{}.Good({1.0, 120, kPeriod, 60, 60, 3.0, true}, 3));
    CHECK_FALSE(Controller{}.Good({1.0, 120, kPeriod, 60, 60, 3.2, true}, 3));
    CHECK_FALSE(Controller{}.Good({1.0, 120, kPeriod, 60, 60, 4.5, true}, 3));
    // The higher the factor, the smaller the step: 3.5 ms is room at 5x (to 6x: 5.0 ms) and 4x
    // (5.5 ms), not at 2x (7.9 ms).
    CHECK(Controller{}.Good({1.0, 120, kPeriod, 60, 60, 3.5, true}, 5));
    CHECK(Controller{}.Good({1.0, 120, kPeriod, 60, 60, 3.5, true}, 4));
    CHECK_FALSE(Controller{}.Good({1.0, 120, kPeriod, 60, 60, 3.5, true}, 2));
    // 1x to 2x is four times the pixels.
    CHECK(Controller{}.Good({1.0, 120, kPeriod, 60, 60, 1.3, true}, 1));
    CHECK_FALSE(Controller{}.Good({1.0, 120, kPeriod, 60, 60, 1.5, true}, 1));
    CHECK_FALSE(Controller{}.Good({1.0, 120, kPeriod, 60, 60, 1.5, true}, 0)); // as 1x
    CHECK_FALSE(Controller::Bad({1.0, 120, kPeriod, 60, 60, 2.9, true}));
    CHECK_FALSE(Controller::Bad(Neutral()));
    // The game's own rate does not count: a 30 fps game with the headset at full rate is fine.
    Second thirty = Fine();
    thirty.emu_frames = thirty.gpu_frames = 30;
    CHECK(Controller{}.Good(thirty, 3));
    // 90 Hz: 90 frames are all of them.
    CHECK(Controller{}.Good({1.0, 90, 1000.0 / 90.0, 30, 30, 2.0, true}, 3));
    // Too few timed frames say nothing either way.
    CHECK_FALSE(Controller{}.Good({1.0, 120, kPeriod, 60, 4, 1.0, true}, 3));
    CHECK(Controller::Bad({1.0, 90, 1000.0 / 90.0, 30, 30, 10.5, true}));
    // Too few timed frames to say the GPU is behind.
    CHECK_FALSE(Controller::Bad({1.0, 120, kPeriod, 60, 3, 30.0, true}));
}

TEST_CASE("Dynamic Resolution: CPU-bound seconds never lower it, 1x is the floor",
          "[frame_xr]") {
    Controller c;
    CHECK(Run(c, CpuBound(), 1000) == 0);
    // Internal Resolution 1x: nothing to take off however far behind the GPU is.
    CHECK(Run(c, GpuBehind(), 1000, 0) == 0);
}

TEST_CASE("Dynamic Resolution: down one step after bad seconds in a row", "[frame_xr]") {
    Controller c;
    CHECK(Run(c, GpuBehind(), Controller::kDownAfter - 1) == 0);
    CHECK(c.Judge(GpuBehind(), 3) == 1);
    // The seconds after a step are not judged (its own hitch).
    CHECK(Run(c, GpuBehind(), Controller::kSettle) == 1);
    // Still behind: another step, after as many bad seconds again.
    CHECK(Run(c, GpuBehind(), Controller::kDownAfter) == 2);
    // Never past the factor less 1.
    CHECK(Run(c, GpuBehind(), 100, 2) == 2);
}

TEST_CASE("Dynamic Resolution: a single bad second, or broken runs, change nothing",
          "[frame_xr]") {
    Controller c;
    for (int i = 0; i < 50; i++) {
        c.Judge(GpuBehind(), 3);
        c.Judge(GpuBehind(), 3);
        c.Judge(Fine(), 3);
    }
    CHECK(c.Drop() == 0);
}

TEST_CASE("Dynamic Resolution: up one step after many good seconds", "[frame_xr]") {
    Controller c;
    Run(c, GpuBehind(), Controller::kDownAfter + Controller::kSettle + Controller::kDownAfter);
    REQUIRE(c.Drop() == 2);
    Run(c, Fine(), Controller::kSettle + Controller::kHoldAfterDown);
    CHECK(Run(c, Fine(), Controller::kUpAfter - 1) == 2);
    CHECK(c.Judge(Fine(), 3) == 1);
    // A neutral second breaks the run.
    Run(c, Fine(), Controller::kSettle + Controller::kUpAfter - 1);
    c.Judge(Neutral(), 3);
    CHECK(Run(c, Fine(), Controller::kUpAfter - 1) == 1);
    CHECK(c.Judge(Fine(), 3) == 0);
    CHECK(Run(c, Fine(), 100) == 0); // never above the setting
}

TEST_CASE("Dynamic Resolution: a step up that cannot be held is not tried again soon",
          "[frame_xr]") {
    Controller c;
    Run(c, GpuBehind(), Controller::kDownAfter); // 1
    Run(c, Fine(), Controller::kSettle + Controller::kHoldAfterDown + Controller::kUpAfter); // 0
    REQUIRE(c.Drop() == 0);
    // Behind again at once: down, and the level is blocked.
    Run(c, Fine(), Controller::kSettle);
    Run(c, GpuBehind(), Controller::kDownAfter);
    REQUIRE(c.Drop() == 1);
    Run(c, Fine(), Controller::kSettle);
    CHECK(Run(c, Fine(), Controller::kRetryWait - 30) == 1);
    // After the wait it tries once more...
    int waited = 0;
    while (c.Drop() != 0 && waited < 100) {
        c.Judge(Fine(), 3);
        waited++;
    }
    CHECK(c.Drop() == 0);
    CHECK(waited <= 30);
    // ...AzaharFrame fixd: and when that fails too, it waits kRetryGrowth times as long...
    Run(c, GpuBehind(), Controller::kSettle + Controller::kDownAfter);
    REQUIRE(c.Drop() == 1);
    CHECK(c.Blocked(0));
    CHECK(Run(c, Fine(), Controller::kRetryWait * Controller::kRetryGrowth - 30) == 1);
    waited = 0;
    while (c.Drop() != 0 && waited < 100) {
        c.Judge(Fine(), 3);
        waited++;
    }
    CHECK(c.Drop() == 0);
    CHECK(waited <= 30);
    // ...and after the kFailsForGame-th failure not again in this game.
    Run(c, GpuBehind(), Controller::kSettle + Controller::kDownAfter);
    REQUIRE(c.Drop() == 1);
    CHECK(Run(c, Fine(), 5000) == 1);
    CHECK(c.Blocked(0));
    // A new game (no screens) starts from the setting.
    Second none = Fine();
    none.live = false;
    CHECK(c.Judge(none, 3) == 0);
}

// AzaharFrame ui2: after a step down it holds a few seconds before good seconds count, so it
// does not bounce straight back up; it can still go further down while it holds.
TEST_CASE("Dynamic Resolution: it holds after a step down", "[frame_xr]") {
    constexpr int kEarliestUp =
        Controller::kSettle + Controller::kHoldAfterDown + Controller::kUpAfter;
    Controller c;
    Run(c, GpuBehind(), Controller::kDownAfter);
    REQUIRE(c.Drop() == 1);
    CHECK(Run(c, Fine(), kEarliestUp - 1) == 1);
    CHECK(c.Judge(Fine(), 3) == 0);

    // Bad seconds while it holds still step it down.
    Controller d;
    Run(d, GpuBehind(), Controller::kDownAfter);
    Run(d, GpuBehind(), Controller::kSettle);
    REQUIRE(d.Drop() == 1);
    CHECK(Run(d, GpuBehind(), Controller::kDownAfter) == 2);

    // Neutral seconds in the hold do not shorten it: still the full run of good ones after.
    Controller e;
    Run(e, GpuBehind(), Controller::kDownAfter);
    Run(e, Neutral(), Controller::kSettle + Controller::kHoldAfterDown);
    CHECK(Run(e, Fine(), Controller::kUpAfter - 1) == 1);
    CHECK(e.Judge(Fine(), 3) == 0);

    // A pause does not use the hold up: only judged seconds count.
    Controller f;
    Run(f, GpuBehind(), Controller::kDownAfter);
    Second paused = Fine();
    paused.emu_frames = paused.gpu_frames = 0;
    Run(f, paused, 100);
    CHECK(Run(f, Fine(), kEarliestUp - 1) == 1);
    CHECK(f.Judge(Fine(), 3) == 0);
}

TEST_CASE("Dynamic Resolution: paused seconds are not judged", "[frame_xr]") {
    Controller c;
    Second paused = GpuBehind();
    paused.emu_frames = 0;
    paused.gpu_frames = 0;
    CHECK(Run(c, paused, 100) == 0);
    // A pause breaks a bad run too.
    c.Judge(GpuBehind(), 3);
    c.Judge(GpuBehind(), 3);
    c.Judge(paused, 3);
    CHECK(c.Judge(GpuBehind(), 3) == 0);
    // The factor went down under the steps taken: they follow it.
    Run(c, GpuBehind(), 3 * Controller::kDownAfter + 2 * Controller::kSettle);
    REQUIRE(c.Drop() == 3);
    CHECK(c.Judge(paused, 1) == 1);
    c.Reset();
    CHECK(c.Drop() == 0);
}

// AzaharFrame ui2: the owner's report 14: on at the start it worked; turned off in the game and
// on again it did not seem to. Off is the full factor at once; on again carries on at the level
// it had, and it still steps from there. The frame loop's side, with the setting.
TEST_CASE("Dynamic Resolution: off and on again in a game", "[frame_xr]") {
    namespace V = VideoCore::DynamicResolution;
    auto& setting = Settings::values.vr_dynamic_resolution;
    const bool was = setting.GetValue();
    setting.SetValue(true);
    // AzaharFrame fixa: Internal Resolution Auto, as this case was written for (the default is 4x
    // now, which would be the floor: no step under 4x).
    auto& factor = Settings::values.resolution_factor;
    const auto was_factor = factor.GetValue();
    factor.SetValue(0);
    V::Apply(6); // the renderer's factor: up to 5 steps
    Install();
    const auto run = [](const Second& s, int n) {
        for (int i = 0; i < n; i++) {
            NoteSecond(s);
        }
    };
    const auto drawn = [] { return V::Apply(6); };
    run(GpuBehind(), Controller::kDownAfter + Controller::kSettle + Controller::kDownAfter);
    REQUIRE(Drop() == 2);
    REQUIRE(drawn() == 4);

    // Off in the menu: the full factor at once.
    setting.SetValue(false);
    SetEnabled(false);
    CHECK(Drop() == 0);
    CHECK(drawn() == 6);
    run(GpuBehind(), 20); // nothing judged while it is off
    CHECK(drawn() == 6);

    // On again: where it was, and it carries on from there.
    setting.SetValue(true);
    SetEnabled(true);
    CHECK(Drop() == 2);
    CHECK(drawn() == 4);
    run(GpuBehind(), Controller::kSettle); // the step's own hitch is not judged
    CHECK(Drop() == 2);
    run(GpuBehind(), Controller::kDownAfter);
    CHECK(Drop() == 3);
    CHECK(drawn() == 3);

    // Changed elsewhere (Azahar's window): NoteSecond sees it the same way.
    setting.SetValue(false);
    run(Fine(), 1);
    CHECK(drawn() == 6);
    setting.SetValue(true);
    run(GpuBehind(), 1);
    CHECK(Drop() == 3);

    // Without anything learnt (a new game) it starts from the setting and still steps down.
    Reset();
    setting.SetValue(false);
    SetEnabled(false);
    setting.SetValue(true);
    SetEnabled(true);
    CHECK(Drop() == 0);
    run(GpuBehind(), Controller::kDownAfter);
    CHECK(Drop() == 1);
    // A game started after it was turned off forgets the old level.
    setting.SetValue(false);
    SetEnabled(false);
    Reset();
    setting.SetValue(true);
    SetEnabled(true);
    CHECK(Drop() == 0);

    Uninstall();
    setting.SetValue(was);
    factor.SetValue(was_factor);
    V::g_base = 0;
}

// AzaharFrame flash3 (report 70, session 573): "3 bad seconds in a row" was not enforced: an
// ordinary second left the bad count as it was, and the step to 3x counted a bad second from
// 24 s before. Any second that is not bad now ends the run.
TEST_CASE("Dynamic Resolution: bad seconds must come in a row", "[frame_xr]") {
    Controller c;
    // Bad, bad, an ordinary second (neither bad nor good), bad: no step.
    for (int i = 0; i < 50; i++) {
        c.Judge(GpuBehind(), 3);
        c.Judge(GpuBehind(), 3);
        c.Judge(Neutral(), 3);
    }
    CHECK(c.Drop() == 0);
    // A CPU-bound second, or one with too few timed frames, ends the run too.
    Second few = GpuBehind();
    few.gpu_frames = 3;
    for (int i = 0; i < 50; i++) {
        c.Judge(GpuBehind(), 3);
        c.Judge(GpuBehind(), 3);
        c.Judge(i % 2 ? CpuBound() : few, 3);
    }
    CHECK(c.Drop() == 0);
    // Session 573's 4x stretch before the step to 3x: a bad second every few seconds among
    // ordinary ones (5-6 ms, the 4x median 5.1) is not a GPU that cannot keep up.
    Controller d;
    const double seconds[] = {5.1, 7.9, 5.0, 5.3, 6.1, 4.8, 8.1, 5.2, 5.6, 4.9, 5.4, 7.7,
                              5.0, 5.2, 6.0, 4.7, 5.5, 5.1, 8.4, 5.3, 4.9, 5.2, 9.4, 5.0};
    for (int round = 0; round < 10; round++) {
        for (const double ms : seconds) {
            d.Judge({1.0, 120, kPeriod, 60, 60, ms, true, 4}, 5);
        }
    }
    CHECK(d.Drop() == 0);
    // kDownAfter in a row still step it down.
    for (int i = 0; i < Controller::kDownAfter; i++) {
        d.Judge({1.0, 120, kPeriod, 60, 60, 9.0, true, 4}, 5);
    }
    CHECK(d.Drop() == 1);
}

namespace {

/// A GPU that takes `cost[factor]` ms a frame (the factor drawn from the controller's steps under
/// `base`); returns the factors it drew, one per second.
std::vector<int> Model(Controller& c, int base, const double* cost, int seconds) {
    std::vector<int> drawn;
    for (int i = 0; i < seconds; i++) {
        const int factor = base - c.Drop();
        c.Judge({1.0, 120, kPeriod, 60, 60, cost[factor], true, factor}, base - 1);
        drawn.push_back(base - c.Drop());
    }
    return drawn;
}

int Changes(const std::vector<int>& v) {
    int n = 0;
    for (std::size_t i = 1; i < v.size(); i++) {
        n += v[i] != v[i - 1];
    }
    return n;
}

} // namespace

// AzaharFrame flash3: a step up is judged by its predicted cost (the GPU's time times the next
// factor's pixels over this one's) against three quarters of the bad line, so it climbs back
// where the GPU has room, and the failed-step blocking keeps it from going up and down.
TEST_CASE("Dynamic Resolution: it climbs back where the GPU allows, without bouncing",
          "[frame_xr]") {
    // Session 573's MK7 at 120 Hz, the median per factor (6x over the budget).
    const double mk7[] = {0.0, 2.0, 2.6, 3.0, 5.1, 6.0, 10.6};
    {
        // From 3x (where the old rule left it): up to 4x, where 5.1 ms predicts 8.0 ms at 5x
        // (no room), and it stays there.
        Controller c;
        Model(c, 6, mk7, 0);
        const double heavy[] = {0.0, 9, 9, 9, 9, 9, 9}; // down to 3x first
        Model(c, 6, heavy, 3 * (Controller::kDownAfter + Controller::kSettle));
        REQUIRE(6 - c.Drop() == 3);
        const auto drawn = Model(c, 6, mk7, 1000);
        CHECK(drawn.back() == 4);
        CHECK(Changes(drawn) == 1);
    }
    {
        // A GPU whose cost jumps past the pixels' prediction at 6x (5x has room by the pixels,
        // 6x is over the budget). flash3 tried 6x again after kRetryWait and once more (5
        // changes). AzaharFrame fixd: the first step down's run was the GPU behind (an upper
        // bound only), so 6x is tried once; that step up measures 6x against 5x, and it stays at
        // 5x.
        const double jump[] = {0.0, 1.0, 1.5, 2.0, 2.5, 3.5, 10.0};
        Controller c;
        const auto drawn = Model(c, 6, jump, 2000);
        CHECK(drawn.back() == 5);
        CHECK(Changes(drawn) == 3); // 6 -> 5, the one try: 5 -> 6 -> 5
        CHECK(c.Ratio(5) > Controller::PixelRatio(5));
        CHECK_FALSE(c.Good({1.0, 120, kPeriod, 60, 60, 3.5, true, 5}, 5));
    }
    {
        // The same from 5x, where the pixels say there is room: one try, then the measured
        // ratio keeps it at 5x (no second try, no bouncing).
        const double jump[] = {0.0, 1.0, 1.5, 2.0, 2.5, 3.5, 10.0};
        Controller c;
        const double heavy[] = {0.0, 9, 9, 9, 9, 9, 9};
        Model(c, 6, heavy, Controller::kDownAfter); // to 5x, measured at the bad line only
        REQUIRE(6 - c.Drop() == 5);
        const auto drawn = Model(c, 6, jump, 3000);
        int ups = 0;
        for (std::size_t i = 1; i < drawn.size(); i++) {
            ups += drawn[i] > drawn[i - 1];
        }
        CHECK(ups <= 1);
        CHECK(drawn.back() == 5);
    }
    {
        // A light game: back to the full factor and no change after.
        const double light[] = {0.0, 0.5, 0.8, 1.2, 1.8, 2.6, 3.5};
        Controller c;
        Model(c, 6, mk7, 60);
        REQUIRE(c.Drop() >= 1);
        const auto drawn = Model(c, 6, light, 600);
        CHECK(drawn.back() == 6);
        CHECK(c.Drop() == 0);
    }
}

// AzaharFrame flash3: the floor. The Internal Resolution setting itself (kFloorAtSetting, the
// owner's choice): only the immersive modes' two extra steps come off. 1.1.1's rule (false) went
// down to 1x, under the setting in the immersive modes.
TEST_CASE("Dynamic Resolution: the floor", "[frame_xr]") {
    // 1.1.1's rule.
    CHECK(MaxDrop(6, 4, false) == 5); // immersive over a 4x setting: down to 1x
    CHECK(MaxDrop(4, 4, false) == 3);
    CHECK(MaxDrop(6, 0, false) == 5); // Auto
    CHECK(MaxDrop(3, 1, false) == 0); // the setting at 1x: nothing to do (the row is locked)
    CHECK(MaxDrop(1, 0, false) == 0);
    CHECK(MaxDrop(0, 4, false) == 0); // the renderer's factor not known yet
    // The rule now: never under the setting; only the immersive modes' steps come off.
    CHECK(MaxDrop(6, 4, true) == 2);
    CHECK(MaxDrop(4, 4, true) == 0); // outside immersive it has nothing to do
    CHECK(MaxDrop(6, 0, true) == 5); // Auto: no setting to stop at
    CHECK(MaxDrop(3, 1, true) == 0);
    CHECK(MaxDrop(8, 7, true) == 1); // immersive capped at 8x
    CHECK(FloorFactor(6, 4, true) == 4);
    CHECK(FloorFactor(6, 4, false) == 1);
    // The default is the setting.
    CHECK(kFloorAtSetting);
    CHECK(MaxDrop(6, 4) == 2);
    CHECK(FloorFactor(6, 4) == 4);
}

// AzaharFrame flash3: session 573's case through the frame loop's side: Internal Resolution 4x,
// immersive (the renderer draws 6x), the GPU far behind: 6x, 5x, 4x and no further.
TEST_CASE("Dynamic Resolution: never under the Internal Resolution setting", "[frame_xr]") {
    namespace V = VideoCore::DynamicResolution;
    auto& setting = Settings::values.vr_dynamic_resolution;
    auto& factor = Settings::values.resolution_factor;
    const bool was = setting.GetValue();
    const auto was_factor = factor.GetValue();
    setting.SetValue(true);
    factor.SetValue(4);
    V::Apply(6);
    Install();
    for (int i = 0; i < 200; i++) {
        NoteSecond(GpuBehind());
    }
    CHECK(Drop() == 2);
    CHECK(V::Apply(6) == 4);
    // Outside immersive the renderer's factor is the setting: nothing to take off.
    Reset();
    V::Apply(4);
    for (int i = 0; i < 200; i++) {
        NoteSecond(GpuBehind());
    }
    CHECK(Drop() == 0);
    CHECK(V::Apply(4) == 4);
    Uninstall();
    setting.SetValue(was);
    factor.SetValue(was_factor);
    V::g_base = 0;
}

// AzaharFrame fixd (session 651, the owner: it steps down too quickly): five bad seconds in a row,
// not three.
TEST_CASE("Dynamic Resolution: slower down", "[frame_xr][fixd]") {
    CHECK(Controller::kDownAfter == 5);
    Controller c;
    CHECK(Run(c, GpuBehind(), 4) == 0);
    CHECK(c.Judge(GpuBehind(), 3) == 1);
    CHECK(c.LastStep() == 1);
    // four bad seconds and an ordinary one, again and again: never
    Controller d;
    for (int i = 0; i < 40; i++) {
        Run(d, GpuBehind(), 4);
        d.Judge(Neutral(), 3);
    }
    CHECK(d.Drop() == 0);
}

// AzaharFrame fixd: the next factor's cost from the ratio measured in this game where it has
// stepped between the two; the pixels before that.
TEST_CASE("Dynamic Resolution: up on the measured cost", "[frame_xr][fixd]") {
    Controller fresh;
    CHECK(fresh.Ratio(3) == Controller::PixelRatio(3)); // nothing measured: the pixels
    CHECK(fresh.MeasuredUp(3) == 0.0);
    CHECK(fresh.Cost(3) == 0.0);
    CHECK(std::abs(fresh.PredictUp(3.0, 3) - 3.0 * 16.0 / 9.0) < 1e-9);
    CHECK(std::abs(Controller::PixelRatio(4) - 25.0 / 16.0) < 1e-9);

    // A heavy scene: 4x at 8.0 ms (over the bad line), 3x at 7.0 ms: down to 3x after five bad
    // seconds; the seconds after the settle measure 3x in the same scene: x1.14.
    const auto at = [](double ms, int f) { return Second{1.0, 120, kPeriod, 60, 60, ms, true, f}; };
    Controller c;
    Run(c, at(8.0, 4), Controller::kDownAfter, 1);
    REQUIRE(c.Drop() == 1);
    Run(c, at(7.0, 3), Controller::kSettle + Controller::kMeasureSeconds, 1);
    CHECK(std::abs(c.MeasuredDown(3) - 8.0 / 7.0) < 1e-6);
    CHECK(std::abs(c.Ratio(3) - 8.0 / 7.0) < 1e-6);
    // A light scene at 3x, 4.0 ms: the pixels predict 7.1 ms at 4x (no room), the measured ratio
    // 4.6 ms (room): it climbs back.
    CHECK_FALSE(fresh.Good(at(4.0, 3), 3));
    CHECK(c.Good(at(4.0, 3), 3));
    // (the hold's first seconds went by in the measurement)
    CHECK(Run(c, at(4.0, 3),
              Controller::kHoldAfterDown - Controller::kMeasureSeconds + Controller::kUpAfter, 1) == 0);
    CHECK(c.LastStep() == -1);

    // A step up measures both ways. MK7: 4x at 3.4 ms (5.3 ms by the pixels: room) up to 5x,
    // which takes 6.0 ms there (under the line): x1.76, more than the pixels' x1.56, so the next
    // time 4x at 3.4 ms has no room (6.0 ms), 3.0 ms still has.
    Controller k;
    k.Start(1);
    Run(k, at(3.4, 4), Controller::kSettle + Controller::kHoldAfterDown + Controller::kUpAfter, 1);
    REQUIRE(k.Drop() == 0);
    REQUIRE(k.LastStep() == -1);
    Run(k, at(6.0, 5), Controller::kSettle + Controller::kMeasureSeconds, 1);
    CHECK(std::abs(k.MeasuredUp(4) - 6.0 / 3.4) < 1e-6);
    CHECK(std::abs(k.Ratio(4) - 6.0 / 3.4) < 1e-6);
    CHECK(fresh.Good(at(3.4, 4), 4));
    CHECK_FALSE(k.Good(at(3.4, 4), 4));
    CHECK(k.Good(at(3.0, 4), 4));
    // ... up to 1.25 times the pixels' (a scene that got heavier under the measurement)
    Controller u;
    u.Start(1);
    Run(u, at(2.0, 4), Controller::kSettle + Controller::kHoldAfterDown + Controller::kUpAfter, 1);
    REQUIRE(u.Drop() == 0);
    Run(u, at(7.0, 5), Controller::kSettle + Controller::kMeasureSeconds, 1);
    CHECK(std::abs(u.MeasuredUp(4) - Controller::kRatioOverPixels * Controller::PixelRatio(4)) < 1e-6);

    // A step down's run is the GPU behind (the cost plus the wait): a scene that got lighter
    // right after it (the race ended) says nothing, it never makes the step up dearer than the
    // pixels say.
    Controller e;
    Run(e, at(9.0, 5), Controller::kDownAfter, 1);
    Run(e, at(1.0, 4), Controller::kSettle + Controller::kMeasureSeconds, 1);
    CHECK(e.MeasuredDown(4) == 0.0);
    CHECK(e.Ratio(4) == Controller::PixelRatio(4));
    CHECK(e.Good(at(2.0, 4), 4)); // a light scene climbs as by the pixels
    CHECK_FALSE(e.Good(at(3.8, 4), 4));
    // ... and it never goes under a step up's own measurement: k measured x1.76 going up, then
    // a step down whose 4x is 5.0 ms against 5x's 7.6 (x1.52 at most).
    Run(k, at(7.6, 5), Controller::kDownAfter, 1);
    REQUIRE(k.Drop() == 1);
    Run(k, at(5.0, 4), Controller::kSettle + Controller::kMeasureSeconds, 1);
    CHECK(std::abs(k.MeasuredDown(4) - 7.6 / 5.0) < 1e-6);
    CHECK(std::abs(k.Ratio(4) - 6.0 / 3.4) < 1e-6);

    // Both at the bad line says nothing: no ratio.
    Controller b;
    Run(b, at(9.0, 5), Controller::kDownAfter, 1);
    Run(b, at(8.0, 4), Controller::kSettle + Controller::kMeasureSeconds, 1);
    CHECK(b.MeasuredDown(4) == 0.0);
    CHECK(b.MeasuredUp(4) == 0.0);
}

// AzaharFrame fixd: the medians per factor. Session 651's Majora's Mask: 6x at 3.4 ms most of the
// time, a heavy stretch steps it down, then 5x at 5.4 ms: by the pixels 7.8 ms at 6x (no room,
// so it stayed at 5x for good), by the medians 5.4 ms (room): it comes back.
TEST_CASE("Dynamic Resolution: up on the medians per factor", "[frame_xr][fixd]") {
    const auto at = [](double ms, int f) { return Second{1.0, 120, kPeriod, 60, 60, ms, true, f}; };
    Controller c;
    Run(c, at(3.4, 6), 60, 2);
    CHECK(c.Cost(6) == static_cast<float>(3.4));
    Run(c, at(9.0, 6), Controller::kDownAfter, 2);
    REQUIRE(c.Drop() == 1);
    CHECK(c.Cost(6) == static_cast<float>(3.4)); // a median: five heavy seconds do not move it
    CHECK(c.MeasuredDown(5) == 0.0);             // 9.0 against 5.4: more than the pixels say
    Controller pixels;
    CHECK_FALSE(pixels.Good(at(5.4, 5), 5));
    // its first seconds at 5x: not known yet (kCostSeconds), then the medians' x1 (never under 1)
    int up_after = 0;
    for (int t = 1; t <= 60 && c.Drop() == 1; t++) {
        if (t == Controller::kSettle + Controller::kCostSeconds - 1) {
            CHECK(c.Cost(5) == 0.0);
        }
        c.Judge(at(5.4, 5), 2);
        up_after = t;
    }
    CHECK(c.Drop() == 0);
    CHECK(c.LastStep() == -1);
    CHECK(up_after == Controller::kSettle + Controller::kCostSeconds - 1 + Controller::kUpAfter);
    CHECK(c.Ratio(5) == Controller::kRatioMin);
    CHECK(c.RatioWhy(5) == "x1.00 by the medians of 5x and 6x");

    // A Load in the same game (session 651 loaded a state 17 s after that step down) starts at
    // the remembered 5x and keeps the medians: it comes back as soon as it may.
    c.Start(1, true);
    CHECK(c.Cost(6) == static_cast<float>(3.4));
    CHECK(c.Ratio(5) == Controller::kRatioMin);
    CHECK(Run(c, at(5.4, 5), Controller::kSettle + Controller::kHoldAfterDown + Controller::kUpAfter - 1, 2) == 1);
    CHECK(c.Judge(at(5.4, 5), 2) == 0);
    // another game starts from nothing
    c.Start(1);
    CHECK(c.Cost(6) == 0.0);
    CHECK(c.Ratio(5) == Controller::PixelRatio(5));

    // The medians never make it dearer than the pixels: 6x heavy all along (session 651's
    // 0004000000054000: 14.8 ms at 6x, 4.1 ms at 5x).
    Controller h;
    Run(h, at(14.8, 6), Controller::kDownAfter, 2);
    Run(h, at(3.0, 5), 30, 2);
    CHECK(h.CostRatio(5) == 0.0); // 6x has five seconds: not known
    CHECK(h.Ratio(5) == Controller::PixelRatio(5));
}

// AzaharFrame fixd: a failed level waits longer each time (no oscillation): kRetryWait, then
// kRetryGrowth times that, then the rest of the game.
TEST_CASE("Dynamic Resolution: a failed level waits longer each time", "[frame_xr][fixd]") {
    CHECK(Controller::kRetryWait == 60);
    CHECK(Controller::kFailWindow == 60);
    // 5x is over the line in this scene, 4x at 2.5 ms; the measured ratio is kept at 1.25 times
    // the pixels' (2.5 ms predicts 4.9 ms: room by the rule), so only the waits keep it from
    // bouncing.
    const auto at = [](double ms, int f) { return Second{1.0, 120, kPeriod, 60, 60, ms, true, f}; };
    Controller c;
    std::vector<int> ups_at;
    int t = 0;
    for (; t < 3000; t++) {
        const int f = 5 - c.Drop();
        const int before = c.Drop();
        c.Judge(at(f == 5 ? 9.0 : 2.5, f), 1);
        if (c.Drop() < before) {
            ups_at.push_back(t);
        }
    }
    REQUIRE(ups_at.size() == 3);
    // the waits between the tries grow: 60 s, then 180 s; after the third failure none
    const int gap1 = ups_at[1] - ups_at[0], gap2 = ups_at[2] - ups_at[1];
    CHECK(gap1 >= Controller::kRetryWait);
    CHECK(gap2 >= Controller::kRetryWait * Controller::kRetryGrowth);
    CHECK(gap2 > gap1 * 2);
    CHECK(c.Drop() == 1);
    CHECK(c.Blocked(0));
}

// AzaharFrame fixd: where a game starts: the level remembered for it, never above the ceiling nor
// under the floor.
TEST_CASE("Dynamic Resolution: the start from a remembered level", "[frame_xr][fixd]") {
    CHECK(StartDrop(6, 4, 2) == 2);
    CHECK(StartDrop(6, 5, 2) == 1);
    CHECK(StartDrop(6, 0, 2) == 0); // none remembered: the ceiling
    CHECK(StartDrop(6, 6, 2) == 0);
    CHECK(StartDrop(6, 7, 2) == 0); // remembered above today's ceiling
    CHECK(StartDrop(6, 3, 2) == 2); // under today's floor (a higher setting now): the floor
    CHECK(StartDrop(4, 3, 0) == 0); // outside the Full modes nothing comes off
    CHECK(StartDrop(0, 4, 0) == 0); // the renderer's factor not known yet
    Controller c;
    c.Start(2);
    CHECK(c.Drop() == 2);
    CHECK(c.LastStep() == 0);
    // its first seconds are not judged (the step's own hitch), and good ones wait a hold
    CHECK(Run(c, GpuBehind(), Controller::kSettle) == 2);
    CHECK(Run(c, Fine(), Controller::kHoldAfterDown + Controller::kUpAfter - 1) == 2);
    CHECK(c.Judge(Fine(), 3) == 1);
    c.Start(0);
    CHECK(c.Drop() == 0);
}

TEST_CASE("Dynamic Resolution: the remembered levels' file", "[frame_xr][fixd]") {
    const LevelList levels{{{0x0004000000030800ULL, false}, 4},
                           {{0x0004000000030800ULL, true}, 3},
                           {{0x0004000000125600ULL, false}, 5}};
    const std::string text = FormatStore(levels);
    CHECK(text == "0004000000030800 4\n0004000000030800 3 bfi\n0004000000125600 5\n");
    CHECK(ParseStore(text) == levels);
    // AzaharFrame kiuhs3a: the 60 FPS levels' lines
    const uint64_t kiu = 0x0004000000030200ULL;
    const LevelList four{{{kiu, 0}, 5}, {{kiu, kLevelBfi}, 4}, {{kiu, kLevelSixty}, 3},
                         {{kiu, kLevelBfi | kLevelSixty}, 2}};
    const std::string words = FormatStore(four);
    CHECK(words == "0004000000030200 5\n0004000000030200 4 bfi\n0004000000030200 3 60\n"
                   "0004000000030200 2 bfi60\n");
    CHECK(ParseStore(words) == four);
    CHECK(ParseStore("0004000000030200 3 6\n0004000000030200 3 600\n").empty());
    // lines this build cannot read are left out; the last line for a game wins
    const auto parsed = ParseStore("# a comment\n0004000000030800 4\nzz 3\n0004000000030800 5\n"
                                   "0000000000000000 4\n0004000000054000 0\n0004000000054000 99\n"
                                   "0004000000054000 4 extra\n000400000003080 4\n"
                                   "0004000000054000 4 bfi more\n\n");
    CHECK(parsed == LevelList{{{0x0004000000030800ULL, false}, 5}});
    CHECK(FormatStore({{{0, false}, 4}}).empty());
}

// AzaharFrame fixd: through the frame loop's side: a level stepped down to is remembered for the
// game, a Load (the game's screens off) starts there, not at the ceiling, and is no step up; the
// next boot (a new frame loop) reads it back.
TEST_CASE("Dynamic Resolution: the level remembered per game", "[frame_xr][fixd]") {
    namespace V = VideoCore::DynamicResolution;
    auto& setting = Settings::values.vr_dynamic_resolution;
    auto& factor = Settings::values.resolution_factor;
    const bool was = setting.GetValue();
    const auto was_factor = factor.GetValue();
    setting.SetValue(true);
    factor.SetValue(4);
    std::map<LevelKey, int> disk;
    int saves = 0;
    uint64_t title = 0x0004000000030800ULL;
    const auto store = [&] {
        LevelStore s;
        s.load = [&] { return LevelList(disk.begin(), disk.end()); };
        s.save = [&](LevelList levels) {
            disk = std::map<LevelKey, int>(levels.begin(), levels.end());
            saves++;
        };
        s.title = [&] { return title; };
        return s;
    };
    SetLevelStore(store());
    V::Apply(6); // a Full mode over 4x
    Install();
    const auto run = [](const Second& s, int n) {
        for (int i = 0; i < n; i++) {
            NoteSecond(s);
        }
    };
    Second off = Fine();
    off.live = false;
    run(GpuBehind(), Controller::kDownAfter);
    CHECK(Drop() == 1);
    CHECK(RememberedFactor(title) == 5); // stepped down to it: remembered at once
    CHECK(disk[{title, false}] == 5);
    run(GpuBehind(), Controller::kSettle + Controller::kDownAfter);
    CHECK(Drop() == 2);
    CHECK(disk[{title, false}] == 4);
    // A Load: the screens go off. It starts at 4x again, not at 6x.
    run(off, 3);
    CHECK(Drop() == 2);
    CHECK(V::Apply(6) == 4);
    run(Fine(), 1);
    CHECK(Drop() == 2);
    // Another game with nothing remembered starts at the ceiling.
    title = 0x0004000000054000ULL;
    run(off, 1);
    CHECK(Drop() == 0);
    // A level held kRememberAfter judged seconds is remembered too (6x here).
    run(Neutral(), kRememberAfter + 1);
    CHECK(RememberedFactor(title) == 6);
    Uninstall();

    // The next boot: a new frame loop reads the levels back, and a game already running when VR
    // starts goes to its level at the first second.
    title = 0x0004000000030800ULL;
    SetLevelStore(store());
    CHECK(RememberedFactor(title) == 4);
    Install();
    run(Neutral(), 1);
    CHECK(Drop() == 2);
    // A new Internal Resolution starts from the setting (the player's choice), not the level.
    Reset();
    CHECK(Drop() == 0);
    run(Neutral(), 1);
    CHECK(Drop() == 0);
    Uninstall();

    // Turned off in one game (6x), another game started meanwhile, turned on: the kept copy was
    // the other game's: this game's remembered level (4x).
    title = 0x0004000000054000ULL;
    Install();
    run(Neutral(), 1);
    REQUIRE(Drop() == 0);
    setting.SetValue(false);
    SetEnabled(false);
    run(off, 1);
    title = 0x0004000000030800ULL;
    run(off, 1);
    run(Fine(), 1);
    setting.SetValue(true);
    SetEnabled(true);
    run(Neutral(), 1);
    CHECK(Drop() == 2);
    Uninstall();

    // No title ID (homebrew): nothing remembered, nothing read.
    title = 0;
    const int saved_before = saves;
    Install();
    run(GpuBehind(), Controller::kDownAfter);
    CHECK(Drop() == 1);
    CHECK(saves == saved_before);
    Uninstall();

    SetLevelStore({}); // nothing for the other tests
    setting.SetValue(was);
    factor.SetValue(was_factor);
    V::g_base = 0;
}

// AzaharFrame bfidr: while Black Frame Insertion flashes in a Full mode, a picture late is lit
// again and doubles: the symptoms count as well as the GPU's line (BfiRules), the screen's ceiling
// (ScreenFactor) too; the floor stays the Internal Resolution setting.
namespace {

Second Bfi(double gpu_ms, uint32_t late = 0, uint32_t lit = 0, double end_ms = 1.0,
           double period = kPeriod) {
    Second s{1.0, static_cast<uint32_t>(1000.0 / period + 0.5), period, 60, 60, gpu_ms, true};
    s.bfi = true;
    s.bfi_asked = true;
    s.late_releases = late;
    s.late_lit = lit;
    s.end_frame_max_ms = end_ms;
    return s;
}

int Steps(Controller& c, const Second& s, int seconds, int max_drop = 2, int min_drop = 0) {
    int steps = 0;
    for (int i = 0; i < seconds; i++) {
        c.Judge(s, max_drop, min_drop);
        steps += c.LastStep() != 0 ? 1 : 0;
    }
    return steps;
}

} // namespace

TEST_CASE("Dynamic Resolution: Black Frame Insertion's symptoms window", "[frame_xr][bfidr]") {
    SymptomWindow w;
    // One late release a second is not "more than about one a second": 10 in 10 s is not a trend.
    for (int i = 0; i < BfiRules::kWindow; i++) {
        w.Add(Bfi(6.0, 1));
    }
    CHECK(w.LateReleases() == 10);
    CHECK_FALSE(w.Symptoms());
    w.Add(Bfi(6.0, 2)); // the oldest second leaves: 11 in the last 10 s
    CHECK(w.LateReleases() == 11);
    CHECK(w.Symptoms());
    // A burst of one second (the pacing's relock after the VR menu: 4-6) in a short window is no
    // trend either: the count is over the whole window, however many seconds are in.
    w.Clear();
    w.Add(Bfi(6.0, 6));
    w.Add(Bfi(6.0, 3));
    w.Add(Bfi(6.0, 0));
    CHECK_FALSE(w.Symptoms());
    // Late pictures lit again count the same way, on their own.
    w.Clear();
    for (int i = 0; i < 4; i++) {
        w.Add(Bfi(6.0, 0, 3));
    }
    CHECK(w.LateLit() == 12);
    CHECK(w.Symptoms());
    // Two seconds with an xrEndFrame over 1.44 periods (12 ms at 120 Hz); one is a single miss.
    w.Clear();
    w.Add(Bfi(6.0, 0, 0, 12.5));
    CHECK_FALSE(w.Symptoms());
    w.Add(Bfi(6.0, 0, 0, 11.5));
    CHECK_FALSE(w.Symptoms());
    w.Add(Bfi(6.0, 0, 0, 14.0));
    CHECK(w.SlowSeconds() == 2);
    CHECK(w.Symptoms());
    // At 90 Hz the line is 1.44 periods too (16 ms): 14 ms is no miss there.
    constexpr double k90 = 1000.0 / 90.0;
    w.Clear();
    for (int i = 0; i < 3; i++) {
        w.Add(Bfi(6.0, 0, 0, 14.0, k90));
    }
    CHECK(w.SlowSeconds() == 0);
    CHECK(SymptomWindow::Clean(Bfi(6.0, 1, 1, 14.0, k90)));
    CHECK_FALSE(SymptomWindow::Clean(Bfi(6.0, 1, 1, 14.0)));
    CHECK_FALSE(SymptomWindow::Clean(Bfi(6.0, 2)));
    CHECK_FALSE(SymptomWindow::Clean(Bfi(6.0, 0, 2)));
    CHECK(SymptomWindow::Clean(Bfi(6.0, 1, 1)));
    // Display frames under 118 of 120 (refreshes the loop never ended) are a miss too.
    Second short_second = Bfi(6.0);
    short_second.display_frames = 110;
    CHECK_FALSE(SymptomWindow::NoMiss(short_second));
    short_second.display_frames = 118;
    CHECK(SymptomWindow::NoMiss(short_second));
    Second short90 = Bfi(6.0, 0, 0, 1.0, k90);
    short90.display_frames = 87; // 88.5 is the line at 90 Hz
    CHECK_FALSE(SymptomWindow::NoMiss(short90));
    w.Clear();
    short_second.display_frames = 101; // report 85 at 8x drawn: 67-101 a second
    w.Add(short_second);
    w.Add(short_second);
    CHECK(w.Symptoms());
}

// AzaharFrame bfidr: report 85, the owner's headset session (OoT mode 2, Black Frame Insertion on
// quads, its rhythm perfect throughout): the owner saw doubling at 5x drawn in heavy rooms (GPU
// behind 6.6-8.6 ms, no late releases) and at 6x; "almost" at 4x drawn, with nothing in the log.
TEST_CASE("Dynamic Resolution: with Black Frame Insertion, report 85's seconds",
          "[frame_xr][bfidr]") {
    struct Row {
        double gpu;
        uint32_t late;
    };
    // 5x drawn (a 3x setting), the heavy rooms from t=377.
    const Row heavy[] = {{8.3, 7}, {8.1, 0}, {8.2, 0}, {6.6, 0}, {8.6, 1}};
    Controller c;
    int at = 0;
    for (const Row& r : heavy) {
        at++;
        if (c.Judge(Bfi(r.gpu, r.late), 3) == 1) {
            break;
        }
    }
    CHECK(c.Drop() == 1);
    CHECK(at == 3);
    // Without Black Frame Insertion the same seconds are no step (fixd: 5 over 7.5 ms in a row).
    Controller off;
    for (const Row& r : heavy) {
        Second s = Bfi(r.gpu, r.late);
        s.bfi = false;
        off.Judge(s, 3);
    }
    CHECK(off.Drop() == 0);
    // 4x drawn (a 2x setting), t=476-495: nothing to see, nothing done. The floor (the setting)
    // is not what holds it there: with the floor at 1x it would not step either.
    const double light[] = {5.3, 5.7, 4.7, 4.8, 4.6, 5.2, 5.6, 5.6, 5.0, 4.6,
                            5.0, 4.7, 4.8, 5.9, 5.4, 5.4, 5.6, 4.7, 4.9, 6.0};
    Controller l;
    for (int round = 0; round < 10; round++) {
        for (const double g : light) {
            l.Judge(Bfi(g, 0), 3);
        }
    }
    CHECK(l.Drop() == 0);
}

TEST_CASE("Dynamic Resolution: with Black Frame Insertion, down on the symptoms after 3 seconds",
          "[frame_xr][bfidr]") {
    CHECK(BfiRules::kDownAfter == 3);
    CHECK(Controller::kDownAfter == 5); // fixd's, for the GPU's line alone
    // MK7 at 5x drawn (report 76: GPU behind about 6 ms, under the 7.5 ms line), 3 late releases
    // a second: the window has more than 10 in its fourth second; 3 such seconds in a row.
    Controller c;
    CHECK_FALSE(Controller::Bad(Bfi(6.0, 3)));
    CHECK(Run(c, Bfi(6.0, 3), 5) == 0);
    CHECK(c.Judge(Bfi(6.0, 3), 2) == 1);
    CHECK(c.LastStep() == 1);
    CHECK(c.LastStepSymptoms());
    CHECK(c.StepWindow().LateReleases() == 18);
    // The same seconds without Black Frame Insertion: nothing (the GPU has room by fixd's line).
    Controller off;
    Second plain = Bfi(6.0, 3);
    plain.bfi = false;
    CHECK(Run(off, plain, 200) == 0);
    // Late pictures lit again, or the compositor's misses, the same.
    Controller lit;
    CHECK(Run(lit, Bfi(6.0, 0, 4), 5) == 1);
    Controller slow;
    CHECK(Run(slow, Bfi(6.0, 0, 0, 13.0), 4) == 1); // the 2nd second fills the window, 3 more
    // The stricter line alone (0.84 of the period, 7.0 ms at 120 Hz): 3 seconds too.
    Controller line;
    CHECK(Run(line, Bfi(7.2), 2) == 0);
    CHECK(line.Judge(Bfi(7.2), 2) == 1);
    CHECK(line.LastStepSymptoms());
    // Without Black Frame Insertion: fixd's line (7.5 ms) and 5 seconds.
    Second p72 = Bfi(7.2), p80 = Bfi(8.0);
    p72.bfi = p80.bfi = false;
    Controller plain_line;
    CHECK(Run(plain_line, p72, 100) == 0);
    CHECK(Run(plain_line, p80, 4) == 0);
    CHECK(plain_line.Judge(p80, 2) == 1);
    CHECK_FALSE(plain_line.LastStepSymptoms());
    // A second without symptoms ends the run; the window then has to show them again.
    Controller broken;
    Run(broken, Bfi(6.0, 6), 3); // 18 late in 3 s: 2 symptom seconds (the 2nd and 3rd)
    CHECK(broken.Drop() == 0);
    broken.Judge(Bfi(4.0, 0), 2); // the GPU under the busy line: not a symptom second
    CHECK(broken.Drop() == 0);
    CHECK(Run(broken, Bfi(6.0, 0), 2) == 0); // the window still has 18 late: 2 seconds
    CHECK(broken.Judge(Bfi(6.0, 0), 2) == 1); // the 3rd in a row
}

TEST_CASE("Dynamic Resolution: with Black Frame Insertion, not on a stalled emulation thread",
          "[frame_xr][bfidr]") {
    // Report 76's boot (t=13-16): 9-10 late releases a second with the GPU at 2-3 ms. A lower
    // resolution would not help: never.
    Controller boot;
    CHECK(Run(boot, Bfi(2.4, 10), 200) == 0);
    // Under the busy line (0.6 of the period, 5.0 ms at 120 Hz) the same.
    Controller under;
    CHECK(Run(under, Bfi(4.9, 4, 4, 20.0), 200) == 0);
    // Fast forward (report 76, t=365-371: 100-116 late a second at 5 ms): more game frames than
    // the 3DS draws, late by design.
    Second ff = Bfi(5.2, 110);
    ff.emu_frames = 110;
    Controller fast;
    CHECK(Run(fast, ff, 200) == 0);
    CHECK_FALSE(fast.SymptomBad(ff));
    // The pause after it (the menu) clears the window: its late seconds do not carry over.
    Controller paused;
    Run(paused, Bfi(6.0, 4), 3); // 12 late, 1 symptom second
    Second menu = Bfi(6.0);
    menu.emu_frames = 0;
    paused.Judge(menu, 2);
    CHECK(paused.Symptoms().Size() == 0);
    CHECK(Run(paused, Bfi(6.0, 1), 30) == 0);
}

// AzaharFrame bfidr: report 76's own seconds (azahar_log.txt, the per-second lines): GPU behind,
// late releases of the top screen, the slowest xrEndFrame.
TEST_CASE("Dynamic Resolution: with Black Frame Insertion, report 76's seconds",
          "[frame_xr][bfidr]") {
    struct Row {
        double gpu;
        uint32_t late;
        double end;
    };
    // OoT at 6x drawn, Render Margin 1.0 (6 % uneven seconds), back from the menu at t=542: the
    // pacing's relock, then one second over the stricter line: no step in these eight (earlier,
    // at t=517, three in a row over 7.0 ms do step: report 84's replay).
    const Row oot[] = {{6.9, 6, 0.1}, {6.9, 3, 0.2}, {6.2, 0, 0.2}, {7.5, 0, 0.3}, {6.6, 0, 0.3},
                       {6.8, 0, 0.2}, {6.3, 0, 0.1}, {6.5, 0, 0.2}};
    Controller steady;
    for (const Row& r : oot) {
        steady.Judge(Bfi(r.gpu, r.late, 0, r.end), 2);
    }
    CHECK(steady.Drop() == 0);
    // MK7 at 6x drawn from t=22.8 (the bad window: 5.3 late releases a second, compositor
    // misses): a step at the third (the stricter line alone steps there too; fixd's line alone
    // at the fifth).
    const Row mk7[] = {{7.9, 19, 14.7}, {11.2, 21, 0.2}, {11.6, 13, 15.9},
                       {13.0, 48, 0.1}, {10.6, 2, 0.2},  {10.9, 50, 12.6}};
    Controller bad;
    int at = 0;
    for (const Row& r : mk7) {
        at++;
        if (bad.Judge(Bfi(r.gpu, r.late, 0, r.end), 2) == 1) {
            break;
        }
    }
    CHECK(bad.Drop() == 1);
    CHECK(at == 3);
    CHECK(bad.LastStepSymptoms());
}

TEST_CASE("Dynamic Resolution: with Black Frame Insertion, up only well under the stricter line",
          "[frame_xr][bfidr]") {
    Controller c;
    // 0.75 x 7.0 ms at 120 Hz (5.25 ms) for the next factor, by the pixels' ratio here: 5x to
    // 6x is x1.44. 3.5 ms predicts 5.04 ms (room), 3.8 ms 5.47 ms (none with it, room without:
    // fixd's 5.6 ms).
    CHECK(c.Good(Bfi(3.5), 5));
    CHECK_FALSE(c.Good(Bfi(3.8), 5));
    Second plain = Bfi(3.8);
    plain.bfi = false;
    CHECK(c.Good(plain, 5));
    // A second with symptoms is never good.
    CHECK_FALSE(c.Good(Bfi(3.5, 2), 5));
    CHECK_FALSE(c.Good(Bfi(3.5, 0, 2), 5));
    CHECK_FALSE(c.Good(Bfi(3.5, 0, 0, 13.0), 5));
    // A fraction of the period: at 90 Hz the stricter line is 9.3 ms (up under 7.0 ms).
    constexpr double k90 = 1000.0 / 90.0;
    CHECK(c.Good(Bfi(4.8, 0, 0, 1.0, k90), 5));
    CHECK_FALSE(c.Good(Bfi(5.0, 0, 0, 1.0, k90), 5));
    // MK7 (report 72/76 medians): 5.1 ms at 4x predicts 8.0 ms at 5x by the pixels: it stays at
    // 4x; 6.05 at 5x stays at 5x.
    CHECK_FALSE(c.Good(Bfi(5.1), 4));
    CHECK_FALSE(c.Good(Bfi(6.05), 5));
}

TEST_CASE("Dynamic Resolution: with Black Frame Insertion, no oscillation", "[frame_xr][bfidr]") {
    // A heavy and a light stretch every 40 s. Heavy: 6x is far behind with late pictures, 5x
    // holds (6 ms, clean). Light: 5x at 3.4 ms predicts room for 6x, where 5.0 ms is fine until
    // the next heavy stretch. A failed step up waits 60 s, then 180 s, then not again.
    Controller c;
    int changes = 0, last_change = 0;
    for (int t = 0; t < 1800; t++) {
        const bool heavy = (t / 40) % 2 == 0;
        const int factor = 6 - c.Drop();
        const Second s = heavy ? (factor == 6 ? Bfi(10.5, 4, 1, 13.0) : Bfi(6.0, 0))
                               : (factor == 6 ? Bfi(5.0, 0) : Bfi(3.4, 0));
        c.Judge(s, 1);
        if (c.LastStep() != 0) {
            changes++;
            last_change = t;
        }
    }
    CHECK(changes <= 8);
    CHECK(last_change < 1200); // settled at 5x for good
    CHECK(c.Drop() == 1);
}

TEST_CASE("Dynamic Resolution: with Black Frame Insertion, the floor stays the setting",
          "[frame_xr][bfidr]") {
    namespace V = VideoCore::DynamicResolution;
    auto& setting = Settings::values.vr_dynamic_resolution;
    auto& factor = Settings::values.resolution_factor;
    const bool was = setting.GetValue();
    const auto was_factor = factor.GetValue();
    SetLevelStore({});
    for (const double hz : {90.0, 120.0}) {
        const double period = 1000.0 / hz;
        for (int ir = 2; ir <= 6; ir++) {
            INFO("refresh " << hz << " Hz, Internal Resolution " << ir << "x");
            factor.SetValue(ir);
            const int base = ir + 2; // a Full mode
            // Heavy: the GPU far behind, late pictures; never under the setting.
            setting.SetValue(true);
            V::Apply(base);
            Install();
            for (int i = 0; i < 300; i++) {
                NoteSecond(Bfi(0.95 * period, 5, 2, 1.6 * period, period));
            }
            CHECK(Drop() == 2);
            CHECK(V::Apply(base) == ir);
            Uninstall();
            // Symptoms with the GPU busy but under the line (0.7 of the period): two steps too.
            Install();
            for (int i = 0; i < 300; i++) {
                NoteSecond(Bfi(0.7 * period, 3, 0, 1.0, period));
            }
            CHECK(Drop() == 2);
            Uninstall();
            // Under the busy line (0.5 of the period, a stalled emulation thread): none.
            Install();
            for (int i = 0; i < 300; i++) {
                NoteSecond(Bfi(0.5 * period, 6, 3, 2.0 * period, period));
            }
            CHECK(Drop() == 0);
            Uninstall();
            // Dynamic Resolution off: Black Frame Insertion's rules do not turn it on.
            setting.SetValue(false);
            Install();
            for (int i = 0; i < 300; i++) {
                NoteSecond(Bfi(0.95 * period, 5, 2, 1.6 * period, period));
            }
            CHECK(Drop() == 0);
            CHECK(V::Apply(base) == base);
            Uninstall();
        }
    }
    setting.SetValue(was);
    factor.SetValue(was_factor);
    V::g_base = 0;
}

TEST_CASE("Dynamic Resolution: the screen's ceiling", "[frame_xr][bfidr]") {
    // A 1728 x 1728 eye image over a field of view of tan 2.4 both ways (about 100 degrees): 720
    // pixels per unit of tan. A 5:3 screen of tan 1.6 x 0.96 covers 1152 x 691 of them: 2.88x
    // the picture's at 1x on both axes, 3.6x with the oversampling: 3x is the most.
    ScreenCover c{1.6, 0.96, 2.4, 2.4, 1728, 1728};
    CHECK(ScreenFactor(c) == 3);
    // The axis that needs the most decides (a tall screen: the height).
    CHECK(ScreenFactor({1.6, 1.9, 2.4, 2.4, 1728, 1728}) == 7);
    CHECK(ScreenFactor({2.2, 0.96, 2.4, 2.4, 1728, 1728}) == 4);
    // Not known: none.
    CHECK(ScreenFactor({}) == 0);
    CHECK(ScreenFactor({1.6, 0.96, 0.0, 2.4, 1728, 1728}) == 0);
    CHECK(ScreenFactor({1.6, 0.96, 2.4, 2.4, 0, 1728}) == 0);
    // At least 1x, however small.
    CHECK(ScreenFactor({0.01, 0.006, 2.4, 2.4, 1728, 1728}) == 1);
    // Live from the sizes, never fitted: it only grows with the screen and the eye's pixels.
    int last = 0;
    for (double t = 0.2; t < 3.0; t += 0.05) {
        const int f = ScreenFactor({t, t * 0.6, 2.4, 2.4, 1728, 1728});
        CHECK(f >= last);
        last = f;
    }
    CHECK(ScreenFactor({1.6, 0.96, 2.4, 2.4, 2160, 2160}) >= ScreenFactor(c));

    // Held: a new value after 3 seconds in a row (a grip resize is one change, not many).
    CeilingHold h;
    CHECK(h.Next(4) == 0);
    CHECK(h.Next(4) == 0);
    CHECK(h.Next(4) == 4);
    CHECK(h.Next(5.3) == 4);
    CHECK(h.Next(6.3) == 4);
    CHECK(h.Next(6.3) == 4);
    CHECK(h.Next(6.3) == 6);
    // Higher only kCeilingMargin past a whole factor; lower at once (after the hold).
    CHECK(h.Next(7.1) == 6);
    CHECK(h.Next(7.1) == 6);
    CHECK(h.Next(7.1) == 6);
    CHECK(h.Next(5.9) == 6);
    CHECK(h.Next(5.9) == 6);
    CHECK(h.Next(5.9) == 5);
    CHECK(h.Next(0) == 5);
    CHECK(h.Next(0) == 5);
    CHECK(h.Next(0) == 0);
    // A value that wanders across a whole factor with the head (3.9 to 4.15): one change, not
    // one every few seconds.
    CeilingHold noisy;
    int changes = 0, was = 0;
    for (int t = 0; t < 600; t++) {
        const double v = 4.025 + 0.125 * std::sin(t * 0.7) + 0.05 * ((t * 7) % 3 - 1);
        const int now = noisy.Next(v);
        changes += now != was ? 1 : 0;
        was = now;
    }
    CHECK(changes <= 3);
    CHECK(ScreenCoverage({1.6, 0.96, 2.4, 2.4, 1728, 1728}) > 3.59);
    CHECK(ScreenCoverage({}) == 0.0);

    // The controller: the ceiling's moves are no step, and its level comes back when it lifts.
    Controller k;
    CHECK(k.Judge(Bfi(3.0), 2, 1) == 1);
    CHECK(k.LastStep() == 0);
    CHECK(k.OwnDrop() == 0);
    CHECK(k.Ceilinged());
    CHECK(Steps(k, Bfi(3.0), 60, 2, 1) == 0); // good seconds: no step up over the ceiling
    CHECK(k.Drop() == 1);
    CHECK(k.Judge(Bfi(3.0), 2, 0) == 0);
    CHECK(k.LastStep() == 0);
    // A step down under the ceiling is from the factor drawn.
    Controller d;
    d.Judge(Bfi(3.0), 2, 1);
    CHECK(Steps(d, Bfi(9.0), Controller::kSettle + Controller::kDownAfter, 2, 1) == 1);
    CHECK(d.OwnDrop() == 2);
    CHECK(d.Drop() == 2);
}

TEST_CASE("Dynamic Resolution: the screen's ceiling through the frame loop's side",
          "[frame_xr][bfidr]") {
    namespace V = VideoCore::DynamicResolution;
    auto& setting = Settings::values.vr_dynamic_resolution;
    auto& factor = Settings::values.resolution_factor;
    const bool was = setting.GetValue();
    const auto was_factor = factor.GetValue();
    setting.SetValue(true);
    factor.SetValue(4);
    std::map<LevelKey, int> disk;
    const uint64_t title = 0x0004000000030800ULL;
    LevelStore store;
    store.load = [&] { return LevelList(disk.begin(), disk.end()); };
    store.save = [&](LevelList levels) {
        disk = std::map<LevelKey, int>(levels.begin(), levels.end());
    };
    store.title = [&] { return title; };
    SetLevelStore(store);
    V::Apply(6); // a Full mode over 4x
    Install();
    Second s = Bfi(3.0);
    s.screen_factor = 5;
    for (int i = 0; i < CeilingHold::kCeilingSeconds - 1; i++) {
        NoteSecond(s);
    }
    CHECK(Drop() == 0);
    NoteSecond(s);
    CHECK(Drop() == 1);
    CHECK(V::Apply(6) == 5);
    // Held long: not remembered (the screen decided it, not the GPU).
    for (int i = 0; i < kRememberAfter + 10; i++) {
        NoteSecond(s);
    }
    CHECK(disk.empty());
    // Under the floor: the setting (4x) is the most it takes off.
    s.screen_factor = 2;
    for (int i = 0; i < CeilingHold::kCeilingSeconds; i++) {
        NoteSecond(s);
    }
    CHECK(V::Apply(6) == 4);
    // Black Frame Insertion off: the ceiling holds all the same (the owner, 2026-11-17: whenever
    // Dynamic Resolution runs).
    s.bfi = false;
    s.bfi_asked = false;
    for (int i = 0; i < CeilingHold::kCeilingSeconds + 2; i++) {
        NoteSecond(s);
    }
    CHECK(V::Apply(6) == 4);
    s.screen_factor = 5.5; // up: past the margin
    for (int i = 0; i < CeilingHold::kCeilingSeconds; i++) {
        NoteSecond(s);
    }
    CHECK(V::Apply(6) == 5);
    // Dynamic Resolution off: the setting's factor, no cap.
    setting.SetValue(false);
    NoteSecond(s);
    CHECK(V::Apply(6) == 6);
    Uninstall();
    SetLevelStore({});
    setting.SetValue(was);
    factor.SetValue(was_factor);
    V::g_base = 0;
}

// AzaharFrame bfidr: report 79's Quick Load at t=105 (4x drawn, Black Frame Insertion steady
// before and after): the screens off, then 6-7 s of late releases with the GPU at 6.8-8.0 ms while
// the rasterizer cache fills again. Its symptoms do not count for BfiRules::kAfterStart seconds.
TEST_CASE("Dynamic Resolution: with Black Frame Insertion, a Load's own burst",
          "[frame_xr][bfidr]") {
    struct Row {
        double gpu;
        uint32_t late;
    };
    const Row after_load[] = {{7.2, 4}, {7.4, 5}, {6.8, 2}, {8.0, 0}, {7.8, 7},
                              {7.9, 2}, {7.7, 1}, {6.6, 0}, {6.2, 0}, {6.0, 0}};
    Controller c;
    c.Start(0, true); // the screens back after the Load
    for (const Row& r : after_load) {
        c.Judge(Bfi(r.gpu, r.late), 2);
    }
    CHECK(c.Drop() == 0);
    // After the hold the same symptoms count again.
    for (const Row& r : after_load) {
        c.Judge(Bfi(r.gpu, r.late), 2);
    }
    CHECK(c.Drop() == 1);
    CHECK(c.LastStepSymptoms() == false); // LastStep is the last Judge's: none now
    // A fresh start holds the symptoms, not the GPU's line.
    Controller line;
    line.Start(0);
    CHECK(Run(line, Bfi(8.0), Controller::kDownAfter, 2) == 1);
}

// AzaharFrame bfidr: two remembered levels a game (the owner, 2026-11-17): a step taken for
// Black Frame Insertion is its own level, remembered at once; turning it off goes back to the
// level without it (here none: the full factor) at once, and turning it on again to its own.
TEST_CASE("Dynamic Resolution: a step for Black Frame Insertion is its own level",
          "[frame_xr][bfidr]") {
    namespace V = VideoCore::DynamicResolution;
    auto& setting = Settings::values.vr_dynamic_resolution;
    auto& factor = Settings::values.resolution_factor;
    const bool was = setting.GetValue();
    const auto was_factor = factor.GetValue();
    setting.SetValue(true);
    factor.SetValue(4);
    std::map<LevelKey, int> disk;
    uint64_t title = 0x0004000000030800ULL;
    LevelStore store;
    store.load = [&] { return LevelList(disk.begin(), disk.end()); };
    store.save = [&](LevelList levels) {
        disk = std::map<LevelKey, int>(levels.begin(), levels.end());
    };
    store.title = [&] { return title; };
    SetLevelStore(store);
    V::Apply(6); // a Full mode over 4x
    Install();
    const auto run = [](const Second& s, int n) {
        for (int i = 0; i < n; i++) {
            NoteSecond(s);
        }
    };
    // 7.2 ms with it flashing: under fixd's line (7.5 ms), over the stricter one (7.0 ms). Held
    // after the start, then three seconds.
    run(Bfi(7.2), BfiRules::kAfterStart + BfiRules::kDownAfter);
    CHECK(Drop() == 1);
    CHECK(disk[{title, true}] == 5);
    CHECK(disk.count({title, false}) == 0);
    // Turned off (the setting no longer asks for it): the full factor at the next second.
    Second off = Bfi(7.2);
    off.bfi = false;
    off.bfi_asked = false;
    run(off, 1);
    CHECK(Drop() == 0);
    CHECK(V::Apply(6) == 6);
    // The same load without it: fixd's rules, no step; held long, 6x is its level.
    run(off, kRememberAfter + 1);
    CHECK(Drop() == 0);
    CHECK(disk[{title, false}] == 6);
    CHECK(disk[{title, true}] == 5);
    // On again: its own level at once.
    run(Bfi(3.0), 1);
    CHECK(Drop() == 1);
    Uninstall();
    // The next start of the game: each mode's level.
    SetLevelStore(store);
    CHECK(RememberedFactor(title, true) == 5);
    CHECK(RememberedFactor(title, false) == 6);
    Install();
    run(off, 1);
    CHECK(Drop() == 0);
    run(Bfi(3.0), 1);
    CHECK(Drop() == 1);
    Uninstall();
    // A game with a level without it only: with it, from that level (a step for it only ever
    // goes lower).
    title = 0x0004000000054000ULL;
    disk[{title, false}] = 5;
    SetLevelStore(store);
    Install();
    run(Bfi(3.0), 1);
    CHECK(Drop() == 1);
    Uninstall();

    SetLevelStore({});
    setting.SetValue(was);
    factor.SetValue(was_factor);
    V::g_base = 0;
}

// AzaharFrame bfikit: Kid Icarus (30 pictures a second) with Black Frame Insertion asked for: it
// never flashes (held for a slow game), so its seconds are judged by the line without it; a level
// held that way is not the game's level with Black Frame Insertion (session 4 logged "6x
// remembered for this game with Black Frame Insertion (held 60 s)" at 141 s with nothing
// flashed). A level it held while flashing still is.
TEST_CASE("Dynamic Resolution: a hold with Black Frame Insertion asked for but not flashing",
          "[frame_xr][bfikit]") {
    namespace V = VideoCore::DynamicResolution;
    auto& setting = Settings::values.vr_dynamic_resolution;
    auto& factor = Settings::values.resolution_factor;
    const bool was = setting.GetValue();
    const auto was_factor = factor.GetValue();
    setting.SetValue(true);
    factor.SetValue(4);
    std::map<LevelKey, int> disk;
    const uint64_t title = 0x0004000000030200ULL;
    LevelStore store;
    store.load = [&] { return LevelList(disk.begin(), disk.end()); };
    store.save = [&](LevelList levels) {
        disk = std::map<LevelKey, int>(levels.begin(), levels.end());
    };
    store.title = [&] { return title; };
    SetLevelStore(store);
    V::Apply(6); // a Full mode over 4x
    Install();
    Second held = Bfi(3.0);
    held.bfi = false; // asked for, held for a slow game
    for (int i = 0; i < kRememberAfter + 20; i++) {
        NoteSecond(held);
    }
    CHECK(Drop() == 0);
    CHECK(disk.count({title, true}) == 0);
    CHECK(disk.count({title, false}) == 0);
    // Flashing now: the same level held kRememberAfter flashing seconds is remembered with it.
    const Second flashing = Bfi(3.0);
    for (int i = 0; i < kRememberAfter - 1; i++) {
        NoteSecond(flashing);
    }
    CHECK(disk.count({title, true}) == 0);
    // One second held for the slow game starts the run again.
    NoteSecond(held);
    for (int i = 0; i < kRememberAfter - 1; i++) {
        NoteSecond(flashing);
    }
    CHECK(disk.count({title, true}) == 0);
    NoteSecond(flashing);
    CHECK(disk.count({title, true}) == 1);
    CHECK(RememberedFactor(title, true) == 6);
    // Without Black Frame Insertion asked for, a hold is remembered as before.
    Uninstall();
    disk.clear();
    SetLevelStore(store);
    Install();
    Second plain = Bfi(3.0);
    plain.bfi = false;
    plain.bfi_asked = false;
    for (int i = 0; i < kRememberAfter + 1; i++) {
        NoteSecond(plain);
    }
    CHECK(RememberedFactor(title, false) == 6);
    Uninstall();
    SetLevelStore({});
    setting.SetValue(was);
    factor.SetValue(was_factor);
    V::g_base = 0;
}

// AzaharFrame kiuhs3a: Kid Icarus: Uprising at 60 FPS: down to kSixtyFloor under the setting,
// with levels of its own; everything else at the setting.
TEST_CASE("Dynamic Resolution: the floor at 60 FPS", "[frame_xr][kiuhs3a]") {
    CHECK(kSixtyFloor == 2);
    for (int setting = 2; setting <= 10; setting++) {
        for (int base = setting; base <= setting + 2; base++) {
            INFO("setting " << setting << "x, drawn at " << base << "x");
            CHECK(FloorFactor(base, setting) == setting); // 30 FPS, every other game
            CHECK(FloorFactor(base, setting, kFloorAtSetting, true) == 2);
            CHECK(base - MaxDrop(base, setting, kFloorAtSetting, true) == 2);
        }
    }
    // 1x: nothing to do, at either rate; Auto: as it is at 30.
    CHECK(MaxDrop(3, 1, kFloorAtSetting, true) == 0);
    CHECK(MaxDrop(6, 0, kFloorAtSetting, true) == MaxDrop(6, 0));
    // A setting of 2x: the same floor at both rates.
    CHECK(MaxDrop(4, 2, kFloorAtSetting, true) == MaxDrop(4, 2));
    CHECK(MaxDrop(2, 2, kFloorAtSetting, true) == 0);
    // Drawn under the floor (no setting does it): nothing comes off.
    CHECK(MaxDrop(1, 4, kFloorAtSetting, true) == 0);
}

TEST_CASE("Dynamic Resolution: 60 FPS on and off", "[frame_xr][kiuhs3a]") {
    namespace V = VideoCore::DynamicResolution;
    auto& setting = Settings::values.vr_dynamic_resolution;
    auto& factor = Settings::values.resolution_factor;
    const bool was = setting.GetValue();
    const auto was_factor = factor.GetValue();
    setting.SetValue(true);
    factor.SetValue(4);
    std::map<LevelKey, int> disk;
    const uint64_t title = 0x0004000000030200ULL;
    LevelStore store;
    store.load = [&] { return LevelList(disk.begin(), disk.end()); };
    store.save = [&](LevelList levels) {
        disk = std::map<LevelKey, int>(levels.begin(), levels.end());
    };
    store.title = [&] { return title; };
    const auto run = [](Second s, int n, bool sixty) {
        s.sixty_fps = sixty;
        for (int i = 0; i < n; i++) {
            NoteSecond(s);
        }
    };
    Second off = Fine();
    off.live = false;
    SetLevelStore(store);
    V::Apply(6); // a Full mode over 4x
    Install();

    // 30 FPS, the GPU far behind: the setting.
    run(GpuBehind(), 200, false);
    CHECK(V::Apply(6) == 4);
    CHECK(RememberedFactor(title) == 4);
    // The game started again at 60: from the level at 30, then down to 2x, its own level.
    run(off, 2, true);
    CHECK(V::Apply(6) == 4);
    run(GpuBehind(), 300, true);
    CHECK(V::Apply(6) == 2);
    CHECK(RememberedFactor(title, false, true) == 2);
    CHECK(RememberedFactor(title) == 4);
    // A Load at 60: 2x again.
    run(off, 2, true);
    CHECK(V::Apply(6) == 2);
    run(Neutral(), 1, true);
    CHECK(V::Apply(6) == 2);
    // Back at 30: its own level, never the one at 60.
    run(off, 2, false);
    CHECK(V::Apply(6) == 4);
    run(Neutral(), 1, false);
    CHECK(V::Apply(6) == 4);
    Uninstall();

    // Nothing remembered at 30: a run at 30 starts at the top whatever 60 remembers.
    disk = {{{title, kLevelSixty}, 2}, {{title, kLevelBfi | kLevelSixty}, 2}};
    SetLevelStore(store);
    Install();
    run(Neutral(), 1, false);
    CHECK(V::Apply(6) == 6);
    // Started while the screens were off with the rate not known yet: from the first second.
    run(off, 1, false);
    run(Neutral(), 1, true);
    CHECK(V::Apply(6) == 2);
    Uninstall();

    // Black Frame Insertion's level: the four are apart.
    disk = {{{title, 0}, 5}, {{title, kLevelSixty}, 3}};
    SetLevelStore(store);
    Install();
    run(Bfi(3.0), 1, true); // none of its own: the one at 60 without it
    CHECK(V::Apply(6) == 3);
    run(Bfi(0.95 * kPeriod, 5, 2, 1.6 * kPeriod), 300, true);
    CHECK(V::Apply(6) == 2);
    CHECK(RememberedFactor(title, true, true) == 2);
    CHECK(RememberedFactor(title, false, true) == 3);
    CHECK(RememberedFactor(title, true, false) == 0);
    CHECK(RememberedFactor(title, false, false) == 5);
    run(Neutral(), 1, true); // Black Frame Insertion off
    CHECK(V::Apply(6) == 3);
    run(Bfi(3.0), 1, false); // at 30 with it: the one at 30 without it
    CHECK(V::Apply(6) == 5);
    Uninstall();

    // Internal Resolution changed while it runs at 60: from the new one, down to 2x again.
    disk.clear();
    SetLevelStore(store);
    Install();
    run(GpuBehind(), 300, true);
    CHECK(V::Apply(6) == 2);
    factor.SetValue(3);
    Reset();
    V::Apply(5);
    run(Neutral(), 1, true);
    CHECK(V::Apply(5) == 5);
    run(GpuBehind(), 300, true);
    CHECK(V::Apply(5) == 2);
    // To 2x: the floor is the setting; to 1x: nothing to do.
    factor.SetValue(2);
    Reset();
    V::Apply(4);
    run(GpuBehind(), 300, true);
    CHECK(V::Apply(4) == 2);
    factor.SetValue(1);
    Reset();
    V::Apply(3);
    run(GpuBehind(), 300, true);
    CHECK(V::Apply(3) == 3);
    Uninstall();

    SetLevelStore({});
    setting.SetValue(was);
    factor.SetValue(was_factor);
    V::g_base = 0;
}

namespace {

// A standalone headset at 72 Hz (its logs): DQIX at 4x with Layer Depth 6 (10-20 frames a second,
// a few game frames timed), MK7's immersive mode at 4x (51-64 frames, every release late, the GPU
// timed short), a shader build's hitch (the headset's frames hold), and play that fits.
constexpr double kQuestPeriod = 1000.0 / 72.0;

Second Starved72() {
    Second s{1.0, 14, kQuestPeriod, 35, 3, 183.0, true};
    s.late_releases = 12;
    return s;
}
Second Pressed72() {
    Second s{1.0, 58, kQuestPeriod, 60, 30, 6.5, true};
    s.late_releases = 60;
    return s;
}
Second Hitch72() {
    Second s{1.0, 71, kQuestPeriod, 40, 35, 9.0, true};
    s.late_releases = 25;
    return s;
}
Second Fits72() {
    return {1.0, 72, kQuestPeriod, 60, 55, 7.6, true};
}
Second Paused72() {
    return {1.0, 72, kQuestPeriod, 0, 0, 0.0, true};
}

} // namespace

TEST_CASE("Dynamic Resolution: a standalone headset's starved and pressed seconds", "[frame_xr]") {
    CHECK(FastRules::Starved(Starved72()));
    CHECK_FALSE(Controller::Bad(Starved72())); // too few timed: the other products' rule is blind
    CHECK(FastRules::Pressed(Pressed72()));
    CHECK_FALSE(FastRules::Starved(Pressed72()));
    for (const Second& s : {Hitch72(), Fits72(), Paused72()}) {
        CHECK_FALSE(FastRules::Starved(s));
        CHECK_FALSE(FastRules::Pressed(s));
    }
    // The emulation thread late, the GPU with room: not the GPU's.
    Second cpu = Pressed72();
    cpu.gpu_ms = 3.0;
    CHECK_FALSE(FastRules::Pressed(cpu));
    // Fast forward: not judged by the headset's frames.
    Second fast = Starved72();
    fast.emu_frames = 120;
    CHECK_FALSE(FastRules::Starved(fast));

    CHECK(HalfFactor(6) == 3);
    CHECK(HalfFactor(4) == 2);
    CHECK(HalfFactor(3) == 2);
    CHECK(HalfFactor(1) == 1);
    CHECK(DepthStart(6) == 3);
    CHECK(DepthStart(4) == 2);
    CHECK(DepthStart(3) == 2);
    CHECK(DepthStart(2) == 2);
    CHECK(DepthStart(1) == 1);
}

TEST_CASE("Dynamic Resolution: fast steps, standalone headsets only", "[frame_xr]") {
    // Off (the Frame and PC): not one step, as before.
    Controller off;
    CHECK(Run(off, Starved72(), 60) == 0);
    CHECK(Run(off, Pressed72(), 60) == 0);

    Controller c{true};
    CHECK(c.Judge(Fits72(), 3) == 0);
    // Far behind: one second, from 4x to 2x.
    CHECK(c.Judge(Starved72(), 3) == 2);
    CHECK(c.LastStep() == 1);
    CHECK(c.LastStepFast() == Controller::Fast::Starved);
    CHECK(c.Judge(Fits72(), 3) == 2);
    CHECK(c.LastStepFast() == Controller::Fast::None);
    // 2x with the headset's frames starved still, after the settle: 1x, and no further.
    CHECK(Run(c, Starved72(), FastRules::kSettle) == 3);
    CHECK(Run(c, Starved72(), 20) == 3);

    // With nothing timed, two in a row.
    Second blind = Starved72();
    blind.gpu_frames = 0;
    blind.gpu_ms = 0.0;
    Controller b{true};
    CHECK(b.Judge(blind, 3) == 0);
    CHECK(b.Judge(Fits72(), 3) == 0);
    CHECK(Run(b, blind, 2) == 2);

    // 6x: half of it.
    Controller six{true};
    CHECK(six.Judge(Starved72(), 5) == 3);

    // The game's own frames done in time (Kid Icarus as its weapon is made): not its resolution's.
    Second stall{1.0, 18, kQuestPeriod, 60, 56, 0.7, true};
    stall.late_releases = 4;
    CHECK(FastRules::Starved(stall));
    CHECK(FastRules::Easy(stall));
    CHECK_FALSE(FastRules::Easy(Starved72()));
    Controller e{true};
    CHECK(Run(e, stall, 4) == 0);
    CHECK(e.Judge(Fits72(), 3) == 0);
    CHECK(Run(e, stall, FastRules::kStalledSeconds - 1) == 0);
    CHECK(e.Judge(stall, 3) == 2);
    // A 3DS game stops at 2x.
    CHECK(FloorDrop(4, 3, true) == 2);
    CHECK(FloorDrop(2, 1, true) == 0);
    CHECK(FloorDrop(1, 0, true) == 0);
    CHECK(FloorDrop(4, 3, false) == 3);

    // Pressed: three in a row for one step, a hitch among them none.
    Controller p{true};
    CHECK(Run(p, Pressed72(), 2) == 0);
    CHECK(p.Judge(Hitch72(), 3) == 0);
    CHECK(Run(p, Pressed72(), 2) == 0);
    CHECK(p.Judge(Pressed72(), 3) == 1);
    CHECK(p.LastStepFast() == Controller::Fast::Pressed);
    CHECK(p.Blocked(0));
    CHECK(Run(p, Hitch72(), 60) == 1);
    // The GPU's own line, sooner too.
    Controller g{true};
    Second line{1.0, 72, kQuestPeriod, 60, 50, 13.0, true};
    line.late_releases = 50;
    CHECK(Run(g, line, FastRules::kPressedSeconds) == 1);
    // A game waiting for the GPU itself, none late: the line's own count.
    Controller w{true};
    const Second reads{1.0, 72, kQuestPeriod, 14, 14, 44.0, true};
    CHECK(Run(w, reads, Controller::kDownAfter - 1) == 0);
    CHECK(w.Judge(reads, 3) == 1);
}

TEST_CASE("Dynamic Resolution: a 30 FPS game's picture has a picture's time, standalone headsets only",
          "[frame_xr]") {
    // Kid Icarus on a Quest 2 at 3x, 90 Hz (its log): 30 pictures a second, every one late for a
    // refresh, 14.1 ms of the GPU's on each.
    Second kiu{1.0, 90, 1000.0 / 90.0, 60, 31, 14.1, true};
    kiu.late_releases = 60;
    CHECK(std::abs(FastRules::BudgetMs(kiu) - 25.0) < 1e-6);
    Controller held{true};
    CHECK(Run(held, kiu, 60) == 0);
    // Every other product: the refresh, as before.
    Controller other;
    CHECK(Run(other, kiu, Controller::kDownAfter) == 1);
    // Too much for a picture's time too.
    Second heavy = kiu;
    heavy.gpu_ms = 23.0;
    Controller h{true};
    CHECK(Run(h, heavy, FastRules::kPressedSeconds) == 1);
    // The game slowed, the headset's frames missed, a 60 FPS game, Kid Icarus at 60: the refresh.
    Second slow = kiu;
    slow.emu_frames = 48;
    slow.gpu_frames = 24;
    Second missed = kiu;
    missed.display_frames = 80;
    Second sixty = kiu;
    sixty.gpu_frames = 55;
    Second patched = kiu;
    patched.sixty_fps = true;
    for (const Second& s : {slow, missed, sixty, patched}) {
        CHECK(FastRules::BudgetMs(s) == 0.0);
        Controller c{true};
        CHECK(Run(c, s, FastRules::kPressedSeconds) == 1);
    }
}

TEST_CASE("Dynamic Resolution: fast steps wait after a start and a pause", "[frame_xr]") {
    Controller c{true};
    c.Start(0);
    CHECK(Run(c, Starved72(), FastRules::kAfterStart) == 0);
    CHECK(c.Judge(Starved72(), 3) == 2);

    Controller m{true};
    CHECK(m.Judge(Paused72(), 3) == 0);
    CHECK(m.Judge(Starved72(), 3) == 0); // the menu just closed
    CHECK(m.Judge(Starved72(), 3) == 2);

    // So far behind that a second has no game frame: not a pause.
    Second none = Starved72();
    none.emu_frames = none.gpu_frames = 0;
    Second late = Starved72();
    late.gpu_ms = 0.0;
    Controller n{true};
    CHECK(n.Judge(late, 3) == 0);
    CHECK(n.Judge(none, 3) == 0);
    CHECK(n.Judge(late, 3) == 2);

    // A stopped game and a new setting keep the rules.
    Second stopped = Fits72();
    stopped.live = false;
    m.Judge(stopped, 3);
    CHECK(m.Drop() == 0);
    CHECK(Run(m, Starved72(), FastRules::kAfterStart + 1) == 2);
    m.Start(0, true);
    CHECK(Run(m, Starved72(), FastRules::kAfterStart + 1) == 2);

    // The level left waits: room straight after does not bounce it back.
    Second room = Fits72();
    room.gpu_ms = 1.0;
    Controller w{true};
    w.Judge(Starved72(), 3);
    REQUIRE(w.Drop() == 2);
    CHECK(Run(w, room, Controller::kRetryWait - 15) == 1); // 3x may be tried, 4x waits
    CHECK(Run(w, room, Controller::kRetryWait) == 0);
}

TEST_CASE("Dynamic Resolution: Layer Depth has its own level", "[frame_xr]") {
    namespace V = VideoCore::DynamicResolution;
    auto& setting = Settings::values.vr_dynamic_resolution;
    auto& factor = Settings::values.resolution_factor;
    const bool setting_before = setting.GetValue();
    const u32 factor_before = factor.GetValue();
    setting.SetValue(true);
    factor.SetValue(4);
    const uint64_t title = 0xD544514560BD0175ULL;
    std::map<LevelKey, int> disk;
    LevelStore store;
    store.load = [&] { return LevelList(disk.begin(), disk.end()); };
    store.save = [&](LevelList levels) {
        disk = std::map<LevelKey, int>(levels.begin(), levels.end());
    };
    store.title = [&] { return title; };
    const auto run = [](Second s, int n, bool depth) {
        s.depth = depth;
        for (int i = 0; i < n; i++) {
            NoteSecond(s);
        }
    };
    SetLevelStore(store);
    V::Apply(6);
    Install();
    run(Fine(), 2, false);
    CHECK(V::Apply(6) == 6);
    // On: half at once, but not under this product's floor (4x here, 1x on a standalone headset).
    run(Neutral(), 1, true);
    CHECK(V::Apply(6) == std::max(FloorFactor(6, 4), DepthStart(6)));
    // Off: the level without it, at once; what it held with it is its own.
    run(Neutral(), 1, false);
    CHECK(V::Apply(6) == 6);
    CHECK(RememberedFactor(title) == 0);
    Uninstall();

    // A level of its own is used as it is, over the first level's half.
    disk = {{{title, kLevelDepth}, 5}};
    SetLevelStore(store);
    Install();
    run(Neutral(), 1, true);
    CHECK(V::Apply(6) == 5);
    run(Neutral(), 1, false);
    CHECK(V::Apply(6) == 6);
    CHECK(RememberedFactor(title, false, false, true) == 5);
    Uninstall();

    const LevelList all{{{title, 0}, 4},
                        {{title, kLevelDepth}, 2},
                        {{title, kLevelDepth | kLevelBfi}, 3},
                        {{title, kLevelDepth | kLevelSixty}, 5},
                        {{title, kLevelDepth | kLevelBfi | kLevelSixty}, 6}};
    CHECK(ParseStore(FormatStore(all)) == all);
    // The levels with it from before JudgeByDsTime go; the others stay.
    const std::string old = "D544514560BD0175 4\nD544514560BD0175 1 3d\nD544514560BD0175 1 bfi3d\n"
                            "D544514560BD0175 3 603d\nD544514560BD0175 3 bfi603d\n"
                            "D544514560BD0175 5 bfi60\n";
    CHECK(ParseStore(old) ==
          LevelList{{{title, 0}, 4}, {{title, kLevelBfi | kLevelSixty}, 5}});

    SetLevelStore({});
    setting.SetValue(setting_before);
    factor.SetValue(factor_before);
}

// AzaharFrame frameblack: report 106's seconds (the owner's Frame, Kid Icarus at 60 FPS, Angel's
// Aim, 120 Hz, projection screens; Internal Resolution 4x: ceiling 6x, floor 2x at 60 FPS). Each
// row is one summary line: time, display frames, game frames (releases), timed game frames, GPU
// behind (ms), factor drawn, late releases, the pass's draws and refreshes shown again (GPU busy),
// the emulator's GPU time a game frame and the XR pass's a draw (both from the "GPU busy" part).
namespace {
struct Row106 {
    int t;
    uint32_t frames, game, timed;
    double behind;
    int factor;
    uint32_t late, draws, repeats;
    double emu, pass;
};
constexpr Row106 kRows106[] = {
    {46, 119, 1, 1, 0.9, 3, 0, 119, 1, 4.76, 0.68},  {47, 120, 61, 62, 2.6, 3, 2, 121, 0, 4.56, 0.99},
    {48, 121, 61, 60, 2.8, 3, 1, 120, 0, 4.52, 0.95}, {49, 121, 55, 56, 1.3, 3, 3, 121, 0, 5.39, 0.95},
    {50, 120, 60, 60, 1.6, 3, 0, 120, 0, 5.14, 0.97}, {51, 121, 58, 57, 2.2, 3, 2, 121, 0, 4.74, 0.99},
    {52, 120, 59, 60, 1.8, 3, 1, 109, 11, 5.33, 1.09}, {53, 121, 61, 60, 2.0, 3, 0, 121, 0, 5.18, 1.21},
    {54, 120, 60, 60, 0.8, 3, 0, 121, 0, 6.10, 1.25}, {55, 121, 60, 61, 1.4, 3, 0, 115, 6, 5.55, 1.17},
    {56, 120, 59, 59, 1.9, 3, 0, 118, 2, 5.06, 1.09}, {57, 120, 61, 60, 2.3, 3, 3, 112, 9, 4.90, 1.01},
    {58, 121, 60, 61, 1.5, 3, 0, 121, 0, 5.38, 0.97}, {59, 121, 61, 60, 1.4, 3, 0, 120, 1, 5.34, 0.97},
    {60, 121, 60, 60, 2.3, 3, 0, 121, 0, 4.94, 0.97}, {61, 120, 60, 60, 2.5, 3, 0, 121, 0, 4.74, 0.95},
    {62, 121, 60, 61, 1.2, 3, 0, 118, 3, 5.79, 1.02}, {63, 121, 61, 60, 1.3, 3, 0, 120, 0, 5.63, 1.02},
    {64, 120, 60, 60, 1.6, 3, 0, 118, 3, 5.34, 1.22},
    // 4x (stepped up at 65 s; 71-74 s the menu, no game frames)
    {66, 118, 59, 58, 2.1, 4, 4, 107, 12, 7.46, 1.03}, {67, 121, 60, 61, 1.3, 4, 0, 114, 7, 8.83, 0.99},
    {68, 121, 61, 60, 1.3, 4, 0, 118, 3, 8.47, 1.00}, {69, 121, 60, 60, 1.5, 4, 0, 117, 3, 8.35, 1.02},
    {70, 121, 27, 27, 1.9, 4, 0, 107, 14, 7.75, 0.86}, {71, 120, 0, 0, 0.0, 4, 0, 121, 0, 0.00, 0.71},
    {72, 120, 0, 0, 0.0, 4, 0, 120, 0, 0.00, 0.75}, {73, 121, 0, 0, 0.0, 4, 0, 121, 0, 0.00, 0.75},
    {74, 120, 0, 0, 0.0, 4, 0, 120, 0, 0.00, 0.73}, {75, 121, 7, 7, 1.2, 4, 0, 120, 0, 7.78, 0.82},
    {76, 121, 61, 62, 1.3, 4, 0, 100, 21, 7.95, 1.14}, {77, 119, 61, 60, 1.2, 4, 0, 119, 1, 8.31, 0.98},
    {78, 121, 60, 61, 1.9, 4, 0, 113, 8, 8.33, 1.02}, {79, 121, 60, 60, 1.9, 4, 0, 118, 2, 7.89, 1.01},
    {80, 121, 61, 60, 1.6, 4, 0, 113, 8, 7.87, 1.05}, {81, 121, 60, 60, 1.1, 4, 0, 121, 0, 7.95, 0.96},
    {82, 121, 60, 61, 1.1, 4, 0, 117, 3, 7.97, 1.04}, {83, 121, 61, 60, 2.1, 4, 0, 117, 4, 7.38, 1.00},
    // 5x (stepped up at 84 s)
    {85, 120, 56, 55, 1.8, 5, 1, 118, 2, 9.94, 1.02}, {86, 121, 57, 57, 1.7, 5, 0, 89, 32, 11.02, 1.14},
    {87, 121, 60, 60, 1.6, 5, 0, 119, 2, 9.72, 1.00}, {88, 120, 60, 60, 1.5, 5, 0, 120, 0, 9.46, 1.02},
    {89, 121, 60, 61, 1.3, 5, 0, 121, 0, 9.38, 1.11}, {90, 119, 61, 60, 1.1, 5, 0, 114, 5, 9.13, 1.27},
    {91, 121, 60, 60, 1.2, 5, 0, 117, 3, 9.52, 1.06}, {92, 121, 60, 61, 1.2, 5, 0, 118, 3, 9.72, 1.00},
    {93, 120, 60, 60, 1.5, 5, 0, 114, 7, 9.64, 1.02}, {94, 120, 60, 60, 2.2, 5, 0, 94, 27, 9.54, 1.11},
    {95, 121, 61, 60, 1.2, 5, 0, 113, 8, 9.62, 1.00}, {96, 120, 59, 59, 1.3, 5, 0, 120, 1, 9.93, 1.01},
};

enum class Xr106 { None, Repeats, All, Quads };

Second From106(const Row106& r, Xr106 xr) {
    Second s{1.0, r.frames, kPeriod, r.game, r.timed, r.behind, true};
    s.factor = r.factor;
    s.late_releases = r.late;
    s.sixty_fps = true;
    if (xr == Xr106::Repeats || xr == Xr106::All) {
        s.xr_draws = r.draws;
        s.xr_repeats = r.repeats;
    }
    if (xr == Xr106::All) {
        s.emu_gpu_ms = r.emu;
        s.xr_pass_ms = r.pass;
    }
    if (xr == Xr106::Quads) { // the screens as quads: no pass, the GPU timer on
        s.emu_gpu_ms = r.emu;
    }
    return s;
}

constexpr int kMax106 = MaxDrop(6, 4, kFloorAtSetting, true); // 6x down to 2x

// A controller at `factor` (6x the ceiling) past its settle, hold and the start's own seconds:
// seconds judged but neither good nor bad (nothing timed).
constexpr int kQuiet106 = Controller::kSettle + BfiRules::kAfterStart + 1;
Controller At106(int factor) {
    Controller c;
    c.Start(6 - factor);
    Second quiet{1.0, 120, kPeriod, 60, 0, 0.0, true};
    quiet.factor = factor;
    quiet.sixty_fps = true;
    for (int i = 0; i < kQuiet106; i++) {
        c.Judge(quiet, kMax106);
    }
    return c;
}

// Replays the rows from `t0` to `t1` at the controller's factor, up to its first step (the rows
// after were drawn at the old factor); the time of that step (0: none) and the drop after it.
std::pair<int, int> Replay106(Controller& c, int t0, int t1, Xr106 xr) {
    const int start = c.Drop();
    for (const Row106& r : kRows106) {
        if (r.t < t0 || r.t > t1) {
            continue;
        }
        if (c.Judge(From106(r, xr), kMax106) != start) {
            return {r.t, c.Drop()};
        }
    }
    return {0, c.Drop()};
}
} // namespace

TEST_CASE("Dynamic Resolution: report 106, why it climbed", "[frame_xr][frameblack]") {
    REQUIRE(kMax106 == 4);
    // The GPU behind alone (as before): 1-3 ms at 3x is room, so the 3x seconds step up to 4x.
    Controller c = At106(3);
    const auto [t, drop] = Replay106(c, 46, 64, Xr106::None);
    CHECK(t != 0);
    CHECK(drop == 2);
}

TEST_CASE("Dynamic Resolution: report 106, the XR side holds 3x", "[frame_xr][frameblack]") {
    for (const Xr106 xr : {Xr106::Repeats, Xr106::All}) {
        Controller c = At106(3);
        const auto [t, drop] = Replay106(c, 46, 64, xr);
        CHECK(t == 0); // neither up (refreshes shown again, the load at 4x) nor down to 2x
        CHECK(drop == 3);
    }
    // The 3x seconds' load predicted at 4x: over the line.
    const Second s = From106(kRows106[4], Xr106::All); // 50 s
    CHECK(XrRules::PredictLoad(s, 3) >= XrRules::kLoadLine * kPeriod);
    CHECK_FALSE(XrRules::Pressed(s));
}

TEST_CASE("Dynamic Resolution: report 106, 4x and 5x step down", "[frame_xr][frameblack]") {
    {
        Controller c = At106(4);
        const auto [t, drop] = Replay106(c, 66, 83, Xr106::All);
        CHECK(t == 68); // three pressed seconds: the load at 66, 67, 68 s
        CHECK(drop == 3);
    }
    {
        Controller c = At106(4); // the emulator's GPU time not measured (the default)
        const auto [t, drop] = Replay106(c, 66, 83, Xr106::Repeats);
        CHECK(t == 70); // 66, 67 and 70 s: 12, 7 and 14 refreshes shown again
        CHECK(drop == 3);
    }
    {
        Controller c = At106(5);
        const auto [t, drop] = Replay106(c, 85, 96, Xr106::All);
        CHECK(t == 87);
        CHECK(drop == 2);
    }
    {
        Controller c = At106(5);
        const auto [t, drop] = Replay106(c, 85, 96, Xr106::Repeats);
        CHECK(t == 95); // 93, 94 and 95 s (86 s is too far back by then)
        CHECK(drop == 2);
    }
    // The step says it was the XR side's.
    Controller c = At106(4);
    for (const Row106& r : kRows106) {
        if (r.t >= 66 && r.t <= 68) {
            c.Judge(From106(r, Xr106::All), kMax106);
        }
    }
    CHECK(c.LastStep() == 1);
    CHECK(c.LastStepXr());
}

TEST_CASE("Dynamic Resolution: the XR side's hysteresis", "[frame_xr][frameblack]") {
    Controller c = At106(4);
    Replay106(c, 66, 70, Xr106::Repeats);
    REQUIRE(c.Drop() == 3);
    // Clean seconds at 3x afterwards (nothing shown again, a light load): the level it left waits.
    Second clean{1.0, 120, kPeriod, 60, 60, 1.5, true};
    clean.factor = 3;
    clean.sixty_fps = true;
    clean.xr_draws = 120;
    clean.emu_gpu_ms = 3.0;
    clean.xr_pass_ms = 1.0;
    CHECK(XrRules::Room(clean, 3));
    int up = 0; // seconds until the step back up: after Controller::kRetryWait (60 s)
    for (int i = 1; i <= 400 && up == 0; i++) {
        if (c.Judge(clean, kMax106) == 2) {
            up = i;
        }
    }
    CHECK(up >= Controller::kRetryWait - 10);
    CHECK(up <= Controller::kRetryWait + Controller::kUpAfter + 5);
    // Pressed again at 4x within a minute of that step up (a failed step up): it waits
    // kRetryGrowth times as long.
    Run(c, clean, Controller::kSettle, kMax106); // the step's own settle
    for (const Row106& r : kRows106) {
        if (r.t >= 66 && r.t <= 70) {
            c.Judge(From106(r, Xr106::Repeats), kMax106);
        }
    }
    REQUIRE(c.Drop() == 3);
    CHECK(c.Blocked(2));
    CHECK(Run(c, clean, 40, kMax106) == 3);
    // Two or three refreshes shown again in a second: no step up from there.
    Second some = clean;
    some.xr_draws = 118;
    some.xr_repeats = 3;
    CHECK_FALSE(XrRules::Room(some, 3));
    some.xr_repeats = 2;
    some.xr_draws = 119;
    CHECK(XrRules::Room(some, 3));
    // Not pressed: under the share, or too few of the pass's refreshes to say.
    some.xr_repeats = 5;
    some.xr_draws = 116;
    CHECK_FALSE(XrRules::Pressed(some));
    some.xr_repeats = 7;
    some.xr_draws = 114;
    CHECK(XrRules::Pressed(some));
    some.xr_repeats = 6;
    some.xr_draws = 10;
    some.emu_gpu_ms = 0.0;
    CHECK_FALSE(XrRules::Pressed(some));
}

TEST_CASE("Dynamic Resolution: the XR side on every product", "[frame_xr][frameblack]") {
    // FastRules (standalone headsets) too: the same seconds step down there.
    Controller fast{true};
    fast.Start(2);
    Second quiet{1.0, 120, kPeriod, 60, 0, 0.0, true};
    quiet.factor = 4;
    quiet.sixty_fps = true;
    for (int i = 0; i < kQuiet106; i++) {
        fast.Judge(quiet, kMax106);
    }
    int t = 0;
    for (const Row106& r : kRows106) {
        if (r.t >= 66 && r.t <= 83 && fast.Judge(From106(r, Xr106::All), kMax106) != 2 && !t) {
            t = r.t;
        }
    }
    CHECK(t == 68);
    // Without the pass and nothing measured: nothing changes.
    Second none = From106(kRows106[30], Xr106::None);
    CHECK_FALSE(XrRules::Pressed(none));
    CHECK(XrRules::Room(none, 4));
}

TEST_CASE("Dynamic Resolution: report 106 as quads", "[frame_xr][frameblack]") {
    // The same seconds with the screens as quads (no pass) and the GPU timer on: the game frame's
    // GPU time against the refresh alone. Both products' controllers.
    for (const bool fast : {false, true}) {
        const auto at = [fast](int factor) {
            Controller c{fast};
            c.Start(6 - factor);
            Second quiet{1.0, 120, kPeriod, 60, 0, 0.0, true};
            quiet.factor = factor;
            quiet.sixty_fps = true;
            for (int i = 0; i < kQuiet106; i++) {
                c.Judge(quiet, kMax106);
            }
            return c;
        };
        Controller three = at(3);
        CHECK(Replay106(three, 46, 64, Xr106::Quads) == std::pair<int, int>{0, 3}); // holds 3x
        Controller four = at(4);
        // 66 is 7.46 ms alone (with the pass's 1.03 ms it was pressed): a second later.
        CHECK(Replay106(four, 66, 83, Xr106::Quads) == std::pair<int, int>{69, 3});
        CHECK(four.LastStepXr());
        Controller five = at(5);
        CHECK(Replay106(five, 85, 96, Xr106::Quads) == std::pair<int, int>{87, 2});
    }
    // The 3x seconds' load predicted at 4x: no step up as quads either.
    CHECK_FALSE(XrRules::Room(From106(kRows106[4], Xr106::Quads), 3));
    // Late releases alone (quads, no timer): left to FastRules and BfiRules.
    Second late = From106(kRows106[30], Xr106::None);
    late.late_releases = 40;
    CHECK_FALSE(XrRules::Pressed(late));
    // Too few game frames (a stall, a load): not judged by the load.
    Second few = From106(kRows106[30], Xr106::Quads);
    few.emu_frames = 10;
    CHECK_FALSE(XrRules::Pressed(few));
}

TEST_CASE("Dynamic Resolution: the XR side waits after a start", "[frame_xr][frameblack]") {
    // A Load's burst (the mock: 9, 14 and 13 of 120 shown again) right after the start: not judged.
    Controller c;
    c.Start(0);
    Second burst{1.0, 120, kPeriod, 60, 60, 1.5, true};
    burst.xr_draws = 107;
    burst.xr_repeats = 13;
    CHECK(Run(c, burst, BfiRules::kAfterStart, 3) == 0);
    // Past it, the same seconds step down.
    CHECK(Run(c, burst, XrRules::kDownSeconds, 3) == 1);
    CHECK(c.LastStepXr());
}

// AzaharFrame frameblack: the GPU busy timer on the standalone headsets runs while Dynamic
// Resolution is on (the owner), and on the Frame and PC too for a game that stays slow; there XrRules
// judges by it only with the switch. AZAHARFRAME_GPU_BUSY wins.
TEST_CASE("Dynamic Resolution: the GPU busy timer follows it", "[frame_xr][frameblack]") {
    namespace V = VideoCore::DynamicResolution;
    using S = V::GpuBusySwitch;
    CHECK(V::GpuBusySwitchFrom(nullptr) == S::Unset);
    CHECK(V::GpuBusySwitchFrom("1") == S::On);
    CHECK(V::GpuBusySwitchFrom("0") == S::Off);
    CHECK(V::GpuBusySwitchFrom("") == S::Off); // as before: anything but 1 is off
    CHECK(V::GpuBusySwitchFrom("10") == S::Off);
    // With Dynamic Resolution, unless the switch says otherwise.
    CHECK(V::GpuBusyRuns(S::Unset, true));
    CHECK_FALSE(V::GpuBusyRuns(S::Unset, false));
    CHECK_FALSE(V::GpuBusyRuns(S::Off, true));
    CHECK(V::GpuBusyRuns(S::On, false));
    // XrRules, standalone (with_dynamic): the same.
    CHECK(V::GpuBusyJudged(S::Unset, true, true));
    CHECK_FALSE(V::GpuBusyJudged(S::Unset, false, true));
    CHECK_FALSE(V::GpuBusyJudged(S::Off, true, true));
    CHECK(V::GpuBusyJudged(S::On, false, true));
    // XrRules on the Frame and PC: the switch only.
    CHECK_FALSE(V::GpuBusyJudged(S::Unset, true, false));
    CHECK(V::GpuBusyJudged(S::On, false, false));
    CHECK_FALSE(V::GpuBusyJudged(S::Off, true, false));
#ifdef AZAHARVR_QUEST
    CHECK(V::kGpuBusyWithDynamic);
#else
    CHECK_FALSE(V::kGpuBusyWithDynamic);
#endif
}

TEST_CASE("Dynamic Resolution: a DS game's failed step up from 1x is not tried again",
          "[frame_xr]") {
    // The XR Elite's log: 1x (drawn by the CPU) 1.8 ms behind, so 2x predicted at 7.2 ms by the
    // pixels; at 2x with Layer Depth every release late.
    const auto second = [](bool ds, int factor, bool fits) {
        Second s = fits ? Second{1.0, 72, kQuestPeriod, 60, 60, 1.8, true} : Pressed72();
        s.ds = ds;
        s.factor = factor;
        return s;
    };
    for (const bool ds : {false, true}) {
        Controller c{true};
        c.Start(1);
        int seconds = 0;
        while (c.Drop() == 1 && seconds < 60) {
            c.Judge(second(ds, 1, true), 1);
            seconds++;
        }
        REQUIRE(c.Drop() == 0); // up to 2x
        int down = 0;
        while (c.Drop() == 0 && down < 30) {
            c.Judge(second(ds, 2, false), 1);
            down++;
        }
        REQUIRE(c.Drop() == 1);
        CHECK(c.LastStepFast() == Controller::Fast::Pressed);
        // Another game tries it again after Controller::kRetryWait; a DS game not in the game,
        // nor after a Load.
        for (int i = 0; i < Controller::kRetryWait + 30; i++) {
            c.Judge(second(ds, 1, true), 1);
        }
        CHECK(c.Drop() == (ds ? 1 : 0));
        if (ds) {
            c.Start(1, true);
            CHECK(Run(c, second(ds, 1, true), Controller::kRetryWait + 30, 1) == 1);
            c.Start(1, false); // another game
            CHECK(Run(c, second(ds, 1, true), 40, 1) == 0);
        }
    }
}

TEST_CASE("Dynamic Resolution: a DS game over 1x is judged by its renderer's own time",
          "[frame_xr]") {
    // The XR Elite's log at 2x with Layer Depth: 90 display frames, 60 game frames, all of them
    // drawn aside, and 10.2 ms from the submit to the fence, the wait for an image included.
    const auto second = [](double real_ms, uint32_t display = 90, bool ds = true) {
        Second s{1.0, display, 1000.0 / 90.0, 60, 60, 10.2, true};
        s.late_releases = 60;
        s.ds = ds;
        s.depth = ds;
        s.factor = 2;
        if (real_ms > 0.0) {
            JudgeByDsTime(s, 60, 60, static_cast<uint64_t>(real_ms * 60e6));
        }
        return s;
    };
    const auto drop = [](const Second& s) {
        Controller c{true};
        c.Start(0);
        return Run(c, s, 30, 1);
    };
    CHECK(drop(second(0.0)) == 1);      // not timed: as it was
    CHECK(drop(second(6.0)) == 0);      // done in time: stays
    CHECK(drop(second(10.5)) == 1);     // the GPU is the limit
    CHECK(drop(second(6.0, 70)) == 1);  // the headset misses frames
    CHECK(drop(second(6.0, 90, false)) == 1); // another console: its own line

    Second s{1.0, 90, 1000.0 / 90.0, 60, 60, 10.2, true};
    s.ds = true;
    JudgeByDsTime(s, 0, 0, 0); // 1x: drawn by the CPU
    CHECK(s.gpu_ms == 10.2);
    JudgeByDsTime(s, 60, 10, 60'000'000); // too few timed
    CHECK(s.gpu_ms == 10.2);
    JudgeByDsTime(s, 60, 65, 360'000'000); // more than one a frame
    CHECK(s.gpu_frames == 60);
    CHECK(s.gpu_ms == 6.0);
}

TEST_CASE("Dynamic Resolution: DS frames left out unseen are judged as if shown", "[frame_xr]") {
    // AzaharVR (NdsDepth::SkipUnseen): the Quest 2's stuck seconds at 2x (18 display frames, 60
    // game frames, 7.5 ms of the DS renderer's GPU time each), with 40 of them left out: 20 shown,
    // all drawn aside, and the DS renderer's time down to 3.5 ms a frame (7.5 for the 20 drawn
    // whole, about 1.5 for the others).
    const auto stuck = [](uint32_t skipped, double gpu_ms_all) {
        Second s{1.0, 18, 1000.0 / 72.0, 60 - skipped, 60, 10.6, true};
        s.late_releases = 60 - skipped;
        s.ds = true;
        s.depth = true;
        s.factor = 2;
        JudgeByDsTime(s, 60, 60, static_cast<uint64_t>(gpu_ms_all * 60e6), skipped);
        CountSkipped(s, skipped);
        return s;
    };
    const Second without = stuck(0, 7.5);
    const Second with = stuck(40, 3.5);
    // the game's frames and the late ones as without leaving any out
    CHECK(with.emu_frames == without.emu_frames);
    CHECK(with.late_releases == without.late_releases);
    CHECK(with.gpu_frames == 60);
    // the GPU time is put on the 20 drawn whole: at least what they cost, never the lighter average
    CHECK(with.gpu_ms == 10.5);
    CHECK(with.gpu_ms >= without.gpu_ms);
    // FastRules see the same second (starved, pressed), and Good sees no room
    CHECK(FastRules::Starved(with) == FastRules::Starved(without));
    CHECK(FastRules::Pressed(with) == FastRules::Pressed(without));
    CHECK_FALSE(FastRules::Easy(with));
    CHECK(FastRules::BudgetMs(with) == FastRules::BudgetMs(without));
    // and step down as soon
    const auto drop = [](const Second& s) {
        Controller c{true};
        c.Start(0);
        return Run(c, s, 30, 1);
    };
    CHECK(drop(with) == drop(without));
    CHECK(drop(with) == 1);

    // none left out: as before
    Second plain{1.0, 72, 1000.0 / 72.0, 60, 60, 2.0, true};
    plain.ds = true;
    Second same = plain;
    JudgeByDsTime(plain, 60, 60, 360'000'000);
    JudgeByDsTime(same, 60, 60, 360'000'000, 0);
    CountSkipped(same, 0);
    CHECK(same.gpu_ms == plain.gpu_ms);
    CHECK(same.emu_frames == plain.emu_frames);
    CHECK(same.late_releases == plain.late_releases);
    // all of them left out (cannot be, kMostInRow): no division by none
    Second all = plain;
    JudgeByDsTime(all, 60, 60, 360'000'000, 60);
    CHECK(all.gpu_ms == 360.0);
}

// A game that stays slow (SlowRules). Seconds from Frame logs, all at 120 Hz with the GPU behind
// mostly under the line: display frames, game frames, GPU behind (ms), GPU busy (ms a refresh).
namespace {
struct SlowRow {
    uint32_t display, game;
    double behind, busy;
};
Second From(const SlowRow& r) {
    Second s{1.0, r.display, kPeriod, r.game, r.game, r.behind, true};
    s.gpu_load = r.busy * r.display / 1000.0;
    return s;
}
constexpr SlowRow kSlowGpu[][8] = {
    {{80, 36, 7.4, 8.9}, {77, 29, 6.8, 7.8}, {83, 32, 6.0, 7.6}, {88, 35, 5.6, 7.7},
     {89, 32, 7.0, 7.9}, {82, 35, 7.1, 8.4}, {87, 34, 6.0, 7.6}, {88, 34, 7.1, 7.7}},
    {{120, 54, 7.8, 6.8}, {120, 51, 5.9, 7.9}, {121, 54, 6.1, 7.9}, {121, 53, 5.7, 7.8},
     {121, 56, 5.4, 7.8}, {120, 55, 5.3, 7.9}, {120, 54, 5.4, 7.9}, {120, 54, 5.5, 7.9}},
    {{97, 40, 6.3, 9.7}, {97, 35, 6.1, 9.4}, {94, 36, 7.5, 9.9}, {100, 35, 6.5, 9.5},
     {101, 40, 6.9, 9.4}, {116, 51, 7.5, 7.3}, {113, 42, 6.7, 8.4}, {99, 38, 6.9, 9.7}},
};
constexpr SlowRow kSlowIdle[][8] = { // as slow, with the GPU idle
    {{94, 40, 7.1, 2.9}, {91, 36, 4.3, 3.5}, {90, 41, 5.4, 3.2}, {91, 37, 4.7, 3.5},
     {94, 38, 4.8, 3.2}, {92, 40, 5.0, 3.2}, {87, 37, 4.0, 3.4}, {87, 32, 4.9, 3.6}},
    {{108, 48, 1.2, 0.5}, {103, 48, 1.7, 0.6}, {110, 51, 1.2, 0.6}, {105, 46, 0.7, 0.6},
     {109, 50, 1.3, 0.6}, {106, 52, 1.7, 0.6}, {104, 48, 2.0, 0.5}, {110, 51, 1.0, 0.5}},
};
Second Busy(uint32_t game, double load, double behind = 6.0) {
    Second s{1.0, 120, kPeriod, game, game, behind, true};
    s.gpu_load = load;
    return s;
}
} // namespace

TEST_CASE("Dynamic Resolution: a game that stays slow steps down", "[frame_xr][slow]") {
    for (const bool fast : {false, true}) {
        for (const auto& rows : kSlowGpu) {
            Controller c{fast};
            int at = 0, slow_step = 0;
            for (int i = 0; i < 8; i++) {
                if (c.Judge(From(rows[i]), 3) != 0) {
                    at = i + 1;
                    slow_step = c.LastStepSlow();
                    break;
                }
            }
            CHECK(at >= SlowRules::kDownSeconds);
            CHECK(slow_step == 1);
            CHECK(c.Drop() == 1);
        }
    }
    // One step at a time, and never past the floor.
    Controller c;
    CHECK(Run(c, Busy(40, 0.8), SlowRules::kDownSeconds + Controller::kSettle, 1) == 1);
    CHECK(Run(c, Busy(40, 0.8), 60, 1) == 1);
}

TEST_CASE("Dynamic Resolution: a slow game with an idle GPU stays", "[frame_xr][slow]") {
    for (const auto& rows : kSlowIdle) {
        Controller c;
        for (int i = 0; i < 40; i++) {
            c.Judge(From(rows[i % 8]), 3);
        }
        CHECK(c.Drop() == 0);
    }
    Controller c;
    CHECK(Run(c, Busy(40, 0.0), 60) == 0); // the GPU's time not measured
}

TEST_CASE("Dynamic Resolution: only a game that is slow for long", "[frame_xr][slow]") {
    Controller c;
    CHECK(Run(c, Busy(60, 0.95), 60) == 0); // a busy GPU, the game at full speed
    // Half of the seconds: not consistent.
    for (int i = 0; i < 60; i++) {
        c.Judge(Busy(i % 2 ? 40 : 60, 0.8), 3);
    }
    CHECK(c.Drop() == 0);
    // A short dip, then full speed.
    CHECK(Run(c, Busy(60, 0.5), 10) == 0);
    CHECK(Run(c, Busy(35, 0.9), SlowRules::kDownSeconds - 1) == 0);
    CHECK(Run(c, Busy(60, 0.5), 20) == 0);
    // Loading: next to no game frames.
    CHECK(Run(c, Busy(5, 0.9), 30) == 0);
    // Emulation Speed at 50 %: 30 frames a second is its speed, 20 is slow.
    Second half = Busy(30, 0.8);
    half.speed = 0.5;
    CHECK(Run(c, half, 30) == 0);
    half.emu_frames = half.gpu_frames = 20;
    CHECK(Run(c, half, SlowRules::kDownSeconds) == 1);
    // A pause starts the count again, and so does a Load.
    Controller p;
    Run(p, Busy(40, 0.8), SlowRules::kDownSeconds - 1);
    p.Judge(Second{1.0, 120, kPeriod, 0, 0, 0.0, true}, 3);
    CHECK(Run(p, Busy(40, 0.8), SlowRules::kDownSeconds - 1) == 0);
    p.Start(0, true);
    CHECK(Run(p, Busy(40, 0.8), BfiRules::kAfterStart + SlowRules::kDownSeconds - 1) == 0);
    CHECK(Run(p, Busy(40, 0.8), 1) == 1);
}

TEST_CASE("Dynamic Resolution: back up from a slow level only with room", "[frame_xr][slow]") {
    Controller c;
    REQUIRE(Run(c, Busy(40, 0.8), SlowRules::kDownSeconds) == 1);
    // Full speed at the lower level with a small time behind, but the load says the level above
    // (4x over 3x: 1.78 times the pixels) would be slow again.
    CHECK(Run(c, Busy(60, 0.4, 2.0), 200) == 1);
    // A lighter scene.
    CHECK(Run(c, Busy(60, 0.2, 2.0), Controller::kUpAfter) == 0);
    // Slow again soon: a failed step up, so it waits.
    CHECK(Run(c, Busy(40, 0.8), Controller::kSettle + SlowRules::kDownSeconds) == 1);
    CHECK(c.Blocked(0));
}
