// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame qtfit: a gamepad's steps through Azahar's windows (frame_xr/input/qt_pad_nav.h).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include "frame_xr/input/qt_pad_nav.h"

namespace {

using FrameXr::Input::NavAction;
using FrameXr::Input::PadNav;
constexpr int64_t kMs = 1'000'000;

bool Has(const std::vector<NavAction>& v, NavAction a) {
    return std::find(v.begin(), v.end(), a) != v.end();
}

} // namespace

TEST_CASE("PadNav: presses, repeats and what was held before", "[frame_xr]") {
    PadNav nav;
    InputCommon::SDLPadState s;
    s.buttons[0] = true; // A held when the windows take the pad: no press
    int64_t t = 1000 * kMs;
    REQUIRE(nav.Update(s, false, t).empty());
    s.buttons[0] = false;
    REQUIRE(nav.Update(s, false, t += 16 * kMs).empty());
    s.buttons[0] = true;
    REQUIRE(nav.Update(s, false, t += 16 * kMs).empty());  // A acts when let go
    REQUIRE(nav.Update(s, false, t += 500 * kMs).empty()); // and never repeats
    s.buttons[0] = false;
    REQUIRE(Has(nav.Update(s, false, t += 16 * kMs), NavAction::Accept));

    // D-pad down: at once, again after the delay, then at the repeat rate
    s.buttons[0] = false;
    s.buttons[12] = true;
    REQUIRE(Has(nav.Update(s, false, t += 16 * kMs), NavAction::Down));
    REQUIRE(nav.Update(s, false, t += 200 * kMs).empty());
    REQUIRE(Has(nav.Update(s, false, t += 250 * kMs), NavAction::Down));
    REQUIRE(nav.Update(s, false, t += 50 * kMs).empty());
    REQUIRE(Has(nav.Update(s, false, t += 70 * kMs), NavAction::Down));
    s.buttons[12] = false;

    // The left stick, up is up (SDL's Y grows downwards), with hysteresis
    s.axes[1] = -0.7f;
    REQUIRE(Has(nav.Update(s, false, t += 16 * kMs), NavAction::Up));
    s.axes[1] = -0.5f; // still held
    REQUIRE(nav.Update(s, false, t += 16 * kMs).empty());
    s.axes[1] = 0.0f;
    nav.Update(s, false, t += 16 * kMs);
    s.axes[1] = -0.7f;
    REQUIRE(Has(nav.Update(s, false, t += 16 * kMs), NavAction::Up));
}

TEST_CASE("PadNav: buttons by their labels", "[frame_xr]") {
    PadNav nav;
    InputCommon::SDLPadState s;
    int64_t t = 1000 * kMs;
    nav.Update(s, true, t);
    s.buttons[1] = true; // SDL's B on a Nintendo pad by position: the button labelled A
    nav.Update(s, true, t += 16 * kMs);
    s.buttons[1] = false;
    REQUIRE(Has(nav.Update(s, true, t += 16 * kMs), NavAction::Accept));
    s.buttons[0] = true; // SDL's A there: labelled B
    REQUIRE(Has(nav.Update(s, true, t += 16 * kMs), NavAction::Back));
    s.buttons[0] = false;
    s.buttons[3] = true; // SDL's Y there: labelled X
    REQUIRE(Has(nav.Update(s, true, t += 16 * kMs), NavAction::Options));

    InputCommon::SDLPadInfo pro;
    pro.type = 5; // Switch Pro, by label (SDL's own)
    REQUIRE_FALSE(FrameXr::Input::PadNavSwapLabels(pro));
    pro.steam_virtual = true; // behind Steam Input: by position
    REQUIRE(FrameXr::Input::PadNavSwapLabels(pro));
    InputCommon::SDLPadInfo xbox;
    xbox.type = 2;
    REQUIRE_FALSE(FrameXr::Input::PadNavSwapLabels(xbox));
}

TEST_CASE("PadNav: View tapped opens the menu bar, held or in a chord it does not", "[frame_xr]") {
    PadNav nav;
    InputCommon::SDLPadState s;
    int64_t t = 1000 * kMs;
    nav.Update(s, false, t);
    s.buttons[4] = true;
    REQUIRE(nav.Update(s, false, t += 16 * kMs).empty());
    s.buttons[4] = false;
    REQUIRE(Has(nav.Update(s, false, t += 150 * kMs), NavAction::MenuBar));

    s.buttons[4] = true; // held 1.5 s (Flat: stop the game)
    nav.Update(s, false, t += 16 * kMs);
    s.buttons[4] = false;
    REQUIRE_FALSE(Has(nav.Update(s, false, t += 1500 * kMs), NavAction::MenuBar));

    s.buttons[4] = true; // View with a bumper (Flat: switch modes)
    nav.Update(s, false, t += 16 * kMs);
    s.buttons[9] = true;
    nav.Update(s, false, t += 16 * kMs);
    s.buttons[4] = false;
    s.buttons[9] = false;
    REQUIRE_FALSE(Has(nav.Update(s, false, t += 16 * kMs), NavAction::MenuBar));
}

TEST_CASE("PadNav: triggers page, the right stick scrolls", "[frame_xr]") {
    PadNav nav;
    InputCommon::SDLPadState s;
    int64_t t = 1000 * kMs;
    nav.Update(s, false, t);
    s.axes[5] = 1.0f;
    REQUIRE(Has(nav.Update(s, false, t += 16 * kMs), NavAction::PageDown));
    s.axes[5] = 0.0f;
    s.axes[3] = -0.8f; // right stick up
    nav.Update(s, false, t += 16 * kMs);
    REQUIRE(nav.Scroll() > 0.5f);
    s.axes[3] = 0.1f;
    nav.Update(s, false, t += 16 * kMs);
    REQUIRE(nav.Scroll() == 0.0f);
}

TEST_CASE("PadNav: A's release is no press after a chord or a hand-over", "[frame_xr][pad_nav]") {
    PadNav nav;
    InputCommon::SDLPadState s{};
    int64_t t = 0;
    nav.Update(s, false, t); // the first read

    // A held, B pressed: Back now, and letting A go afterwards does nothing
    s.buttons[0] = true;
    REQUIRE(nav.Update(s, false, t += 16 * kMs).empty());
    s.buttons[1] = true;
    REQUIRE(Has(nav.Update(s, false, t += 16 * kMs), NavAction::Back));
    s.buttons[1] = false;
    nav.Update(s, false, t += 16 * kMs);
    s.buttons[0] = false;
    REQUIRE_FALSE(Has(nav.Update(s, false, t += 16 * kMs), NavAction::Accept));

    // A pressed, the windows give the pad away (no reads), A let go meanwhile, then they take it
    // back: no stale Accept
    s.buttons[0] = true;
    nav.Update(s, false, t += 16 * kMs);
    s.buttons[0] = false;
    nav.Swallow();
    REQUIRE(nav.Update(s, false, t += 500 * kMs).empty());

    // A plain press and release still accepts
    s.buttons[0] = true;
    nav.Update(s, false, t += 16 * kMs);
    s.buttons[0] = false;
    REQUIRE(Has(nav.Update(s, false, t += 16 * kMs), NavAction::Accept));
}
