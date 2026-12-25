// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://pokedaisy.com

#include "common/pokedaisy_companion.h"

#include <atomic>
#include <chrono>

#include "common/frame_test_switches.h"
#include "common/settings.h"

namespace Common::PokeDaisyCompanion {

namespace {

std::atomic<const Source*> g_source{nullptr};
std::atomic<int64_t> g_xr_frame_ns{0};

int64_t NowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

const Source* Running() {
    const Source* s = g_source.load(std::memory_order_acquire);
    return s && s->supported && s->supported() ? s : nullptr;
}

} // namespace

void Set(const Source* source) {
    g_source.store(source, std::memory_order_release);
}

void Clear(const Source* source) {
    const Source* expected = source;
    g_source.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
}

bool CompanionOn() {
    if (const auto v = Common::FrameTestSwitches::Value("AZAHARFRAME_PD3DS_COMPANION")) {
        return *v == "1";
    }
    return Settings::values.vr_pd3ds_companion.GetValue();
}

bool SupportedGameRunning() {
    return Running() != nullptr;
}

bool SupportedNdsRunning() {
    const Source* s = Running();
    return s && s->system == System::Nds;
}

bool CompanionEnabled() {
    return Running() && CompanionOn();
}

bool OnSecondaryScreen() {
    return Settings::values.vr_pd3ds_companion_location.GetValue() == 0;
}

bool ShouldReplaceSecondary() {
    const Source* s = Running();
    return s && CompanionEnabled() && OnSecondaryScreen() && !(s->yielded && s->yielded());
}

bool ShouldShowSidePanel() {
    return CompanionEnabled() && !OnSecondaryScreen();
}

uint64_t Generation() {
    const Source* s = Running();
    return s && s->generation ? s->generation() : 0;
}

bool Render(uint32_t* rgba) {
    const Source* s = Running();
    return s && CompanionEnabled() && s->render && s->render(rgba);
}

bool Tap(float u, float v) {
    const Source* s = Running();
    return s && CompanionEnabled() && s->tap && s->tap(u, v);
}

void NoteXrFrame() {
    g_xr_frame_ns.store(NowNs(), std::memory_order_relaxed);
}

bool XrPresenting() {
    const int64_t at = g_xr_frame_ns.load(std::memory_order_relaxed);
    return at != 0 && NowNs() - at < 500'000'000;
}

bool ShowInFlat() {
    return CompanionEnabled() && Settings::values.pd_companion_flat.GetValue() && !XrPresenting();
}

} // namespace Common::PokeDaisyCompanion
