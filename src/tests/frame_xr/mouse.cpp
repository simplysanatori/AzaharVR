// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <cmath>
#include <string>
#include <utility>
#include <vector>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include "frame_xr/input/gamepads.h"
#include "frame_xr/input/geometry.h"
#include "frame_xr/input/mouse.h"
#include "frame_xr/input/mouse_feed.h"
#include "frame_xr/input/mouse_pointer.h"
#include "frame_xr/input/touchpad_touch.h"

// AzaharFrame padsui: the mouse in VR.
using Catch::Approx;
using namespace FrameXr::Input;

namespace {

constexpr int64_t kMs = 1'000'000;
constexpr std::size_t M(MouseInput i) {
    return static_cast<std::size_t>(i);
}

struct MouseRig {
    MouseLogic logic;
    MouseRaw raw;
    int64_t now = 1'000 * kMs;
    int menu = static_cast<int>(MouseInput::MiddleClick);
    MouseFrame f;
    MouseRig() {
        raw.present = true;
        Step(0);
    }
    MouseFrame& Step(int64_t ms) {
        now += ms * kMs;
        f = logic.Update(raw, menu, now);
        return f;
    }
    void Set(int button, bool down) {
        raw.buttons[static_cast<std::size_t>(button)] = down;
    }
};

struct MouseSource final : GamepadSource {
    MouseRaw raw;
    std::string devices;
    uint64_t Generation() override {
        return 1;
    }
    void Infos(std::vector<InputCommon::SDLPadInfo>& out) override {
        out.clear();
    }
    void States(std::vector<InputCommon::SDLPadState>& out) override {
        out.clear();
    }
    std::string InputDevices() override {
        return devices;
    }
    MouseRaw Mouse() override {
        return raw;
    }
};

} // namespace

TEST_CASE("Mouse: a click goes at once, a chord lets both go at once", "[frame_xr]") {
    MouseRig r;
    r.Set(1, true); // Right Click: pressed in the same frame
    CHECK(r.Step(10).held[M(MouseInput::RightClick)]);
    CHECK(r.Step(200).held[M(MouseInput::RightClick)]);
    r.Set(1, false);
    CHECK_FALSE(r.Step(10).held[M(MouseInput::RightClick)]);

    // Left, then Right 40 ms later: Left reached the game for 40 ms, then both let go and the
    // ring starts.
    r.Set(0, true);
    CHECK(r.Step(10).held[M(MouseInput::LeftClick)]);
    CHECK(r.Step(30).held[M(MouseInput::LeftClick)]);
    r.Set(1, true);
    MouseFrame f = r.Step(10);
    CHECK_FALSE(f.held[M(MouseInput::LeftClick)]);
    CHECK_FALSE(f.held[M(MouseInput::RightClick)]);
    CHECK(f.chord == Approx(0.0f));
    f = r.Step(1500);
    CHECK(f.chord == Approx(0.5f));
    CHECK_FALSE(f.held[M(MouseInput::LeftClick)]);
    f = r.Step(1500);
    CHECK(f.switch_mode);
    f = r.Step(500);
    CHECK_FALSE(f.switch_mode); // once
    CHECK(f.chord == Approx(0.0f));
    r.Set(0, false);
    f = r.Step(10);
    CHECK_FALSE(f.held[M(MouseInput::RightClick)]); // stays away until let go
    r.Set(1, false);
    r.Step(10);

    // Both in the same frame: the chord, nothing reaches the game. Let go early: no switch.
    r.Set(0, true);
    r.Set(1, true);
    f = r.Step(10);
    CHECK_FALSE(f.held[M(MouseInput::LeftClick)]);
    CHECK_FALSE(f.held[M(MouseInput::RightClick)]);
    f = r.Step(2000);
    CHECK(f.chord > 0.6f);
    r.Set(1, false);
    f = r.Step(10);
    CHECK_FALSE(f.switch_mode);
    CHECK(f.chord == Approx(0.0f));
    CHECK_FALSE(f.held[M(MouseInput::LeftClick)]);
    r.Set(0, false);
    r.Step(10);

    // Right held past the window: Left joining later is a plain press too.
    r.Set(1, true);
    r.Step(10);
    r.Step(100);
    r.Set(0, true);
    f = r.Step(10);
    CHECK(f.held[M(MouseInput::RightClick)]);
    CHECK(f.held[M(MouseInput::LeftClick)]);
    CHECK(f.chord == Approx(0.0f));
}

TEST_CASE("Mouse: wheel notches, Open Menu, a release", "[frame_xr]") {
    MouseRig r;
    r.raw.wheel_up += 2;
    CHECK(r.Step(10).held[M(MouseInput::WheelUp)]);
    CHECK_FALSE(r.Step(60).held[M(MouseInput::WheelUp)]); // lets go between notches
    CHECK(r.Step(50).held[M(MouseInput::WheelUp)]);       // the second notch
    CHECK_FALSE(r.Step(60).held[M(MouseInput::WheelUp)]);
    CHECK_FALSE(r.Step(60).held[M(MouseInput::WheelUp)]);

    r.Set(2, true); // Middle Click: Open Menu
    CHECK(r.Step(10).open_menu);
    CHECK_FALSE(r.Step(10).open_menu); // once per press
    r.Set(2, false);
    r.Step(10);

    r.Set(3, true); // Back held through a release
    CHECK(r.Step(10).held[M(MouseInput::Back)]);
    r.logic.Release();
    CHECK_FALSE(r.Step(10).held[M(MouseInput::Back)]);
    r.Set(3, false);
    r.Step(10);
    r.Set(3, true);
    CHECK(r.Step(10).held[M(MouseInput::Back)]);

    r.raw.x += 30;
    r.raw.y -= 4;
    const MouseFrame f = r.Step(10);
    CHECK(f.motion.x == Approx(30.0f));
    CHECK(f.motion.y == Approx(-4.0f));
    CHECK(f.used);
}

