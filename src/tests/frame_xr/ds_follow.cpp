// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <catch2/catch_test_macros.hpp>
#include "common/ds_three_d_screen.h"
#include "frame_cores/nds_depth.h"
#include "frame_xr/input/ds_follow.h"
#include "frame_xr/input/screen_view.h"

// AzaharVR ds-follow3d: DS Primary Screen: 3D Screen
using Common::DsThreeD::Screen;
using Common::DsThreeD::ShowsThreeD;
using Common::DsThreeD::Watch;
using FrameXr::Input::DsFollow;
using FrameXr::Input::ScreenView;

namespace {

/// DISPCNT of engine A with the normal display mode and BG0 on as the 3D layer.
constexpr uint32_t kDispcnt3D = (1u << 16) | (1u << 8) | (1u << 3);

constexpr int kHold = Watch::kHoldFrames;

/// The whole chain as the app runs it: the core's watch each emulated frame, the XR side's follow
/// and the screens' focus (the XR side applies a wanted focus only where it differs).
struct Chain {
    Watch watch;
    DsFollow follow;
    ScreenView view;
    bool managed = false;
    bool three_d_mode = true;

    /// One frame: engine A shows 3D (or not) and is on the top screen (GPU::ScreenSwap) or not.
    void Frame(bool shows_3d, bool a_on_top) {
        const Screen screen = watch.Feed(shows_3d, a_on_top);
        const auto wanted = follow.Update(three_d_mode, screen);
        if (wanted && *wanted != view.bottom_focus()) {
            view.Follow(*wanted, managed);
        }
    }
    void Frames(int n, bool shows_3d, bool a_on_top) {
        for (int i = 0; i < n; ++i) {
            Frame(shows_3d, a_on_top);
        }
    }
    void ManualSwap() {
        view.Swap(managed);
    }
    bool PrimaryIsBottom() const {
        return view.bottom_focus();
    }
};

} // namespace

TEST_CASE("DS 3D screen: engine A shows 3D only with BG0 as the 3D layer, on, in layer mode",
          "[frame_xr][nds]") {
    CHECK(ShowsThreeD(kDispcnt3D, true, true));
    CHECK_FALSE(ShowsThreeD(kDispcnt3D, false, true)); // engine A off (POWCNT1 bit 1)
    CHECK_FALSE(ShowsThreeD(kDispcnt3D, true, false)); // 3D rendering off (POWCNT1 bit 2)
    CHECK_FALSE(ShowsThreeD(kDispcnt3D & ~(1u << 3), true, true)); // BG0 is a 2D layer
    CHECK_FALSE(ShowsThreeD(kDispcnt3D & ~(1u << 8), true, true)); // BG0 off
    CHECK_FALSE(ShowsThreeD((kDispcnt3D & ~(3u << 16)), true, true));            // display off
    CHECK_FALSE(ShowsThreeD((kDispcnt3D & ~(3u << 16)) | (2u << 16), true, true)); // VRAM display
    CHECK_FALSE(ShowsThreeD((kDispcnt3D & ~(3u << 16)) | (3u << 16), true, true)); // main memory
}

TEST_CASE("DS 3D screen: ScreenSwap true is the top screen, after the hold", "[frame_xr][nds]") {
    Watch top;
    for (int i = 1; i < kHold; ++i) {
        CHECK(top.Feed(true, true) == Screen::Unknown);
    }
    CHECK(top.Feed(true, true) == Screen::Top);

    Watch bottom;
    for (int i = 0; i < kHold; ++i) {
        bottom.Feed(true, false);
    }
    CHECK(bottom.Stable() == Screen::Bottom);
}

TEST_CASE("DS 3D screen: frames without 3D neither count nor break a run", "[frame_xr][nds]") {
    Watch w;
    // A game without 3D (a boot logo, a 2D game) never says a screen, whatever ScreenSwap is
    for (int i = 0; i < 100; ++i) {
        CHECK(w.Feed(false, i % 3 == 0) == Screen::Unknown);
    }
    for (int i = 0; i < kHold; ++i) {
        w.Feed(true, true);
    }
    REQUIRE(w.Stable() == Screen::Top);
    // A fade with 3D off on the other screen changes nothing
    for (int i = 0; i < 50; ++i) {
        CHECK(w.Feed(false, false) == Screen::Top);
    }
    // A move broken by frames without 3D still lands after kHold frames with it
    for (int i = 0; i < kHold - 1; ++i) {
        w.Feed(true, false);
        CHECK(w.Feed(false, true) == Screen::Top);
    }
    CHECK(w.Feed(true, false) == Screen::Bottom);
}

