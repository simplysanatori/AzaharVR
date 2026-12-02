// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR ptguard: a crash while headset passthrough (XR_FB_passthrough, XR_HTC_passthrough)
// starts must not happen again at every start because Background = Passthrough is saved. A
// marker file is written when it starts and removed once it has run a while or stopped; found
// at the next start, Background goes back to its default.

#pragma once

#include <string>

namespace FrameXr::PassthroughGuard {

/// Seconds of passthrough after which it counts as working.
inline constexpr double kProvenSeconds = 60.0;

/// The marker in `dir` (Azahar's user folder, ending in a slash).
std::string MarkerPath(const std::string& dir);

/// True (once) when the last run ended with passthrough starting; the marker is removed.
bool TakeLastRunCrashed(const std::string& dir);

/// Passthrough just started.
void Started(const std::string& dir);

/// Passthrough ran kProvenSeconds or was stopped.
void Proven(const std::string& dir);

} // namespace FrameXr::PassthroughGuard