TEST_CASE("Mouse: its mapping, defaults and the file", "[frame_xr]") {
    const GamepadMapping d = DefaultMouseMapping();
    CHECK(d.buttons[0] == static_cast<int8_t>(MouseInput::RightClick)); // A
    CHECK(d.buttons[8] == static_cast<int8_t>(MouseInput::Back));       // L
    CHECK(d.buttons[9] == static_cast<int8_t>(MouseInput::Forward));    // R
    CHECK(d.buttons[1] == -1);
    CHECK(d.touch == static_cast<int8_t>(MouseInput::LeftClick));
    CHECK(d.open_menu == static_cast<int8_t>(MouseInput::MiddleClick));
    CHECK(d.mode == 0);
    CHECK(d.recentre);
    CHECK(std::string{MouseInputName(static_cast<int>(MouseInput::WheelDown))} == "Wheel Down");

    std::array<bool, kNumMouseInputs> held{};
    held[M(MouseInput::RightClick)] = true;
    held[M(MouseInput::LeftClick)] = true; // the touch: not a button
    const ThreeDsPadState s = ApplyMouseMapping(held, d);
    CHECK(s.buttons[0]);
    CHECK_FALSE(s.buttons[1]);

    // The mouse's line carries its extras; a gamepad's line without them reads as before.
    GamepadMapping m = d;
    m.mode = 1;
    m.speed = 2;
    m.recentre = false;
    m.touch = -1;
    MappingFile file;
    file.Set("mouse", {m, 0, 0, "Mouse"});
    const std::string text = file.Format();
    CHECK(text.find(" mode=1") != std::string::npos);
    CHECK(text.find(" recentre=0") != std::string::npos);
    CHECK(text.find(" touch=") == std::string::npos); // -1 is the plain value
    MappingFile back;
    back.Parse(text);
    REQUIRE(back.Find("mouse", 0, 0, ""));
    CHECK(back.Find("mouse", 0, 0, "")->mapping == m);

    MappingFile old;
    old.Parse("abc buttons=1,0,3,2,11,12,13,14,9,10,6,4,-1,-1,21,22,-1,-1 analogs=0,1 "
              "vendor=045e product=028e name=Old Pad\n");
    REQUIRE(old.Find("abc", 0, 0, ""));
    const GamepadMapping& o = old.Find("abc", 0, 0, "")->mapping;
    CHECK(o.touch == -1);
    CHECK(o.mode == 0);
    CHECK(o.speed == kCursorSpeedNormal);
    CHECK_FALSE(o.recentre); // AzaharVR input: a touchpad's default now
}

TEST_CASE("Mouse: the hub keeps its mapping, listens, switches the mode", "[frame_xr]") {
    MouseSource src;
    src.raw.present = true;
    src.devices = "I: Bus=0003 Vendor=046d Product=c077 Version=0111\n"
                  "N: Name=\"Logitech USB Optical Mouse\"\n"
                  "H: Handlers=mouse0 event7\n"
                  "B: KEY=70000 0 0 0 0\n"
                  "B: REL=903\n\n"
                  "I: Bus=0006 Vendor=4d44 Product=0001 Version=0001\n"
                  "N: Name=\"frametop virtual mouse\"\n"
                  "H: Handlers=mouse1 event9\n"
                  "B: REL=1943\n\n";
    std::string saved;
    GamepadHub hub(src, {[&] { return saved; }, [&](const std::string& t) {
                             saved = t;
                             return true;
                         }});
    const auto mice = ParseInputDevices(src.devices);
    REQUIRE(mice.size() == 1);
    CHECK(mice[0].event == "event7");
    const auto relay = ParseRelayMice(src.devices);
    REQUIRE(relay.size() == 1);
    CHECK(relay[0].event == "event9");

    const std::vector<DeviceInfo> list = hub.Devices(0);
    REQUIRE(list.size() == 2);
    CHECK(list[1].kind == DeviceKind::Mouse);
    CHECK(hub.Mapping(kMouseDeviceId, {}) == DefaultMouseMapping());

    GamepadMapping m = DefaultMouseMapping();
    m.buttons[1] = static_cast<int8_t>(MouseInput::WheelDown); // B
    REQUIRE(hub.SetMapping(kMouseDeviceId, m));
    CHECK(saved.find("mouse buttons=") != std::string::npos);
    CHECK(hub.Mapping(kMouseDeviceId, {}) == m);
    REQUIRE(hub.ResetMapping(kMouseDeviceId));
    CHECK(hub.Mapping(kMouseDeviceId, {}) == DefaultMouseMapping());

    // Listening: a button held as it starts waits for its release; the next press answers.
    src.raw.buttons[3] = true; // Back
    REQUIRE(hub.BeginListen(kMouseDeviceId));
    CHECK(hub.PollListen().state == GamepadHub::ListenResult::State::Listening);
    src.raw.buttons[3] = false;
    hub.PollListen();
    src.raw.wheel_down += 1;
    const auto heard = hub.PollListen();
    CHECK(heard.state == GamepadHub::ListenResult::State::Pressed);
    CHECK(heard.input == static_cast<int>(MouseInput::WheelDown));

    // The chord switches the mode and saves it.
    int64_t now = 10'000 * kMs;
    hub.PollMouse(now);
    src.raw.buttons[0] = src.raw.buttons[1] = true;
    MouseFrame f = hub.PollMouse(now += 10 * kMs);
    CHECK(f.mode == MouseMode::BottomScreen);
    for (int i = 0; i < 40 && !f.switch_mode; i++) {
        f = hub.PollMouse(now += 100 * kMs);
    }
    CHECK(f.switch_mode);
    CHECK(f.mode == MouseMode::Pointer);
    CHECK(hub.Mapping(kMouseDeviceId, {}).mode == 1);
    CHECK(saved.find(" mode=1") != std::string::npos);

    // In a game, its buttons press the Frame controls the profile gives the 3DS buttons.
    src.raw.buttons = {};
    hub.PollMouse(now += 10 * kMs);
    src.raw.buttons[1] = true; // Right Click: A
    hub.PollMouse(now += 10 * kMs);
    hub.PollMouse(now += 100 * kMs);
    ProfileRoutes routes;
    routes.buttons.fill(-1);
    routes.buttons[0] = static_cast<int8_t>(Control::B); // the 3DS's A on the Frame's B control
    ControlState controls{};
    InputFrame frame;
    hub.Merge(frame, routes, controls, true);
    CHECK(controls.Get(Control::B));
    ControlState none{};
    hub.Merge(frame, routes, none, false); // the menu open: nothing
    CHECK_FALSE(none.Get(Control::B));
}

