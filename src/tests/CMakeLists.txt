add_executable(tests
    core/alt_screens.cpp # AzaharVR
    frame_xr/input_engine.cpp # AzaharFrame
    frame_xr/input_geometry.cpp # AzaharFrame
    frame_xr/input_mapper.cpp # AzaharFrame
    frame_xr/screen_rig.cpp # AzaharFrame vrsize
    frame_xr/screen_view.cpp # AzaharFrame screenswap
    frame_xr/head_follow.cpp # AzaharVR
    frame_xr/ds_follow.cpp # AzaharVR ds-follow3d
    frame_xr/screens_state.cpp
    frame_xr/touchpad_touch.cpp # AzaharFrame touchpad
    frame_xr/gamepads.cpp # AzaharFrame pads
    frame_xr/qt_pad_nav.cpp # AzaharFrame qtfit
    frame_xr/mouse.cpp # AzaharFrame padsui
    frame_xr/reticle.cpp # AzaharFrame mouse
    frame_xr/steam_frame_features.cpp # Steam Frame eye-tracking, FDM offset & refresh-rate tests
    ../frame_xr/vis/lsfg_import.cpp # AzaharVR: Import Lossless.dll
    ../frame_xr/vis/lsfg/lsfg_dll.c
    ../frame_xr/vis/lsfg/lsfg_dxbc.c
    frame_xr/keyboard_layout.cpp # AzaharFrame
    frame_xr/presets.cpp # AzaharFrame vrqol
    frame_xr/shader_notice.cpp # AzaharFrame stall
    ../frame_xr/presets.cpp # AzaharFrame vrqol
    ../frame_xr/sm3dl_fixes.cpp # AzaharVR sm3dl
    ../frame_xr/dq8_fixes.cpp # AzaharVR dq8
    ../frame_xr/cull_turn.cpp
    ../frame_xr/controls_presets.cpp # AzaharFrame kiu
    ../frame_xr/input/geometry.cpp # AzaharFrame
    ../frame_xr/input/mapper.cpp # AzaharFrame
    ../frame_xr/input/pc_scheme.cpp # AzaharVR
    frame_xr/pc_scheme.cpp # AzaharVR
    frame_xr/diagram_lines.cpp # AzaharVR diaglines
    frame_xr/pc_help.cpp # AzaharVR pchelp
    ../frame_xr/input/screen_rig.cpp # AzaharFrame vrsize
    ../frame_xr/input/screen_view.cpp # AzaharFrame screenswap
    ../frame_xr/input/touchpad_touch.cpp # AzaharFrame touchpad
    ../frame_xr/input/gamepads.cpp # AzaharFrame pads
    ../frame_xr/input/mouse.cpp # AzaharFrame padsui
    ../frame_xr/input/mouse_feed.cpp # AzaharVR
    ../frame_xr/input/key_device.cpp # AzaharFrame keys
    frame_xr/keys.cpp # AzaharFrame keys
    ../frame_xr/input/mouse_pointer.cpp # AzaharFrame padsui
    ../frame_xr/input/reticle.cpp # AzaharFrame mouse
    ../frame_xr/input/phys_keyboard.cpp # AzaharFrame input2
    frame_xr/phys_keyboard.cpp # AzaharFrame input2
    ../frame_xr/keyboard/layout.cpp # AzaharFrame
    ../frame_xr/input/motion.cpp # AzaharFrame
    ../frame_xr/input/gyro_aim.cpp # AzaharFrame kiugyro
    ../frame_xr/kiu_scan.cpp # AzaharFrame kiugyro
    ../frame_xr/vis/weapon_fit.cpp # AzaharFrame kiuguns
    frame_xr/kiu_weapons.cpp # AzaharFrame kiuguns
    ../frame_xr/vis/pit_hand.cpp # AzaharFrame kiuhand
    frame_xr/pit_hand.cpp # AzaharFrame kiuhand
    ../frame_xr/vis/pit_model.cpp # AzaharFrame kiuhand
    frame_xr/pit_model.cpp # AzaharFrame kiuhand
    ../frame_xr/vis/hand_import.cpp # AzaharFrame kiuhand
    frame_xr/hand_import.cpp # AzaharFrame kiuhand
    ../frame_xr/vis/pit_arm.cpp # AzaharFrame kiuhand
    frame_xr/pit_arm_data.cpp # AzaharFrame kiuhand
    ../frame_xr/vis/muzzle_flash.cpp # AzaharFrame kiuflash
    ../frame_xr/vis/projectile.cpp # AzaharFrame kiuflash
    frame_xr/kiu_flash.cpp # AzaharFrame kiuflash
    ../frame_xr/vis/see_through.cpp # AzaharFrame kiuopacity
    frame_xr/kiu_opacity.cpp # AzaharFrame kiuopacity
    frame_xr/gyro_aim.cpp # AzaharFrame kiugyro
    frame_xr/kiufix.cpp # AzaharFrame kiufix
    frame_xr/direct_aim.cpp # AzaharFrame kiuaim2
    frame_xr/direct_aim_lock.cpp # AzaharFrame kiuaim3
    frame_xr/kiu_turn.cpp # AzaharFrame kiuturn
    frame_xr/pokedaisy_3ds.cpp # Optional PokeDaisy 3DS mod
    frame_xr/pokedaisy_3ds_romfs.cpp # PokeDaisy 3DS Companion cart readers
    frame_xr/kiu_trigger_layout.cpp # AzaharFrame kiufire
    frame_xr/kiu_hooks.cpp # AzaharFrame kiuhook
    frame_xr/sm3dl_fixes.cpp # AzaharVR sm3dl
    frame_xr/dq8_fixes.cpp # AzaharVR dq8
    frame_xr/kiu_room.cpp # AzaharFrame kiuvr
    frame_xr/kiu_model.cpp # AzaharFrame kiu133
    frame_xr/kiu_view.cpp # AzaharFrame kiuview
    frame_xr/angels_aim_mode.cpp # AzaharFrame kiumode
    frame_xr/aim_along_weapon.cpp # AzaharFrame kiuinteg
    ../frame_xr/immersive_layout.cpp # AzaharFrame
    frame_xr/immersive_layout.cpp # AzaharFrame
    frame_xr/immersive_scale.cpp # AzaharFrame kiu
    frame_xr/hud_spacing.cpp # AzaharFrame hudmove
    frame_xr/ipd.cpp # AzaharFrame ipd
    frame_xr/stereo.cpp # AzaharFrame stereo
    frame_xr/log_gate.cpp # AzaharFrame integ8
    frame_xr/natural.cpp # AzaharFrame natural
    frame_xr/natural_overshoot.cpp # AzaharFrame overshoot
    frame_xr/input_motion.cpp # AzaharFrame
    ../frame_xr/vis/beam.cpp # AzaharFrame vrvis
    ../frame_xr/vis/controller_diagram.cpp # AzaharFrame ctrldiag
    ../frame_xr/vis/scheme_models.cpp # AzaharVR pcdiag
    ../frame_xr/vis/controls_picture.cpp # AzaharVR ctlpng
    frame_xr/controls_picture.cpp # AzaharVR ctlpng
    ../frame_xr/passthrough_guard.cpp # AzaharVR ptguard
    frame_xr/passthrough_guard.cpp # AzaharVR ptguard
    ../frame_xr/vis/help_content.cpp # AzaharFrame vrvis
    ../frame_xr/vis/help_layout.cpp # AzaharFrame screenswap
    ../frame_xr/vis/model_file.cpp # AzaharFrame vrvis
    ../frame_xr/vis/stats_place.cpp # AzaharFrame statspos
    ../frame_xr/vis/stats_rows.cpp # AzaharVR statsorder
    ../frame_xr/vis/power_menu.cpp # AzaharFrame kiupowers
    ../frame_xr/vis/wrist_screen.cpp # AzaharFrame kiuwrist
    frame_xr/kiu_wrist_screen.cpp # AzaharFrame kiuwrist
    frame_xr/kiu_panel_hold.cpp # AzaharFrame kiu140
    frame_xr/side_panel_place.cpp # AzaharVR sidepanel
    frame_xr/kiu_cutscene.cpp # AzaharFrame kiu140
    frame_xr/kiu_hud.cpp # AzaharFrame kiu140
    frame_xr/kiu_powers.cpp # AzaharFrame kiupowers
    frame_xr/kiu_talk.cpp # AzaharFrame kiutalk
    frame_xr/kiu_hud2.cpp # AzaharFrame kiuhud2
    frame_xr/optimize_probe.cpp # AzaharVR Optimize
    frame_xr/kiu_ui.cpp # AzaharFrame kiu1s
    frame_xr/kiu_camera_tap.cpp # AzaharFrame kiucam
    frame_xr/kiu_dodge.cpp
    frame_xr/kiu_sheets.cpp # AzaharFrame kiu140
    frame_xr/kiu_panel.cpp # AzaharFrame kiupanel
    frame_xr/vis.cpp # AzaharFrame vrvis
    frame_xr/pc_diagram.cpp # AzaharVR pcdiag
    frame_xr/xr_handoff.cpp # AzaharFrame handoff
    frame_xr/flat_fit.cpp # AzaharFrame flatdialog
    frame_xr/mem_guard.cpp # AzaharFrame modfix
    frame_xr/crash_report.cpp # AzaharFrame crashreport
    frame_xr/app_identity.cpp # AzaharVR appnames
    frame_xr/preload_budget.cpp # AzaharFrame memguard
    frame_xr/mem_watch.cpp # AzaharFrame memwarn
    frame_xr/startup_escape.cpp # AzaharFrame memguard
    frame_xr/list_nav.cpp # AzaharFrame gamelist
    frame_xr/flat_pads.cpp # AzaharFrame flat
    frame_xr/flat_vr_hold.cpp # AzaharFrame flat
    frame_xr/instance_policy.cpp # AzaharFrame flat2
    frame_xr/local_origin.cpp # AzaharVR pcfloor
    frame_xr/stall_watch.cpp # AzaharVR stallwatch
    frame_xr/swkbd.cpp # AzaharFrame kbd
    ../frame_xr/menu/swkbd_model.cpp # AzaharFrame kbd
    ../frame_xr/swkbd_config.cpp # AzaharFrame kbd
    frame_xr/dynamic_resolution.cpp # AzaharFrame menuux
    ../frame_xr/dynamic_resolution.cpp # AzaharFrame menuux
    ../frame_xr/optimize_probe.cpp # AzaharVR Optimize
    frame_xr/ui_sound.cpp # AzaharFrame menuux
    ../frame_xr/ui_sound_wav.cpp # AzaharFrame menuux
    frame_xr/toast_fit.cpp # AzaharFrame menuux
    frame_xr/toast_depth.cpp # AzaharFrame kiu2
    frame_xr/test_switches.cpp # AzaharFrame integ9
    frame_xr/foveation.cpp # AzaharVR foveation
    frame_xr/passthrough.cpp # AzaharVR passthrough
    frame_xr/image_lag.cpp # AzaharFrame imglag
    frame_xr/frame_ends.cpp # AzaharFrame frameblack
    frame_xr/kiu_range.cpp # AzaharFrame kiurange
    frame_xr/motion_clarity.cpp # AzaharFrame flash
    frame_xr/perf_line.cpp # AzaharFrame bfidr
    frame_xr/bfi_helpers.cpp # AzaharFrame bfidr
    frame_xr/screen_handover.cpp # AzaharFrame flash3
    frame_xr/layer_slots.cpp # AzaharFrame flash
    frame_xr/proj_path.cpp # AzaharFrame projdef
    frame_xr/pose_guard.cpp # AzaharFrame ctrlglitch
    frame_xr/model_canvas.cpp # AzaharFrame ctrlglitch
    common/async_handle.cpp
    common/bit_field.cpp
    common/file_util.cpp
    common/param_package.cpp
    common/mmpx.cpp
    common/slot_vector.cpp
    common/bounded_threadsafe_queue.cpp
    common/layer_depth.cpp
    common/stereo_projection_tests.cpp
    common/cpu_affinity.cpp
    common/xr_pacer.cpp # AzaharFrame pacing
    ../citra_qt/update_version.cpp # AzaharVR updatecheck
    citra_qt/update_version.cpp # AzaharVR updatecheck
    ../citra_qt/update_checker.cpp # AzaharVR updatecheck: the stoppable GET
    core/core_timing.cpp
    core/processor_clock.cpp # AzaharVR timing
    core/steam_pad_model.cpp # AzaharVR padmodel
    core/sharkive.cpp # AzaharFrame cheats
    core/game_version.cpp # AzaharFrame versions
    core/cheats_online.cpp # AzaharFrame cheats
    core/frame_covers.cpp # AzaharVR
    core/frame_cover_sources.cpp
    core/frame_cover_logins.cpp
    core/frame_online_http.cpp
    core/mods_library.cpp # AzaharFrame moddata
    core/mods_mega.cpp # AzaharFrame mega
    core/frame_desktop_pads.cpp # AzaharFrame qtfit
    core/mods_catalog3.cpp # AzaharFrame catalog3
    core/mods_running.cpp # AzaharFrame catalog3
    core/mods_layerpatches.cpp # AzaharVR layerpatches
    core/mods_compat.cpp # AzaharFrame compat
    core/code_manifest.cpp # AzaharVR timing
    core/harden.cpp # AzaharFrame harden
    core/mods_transfer.cpp # AzaharFrame fixes7
    core/catalog_verified.cpp # AzaharFrame fixd
    core/cpp_helpers.cpp # AzaharFrame cpphelpers
    core/emerald_fallback.cpp # AzaharFrame emfallback
    core/custom_tex_packs.cpp # AzaharFrame texdata
    core/custom_tex_download.cpp # AzaharFrame texdl
    core/custom_tex_parts.cpp # AzaharFrame texparts
    core/custom_tex_layers.cpp # AzaharFrame texlayers
    core/pack_config_json.cpp # AzaharFrame jsoncrash
    core/frame_weapon_models.cpp # AzaharFrame kiuguns
    core/custom_tex_delete.cpp
    core/custom_tex_quest_links.cpp
    core/custom_tex_update.cpp
    core/custom_tex_optimize.cpp # AzaharFrame ui3
    core/custom_tex_convert.cpp # AzaharFrame cppconv
    frame_xr/zip_install.cpp # AzaharFrame zipinstall
    core/ctgp7.cpp # AzaharFrame ctgp7
    core/homebrew_emerald3ds.cpp # AzaharFrame emerald
    core/emerald_detect.cpp # AzaharFrame emhb
    core/homebrew_update_check.cpp # AzaharFrame ui3
    core/homebrew_handheld.cpp # AzaharVR homebrew
    core/rom_patch.cpp # AzaharVR dsmods
    core/rom_patch_fixtures.h
    core/homebrew_dqxi.cpp # AzaharVR dqxi
    core/savestate_frame.cpp # AzaharFrame savestate
    core/savestate_memory.cpp # AzaharFrame savemem
    core/autosave_frame.cpp # AzaharFrame autosave
    frame_xr/autosave_label.cpp # AzaharFrame autosave
    frame_xr/use_global.cpp # AzaharFrame useglobal
    ../frame_xr/per_game.cpp # AzaharFrame useglobal
    ../frame_xr/render_margin.cpp # AzaharFrame fovaxis
    frame_xr/render_margin.cpp # AzaharFrame fovaxis
    ../frame_xr/vis/autosave_label.cpp # AzaharFrame autosave
    ../frame_xr/vis/shader_badge.cpp # AzaharFrame shaderbadge
    frame_xr/shader_badge.cpp # AzaharFrame shaderbadge
    ../frame_xr/auto_shape.cpp # AzaharFrame fixes7
    frame_xr/auto_shape.cpp # AzaharFrame fixes7
    core/file_sys/kiu_60fps.cpp # AzaharFrame kiu60
    core/file_sys/path_parser.cpp
    core/file_sys/romfs_load.cpp # AzaharFrame romfsload
    core/hle/kernel/hle_ipc.cpp
    core/memory/memory.cpp
    core/memory/vm_manager.cpp
    precompiled_headers.h
    audio_core/hle/hle.cpp
    audio_core/hle/source.cpp
    audio_core/lle/lle.cpp
    audio_core/audio_fixures.h
    audio_core/decoder_tests.cpp
    audio_core/mic_queue_tests.cpp # AzaharFrame fixes11
    audio_core/ff_audio_tests.cpp # AzaharFrame ffaudio, ffspeed
    audio_core/rate_trim.cpp # AzaharFrame pacing
    audio_core/dsp_output_tests.cpp # AzaharFrame pacing + ffaudio
    video_core/pica_types.cpp
    video_core/shader.cpp
    video_core/right_eye_disabler.cpp # AzaharFrame feshimmer
    video_core/kiu_clear.cpp # AzaharFrame kiuhs3
    video_core/kiu_camera_cone.cpp # AzaharVR
    video_core/load_hold.cpp # AzaharVR
    video_core/scope_mask.cpp # AzaharVR
    video_core/kiu_screen_texture.cpp # AzaharVR
    video_core/kiu_sky.cpp # AzaharVR
    video_core/sky_draw.cpp # Next-gen 3D
    video_core/kiu_sprite_turn.cpp # AzaharFrame kiu2d
    video_core/transfer_overlap.cpp # AzaharFrame feshimmer
    video_core/pacing_policy.cpp # AzaharVR timing
    video_core/rasterizer_cache_clear.cpp # AzaharFrame savemem
    video_core/custom_texture_filter.cpp # AzaharFrame texfilt
    video_core/custom_texture_astc_decode.cpp
    video_core/foveation_low_rings.cpp # AzaharVR: ASTC decoded for GPUs without it
    video_core/super_resolution.cpp # AzaharVR: AMD CAS and Qualcomm SGSR 1.0 super resolution
    video_core/vr_content_repeat.cpp # AzaharFrame bfikit
    video_core/draw_savings.cpp # AzaharVR
    video_core/gpu_merge.cpp # AzaharFrame gpumerge
    video_core/surface_sync.cpp # AzaharFrame eyeshaders
    video_core/gpu_pass_stats.cpp # AzaharFrame gpupasses
    video_core/alt_picture_scale.cpp # AzaharVR: GBA and Game Boy pictures' scale
    audio_core/merryhime_3ds_audio/merry_audio/merry_audio.cpp
    audio_core/merryhime_3ds_audio/merry_audio/merry_audio.h
    audio_core/merryhime_3ds_audio/merry_audio/service_fixture.cpp
    audio_core/merryhime_3ds_audio/merry_audio/service_fixture.h
    audio_core/merryhime_3ds_audio/audio_test_biquad_filter.cpp
)

