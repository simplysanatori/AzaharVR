// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame useglobal: see per_game.h.

#include <optional>

#include "common/settings.h"
#include "frame_xr/per_game.h"
#include "frame_xr/render_margin.h" // AzaharFrame fovaxis

namespace FrameXr::PerGame {

namespace {

/// Calls `f` with the row's setting; false for a row that is not per game (the rows of
/// Menu::PerGameSetting).
template <typename F>
bool WithSetting(Menu::Id id, F&& f) {
    using Menu::Id;
    auto& v = Settings::values;
    switch (id) {
    case Id::HideBottomScreen:
        f(Settings::RunningGraphics().hide_bottom_screen);
        return true;
    case Id::GazeDimSecondary:
        f(v.vr_gaze_dim_secondary);
        return true;
    case Id::GazeDimAmount:
        f(v.vr_gaze_dim_amount);
        return true;
    case Id::ScreenShape:
        f(v.vr_top_aspect);
        return true;
    case Id::ScreenGap:
        f(Settings::RunningGraphics().screen_gap);
        return true;
    case Id::ScreenLayout:
        f(Settings::RunningGraphics().screen_layout);
        return true;
    case Id::FreeScreenPosition:
        f(v.vr_free_screen_position);
        return true;
    case Id::LockToHead:
        f(v.vr_lock_to_head);
        return true;
    case Id::LockToHeadSmoothing:
        f(v.vr_lock_to_head_smoothing);
        return true;
    case Id::SecondaryScreenSize:
        f(v.vr_secondary_screen_scale);
        return true;
    case Id::PcFaceButtons: // AzaharVR
        f(Settings::values.vr_pc_face_buttons);
        return true;
    case Id::ScreenCurve:
        f(Settings::RunningGraphics().screen_curve);
        return true;
    case Id::ImmersiveMode:
        f(v.vr_immersive_mode);
        return true;
    case Id::GameFov:
        f(v.vr_immersive_game_fov);
        return true;
    case Id::CameraPullback:
        f(v.vr_immersive_pullback);
        return true;
    case Id::MatchCamera:
        f(v.vr_immersive_match_camera_mode); // AzaharFrame fovonce
        return true;
    case Id::ScaleX: // AzaharFrame kiu
        f(v.vr_immersive_scale_x);
        return true;
    case Id::ScaleY:
        f(v.vr_immersive_scale_y);
        return true;
    case Id::HudSpacingX: // AzaharFrame hudmove
        f(v.vr_immersive_hud_spacing_x);
        return true;
    case Id::HudSpacingY:
        f(v.vr_immersive_hud_spacing_y);
        return true;
    case Id::ScaleMode: // AzaharFrame fovscale
        f(v.vr_immersive_scale_mode);
        return true;
    case Id::WorldScale: // AzaharFrame natural: World Scale
        f(v.vr_immersive_world_scale);
        return true;
    case Id::FollowScreen: // AzaharFrame natural
        f(v.vr_immersive_follow_screen);
        return true;
    case Id::Background: // AzaharVR passthrough: per game too
        f(v.vr_background);
        return true;
    case Id::KeyColor:
        f(v.vr_chroma_key_color);
        return true;
    case Id::SeeThroughSky: // AzaharVR passthrough
        f(v.vr_see_through_sky);
        return true;
    case Id::MotionClarity: // AzaharFrame flash; fixa: the Immersive section's, the Full modes
        f(v.vr_motion_clarity_immersive);
        return true;
    case Id::MotionClarityNormal: // AzaharFrame fixa: the Graphics section's, Off and Wide
        f(v.vr_motion_clarity_normal);
        return true;
    case Id::MatchBottom: // AzaharFrame fixa: one key under both rows
    case Id::MatchBottomNormal:
        f(v.vr_motion_clarity_match_bottom);
        return true;
    case Id::ScreenAsPanel: // AzaharFrame projdef
        f(v.vr_screens_in_projection);
        return true;
    case Id::RefreshRate: // AzaharVR
        f(v.vr_refresh_rate);
        return true;
    case Id::FoveatedRendering: // AzaharVR foveation
        f(v.vr_foveated_rendering);
        return true;
    case Id::FoveationInnerRadius:
        f(v.vr_foveation_inner_radius);
        return true;
    case Id::FoveationMiddleRadius:
        f(v.vr_foveation_middle_radius);
        return true;
    case Id::FoveationMiddleRate:
        f(v.vr_foveation_middle_rate);
        return true;
    case Id::FoveationOuterRate:
        f(v.vr_foveation_outer_rate);
        return true;
    case Id::ShowControllers: // 1.2.0 RC2 (the owner): per game
        f(v.vr_show_controllers);
        return true;
    case Id::ControllersInFront:
        f(v.vr_controllers_in_front);
        return true;
    case Id::Depth3d: // AzaharFrame natural: the Full modes' own in them
        if (v.vr_immersive_mode.GetValue() >= 2) {
            f(v.vr_immersive_depth);
        } else {
            f(v.factor_3d);
        }
        return true;
    case Id::InternalResolution:
        f(Settings::RunningGraphics().resolution_factor); // the running console's
        return true;
    case Id::TextureFilter:
        f(Settings::RunningGraphics().texture_filter);
        return true;
    case Id::AsyncShaders:
        f(v.async_shader_compilation);
        return true;
    case Id::AccurateImageCopies: // AzaharFrame accxfer
        f(v.image_copy_accuracy);
        return true;
    case Id::EvenFramePacing: // AzaharVR timing
        f(v.pace_render_ahead);
        return true;
    case Id::New3dsClock: // AzaharVR timing
        f(v.new_3ds_clock);
        return true;
    case Id::FastForwardAudio: // AzaharFrame ffaudio
        f(v.fast_forward_audio);
        return true;
    case Id::Autosave:
        f(v.autosave_enabled);
        return true;
    case Id::AutosaveEvery:
        f(v.autosave_every);
        return true;
    case Id::AutosaveKeep:
        f(v.autosave_keep);
        return true;
    case Id::DsConsoleMode: // AzaharVR: DS and GBA games
        f(v.ds_console_mode);
        return true;
    case Id::DsTouchEnabled:
        f(v.ds_touch_enabled);
        return true;
    case Id::DsScreenRotation:
        f(v.ds_screen_rotation);
        return true;
    case Id::DsPrimaryScreen: // AzaharVR ds-follow3d
        f(v.ds_primary_screen);
        return true;
    case Id::GbaSolarLevel:
        f(v.gba_solar_level);
        return true;
    case Id::SecondScreen:
        f(v.gba_second_screen);
        return true;
    case Id::AllowGameEditing:
        f(v.gba_allow_editing);
        return true;
    case Id::RotatePages:
        f(v.gba_rotate_pages);
        return true;
    case Id::MapRefresh:
        f(v.gba_map_refresh);
        return true;
    case Id::LayerDepth:
        f(Settings::RunningGraphics().layer_depth);
        return true;
    case Id::Ds3dDepth:
        f(Settings::RunningGraphics().ds_3d_depth);
        return true;
    case Id::InvertDepth:
        f(Settings::RunningGraphics().invert_depth);
        return true;
    case Id::DepthEdges:
        f(Settings::RunningGraphics().depth_edges);
        return true;
    case Id::DepthOn:
        f(Settings::RunningGraphics().depth_on);
        return true;
    case Id::DepthFollows:
        f(Settings::RunningGraphics().depth_by_slot);
        return true;
    case Id::StereoStyle:
        f(Settings::RunningGraphics().stereo_style);
        return true;
    case Id::DominantEye:
        f(Settings::RunningGraphics().dominant_eye);
        return true;
    case Id::DioramaVolume:
        f(Settings::RunningGraphics().diorama_volume);
        return true;
    case Id::DioramaShadows:
        f(Settings::RunningGraphics().diorama_shadows);
        return true;
    case Id::DioramaAutoDepth:
        f(Settings::RunningGraphics().diorama_auto_depth);
        return true;
    case Id::HudDepth:
        f(Settings::RunningGraphics().hud_depth);
        return true;
    case Id::Convergence:
        f(Settings::RunningGraphics().convergence);
        return true;
    case Id::EyeTrackedConvergence:
        f(v.vr_eye_tracked_convergence);
        return true;
    case Id::HoloWindow:
        f(v.vr_holo_window);
        return true;
    case Id::EyeConvergenceSpeed:
        f(v.vr_eye_convergence_speed);
        return true;
    case Id::StereoDebugTint:
        f(Settings::RunningGraphics().stereo_debug_tint);
        return true;
    case Id::CameraZoom:
        f(v.vr_camera_zoom);
        return true;
    case Id::Synthetic3d:
        f(v.vr_synthetic_3d);
        return true;
    case Id::Shader:
        f(Settings::RunningGraphics().shader);
        f(Settings::RunningGraphics().custom_shader);
        return true;
    case Id::ShaderStrength:
        f(Settings::RunningGraphics().shader_strength);
        return true;
    case Id::CrtCurvature:
        f(Settings::RunningGraphics().crt_curvature);
        return true;
    case Id::ShaderSecondary:
        f(Settings::RunningGraphics().shader_secondary);
        return true;
    case Id::SuperResolution:
        f(Settings::RunningGraphics().super_resolution);
        return true;
    case Id::SuperResolutionSharpness:
        f(Settings::RunningGraphics().super_resolution_sharpness);
        return true;
    case Id::MetaSuperResolution:
        f(v.vr_meta_super_resolution);
        return true;
    case Id::FrameGen:
        f(v.vr_frame_gen);
        return true;
    case Id::FrameGenFlow:
        f(v.vr_frame_gen_flow);
        return true;
    case Id::DioramaShader:
        f(Settings::RunningGraphics().diorama_shader);
        return true;
    case Id::ColorCorrection:
        f(Settings::RunningGraphics().color_correction);
        return true;
    case Id::GbPalette:
        f(v.gb_palette);
        return true;
    case Id::GbaMapSplit:
        f(v.gba_map_layer_split);
        return true;
    case Id::CustomLayers:
        f(v.gba_custom_layers);
        return true;
    case Id::LayerBackground1:
        f(v.gba_layer_offset_bg0);
        return true;
    case Id::LayerBackground2:
        f(v.gba_layer_offset_bg1);
        return true;
    case Id::LayerBackground3:
        f(v.gba_layer_offset_bg2);
        return true;
    case Id::LayerBackground4:
        f(v.gba_layer_offset_bg3);
        return true;
    case Id::LayerSprites:
        f(v.gba_layer_offset_sprites);
        return true;
    case Id::TouchpadTouch: // AzaharFrame reticle: the Controls tab's rows
        f(v.vr_touchpad_touch);
        return true;
    case Id::TouchpadSide: // AzaharVR input
        f(v.vr_touchpad_side);
        return true;
    case Id::TouchpadTouchLeft:
        f(v.vr_touchpad_touch_left);
        return true;
    case Id::PointerDot:
        f(v.vr_pointer_dot);
        return true;
    case Id::BottomScreenReticle:
        f(v.vr_bottom_screen_reticle);
        return true;
    case Id::ReticleSpeed:
        f(v.vr_reticle_speed);
        return true;
    case Id::ReticleAtEdge:
        f(v.vr_reticle_at_edge);
        return true;
    case Id::ReticleCenter: // AzaharFrame fixes7
        f(v.vr_reticle_center_until_pressed);
        return true;
    case Id::ReticleStick:
        f(v.vr_reticle_stick_moves);
        return true;
    case Id::ReticleEdgeCStick: // AzaharFrame kiu
        f(v.vr_reticle_edge_cstick);
        return true;
    case Id::MotionControls: // AzaharFrame kiu: per game too
        f(v.vr_motion_controls);
        return true;
    case Id::GyroAim: // AzaharFrame kiugyro
        f(v.vr_gyro_aim);
        return true;
    case Id::GyroSensitivity:
        f(v.vr_gyro_sensitivity);
        return true;
    case Id::TurnZone:
        f(v.vr_light_gun_turn_zone);
        return true;
    case Id::TurnSpeed: // AzaharFrame fixa: Horizontal Turn Speed
        f(v.vr_light_gun_turn_speed);
        return true;
    case Id::TurnSpeedVertical: // AzaharFrame fixa
        f(v.vr_light_gun_turn_speed_vertical);
        return true;
    case Id::Recoil:
        f(v.vr_light_gun_recoil);
        return true;
    case Id::WeaponInHand: // AzaharFrame kiuguns
        f(v.vr_light_gun_weapon);
        return true;
    case Id::LaserSight: // AzaharFrame kiuguns
        f(v.vr_light_gun_laser);
        return true;
    case Id::MuzzleFlash: // AzaharFrame kiuflash
        f(v.vr_light_gun_flash);
        return true;
    case Id::Projectiles: // AzaharFrame kiuflash
        f(v.vr_light_gun_projectile);
        return true;
    case Id::ProjectileSize:
        f(v.vr_light_gun_projectile_size);
        return true;
    case Id::ProjectileSpeed:
        f(v.vr_light_gun_projectile_speed);
        return true;
    case Id::RecoilCharged: // AzaharFrame kiufix
        f(v.vr_light_gun_recoil_charged);
        return true;
    case Id::RecoilRapid:
        f(v.vr_light_gun_recoil_rapid);
        return true;
    case Id::WeaponSize:
        f(v.vr_light_gun_weapon_size);
        return true;
    case Id::WeaponScale:
        f(v.vr_light_gun_weapon_scale);
        return true;
    case Id::TurnZoneFrom: // AzaharFrame kiuaim3
        f(v.vr_light_gun_turn_zone_from);
        return true;
    case Id::KeepOnScreen:
        f(v.vr_light_gun_lock);
        return true;
    case Id::GripFreesAim:
        f(v.vr_light_gun_grip);
        return true;
    case Id::WeaponOpacity: // AzaharFrame kiuopacity
        f(v.vr_light_gun_weapon_opacity);
        return true;
    case Id::ProjectileOpacity:
        f(v.vr_light_gun_projectile_opacity);
        return true;
    case Id::MuzzleFlashSize: // AzaharFrame kiuweap2
        f(v.vr_light_gun_muzzle_flash_size);
        return true;
    case Id::TriggerLayout: // AzaharFrame kiufire
        f(v.vr_kiu_trigger_layout);
        return true;
    case Id::KiuBottomScreen: // AzaharFrame kiu131
        f(v.vr_kiu_bottom_screen);
        return true;
    case Id::WristScreenSize: // AzaharVR
        f(v.vr_wrist_screen_size);
        return true;
    case Id::KiuBottomSize:
        f(v.vr_kiu_bottom_size);
        return true;
    case Id::WristScreenOpacity: // AzaharVR
        f(v.vr_wrist_screen_opacity);
        return true;
    case Id::KiuBottomOpacity:
        f(v.vr_kiu_bottom_opacity);
        return true;
    case Id::WristScreenAngle: // AzaharVR
        f(v.vr_wrist_screen_angle);
        return true;
    case Id::KiuWristAngle: // AzaharFrame kiu140
        f(v.vr_kiu_wrist_angle);
        return true;
    case Id::WristScreenAlong: // AzaharVR
        f(v.vr_wrist_screen_arm);
        return true;
    case Id::KiuWristAlong: // AzaharFrame kiu140
        f(v.vr_kiu_wrist_along);
        return true;
    case Id::KiuCutscenes: // AzaharFrame kiu140
        f(v.vr_kiu_cutscenes);
        return true;
    case Id::KiuHud: // AzaharFrame kiu140
        f(v.vr_kiu_hud);
        return true;
    case Id::KiuHudSize: // AzaharFrame kiu140
        f(v.vr_kiu_hud_size);
        return true;
    case Id::KiuHudOpacity: // AzaharFrame kiuhs3a
        f(v.vr_kiu_hud_opacity);
        return true;
    case Id::KiuArm: // AzaharFrame kiu140
        f(v.vr_kiu_arm);
        return true;
    case Id::KiuHudLinked: // AzaharFrame kiu140
        f(v.vr_kiu_hud_linked);
        return true;
    case Id::KiuHudAcross: // AzaharFrame kiu140
        f(v.vr_kiu_hud_across);
        return true;
    case Id::KiuHudHeight: // AzaharFrame kiu140
        f(v.vr_kiu_hud_height);
        return true;
    case Id::KiuBarAcross: // AzaharFrame kiu140
        f(v.vr_kiu_bar_across);
        return true;
    case Id::KiuBarHeight: // AzaharFrame kiu140
        f(v.vr_kiu_bar_height);
        return true;
    case Id::KiuScoreAcross: // AzaharFrame kiu140
        f(v.vr_kiu_score_across);
        return true;
    case Id::KiuScoreHeight: // AzaharFrame kiu140
        f(v.vr_kiu_score_height);
        return true;
    case Id::KiuSubtitleHeight: // AzaharFrame kiu140
        f(v.vr_kiu_subtitle_height);
        return true;
    case Id::KiuSubtitleSize: // AzaharFrame kiu140
        f(v.vr_kiu_subtitle_size);
        return true;
    case Id::KiuPowerMenu: // AzaharFrame kiuaim
        f(v.vr_kiu_power_menu);
        return true;
    case Id::KiuPowerMenuAcross:
        f(v.vr_kiu_power_menu_across);
        return true;
    case Id::KiuPowerMenuHeight:
        f(v.vr_kiu_power_menu_height);
        return true;
    case Id::KiuPowerMenuOpacity:
        f(v.vr_kiu_power_menu_opacity);
        return true;
    case Id::KiuStickClick: // AzaharFrame kiucam
        f(v.vr_kiu_stick_click);
        return true;
    case Id::KiuDodge:
        f(v.vr_kiu_dodge);
        return true;
    case Id::Kiu60Fps: // AzaharFrame kiu60
        f(v.vr_kiu_60fps);
        return true;
    case Id::Pd3dsCompanion:
        f(v.vr_pd3ds_companion);
        return true;
    case Id::Pd3dsCompanionLocation:
        f(v.vr_pd3ds_companion_location);
        return true;
    case Id::PdCompanionFlat:
        f(v.pd_companion_flat);
        return true;
    case Id::Pd3dsCamera:
        f(v.vr_pd3ds_camera);
        return true;
    case Id::Pd3dsZoom:
        f(v.vr_pd3ds_zoom);
        return true;
    case Id::PokeHudUpscaling:
        f(v.vr_pokedaisy_hud_upscaling);
        return true;
    case Id::KiuHideOffHand: // AzaharFrame kiuhands
        f(v.vr_kiu_hide_off_hand);
        return true;
    case Id::KiuTalkPortraits: // AzaharFrame kiuaim
        f(v.vr_kiu_talk_portraits);
        return true;
    case Id::KiuBottomHudHearts: // AzaharFrame kiuhud2
        f(v.vr_kiu_bottom_hud_hearts);
        return true;
    case Id::KiuBottomHudItems:
        f(v.vr_kiu_bottom_hud_items);
        return true;
    case Id::KiuBottomHudPopup:
        f(v.vr_kiu_bottom_hud_popup);
        return true;
    case Id::KiuTalkPortraitsOpacity:
        f(v.vr_kiu_talk_portraits_opacity);
        return true;
    case Id::KiuPortraitsBoth:
        f(v.vr_kiu_portraits_both);
        return true;
    case Id::KiuPortraitsLinked:
        f(v.vr_kiu_portraits_linked);
        return true;
    case Id::KiuPortraitsAcross:
        f(v.vr_kiu_portraits_across);
        return true;
    case Id::KiuPortraitsHeight:
        f(v.vr_kiu_portraits_height);
        return true;
    case Id::KiuReticleSize:
        f(v.vr_kiu_reticle_size);
        return true;
    case Id::KiuMarkerSize: // AzaharVR
        f(v.vr_kiu_marker_size);
        return true;
    case Id::KiuOverShoulder:
        f(v.vr_kiu_over_shoulder);
        f(v.vr_kiu_game_camera); // AzaharFrame kiu133: Camera's two keys
        return true;
    case Id::KiuPitOpacity:
        f(v.vr_kiu_pit_opacity);
        return true;
    case Id::KiuSnapTurn:
        f(v.vr_kiu_snap_turn);
        return true;
    default:
        return false;
    }
}

/// AzaharFrame fovaxis: Render Margin's rows are decided by two keys each (render_margin.h).
std::optional<Immersive::Margin::Axis> MarginAxis(Menu::Id id) {
    if (id == Menu::Id::MarginX) {
        return Immersive::Margin::Axis::Horizontal;
    }
    if (id == Menu::Id::MarginY) {
        return Immersive::Margin::Axis::Vertical;
    }
    return std::nullopt;
}

} // namespace

bool UsesGlobal(Menu::Id id) {
    if (const auto axis = MarginAxis(id)) {
        return !Immersive::Margin::GameHasOwn(*axis);
    }
    bool global = true;
    // A row with two settings (Shader, Camera) is the game's own when either is
    WithSetting(id, [&global](auto& s) { global = global && s.UsingGlobal(); });
    return global;
}

bool UseGlobalValue(Menu::Id id) {
    if (const auto axis = MarginAxis(id)) {
        return Immersive::Margin::UseGlobal(*axis);
    }
    bool had = false;
    WithSetting(id, [&had](auto& s) {
        had = had || !s.UsingGlobal();
        s.SetGlobal(true);
    });
    return had;
}

void FillGameValues(Menu::MenuModel& model) {
    for (int i = 0; i < Menu::kIdCount; i++) {
        const Menu::Id id = static_cast<Menu::Id>(i);
        bool own = false;
        if (const auto axis = MarginAxis(id)) {
            own = Immersive::Margin::GameHasOwn(*axis);
        } else {
            WithSetting(id, [&own](auto& s) { own = own || !s.UsingGlobal(); });
        }
        model.game_value[static_cast<std::size_t>(i)] = own;
    }
}

std::vector<std::string> KeysOf(Menu::Id id) {
    std::vector<std::string> keys;
    auto& v = Settings::values;
    if (const auto axis = MarginAxis(id)) {
        keys.push_back(*axis == Immersive::Margin::Axis::Horizontal
                           ? v.vr_immersive_render_margin_x.GetLabel()
                           : v.vr_immersive_render_margin_y.GetLabel());
        keys.push_back(v.vr_immersive_wider_view_level.GetLabel()); // the old key it reads
    } else if (id == Menu::Id::Depth3d) {
        keys.push_back(v.vr_immersive_depth.GetLabel());
        keys.push_back(v.factor_3d.GetLabel());
    } else {
        WithSetting(id, [&keys](auto& s) { keys.push_back(s.GetLabel()); });
    }
    return keys;
}

} // namespace FrameXr::PerGame
