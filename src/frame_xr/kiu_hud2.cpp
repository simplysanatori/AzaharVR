// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame kiuhud2: kiu_hud2.h.

#include <array>

#include "common/frame_test_switches.h"
#include "common/logging/log.h"
#include "frame_xr/kiu_hud2.h"
#include "frame_xr/kiu_powers_live.h"

namespace FrameXr::Kiu::Hud2 {

namespace {
constexpr std::array<const char*, kPieces> kPieceSwitches{
    "AZAHARFRAME_KIU_HUD2_HEARTS", "AZAHARFRAME_KIU_HUD2_ITEM", "AZAHARFRAME_KIU_HUD2_POWER",
    "AZAHARFRAME_KIU_HUD2_HELD", "AZAHARFRAME_KIU_HUD2_POPUP"};
} // namespace

Asked AskedNow() {
    Asked a;
    a.on = Common::FrameTestSwitches::Value("AZAHARFRAME_KIU_HUD2") == "1";
    if (!a.on) {
        return a;
    }
    for (std::size_t i = 0; i < kPieces; ++i) {
        a.piece[i] = Common::FrameTestSwitches::Value(kPieceSwitches[i]) != "0";
    }
    const Vis::Powers::Settings powers = Powers::SettingsNow();
    a.power_menu = powers.powers;
    a.power_dots = powers.dots;
    return a;
}

void Part(bool game) {
    const bool on = game && Wanted();
    if (VideoCore::KiuHud2::g_live.part.exchange(on, std::memory_order_relaxed) != on) {
        LOG_INFO(Frontend, "xr: Kid Icarus hooks: the bottom screen's HUD part {}",
                 on ? "on" : "off");
    }
}

} // namespace FrameXr::Kiu::Hud2
