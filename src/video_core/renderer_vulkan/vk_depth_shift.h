// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Next-gen 3D: Synthetic 3D's Depth Shift (video_core/vr_depth_shift.h). At the top screen's
// display transfer, one pass per eye reads the colour buffer the game drew and its depth (the
// pair See-Through Sky keeps) and writes that eye's picture, the size of the transfer's output.
// The present pass shows them in place of the transferred picture.
//
// Cost: three full-screen triangles per transfer: the shift map at the source's pixels (up to 25
// depth fetches a pixel, doubled for 2x vertical AA, plus the layer test's colour fetches: 2 to 10,
// and for a pixel that is not a layer 2 per probe of up to 24 around it, most stopping at the
// first side without one), then
// per eye one map fetch per search step (12-28 steps, a few more at an edge) and one colour fetch;
// nothing while Depth Shift is off. AZAHARVR_DEPTH_SHIFT_MAP=0 goes back to the single pass per
// eye without the map (no edge spread; the depth read at every step).

#pragma once

#include <array>
#include <vector>

#include "common/common_types.h"
#include "common/math_util.h"
#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_resource_pool.h"
#include "video_core/vr_depth_shift.h"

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
    /// over the blit's `src_rect`, at 3D Depth `depth_pct`; `depth_bits` 16 or 24. `before`: the
    /// scene before its 2D layers (vk_true_stereo.h LayerDraw), the layers kept at the screen.
    void Make(Surface& color, Surface& depth, int depth_bits, const Common::Rectangle<u32>& src_rect,
              u32 dst_id, u32 dst_width, u32 dst_height, const Common::Rectangle<u32>& dst_rect,
              u32 depth_pct, Surface* before = nullptr);
    /// True 3D: the right eye's picture only, from the right eye's `color` (vk_true_stereo.h),
    /// unshifted; the left eye keeps the transferred picture. `depth` (nullable if cleared before
    /// transfer without a kept snapshot) is the left's depth for the convergence probe.
    void MakeRight(Surface& color, Surface* depth, int depth_bits,
                   const Common::Rectangle<u32>& src_rect, u32 dst_id, u32 dst_width,
                   u32 dst_height, const Common::Rectangle<u32>& dst_rect);
    /// True 3D: the convergence from the depth of a scene drawn into a buffer of its own (before
    /// it is laid into the shown buffer, whose depth the layers may write): the middle of `rect`
    /// of `depth`. The transfer's own probe is skipped for this frame.
    void ProbeScene(Surface& color, Surface& depth, const Common::Rectangle<u32>& rect);
    /// True 3D's convergence depth (vr_depth_shift.h q_c for Z-buffer, u_c for W-buffer), from
    /// the depth of the middle of the last pictures (read back a frame or two late; 0 when none
    /// yet, all sky, or when the cached probe was taken in the opposite depth-buffering mode).
    float Convergence();
    float Convergence(bool want_wbuffer);
    /// A top screen transfer of `src_rect` into `dst_rect`: vr_depth_shift.h g_top_axis_sign.
    static void PublishAxis(const Common::Rectangle<u32>& src_rect,
                            const Common::Rectangle<u32>& dst_rect);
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
        bool shift_map = false; ///< the shift map's format and render pass
    };
    struct Entry {
        u32 surface_id = 0;
        std::array<Image, 2> eyes;
        bool valid = false;
        bool right_only = false; ///< True 3D: the left eye is the transferred picture
        u64 used = 0;
    };
    /// The pass's push constants (the shader's Info).
    struct Push {
        std::array<float, 4> map;   ///< the source pixel of an output pixel (MapTransfer)
        std::array<float, 4> src;   ///< the source's size, the clear depth, reversed (0 or 1)
        std::array<float, 4> shift; ///< the eye's signed shift, the axis (0 x, 1 y), its range
        std::array<float, 4> conv;  ///< the middle of the source, for the convergence depth
        std::array<float, 4> extra; ///< the sky's depth tolerance, the near limit, debug, q_c
        std::array<float, 4> layer{}; ///< x: before_tex on, y: diff tol, z: hud shift, w: W-buffer
    };

    Image MakeImage(u32 width, u32 height, bool shift_map = false);
    Entry* Prepare(u32 dst_id, u32 dst_width, u32 dst_height);
    static Push Wide(const Push& push);

    Push BasePush(Surface& color, Surface& depth, int depth_bits,
                  const Common::Rectangle<u32>& src_rect, const Common::Rectangle<u32>& dst_rect,
                  float* shift_px, u32 depth_pct, bool* along_y) const;
    void Probe(Surface& color, Surface& depth, const Push& push);
    void Retire(Image& image);
    void Collect();
    void Build();
    /// `map`: the shift map in place of the depth (the eye passes over it).
    void Pass(vk::Pipeline pass_pipeline, Surface& color, Surface& depth, const Image& image,
              const vk::Rect2D& area, const Push& push, Surface* before = nullptr,
              const Image* map = nullptr);

    const Instance& instance;
    Scheduler& scheduler;
    RenderManager& renderpass_cache;
    DescriptorUpdateQueue& update_queue;
    DescriptorHeap heap;
    vk::RenderPass render_pass;
    vk::PipelineLayout layout;
    vk::Pipeline pipeline;
    vk::Pipeline probe_pipeline; ///< the convergence probe: one pixel, q_c in two bytes
    vk::ShaderModule vertex, fragment, probe_fragment;
    vk::RenderPass map_render_pass;  ///< the shift map's (R16G16 float)
    vk::Pipeline map_pipeline;       ///< the shift map (MAP_FRAG)
    vk::Pipeline mapped_pipeline;    ///< an eye's picture over the shift map (MAPPED_FRAG)
    vk::ShaderModule map_fragment, mapped_fragment;
    Image shift_map; ///< the size of the source; made again when that changes
    vk::Sampler linear, nearest;

    std::vector<Entry> entries;
    Image probe;                       ///< 1x1, the probe's output
    vk::Buffer probe_buffer;           ///< host-visible, the probe read back
    VmaAllocation probe_allocation{};
    u8* probe_mapped = nullptr;
    u64 probe_tick = 0;                ///< the probe's copy is done after this tick
    bool probe_pending = false;
    bool probe_wbuffer = false; ///< whether the in-flight probe sampled a W-buffered depth target
    bool scene_probed = false; ///< ProbeScene this frame: MakeRight leaves the probe
    float convergence_z = 0.0f;
    float convergence_w = 0.0f;
    bool last_wbuffer = false;
    VideoCore::DepthShift::ConvergenceEase ease_z;
    VideoCore::DepthShift::ConvergenceEase ease_w;
    std::vector<std::pair<Image, u64>> retired; ///< and the tick after which it is free
    u64 uses = 0;
    int logged_make = 0; ///< first few Make() calls logged per game boot
    bool logged_conv_z = false; ///< first non-zero Z-buffer convergence logged per game boot
    bool logged_conv_w = false; ///< first non-zero W-buffer convergence logged per game boot
};

} // namespace Vulkan
