// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame remap: Edit Controls (frame_xr/menu/remap.h, edit_devices.h, ds_drawing.h): the
// state machine (a 3DS button listens, a device's button press gives it that control), the
// devices' button names, and the Controls tab's edit screen (AzaharFrame padsui).

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <set>
#include <vector>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "frame_xr/input/key_names.h"
#include "frame_xr/input/mouse.h"
#include "frame_xr/menu/ds_drawing.h"
#include "frame_xr/menu/edit_devices.h"
#include "frame_xr/menu/remap.h"
#include "frame_xr/menu/tab_menu.h"

using namespace FrameXr::Menu;
using FrameXr::Input::Control;

namespace {

constexpr int C(Control c) {
    return static_cast<int>(c);
}

namespace B = DsButton;

// The default profile: each button on the control of the same name.
RemapTable Defaults() {
    RemapTable t;
    t.fill(-1);
    t[B::A] = C(Control::A);
    t[B::B] = C(Control::B);
    t[B::X] = C(Control::X);
    t[B::Y] = C(Control::Y);
    t[B::Up] = C(Control::DpadUp);
    t[B::Down] = C(Control::DpadDown);
    t[B::Left] = C(Control::DpadLeft);
    t[B::Right] = C(Control::DpadRight);
    t[B::L] = C(Control::BumperL);
    t[B::R] = C(Control::BumperR);
    t[B::Start] = C(Control::Menu);
    t[B::Select] = C(Control::View);
    t[B::ZL] = C(Control::TriggerL);
    t[B::ZR] = C(Control::TriggerR);
    return t;
}

Remap Started(RemapSource source = RemapSource::Frame) {
    Remap r;
    r.Begin(Defaults(), Defaults(), source);
    return r;
}

} // namespace

TEST_CASE("Remap: edit mode starts idle and ends with Done", "[frame_xr]") {
    Remap r;
    REQUIRE_FALSE(r.Editing());
    REQUIRE(r.Choose(B::A) == Remap::Event::None); // not editing
    r.Begin(Defaults(), Defaults());
    REQUIRE(r.Editing());
    REQUIRE(r.Source() == RemapSource::Frame);
    REQUIRE(r.Listening() == -1);
    REQUIRE(r.Done() == Remap::Event::Done);
    REQUIRE_FALSE(r.Editing());
}

TEST_CASE("Remap: a 3DS button listens, a press gives it that control, the other swaps", "[frame_xr]") {
    Remap r = Started();
    // 3DS Y takes the Frame's right bumper, which R had: R takes Y's old control.
    REQUIRE(r.Choose(B::Y) == Remap::Event::Listening);
    REQUIRE(r.Listening() == B::Y);
    REQUIRE(r.Press(C(Control::BumperR)) == Remap::Event::Swapped);
    REQUIRE(r.Listening() == -1);
    REQUIRE(r.Table()[B::Y] == C(Control::BumperR));
    REQUIRE(r.Table()[B::R] == C(Control::Y));
    REQUIRE(r.Table()[B::A] == C(Control::A)); // the rest stays
}

TEST_CASE("Remap: a control no 3DS button had just moves", "[frame_xr]") {
    RemapTable t = Defaults();
    t[B::Start] = -1; // nothing on Menu
    Remap r;
    r.Begin(t, Defaults());
    r.Choose(B::Select);
    REQUIRE(r.Press(C(Control::Menu)) == Remap::Event::Moved);
    REQUIRE(r.Table()[B::Select] == C(Control::Menu));
    REQUIRE(RemapButtonsOn(r.Table(), C(Control::View)) == 0); // View drives nothing now
    // Home had nothing: taking another's control leaves that one with nothing (Moved).
    r.Choose(B::Home);
    REQUIRE(r.Press(C(Control::A)) == Remap::Event::Moved);
    REQUIRE(r.Table()[B::Home] == C(Control::A));
    REQUIRE(r.Table()[B::A] == -1);
}

TEST_CASE("Remap: a control on two 3DS buttons swaps on both", "[frame_xr]") {
    RemapTable t = Defaults();
    t[B::Start] = C(Control::X); // X drives X and Start
    Remap r;
    r.Begin(t, Defaults());
    r.Choose(B::A);
    REQUIRE(r.Press(C(Control::X)) == Remap::Event::Swapped);
    REQUIRE(r.Table()[B::A] == C(Control::X));
    REQUIRE(r.Table()[B::X] == C(Control::A));
    REQUIRE(r.Table()[B::Start] == C(Control::A));
}

TEST_CASE("Remap: the control it has, or one that cannot be used, does not move", "[frame_xr]") {
    Remap r = Started();
    r.Choose(B::A);
    SECTION("its own control cancels") {
        REQUIRE(r.Press(C(Control::A)) == Remap::Event::Cancelled);
        REQUIRE(r.Listening() == -1);
        REQUIRE(r.Table() == Defaults());
    }
    SECTION("a Frame grip or stick click keeps listening") {
        REQUIRE(r.Press(C(Control::GripL)) == Remap::Event::None);
        REQUIRE(r.Press(C(Control::StickClickR)) == Remap::Event::None);
        REQUIRE(r.Listening() == B::A);
        REQUIRE(r.Table() == Defaults());
    }
    SECTION("a Frame trigger is no source either (it clicks the beam)") {
        REQUIRE(r.Press(C(Control::TriggerL)) == Remap::Event::None);
        REQUIRE(r.Listening() == B::A);
    }
}

TEST_CASE("Remap: a gamepad's triggers, paddles and stick clicks can be used", "[frame_xr]") {
    Remap r = Started(RemapSource::Pad);
    REQUIRE(r.Source() == RemapSource::Pad);
    for (const Control c : {Control::TriggerL, Control::GripR, Control::StickClickL}) {
        REQUIRE(Remap::Listenable(C(c), RemapSource::Pad));
        REQUIRE_FALSE(Remap::Listenable(C(c), RemapSource::Frame));
    }
    REQUIRE_FALSE(Remap::Listenable(-1, RemapSource::Pad));
    REQUIRE_FALSE(Remap::Listenable(FrameXr::Input::kNumControls, RemapSource::Pad));
    r.Choose(B::Home);
    REQUIRE(r.Press(C(Control::StickClickL)) == Remap::Event::Moved);
    REQUIRE(r.Table()[B::Home] == C(Control::StickClickL));
    r.Choose(B::A);
    REQUIRE(r.Press(C(Control::TriggerR)) == Remap::Event::Swapped);
    REQUIRE(r.Table()[B::A] == C(Control::TriggerR));
    REQUIRE(r.Table()[B::ZR] == C(Control::A));
}

