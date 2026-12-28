// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame fixa: the settings the in-game menu writes to a game's own file, in one list.
//
// The Qt side saves a per-game change by constructing the game's QtConfig, which reads that file
// back into the settings first; every value the menu just set is kept across that read and put
// back before the save (citra_qt.cpp FrameMenuRequest). The keeps were one variable each, and two
// of them (Primary Screen as Panel and Motion Clarity's In Immersive Modes) were made but never
// put back, so their per-game changes reverted a few milliseconds later. KeepMenuKeys keeps every
// setting of ForEachMenuKey and puts them back when it goes out of scope, so a key added here is
// kept, and one can't be kept without being put back. src/tests/frame_xr/per_game_keep.cpp
// checks every per-game row's key is in the list and survives a write and a read of the file.

#pragma once

#include <functional>
#include <vector>
#include "common/settings.h"

namespace FrameXr::PerGame {

/// Calls `f` with every setting the in-game menu may write to a game's own file: the per-game
/// rows' (Menu::PerGameSetting, per_game.cpp WithSetting; both 3D Depth keys and the Render
/// Margin keys) and the ones written beside them (World Scale's saved state, the measured game
/// FOV, the Controls preset's marker), and the two registers a preset sets for mode 3.
template <typename F>
void ForEachMenuKey(F&& f) {
    auto& v = Settings::values;
    // Immersive and the screens
    f(v.vr_hide_bottom_screen);
    f(v.vr_gaze_dim_secondary);
    f(v.vr_gaze_dim_amount);
    f(v.vr_top_aspect);
    f(v.vr_screen_gap);
    f(v.vr_screen_layout);
    f(v.vr_free_screen_position);
    f(v.vr_lock_to_head);
    f(v.vr_lock_to_head_smoothing);
    f(v.vr_secondary_screen_scale);
    f(v.vr_pc_face_buttons); // AzaharVR
    f(v.vr_wrist_screen_size); // AzaharVR
    f(v.vr_wrist_screen_opacity); // AzaharVR
    f(v.vr_wrist_screen_angle); // AzaharVR
    f(v.vr_wrist_screen_arm); // AzaharVR
    f(v.vr_screen_curve); // AzaharVR: per game too
    f(v.vr_immersive_mode);
    f(v.vr_immersive_positional_game_scaler);
    f(v.vr_immersive_world_scale); // AzaharFrame natural
    f(v.vr_immersive_world_set);
    f(v.vr_immersive_eye_per_far);
    f(v.vr_immersive_depth);
    f(v.vr_immersive_follow_screen);
    f(v.vr_background);      // AzaharVR passthrough: per game too
    f(v.vr_chroma_key_color);
    f(v.vr_see_through_sky); // AzaharVR passthrough
    f(v.vr_synthetic_3d);
    f(v.vr_hud_depth);
    f(v.vr_convergence);
    f(v.vr_eye_tracked_convergence);
    f(v.vr_holo_window);
    f(v.vr_eye_convergence_speed);
    f(v.vr_stereo_debug_tint);
    f(v.vr_camera_zoom);
    f(v.vr_immersive_game_fov);
    f(v.vr_immersive_pullback);
    f(v.vr_immersive_match_camera_mode); // AzaharFrame depth, fovonce
    f(v.vr_immersive_fov_measured);
    f(v.vr_immersive_wider_view_level);
    f(v.vr_immersive_render_margin_x); // AzaharFrame fovaxis
    f(v.vr_immersive_render_margin_y);
    f(v.vr_immersive_scale_x); // AzaharFrame kiu
    f(v.vr_immersive_scale_y);
    f(v.vr_immersive_scale_mode); // AzaharFrame fovscale
    f(v.vr_foveated_rendering);      // AzaharVR foveation
    f(v.vr_foveation_inner_radius);
    f(v.vr_foveation_middle_radius);
    f(v.vr_foveation_middle_rate);
    f(v.vr_foveation_outer_rate);
    f(v.vr_refresh_rate);
    f(v.vr_immersive_hud_spacing_x); // AzaharFrame hudmove
    f(v.vr_immersive_hud_spacing_y);
    f(v.vr_motion_clarity_immersive); // AzaharFrame projdef, fixa: Immersive's Motion Clarity
    f(v.vr_screens_in_projection);
    f(v.vr_dynamic_resolution); // AzaharFrame bfidr: Black Frame Insertion's helpers
    f(v.vr_bfi_set_dynamic_resolution);
    f(v.vr_bfi_set_panel);
    f(v.vr_show_controllers);     // 1.2.0 RC2 (the owner): per game
    f(v.vr_controllers_in_front);
    // Graphics, General
    f(v.factor_3d); // AzaharFrame depth3d
    f(v.vr_motion_clarity_normal); // AzaharFrame fixa: Graphics' Motion Clarity
    f(v.vr_motion_clarity_match_bottom); // AzaharFrame fixa: under either row
    f(v.custom_textures); // AzaharFrame texui
    f(v.preload_textures);
    f(v.resolution_factor); // AzaharFrame menuux
    f(v.texture_filter);
    f(v.async_shader_compilation);
    f(v.image_copy_accuracy); // AzaharFrame accxfer
    f(v.pace_render_ahead); // AzaharVR timing
    f(v.new_3ds_clock); // AzaharVR timing
    f(v.fast_forward_audio);  // AzaharFrame ffaudio
    f(v.autosave_enabled);    // AzaharFrame autosave
    f(v.autosave_every);
    f(v.autosave_keep);
    f(v.ds_console_mode); // AzaharVR: DS and GBA games
    f(v.ds_touch_enabled);
    f(v.ds_screen_rotation);
    f(v.ds_primary_screen); // AzaharVR ds-follow3d
    f(v.gba_solar_level);
    f(v.gba_second_screen);
    f(v.gba_allow_editing);
    f(v.gba_rotate_pages);
    f(v.gba_map_refresh);
    Settings::ForEachConsoleSetting(f); // each console group's own four (settings.h)
    // Controls (AzaharFrame reticle)
    f(v.vr_touchpad_touch);
    f(v.vr_touchpad_side); // AzaharVR input
    f(v.vr_touchpad_touch_left);
    f(v.vr_pointer_dot);
    f(v.vr_bottom_screen_reticle);
    f(v.vr_reticle_at_edge);
    f(v.vr_reticle_speed);
    f(v.vr_reticle_center_until_pressed); // AzaharFrame fixes7
    f(v.vr_reticle_stick_moves);
    f(v.vr_reticle_edge_cstick); // AzaharFrame kiu
    f(v.vr_motion_controls);
    f(v.vr_gyro_aim); // AzaharFrame kiugyro
    f(v.vr_gyro_sensitivity);
    f(v.vr_light_gun_turn_zone);
    f(v.vr_light_gun_turn_speed);
    f(v.vr_light_gun_turn_speed_vertical); // AzaharFrame fixa
    f(v.vr_light_gun_recoil);
    f(v.vr_light_gun_weapon); // AzaharFrame kiuguns
    f(v.vr_light_gun_laser);
    f(v.vr_light_gun_flash); // AzaharFrame kiuflash
    f(v.vr_light_gun_projectile);
    f(v.vr_light_gun_projectile_size);
    f(v.vr_light_gun_projectile_speed);
    f(v.vr_light_gun_recoil_charged); // AzaharFrame kiufix
    f(v.vr_light_gun_recoil_rapid);
    f(v.vr_light_gun_weapon_size);
    f(v.vr_light_gun_weapon_scale);
    f(v.vr_light_gun_turn_zone_from); // AzaharFrame kiuaim3
    f(v.vr_light_gun_lock);
    f(v.vr_light_gun_grip);
    f(v.vr_light_gun_weapon_opacity); // AzaharFrame kiuopacity
    f(v.vr_light_gun_projectile_opacity);
    f(v.vr_light_gun_muzzle_flash_size); // AzaharFrame kiuweap2
    f(v.vr_kiu_trigger_layout);          // AzaharFrame kiufire
    f(v.vr_kiu_wrist_screen);            // AzaharFrame kiutoggles
    f(v.vr_kiu_talk_panel);
    f(v.vr_kiu_over_shoulder);
    f(v.vr_kiu_snap_turn);
    f(v.vr_kiu_bottom_screen); // AzaharFrame kiu131
    f(v.vr_kiu_bottom_size);
    f(v.vr_kiu_bottom_opacity);
    f(v.vr_kiu_talk_portraits); // AzaharFrame kiu1s
    f(v.vr_kiu_talk_portraits_opacity);
    f(v.vr_kiu_portraits_both);
    f(v.vr_kiu_portraits_linked);
    f(v.vr_kiu_portraits_across);
    f(v.vr_kiu_portraits_height);
    f(v.vr_kiu_bottom_hud_hearts); // AzaharFrame kiuhud2
    f(v.vr_kiu_bottom_hud_items);
    f(v.vr_kiu_bottom_hud_popup);
    f(v.vr_kiu_power_menu); // AzaharFrame kiupowers
    f(v.vr_kiu_power_menu_opacity);
    f(v.vr_kiu_power_menu_across);
    f(v.vr_kiu_power_menu_height);
    f(v.vr_kiu_bottom_x);
    f(v.vr_kiu_bottom_y);
    f(v.vr_kiu_wrist_angle); // AzaharFrame kiu140
    f(v.vr_kiu_wrist_along); // AzaharFrame kiu140
    f(v.vr_kiu_cutscenes); // AzaharFrame kiu140
    f(v.vr_kiu_hud); // AzaharFrame kiu140
    f(v.vr_kiu_hud_size); // AzaharFrame kiu140
    f(v.vr_kiu_hud_opacity); // AzaharFrame kiuhs3a
    f(v.vr_kiu_arm); // AzaharFrame kiu140
    f(v.vr_kiu_hud_linked); // AzaharFrame kiu140
    f(v.vr_kiu_hud_across); // AzaharFrame kiu140
    f(v.vr_kiu_hud_height); // AzaharFrame kiu140
    f(v.vr_kiu_bar_across); // AzaharFrame kiu140
    f(v.vr_kiu_bar_height); // AzaharFrame kiu140
    f(v.vr_kiu_score_across); // AzaharFrame kiu140
    f(v.vr_kiu_score_height); // AzaharFrame kiu140
    f(v.vr_kiu_subtitle_height); // AzaharFrame kiu140
    f(v.vr_kiu_subtitle_size); // AzaharFrame kiu140
    f(v.vr_kiu_hide_off_hand); // AzaharFrame kiuhands
    f(v.vr_kiu_reticle_size);
    f(v.vr_kiu_marker_size); // AzaharVR
    f(v.vr_kiu_game_camera); // AzaharFrame kiu133
    f(v.vr_kiu_pit_opacity);
    f(v.vr_kiu_stick_click); // AzaharFrame kiucam
    f(v.vr_kiu_dodge);
    f(v.vr_kiu_60fps); // AzaharFrame kiu60
    f(v.vr_sm3dl_wider_culling);    // AzaharVR sm3dl
    f(v.vr_sm3dl_no_cutscene_bars); // AzaharVR sm3dl
    f(v.vr_dq8_culling_follows_head); // AzaharVR dq8
    f(v.vr_pd3ds_camera);
    f(v.vr_pd3ds_zoom);
    f(v.vr_pokedaisy_hud_upscaling);
    f(v.vr_pd3ds_companion);
    f(v.vr_pd3ds_companion_location);
    f(v.pd_companion_flat);
    f(v.vr_controls_preset_done);
    // Mode 3's two registers, which a game's preset sets at boot (presets.cpp) and no row
    // writes: the read put them back to Auto, so the first change made in the menu took Mario
    // Kart 7's camera register away and its picture went flat until the game was restarted.
    f(v.vr_si_mode_register_offset);
    f(v.vr_immersive_eye_indicator);
}

/// Every setting of ForEachMenuKey as it is now (whether it follows the global value, and the
/// game's own value), put back by Restore or, at the latest, when this goes out of scope.
class KeepMenuKeys {
public:
    KeepMenuKeys() {
        ForEachMenuKey([this](auto& s) { Keep(s); });
    }
    ~KeepMenuKeys() {
        Restore();
    }
    KeepMenuKeys(const KeepMenuKeys&) = delete;
    KeepMenuKeys& operator=(const KeepMenuKeys&) = delete;

    /// Puts every kept setting back (once; later calls do nothing).
    void Restore() {
        for (const auto& restore : restores) {
            restore();
        }
        restores.clear();
    }

private:
    template <typename T, bool R>
    void Keep(Settings::SwitchableSetting<T, R>& s) {
        // The stored value (GetValue(false): the game's own while not using the global one), not
        // GetValue(): a value supplied for the run (RunSuppliedSetting, Angel's Aim's registers)
        // must never be put back as the game's own and saved.
        restores.push_back([&s, global = s.UsingGlobal(), value = s.GetValue(false)] {
            s.SetGlobal(global);
            if (!global) {
                s.SetValue(value);
            }
        });
    }
    std::vector<std::function<void()>> restores;
};

} // namespace FrameXr::PerGame
