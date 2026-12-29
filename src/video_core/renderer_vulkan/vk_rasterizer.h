// Copyright 2022-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#pragma once

#include "video_core/kiu_clear.h" // AzaharFrame kiuhs3
#include "video_core/kiu_powers.h" // AzaharFrame kiupowers
#include "video_core/renderer_vulkan/vk_kiu_hud_fade.h" // AzaharFrame kiuhs3a
#include "video_core/kiu_sky.h"                     // AzaharVR
#include "video_core/renderer_vulkan/vk_kiu_sky.h" // AzaharVR
#include "video_core/renderer_vulkan/vk_kiu_talk.h" // AzaharFrame kiutalk
#include "video_core/renderer_vulkan/vk_kiu_hud2.h" // AzaharFrame kiuhud2
#include "video_core/rasterizer_accelerated.h"
#include "video_core/renderer_vulkan/vk_descriptor_update_queue.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/renderer_vulkan/vk_render_manager.h"
#include "video_core/renderer_vulkan/vk_stream_buffer.h"
#include "video_core/renderer_vulkan/vk_texture_runtime.h"
#include "video_core/vr_sky_draw.h" // Next-gen 3D

namespace Frontend {
class EmuWindow;
}

namespace VideoCore {
class CustomTexManager;
class RendererBase;
} // namespace VideoCore

namespace Pica {
struct DisplayTransferConfig;
struct MemoryFillConfig;
struct FramebufferConfig;
} // namespace Pica

namespace Vulkan {

struct ScreenInfo;

class Instance;
class Scheduler;
class RenderManager;

class RasterizerVulkan : public VideoCore::RasterizerAccelerated {
public:
    explicit RasterizerVulkan(Memory::MemorySystem& memory, Pica::PicaCore& pica,
                              VideoCore::CustomTexManager& custom_tex_manager,
                              VideoCore::RendererBase& renderer, Frontend::EmuWindow& emu_window,
                              const Instance& instance, Scheduler& scheduler,
                              RenderManager& renderpass_cache, DescriptorUpdateQueue& update_queue,
                              u32 image_count);
    ~RasterizerVulkan() override;

    void TickFrame();
    void LoadDefaultDiskResources(const std::atomic_bool& stop_loading,
                                  const VideoCore::DiskResourceLoadCallback& callback) override;

    void DrawTriangles() override;
    void FlushAll() override;
    void FlushRegion(PAddr addr, u32 size) override;
    void InvalidateRegion(PAddr addr, u32 size) override;
    void FlushAndInvalidateRegion(PAddr addr, u32 size) override;
    void ClearAll(bool flush) override;
    bool AccelerateDisplayTransfer(const Pica::DisplayTransferConfig& config) override;
    bool AccelerateTextureCopy(const Pica::DisplayTransferConfig& config) override;
    bool AccelerateFill(const Pica::MemoryFillConfig& config) override;
    bool AccelerateDisplay(const Pica::FramebufferConfig& config, PAddr framebuffer_addr,
                           u32 pixel_stride, ScreenInfo& screen_info);
    bool AccelerateDrawBatch(bool is_indexed) override;

    /// Switches the disk resources to the specified title
    void SwitchDiskResources(u64 title_id) override;

    /// Persists the driver pipeline cache to disk (see RendererBase::SaveDiskCaches)
    void SaveDiskCaches() {
        pipeline_cache.SaveDriverPipelineDiskCache();
    }
    bool DiskResourcesLoadCrashed(u64 title_id) override;

    /// AzaharFrame kiupowers: the power bar's sprites of the game's last bottom screen, and their
    /// textures, in the order the sprites name them (video_core/kiu_powers.h).
    bool KiuPowersFresh() const { // the game still draws them (it draws every other frame)
        return powers_tick - powers_drawn <= 6;
    }
    const std::vector<VideoCore::KiuPowers::Sprite>& KiuPowersSprites() const {
        return powers_sprites;
    }
    /// AzaharVR passthrough: See-Through Sky's masks (vk_sky_mask.h)
    SkyMask& GetSkyMask() {
        return runtime.GetSkyMask();
    }
    template <typename F>
    void KiuPowersTextures(F&& each) {
        if (!KiuPowersFresh()) {
            return;
        }
        for (const auto& texture : powers_textures) {
            Surface& surface = res_cache.GetTextureSurface(texture);
            each(surface.ImageView(), res_cache.GetSampler(texture.config).Handle());
        }
    }

