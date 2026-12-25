// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <cmath>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "frame_xr/input/kiu_dodge.h"
#include "frame_xr/input/kiu_hooks_stubs.h"
#include "frame_xr/input/mapper.h"
#include "frame_xr/input/pc_scheme.h"

using namespace FrameXr::Input::KiuDodge;

TEST_CASE("Kid Icarus dodge: the button", "[frame_xr][kiudodge]") {
    Button button;
    Button::In in{.setting = kStickClick, .listens = true, .stick_click = true, .x = 0.8f};

    SECTION("L3 with the stick leaned: once a click, B left alone") {
        in.b = true;
        CHECK(button.Update(in).press);
        CHECK_FALSE(button.Update(in).press);
        CHECK_FALSE(button.Update(in).take_b);
        in.stick_click = false;
        CHECK_FALSE(button.Update(in).press);
        in.stick_click = true;
        CHECK(button.Update(in).press);
    }
    SECTION("L3 with the stick at rest: its own job, also when it leans while down") {
        in.x = 0.3f;
        CHECK_FALSE(button.Update(in).press);
        in.x = 1.0f;
        CHECK_FALSE(button.Update(in).press);
    }
    SECTION("a click the app's own gestures take is never a dodge's") {
        CHECK(kLeaned >= FrameXr::Input::MapperConfig{}.reset_click_max_deflection);
        CHECK(kLeaned >= FrameXr::Input::PcSchemeConfig{}.click_max_deflection);
    }
    SECTION("B: with any lean, and the game doesn't get it until it is let go") {
        in = {.setting = kB, .listens = true, .b = true};
        Button::Out out = button.Update(in);
        CHECK(out.press);
        CHECK(out.take_b);
        in.listens = false; // the game's pause, B still down
        out = button.Update(in);
        CHECK_FALSE(out.press);
        CHECK(out.take_b);
        in.b = false;
        CHECK_FALSE(button.Update(in).take_b);
        in.b = true; // a menu's B
        out = button.Update(in);
        CHECK_FALSE(out.press);
        CHECK_FALSE(out.take_b);
        in.listens = true; // held into the battle: still the menu's
        out = button.Update(in);
        CHECK_FALSE(out.press);
        CHECK_FALSE(out.take_b);
    }
    SECTION("off, or not in a battle: nothing") {
        in.setting = kOff;
        in.b = true;
        CHECK_FALSE(button.Update(in).press);
        CHECK_FALSE(button.Update(in).take_b);
        Button other;
        in.setting = kStickClick;
        in.listens = false;
        CHECK_FALSE(other.Update(in).press);
    }
}

TEST_CASE("Kid Icarus dodge: the way with no lean", "[frame_xr][kiudodge]") {
    Way way;
    CHECK(way.x == -1.0f); // left before he has moved
    CHECK(way.y == 0.0f);
    way.Update(0.6f, 0.8f);
    way.Update(0.0f, 0.1f); // back at rest
    CHECK(way.x == Catch::Approx(0.6f));
    CHECK(way.y == Catch::Approx(0.8f));
    way.Update(0.0f, -0.5f);
    CHECK(way.y == Catch::Approx(-1.0f)); // a unit vector whatever the lean
    way.Update(std::nanf(""), 0.0f);
    CHECK(way.y == Catch::Approx(-1.0f));
}

TEST_CASE("Kid Icarus dodge: the request", "[frame_xr][kiudodge]") {
    namespace Stubs = FrameXr::Input::KiuHooks::Stubs;
    CHECK(Request::kLand == Stubs::kDodgeLand);
    CHECK(Request::kAir == Stubs::kDodgeAir);

    Request r;
    Request::In in{.presses = 7, .ok = true, .land = true, .history = 13};
    CHECK(r.Update(in) == 0); // presses from before are not one

    // A press at 60 (an update a VBlank) and at 30 (one every other): up for two updates.
    for (const int vblanks_an_update : {1, 2}) {
        INFO("VBlanks an update " << vblanks_an_update);
        for (int press = 0; press < 5; ++press) {
            ++in.presses;
            int up = 0, updates_up = 0;
            for (int v = 0; v < 12; ++v) {
                const bool on = r.Update(in) != 0;
                up += on ? 1 : 0;
                if (v % vblanks_an_update == vblanks_an_update - 1) {
                    in.history = (in.history + 1) % 15;
                    updates_up += on ? 1 : 0;
                }
            }
            CHECK(up == 2 * vblanks_an_update);
            CHECK(updates_up == 2);
        }
    }

    SECTION("air: its own flag, not while fire is held") {
        in.land = false;
        in.fire = true;
        ++in.presses;
        CHECK(r.Update(in) == 0);
        in.fire = false;
        CHECK(r.Update(in) == 0); // the press is gone, not kept for later
        ++in.presses;
        CHECK(r.Update(in) == Request::kAir);
    }
    SECTION("land: fire doesn't matter") {
        in.fire = true;
        ++in.presses;
        CHECK(r.Update(in) == Request::kLand);
    }
    SECTION("no battle: no request, and one that is up ends") {
        in.ok = false;
        ++in.presses;
        CHECK(r.Update(in) == 0);
        in.ok = true;
        CHECK(r.Update(in) == 0);
        ++in.presses;
        CHECK(r.Update(in) != 0);
        in.ok = false;
        CHECK(r.Update(in) == 0);
    }
    SECTION("a press before the game has seen an update without the last: left out") {
        ++in.presses;
        CHECK(r.Update(in) != 0);
        in.history = (in.history + 2) % 15;
        CHECK(r.Update(in) == 0);
        ++in.presses;
        CHECK(r.Update(in) == 0);
        in.history = (in.history + 1) % 15;
        CHECK(r.Update(in) == 0);
        ++in.presses;
        CHECK(r.Update(in) != 0);
    }
    SECTION("a game that stands still, a pad not known: not up for good") {
        ++in.presses;
        int up = 0;
        for (int v = 0; v < 60; ++v) {
            up += r.Update(in) != 0 ? 1 : 0;
        }
        CHECK(up == Request::kMostVBlanks);
        in.history = 0xFFFFFFFF;
        ++in.presses;
        CHECK(r.Update(in) == 0);
    }
}
