// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://pokedaisy.com
//
// Runtime bridge for the optional PokeDaisy 3DS mod (off by default): runs at VBlank on the
// emulation thread via Common::FrameEmuPoll, receives right-stick input from InputBridge,
// restores the game's original camera before save-state serialization, and feeds live RAM +
// RomFS companion data to the shared PokeDaisy Companion (common/pokedaisy_companion.h), which
// the VR layer shows on the Secondary Screen or as the Side Panel.

#pragma once

#include <cstdint>
#include <memory>

namespace FileSys {
class RomFSReader;
}

namespace FrameXr::PokeDaisy3ds {

/// Called by the frontend when a 3DS game boots. Inert for non-supported Title IDs.
void OnGameBoot(uint64_t title_id, std::shared_ptr<FileSys::RomFSReader> romfs = nullptr);

/// Called when the running 3DS game stops.
void OnGameStop();

/// Called during XR teardown to join any background RomFS loader thread cleanly.
void Shutdown();

/// True when the currently booted 3DS title is one of the 8 supported Pokémon titles.
bool SupportedGameRunning();

/// True when the opt-in Free Field Camera mod is currently active for the running game.
bool CameraEnabled();

/// Called by InputBridge each frame with the right stick axes (-1..1, right/up positive).
void PublishStick(float right_x, float right_y);

/// Current yaw angle (degrees) by which Gen 6 Circle Pad input should be rotated (0 in Gen 7 or
/// whenever inactive).
float CirclePadTurnDeg();

/// Restores the game's original camera values in guest RAM before System::SaveState serializes.
/// Safe to call from the emulation thread on any game (no-op if inactive).
void RestoreForSaveState();

} // namespace FrameXr::PokeDaisy3ds