TEST_CASE("Mouse: Bottom Screen cursor: clamped, a click touches, held it drags", "[frame_xr]") {
    TouchpadTouch t;
    int64_t now = 1'000 * kMs;
    TouchpadFrame f;
    f.bottom_visible = true;
    f.cursor.on = true;
    f.cursor.gain = 1.0f;
    const auto step = [&](float dx, float dy, bool down) {
        now += 10 * kMs;
        f.time_ns = now;
        f.cursor.motion = {dx, dy};
        f.cursor.down = down;
        return t.Update(f);
    };
    TouchpadResult r = step(0, 0, false);
    CHECK(r.event_count == 0);
    r = step(-1000, -1000, false); // far past the top left: clamped
    CHECK(r.cursor.visible);
    CHECK(r.cursor.source == TouchSource::Cursor);
    CHECK(r.cursor.px == Approx(0.0f));
    CHECK(r.cursor.py == Approx(0.0f));
    r = step(100, 50, false);
    CHECK(r.cursor.px == Approx(100.0f));
    CHECK(r.cursor.py == Approx(50.0f));
    r = step(0, 0, true);
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Pressed);
    CHECK(r.events[0].x == Approx(100.0f));
    r = step(10, 5, true);
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Moved);
    CHECK(r.events[0].x == Approx(110.0f));
    CHECK(r.events[0].y == Approx(55.0f));
    r = step(0, 0, false);
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Released);
    // Off: no cursor.
    f.cursor.on = false;
    r = step(10, 10, true);
    CHECK_FALSE(r.cursor.visible);
    CHECK(r.event_count == 0);
}

TEST_CASE("Mouse: Recentre at Edge lifts, waits, touches again at the middle", "[frame_xr]") {
    TouchpadTouch t;
    int64_t now = 1'000 * kMs;
    TouchpadFrame f;
    f.bottom_visible = true;
    f.cursor = {true, {}, 1.0f, false, true};
    const auto step = [&](float dx, bool down, int64_t ms = 10) {
        now += ms * kMs;
        f.time_ns = now;
        f.cursor.motion = {dx, 0.0f};
        f.cursor.down = down;
        return t.Update(f);
    };
    step(0, false);
    TouchpadResult r = step(0, true); // touches at the middle
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].x == Approx(160.0f));
    r = step(150, true); // to the right edge (319.99)
    CHECK(r.events[0].type == TouchEventType::Moved);
    r = step(20, true); // pushed past it: lift
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Released);
    r = step(0, true, 20); // still lifted: the game sees it
    CHECK(r.event_count == 0);
    CHECK(r.cursor.visible);
    r = step(0, true, 40); // touches again at the middle
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Pressed);
    CHECK(r.events[0].x == Approx(160.0f));
    CHECK(r.events[0].y == Approx(120.0f));
    r = step(5, true);
    CHECK(r.events[0].x == Approx(165.0f));

    // Off: the drag stays at the edge.
    f.cursor.recentre = false;
    step(0, false);
    step(0, true);
    step(500, true);
    r = step(50, true);
    CHECK(r.event_count == 0); // clamped: no move, no lift
}

TEST_CASE("Touchpad: Recentre at Edge carries the drag on from the middle", "[frame_xr]") {
    TouchpadTouch t;
    int64_t now = 1'000 * kMs;
    TouchpadFrame f;
    f.mode = TouchpadMode::Touch;
    f.bottom_visible = true;
    f.pad_recentre = true;
    const auto step = [&](float x, bool contact, int64_t ms = 10) {
        now += ms * kMs;
        f.time_ns = now;
        f.pad = {true, contact, false, x, 0.5f};
        return t.Update(f);
    };
    step(0.5f, false); // a finger already down at the start waits for a lift
    TouchpadResult r = step(0.5f, true);
    REQUIRE(r.event_count == 1);
    r = step(0.9f, true);
    r = step(0.99f, true); // the edge: lift
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Released);
    r = step(0.99f, true, 60); // touches again at the middle
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Pressed);
    CHECK(r.events[0].x == Approx(160.0f).margin(0.5f));
    r = step(0.89f, true); // the finger back a tenth: the touch a tenth left of the middle
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].x == Approx(128.0f).margin(0.5f));
    r = step(0.5f, false); // a new contact is where the finger is again
    r = step(0.25f, true);
    CHECK(r.events[0].x == Approx(80.0f).margin(0.5f));
}

TEST_CASE("Mouse: Pointer: the ray from where you look, turned by the counts", "[frame_xr]") {
    MousePointer p;
    MouseFrame m;
    m.present = true;
    m.speed = kCursorSpeedNormal; // 0.03 degrees a count
    HandInput real; // no controller
    Posef head;     // at the origin, looking down -Z
    head.position = {0.0f, 1.6f, 0.0f};
    int64_t now = 1'000 * kMs;
    const auto step = [&](float dx, float dy, int64_t ms = 10) {
        now += ms * kMs;
        m.motion = {dx, dy};
        m.used = dx != 0.0f || dy != 0.0f;
        return p.Update(m, true, real, head, true, now);
    };
    // A little jitter does not wake it; a deliberate move does.
    CHECK_FALSE(step(5, 0).active);
    CHECK_FALSE(step(5, 0).active);
    MousePointer::Result r = step(40, 0);
    REQUIRE(r.active);
    CHECK(r.took);
    CHECK(r.aim.position.y == Approx(1.6f));
    // Woken where you look, then turned by this move's 40 counts (1.2 degrees right).
    CHECK(p.yaw_deg() == Approx(-1.2f).margin(0.01f));
    r = step(-1000, -1000); // 30 degrees left, 30 up
    CHECK(p.yaw_deg() == Approx(28.8f).margin(0.01f));
    CHECK(p.pitch_deg() == Approx(30.0f).margin(0.01f));
    const Vec3f d = Rotate(r.aim.orientation, {0.0f, 0.0f, -1.0f});
    CHECK(d.x == Approx(-std::sin(28.8f * 3.14159265f / 180.0f) * std::cos(30.0f * 3.14159265f / 180.0f)).margin(1e-3f));
    CHECK(d.y == Approx(0.5f).margin(1e-3f));
    CHECK(Dot(d, r.dir) == Approx(1.0f).margin(1e-4f));
    r = step(0, -100000); // pitch clamped
    CHECK(p.pitch_deg() == Approx(MousePointer::kPitchClampDeg));

    // The dot: on a hit, then on that plane just off it, else out in the room.
    MousePointer::Dot dot = p.PlaceDot(2.0f, {0.0f, 0.0f, 1.0f}, false, head.position);
    CHECK(dot.on_panel);
    dot = p.PlaceDot(-1.0f, {}, false, head.position);
    CHECK(dot.shown);

    // The right controller picked up: it has its ray back.
    real.active = true;
    real.aim.position = {0.2f, 1.0f, -0.3f};
    step(0, 0, 600);
    REQUIRE(p.active());
    for (int i = 0; i < 20 && p.active(); i++) {
        real.aim.position.x += 0.01f; // 1 m/s
        step(0, 0, 10);
    }
    CHECK_FALSE(p.active());
    // Mouse Mode back to Bottom Screen: no ray.
    m.motion = {200, 0};
    CHECK_FALSE(p.Update(m, false, real, head, true, now += 10 * kMs).active);
}

