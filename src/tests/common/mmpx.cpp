// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#include <catch2/catch_test_macros.hpp>
#include "common/mmpx.h"

TEST_CASE("MMPX 2x: flat areas stay, a diagonal is smoothed", "[diorama][mmpx]") {
    constexpr uint32_t k = 0xFF0000FFu, w = 0x00000000u;
    // one solid colour: every pixel copied 2x2
    std::vector<uint32_t> solid(16, k), out;
    Common::Mmpx2x(solid.data(), 4, 4, out);
    REQUIRE(out.size() == 64);
    for (const uint32_t c : out) {
        CHECK(c == k);
    }
    // a staircase (lower-left triangle opaque): the step corners get filled in
    std::vector<uint32_t> stairs(64, w);
    for (uint32_t y = 0; y < 8; ++y) {
        for (uint32_t x = 0; x <= y; ++x) {
            stairs[y * 8 + x] = k;
        }
    }
    Common::Mmpx2x(stairs.data(), 8, 8, out);
    REQUIRE(out.size() == 256);
    // inside stays opaque, far outside transparent
    CHECK(out[15 * 16 + 0] == k);
    CHECK(out[0 * 16 + 15] == w);
    // not a plain nearest copy: some 2x2 block on the edge differs within itself
    bool smoothed = false;
    for (uint32_t y = 0; y < 8 && !smoothed; ++y) {
        for (uint32_t x = 0; x < 8; ++x) {
            const uint32_t* b = &out[y * 2 * 16 + x * 2];
            if (b[0] != b[1] || b[0] != b[16] || b[0] != b[17]) {
                smoothed = true;
                break;
            }
        }
    }
    CHECK(smoothed);
}
