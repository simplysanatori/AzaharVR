// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame qtfit: Edit Controls for a gamepad outside VR (Configure > Controls > Gamepads on
// the desktop). The same model as VR's: pick a 3DS button, press the gamepad's button, a 3DS
// button that had it takes the old one (Remap). The same file too: the backend is
// Input::Devices (user/controller-mappings.txt) in the program, a fake in the tests. No Qt here.

#pragma once

#include <array>
#include <string>
#include <vector>

#include "frame_xr/menu/edit_devices.h"
#include "frame_xr/menu/remap.h"

namespace FrameXr::Menu {

struct PadDevice {
    std::string id;   ///< Input::DeviceInfo::id
    std::string name; ///< as the gamepad names itself
    ButtonNames names = ButtonNames::Generic;
    bool connected = true;
    bool operator==(const PadDevice&) const = default;
};

/// What the editor needs of the gamepads. Tables are in Edit Controls' terms: an Input::Control
/// per 3DS button (Input::ControlTableOf), sticks as encoded Input::StickRoutes.
class PadBackend {
public:
    virtual ~PadBackend() = default;
    virtual std::vector<PadDevice> Devices() = 0;
    virtual RemapTable Table(const std::string& id) = 0;
    virtual RemapTable DefaultTable(const std::string& id) = 0;
    virtual RemapSticks Sticks(const std::string& id) = 0;
    virtual RemapSticks DefaultSticks(const std::string& id) = 0;
    virtual bool Enabled(const std::string& id) = 0;
    virtual bool SetEnabled(const std::string& id, bool enabled) = 0;
    /// The 3DS buttons and sticks the editor changed; the pad's other entries stay. Saves.
    virtual bool Save(const std::string& id, const RemapTable& table,
                      const RemapSticks& sticks) = 0;
    /// Back to the default; saves.
    virtual bool Reset(const std::string& id) = 0;

    struct Heard {
        enum class State { Idle, Listening, Pressed, Gone } state = State::Idle;
        /// Pressed: the Input::Control of the pad's button, or -1 for one with none (Guide).
        int control = -1;
        std::array<Input::Vec2f, 2> sticks{}; ///< Listening: where the pad's sticks are
    };
    virtual bool BeginListen(const std::string& id) = 0;
    virtual Heard Poll() = 0;
    virtual void CancelListen() = 0;
};

class PadEditor {
public:
    /// The 3DS buttons the page shows, in its order, then the two sticks.
    static constexpr std::array<int, 15> kButtons{
        DsButton::A,    DsButton::B,    DsButton::X,     DsButton::Y,      DsButton::Up,
        DsButton::Down, DsButton::Left, DsButton::Right, DsButton::L,      DsButton::R,
        DsButton::ZL,   DsButton::ZR,   DsButton::Start, DsButton::Select, DsButton::Home};
    static constexpr std::array<int, 2> kSticks{DsButton::CirclePad, DsButton::CStick};

    explicit PadEditor(PadBackend& backend) : backend(backend) {}
    ~PadEditor() {
        Stop();
    }

    /// Edits the pad `id` (its mapping as saved); "" edits none.
    void Select(const std::string& id);
    const std::string& Selected() const {
        return selected;
    }
    /// Share Buttons (the global setting): a pressed button is added to the 3DS button, not
    /// swapped; read by the page when it opens and when the setting changes.
    void SetShare(bool on) {
        remap.SetShare(on);
    }
    /// A 3DS button or stick was clicked: it listens (again: it stops).
    Remap::Event Choose(int target);
    /// Reset to Default: the pad's default, saved.
    Remap::Event ResetToDefault();
    /// Time passes (seconds): the pad's next press or stick push while a target listens.
    Remap::Event Update(float seconds);
    /// Listening ends, nothing changed (the page went away).
    void Stop();

    int Listening() const {
        return remap.Listening();
    }
    bool ListeningStick() const {
        return remap.ListeningStick();
    }
    /// A stick listening: 0 waits for the push up, 1 for the push right.
    int Step() const {
        return remap.View().step;
    }
    /// 3, 2, 1 in the last seconds before listening gives up, else 0.
    int Countdown() const {
        return remap.View().countdown;
    }
    /// The pad's input that drives `target` (a 3DS button or stick), "" for none.
    std::string Name(int target) const;
    /// The last save failed (the file could not be written).
    bool SaveFailed() const {
        return save_failed;
    }

private:
    Remap::Event Changed(Remap::Event e);

    PadBackend& backend;
    Remap remap;
    std::string selected;
    ButtonNames names = ButtonNames::Generic;
    bool listening = false; ///< the backend listens
    bool save_failed = false;
};

} // namespace FrameXr::Menu
