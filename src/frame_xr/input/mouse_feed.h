// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <string>
#include "frame_xr/input/mouse.h"

// The mouse where there are no event nodes to read (devices.cpp reads those on Linux): Windows'
// Raw Input, and on the standalone headsets the events the app's activity gets.
namespace FrameXr::Input::MouseFeed {

/// The running totals. On Windows the first call starts the reader.
MouseRaw Read();
/// The mouse's name, "" when it isn't known.
std::string Name();

/// The activity's (any thread). `buttons`: bit 0 left, right, middle, back, forward.
void Move(float dx, float dy);
void Wheel(float notches);
void Buttons(unsigned buttons);
/// Without a mouse nothing is held.
void Present(bool present, const std::string& name);

/// Ends the reader (Windows).
void Stop();

} // namespace FrameXr::Input::MouseFeed
