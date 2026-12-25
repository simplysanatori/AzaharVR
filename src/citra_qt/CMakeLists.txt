set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} ${PROJECT_SOURCE_DIR}/CMakeModules)
if (POLICY CMP0071)
    cmake_policy(SET CMP0071 NEW)
endif()

add_library(citra_qt STATIC EXCLUDE_FROM_ALL
    aboutdialog.cpp
    aboutdialog.h
    aboutdialog.ui
    applets/mii_selector.cpp
    applets/mii_selector.h
    applets/swkbd.cpp
    applets/swkbd.h
    bootmanager.cpp
    bootmanager.h
    compatibility_list.cpp
    compatibility_list.h
    camera/camera_util.cpp
    camera/camera_util.h
    camera/still_image_camera.cpp
    camera/still_image_camera.h
    camera/qt_camera_base.cpp
    camera/qt_camera_base.h
    citra_qt.cpp
    citra_qt.h
    configuration/config.cpp
    configuration/config.h
    configuration/configure.ui
    configuration/configuration_shared.cpp
    configuration/configuration_shared.h
    configuration/configure_audio.cpp
    configuration/configure_audio.h
    configuration/configure_audio.ui
    configuration/configure_camera.cpp
    configuration/configure_camera.h
    configuration/configure_camera.ui
    configuration/configure_debug.cpp
    configuration/configure_debug.h
    configuration/configure_debug.ui
    configuration/configure_enhancements.cpp
    configuration/configure_enhancements.h
    configuration/configure_enhancements.ui
    configuration/configure_frame_vr.cpp # AzaharFrame
    configuration/configure_frame_vr.h
    configuration/configure_layout.cpp
    configuration/configure_layout.h
    configuration/configure_layout.ui
    configuration/configure_layout_cycle.cpp
    configuration/configure_layout_cycle.h
    configuration/configure_layout_cycle.ui
    configuration/configure_dialog.cpp
    configuration/configure_dialog.h
    configuration/frame_fit.h # AzaharFrame qtfit
    configuration/configure_general.cpp
    configuration/configure_general.h
    configuration/configure_general.ui
    configuration/configure_graphics.cpp
    configuration/configure_graphics.h
    configuration/configure_graphics.ui
    configuration/configure_hotkeys.cpp
    configuration/configure_hotkeys.h
    configuration/configure_hotkeys.ui
    configuration/configure_hotkeys_controller.cpp
    configuration/configure_hotkeys_controller.h
    configuration/configure_hotkeys_controller.ui
    configuration/configure_input.cpp
    configuration/configure_input.h
    configuration/configure_input.ui
    configuration/configure_motion_touch.cpp
    configuration/configure_motion_touch.h
    configuration/configure_motion_touch.ui
    configuration/configure_per_game.cpp
    configuration/configure_per_game.h
    configuration/configure_per_game.ui
    configuration/configure_storage.cpp
    configuration/configure_storage.h
    configuration/configure_storage.ui
    configuration/configure_system.cpp
    configuration/configure_system.h
    configuration/configure_system.ui
    configuration/configure_touch_from_button.cpp
    configuration/configure_touch_from_button.h
    configuration/configure_touch_from_button.ui
    configuration/configure_touch_widget.h
    configuration/configure_ui.cpp
    configuration/configure_ui.h
    configuration/configure_ui.ui
    configuration/configure_network.cpp
    configuration/configure_network.h
    configuration/configure_network.ui
    configuration/configure_cheats.cpp
    configuration/configure_cheats.h
    configuration/configure_cheats.ui
    debugger/console.h
    debugger/console.cpp
    debugger/graphics/graphics.cpp
    debugger/graphics/graphics.h
    debugger/graphics/graphics_breakpoint_observer.cpp
    debugger/graphics/graphics_breakpoint_observer.h
    debugger/graphics/graphics_breakpoints.cpp
    debugger/graphics/graphics_breakpoints.h
    debugger/graphics/graphics_breakpoints_p.h
    debugger/graphics/graphics_cmdlists.cpp
    debugger/graphics/graphics_cmdlists.h
    debugger/graphics/graphics_surface.cpp
    debugger/graphics/graphics_surface.h
    debugger/graphics/graphics_tracing.cpp
    debugger/graphics/graphics_tracing.h
    debugger/graphics/graphics_vertex_shader.cpp
    debugger/graphics/graphics_vertex_shader.h
    debugger/ipc/record_dialog.cpp
    debugger/ipc/record_dialog.h
    debugger/ipc/record_dialog.ui
    debugger/ipc/recorder.cpp
    debugger/ipc/recorder.h
    debugger/ipc/recorder.ui
    debugger/lle_service_modules.cpp
    debugger/lle_service_modules.h
    debugger/profiler.cpp
    debugger/profiler.h
    debugger/registers.cpp
    debugger/registers.h
    debugger/registers.ui
    debugger/wait_tree.cpp
    debugger/wait_tree.h
    discord.h
    game_list.cpp
    game_list.h
    game_list_p.h
    game_list_worker.cpp
    game_list_worker.h
    hotkeys.cpp
    hotkeys.h
    hotkey_monitor.cpp
    hotkey_monitor.h
    loading_screen.cpp
    loading_screen.h
    loading_screen.ui
    main.ui
    movie/movie_play_dialog.cpp
    movie/movie_play_dialog.h
    movie/movie_play_dialog.ui
    movie/movie_record_dialog.cpp
    movie/movie_record_dialog.h
    movie/movie_record_dialog.ui
    multiplayer/chat_room.cpp
    multiplayer/chat_room.h
    multiplayer/chat_room.ui
    multiplayer/client_room.h
    multiplayer/client_room.cpp
    multiplayer/client_room.ui
    multiplayer/direct_connect.cpp
    multiplayer/direct_connect.h
    multiplayer/direct_connect.ui
    multiplayer/host_room.cpp
    multiplayer/host_room.h
    multiplayer/host_room.ui
    multiplayer/lobby.cpp
    multiplayer/lobby.h
    multiplayer/lobby.ui
    multiplayer/lobby_p.h
    multiplayer/message.cpp
    multiplayer/message.h
    multiplayer/moderation_dialog.cpp
    multiplayer/moderation_dialog.h
    multiplayer/moderation_dialog.ui
    multiplayer/state.cpp
    multiplayer/state.h
    multiplayer/validation.h
    notification_led.cpp
    notification_led.h
    precompiled_headers.h
    qt_image_interface.cpp
    qt_image_interface.h
    setting_qkeys.h
    uisettings.cpp
    uisettings.h
    user_data_migration.cpp
    user_data_migration.h
    util/clickable_label.cpp
    util/clickable_label.h
    util/graphics_device_info.cpp
    util/graphics_device_info.h
    util/sequence_dialog/sequence_dialog.cpp
    util/sequence_dialog/sequence_dialog.h
    util/sequence_dialog/controller_sequence_dialog.cpp
    util/sequence_dialog/controller_sequence_dialog.h
    util/spinbox.cpp
    util/spinbox.h
    util/util.cpp
    util/util.h
)

