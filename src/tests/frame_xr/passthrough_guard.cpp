// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <filesystem>
#include <catch2/catch_test_macros.hpp>
#include "common/file_util.h"
#include "frame_xr/passthrough_guard.h"

namespace PG = FrameXr::PassthroughGuard;

TEST_CASE("Passthrough guard: a crash while it starts turns it off once", "[frame_xr][ptguard]") {
    const std::filesystem::path base =
        std::filesystem::temp_directory_path() / "azahar-ptguard-test";
    std::filesystem::remove_all(base);
    std::filesystem::create_directories(base);
    const std::string dir = base.string() + "/";

    CHECK_FALSE(PG::TakeLastRunCrashed(dir)); // never started

    PG::Started(dir); // started, then the run died
    CHECK(FileUtil::Exists(PG::MarkerPath(dir)));
    CHECK(PG::TakeLastRunCrashed(dir));
    CHECK_FALSE(PG::TakeLastRunCrashed(dir)); // only once

    PG::Started(dir); // started and ran a minute (or stopped)
    PG::Proven(dir);
    CHECK_FALSE(PG::TakeLastRunCrashed(dir));
    PG::Proven(dir); // nothing to remove: fine

    std::filesystem::remove_all(base);
}