TEST_CASE("Mouse: the ray stands in for the right controller", "[frame_xr]") {
    InputFrame in;
    in.hand[1].active = true;
    in.hand[1].stick = {0.2f, 0.3f};
    in.hand[1].trigger = 0.0f;
    Posef aim;
    aim.position = {1, 2, 3};
    ApplyMousePointer(in, 1, aim, true, 0.0f);
    CHECK(in.hand[1].mouse);
    CHECK(in.hand[1].trigger == Approx(1.0f));
    CHECK(in.hand[1].aim.position.z == Approx(3.0f));
    CHECK(in.hand[1].stick.x == Approx(0.2f)); // the controller's own stick stays
    ApplyMousePointer(in, 1, aim, false, -1.0f);
    CHECK(in.hand[1].stick.y == Approx(-1.0f)); // the wheel, in the menu
    CHECK_FALSE(in.hand[0].mouse);
}

TEST_CASE("Cursor Speed scales both modes", "[frame_xr]") {
    CHECK(CursorSpeedScale(kCursorSpeedNormal) == Approx(1.0f));
    CHECK(CursorSpeedScale(0) == Approx(0.5f));
    CHECK(CursorSpeedScale(4) == Approx(2.0f));
    CHECK(CursorSpeedScale(9) == Approx(2.0f)); // clamped
    CHECK(MouseScreenGain(kCursorSpeedNormal) == Approx(0.3f));
    CHECK(MouseScreenGain(4) == Approx(0.6f));
    CHECK(MousePointerGain(kCursorSpeedNormal) == Approx(0.03f)); // Frametop's
    CHECK(MousePointerGain(0) == Approx(0.015f));

    // Pointer: the same counts turn the ray twice as far at the fastest step.
    const auto turned = [](int speed) {
        MousePointer p;
        MouseFrame m;
        m.present = true;
        m.speed = speed;
        HandInput real;
        Posef head;
        int64_t now = 1'000 * kMs;
        m.motion = {40, 0};
        m.used = true;
        p.Update(m, true, real, head, true, now += 10 * kMs); // wakes
        const float start = p.yaw_deg();
        m.motion = {-100, 0};
        p.Update(m, true, real, head, true, now += 10 * kMs);
        return p.yaw_deg() - start;
    };
    CHECK(turned(kCursorSpeedNormal) == Approx(3.0f).margin(0.01f));
    CHECK(turned(4) == Approx(6.0f).margin(0.01f));
    CHECK(turned(0) == Approx(1.5f).margin(0.01f));

    // Bottom Screen: the gain moves the shared cursor that many pixels a count.
    TouchpadTouch t;
    TouchpadFrame f;
    f.bottom_visible = true;
    f.cursor = {true, {100.0f, 0.0f}, MouseScreenGain(4), false, true};
    f.time_ns = 1'000 * kMs;
    const TouchpadResult r = t.Update(f);
    CHECK(r.cursor.px == Approx(220.0f)); // from the middle, 100 counts at 0.6
}

TEST_CASE("Mouse: the ray takes a free hand, never a controller in use", "[frame_xr]") {
    InputFrame in;
    const int left = HandIndex(Hand::Left), right = HandIndex(Hand::Right);
    CHECK(MousePointerHand(in) == right); // no controllers
    in.hand[static_cast<std::size_t>(left)].active = true;
    CHECK(MousePointerHand(in) == right); // the owner's way: left controller, mouse in the right
    in.hand[static_cast<std::size_t>(left)].active = false;
    in.hand[static_cast<std::size_t>(right)].active = true;
    CHECK(MousePointerHand(in) == left); // only the right controller on
    in.hand[static_cast<std::size_t>(left)].active = true;
    CHECK(MousePointerHand(in) == right); // both: the right one's, the one used last has it

    // The other hand's controller moving does not take the ray: the pointer only watches the
    // hand it stands in for (none here).
    MousePointer p;
    MouseFrame m;
    m.present = true;
    HandInput free_hand; // asleep
    Posef head;
    int64_t now = 1'000 * kMs;
    m.motion = {50, 0};
    m.used = true;
    REQUIRE(p.Update(m, true, free_hand, head, true, now += 10 * kMs).active);
    m.motion = {};
    m.used = false;
    for (int i = 0; i < 100; i++) {
        CHECK(p.Update(m, true, free_hand, head, true, now += 10 * kMs).active);
    }
    // Applied: the left controller's own ray stays as it was.
    InputFrame both;
    both.hand[static_cast<std::size_t>(left)].active = true;
    both.hand[static_cast<std::size_t>(left)].trigger = 1.0f;
    ApplyMousePointer(both, MousePointerHand(both), {}, false, 0.0f);
    CHECK(both.hand[static_cast<std::size_t>(right)].mouse);
    CHECK_FALSE(both.hand[static_cast<std::size_t>(left)].mouse);
    CHECK(both.hand[static_cast<std::size_t>(left)].trigger == Approx(1.0f));
}

