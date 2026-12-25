add_subdirectory(host_shaders)

add_library(video_core STATIC EXCLUDE_FROM_ALL
    custom_textures/custom_format.cpp
    custom_textures/custom_format.h
    custom_textures/custom_tex_manager.cpp
    custom_textures/custom_tex_manager.h
    custom_textures/material.cpp
    custom_textures/material.h
    custom_textures/preload_budget.h # AzaharFrame memguard
    debug_utils/debug_utils.cpp
    debug_utils/debug_utils.h
    gpu.cpp
    gpu.h
    gpu_debugger.h
    gpu_impl.h
    heuristics/pacing_policy.h # AzaharVR timing
    pica_types.h
    precompiled_headers.h
    rasterizer_accelerated.cpp
    rasterizer_accelerated.h
    vr_auto_shape.h # AzaharFrame fixes7
    vr_hud_spacing.h # AzaharFrame hudmove
    vr_view_matrix.h # AzaharFrame
    kiu_clear.h # AzaharFrame kiuhs3
    draw_savings.h # AzaharVR
    gpu_merge.h # AzaharFrame gpumerge
    surface_sync.h # AzaharFrame eyeshaders
    kiu_sky.h # AzaharVR
    gpu_pass_stats.cpp # AzaharFrame gpupasses
    gpu_pass_stats.h
    kiu_hud.h # AzaharFrame kiu140
    kiu_powers.h # AzaharFrame kiupowers
    kiu_hud_fade.h # AzaharFrame kiuhs3a
    vr_see_through.h # AzaharVR passthrough
    kiu_talk.h # AzaharFrame kiutalk
    kiu_hud2.h # AzaharFrame kiuhud2
    kiu_sheets.h # AzaharFrame kiu140
    scope_mask.h # AzaharVR
    kiu_view_tap.h # AzaharFrame kiuvr
    load_hold.h # AzaharVR
    vr_dynamic_resolution.h # AzaharFrame menuux
    vr_cache_save.h # AzaharFrame flash3
    rasterizer_interface.h
    renderer_base.cpp
    renderer_base.h
    pica/dirty_regs.h
    pica/geometry_pipeline.cpp
    pica/geometry_pipeline.h
    pica/pica_core.cpp
    pica/pica_core.h
    pica/output_vertex.cpp
    pica/output_vertex.h
    pica/primitive_assembly.cpp
    pica/primitive_assembly.h
    pica/regs_external.h
    pica/regs_framebuffer.h
    pica/regs_internal.cpp
    pica/regs_internal.h
    pica/regs_lcd.h
    pica/regs_lighting.h
    pica/regs_pipeline.h
    pica/regs_rasterizer.h
    pica/regs_shader.h
    pica/regs_texturing.h
    pica/shader_setup.cpp
    pica/shader_setup.h
    pica/shader_unit.cpp
    pica/shader_unit.h
    pica/packed_attribute.h
    pica/vertex_loader.cpp
    pica/vertex_loader.h
    rasterizer_cache/framebuffer_base.h
    rasterizer_cache/pixel_format.cpp
    rasterizer_cache/pixel_format.h
    rasterizer_cache/rasterizer_cache.cpp
    rasterizer_cache/rasterizer_cache.h
    rasterizer_cache/rasterizer_cache_base.h
    rasterizer_cache/sampler_params.h
    rasterizer_cache/slot_id.h
    rasterizer_cache/spent_fills.h
    rasterizer_cache/surface_base.cpp
    rasterizer_cache/surface_base.h
    rasterizer_cache/surface_params.cpp
    rasterizer_cache/surface_params.h
    rasterizer_cache/texture_codec.h
    rasterizer_cache/texture_cube.h
    rasterizer_cache/utils.cpp
    rasterizer_cache/utils.h
    # Needed as a fallback regardless of enabled renderers.
    renderer_software/sw_blitter.cpp
    renderer_software/sw_blitter.h
    right_eye_disabler.cpp
    right_eye_disabler.h
    shader/debug_data.h
    shader/generator/glsl_fs_shader_gen.cpp
    shader/generator/glsl_fs_shader_gen.h
    shader/generator/glsl_shader_decompiler.cpp
    shader/generator/glsl_shader_decompiler.h
    shader/generator/glsl_shader_gen.cpp
    shader/generator/glsl_shader_gen.h
    shader/generator/pica_fs_config.cpp
    shader/generator/pica_fs_config.h
    shader/generator/profile.h
    shader/generator/shader_gen.cpp
    shader/generator/shader_gen.h
    shader/generator/shader_uniforms.cpp
    shader/generator/shader_uniforms.h
    shader/shader.cpp
    shader/shader.h
    shader/shader_interpreter.cpp
    shader/shader_interpreter.h
    shader/shader_jit.cpp
    shader/shader_jit.h
    shader/shader_jit_a64_compiler.cpp
    shader/shader_jit_a64_compiler.h
    shader/shader_jit_x64_compiler.cpp
    shader/shader_jit_x64_compiler.h
    texture/etc1.cpp
    texture/etc1.h
    texture/texture_decode.cpp
    texture/texture_decode.h
    utils.h
    vr_depth_shift.h
    vr_sky_draw.h # Next-gen 3D
    video_core.cpp
    video_core.h
)

