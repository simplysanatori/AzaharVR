// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharVR timing, from Azahar RF (rfandango/azahar-rf) 1731280a4 and 85801af08.

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include "common/common_types.h"

namespace Core {

/**
 * How much of the New 3DS's 804 MHz a title that asked for it is given (Core::Timing).
 *
 * A title gets three times the instructions per VBlank at 804 MHz. One that uses them all whatever
 * it is given (a thread that never sleeps, as while Monster Hunter 4 Ultimate plays its opening
 * video) costs the host three times the work too, and where the host does not have that,
 * everything runs slow. Such a title is given what the host manages in real time instead, never
 * less than the Old 3DS's clock, and all of it again as soon as there is room.
 *
 * Pure C++ with no Timing or Settings dependencies, for the tests.
 */
class ClockGovernorPolicy {
public:
    struct Thresholds {
        /// Host work for one VBlank (us) that is a pause or a state load, not a measure.
        static constexpr s64 NOT_A_MEASURE_US = 250'000;
        /// VBlanks per measurement (a sixth of a second).
        static constexpr u32 STRETCH_VBLANKS = 10;
        /// Host load above which the clock is lowered.
        static constexpr double TOO_MUCH = 0.93;
        /// Host load aimed for.
        static constexpr double AIM = 0.85;
        /// Host load below which the clock may go up again.
        static constexpr double ROOM = 0.80;
        /// Share of its time the busiest emulated core must run code for the host's work to go
        /// with the clock.
        static constexpr double ALL_OF_IT = 0.9;
        /// Most the clock goes up by at once.
        static constexpr double STEP_UP = 1.1;
    };

    /// The clock for the next stretch. Not all of the host's work goes with the clock, so either
    /// way it ends up between TOO_MUCH and ROOM, where nothing is changed.
    [[nodiscard]] static double EvaluateStretch(double granted, double asked, double load,
                                                double busiest) noexcept {
        if (load > Thresholds::TOO_MUCH && busiest > Thresholds::ALL_OF_IT) {
            return std::clamp(granted * Thresholds::AIM / load, 1.0, asked);
        }
        if (load < Thresholds::ROOM && granted < asked) {
            return std::min(asked,
                            granted * std::min(Thresholds::STEP_UP,
                                               Thresholds::AIM / std::max(load, 0.01)));
        }
        return granted;
    }

    /// One VBlank: the emulated time it covers, how long the host worked for it (no waiting for the
    /// limiter or the headset) and the speed the emulation is held to (1: real time).
    /// `sample_core(core, ticks, idle_ticks)` gives a core's totals, read once a stretch.
    template <typename SampleCoreFn>
    [[nodiscard]] double StepVBlank(double granted, double asked, s64 emulated_us_in,
                                    s64 work_us_in, double speed_limit, std::size_t core_count,
                                    SampleCoreFn&& sample_core) noexcept {
        if (emulated_us_in <= 0 || work_us_in > Thresholds::NOT_A_MEASURE_US ||
            speed_limit <= 0.0) {
            Reset();
            return granted;
        }
        emulated_us += emulated_us_in;
        work_us += std::max<s64>(work_us_in, 0);
        if (++vblanks < Thresholds::STRETCH_VBLANKS) {
            return granted;
        }

        double busiest = 0.0;
        const std::size_t cores = std::min(core_count, ticks.size());
        for (std::size_t core = 0; core < cores; core++) {
            u64 t = 0;
            u64 idle = 0;
            sample_core(core, t, idle);
            const u64 passed = t - ticks[core];
            const u64 idled = idle - idle_ticks[core];
            if (has_baseline && passed > 0) {
                busiest = std::max(busiest, 1.0 - static_cast<double>(idled) / passed);
            }
            ticks[core] = t;
            idle_ticks[core] = idle;
        }

        const double load =
            static_cast<double>(work_us) * speed_limit / static_cast<double>(emulated_us);
        const bool measured = has_baseline;
        vblanks = 0;
        emulated_us = 0;
        work_us = 0;
        has_baseline = true;
        return measured ? EvaluateStretch(granted, asked, load, busiest) : granted;
    }

    void Reset() noexcept {
        *this = ClockGovernorPolicy{};
    }

private:
    u32 vblanks{};
    s64 emulated_us{};
    s64 work_us{};
    bool has_baseline{};
    std::array<u64, 4> ticks{};
    std::array<u64, 4> idle_ticks{};
};

} // namespace Core
