# Unit tests for the in-VR picker (frame_xr/picker, frame_xr/ui). Pulled in by
# frame_xr/picker/CMakeLists.txt when ENABLE_TESTS is on. No emulator core needed.
add_executable(frame_xr_picker_tests
    picker_library.cpp
    picker_layout.cpp
    tab_menu.cpp # AzaharFrame tabmenu
    mods_rows.cpp # AzaharFrame fixes7
    remap.cpp # AzaharFrame remap
    pad_editor.cpp # AzaharFrame qtfit
    cheat_entry.cpp # AzaharFrame ui2
    list_scroll.cpp # AzaharFrame scroll
    utf8_text.cpp # AzaharFrame utf8
    homebrew_uninstall.cpp # AzaharFrame emhb
    angels_aim_menu.cpp # AzaharFrame kiufix
    angels_aim_page.cpp # AzaharFrame kiuaim
    pokedaisy_menu.cpp # Optional PokeDaisy 3DS mod
    verified_chip.cpp # AzaharFrame fixd
    hud_spacing_menu.cpp # AzaharFrame hudmove
    core_rows.cpp # AzaharVR: each console's rows
    graphics_pages.cpp # AzaharVR: the Graphics section's pages
    games_tab.cpp # AzaharVR: the Games tab
    passthrough_menu.cpp # AzaharVR passthrough
    sm3dl_menu.cpp # AzaharVR sm3dl: the built-in fixes' Cheats rows
    ../../frame_xr/sm3dl_fixes.cpp
    dq8_menu.cpp # AzaharVR dq8: Culling Follows Head's Cheats row
    ../../frame_xr/dq8_fixes.cpp
    ../../frame_xr/cull_turn.cpp
    ../../frame_xr/vis/stats_rows.cpp # AzaharVR statsorder: the stats panel names choices as the menu
)
target_link_libraries(frame_xr_picker_tests PRIVATE frame_xr_picker_core frame_xr_menu catch2)
target_link_libraries(frame_xr_picker_tests PRIVATE fmt) # AzaharVR statsorder: stats_rows.cpp
add_test(NAME frame_xr_picker_tests COMMAND frame_xr_picker_tests)
