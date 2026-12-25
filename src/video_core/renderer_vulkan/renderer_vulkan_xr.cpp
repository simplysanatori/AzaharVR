// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame: RendererVulkan::RenderToXr, called from SwapBuffers after the
// window was drawn. Draws each of the three screens full size into its own XR
// swapchain image (top-left eye, top-right eye, bottom), or into spill slots while
// those are still in use, submits once, and hands the frame to the handoff thread
// (vk_xr_target.cpp, vk_xr_handoff.h), which releases the images to the runtime
// once the GPU is done. Nothing here waits for the XR side.

#include <algorithm>
#include <utility>

#include "common/debug_stall.h"
#include "common/logging/log.h"
#include "common/settings.h"
#include "video_core/renderer_vulkan/renderer_vulkan.h"
#include "video_core/vr_see_through.h" // AzaharVR passthrough
#include "video_core/kiu_powers.h" // AzaharFrame kiupowers
#include "video_core/kiu_hud2.h"   // AzaharFrame kiuhud2
#include "video_core/load_hold.h"  // AzaharVR
#include "video_core/pica/pica_core.h"
#include "video_core/vr_immersive.h" // AzaharFrame doubling
#include "video_core/vulkan_hooks.h"
#include "video_core/xr_layer_limit.h" // AzaharVR xrlimit