TEST_CASE("Remap: only the 3DS's own buttons can listen", "[frame_xr]") {
    Remap r = Started();
    for (const int b : std::initializer_list<int>{12, 13, 17, -1, 21, 31, 34}) { // Debug, GPIO14, Power
        REQUIRE_FALSE(Remap::Editable(b));
        REQUIRE(r.Choose(b) == Remap::Event::None);
        REQUIRE(r.Listening() == -1);
    }
    for (const int b : {B::A, B::Up, B::L, B::ZR, B::Start, B::Select, B::Home, B::MicBlow,
                        B::QuickMenu, B::TurnPage}) {
        REQUIRE(Remap::Editable(b));
    }
    // A press while nothing listens does nothing.
    REQUIRE(r.Press(C(Control::A)) == Remap::Event::None);
    REQUIRE(r.Table() == Defaults());
}

TEST_CASE("Remap: Cancel, another 3DS button, and the timeout", "[frame_xr]") {
    Remap r = Started();
    r.Choose(B::X);
    REQUIRE(r.Cancel() == Remap::Event::Cancelled);
    REQUIRE(r.Cancel() == Remap::Event::None);
    REQUIRE(r.Table() == Defaults());

    r.Choose(B::X);
    REQUIRE(r.Choose(B::Y) == Remap::Event::Listening); // switches
    REQUIRE(r.Listening() == B::Y);
    REQUIRE(r.Choose(B::Y) == Remap::Event::Cancelled); // the same again

    r.Choose(B::X);
    REQUIRE(r.Tick(Remap::kListenSeconds * 0.5f) == Remap::Event::None);
    REQUIRE(r.Listening() == B::X);
    REQUIRE(r.Tick(Remap::kListenSeconds * 0.6f) == Remap::Event::Cancelled);
    REQUIRE(r.Listening() == -1);
    REQUIRE(r.Tick(100.0f) == Remap::Event::None);
}

// AzaharFrame input2: "Press a Button..." counts 3, 2, 1 once nothing came for 3 s, then closes
// with the binding as it was.
TEST_CASE("Remap: the listening timeout counts down and keeps the binding", "[frame_xr]") {
    Remap r = Started();
    r.Choose(B::X);
    CHECK(r.View().countdown == 0);
    // Frames of 1/90 s: quiet for the first 3 s.
    float t = 0.0f;
    const auto run_to = [&](float until) {
        Remap::Event e = Remap::Event::None;
        while (t + 1.0f / 90.0f <= until && e == Remap::Event::None) {
            e = r.Tick(1.0f / 90.0f);
            t += 1.0f / 90.0f;
        }
        return e;
    };
    CHECK(run_to(2.9f) == Remap::Event::None);
    CHECK(r.View().countdown == 0);
    uint32_t rev = r.View().rev;
    CHECK(run_to(3.1f) == Remap::Event::None);
    CHECK(r.View().countdown == 3);
    CHECK(r.View().rev != rev); // the snackbar redraws with the number
    CHECK(run_to(4.1f) == Remap::Event::None);
    CHECK(r.View().countdown == 2);
    CHECK(run_to(5.1f) == Remap::Event::None);
    CHECK(r.View().countdown == 1);
    CHECK(r.Listening() == B::X);
    CHECK(run_to(6.5f) == Remap::Event::Cancelled);
    CHECK(t == Catch::Approx(Remap::kListenSeconds).margin(0.02));
    CHECK(r.Listening() == -1);
    CHECK(r.View().countdown == 0);
    CHECK(r.Table() == Defaults()); // nothing assigned, nothing cleared
    // A press during the countdown still binds, and the number goes.
    r.Choose(B::X);
    r.Tick(4.0f);
    CHECK(r.View().countdown == 2);
    CHECK(r.Press(C(Control::Y)) == Remap::Event::Swapped);
    CHECK(r.View().countdown == 0);
}

// AzaharFrame input2: the pointer's select (the mouse's Left Click in Pointer mode) is never
// taken as the binding: the owner clicked a chip, then Cancel, and Left Click became the D-pad's
// Up, which left the mouse unable to click anything.
TEST_CASE("Remap: the pointer's select is never the answer", "[frame_xr]") {
    using FrameXr::Input::MouseInput;
    const int left = static_cast<int>(MouseInput::LeftClick);
    const int right = static_cast<int>(MouseInput::RightClick);
    RemapTable mouse;
    mouse.fill(-1);
    mouse[B::A] = static_cast<int8_t>(right);
    Remap r;
    r.Begin(mouse, mouse, RemapSource::Mouse, kDefaultSticks, kDefaultSticks,
            {static_cast<int8_t>(left), static_cast<int8_t>(MouseInput::MiddleClick)},
            {static_cast<int8_t>(left), static_cast<int8_t>(MouseInput::MiddleClick)});
    // Pointer mode: Left Click clicks the menu, so it never binds, however late.
    r.SetPointerSelect(left, true);
    r.Choose(B::Up);
    CHECK(r.IgnoresPress(left));
    CHECK(r.Press(left) == Remap::Event::None);
    r.Tick(2.0f);
    CHECK(r.Press(left) == Remap::Event::None);
    CHECK(r.Listening() == B::Up);
    CHECK(r.Extras()[0] == left); // still the touch, so still the pointer's click
    CHECK_FALSE(r.IgnoresPress(right));
    CHECK(r.Press(right) == Remap::Event::Moved); // another button binds as before
    CHECK(r.Table()[B::Up] == right);
    CHECK(r.Table()[B::A] == -1);
    // Bottom Screen mode: the same button binds, but not in the first 300 ms.
    r.SetPointerSelect(left, false);
    r.Choose(B::Down);
    CHECK(r.Press(left) == Remap::Event::None);
    r.Tick(0.2f);
    CHECK(r.Press(left) == Remap::Event::None);
    r.Tick(0.11f);
    CHECK_FALSE(r.IgnoresPress(left));
    CHECK(r.Press(left) != Remap::Event::None);
    CHECK(r.Table()[B::Down] == left);
    // No select (a gamepad, the Frame): nothing is held back.
    r.SetPointerSelect(-1, true);
    r.Choose(B::L);
    CHECK_FALSE(r.IgnoresPress(-1));
    CHECK(r.Press(right) != Remap::Event::None);
}

