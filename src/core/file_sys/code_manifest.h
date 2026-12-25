// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

// AzaharVR timing: code.json beside a mod's code patch (mods/<TID>/code.json, or in exefs/): how
// much .bss the patch needs, and the game builds it is for. After Azahar RF's mod.ini
// (rfandango/azahar-rf, core/file_sys/bundled_mods.cpp).
//
//   {"format": 1,
//    "bss_size": "0x5C2000",               the .bss the patched code needs, in bytes (or a number);
//                                          the game's own is kept when it is larger. Optional.
//    "exheader_sha256": ["<64 hex>", ...], SHA-256 of the game's extended header (0x800 bytes)
//                                          with its .bss size (4 bytes at 0x3C) zeroed
//    "code_sha256": ["<64 hex>", ...]}     SHA-256 of its .code, decompressed, without .bss
//
// One match of either is enough; at least one hash must be given. A mod whose manifest matches
// nothing, or can't be read, is left out of the run (ModSkip) and the player is told. A patch
// without a manifest is applied as ever. With a manifest in the mods folder, an exheader.bin there
// is not used: it is read before the game's code can be checked.

#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "common/common_types.h"

struct ExHeader_Header;

namespace FileSys::CodeManifest {

constexpr const char* kFileName = "code.json";

struct Manifest {
    u32 bss_size = 0; ///< 0: the game's own
    std::vector<std::string> exheader_sha256; ///< lower case
    std::vector<std::string> code_sha256;
};

/// nullopt, with `error` set, for a manifest that breaks the rules above.
std::optional<Manifest> Parse(std::string_view json, std::string* error = nullptr);

/// The manifest as a code.json's text (Parse gives it back).
std::string ToJson(const Manifest& manifest);

/// The two hashes a manifest is checked against, lower case.
std::string ExheaderHash(const ExHeader_Header& exheader);
std::string CodeHash(std::span<const u8> code);

/// Whether the mod is made for the game with these hashes.
bool Matches(const Manifest& manifest, std::string_view exheader_hash, std::string_view code_hash);

/// The .bss to give the game: the larger one, or nullopt when it would not fit into the memory the
/// image may take, with its .data ending at `data_end`.
std::optional<u32> BssSize(const Manifest& manifest, u32 game_bss, u32 data_end);

/// What the player is told about a mod that was left out: "<Mod> Not Applied: Made for ...". The
/// loader sets it, the frontend takes it once the game has started ("" none).
void SetNotice(std::string text);
std::string TakeNotice();

} // namespace FileSys::CodeManifest