namespace Vulkan {

namespace {

// Native sizes of the 3DS screens (landscape).
constexpr u32 kTopWidth = 400;
constexpr u32 kBottomWidth = 320;
constexpr u32 kScreenHeight = 240;
// SteamVR on the Frame downsamples layers wider than 3458 px: 8x (3200) at most.
constexpr u32 kMaxScale = 8;

std::array<f32, 4 * 4> Orthographic(u32 width, u32 height) {
    // clang-format off
    return {2.f / width, 0.f,          0.f, -1.f,
            0.f,         2.f / height, 0.f, -1.f,
            0.f,         0.f,          1.f,  0.f,
            0.f,         0.f,          0.f,  1.f};
    // clang-format on
}

} // Anonymous namespace

void RendererVulkan::DrawKiuPowers(u32 width, u32 height, float alpha) {
    namespace KP = VideoCore::KiuPowers;
    const KP::PixelRect strip = KP::StripIn(width, height);
    if (strip.width == 0) {
        return;
    }
    // Nothing behind them: the pass begins opaque black. The whole band under the picture, so
    // nothing dark is beside the strip either.
    scheduler.Record([strip, width, height](vk::CommandBuffer cmdbuf) {
        const vk::ClearAttachment clear = {
            .aspectMask = vk::ImageAspectFlagBits::eColor,
            .colorAttachment = 0,
            .clearValue = {.color = {.float32 = std::array{0.f, 0.f, 0.f, 0.f}}},
        };
        const u32 top = strip.y - KP::kGapPx;
        const vk::ClearRect rect = {
            .rect = {{0, static_cast<s32>(top)}, {width, height - top}},
            .baseArrayLayer = 0,
            .layerCount = 1,
        };
        cmdbuf.clearAttachments(clear, rect);
    });
    const std::vector<KP::Sprite>& sprites = rasterizer.KiuPowersSprites();
    if (!(alpha > 0.0f) || sprites.empty() || xr_sprite_sets.empty()) {
        return;
    }
    // The strip's part of the bottom screen, in its pixels. All the sprites' vertices at once:
    // position, texture coordinates.
    const std::size_t count = std::min<std::size_t>(sprites.size(), 64);
    const u64 size = (count + 1) * 16 * sizeof(float);
    auto [data, offset, invalidate] = vertex_buffer.Map(size, 16);
    float* out = reinterpret_cast<float*>(data);
    const bool below = KP::g_below.load(std::memory_order_relaxed);
    for (std::size_t n = 0; n < count; n++) {
        const KP::Sprite sprite = below ? KP::BelowRow(sprites[n]) : sprites[n];
        for (u32 i = 0; i < 4; i++) {
            *out++ = sprite.x[i] - static_cast<float>(KP::kLeft);
            *out++ = sprite.y[i] - static_cast<float>(KP::kTop);
            *out++ = sprite.u[i];
            *out++ = sprite.v[i];
        }
    }
    for (u32 i = 0; i < 4; i++) { // the whole strip, for its opacity
        *out++ = i & 1 ? static_cast<float>(KP::kWide) : 0.0f;
        *out++ = i & 2 ? static_cast<float>(KP::kHigh) : 0.0f;
        *out++ = 0.0f;
        *out++ = 0.0f;
    }
    vertex_buffer.Commit(size);

    PresentUniformData info = draw_info; // the screens' own is left as it is
    info.modelview = Orthographic(KP::kWide, KP::kHigh);
    const vk::Rect2D whole = {{0, static_cast<s32>(strip.y)}, {strip.width, strip.height}};
    // The cards' part: the three places (the game's scissor).
    const float px = static_cast<float>(strip.width) / static_cast<float>(KP::kWide);
    const s32 places_left = static_cast<s32>((KP::kPlacesLeft - KP::kLeft) * px + 0.5f);
    const s32 places_right = static_cast<s32>((KP::kPlacesRight - KP::kLeft) * px + 0.5f);
    const vk::Rect2D places = {{places_left, static_cast<s32>(strip.y)},
                               {static_cast<u32>(places_right - places_left), strip.height}};
    scheduler.Record([this, strip, whole, pipeline = xr_target->SpritePipeline()](
                         vk::CommandBuffer cmdbuf) {
        const vk::Viewport viewport = {
            .x = 0.0f,
            .y = static_cast<float>(strip.y),
            .width = static_cast<float>(strip.width),
            .height = static_cast<float>(strip.height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline);
        cmdbuf.setViewport(0, viewport);
        cmdbuf.setScissor(0, whole);
        cmdbuf.bindVertexBuffers(0, vertex_buffer.Handle(), {0});
    });
    const float fade = KP::BarFade(sprites); // the bar's own, divided out
    u32 bound = UINT32_MAX;
    bool clipped = false;
    for (std::size_t n = 0; n < count; n++) {
        const KP::Sprite& sprite = sprites[n];
        if (sprite.texture >= xr_sprite_sets.size()) {
            continue;
        }
        // The sprite shader's: the vertex colour; the constant's alpha; the TEV.
        info.i_resolution = Common::MakeVec(sprite.color[0], sprite.color[1], sprite.color[2],
                                            sprite.tev == KP::Tev::Icon // how grey it is
                                                ? sprite.color[3]
                                                : KP::Unfaded(sprite.part, sprite.color[3], fade));
        info.o_resolution = Common::MakeVec(
            1.0f, 0.0f, 0.0f, KP::Unfaded(sprite.part, sprite.constant, fade));
        info.screen_id_l = static_cast<int>(sprite.tev);
        const vk::DescriptorSet set =
            sprite.texture != bound ? xr_sprite_sets[sprite.texture] : vk::DescriptorSet{};
        bound = sprite.texture;
        const bool clip = KP::Clipped(sprite.part);
        const bool set_clip = clip != clipped;
        clipped = clip;
        const u32 first = static_cast<u32>(offset / (sizeof(float) * 4)) + static_cast<u32>(n) * 4;
        scheduler.Record([this, first, info, set, set_clip,
                          scissor = clip ? places : whole](vk::CommandBuffer cmdbuf) {
            if (set) {
                cmdbuf.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,
                                          *present_pipeline_layout, 0, set, {});
            }
            if (set_clip) {
                cmdbuf.setScissor(0, scissor);
            }
            cmdbuf.pushConstants(*present_pipeline_layout,
                                 vk::ShaderStageFlagBits::eFragment |
                                     vk::ShaderStageFlagBits::eVertex,
                                 0, sizeof(info), &info);
            cmdbuf.draw(4, 1, first, 0);
        });
    }
    if (alpha < 1.0f && bound != UINT32_MAX) { // all of it at once
        info.o_resolution = Common::MakeVec(alpha, 0.0f, 0.0f, 0.0f);
        info.screen_id_l = 0;
        const u32 first = static_cast<u32>(offset / (sizeof(float) * 4) + count * 4);
        scheduler.Record([this, first, info, whole,
                          pipeline = xr_target->OpacityPipeline()](vk::CommandBuffer cmdbuf) {
            cmdbuf.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline);
            cmdbuf.setScissor(0, whole);
            cmdbuf.pushConstants(*present_pipeline_layout,
                                 vk::ShaderStageFlagBits::eFragment |
                                     vk::ShaderStageFlagBits::eVertex,
                                 0, sizeof(info), &info);
            cmdbuf.draw(4, 1, first, 0);
        });
    }
}

