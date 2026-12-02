// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame qtfit: gamepads on a desktop start (no VR). A gamepad drives the 3DS as Configure >
// Controls > Gamepads (and VR's Edit Controls) maps it, in user/controller-mappings.txt, on top of
// the profile's keyboard keys: nothing to set up, the keys keep working. The program registers
// the source (frame_xr's gamepad hub); without one, or when the profile maps controllers itself
// (a gamepad on the Input page: "sdl", "gcpad"; the VR controllers: "frame_xr"), nothing changes.
// HID, IR:RST and APT wrap the devices they create from the profile.

#pragma once

#include <array>
#include <memory>
#include <utility>
#include "common/settings.h"
#include "core/frontend/input.h"

namespace Input::FrameDesktopPads {

struct State {
    std::array<bool, Settings::NativeButton::NumButtons> buttons{};
    /// x right, y up, -1 to 1
    std::array<std::pair<float, float>, Settings::NativeAnalog::NumAnalogs> analogs{};
};

/// Fills `out`; false for nothing (no gamepad, or one listening in Edit Controls). Any thread.
using Source = bool (*)(State& out);
void SetSource(Source source);

/// The gamepads now (read at most every 2 ms, so the services' many reads cost one).
State Read();

/// The profile leaves gamepads to the mapping file: no button or analog of it is a controller's
/// ("sdl", "gcpad", "frame_xr"); keys, mouse and nothing are fine.
bool Applies(const Settings::InputProfile& profile);

/// `inner` or the gamepads' `button` (Settings::NativeButton); `inner` as it is when `applies`
/// is false.
std::unique_ptr<ButtonDevice> WrapButton(std::unique_ptr<ButtonDevice> inner, int button,
                                         bool applies);
/// `inner`, or the gamepads' `analog` (Settings::NativeAnalog) when it is pushed further.
std::unique_ptr<AnalogDevice> WrapAnalog(std::unique_ptr<AnalogDevice> inner, int analog,
                                         bool applies);

} // namespace Input::FrameDesktopPads
