# AzaharFrame: the OpenXR frontend. The OpenXR headers are vendored
# (third_party/openxr, Khronos, Apache-2.0 OR MIT); the loader is opened at run
# time (SteamVR's, frame_xr/xr_loader.cpp), so nothing here links to OpenXR.
add_library(frame_xr STATIC EXCLUDE_FROM_ALL
    app.cpp
    controls.cpp
    dynamic_resolution.cpp # AzaharFrame menuux
    dynamic_resolution.h
    frame_xr.h
    image_lag.h # AzaharFrame imglag
    immersive.cpp
    immersive.h
    immersive_layout.cpp
    immersive_layout.h
    ipd_smoother.h # AzaharFrame ipd
    kiu_range.h # AzaharFrame kiurange
    hud.cpp # AzaharFrame vrqol
    hud.h # AzaharFrame vrqol
    presets.cpp # AzaharFrame vrqol
    controls_presets.cpp # AzaharFrame kiu
    controls_presets.h # AzaharFrame reticle
    optimize_probe.cpp # AzaharVR: Optimize
    optimize_run.cpp # AzaharVR: Optimize
    hang_watch.cpp # AzaharFrame hangwatch
    hang_watch.h
    optimize_probe.h
    presets.h # AzaharFrame vrqol
    flat_fit.h # AzaharFrame flatdialog
    power_layers.cpp # AzaharFrame kiupowers
    power_layers.h
    overlays.cpp
    pacing.cpp # AzaharFrame pacing
    pacing.h
    passthrough_guard.cpp # AzaharVR ptguard
    passthrough_guard.h
    perf_line.h # AzaharFrame bfidr
    bfi_helpers.h # AzaharFrame bfidr
    session.cpp
    session.h
    toast_depth.h # AzaharFrame kiu2
    screen_handover.h # AzaharFrame flash3
    screens_state.h
    toast_fit.h # AzaharFrame menuux
    ui_sound.cpp # AzaharFrame menuux
    ui_sound.h
    ui_sound_wav.cpp
    vulkan_bridge.cpp
    vulkan_bridge.h
    watchdog.cpp
    watchdog.h
    stall_watch.cpp # AzaharVR stallwatch
    stall_watch.h
    xr_calls.h
    xr_includes.h
    platform.h # AzaharVR
    xr_loader.cpp
    xr_loader.h
    # Controller input (input): actions, mapping, bridge to input_common.
    input/actions.cpp
    input/hand_joints.cpp # AzaharFrame kiu140
    input/hand_joints.h
    input/actions.h
    input/controls.h
    input/default_bindings.h
    input/devices.cpp # AzaharFrame pads
    input/devices.h
    input/gamepads.cpp
    input/gamepads.h
    input/key_device.cpp # AzaharFrame keys
    input/key_device.h
    input/key_names.h
    input/mouse.cpp # AzaharFrame padsui
    input/mouse.h
    input/mouse_feed.cpp # AzaharVR: the mouse on Windows and Android
    input/mouse_feed.h
    input/mouse_pointer.cpp # AzaharFrame padsui: adapted from Frametop (MIT)
    input/mouse_pointer.h
    input/phys_keyboard.cpp # AzaharFrame input2
    input/phys_keyboard.h
    input/reticle.cpp # AzaharFrame mouse
    input/reticle.h
    input/profile_routes.h
    input/click_gesture.h
    input/geometry.cpp
    input/geometry.h
    input/head_follow.h
    input/input_bridge.cpp
    input/input_bridge.h
    input/input_frame.h
    input/list_nav.h
    input/chord_latch.h
    input/flat_pads.h # AzaharFrame flat
    input/flat_vr_hold.h # AzaharFrame flat
    instance_policy.h # AzaharFrame flat2
    local_origin.h # AzaharVR pcfloor
    input/mapper.cpp
    input/pc_scheme.cpp # AzaharVR
    input/pc_scheme.h # AzaharVR
    input/controller_choice.h # AzaharVR pchelp
    input/controls_in_use.h # AzaharVR
    input/controller_names.h # AzaharVR pchelp
    input/mapper.h
    input/motion.cpp
    input/motion.h
    input/gyro_aim.cpp # AzaharFrame kiugyro
    input/gyro_aim.h
    kiu_probe.cpp # AzaharFrame kiugyro
    kiu_probe.h
    kiu_scan.cpp
    kiu_scan.h
    kiu_weapon.cpp # AzaharFrame kiuguns
    kiu_weapon.h
    kiu_turn.cpp # AzaharFrame kiuturn
    kiu_turn.h
    input/kiu_turn.h
    pokedaisy_3ds.cpp # Optional PokeDaisy 3DS mod
    pokedaisy_3ds.h
    pokedaisy_layer.cpp
    pokedaisy_layer.h
    side_panel_place.h # AzaharVR sidepanel
    input/pokedaisy_3ds.h
    input/pokedaisy_3ds_romfs.h
    input/kiu_trigger_layout.h # AzaharFrame kiufire
    input/kiu_dodge.h
    kiu_hooks.cpp # AzaharFrame kiuhook
    kiu_hooks.h
    sm3dl_fixes.cpp # AzaharVR sm3dl
    sm3dl_fixes.h
    sm3dl_hooks.cpp
    sm3dl_hooks.h
    cull_turn.cpp # AzaharVR dq8
    cull_turn.h
    dq8_fixes.cpp
    dq8_fixes.h
    dq8_hooks.cpp
    dq8_hooks.h
    input/kiu_hooks.h
    input/kiu_hooks_stubs.h
    input/kiu_model.h
    input/kiu_room.h # AzaharFrame kiuvr
    kiu_first_person.cpp
    kiu_first_person.h
    kiu_cutscene.h # AzaharFrame kiu140
    kiu_powers.h # AzaharFrame kiupowers
    kiu_powers_live.cpp # AzaharFrame kiupowers
    kiu_powers_live.h
    kiu_talk.cpp # AzaharFrame kiutalk
    kiu_talk.h
    kiu_hud2.cpp # AzaharFrame kiuhud2
    kiu_hud2.h
    kiu_ui.h # AzaharFrame kiu1s
    kiu_camera_tap.h # AzaharFrame kiucam
    kiu_pit_opacity.cpp # AzaharFrame kiu133
    kiu_pit_opacity.h
    input/screen_rig.cpp
    input/screen_rig.h
    input/screen_view.cpp
    input/screen_view.h
    input/ds_follow.h
    input/touchpad_touch.cpp # AzaharFrame touchpad
    input/touchpad_touch.h
    input/types.h
    # The Qt window mirrored as the VR home panel, XR side (qt_mirror; no Qt here).
    qt_mirror/mirror_panel.cpp
    qt_mirror/mirror_panel.h
    # The headset keyboard under the home panel (keyboard; no Qt here).
    keyboard/art.cpp
    keyboard/art.h
    keyboard/keyboard.h
    keyboard/keyboard_panel.cpp
    keyboard/keyboard_panel.h
    keyboard/layout.cpp
    keyboard/layout.h
    keyboard/stb_truetype.h # its implementation is built into frame_xr_ui (AzaharFrame tabmenu)
    # AzaharFrame vrvis: controls help, stats, beams, controller models (vis; no Qt here).
    menu_panel.cpp # AzaharFrame tabmenu
    menu_panel.h
    per_game.cpp # AzaharFrame useglobal
    per_game.h
    per_game_keys.h # AzaharFrame fixa
    render_margin.cpp # AzaharFrame fovaxis
    render_margin.h
    vis/async_overlay.cpp
    vis/async_overlay.h
    vis/autosave_label.cpp # AzaharFrame autosave
    vis/autosave_label.h
    auto_shape.cpp # AzaharFrame fixes7
    auto_shape.h
    vis/shader_badge.cpp # AzaharFrame shaderbadge
    vis/shader_badge.h
    vis/beam.cpp
    vis/beam.h
    vis/controller_diagram.cpp
    vis/controller_diagram.h
    vis/scheme_models.cpp # AzaharVR pcdiag
    vis/controls_picture.cpp # AzaharVR ctlpng
    vis/controls_picture.h
    vis/controller_models.cpp
    vis/controller_models.h
    vis/help_content.cpp
    vis/help_content.h
    vis/help_layout.cpp
    vis/help_layout.h
    vis/model_file.cpp
    vis/model_file.h
    vis/model_plane.h # AzaharFrame ctrlfront
    vis/model_shaders.h
    vis/weapon_fit.cpp # AzaharFrame kiuguns
    vis/weapon_fit.h
    vis/pit_hand.cpp # AzaharFrame kiuhand
    vis/pit_hand.h
    vis/pit_hand_shader.h
    vis/pit_model.cpp # AzaharFrame kiuhand
    vis/pit_model.h
    vis/hand_import.cpp # AzaharFrame kiuhand
    vis/hand_import.h
    vis/pit_hand_data.inc
    vis/pit_arm.cpp # AzaharFrame kiuhand: the drawn arm (tools/kiu_hand/make_arm.py)
    vis/pit_arm.h
    vis/pit_arm_data.inc
    vis/muzzle_flash.cpp # AzaharFrame kiuflash
    vis/muzzle_flash.h
    vis/projectile.cpp # AzaharFrame kiuflash
    vis/projectile.h
    vis/see_through.cpp # AzaharFrame kiuopacity
    vis/see_through.h
    vis/panel_art.cpp
    vis/panel_art.h
    vis/panels.cpp
    vis/panels.h
    vis/panel_hold.h # AzaharFrame kiu140
    vis/stats_place.cpp # AzaharFrame statspos
    vis/stats_place.h
    vis/stats_rows.cpp # AzaharVR statsorder
    vis/stats_rows.h
    vis/power_menu.cpp # AzaharFrame kiupowers
    vis/power_menu.h
    vis/wrist_screen.cpp # AzaharFrame kiuwrist
    vis/wrist_screen.h
    vis/menu_diagram.cpp # AzaharFrame tabmenu
    vis/menu_diagram.h # AzaharFrame tabmenu
    vis/visuals.cpp
    vis/visuals.h
    vis/layer_plan.h # AzaharFrame vis
    vis/proj_path.h # AzaharFrame projdef
    vis/proj_screen.h # AzaharFrame projscreen
    vis/proj_screen_layer.h
    vis/diorama_draw.h
    vis/diorama_renderer.cpp
    vis/diorama_renderer.h
    vis/frame_gen_logic.h
    vis/frame_gen_place.h
    vis/frame_gen.cpp
    vis/frame_gen.h
    vis/lsfg/lsfg.h
    vis/lsfg/lsfg_dll.c
    vis/lsfg/lsfg_dxbc.c
    vis/lsfg/lsfg_dxbc.h
    vis/lsfg/lsfg_chain.c
    vis/lsfg_import.cpp
)
# AzaharFrame tabmenu: the in-game menu (Material 3 on the UI canvas).
add_subdirectory(menu)

