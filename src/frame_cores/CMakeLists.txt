# AzaharVR: the cores' headers are GNU C, so this directory's compiler on Windows is clang-cl
if (COMMAND alt_cores_compiler)
    alt_cores_compiler()
endif()

add_library(frame_cores STATIC EXCLUDE_FROM_ALL
    alt_core_host.cpp
    alt_core_host.h
    audio_resampler.cpp
    audio_resampler.h
    cheat_db.cpp
    cheat_db.h
    cheat_merge.h
    cheat_store.h
    core_backend.h
    ds_gl/ds_gl.h
    ds_gl/ds_gl_decl.h
    ds_gl/ds_gl_sprites.cpp
    ds_gl/ds_gl_sprites.h
    ds_gl/ds_gl_state.h
    ds_gl/ds_gl_vk.cpp
    ds_gl/ds_gl_vk.h
    ds_gl/nds_gl_captures.h
    driver_runner.cpp
    auto_fire.h
    driver_runner.h
    frame_driver.cpp
    frame_driver.h
    gb_core.cpp
    gb_core.h
    gb_eyes.cpp
    gb_eyes.h
    gba_core.cpp
    gba_core.h
    gba_eyes.cpp
    gba_eyes.h
    melonds_platform.cpp
    nds_core.cpp
    nds_core.h
    nds_depth.h
    nds_gl_edge.h
    nds_gl_renderer.cpp
    nds_gl_seal.cpp
    nds_gl_seal.h
    nds_gl_stereo.cpp
    nds_gl_stereo.h
    nds_resolution.cpp
    nds_resolution.h
    nds_stereo_3d.cpp
    nds_stereo_3d.h
    nds_stereo_renderer.cpp
    nds_stereo_renderer.h
    microphone.cpp
    microphone.h
    profile_input.cpp
    profile_input.h
    rom_info.cpp
    rom_info.h
    second_screen.cpp
    second_screen.h
    ds_mods.cpp
    ds_mods.h
    widescreen.cpp
    widescreen.h
    widescreen_index.cpp
)

create_target_directory_groups(frame_cores)

target_include_directories(frame_cores SYSTEM PRIVATE
    ${CMAKE_SOURCE_DIR}/externals/melonDS/src
    ${CMAKE_SOURCE_DIR}/externals/gba-ds/src
    ${GBADS_MGBA_INCLUDE_DIR} # externals/gbads_cmake: mGBA with gba-ds's patches
)

target_link_libraries(frame_cores
    PUBLIC
        citra_common
        citra_core
        audio_core
        video_core
    PRIVATE
        json-headers
        melonds_hires
        melonds_core
        vulkan-headers # the presenter's: one dispatcher, one layout
        glslang
        SPIRV
        gbads_core
        mgba
        Threads::Threads
)

# PokeDaisy's driver, where its sources are there (externals/pokedaisy_cmake)
if (TARGET pokedaisy)
    target_sources(frame_cores PRIVATE pokedaisy_driver.cpp pokedaisy_driver.h)
    target_link_libraries(frame_cores PRIVATE pokedaisy)
    target_compile_definitions(frame_cores PUBLIC HAVE_POKEDAISY) # frame_driver.h's declarations
endif()

# PokeDaisy's DS companion, read only (externals/pokedaisy_cmake's pokedaisy_nds)
if (TARGET pokedaisy_nds)
    target_sources(frame_cores PRIVATE pokedaisy_nds.cpp pokedaisy_nds.h)
    target_link_libraries(frame_cores PRIVATE pokedaisy_nds)
    target_compile_definitions(frame_cores PUBLIC HAVE_POKEDAISY_DS) # pokedaisy_nds.h
endif()

if (USE_SYSTEM_FAAD)
    target_link_libraries(frame_cores PRIVATE faad)
else()
    target_link_libraries(frame_cores PRIVATE faad2)
endif()

# gba-ds's game.c, see externals/gbads_cmake
if (TARGET gbads_game)
    target_sources(frame_cores PRIVATE
        gbads_driver.cpp
        gbads_driver.h
    )
    target_link_libraries(frame_cores PRIVATE gbads_game)
    target_compile_definitions(frame_cores PUBLIC HAVE_GBADS_GAME)
endif()
