// Copyright 2014-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#include <string_view>
#include <utility>
#include "audio_core/dsp_interface.h"
#if defined(ANDROID) && !defined(HAVE_LIBRETRO)
#include "common/android_utils.h"
#endif
#include "common/file_util.h"
#include "common/settings.h"

namespace Settings {

std::string_view GetImageCopyAccuracyName(ImageCopyAccuracy accuracy) { // AzaharFrame xfergpu
    switch (accuracy) {
    case ImageCopyAccuracy::Off:
        return "Off";
    case ImageCopyAccuracy::Automatic:
        return "Automatic";
    case ImageCopyAccuracy::On:
        return "On";
    }
    return "Invalid";
}

namespace {

thread_local const std::vector<std::string>* non_runtime_editable_keys;

std::string_view GetAudioEmulationName(AudioEmulation emulation) {
    switch (emulation) {
    case AudioEmulation::HLE:
        return "HLE";
    case AudioEmulation::LLE:
        return "LLE";
    case AudioEmulation::LLEMultithreaded:
        return "LLE Multithreaded";
    default:
        return "Invalid";
    }
};

std::string_view GetGraphicsAPIName(GraphicsAPI api) {
    switch (api) {
    case GraphicsAPI::Software:
        return "Software";
    case GraphicsAPI::OpenGL:
        return "OpenGL";
    case GraphicsAPI::Vulkan:
        return "Vulkan";
    default:
        return "Invalid";
    }
}

std::string_view GetTextureFilterName(TextureFilter filter) {
    switch (filter) {
    case TextureFilter::NoFilter:
        return "None";
    case TextureFilter::Anime4K:
        return "Anime4K";
    case TextureFilter::Bicubic:
        return "Bicubic";
    case TextureFilter::ScaleForce:
        return "ScaleForce";
    case TextureFilter::xBRZ:
        return "xBRZ";
    case TextureFilter::MMPX:
        return "MMPX";
    default:
        return "Invalid";
    }
}

std::string_view GetTextureSamplingName(TextureSampling sampling) {
    switch (sampling) {
    case TextureSampling::GameControlled:
        return "GameControlled";
    case TextureSampling::NearestNeighbor:
        return "NearestNeighbor";
    case TextureSampling::Linear:
        return "Linear";
    default:
        return "Invalid";
    }
}

} // Anonymous namespace

bool IsRuntimeSettingUpdateAllowed(const std::string& label) {
    return non_runtime_editable_keys == nullptr ||
           std::find(non_runtime_editable_keys->cbegin(), non_runtime_editable_keys->cend(), label) ==
               non_runtime_editable_keys->cend();
}

RuntimeSettingsGuard::RuntimeSettingsGuard(
    const std::vector<std::string>& non_runtime_editable_keys_)
    : previous_keys{non_runtime_editable_keys} {
    non_runtime_editable_keys = &non_runtime_editable_keys_;
}

RuntimeSettingsGuard::~RuntimeSettingsGuard() {
    non_runtime_editable_keys = previous_keys;
}

Values values = {};
static bool configuring_global = true;
bool is_temporary_frame_limit;
double temporary_frame_limit;

void LogSettings() {
    const auto log_setting = [](std::string_view name, const auto& value) {
        LOG_INFO(Config, "{}: {}", name, value);
    };

    LOG_INFO(Config, "Azahar Configuration:");
    log_setting("Core_UseCpuJit", values.use_cpu_jit.GetValue());
    log_setting("Core_UseFastInterp", values.use_fastinterp.GetValue());
    log_setting("Core_CPUClockPercentage", values.cpu_clock_percentage.GetValue());
    log_setting("Controller_UseArticController", values.use_artic_base_controller.GetValue());
    log_setting("Renderer_UseGLES", values.use_gles.GetValue());
    log_setting("Renderer_GraphicsAPI", GetGraphicsAPIName(values.graphics_api.GetValue()));
    log_setting("Renderer_AsyncShaders", values.async_shader_compilation.GetValue());
    log_setting("Renderer_AsyncPresentation", values.async_presentation.GetValue());
    log_setting("Renderer_SpirvShaderGen", values.spirv_shader_gen.GetValue());
    log_setting("Renderer_DisableSpirvOptimizer", values.disable_spirv_optimizer.GetValue());
    log_setting("Renderer_Debug", values.renderer_debug.GetValue());
    log_setting("Renderer_PicaDebugging", values.pica_debugging.GetValue());
    log_setting("Renderer_UseHwShader", values.use_hw_shader.GetValue());
    log_setting("Renderer_ShadersAccurateMul", values.shaders_accurate_mul.GetValue());
    log_setting("Renderer_ShadersFastPrecision", values.shaders_fast_precision.GetValue());
    log_setting("Renderer_UseShaderJit", values.use_shader_jit.GetValue());
    log_setting("Renderer_UseResolutionFactor", values.resolution_factor.GetValue());
    log_setting("Renderer_SampleCount", values.antialiasing.GetValue());
    log_setting("Renderer_UseIntegerScaling", values.use_integer_scaling.GetValue());
    log_setting("Renderer_FrameLimit", values.frame_limit.GetValue());
    log_setting("Renderer_VSyncNew", values.use_vsync.GetValue());
    log_setting("Renderer_SkipDuplicateFrames", values.use_skip_duplicate_frames.GetValue());
    log_setting("Renderer_UseLimitFramesAheadOfGPU",
                values.use_limit_frames_ahead_of_gpu.GetValue());
    log_setting("Renderer_PostProcessingShader", values.pp_shader_name.GetValue());
    log_setting("Renderer_FilterMode", values.filter_mode.GetValue());
    log_setting("Renderer_TextureFilter", GetTextureFilterName(values.texture_filter.GetValue()));
    log_setting("Renderer_TextureSampling",
                GetTextureSamplingName(values.texture_sampling.GetValue()));
    log_setting("Renderer_DelayGameRenderThreadUs", values.delay_game_render_thread_us.GetValue());
    log_setting("Renderer_Simulate3DSGPUTimings", values.simulate_3ds_gpu_timings.GetValue());
    log_setting("Renderer_PaceRenderAhead", values.pace_render_ahead.GetValue());
    log_setting("Renderer_DisableRightEyeRender", values.disable_right_eye_render.GetValue());
    log_setting("Renderer_ImageCopyAccuracy",
                GetImageCopyAccuracyName(values.image_copy_accuracy.GetValue()));
    log_setting("Stereoscopy_Render3d", values.render_3d.GetValue());
    log_setting("Stereoscopy_Factor3d", values.factor_3d.GetValue());
    log_setting("Stereoscopy_Swap_Eyes", values.swap_eyes_3d.GetValue());
    log_setting("Stereoscopy_Render_3d_to_which_display",
                values.render_3d_which_display.GetValue());
    log_setting("Stereoscopy_MonoRenderOption", values.mono_render_option.GetValue());
    if (values.render_3d.GetValue() == StereoRenderOption::Anaglyph) {
        log_setting("Renderer_AnaglyphShader", values.anaglyph_shader_name.GetValue());
    }
    log_setting("Layout_LayoutOption", values.layout_option.GetValue());
    log_setting("Layout_PortraitLayoutOption", values.portrait_layout_option.GetValue());
    log_setting("Layout_SecondaryDisplayLayout", values.secondary_display_layout.GetValue());
    log_setting("Layout_SwapScreen", values.swap_screen.GetValue());
    log_setting("Layout_UprightScreen", values.upright_screen.GetValue());
    log_setting("Layout_ScreenGap", values.screen_gap.GetValue());
    log_setting("Layout_LargeScreenProportion", values.large_screen_proportion.GetValue());
    log_setting("Layout_SmallScreenPosition", values.small_screen_position.GetValue());
    // log_setting("Layout_LayoutsToCycle",values.layouts_to_cycle.GetValue());
    log_setting("Utility_DumpTextures", values.dump_textures.GetValue());
    log_setting("Utility_CustomTextures", values.custom_textures.GetValue());
    log_setting("Utility_PreloadTextures", values.preload_textures.GetValue());
    log_setting("Utility_AsyncCustomLoading", values.async_custom_loading.GetValue());
    log_setting("Utility_UseDiskShaderCache", values.use_disk_shader_cache.GetValue());
    log_setting("Audio_Emulation", GetAudioEmulationName(values.audio_emulation.GetValue()));
    log_setting("Audio_OutputType", values.output_type.GetValue());
    log_setting("Audio_OutputDevice", values.output_device.GetValue());
#ifdef ENABLE_QT
    log_setting("Audio_BypassAudioEffects", values.bypass_audio_effects.GetValue());
#endif
    log_setting("Audio_InputType", values.input_type.GetValue());
    log_setting("Audio_InputDevice", values.input_device.GetValue());
    log_setting("Audio_EnableAudioStretching", values.enable_audio_stretching.GetValue());
    log_setting("Audio_EnableRealtime", values.enable_realtime_audio.GetValue());
    // AzaharFrame ffaudio
    log_setting("Audio_FastForwardAudio", static_cast<u32>(values.fast_forward_audio.GetValue()));
    using namespace Service::CAM;
    log_setting("Camera_OuterRightName", values.camera_name[OuterRightCamera]);
    log_setting("Camera_OuterRightConfig", values.camera_config[OuterRightCamera]);
    log_setting("Camera_OuterRightFlip", values.camera_flip[OuterRightCamera]);
    log_setting("Camera_InnerName", values.camera_name[InnerCamera]);
    log_setting("Camera_InnerConfig", values.camera_config[InnerCamera]);
    log_setting("Camera_InnerFlip", values.camera_flip[InnerCamera]);
    log_setting("Camera_OuterLeftName", values.camera_name[OuterLeftCamera]);
    log_setting("Camera_OuterLeftConfig", values.camera_config[OuterLeftCamera]);
    log_setting("Camera_OuterLeftFlip", values.camera_flip[OuterLeftCamera]);
    log_setting("DataStorage_UseVirtualSd", values.use_virtual_sd.GetValue());
    log_setting("DataStorage_UseCustomStorage", values.use_custom_storage.GetValue());
    if (values.use_custom_storage) {
        log_setting("DataStorage_SdmcDir", FileUtil::GetUserPath(FileUtil::UserPath::SDMCDir));
        log_setting("DataStorage_NandDir", FileUtil::GetUserPath(FileUtil::UserPath::NANDDir));
    }
    log_setting("System_IsNew3ds", values.is_new_3ds.GetValue());
    log_setting("System_New3dsClock", values.new_3ds_clock.GetValue());
    log_setting("System_LLEApplets", values.lle_applets.GetValue());
    log_setting("System_RegionValue", values.region_value.GetValue());
    log_setting("System_PluginLoader", values.plugin_loader_enabled.GetValue());
    log_setting("System_PluginLoaderAllowed", values.allow_plugin_loader.GetValue());
    log_setting("System_ApplyRegionFreePatch", values.apply_region_free_patch.GetValue());
    log_setting("Debugging_DelayStartForLLEModules", values.delay_start_for_lle_modules.GetValue());
    log_setting("Debugging_DeterministicAsyncOperations",
                values.deterministic_async_operations.GetValue());
    log_setting("Debugging_UseGdbstub", values.use_gdbstub.GetValue());
    log_setting("Debugging_GdbstubPort", values.gdbstub_port.GetValue());
    log_setting("Debugging_InstantDebugLog", values.instant_debug_log.GetValue());
    log_setting("Debugging_ToggleUniqueDataConsoleType",
                values.toggle_unique_data_console_type.GetValue());
    log_setting("Debugging_EnableExceptionHandler", values.enable_exception_handler.GetValue());
}

bool IsConfiguringGlobal() {
    return configuring_global;
}

void SetConfiguringGlobal(bool is_global) {
    configuring_global = is_global;
}

float Volume() {
    if (values.audio_muted) {
        return 0.0f;
    }
    return values.volume.GetValue();
}

void RestoreGlobalState(bool is_powered_on) {
    // If a game is running, DO NOT restore the global settings state
    if (is_powered_on) {
        return;
    }

    // Audio
    values.audio_emulation.SetGlobal(true);
    values.enable_audio_stretching.SetGlobal(true);
    values.enable_realtime_audio.SetGlobal(true);
    values.fast_forward_audio.SetGlobal(true); // AzaharFrame ffaudio
    values.volume.SetGlobal(true);

    // Core
    values.cpu_clock_percentage.SetGlobal(true);
    values.is_new_3ds.SetGlobal(true);
    values.new_3ds_clock.SetGlobal(true); // AzaharVR timing
    values.lle_applets.SetGlobal(true);

    // Renderer
    values.graphics_api.SetGlobal(true);
    values.physical_device.SetGlobal(true);
    values.spirv_shader_gen.SetGlobal(true);
    values.async_shader_compilation.SetGlobal(true);
    values.async_presentation.SetGlobal(true);
    values.use_hw_shader.SetGlobal(true);
    values.use_disk_shader_cache.SetGlobal(true);
    values.shaders_accurate_mul.SetGlobal(true);
    values.shaders_fast_precision.SetGlobal(true);
    values.use_vsync.SetGlobal(true);
    values.use_skip_duplicate_frames.SetGlobal(true);
    values.use_limit_frames_ahead_of_gpu.SetGlobal(true);
    values.resolution_factor.SetGlobal(true);
    values.antialiasing.SetGlobal(true);
    values.use_integer_scaling.SetGlobal(true);
    values.frame_limit.SetGlobal(true);
    values.texture_filter.SetGlobal(true);
    values.texture_sampling.SetGlobal(true);
    values.delay_game_render_thread_us.SetGlobal(true);
    values.simulate_3ds_gpu_timings.SetGlobal(true);
    values.pace_render_ahead.SetGlobal(true); // AzaharVR timing
    values.layout_option.SetGlobal(true);
    values.portrait_layout_option.SetGlobal(true);
    values.secondary_display_layout.SetGlobal(true);
    values.layouts_to_cycle.SetGlobal(true);
    values.swap_screen.SetGlobal(true);
    values.upright_screen.SetGlobal(true);
    values.large_screen_proportion.SetGlobal(true);
    values.screen_gap.SetGlobal(true);
    values.small_screen_position.SetGlobal(true);
    values.bg_red.SetGlobal(true);
    values.bg_green.SetGlobal(true);
    values.bg_blue.SetGlobal(true);
    values.render_3d.SetGlobal(true);
    values.swap_eyes_3d.SetGlobal(true);
    values.factor_3d.SetGlobal(true);
    values.filter_mode.SetGlobal(true);
    values.pp_shader_name.SetGlobal(true);
    values.anaglyph_shader_name.SetGlobal(true);
    values.dump_textures.SetGlobal(true);
    values.custom_textures.SetGlobal(true);
    values.preload_textures.SetGlobal(true);
    values.disable_right_eye_render.SetGlobal(true);
    values.image_copy_accuracy.SetGlobal(true); // AzaharFrame accxfer, xfergpu

    // AzaharFrame: CitraVR's immersive mode settings
    values.vr_immersive_mode.SetGlobal(true);
    values.vr_si_mode_register_offset.SetGlobal(true);
    values.vr_immersive_positional_game_scaler.SetGlobal(true);
    values.vr_immersive_eye_indicator.SetGlobal(true);
    values.vr_immersive_depth.SetGlobal(true);   // AzaharFrame natural
    values.vr_immersive_world_scale.SetGlobal(true);
    values.vr_immersive_follow_screen.SetGlobal(true);
    values.vr_see_through_sky.SetGlobal(true);
    values.vr_synthetic_3d.SetGlobal(true);
    values.vr_hud_depth.SetGlobal(true);
    values.vr_convergence.SetGlobal(true);
    values.vr_eye_tracked_convergence.SetGlobal(true);
    values.vr_holo_window.SetGlobal(true);
    values.vr_eye_convergence_speed.SetGlobal(true);
    values.vr_stereo_debug_tint.SetGlobal(true); // AzaharVR passthrough
    values.vr_camera_zoom.SetGlobal(true);
    values.vr_immersive_pullback.SetGlobal(true);
    values.vr_motion_clarity_immersive.SetGlobal(true); // AzaharFrame projdef
    values.vr_motion_clarity_normal.SetGlobal(true);    // AzaharFrame fixa
    values.vr_motion_clarity_match_bottom.SetGlobal(true); // AzaharFrame fixa
    values.vr_screens_in_projection.SetGlobal(true);    // AzaharFrame projdef
    values.vr_bfi_set_dynamic_resolution.SetGlobal(true); // AzaharFrame bfidr
    values.vr_bfi_set_panel.SetGlobal(true);
    values.vr_immersive_world_set.SetGlobal(true);
    values.vr_immersive_eye_per_far.SetGlobal(true);
    values.vr_hide_bottom_screen.SetGlobal(true);
    values.vr_gaze_dim_secondary.SetGlobal(true);
    values.vr_gaze_dim_amount.SetGlobal(true);
    values.vr_top_aspect.SetGlobal(true);
    values.vr_screen_gap.SetGlobal(true);
    values.vr_immersive_game_fov.SetGlobal(true);
    values.vr_immersive_match_camera.SetGlobal(true); // AzaharFrame depth
    values.vr_immersive_match_camera_mode.SetGlobal(true); // AzaharFrame fovonce
    values.vr_immersive_fov_measured.SetGlobal(true);      // AzaharFrame fovonce
    values.vr_immersive_wider_view.SetGlobal(true); // AzaharFrame
    values.vr_immersive_wider_view_level.SetGlobal(true); // AzaharFrame widerview
    values.vr_immersive_render_margin_x.SetGlobal(true);  // AzaharFrame fovaxis
    values.vr_immersive_render_margin_y.SetGlobal(true);
    values.vr_immersive_scale_x.SetGlobal(true);    // AzaharFrame kiu
    values.vr_immersive_scale_y.SetGlobal(true);
    values.vr_immersive_scale_mode.SetGlobal(true); // AzaharFrame fovscale
    values.vr_foveated_rendering.SetGlobal(true);      // AzaharVR foveation
    values.vr_foveation_inner_radius.SetGlobal(true);
    values.vr_foveation_middle_radius.SetGlobal(true);
    values.vr_foveation_middle_rate.SetGlobal(true);
    values.vr_foveation_outer_rate.SetGlobal(true);
    values.vr_refresh_rate.SetGlobal(true);
    values.vr_immersive_hud_spacing_x.SetGlobal(true); // AzaharFrame hudmove
    values.vr_immersive_hud_spacing_y.SetGlobal(true);
    values.vr_face_buttons.SetGlobal(true); // AzaharFrame
    values.vr_share_buttons.SetGlobal(true); // AzaharVR
    values.vr_pc_face_buttons.SetGlobal(true); // AzaharVR
    values.vr_controller_type.SetGlobal(true); // AzaharVR pchelp
    values.vr_motion_controls.SetGlobal(true); // AzaharFrame
    values.vr_background.SetGlobal(true);      // AzaharFrame
    values.vr_menu_pauses_game.SetGlobal(true); // AzaharVR
    values.vr_chroma_key_color.SetGlobal(true); // AzaharVR passthrough
    values.vr_show_controllers.SetGlobal(true); // AzaharFrame vrvis
    values.vr_show_stats.SetGlobal(true);       // AzaharFrame vrvis
    values.vr_controllers_in_front.SetGlobal(true); // AzaharFrame ctrlfront
    values.vr_stats_position.SetGlobal(true);   // AzaharFrame statspos
    values.vr_immersive_offset_x.SetGlobal(true); // AzaharFrame vrsize
    values.vr_immersive_offset_y.SetGlobal(true); // AzaharFrame vrsize
    values.vr_last_ipd_mm.SetGlobal(true);        // AzaharFrame ipd
    values.vr_screen_curve.SetGlobal(true);       // AzaharFrame curve
    values.vr_screen_layout.SetGlobal(true);      // AzaharFrame layout
    values.vr_wrist_screen_size.SetGlobal(true); // AzaharVR
    values.vr_wrist_screen_opacity.SetGlobal(true); // AzaharVR
    values.vr_wrist_screen_angle.SetGlobal(true); // AzaharVR
    values.vr_wrist_screen_arm.SetGlobal(true); // AzaharVR
    values.vr_move_screens.SetGlobal(true);       // AzaharFrame menu
    values.vr_free_screen_position.SetGlobal(true);
    values.vr_lock_to_head.SetGlobal(true);
    values.vr_lock_to_head_smoothing.SetGlobal(true);
    values.vr_secondary_screen_scale.SetGlobal(true);
    values.vr_touchpad_touch.SetGlobal(true);     // AzaharFrame menu
    values.vr_touchpad_side.SetGlobal(true);      // AzaharVR input
    values.vr_touchpad_touch_left.SetGlobal(true);
    values.vr_pointer_dot.SetGlobal(true);
    values.vr_bottom_screen_reticle.SetGlobal(true); // AzaharFrame reticle: per game now
    values.vr_reticle_at_edge.SetGlobal(true);
    values.vr_reticle_speed.SetGlobal(true);
    values.vr_reticle_center_until_pressed.SetGlobal(true); // AzaharFrame fixes7
    values.vr_reticle_stick_moves.SetGlobal(true);
    values.vr_reticle_edge_cstick.SetGlobal(true); // AzaharFrame kiu
    values.vr_controls_preset_done.SetGlobal(true);
    values.vr_gyro_aim.SetGlobal(true); // AzaharFrame kiugyro
    values.vr_gyro_sensitivity.SetGlobal(true);
    values.vr_light_gun_turn_zone.SetGlobal(true);
    values.vr_light_gun_turn_speed.SetGlobal(true);
    values.vr_light_gun_turn_speed_vertical.SetGlobal(true); // AzaharFrame fixa
    values.vr_light_gun_recoil.SetGlobal(true);
    values.vr_light_gun_weapon.SetGlobal(true); // AzaharFrame kiuguns
    values.vr_light_gun_laser.SetGlobal(true);
    values.vr_light_gun_flash.SetGlobal(true); // AzaharFrame kiuflash
    values.vr_light_gun_projectile.SetGlobal(true);
    values.vr_light_gun_projectile_size.SetGlobal(true);
    values.vr_light_gun_projectile_speed.SetGlobal(true);
    values.vr_light_gun_recoil_charged.SetGlobal(true); // AzaharFrame kiufix
    values.vr_light_gun_recoil_rapid.SetGlobal(true);
    values.vr_light_gun_weapon_size.SetGlobal(true);
    values.vr_light_gun_weapon_scale.SetGlobal(true);
    values.vr_light_gun_turn_zone_from.SetGlobal(true); // AzaharFrame kiuaim3
    values.vr_light_gun_lock.SetGlobal(true);
    values.vr_light_gun_grip.SetGlobal(true);
    values.vr_light_gun_weapon_opacity.SetGlobal(true); // AzaharFrame kiuopacity
    values.vr_light_gun_projectile_opacity.SetGlobal(true);
    values.vr_light_gun_muzzle_flash_size.SetGlobal(true); // AzaharFrame kiuweap2
    values.vr_kiu_trigger_layout.SetGlobal(true);          // AzaharFrame kiufire
    values.vr_kiu_wrist_screen.SetGlobal(true);            // AzaharFrame kiutoggles
    values.vr_kiu_talk_panel.SetGlobal(true);
    values.vr_kiu_over_shoulder.SetGlobal(true);
    values.vr_kiu_snap_turn.SetGlobal(true);
    values.vr_kiu_bottom_screen.SetGlobal(true); // AzaharFrame kiu131
    values.vr_kiu_bottom_size.SetGlobal(true);
    values.vr_kiu_bottom_opacity.SetGlobal(true);
    values.vr_kiu_talk_portraits.SetGlobal(true); // AzaharFrame kiu1s
    values.vr_kiu_talk_portraits_opacity.SetGlobal(true);
    values.vr_kiu_bottom_hud_hearts.SetGlobal(true); // AzaharFrame kiuhud2
    values.vr_kiu_bottom_hud_items.SetGlobal(true);
    values.vr_kiu_bottom_hud_popup.SetGlobal(true);
    values.vr_kiu_portraits_both.SetGlobal(true);
    values.vr_kiu_portraits_linked.SetGlobal(true);
    values.vr_kiu_portraits_across.SetGlobal(true);
    values.vr_kiu_portraits_height.SetGlobal(true);
    values.vr_kiu_power_menu.SetGlobal(true); // AzaharFrame kiupowers
    values.vr_kiu_power_menu_opacity.SetGlobal(true);
    values.vr_kiu_power_menu_across.SetGlobal(true);
    values.vr_kiu_power_menu_height.SetGlobal(true);
    values.vr_kiu_wrist_angle.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_wrist_along.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_cutscenes.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_hud.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_hud_size.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_hud_opacity.SetGlobal(true); // AzaharFrame kiuhs3a
    values.vr_kiu_arm.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_hud_linked.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_hud_across.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_hud_height.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_bar_across.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_bar_height.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_score_across.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_score_height.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_subtitle_height.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_subtitle_size.SetGlobal(true); // AzaharFrame kiu140
    values.vr_kiu_hide_off_hand.SetGlobal(true); // AzaharFrame kiuhands
    values.vr_kiu_bottom_x.SetGlobal(true);
    values.vr_kiu_bottom_y.SetGlobal(true);
    values.vr_kiu_reticle_size.SetGlobal(true);
    values.vr_kiu_marker_size.SetGlobal(true); // AzaharVR
    values.vr_kiu_game_camera.SetGlobal(true); // AzaharFrame kiu133
    values.vr_kiu_pit_opacity.SetGlobal(true);
    values.vr_kiu_stick_click.SetGlobal(true); // AzaharFrame kiucam
    values.vr_kiu_dodge.SetGlobal(true);
    values.vr_kiu_60fps.SetGlobal(true); // AzaharFrame kiu60
    values.vr_sm3dl_wider_culling.SetGlobal(true);    // AzaharVR sm3dl
    values.vr_sm3dl_no_cutscene_bars.SetGlobal(true); // AzaharVR sm3dl
    values.vr_dq8_culling_follows_head.SetGlobal(true); // AzaharVR dq8
    values.vr_pd3ds_camera.SetGlobal(true);
    values.vr_pd3ds_zoom.SetGlobal(true);
    values.vr_pokedaisy_hud_upscaling.SetGlobal(true);
    values.vr_pd3ds_companion.SetGlobal(true);
    values.vr_pd3ds_companion_location.SetGlobal(true);
    values.pd_companion_flat.SetGlobal(true);
    values.vr_dynamic_resolution.SetGlobal(true); // AzaharFrame menuux
    values.autosave_enabled.SetGlobal(true);      // AzaharFrame autosave
    values.autosave_every.SetGlobal(true);
    values.autosave_keep.SetGlobal(true);
    values.ds_console_mode.SetGlobal(true); // AzaharVR: DS and GBA games
    values.ds_touch_enabled.SetGlobal(true);
    values.ds_screen_rotation.SetGlobal(true);
    values.ds_primary_screen.SetGlobal(true); // AzaharVR ds-follow3d
    values.gba_solar_level.SetGlobal(true);
    values.gba_second_screen.SetGlobal(true);
    values.gba_allow_editing.SetGlobal(true);
    values.gba_rotate_pages.SetGlobal(true);
    values.gba_map_refresh.SetGlobal(true);
    ForEachConsoleSetting([](auto& setting) { setting.SetGlobal(true); });
}

namespace {
std::atomic<ConsoleGroup> active_console{ConsoleGroup::N3DS};
} // namespace

ConsoleGraphics Graphics(ConsoleGroup group) {
    auto& v = values;
    switch (group) {
    case ConsoleGroup::DS:
        return {v.ds_resolution_factor, v.ds_texture_filter, v.ds_layer_depth,
                v.ds_invert_depth,      v.ds_depth_edges,    v.ds_depth_on,
                v.ds_depth_by_slot,     v.ds_3d_depth,       v.ds_vr_screen_layout,
                v.ds_vr_screen_gap,     v.ds_vr_hide_bottom_screen, v.ds_vr_screen_curve,
                v.ds_stereo_style,      v.ds_dominant_eye,   v.ds_diorama_volume,
                v.ds_diorama_auto_depth, v.ds_hud_depth,     v.ds_stereo_debug_tint,
                v.ds_convergence,       v.ds_shader,         v.ds_custom_shader,
                v.ds_shader_strength,   v.ds_crt_curvature,  v.ds_shader_secondary,
                v.ds_diorama_shader,    v.ds_color_correction, v.ds_super_resolution,
                v.ds_super_resolution_sharpness, v.ds_diorama_shadows};
    case ConsoleGroup::GBA:
        return {v.gba_resolution_factor, v.gba_texture_filter, v.layer_depth,
                v.invert_depth,          v.depth_edges,        v.depth_on_unused,
                v.depth_by_slot_unused,  v.ds_3d_depth_unused, v.gba_vr_screen_layout,
                v.gba_vr_screen_gap,     v.gba_vr_hide_bottom_screen, v.gba_vr_screen_curve,
                v.gba_stereo_style,      v.gba_dominant_eye,   v.gba_diorama_volume,
                v.gba_diorama_auto_depth, v.gba_hud_depth_unused, v.gba_stereo_debug_tint_unused,
                v.gba_convergence,       v.gba_shader,         v.gba_custom_shader,
                v.gba_shader_strength,   v.gba_crt_curvature,  v.gba_shader_secondary,
                v.gba_diorama_shader,    v.gba_color_correction, v.gba_super_resolution,
                v.gba_super_resolution_sharpness, v.gba_diorama_shadows};
    case ConsoleGroup::N3DS:
        break;
    }
    return {v.resolution_factor,        v.texture_filter,        v.n3ds_layer_depth_unused,
            v.n3ds_invert_depth_unused, v.n3ds_depth_edges_unused, v.depth_on_unused,
            v.depth_by_slot_unused,     v.ds_3d_depth_unused,    v.vr_screen_layout,
            v.vr_screen_gap,            v.vr_hide_bottom_screen, v.vr_screen_curve,
            v.n3ds_stereo_style_unused, v.n3ds_dominant_eye_unused, v.n3ds_diorama_volume_unused,
            v.n3ds_diorama_auto_depth_unused, v.vr_hud_depth,    v.vr_stereo_debug_tint,
            v.vr_convergence,           v.vr_shader,             v.vr_custom_shader,
            v.vr_shader_strength,       v.vr_crt_curvature,      v.vr_shader_secondary,
            v.n3ds_diorama_shader_unused, v.n3ds_color_correction_unused, v.vr_super_resolution,
            v.vr_super_resolution_sharpness, v.n3ds_diorama_shadows_unused};
}

ConsoleGroup ActiveConsole() {
    return active_console.load(std::memory_order_relaxed);
}

void SetActiveConsole(ConsoleGroup group) {
    active_console.store(group, std::memory_order_relaxed);
}

/// Gets the graphics API that should be used; not necessarily one set in settings
Settings::GraphicsAPI GetWorkingGraphicsAPI() {
    auto graphics_api = Settings::values.graphics_api.GetValue();
#if defined(ANDROID) && !defined(HAVE_LIBRETRO)
    if (AndroidUtils::IsUsingAngleForOpenGL()) {
        graphics_api = Settings::GraphicsAPI::Vulkan;
    }
#endif
    return graphics_api;
}

void LoadProfile(int index) {
    Settings::values.current_input_profile = Settings::values.input_profiles[index];
    Settings::values.current_input_profile_index = index;
}

void SaveProfile(int index) {
    Settings::values.input_profiles[index] = Settings::values.current_input_profile;
}

void CreateProfile(std::string name) {
    Settings::InputProfile profile = values.current_input_profile;
    profile.name = std::move(name);
    Settings::values.input_profiles.push_back(std::move(profile));
    Settings::values.current_input_profile_index =
        static_cast<int>(Settings::values.input_profiles.size()) - 1;
    Settings::LoadProfile(Settings::values.current_input_profile_index);
}

void DeleteProfile(int index) {
    Settings::values.input_profiles.erase(Settings::values.input_profiles.begin() + index);
    Settings::LoadProfile(0);
}

void RenameCurrentProfile(std::string new_name) {
    Settings::values.current_input_profile.name = std::move(new_name);
}
} // namespace Settings