TEST_CASE("Remap: Reset to Default restores the device's default and stops listening", "[frame_xr]") {
    Remap r = Started();
    r.Choose(B::A);
    r.Press(C(Control::X));
    REQUIRE(r.Table() != Defaults());
    r.Choose(B::B);
    REQUIRE(r.Reset() == Remap::Event::Reset);
    REQUIRE(r.Table() == Defaults());
    REQUIRE(r.Listening() == -1);
    REQUIRE(r.Editing());
    // Another device: Begin again with its own table.
    r.Choose(B::A);
    r.Begin(PositionalPadTable(), PositionalPadTable(), RemapSource::Pad);
    REQUIRE(r.Listening() == -1);
    REQUIRE(r.Table() == PositionalPadTable());
    REQUIRE(r.Source() == RemapSource::Pad);
}

TEST_CASE("Remap: every change bumps the revision, so the menu redraws", "[frame_xr]") {
    Remap r = Started();
    uint32_t rev = r.View().rev;
    r.Choose(B::A);
    REQUIRE(r.View().rev != rev);
    rev = r.View().rev;
    r.Press(C(Control::X));
    REQUIRE(r.View().rev != rev);
    rev = r.View().rev;
    r.Done();
    REQUIRE(r.View().rev != rev);
    REQUIRE_FALSE(r.View().editing);
}

TEST_CASE("Edit Controls: each device's buttons by its own names", "[frame_xr]") {
    // The Frame by position: the Frame's B drives Control::A, so the 3DS's A shows "B".
    CHECK(SourceName(ButtonNames::Frame, C(Control::A), true) == "B");
    CHECK(SourceName(ButtonNames::Frame, C(Control::A), false) == "A");
    CHECK(SourceName(ButtonNames::Frame, C(Control::BumperL)) == "Left Bumper");
    CHECK(SourceName(ButtonNames::Frame, -1).empty());
    // AzaharVR: PC controllers name their triggers (L, R), grips (ZL, ZR), Select's and Start's
    // buttons by label
    CHECK(SourceName(ButtonNames::PcVr, C(Control::BumperL)) == "Left Trigger");
    CHECK(SourceName(ButtonNames::PcVr, C(Control::BumperR)) == "Right Trigger");
    CHECK(SourceName(ButtonNames::PcVr, C(Control::TriggerL)) == "Left Grip");
    CHECK(SourceName(ButtonNames::PcVr, C(Control::TriggerR)) == "Right Grip");
    CHECK(SourceName(ButtonNames::PcVr, C(Control::View)) == "Right Stick Click");
    CHECK(SourceName(ButtonNames::PcVr, C(Control::Menu)) == "Menu");
    CHECK(SourceName(ButtonNames::PcVrIndex, C(Control::Menu)) == "Right Trackpad");
    CHECK(SourceName(ButtonNames::PcVr, C(Control::A), true) == "A");
    const ButtonNames ds4 = NamesFor(4, false);
    CHECK(ds4 == ButtonNames::DualShock);
    CHECK(SourceName(ds4, C(Control::A)) == "Cross");
    CHECK(SourceName(ds4, C(Control::B)) == "Circle");
    CHECK(SourceName(ds4, C(Control::X)) == "Square");
    CHECK(SourceName(ds4, C(Control::Y)) == "Triangle");
    CHECK(SourceName(ds4, C(Control::TriggerL)) == "L2");
    CHECK(SourceName(ds4, C(Control::View)) == "Share");
    CHECK(SourceName(NamesFor(7, false), C(Control::View)) == "Create");
    CHECK(SourceName(NamesFor(2, false), C(Control::BumperR)) == "RB");
    CHECK(SourceName(NamesFor(2, false), C(Control::View)) == "View");
    // A Switch pad: by label as SDL reports it, by position behind Steam Input.
    CHECK(SourceName(NamesFor(5, false), C(Control::A)) == "A");
    CHECK(SourceName(NamesFor(5, true), C(Control::A)) == "B");
    CHECK(SourceName(NamesFor(5, false), C(Control::Menu)) == "Plus");
    CHECK(SourceName(NamesFor(100, false), C(Control::GripL)) == "Left Grip");
    CHECK(SourceName(NamesFor(0, false), C(Control::GripL)) == "Left Paddle");
    CHECK(StickRouteName(0) == "Left Stick");
    CHECK(StickRouteName(1) == "Right Stick");
    CHECK(StickRouteName(FrameXr::Input::EncodeStickRoute({1, false, false, true})) ==
          "Right Stick Flipped");
    CHECK(StickRouteName(-1).empty());
    // The positional default: the right button is the 3DS's A.
    const RemapTable p = PositionalPadTable();
    CHECK(SourceName(ds4, p[B::A]) == "Circle");
    CHECK(SourceName(ds4, p[B::B]) == "Cross");
    CHECK(p[B::Home] == -1);
}

TEST_CASE("Edit Controls: the 3DS drawing keeps every input inside it", "[frame_xr]") {
    const DsDrawing d = PlaceDs({100.0f, 50.0f, 700.0f, 400.0f});
    CHECK(d.box.H() == 350.0f); // height bound
    CHECK(d.box.Cx() == 400.0f);
    for (const int t : std::initializer_list<int>{B::A, B::B, B::X, B::Y, B::Up, B::Down, B::Left,
                                                  B::Right, B::L, B::R, B::Start, B::Select, B::ZL,
                                                  B::ZR, B::Home, kDsCirclePad, kDsCStick}) {
        const DsPoint p = d.Anchor(t);
        CHECK(d.box.Contains(p.x, p.y));
    }
    const Rect bs = d.BottomScreen();
    CHECK(bs.W() / bs.H() > 1.25f); // 4:3
    CHECK(bs.W() / bs.H() < 1.42f);
    CHECK(d.box.Contains(bs.x0, bs.y0));
}

