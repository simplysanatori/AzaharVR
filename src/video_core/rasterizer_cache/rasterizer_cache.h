// Copyright 2015-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#pragma once

#include <chrono> // AzaharFrame
#include <type_traits>
#include <boost/container/small_vector.hpp>
#include <boost/range/iterator_range.hpp>
#include "common/alignment.h"
#include "common/debug_stall.h" // AzaharFrame
#include "common/logging/log.h"
#include "common/microprofile.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "common/stall_telemetry.h" // AzaharFrame
#include "core/memory.h"
#include "video_core/custom_textures/custom_tex_manager.h"
#include "video_core/gpu_pass_stats.h" // AzaharFrame gpumerge
#include "video_core/pica/regs_external.h"
#include "video_core/pica/regs_internal.h"
#include "video_core/vr_depth_shift.h" // Next-gen 3D: g_top_mono
#include "video_core/rasterizer_cache/rasterizer_cache_base.h"
#include "video_core/rasterizer_cache/surface_base.h"
#include "video_core/rasterizer_cache/spent_fills.h"
#include "video_core/renderer_base.h"
#include "video_core/texture/texture_decode.h"
#include "video_core/vr_see_through.h" // AzaharVR passthrough

namespace VideoCore {

MICROPROFILE_DECLARE(RasterizerCache_CopySurface);
MICROPROFILE_DECLARE(RasterizerCache_UploadSurface);
MICROPROFILE_DECLARE(RasterizerCache_DownloadSurface);
MICROPROFILE_DECLARE(RasterizerCache_Invalidation);

constexpr auto RangeFromInterval(const auto& map, const auto& interval) {
    return boost::make_iterator_range(map.equal_range(interval));
}

template <class T>
RasterizerCache<T>::RasterizerCache(Memory::MemorySystem& memory_,
                                    CustomTexManager& custom_tex_manager_, Runtime& runtime_,
                                    Pica::RegsInternal& regs_, RendererBase& renderer_)
    : memory{memory_}, custom_tex_manager{custom_tex_manager_}, runtime{runtime_}, regs{regs_},
      renderer{renderer_}, resolution_scale_factor{renderer.GetResolutionScaleFactor()},
      sample_count{renderer.GetSampleCount()}, filter{Settings::values.texture_filter.GetValue()},
      dump_textures{Settings::values.dump_textures.GetValue()},
      use_custom_textures{Settings::values.custom_textures.GetValue()} {
    using TextureConfig = Pica::TexturingRegs::TextureConfig;

    // Create null handles for all cached resources
    void(slot_surfaces.insert(runtime, SurfaceParams{
                                           .width = 1,
                                           .height = 1,
                                           .stride = 1,
                                           .texture_type = VideoCore::TextureType::Texture2D,
                                           .pixel_format = VideoCore::PixelFormat::RGBA8,
                                           .type = VideoCore::SurfaceType::Color,
                                       }));
    void(slot_surfaces.insert(runtime, SurfaceParams{
                                           .width = 1,
                                           .height = 1,
                                           .stride = 1,
                                           .texture_type = TextureType::CubeMap,
                                           .pixel_format = PixelFormat::RGBA8,
                                           .type = SurfaceType::Color,
                                       }));
    void(slot_samplers.insert(runtime, SamplerParams{
                                           .mag_filter = TextureConfig::TextureFilter::Linear,
                                           .min_filter = TextureConfig::TextureFilter::Linear,
                                           .mip_filter = TextureConfig::TextureFilter::Linear,
                                           .wrap_s = TextureConfig::WrapMode::ClampToBorder,
                                           .wrap_t = TextureConfig::WrapMode::ClampToBorder,
                                       }));

    auto& null_surface = slot_surfaces[NULL_SURFACE_ID];
    runtime.ClearTexture(null_surface, {
                                           .texture_level = 0,
                                           .texture_layer = 0,
                                           .texture_rect = null_surface.GetScaledRect(),
                                           .value =
                                               {
                                                   .color = {0.f, 0.f, 0.f, 0.f},
                                               },
                                       });

    auto& null_surface_cube = slot_surfaces[NULL_SURFACE_CUBE_ID];
    // Clear all cubemap faces
    for (u32 cube_layer_index = 0; cube_layer_index < 6; ++cube_layer_index) {
        runtime.ClearTexture(null_surface_cube,
                             {
                                 .texture_level = 0,
                                 .texture_layer = cube_layer_index,
                                 .texture_rect = null_surface_cube.GetScaledRect(),
                                 .value =
                                     {
                                         .color = {0.f, 0.f, 0.f, 0.f},
                                     },
                             });
    }
}

template <class T>
RasterizerCache<T>::~RasterizerCache() {
    ClearAll(false);
}

template <class T>
void RasterizerCache<T>::TickFrame() {
    // AzaharFrame: custom texture uploads run here, on the emu thread after the frame
    custom_tex_manager.TickFrame();
    Common::DebugStall::Maybe(Common::DebugStall::Where::Tick);
    const auto gc_start = std::chrono::steady_clock::now();
    RunGarbageCollector();
    Common::StallTelemetry::Get().surface_gc_us.fetch_add(
        static_cast<u64>(std::chrono::duration_cast<std::chrono::microseconds>(
                             std::chrono::steady_clock::now() - gc_start)
                             .count()),
        std::memory_order_relaxed);

    const auto new_filter = Settings::values.texture_filter.GetValue();
    if (filter != new_filter) [[unlikely]] {
        filter = new_filter;
        UnregisterAll();
    }

    const u32 scale_factor = renderer.GetResolutionScaleFactor();
    const u32 samples = renderer.GetSampleCount();
    const bool resolution_scale_changed = resolution_scale_factor != scale_factor;
    const bool sample_count_changed = sample_count != samples;
    const bool use_custom_texture_changed =
        Settings::values.custom_textures.GetValue() != use_custom_textures;

    if (resolution_scale_changed || use_custom_texture_changed || sample_count_changed) {
        resolution_scale_factor = scale_factor;
        sample_count = renderer.GetSampleCount();
        use_custom_textures = Settings::values.custom_textures.GetValue();
        if (use_custom_textures) {
            custom_tex_manager.FindCustomTextures();
        }
        UnregisterAll();
        if (use_custom_texture_changed && !use_custom_textures) {
            custom_tex_manager.Unload(); // AzaharFrame memwarn: their memory back at once
        }
    }
}

template <class T>
void RasterizerCache<T>::SentenceSurface(SurfaceId surface_id) {
    sentenced.push_back({
        .surface_id = surface_id,
        .resource_tick = runtime.GetResourceTick(),
        .frame = renderer.GetCurrentFrame(),
    });
}

template <class T>
void RasterizerCache<T>::RunGarbageCollector(bool free_all) {
    // Many at once take long (25 to 50 ms on a Quest 2, after Kid Icarus's scene changes): a few
    // milliseconds a frame, the rest in the next ones, unless they pile up.
    constexpr auto kBudget = std::chrono::milliseconds{2};
    constexpr std::size_t kMost = 4096;
    const bool all = sentenced.size() > kMost || free_all;
    const auto start = std::chrono::steady_clock::now();
    const u64 resource_free_tick = runtime.GetResourceFreeTick();
    const u64 current_frame = renderer.GetCurrentFrame();
    for (auto it = sentenced.begin(); it != sentenced.end();) {
        // Tick-values less than or equal to the current resource-tick are possibly still in-use.
        // Tick-values larger than the current resource-tick are not being utilized anymore and can
        // be safely deleted.
        const bool in_use = resource_free_tick <= it->resource_tick;
        // Keep recently sentenced surfaces for a few frames. AzaharFrame: not when all are to go.
        const bool recyclable = !all && current_frame < it->frame + RECYCLE_FRAMES;
        if (in_use || recyclable) {
            it++;
            continue;
        }
        RemoveFramebuffers(it->surface_id);
        slot_surfaces.erase(it->surface_id);
        it = sentenced.erase(it);
        if (!all && std::chrono::steady_clock::now() - start >= kBudget) {
            break;
        }
    }
}

template <class T>
void RasterizerCache<T>::RemoveFramebuffers(SurfaceId surface_id) {
    for (auto it = framebuffers.begin(); it != framebuffers.end();) {
        const auto& params = it->first;
        if (params.color_id == surface_id || params.depth_id == surface_id) {
            slot_framebuffers.erase(it->second);
            it = framebuffers.erase(it);
        } else {
            it++;
        }
    }
}

template <class T>
void RasterizerCache<T>::RemoveTextureCubeFace(SurfaceId surface_id) {
    if (False(slot_surfaces[surface_id].flags & SurfaceFlagBits::Tracked)) {
        return;
    }

    for (auto it = texture_cube_cache.begin(); it != texture_cube_cache.end();) {
        TextureCube& cube = it->second;
        for (SurfaceId& face_id : cube.face_ids) {
            if (face_id == surface_id) {
                face_id = SurfaceId{};
            }
        }
        if (std::none_of(cube.face_ids.begin(), cube.face_ids.end(),
                         [](SurfaceId id) { return id; })) {
            SentenceSurface(cube.surface_id);
            it = texture_cube_cache.erase(it);
        } else {
            it++;
        }
    }
}

template <class T>
bool RasterizerCache<T>::AccelerateTextureCopy(const Pica::DisplayTransferConfig& config) {
    const DebugScope scope{runtime, Common::Vec4f{0.f, 0.f, 1.f, 1.f},
                           "RasterizerCache::AccelerateTextureCopy ({})", config.DebugName()};

    // AzaharFrame accxfer: Accurate Image Copies On: texture copies take the software path too
    // (SwBlitter::TextureCopy, the same fallback as a copy the cache can't do).
    if (TextureCopyInSoftware(Settings::values.image_copy_accuracy.GetValue())) {
        return false;
    }

    // Texture copy size is aligned to 16 byte units
    const u32 copy_size = Common::AlignDown(config.texture_copy.size, 16);
    if (copy_size == 0) {
        return false;
    }

    u32 input_gap = config.texture_copy.input_gap * 16;
    u32 input_width = config.texture_copy.input_width * 16;
    if (input_width == 0 && input_gap != 0) {
        return false;
    }
    if (input_gap == 0 || input_width >= copy_size) {
        input_width = copy_size;
        input_gap = 0;
    }
    if (copy_size % input_width != 0) {
        return false;
    }

    u32 output_gap = config.texture_copy.output_gap * 16;
    u32 output_width = config.texture_copy.output_width * 16;
    if (output_width == 0 && output_gap != 0) {
        return false;
    }
    if (output_gap == 0 || output_width >= copy_size) {
        output_width = copy_size;
        output_gap = 0;
    }
    if (copy_size % output_width != 0) {
        return false;
    }

    SurfaceParams src_params;
    src_params.addr = config.GetPhysicalInputAddress();
    src_params.stride = input_width + input_gap; // stride in bytes
    src_params.width = input_width;              // width in bytes
    src_params.height = copy_size / input_width;
    src_params.size = ((src_params.height - 1) * src_params.stride) + src_params.width;
    src_params.end = src_params.addr + src_params.size;

    const auto [src_surface_id, src_rect] = GetTexCopySurface(src_params);
    if (!src_surface_id) {
        return false;
    }

    const SurfaceParams src_info = slot_surfaces[src_surface_id];
    if (output_gap != 0 &&
        (output_width != src_info.BytesInPixels(src_rect.GetWidth() / src_info.res_scale) *
                             (src_info.is_tiled ? 8 : 1) ||
         output_gap % src_info.BytesInPixels(src_info.is_tiled ? 64 : 1) != 0)) {
        return false;
    }

    SurfaceParams dst_params = src_info;
    dst_params.addr = config.GetPhysicalOutputAddress();
    dst_params.width = src_rect.GetWidth() / src_info.res_scale;
    dst_params.stride =
        dst_params.width + src_info.PixelsInBytes(src_info.is_tiled ? output_gap / 8 : output_gap);
    dst_params.height = src_rect.GetHeight() / src_info.res_scale;
    dst_params.res_scale = src_info.res_scale;
    dst_params.UpdateParams();

    // Since we are going to invalidate the gap if there is one, we will have to load it first
    const bool load_gap = output_gap != 0;
    const auto [dst_surface_id, dst_rect] =
        GetSurfaceSubRect(dst_params, ScaleMatch::Upscale, load_gap);
    if (!dst_surface_id) {
        return false;
    }

    Surface& src_surface = slot_surfaces[src_surface_id];
    Surface& dst_surface = slot_surfaces[dst_surface_id];

    if (dst_surface.type == SurfaceType::Texture ||
        !CheckFormatsBlittable(src_surface.pixel_format, dst_surface.pixel_format)) {
        return false;
    }

    if (src_rect.GetWidth() != dst_rect.GetWidth()) {
        LOG_ERROR(
            HW_GPU,
            "Surface source and destination width mismatch, skipping... src_width={}, dst_width={}",
            src_rect.GetWidth(), dst_rect.GetHeight());
        return false;
    }

    const TextureCopy texture_copy = {
        .src_level = src_surface.LevelOf(src_params.addr),
        .dst_level = dst_surface.LevelOf(dst_params.addr),
        .src_offset = {src_rect.left, src_rect.bottom},
        .dst_offset = {dst_rect.left, dst_rect.bottom},
        .extent = {src_rect.GetWidth(), src_rect.GetHeight()},
    };
    runtime.CopyTextures(src_surface, dst_surface, texture_copy);

    InvalidateRegion(dst_params.addr, dst_params.size, dst_surface_id);
    return true;
}

template <class T>
bool RasterizerCache<T>::AccelerateDisplayTransfer(const Pica::DisplayTransferConfig& config) {
    const DebugScope scope{runtime, Common::Vec4f{0.f, 0.f, 1.f, 1.f},
                           "RasterizerCache::AccelerateDisplayTransfer ({})", config.DebugName()};

    SurfaceParams src_params;
    src_params.addr = config.GetPhysicalInputAddress();
    src_params.width = config.output_width;
    src_params.stride = config.input_width;
    src_params.height = config.output_height;
    src_params.is_tiled = !config.input_linear;
    src_params.pixel_format = PixelFormatFromGPUPixelFormat(config.input_format);
    src_params.UpdateParams();

    SurfaceParams dst_params;
    dst_params.addr = config.GetPhysicalOutputAddress();
    dst_params.width = config.scaling != config.NoScale ? config.output_width.Value() / 2
                                                        : config.output_width.Value();
    dst_params.height = config.scaling == config.ScaleXY ? config.output_height.Value() / 2
                                                         : config.output_height.Value();
    dst_params.is_tiled = config.input_linear != config.dont_swizzle;
    dst_params.pixel_format = PixelFormatFromGPUPixelFormat(config.output_format);
    dst_params.sample_count = sample_count;
    dst_params.UpdateParams();

    // Using flip_vertically alongside crop_input_lines produces skewed output on hardware.
    // We have to emulate this because some games rely on this behaviour to render correctly.
    if (config.flip_vertically && config.crop_input_lines) {
        dst_params.addr += (config.input_width - config.output_width) * (config.output_height - 1) *
                           Pica::BytesPerPixel(config.output_format);
    }

    // AzaharFrame accxfer: with Accurate Image Copies On, every display transfer takes the
    // software path; Off, none (upstream).
    // AzaharFrame xfergpu: Fire Emblem Echoes and Fates halve their glow buffer with transfers
    // whose output overlaps the input in memory: 128x208 at 0x18108D00 into 64x104 at the same
    // address, then 64x128 there into 0x1810F500. The blits themselves were right; the garbage
    // came after them, when the cache needed that memory at another stride (the 64-wide input of
    // the second transfer over the 128-wide buffer, the 32-wide glow texture over it after a
    // draw). ValidateByReinterpretation counted such a region as valid without copying anything,
    // so the surface kept whatever its image held: at 1x an older frame, at a raised resolution
    // a newly scaled image, different every frame and in each eye. ValidateByRestride now copies
    // that data between the strides on the GPU, so an overlapping transfer stays a blit at the
    // raised resolution, with no readback. One that changes the pixel format or tiling, or whose
    // output lands in the input's own surface, still takes the software path (feshimmer).
    const Settings::ImageCopyAccuracy accuracy = Settings::values.image_copy_accuracy.GetValue();
    const bool overlaps = accuracy != Settings::ImageCopyAccuracy::Off &&
                          TransferOverlaps(src_params.addr, src_params.size, dst_params.addr,
                                           dst_params.size);
    if (DisplayTransferInSoftware(accuracy,
                                  src_params.addr, src_params.size, dst_params.addr,
                                  dst_params.size,
                                  src_params.pixel_format == dst_params.pixel_format &&
                                      src_params.is_tiled == dst_params.is_tiled)) {
        return false;
    }

    auto [src_surface_id, src_rect] = GetSurfaceSubRect(src_params, ScaleMatch::Ignore, true);
    if (!src_surface_id) {
        return false;
    }

    dst_params.res_scale = slot_surfaces[src_surface_id].res_scale;
    dst_params.sample_count = slot_surfaces[src_surface_id].sample_count;

    const auto [dst_surface_id, dst_rect] =
        GetSurfaceSubRect(dst_params, ScaleMatch::Upscale, false);
    if (!dst_surface_id) {
        return false;
    }

    // AzaharFrame xfergpu: a blit can't read and write the same image where they overlap
    if (overlaps && src_surface_id == dst_surface_id) {
        return false;
    }

    Surface& src_surface = slot_surfaces[src_surface_id];
    Surface& dst_surface = slot_surfaces[dst_surface_id];

    if (src_surface.is_tiled != dst_surface.is_tiled) {
        std::swap(src_rect.top, src_rect.bottom);
    }
    if (config.flip_vertically) {
        std::swap(src_rect.top, src_rect.bottom);
    }

    if (!CheckFormatsBlittable(src_surface.pixel_format, dst_surface.pixel_format)) {
        return false;
    }

    const TextureBlit texture_blit = {
        .src_level = src_surface.LevelOf(src_params.addr),
        .dst_level = dst_surface.LevelOf(dst_params.addr),
        .src_rect = src_rect,
        .dst_rect = dst_rect,
    };
    runtime.BlitTextures(src_surface, dst_surface, texture_blit);
    MakeSkyMask(src_params, dst_surface_id, dst_params, texture_blit, // AzaharVR passthrough
                config.flip_vertically);

    InvalidateRegion(dst_params.addr, dst_params.size, dst_surface_id);
    return true;
}

/// Next-gen 3D: Synthetic 3D is on Depth Shift, with some 3D Depth (vr_depth_shift.h).
inline bool DepthShiftOn() {
    return Settings::values.vr_synthetic_3d.GetValue() == 1 &&
           Settings::values.factor_3d.GetValue() > 0;
}

/// Next-gen 3D: Synthetic 3D is on True 3D, with some 3D Depth (vk_true_stereo.h).
inline bool TrueThreeDOn() {
    return Settings::values.vr_synthetic_3d.GetValue() == 2 &&
           Settings::values.factor_3d.GetValue() > 0 &&
           VideoCore::DepthShift::g_top_mono.load(std::memory_order_relaxed);
}

template <class T>
void RasterizerCache<T>::NoteSkyPair(SurfaceId color_id, SurfaceId depth_id) {
    // Depth Shift reads the same pairs (DepthShiftOn)
    if ((SeeThrough::CurrentMode() == SeeThrough::Mode::Off && !DepthShiftOn() &&
         !TrueThreeDOn()) ||
        !color_id ||
        !depth_id ||
        color_id.index <= NULL_SURFACE_CUBE_ID.index ||
        depth_id.index <= NULL_SURFACE_CUBE_ID.index) {
        return;
    }
    const Surface& color = slot_surfaces[color_id];
    auto pair = std::find_if(sky_pairs.begin(), sky_pairs.end(),
                             [&](const SkyPair& p) { return p.color_id == color_id; });
    if (pair == sky_pairs.end()) {
        // The record of the same colour buffer whose surface went (a fill of it, each frame).
        pair = std::find_if(sky_pairs.begin(), sky_pairs.end(), [&](const SkyPair& p) {
            return !p.color_id && p.color_addr == color.addr && p.color_end == color.end;
        });
        if (pair != sky_pairs.end()) {
            pair->color_id = color_id;
        }
    }
    if (pair != sky_pairs.end()) {
        if (pair->depth_id != depth_id) {
            if (pair->depth_id) {
                KeepSky(*pair, "a change of depth"); // the old depth's world stays
            }
            pair->depth_id = depth_id;
        }
        pair->depth_addr = slot_surfaces[depth_id].addr;
        SeeThrough::NoteDraw(pair->track);
        return;
    }
    constexpr std::size_t kMostPairs = 8;
    if (sky_pairs.size() >= kMostPairs) {
        // The oldest record of a colour buffer that went, else the oldest
        const auto gone = std::find_if(sky_pairs.begin(), sky_pairs.end(),
                                       [](const SkyPair& p) { return !p.color_id; });
        sky_pairs.erase(gone != sky_pairs.end() ? gone : sky_pairs.begin());
    }
    sky_pairs.push_back(
        {color_id, depth_id, color.addr, color.end, slot_surfaces[depth_id].addr, {}});
    SeeThrough::NoteDraw(sky_pairs.back().track);
}

template <class T>
void RasterizerCache<T>::KeepSkyBeforeClear(const Surface& depth) {
    if (SeeThrough::CurrentMode() == SeeThrough::Mode::Off) {
        return;
    }
    for (SkyPair& p : sky_pairs) {
        if (p.depth_id && &slot_surfaces[p.depth_id] == &depth) {
            KeepSky(p, "a clear");
        }
    }
}

template <class T>
void RasterizerCache<T>::KeepSky(SkyPair& pair, const char* why) {
    if constexpr (requires(Runtime& r) { r.GetSkyMask(); }) {
        if (!pair.color_id || !pair.depth_id ||
            !SeeThrough::ShouldKeep(SeeThrough::CurrentMode(), pair.track)) {
            SeeThrough::NoteLoss(pair.track, false);
            return;
        }
        Surface& color = slot_surfaces[pair.color_id];
        Surface& depth = slot_surfaces[pair.depth_id];
        bool kept = false;
        if (depth.GetScaledWidth() == color.GetScaledWidth() &&
            depth.GetScaledHeight() == color.GetScaledHeight()) {
            const int bits = depth.pixel_format == PixelFormat::D16 ? 16 : 24;
            kept = runtime.GetSkyMask().Keep(depth, bits, pair.color_id.index, !pair.track.kept);
        }
        static int said = 0;
        if (said < 4) { // the first few, for the log: which of the two losses this game has
            said++;
            LOG_INFO(Render, "See-Through Sky: depth {} of colour surface {} kept before {}: {}",
                     pair.depth_id.index, pair.color_id.index, why,
                     kept ? "done" : "not possible");
        }
        SeeThrough::NoteLoss(pair.track, kept);
    } else {
        SeeThrough::NoteLoss(pair.track, false);
    }
}

template <class T>
void RasterizerCache<T>::MakeSkyMask(const SurfaceParams& src_params, SurfaceId dst_id,
                                     const SurfaceParams& dst_params, const TextureBlit& blit,
                                     bool flip) {
    if constexpr (requires(Runtime& r) { r.GetSkyMask(); }) {
        auto& masks = runtime.GetSkyMask();
        // The transfer reads a part of the colour buffer the game drew: often a surface of its
        // own made for the transfer (another address, stride or size), so the pair is found by
        // the drawn surface that holds the transfer's input.
        const auto pair = std::find_if(sky_pairs.begin(), sky_pairs.end(), [&](const SkyPair& p) {
            if (!p.color_id) {
                return false;
            }
            const Surface& color = slot_surfaces[p.color_id];
            return color.type == SurfaceType::Color && color.addr <= src_params.addr &&
                   src_params.end <= color.end && color.CanSubRect(src_params);
        });
        // A transfer without a draw with depth before it gets no mask; the record starts anew.
        SeeThrough::MaskFrom from = SeeThrough::MaskFrom::None;
        if (pair != sky_pairs.end()) {
            from = SeeThrough::MaskSource(pair->track);
            SeeThrough::NoteTransfer(pair->track, false);
        }
        // Next-gen 3D: HUD Depth: which eye this transfer's picture is (a game that draws both),
        // and which way it turns a shift (True 3D too)
        if constexpr (requires(Runtime& r) { r.GetTrueStereo(); }) {
            if (SeeThrough::IsTopScreenSize(dst_params.width, dst_params.height)) {
                runtime.GetTrueStereo().NoteEyeTransfer(
                    src_params.addr, src_params.end,
                    VideoCore::DepthShift::EyeOfAddress(dst_params.addr));
                runtime.GetDepthShift().PublishAxis(blit.src_rect, blit.dst_rect);
            }
        }
        // Next-gen 3D: Depth Shift's two eyes of the top screen, from the drawn colour and depth
        if constexpr (requires(Runtime& r) { r.GetDepthShift(); }) {
            bool shifted = false;
            if (DepthShiftOn() && pair != sky_pairs.end() &&
                SeeThrough::IsTopScreenSize(dst_params.width, dst_params.height) &&
                blit.dst_level == 0) {
                Surface& color = slot_surfaces[pair->color_id];
                Surface* live_depth = pair->depth_id ? &slot_surfaces[pair->depth_id] : nullptr;
                Surface& dst = slot_surfaces[dst_id];
                Surface* before = nullptr; // the scene before its 2D layers
                Surface* effective_depth = live_depth;
                if constexpr (requires(Runtime& r) { r.GetTrueStereo(); }) {
                    auto& stereo = runtime.GetTrueStereo();
                    stereo.MarkTarget(color);
                    before = stereo.SceneWithoutLayers(color);
                    Surface* kept = live_depth
                                        ? stereo.KeptDepthFor(*live_depth)
                                        : stereo.KeptDepthForAddr(pair->depth_addr,
                                                                  color.GetScaledWidth(),
                                                                  color.GetScaledHeight());
                    if (kept) {
                        const u32 cur_verts =
                            live_depth ? (live_depth->depth_draws_w + live_depth->depth_draws_z)
                                       : 0u;
                        const u32 kept_verts = kept->depth_draws_w + kept->depth_draws_z;
                        if (!live_depth || cur_verts < 12u || kept_verts >= cur_verts) {
                            effective_depth = kept;
                        }
                    }
                }
                if (effective_depth &&
                    effective_depth->GetScaledWidth() == color.GetScaledWidth() &&
                    effective_depth->GetScaledHeight() == color.GetScaledHeight() &&
                    color.LevelOf(src_params.addr) == 0) {
                    // The input in the drawn surface, turned as the blit's (as the mask's below).
                    Common::Rectangle<u32> src_rect = color.GetScaledSubRect(src_params);
                    if (src_params.is_tiled != dst.is_tiled) {
                        std::swap(src_rect.top, src_rect.bottom);
                    }
                    if (flip) {
                        std::swap(src_rect.top, src_rect.bottom);
                    }
                    runtime.GetDepthShift().Make(
                        color, *effective_depth,
                        effective_depth->pixel_format == PixelFormat::D16 ? 16 : 24, src_rect,
                        dst_id.index, dst.GetScaledWidth(), dst.GetScaledHeight(), blit.dst_rect,
                        Settings::values.factor_3d.GetValue(), before);
                    if constexpr (requires(Runtime& r) { r.GetTrueStereo(); }) {
                        runtime.GetTrueStereo().LayersUsed(color);
                        if (live_depth) {
                            runtime.GetTrueStereo().DepthUsed(*live_depth);
                            live_depth->depth_shown = true;
                        } else {
                            runtime.GetTrueStereo().DepthUsedForAddr(pair->depth_addr);
                        }
                    }
                    shifted = true;
                }
            }
            // True 3D: the drawn colour buffer is a target (its draws get a right eye); its
            // right eye, when up to date, is the right eye's picture. Works even if the game
            // cleared/unregistered its depth surface before the display transfer (e.g. DQ8).
            if constexpr (requires(Runtime& r) { r.GetTrueStereo(); }) {
                auto& stereo = runtime.GetTrueStereo();
                if (TrueThreeDOn() && pair != sky_pairs.end() &&
                    SeeThrough::IsTopScreenSize(dst_params.width, dst_params.height) &&
                    blit.dst_level == 0) {
                    Surface& color = slot_surfaces[pair->color_id];
                    Surface* live_depth = pair->depth_id ? &slot_surfaces[pair->depth_id] : nullptr;
                    Surface& dst = slot_surfaces[dst_id];
                    stereo.MarkTarget(color);
                    Surface* right = stereo.Fresh(color) ? stereo.RightIfAny(color) : nullptr;
                    if (right && color.LevelOf(src_params.addr) == 0) {
                        Common::Rectangle<u32> src_rect = color.GetScaledSubRect(src_params);
                        if (src_params.is_tiled != dst.is_tiled) {
                            std::swap(src_rect.top, src_rect.bottom);
                        }
                        if (flip) {
                            std::swap(src_rect.top, src_rect.bottom);
                        }
                        Surface* effective_depth = live_depth;
                        Surface* kept = live_depth
                                            ? stereo.KeptDepthFor(*live_depth)
                                            : stereo.KeptDepthForAddr(pair->depth_addr,
                                                                      color.GetScaledWidth(),
                                                                      color.GetScaledHeight());
                        if (kept) {
                            const u32 cur_verts =
                                live_depth
                                    ? (live_depth->depth_draws_w + live_depth->depth_draws_z)
                                    : 0u;
                            const u32 kept_verts = kept->depth_draws_w + kept->depth_draws_z;
                            if (!live_depth || cur_verts < 12u || kept_verts >= cur_verts) {
                                effective_depth = kept;
                            }
                        }
                        if (effective_depth &&
                            (effective_depth->GetScaledWidth() != color.GetScaledWidth() ||
                             effective_depth->GetScaledHeight() != color.GetScaledHeight())) {
                            effective_depth = nullptr;
                        }
                        static int logged_unreg_depth = 0;
                        if (!live_depth && logged_unreg_depth < 3) {
                            logged_unreg_depth++;
                            LOG_INFO(Render,
                                     "True 3D: using right eye after depth surface went ({} "
                                     "preserved depth)",
                                     effective_depth ? "with" : "without");
                        }
                        const int depth_bits =
                            effective_depth && effective_depth->pixel_format == PixelFormat::D16
                                ? 16
                                : 24;
                        runtime.GetDepthShift().MakeRight(
                            *right, effective_depth, depth_bits, src_rect, dst_id.index,
                            dst.GetScaledWidth(), dst.GetScaledHeight(), blit.dst_rect);
                        if (live_depth) {
                            stereo.DepthUsed(*live_depth);
                            live_depth->depth_shown = true;
                        } else {
                            stereo.DepthUsedForAddr(pair->depth_addr);
                        }
                        shifted = true;
                    }
                }
            }
            if (!shifted) {
                runtime.GetDepthShift().Invalidate(dst_id.index);
            }
        }
        if (SeeThrough::CurrentMode() == SeeThrough::Mode::Off ||
            from == SeeThrough::MaskFrom::None ||
            !SeeThrough::IsTopScreenSize(dst_params.width, dst_params.height) ||
            blit.dst_level != 0) {
            masks.Invalidate(dst_id.index);
            return;
        }
        Surface& color = slot_surfaces[pair->color_id];
        // Null when the depth surface went since (a fill of the whole depth): then only the kept
        // mask can tell (MaskFrom::Kept).
        Surface* depth = pair->depth_id ? &slot_surfaces[pair->depth_id] : nullptr;
        Surface& dst = slot_surfaces[dst_id];
        if ((!depth && from != SeeThrough::MaskFrom::Kept) ||
            (depth && (depth->GetScaledWidth() != color.GetScaledWidth() ||
                       depth->GetScaledHeight() != color.GetScaledHeight())) ||
            color.LevelOf(src_params.addr) != 0) {
            masks.Invalidate(dst_id.index);
            return;
        }
        // The input in the drawn surface (and so in its depth), turned as the blit's.
        Common::Rectangle<u32> src_rect = color.GetScaledSubRect(src_params);
        if (src_params.is_tiled != dst.is_tiled) {
            std::swap(src_rect.top, src_rect.bottom);
        }
        if (flip) {
            std::swap(src_rect.top, src_rect.bottom);
        }
        const int bits = depth && depth->pixel_format == PixelFormat::D16 ? 16 : 24;
        masks.Make(depth, bits, color.GetScaledWidth(), color.GetScaledHeight(), src_rect,
                   dst_id.index, dst.GetScaledWidth(), dst.GetScaledHeight(), blit.dst_rect,
                   pair->color_id.index, from);
        pair->track.keyed = true;
    }
}

template <class T>
bool RasterizerCache<T>::AccelerateFill(const Pica::MemoryFillConfig& config) {
    const DebugScope scope{runtime, Common::Vec4f{1.f, 0.f, 1.f, 1.f},
                           "RasterizerCache::AccelerateFill ({})", config.DebugName()};

    SurfaceParams params;
    params.addr = config.GetStartAddress();
    params.end = config.GetEndAddress();
    params.size = params.end - params.addr;
    params.type = SurfaceType::Fill;
    params.res_scale = std::numeric_limits<u16>::max();

    SurfaceId fill_surface_id = slot_surfaces.insert(runtime, params);
    Surface& fill_surface = slot_surfaces[fill_surface_id];

    std::memcpy(&fill_surface.fill_data[0], &config.value_32bit, sizeof(u32));
    if (config.fill_32bit) {
        fill_surface.fill_size = 4;
    } else if (config.fill_24bit) {
        fill_surface.fill_size = 3;
    } else {
        fill_surface.fill_size = 2;
    }

    RegisterSurface(fill_surface_id);
    InvalidateRegion(fill_surface.addr, fill_surface.size, fill_surface_id);
    return true;
}

template <class T>
typename T::Surface& RasterizerCache<T>::GetSurface(SurfaceId surface_id) {
    return slot_surfaces[surface_id];
}

template <class T>
typename T::Sampler& RasterizerCache<T>::GetSampler(SamplerId sampler_id) {
    // AzaharFrame savemem: an id that names no sampler (a surface's id passed by mistake) gets the
    // null sampler, never memory past the array (SlotVector checks only in debug builds)
    if (!slot_samplers.contains(sampler_id)) [[unlikely]] {
        static bool logged = false;
        if (!std::exchange(logged, true)) {
            LOG_ERROR(Render, "No sampler {}: the null sampler is used", sampler_id.index);
        }
        return slot_samplers[NULL_SAMPLER_ID];
    }
    return slot_samplers[sampler_id];
}

template <class T>
typename T::Sampler& RasterizerCache<T>::GetSampler(
    const Pica::TexturingRegs::TextureConfig& config) {
    using TextureFilter = Pica::TexturingRegs::TextureConfig::TextureFilter;

    const auto get_filter = [](TextureFilter filter) {
        switch (Settings::values.texture_sampling.GetValue()) {
        case Settings::TextureSampling::GameControlled:
            return filter;
        case Settings::TextureSampling::NearestNeighbor:
            return TextureFilter::Nearest;
        case Settings::TextureSampling::Linear:
            return TextureFilter::Linear;
        default:
            return filter;
        }
    };

    const SamplerParams params = {
        .mag_filter = get_filter(config.mag_filter),
        .min_filter = get_filter(config.min_filter),
        .mip_filter = get_filter(config.mip_filter),
        .wrap_s = config.wrap_s,
        .wrap_t = config.wrap_t,
        .border_color = config.border_color.raw,
        .lod_min = config.lod.min_level,
        .lod_max = config.lod.max_level,
        .lod_bias = config.lod.bias,
    };

    auto [it, is_new] = samplers.try_emplace(params);
    if (is_new) {
        it->second = slot_samplers.insert(runtime, params);
    }

    return slot_samplers[it->second];
}

template <class T>
void RasterizerCache<T>::CopySurface(Surface& src_surface, Surface& dst_surface,
                                     SurfaceInterval copy_interval) {
    MICROPROFILE_SCOPE(RasterizerCache_CopySurface);
    const PAddr copy_addr = copy_interval.lower();
    const SurfaceParams subrect_params = dst_surface.FromInterval(copy_interval);
    ASSERT(subrect_params.GetInterval() == copy_interval);

    if (src_surface.type == SurfaceType::Fill) {
        const TextureClear clear = {
            .texture_level = dst_surface.LevelOf(copy_addr),
            .texture_rect = dst_surface.GetScaledSubRect(subrect_params),
            .value = src_surface.MakeClearValue(copy_addr, dst_surface.pixel_format),
        };
        if (dst_surface.type == SurfaceType::Depth ||
            dst_surface.type == SurfaceType::DepthStencil) {
            // AzaharVR passthrough: a clear within the frame first keeps the world's depth (with
            // the old clear value), then the new clear value is the sky's
            KeepSkyBeforeClear(dst_surface);
            if constexpr (requires(Runtime& r) { r.GetTrueStereo(); }) {
                if (DepthShiftOn() || TrueThreeDOn()) {
                    runtime.GetTrueStereo().KeepDepth(dst_surface, "mid-frame depth clear");
                }
            }
            dst_surface.sky_clear_depth = clear.value.depth;
            dst_surface.depth_draws_w = 0;
            dst_surface.depth_draws_z = 0;
            dst_surface.depth_shown = false;
        }
        runtime.ClearTexture(dst_surface, clear);
        return;
    }

    const u32 src_scale = src_surface.res_scale;
    const u32 dst_scale = dst_surface.res_scale;
    const u32 src_sample_count = src_surface.sample_count;
    const u32 dst_sample_count = dst_surface.sample_count;
    if ((src_scale > dst_scale) || (src_sample_count > dst_sample_count)) {
        dst_surface.ScaleUp(src_scale, src_sample_count);
    }

    const auto src_rect = src_surface.GetScaledSubRect(subrect_params);
    const auto dst_rect = dst_surface.GetScaledSubRect(subrect_params);
    if (src_scale == dst_scale) {
        const TextureCopy copy = {
            .src_level = src_surface.LevelOf(copy_addr),
            .dst_level = dst_surface.LevelOf(copy_addr),
            .src_offset = {src_rect.left, src_rect.bottom},
            .dst_offset = {dst_rect.left, dst_rect.bottom},
            .extent = {src_rect.GetWidth(), src_rect.GetHeight()},
        };
        runtime.CopyTextures(src_surface, dst_surface, copy);
    } else {
        const TextureBlit blit = {
            .src_level = src_surface.LevelOf(copy_addr),
            .dst_level = dst_surface.LevelOf(copy_addr),
            .src_rect = src_rect,
            .dst_rect = dst_rect,
        };
        runtime.BlitTextures(src_surface, dst_surface, blit);
    }
}

template <class T>
SurfaceId RasterizerCache<T>::GetSurface(const SurfaceParams& params, ScaleMatch match_res_scale,
                                         bool load_if_create,
                                         const SurfaceFlagBits& create_initial_flags) {
    if (params.addr == 0 || params.height * params.width == 0) {
        return {};
    }
    // Use GetSurfaceSubRect instead
    ASSERT(params.width == params.stride);
    ASSERT(!params.is_tiled || (params.width % 8 == 0 && params.height % 8 == 0));

    // Check for an exact match in existing surfaces
    SurfaceId surface_id = FindMatch<MatchFlags::Exact>(params, match_res_scale);

    if (!surface_id) {
        surface_id = CreateSurface(params, create_initial_flags);
        RegisterSurface(surface_id);
    }

    if (load_if_create) {
        ValidateSurface(surface_id, params.addr, params.size);
    }

    return surface_id;
}

template <class T>
typename RasterizerCache<T>::SurfaceRect_Tuple RasterizerCache<T>::GetSurfaceSubRect(
    const SurfaceParams& params, ScaleMatch match_res_scale, bool load_if_create,
    const SurfaceFlagBits& create_initial_flags) {
    if (params.addr == 0 || params.height * params.width == 0) {
        return std::make_pair(SurfaceId{}, Common::Rectangle<u32>{});
    }

    // Attempt to find encompassing surface
    SurfaceId surface_id = FindMatch<MatchFlags::SubRect>(params, match_res_scale);

    // Check if FindMatch failed because of res scaling. If that's the case create a new surface
    // with the dimensions of the lower res_scale surface to suggest it should not be used again.
    if (!surface_id && match_res_scale != ScaleMatch::Ignore) {
        surface_id = FindMatch<MatchFlags::SubRect>(params, ScaleMatch::Ignore);
        if (surface_id) {
            SurfaceParams new_params = slot_surfaces[surface_id];
            new_params.res_scale = params.res_scale;
            new_params.sample_count = params.sample_count;

            surface_id = CreateSurface(new_params, create_initial_flags);
            RegisterSurface(surface_id);
        }
    }

    SurfaceParams aligned_params = params;
    if (params.is_tiled) {
        aligned_params.height = Common::AlignUp(params.height, 8);
        aligned_params.width = Common::AlignUp(params.width, 8);
        aligned_params.stride = Common::AlignUp(params.stride, 8);
        aligned_params.UpdateParams();
    }

    // No subrect found - create and return a new surface
    if (!surface_id) {
        SurfaceParams new_params = aligned_params;
        // Can't have gaps in a surface
        new_params.width = aligned_params.stride;
        new_params.UpdateParams();
        // GetSurface will create the new surface and possibly adjust res_scale if necessary
        surface_id = GetSurface(new_params, match_res_scale, load_if_create, create_initial_flags);
    } else if (load_if_create) {
        ValidateSurface(surface_id, aligned_params.addr, aligned_params.size);
    }

    return std::make_pair(surface_id, slot_surfaces[surface_id].GetScaledSubRect(params));
}

template <class T>
typename T::Surface& RasterizerCache<T>::GetTextureSurface(
    const Pica::TexturingRegs::FullTextureConfig& config) {
    return slot_surfaces[GetTextureSurfaceId(config)];
}

template <class T>
SurfaceId RasterizerCache<T>::GetTextureSurfaceId(
    const Pica::TexturingRegs::FullTextureConfig& config) {
    const auto info = Pica::Texture::TextureInfo::FromPicaRegister(config.config, config.format);
    const u32 max_level = MipLevels(info.width, info.height, config.config.lod.max_level) - 1;
    return GetTextureSurface(info, max_level);
}

template <class T>
SurfaceId RasterizerCache<T>::GetTextureSurface(const Pica::Texture::TextureInfo& info,
                                                u32 max_level) {
    if (info.physical_address == 0) [[unlikely]] {
        // Can occur when texture addr is null or its memory is unmapped/invalid
        // HACK: In this case, the correct behaviour for the PICA is to use the last
        // rendered colour. But because this would be impractical to implement, the
        // next best alternative is to use a clear texture, essentially skipping
        // the geometry in question.
        // For example: a bug in Pokemon X/Y causes NULL-texture squares to be drawn
        // on the male character's face, which in the OpenGL default appear black.
        return NULL_SURFACE_ID;
    }

    SurfaceParams params;
    params.addr = info.physical_address;
    params.width = info.width;
    params.height = info.height;
    params.levels = max_level + 1;
    params.is_tiled = true;
    params.pixel_format = PixelFormatFromTextureFormat(info.format);
    params.res_scale = filter != Settings::TextureFilter::NoFilter ? resolution_scale_factor : 1;
    SurfaceFlagBits initial_flags{};
    if (info.is_shadow_source) {
        initial_flags |= SurfaceFlagBits::ShadowSource;
    }
    params.UpdateParams();

    const u32 min_width = info.width >> max_level;
    const u32 min_height = info.height >> max_level;
    if (min_width % 8 != 0 || min_height % 8 != 0) {
        if (min_width % 4 != 0 || min_height % 4 != 0) {
            LOG_CRITICAL(HW_GPU, "Texture size ({}x{}) is not multiple of 4", min_width,
                         min_height);
            return NULL_SURFACE_ID;
        }
        const auto [src_surface_id, rect] =
            GetSurfaceSubRect(params, ScaleMatch::Ignore, true, initial_flags);

        // CreateSurface can grow slot_surfaces, so take Surface& after it returns
        params.res_scale = slot_surfaces[src_surface_id].res_scale;
        SurfaceId tmp_surface_id = CreateSurface(params, initial_flags);
        Surface& src_surface = slot_surfaces[src_surface_id];
        Surface& tmp_surface = slot_surfaces[tmp_surface_id];
        SentenceSurface(tmp_surface_id);

        const TextureBlit blit = {
            .src_level = src_surface.LevelOf(params.addr),
            .dst_level = 0,
            .src_rect = rect,
            .dst_rect = tmp_surface.GetScaledRect(),
        };
        runtime.BlitTextures(src_surface, tmp_surface, blit);
        return tmp_surface_id;
    }
    if (info.width != (min_width << max_level) || info.height != (min_height << max_level)) {
        LOG_CRITICAL(HW_GPU, "Texture size ({}x{}) does not support required mipmap level ({})",
                     params.width, params.height, max_level);
        return NULL_SURFACE_ID;
    }

    SurfaceId surface_id = GetSurface(params, ScaleMatch::Ignore, true, initial_flags);
    return surface_id ? surface_id : NULL_SURFACE_ID;
}

template <class T>
typename T::Surface& RasterizerCache<T>::GetTextureCube(const TextureCubeConfig& config) {
    if (config.width == 0) [[unlikely]] {
        return slot_surfaces[NULL_SURFACE_CUBE_ID];
    }

    auto [it, new_surface] = texture_cube_cache.try_emplace(config);
    TextureCube& cube = it->second;

    const std::array addresses = {config.px, config.nx, config.py, config.ny, config.pz, config.nz};

    if (new_surface) {
        Pica::Texture::TextureInfo info = {
            .width = config.width,
            .height = config.width,
            .format = config.format,
        };
        info.SetDefaultStride();

        u32 res_scale = 1;
        for (u32 i = 0; i < addresses.size(); i++) {
            if (!addresses[i]) {
                continue;
            }

            SurfaceId& face_id = cube.face_ids[i];
            if (!face_id) {
                info.physical_address = addresses[i];
                face_id = GetTextureSurface(info, config.levels - 1);
                Surface& surface = slot_surfaces[face_id];
                ASSERT_MSG(
                    surface.levels >= config.levels,
                    "Texture cube face levels are not enough to validate the levels requested");
                surface.flags |= SurfaceFlagBits::Tracked;
            }
            Surface& surface = slot_surfaces[face_id];
            res_scale = std::max(surface.res_scale, res_scale);
        }

        SurfaceParams cube_params = {
            .addr = config.px,
            .width = config.width,
            .height = config.width,
            .stride = config.width,
            .levels = config.levels,
            .res_scale = res_scale,
            .texture_type = TextureType::CubeMap,
            .pixel_format = PixelFormatFromTextureFormat(config.format),
            .type = SurfaceType::Texture,
        };
        cube_params.UpdateParams();
        cube.surface_id = CreateSurface(cube_params);
    }

    Surface& cube_surface = slot_surfaces[cube.surface_id];
    for (u32 i = 0; i < addresses.size(); i++) {
        const SurfaceId& face_id = cube.face_ids[i];
        if (!addresses[i] || !face_id) {
            continue;
        }
        Surface& surface = slot_surfaces[face_id];
        if (cube.ticks[i] == surface.modification_tick) {
            continue;
        }
        cube.ticks[i] = surface.modification_tick;
        boost::container::small_vector<TextureCopy, 8> upload_copies;
        for (u32 level = 0; level < config.levels; level++) {
            const u32 width_lod = surface.GetScaledWidth() >> level;
            upload_copies.push_back({
                .src_level = level,
                .dst_level = level,
                .src_layer = 0,
                .dst_layer = i,
                .src_offset = {0, 0},
                .dst_offset = {0, 0},
                .extent = {width_lod, width_lod},
            });
        }
        runtime.CopyTextures(surface, cube_surface, upload_copies);
    }

    return slot_surfaces[cube.surface_id];
}

template <class T>
FramebufferHelper<T> RasterizerCache<T>::GetFramebufferSurfaces(bool using_color_fb,
                                                                bool using_depth_fb,
                                                                bool invalidate_depth,
                                                                bool writes_depth) {
    const auto& config = regs.framebuffer.framebuffer;

    const s32 framebuffer_width = config.GetWidth();
    const s32 framebuffer_height = config.GetHeight();
    const auto viewport_rect = regs.rasterizer.GetViewportRect();
    const Common::Rectangle<u32> viewport_clamped = {
        static_cast<u32>(std::clamp(viewport_rect.left, 0, framebuffer_width)),
        static_cast<u32>(std::clamp(viewport_rect.top, 0, framebuffer_height)),
        static_cast<u32>(std::clamp(viewport_rect.right, 0, framebuffer_width)),
        static_cast<u32>(std::clamp(viewport_rect.bottom, 0, framebuffer_height)),
    };

    SurfaceParams color_params;
    color_params.is_tiled = true;
    color_params.res_scale = resolution_scale_factor;
    color_params.sample_count = sample_count;
    color_params.width = config.GetWidth();
    color_params.height = config.GetHeight();
    SurfaceParams depth_params = color_params;

    color_params.addr = config.GetColorBufferPhysicalAddress();
    color_params.pixel_format = PixelFormatFromColorFormat(config.color_format);
    color_params.UpdateParams();

    depth_params.addr = config.GetDepthBufferPhysicalAddress();
    depth_params.pixel_format = PixelFormatFromDepthFormat(config.depth_format);
    depth_params.UpdateParams();

    auto color_vp_interval = color_params.GetSubRectInterval(viewport_clamped);
    auto depth_vp_interval = depth_params.GetSubRectInterval(viewport_clamped);

    Common::Rectangle<u32> color_rect{};
    SurfaceId color_id{};
    u32 color_level{};
    if (using_color_fb)
        std::tie(color_id, color_rect) = GetSurfaceSubRect(color_params, ScaleMatch::Exact, false);

    Common::Rectangle<u32> depth_rect{};
    SurfaceId depth_id{};
    u32 depth_level{};
    if (using_depth_fb)
        std::tie(depth_id, depth_rect) = GetSurfaceSubRect(depth_params, ScaleMatch::Exact, false);

    Common::Rectangle<u32> fb_rect{};
    if (color_id && depth_id) {
        fb_rect = color_rect;
        // Color and Depth surfaces must have the same dimensions and offsets
        if (color_rect.bottom != depth_rect.bottom || color_rect.top != depth_rect.top ||
            color_rect.left != depth_rect.left || color_rect.right != depth_rect.right) {
            color_id = GetSurface(color_params, ScaleMatch::Exact, false);
            depth_id = GetSurface(depth_params, ScaleMatch::Exact, false);
            fb_rect = slot_surfaces[color_id].GetScaledRect();
        }
    } else if (color_id) {
        fb_rect = color_rect;
    } else if (depth_id) {
        fb_rect = depth_rect;
    }

    if (color_id) {
        // Validation can grow slot_surfaces, reference lifetime should expire after validation
        Surface& color_surface = slot_surfaces[color_id];
        color_level = color_surface.LevelOf(color_params.addr);
        color_surface.flags |= SurfaceFlagBits::RenderTarget;
        ValidateSurface(color_id, boost::icl::first(color_vp_interval),
                        boost::icl::length(color_vp_interval));
    }
    if (depth_id) {
        // Validation can grow slot_surfaces, reference lifetime should expire after validation
        Surface& depth_surface = slot_surfaces[depth_id];
        depth_level = depth_surface.LevelOf(depth_params.addr);
        depth_surface.flags |= SurfaceFlagBits::RenderTarget;
        ValidateSurface(depth_id, boost::icl::first(depth_vp_interval),
                        boost::icl::length(depth_vp_interval));
    }

    if (writes_depth) { // AzaharVR passthrough: a draw that writes depth (not a 2D one)
        NoteSkyPair(color_id, depth_id);
    }

    const FramebufferParams fb_params = {
        .color_id = color_id,
        .depth_id = depth_id,
        .color_level = color_level,
        .depth_level = depth_level,
        .shadow_rendering = regs.framebuffer.IsShadowRendering(),
    };

    auto [it, new_framebuffer] = framebuffers.try_emplace(fb_params);
    if (new_framebuffer) {
        // Validation can grow slot_surfaces, so get fresh references here
        Surface* color_surface = color_id ? &slot_surfaces[color_id] : nullptr;
        Surface* depth_surface = depth_id ? &slot_surfaces[depth_id] : nullptr;
        it->second = slot_framebuffers.insert(runtime, fb_params, color_surface, depth_surface);
    }

    return FramebufferHelper<T>{this, &slot_framebuffers[it->second],
                                regs.framebuffer.framebuffer.IsFlipped(), regs.rasterizer, fb_rect,
                                invalidate_depth};
}

template <class T>
typename RasterizerCache<T>::SurfaceRect_Tuple RasterizerCache<T>::GetTexCopySurface(
    const SurfaceParams& params) {
    Common::Rectangle<u32> rect{};

    SurfaceId match_id = FindMatch<MatchFlags::TexCopy>(params, ScaleMatch::Ignore);

    if (match_id) {
        ValidateSurface(match_id, params.addr, params.size);

        SurfaceParams match_subrect;
        Surface& match_surface = slot_surfaces[match_id];
        if (params.width != params.stride) {
            const u32 tiled_size = match_surface.is_tiled ? 8 : 1;
            match_subrect = params;
            match_subrect.width = match_surface.PixelsInBytes(params.width) / tiled_size;
            match_subrect.stride = match_surface.PixelsInBytes(params.stride) / tiled_size;
            match_subrect.height *= tiled_size;
        } else {
            match_subrect = match_surface.FromInterval(params.GetInterval());
            ASSERT(match_subrect.GetInterval() == params.GetInterval());
        }

        rect = match_surface.GetScaledSubRect(match_subrect);
    }

    return std::make_pair(match_id, rect);
}

template <class T>
template <typename Func>
void RasterizerCache<T>::ForEachSurfaceInRegion(PAddr addr, std::size_t size, Func&& func) {
    using FuncReturn = typename std::invoke_result<Func, SurfaceId, Surface&>::type;
    static constexpr bool BOOL_BREAK = std::is_same_v<FuncReturn, bool>;
    boost::container::small_vector<SurfaceId, 8> surfaces;
    ForEachPage(addr, size, [this, &surfaces, addr, size, func](u64 page) {
        const auto it = page_table.find(page);
        if (it == page_table.end()) {
            if constexpr (BOOL_BREAK) {
                return false;
            } else {
                return;
            }
        }
        for (const SurfaceId surface_id : it->second) {
            Surface& surface = slot_surfaces[surface_id];
            if (True(surface.flags & SurfaceFlagBits::Picked)) {
                continue;
            }
            if (!surface.Overlaps(addr, size)) {
                continue;
            }

            surface.flags |= SurfaceFlagBits::Picked;
            surfaces.push_back(surface_id);
            if constexpr (BOOL_BREAK) {
                if (func(surface_id, surface)) {
                    return true;
                }
            } else {
                func(surface_id, surface);
            }
        }
        if constexpr (BOOL_BREAK) {
            return false;
        }
    });
    for (const SurfaceId surface_id : surfaces) {
        slot_surfaces[surface_id].flags &= ~SurfaceFlagBits::Picked;
    }
}

template <class T>
template <MatchFlags find_flags>
SurfaceId RasterizerCache<T>::FindMatch(const SurfaceParams& params, ScaleMatch match_scale_type,
                                        std::optional<SurfaceInterval> validate_interval) {
    SurfaceId match_id{};
    bool match_valid = false;
    u32 match_scale = 0;
    u8 match_sample_count = 0;
    SurfaceInterval match_interval{};

    ForEachSurfaceInRegion(params.addr, params.size, [&](SurfaceId surface_id, Surface& surface) {
        const bool res_scale_matched = match_scale_type == ScaleMatch::Exact
                                           ? (params.res_scale == surface.res_scale)
                                           : (params.res_scale <= surface.res_scale);
        const bool sample_count_matched = match_scale_type == ScaleMatch::Exact
                                              ? (params.sample_count == surface.sample_count)
                                              : (params.sample_count <= surface.sample_count);
        const bool is_valid =
            True(find_flags & MatchFlags::Copy)
                ? true
                : surface.IsRegionValid(validate_interval.value_or(params.GetInterval()));

        auto IsMatch_Helper = [&](auto check_type, auto match_fn) {
            if (False(find_flags & check_type))
                return;

            bool matched;
            SurfaceInterval surface_interval;
            std::tie(matched, surface_interval) = match_fn();
            if (!matched)
                return;

            if (!res_scale_matched && match_scale_type != ScaleMatch::Ignore &&
                surface.type != SurfaceType::Fill)
                return;

            if (!sample_count_matched && match_scale_type != ScaleMatch::Ignore &&
                surface.type != SurfaceType::Fill)
                return;

            // Found a match, update only if this is better than the previous one
            auto UpdateMatch = [&] {
                match_id = surface_id;
                match_valid = is_valid;
                match_scale = surface.res_scale;
                match_sample_count = surface.sample_count;
                match_interval = surface_interval;
            };

            if (surface.res_scale > match_scale) {
                UpdateMatch();
                return;
            } else if (surface.res_scale < match_scale) {
                return;
            }

            if (surface.sample_count > match_sample_count) {
                UpdateMatch();
                return;
            } else if (surface.sample_count < match_sample_count) {
                return;
            }

            if (is_valid && !match_valid) {
                UpdateMatch();
                return;
            } else if (is_valid != match_valid) {
                return;
            }

            if (boost::icl::length(surface_interval) > boost::icl::length(match_interval)) {
                UpdateMatch();
            }
        };
        IsMatch_Helper(std::integral_constant<MatchFlags, MatchFlags::Exact>{}, [&] {
            return std::make_pair(surface.ExactMatch(params), surface.GetInterval());
        });
        IsMatch_Helper(std::integral_constant<MatchFlags, MatchFlags::SubRect>{}, [&] {
            return std::make_pair(surface.CanSubRect(params), surface.GetInterval());
        });
        // AzaharFrame sm3dltex: a replaced texture is never a source of the game's pixels for
        // another surface. Its image is the pack's, at the pack's size and maybe compressed: a
        // copy at the game's size took a corner of it, and from an ASTC or BC image into the
        // game's RGBA8 one is a copy between incompatible formats (raw blocks, at best). Super
        // Mario 3D Land's World 1-1 makes such a second surface over a replaced dirt path
        // texture. The memory under a replacement holds the game's pixels, so the other surface
        // is uploaded from it, and replaced in turn.
        IsMatch_Helper(std::integral_constant<MatchFlags, MatchFlags::Copy>{}, [&] {
            ASSERT(validate_interval);
            const SurfaceInterval copy_interval =
                surface.GetCopyableInterval(params.FromInterval(*validate_interval));
            const bool matched = !surface.IsCustom() &&
                                 boost::icl::length(copy_interval & *validate_interval) != 0 &&
                                 surface.CanCopy(params, copy_interval);
            return std::make_pair(matched, copy_interval);
        });
        IsMatch_Helper(std::integral_constant<MatchFlags, MatchFlags::Reinterpret>{}, [&] {
            ASSERT(validate_interval);
            const SurfaceInterval copy_interval =
                surface.GetCopyableInterval(params.FromInterval(*validate_interval));
            const bool matched = !surface.IsCustom() &&
                                 boost::icl::length(copy_interval & *validate_interval) != 0 &&
                                 surface.CanReinterpret(params);
            return std::make_pair(matched, copy_interval);
        });
        IsMatch_Helper(std::integral_constant<MatchFlags, MatchFlags::TexCopy>{}, [&] {
            return std::make_pair(surface.CanTexCopy(params), surface.GetInterval());
        });
    });
    return match_id;
}

template <class T>
void RasterizerCache<T>::ValidateSurface(SurfaceId surface_id, PAddr addr, u32 size) {
    if (size == 0) [[unlikely]] {
        return;
    }

    const SurfaceInterval validate_interval(addr, addr + size);
    SurfaceRegions validate_regions;
    u32 level = 0;
    SurfaceInterval level_interval{};
    {
        // Keep this reference out of the loop. A custom upload below can grow slot_surfaces
        Surface& surface = slot_surfaces[surface_id];
        if (surface.type == SurfaceType::Fill) {
            ASSERT_MSG(surface.IsRegionValid(validate_interval),
                       "Attempted to validate a non-valid fill surface");
            return;
        }

        validate_regions = surface.invalid_regions & validate_interval;
        if (validate_regions.empty()) {
            return;
        }
        level = surface.LevelOf(addr);
        level_interval = surface.LevelInterval(level);
    }

    auto notify_validated = [&](SurfaceInterval interval) {
        slot_surfaces[surface_id].MarkValid(interval);
        validate_regions.erase(interval);
    };

    const DebugScope scope{runtime, Common::Vec4f{0.f, 1.f, 0.f, 1.f},
                           "RasterizerCache::ValidateSurface (from {:#x} to {:#x})", addr,
                           addr + size};

    while (!validate_regions.empty()) {
        // A synchronous custom upload can grow slot_surfaces and invalidate Surface&
        Surface& surface = slot_surfaces[surface_id];

        // Take an invalid interval from the validation regions and clamp it
        // to the current level interval. If the interval is empty
        // then we have validated the entire level so move to the next.
        const auto interval = *validate_regions.begin() & level_interval;
        if (boost::icl::is_empty(interval)) {
            level_interval = surface.LevelInterval(++level);
            continue;
        }

        // Look for a valid surface to copy from.
        const SurfaceParams params = surface.FromInterval(interval);
        const SurfaceId copy_surface_id =
            FindMatch<MatchFlags::Copy>(params, ScaleMatch::Ignore, interval);
        if (copy_surface_id && copy_surface_id != surface_id) {
            Surface& copy_surface = slot_surfaces[copy_surface_id];
            const SurfaceInterval copy_interval = copy_surface.GetCopyableInterval(params);
            CopySurface(copy_surface, surface, copy_interval);
            notify_validated(copy_interval);
            continue;
        }

        // AzaharFrame xfergpu: the same memory seen at another stride (a display transfer's
        // halved output over the buffer it came from, a texture over a render target): copy it
        // between the strides here, at the scaled resolution, instead of the readback below or
        // the skip in ValidateByReinterpretation, which left the surface's old contents.
        if (const SurfaceRegions restrided =
                RestrideOnGpu(Settings::values.image_copy_accuracy.GetValue())
                    ? ValidateByRestride(surface_id, interval)
                    : SurfaceRegions{};
            !restrided.empty()) {
            for (const SurfaceInterval& part : restrided) {
                notify_validated(part);
            }
            continue;
        }

        // Try to find surface in cache with different format
        // that can can be reinterpreted to the requested format.
        if (ValidateByReinterpretation(surface, params, interval)) {
            notify_validated(interval);
            continue;
        }

        {
            const GpuPasses::ReadbackTally::Scope why{"validate"}; // AzaharFrame gpumerge
            FlushRegion(params.addr, params.size);
        }
        if (!use_custom_textures || !UploadCustomSurface(surface_id, interval)) {
            UploadSurface(slot_surfaces[surface_id], interval);
        }
        notify_validated(params.GetInterval());
    }

    // Filtered mipmaps often look really bad. We can achieve better quality by
    // generating them from the base level.
    Surface& surface = slot_surfaces[surface_id];
    // AzaharFrame: a custom texture with a stored mip chain keeps it
    const bool has_stored_mips = surface.IsCustom() && surface.material->HasStoredMips();
    if (surface.res_scale != 1 && level != 0 && !has_stored_mips) {
        runtime.GenerateMipmaps(surface);
    }
}

template <class T>
void RasterizerCache<T>::UploadSurface(Surface& surface, SurfaceInterval interval) {
    MICROPROFILE_SCOPE(RasterizerCache_UploadSurface);

    const SurfaceParams load_info = surface.FromInterval(interval);
    ASSERT(load_info.addr >= surface.addr && load_info.end <= surface.end);

    const auto staging = runtime.FindStaging(
        load_info.width * load_info.height * surface.GetInternalBytesPerPixel(), true);

    MemoryRef source_ptr = memory.GetPhysicalRef(load_info.addr);
    if (!source_ptr) [[unlikely]] {
        return;
    }

    const auto upload_data = source_ptr.GetWriteBytes(load_info.end - load_info.addr);
    DecodeTexture(load_info, load_info.addr, load_info.end, upload_data, staging.mapped,
                  runtime.NeedsConversion(surface));

    const bool should_dump = False(surface.flags & SurfaceFlagBits::Custom) &&
                             False(surface.flags & SurfaceFlagBits::RenderTarget);
    if (dump_textures && should_dump) {
        const u64 hash = ComputeHash(load_info, upload_data);
        const u32 level = surface.LevelOf(load_info.addr);
        custom_tex_manager.DumpTexture(load_info, level, upload_data, hash);
    }

    const BufferTextureCopy upload = {
        .buffer_offset = staging.offset,
        .buffer_size = staging.size,
        .texture_rect = surface.GetSubRect(load_info),
        .texture_level = surface.LevelOf(load_info.addr),
    };
    surface.Upload(upload, staging);
}

template <class T>
u64 RasterizerCache<T>::ComputeHash(const SurfaceParams& load_info, std::span<u8> upload_data) {
    if (!custom_tex_manager.UseNewHash()) {
        const u32 width = load_info.width;
        const u32 height = load_info.height;
        const u32 bpp = GetFormatBytesPerPixel(load_info.pixel_format);
        auto decoded = std::vector<u8>(width * height * bpp);
        DecodeTexture(load_info, load_info.addr, load_info.end, upload_data, decoded, false);
        return Common::ComputeHash64<Common::HashAlgo64::CityHash>(decoded.data(), decoded.size());
    } else {
        return CustomTexManager::NewHash(upload_data); // AzaharFrame kiuguns: one definition
    }
}

template <class T>
bool RasterizerCache<T>::UploadCustomSurface(SurfaceId surface_id, SurfaceInterval interval) {
    MICROPROFILE_SCOPE(RasterizerCache_UploadSurface);

    Surface& surface = slot_surfaces[surface_id];
    const SurfaceParams load_info = surface.FromInterval(interval);
    ASSERT(load_info.addr >= surface.addr && load_info.end <= surface.end);

    MemoryRef source_ptr = memory.GetPhysicalRef(load_info.addr);
    if (!source_ptr) [[unlikely]] {
        return false;
    }

    const auto upload_data = source_ptr.GetWriteBytes(load_info.end - load_info.addr);
    const u64 hash = ComputeHash(load_info, upload_data);

    const u32 level = surface.LevelOf(load_info.addr);
    Material* material = custom_tex_manager.GetMaterial(hash);

    if (!material) {
        return surface.IsCustom();
    }
    // AzaharFrame sm3dltex: a file for a later level, in a pack that skips mipmaps, is not used
    // (the base material's image brings its chain). True here would leave the game's pixels of
    // the level out while nothing writes it: until the base replacement's image takes the slot
    // (async loading without a finished preload: uploads are queued), or for good where it never
    // does (no base file, or a format the GPU cannot sample). Draws sampled whatever was in
    // memory. Super Mario 3D Land's 4K pack has such a file, for level 1 of a dirt path texture.
    // The game's level is uploaded unless the replacement is in already.
    if (level != 0 && custom_tex_manager.SkipMipmaps()) {
        custom_tex_manager.NoteUnusedLevelFile(*material, level);
        return surface.IsCustom();
    }
    // AzaharFrame: a format this GPU cannot sample (logged once at start) keeps the guest
    // texture. The format is known once the material was read, also after it was released
    const bool format_known =
        material->IsDecoded() ||
        (material->IsUnloaded() && material->format != CustomPixelFormat::Invalid);
    if (format_known && !runtime.SupportsCustomFormat(material->format)) {
        return false;
    }

    // Dump skips a surface that already has this flag, so set it before that upload
    surface.flags |= SurfaceFlagBits::Custom;

    // Decode finishes on a later frame, so the callback checks the slot again before uploading
    const SurfaceParams expected_surface = surface;

    const auto upload = [this, level, surface_id, material, expected_surface, load_info,
                         hash]() -> bool {
        // AzaharFrame: a file that failed to load leaves the guest texture
        if (!material->IsDecoded() || !slot_surfaces.contains(surface_id)) {
            return false;
        }

        // A live slot may now hold another texture, or this one may have been unregistered.
        // custom_format is left out of the compare because this upload is what sets it
        Surface& target = slot_surfaces[surface_id];
        const bool same_guest =
            target.addr == expected_surface.addr && target.end == expected_surface.end &&
            target.width == expected_surface.width && target.height == expected_surface.height &&
            target.stride == expected_surface.stride && target.levels == expected_surface.levels &&
            target.is_tiled == expected_surface.is_tiled &&
            target.texture_type == expected_surface.texture_type &&
            target.pixel_format == expected_surface.pixel_format;
        if (False(target.flags & SurfaceFlagBits::Registered) || !same_guest ||
            !runtime.SupportsCustomFormat(material->format)) {
            return false;
        }

        // Guest pixels can change without a new surface. Drop the material when they no longer
        // match the hash captured at queue time
        MemoryRef source_ptr = memory.GetPhysicalRef(load_info.addr);
        if (!source_ptr) {
            return false;
        }
        const auto upload_data = source_ptr.GetWriteBytes(load_info.end - load_info.addr);
        if (ComputeHash(load_info, upload_data) != hash) {
            return false;
        }

        // Each mip is its own material and only the base material may allocate the image. A mip
        // that arrives first would size that image to the mip
        if (level != 0) {
            if (!target.IsCustom()) {
                return false;
            }
            u32 mip_width = target.material->width >> level;
            u32 mip_height = target.material->height >> level;
            if (mip_width == 0) {
                mip_width = 1;
            }
            if (mip_height == 0) {
                mip_height = 1;
            }
            if (target.material != material &&
                (material->format != target.custom_format || material->width != mip_width ||
                 material->height != mip_height)) {
                return false;
            }
        }

        // Queuing set this flag on the old surface. Set it again for a surface that was
        // recreated with the same guest parameters before the image is replaced.
        target.flags |= SurfaceFlagBits::Custom;
        // A new base material replaces the image in this slot. The previous image is sentenced
        // and the page table keeps surface_id
        if (!target.IsCustom() || (level == 0 && target.material != material)) {
            // AzaharFrame texfilt: the replacement is made at its own size, never at the scale
            // a texture filter gave the guest texture (GetTextureSurface). The backends made a
            // second, scaled image for that scale and sampled it, but only the base image is
            // uploaded, so a filter turned every replaced texture black or into garbage. A pack
            // texture is high resolution already: no filter runs on it.
            SurfaceBase replacement{target};
            replacement.res_scale = 1;
            const auto image_start = std::chrono::steady_clock::now(); // AzaharFrame
            const SurfaceId old_id =
                slot_surfaces.swap_and_insert(surface_id, runtime, replacement, material);
            Common::StallTelemetry::Get().custom_image_us.fetch_add(
                static_cast<u64>(std::chrono::duration_cast<std::chrono::microseconds>(
                                     std::chrono::steady_clock::now() - image_start)
                                     .count()),
                std::memory_order_relaxed);
            Surface& replaced = slot_surfaces[old_id];
            replaced.flags &= ~SurfaceFlagBits::Registered;
            // The sentenced copy inherited the flag set above. A guest image is not custom
            if (!replaced.IsCustom()) {
                replaced.flags &= ~SurfaceFlagBits::Custom;
            }
            SentenceSurface(old_id);
        }

        // swap_and_insert can grow slot_surfaces, so the reference above may be dangling
        Surface& custom_surface = slot_surfaces[surface_id];
        custom_surface.UploadCustom(material, level);
        // AzaharFrame: DDS/KTX mip chains are uploaded as stored; compressed images cannot be
        // blitted into, so they are never generated
        // AzaharFrame texfilt: a base PNG makes the rest of the chain in a pack that keeps
        // mipmaps too. A level with a file of its own overwrites its generated level when it
        // uploads (after this one); a level without one was never written before, and showed
        // garbage at a distance
        if (level == 0 && !material->HasStoredMips()) {
            runtime.GenerateMipmaps(custom_surface);
        }
        return true;
    };
    return custom_tex_manager.Decode(material, std::move(upload));
}

template <class T>
void RasterizerCache<T>::DownloadSurface(Surface& surface, SurfaceInterval interval) {
    MICROPROFILE_SCOPE(RasterizerCache_DownloadSurface);

    const SurfaceParams flush_info = surface.FromInterval(interval);
    const u32 flush_start = boost::icl::first(interval);
    const u32 flush_end = boost::icl::last_next(interval);
    ASSERT(flush_start >= surface.addr && flush_end <= surface.end);

    const auto staging = runtime.FindStaging(
        flush_info.width * flush_info.height * surface.GetInternalBytesPerPixel(), false);

    const BufferTextureCopy download = {
        .buffer_offset = staging.offset,
        .buffer_size = staging.size,
        .texture_rect = surface.GetSubRect(flush_info),
        .texture_level = surface.LevelOf(flush_start),
    };
    if (GpuPasses::ReadbackTally::on.load(std::memory_order_relaxed)) { // AzaharFrame gpumerge
        GpuPasses::ReadbackTally::Get().Note({
            .addr = flush_start,
            .size = flush_end - flush_start,
            .format = static_cast<u8>(surface.pixel_format),
            .width = static_cast<u16>(surface.width),
            .height = static_cast<u16>(surface.height),
            .caller = GpuPasses::ReadbackTally::caller,
        });
    }
    surface.Download(download, staging);

    MemoryRef dest_ptr = memory.GetPhysicalRef(flush_start);
    if (!dest_ptr) [[unlikely]] {
        return;
    }

    const auto download_dest = dest_ptr.GetWriteBytes(flush_end - flush_start);
    EncodeTexture(flush_info, flush_start, flush_end, staging.mapped, download_dest,
                  runtime.NeedsConversion(surface));
}

template <class T>
void RasterizerCache<T>::DownloadFillSurface(Surface& surface, SurfaceInterval interval) {
    const u32 flush_start = boost::icl::first(interval);
    const u32 flush_end = boost::icl::last_next(interval);
    ASSERT(flush_start >= surface.addr && flush_end <= surface.end);

    MemoryRef dest_ptr = memory.GetPhysicalRef(surface.addr);
    if (!dest_ptr) [[unlikely]] {
        return;
    }

    const u32 start_offset = flush_start - surface.addr;
    const u32 end_offset =
        std::clamp(flush_end - surface.addr, 0u, static_cast<u32>(dest_ptr.GetSize()));
    const u32 coarse_start_offset = start_offset - (start_offset % surface.fill_size);
    const u32 backup_bytes = start_offset % surface.fill_size;

    std::array<u8, 4> backup_data;
    if (backup_bytes) {
        std::memcpy(backup_data.data(), &dest_ptr[coarse_start_offset], backup_bytes);
    }

    for (u32 offset = coarse_start_offset; offset < end_offset; offset += surface.fill_size) {
        std::memcpy(&dest_ptr[offset], &surface.fill_data[0],
                    std::min(surface.fill_size, end_offset - offset));
    }

    if (backup_bytes) {
        std::memcpy(&dest_ptr[coarse_start_offset], &backup_data[0], backup_bytes);
    }
}

template <class T>
SurfaceRegions RasterizerCache<T>::ValidateByRestride(SurfaceId surface_id,
                                                      const SurfaceInterval& interval) {
    SurfaceRegions validated;
    const auto usable = [](const Surface& s) {
        return (s.type == SurfaceType::Color || s.type == SurfaceType::Texture) &&
               s.levels == 1 && !s.IsCustom() && s.pixel_format != PixelFormat::Invalid;
    };
    if (!usable(slot_surfaces[surface_id])) {
        return validated;
    }

    // The source: a surface of the same pixel format and tiling, at least at this one's
    // resolution, that holds valid data in the interval at a tile-aligned offset from this one.
    // The highest resolution wins, then the most data.
    SurfaceId source_id{};
    u32 source_scale = 0;
    u32 source_length = 0;
    {
        const Surface& surface = slot_surfaces[surface_id];
        const u32 unit = surface.BytesInPixels(surface.is_tiled ? 64 : 1);
        ForEachSurfaceInRegion(
            boost::icl::first(interval), boost::icl::length(interval),
            [&](SurfaceId candidate_id, Surface& candidate) {
                if (candidate_id == surface_id || !usable(candidate) ||
                    candidate.pixel_format != surface.pixel_format ||
                    candidate.is_tiled != surface.is_tiled ||
                    candidate.res_scale < surface.res_scale ||
                    candidate.addr % unit != surface.addr % unit) {
                    return;
                }
                const SurfaceRegions valid =
                    SurfaceRegions{interval & candidate.GetInterval()} - candidate.invalid_regions;
                u32 length = 0;
                for (const SurfaceInterval& part : valid) {
                    length += boost::icl::length(part);
                }
                if (length != 0 && (candidate.res_scale > source_scale ||
                                    (candidate.res_scale == source_scale && length > source_length))) {
                    source_id = candidate_id;
                    source_scale = candidate.res_scale;
                    source_length = length;
                }
            });
    }
    if (!source_id) {
        return validated;
    }

    Surface& source = slot_surfaces[source_id];
    Surface& surface = slot_surfaces[surface_id];
    if (source.res_scale > surface.res_scale || source.sample_count > surface.sample_count) {
        surface.ScaleUp(std::max(source.res_scale, surface.res_scale),
                        std::max(source.sample_count, surface.sample_count));
    }

    const u32 rows = surface.is_tiled ? 8 : 1;
    const u32 unit = surface.BytesInPixels(surface.is_tiled ? 64 : 1);
    const u32 dst_row_bytes = surface.BytesInPixels(surface.stride * rows);
    const u32 src_row_bytes = source.BytesInPixels(source.stride * rows);
    const SurfaceRegions valid =
        SurfaceRegions{interval & source.GetInterval() & surface.GetInterval()} -
        source.invalid_regions;
    boost::container::small_vector<TextureCopy, 32> copies;
    for (const SurfaceInterval& part : valid) {
        const PAddr start =
            surface.addr + Common::AlignUp(boost::icl::first(part) - surface.addr, unit);
        const PAddr end =
            surface.addr + Common::AlignDown(boost::icl::last_next(part) - surface.addr, unit);
        if (start >= end) {
            continue;
        }
        ForEachRestrideChunk(start, end, surface.addr, dst_row_bytes, source.addr, src_row_bytes,
                             [&](u32 chunk_start, u32 chunk_end) {
                                 SurfaceParams piece = surface;
                                 piece.addr = chunk_start;
                                 piece.width = surface.PixelsInBytes(chunk_end - chunk_start) / rows;
                                 piece.height = rows;
                                 piece.stride = piece.width;
                                 piece.UpdateParams();
                                 const auto src_rect = source.GetScaledSubRect(piece);
                                 const auto dst_rect = surface.GetScaledSubRect(piece);
                                 copies.push_back(TextureCopy{
                                     .src_level = 0,
                                     .dst_level = 0,
                                     .src_offset = {src_rect.left, src_rect.bottom},
                                     .dst_offset = {dst_rect.left, dst_rect.bottom},
                                     .extent = {src_rect.GetWidth(), src_rect.GetHeight()},
                                 });
                                 validated += SurfaceInterval(chunk_start, chunk_end);
                             });
    }
    if (!copies.empty()) {
        runtime.CopyTextures(source, surface, copies);
    }
    return validated;
}

template <class T>
bool RasterizerCache<T>::ValidateByReinterpretation(Surface& surface, SurfaceParams params,
                                                    const SurfaceInterval& interval) {
    SurfaceId reinterpret_id =
        FindMatch<MatchFlags::Reinterpret>(params, ScaleMatch::Ignore, interval);
    if (reinterpret_id) {
        Surface& src_surface = slot_surfaces[reinterpret_id];
        const SurfaceInterval copy_interval = src_surface.GetCopyableInterval(params);
        if (boost::icl::is_empty(copy_interval & interval)) {
            return false;
        }
        const u32 res_scale = src_surface.res_scale;
        const u8 sample_count = src_surface.sample_count;
        if ((res_scale > surface.res_scale) || (sample_count > surface.sample_count)) {
            surface.ScaleUp(res_scale, sample_count);
        }
        const PAddr addr = boost::icl::lower(interval);
        const SurfaceParams copy_params = surface.FromInterval(copy_interval);
        const auto src_rect = src_surface.GetScaledSubRect(copy_params);
        const auto dst_rect = surface.GetScaledSubRect(copy_params);
        const TextureCopy reinterpret = {
            .src_level = src_surface.LevelOf(addr),
            .dst_level = surface.LevelOf(addr),
            .src_offset = {src_rect.left, src_rect.bottom},
            .dst_offset = {dst_rect.left, dst_rect.bottom},
            .extent = {src_rect.GetWidth(), src_rect.GetHeight()},
        };
        return runtime.Reinterpret(src_surface, surface, reinterpret);
    }

    bool has_invalid = false;
    const PAddr addr = boost::icl::lower(interval);
    const u32 size = boost::icl::length(interval);

    ForEachSurfaceInRegion(addr, size, [&](auto, auto& cached_surface) {
        if (cached_surface.pixel_format == PixelFormat::Invalid) {
            if (SpentFills::g_on.load(std::memory_order_relaxed) &&
                SpentFills::Spent(interval, cached_surface.GetInterval(),
                                  cached_surface.invalid_regions)) {
                return false;
            }
            has_invalid = true;
            return true;
        }
        return false;
    });

    if (has_invalid) {
        return false;
    }

    if (!boost::icl::contains(dirty_regions, interval)) {
        return false;
    }

    const auto it = dirty_regions.find(interval);
    if (it == dirty_regions.end() || !it->second) {
        return false;
    }

    return slot_surfaces[it->second].stride != surface.stride;
}

template <class T>
void RasterizerCache<T>::ClearAll(bool flush) {
    const auto flush_interval = PageMap::interval_type::right_open(0x0, 0xFFFFFFFF);
    // Force flush all surfaces from the cache
    if (flush) {
        FlushRegion(0x0, 0xFFFFFFFF);
    }
    // AzaharFrame savemem: every registered surface is unregistered (its pages unmarked) and goes
    // to the deletion queue, where the garbage collector frees it once the GPU is done with it, or
    // CreateSurface takes it back for the same texture. Clearing page_table alone (as before) left
    // the surfaces in slot_surfaces with their images until the cache was destroyed: every save
    // state (System::serialize calls ClearAll(true)) leaked the game's whole working set of
    // textures and render targets, and the game made it again after the save. On the Frame the
    // memory grew by hundreds of MB with each quick save until Stop Game.
    dirty_regions.clear();
    for (auto& [page, surfaces] : page_table) {
        while (!surfaces.empty()) {
            UnregisterSurface(surfaces.back());
        }
    }
    // Unmark all of the marked pages (nothing is left normally: UnregisterSurface unmarked them)
    for (auto& pair : RangeFromInterval(cached_pages, flush_interval)) {
        const auto interval = pair.first & flush_interval;

        const PAddr interval_start_addr = boost::icl::first(interval) << Memory::CITRA_PAGE_BITS;
        const PAddr interval_end_addr = boost::icl::last_next(interval) << Memory::CITRA_PAGE_BITS;
        const u32 interval_size = interval_end_addr - interval_start_addr;

        memory.RasterizerMarkRegionCached(interval_start_addr, interval_size, false);
    }

    // Remove the whole cache without really looking at it.
    cached_pages -= flush_interval;
    dirty_regions.clear();
    page_table.clear();
}

template <class T>
void RasterizerCache<T>::FlushRegion(PAddr addr, u32 size, SurfaceId flush_surface_id) {
    if (size == 0) [[unlikely]] {
        return;
    }

    const SurfaceInterval flush_interval(addr, addr + size);
    SurfaceRegions flushed_intervals;

    for (const auto& [region, surface_id] : RangeFromInterval(dirty_regions, flush_interval)) {
        if (flush_surface_id && surface_id != flush_surface_id) {
            continue;
        }

        // Small sizes imply that this most likely comes from the cpu, flush the entire region
        // the point is to avoid thousands of small writes every frame if the cpu decides to
        // access that region, anything higher than 8 you're guaranteed it comes from a service
        const auto interval = size <= 8 ? region : region & flush_interval;
        Surface& surface = slot_surfaces[surface_id];
        ASSERT_MSG(surface.IsRegionValid(interval), "Region owner has invalid regions");

        const DebugScope scope{runtime, Common::Vec4f{0.f, 0.f, 0.f, 1.f},
                               "RasterizerCache::FlushRegion (from {:#x} to {:#x})",
                               interval.lower(), interval.upper()};

        SCOPE_EXIT({ flushed_intervals += interval; });
        if (surface.type == SurfaceType::Fill) {
            DownloadFillSurface(surface, interval);
            continue;
        }

        // Download each requested level of the surface.
        const u32 start_level = surface.LevelOf(interval.lower());
        const u32 end_level = surface.LevelOf(interval.upper());
        for (u32 level = start_level; level <= end_level; level++) {
            const auto download_interval = interval & surface.LevelInterval(level);
            if (boost::icl::is_empty(download_interval)) {
                continue;
            }
            DownloadSurface(surface, download_interval);
        }
    }

    // Reset dirty regions
    dirty_regions -= flushed_intervals;
}

template <class T>
void RasterizerCache<T>::FlushAll() {
    FlushRegion(0, 0xFFFFFFFF);
}

template <class T>
void RasterizerCache<T>::InvalidateRegion(PAddr addr, u32 size, SurfaceId region_owner_id) {
    if (size == 0) [[unlikely]] {
        return;
    }

    const SurfaceInterval invalid_interval(addr, addr + size);

    if (region_owner_id) {
        Surface& region_owner = slot_surfaces[region_owner_id];
        ASSERT(region_owner.type != SurfaceType::Texture);
        ASSERT(addr >= region_owner.addr && addr + size <= region_owner.end);
        ASSERT(region_owner.width == region_owner.stride);
        region_owner.MarkValid(invalid_interval);
    }

    boost::container::small_vector<SurfaceId, 4> remove_surfaces;
    ForEachSurfaceInRegion(addr, size, [&](SurfaceId surface_id, Surface& surface) {
        if (surface_id == region_owner_id) {
            return;
        }
        // If the CPU is invalidating this region we want to remove it
        // to (likely) mark the memory pages as uncached
        if (!region_owner_id && size <= 8) {
            const GpuPasses::ReadbackTally::Scope why{"cpu write"}; // AzaharFrame gpumerge
            FlushRegion(surface.addr, surface.size, surface_id);
            remove_surfaces.push_back(surface_id);
            return;
        }
        const auto interval = surface.GetInterval() & invalid_interval;
        surface.MarkInvalid(interval);
        if (!surface.IsFullyInvalid()) {
            return;
        }
        remove_surfaces.push_back(surface_id);
    });

    if (region_owner_id) {
        dirty_regions.set({invalid_interval, region_owner_id});
    } else {
        dirty_regions.erase(invalid_interval);
    }

    for (const SurfaceId surface_id : remove_surfaces) {
        UnregisterSurface(surface_id);
    }
}

template <class T>
SurfaceId RasterizerCache<T>::CreateSurface(const SurfaceParams& params,
                                            const SurfaceFlagBits& initial_flags) {
    const SurfaceId surface_id = [&] {
        const u64 resource_recycle_tick = runtime.GetResourceRecycleTick();
        // Try to find a matching texture in the deletion queue
        const auto it = std::find_if(sentenced.begin(), sentenced.end(), [&](const auto& entry) {
            const Surface& surface = slot_surfaces[entry.surface_id];
            return
                // Only recycle the texture if:
                // The texture-runtime allows it to be reused
                (resource_recycle_tick > entry.resource_tick)
                // The surface parameters match the incoming texture
                && (surface == params)
                // Its resolution scale is equal or less than the incoming texture
                && (surface.res_scale <= params.res_scale)
                // Its sample count is equal or less than the incoming texture
                && (surface.sample_count <= params.sample_count);
        });
        // If a matching texture was found in the deletion queue, recycle it.
        if (it != sentenced.end()) {
            const SurfaceId surface_id = it->surface_id;
            sentenced.erase(it);
            // AzaharVR: a new use: what was noted about the old contents goes (the 3D features'
            // depth records, and that it was a render target, which keeps custom textures off it).
            Surface& recycled = slot_surfaces[surface_id];
            recycled.sky_clear_depth = 1.0f;
            recycled.depth_draws_w = 0;
            recycled.depth_draws_z = 0;
            recycled.depth_shown = false;
            recycled.flags &= ~SurfaceFlagBits::RenderTarget;
            return surface_id;
        }
        return slot_surfaces.insert(runtime, params, initial_flags);
    }();
    Surface& surface = slot_surfaces[surface_id];
    if ((params.res_scale > surface.res_scale) || (params.sample_count > surface.sample_count)) {
        // Texture is going to be upscaled, remove any previous framebuffer references
        RemoveFramebuffers(surface_id);
        surface.ScaleUp(params.res_scale, params.sample_count);
    }
    surface.MarkInvalid(surface.GetInterval());
    return surface_id;
}

template <class T>
void RasterizerCache<T>::RegisterSurface(SurfaceId surface_id) {
    Surface& surface = slot_surfaces[surface_id];
    ASSERT_MSG(False(surface.flags & SurfaceFlagBits::Registered),
               "Trying to register an already registered surface");

    surface.flags |= SurfaceFlagBits::Registered;
    UpdatePagesCachedCount(surface.addr, surface.size, 1);
    ForEachPage(surface.addr, surface.size,
                [this, surface_id](u64 page) { page_table[page].push_back(surface_id); });
}

template <class T>
void RasterizerCache<T>::UnregisterSurface(SurfaceId surface_id) {
    Surface& surface = slot_surfaces[surface_id];
    ASSERT_MSG(True(surface.flags & SurfaceFlagBits::Registered),
               "Trying to unregister an already unregistered surface");

    surface.flags &= ~SurfaceFlagBits::Registered;
    UpdatePagesCachedCount(surface.addr, surface.size, -1);
    ForEachPage(surface.addr, surface.size, [this, surface_id](u64 page) {
        const auto page_it = page_table.find(page);
        if (page_it == page_table.end()) {
            ASSERT_MSG(false, "Unregistering unregistered page=0x{:x}", page << CITRA_PAGEBITS);
            return;
        }
        std::vector<SurfaceId>& surfaces = page_it.value();
        const auto vector_it = std::find(surfaces.begin(), surfaces.end(), surface_id);
        if (vector_it == surfaces.end()) {
            ASSERT_MSG(false, "Unregistering unregistered surface in page=0x{:x}",
                       page << CITRA_PAGEBITS);
            return;
        }
        surfaces.erase(vector_it);
    });

    // AzaharVR passthrough: a surface that goes leaves the records it is in (they outlive it), and
    // a depth surface is first kept for the colour surfaces drawn with it: a fill of the whole
    // depth within the frame unregisters it here, and its clear reaches only the next surface.
    for (SkyPair& p : sky_pairs) {
        if (p.depth_id == surface_id) {
            KeepSky(p, "its surface goes");
            if constexpr (requires(Runtime& r) { r.GetTrueStereo(); }) {
                if (DepthShiftOn() || TrueThreeDOn()) {
                    runtime.GetTrueStereo().KeepDepth(surface, "depth surface goes");
                }
            }
            p.depth_id = {};
        }
        if (p.color_id == surface_id) {
            p.color_id = {};
        }
    }
    if constexpr (requires(Runtime& r) { r.GetSkyMask(); }) {
        runtime.GetSkyMask().Forget(surface_id.index);
    }
    if constexpr (requires(Runtime& r) { r.GetDepthShift(); }) { // Next-gen 3D
        runtime.GetDepthShift().Forget(surface_id.index);
    }
    if constexpr (requires(Runtime& r) { r.GetTrueStereo(); }) { // Next-gen 3D
        runtime.GetTrueStereo().Forget(surface, surface_id);
    }

    if (surface.type != SurfaceType::Fill) {
        RemoveTextureCubeFace(surface_id);
        SentenceSurface(surface_id);
        return;
    }

    slot_surfaces.erase(surface_id);
}

template <class T>
void RasterizerCache<T>::UnregisterAll() {
    FlushAll();
    sky_pairs.clear(); // AzaharVR passthrough: nothing to keep when everything goes
    for (auto& [page, surfaces] : page_table) {
        while (!surfaces.empty()) {
            UnregisterSurface(surfaces.back());
        }
    }
    runtime.Finish();
    RunGarbageCollector(true);
}

template <class T>
void RasterizerCache<T>::UpdatePagesCachedCount(PAddr addr, u32 size, int delta) {
    const u32 num_pages =
        ((addr + size - 1) >> Memory::CITRA_PAGE_BITS) - (addr >> Memory::CITRA_PAGE_BITS) + 1;
    const u32 page_start = addr >> Memory::CITRA_PAGE_BITS;
    const u32 page_end = page_start + num_pages;

    // Interval maps will erase segments if count reaches 0, so if delta is negative we have to
    // subtract after iterating
    const auto pages_interval = PageMap::interval_type::right_open(page_start, page_end);
    if (delta > 0) {
        cached_pages.add({pages_interval, delta});
    }

    for (const auto& pair : RangeFromInterval(cached_pages, pages_interval)) {
        const auto interval = pair.first & pages_interval;
        const int count = pair.second;

        const PAddr interval_start_addr = boost::icl::first(interval) << Memory::CITRA_PAGE_BITS;
        const PAddr interval_end_addr = boost::icl::last_next(interval) << Memory::CITRA_PAGE_BITS;
        const u32 interval_size = interval_end_addr - interval_start_addr;

        if (delta > 0 && count == delta) {
            memory.RasterizerMarkRegionCached(interval_start_addr, interval_size, true);
        } else if (delta < 0 && count == -delta) {
            memory.RasterizerMarkRegionCached(interval_start_addr, interval_size, false);
        } else {
            ASSERT(count >= 0);
        }
    }

    if (delta < 0) {
        cached_pages.add({pages_interval, delta});
    }
}

} // namespace VideoCore
