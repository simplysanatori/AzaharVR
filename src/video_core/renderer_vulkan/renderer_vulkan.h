// Copyright 2023-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#pragma once

#include <chrono> // AzaharFrame
#include "common/common_types.h"
#include "common/math_util.h"
#include "video_core/renderer_base.h"
#ifdef HAVE_LIBRETRO
#include "citra_libretro/libretro_vk.h"
#else
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_present_window.h"
#include "video_core/renderer_vulkan/vk_xr_target.h" // AzaharFrame
#endif
#include "video_core/renderer_vulkan/vk_post_process.h"
#include "video_core/renderer_vulkan/vk_rasterizer.h"
#include "video_core/renderer_vulkan/vk_render_manager.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"

namespace Core {
class System;
}

namespace Memory {
class MemorySystem;
}

namespace Pica {
class PicaCore;
}

namespace Layout {
struct FramebufferLayout;
}

namespace VideoCore {
class GPU;
}

namespace Vulkan {

struct TextureInfo {
    u32 width;
    u32 height;
    Pica::PixelFormat format;
    vk::Image image;
    vk::ImageView image_view;
    VmaAllocation allocation;
};

struct ScreenInfo {
    TextureInfo texture;
    Common::Rectangle<f32> texcoords;
    vk::ImageView image_view;
    vk::ImageView sky_mask; ///< AzaharVR passthrough: See-Through Sky's mask, or null
    /// Next-gen 3D: Depth Shift's left and right pictures of this one, or null
    std::array<vk::ImageView, 2> shifted{};
};

struct PresentUniformData {
    std::array<f32, 4 * 4> modelview;
    Common::Vec4f i_resolution;
    Common::Vec4f o_resolution;
    int screen_id_l = 0;
    int screen_id_r = 0;
    int layer = 0;
    int reverse_interlaced = 0;
};
static_assert(sizeof(PresentUniformData) == 112,
              "PresentUniformData does not structure in shader!");

class RendererVulkan : public VideoCore::RendererBase {
    static constexpr std::size_t PRESENT_PIPELINES = 3;

public:
    explicit RendererVulkan(Core::System& system, Pica::PicaCore& pica, Frontend::EmuWindow& window,
                            Frontend::EmuWindow* secondary_window);
    ~RendererVulkan() override;

    [[nodiscard]] VideoCore::RasterizerInterface* Rasterizer() override {
        return &rasterizer;
    }

    void NotifySurfaceChanged(bool second) override;

    void SwapBuffers() override;
    void TryPresent(int timeout_ms, bool is_secondary) override {}

    void SaveDiskCaches() override {
        rasterizer.SaveDiskCaches();
    }

private:
    void ReloadPipeline(Settings::StereoRenderOption render_3d);
    void CompileShaders();
    void BuildLayouts();
    void BuildPipelines();
    void ConfigureFramebufferTexture(TextureInfo& texture,
                                     const Pica::FramebufferConfig& framebuffer);
    void ConfigureRenderPipeline();
    void PrepareRendertarget();
    void LimitFramesAheadOfGpu() override;
    /// AzaharFrame: VR waits for the VBlank before the last one's work, whatever the setting says:
    /// its pacing relies on the GPU never being further behind.
    void LimitXrFramesAheadOfGpu();
    void RenderScreenshot();
    void RenderScreenshotWithStagingCopy();
    bool TryRenderScreenshotWithHostMemory();
    void PrepareDraw(Frame* frame, const Layout::FramebufferLayout& layout);
    void RenderToWindow(PresentWindow& window, const Layout::FramebufferLayout& layout,
                        bool flipped);
#ifndef HAVE_LIBRETRO
    bool RenderToXr(); // AzaharFrame: renderer_vulkan_xr.cpp; true: drew and submitted
    bool HeldAfterLoad() const; // AzaharVR: video_core/load_hold.h
    /// AzaharFrame kiupowers: the power bar's sprites into the strip (in the bottom screen's pass).
    void DrawKiuPowers(u32 width, u32 height, float alpha);
    /// AzaharFrame kiutalk: renderer_vulkan_kiu_talk.cpp.
    void PrepareKiuTalk();
    void DrawKiuTalk(u32 width, u32 height, float dim, float alpha, vk::DescriptorSet picture);
    void PrepareKiuHud2(); ///< AzaharFrame kiuhud2
    void DrawKiuHud2(u32 width, u32 height, vk::DescriptorSet picture); ///< AzaharFrame kiuhud2
    bool XrShowsScreens() const; // AzaharFrame: the headset shows the screens (no window)
#endif