TEST_CASE("DS 3D screen: 3D on both screens (a swap every frame) never switches",
          "[frame_xr][nds]") {
    Watch fresh;
    for (int i = 0; i < 200; ++i) {
        CHECK(fresh.Feed(true, i % 2 == 0) == Screen::Unknown);
    }
    Watch held;
    for (int i = 0; i < kHold; ++i) {
        held.Feed(true, false);
    }
    for (int i = 0; i < 200; ++i) {
        CHECK(held.Feed(true, i % 2 == 0) == Screen::Bottom);
    }
    // A short flicker (fewer than kHold frames) is not a move
    Watch flicker;
    for (int i = 0; i < kHold; ++i) {
        flicker.Feed(true, true);
    }
    for (int i = 0; i < kHold - 1; ++i) {
        CHECK(flicker.Feed(true, false) == Screen::Top);
    }
    CHECK(flicker.Feed(true, true) == Screen::Top);
    for (int i = 0; i < kHold - 1; ++i) {
        CHECK(flicker.Feed(true, false) == Screen::Top); // the run began again
    }
}

TEST_CASE("DS follow: 3D Screen puts each new 3D screen in the Primary slot once",
          "[frame_xr][nds]") {
    DsFollow f;
    CHECK_FALSE(f.Update(true, Screen::Unknown).has_value());
    CHECK(f.Update(true, Screen::Bottom) == std::optional<bool>{true});
    CHECK_FALSE(f.Update(true, Screen::Bottom).has_value()); // no change: the player's swap stays
    CHECK(f.Update(true, Screen::Top) == std::optional<bool>{false});
    CHECK_FALSE(f.Update(true, Screen::Top).has_value());
}

TEST_CASE("DS follow: Top Screen does nothing; leaving 3D Screen puts the top screen back",
          "[frame_xr][nds]") {
    DsFollow f;
    CHECK_FALSE(f.Update(false, Screen::Bottom).has_value());
    CHECK(f.Update(true, Screen::Bottom) == std::optional<bool>{true});
    CHECK(f.Update(false, Screen::Bottom) == std::optional<bool>{false});
    CHECK_FALSE(f.Update(false, Screen::Bottom).has_value());
    // Back to 3D Screen: the 3D screen at once, though it did not move
    CHECK(f.Update(true, Screen::Bottom) == std::optional<bool>{true});
    f.Reset(); // the game ended
    CHECK_FALSE(f.Update(false, Screen::Bottom).has_value());
}

TEST_CASE("DS follow: a change waits through frames that leave it out", "[frame_xr][nds]") {
    // The XR side skips Update while a grip holds a screen or a touch is down
    DsFollow f;
    REQUIRE(f.Update(true, Screen::Top) == std::optional<bool>{false});
    // ... the game moves its 3D while the player holds a screen: no Update meanwhile ...
    CHECK(f.Update(true, Screen::Bottom) == std::optional<bool>{true}); // on release
}

TEST_CASE("Screen view: Follow keeps the Secondary slot hidden or shown", "[frame_xr][nds]") {
    for (const bool managed : {false, true}) {
        // Hide Secondary Screen: managed games start with it hidden, others hide it here
        ScreenView v;
        if (!managed) {
            v.ToggleOther(false);
        }
        REQUIRE_FALSE(v.BottomShown(managed));
        v.Follow(true, managed);
        CHECK(v.bottom_focus());
        CHECK(v.top_hidden()); // the top screen is in the Secondary slot, still hidden
        v.Follow(false, managed);
        CHECK_FALSE(v.bottom_focus());
        CHECK_FALSE(v.BottomShown(managed));

        // Both shown: both stay shown
        ScreenView shown;
        if (managed) {
            shown.ToggleBottom(true);
        }
        REQUIRE(shown.BottomShown(managed));
        shown.Follow(true, managed);
        CHECK(shown.bottom_focus());
        CHECK_FALSE(shown.top_hidden());
        shown.Follow(false, managed);
        CHECK(shown.BottomShown(managed));

        // The top screen hidden with the bottom one in focus: the bottom one hidden after
        ScreenView other;
        if (managed) {
            other.ToggleBottom(true);
        }
        other.Swap(managed);
        other.ToggleOther(managed);
        REQUIRE(other.top_hidden());
        other.Follow(false, managed);
        CHECK_FALSE(other.bottom_focus());
        CHECK_FALSE(other.BottomShown(managed));

        // Already there: nothing
        ScreenView same;
        CHECK_FALSE(same.Follow(false, managed).toggle_immersive_bottom);
        CHECK_FALSE(same.bottom_focus());
    }
}

