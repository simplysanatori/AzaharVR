// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

// AzaharFrame kiuguns: a hook the HID service calls on the emulation thread at each pad update
// (about 234 times a second of the game's time, always, whatever the game enables), with the
// emulated clock. frame_xr reads a few values of a game's memory there (frame_xr/kiu_weapon.h):
// on the emulation thread, so never while the game writes them. Unset: nothing.
// AzaharFrame kiuaim2: a second hook, Direct Aim's (frame_xr/kiu_probe.h), run at each pad update
// too and at each VBlank (video_core/gpu.cpp), where it writes the game's reticle between the
// game's frames.
// AzaharFrame kiuturn: a third, Right Stick turning's (frame_xr/kiu_turn.h), at the same two places.
// AzaharFrame kiuhook: a fourth, the game-code patches' (frame_xr/kiu_hooks.h), at each VBlank.

#pragma once

#include <atomic>
#include <cstdint>

namespace Common::FrameEmuPoll {

using Hook = void (*)(int64_t ticks);

inline std::atomic<Hook>& Slot() {
    static std::atomic<Hook> hook{nullptr};
    return hook;
}

inline void Set(Hook hook) {
    Slot().store(hook, std::memory_order_release);
}

inline std::atomic<Hook>& AimSlot() {
    static std::atomic<Hook> hook{nullptr};
    return hook;
}

inline void SetAim(Hook hook) {
    AimSlot().store(hook, std::memory_order_release);
}

/// AzaharFrame kiuaim2: Direct Aim's hook alone (the VBlank).
inline void RunAim(int64_t ticks) {
    if (const Hook hook = AimSlot().load(std::memory_order_acquire)) {
        hook(ticks);
    }
}

/// AzaharFrame kiuturn: Right Stick turning's hook (frame_xr/kiu_turn.h): at each VBlank after
/// Direct Aim's (`vblank` true: it writes the camera's turn) and at each pad update (false: its
/// trace only). Set only while its test switches are on.
using TurnHook = void (*)(int64_t ticks, bool vblank);

inline std::atomic<TurnHook>& TurnSlot() {
    static std::atomic<TurnHook> hook{nullptr};
    return hook;
}

inline void SetTurn(TurnHook hook) {
    TurnSlot().store(hook, std::memory_order_release);
}

inline void RunTurn(int64_t ticks, bool vblank) {
    if (const TurnHook hook = TurnSlot().load(std::memory_order_acquire)) {
        hook(ticks, vblank);
    }
}

/// AzaharFrame kiuhook: the game-code patches' hook (frame_xr/kiu_hooks.h), at each VBlank after
/// the two above. Set when Kid Icarus: Uprising boots.
inline std::atomic<Hook>& PatchSlot() {
    static std::atomic<Hook> hook{nullptr};
    return hook;
}

inline void SetPatch(Hook hook) {
    PatchSlot().store(hook, std::memory_order_release);
}

inline void RunPatch(int64_t ticks) {
    if (const Hook hook = PatchSlot().load(std::memory_order_acquire)) {
        hook(ticks);
    }
}

/// AzaharVR sm3dl: Super Mario 3D Land's built-in fixes (frame_xr/sm3dl_hooks.h), at each
/// VBlank. Set when that game first boots.
inline std::atomic<Hook>& GameFixSlot() {
    static std::atomic<Hook> hook{nullptr};
    return hook;
}

inline void SetGameFix(Hook hook) {
    GameFixSlot().store(hook, std::memory_order_release);
}

inline void RunGameFix(int64_t ticks) {
    if (const Hook hook = GameFixSlot().load(std::memory_order_acquire)) {
        hook(ticks);
    }
}

/// AzaharVR dq8: Dragon Quest VIII's built-in fix (frame_xr/dq8_hooks.h), at each VBlank. Set
/// when that game first boots; its own slot, so a session that runs both games keeps both.
inline std::atomic<Hook>& Dq8FixSlot() {
    static std::atomic<Hook> hook{nullptr};
    return hook;
}

inline void SetDq8Fix(Hook hook) {
    Dq8FixSlot().store(hook, std::memory_order_release);
}

inline void RunDq8Fix(int64_t ticks) {
    if (const Hook hook = Dq8FixSlot().load(std::memory_order_acquire)) {
        hook(ticks);
    }
}

/// Optional PokeDaisy 3DS mod hook (frame_xr/pokedaisy_3ds.h), at each VBlank for supported
/// Pokémon 3DS titles. Null for all other games.
inline std::atomic<Hook>& PokeDaisySlot() {
    static std::atomic<Hook> hook{nullptr};
    return hook;
}

inline void SetPokeDaisy(Hook hook) {
    PokeDaisySlot().store(hook, std::memory_order_release);
}

inline void RunPokeDaisy(int64_t ticks) {
    if (const Hook hook = PokeDaisySlot().load(std::memory_order_acquire)) {
        hook(ticks);
    }
}

/// Optional callback invoked right before System::SerializeState serializes guest memory (used to
/// restore vanilla camera values before save states so zoomed/turned cameras are never baked in).
using SaveHook = void (*)();

inline std::atomic<SaveHook>& BeforeSaveStateSlot() {
    static std::atomic<SaveHook> hook{nullptr};
    return hook;
}

inline void SetBeforeSaveState(SaveHook hook) {
    BeforeSaveStateSlot().store(hook, std::memory_order_release);
}

inline void RunBeforeSaveState() {
    if (const SaveHook hook = BeforeSaveStateSlot().load(std::memory_order_acquire)) {
        hook();
    }
}

/// The pad update: Direct Aim's hook, then the reads (AzaharFrame kiuturn: then the turn's trace).
inline void Run(int64_t ticks) {
    RunAim(ticks);
    if (const Hook hook = Slot().load(std::memory_order_acquire)) {
        hook(ticks);
    }
    RunTurn(ticks, false);
}

} // namespace Common::FrameEmuPoll
