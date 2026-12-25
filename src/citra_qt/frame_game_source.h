// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR dqxi: where the player's file of a 3DS title is, for the mods built from the game
// (Mods::Library::SetGameSource) and the packages that need it: the running game's file, else one the
// player picked, else the game list's, else the installed title's. The GUI thread keeps the answers up
// to date; Find is safe on any thread (an install asks on its own) and only names files that are there.

#pragma once

#include <string>
#include "common/common_types.h"

class QStandardItemModel;

namespace FrameGameSource {

/// Hands Find to the mod library. Once, at start.
void Register();
/// The game list was read (GUI thread).
void SetList(const QStandardItemModel* model);
/// Whether SetList was called: before it, "not found" says nothing.
bool ListKnown();
/// A game was started from this file (0: none, or not a 3DS title).
void SetRunning(u64 title_id, const std::string& path);
/// The title last given to SetRunning.
u64 LastStarted();
/// The player chose this file for the title ("" none).
void SetPicked(u64 title_id, const std::string& path);

/// The file, "" when there is none.
std::string Find(u64 title_id);

} // namespace FrameGameSource
