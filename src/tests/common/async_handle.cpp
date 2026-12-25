// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <atomic>
#include <thread>
#include <vector>
#include <catch2/catch_test_macros.hpp>
#include "common/async_handle.h"
#include "common/thread_worker.h"

using Common::AsyncHandle;

TEST_CASE("AsyncHandle: a build that is needed now does not wait for the queue",
          "[common][async_handle]") {
    AsyncHandle gate; // holds the only worker, as other draws' builds do
    AsyncHandle needed;
    std::atomic_int runs{0};
    std::thread::id made_on{};
    Common::ThreadWorker worker{1, "test worker"};

    worker.QueueWork([&gate] { gate.WaitDone(); });
    needed.SetWork([&] {
        ++runs;
        made_on = std::this_thread::get_id();
        needed.MarkDone();
    });
    worker.QueueWork([&needed] { needed.RunWork(); });

    needed.FinishNow(); // the worker is still held
    CHECK(needed.IsDone());
    CHECK(made_on == std::this_thread::get_id());

    gate.MarkDone();
    worker.WaitForRequests();
    CHECK(runs == 1); // its turn in the queue came to nothing
}

TEST_CASE("AsyncHandle: a build a worker has begun is waited for", "[common][async_handle]") {
    AsyncHandle begun;
    AsyncHandle go_on;
    AsyncHandle handle;
    std::atomic_int runs{0};
    Common::ThreadWorker worker{1, "test worker"};

    handle.SetWork([&] {
        begun.MarkDone();
        go_on.WaitDone();
        ++runs;
        handle.MarkDone();
    });
    worker.QueueWork([&handle] { handle.RunWork(); });
    begun.WaitDone();
    CHECK_FALSE(handle.RunWork());
    CHECK_FALSE(handle.IsDone());

    go_on.MarkDone();
    handle.FinishNow();
    CHECK(handle.IsDone());
    CHECK(runs == 1);
}

TEST_CASE("AsyncHandle: the work runs once, whoever comes", "[common][async_handle]") {
    for (int round = 0; round < 200; ++round) {
        AsyncHandle handle;
        std::atomic_int runs{0};
        handle.SetWork([&] {
            ++runs;
            handle.MarkDone();
        });
        std::vector<std::thread> threads;
        for (int i = 0; i < 4; ++i) {
            threads.emplace_back([&handle] { handle.FinishNow(); });
        }
        for (auto& t : threads) {
            t.join();
        }
        REQUIRE(runs == 1);
    }

    AsyncHandle loaded; // from the disk cache: made without work
    CHECK_FALSE(loaded.RunWork());
    loaded.MarkDone();
    loaded.FinishNow();
    CHECK(loaded.IsDone());
}
