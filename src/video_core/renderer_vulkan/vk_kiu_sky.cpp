// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR: vk_kiu_sky.h.

#include "common/assert.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_kiu_sky.h"
#include "video_core/renderer_vulkan/vk_render_manager.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"

#include <vk_mem_alloc.h>

namespace Vulkan {

KiuSkySampler::KiuSkySampler(const Instance& instance_, Scheduler& scheduler_,
                             RenderManager& renderpass_cache_)
    : instance{instance_}, scheduler{scheduler_}, renderpass_cache{renderpass_cache_} {
    const VkImageCreateInfo image_info = static_cast<VkImageCreateInfo>(vk::ImageCreateInfo{
        .imageType = vk::ImageType::e2D,
        .format = vk::Format::eR8G8B8A8Unorm,
        .extent = {kSize, kSize, 1},
        .mipLevels = kLevels,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
        .usage = vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst,
        .initialLayout = vk::ImageLayout::eUndefined,
    });
    const VmaAllocationCreateInfo image_alloc = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    VkImage raw_image{};
    VkResult result = vmaCreateImage(instance.GetAllocator(), &image_info, &image_alloc,
                                     &raw_image, &image_allocation, nullptr);
    ASSERT_MSG(result == VK_SUCCESS, "kiu sky: the small image was not made");
    image = vk::Image{raw_image};

    const VkBufferCreateInfo buffer_info = static_cast<VkBufferCreateInfo>(vk::BufferCreateInfo{
        .size = kSlots * 4,
        .usage = vk::BufferUsageFlagBits::eTransferDst,
    });
    const VmaAllocationCreateInfo buffer_alloc = {
        .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT,
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
    };
    VkBuffer raw_buffer{};
    VmaAllocationInfo info{};
    result = vmaCreateBuffer(instance.GetAllocator(), &buffer_info, &buffer_alloc, &raw_buffer,
                             &buffer_allocation, &info);
    ASSERT_MSG(result == VK_SUCCESS, "kiu sky: the read-back buffer was not made");
    buffer = vk::Buffer{raw_buffer};
    mapped = static_cast<const u8*>(info.pMappedData);
}

KiuSkySampler::~KiuSkySampler() {
    vmaDestroyBuffer(instance.GetAllocator(), static_cast<VkBuffer>(buffer), buffer_allocation);
    vmaDestroyImage(instance.GetAllocator(), static_cast<VkImage>(image), image_allocation);
}

void KiuSkySampler::Sample(vk::Image source, const Common::Rectangle<u32>& rect) {
    if (!source || rect.GetWidth() == 0 || rect.GetHeight() == 0) {
        return;
    }
    renderpass_cache.EndRendering(VideoCore::GpuPasses::Why::Blit);
    const u32 slot = next;
    next = (next + 1) % kSlots;
    ticks[slot] = scheduler.CurrentTick();
    pending[slot] = true;
    const bool first = fresh;
    fresh = false;
    scheduler.Record([source, small = image, buffer = buffer, slot, first,
                      x0 = static_cast<s32>(rect.left), y0 = static_cast<s32>(rect.bottom),
                      x1 = static_cast<s32>(rect.right),
                      y1 = static_cast<s32>(rect.top)](vk::CommandBuffer cmdbuf) {
        const auto level = [](u32 l) {
            return vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, l, 1, 0, 1};
        };
        const vk::ImageSubresourceRange whole{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        // The picture: written as an attachment, read by the blit (it stays general).
        const vk::ImageMemoryBarrier src_in{
            .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
            .dstAccessMask = vk::AccessFlagBits::eTransferRead,
            .oldLayout = vk::ImageLayout::eGeneral,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = source,
            .subresourceRange = whole,
        };
        // Every level of the small image to be written (what it held is not needed).
        const vk::ImageMemoryBarrier small_in{
            .srcAccessMask = first ? vk::AccessFlags{} : vk::AccessFlagBits::eTransferRead,
            .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
            .oldLayout = vk::ImageLayout::eUndefined,
            .newLayout = vk::ImageLayout::eTransferDstOptimal,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = small,
            .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, kLevels, 0, 1},
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput |
                                   vk::PipelineStageFlagBits::eTransfer,
                               vk::PipelineStageFlagBits::eTransfer, {}, {}, {},
                               std::array{src_in, small_in});
        const auto blit = [&](vk::Image from, vk::ImageLayout from_layout, u32 from_level,
                              std::array<vk::Offset3D, 2> from_box, u32 to_level, s32 to_size) {
            const vk::ImageBlit region{
                .srcSubresource = {vk::ImageAspectFlagBits::eColor, from_level, 0, 1},
                .srcOffsets = from_box,
                .dstSubresource = {vk::ImageAspectFlagBits::eColor, to_level, 0, 1},
                .dstOffsets = std::array{vk::Offset3D{0, 0, 0}, vk::Offset3D{to_size, to_size, 1}},
            };
            cmdbuf.blitImage(from, from_layout, small, vk::ImageLayout::eTransferDstOptimal,
                             region, vk::Filter::eLinear);
        };
        blit(source, vk::ImageLayout::eGeneral, 0,
             {vk::Offset3D{x0, y0, 0}, vk::Offset3D{x1, y1, 1}}, 0, static_cast<s32>(kSize));
        // Halved four times: each texel the mean of four.
        for (u32 l = 0; l + 1 < kLevels; ++l) {
            const vk::ImageMemoryBarrier to_src{
                .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
                .dstAccessMask = vk::AccessFlagBits::eTransferRead,
                .oldLayout = vk::ImageLayout::eTransferDstOptimal,
                .newLayout = vk::ImageLayout::eTransferSrcOptimal,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = small,
                .subresourceRange = level(l),
            };
            cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                   vk::PipelineStageFlagBits::eTransfer, {}, {}, {}, to_src);
            const s32 size = static_cast<s32>(kSize >> l);
            blit(small, vk::ImageLayout::eTransferSrcOptimal, l,
                 {vk::Offset3D{0, 0, 0}, vk::Offset3D{size, size, 1}}, l + 1, size / 2);
        }
        const vk::ImageMemoryBarrier last{
            .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
            .dstAccessMask = vk::AccessFlagBits::eTransferRead,
            .oldLayout = vk::ImageLayout::eTransferDstOptimal,
            .newLayout = vk::ImageLayout::eTransferSrcOptimal,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = small,
            .subresourceRange = level(kLevels - 1),
        };
        // The picture is drawn into again after the blit read it.
        const vk::ImageMemoryBarrier src_out{
            .srcAccessMask = vk::AccessFlagBits::eTransferRead,
            .dstAccessMask = vk::AccessFlagBits::eColorAttachmentRead |
                             vk::AccessFlagBits::eColorAttachmentWrite,
            .oldLayout = vk::ImageLayout::eGeneral,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = source,
            .subresourceRange = whole,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                               vk::PipelineStageFlagBits::eTransfer |
                                   vk::PipelineStageFlagBits::eColorAttachmentOutput,
                               {}, {}, {}, std::array{last, src_out});
        const vk::BufferImageCopy copy{
            .bufferOffset = slot * 4,
            .imageSubresource = {vk::ImageAspectFlagBits::eColor, kLevels - 1, 0, 1},
            .imageExtent = {1, 1, 1},
        };
        cmdbuf.copyImageToBuffer(small, vk::ImageLayout::eTransferSrcOptimal, buffer, copy);
        const vk::BufferMemoryBarrier to_host{
            .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
            .dstAccessMask = vk::AccessFlagBits::eHostRead,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = buffer,
            .offset = slot * 4,
            .size = 4,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                               vk::PipelineStageFlagBits::eHost, {}, {}, to_host, {});
    });
}

std::optional<std::array<u8, 4>> KiuSkySampler::Take() {
    s32 best = -1;
    for (u32 i = 0; i < kSlots; ++i) {
        if (pending[i] && scheduler.IsFree(ticks[i]) &&
            (best < 0 || ticks[i] >= ticks[static_cast<u32>(best)])) {
            best = static_cast<s32>(i);
        }
    }
    if (best < 0) {
        return std::nullopt;
    }
    // The ones as old or older are done with too.
    for (u32 i = 0; i < kSlots; ++i) {
        if (pending[i] && ticks[i] <= ticks[static_cast<u32>(best)] && scheduler.IsFree(ticks[i])) {
            pending[i] = false;
        }
    }
    vmaInvalidateAllocation(instance.GetAllocator(), buffer_allocation, 0, VK_WHOLE_SIZE);
    const u8* p = mapped + static_cast<u32>(best) * 4;
    return std::array<u8, 4>{p[0], p[1], p[2], p[3]};
}

} // namespace Vulkan