if (ENABLE_SOFTWARE_RENDERER)
    target_sources(video_core PRIVATE
        renderer_software/renderer_software.cpp
        renderer_software/renderer_software.h
        renderer_software/sw_clipper.cpp
        renderer_software/sw_clipper.h
        renderer_software/sw_framebuffer.cpp
        renderer_software/sw_framebuffer.h
        renderer_software/sw_lighting.cpp
        renderer_software/sw_lighting.h
        renderer_software/sw_proctex.cpp
        renderer_software/sw_proctex.h
        renderer_software/sw_rasterizer.cpp
        renderer_software/sw_rasterizer.h
        renderer_software/sw_texturing.cpp
        renderer_software/sw_texturing.h
    )
endif()
if (ENABLE_OPENGL)
    target_sources(video_core PRIVATE
        renderer_opengl/frame_dumper_opengl.cpp
        renderer_opengl/frame_dumper_opengl.h
        renderer_opengl/gl_blit_helper.cpp
        renderer_opengl/gl_blit_helper.h
        renderer_opengl/gl_driver.cpp
        renderer_opengl/gl_driver.h
        renderer_opengl/gl_rasterizer.cpp
        renderer_opengl/gl_rasterizer.h
        renderer_opengl/gl_rasterizer_cache.cpp
        renderer_opengl/gl_resource_manager.cpp
        renderer_opengl/gl_resource_manager.h
        renderer_opengl/gl_shader_disk_cache.cpp
        renderer_opengl/gl_shader_disk_cache.h
        renderer_opengl/gl_shader_manager.cpp
        renderer_opengl/gl_shader_manager.h
        renderer_opengl/gl_shader_util.cpp
        renderer_opengl/gl_shader_util.h
        renderer_opengl/gl_state.cpp
        renderer_opengl/gl_state.h
        renderer_opengl/gl_stream_buffer.cpp
        renderer_opengl/gl_stream_buffer.h
        renderer_opengl/gl_texture_mailbox.cpp
        renderer_opengl/gl_texture_mailbox.h
        renderer_opengl/gl_texture_runtime.cpp
        renderer_opengl/gl_texture_runtime.h
        renderer_opengl/gl_vars.cpp
        renderer_opengl/gl_vars.h
        renderer_opengl/pica_to_gl.h
        renderer_opengl/post_processing_opengl.cpp
        renderer_opengl/post_processing_opengl.h
        renderer_opengl/renderer_opengl.cpp
        renderer_opengl/renderer_opengl.h
    )
    target_link_libraries(video_core PRIVATE glad)