TEST_CASE("Touch: the newest press owns the one touch until it lifts", "[frame_xr]") {
    TouchpadTouch t;
    int64_t now = 1'000 * kMs;
    TouchpadFrame f;
    f.mode = TouchpadMode::Touch;
    f.bottom_visible = true;
    f.cursor = {true, {}, 1.0f, false, false};
    std::array<TouchEvent, 1> beam{};
    const auto step = [&](int beam_events = 0) {
        now += 10 * kMs;
        f.time_ns = now;
        f.beam = beam.data();
        f.beam_count = beam_events;
        const TouchpadResult r = t.Update(f);
        f.cursor.motion = {};
        return r;
    };
    step();
    f.pad.present = true;
    step();
    // The mouse touches.
    f.cursor.down = true;
    TouchpadResult r = step();
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Pressed);
    CHECK(t.owner() == TouchSource::Cursor);
    // A Frame beam presses: it takes the touch (one Moved, no lift).
    beam[0] = {TouchEventType::Pressed, 30.0f, 40.0f};
    r = step(1);
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Moved);
    CHECK(r.events[0].x == Approx(30.0f));
    CHECK(t.owner() == TouchSource::Beam);
    // Both held, both moving: only the beam's moves reach the game, every frame.
    for (int i = 0; i < 5; i++) {
        f.cursor.motion = {5.0f, 0.0f};
        beam[0] = {TouchEventType::Moved, 31.0f + static_cast<float>(i), 40.0f};
        r = step(1);
        REQUIRE(r.event_count == 1);
        CHECK(r.events[0].x == Approx(31.0f + static_cast<float>(i)));
        CHECK(t.owner() == TouchSource::Beam);
    }
    // The touchpad touches too: now it owns the touch.
    f.pad = {true, true, false, 0.25f, 0.5f};
    r = step();
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].x == Approx(80.0f));
    CHECK(t.owner() == TouchSource::Pad);
    // The beam lets go: nothing (it no longer owns it). The pad lifts: the touch ends, and the
    // mouse, still held, does not take it back until it presses again.
    beam[0] = {TouchEventType::Released, 0.0f, 0.0f};
    CHECK(step(1).event_count == 0);
    f.pad.contact = false;
    r = step();
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Released);
    for (int i = 0; i < 5; i++) {
        f.cursor.motion = {1.0f, 1.0f};
        CHECK(step().event_count == 0);
    }
    f.cursor.down = false;
    step();
    f.cursor.down = true;
    r = step();
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Pressed);
    CHECK(t.owner() == TouchSource::Cursor);
}

// AzaharFrame mouse: detection by capabilities, from a Frame's /proc/bus/input/devices with a
// Keychron Q1 Pro and a Logitech MX Master 3 paired over Bluetooth (addresses made up).
namespace {

const char* const kFrameDevices = R"(I: Bus=0000 Vendor=0000 Product=0000 Version=0000
N: Name="pmic_pwrkey"
P: Phys=pmic_pwrkey/input0
S: Sysfs=/devices/platform/soc@0/c400000.spmi/spmi-0/0-00/c400000.spmi:pmic@0:pon@1300/c400000.spmi:pmic@0:pon@1300:pwrkey/input/input0
U: Uniq=
H: Handlers=kbd event0 qcom_pon_combo_timer_listener 
B: PROP=0
B: EV=3
B: KEY=10000000000000 0

I: Bus=0018 Vendor=0000 Product=0000 Version=0000
N: Name="als31300"
P: Phys=
S: Sysfs=/devices/platform/soc@0/ac0000.geniqup/a90000.i2c/i2c-8/8-006c/input/input2
U: Uniq=
H: Handlers=js0 event2 
B: PROP=0
B: EV=9
B: ABS=10000000007

I: Bus=0005 Vendor=3434 Product=0610 Version=0132
N: Name="Keychron Q1 Pro Keyboard"
P: Phys=00:11:22:33:44:55
S: Sysfs=/devices/virtual/misc/uhid/0005:3434:0610.0001/input/input60
U: Uniq=aa:aa:aa:00:00:01
H: Handlers=sysrq kbd leds event5 qcom_pon_combo_timer_listener 
B: PROP=0
B: EV=12001f
B: KEY=3f00733fff 0 0 483ffff17aff32d bfd4444600000000 1 130ff38b17d007 ffff7bfad9415fff ffbeffdfffefffff fffffffffffffffe
B: REL=1040
B: ABS=100000000
B: MSC=10
B: LED=1f

I: Bus=0005 Vendor=3434 Product=0610 Version=0132
N: Name="Keychron Q1 Pro Mouse"
P: Phys=00:11:22:33:44:55
S: Sysfs=/devices/virtual/misc/uhid/0005:3434:0610.0001/input/input61
U: Uniq=aa:aa:aa:00:00:01
H: Handlers=event6 qcom_pon_combo_timer_listener 
B: PROP=0
B: EV=17
B: KEY=1f0000 0 0 0 0
B: REL=1943
B: MSC=10

I: Bus=0005 Vendor=046d Product=b023 Version=0015
N: Name="MX Master 3 Keyboard"
P: Phys=00:11:22:33:44:55
S: Sysfs=/devices/virtual/misc/uhid/0005:046D:B023.0003/input/input65
U: Uniq=bb:bb:bb:00:00:02
H: Handlers=sysrq kbd event7 qcom_pon_combo_timer_listener 
B: PROP=0
B: EV=100013
B: KEY=1000000000007 ff800000000007ff febeffdfffefffff fffffffffffffffe
B: MSC=10

I: Bus=0005 Vendor=046d Product=b023 Version=0015
N: Name="MX Master 3 Mouse"
P: Phys=00:11:22:33:44:55
S: Sysfs=/devices/virtual/misc/uhid/0005:046D:B023.0003/input/input66
U: Uniq=bb:bb:bb:00:00:02
H: Handlers=event8 qcom_pon_combo_timer_listener 
B: PROP=0
B: EV=17
B: KEY=ffff0000 0 0 0 0
B: REL=1943
B: MSC=10
)";

// The same Frame with only the keyboard: the Keychron's mouse node alone.
std::string KeychronOnly() {
    const std::string all = kFrameDevices;
    return all.substr(0, all.find("I: Bus=0005 Vendor=046d"));
}

} // namespace

TEST_CASE("Mouse: a Bluetooth mouse with no mouse handler is found", "[frame_xr]") {
    const std::vector<MouseCandidate> all = ClassifyInputDevices(kFrameDevices);
    // The keyboard (relative wheels only), its mouse node, the MX Master's mouse node; the
    // power key, the sensor and the MX Master's keyboard node are not pointers at all.
    REQUIRE(all.size() == 3);
    CHECK(all[0].info.name == "Keychron Q1 Pro Keyboard");
    CHECK(all[0].verdict == MouseVerdict::NoMotion);
    CHECK(all[1].info.name == "Keychron Q1 Pro Mouse");
    CHECK(all[1].verdict == MouseVerdict::Companion);
    CHECK(all[2].info.name == "MX Master 3 Mouse");
    CHECK(all[2].verdict == MouseVerdict::Mouse);
    CHECK(std::string{MouseVerdictText(all[2].verdict)} == "a mouse");

    const std::vector<MouseInfo> mice = ParseInputDevices(kFrameDevices);
    REQUIRE(mice.size() == 2);
    CHECK(mice[0].companion);
    CHECK(mice[0].event == "event6");
    CHECK_FALSE(mice[1].companion);
    CHECK(mice[1].event == "event8");
    CHECK(mice[1].bus == 0x05);
    CHECK(mice[1].vendor == 0x046d);
    CHECK(mice[1].product == 0xb023);
    CHECK(std::string{BusName(mice[1].bus)} == "Bluetooth");
    CHECK(mice[0].group != mice[1].group);
    CHECK(ParseRelayMice(kFrameDevices).empty());

    // Only the MX Master counts until the Keychron's node moves.
    std::vector<MouseInfo> usable = UsableMice(mice, {});
    REQUIRE(usable.size() == 1);
    CHECK(usable[0].name == "MX Master 3 Mouse");
    usable = UsableMice(mice, {mice[0].group});
    CHECK(usable.size() == 2);
}