    void DrawScreens(Frame* frame, const Layout::FramebufferLayout& layout, bool flipped);
    void DrawBottomScreen(const Layout::FramebufferLayout& layout,
                          const Common::Rectangle<u32>& bottom_screen);

    void DrawTopScreen(const Layout::FramebufferLayout& layout,
                       const Common::Rectangle<u32>& top_screen);
    void DrawSingleScreen(u32 screen_id, float x, float y, float w, float h,
                          Layout::DisplayOrientation orientation);
    void DrawSingleScreenStereo(u32 screen_id_l, u32 screen_id_r, float x, float y, float w,
                                float h, Layout::DisplayOrientation orientation);

    void ApplySecondLayerOpacity(float alpha);

    void DrawCursor(const Layout::FramebufferLayout& layout);

    void LoadFBToScreenInfo(const Pica::FramebufferConfig& framebuffer, ScreenInfo& screen_info,
                            bool right_eye);
    void FillScreen(Common::Vec3<u8> color, const TextureInfo& texture);

private:
    Memory::MemorySystem& memory;
    Pica::PicaCore& pica;

#ifdef HAVE_LIBRETRO
    LibRetroVKInstance instance;
#else
    Instance instance;
#endif
    Scheduler scheduler;
#ifndef HAVE_LIBRETRO
    XrQueueRegistration xr_queue_registration{instance, scheduler}; // AzaharFrame
#endif
    RenderManager renderpass_cache;
    PresentWindow main_present_window;
    StreamBuffer vertex_buffer;
    DescriptorUpdateQueue update_queue;
    RasterizerVulkan rasterizer;
    std::unique_ptr<PresentWindow> secondary_present_window_ptr;
    DescriptorHeap present_heap;
    vk::UniquePipelineLayout present_pipeline_layout;
    std::array<vk::Pipeline, PRESENT_PIPELINES> present_pipelines;
    std::array<vk::ShaderModule, PRESENT_PIPELINES> present_shaders;
    std::array<vk::Sampler, 2> present_samplers;
    vk::ShaderModule present_vertex_shader;
    u32 current_pipeline = 0;

    std::array<ScreenInfo, 3> screen_infos{};
    struct PostTarget {
        vk::Image image{};
        VmaAllocation alloc{};
        vk::ImageView view{};
        vk::Framebuffer framebuffer{};
        u32 width = 0;
        u32 height = 0;
    };
    std::unique_ptr<PostProcess> post_process;
    std::array<PostTarget, 3> sr_targets{};
    std::array<PostTarget, 3> post_targets{};
    u32 post_frame_count = 0;
    PresentUniformData draw_info{};
    std::vector<vk::DescriptorSet> xr_sprite_sets; ///< AzaharFrame kiupowers: by texture
    vk::ClearColorValue clear_color{};

    vk::ShaderModule cursor_vertex_shader{};
    vk::ShaderModule cursor_fragment_shader{};
    vk::Pipeline cursor_pipeline{};
    vk::UniquePipelineLayout cursor_pipeline_layout{};
    bool isSecondaryWindow;
    bool secondaryWindowEnabled;
    bool screenRendered;
    u64 previous_frame_tick{}; // AzaharFrame: LimitXrFramesAheadOfGpu's, by VBlank
#ifndef HAVE_LIBRETRO
    // AzaharFrame kiutalk
    std::unique_ptr<KiuTalkPass> kiu_talk_pass;
    u64 kiu_talk_generation = 0;
    std::vector<vk::DescriptorSet> kiu_talk_sets; ///< by texture
    VideoCore::KiuTalk::Choice kiu_talk_choice;
    bool kiu_talk_card = false;
    // AzaharFrame kiuhud2: the pieces' sprites' pipelines and textures
    std::unique_ptr<KiuTalkPass> kiu_hud2_pass;
    u64 kiu_hud2_generation = 0;
    std::vector<vk::DescriptorSet> kiu_hud2_sets; ///< by texture
    std::unique_ptr<XrPresentTarget> xr_target; // AzaharFrame
    u64 xr_target_generation = 0;               // AzaharFrame: of the swapchains it uses
    std::chrono::steady_clock::time_point xr_window_alive{}; // AzaharFrame: last window present in VR
#endif
    u64 previous_game_frame_tick{};
};

} // namespace Vulkan
