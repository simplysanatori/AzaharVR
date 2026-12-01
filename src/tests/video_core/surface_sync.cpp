// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame eyeshaders: the switch AZAHARFRAME_SURFACE_SYNC and when a surface's barriers name
// its attachment stages (video_core/surface_sync.h).

#include <catch2/catch_test_macros.hpp>
#include "video_core/surface_sync.h"

namespace SS = VideoCore::SurfaceSync;

TEST_CASE("AZAHARFRAME_SURFACE_SYNC: on unless 0, or the ones listed", "[video_core]") {
    const SS::Flags all{};
    const SS::Flags none{false, false, false};
    REQUIRE(SS::Parse(nullptr) == all);
    REQUIRE(SS::Parse("") == all);
    REQUIRE(SS::Parse("1") == all);
    REQUIRE(SS::Parse("0") == none);
    REQUIRE(SS::Parse("first") == SS::Flags{true, false, false});
    REQUIRE(SS::Parse("init,copy") == SS::Flags{false, true, true});
    REQUIRE(SS::Parse("copy,,nonsense") == SS::Flags{false, false, true});
}

TEST_CASE("A new surface's barriers wait for its first render pass", "[video_core]") {
    // Before: only a surface that has been a framebuffer.
    REQUIRE(SS::AttachmentStages(true, true, false));
    REQUIRE_FALSE(SS::AttachmentStages(false, true, false));
    // first: any surface that can be one (Kid Icarus: Uprising's glow targets, new each frame).
    REQUIRE(SS::AttachmentStages(false, true, true));
    REQUIRE(SS::AttachmentStages(true, true, true));
    // A texture format that cannot be an attachment keeps its barriers.
    REQUIRE_FALSE(SS::AttachmentStages(false, false, true));
}
