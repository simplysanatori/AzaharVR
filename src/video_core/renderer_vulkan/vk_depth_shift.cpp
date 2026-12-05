// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Next-gen 3D: Synthetic 3D's Depth Shift (vk_depth_shift.h).

#include <algorithm>
#include <array>
#include <cstdlib>
#include <string_view>

#include "common/assert.h"
#include "common/logging/log.h"
#include "video_core/renderer_vulkan/vk_depth_shift.h"
#include "video_core/renderer_vulkan/vk_descriptor_update_queue.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_render_manager.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/renderer_vulkan/vk_texture_runtime.h"
#include "video_core/vr_depth_shift.h"
#include "video_core/vr_see_through.h"

#include <vk_mem_alloc.h>

namespace Vulkan {

namespace DS = VideoCore::DepthShift;
namespace ST = VideoCore::SeeThrough;

namespace {

constexpr std::size_t kMaxEntries = 4; ///< the top screen's framebuffers
constexpr vk::Format kFormat = vk::Format::eR8G8B8A8Unorm;

constexpr std::string_view VERT = R"(
#version 450 core

void main() {
    float x = float((gl_VertexIndex & 1) << 2);
    float y = float((gl_VertexIndex & 2) << 1);
    gl_Position = vec4(x - 1.0, y - 1.0, 0.0, 1.0);
}
)";

// map: the source pixel of an output pixel (vr_see_through.h MapTransfer). src: the source's size,
// the clear depth, reversed. shift: the eye's signed shift in source pixels, the axis (0 x, 1 y),
// the source's range along it. conv: the middle of the source (x0, y0, x1, y1). extra: the sky's
// tolerance, the near limit. The shift as vr_depth_shift.h Nearness and ShiftOf; a pixel shows
// the source point that lands on it (four fixed-point steps), so a gap shows its neighbour.
constexpr std::string_view FRAG = R"(
#version 450 core

layout (location = 0) out vec4 color;
layout (set = 0, binding = 0) uniform sampler2D color_tex;
layout (set = 0, binding = 1) uniform sampler2D depth_tex;
layout (push_constant, std140) uniform Info {
    vec4 map;
    vec4 src;
    vec4 shift;
    vec4 conv;
    vec4 extra;
};

float Near(vec2 p) {
    ivec2 t = clamp(ivec2(floor(p)), ivec2(0), ivec2(src.xy) - 1);
    float d = texelFetch(depth_tex, t, 0).r;
    if (abs(d - src.z) <= extra.x) {
        return 0.0;
    }
    return src.w > 0.5 ? d : 1.0 - d;
}

float ShiftOf(float q, float qc) {
    return qc > 0.0 ? clamp(1.0 - q / qc, -extra.y, 1.0) : 1.0;
}

void main() {
    float sum = 0.0;
    float n = 0.0;
    for (int j = 0; j < 3; j++) {
        for (int i = 0; i < 3; i++) {
            float q = Near(mix(conv.xy, conv.zw, vec2(float(i), float(j)) * 0.5));
            if (q > 0.0) {
                sum += q;
                n += 1.0;
            }
        }
    }
    float qc = n > 0.0 ? sum / n : 0.0;
    vec2 o = gl_FragCoord.xy;
    vec2 s = vec2(map.x + map.y * o.x, map.z + map.w * o.y);
    vec2 dir = shift.y > 0.5 ? vec2(0.0, 1.0) : vec2(1.0, 0.0);
    vec2 p = s;
    for (int k = 0; k < 4; k++) {
        p = s - dir * (shift.x * ShiftOf(Near(p), qc));
        float a = clamp(dot(p, dir), shift.z, shift.w);
        p += dir * (a - dot(p, dir));
    }
    color = texture(color_tex, p / src.xy);
}
)";

constexpr std::array<vk::DescriptorSetLayoutBinding, 2> BINDINGS = {{
    {0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment},
    {1, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment},
}};

constexpr vk::ImageSubresourceRange kColorRange{
    .aspectMask = vk::ImageAspectFlagBits::eColor,
    .baseMipLevel = 0,
    .levelCount = 1,
    .baseArrayLayer = 0,
    .layerCount = 1,
};

/// Which way the right eye's picture moves along the source axis (+1 or -1).
/// AZAHARVR_DEPTH_SHIFT_SIDE=-1 turns it round, to compare.
float RightSide() {
    static const float side = [] {
        const char* v = std::getenv("AZAHARVR_DEPTH_SHIFT_SIDE");
        return v && std::string_view{v} == "-1" ? -1.0f : 1.0f;
    }();
    return side;
}

} // namespace

