// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR passthrough: See-Through Sky's mask (vk_sky_mask.h).

#include <algorithm>
#include <array>
#include <string_view>

#include "common/assert.h"
#include "common/logging/log.h"
#include "video_core/renderer_vulkan/vk_descriptor_update_queue.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_render_manager.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/renderer_vulkan/vk_sky_mask.h"
#include "video_core/renderer_vulkan/vk_texture_runtime.h"
#include "video_core/vr_see_through.h"

#include <vk_mem_alloc.h>

namespace Vulkan {

namespace ST = VideoCore::SeeThrough;

namespace {

constexpr std::size_t kMaxEntries = 4; ///< the top screen's framebuffers: two per eye
constexpr std::size_t kMaxKept = 4;    ///< the colour buffers the eyes are drawn into
constexpr u32 kNoColor = ~0u;          ///< a kept mask whose colour surface went

constexpr std::string_view VERT = R"(
#version 450 core

void main() {
    float x = float((gl_VertexIndex & 1) << 2);
    float y = float((gl_VertexIndex & 2) << 1);
    gl_Position = vec4(x - 1.0, y - 1.0, 0.0, 1.0);
}
)";

// map: the source pixel of an output pixel (vr_see_through.h MapTransfer): x = map.x + map.y *
// out.x, y = map.z + map.w * out.y. depth: the clear value, the tolerance, the depth image's size.
// kept.x: vr_see_through.h MaskFrom (0 the depth, 1 the depth or the kept mask, 2 the kept mask);
// the kept mask has the depth's size. The mask as vr_see_through.h IsSkyFrom and MaskValue.
constexpr std::string_view FRAG = R"(
#version 450 core

layout (location = 0) out vec4 mask;
layout (set = 0, binding = 0) uniform sampler2D depth_tex;
layout (set = 0, binding = 1) uniform sampler2D kept_tex;
layout (push_constant, std140) uniform Info {
    vec4 map;
    vec4 depth;
    vec4 kept;
};

bool Sky(vec2 p) {
    ivec2 t = clamp(ivec2(floor(p)), ivec2(0), ivec2(depth.zw) - 1);
    if (kept.x > 1.5) {
        return texelFetch(kept_tex, t, 0).r < 0.5;
    }
    bool sky = abs(texelFetch(depth_tex, t, 0).r - depth.x) <= depth.y;
    if (kept.x > 0.5 && sky) {
        sky = texelFetch(kept_tex, t, 0).r < 0.5;
    }
    return sky;
}

void main() {
    vec2 o = gl_FragCoord.xy;
    vec2 s = vec2(map.x + map.y * o.x, map.z + map.w * o.y);
    if (Sky(s)) {
        mask = vec4(0.0);
        return;
    }
    vec2 step = max(abs(vec2(map.y, map.w)), vec2(1.0));
    float world = 1.0;
    world += Sky(s + vec2(step.x, 0.0)) ? 0.0 : 1.0;
    world += Sky(s - vec2(step.x, 0.0)) ? 0.0 : 1.0;
    world += Sky(s + vec2(0.0, step.y)) ? 0.0 : 1.0;
    world += Sky(s - vec2(0.0, step.y)) ? 0.0 : 1.0;
    mask = vec4(world / 5.0);
}
)";

// The kept mask (vk_sky_mask.h): 1 where the depth (the kept mask's size) is not the sky, the rest
// left as it is (cleared to 0 by the first keep since the transfer).
constexpr std::string_view KEEP_FRAG = R"(
#version 450 core

layout (location = 0) out vec4 world;
layout (set = 0, binding = 0) uniform sampler2D depth_tex;
layout (push_constant, std140) uniform Info {
    vec4 map;
    vec4 depth;
    vec4 kept;
};

void main() {
    ivec2 t = clamp(ivec2(floor(gl_FragCoord.xy)), ivec2(0), ivec2(depth.zw) - 1);
    if (abs(texelFetch(depth_tex, t, 0).r - depth.x) <= depth.y) {
        discard;
    }
    world = vec4(1.0);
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

} // namespace

SkyMask::SkyMask(const Instance& instance_, Scheduler& scheduler_, RenderManager& renderpass_cache_,
                 DescriptorUpdateQueue& update_queue_)
    : instance{instance_}, scheduler{scheduler_}, renderpass_cache{renderpass_cache_},
      update_queue{update_queue_}, heap{instance, scheduler.GetMasterSemaphore(), BINDINGS, 16} {}