TEST_CASE("Edit Controls: the Game Boy Advance drawing keeps every input inside it",
          "[frame_xr]") {
    using Common::AltCore::CoreKind;
    CHECK(DrawnFor(CoreKind::GBA) == DrawnConsole::Gba);
    CHECK(DrawnFor(CoreKind::GB) == DrawnConsole::Gba);
    for (const CoreKind kind : {CoreKind::N3DS, CoreKind::NDS, CoreKind::DSi}) {
        CHECK(DrawnFor(kind) == DrawnConsole::Ds);
    }
    const DsDrawing d = PlaceDs({100.0f, 50.0f, 400.0f, 400.0f}, DrawnConsole::Gba);
    CHECK(d.box.W() == 300.0f); // width bound
    CHECK(d.box.Cy() == 225.0f);
    std::vector<DsPoint> at;
    for (const int t : std::initializer_list<int>{B::A, B::B, B::Up, B::Down, B::Left, B::Right,
                                                  B::L, B::R, B::Start, B::Select}) {
        const DsPoint p = d.Anchor(t);
        INFO("button " << t);
        CHECK(d.box.Contains(p.x, p.y));
        CHECK(d.Radius(t) > 0.0f);
        for (const DsPoint& q : at) { // a dot of its own
            CHECK(std::hypot(p.x - q.x, p.y - q.y) > 6.0f);
        }
        at.push_back(p);
    }
    CHECK(d.Anchor(B::X).x == d.Anchor(B::A).x); // Auto Fire A
    CHECK(d.Anchor(B::Y).x == d.Anchor(B::B).x);
    CHECK(d.Anchor(B::L).x < d.Anchor(B::R).x);
    CHECK(d.Anchor(B::B).x < d.Anchor(B::A).x);
}

namespace {

struct EditScreen {
    TabMenu menu;
    Kit kit{1.0f};
    frame_xr::ui::Canvas canvas;
    MenuModel m;
    MenuView v;

    EditScreen() {
        EditDevice frame;
        frame.name = "Frame Controllers";
        frame.mapping = Defaults();
        EditDevice pad;
        pad.name = "DualShock 4";
        pad.kind = DeviceKind::Gamepad;
        pad.names = ButtonNames::DualShock;
        pad.has_touchpad = true;
        pad.mapping = PositionalPadTable();
        EditDevice mouse;
        mouse.name = "Mouse";
        mouse.kind = DeviceKind::Mouse;
        mouse.names = ButtonNames::Mouse; // AzaharFrame padsui: as the mouse's default
        mouse.sticks = {-1, -1};
        mouse.mapping[B::A] = 1;
        mouse.mapping[B::L] = 3;
        mouse.mapping[B::R] = 4;
        mouse.extras = {0, 2};
        m.devices.list = {frame, pad, mouse};
        v.tab = Tab::Controls;
        v.remap.editing = true;
    }
    void Draw() {
        canvas.Init(static_cast<int>(kPanelW), static_cast<int>(kPanelH));
        kit.Begin(canvas);
        menu.Draw(kit, m, v);
    }
    bool Has(Id id, int index) const {
        return std::any_of(menu.Hits().begin(), menu.Hits().end(),
                           [&](const auto& h) { return h.t.id == id && h.t.index == index; });
    }
};

} // namespace

TEST_CASE("Edit Controls: a chip on every 3DS button, the devices, Cancel only while listening",
          "[frame_xr]") {
    EditScreen s;
    s.Draw();
    for (const int b : {B::A, B::B, B::X, B::Y, B::Up, B::Down, B::Left, B::Right, B::L, B::R, B::Start,
                        B::Select, B::ZL, B::ZR, B::Home}) {
        CHECK(s.Has(Id::RemapChip, b));
    }
    CHECK(s.Has(Id::RemapChip, kDsCirclePad));
    CHECK(s.Has(Id::RemapChip, kDsCStick));
    CHECK(s.Has(Id::EditDevice, 0));
    CHECK(s.Has(Id::EditDevice, 1));
    CHECK(s.Has(Id::EditDevice, 2));
    CHECK(s.Has(Id::RemapDone, -1));
    CHECK(s.Has(Id::RemapReset, -1));
    CHECK_FALSE(s.Has(Id::RemapCancel, -1));
    CHECK_FALSE(s.Has(Id::TouchpadTouch, 0)); // the Frame controllers: no pointer here
    CHECK_FALSE(s.Has(Id::EditControls, -1)); // not in edit mode's own screen
    CHECK_FALSE(s.Has(Id::ControlsPage, 0));

    // Every target is at least 48 dp tall, none overlap, all inside the panel.
    const auto& hits = s.menu.Hits();
    for (std::size_t i = 0; i < hits.size(); i++) {
        const Rect& a = hits[i].r;
        if (hits[i].t.id == Id::RemapChip || hits[i].t.id == Id::EditDevice) {
            CHECK(a.H() >= 48.0f - 0.01f);
            CHECK(a.x0 >= 104.0f);
            CHECK(a.x1 <= kPanelW - 12.0f);
            for (std::size_t j = i + 1; j < hits.size(); j++) {
                const Rect& b = hits[j].r;
                if (hits[j].t.id != Id::RemapChip && hits[j].t.id != Id::EditDevice) {
                    continue;
                }
                const bool apart = a.x1 <= b.x0 || b.x1 <= a.x0 || a.y1 <= b.y0 + 0.01f ||
                                   b.y1 <= a.y0 + 0.01f;
                CHECK(apart);
            }
        }
    }

    s.v.remap.listening = B::X;
    s.Draw();
    CHECK(s.Has(Id::RemapCancel, -1));
    CHECK_FALSE(s.Has(Id::EditDevice, 0)); // the snackbar is where the devices were
}

