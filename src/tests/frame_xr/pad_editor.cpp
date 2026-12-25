// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame qtfit: Edit Controls for a gamepad on the desktop (frame_xr/menu/pad_editor.h).

#include <deque>
#include <catch2/catch_test_macros.hpp>
#include "frame_xr/menu/pad_editor.h"

namespace {

using FrameXr::Input::Control;
using namespace FrameXr::Menu;
using Event = Remap::Event;
using State = PadBackend::Heard::State;

constexpr int8_t C(Control c) {
    return static_cast<int8_t>(c);
}

struct FakeBackend final : PadBackend {
    std::vector<PadDevice> devices{{"pad1", "Pad One", ButtonNames::Xbox, true}};
    RemapTable table = [] {
        RemapTable t = kNoMapping;
        t[DsButton::A] = C(Control::B); // by position: the right button is the 3DS's A
        t[DsButton::B] = C(Control::A);
        t[DsButton::X] = C(Control::Y);
        t[DsButton::Y] = C(Control::X);
        t[DsButton::L] = C(Control::BumperL);
        return t;
    }();
    RemapTable defaults = table;
    RemapSticks sticks = kDefaultSticks;
    bool enabled = true;
    std::deque<Heard> heard; ///< what Poll gives next; Listening when empty
    int listens = 0, cancels = 0, saves = 0, resets = 0;
    RemapTable saved_table = kNoMapping;
    RemapSticks saved_sticks{-1, -1};
    bool save_ok = true;

    std::vector<PadDevice> Devices() override {
        return devices;
    }
    RemapTable Table(const std::string&) override {
        return table;
    }
    RemapTable DefaultTable(const std::string&) override {
        return defaults;
    }
    RemapSticks Sticks(const std::string&) override {
        return sticks;
    }
    RemapSticks DefaultSticks(const std::string&) override {
        return kDefaultSticks;
    }
    bool Enabled(const std::string&) override {
        return enabled;
    }
    bool SetEnabled(const std::string&, bool on) override {
        enabled = on;
        return true;
    }
    bool Save(const std::string&, const RemapTable& t, const RemapSticks& s) override {
        saves++;
        saved_table = t;
        saved_sticks = s;
        return save_ok;
    }
    bool Reset(const std::string&) override {
        resets++;
        return true;
    }
    bool BeginListen(const std::string& id) override {
        listens++;
        return id == "pad1";
    }
    Heard Poll() override {
        if (heard.empty()) {
            return {State::Listening};
        }
        const Heard h = heard.front();
        heard.pop_front();
        return h;
    }
    void CancelListen() override {
        cancels++;
    }
};

PadBackend::Heard Press(Control c) {
    return {State::Pressed, static_cast<int>(c)};
}

} // namespace

TEST_CASE("PadEditor: pick a 3DS button, press the gamepad's, conflicts swap", "[frame_xr]") {
    FakeBackend b;
    PadEditor e(b);
    e.Select("pad1");
    REQUIRE(e.Name(DsButton::A) == "B");
    REQUIRE(e.Name(DsButton::L) == "LB");
    REQUIRE(e.Name(DsButton::ZL).empty());
    REQUIRE(e.Name(DsButton::CirclePad) == "Left Stick");

    REQUIRE(e.Choose(DsButton::A) == Event::Listening);
    REQUIRE(e.Listening() == DsButton::A);
    REQUIRE(e.Update(0.016f) == Event::None); // nothing pressed yet
    REQUIRE(b.listens == 1);

    // The pad's A, which the 3DS's B had: they swap, and the file is written at once
    b.heard.push_back(Press(Control::A));
    REQUIRE(e.Update(0.016f) == Event::Swapped);
    REQUIRE(e.Listening() < 0);
    REQUIRE(b.saves == 1);
    REQUIRE(b.saved_table[DsButton::A] == C(Control::A));
    REQUIRE(b.saved_table[DsButton::B] == C(Control::B));
    REQUIRE(e.Name(DsButton::A) == "A");
    REQUIRE(e.Name(DsButton::B) == "B");

    // A button no 3DS button had: it moves
    REQUIRE(e.Choose(DsButton::ZL) == Event::Listening);
    b.heard.push_back(Press(Control::TriggerL));
    REQUIRE(e.Update(0.016f) == Event::Moved);
    REQUIRE(b.saved_table[DsButton::ZL] == C(Control::TriggerL));
    REQUIRE(e.Name(DsButton::ZL) == "LT");
    REQUIRE(b.saves == 2);
}