TEST_CASE("Mouse: a keyboard's mouse node is no mouse until it moves", "[frame_xr]") {
    MouseSource src;
    src.devices = KeychronOnly();
    const std::vector<MouseInfo> mice = ParseInputDevices(src.devices);
    REQUIRE(mice.size() == 1);
    CHECK(mice[0].companion);
    // The default source has no motion to go by: no Mouse in the list.
    CHECK(src.Mice().empty());
    std::string saved;
    GamepadHub hub(src, {[&] { return saved; }, [&](const std::string& t) {
                             saved = t;
                             return true;
                         }});
    for (const DeviceInfo& d : hub.Devices(0)) {
        CHECK(d.kind != DeviceKind::Mouse);
    }
    // With the MX Master paired too, the Mouse shows under its name.
    src.devices = kFrameDevices;
    const std::vector<DeviceInfo> list = hub.Devices(2'000'000'000);
    REQUIRE(list.size() == 3); // and the Keychron's Keyboard (AzaharFrame keys)
    CHECK(list[1].kind == DeviceKind::Mouse);
    CHECK(list[1].name == "MX Master 3 Mouse");
    CHECK(list[2].kind == DeviceKind::Keyboard);
    CHECK(list[1].vendor == 0x046d);
}

TEST_CASE("Mouse: capability bitmaps and other buses", "[frame_xr]") {
    // A USB receiver's mouse (no LEDs anywhere in its group), a touchpad, Valve's, a mouse with
    // no buttons, Frametop's relay, a pointer on another bus.
    const std::string text = R"(I: Bus=0003 Vendor=046d Product=c52b Version=0111
N: Name="Logitech USB Receiver Mouse"
P: Phys=usb-xhci-hcd.1-1/input2
U: Uniq=
H: Handlers=event9
B: EV=17
B: KEY=ffff0000 0 0 0 0
B: REL=1943

I: Bus=0018 Vendor=06cb Product=7e7e Version=0100
N: Name="SYNA Touchpad"
H: Handlers=event10 mouse3
B: EV=b
B: KEY=e520 10000 0 0 0 0
B: ABS=260800000000003

I: Bus=0003 Vendor=28de Product=1205 Version=0111
N: Name="Valve Software Steam Deck Mouse"
H: Handlers=event11 mouse1
B: EV=17
B: KEY=70000 0 0 0 0
B: REL=903

I: Bus=0003 Vendor=1234 Product=0001 Version=0001
N: Name="Wheel Only Mouse"
H: Handlers=event12
B: EV=7
B: REL=3

I: Bus=0006 Vendor=4d44 Product=0001 Version=0001
N: Name="frametop virtual mouse"
H: Handlers=event13
B: EV=7
B: KEY=1f0000 0 0 0 0
B: REL=1943

I: Bus=001d Vendor=1209 Product=0002 Version=0001
N: Name="Trackball"
H: Handlers=event14
B: EV=7
B: KEY=30000 0 0 0 0
B: REL=3
)";
    const std::vector<MouseCandidate> all = ClassifyInputDevices(text);
    REQUIRE(all.size() == 6);
    CHECK(all[0].verdict == MouseVerdict::Mouse);
    CHECK(all[1].verdict == MouseVerdict::NoMotion); // the touchpad: absolute
    CHECK(all[2].verdict == MouseVerdict::Valve);
    CHECK(all[3].verdict == MouseVerdict::NoButton);
    CHECK(all[4].verdict == MouseVerdict::Relay);
    CHECK(all[5].verdict == MouseVerdict::Mouse);
    const std::vector<MouseInfo> mice = ParseInputDevices(text);
    REQUIRE(mice.size() == 2);
    CHECK(mice[0].event == "event9");
    CHECK(mice[1].name == "Trackball");
    const std::vector<MouseInfo> relay = ParseRelayMice(text);
    REQUIRE(relay.size() == 1);
    CHECK(relay[0].event == "event13");
    CHECK(ClassifyInputDevices("").empty());
}

// AzaharFrame mouse: Bottom Screen mode end to end (hub, then the touch pipeline): a plain Left
// Click touches in the frame it goes down; Right joining within the chord window lifts that touch
// and nothing touches while both are held, through the 3 s that switch the mode.
TEST_CASE("Mouse: the Left and Right chord lifts the touch and holds none", "[frame_xr]") {
    MouseSource src;
    src.raw.present = true;
    src.devices = "I: Bus=0003 Vendor=046d Product=c077\nN: Name=\"Mouse\"\n"
                  "H: Handlers=event7\nB: KEY=70000 0 0 0 0\nB: REL=3\n\n";
    std::string saved;
    GamepadHub hub(src, {[&] { return saved; }, [&](const std::string& t) {
                             saved = t;
                             return true;
                         }});
    TouchpadTouch touch;
    int64_t now = 1'000 * kMs;
    int presses = 0, releases = 0;
    bool switched = false;
    const auto frame = [&](int64_t ms) {
        now += ms * kMs;
        const MouseFrame f = hub.PollMouse(now);
        switched = switched || f.switch_mode;
        TouchpadFrame fr;
        fr.time_ns = now;
        fr.bottom_visible = true;
        if (f.mode == MouseMode::BottomScreen) {
            fr.cursor = {true, f.motion, MouseScreenGain(f.speed), f.Touch(), f.recentre};
        }
        const TouchpadResult r = touch.Update(fr);
        int p = 0, rl = 0;
        for (int i = 0; i < r.event_count; i++) {
            p += r.events[static_cast<std::size_t>(i)].type == TouchEventType::Pressed;
            rl += r.events[static_cast<std::size_t>(i)].type == TouchEventType::Released;
        }
        presses += p;
        releases += rl;
        return std::pair{p, rl};
    };
    frame(11);
    // A plain click: the touch in the same frame, no wait.
    src.raw.buttons[0] = true;
    CHECK(frame(11) == std::pair{1, 0});
    src.raw.buttons[0] = false;
    CHECK(frame(11) == std::pair{0, 1});
    frame(200);

    // Left, then Right 40 ms later: the touch Left started lifts as Right goes down.
    for (int order = 0; order < 2; order++) {
        presses = releases = 0;
        switched = false;
        const std::size_t first = order == 0 ? 0 : 1, second = 1 - first;
        src.raw.buttons[first] = true;
        frame(11);
        frame(11);
        src.raw.buttons[second] = true;
        frame(11);
        CHECK(presses == releases); // Left's touch (if it was the first) has lifted
        CHECK(presses == (order == 0 ? 1 : 0));
        const int before = presses;
        for (int i = 0; i < 300; i++) { // 3.3 s held
            frame(11);
        }
        CHECK(presses == before); // no touch while both are held
        CHECK(releases == before);
        CHECK(switched);
        src.raw.buttons = {};
        frame(11);
        frame(11);
        CHECK(presses == before);
        // Back to Bottom Screen for the next round.
        if (hub.LastMouse().mode == MouseMode::Pointer) {
            GamepadMapping m = hub.Mapping(kMouseDeviceId, {});
            m.mode = 0;
            REQUIRE(hub.SetMapping(kMouseDeviceId, m));
        }
        frame(200);
    }
}

