// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "common/cpu_affinity.h"

#if defined(__linux__) && !defined(__ANDROID__)
#include <sched.h>
#include <unistd.h>
#endif

#include <fmt/format.h>

#include "common/frame_test_switches.h"

namespace Common::CpuAffinity {

namespace {
std::string g_note;
} // namespace

void WidenAtStart() {
#if defined(__linux__) && !defined(__ANDROID__)
    cpu_set_t now;
    CPU_ZERO(&now);
    if (sched_getaffinity(0, sizeof(now), &now) != 0) {
        return;
    }
    const long online = sysconf(_SC_NPROCESSORS_ONLN);
    if (online <= 0 || online > CPU_SETSIZE) {
        return;
    }
    const int allowed = CPU_COUNT(&now);
    if (allowed >= online) {
        return; // every CPU already
    }
    if (Common::FrameTestSwitches::Value("AZAHARFRAME_CPU_AFFINITY") == "keep") {
        g_note = fmt::format("cpu: the session allows {} of {} CPUs; kept "
                             "(AZAHARFRAME_CPU_AFFINITY=keep)",
                             allowed, online);
        return;
    }
    cpu_set_t all;
    CPU_ZERO(&all);
    for (long i = 0; i < online; i++) {
        CPU_SET(static_cast<int>(i), &all);
    }
    if (sched_setaffinity(0, sizeof(all), &all) == 0) {
        g_note = fmt::format("cpu: the session allowed {} of {} CPUs; widened to all {} "
                             "(AZAHARFRAME_CPU_AFFINITY=keep keeps them)",
                             allowed, online, online);
    } else {
        g_note = fmt::format("cpu: the session allows {} of {} CPUs; widening failed", allowed,
                             online);
    }
#endif
}

const std::string& StartNote() {
    return g_note;
}

} // namespace Common::CpuAffinity
