// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace FrameCores {

/// Whether a DS game needs 8 MB of main RAM, twice a DS's: Dragon Quest IX: Water's Edition keeps its
/// own code and memory above the first 4 MB and stops at its start without them. Told by the mod's
/// own files, "water/...", named in its ARM9 program: the title and code are the game's own, and the
/// header's checksum is another one in each version.
inline bool NeedsMoreMainRam(std::span<const std::uint8_t> rom) {
    constexpr std::size_t kHeader = 0x200;
    if (rom.size() < kHeader) {
        return false;
    }
    const auto text = [rom](std::size_t at, std::size_t size) {
        return std::string_view(reinterpret_cast<const char*>(rom.data()) + at, size);
    };
    const auto word = [rom](std::size_t at) -> std::size_t {
        return rom[at] | rom[at + 1] << 8 | rom[at + 2] << 16 |
               static_cast<std::size_t>(rom[at + 3]) << 24;
    };
    if (text(0x0C, 3) != "YDQ") {
        return false;
    }
    const std::size_t start = word(0x20);
    const std::size_t size = word(0x2C);
    if (start > rom.size() || size > rom.size() - start) {
        return false;
    }
    return text(start, size).find("water/walk6.bin") != std::string_view::npos;
}

} // namespace FrameCores