create_target_directory_groups(tests)

if (BSD STREQUAL "NetBSD")
    include(DisablePaxMprotect)
    disable_pax_mprotect(tests)
endif()

target_link_libraries(tests PRIVATE citra_common citra_core video_core audio_core)
if (TARGET frame_cores)
    target_sources(tests PRIVATE frame_cores/alt_cores_tests.cpp frame_cores/microphone_tests.cpp
        frame_cores/second_screen_tests.cpp frame_cores/frame_driver_tests.cpp
        frame_cores/nds_stereo_tests.cpp
        frame_cores/pokedaisy_driver_tests.cpp frame_cores/cheat_db_tests.cpp
        frame_cores/widescreen_tests.cpp
        frame_cores/ds_mods_tests.cpp)
    target_link_libraries(tests PRIVATE frame_cores)
    if (WIN32) # AzaharVR: a directory of their own, the compiler is another one
        add_subdirectory(frame_cores)
    else()
        include(frame_cores/core_header_tests.cmake)
    endif()
    target_sources(tests PRIVATE $<TARGET_OBJECTS:nds_resolution_tests>)
    if (TARGET pokedaisy_nds) # AzaharVR: PokeDaisy's DS companion
        target_sources(tests PRIVATE frame_cores/pokedaisy_nds_tests.cpp)
        target_link_libraries(tests PRIVATE pokedaisy_nds)
    endif()