endif()
if (ENABLE_VULKAN)
    target_sources(video_core PRIVATE
        renderer_vulkan/pica_to_vk.h
        renderer_vulkan/renderer_vulkan.cpp
        renderer_vulkan/renderer_vulkan.h
        renderer_vulkan/vk_blit_helper.cpp
        renderer_vulkan/vk_blit_helper.h
        renderer_vulkan/vk_common.cpp
        renderer_vulkan/vk_common.h
        renderer_vulkan/vk_descriptor_update_queue.cpp
        renderer_vulkan/vk_descriptor_update_queue.h
        renderer_vulkan/vk_graphics_pipeline.cpp
        renderer_vulkan/vk_graphics_pipeline.h
        renderer_vulkan/vk_master_semaphore.cpp
        renderer_vulkan/vk_master_semaphore.h
        renderer_vulkan/vk_memory_util.cpp
        renderer_vulkan/vk_memory_util.h
        renderer_vulkan/vk_rasterizer.cpp
        renderer_vulkan/vk_rasterizer.h
        renderer_vulkan/vk_rasterizer_cache.cpp
        renderer_vulkan/vk_scheduler.cpp
        renderer_vulkan/vk_scheduler.h
        renderer_vulkan/vk_gpu_busy.cpp # AzaharFrame projdef
        renderer_vulkan/vk_gpu_busy.h
        renderer_vulkan/vk_gpu_passes.cpp # AzaharFrame gpupasses
        renderer_vulkan/vk_gpu_passes.h
        renderer_vulkan/vk_resource_pool.cpp
        renderer_vulkan/vk_resource_pool.h
        renderer_vulkan/vk_instance.cpp
        renderer_vulkan/vk_instance.h
        renderer_vulkan/vk_pipeline_cache.cpp
        renderer_vulkan/vk_pipeline_cache.h
        $<$<NOT:$<BOOL:${ENABLE_LIBRETRO}>>:renderer_vulkan/vk_platform.cpp>
        renderer_vulkan/vk_platform.h
        $<$<NOT:$<BOOL:${ENABLE_LIBRETRO}>>:renderer_vulkan/vk_present_window.cpp>
        $<$<NOT:$<BOOL:${ENABLE_LIBRETRO}>>:renderer_vulkan/vk_present_window.h>
        renderer_vulkan/vk_render_manager.cpp
        renderer_vulkan/vk_render_manager.h
        renderer_vulkan/vk_shader_disk_cache.cpp
        renderer_vulkan/vk_shader_disk_cache.h
        renderer_vulkan/vk_shader_util.cpp
        renderer_vulkan/vk_shader_util.h
        renderer_vulkan/vk_stream_buffer.cpp
        renderer_vulkan/vk_stream_buffer.h
        $<$<NOT:$<BOOL:${ENABLE_LIBRETRO}>>:renderer_vulkan/vk_swapchain.cpp>
        $<$<NOT:$<BOOL:${ENABLE_LIBRETRO}>>:renderer_vulkan/vk_swapchain.h>
        renderer_vulkan/vk_texture_runtime.cpp
        renderer_vulkan/vk_texture_runtime.h
        renderer_vulkan/vk_post_process.cpp
        renderer_vulkan/vk_post_process.h
        # AzaharFrame: XR output (no OpenXR here; frame_xr implements the sink)
        $<$<BOOL:${ENABLE_ALT_CORES}>:renderer_vulkan/alt_picture_filter.cpp>
        $<$<BOOL:${ENABLE_ALT_CORES}>:renderer_vulkan/alt_picture_filter.h>
        $<$<BOOL:${ENABLE_ALT_CORES}>:renderer_vulkan/alt_pipeline.cpp>
        $<$<BOOL:${ENABLE_ALT_CORES}>:renderer_vulkan/alt_pipeline.h>
        $<$<BOOL:${ENABLE_ALT_CORES}>:renderer_vulkan/alt_graphics.h>
        $<$<BOOL:${ENABLE_ALT_CORES}>:renderer_vulkan/alt_present.h>
        $<$<BOOL:${ENABLE_ALT_CORES}>:renderer_vulkan/alt_window_target.cpp>
        $<$<BOOL:${ENABLE_ALT_CORES}>:renderer_vulkan/alt_window_target.h>
        $<$<BOOL:${ENABLE_ALT_CORES}>:renderer_vulkan/alt_xr_renderer.cpp>
        $<$<BOOL:${ENABLE_ALT_CORES}>:renderer_vulkan/alt_xr_renderer.h>
        $<$<NOT:$<BOOL:${ENABLE_LIBRETRO}>>:renderer_vulkan/renderer_vulkan_xr.cpp>
        $<$<NOT:$<BOOL:${ENABLE_LIBRETRO}>>:renderer_vulkan/renderer_vulkan_kiu_talk.cpp> # AzaharFrame kiutalk
        $<$<NOT:$<BOOL:${ENABLE_LIBRETRO}>>:renderer_vulkan/renderer_vulkan_kiu_hud2.cpp> # AzaharFrame kiuhud2
        renderer_vulkan/vk_kiu_hud_fade.cpp
        renderer_vulkan/vk_kiu_sky.cpp
        renderer_vulkan/vk_depth_shift.cpp # Next-gen 3D: Depth Shift
        renderer_vulkan/vk_depth_shift.h
        renderer_vulkan/vk_true_stereo.cpp # Next-gen 3D: True 3D
        renderer_vulkan/vk_true_stereo.h
        renderer_vulkan/vk_sky_mask.cpp # AzaharVR passthrough
        renderer_vulkan/vk_sky_mask.h
        renderer_vulkan/vk_kiu_hud_fade.h
        renderer_vulkan/vk_kiu_sky.h
        renderer_vulkan/vk_kiu_talk.cpp
        renderer_vulkan/vk_kiu_talk.h
        renderer_vulkan/vk_kiu_hud2.cpp # AzaharFrame kiuhud2
        renderer_vulkan/vk_kiu_hud2.h
        $<$<NOT:$<BOOL:${ENABLE_LIBRETRO}>>:renderer_vulkan/vk_xr_target.cpp>
        $<$<NOT:$<BOOL:${ENABLE_LIBRETRO}>>:renderer_vulkan/vk_xr_target.h>
        $<$<NOT:$<BOOL:${ENABLE_LIBRETRO}>>:renderer_vulkan/vk_xr_handoff.h> # AzaharFrame handoff
        vulkan_hooks.h
        xr_content_pose.h
        xr_layer_limit.h # AzaharVR xrlimit
        xr_screen_cover.h
        shader/generator/spv_fs_shader_gen.cpp
        shader/generator/spv_fs_shader_gen.h
    )
    target_link_libraries(video_core PRIVATE vulkan-headers vma sirit SPIRV glslang)
endif()

if(ENABLE_SDL2)
    target_link_libraries(video_core PRIVATE SDL2::SDL2)
endif()

add_dependencies(video_core host_shaders)
target_include_directories(video_core PRIVATE ${HOST_SHADERS_INCLUDE})

create_target_directory_groups(video_core)

target_link_libraries(video_core PUBLIC citra_common citra_core)
target_link_libraries(video_core PRIVATE Boost::serialization dds-ktx json-headers nihstro-headers tsl::robin_map)
if (AZAHARVR_PC) # AzaharVR: ASTC packs decoded for GPUs that cannot sample them (material.cpp)
    target_link_libraries(video_core PRIVATE astcenc)
endif()

if ("x86_64" IN_LIST ARCHITECTURE)
    target_link_libraries(video_core PUBLIC xbyak)
endif()

if ("arm64" IN_LIST ARCHITECTURE)
    target_link_libraries(video_core PUBLIC oaknut)
endif()

if (CITRA_USE_PRECOMPILED_HEADERS)
    target_precompile_headers(video_core PRIVATE precompiled_headers.h)
endif()
