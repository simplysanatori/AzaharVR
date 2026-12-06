// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://github.com/lidor30/pokedaisy
//
// Runtime bridge for the optional PokeDaisy 3DS mod (off by default): runs at VBlank on the
// emulation thread via Common::FrameEmuPoll, receives right-stick input from InputBridge,
// restores the game's original camera before save-state serialization, and feeds live RAM +
// RomFS companion data to the VR Secondary Screen / Side Panel overlay.

#pragma once

#include <cstdint>
#include <memory>

namespace FileSys {
class RomFSReader;
}

namespace FrameXr::Menu {
class PokeDaisyCompanion;
}

namespace FrameXr::PokeDaisy3ds {

/// Called by the frontend when a 3DS game boots. Inert for non-supported Title IDs.
void OnGameBoot(uint64_t title_id, std::shared_ptr<FileSys::RomFSReader> romfs = nullptr);

/// Called when the running 3DS game stops.
void OnGameStop();

/// Called during XR teardown to join any background RomFS loader thread cleanly.
void Shutdown();

/// Clears cached renderer pointer when a PokeDaisyLayer tears down.
void ClearRenderer(const Menu::PokeDaisyCompanion* renderer);

/// True when the currently booted 3DS title is one of the 8 supported Pokémon titles.
bool SupportedGameRunning();

/// True when the opt-in Free Field Camera mod is currently active for the running game.
bool CameraEnabled();

/// True when the opt-in 3DS Companion mod is currently active for the running game.
bool CompanionEnabled();

/// True when Companion Location is set to Secondary Screen (default); false = Side Panel.
bool CompanionOnSecondaryScreen();

/// True when the Companion is actively replacing the 3DS Secondary Screen (not auto-yielded to a
/// game touch scene and not manually yielded by the player).
bool ShouldReplaceSecondary();

/// True when the Companion should be shown as a separate Side Panel beside the Primary Screen.
bool ShouldShowSidePanel();

/// Called by InputBridge each frame with the right stick axes (-1..1, right/up positive).
void PublishStick(float right_x, float right_y);

/// Current yaw angle (degrees) by which Gen 6 Circle Pad input should be rotated (0 in Gen 7 or
/// whenever inactive).
float CirclePadTurnDeg();

/// Restores the game's original camera values in guest RAM before System::SaveState serializes.
/// Safe to call from the emulation thread on any game (no-op if inactive).
void RestoreForSaveState();

/// Handles a normalized [0,1]x[0,1] tap on the Companion surface. Returns true if consumed.
bool OnCompanionTap(float u, float v);

/// Monotonic counter bumped whenever Companion RAM data, RomFS database, or UI state changes.
uint64_t CompanionGeneration();

/// Draws the latest Companion snapshot into `renderer` (thread-safe snapshot copy). Returns true
/// if rendered, false if Companion is inactive.
bool RenderCompanion(Menu::PokeDaisyCompanion& renderer);

} // namespace FrameXr::PokeDaisy3ds