endif()
if (TARGET gbads_game)
    target_sources(tests PRIVATE $<TARGET_OBJECTS:gbads_driver_tests>)
endif()
target_link_libraries(tests PRIVATE input_common) # AzaharFrame
target_link_libraries(tests PRIVATE httplib) # AzaharFrame crashreport: Send Report to 127.0.0.1
target_link_libraries(tests PRIVATE lodepng) # AzaharFrame kiuhand: hand_import.cpp and its test's zips

# AzaharFrame kiuhand: the drawn arm's images
include(${PROJECT_SOURCE_DIR}/CMakeModules/EmbedBytes.cmake)
embed_bytes(tests pit_arm_images.inc
    kPitArmColourPng ${PROJECT_SOURCE_DIR}/src/frame_xr/vis/pit_arm_colour.png
    kPitArmSurfacePng ${PROJECT_SOURCE_DIR}/src/frame_xr/vis/pit_arm_surface.png)
if (AZAHARVR_PC OR AZAHARVR_QUEST) # AzaharVR ctlpng
    embed_bytes(tests controls_pictures.inc
        kControlsQuestPng ${PROJECT_SOURCE_DIR}/docs/images/controls-quest.png
        kControlsXrElitePng ${PROJECT_SOURCE_DIR}/docs/images/controls-xr-elite.png)
