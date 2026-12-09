// Copyright Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

// AzaharFrame hangwatch: the Azahar side of the headset hang test (tools/hangwatch). With
// AZAHARFRAME_HANG_EVENTS=<file> (a test-hooks build only) it appends, in CLOCK_MONOTONIC
// milliseconds so the sampler's lines match:
//   "<ms> sec res=<x> wait=<ms> end=<ms> views=<ms>"  once a second (the drawn factor, the
//                                                    slowest xrWaitFrame/xrEndFrame/xrLocateViews)
//   "<ms> pre <call> <ms>"                            an XR call of 50 ms or more, as it returns
//   "<ms> <what>"                                     events such as "lost" (the session ended)
// AZAHARFRAME_HANG_GUARD=1 also caps the factor at 3x at the first "pre" line.

#pragma once

namespace HangWatch {

/// Once, when VR starts: reads the switches. Nothing else does anything without them.
void Start();
/// The XR call `call` took `ms` (xrWaitFrame, xrEndFrame, xrLocateViews).
void Call(const char* call, double ms);
/// Once a second, from the summary.
void Second();
/// An event line ("lost": the runtime ended the session).
void Event(const char* what);

} // namespace HangWatch
