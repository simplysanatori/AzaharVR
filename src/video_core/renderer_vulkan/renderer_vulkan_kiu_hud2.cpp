// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame kiuhud2: the bottom screen's HUD pieces in their part of the bottom screen's XR image
// (video_core/kiu_hud2.h), cut out of the bottom screen's picture, drawn in the bottom screen's
// part of RendererVulkan::RenderToXr after everything else in it.

#include <algorithm>
#include <array>
#include <cstring>

#include "video_core/kiu_hud2.h"
#include "video_core/renderer_vulkan/renderer_vulkan.h"
#include "video_core/vulkan_hooks.h"

namespace Vulkan {

namespace K2 = VideoCore::KiuHud2;

namespace {
/// As the screens' own (renderer_vulkan.cpp ScreenRectVertex): position, texture coordinates.
struct CutVertex {
    float x, y, u, v;
};
} // Anonymous namespace

/// `width`, `height`: the image's. `picture`: the screens' textures.
void RendererVulkan::DrawKiuHud2(u32 width, u32 height, vk::DescriptorSet picture) {
    const K2::PixelRect part = K2::PartIn(width, height);
    if (part.width == 0) {
        return;
    }
    // Nothing behind the pieces: the pass begins opaque black (the gap too).
    scheduler.Record([part, width, height](vk::CommandBuffer cmdbuf) {
        const vk::ClearAttachment clear = {
            .aspectMask = vk::ImageAspectFlagBits::eColor,
            .colorAttachment = 0,
            .clearValue = {.color = {.float32 = std::array{0.f, 0.f, 0.f, 0.f}}},
        };
        const u32 top = part.y - K2::kGapPx;
        const vk::ClearRect rect = {
            .rect = {{0, static_cast<s32>(top)}, {width, height - top}},
            .baseArrayLayer = 0,
            .layerCount = 1,
        };
        cmdbuf.clearAttachments(clear, rect);
    });
    if (!K2::g_live.shown.load(std::memory_order_relaxed)) {
        return;
    }
    const K2::Layout layout = K2::g_live.GetLayout();
    const K2::Pieces pieces = K2::g_live.GetPieces();
    if (!layout.on || !(layout.opacity > 0.0f)) {
        return;
    }
    constexpr u32 kBottom = static_cast<u32>(VideoCore::XrScreen::Bottom);
    const auto& tc = screen_infos[kBottom].texcoords;
    const float pw = static_cast<float>(part.width), ph = static_cast<float>(part.height);
    std::array<CutVertex, 4 * K2::kPieces> vertices{};
    std::array<int, K2::kPieces> codes{};
    std::size_t count = 0;
    for (std::size_t i = 0; i < K2::kPieces; ++i) {
        const float alpha = std::clamp(pieces.alpha[i] * layout.opacity, 0.0f, 1.0f);
        if (!(alpha * 1000.0f >= 1.0f)) {
            continue;
        }
        const K2::Cut cut = K2::CutFor(layout, static_cast<K2::Piece>(i), pieces.at[i]);
        if (cut.dst.Empty()) {
            continue;
        }
        // The screen's picture is turned in its texture (DrawSingleScreen, Landscape): across is
        // from left to right, down from bottom to top.
        const auto u = [&](float y) {
            return tc.bottom + (tc.top - tc.bottom) * y / static_cast<float>(K2::kScreenHigh);
        };
        const auto v = [&](float x) {
            return tc.left + (tc.right - tc.left) * x / static_cast<float>(K2::kScreenWide);
        };
        const float x0 = cut.dst.x0 * pw, x1 = cut.dst.x1 * pw;
        const float y0 = cut.dst.y0 * ph, y1 = cut.dst.y1 * ph;
        CutVertex* q = &vertices[4 * count];
        q[0] = {x0, y0, u(cut.src.y0), v(cut.src.x0)};
        q[1] = {x1, y0, u(cut.src.y0), v(cut.src.x1)};
        q[2] = {x0, y1, u(cut.src.y1), v(cut.src.x0)};
        q[3] = {x1, y1, u(cut.src.y1), v(cut.src.x1)};
        // The present shader's opacity in thousandths (0: opaque).
        codes[count] = alpha < 1.0f ? 1000 * std::clamp(static_cast<int>(alpha * 1000.0f + 0.5f), 1, 999)
                                    : 0;
        ++count;
    }
    if (count == 0) {
        return;
    }
    const u64 size = sizeof(CutVertex) * 4 * count;
    auto [data, offset, invalidate] = vertex_buffer.Map(size, 16);
    std::memcpy(data, vertices.data(), size);
    vertex_buffer.Commit(size);

    PresentUniformData info = draw_info;
    // clang-format off
    info.modelview = {2.f / pw, 0.f,      0.f, -1.f,
                      0.f,      2.f / ph, 0.f, -1.f,
                      0.f,      0.f,      1.f,  0.f,
                      0.f,      0.f,      0.f,  1.f};
    // clang-format on
    info.screen_id_l = static_cast<int>(kBottom);
    info.reverse_interlaced = 0;
    const vk::Viewport viewport = {
        .x = 0.0f,
        .y = static_cast<float>(part.y),
        .width = pw,
        .height = ph,
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    const vk::Rect2D scissor = {{0, static_cast<s32>(part.y)}, {part.width, part.height}};
    scheduler.Record([this, viewport, scissor, picture, pipeline = xr_target->Pipeline(),
                      layout = *present_pipeline_layout](vk::CommandBuffer cmdbuf) {
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline);
        cmdbuf.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, layout, 0, picture, {});
        cmdbuf.setViewport(0, viewport);
        cmdbuf.setScissor(0, scissor);
        cmdbuf.bindVertexBuffers(0, vertex_buffer.Handle(), {0});
    });
    for (std::size_t n = 0; n < count; ++n) {
        info.layer = codes[n];
        const u32 first = static_cast<u32>(offset / sizeof(CutVertex) + 4 * n);
        scheduler.Record([this, first, info](vk::CommandBuffer cmdbuf) {
            cmdbuf.pushConstants(*present_pipeline_layout,
                                 vk::ShaderStageFlagBits::eFragment |
                                     vk::ShaderStageFlagBits::eVertex,
                                 0, sizeof(info), &info);
            cmdbuf.draw(4, 1, first, 0);
        });
    }
}

} // namespace Vulkan