create_target_directory_groups(frame_xr)

# The in-VR application picker and its UI canvas (picker).
add_subdirectory(picker)

# Release packages (steam-frame/build.sh) must not carry this machine's checkout path:
# drop the picker's development fallback to <checkout>/steam-frame/art.
option(AZAHARFRAME_RELEASE "Build for a release package" OFF)
if (AZAHARFRAME_RELEASE AND TARGET frame_xr_picker)
    get_target_property(picker_defs frame_xr_picker COMPILE_DEFINITIONS)
    if (picker_defs)
        list(FILTER picker_defs EXCLUDE REGEX "^AZAHARFRAME_SOURCE_ART=")
        set_target_properties(frame_xr_picker PROPERTIES COMPILE_DEFINITIONS "${picker_defs}")
    endif()
endif()

target_include_directories(frame_xr PUBLIC ${PROJECT_SOURCE_DIR}/third_party/openxr/include)
target_link_libraries(frame_xr PUBLIC citra_common citra_core video_core input_common vulkan-headers vma)
target_link_libraries(frame_xr PRIVATE frame_xr_picker ${CMAKE_DL_LIBS} Threads::Threads)
target_link_libraries(frame_xr PUBLIC frame_xr_menu) # AzaharFrame tabmenu
target_link_libraries(frame_xr PRIVATE lodepng) # AzaharFrame kiuhand: hand_import.cpp unpacks and decodes with it

