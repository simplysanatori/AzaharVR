// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <catch2/catch_test_macros.hpp>
#include "video_core/renderer_vulkan/vk_foveation.h"

namespace Fov = VideoCore::Foveation;

TEST_CASE("Foveation: a Low with Medium's rings gets its own, nothing else changes", "[video_core]") {
    const auto low = Fov::LowRings(1, 40, 70, 2, 4);
    REQUIRE(low);
    CHECK((low->inner_pct == 55 && low->middle_pct == 85));
    CHECK((low->middle_rate == 1 && low->outer_rate == 2));
    for (const std::uint32_t level : {0u, 2u, 3u}) {
        CHECK_FALSE(Fov::LowRings(level, 40, 70, 2, 4));
    }
    CHECK_FALSE(Fov::LowRings(1, 55, 85, 1, 2));
    CHECK_FALSE(Fov::LowRings(1, 41, 70, 2, 4)); // set by hand
}