    /// AzaharFrame kiutalk: the talk's portraits and illustrations, and their textures in the order
    /// the sprites name them.
    const KiuTalkDraws& KiuTalk() const {
        return kiu_talk;
    }
    template <typename F>
    void KiuTalkTextures(F&& each) {
        if (!kiu_talk.Fresh()) {
            return;
        }
        for (const auto& texture : kiu_talk.Textures()) {
            Surface& surface = res_cache.GetTextureSurface(texture);
            each(surface.ImageView(), res_cache.GetSampler(texture.config).Handle());
        }
    }

    /// AzaharFrame kiuhud2: the bottom screen's HUD pieces' draws, and their textures in the order
    /// the sprites name them.
    const KiuHud2Draws& KiuHud2() const {
        return kiu_hud2;
    }
    template <typename F>
    void KiuHud2Textures(F&& each) {
        if (!kiu_hud2.Fresh()) {
            return;
        }
        for (const auto& texture : kiu_hud2.Textures()) {
            Surface& surface = res_cache.GetTextureSurface(texture);
            each(surface.ImageView(), res_cache.GetSampler(texture.config).Handle());
        }
    }

private:
    /// AzaharFrame kiupowers: keeps the bar's quads of a draw of the bottom screen.
    void NoteKiuPowersDraw();
    /// AzaharFrame kiuhs3: the picture's colour cleared before its first world draw (kiu_clear.h), in the
    /// render pass just begun.
    void ClearKiuPicture(bool world, const Common::Rectangle<u32>& rect);
    /// AzaharVR: after a draw into a cleared picture: the sky's colour noted and now and then
    /// sampled (kiu_sky.h).
    void NoteKiuSky(bool sky, const Framebuffer* framebuffer, const Common::Rectangle<u32>& rect);
    /// AzaharVR: whether this draw may be a sky (kiu_sky.h Candidate).
    bool KiuSkyDraw() const;
    /// AzaharVR: at a picture's first draw through the world's camera, before its pass begins: the
    /// sky kept (its textures copied now), or the one kept for this eye made ready to draw first.
    VideoCore::KiuSky::Step KiuSkyBefore(bool is_indexed, PAddr colour, PAddr depth);
    /// AzaharVR: whether this candidate's shape is a sky's (kiu_sky.h LooksLikeSky), logged.
    bool KiuSkyShape(bool is_indexed, PAddr colour, bool first);
    /// AzaharVR: a later draw of a picture that began with its sky: one of the sky's layers (its
    /// textures copied now), kept too.
    VideoCore::KiuSky::Step KiuSkyLayer(bool is_indexed, PAddr colour);
    /// AzaharVR: the draw being set up's textures copied for `slot`'s layer `layer`; false if one
    /// cannot be.
    bool KiuSkyCopyTextures(u32 slot, u32 layer);
    /// AzaharVR: the kept sky's data uploaded for this picture (its camera this draw's).
    bool KiuSkyPrepare(u32 slot);
    /// AzaharVR: the kept sky and its layers drawn, in the pass just begun, after the clear.
    void KiuSkyReplay(const Common::Rectangle<s32>& viewport, const Common::Rectangle<u32>& scissor);
    /// AzaharVR: the sky (or its layer) just drawn kept for its eye.
    void KiuSkyKeep(bool is_indexed);
    /// Next-gen 3D: True 3D (vk_true_stereo.h). After a draw: the same draw into the right eyes of
    /// its framebuffer when it draws into a target, else the right eyes it wrote past are stale.
    void DrawRightEye(const Framebuffer* framebuffer, const Common::Rectangle<u32>& draw_rect);
    /// Before a draw: Window Parallax with True 3D. A draw that gets a right eye moves its left
    /// (the game's own) by the head's sideways move too (vr_depth_shift.h g_holo_frame, in eyes' shifts),
    /// through the same vertex shift as the right eye's (glsl_shader_gen.cpp EyeShift); 0 otherwise.
    void SyncLeftEyeShift(const Framebuffer* framebuffer);
    /// Before a draw: when the draws into a source (vk_true_stereo.h MarkSource) end, its depth
    /// gives the convergence (DepthShift::ProbeScene).
    void EyeSceneProbe(const Framebuffer* framebuffer, const Common::Rectangle<u32>& draw_rect,
                       u32 vertex_count, bool is_world);
    /// HUD Depth's shift of a flat vertex in this draw (vr_hud_spacing.h), NDC across; True 3D's
    /// right eye with `right_draw`.
    float HudShiftFor(const Framebuffer* framebuffer, bool right_draw);
    /// A texture unit's image and sampler, kept for DrawRightEye. `copy`: the surface's copy view.
    void EyeUnit(vk::DescriptorSet set, u32 unit, vk::ImageView view, vk::Sampler sampler,
                 VideoCore::SurfaceId surface = {}, bool copy = false);
    /// AzaharVR: every kept sky dropped.
    void KiuSkyDrop();