# AzaharFrame kiuhand: the drawn arm's images
include(${PROJECT_SOURCE_DIR}/CMakeModules/EmbedBytes.cmake)
embed_bytes(frame_xr pit_arm_images.inc
    kPitArmColourPng ${PROJECT_SOURCE_DIR}/src/frame_xr/vis/pit_arm_colour.png
    kPitArmSurfacePng ${PROJECT_SOURCE_DIR}/src/frame_xr/vis/pit_arm_surface.png)
# AzaharVR ctlpng: the README's Controls pictures, for headsets with no models to draw from
if (AZAHARVR_PC OR AZAHARVR_QUEST)
    embed_bytes(frame_xr controls_pictures.inc
        kControlsQuestPng ${PROJECT_SOURCE_DIR}/docs/images/controls-quest.png
        kControlsXrElitePng ${PROJECT_SOURCE_DIR}/docs/images/controls-xr-elite.png)
endif()
# AzaharFrame menuux: Edit Controls' click plays through SDL's audio (ui_sound.cpp).
if (ENABLE_SDL2)
    target_link_libraries(frame_xr PRIVATE SDL2::SDL2)
    target_compile_definitions(frame_xr PRIVATE HAVE_SDL2)
endif()

# AzaharFrame kbd: the game's keyboard (the 3DS software keyboard applet) in VR.
target_sources(frame_xr PRIVATE
    swkbd.h
    swkbd_config.cpp
    swkbd_config.h
    swkbd_panel.cpp
    swkbd_panel.h
)

