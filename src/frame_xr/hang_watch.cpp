// Copyright Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#ifndef _WIN32
#include <unistd.h> // fdatasync
#endif

#include "common/logging/log.h"
#include "common/test_hooks.h"
#include "frame_xr/hang_watch.h"
#include "video_core/vr_dynamic_resolution.h"

namespace HangWatch {
namespace {

constexpr double kStallMs = 50.0;
constexpr unsigned kGuardFactor = 3;

std::mutex g_mutex;
std::FILE* g_file = nullptr;
bool g_guard = false;
bool g_guarded = false;
double g_wait_max = 0.0;
double g_end_max = 0.0;
double g_views_max = 0.0;

// steady_clock is CLOCK_MONOTONIC on Linux (the sampler's clock), and builds on Windows too.
double NowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

unsigned DrawnFactor() {
    namespace Dr = VideoCore::DynamicResolution;
    const unsigned base = Dr::g_base.load(std::memory_order_relaxed);
    const unsigned drop = Dr::g_drop.load(std::memory_order_relaxed);
    const unsigned cap = Dr::g_test_factor.load(std::memory_order_relaxed);
    const unsigned factor = base > drop ? base - drop : 1;
    return cap > 0 ? std::max(1u, std::min(factor, cap)) : factor;
}

// Under g_mutex. `sync`: on disk now (a stall may be the last thing before a freeze).
void Write(const char* line, bool sync) {
    std::fputs(line, g_file);
    std::fflush(g_file);
#ifndef _WIN32 // the Frame's freeze case; Windows only flushes
    if (sync) {
        fdatasync(fileno(g_file));
    }
#else
    (void)sync;
#endif
}

} // namespace

void Start() {
    std::scoped_lock lock{g_mutex};
    if (g_file) {
        return;
    }
    const char* path = Common::TestHookEnv("AZAHARFRAME_HANG_EVENTS");
    if (!path || !*path) {
        return;
    }
    g_file = std::fopen(path, "a");
    if (!g_file) {
        LOG_ERROR(Frontend, "hangwatch: cannot open {}", path);
        return;
    }
    const char* guard = Common::TestHookEnv("AZAHARFRAME_HANG_GUARD");
    g_guard = guard && guard[0] == '1';
    char line[128];
    std::snprintf(line, sizeof(line), "%.1f start guard=%d\n", NowMs(), g_guard ? 1 : 0);
    Write(line, true);
    LOG_INFO(Frontend, "hangwatch: events to {}, guard {}", path, g_guard ? "on" : "off");
}

void Call(const char* call, double ms) {
    if (!g_file) {
        return;
    }
    std::scoped_lock lock{g_mutex};
    double& max = call[2] == 'W' ? g_wait_max : call[2] == 'E' ? g_end_max : g_views_max;
    max = std::max(max, ms);
    if (ms < kStallMs) {
        return;
    }
    char line[128];
    std::snprintf(line, sizeof(line), "%.1f pre %s %.1f res=%u\n", NowMs(), call, ms,
                  DrawnFactor());
    Write(line, true);
    if (g_guard && !g_guarded) {
        g_guarded = true;
        VideoCore::DynamicResolution::g_test_factor.store(kGuardFactor, std::memory_order_relaxed);
        LOG_WARNING(Frontend, "hangwatch: {} took {:.0f} ms; the factor is capped at {}x", call, ms,
                    kGuardFactor);
        std::snprintf(line, sizeof(line), "%.1f guard %ux\n", NowMs(), kGuardFactor);
        Write(line, true);
    }
}

void Second() {
    if (!g_file) {
        return;
    }
    std::scoped_lock lock{g_mutex};
    char line[160];
    std::snprintf(line, sizeof(line), "%.1f sec res=%u wait=%.1f end=%.1f views=%.1f\n", NowMs(),
                  DrawnFactor(), g_wait_max, g_end_max, g_views_max);
    Write(line, false);
    g_wait_max = g_end_max = g_views_max = 0.0;
}

void Event(const char* what) {
    if (!g_file) {
        return;
    }
    std::scoped_lock lock{g_mutex};
    char line[128];
    std::snprintf(line, sizeof(line), "%.1f %s\n", NowMs(), what);
    Write(line, true);
}

} // namespace HangWatch
