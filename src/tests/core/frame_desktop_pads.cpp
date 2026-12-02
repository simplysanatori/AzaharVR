// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame qtfit: gamepads on a desktop start (core/frontend/frame_desktop_pads.h).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "common/param_package.h"
#include "core/frontend/frame_desktop_pads.h"

namespace {

namespace Pads = Input::FrameDesktopPads;
namespace NB = Settings::NativeButton;
namespace NA = Settings::NativeAnalog;

Pads::State g_state;
bool g_give = true;

bool FakeSource(Pads::State& out) {
    out = g_state;
    return g_give;
}

struct Fixed final : Input::ButtonDevice {
    explicit Fixed(bool on) : on(on) {}
    bool GetStatus() const override {
        return on;
    }
    bool on;
};

struct Stick final : Input::AnalogDevice {
    Stick(float x, float y) : x(x), y(y) {}
    std::tuple<float, float> GetStatus() const override {
        return {x, y};
    }
    float x, y;
};

// A new state: SetSource again starts the 2 ms cache afresh.
void Give(const Pads::State& s, bool give = true) {
    g_state = s;
    g_give = give;
    Pads::SetSource(&FakeSource);
}

} // namespace

TEST_CASE("FrameDesktopPads: which profiles leave gamepads to the mapping file", "[frame_xr]") {
    Settings::InputProfile keys;
    keys.buttons[NB::A] = "code:65,engine:keyboard";
    const auto key = [](int code) {
        return Common::ParamPackage{{"engine", "keyboard"}, {"code", std::to_string(code)}}
            .Serialize();
    };
    keys.analogs[NA::CirclePad] = Common::ParamPackage{
        {"engine", "analog_from_button"},
        {"down", key(81)},
        {"left", key(65)}}.Serialize();
    REQUIRE(Pads::Applies(keys));
    REQUIRE(Pads::Applies(Settings::InputProfile{}));

    Settings::InputProfile sdl = keys;
    sdl.buttons[NB::B] = "api:controller,button:1,engine:sdl,guid:0,port:0";
    REQUIRE_FALSE(Pads::Applies(sdl));

    Settings::InputProfile vr = keys;
    vr.buttons[NB::A] = "button:0,engine:frame_xr";
    REQUIRE_FALSE(Pads::Applies(vr));

    // A stick's direction bound to a gamepad button on the Input page counts too
    Settings::InputProfile sdl_dir = keys;
    sdl_dir.analogs[NA::CStick] =
        Common::ParamPackage{
            {"engine", "analog_from_button"},
            {"up", Common::ParamPackage{{"engine", "sdl"}, {"button", "1"}}.Serialize()}}
            .Serialize();
    REQUIRE_FALSE(Pads::Applies(sdl_dir));

    // The motion device is not a 3DS button: a profile with a controller's motion still applies
    Settings::InputProfile motion = keys;
    motion.motion_device = "engine:sdl,guid:0,port:0";
    REQUIRE(Pads::Applies(motion));
}

TEST_CASE("FrameDesktopPads: the keys and the gamepads together", "[frame_xr]") {
    Pads::State s;
    Give(s);

    // Not applying: the device as it is
    auto plain = Pads::WrapButton(std::make_unique<Fixed>(false), NB::A, false);
    s.buttons[NB::A] = true;
    Give(s);
    REQUIRE_FALSE(plain->GetStatus());

    // Applying: the key or the gamepad
    auto a = Pads::WrapButton(std::make_unique<Fixed>(false), NB::A, true);
    auto b = Pads::WrapButton(std::make_unique<Fixed>(true), NB::B, true);
    REQUIRE(a->GetStatus());
    REQUIRE(b->GetStatus()); // its key
    s.buttons[NB::A] = false;
    Give(s);
    REQUIRE_FALSE(a->GetStatus());

    // The stick pushed further wins: the keys' half tilt, the gamepad's full push
    auto circle = Pads::WrapAnalog(std::make_unique<Stick>(0.0f, 0.5f), NA::CirclePad, true);
    s.analogs[NA::CirclePad] = {0.0f, -1.0f};
    Give(s);
    auto [x, y] = circle->GetStatus();
    REQUIRE(y == Catch::Approx(-1.0f));
    s.analogs[NA::CirclePad] = {0.1f, 0.0f};
    Give(s);
    std::tie(x, y) = circle->GetStatus();
    REQUIRE(y == Catch::Approx(0.5f));

    // A source with nothing to give (listening) and no source at all: the keys only
    s.buttons[NB::A] = true;
    Give(s, false);
    REQUIRE_FALSE(a->GetStatus());
    Pads::SetSource(nullptr);
    REQUIRE_FALSE(a->GetStatus());
    REQUIRE(b->GetStatus());
}