    /// Syncs pipeline state from PICA registers
    void SyncDrawState();

    /// Syncs and uploads the lighting, fog and proctex LUTs
    void SyncAndUploadLUTs();
    void SyncAndUploadLUTsLF();

    /// Syncs all enabled PICA texture units
    void SyncTextureUnits(const Framebuffer* framebuffer);

    /// Syncs all utility textures in the fragment shader.
    void SyncUtilityTextures(const Framebuffer* framebuffer);

    /// Binds the PICA shadow cube required for shadow mapping
    void BindShadowCube(const Pica::TexturingRegs::FullTextureConfig& texture,
                        vk::DescriptorSet texture_set);

    /// Binds a texture cube to texture unit 0
    void BindTextureCube(const Pica::TexturingRegs::FullTextureConfig& texture,
                         vk::DescriptorSet texture_set);

    /// Upload the uniform blocks to the uniform buffer object
    void UploadUniforms(bool accelerate_draw);

    /// Generic draw function for DrawTriangles and AccelerateDrawBatch
    bool Draw(bool accelerate, bool is_indexed);

    /// Internal implementation for AccelerateDrawBatch
    bool AccelerateDrawBatchInternal(bool is_indexed);

    /// Setup index array for AccelerateDrawBatch
    void SetupIndexArray();

    /// Setup vertex array for AccelerateDrawBatch
    void SetupVertexArray();

    /// Setup the fixed attribute emulation in vulkan
    void SetupFixedAttribs();

    /// Setup vertex shader for AccelerateDrawBatch
    bool SetupVertexShader();

    /// Setup geometry shader for AccelerateDrawBatch
    bool SetupGeometryShader();

    /// Creates the vertex layout struct used for software shader pipelines
    void MakeSoftwareVertexLayout();

private:
    const Instance& instance;
    Scheduler& scheduler;
    RenderManager& renderpass_cache;
    DescriptorUpdateQueue& update_queue;
    PipelineCache pipeline_cache;
    TextureRuntime runtime;
    RasterizerCache res_cache;

    VertexLayout software_layout;
    std::array<u32, 16> binding_offsets{};
    std::array<bool, 16> enable_attributes{};
    std::array<vk::Buffer, 16> vertex_buffers;
    VertexArrayInfo vertex_info;
    PipelineInfo pipeline_info{};