TEST_CASE("Screen view: Follow tells Immersive once per change of a managed bottom screen",
          "[frame_xr][nds]") {
    ScreenView v; // managed, the bottom screen hidden
    CHECK(v.Follow(true, true).toggle_immersive_bottom);   // shown in the Primary slot
    CHECK(v.Follow(false, true).toggle_immersive_bottom);  // hidden again
    ScreenView shown;
    shown.ToggleBottom(true);
    CHECK_FALSE(shown.Follow(true, true).toggle_immersive_bottom);
    CHECK_FALSE(shown.Follow(false, true).toggle_immersive_bottom);
}

TEST_CASE("DS Primary Screen: ScreenSwap history and manual swaps give the Primary Screen",
          "[frame_xr][nds]") {
    Chain c;
    // Boot: no 3D yet (ScreenSwap is false after a reset): the top screen stays Primary
    c.Frames(30, false, false);
    CHECK_FALSE(c.PrimaryIsBottom());
    // Field: 3D on the bottom screen; it takes the Primary slot after the hold, not before
    c.Frames(kHold - 1, true, false);
    CHECK_FALSE(c.PrimaryIsBottom());
    c.Frame(true, false);
    CHECK(c.PrimaryIsBottom());
    // The player swaps: the top screen is Primary while the 3D stays where it is
    c.ManualSwap();
    c.Frames(100, true, false);
    CHECK_FALSE(c.PrimaryIsBottom());
    // A menu without 3D, then the 3D back on the same screen: still the player's choice
    c.Frames(20, false, true);
    c.Frames(20, true, false);
    CHECK_FALSE(c.PrimaryIsBottom());
    // Battle: the game moves its 3D to the top screen: the 3D screen is Primary (no change here)
    c.Frames(kHold, true, true);
    CHECK_FALSE(c.PrimaryIsBottom());
    // The player swaps again, then the battle ends: the 3D (bottom) screen wins again
    c.ManualSwap();
    CHECK(c.PrimaryIsBottom());
    c.Frames(kHold, true, false);
    CHECK(c.PrimaryIsBottom());
    // A cutscene with 3D on both screens (a swap every frame) leaves it alone
    for (int i = 0; i < 120; ++i) {
        c.Frame(true, i % 2 == 0);
    }
    CHECK(c.PrimaryIsBottom());
    // Top Screen: the top screen back in the Primary slot, and moves change nothing
    c.three_d_mode = false;
    c.Frame(true, false);
    CHECK_FALSE(c.PrimaryIsBottom());
    c.Frames(kHold, true, true);
    c.Frames(kHold, true, false);
    CHECK_FALSE(c.PrimaryIsBottom());
}

TEST_CASE("DS Primary Screen: Depth Follows Primary & Secondary follows the 3D screen",
          "[frame_xr][nds]") {
    // Layer Depth by slot reads LayerDepth::swapped, which the focus change sets
    // (Immersive::SetBottomFocused) as for Swap Screens: Depth On Primary is on the 3D screen.
    using FrameCores::NdsDepth::DepthOn;
    using FrameCores::NdsDepth::OnScreens;
    Chain c;
    c.Frames(kHold, true, false);
    REQUIRE(c.PrimaryIsBottom());
    CHECK(OnScreens(static_cast<uint32_t>(DepthOn::Top), true, c.PrimaryIsBottom()) ==
          static_cast<uint32_t>(DepthOn::Bottom));
    c.Frames(kHold, true, true);
    REQUIRE_FALSE(c.PrimaryIsBottom());
    CHECK(OnScreens(static_cast<uint32_t>(DepthOn::Top), true, c.PrimaryIsBottom()) ==
          static_cast<uint32_t>(DepthOn::Top));
}

TEST_CASE("DS Primary Screen: Dragon Quest IX starts on 3D Screen", "[frame_xr][nds]") {
    using Common::DsThreeD::StartsOnThreeDScreen;
    CHECK(StartsOnThreeDScreen("YDQE"));
    CHECK(StartsOnThreeDScreen("YDQJ"));
    CHECK(StartsOnThreeDScreen("YDQP"));
    CHECK_FALSE(StartsOnThreeDScreen("YDQ"));
    CHECK_FALSE(StartsOnThreeDScreen("AMCE"));
    CHECK_FALSE(StartsOnThreeDScreen(""));
}
