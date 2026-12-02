// Copyright Azahar for Frame contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#pragma once

// AzaharFrame cpphelpers: the launcher's input profile step (azahar --frame-input-profile CONF
// MODE, run by azaharframe.sh before each start; it was inline Python).
//
// qt-config.ini's [Controls] gets a "Flat Gamepad" profile when it has none (the gamepad by its
// labels: the bottom face button is B, the right one A, the left one Y, the top one X), and the
// profile that goes with the mode is chosen: Flat Gamepad in Flat, the first other one in VR.
// A profile is never edited, only chosen (apart from removing the Home binding earlier versions
// added to Flat Gamepad).

#include <optional>
#include <string>
#include <vector>

namespace FrameInputProfile {

/// The new text of qt-config.ini for `mode` ("flat", else VR); `notes` gets what changed.
/// nullopt when the file's [Controls] cannot be read (a profile count that is not a number).
std::optional<std::string> Prepare(const std::string& text, const std::string& mode,
                                   std::vector<std::string>* notes);

/// CONF MODE: rewrites CONF in place (through CONF.new) when it changes; a missing CONF is left
/// alone. Prints what changed. 0, or 1 on an error.
int RunCli(const std::vector<std::string>& args);

} // namespace FrameInputProfile