target_include_directories(citra_qt PUBLIC ${CMAKE_BINARY_DIR}/src)

if(ENABLE_FFMPEG)
    target_sources(citra_qt PRIVATE
        dumping/dumping_dialog.cpp
        dumping/dumping_dialog.h
        dumping/dumping_dialog.ui
        dumping/option_set_dialog.cpp
        dumping/option_set_dialog.h
        dumping/option_set_dialog.ui
        dumping/options_dialog.cpp
        dumping/options_dialog.h
        dumping/options_dialog.ui
    )
endif()

if (APPLE)
  target_sources(citra_qt PUBLIC
    qt_swizzle.h
    qt_swizzle.mm
    util/metal_util.h
    util/metal_util.mm
  )
endif()

file(GLOB COMPAT_LIST
     ${PROJECT_BINARY_DIR}/dist/compatibility_list/compatibility_list.qrc
     ${PROJECT_BINARY_DIR}/dist/compatibility_list/compatibility_list.json)
file(GLOB_RECURSE ICONS ${PROJECT_SOURCE_DIR}/dist/icons/*)
file(GLOB_RECURSE THEMES ${PROJECT_SOURCE_DIR}/dist/qt_themes/*)

if (ENABLE_QT_UPDATE_CHECKER)
    target_link_libraries(citra_qt PRIVATE httplib json-headers)
    target_sources(citra_qt PRIVATE update_checker.cpp update_version.cpp update_prompt.cpp)
    if (ANDROID)
        target_sources(citra_qt PRIVATE quest_update.cpp quest_update.h)
    else()
        target_sources(citra_qt PRIVATE desktop_update.cpp desktop_update.h)
    endif()
    if (NOT ENABLE_FRAME_XR) # (with it, frame_open_link is in the Frame sources below)
        target_sources(citra_qt PRIVATE frame_open_link.cpp frame_open_link.h)
    endif()
    target_compile_definitions(citra_qt PUBLIC ENABLE_QT_UPDATE_CHECKER)
endif()

if (ENABLE_QT_TRANSLATION)
    if (EXISTS "${QT_TARGET_PATH}/translations")
        set(BASE_QT_LANGUAGES "${QT_TARGET_PATH}/translations" CACHE PATH "Path to Qt base translations")
    else()
        set(BASE_QT_LANGUAGES "${QT_TARGET_PATH}/share/qt6/translations" CACHE PATH "Path to Qt base translations")
    endif()
    set(CITRA_QT_LANGUAGES "${PROJECT_SOURCE_DIR}/dist/languages" CACHE PATH "Path to Citra translations")
    option(GENERATE_QT_TRANSLATION "Generate en.ts as the translation source file" OFF)

    # Update source TS file if enabled
    if (GENERATE_QT_TRANSLATION)
        get_target_property(QT_SRCS citra_qt SOURCES)
        get_target_property(QT_INCLUDES citra_qt INCLUDE_DIRECTORIES)
        qt_add_lupdate(
            LUPDATE_TARGET citra_qt_lupdate
            SOURCES ${QT_SRCS} ${UIS}
            TS_FILES ${CITRA_QT_LANGUAGES}/en.ts
            INCLUDE_DIRECTORIES ${QT_INCLUDES}
            NO_GLOBAL_TARGET
        )
        add_custom_target(translation ALL DEPENDS citra_qt_lupdate)
    endif()

    # Find all TS files for Citra translations except en.ts
    file(GLOB_RECURSE CITRA_LANGUAGES_TS ${CITRA_QT_LANGUAGES}/*.ts)
    list(REMOVE_ITEM CITRA_LANGUAGES_TS ${CITRA_QT_LANGUAGES}/en.ts)

    # Compile Citra TS files to QM files
    qt_add_lrelease(citra_qt TS_FILES ${CITRA_LANGUAGES_TS} NO_GLOBAL_TARGET QM_FILES_OUTPUT_VARIABLE CITRA_LANGUAGES_QM)

    # Find all QM files for Qt translations
    file(GLOB_RECURSE QT_LANGUAGES_QM ${BASE_QT_LANGUAGES}/qtbase_*.qm)

    # Copy base QT QM files into build directory
    file(COPY ${QT_LANGUAGES_QM} DESTINATION ${CMAKE_CURRENT_BINARY_DIR})

    # Build a QRC file from the QM file list
    set(LANGUAGES_QRC ${CMAKE_CURRENT_BINARY_DIR}/languages.qrc)
    file(WRITE ${LANGUAGES_QRC} "<RCC><qresource prefix=\"languages\">\n")
    foreach (QM ${QT_LANGUAGES_QM} ${CITRA_LANGUAGES_QM})
        get_filename_component(QM_FILE ${QM} NAME)
        file(APPEND ${LANGUAGES_QRC} "<file>${QM_FILE}</file>\n")
    endforeach (QM)
    file(APPEND ${LANGUAGES_QRC} "</qresource></RCC>")

    # Add the QRC file to package in all QM files
    qt_add_resources(LANGUAGES ${LANGUAGES_QRC})
else()
    set(LANGUAGES)
endif()

target_sources(citra_qt
    PRIVATE
        ${COMPAT_LIST}
        ${ICONS}
        ${LANGUAGES}
        ${THEMES}
)

if (WIN32)
    target_link_libraries(citra_qt PRIVATE Qt6::EntryPointImplementation)
endif()

if(ENABLE_SDL2)
    target_link_libraries(citra_qt PRIVATE SDL2::SDL2)
    target_compile_definitions(citra_qt PRIVATE HAVE_SDL2)
endif()

create_target_directory_groups(citra_qt)

target_link_libraries(citra_qt PRIVATE audio_core citra_common citra_core input_common network video_core)
if (ENABLE_FRAME_XR) # AzaharFrame
    target_link_libraries(citra_qt PRIVATE frame_xr)
    # The Qt window mirrored as the VR home panel.
    target_sources(citra_qt PRIVATE frame_mirror.cpp frame_mirror.h)
    # AzaharFrame stall: windows kept off the screen in VR, and the modal list they leave.
    target_sources(citra_qt PRIVATE frame_offscreen.cpp frame_offscreen.h)
    # AzaharFrame flatdialog: dialogs in Flat sized for the theater screen.
    target_sources(citra_qt PRIVATE frame_flat_dialog.cpp frame_flat_dialog.h)
    # VR and flat in one run: the gamepad for flat, the mode file, the window in Game Mode.
    target_sources(citra_qt PRIVATE frame_mode.cpp frame_mode.h)
    # AzaharFrame texui: the in-game menu's Mods and Textures segments, the Qt side.
    target_sources(citra_qt PRIVATE frame_mods.cpp frame_mods.h frame_open_link.cpp frame_open_link.h)
    # AzaharFrame memguard: "Preload Custom Textures" with the memory numbers, VR and Flat.
    target_sources(citra_qt PRIVATE frame_preload_confirm.cpp frame_preload_confirm.h)
    # AzaharFrame memwarn: the memory watch's toast and its pause before the limit, VR and Flat.
    target_sources(citra_qt PRIVATE frame_memwarn.cpp frame_memwarn.h)
    # AzaharFrame ui3: Optimize for Frame on the VR menu's pack page (FrameMods' part).
    target_sources(citra_qt PRIVATE frame_mods_optimize.cpp)
    # AzaharFrame texparts: Customize Texture Pack in Flat (game list menu, Emulation menu).
    target_sources(citra_qt PRIVATE frame_texture_parts.cpp frame_texture_parts.h)
    target_sources(citra_qt PRIVATE frame_texture_layers.cpp frame_texture_layers.h) # AzaharFrame texlayers
    target_sources(citra_qt PRIVATE frame_crash_guard.cpp frame_crash_guard.h) # AzaharFrame compat
    target_sources(citra_qt PRIVATE frame_crash_dialog.cpp frame_crash_dialog.h) # AzaharFrame crashreport
    target_sources(citra_qt PRIVATE frame_open_folder.cpp frame_open_folder.h) # AzaharFrame qtfiles
    if (AZAHARFRAME_RELEASE) # AzaharFrame crashreport: no test drivers or test crash in a release
        target_compile_definitions(citra_qt PRIVATE AZAHARFRAME_RELEASE_BUILD=1)
    endif()
    # AzaharFrame cheatstab: the in-game menu's Cheats tab, the Qt side.
    target_sources(citra_qt PRIVATE frame_cheats.cpp frame_cheats.h)
    # AzaharFrame cpphelpers: the --frame-... command-line modes (no Python helpers).
    target_sources(citra_qt PRIVATE frame_tools.cpp frame_tools.h)
    # AzaharFrame emerald: the Homebrew menu and the Mods tab's Homebrew segment, the Qt side.
    target_sources(citra_qt PRIVATE frame_homebrew.cpp frame_homebrew.h frame_emerald.cpp
                                    frame_emerald.h frame_handheld_homebrew.cpp
                                    frame_handheld_homebrew.h)
    # AzaharVR dqxi: the English Dragon Quest XI package, and where the player's game files are.
    target_sources(citra_qt PRIVATE frame_dqxi.cpp frame_dqxi.h frame_game_source.cpp
                                    frame_game_source.h)
    # AzaharFrame ctgp7: the Mods tab's CTGP-7 segment, the Qt side.
    target_sources(citra_qt PRIVATE frame_ctgp7.cpp frame_ctgp7.h)
    # AzaharFrame qtfit: Configure > Controls > VR Gamepads (controller-mappings.txt)
    target_sources(citra_qt PRIVATE configuration/configure_frame_gamepads.cpp
                                    configuration/configure_frame_gamepads.h
                                    frame_pad_keyboard.cpp # AzaharFrame qtfit
                                    frame_pad_keyboard.h
                                    frame_menu_sweep.cpp # AzaharFrame qtfit
                                    frame_menu_sweep.h
                                    frame_pad_nav.cpp # AzaharFrame qtfit
                                    frame_pad_nav.h)
else() # AzaharVR: builds with ENABLE_FRAME_XR off: the Qt-only and standalone helpers that shared
       # code calls (Open Folder; the VR settings tab's Render Margin and scales)
    target_sources(citra_qt PRIVATE frame_open_folder.cpp frame_open_folder.h
                                    ../frame_xr/render_margin.cpp ../frame_xr/render_margin.h
                                    ../frame_xr/immersive_layout.cpp ../frame_xr/immersive_layout.h
                                    ../frame_xr/input/geometry.cpp ../frame_xr/input/geometry.h)
endif()
target_link_libraries(citra_qt PUBLIC Boost::boost Qt6::Widgets)
target_link_libraries(citra_qt PRIVATE nihstro-headers Qt6::Concurrent)
if (ENABLE_QT_CAMERA)
    target_sources(citra_qt PRIVATE camera/qt_multimedia_camera.cpp camera/qt_multimedia_camera.h)
    target_link_libraries(citra_qt PRIVATE Qt6::Multimedia)
    target_compile_definitions(citra_qt PRIVATE ENABLE_QT_CAMERA)
endif()
target_link_libraries(citra_qt PRIVATE ${PLATFORM_LIBRARIES} Threads::Threads)

if (MINGW)
    target_link_libraries(citra_qt PRIVATE dwmapi)
endif()

if (ENABLE_OPENGL)
    target_link_libraries(citra_qt PRIVATE glad)
endif()

if (ENABLE_VULKAN)
    target_link_libraries(citra_qt PRIVATE vulkan-headers)
endif()

if (WIN32 AND ENABLE_FRAME_XR)
    # AzaharVR: frame_offscreen.cpp uses Qt's private QPA header (qwindowsysteminterface.h)
    set(QT_NO_PRIVATE_MODULE_WARNING ON)
    find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
    target_link_libraries(citra_qt PUBLIC Qt6::GuiPrivate)
endif()

if (NOT WIN32)
    find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)
    if(Qt6_VERSION VERSION_GREATER_EQUAL "6.10.0")
        set(QT_NO_PRIVATE_MODULE_WARNING ON)
        find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
        target_link_libraries(citra_qt PUBLIC Qt6::GuiPrivate)
    else()
        target_include_directories(citra_qt PRIVATE ${Qt6Gui_PRIVATE_INCLUDE_DIRS})
    endif()
endif()

# Each console group's own settings through the real QtConfig (tests/frame_xr/console_settings.cpp).
if (ENABLE_FRAME_XR AND ENABLE_TESTS AND NOT WIN32 AND NOT ANDROID)
    add_executable(frame_qt_config_tests ../tests/frame_xr/console_settings.cpp
                                         configuration/config.cpp configuration/config.h
                                         uisettings.cpp uisettings.h
                                         # AzaharVR: the logins for covers
                                         ../tests/frame_xr/cover_logins_qt.cpp
                                         frame_cover_logins.cpp frame_cover_logins.h)
    target_link_libraries(frame_qt_config_tests PRIVATE audio_core citra_common citra_core
                          input_common network video_core frame_xr catch2 Qt6::Widgets
                          httplib Boost::boost nihstro-headers Threads::Threads ${PLATFORM_LIBRARIES})
    target_include_directories(frame_qt_config_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
    add_test(NAME frame_qt_config_tests COMMAND frame_qt_config_tests)
endif()

# AzaharFrame stall: the windows kept off the screen and Qt's modal list, on Qt's offscreen
# platform (tests/frame_xr/offscreen_modal.cpp).
if (ENABLE_FRAME_XR AND ENABLE_TESTS AND NOT WIN32 AND NOT ANDROID)
    add_executable(frame_qt_tests ../tests/frame_xr/offscreen_modal.cpp frame_offscreen.cpp
                                  ../tests/frame_xr/update_prompt.cpp update_prompt.cpp # AzaharVR updatecheck
                                  ../tests/frame_xr/open_link.cpp frame_open_link.cpp frame_open_link.h
                                  frame_offscreen.h
                                  ../tests/frame_xr/per_game_ini.cpp # AzaharFrame useglobal
                                  ../tests/frame_xr/wrist_angle_carry.cpp # AzaharFrame kiuaim
                                  configuration/frame_per_game_ini.h
                                  ../tests/frame_xr/open_folder.cpp # AzaharFrame qtfiles
                                  frame_open_folder.cpp frame_open_folder.h
                                  # AzaharFrame kiu: the VR group's Motion Controls
                                  ../tests/frame_xr/motion_controls_qt.cpp
                                  ../tests/frame_xr/configure_per_game_stub.cpp
                                  configuration/configure_frame_vr.cpp
                                  configuration/configure_frame_vr.h
                                  configuration/configuration_shared.cpp
                                  # AzaharFrame fovaxis: Render Margin per axis, May Warp
                                  ../frame_xr/render_margin.cpp
                                  ../frame_xr/immersive_layout.cpp
                                  ../frame_xr/input/geometry.cpp
                                  # AzaharFrame fixa: the in-game menu's per-game keys kept
                                  ../tests/frame_xr/per_game_keep.cpp
                                  ../tests/frame_xr/frame_fit_qt.cpp # AzaharFrame qtfit
                                  ../frame_xr/per_game.cpp ../frame_xr/per_game_keys.h
                                  ../frame_xr/presets.cpp) # a preset's registers kept
    target_link_libraries(frame_qt_tests PRIVATE citra_common catch2 Qt6::Widgets)
    target_link_libraries(frame_qt_tests PRIVATE frame_xr_menu) # AzaharFrame fixa: PerGameSetting
    if (TARGET Qt6::GuiPrivate)
        target_link_libraries(frame_qt_tests PRIVATE Qt6::GuiPrivate)
    else()
        target_include_directories(frame_qt_tests PRIVATE ${Qt6Gui_PRIVATE_INCLUDE_DIRS})
    endif()
    add_test(NAME frame_qt_tests COMMAND frame_qt_tests)
endif()

if (APPLE)
    target_link_libraries(citra_qt PRIVATE Qt6::QDarwinCameraPermissionPlugin)
elseif (UNIX AND NOT ANDROID)
    target_link_libraries(citra_qt PUBLIC Qt6::DBus gamemode)
endif()

target_compile_definitions(citra_qt PRIVATE
    # Use QStringBuilder for string concatenation to reduce
    # the overall number of temporary strings created.
    -DQT_USE_QSTRINGBUILDER

    # Disable implicit type narrowing in signal/slot connect() calls.
    -DQT_NO_NARROWING_CONVERSIONS_IN_CONNECT

    # Disable unsafe overloads of QProcess' start() function.
    -DQT_NO_PROCESS_COMBINED_ARGUMENT_START

    # Disable implicit QString->QUrl conversions to enforce use of proper resolving functions.
    -DQT_NO_URL_CAST_FROM_STRING

    # Disable implicit conversions from/to C strings
    -DQT_NO_CAST_FROM_ASCII
    -DQT_NO_CAST_TO_ASCII
)

if (ENABLE_DISCORD_RPC)
    target_sources(citra_qt PUBLIC
        discord_impl.cpp
        discord_impl.h
    )
    target_link_libraries(citra_qt PRIVATE discord-rpc)
    target_compile_definitions(citra_qt PRIVATE -DENABLE_DISCORD_RPC)
endif()

if (ENABLE_ALT_CORES)
    target_link_libraries(citra_qt PRIVATE frame_cores)
    target_sources(citra_qt PRIVATE frame_alt_window.cpp frame_alt_cheats.cpp
        frame_alt_cheats.h # lane/cheats-dl
        frame_alt_mods.cpp frame_alt_mods.h)
    if (ENABLE_FRAME_XR) # the VR menu's Games tab, the Qt side
        target_sources(citra_qt PRIVATE frame_games.cpp frame_games.h
            frame_cover_logins.cpp frame_cover_logins.h)
    endif()
endif()

if (ENABLE_WEB_SERVICE)
    target_link_libraries(citra_qt PRIVATE web_service)
endif()

if (ENABLE_FFMPEG)
    target_link_libraries(citra_qt PRIVATE ${FFMPEG_LIBRARIES})
    target_include_directories(citra_qt PRIVATE ${FFMPEG_INCLUDE_DIRS})
endif()


if (CITRA_USE_PRECOMPILED_HEADERS)
    target_precompile_headers(citra_qt PRIVATE precompiled_headers.h)
endif()

if (ANDROID AND AZAHARVR_QUEST)
    add_library(azahar_quest SHARED quest_android_main.cpp)
    target_link_libraries(azahar_quest PRIVATE
        $<LINK_LIBRARY:WHOLE_ARCHIVE,citra_qt>
        citra_common
        android
        log
    )
    target_include_directories(azahar_quest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
endif()
