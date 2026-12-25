// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_xr/stall_watch.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>

#include <fmt/format.h>
#include "common/logging/backend.h"
#include "common/logging/log.h"
#include "common/stall_telemetry.h"
#include "common/thread.h"
#include "frame_xr/platform.h"

namespace FrameXr::StallWatch {

namespace {

constexpr auto kPoll = std::chrono::milliseconds(250);
constexpr int64_t kFlushAfterUs = 5'000'000; ///< lines flushed as written after a stall ends

std::atomic<bool> g_on{false};
std::atomic<bool> g_stop{false};
std::atomic<int64_t> g_beat_us{0}; ///< 0: not in a frame
std::atomic<const char*> g_phase{""};
std::atomic<const char*> g_state{"none yet"};
std::atomic<int64_t> g_qt_us{0};
std::thread g_thread;

int64_t NowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// "4.8 s ago", or `none` when it never happened.
std::string Ago(int64_t now_us, int64_t then_us, const char* none) {
    if (then_us <= 0) {
        return none;
    }
    return fmt::format("{:.1f} s ago", (now_us - then_us) / 1e6);
}

void Loop() {
    Common::SetCurrentThreadName("FrameXRStall");
    Tracker tracker;
    const char* stuck_phase = "";
    const int64_t poll_us = std::chrono::duration_cast<std::chrono::microseconds>(kPoll).count();
    while (!g_stop.load()) {
        std::this_thread::sleep_for(kPoll);
        const int64_t beat = g_beat_us.load(std::memory_order_acquire);
        const char* phase = g_phase.load(std::memory_order_relaxed);
        const int64_t now = NowUs();
        const Verdict v = tracker.Check(now, beat, poll_us);
        if (v.overslept_us > 0) {
            Common::Log::FlushEachLineUntil(now + kFlushAfterUs);
            LOG_WARNING(Frontend,
                        "xr: stall watch: its {} ms sleep took {:.0f} ms more (the whole process "
                        "stood still); the frame loop is {}",
                        poll_us / 1000, v.overslept_us / 1000.0,
                        beat != 0 ? fmt::format("in {} for {:.1f} s", phase, (now - beat) / 1e6)
                                  : std::string{"not in a frame"});
        }
        if (v.kind == Verdict::Kind::Stuck) {
            stuck_phase = phase;
            Common::Log::FlushEachLineUntil(INT64_MAX); // until it moves (below)
            const auto& t = Common::StallTelemetry::Get();
            const int64_t game_frame =
                std::max(t.emu_frame_end_steady_us.load(std::memory_order_relaxed),
                         t.alt_frame_end_steady_us.load(std::memory_order_relaxed));
            LOG_ERROR(Frontend,
                      "xr: stall watch: the frame loop's thread has been in {} for {:.1f} s "
                      "(session {}); the Qt thread last ticked {}, the last game frame ended {}",
                      phase, v.stuck_us / 1e6, g_state.load(std::memory_order_relaxed),
                      Ago(now, g_qt_us.load(std::memory_order_relaxed), "never"),
                      Ago(now, game_frame, "-"));
        } else if (v.kind == Verdict::Kind::Moving) {
            Common::Log::FlushEachLineUntil(now + kFlushAfterUs);
            LOG_WARNING(Frontend,
                        "xr: stall watch: the frame loop moves again after {:.1f} s in {} "
                        "(session {}); lines are flushed as written for 5 s",
                        v.stuck_us / 1e6, stuck_phase, g_state.load(std::memory_order_relaxed));
        }
    }
}

} // Anonymous namespace

void Start() {
    if (g_on.load()) {
        return;
    }
    const char* v = std::getenv("AZAHARFRAME_XR_STALL_WATCH");
    const bool asked = v && std::string{v} == "1";
    const bool refused = v && std::string{v} == "0";
    if (refused || !(Platform::kWindows || asked)) {
        return;
    }
    g_beat_us = 0;
    g_stop = false;
    g_thread = std::thread(Loop);
    g_on = true;
    LOG_INFO(Frontend,
             "xr: stall watch on{}: a frame loop phase of 2 s or more is logged with "
             "what the other threads did last",
             asked ? " (AZAHARFRAME_XR_STALL_WATCH=1)" : "");
}

void Stop() {
    if (!g_on.exchange(false)) {
        return;
    }
    g_stop = true;
    if (g_thread.joinable()) {
        g_thread.join();
    }
    Common::Log::FlushEachLineUntil(0); // a stall still reported when VR ended
}

void Beat(const char* phase) {
    if (!g_on.load(std::memory_order_relaxed)) {
        return;
    }
    g_phase.store(phase, std::memory_order_relaxed);
    g_beat_us.store(NowUs(), std::memory_order_release);
}

void Idle() {
    if (g_on.load(std::memory_order_relaxed)) {
        g_beat_us.store(0, std::memory_order_release);
    }
}

void NoteState(const char* state) {
    g_state.store(state, std::memory_order_relaxed);
}

void QtTick() {
    if (g_on.load(std::memory_order_relaxed)) {
        g_qt_us.store(NowUs(), std::memory_order_relaxed);
    }
}

} // namespace FrameXr::StallWatch