endif()
target_link_libraries(tests PRIVATE json-headers) # AzaharFrame jsoncrash: pack_config.h; emfallback: the recipe parser header
target_link_libraries(tests PRIVATE tsl::robin_map) # AzaharFrame savemem: rasterizer_cache_clear.cpp
target_link_libraries(tests PRIVATE ${PLATFORM_LIBRARIES} catch2 nihstro-headers Threads::Threads)
if (ENABLE_VULKAN)
    target_sources(tests PRIVATE
        frame_xr/diorama_renderer_tests.cpp
        ../frame_xr/vis/diorama_renderer.cpp
    )
endif()
if (TARGET vulkan-headers)
    # AzaharVR: frame_xr/vis.cpp and diorama_renderer.cpp include vk_shader_util.h
    target_link_libraries(tests PRIVATE vulkan-headers sirit)
endif()

if (ENABLE_LIBRETRO)
    target_link_libraries(tests PRIVATE $<TARGET_OBJECTS:citra_libretro_common>)
endif()

# AzaharFrame cppconv: the texture pack converter as a program, for the parity check against the
# old script and for timing (the app runs the same code in-process; not shipped).
add_executable(af_texconv core/texconv_cli.cpp)
target_link_libraries(af_texconv PRIVATE citra_common citra_core Threads::Threads)

add_test(NAME tests COMMAND tests)
if(NOT ANDROID AND (CMAKE_SYSTEM_NAME STREQUAL CMAKE_HOST_SYSTEM_NAME))
    catch_discover_tests(tests)
endif()


if (CITRA_USE_PRECOMPILED_HEADERS)
    # C++ only: lsfg_dll.c (Import Lossless.dll's check) is C
    target_precompile_headers(tests PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/precompiled_headers.h>)
endif()

if (MSVC)
    # AzaharVR: cl's old preprocessor cannot quote raw strings with an odd number of '"' in
    # CHECK(...) (error C2017); the standard one can. Not with the precompiled header, made without it.
    set_source_files_properties(core/homebrew_handheld.cpp PROPERTIES
        COMPILE_OPTIONS /Zc:preprocessor
        SKIP_PRECOMPILE_HEADERS ON
    )
endif()

# Bundle in-place on MSVC so dependencies can be resolved by builds.
if (MSVC)
    include(BundleTarget)
    bundle_target_in_place(tests)
endif()
