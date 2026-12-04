// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <catch2/catch_test_macros.hpp>

#if defined(__linux__) && !defined(__ANDROID__)
#include <sched.h>
#include <unistd.h>
#endif

#include "common/cpu_affinity.h"

#if defined(__linux__) && !defined(__ANDROID__)
// AzaharVR cpuwide: a process started on one CPU (as SteamOS 0.5.11 starts apps on 0-4) gets every
// online CPU back, and says so for the log.
TEST_CASE("WidenAtStart gives back every online CPU", "[cpuwide]") {
    const long online = sysconf(_SC_NPROCESSORS_ONLN);
    if (online < 2) {
        SKIP("one CPU only");
    }
    cpu_set_t before;
    CPU_ZERO(&before);
    REQUIRE(sched_getaffinity(0, sizeof(before), &before) == 0);
    cpu_set_t one;
    CPU_ZERO(&one);
    CPU_SET(0, &one);
    REQUIRE(sched_setaffinity(0, sizeof(one), &one) == 0);

    Common::CpuAffinity::WidenAtStart();

    cpu_set_t now;
    CPU_ZERO(&now);
    REQUIRE(sched_getaffinity(0, sizeof(now), &now) == 0);
    CHECK(CPU_COUNT(&now) == online);
    CHECK(Common::CpuAffinity::StartNote().find("widened to all") != std::string::npos);
    sched_setaffinity(0, sizeof(before), &before);
}
#endif
