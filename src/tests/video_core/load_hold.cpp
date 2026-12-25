// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <catch2/catch_test_macros.hpp>
#include "video_core/load_hold.h"

using VideoCore::LoadHold;

namespace {
constexpr PAddr kLeft = 0x20000000, kRight = 0x20100000;
constexpr u32 kSize = 240 * 400 * 3;
void Run(LoadHold& h, u32 vblanks) {
    for (u32 i = 0; i < vblanks; ++i) {
        h.VBlank();
    }
}
} // namespace

TEST_CASE("A state load holds the top screen until both eyes are drawn again",
          "[video_core][load_hold]") {
    LoadHold h;
    CHECK_FALSE(h.Holds(kLeft, kRight)); // no load
    h.Loaded(true);
    CHECK(h.Holds(kLeft, kRight));
    h.Copied(kLeft, kSize); // drawn before the app's own part is back
    h.Copied(kRight, kSize);
    Run(h, LoadHold::kFrom);
    CHECK(h.Holds(kLeft, kRight));
    h.Copied(kLeft, kSize);
    CHECK(h.Holds(kLeft, kRight)); // one eye
    h.Copied(kRight, kSize);
    CHECK(h.Holds(kLeft + kSize, kRight)); // another buffer is shown
    CHECK_FALSE(h.Holds(kLeft, kRight));
    CHECK_FALSE(h.Holds(kLeft + kSize, kRight)); // once
    h.Loaded(true);                              // the next load
    CHECK(h.Holds(kLeft, kRight));
}

TEST_CASE("A state load's hold: one picture for both eyes, shown from some rows in",
          "[video_core][load_hold]") {
    LoadHold h;
    h.Loaded(true);
    Run(h, LoadHold::kFrom);
    h.Copied(kLeft - 16 * 240 * 3, kSize + 16 * 240 * 3);
    CHECK_FALSE(h.Holds(kLeft, 0));
}

TEST_CASE("A state load's hold ends by itself, and can be off", "[video_core][load_hold]") {
    LoadHold h;
    h.Loaded(true);
    Run(h, LoadHold::kMost);
    CHECK(h.Holds(kLeft, kRight));
    h.VBlank();
    CHECK_FALSE(h.Holds(kLeft, kRight));
    h.Loaded(false);
    CHECK_FALSE(h.Holds(kLeft, kRight));
}