TEST_CASE("PadEditor: Guide, a pad unplugged, time running out, clicking again", "[frame_xr]") {
    FakeBackend b;
    PadEditor e(b);
    e.Select("pad1");

    // A button with no Control (Guide): listening goes on, the backend listens again
    REQUIRE(e.Choose(DsButton::X) == Event::Listening);
    b.heard.push_back({State::Pressed, -1});
    REQUIRE(e.Update(0.016f) == Event::None);
    REQUIRE(e.Listening() == DsButton::X);
    REQUIRE(e.Update(0.016f) == Event::None);
    REQUIRE(b.listens == 2);

    // The pad went away: cancelled, nothing saved
    b.heard.push_back({State::Gone});
    REQUIRE(e.Update(0.016f) == Event::Cancelled);
    REQUIRE(e.Listening() < 0);
    REQUIRE(b.saves == 0);

    // Nothing pressed for 6 s: the old binding stays; the countdown shows in the last 3
    REQUIRE(e.Choose(DsButton::Y) == Event::Listening);
    e.Update(3.5f);
    REQUIRE(e.Countdown() == 3);
    REQUIRE(e.Update(3.0f) == Event::Cancelled);
    REQUIRE(e.Name(DsButton::Y) == "X");
    REQUIRE(b.saves == 0);

    // The same 3DS button clicked again stops it; another one takes over
    REQUIRE(e.Choose(DsButton::Up) == Event::Listening);
    e.Update(0.016f);
    REQUIRE(e.Choose(DsButton::Up) == Event::Cancelled);
    REQUIRE(e.Listening() < 0);
    e.Update(0.016f);
    REQUIRE(e.Choose(DsButton::Down) == Event::Listening);
    REQUIRE(e.Listening() == DsButton::Down);

    // Stop (the page closed): listening ends, the backend too
    e.Update(0.016f);
    const int cancels = b.cancels;
    e.Stop();
    REQUIRE(e.Listening() < 0);
    REQUIRE(b.cancels == cancels + 1);
}

TEST_CASE("PadEditor: sticks take two pushes and swap", "[frame_xr]") {
    FakeBackend b;
    PadEditor e(b);
    e.Select("pad1");
    REQUIRE(e.Choose(DsButton::CirclePad) == Event::Listening);
    REQUIRE(e.Step() == 0);
    PadBackend::Heard up{State::Listening};
    up.sticks[1] = {0.0f, 1.0f};
    b.heard.push_back(up);
    REQUIRE(e.Update(0.016f) == Event::Next);
    REQUIRE(e.Step() == 1);
    PadBackend::Heard right{State::Listening};
    right.sticks[1] = {1.0f, 0.0f};
    b.heard.push_back(right);
    REQUIRE(e.Update(0.016f) == Event::Swapped);
    REQUIRE(e.Name(DsButton::CirclePad) == "Right Stick");
    REQUIRE(e.Name(DsButton::CStick) == "Left Stick");
    REQUIRE(b.saves == 1);
    REQUIRE(b.saved_sticks == RemapSticks{kDefaultSticks[1], kDefaultSticks[0]});
}

TEST_CASE("PadEditor: Reset to Default, no pad, a failed save", "[frame_xr]") {
    FakeBackend b;
    PadEditor e(b);
    REQUIRE(e.Choose(DsButton::A) == Event::None); // no pad chosen
    REQUIRE(e.ResetToDefault() == Event::None);

    e.Select("pad1");
    b.save_ok = false;
    e.Choose(DsButton::A);
    b.heard.push_back(Press(Control::A));
    REQUIRE(e.Update(0.016f) == Event::Swapped);
    REQUIRE(e.SaveFailed());

    REQUIRE(e.ResetToDefault() == Event::Reset);
    REQUIRE(b.resets == 1);
    REQUIRE_FALSE(e.SaveFailed());
    REQUIRE(e.Name(DsButton::A) == "B"); // the default again

    // Another pad (not connected): its listening never starts, nothing breaks
    b.devices.push_back({"pad2", "Pad Two", ButtonNames::DualShock, false});
    e.Select("pad2");
    REQUIRE(e.Name(DsButton::A) == "Circle");
    REQUIRE(e.Choose(DsButton::A) == Event::Listening);
    REQUIRE(e.Update(0.016f) == Event::None);
    REQUIRE(e.Listening() == DsButton::A);
}

TEST_CASE("PadEditor: Share Buttons adds the pad's button, and a shared one is kept", "[frame_xr]") {
    FakeBackend b;
    PadEditor e(b);
    e.SetShare(true);
    e.Select("pad1");
    // The pad's A (the 3DS's B) also drives the D-pad down; the 3DS B keeps it.
    REQUIRE(e.Choose(DsButton::Down) == Event::Listening);
    b.heard.push_back(Press(Control::A));
    REQUIRE(e.Update(0.016f) == Event::Added);
    REQUIRE(b.saves == 1);
    REQUIRE(b.saved_table[DsButton::Down] == C(Control::A));
    REQUIRE(b.saved_table[DsButton::B] == C(Control::A));
    // Saved and loaded again (the page reopens): both are still on it.
    b.table = b.saved_table;
    e.Select("pad1");
    REQUIRE(e.Name(DsButton::Down) == "A");
    REQUIRE(e.Name(DsButton::B) == "A");
    // Pressing it again takes it off Down only.
    REQUIRE(e.Choose(DsButton::Down) == Event::Listening);
    b.heard.push_back(Press(Control::A));
    REQUIRE(e.Update(0.016f) == Event::Removed);
    REQUIRE(b.saved_table[DsButton::Down] == -1);
    REQUIRE(b.saved_table[DsButton::B] == C(Control::A));
    REQUIRE(b.saves == 2);
}
