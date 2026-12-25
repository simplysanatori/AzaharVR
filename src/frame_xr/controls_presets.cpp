// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <algorithm>
#include <cctype>
#include <string>
#include "common/logging/log.h"
#include "common/settings.h"
#include "frame_xr/controls_presets.h"

// AzaharFrame kiu: Controls presets as starting values only (controls_presets.h).
namespace FrameXr {

namespace {
std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool NamesCStick(const std::string& text) {
    const std::string t = Lower(text);
    return t.find("cstick") != std::string::npos || t.find("c-stick") != std::string::npos ||
           t.find("c_stick") != std::string::npos;
}
} // namespace

bool CStickModInstalled(const std::vector<Mods::ModInfo>& mods) {
    for (const Mods::ModInfo& m : mods) {
        if (m.state != Mods::ModState::Active) {
            continue; // in the library only
        }
        for (const char* id : kCStickModIds) {
            if (m.id == id) {
                return true;
            }
        }
        if (m.managed && m.id.rfind(Mods::kZipPrefix, 0) != 0) {
            continue; // another catalogue mod: its id decides
        }
        if (NamesCStick(m.id) || NamesCStick(m.name)) {
            return true;
        }
        for (const std::string& f : m.files) {
            if (f == "code.bin" || f == "exefs/code.bin" || NamesCStick(f)) {
                return true;
            }
        }
    }
    return false;
}

bool CStickModInstalled(uint64_t title_id) {
    return CStickModInstalled(Mods::Default().ListLoaded(title_id));
}

bool IsCStickModId(std::string_view id) {
    for (const char* known : kCStickModIds) {
        if (id == known) {
            return true;
        }
    }
    return id.rfind("kiu-cstick-aim-", 0) == 0;
}

std::vector<std::string> CStickModFiles(const std::vector<Mods::ModInfo>& mods) {
    std::vector<std::string> files;
    for (const Mods::ModInfo& m : mods) {
        if (m.state != Mods::ModState::Active) {
            continue; // in the library only: not in the mods folder
        }
        bool cstick = IsCStickModId(m.id);
        if (!cstick && !(m.managed && m.id.rfind(Mods::kZipPrefix, 0) != 0)) {
            cstick = CStickModInstalled(std::vector<Mods::ModInfo>{m}); // by hand or from a zip
        }
        if (cstick) {
            files.insert(files.end(), m.files.begin(), m.files.end());
        }
    }
    // A code replacement put in by hand is listed by file ("exefs/code.bin" and "exheader.bin"
    // are items of their own): its exheader describes that code, so it goes out with it.
    const auto has = [&files](std::string_view f) {
        return std::find(files.begin(), files.end(), f) != files.end();
    };
    if ((has("exefs/code.bin") || has("code.bin")) && !has("exheader.bin")) {
        for (const Mods::ModInfo& m : mods) {
            if (m.state == Mods::ModState::Active && !m.managed &&
                std::find(m.files.begin(), m.files.end(), "exheader.bin") != m.files.end()) {
                files.push_back("exheader.bin");
                break;
            }
        }
    }
    return files;
}

void MirrorGyroAim() {
    auto& v = Settings::values;
    auto& done = v.vr_controls_preset_done;
    const uint32_t before = done.GetValue();
    uint32_t now = before & ~kGyroAimMirrorMask;
    if (!v.vr_gyro_aim.UsingGlobal()) {
        now |= ((std::min<uint32_t>(v.vr_gyro_aim.GetValue(), 2) + 1) << kGyroAimMirrorShift) &
               kGyroAimMirrorMask;
    }
    if (now != before) {
        done.SetGlobal(false);
        done.SetValue(now);
    }
}

bool RestoreGyroAim() {
    auto& v = Settings::values;
    const uint32_t mirror =
        (v.vr_controls_preset_done.GetValue() & kGyroAimMirrorMask) >> kGyroAimMirrorShift;
    if (mirror == 0 || !v.vr_gyro_aim.UsingGlobal()) {
        return false;
    }
    v.vr_gyro_aim.SetGlobal(false);
    v.vr_gyro_aim.SetValue(mirror - 1);
    LOG_INFO(Frontend, "xr: Gyro Aim {} for this game, from vr_controls_preset_done (its key was "
                       "dropped by an older build)",
             mirror - 1);
    return true;
}

namespace {
// AzaharFrame kiuguns: a game's own switch in two bits of vr_controls_preset_done (0: global).
void MirrorSwitch(Settings::SwitchableSetting<bool>& setting, uint32_t shift) {
    auto& done = Settings::values.vr_controls_preset_done;
    const uint32_t before = done.GetValue();
    uint32_t now = before & ~(3u << shift);
    if (!setting.UsingGlobal()) {
        now |= (setting.GetValue() ? 2u : 1u) << shift;
    }
    if (now != before) {
        done.SetGlobal(false);
        done.SetValue(now);
    }
}

bool RestoreSwitch(Settings::SwitchableSetting<bool>& setting, uint32_t shift, const char* name) {
    const uint32_t mirror = (Settings::values.vr_controls_preset_done.GetValue() >> shift) & 3u;
    if (mirror == 0 || mirror > 2 || !setting.UsingGlobal()) {
        return false;
    }
    setting.SetGlobal(false);
    setting.SetValue(mirror == 2);
    LOG_INFO(Frontend, "xr: {} {} for this game, from vr_controls_preset_done (its key was "
                       "dropped by an older build)",
             name, mirror == 2 ? "on" : "off");
    return true;
}
} // namespace

void MirrorWeaponInHand() { // AzaharFrame kiuguns
    MirrorSwitch(Settings::values.vr_light_gun_weapon, kWeaponMirrorShift);
    MirrorSwitch(Settings::values.vr_light_gun_laser, kLaserMirrorShift);
    MirrorSwitch(Settings::values.vr_light_gun_flash, kFlashMirrorShift); // AzaharFrame kiuflash
    MirrorSwitch(Settings::values.vr_light_gun_projectile, kProjectileMirrorShift);
}

bool RestoreWeaponInHand() { // AzaharFrame kiuguns
    const bool weapon =
        RestoreSwitch(Settings::values.vr_light_gun_weapon, kWeaponMirrorShift, "Weapon in Hand");
    const bool laser =
        RestoreSwitch(Settings::values.vr_light_gun_laser, kLaserMirrorShift, "Laser Sight");
    const bool flash = // AzaharFrame kiuflash
        RestoreSwitch(Settings::values.vr_light_gun_flash, kFlashMirrorShift, "Muzzle Flash");
    const bool projectile = RestoreSwitch(Settings::values.vr_light_gun_projectile,
                                          kProjectileMirrorShift, "Projectiles");
    return weapon || laser || flash || projectile;
}

namespace {
// AzaharFrame kiufix: a game's own percent (`lo` to `lo + 100`, steps of 10) in four bits.
void MirrorPercent(Settings::SwitchableSetting<u32, true>& setting, uint32_t shift, uint32_t lo,
                   uint32_t& now) {
    now &= ~(0xFu << shift);
    if (!setting.UsingGlobal()) {
        const uint32_t v = std::clamp<uint32_t>(setting.GetValue(), lo, lo + 100);
        now |= (((v - lo + 5) / 10) + 1) << shift;
    }
}
bool RestorePercent(Settings::SwitchableSetting<u32, true>& setting, uint32_t shift, uint32_t lo,
                    const char* name) {
    const uint32_t mirror = (Settings::values.vr_controls_preset_done.GetValue() >> shift) & 0xFu;
    if (mirror == 0 || mirror > 11 || !setting.UsingGlobal()) {
        return false;
    }
    setting.SetGlobal(false);
    setting.SetValue(lo + (mirror - 1) * 10);
    LOG_INFO(Frontend, "xr: {} {} % for this game, from vr_controls_preset_done (its key was "
                       "dropped by an older build)",
             name, lo + (mirror - 1) * 10);
    return true;
}
} // namespace

void MirrorAimExtras() { // AzaharFrame kiufix
    auto& v = Settings::values;
    auto& done = v.vr_controls_preset_done;
    const uint32_t before = done.GetValue();
    uint32_t now = before;
    MirrorPercent(v.vr_light_gun_recoil_charged, kChargedMirrorShift, 0, now);
    MirrorPercent(v.vr_light_gun_recoil_rapid, kRapidMirrorShift, 0, now);
    now &= ~(3u << kWeaponSizeMirrorShift);
    if (!v.vr_light_gun_weapon_size.UsingGlobal()) {
        now |= (std::min<uint32_t>(v.vr_light_gun_weapon_size.GetValue(), 1) + 1)
               << kWeaponSizeMirrorShift;
    }
    MirrorPercent(v.vr_light_gun_weapon_scale, kWeaponScaleMirrorShift, 50, now);
    if (now != before) {
        done.SetGlobal(false);
        done.SetValue(now);
    }
}

bool RestoreAimExtras() { // AzaharFrame kiufix
    auto& v = Settings::values;
    bool any = RestorePercent(v.vr_light_gun_recoil_charged, kChargedMirrorShift, 0, "Charged Shot");
    any |= RestorePercent(v.vr_light_gun_recoil_rapid, kRapidMirrorShift, 0, "Rapid Fire");
    const uint32_t size =
        (v.vr_controls_preset_done.GetValue() >> kWeaponSizeMirrorShift) & 3u;
    if (size != 0 && size <= 2 && v.vr_light_gun_weapon_size.UsingGlobal()) {
        v.vr_light_gun_weapon_size.SetGlobal(false);
        v.vr_light_gun_weapon_size.SetValue(size - 1);
        LOG_INFO(Frontend, "xr: Weapon Size {} for this game, from vr_controls_preset_done", size - 1);
        any = true;
    }
    any |= RestorePercent(v.vr_light_gun_weapon_scale, kWeaponScaleMirrorShift, 50, "Weapon Scale");
    return any;
}

int ResetAngelsAimToDefaults(const ControlsPreset& preset) {
    auto& v = Settings::values;
    auto& done_setting = v.vr_controls_preset_done;
    if ((done_setting.GetValue() & kPresetAngelsAimDefaults) != 0) {
        return 0;
    }
    int changed = 0;
    const auto reset = [&](auto& setting) {
        if (!setting.UsingGlobal()) {
            setting.SetGlobal(true); // the game's own value goes
            ++changed;
        }
        if (setting.GetValue(true) != setting.GetDefault()) {
            setting.SetValue(setting.GetDefault()); // the global one, while UsingGlobal
            ++changed;
        }
    };
    reset(v.vr_kiu_trigger_layout);
    reset(v.vr_kiu_wrist_screen);
    reset(v.vr_kiu_talk_panel);
    reset(v.vr_kiu_over_shoulder);
    reset(v.vr_kiu_snap_turn);
    reset(v.vr_kiu_bottom_screen);
    reset(v.vr_kiu_bottom_size);
    reset(v.vr_kiu_bottom_opacity);
    reset(v.vr_kiu_talk_portraits);
    reset(v.vr_kiu_talk_portraits_opacity);
    reset(v.vr_kiu_bottom_hud_hearts); // AzaharFrame kiuhud2
    reset(v.vr_kiu_bottom_hud_items);
    reset(v.vr_kiu_bottom_hud_popup);
    reset(v.vr_kiu_portraits_both);
    reset(v.vr_kiu_portraits_linked);
    reset(v.vr_kiu_portraits_across);
    reset(v.vr_kiu_portraits_height);
    reset(v.vr_kiu_power_menu);
    reset(v.vr_kiu_power_menu_opacity);
    reset(v.vr_kiu_power_menu_across);
    reset(v.vr_kiu_power_menu_height);
    reset(v.vr_kiu_hud);
    reset(v.vr_kiu_hud_size);
    reset(v.vr_kiu_hud_opacity);
    reset(v.vr_kiu_hud_linked);
    reset(v.vr_kiu_hud_across);
    reset(v.vr_kiu_hud_height);
    reset(v.vr_kiu_subtitle_size);
    reset(v.vr_kiu_subtitle_height);
    reset(v.vr_kiu_bar_across);
    reset(v.vr_kiu_bar_height);
    reset(v.vr_kiu_score_across);
    reset(v.vr_kiu_score_height);
    reset(v.vr_kiu_arm);
    reset(v.vr_kiu_hide_off_hand);
    reset(v.vr_kiu_cutscenes);
    reset(v.vr_kiu_wrist_angle);
    reset(v.vr_kiu_wrist_along);
    reset(v.vr_kiu_bottom_x);
    reset(v.vr_kiu_bottom_y);
    reset(v.vr_kiu_reticle_size);
    reset(v.vr_kiu_marker_size);
    reset(v.vr_kiu_game_camera);
    reset(v.vr_kiu_pit_opacity);
    reset(v.vr_kiu_stick_click);
    reset(v.vr_kiu_dodge);
    reset(v.vr_kiu_60fps);
    // The aim tuning: the preset's values as the game's own.
    const auto give = [&](auto& setting, auto value) {
        if (setting.UsingGlobal() || setting.GetValue() != value) {
            setting.SetGlobal(false);
            setting.SetValue(value);
            ++changed;
        }
    };
    if (preset.light_gun_lock >= 0) {
        give(v.vr_light_gun_lock, preset.light_gun_lock != 0);
    }
    if (preset.turn_speed > 0.0f) {
        give(v.vr_light_gun_turn_speed, preset.turn_speed);
    }
    if (preset.turn_speed_vertical > 0.0f) {
        give(v.vr_light_gun_turn_speed_vertical, preset.turn_speed_vertical);
    }
    if (preset.turn_zone >= 0) {
        give(v.vr_light_gun_turn_zone, static_cast<u32>(preset.turn_zone));
    }
    if (preset.weapon_scale != 0) {
        give(v.vr_light_gun_weapon_scale, preset.weapon_scale);
    }
    if (preset.muzzle_flash_size != 0) {
        give(v.vr_light_gun_muzzle_flash_size, preset.muzzle_flash_size);
    }
    if (preset.projectile_size != 0) {
        give(v.vr_light_gun_projectile_size, preset.projectile_size);
    }
    if (preset.projectile_speed != 0) {
        give(v.vr_light_gun_projectile_speed, preset.projectile_speed);
    }
    if (preset.projectile_opacity != 0) {
        give(v.vr_light_gun_projectile_opacity, preset.projectile_opacity);
    }
    done_setting.SetGlobal(false);
    done_setting.SetValue(done_setting.GetValue() | kPresetAngelsAimDefaults | kPresetAimTuning);
    LOG_INFO(Frontend, "xr: {}: Angel's Aim's settings put back to 1.4.0's defaults ({} values)",
             preset.name, changed);
    return changed;
}

uint32_t ApplyControlsPreset(const ControlsPreset& preset, bool cstick_mod_installed) {
    auto& v = Settings::values;
    auto& done_setting = v.vr_controls_preset_done;
    const uint32_t done_before = done_setting.GetValue();
    uint32_t done = done_before;
    uint32_t given = 0;
    const auto offer = [&](auto& setting, auto value, uint32_t bit, const char* what) {
        if ((done & bit) != 0) {
            return; // decided before: the player's choice since then stays
        }
        if (!setting.UsingGlobal()) {
            done |= bit; // the game's own value (the player's, or given before) stays
            return;
        }
        if (setting.GetValue() != setting.GetDefault()) {
            return; // a global value the player chose
        }
        setting.SetGlobal(false);
        setting.SetValue(value);
        done |= bit;
        given |= bit;
        LOG_INFO(Frontend, "xr: {}: {} preset {}", preset.name, what, value);
    };
    // 1.2.0 RC2: with the mod, the reticle's own start (Off is given too).
    const bool reticle_with_mod =
        cstick_mod_installed && preset.bottom_screen_reticle_with_mod >= 0;
    if (reticle_with_mod || preset.bottom_screen_reticle != 0) {
        offer(v.vr_bottom_screen_reticle,
              reticle_with_mod ? static_cast<u32>(preset.bottom_screen_reticle_with_mod)
                               : preset.bottom_screen_reticle,
              kPresetReticle, "Bottom Screen Reticle");
    }
    const int motion = cstick_mod_installed && preset.motion_controls_with_mod >= 0
                           ? preset.motion_controls_with_mod
                           : preset.motion_controls;
    if (motion >= 0) {
        offer(v.vr_motion_controls, static_cast<u32>(motion), kPresetMotionControls,
              "Motion Controls");
    }
    if (preset.edge_cstick && (cstick_mod_installed || !preset.edge_cstick_needs_mod)) {
        offer(v.vr_reticle_edge_cstick, true, kPresetEdgeCStick, "C-Stick at Edge");
    }
    if (preset.gyro_aim_with_mod != 0 && cstick_mod_installed) { // AzaharFrame kiugyro
        offer(v.vr_gyro_aim, preset.gyro_aim_with_mod, kPresetGyroAim, "Gyro Aim");
    }
    // 1.2.0 RC2 (the owner): Angel's Aim's tuning, with the mod, once: each value as above (the
    // game's own value and a global one the player chose stay), then the group's bit.
    if (cstick_mod_installed && (done & kPresetAimTuning) == 0) {
        bool any = false;
        const auto tune = [&](auto& setting, auto value, const char* what) {
            any = true;
            if (!setting.UsingGlobal() || setting.GetValue() != setting.GetDefault()) {
                return; // the game's own value, or a global value the player chose
            }
            setting.SetGlobal(false);
            setting.SetValue(value);
            given |= kPresetAimTuning;
            LOG_INFO(Frontend, "xr: {}: {} preset {}", preset.name, what, value);
        };
        if (preset.light_gun_lock >= 0) {
            tune(v.vr_light_gun_lock, preset.light_gun_lock != 0, "Keep Reticle on Screen");
        }
        if (preset.turn_speed > 0.0f) {
            tune(v.vr_light_gun_turn_speed, preset.turn_speed, "Horizontal Turn Speed");
        }
        if (preset.turn_speed_vertical > 0.0f) {
            tune(v.vr_light_gun_turn_speed_vertical, preset.turn_speed_vertical,
                 "Vertical Turn Speed");
        }
        if (preset.turn_zone >= 0) {
            tune(v.vr_light_gun_turn_zone, static_cast<u32>(preset.turn_zone), "Turn Zone");
        }
        if (preset.weapon_scale != 0) {
            tune(v.vr_light_gun_weapon_scale, preset.weapon_scale, "Weapon Scale");
        }
        if (preset.muzzle_flash_size != 0) {
            tune(v.vr_light_gun_muzzle_flash_size, preset.muzzle_flash_size, "Muzzle Flash Size");
        }
        if (preset.projectile_size != 0) {
            tune(v.vr_light_gun_projectile_size, preset.projectile_size, "Projectile Size");
        }
        if (preset.projectile_speed != 0) {
            tune(v.vr_light_gun_projectile_speed, preset.projectile_speed, "Projectile Speed");
        }
        if (preset.projectile_opacity != 0) {
            tune(v.vr_light_gun_projectile_opacity, preset.projectile_opacity,
                 "Projectile Opacity");
        }
        if (any) {
            done |= kPresetAimTuning;
        }
    }
    if (done != done_before) {
        done_setting.SetGlobal(false);
        done_setting.SetValue(done);
    }
    return given;
}

} // namespace FrameXr
