// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR sm3dl: Super Mario 3D Land's built-in fixes (sm3dl_fixes.h), on the emulation thread:
// at each VBlank (common/frame_emu_poll.h GameFix) the game's code is read once per run, the
// fixes' spots found, and each fix's words compared with what it should be (its setting, the
// margin drawn): a save state or a reset that brought the game's own words back gets ours again,
// a fix turned off gets the game's back. One log line ("sm3dl: ...") per change.

#pragma once

#include <array>
#include <cstdint>

#include "frame_xr/sm3dl_fixes.h"

namespace FrameXr::Sm3dl {

/// The frontend, as any game boots: for Super Mario 3D Land the VBlank hook is set (once); the
/// last run's code is forgotten.
void OnGameBoot(uint64_t title_id);

/// Any thread: the margin the game is drawn with now (the larger of Immersive's two draw
/// factors; 1 without Immersive). None for 120 VBlanks counts as 1 (Flat, or VR stopped).
void PublishDrawFactor(float margin);

/// Any thread (the XR thread, each frame): the inverse view mode 3's renderer multiplies the
/// game's view by (immersive.cpp FillInverseView), for Wider Culling's cull pass; nullptr when
/// the picture doesn't turn with the head (Immersive off, or not mode 3).
void PublishTurn(const std::array<float, 16>* inv_view);

/// Any thread: what the running game's code has for `fix` (Unknown before it was read, or for
/// another game), and whether the fix is in its code now.
Availability AvailabilityOf(Fix fix);
bool IsOn(Fix fix);
/// The running Super Mario 3D Land's title, 0 when none (as last seen by the hook).
uint64_t RunningTitle();

} // namespace FrameXr::Sm3dl
