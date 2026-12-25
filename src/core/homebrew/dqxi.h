// Copyright AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharVR dqxi: World Tree Translation's English Dragon Quest XI (the Japanese 3DS game) as a homebrew
// package. Unlike Emerald 3DS nothing is a game of its own: the translation is the mod catalog's
// "dq11-english-translation", built from the player's game by the mod library (core/mods/layerpatches.h),
// so the Mods tab and this package show the same install. What is installed and its release come from
// the library; this file holds the rest of the logic (the release's answer, the state file, texts). No Qt,
// no network; the dialogs and the threads are citra_qt/frame_dqxi.cpp.

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "common/common_types.h"
#include "core/mods/library.h"

namespace Homebrew::Dqxi {

constexpr u64 kTitleId = 0x0004000000199200ULL;
constexpr std::string_view kPackageId = "dqxi";
constexpr const char* kModId = "dq11-english-translation"; ///< the catalog entry
constexpr std::string_view kLatestUrl =
    "https://api.github.com/repos/World-Tree-Translation/DragonQuestXI3DSTranslation/releases/latest";
constexpr std::string_view kAssetPattern = "dqxi-en-*.zip"; ///< as the catalog entry's

/// The latest release, from GitHub's "releases/latest" reply (Emerald3ds::ParseRelease). `package`:
/// it has the file the library installs; a release with none is no update.
struct Latest {
    std::string tag;
    bool package = false;
};
std::optional<Latest> ParseLatest(std::string_view json);

/// What the mod library holds of it (Mods::Library::ListLoaded of kTitleId).
struct Installed {
    bool in_library = false; ///< there, on or off (not one that goes when the game stops)
    bool on = false;         ///< turned on
    std::string version;     ///< the release's tag, "v1"
    bool operator==(const Installed&) const = default;
};
Installed FindInstalled(const std::vector<Mods::ModInfo>& loaded);

/// The mod list may be a live copy from before the entry was added: puts the built-in copy's entry in.
/// An entry that is there stays as it is. Whether it was added.
bool AddMissingEntry(Mods::Catalog& catalog, const Mods::Catalog& built_in);
/// The same for the library's list, just before an install.
bool EnsureEntry(Mods::Library& library);

/// Whether the game list shows a file of these folders (path, with its subfolders).
bool InGameFolders(std::string_view file, const std::vector<std::pair<std::string, bool>>& folders);

/// An install's progress for the row and the dialog: the words and 0 to 1000 over the whole run.
/// `last` is what it was before; it never goes back. The library builds in its Installing phase, with
/// the bytes done; without them it opens the game (after the download) or copies the finished files.
struct Progress {
    std::string text;
    int permille = 0;
};
Progress ProgressOf(const Mods::State& state, int last);

/// user/dqxi/state.json: only what the library doesn't know.
struct State {
    std::string game;       ///< the game file the player picked ("" found by itself)
    std::string latest_tag; ///< what the last check found
    s64 last_check = 0;     ///< unix seconds of the last update check that had an answer
};
std::string SerializeState(const State& state);
State ParseState(std::string_view json); ///< a broken file is an empty state

} // namespace Homebrew::Dqxi