SkyMask::~SkyMask() {
    const vk::Device device = instance.GetDevice();
    for (Entry& e : entries) {
        retired.emplace_back(e.image, 0);
    }
    for (Kept& k : kept) {
        retired.emplace_back(k.image, 0);
    }
    retired.emplace_back(opaque, 0);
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
        device.destroyPipeline(keep_pipeline);
        device.destroyPipelineLayout(layout);
        device.destroyRenderPass(render_pass);
        device.destroyShaderModule(vertex);
        device.destroyShaderModule(fragment);
        device.destroyShaderModule(keep_fragment);
        device.destroySampler(sampler);
    }
}

void SkyMask::Build() {
    const vk::Device device = instance.GetDevice();
    vertex = Compile(VERT, vk::ShaderStageFlagBits::eVertex, device);
    fragment = Compile(FRAG, vk::ShaderStageFlagBits::eFragment, device);
    keep_fragment = Compile(KEEP_FRAG, vk::ShaderStageFlagBits::eFragment, device);
    const vk::PushConstantRange range{vk::ShaderStageFlagBits::eFragment, 0, sizeof(Push)};
    layout = device.createPipelineLayout({.setLayoutCount = 1,
                                          .pSetLayouts = &heap.Layout(),
                                          .pushConstantRangeCount = 1,
                                          .pPushConstantRanges = &range});
    sampler = device.createSampler({.magFilter = vk::Filter::eNearest,
                                    .minFilter = vk::Filter::eNearest,
                                    .mipmapMode = vk::SamplerMipmapMode::eNearest,
                                    .addressModeU = vk::SamplerAddressMode::eClampToEdge,
                                    .addressModeV = vk::SamplerAddressMode::eClampToEdge,
                                    .addressModeW = vk::SamplerAddressMode::eClampToEdge});
    const vk::AttachmentDescription attachment{
        .format = vk::Format::eR8Unorm,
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
    std::array stages = {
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
        .blendEnable = false, .colorWriteMask = vk::ColorComponentFlagBits::eR};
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
    ASSERT_MSG(result == vk::Result::eSuccess, "Unable to build the sky mask's pipeline");
    pipeline = made;
    stages[1].module = keep_fragment;
    const auto [keep_result, keep_made] = device.createGraphicsPipeline({}, info);
    ASSERT_MSG(keep_result == vk::Result::eSuccess, "Unable to build the kept mask's pipeline");
    keep_pipeline = keep_made;
}

SkyMask::Image SkyMask::MakeImage(u32 width, u32 height, bool framebuffer) {
    if (!layout) {
        Build();
    }
    Image out;
    out.width = width;
    out.height = height;
    const vk::ImageCreateInfo image_info = {
        .imageType = vk::ImageType::e2D,
        .format = vk::Format::eR8Unorm,
        .extent = {width, height, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits::e1,
        .usage = vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eColorAttachment |
                 vk::ImageUsageFlagBits::eTransferDst,
    };
    const VmaAllocationCreateInfo alloc_info = {
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
    };
    VkImage unsafe_image{};
    const VkImageCreateInfo unsafe_info = static_cast<VkImageCreateInfo>(image_info);
    if (vmaCreateImage(instance.GetAllocator(), &unsafe_info, &alloc_info, &unsafe_image,
                       &out.allocation, nullptr) != VK_SUCCESS) {
        LOG_ERROR(Render_Vulkan, "See-Through Sky: no memory for a {}x{} mask", width, height);
        return {};
    }
    out.image = vk::Image{unsafe_image};
    const vk::Device device = instance.GetDevice();
    out.view = device.createImageView({.image = out.image,
                                       .viewType = vk::ImageViewType::e2D,
                                       .format = vk::Format::eR8Unorm,
                                       .subresourceRange = kColorRange});
    if (framebuffer) {
        out.framebuffer = device.createFramebuffer({.renderPass = render_pass,
                                                    .attachmentCount = 1,
                                                    .pAttachments = &out.view,
                                                    .width = width,
                                                    .height = height,
                                                    .layers = 1});
    }
    // All 1 (nothing keyed) until a pass writes it, in the General layout it stays in.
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
                               vk::ClearColorValue{std::array{1.0f, 1.0f, 1.0f, 1.0f}},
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

void SkyMask::Retire(Image& image) {
    if (image.image) {
        retired.emplace_back(image, scheduler.CurrentTick());
    }
    image = {};
}

void SkyMask::Collect() {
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

void SkyMask::Make(Surface* depth, int depth_bits, u32 src_width, u32 src_height,
                   const Common::Rectangle<u32>& src_rect, u32 dst_id, u32 dst_width,
                   u32 dst_height, const Common::Rectangle<u32>& dst_rect, u32 color_id,
                   ST::MaskFrom from) {
    Collect();
    auto it = std::find_if(entries.begin(), entries.end(),
                           [&](const Entry& e) { return e.surface_id == dst_id; });
    if (it == entries.end()) {
        if (entries.size() >= kMaxEntries) {
            it = std::min_element(entries.begin(), entries.end(),
                                  [](const Entry& a, const Entry& b) { return a.used < b.used; });
            Retire(it->image);
        } else {
            it = entries.emplace(entries.end());
        }
        it->surface_id = dst_id;
        it->valid = false;
    }
    Entry& entry = *it;
    entry.used = ++uses;
    if (entry.image.width != dst_width || entry.image.height != dst_height) {
        Retire(entry.image);
        entry.image = MakeImage(dst_width, dst_height, true);
    }
    if (!entry.image.image) {
        entry.valid = false;
        return;
    }
    entry.valid = true;

    // The colour surface's kept mask, when one is asked for and fits; used up here.
    vk::ImageView kept_view{};
    if (from == ST::MaskFrom::DepthOrKept || from == ST::MaskFrom::Kept) {
        const auto k = std::find_if(kept.begin(), kept.end(),
                                    [&](const Kept& e) { return e.color_id == color_id; });
        if (k != kept.end() && k->valid && k->image.width == src_width &&
            k->image.height == src_height) {
            kept_view = k->image.view;
            k->valid = false;
        } else {
            from = ST::MaskFrom::Depth;
        }
    }
    if (!depth && !kept_view) { // nothing to make it from: the screen stays whole
        entry.valid = false;
        return;
    }
    if (!kept_view) {
        kept_view = Opaque(); // not read: the binding only has to hold an image
    }

    const ST::Mapping map = ST::MapTransfer({src_rect.left, src_rect.top, src_rect.right,
                                             src_rect.bottom},
                                            {dst_rect.left, dst_rect.top, dst_rect.right,
                                             dst_rect.bottom});
    const Push push{
        .map = {map.offset_x, map.scale_x, map.offset_y, map.scale_y},
        .depth = {depth ? depth->sky_clear_depth : 0.0f, ST::SkyTolerance(depth_bits),
                  static_cast<float>(src_width), static_cast<float>(src_height)},
        .kept = {static_cast<float>(from), 0.0f, 0.0f, 0.0f},
    };
    static int said = 0;
    static int said_kept = 0;
    if (said < 3 || (from != ST::MaskFrom::Depth && said_kept < 3)) { // the first few, for the log
        said++;
        said_kept += from != ST::MaskFrom::Depth ? 1 : 0;
        LOG_INFO(Render_Vulkan,
                 "See-Through Sky: mask {}x{} of surface {}, depth {}x{} cleared to {} ({} bits), "
                 "source ({},{})-({},{}), output ({},{})-({},{}), from {}",
                 dst_width, dst_height, dst_id, src_width, src_height,
                 depth ? depth->sky_clear_depth : -1.0f, depth_bits, src_rect.left,
                 src_rect.bottom, src_rect.right,
                 src_rect.top, dst_rect.left, dst_rect.bottom, dst_rect.right, dst_rect.top,
                 static_cast<int>(from));
    }
    const vk::Rect2D area{
        .offset = {static_cast<s32>(std::min(dst_rect.left, dst_rect.right)),
                   static_cast<s32>(std::min(dst_rect.bottom, dst_rect.top))},
        .extent = {dst_rect.GetWidth(), dst_rect.GetHeight()},
    };
    Pass(pipeline, depth, entry.image, area, kept_view, push, false);
}

bool SkyMask::Keep(Surface& depth, int depth_bits, u32 color_id, bool first) {
    Collect();
    const u32 width = depth.GetScaledWidth();
    const u32 height = depth.GetScaledHeight();
    auto it = std::find_if(kept.begin(), kept.end(),
                           [&](const Kept& k) { return k.color_id == color_id; });
    if (it == kept.end()) {
        // A colour surface made anew (a fill of the whole buffer each frame) takes the image of
        // one that went, of its size if there is one: no new image each frame.
        it = std::find_if(kept.begin(), kept.end(), [&](const Kept& k) {
            return k.color_id == kNoColor && k.image.width == width && k.image.height == height;
        });
        if (it == kept.end()) {
            it = std::find_if(kept.begin(), kept.end(),
                              [](const Kept& k) { return k.color_id == kNoColor; });
        }
        if (it == kept.end()) {
            if (kept.size() >= kMaxKept) {
                it = std::min_element(kept.begin(), kept.end(), [](const Kept& a, const Kept& b) {
                    return a.used < b.used;
                });
            } else {
                it = kept.emplace(kept.end());
            }
        }
        it->color_id = color_id;
        it->valid = false;
    }
    Kept& k = *it;
    k.used = ++uses;
    if (k.image.width != width || k.image.height != height) {
        Retire(k.image);
        k.image = MakeImage(width, height, true);
        k.valid = false;
    }
    if (!k.image.image) {
        k.valid = false;
        return false;
    }
    // What it held is another frame's (or a transfer used it up): it starts empty.
    first = first || !k.valid;
    k.valid = true;

    const Push push{
        .map = {0.0f, 1.0f, 0.0f, 1.0f},
        .depth = {depth.sky_clear_depth, ST::SkyTolerance(depth_bits), static_cast<float>(width),
                  static_cast<float>(height)},
        .kept = {0.0f, 0.0f, 0.0f, 0.0f},
    };
    const vk::Rect2D area{.offset = {0, 0}, .extent = {width, height}};
    Pass(keep_pipeline, &depth, k.image, area, Opaque(), push, first);
    return true;
}

void SkyMask::Pass(vk::Pipeline pass_pipeline, Surface* depth, const Image& image,
                   const vk::Rect2D& area, vk::ImageView kept_view, const Push& push, bool clear) {
    const auto set = heap.Commit();
    const vk::ImageView depth_view = !depth ? kept_view
                                     : depth->type == VideoCore::SurfaceType::DepthStencil
                                         ? depth->DepthView()
                                         : depth->ImageView();
    update_queue.AddImageSampler(set, 0, 0, depth_view, sampler);
    update_queue.AddImageSampler(set, 1, 0, kept_view, sampler);

    renderpass_cache.EndRendering(VideoCore::GpuPasses::Why::Convert);
    scheduler.Record([this, pass_pipeline, push, area, set, clear,
                      depth_image = depth ? depth->Image() : vk::Image{},
                      depth_aspect = depth ? depth->Aspect() : vk::ImageAspectFlags{},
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
        // Without a depth surface only the target's barrier (the kept mask's was at its keep).
        const u32 skip = depth_image ? 0 : 1;
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eLateFragmentTests |
                                   vk::PipelineStageFlagBits::eEarlyFragmentTests |
                                   vk::PipelineStageFlagBits::eTransfer |
                                   vk::PipelineStageFlagBits::eFragmentShader,
                               vk::PipelineStageFlagBits::eFragmentShader |
                                   vk::PipelineStageFlagBits::eColorAttachmentOutput,
                               vk::DependencyFlagBits::eByRegion, {}, {},
                               vk::ArrayProxy<const vk::ImageMemoryBarrier>(
                                   static_cast<u32>(before.size()) - skip, before.data() + skip));
        cmdbuf.beginRenderPass({.renderPass = render_pass,
                                .framebuffer = image.framebuffer,
                                .renderArea = area},
                               vk::SubpassContents::eInline);
        if (clear) {
            const vk::ClearAttachment none{
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .colorAttachment = 0,
                .clearValue = vk::ClearColorValue{std::array{0.0f, 0.0f, 0.0f, 0.0f}},
            };
            cmdbuf.clearAttachments(none, vk::ClearRect{area, 0, 1});
        }
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eGraphics, pass_pipeline);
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

void SkyMask::Invalidate(u32 dst_id) {
    for (Entry& e : entries) {
        if (e.surface_id == dst_id) {
            e.valid = false;
        }
    }
}

void SkyMask::Forget(u32 surface_id) {
    for (auto it = entries.begin(); it != entries.end();) {
        if (it->surface_id == surface_id) {
            Retire(it->image);
            it = entries.erase(it);
        } else {
            ++it;
        }
    }
    for (Kept& k : kept) {
        if (k.color_id == surface_id) {
            k.color_id = kNoColor; // its image stays for the next colour surface
            k.valid = false;
        }
    }
}

vk::ImageView SkyMask::ViewFor(u32 dst_id) const {
    for (const Entry& e : entries) {
        if (e.surface_id == dst_id && e.valid) {
            return e.image.view;
        }
    }
    return {};
}

vk::ImageView SkyMask::Opaque() {
    if (!opaque.image) {
        opaque = MakeImage(1, 1, false);
    }
    return opaque.view;
}

} // namespace Vulkan
