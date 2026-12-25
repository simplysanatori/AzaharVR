// Copyright Azahar for Frame contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharVR layerpatches: turns a LayerPatches package (patch.json, code.bps and romfs/<path>.bps
// for each changed game file) into finished mod files at install time, from the player's own game.
// Azahar's loader reads romfs_ext/ at the top level only and refuses a BPS with metadata, so the
// files are made once here and nothing is slow when the game starts. No Qt.
//
// A romfs patch is a plain BPS against the game's file, or carries metadata (JSON):
//   {"src": "paca", "dst": {"paca": K}, "size": N, "crc": C}
// src: the game's file is a PACA container and is unpacked before the patch goes on; dst: the
// result is packed again, its first K tokens compressed; size and crc: the finished file's size and
// CRC32. Every key is optional, an unknown one refuses the package. code.bps is passed on as it is
// (Azahar applies it at each start) once the game's code is known to be the one it was made for.

#pragma once

#include <atomic>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "common/common_types.h"
#include "core/mods/archive.h"

namespace Mods::LayerPatches {

/// The catalog's "requires" for a package this module builds.
constexpr const char* kRequires = "layerpatches";

/// Why a build failed, as the menu shows it (Mods::ShortFailure); the log has the details.
constexpr const char* kWrongGame = "Wrong Version of the Game";
constexpr const char* kBadPackage = "Bad Archive";
constexpr const char* kNewerPackage = "Needs a Newer Version of Azahar for Frame";
constexpr const char* kNoGameFile = "Game File Not Found";
constexpr const char* kUnreadableGame = "Game File Not Readable";
constexpr const char* kEncryptedGame = "Game File Is Encrypted";
constexpr const char* kNoMemory = "Not Enough Memory";
constexpr const char* kReasons[] = {kWrongGame,      kBadPackage,    kNewerPackage, kNoGameFile,
                                    kUnreadableGame, kEncryptedGame, kNoMemory};

/// The player's game: its title, its decompressed .code and its romfs files.
struct Game {
    u64 title_id = 0;
    std::vector<u8> code;
    /// A romfs file by its path ("dir/file.bin"), false when there is none. Safe to call from
    /// several threads at once.
    std::function<bool(const std::string& romfs_path, std::vector<u8>& out)> read;
};

/// Opens a game Azahar loads (.3ds, .cci, .cxi, .app, .cia and the compressed ones): the base game
/// only, no mods and no update. nullopt with `error` set when it can't be read.
std::optional<Game> OpenGame(const std::string& path, std::string* error);

struct Built {
    std::string error; // non-empty: failed (kReasons, or "Cancelled"), `files` is empty
    std::vector<ArchiveFile> files; // "code.bps", "romfs/<path>"
    std::string id, version, name;  // from patch.json
};

/// Makes the package's files for `game`. All or nothing. Blocking, uses a few threads of its own;
/// `progress` (may be empty) is called on the calling thread with the bytes made and to make.
Built Build(const std::vector<ArchiveFile>& package, const Game& game,
            const std::function<void(u64 done, u64 total)>& progress,
            const std::atomic_bool* cancel);

// ---------------------------------------------------------------------------------------------
// The pieces (pure; every one takes untrusted bytes)

/// What a BPS patch says about itself, its own checksum checked.
struct BpsInfo {
    u64 source_size = 0;
    u64 target_size = 0;
    std::string_view metadata;
    std::size_t commands = 0; // where they start
    u32 source_crc = 0;
    u32 target_crc = 0;
};
/// nullopt when it is no BPS, damaged, or would make a file too big to be a game's.
std::optional<BpsInfo> ReadBps(std::string_view patch);

enum class BpsResult { Ok, WrongSource, BadPatch };
/// Applies a patch ReadBps read. The source must be the very file it was made for (size and CRC32).
BpsResult ApplyBps(std::string_view patch, const BpsInfo& info, std::span<const u8> source,
                   std::vector<u8>& out);

/// PACA: "PACA", u32 size of the unpacked form, then the data in Nintendo's backward LZSS (the one
/// .code uses). The unpacked form is "PACK", the same u32, the data. False when `in` isn't one.
bool UnpackPaca(std::span<const u8> in, std::vector<u8>& out);
/// Packs the unpacked form, its first `tokens` tokens compressed and the rest left as it is, byte
/// for byte as the packages' own packer does. False when `in` isn't one, when the result isn't
/// smaller or can't be unpacked in place (too many tokens), or on `cancel`.
bool PackPaca(std::span<const u8> in, u64 tokens, std::vector<u8>& out,
              const std::atomic_bool* cancel = nullptr);

} // namespace Mods::LayerPatches