/// AzaharVR: after a state load, until the game has drawn what its top screen shows (load_hold.h).
bool RendererVulkan::HeldAfterLoad() const {
    auto& hold = VideoCore::g_load_hold;
    if (!hold.Waiting()) {
        return false;
    }
    const auto& top = pica.regs.framebuffer_config[0];
    const bool one = top.address_right1 == 0 || top.address_right2 == 0;
    const bool first = top.active_fb == 0;
    const PAddr left = first ? top.address_left1 : top.address_left2;
    const PAddr right = one ? 0 : first ? top.address_right1 : top.address_right2;
    if (hold.Holds(left, right)) {
        return true;
    }
    LOG_INFO(Render_Vulkan, "xr: the state's first picture shown at VBlank {}", hold.VBlanks());
    return false;
}

bool RendererVulkan::RenderToXr() {
    VideoCore::XrScreenSink* sink = VideoCore::GetXrScreenSink();
    if (!sink || !sink->IsActive()) {
        return false;
    }
    if (!UsesXrDevice(instance)) {
        // The swapchain images belong to the runtime's device; never draw into them
        // from another one.
        static bool logged = false;
        if (!std::exchange(logged, true)) {
            LOG_ERROR(Render_Vulkan, "xr: the renderer is not on the XR device, no XR screens");
        }
        return false;
    }
    if (xr_target && xr_target_generation != sink->SwapchainGeneration()) {
        // The session ended and a new one made new swapchains (VR -> flat -> VR): what was
        // made of the old images goes (after its releases drained, in the destructor).
        xr_target.reset();
    }
    if (!xr_target) {
        xr_target_generation = sink->SwapchainGeneration();
        xr_target = std::make_unique<XrPresentTarget>(instance, scheduler, *sink,
                                                      present_vertex_shader,
                                                      *present_pipeline_layout);
    }

    const u32 raw_scale = std::clamp<u32>(GetResolutionScaleFactor(), 1, kMaxScale);
    // AzaharFrame hangwatch: every change of the drawn factor (Dynamic Resolution, a test cap).
    static u32 logged_raw = 0;
    if (raw_scale != logged_raw) {
        LOG_INFO(Render_Vulkan, "xr: the game is drawn at {}x (was {}x)", raw_scale, logged_raw);
        logged_raw = raw_scale;
    }
    const auto sr_mode =
        static_cast<SuperResMode>(Settings::values.vr_super_resolution.GetValue());
    const u32 scale = std::clamp<u32>(SuperResScale(raw_scale, sr_mode), raw_scale, kMaxScale);
    // AzaharFrame doubling: packed, both eyes in the TopLeft swapchain (left above, right below).
    const bool packed = xr_target->Packed();
    VideoCore::XrLayerLimit::g_packed.store(packed, std::memory_order_relaxed); // AzaharVR Optimize
    const bool powers_strip = // AzaharFrame kiupowers
        VideoCore::KiuPowers::g_live.strip.load(std::memory_order_relaxed);
    const float powers_alpha = VideoCore::KiuPowers::g_alpha.load(std::memory_order_relaxed);
    // AzaharVR xrlimit: no XR image higher than SteamVR on the Frame takes (xr_layer_limit.h);
    // the bottom one keeps every Kid Icarus strip at a lower scale rather than losing one.
    const bool talk_strip = VideoCore::KiuTalk::g_live.strip.load(std::memory_order_relaxed);
    const bool hud_part = VideoCore::KiuHud2::g_live.part.load(std::memory_order_relaxed);
    const u32 top_scale = VideoCore::XrLayerLimit::TopScale(scale, packed);
    const u32 bottom_scale =
        VideoCore::XrLayerLimit::BottomScale(scale, powers_strip, talk_strip, hud_part);
    static u32 logged_top = 0, logged_bottom = 0, logged_scale = 0;
    if ((top_scale != scale || bottom_scale != scale) &&
        (logged_top != top_scale || logged_bottom != bottom_scale || logged_scale != scale)) {
        logged_top = top_scale;
        logged_bottom = bottom_scale;
        logged_scale = scale;
        LOG_INFO(Render_Vulkan,
                 "xr: images at {}x (top) and {}x (bottom) for the game's {}x: SteamVR's {} px "
                 "height limit",
                 top_scale, bottom_scale, scale, VideoCore::XrLayerLimit::kMostHigh);
    }
    const std::array<vk::Extent2D, XrPresentTarget::kScreens> sizes = {
        vk::Extent2D{kTopWidth * top_scale, VideoCore::XrLayerLimit::TopHeight(top_scale, packed)},
        packed ? vk::Extent2D{}
               : vk::Extent2D{kTopWidth * top_scale, kScreenHeight * top_scale},
        // AzaharFrame kiupowers: with the strip under the picture.
        vk::Extent2D{kBottomWidth * bottom_scale,
                     VideoCore::KiuHud2::ImageHeight( // AzaharFrame kiuhud2: and the HUD's part
                         VideoCore::KiuTalk::ImageHeight( // AzaharFrame kiutalk: and the talk's
                             VideoCore::KiuPowers::ImageHeight(bottom_scale, powers_strip),
                             bottom_scale, talk_strip),
                         bottom_scale, hud_part)},
    };
    if (!xr_target->Prepare(sizes)) {
        return false;
    }

    const auto sampler = present_samplers[!Settings::values.filter_mode.GetValue()];
    const auto present_set = present_heap.Commit();
    for (u32 index = 0; index < screen_infos.size(); index++) {
        update_queue.AddImageSampler(present_set, 0, index, screen_infos[index].image_view,
                                     sampler);
    }
    // AzaharVR passthrough: the top screens' See-Through Sky masks (1 where there is none).
    namespace ST = VideoCore::SeeThrough;
    const ST::Mode see_through = ST::CurrentMode();
    const int key_color = ST::g_key_color.load(std::memory_order_relaxed);
    {
        const vk::ImageView opaque = rasterizer.GetSkyMask().Opaque();
        for (u32 index = 0; index < 2; index++) {
            const vk::ImageView mask = screen_infos[index].sky_mask;
            update_queue.AddImageSampler(present_set, 1, index,
                                         see_through != ST::Mode::Off && mask ? mask : opaque,
                                         sampler);
        }
    }
    // AzaharFrame kiupowers: the sprites' textures (they may be uploaded here: outside the pass).
    xr_sprite_sets.clear();
    if (powers_strip && powers_alpha > 0.0f && !rasterizer.KiuPowersSprites().empty()) {
        rasterizer.KiuPowersTextures([&](vk::ImageView view, vk::Sampler texture_sampler) {
            const auto set = present_heap.Commit();
            for (u32 index = 0; index < screen_infos.size(); index++) {
                update_queue.AddImageSampler(set, 0, index, view, texture_sampler);
            }
            xr_sprite_sets.push_back(set);
        });
    }
    PrepareKiuTalk(); // AzaharFrame kiutalk
    PrepareKiuHud2(); // AzaharFrame kiuhud2
    renderpass_cache.EndRendering(VideoCore::GpuPasses::Why::Present); // AzaharFrame gpupasses

    std::array<XrPresentTarget::Target, XrPresentTarget::kScreens> targets{};
    // AzaharFrame doubling: the head pose the picture on the screens was drawn with (immersive
    // modes 2 and 3), handed back with the images' release.
    if (!xr_target->BeginFrame(targets, VideoCore::Immersive::DrawnContentPose())) {
        return false;
    }
    // AzaharVR: black meanwhile. Not no picture at all: what the app draws by (the 2D's place) only
    // comes back with pictures arriving.
    const bool held = HeldAfterLoad();
    for (u32 screen_id = 0; screen_id < XrPresentTarget::kScreens; screen_id++) {
        XrPresentTarget::Target& target = targets[screen_id];
        if (screen_id == static_cast<u32>(VideoCore::XrScreen::Bottom)) { // AzaharFrame kiupowers
            target.height = VideoCore::KiuPowers::PictureHeight(target.width, target.height);
        }
        const float clear_alpha =
            screen_id < 2 && see_through == ST::Mode::Alpha ? 0.0f : 1.0f;
        scheduler.Record([target, present_set, clear_alpha, renderpass = xr_target->RenderPass(),
                          pipeline = xr_target->Pipeline(),
                          layout = *present_pipeline_layout](vk::CommandBuffer cmdbuf) {
            const vk::Viewport viewport = {
                .x = 0.0f,
                .y = static_cast<float>(target.offset_y),
                .width = static_cast<float>(target.width),
                .height = static_cast<float>(target.height),
                .minDepth = 0.0f,
                .maxDepth = 1.0f,
            };
            const vk::Rect2D scissor = {
                .offset = {0, static_cast<s32>(target.offset_y)},
                .extent = {target.width, target.height},
            };
            if (target.begin_pass) {
                // The whole image: a packed top screen's gap between the eyes is cleared too.
                const vk::ClearValue clear{
                    .color = vk::ClearColorValue{.float32 = std::array{0.f, 0.f, 0.f, clear_alpha}}};
                const vk::RenderPassBeginInfo begin_info = {
                    .renderPass = renderpass,
                    .framebuffer = target.framebuffer,
                    .renderArea = {.offset = {0, 0}, .extent = {target.fb_width, target.fb_height}},
                    .clearValueCount = 1,
                    .pClearValues = &clear,
                };
                cmdbuf.beginRenderPass(begin_info, vk::SubpassContents::eInline);
                cmdbuf.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline);
                cmdbuf.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, layout, 0,
                                          present_set, {});
            }
            cmdbuf.setViewport(0, viewport);
            cmdbuf.setScissor(0, scissor);
        });
        draw_info.modelview = Orthographic(target.width, target.height);
        // AzaharFrame fixa: the XR present shader takes `layer` (unused otherwise) as Match
        // Bottom Screen Brightness's dim in thousandths, 1 to 999 (0: none).
        const float dim =
            sink->ScreenDim(static_cast<VideoCore::XrScreen>(std::min<u32>(screen_id, 2)));
        // AzaharFrame kiu131: and the opacity in thousandths (1 to 999; 0: opaque) times 1000.
        const float alpha =
            sink->ScreenAlpha(static_cast<VideoCore::XrScreen>(std::min<u32>(screen_id, 2)));
        draw_info.layer =
            (dim < 1.0f ? std::clamp(static_cast<int>(dim * 1000.0f + 0.5f), 1, 999) : 0) +
            1000 * (alpha < 1.0f ? std::clamp(static_cast<int>(alpha * 1000.0f + 0.5f), 1, 999) : 0);
        // AzaharVR passthrough: the top screen's See-Through Sky (vr_see_through.h PresentCode),
        // in `reverse_interlaced` (unused by the XR present shader otherwise).
        const int interlaced = draw_info.reverse_interlaced;
        draw_info.reverse_interlaced =
            screen_id < 2 ? ST::PresentCode(see_through, key_color) : 0;
        if (!held || screen_id >= 2) {
            DrawSingleScreen(screen_id, 0.0f, 0.0f, static_cast<float>(target.width),
                             static_cast<float>(target.height),
                             Layout::DisplayOrientation::Landscape);
        }
        draw_info.reverse_interlaced = interlaced;
        if (powers_strip && screen_id == static_cast<u32>(VideoCore::XrScreen::Bottom)) {
            DrawKiuPowers(target.fb_width, target.fb_height, powers_alpha);
        }
        if (screen_id == static_cast<u32>(VideoCore::XrScreen::Bottom)) { // AzaharFrame kiutalk
            DrawKiuTalk(target.fb_width, target.fb_height, dim, alpha, present_set);
            DrawKiuHud2(target.fb_width, target.fb_height, present_set); // AzaharFrame kiuhud2
        }
        if (target.end_pass) {
            scheduler.Record([](vk::CommandBuffer cmdbuf) { cmdbuf.endRenderPass(); });
        }
    }
    Common::DebugStall::Maybe(Common::DebugStall::Where::Acquire); // AzaharFrame: test only
    // The tick this submission signals (Scheduler::SubmitExecution).
    const u64 tick = scheduler.CurrentTick();
    scheduler.Flush();
    xr_target->EndFrame(tick);
    return true;
}

} // namespace Vulkan
