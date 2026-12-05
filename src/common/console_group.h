// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

namespace Settings {

/// Which emulator's own copy of a graphics setting a game reads and writes (Settings::Graphics).
/// GBA is the group of GBA, Game Boy and Game Boy Color games.
enum class ConsoleGroup {
    N3DS,
    DS,
    GBA,
};

/// Whether a console's games go without Texture Filter `filter` (TextureFilter's value): GB/GBA
/// have no Bicubic (2) or ScaleForce (3): made for 3DS textures, they smear pixel art as if the
/// picture were smaller (ShownTextureFilter).
constexpr bool LacksTextureFilter(ConsoleGroup group, unsigned filter) {
    return group == ConsoleGroup::GBA && (filter == 2 || filter == 3);
}

} // namespace Settings