TEST_CASE("Edit Controls: GBA and Game Boy games have their own buttons", "[frame_xr]") {
    for (const bool game_boy : {false, true}) {
        for (const int device : {0, 1, 2}) {
            EditScreen s;
            s.m.core = game_boy ? Common::AltCore::Capabilities::ForGB()
                                : Common::AltCore::Capabilities::ForGBA();
            s.m.devices.selected = device;
            s.Draw();
            INFO("device " << device << (game_boy ? ", Game Boy" : ", GBA"));
            for (const int b : {B::A, B::B, B::X, B::Y, B::Up, B::Down, B::Left, B::Right, B::Start,
                                B::Select}) {
                CHECK(s.Has(Id::RemapChip, b));
            }
            CHECK(s.Has(Id::RemapChip, B::L) == !game_boy);
            CHECK(s.Has(Id::RemapChip, B::R) == !game_boy);
            for (const int b : {int{B::ZL}, int{B::ZR}, int{B::Home}, kDsCirclePad, kDsCStick}) {
                CHECK_FALSE(s.Has(Id::RemapChip, b));
            }
            const auto& hits = s.menu.Hits();
            for (std::size_t i = 0; i < hits.size(); i++) {
                for (std::size_t j = i + 1; j < hits.size(); j++) {
                    if (hits[i].t.id != Id::RemapChip || hits[j].t.id != Id::RemapChip) {
                        continue;
                    }
                    const Rect &a = hits[i].r, &b = hits[j].r;
                    INFO(hits[i].t.index << " and " << hits[j].t.index);
                    CHECK((a.x1 <= b.x0 || b.x1 <= a.x0 || a.y1 <= b.y0 || b.y1 <= a.y0));
                }
            }
        }
    }
    // Every other console: the 3DS
    for (const auto& core :
         {Common::AltCore::Capabilities::ForNDS(), Common::AltCore::Capabilities::ForN3DS()}) {
        EditScreen s;
        s.m.core = core;
        s.Draw();
        CHECK(s.Has(Id::RemapChip, B::ZL));
        CHECK(s.Has(Id::RemapChip, B::Home));
    }
}

TEST_CASE("Edit Controls: a pad with a touchpad shows Touchpad Touch, the mouse its Mouse Mode",
          "[frame_xr]") {
    EditScreen s;
    s.m.devices.selected = 1;
    s.Draw();
    CHECK(s.Has(Id::RemapChip, B::A));
    CHECK(s.Has(Id::TouchpadTouch, 0));
    CHECK(s.Has(Id::TouchpadTouch, 1)); // AzaharFrame menuux: Tap for Input, Click for Input
    CHECK_FALSE(s.Has(Id::TouchpadTouch, 2));
    CHECK(s.Has(Id::RemapReset, -1));
    CHECK(s.Has(Id::RecentreAtEdge, -1));
    CHECK_FALSE(s.Has(Id::RemapChip, B::Touch));
    CHECK_FALSE(s.Has(Id::MouseMode, 0));
    CHECK(s.Has(Id::UseDevice, -1)); // a gamepad can be switched off
    CHECK_FALSE(s.Has(Id::CursorSpeed, -1));
    // AzaharFrame padsui: the mouse: its buttons, Touch Screen and Open Menu, no sticks; Mouse
    // Mode in place of Touchpad Touch; Recentre at Edge in Bottom Screen mode only.
    s.m.devices.selected = 2;
    s.Draw();
    for (const int b : std::initializer_list<int>{B::A, B::B, B::X, B::Y, B::Up, B::L, B::R, B::ZL,
                                                  B::ZR, B::Start, B::Select, B::Home, B::Touch,
                                                  B::OpenMenu}) {
        CHECK(s.Has(Id::RemapChip, b));
    }
    CHECK_FALSE(s.Has(Id::RemapChip, kDsCirclePad));
    CHECK_FALSE(s.Has(Id::RemapChip, kDsCStick));
    CHECK(s.Has(Id::RemapReset, -1));
    CHECK(s.Has(Id::MouseMode, 0));
    CHECK(s.Has(Id::MouseMode, 1));
    CHECK_FALSE(s.Has(Id::TouchpadTouch, 1));
    CHECK(s.Has(Id::RecentreAtEdge, -1));
    CHECK(s.Has(Id::EditDevice, 2));
    CHECK(s.Has(Id::UseDevice, -1));
    CHECK(s.Has(Id::CursorSpeed, -1));
    CHECK(s.menu.Layout().SliderAt(Id::CursorSpeed, 10000.0f) == 1.0f);
    const auto& hits = s.menu.Hits();
    for (std::size_t i = 0; i < hits.size(); i++) {
        const auto counted = [](Id id) {
            return id == Id::RemapChip || id == Id::RecentreAtEdge || id == Id::CursorSpeed ||
                   id == Id::UseDevice || id == Id::EditDevice || id == Id::RemapReset ||
                   id == Id::MouseMode || id == Id::RemapDone;
        };
        const Id ai = hits[i].t.id;
        if (!counted(ai)) {
            continue;
        }
        CHECK(hits[i].r.H() >= 48.0f - 0.01f);
        for (std::size_t j = i + 1; j < hits.size(); j++) {
            const Id bj = hits[j].t.id;
            if (!counted(bj)) {
                continue;
            }
            const Rect& a = hits[i].r;
            const Rect& b = hits[j].r;
            CHECK((a.x1 <= b.x0 || b.x1 <= a.x0 || a.y1 <= b.y0 + 0.01f || b.y1 <= a.y0 + 0.01f));
        }
    }
    CHECK(SourceName(ButtonNames::Mouse, 1) == "Right Click");
    // The Frame Controllers are always used: no switch.
    s.m.devices.selected = 0;
    s.Draw();
    CHECK_FALSE(s.Has(Id::UseDevice, -1));
    CHECK_FALSE(s.Has(Id::CursorSpeed, -1));
    s.m.devices.selected = 2;
    s.m.devices.list[2].mouse_mode = 1;
    s.Draw();
    CHECK_FALSE(s.Has(Id::RecentreAtEdge, -1));
    // No devices from the host: the chips still show, each with nothing on it.
    EditScreen none;
    none.m.devices = {};
    none.Draw();
    CHECK(none.Has(Id::RemapChip, B::A));
}

TEST_CASE("Remap: the mouse's Touch Screen and Open Menu swap with its buttons", "[frame_xr]") {
    // Left Click 0, Right Click 1, Middle Click 2, Back 3, Forward 4, Wheel Up 5, Wheel Down 6.
    RemapTable t = kNoMapping;
    t[B::A] = 1;
    t[B::L] = 3;
    Remap r;
    r.Begin(t, t, RemapSource::Mouse, {-1, -1}, {-1, -1}, {0, 2}, {0, 2});
    CHECK(Remap::Listenable(6, RemapSource::Mouse));
    CHECK_FALSE(Remap::Listenable(7, RemapSource::Mouse));
    // A takes Left Click: Touch Screen gets Right Click.
    REQUIRE(r.Choose(B::A) == Remap::Event::Listening);
    CHECK(r.Press(0) == Remap::Event::Swapped);
    CHECK(r.Table()[B::A] == 0);
    CHECK(r.Extras()[0] == 1);
    // Open Menu takes Back: L has Middle Click.
    REQUIRE(r.Choose(B::OpenMenu) == Remap::Event::Listening);
    CHECK(r.Press(3) == Remap::Event::Swapped);
    CHECK(r.Extras()[1] == 3);
    CHECK(r.Table()[B::L] == 2);
    // Touch Screen takes Wheel Down, which nothing had.
    REQUIRE(r.Choose(B::Touch) == Remap::Event::Listening);
    CHECK(r.Press(6) == Remap::Event::Moved);
    CHECK(r.Extras()[0] == 6);
    CHECK(r.Reset() == Remap::Event::Reset);
    CHECK(r.Extras() == RemapExtras{0, 2});
    // A gamepad has no Touch Screen to choose.
    Remap pad;
    pad.Begin(t, t, RemapSource::Pad);
    pad.Choose(B::Touch);
    CHECK(pad.Listening() < 0);
}