// Mouse Mode: Trackball: rolling strokes the touch screen from the middle with nothing held, lifts
// at an edge and goes on, and lets go when the ball stops. The click aims, and taps let go.
TEST_CASE("Mouse: Trackball", "[frame_xr][mouse]") {
    TouchpadTouch t;
    int64_t now = 1'000 * kMs;
    TouchpadFrame f;
    f.bottom_visible = true;
    f.cursor.on = true;
    f.cursor.gain = 1.0f;
    f.cursor.trackball = true;
    const auto step = [&](float dx, float dy, bool click, int64_t ms = 10) {
        now += ms * kMs;
        f.time_ns = now;
        f.cursor.motion = {dx, dy};
        f.cursor.down = click;
        return t.Update(f);
    };
    REQUIRE(step(0, 0, false).event_count == 0);

    SECTION("rolls") {
        f.bottom_visible = GENERATE(true, false); // a hidden screen is rolled on too
        TouchpadResult r = step(4, 0, false);
        REQUIRE(r.event_count == 1);
        CHECK(r.events[0].type == TouchEventType::Pressed);
        CHECK(r.events[0].x == Approx(160.0f));
        CHECK(r.events[0].y == Approx(120.0f));
        CHECK(r.cursor.visible == f.bottom_visible); // no dot in mid-air
        r = step(4, -3, false);
        REQUIRE(r.event_count == 1);
        CHECK(r.events[0].type == TouchEventType::Moved);
        CHECK(r.events[0].x == Approx(164.0f));
        CHECK(r.events[0].y == Approx(117.0f));
        // A slow roll has frames with no counts: still one stroke.
        CHECK(step(0, 0, false, 60).event_count == 0);
        r = step(1, 0, false, 50);
        REQUIRE(r.event_count == 1);
        CHECK(r.events[0].type == TouchEventType::Moved);
        // The ball stops: the touch lets go, and the next roll starts at the middle.
        r = step(0, 0, false, 130);
        REQUIRE(r.event_count == 1);
        CHECK(r.events[0].type == TouchEventType::Released);
        r = step(-3, 0, false);
        REQUIRE(r.event_count == 1);
        CHECK(r.events[0].type == TouchEventType::Pressed);
        CHECK(r.events[0].x == Approx(160.0f));
    }

    SECTION("goes on past an edge") {
        int presses = 0, releases = 0;
        for (int i = 0; i < 100; i++) { // 1 s, 2000 pixels to the right
            const TouchpadResult r = step(20, 0, false);
            for (int e = 0; e < r.event_count; e++) {
                const TouchEvent& ev = r.events[static_cast<std::size_t>(e)];
                presses += ev.type == TouchEventType::Pressed;
                releases += ev.type == TouchEventType::Released;
                if (ev.type != TouchEventType::Released) {
                    CHECK(ev.x >= 160.0f);
                    CHECK(ev.x <= 160.0f + TrackballStroke::kReachPx + 0.01f);
                }
            }
        }
        CHECK(presses >= 5);
        CHECK(presses - releases >= 0);
        CHECK(presses - releases <= 1);
    }

    SECTION("a hard spin is strokes, not taps") {
        REQUIRE(step(-300, 400, false).event_count == 1); // 0.5 s of it, 100 times too fast
        int moves = 0, releases = 0;
        for (int i = 0; i < 50; i++) {
            const TouchpadResult r = step(-300, 400, false);
            for (int e = 0; e < r.event_count; e++) {
                const TouchEvent& ev = r.events[static_cast<std::size_t>(e)];
                moves += ev.type == TouchEventType::Moved;
                releases += ev.type == TouchEventType::Released;
                if (ev.type != TouchEventType::Released) {
                    CHECK(std::hypot(ev.x - 160.0f, ev.y - 120.0f) <=
                          TrackballStroke::kReachPx + 0.01f);
                }
            }
        }
        CHECK(releases >= 2);
        CHECK(moves >= releases * 9);
    }

    SECTION("the click aims, then taps") {
        REQUIRE(step(4, 0, false).event_count == 1);
        // Pressed during a roll: the stroke ends, and moving touches nothing.
        TouchpadResult r = step(0, 0, true);
        REQUIRE(r.event_count == 1);
        CHECK(r.events[0].type == TouchEventType::Released);
        r = step(-100, 50, true);
        CHECK(r.event_count == 0);
        CHECK(r.cursor.visible);
        CHECK(r.cursor.px == Approx(60.0f));
        CHECK(r.cursor.py == Approx(170.0f));
        // Let go: a tap there, held as long as a game needs, and motion doesn't drag it.
        r = step(2, 0, false);
        REQUIRE(r.event_count == 1);
        CHECK(r.events[0].type == TouchEventType::Pressed);
        CHECK(r.events[0].x == Approx(60.0f));
        CHECK(r.events[0].y == Approx(170.0f));
        CHECK(step(2, 0, false, 40).event_count == 0);
        r = step(0, 0, false, 50);
        REQUIRE(r.event_count == 1);
        CHECK(r.events[0].type == TouchEventType::Released);
        // A plain click taps the same place again.
        CHECK(step(0, 0, true).event_count == 0);
        r = step(0, 0, false);
        REQUIRE(r.event_count == 1);
        CHECK(r.events[0].x == Approx(60.0f));
        // Then a roll starts at the middle.
        step(0, 0, false, 140);
        r = step(5, 0, false);
        REQUIRE(r.event_count == 1);
        CHECK(r.events[0].x == Approx(160.0f));
    }

    SECTION("a tap near the middle isn't dragged off by a ball still turning") {
        step(0, 0, true);
        step(-20, 0, true);
        TouchpadResult r = step(2, 0, false);
        REQUIRE(r.event_count == 1);
        CHECK(r.events[0].type == TouchEventType::Pressed);
        CHECK(r.events[0].x == Approx(140.0f));
        std::vector<TouchEvent> events;
        for (int i = 0; i < 15; i++) {
            r = step(2, 0, false);
            for (int e = 0; e < r.event_count; e++) {
                events.push_back(r.events[static_cast<std::size_t>(e)]);
            }
        }
        REQUIRE(events.size() >= 2);
        CHECK(events[0].type == TouchEventType::Released);
        CHECK(events[1].type == TouchEventType::Pressed);
        CHECK(events[1].x == Approx(160.0f));
    }

    SECTION("a click held from before taps nothing") {
        t.Reset();
        CHECK(step(0, 0, true).event_count == 0);
        CHECK(step(0, 0, false).event_count == 0);
    }
}

