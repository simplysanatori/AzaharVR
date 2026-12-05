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

#include "common/diorama_layers.h"

TEST_CASE("3D Diorama: a far layer is filled where a nearer one covers it", "[diorama]") {
    using namespace Common::Diorama;
    constexpr uint32_t w = 32, h = 1, ground = 0xFF00A000u, roof = 0xFF0000C0u;
    std::vector<uint32_t> far(w, ground), near(w, 0);
    for (uint32_t x = 10; x < 30; ++x) {
        far[x] = 0;     // the game drew the roof there, not the ground
        near[x] = roof;
    }
    StackView v;
    v.width = w;
    v.height = h;
    v.count = 2;
    v.layers[0] = {.pixels = far.data(), .width = w, .height = h, .stride_pixels = w,
                   .depth_norm = 0.8f};
    v.layers[1] = {.pixels = near.data(), .width = w, .height = h, .stride_pixels = w,
                   .depth_norm = 0.2f};
    Mailbox buf;
    buf.Publish(v);
    OwnedStack out;
    REQUIRE(buf.Snapshot(out));
    // ground carried 12 pixels in from each side; deeper inside stays empty
    CHECK(out.layers[0].pixels[10] == ground);
    CHECK(out.layers[0].pixels[21] == ground);
    CHECK(out.layers[0].pixels[22] == ground); // 8 from the right edge (30)
    CHECK(out.layers[0].pixels[5] == ground);
    // the near layer is unchanged
    CHECK(out.layers[1].pixels[5] == 0u);
}