    StreamBuffer stream_buffer;     ///< Vertex+Index buffer
    StreamBuffer uniform_buffer;    ///< Uniform buffer
    StreamBuffer texture_buffer;    ///< Texture buffer
    StreamBuffer texture_lf_buffer; ///< Texture Light-Fog buffer
    vk::UniqueBufferView texture_lf_view;
    vk::UniqueBufferView texture_rg_view;
    vk::UniqueBufferView texture_rgba_view;
    vk::DeviceSize uniform_buffer_alignment;
    u32 uniform_size_aligned_vs_pica;
    u32 uniform_size_aligned_vs;
    u32 uniform_size_aligned_fs;
    bool async_shaders{false};
    // AzaharFrame kiupowers
    std::vector<VideoCore::KiuPowers::Sprite> powers_sprites;
    std::vector<Pica::TexturingRegs::FullTextureConfig> powers_textures;
    u64 powers_tick = 0, powers_drawn = 0; ///< TickFrames; the one of the sprites' last draw
    u32 powers_offset = UINT32_MAX;        ///< the last draw's place in the batch's indices
    static constexpr std::size_t kMostPowersSprites = 64; ///< the bar has 25
    VideoCore::KiuClear::Pictures kiu_pictures; ///< AzaharFrame kiuhs3
    KiuTalkDraws kiu_talk; ///< AzaharFrame kiutalk
    KiuHud2Draws kiu_hud2; ///< AzaharFrame kiuhud2
    KiuHudFade kiu_hud_fade; ///< AzaharFrame kiuhs3a
    /// AzaharFrame gpumerge: the images the draw being set up samples (RenderManager::Sampling).
    std::array<vk::Image, 24> sampled{};
    u32 num_sampled = 0;
    void NoteSampled(const Surface& surface) {
        for (const vk::Image image : {surface.Image(Type::Base), surface.Image(Type::Scaled)}) {
            if (image && num_sampled < sampled.size()) {
                sampled[num_sampled++] = image;
            }
        }
    }
    KiuSkySampler kiu_sky_sampler;  ///< AzaharVR: the sky's colour (kiu_sky.h)
    VideoCore::KiuSky::Hold kiu_sky; ///< AzaharVR
    bool kiu_sky_only = false; ///< AzaharVR: the picture cleared last holds only sky so far
    // AzaharVR: the real sky drawn again where the game leaves it out (kiu_sky.h).
    struct KiuSkyUnit {
        enum class Kind : u8 { Off, Plain, Other };
        Kind kind = Kind::Off;
        vk::Sampler sampler{};
    };
    std::array<KiuSkyUnit, 3> kiu_sky_units{}; ///< the draw being set up's (SyncTextureUnits)
    bool kiu_sky_unit3 = false;                ///< its blend emulation's copy bound
    std::array<u32, 16> binding_sizes{};      ///< SetupVertexArray's, with binding_offsets
    u32 index_offset_now = 0, index_size_now = 0; ///< SetupIndexArray's
    vk::IndexType index_type_now = vk::IndexType::eUint16;
    bool draw_recorded = false; ///< AccelerateDrawBatchInternal recorded its draw
    /// Next-gen 3D: the draw just recorded, for True 3D's right eye (DrawRightEye)
    struct EyeDraw {
        bool valid = false;
        bool software = false;
        bool is_indexed = false;
        u32 vertex_count = 0;
        s32 vertex_offset = 0;
        u32 binding_count = 0;
        std::array<u32, 16> bindings{};
        u64 software_offset = 0;
    } eye_draw;
    struct EyeUnitBound {
        bool bound = false;
        vk::ImageView view;
        vk::Sampler sampler;
        VideoCore::SurfaceId surface{}; ///< an id: the next unit's lookup can move the surfaces
        bool copy = false;
    };
    std::array<EyeUnitBound, 4> eye_units{}; ///< SyncTextureUnits's, units 0-3
    float parallax_holo = 0.0f; ///< SyncLeftEyeShift's Window Parallax, for this draw's right eye
    VideoCore::SkyDraw::Pictures sky_pictures; ///< True 3D: what tells the sky's draws
    bool sky_draw = false;                     ///< this draw is the sky: at the far plane
    bool eye_units_ok = true;                ///< false: a cube unit (not bound again)
    VideoCore::KiuSky::Ages kiu_sky_ages;
    static constexpr u32 kKiuSkyLayers = 6; ///< the sky and up to five layers
    std::array<std::array<KiuSkyKept, kKiuSkyLayers>, VideoCore::KiuSky::Ages::kSlots>
        kiu_sky_kept{};
    std::array<u32, VideoCore::KiuSky::Ages::kSlots> kiu_sky_layers{}; ///< kept per slot
    u32 kiu_sky_layer = 0;   ///< the one KiuSkyKeep keeps (0: the sky)
    PAddr kiu_sky_open = 0;  ///< the picture whose sky was kept: its layers are kept too
    VideoCore::KiuSky::Seen kiu_sky_seen;
    KiuSkyTextures kiu_sky_textures;
    VideoCore::KiuSky::Step kiu_sky_step = VideoCore::KiuSky::Step::None;
    u32 kiu_sky_slot = 0;
    std::array<s32, 3> kiu_sky_copies{-1, -1, -1};
    std::array<u32, VideoCore::KiuSky::Ages::kSlots> kiu_sky_replays{}; ///< this gap's, per slot
    struct KiuSkyReplayData {
        PipelineInfo info{};
        std::array<u32, 16> bindings{};
        u32 binding_count = 0;
        u32 index_offset = 0;
        std::array<vk::DescriptorSet, 3> sets{};
        std::array<u32, 3> offsets{};
        bool ready = false;
    };
    std::array<KiuSkyReplayData, kKiuSkyLayers> kiu_sky_replay{};
    struct ActivePass {
        PAddr color_addr{};
        PAddr depth_addr{};
        u32 width{};
        u32 height{};
        Pica::FramebufferRegs::ColorFormat color_format{};
        Pica::FramebufferRegs::DepthFormat depth_format{};
    } active_pass;
};

} // namespace Vulkan
