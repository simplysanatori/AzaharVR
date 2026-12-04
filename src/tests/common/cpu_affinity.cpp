// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <catch2/catch_test_macros.hpp>

#if defined(__linux__) && !defined(__ANDROID__)
#include <atomic>
#include <chrono>
#include <sched.h>
#include <sys/syscall.h>
#include <thread>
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
    CHECK(Common::CpuAffinity::Narrowed());
    sched_setaffinity(0, sizeof(before), &before);
}

// AzaharVR cpuwide: Apply moves every thread between all online CPUs and the start mask.
TEST_CASE("Apply switches between every CPU and the start mask", "[cpuwide]") {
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
    Common::CpuAffinity::WidenAtStart(); // records CPU 0 as the start mask

    const auto count_now = [] {
        cpu_set_t now;
        CPU_ZERO(&now);
        REQUIRE(sched_getaffinity(0, sizeof(now), &now) == 0);
        return CPU_COUNT(&now);
    };
    // A thread made before the change follows too.
    std::atomic<pid_t> worker_tid{0};
    std::atomic<bool> stop{false};
    std::thread worker([&] {
        worker_tid = static_cast<pid_t>(syscall(SYS_gettid));
        while (!stop) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });
    while (worker_tid == 0) {
        std::this_thread::yield();
    }
    const auto count_worker = [&] {
        cpu_set_t now;
        CPU_ZERO(&now);
        REQUIRE(sched_getaffinity(worker_tid, sizeof(now), &now) == 0);
        return CPU_COUNT(&now);
    };

    REQUIRE(Common::CpuAffinity::Narrowed());
    Common::CpuAffinity::Apply(false);
    CHECK(count_now() == 1);
    CHECK(count_worker() == 1);
    Common::CpuAffinity::Apply(true);
    CHECK(count_now() == online);
    CHECK(count_worker() == online);
    Common::CpuAffinity::Apply(false);
    CHECK(count_now() == 1);
    CHECK(count_worker() == 1);

    stop = true;
    worker.join();

    sched_setaffinity(0, sizeof(before), &before);
}
#endif
