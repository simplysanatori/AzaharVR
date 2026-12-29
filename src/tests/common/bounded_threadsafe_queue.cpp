// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <catch2/catch_test_macros.hpp>
#include "common/bounded_threadsafe_queue.h"

namespace {
int g_made = 0;
int g_gone = 0;
struct Probe {
    explicit Probe(int v = 0) : value{v} {
        g_made++;
    }
    Probe(Probe&& other) noexcept : value{other.value} {
        g_made++;
    }
    Probe& operator=(Probe&& other) noexcept {
        value = other.value;
        return *this;
    }
    ~Probe() {
        g_gone++;
    }
    int value;
};
} // namespace

TEST_CASE("SPSCQueue: a slot used again frees what it held", "[common]") {
    {
        Common::SPSCQueue<Probe, 4> queue;
        for (int i = 0; i < 20; i++) {
            REQUIRE(queue.TryEmplace(i));
            Probe out;
            REQUIRE(queue.TryPop(out));
            CHECK(out.value == i);
        }
    }
    CHECK(g_made == g_gone);
}