DepthShift::DepthShift(const Instance& instance_, Scheduler& scheduler_,
                       RenderManager& renderpass_cache_, DescriptorUpdateQueue& update_queue_)
    : instance{instance_}, scheduler{scheduler_}, renderpass_cache{renderpass_cache_},
      update_queue{update_queue_}, heap{instance, scheduler.GetMasterSemaphore(), BINDINGS, 16} {}

DepthShift::~DepthShift() {
    const vk::Device device = instance.GetDevice();
    for (Entry& e : entries) {
        for (Image& image : e.eyes) {
            retired.emplace_back(image, 0);
        }
    }
    for (auto& [image, tick] : retired) {
        if (image.framebuffer) {
            device.destroyFramebuffer(image.framebuffer);
        }
        if (image.view) {
            device.destroyImageView(image.view);
        }
        if (image.image) {
            vmaDestroyImage(instance.GetAllocator(), image.image, image.allocation);
        }
    }
    if (layout) {
        device.destroyPipeline(pipeline);
        device.destroyPipelineLayout(layout);
        device.destroyRenderPass(render_pass);
        device.destroyShaderModule(vertex);
        device.destroyShaderModule(fragment);
        device.destroySampler(linear);
        device.destroySampler(nearest);
    }
}

void DepthShift::Build() {
    const vk::Device device = instance.GetDevice();
    vertex = Compile(VERT, vk::ShaderStageFlagBits::eVertex, device);
    fragment = Compile(FRAG, vk::ShaderStageFlagBits::eFragment, device);
    const vk::PushConstantRange range{vk::ShaderStageFlagBits::eFragment, 0, sizeof(Push)};
    layout = device.createPipelineLayout({.setLayoutCount = 1,
                                          .pSetLayouts = &heap.Layout(),
                                          .pushConstantRangeCount = 1,
                                          .pPushConstantRanges = &range});
    const auto sampler = [&](vk::Filter filter) {
        return device.createSampler({.magFilter = filter,
                                     .minFilter = filter,
                                     .mipmapMode = vk::SamplerMipmapMode::eNearest,
                                     .addressModeU = vk::SamplerAddressMode::eClampToEdge,
                                     .addressModeV = vk::SamplerAddressMode::eClampToEdge,
                                     .addressModeW = vk::SamplerAddressMode::eClampToEdge});
    };
    linear = sampler(vk::Filter::eLinear);
    nearest = sampler(vk::Filter::eNearest);
    const vk::AttachmentDescription attachment{
        .format = kFormat,
        .samples = vk::SampleCountFlagBits::e1,
        .loadOp = vk::AttachmentLoadOp::eLoad,
        .storeOp = vk::AttachmentStoreOp::eStore,
        .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
        .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
        .initialLayout = vk::ImageLayout::eGeneral,
        .finalLayout = vk::ImageLayout::eGeneral,
    };
    const vk::AttachmentReference reference{0, vk::ImageLayout::eGeneral};
    const vk::SubpassDescription subpass{
        .pipelineBindPoint = vk::PipelineBindPoint::eGraphics,
        .colorAttachmentCount = 1,
        .pColorAttachments = &reference,
    };
    render_pass = device.createRenderPass({.attachmentCount = 1,
                                           .pAttachments = &attachment,
                                           .subpassCount = 1,
                                           .pSubpasses = &subpass});
    const std::array stages = {
        vk::PipelineShaderStageCreateInfo{
            .stage = vk::ShaderStageFlagBits::eVertex, .module = vertex, .pName = "main"},
        vk::PipelineShaderStageCreateInfo{
            .stage = vk::ShaderStageFlagBits::eFragment, .module = fragment, .pName = "main"},
    };
    const vk::PipelineVertexInputStateCreateInfo vertex_input{};
    const vk::PipelineInputAssemblyStateCreateInfo input_assembly = {
        .topology = vk::PrimitiveTopology::eTriangleList};
    const vk::PipelineViewportStateCreateInfo viewport = {.viewportCount = 1, .scissorCount = 1};
    const vk::PipelineRasterizationStateCreateInfo raster = {
        .polygonMode = vk::PolygonMode::eFill,
        .cullMode = vk::CullModeFlagBits::eNone,
        .lineWidth = 1.0f};
    const vk::PipelineMultisampleStateCreateInfo multisampling = {
        .rasterizationSamples = vk::SampleCountFlagBits::e1};
    const vk::PipelineDepthStencilStateCreateInfo depth_stencil = {
        .depthTestEnable = false, .depthWriteEnable = false};
    const vk::PipelineColorBlendAttachmentState blend = {
        .blendEnable = false,
        .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                          vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA};
    const vk::PipelineColorBlendStateCreateInfo blending = {.attachmentCount = 1,
                                                            .pAttachments = &blend};
    const std::array dynamic_states = {vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    const vk::PipelineDynamicStateCreateInfo dynamic = {
        .dynamicStateCount = static_cast<u32>(dynamic_states.size()),
        .pDynamicStates = dynamic_states.data()};
    const vk::GraphicsPipelineCreateInfo info = {
        .stageCount = static_cast<u32>(stages.size()),
        .pStages = stages.data(),
        .pVertexInputState = &vertex_input,
        .pInputAssemblyState = &input_assembly,
        .pViewportState = &viewport,
        .pRasterizationState = &raster,
        .pMultisampleState = &multisampling,
        .pDepthStencilState = &depth_stencil,
        .pColorBlendState = &blending,
        .pDynamicState = &dynamic,
        .layout = layout,
        .renderPass = render_pass,
    };
    const auto [result, made] = device.createGraphicsPipeline({}, info);
    ASSERT_MSG(result == vk::Result::eSuccess, "Unable to build Depth Shift's pipeline");
    pipeline = made;
}

DepthShift::Image DepthShift::MakeImage(u32 width, u32 height) {
    if (!layout) {
        Build();
    }
    Image out;
    out.width = width;
    out.height = height;
    const vk::ImageCreateInfo image_info = {
        .imageType = vk::ImageType::e2D,
        .format = kFormat,
        .extent = {width, height, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits::e1,
        .usage = vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eColorAttachment |
                 vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eTransferSrc,
    };
    const VmaAllocationCreateInfo alloc_info = {
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
    };
    VkImage unsafe_image{};
    const VkImageCreateInfo unsafe_info = static_cast<VkImageCreateInfo>(image_info);
    if (vmaCreateImage(instance.GetAllocator(), &unsafe_info, &alloc_info, &unsafe_image,
                       &out.allocation, nullptr) != VK_SUCCESS) {
        LOG_ERROR(Render_Vulkan, "Depth Shift: no memory for a {}x{} picture", width, height);
        return {};
    }
    out.image = vk::Image{unsafe_image};
    const vk::Device device = instance.GetDevice();
    out.view = device.createImageView({.image = out.image,
                                       .viewType = vk::ImageViewType::e2D,
                                       .format = kFormat,
                                       .subresourceRange = kColorRange});
    out.framebuffer = device.createFramebuffer({.renderPass = render_pass,
                                                .attachmentCount = 1,
                                                .pAttachments = &out.view,
                                                .width = width,
                                                .height = height,
                                                .layers = 1});
    // Black until a pass writes it, in the General layout it stays in.
    renderpass_cache.EndRendering(VideoCore::GpuPasses::Why::Clear);
    scheduler.Record([image = out.image](vk::CommandBuffer cmdbuf) {
        const vk::ImageMemoryBarrier to_general{
            .srcAccessMask = vk::AccessFlagBits::eNone,
            .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
            .oldLayout = vk::ImageLayout::eUndefined,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = kColorRange,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                               vk::PipelineStageFlagBits::eTransfer,
                               vk::DependencyFlagBits::eByRegion, {}, {}, to_general);
        cmdbuf.clearColorImage(image, vk::ImageLayout::eGeneral,
                               vk::ClearColorValue{std::array{0.0f, 0.0f, 0.0f, 1.0f}},
                               kColorRange);
        const vk::ImageMemoryBarrier ready{
            .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
            .dstAccessMask =
                vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eColorAttachmentWrite,
            .oldLayout = vk::ImageLayout::eGeneral,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = kColorRange,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                               vk::PipelineStageFlagBits::eFragmentShader |
                                   vk::PipelineStageFlagBits::eColorAttachmentOutput,
                               vk::DependencyFlagBits::eByRegion, {}, {}, ready);
    });
    return out;
}

void DepthShift::Retire(Image& image) {
    if (image.image) {
        retired.emplace_back(image, scheduler.CurrentTick());
    }
    image = {};
}

void DepthShift::Collect() {
    const vk::Device device = instance.GetDevice();
    for (auto it = retired.begin(); it != retired.end();) {
        if (!scheduler.IsFree(it->second)) {
            ++it;
            continue;
        }
        Image& image = it->first;
        if (image.framebuffer) {
            device.destroyFramebuffer(image.framebuffer);
        }
        device.destroyImageView(image.view);
        vmaDestroyImage(instance.GetAllocator(), image.image, image.allocation);
        it = retired.erase(it);
    }
}

void DepthShift::Make(Surface& color, Surface& depth, int depth_bits,
                      const Common::Rectangle<u32>& src_rect, u32 dst_id, u32 dst_width,
                      u32 dst_height, const Common::Rectangle<u32>& dst_rect, u32 depth_pct) {
    Collect();
    auto it = std::find_if(entries.begin(), entries.end(),
                           [&](const Entry& e) { return e.surface_id == dst_id; });
    if (it == entries.end()) {
        if (entries.size() >= kMaxEntries) {
            it = std::min_element(entries.begin(), entries.end(),
                                  [](const Entry& a, const Entry& b) { return a.used < b.used; });
            for (Image& image : it->eyes) {
                Retire(image);
            }
        } else {
            it = entries.emplace(entries.end());
        }
        it->surface_id = dst_id;
        it->valid = false;
    }
    Entry& entry = *it;
    entry.used = ++uses;
    for (Image& image : entry.eyes) {
        if (image.width != dst_width || image.height != dst_height) {
            Retire(image);
            image = MakeImage(dst_width, dst_height);
        }
    }
    if (!entry.eyes[0].image || !entry.eyes[1].image) {
        entry.valid = false;
        return;
    }
    entry.valid = true;

    const u32 src_width = color.GetScaledWidth();
    const u32 src_height = color.GetScaledHeight();
    const ST::Mapping map = ST::MapTransfer({src_rect.left, src_rect.top, src_rect.right,
                                             src_rect.bottom},
                                            {dst_rect.left, dst_rect.top, dst_rect.right,
                                             dst_rect.bottom});
    // The screen's width runs along the source's longer side (the 3DS draws its screens turned).
    const float x0 = static_cast<float>(std::min(src_rect.left, src_rect.right));
    const float x1 = static_cast<float>(std::max(src_rect.left, src_rect.right));
    const float y0 = static_cast<float>(std::min(src_rect.bottom, src_rect.top));
    const float y1 = static_cast<float>(std::max(src_rect.bottom, src_rect.top));
    const bool along_y = (y1 - y0) >= (x1 - x0);
    const float lo = (along_y ? y0 : x0) + 0.5f;
    const float hi = (along_y ? y1 : x1) - 0.5f;
    const float shift = DS::ShiftPixels(depth_pct, along_y ? y1 - y0 : x1 - x0);
    const float clear = depth.sky_clear_depth;
    const Push base{
        .map = {map.offset_x, map.scale_x, map.offset_y, map.scale_y},
        .src = {static_cast<float>(src_width), static_cast<float>(src_height), clear,
                DS::Reversed(clear) ? 1.0f : 0.0f},
        .shift = {0.0f, along_y ? 1.0f : 0.0f, lo, hi},
        .conv = {x0 + 0.35f * (x1 - x0), y0 + 0.35f * (y1 - y0), x0 + 0.65f * (x1 - x0),
                 y0 + 0.65f * (y1 - y0)},
        .extra = {ST::SkyTolerance(depth_bits), DS::kNearLimit, 0.0f, 0.0f},
    };
    static int said = 0;
    if (said < 3) { // the first few, for the log
        said++;
        LOG_INFO(Render_Vulkan,
                 "Depth Shift: {}x{} pictures of surface {}, source {}x{} ({},{})-({},{}) along {}, "
                 "{:.1f} pixels per eye, depth cleared to {} ({} bits)",
                 dst_width, dst_height, dst_id, src_width, src_height, x0, y0, x1, y1,
                 along_y ? "y" : "x", shift, clear, depth_bits);
    }
    const vk::Rect2D area{
        .offset = {static_cast<s32>(std::min(dst_rect.left, dst_rect.right)),
                   static_cast<s32>(std::min(dst_rect.bottom, dst_rect.top))},
        .extent = {dst_rect.GetWidth(), dst_rect.GetHeight()},
    };
    for (int eye = 0; eye < 2; eye++) {
        Push push = base;
        push.shift[0] = (eye == 0 ? -1.0f : 1.0f) * shift * RightSide();
        Pass(color, depth, entry.eyes[static_cast<std::size_t>(eye)], area, push);
    }
}

void DepthShift::Pass(Surface& color, Surface& depth, const Image& image, const vk::Rect2D& area,
                      const Push& push) {
    const auto set = heap.Commit();
    const vk::ImageView depth_view = depth.type == VideoCore::SurfaceType::DepthStencil
                                         ? depth.DepthView()
                                         : depth.ImageView();
    update_queue.AddImageSampler(set, 0, 0, color.ImageView(), linear);
    update_queue.AddImageSampler(set, 1, 0, depth_view, nearest);

    renderpass_cache.EndRendering(VideoCore::GpuPasses::Why::Convert);
    scheduler.Record([this, push, area, set, color_image = color.Image(),
                      depth_image = depth.Image(), depth_aspect = depth.Aspect(),
                      image](vk::CommandBuffer cmdbuf) {
        const std::array before = {
            vk::ImageMemoryBarrier{
                .srcAccessMask = vk::AccessFlagBits::eDepthStencilAttachmentWrite |
                                 vk::AccessFlagBits::eTransferWrite,
                .dstAccessMask = vk::AccessFlagBits::eShaderRead,
                .oldLayout = vk::ImageLayout::eGeneral,
                .newLayout = vk::ImageLayout::eGeneral,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = depth_image,
                .subresourceRange{
                    .aspectMask = depth_aspect,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = VK_REMAINING_ARRAY_LAYERS,
                },
            },
            vk::ImageMemoryBarrier{
                .srcAccessMask =
                    vk::AccessFlagBits::eColorAttachmentWrite | vk::AccessFlagBits::eTransferWrite,
                .dstAccessMask = vk::AccessFlagBits::eShaderRead,
                .oldLayout = vk::ImageLayout::eGeneral,
                .newLayout = vk::ImageLayout::eGeneral,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = color_image,
                .subresourceRange{
                    .aspectMask = vk::ImageAspectFlagBits::eColor,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = VK_REMAINING_ARRAY_LAYERS,
                },
            },
            vk::ImageMemoryBarrier{
                .srcAccessMask = vk::AccessFlagBits::eShaderRead,
                .dstAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
                .oldLayout = vk::ImageLayout::eGeneral,
                .newLayout = vk::ImageLayout::eGeneral,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = image.image,
                .subresourceRange = kColorRange,
            },
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eLateFragmentTests |
                                   vk::PipelineStageFlagBits::eEarlyFragmentTests |
                                   vk::PipelineStageFlagBits::eColorAttachmentOutput |
                                   vk::PipelineStageFlagBits::eTransfer |
                                   vk::PipelineStageFlagBits::eFragmentShader,
                               vk::PipelineStageFlagBits::eFragmentShader |
                                   vk::PipelineStageFlagBits::eColorAttachmentOutput,
                               vk::DependencyFlagBits::eByRegion, {}, {}, before);
        cmdbuf.beginRenderPass({.renderPass = render_pass,
                                .framebuffer = image.framebuffer,
                                .renderArea = area},
                               vk::SubpassContents::eInline);
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline);
        cmdbuf.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, layout, 0, set, {});
        cmdbuf.pushConstants(layout, vk::ShaderStageFlagBits::eFragment, 0, sizeof(push), &push);
        cmdbuf.setViewport(0, vk::Viewport{0.0f, 0.0f, static_cast<float>(image.width),
                                           static_cast<float>(image.height), 0.0f, 1.0f});
        cmdbuf.setScissor(0, area);
        cmdbuf.draw(3, 1, 0, 0);
        cmdbuf.endRenderPass();
        const vk::ImageMemoryBarrier after{
            .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
            .dstAccessMask = vk::AccessFlagBits::eShaderRead,
            .oldLayout = vk::ImageLayout::eGeneral,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image.image,
            .subresourceRange = kColorRange,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput,
                               vk::PipelineStageFlagBits::eFragmentShader,
                               vk::DependencyFlagBits::eByRegion, {}, {}, after);
    });
    scheduler.MakeDirty(StateFlags::Pipeline);
}

void DepthShift::Invalidate(u32 dst_id) {
    for (Entry& e : entries) {
        if (e.surface_id == dst_id) {
            e.valid = false;
        }
    }
}

void DepthShift::Forget(u32 surface_id) {
    for (auto it = entries.begin(); it != entries.end();) {
        if (it->surface_id == surface_id) {
            for (Image& image : it->eyes) {
                Retire(image);
            }
            it = entries.erase(it);
        } else {
            ++it;
        }
    }
}

vk::ImageView DepthShift::ViewFor(u32 dst_id, int eye) const {
    for (const Entry& e : entries) {
        if (e.surface_id == dst_id && e.valid) {
            return e.eyes[eye == 0 ? 0 : 1].view;
        }
    }
    return {};
}

} // namespace Vulkan