# AzaharFrame tabmenu: renders the menu's tabs to PNG files without a headset. Built only when
# asked for (ninja frame_xr_menu_dump), never part of a release.
# The diagram's sources are compiled in (as the unit tests do), so it needs no core libraries.
add_executable(frame_xr_menu_dump EXCLUDE_FROM_ALL
    menu/menu_dump.cpp
    menu/texparts_dump.cpp # AzaharFrame texparts: the Customize screens, dump only
    menu/texparts_dump.h
    vis/controller_diagram.cpp
    vis/help_content.cpp
    vis/help_layout.cpp
    vis/menu_diagram.cpp
    vis/model_file.cpp
    vis/scheme_models.cpp # AzaharVR: --scheme, the PC controllers' README pictures
    vis/controls_picture.cpp # AzaharVR ctlpng: --picture
    ../core/frame_controller_models.cpp
)
if (AZAHARVR_PC OR AZAHARVR_QUEST)
    embed_bytes(frame_xr_menu_dump controls_pictures.inc
        kControlsQuestPng ${PROJECT_SOURCE_DIR}/docs/images/controls-quest.png
        kControlsXrElitePng ${PROJECT_SOURCE_DIR}/docs/images/controls-xr-elite.png)
endif()
target_include_directories(frame_xr_menu_dump PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(frame_xr_menu_dump PRIVATE frame_xr_menu lodepng citra_common json-headers fmt)

# AzaharFrame kbd: renders the game's keyboard to PNG files without a headset (ninja
# frame_xr_swkbd_dump), never part of a release.
add_executable(frame_xr_swkbd_dump EXCLUDE_FROM_ALL menu/swkbd_dump.cpp)
target_include_directories(frame_xr_swkbd_dump PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(frame_xr_swkbd_dump PRIVATE frame_xr_menu lodepng)
