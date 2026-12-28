// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharVR dsmods: applies a ROM patch (BPS or xdelta3) to the player's own game, in
// memory, on the device. Patches are untrusted downloads: every size, offset and checksum is
// checked, and a bad patch gives an error, never a crash or a partial file. No Qt, no network.

#pragma once

#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <vector>
#include "common/common_types.h"

namespace Homebrew::RomPatch {

enum class Format { Unknown, Bps, Xdelta };

/// What a patch is, by its first bytes ("BPS1"; VCDIFF's D6 C3 C4).
Format Detect(std::span<const u8> patch);

/// A patched game bigger than this is refused (the largest DS cartridge is 512 MiB).
constexpr u64 kMaxOutput = 512ULL * 1024 * 1024;

/// Receives the patched game in order. Returns false to stop.
using Sink = std::function<bool(std::span<const u8>)>;

/// Applies `patch` to `base`, handing the result to `sink`. "" on success, else why (a sentence
/// for the player). BPS checks the base's, the result's and the patch's CRC-32; xdelta3 checks
/// each window's Adler-32 when the patch has them.
std::string Apply(std::span<const u8> base, std::span<const u8> patch, const Sink& sink,
                  u64 max_output = kMaxOutput);

/// Apply into memory (tests, small games).
std::string ApplyToVector(std::span<const u8> base, std::span<const u8> patch,
                          std::vector<u8>* out, u64 max_output = kMaxOutput);

/// Apply into the file `dest` (UTF-8 path): written to dest + ".part", renamed when whole and
/// right; nothing is left behind on failure.
std::string ApplyToFile(std::span<const u8> base, std::span<const u8> patch,
                        const std::string& dest, u64 max_output = kMaxOutput);

} // namespace Homebrew::RomPatch
