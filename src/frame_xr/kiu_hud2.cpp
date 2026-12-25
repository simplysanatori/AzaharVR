// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame kiuhud2: kiu_hud2.h.

#include <array>

#include "common/frame_test_switches.h"
#include "common/logging/log.h"
#include "common/settings.h"
#include "frame_xr/kiu_hud2.h"
#include "frame_xr/kiu_powers_live.h"

namespace FrameXr::Kiu::Hud2 {

namespace {
constexpr std::array<const char*, kPieces> kPieceSwitches{
    "AZAHARFRAME_KIU_HUD2_HEARTS", "AZAHARFRAME_KIU_HUD2_ITEM", "AZAHARFRAME_KIU_HUD2_POWER",
    "AZAHARFRAME_KIU_HUD2_HELD", "AZAHARFRAME_KIU_HUD2_POPUP", "AZAHARFRAME_KIU_HUD2_BOSS"};
} // namespace

Asked AskedNow() {
    Asked a;
    const auto sw = Common::FrameTestSwitches::Value("AZAHARFRAME_KIU_HUD2");
    const bool first_person = FirstPerson::On();
    a.on = OnFor(sw ? sw->c_str() : nullptr, first_person,
                 first_person ? FirstPerson::BottomScreenNow().mode : FirstPerson::BottomScreen::Off);
    if (!a.on) {
        return a;
    }
    // Bottom Screen HUD's settings (Hearts and Intensity, Items, Treasure Pop-up); a piece's switch
    // at 0 or 1 wins.
    const auto& v = Settings::values;
    a.piece = PiecesWanted(v.vr_kiu_bottom_hud_hearts.GetValue(),
                           v.vr_kiu_bottom_hud_items.GetValue(),
                           v.vr_kiu_bottom_hud_popup.GetValue());
    for (std::size_t i = 0; i < kPieces; ++i) {
        const auto piece = Common::FrameTestSwitches::Value(kPieceSwitches[i]);
        if (piece == "0" || piece == "1") {
            a.piece[i] = piece == "1";
        }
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
