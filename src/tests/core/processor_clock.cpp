// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

// AzaharVR timing. The first half of the governor's cases is after Azahar RF's
// (rfandango/azahar-rf), src/tests/core/core_timing.cpp.

#include <chrono>
#include <sstream>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "common/archives.h"
#include "core/core_timing.h"
#include "core/heuristics/clock_governor_policy.h"

using Core::ClockGovernorPolicy;
using std::chrono::microseconds;

namespace {
constexpr s64 kVBlankUs = 16743;

/// The ticks `n` calls of AddTicks(`each`) count.
s64 Counted(Core::Timing& timing, int n, u64 each) {
    auto timer = timing.GetTimer(0);
    timer->SetNextSlice();
    const s64 before = timer->GetDowncount();
    for (int i = 0; i < n; i++) {
        timer->AddTicks(each);
    }
    const s64 counted = before - timer->GetDowncount();
    timer->Advance();
    return counted;
}
} // namespace

TEST_CASE("Processor clock: the fraction of a tick is carried at 804 MHz", "[core]") {
    Core::Timing timing(1, 100, 0);

    // The Old 3DS's clock: as always
    CHECK(Counted(timing, 300, 1) == 300);

    // Three instructions a tick, however few run at a time
    timing.SetProcessorClockMultiplier(3);
    CHECK(timing.GrantedProcessorClock() == 3.0);
    const s64 ones = Counted(timing, 3000, 1);
    CHECK(ones >= 999);
    CHECK(ones <= 1000);
    const s64 fives = Counted(timing, 3000, 5);
    CHECK(fives >= 4999);
    CHECK(fives <= 5001);

    // Back to the Old 3DS's clock, nothing is left over
    timing.SetProcessorClockMultiplier(1);
    CHECK(Counted(timing, 300, 1) == 300);

    // The CPU Clock Speed setting alone drops the fraction, as before
    timing.UpdateClockSpeed(400);
    CHECK(Counted(timing, 300, 1) == 0);
    CHECK(Counted(timing, 300, 4) == 300);

    // Both together
    timing.SetProcessorClockMultiplier(3);
    const s64 both = Counted(timing, 12000, 1);
    CHECK(both >= 999);
    CHECK(both <= 1001);
}

TEST_CASE("Processor clock: a loaded state keeps CPU Clock Speed", "[core]") {
    const Core::Timing saved(1, 400, 0);
    std::stringstream stream{std::ios_base::in | std::ios_base::out | std::ios_base::binary};
    {
        oarchive oa{stream};
        oa << saved;
    }
    Core::Timing loaded(1, 400, 0);
    {
        iarchive ia{stream};
        ia >> loaded;
    }
    CHECK(Counted(loaded, 300, 4) == 300);
}

TEST_CASE("Processor clock: what the governor makes of a stretch", "[core]") {
    // Too much work for the host, by a core that never sleeps
    CHECK(ClockGovernorPolicy::EvaluateStretch(3.0, 3.0, 1.7, 1.0) ==
          Catch::Approx(3.0 * 0.85 / 1.7));
    // Never under the Old 3DS's clock
    CHECK(ClockGovernorPolicy::EvaluateStretch(1.2, 3.0, 4.0, 1.0) == 1.0);
    // Too much work, but not the clock's doing: the cores sleep
    CHECK(ClockGovernorPolicy::EvaluateStretch(3.0, 3.0, 1.7, 0.5) == 3.0);
    // In between, nothing changes
    CHECK(ClockGovernorPolicy::EvaluateStretch(2.0, 3.0, 0.85, 1.0) == 2.0);
    // Room again: up, a tenth at a time, to all of it at most
    CHECK(ClockGovernorPolicy::EvaluateStretch(2.0, 3.0, 0.4, 1.0) == Catch::Approx(2.2));
    CHECK(ClockGovernorPolicy::EvaluateStretch(2.9, 3.0, 0.4, 1.0) == 3.0);
}

TEST_CASE("Processor clock: the governor follows the host", "[core]") {
    Core::Timing timing(2, 100, 0);
    timing.SetProcessorClockMultiplier(3);

    // Core 0 never sleeps; the host takes 0.45 of real time per 268 MHz
    const auto run = [&](int vblanks, double cost, bool reproducible = false) {
        for (int i = 0; i < vblanks; i++) {
            Counted(timing, 100, 100);
            const double work = cost * timing.GrantedProcessorClock() * kVBlankUs;
            timing.GovernProcessorClock(microseconds{kVBlankUs},
                                        microseconds{static_cast<s64>(work)}, 1.0, reproducible);
        }
    };
    run(200, 0.45);
    const double lowered = timing.GrantedProcessorClock();
    CHECK(lowered < 0.94 / 0.45);
    CHECK(lowered > 0.79 / 0.45);

    // An input movie is given all of it on every machine
    run(1, 0.45, true);
    CHECK(timing.GrantedProcessorClock() == 3.0);
    run(100, 0.45, true);
    CHECK(timing.GrantedProcessorClock() == 3.0);

    // Lowered again, then the host is quick enough: all of it again
    run(200, 0.45);
    CHECK(timing.GrantedProcessorClock() < 3.0);
    run(300, 0.1);
    CHECK(timing.GrantedProcessorClock() == 3.0);

    // A pause or a frame advance is no measure
    run(200, 0.45);
    const double before = timing.GrantedProcessorClock();
    timing.GovernProcessorClock(microseconds{0}, microseconds{0}, 1.0, false);
    timing.GovernProcessorClock(microseconds{kVBlankUs}, microseconds{2'000'000}, 1.0, false);
    CHECK(timing.GrantedProcessorClock() == before);

    // A title that didn't ask is left alone
    timing.SetProcessorClockMultiplier(1);
    run(100, 5.0);
    CHECK(timing.GrantedProcessorClock() == 1.0);
}

TEST_CASE("Processor clock: a core that sleeps keeps all of it", "[core]") {
    Core::Timing timing(1, 100, 0);
    timing.SetProcessorClockMultiplier(3);
    for (int i = 0; i < 200; i++) {
        auto timer = timing.GetTimer(0);
        timer->SetNextSlice();
        timer->AddTicks(300);
        timer->Idle();
        timer->Advance();
        timing.GovernProcessorClock(microseconds{kVBlankUs}, microseconds{2 * kVBlankUs}, 1.0,
                                    false);
    }
    CHECK(timing.GrantedProcessorClock() == 3.0);
}
