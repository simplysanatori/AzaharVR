// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR passthrough: See-Through Sky's mask (video_core/vr_see_through.h). One pass at the top
// screen's display transfer reads the depth buffer drawn with the transferred colour buffer and
// writes an R8 image the size of the transfer's output: 0 where the game drew only its sky,
// 1 where it drew its world (a one-pixel soft edge). The XR present pass reads it.
//
// A depth cleared or left within the frame is first kept into the colour buffer's kept mask (R8,
// the depth's size: 1 where it held world), which the transfer's pass merges in.
//
// Cost: one full-screen triangle per transfer (an eye's picture), five depth texel fetches and
// one byte written per pixel (five kept texel fetches more after a keep); one full-screen
// triangle per keep, only in games that clear depth within a frame; nothing at all while
// See-Through Sky is off.

#pragma once

#include <array>
#include <vector>

#include "common/common_types.h"
#include "common/math_util.h"
#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_resource_pool.h"
#include "video_core/vr_see_through.h"

VK_DEFINE_HANDLE(VmaAllocation)

namespace Vulkan {

class DescriptorUpdateQueue;
class Instance;
class RenderManager;
class Scheduler;
class Surface;

/// The emulation thread.
class SkyMask {
public:
    SkyMask(const Instance& instance, Scheduler& scheduler, RenderManager& renderpass_cache,
            DescriptorUpdateQueue& update_queue);
    ~SkyMask();
    SkyMask(const SkyMask&) = delete;
    SkyMask& operator=(const SkyMask&) = delete;

    /// After the blit of a display transfer into surface `dst_id` (`dst_width` x `dst_height`,
    /// scaled): the mask of `dst_rect` from `depth` over the blit's `src_rect` in the drawn
    /// colour surface `color_id` (`src_width` x `src_height`, scaled, as its depth), merged with
    /// that surface's kept mask as `from` says (vr_see_through.h MaskFrom). `depth` is null when
    /// its surface went: then only MaskFrom::Kept makes a mask.
    void Make(Surface* depth, int depth_bits, u32 src_width, u32 src_height,
              const Common::Rectangle<u32>& src_rect, u32 dst_id, u32 dst_width, u32 dst_height,
              const Common::Rectangle<u32>& dst_rect, u32 color_id,
              VideoCore::SeeThrough::MaskFrom from);
    /// Before `depth`, drawn with colour surface `color_id`, is cleared or left: where it holds
    /// the world goes into that surface's kept mask (`first`: since its last transfer, the kept
    /// mask starts empty). False when it could not.
    bool Keep(Surface& depth, int depth_bits, u32 color_id, bool first);
    /// A transfer into `dst_id` without a mask: its old mask no longer fits its picture.
    void Invalidate(u32 dst_id);
    /// The surface went (its id may be used again).
    void Forget(u32 surface_id);
    /// The mask of the picture in surface `dst_id`, or null.
    vk::ImageView ViewFor(u32 dst_id) const;
    /// A 1 x 1 mask of 1 (nothing keyed), for the screens without one.
    vk::ImageView Opaque();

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
        Image image;
        bool valid = false;
        u64 used = 0;
    };
    /// A colour surface's kept mask.
    struct Kept {
        u32 color_id = 0;
        Image image;
        bool valid = false;
        u64 used = 0;
    };

    Image MakeImage(u32 width, u32 height, bool framebuffer);
    void Retire(Image& image);
    void Collect();
    void Build();
    /// The passes' push constants (the shaders' Info).
    struct Push {
        std::array<float, 4> map;   ///< the source pixel of an output pixel (MapTransfer)
        std::array<float, 4> depth; ///< the clear value, the tolerance, the depth image's size
        std::array<float, 4> kept;  ///< x: the MaskFrom code (mask pass)
    };
    /// Records one pass into `image` (General layout) over `area`, reading `depth` (or, when
    /// null, `kept_view` in its place) and `kept_view`; `clear`: the area is set to 0 first.
    void Pass(vk::Pipeline pass_pipeline, Surface* depth, const Image& image,
              const vk::Rect2D& area, vk::ImageView kept_view, const Push& push, bool clear);

    const Instance& instance;
    Scheduler& scheduler;
    RenderManager& renderpass_cache;
    DescriptorUpdateQueue& update_queue;
    DescriptorHeap heap;
    vk::RenderPass render_pass;
    vk::PipelineLayout layout;
    vk::Pipeline pipeline;
    vk::Pipeline keep_pipeline;
    vk::ShaderModule vertex, fragment, keep_fragment;
    vk::Sampler sampler;

    std::vector<Entry> entries;
    std::vector<Kept> kept;
    std::vector<std::pair<Image, u64>> retired; ///< and the tick after which it is free
    Image opaque;
    u64 uses = 0;
};

} // namespace Vulkan