TEST_CASE("Edit Controls: many devices still fit the row", "[frame_xr]") {
    EditScreen s;
    for (int i = 0; i < 5; i++) {
        EditDevice d;
        d.name = "8BitDo Ultimate 2C Wireless Controller";
        d.kind = DeviceKind::Gamepad;
        s.m.devices.list.push_back(d);
    }
    s.Draw();
    float right = 0.0f;
    for (const auto& h : s.menu.Hits()) {
        if (h.t.id == Id::EditDevice) {
            right = std::max(right, h.r.x1);
        }
    }
    CHECK(right > 0.0f);
    CHECK(right <= kPanelW - 12.0f);
}

TEST_CASE("Stick routes: two pushes give the stick, its axes and their directions", "[frame_xr]") {
    using namespace FrameXr::Input;
    // Plain: up is +Y, right is +X.
    StickRoute r = RouteFromPushes({0, 1, 1}, {0, 0, 1});
    CHECK(r == StickRoute{0, false, false, false});
    CHECK(EncodeStickRoute(r) == 0);
    // Up read as down (an inverted Y), right as right.
    r = RouteFromPushes({1, 1, -1}, {1, 0, 1});
    CHECK(r == StickRoute{1, false, false, true});
    Vec2f v = ApplyStickRoute({0.0f, -1.0f}, r);
    CHECK(v.y == 1.0f);
    // A pad turned a quarter: up moves X, right moves -Y.
    r = RouteFromPushes({0, 0, 1}, {0, 1, -1});
    CHECK(r.swap_xy);
    CHECK(r.invert_x);
    v = ApplyStickRoute({1.0f, 0.0f}, r); // pushed "up"
    CHECK(v.x == 0.0f);
    CHECK(v.y == 1.0f);
    v = ApplyStickRoute({0.0f, -1.0f}, r); // pushed "right"
    CHECK(v.x == 1.0f);
    // Not an answer: the same axis twice, or two sticks.
    CHECK(RouteFromPushes({0, 1, 1}, {0, 1, -1}).stick == -1);
    CHECK(RouteFromPushes({0, 1, 1}, {1, 0, 1}).stick == -1);
    // Round trip of every route.
    for (int st = 0; st < 2; st++) {
        for (int bits = 0; bits < 8; bits++) {
            const StickRoute q{st, (bits & 1) != 0, (bits & 2) != 0, (bits & 4) != 0};
            CHECK(DecodeStickRoute(EncodeStickRoute(q)) == q);
        }
    }
    CHECK(DecodeStickRoute(-1).stick == -1);
    // A push is clear: past 0.7 along one axis, the other under half of it.
    CHECK(DetectStickPush(0, {0.1f, 0.9f}) == StickPush{0, 1, 1});
    CHECK(DetectStickPush(1, {-0.8f, 0.2f}) == StickPush{1, 0, -1});
    CHECK(DetectStickPush(0, {0.6f, 0.6f}).stick == -1);
    CHECK(DetectStickPush(0, {0.5f, 0.0f}).stick == -1);
}

TEST_CASE("Remap: a 3DS stick learns from two pushes, the other swaps", "[frame_xr]") {
    using FrameXr::Input::DecodeStickRoute;
    Remap r = Started();
    REQUIRE(r.Choose(B::CirclePad) == Remap::Event::Listening);
    REQUIRE(r.ListeningStick());
    REQUIRE(r.View().step == 0);
    REQUIRE(r.Press(C(Control::A)) == Remap::Event::None); // buttons do nothing now
    REQUIRE(r.Stick(1, {0.2f, 0.3f}) == Remap::Event::None); // not a clear push
    REQUIRE(r.Stick(1, {0.0f, 0.95f}) == Remap::Event::Next); // the right stick, up
    REQUIRE(r.View().step == 1);
    REQUIRE(r.Stick(1, {0.0f, 0.95f}) == Remap::Event::None); // still up: waits for right
    REQUIRE(r.Stick(0, {0.95f, 0.0f}) == Remap::Event::None); // the other stick: no
    REQUIRE(r.Stick(1, {0.9f, 0.1f}) == Remap::Event::Swapped);
    REQUIRE(r.Listening() == -1);
    REQUIRE(r.View().step == 0);
    REQUIRE(r.Sticks()[0] == 1); // the Circle Pad on the right stick
    REQUIRE(r.Sticks()[1] == 0); // the C-Stick took the left
    // The same route again: no change.
    r.Choose(B::CirclePad);
    r.Stick(1, {0.0f, 1.0f});
    REQUIRE(r.Stick(1, {1.0f, 0.0f}) == Remap::Event::Cancelled);
    // Inverted Y on the C-Stick: up pushed as down.
    r.Choose(B::CStick);
    r.Stick(0, {0.0f, -1.0f});
    REQUIRE(r.Stick(0, {1.0f, 0.0f}) == Remap::Event::Moved);
    REQUIRE(DecodeStickRoute(r.Sticks()[1]).invert_y);
    REQUIRE(DecodeStickRoute(r.Sticks()[1]).stick == 0);
    // Cancel and Reset.
    r.Choose(B::CStick);
    r.Stick(0, {0.0f, 1.0f});
    REQUIRE(r.Cancel() == Remap::Event::Cancelled);
    REQUIRE(r.View().step == 0);
    REQUIRE(r.Reset() == Remap::Event::Reset);
    REQUIRE(r.Sticks() == kDefaultSticks);
    // Timeout restarts with each step.
    r.Choose(B::CirclePad);
    r.Tick(Remap::kListenSeconds * 0.9f);
    r.Stick(0, {0.0f, 1.0f});
    REQUIRE(r.Tick(Remap::kListenSeconds * 0.5f) == Remap::Event::None);
    REQUIRE(r.Tick(Remap::kListenSeconds * 0.6f) == Remap::Event::Cancelled);
}

