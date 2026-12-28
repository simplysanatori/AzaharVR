// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Mods for DS games that are a patch for the whole game file (Dragon Quest IX: Water's Edition),
// from the mod list's "ds_mods" (core/mods/catalog.h). The patch is the author's own release,
// fetched when the player installs it and applied here to the player's own game file, which is
// never changed. None is bundled or re-hosted.
//
// An installed mod is a folder in the game's own (GameFolder): mods/<id>/ with
//   mod.json      its name, version and patched file, and whether it is on
//   played.txt    the version last played
//   <name>.nds    the patched game
// and, once played, the patched game's battery save, save states and cheats, so the game as it was
// keeps its own. One is on at a time. Everything applies from the next start of the game.
//
// The release's answer and the patch are hostile until checked. No Qt; the network is the caller's.

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/mods/catalog.h"

namespace FrameCores::DsMods {

inline constexpr std::uint64_t kMaxPatch = 64ULL * 1024 * 1024;

/// Why an install failed that is the player's to put right (the rest: Mods::ShortFailure).
inline constexpr const char* kOtherFile = "Needs an Unmodified Game File";
inline constexpr const char* kCancelled = "Cancelled";
inline constexpr const char* kEncrypted = "Needs a Decrypted Game File or bios7.bin";

struct Installed {
    std::string id;
    std::string name;
    std::string version;
    std::string file; ///< the patched game, in the mod's folder
    std::uint64_t size = 0;
    bool on = false;
};

/// What is in the game's folder, by id.
std::vector<Installed> List(const std::string& game_dir);

/// Turns an installed mod on (and any other off) or off.
bool SetOn(const std::string& game_dir, const std::string& id, bool on);
/// Removes the patched game. The mod's saves stay, for when it is installed again.
bool Remove(const std::string& game_dir, const std::string& id);

/// What a start of the game plays: the mod that is on. Nothing when none is, or its file is gone.
struct Launch {
    std::string id;
    std::string rom; ///< path of the patched game
    std::string dir; ///< in the place of the game's own folder
};
/// Called as the game starts; `rom_path` is the player's game. A mod with no battery save of its own
/// gets a copy of the game's (now and not at Install, while the game may still run and save). After
/// an update the old version's save states are put aside ("states <version>"): they hold the old
/// version's code. Its battery save stays.
std::optional<Launch> Prepare(const std::string& game_dir, const std::string& rom_path);

/// The newest release.
struct Release {
    std::string version; ///< its tag
    std::string url;     ///< the patch
    std::string sha256;  ///< as GitHub has it, "" when it has none
    std::uint64_t size = 0;
};
/// "https://api.github.com/repos/..."
std::string ReleaseUrl(const Mods::DsEntry& entry);
std::optional<Release> ParseRelease(const Mods::DsEntry& entry, std::string_view json,
                                    std::string* error = nullptr);

/// Fetches `url` into the file `dest`, "" on success.
using Download = std::function<std::string(const std::string& url, const std::string& dest,
                                           std::uint64_t max_bytes)>;

/// Undoes the cartridge's own encryption (KEY1) of a game's secure area, 0x800 bytes at 0x4000 of
/// the file, with the table in the DS's ARM7 BIOS. False, and `game` is as it was, when it isn't
/// encrypted, or not with that table.
bool DecryptSecureArea(std::vector<std::uint8_t>& game, const std::vector<std::uint8_t>& bios7);

/// Fetches the patch, applies it to the player's game (`rom_path`, also in a .zip) and turns the
/// mod on; an installed one is replaced only once the new one is whole. `bios7_path`: the player's
/// DS ARM7 BIOS, for a dump whose secure area is still encrypted ("" or no such file: none).
/// Blocking. "" on success, else why.
/// `stop`: the player gave up (kCancelled, and nothing has changed).
std::string Install(const Mods::DsEntry& entry, const Release& release, const std::string& rom_path,
                    const std::string& game_dir, const std::string& bios7_path,
                    const Download& download, const std::function<bool()>& stop = {});

} // namespace FrameCores::DsMods
