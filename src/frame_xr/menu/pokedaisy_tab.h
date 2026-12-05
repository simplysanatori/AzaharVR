// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://github.com/lidor30/pokedaisy
//
// Mods tab's PokeDaisy segment (Cheats | Mods | Textures | PokeDaisy), shown only while one of
// the 8 supported 3DS Pokémon titles is open. Off by default; never auto-applies.

#pragma once

namespace FrameXr::Menu {

struct PokeDaisy3dsModel {
    bool shown = false; ///< true while a supported 3DS Pokémon title is running
    bool operator==(const PokeDaisy3dsModel&) const = default;
};

/// PROPOSED strings (draft until owner wording approval).
inline constexpr const char* kPokeDaisySegment = "PokeDaisy";
inline constexpr const char* kPd3dsCameraRow = "Free Field Camera";
inline constexpr const char* kPd3dsCameraTip =
    "Turn and tilt the field camera with the right stick.";
inline constexpr const char* kPd3dsZoomRow = "Field Camera Zoom";
inline constexpr const char* kPd3dsZoomTip =
    "Pull the field camera back to see more of the map.";
inline constexpr const char* kPd3dsCompanionRow = "Companion";
inline constexpr const char* kPd3dsCompanionTip = "Party, bag, wild Pokemon and battle hints.";
inline constexpr const char* kPd3dsCompanionWhereRow = "Companion Location";
inline constexpr const char* kPd3dsCompanionWhereTip = "Where the Companion shows.";

} // namespace FrameXr::Menu