TEST_CASE("Remap: a gamepad's sticks swap the same way", "[frame_xr]") {
    Remap r;
    r.Begin(PositionalPadTable(), PositionalPadTable(), RemapSource::Pad, kDefaultSticks,
            kDefaultSticks);
    r.Choose(B::CStick);
    r.Stick(0, {0.0f, 1.0f});
    REQUIRE(r.Stick(0, {1.0f, 0.0f}) == Remap::Event::Swapped);
    REQUIRE(r.Sticks() == RemapSticks{1, 0});
    REQUIRE(r.Table() == PositionalPadTable()); // buttons untouched
}

TEST_CASE("Edit Controls: a listening stick asks for up, then right", "[frame_xr]") {
    EditScreen s;
    s.v.remap.listening = B::CirclePad;
    s.Draw();
    CHECK(s.Has(Id::RemapCancel, -1));
    s.v.remap.step = 1;
    s.Draw();
    CHECK(s.Has(Id::RemapCancel, -1));
}

// AzaharFrame keys: the keyboard in Edit Controls.
namespace {
namespace Key = FrameXr::Input::Key;

RemapTable KeyboardTable() {
    RemapTable t = kNoMapping;
    t[B::A] = Key::A;
    t[B::B] = Key::S;
    t[B::Up] = Key::T;
    return t;
}
constexpr RemapKeys kKeyboardKeys{Key::Up, Key::Down, Key::Left, Key::Right,
                                  Key::I,  Key::K,    Key::J,    Key::L, Key::D};
} // namespace

TEST_CASE("Remap: the keyboard's keys swap with each other and Open Menu", "[frame_xr]") {
    Remap r;
    r.Begin(KeyboardTable(), KeyboardTable(), RemapSource::Keyboard, {-1, -1}, {-1, -1},
            {-1, Key::Esc}, {-1, Key::Esc}, kKeyboardKeys, kKeyboardKeys);
    CHECK(Remap::Listenable(Key::Space, RemapSource::Keyboard));
    CHECK_FALSE(Remap::Listenable(0, RemapSource::Keyboard));
    CHECK_FALSE(Remap::Listenable(115, RemapSource::Keyboard)); // Volume Up
    // A takes S: B gets A's old key.
    REQUIRE(r.Choose(B::A) == Remap::Event::Listening);
    CHECK(r.Press(Key::S) == Remap::Event::Swapped);
    CHECK(r.Table()[B::A] == Key::S);
    CHECK(r.Table()[B::B] == Key::A);
    // A takes Esc: Open Menu gets S.
    REQUIRE(r.Choose(B::A) == Remap::Event::Listening);
    CHECK(r.Press(Key::Esc) == Remap::Event::Swapped);
    CHECK(r.Extras()[1] == Key::S);
    // The modifier takes I (the C-Stick's up): the C-Stick's up gets D.
    REQUIRE(r.Choose(B::Modifier) == Remap::Event::Listening);
    CHECK(r.Press(Key::I) == Remap::Event::Swapped);
    CHECK(r.Keys()[kModifierSlot] == Key::I);
    CHECK(r.Keys()[4] == Key::D);
    CHECK(r.Reset() == Remap::Event::Reset);
    CHECK(r.Keys() == kKeyboardKeys);
    CHECK(r.Extras()[1] == Key::Esc);
    // The keyboard has no Touch Screen; the mouse has no modifier.
    CHECK(r.Choose(B::Touch) == Remap::Event::None);
    Remap mouse;
    mouse.Begin(kNoMapping, kNoMapping, RemapSource::Mouse);
    CHECK(mouse.Choose(B::Modifier) == Remap::Event::None);
}

TEST_CASE("Remap: a keyboard's stick takes four keys in turn", "[frame_xr]") {
    Remap r;
    r.Begin(KeyboardTable(), KeyboardTable(), RemapSource::Keyboard, {-1, -1}, {-1, -1},
            {-1, Key::Esc}, {-1, Key::Esc}, kKeyboardKeys, kKeyboardKeys);
    REQUIRE(r.Choose(B::CirclePad) == Remap::Event::Listening);
    CHECK(r.View().step == 0);
    CHECK(r.Stick(0, {0.0f, 1.0f}) == Remap::Event::None); // sticks are not its answer
    CHECK(r.Press(Key::W) == Remap::Event::Next);
    CHECK(r.View().step == 1);
    CHECK(r.Press(Key::S) == Remap::Event::Next); // S was B's: B gets Down Arrow
    CHECK(r.Table()[B::B] == Key::Down);
    CHECK(r.Press(Key::A) == Remap::Event::Next);
    CHECK(r.Listening() == B::CirclePad);
    CHECK(r.Press(Key::D) == Remap::Event::Swapped); // D was the modifier's
    CHECK(r.Listening() == -1);
    CHECK(r.Keys()[0] == Key::W);
    CHECK(r.Keys()[1] == Key::S);
    CHECK(r.Keys()[2] == Key::A);
    CHECK(r.Keys()[3] == Key::D);
    CHECK(r.Table()[B::A] == Key::Left);
    CHECK(r.Keys()[kModifierSlot] == Key::Right);

    // Half done, then Cancel (or the time running out): all as it was.
    const RemapKeys keys = r.Keys();
    const RemapTable table = r.Table();
    REQUIRE(r.Choose(B::CStick) == Remap::Event::Listening);
    CHECK(r.Press(Key::W) == Remap::Event::Next);
    CHECK(r.Keys()[0] != Key::W);
    CHECK(r.Cancel() == Remap::Event::Cancelled);
    CHECK(r.Keys() == keys);
    CHECK(r.Table() == table);
    REQUIRE(r.Choose(B::CStick) == Remap::Event::Listening);
    CHECK(r.Press(Key::Space) == Remap::Event::Next);
    for (int i = 0; i < 100 && r.Listening() >= 0; i++) {
        r.Tick(0.1f);
    }
    CHECK(r.Keys() == keys);
    // The same four again: nothing changed.
    REQUIRE(r.Choose(B::CStick) == Remap::Event::Listening);
    for (const int k : {Key::I, Key::K, Key::J}) {
        CHECK(r.Press(k) == Remap::Event::Next);
    }
    CHECK(r.Press(Key::L) == Remap::Event::Cancelled);
}

