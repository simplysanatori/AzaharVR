// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR dq8: Dragon Quest VIII's built-in fix (dq8_fixes.h) on the emulation thread: at each
// VBlank its words are checked and written as wanted (the setting vr_dq8_culling_follows_head,
// this copy's code, and the view the picture is drawn with, cull_turn.h), so a state load or a
// reset is caught at the next one. Off (or Flat, or a view that needs nothing): the game's words
// back.

#pragma once

#include <cstdint>

#include "frame_xr/dq8_fixes.h"

namespace FrameXr::Dq8 {

/// The emulator booted a game (0: none, or one this can't read): the VBlank hook (set once) and
/// the code read again for this run.
void OnGameBoot(uint64_t title_id);

/// For the Cheats list (any thread): what the running copy's code allows, whether the fix's
/// words are in, and the title running (0: not this game).
Availability AvailabilityNow();
bool IsOn();
uint64_t RunningTitle();

} // namespace FrameXr::Dq8