// Left and Right Click held switch to Pointer and back to the mode in use before; it is saved.
TEST_CASE("Mouse: the mode's switch keeps Trackball", "[frame_xr][mouse]") {
    CHECK(MouseModeFrom(2) == MouseMode::Trackball);
    CHECK(MouseModeFrom(3) == MouseMode::BottomScreen);
    CHECK(MouseModeFrom(-1) == MouseMode::BottomScreen);
    MouseSource src;
    src.raw.present = true;
    std::string saved;
    const GamepadStorage storage{[&] { return saved; }, [&](const std::string& text) {
                                     saved = text;
                                     return true;
                                 }};
    GamepadHub hub(src, storage);
    int64_t now = 1'000 * kMs;
    GamepadMapping m = hub.Mapping(kMouseDeviceId, {});
    m.mode = static_cast<uint8_t>(MouseMode::Trackball);
    REQUIRE(hub.SetMapping(kMouseDeviceId, m));
    CHECK(hub.PollMouse(now).mode == MouseMode::Trackball);
    const auto hold = [&] {
        src.raw.buttons[0] = src.raw.buttons[1] = true;
        for (int i = 0; i < 32; i++) {
            hub.PollMouse(now += 100 * kMs);
        }
        src.raw.buttons = {};
        return hub.PollMouse(now += 100 * kMs).mode;
    };
    CHECK(hold() == MouseMode::Pointer);
    CHECK(hold() == MouseMode::Trackball);
    GamepadHub again(src, storage);
    CHECK(again.PollMouse(now).mode == MouseMode::Trackball);
}

// The feed of Windows and the standalone headsets: whole counts, the rest kept.
TEST_CASE("Mouse: the feed", "[frame_xr][mouse]") {
    MouseFeed::Present(true, "Trackball");
    const MouseRaw before = MouseFeed::Read();
    CHECK(before.present);
    CHECK(MouseFeed::Name() == "Trackball");
    MouseFeed::Move(0.6f, -1.5f);
    MouseFeed::Move(0.6f, -1.5f);
    MouseFeed::Wheel(0.5f);
    MouseFeed::Wheel(0.5f);
    MouseFeed::Wheel(-2.0f);
    MouseFeed::Buttons(0b10001);
    MouseRaw now = MouseFeed::Read();
    CHECK(now.x - before.x == 1);
    CHECK(now.y - before.y == -3);
    CHECK(now.wheel_up - before.wheel_up == 1);
    CHECK(now.wheel_down - before.wheel_down == 2);
    CHECK(now.buttons == std::array<bool, kNumMouseButtons>{true, false, false, false, true});
    MouseFeed::Present(false, "");
    now = MouseFeed::Read();
    CHECK_FALSE(now.present);
    CHECK(now.buttons == std::array<bool, kNumMouseButtons>{});
}

// AzaharFrame fixes7: Aim Only While Pressed: the cursor waits at the middle, its motion
// ignored; the click touches there and drags from there; let go, it is back at the middle.
// Recentre at Edge still works during the drag.
TEST_CASE("Mouse: Aim Only While Pressed", "[frame_xr][reticle]") {
    TouchpadTouch t;
    int64_t now = 1'000 * kMs;
    TouchpadFrame f;
    f.bottom_visible = true;
    f.cursor = {true, {}, 1.0f, false, true, true};
    const auto step = [&](float dx, float dy, bool down, int64_t ms = 10) {
        now += ms * kMs;
        f.time_ns = now;
        f.cursor.motion = {dx, dy};
        f.cursor.down = down;
        return t.Update(f);
    };
    TouchpadResult r = step(0, 0, false);
    CHECK(r.cursor.px == Approx(160.0f));
    CHECK(r.cursor.py == Approx(120.0f));
    // Moving without the click: still at the middle, no touch.
    r = step(-80, 40, false);
    CHECK(r.event_count == 0);
    CHECK(r.cursor.px == Approx(160.0f));
    CHECK(r.cursor.py == Approx(120.0f));
    // The click touches at the middle, even with motion in that frame.
    r = step(30, 30, true);
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Pressed);
    CHECK(r.events[0].x == Approx(160.0f));
    CHECK(r.events[0].y == Approx(120.0f));
    // Held: it drags from there.
    r = step(10, -5, true);
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Moved);
    CHECK(r.events[0].x == Approx(170.0f));
    CHECK(r.events[0].y == Approx(115.0f));
    // Recentre at Edge still lifts at the edge and touches again at the middle.
    r = step(200, 0, true);
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Released);
    step(0, 0, true, 20);
    r = step(0, 0, true, 40);
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Pressed);
    CHECK(r.events[0].x == Approx(160.0f));
    r = step(-20, 0, true);
    CHECK(r.events[0].x == Approx(140.0f));
    // Let go: lifted, and back at the middle.
    r = step(-20, 0, false);
    REQUIRE(r.event_count == 1);
    CHECK(r.events[0].type == TouchEventType::Released);
    CHECK(r.cursor.px == Approx(160.0f));
    CHECK(r.cursor.py == Approx(120.0f));
    // Off: the mouse moves the cursor as before.
    f.cursor.center_until_pressed = false;
    r = step(-20, 10, false);
    CHECK(r.cursor.px == Approx(140.0f));
    CHECK(r.cursor.py == Approx(130.0f));
}
