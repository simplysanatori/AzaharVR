// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Next-gen 3D: Synthetic 3D's Depth Shift (video_core/vr_depth_shift.h). At the top screen's
// display transfer, one pass per eye reads the colour buffer the game drew and its depth (the
// pair See-Through Sky keeps) and writes that eye's picture, the size of the transfer's output.
// The present pass shows them in place of the transferred picture.
//
// Cost: two full-screen triangles per transfer; per pixel nine depth fetches for the
// convergence, four for the shift and one colour fetch; nothing while Depth Shift is off.

#pragma once

#include <array>
#include <vector>

#include "common/common_types.h"
#include "common/math_util.h"
#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_resource_pool.h"

VK_DEFINE_HANDLE(VmaAllocation)

namespace Vulkan {

class DescriptorUpdateQueue;
class Instance;
class RenderManager;
class Scheduler;
class Surface;

/// The emulation thread.
class DepthShift {
public:
    DepthShift(const Instance& instance, Scheduler& scheduler, RenderManager& renderpass_cache,
               DescriptorUpdateQueue& update_queue);
    ~DepthShift();
    DepthShift(const DepthShift&) = delete;
    DepthShift& operator=(const DepthShift&) = delete;

    /// After the blit of a display transfer into surface `dst_id` (`dst_width` x `dst_height`,
    /// scaled): both eyes' pictures of `dst_rect`, from `color` and its `depth` (the same size)
    /// over the blit's `src_rect`, at 3D Depth `depth_pct`; `depth_bits` 16 or 24.
    void Make(Surface& color, Surface& depth, int depth_bits, const Common::Rectangle<u32>& src_rect,
              u32 dst_id, u32 dst_width, u32 dst_height, const Common::Rectangle<u32>& dst_rect,
              u32 depth_pct);
    /// A transfer into `dst_id` without the eyes' pictures: the old ones no longer fit.
    void Invalidate(u32 dst_id);
    /// The surface went (its id may be used again).
    void Forget(u32 surface_id);
    /// The eye's picture (0 left, 1 right) of the transfer into `dst_id`, or null.
    vk::ImageView ViewFor(u32 dst_id, int eye) const;

private:
    struct Image {
        vk::Image image;
        VmaAllocation allocation{};
        vk::ImageView view;
        vk::Framebuffer framebuffer;
        u32 width = 0, height = 0;
    };
    struct Entry {
        u32 surface_id = 0;
        std::array<Image, 2> eyes;
        bool valid = false;
        u64 used = 0;
    };
    /// The pass's push constants (the shader's Info).
    struct Push {
        std::array<float, 4> map;   ///< the source pixel of an output pixel (MapTransfer)
        std::array<float, 4> src;   ///< the source's size, the clear depth, reversed (0 or 1)
        std::array<float, 4> shift; ///< the eye's signed shift, the axis (0 x, 1 y), its range
        std::array<float, 4> conv;  ///< the middle of the source, for the convergence depth
        std::array<float, 4> extra; ///< the sky's depth tolerance, the near limit
    };

    Image MakeImage(u32 width, u32 height);
    void Retire(Image& image);
    void Collect();
    void Build();
    void Pass(Surface& color, Surface& depth, const Image& image, const vk::Rect2D& area,
              const Push& push);

    const Instance& instance;
    Scheduler& scheduler;
    RenderManager& renderpass_cache;
    DescriptorUpdateQueue& update_queue;
    DescriptorHeap heap;
    vk::RenderPass render_pass;
    vk::PipelineLayout layout;
    vk::Pipeline pipeline;
    vk::ShaderModule vertex, fragment;
    vk::Sampler linear, nearest;

    std::vector<Entry> entries;
    std::vector<std::pair<Image, u64>> retired; ///< and the tick after which it is free
    u64 uses = 0;
};

} // namespace Vulkan
