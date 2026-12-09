// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://pokedaisy.com
//
// The PokeDaisy Companion as the VR layer, the taps and the menu see it, whichever game it reads:
// a 3DS game (frame_xr/pokedaisy_3ds.h) or a DS game (frame_cores/pokedaisy_nds.h) puts its
// Source here while it runs. Its settings are the same three for both (Companion, Companion
// Location, Show in Flat). Here because frame_xr and frame_cores don't link each other.

#pragma once

#include <cstdint>

namespace Common::PokeDaisyCompanion {

/// The picture every Source draws, premultiplied RGBA8 (bytes R, G, B, A), 4:3.
inline constexpr int kWidth = 640;
inline constexpr int kHeight = 480;

enum class System : uint8_t { N3ds, Nds };

/// One game's companion. Every function may be called from any thread.
struct Source {
    System system = System::N3ds;
    /// A game it knows runs (its menu rows show); the companion may still be off.
    bool (*supported)() = nullptr;
    /// The Secondary Screen goes back to the game for now (the game wants its touch screen, or
    /// the player asked for it).
    bool (*yielded)() = nullptr;
    /// Changes whenever the picture would.
    uint64_t (*generation)() = nullptr;
    /// Draws kWidth x kHeight pixels into `rgba`. False: nothing to draw.
    bool (*render)(uint32_t* rgba) = nullptr;
    /// A press at [0,1] x [0,1] of the picture. True when it changed something.
    bool (*tap)(float u, float v) = nullptr;
};

/// While its game runs; `source` must live until Clear. Another Set replaces it.
void Set(const Source* source);
/// When the game stops (nothing if another Source took over).
void Clear(const Source* source);

/// The Companion setting (or the test switch AZAHARFRAME_PD3DS_COMPANION), any game.
bool CompanionOn();
/// A supported game runs: its companion's rows show.
bool SupportedGameRunning();
/// ... and it's a DS game.
bool SupportedNdsRunning();
/// ... and the Companion is on.
bool CompanionEnabled();
/// Companion Location: Secondary Screen (else Side Panel).
bool OnSecondaryScreen();
/// It shows in place of the Secondary Screen now.
bool ShouldReplaceSecondary();
/// It shows as the Side Panel now.
bool ShouldShowSidePanel();
uint64_t Generation();
bool Render(uint32_t* rgba);
bool Tap(float u, float v);

/// The VR layer, each frame it draws: the game is in VR now.
void NoteXrFrame();
/// A VR frame was drawn in the last half second.
bool XrPresenting();
/// Out of VR (Flat, the desktop): Show in Flat is on, and the companion is.
bool ShowInFlat();

} // namespace Common::PokeDaisyCompanion