TEST_CASE("Remap: the keyboard's page: keys, Open Menu, Modifier", "[frame_xr]") {
    CHECK(SourceName(ButtonNames::Keyboard, Key::A) == "A");
    CHECK(SourceName(ButtonNames::Keyboard, Key::Esc) == "Esc");
    CHECK(SourceName(ButtonNames::Keyboard, -1).empty());
    EditDevice kb;
    kb.name = "Keyboard";
    kb.kind = DeviceKind::Keyboard;
    kb.names = ButtonNames::Keyboard;
    kb.sticks = {-1, -1};
    kb.mapping = KeyboardTable();
    kb.extras = {-1, Key::Esc};
    kb.keys = kKeyboardKeys;
    CHECK(StickSourceName(kb, 0) == "Arrow Keys");
    CHECK(StickSourceName(kb, 1) == "I J K L");
    CHECK(SourceOf(DeviceKind::Keyboard) == RemapSource::Keyboard);
    CHECK(HasSticks(kb));
    CHECK_FALSE(HasPointer(kb));
    CHECK_FALSE(HasRecentre(kb));

    EditScreen s;
    s.m.devices.list.push_back(kb);
    s.m.devices.selected = 3;
    s.Draw();
    CHECK(s.Has(Id::RemapChip, B::CirclePad));
    CHECK(s.Has(Id::RemapChip, B::CStick));
    CHECK(s.Has(Id::RemapChip, B::Home));
    CHECK(s.Has(Id::RemapChip, B::OpenMenu));
    CHECK(s.Has(Id::RemapChip, B::Modifier));
    CHECK_FALSE(s.Has(Id::RemapChip, B::Touch));
    CHECK(s.Has(Id::UseDevice, -1));
    CHECK(s.Has(Id::RemapReset, -1));
    CHECK_FALSE(s.Has(Id::CursorSpeed, -1));
    CHECK_FALSE(s.Has(Id::MouseMode, -1));
    CHECK(s.Has(Id::EditDevice, 3));
    // Every chip keeps a 48 dp target, and none overlaps another.
    std::vector<Rect> chips;
    for (const auto& h : s.menu.Hits()) {
        if (h.t.id == Id::RemapChip) {
            CHECK(h.r.H() >= 47.9f);
            chips.push_back(h.r);
        }
    }
    for (std::size_t i = 0; i < chips.size(); i++) {
        for (std::size_t j = i + 1; j < chips.size(); j++) {
            const Rect& a = chips[i];
            const Rect& b = chips[j];
            const bool overlap = a.x0 < b.x1 - 0.5f && b.x0 < a.x1 - 0.5f && a.y0 < b.y1 - 0.5f &&
                                 b.y0 < a.y1 - 0.5f;
            CHECK_FALSE(overlap);
        }
    }
}

// Share Buttons (global): on, a pressed Frame button is added to the 3DS button and no other one
// loses it; pressing the one it has takes it off. Off is the swap above.
TEST_CASE("Remap: Share Buttons off swaps as always", "[frame_xr]") {
    Remap r = Started();
    r.SetShare(false);
    REQUIRE(r.Choose(B::Down) == Remap::Event::Listening);
    // The 3DS A has the Frame's A: Down takes it and A gets Down's old control.
    REQUIRE(r.Press(C(Control::A)) == Remap::Event::Swapped);
    REQUIRE(r.Table()[B::Down] == C(Control::A));
    REQUIRE(r.Table()[B::A] == C(Control::DpadDown));
}

TEST_CASE("Remap: Share Buttons on adds a button and leaves the others alone", "[frame_xr]") {
    Remap r = Started();
    r.SetShare(true);
    // One Frame button for two 3DS buttons: the 3DS A (the Frame's A) also on D-pad down.
    REQUIRE(r.Choose(B::Down) == Remap::Event::Listening);
    REQUIRE(r.Press(C(Control::A)) == Remap::Event::Added);
    REQUIRE(r.Listening() == -1);
    REQUIRE(r.Table()[B::Down] == C(Control::A));
    REQUIRE(r.Table()[B::A] == C(Control::A)); // still there
    REQUIRE(RemapButtonsOn(r.Table(), C(Control::A)) == ((1u << B::A) | (1u << B::Down)));
    // The rest of the table is as it was.
    RemapTable expected = Defaults();
    expected[B::Down] = C(Control::A);
    REQUIRE(r.Table() == expected);
    // A button nobody had is added the same way, and Share survives a new Begin.
    r.Begin(Defaults(), Defaults());
    REQUIRE(r.Share());
    r.Choose(B::Home);
    REQUIRE(r.Press(C(Control::X)) == Remap::Event::Added);
    REQUIRE(r.Table()[B::Home] == C(Control::X));
    REQUIRE(r.Table()[B::X] == C(Control::X));
}

TEST_CASE("Remap: Share Buttons on, pressing the button again removes it", "[frame_xr]") {
    Remap r = Started();
    r.SetShare(true);
    r.Choose(B::Down);
    REQUIRE(r.Press(C(Control::A)) == Remap::Event::Added);
    r.Choose(B::Down);
    REQUIRE(r.Press(C(Control::A)) == Remap::Event::Removed);
    REQUIRE(r.Table()[B::Down] == -1);
    REQUIRE(r.Table()[B::A] == C(Control::A)); // the other keeps it
    // Off again: the button it has cancels, as before.
    r.SetShare(false);
    r.Choose(B::A);
    REQUIRE(r.Press(C(Control::A)) == Remap::Event::Cancelled);
    REQUIRE(r.Table()[B::A] == C(Control::A));
}

TEST_CASE("Edit Controls: Share Buttons is a switch with the owner's tooltip", "[frame_xr]") {
    CHECK(LabelFor(Id::ShareButtons) == "Share Buttons");
    CHECK(ExplainFor(Id::ShareButtons) ==
          "Lets one button press several controls instead of swapping them.");
    EditScreen s;
    s.Draw();
    CHECK(s.Has(Id::ShareButtons, -1));
}
