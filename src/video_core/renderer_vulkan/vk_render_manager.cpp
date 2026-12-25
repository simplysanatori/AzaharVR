// Copyright 2024-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#include <chrono> // AzaharFrame flushpass
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string_view> // AzaharFrame passbarrier
#include <utility>
#include <limits>
#include <boost/container/static_vector.hpp>
#include "common/assert.h"
#include "common/settings.h"
#include "video_core/rasterizer_cache/pixel_format.h"
#include "common/frame_test_switches.h" // AzaharVR foveation
#include "video_core/renderer_vulkan/vk_foveation.h"
#include "video_core/vr_gaze.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_render_manager.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_texture_runtime.h"
#include "video_core/surface_sync.h" // AzaharFrame eyeshaders

#include <vk_mem_alloc.h> // AzaharVR foveation

namespace Vulkan {

constexpr u32 MinDrawsToFlush = 20;

using VideoCore::PixelFormat;
using VideoCore::SurfaceType;

namespace {
constexpr std::size_t kPassImages = 4; ///< Framebuffer::Images

/// The images (or aspects) of the ending pass, then those of the next framebuffer.
template <typename T>
std::array<T, 2 * kPassImages> PassPair(const std::array<T, kPassImages>& open,
                                        const std::array<T, kPassImages>& next) {
    std::array<T, 2 * kPassImages> both{};
    std::copy(open.begin(), open.end(), both.begin());
    std::copy(next.begin(), next.end(), both.begin() + kPassImages);
    return both;
}

/// Records a pass's end and the barrier after it, for the ending pass's images and the next
/// framebuffer's (kPassImages each: colour, depth and their multisampled ones; empty ones skipped):
/// what the next pass on any of them, or a read of them, waits for.
// AzaharFrame passbarrier: true (the default) puts the plain path's pass-end barrier on the next
// framebuffer's images as well as the ending pass's; AZAHARFRAME_PASS_BARRIER=open only on the
// ending pass's (the 12-07 behaviour). Read once, logged once.
bool PassBarrierNextToo() {
    static const bool next_too = [] {
        const char* v = std::getenv("AZAHARFRAME_PASS_BARRIER");
        const bool both = !(v && std::string_view{v} == "open");
        LOG_INFO(Render_Vulkan, "passbarrier: a pass end waits on {}",
                 both ? "its own images and the next pass's" : "its own images only");
        return both;
    }();
    return next_too;
}

void RecordPassEnd(Scheduler& scheduler, const std::array<vk::Image, 2 * kPassImages>& images,
                   const std::array<vk::ImageAspectFlags, 2 * kPassImages>& aspects,
                   bool open_shadow,
                   bool next_shadow, bool use_density_offset = false,
                   vk::Offset2D density_offset = {}) {
    scheduler.Record([images, aspects, open_shadow, next_shadow, use_density_offset,
                      density_offset](vk::CommandBuffer cmdbuf) {
        u32 num_barriers = 0;
        vk::PipelineStageFlags pipeline_flags{};
        std::array<vk::ImageMemoryBarrier, 2 * kPassImages> barriers;
        for (u32 i = 0; i < images.size(); i++) {
            if (!images[i]) {
                continue;
            }
            bool duplicate = false;
            for (u32 j = 0; j < num_barriers; j++) {
                if (barriers[j].image == images[i] &&
                    barriers[j].subresourceRange.aspectMask == aspects[i]) {
                    duplicate = true;
                    break;
                }
            }
            if (duplicate) {
                continue;
            }
            const bool is_color = static_cast<bool>(aspects[i] & vk::ImageAspectFlagBits::eColor);
            const bool is_shadow = i < kPassImages ? open_shadow : next_shadow;
            // The next pass may draw into the same image: the render passes have no dependencies of
            // their own, so without the attachment accesses here it could start from old contents
            // (Kid Icarus: Uprising's ground, in one eye, once nothing waited for the GPU between).
            vk::AccessFlags src_access_flags{};
            vk::AccessFlags dst_access_flags =
                vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eTransferRead;
            if (is_color) {
                dst_access_flags |= vk::AccessFlagBits::eColorAttachmentRead |
                                    vk::AccessFlagBits::eColorAttachmentWrite;
                pipeline_flags |= is_shadow ? vk::PipelineStageFlagBits::eFragmentShader
                                            : vk::PipelineStageFlagBits::eColorAttachmentOutput;
                src_access_flags = is_shadow ? vk::AccessFlagBits::eShaderWrite
                                             : vk::AccessFlagBits::eColorAttachmentWrite;
            } else {
                dst_access_flags |= vk::AccessFlagBits::eDepthStencilAttachmentRead |
                                    vk::AccessFlagBits::eDepthStencilAttachmentWrite;
                pipeline_flags |= vk::PipelineStageFlagBits::eEarlyFragmentTests |
                                  vk::PipelineStageFlagBits::eLateFragmentTests;
                src_access_flags = vk::AccessFlagBits::eDepthStencilAttachmentWrite;
            }
            barriers[num_barriers++] = vk::ImageMemoryBarrier{
                .srcAccessMask = src_access_flags,
                .dstAccessMask = dst_access_flags,
                .oldLayout = vk::ImageLayout::eGeneral,
                .newLayout = vk::ImageLayout::eGeneral,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = images[i],
                .subresourceRange{
                    .aspectMask = aspects[i],
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = VK_REMAINING_ARRAY_LAYERS,
                },
            };
        }
        if (use_density_offset) {
            const vk::SubpassFragmentDensityMapOffsetEndInfoQCOM offset_info{
                .fragmentDensityOffsetCount = 1u,
                .pFragmentDensityOffsets = &density_offset,
            };
            const vk::SubpassEndInfo end_info{.pNext = &offset_info};
            cmdbuf.endRenderPass2KHR(end_info);
        } else {
            cmdbuf.endRenderPass();
        }
        if (num_barriers == 0) {
            return;
        }
        cmdbuf.pipelineBarrier(pipeline_flags,
                               vk::PipelineStageFlagBits::eFragmentShader |
                                   vk::PipelineStageFlagBits::eTransfer |
                                   vk::PipelineStageFlagBits::eColorAttachmentOutput |
                                   vk::PipelineStageFlagBits::eEarlyFragmentTests |
                                   vk::PipelineStageFlagBits::eLateFragmentTests,
                               vk::DependencyFlagBits::eByRegion, 0, nullptr, 0, nullptr,
                               num_barriers, barriers.data());
    });
}
} // namespace

RenderManager::RenderManager(const Instance& instance, Scheduler& scheduler)
    : instance{instance}, scheduler{scheduler},
      timing{scheduler.PassTimer().Enable()} { // AzaharFrame gpupasses
    ReadMergeSwitch();
}

// AzaharFrame gpumerge: the switch, once a game frame (a run never spans frames: the presentation
// ends it).
void RenderManager::ReadMergeSwitch() {
    const auto value = Common::FrameTestSwitches::Value(VideoCore::GpuMerge::kSwitch);
    const VideoCore::GpuMerge::Flags flags =
        VideoCore::GpuMerge::Parse(value ? value->c_str() : nullptr);
    if (!merge_read || flags != merge) {
        LOG_INFO(Render_Vulkan, "gpu merge: eyes {}, fov {} ({}={})", flags.eyes ? "on" : "off",
                 flags.fov ? "on" : "off", VideoCore::GpuMerge::kSwitch,
                 value ? *value : std::string{"unset"});
    }
    merge = flags;
    merge_read = true;
    // AzaharFrame eyeshaders: a new surface's barriers (surface_sync.h), on the same beat
    const auto sync_value = Common::FrameTestSwitches::Value(VideoCore::SurfaceSync::kSwitch);
    const VideoCore::SurfaceSync::Flags sync =
        VideoCore::SurfaceSync::Parse(sync_value ? sync_value->c_str() : nullptr);
    if (!sync_read || sync != surface_sync) {
        LOG_INFO(Render_Vulkan, "surface sync: first {}, init {}, copy {} ({}={})",
                 sync.first ? "on" : "off", sync.init ? "on" : "off", sync.copy ? "on" : "off",
                 VideoCore::SurfaceSync::kSwitch, sync_value ? *sync_value : std::string{"unset"});
    }
    VideoCore::SurfaceSync::Set(sync);
    surface_sync = sync;
    sync_read = true;
}

RenderManager::~RenderManager() {
    for (DensityImage& d : density_images) { // AzaharVR foveation
        instance.GetDevice().destroyImageView(d.view);
        vmaDestroyImage(instance.GetAllocator(), static_cast<VkImage>(d.image), d.allocation);
    }
    // AzaharVR foveation
    for (RateImage& r : rate_images) {
        instance.GetDevice().destroyImageView(r.view);
        vmaDestroyImage(instance.GetAllocator(), static_cast<VkImage>(r.image), r.allocation);
        vmaDestroyBuffer(instance.GetAllocator(), static_cast<VkBuffer>(r.staging),
                         r.staging_allocation);
    }
    if (full_rate.image) {
        instance.GetDevice().destroyImageView(full_rate.view);
        vmaDestroyImage(instance.GetAllocator(), static_cast<VkImage>(full_rate.image),
                        full_rate.allocation);
    }
}

void RenderManager::BeginRendering(const Framebuffer* framebuffer,
                                   Common::Rectangle<u32> draw_rect) {
    const vk::Rect2D render_area = {
        .offset{
            .x = static_cast<s32>(draw_rect.left),
            .y = static_cast<s32>(draw_rect.bottom),
        },
        .extent{
            .width = draw_rect.GetWidth(),
            .height = draw_rect.GetHeight(),
        },
    };
    // AzaharVR foveation: the gaze moves the full rate area. gpumerge (fov): not while a pass on
    // this framebuffer or a run is open (the update ends it); the next pass that begins moves it.
    if (framebuffer->fsr_picture &&
        !(merge.fov && pass.render_pass && (run || pass.framebuffer == framebuffer->Handle()))) {
        RefreshShadingRate(framebuffer->RateWidth(), framebuffer->RateHeight(), draw_rect);
    }
    std::array<u32, 4> density_rect{};
    const vk::ImageView density = DensityFor(framebuffer, density_rect); // AzaharVR foveation
    const vk::RenderPass density_pass =
        density ? GetRenderpassDensity(framebuffer->Format(SurfaceType::Color),
                                       framebuffer->Format(SurfaceType::Depth))
                : vk::RenderPass{};
    const bool use_density_offset =
        static_cast<bool>(density) && instance.IsFragmentDensityMapOffsetSupported();
    const RenderPass new_pass = {
        .framebuffer = density ? framebuffer->DensityHandle(density, density_pass)
                               : framebuffer->Handle(),
        .render_pass = density ? density_pass : framebuffer->RenderPass(),
        .render_area = render_area,
        .clears = {},
        .do_clear = false,
        .density_offset = use_density_offset,
        .density_rect = density_rect,
    };
    const auto new_images = framebuffer->Images();
    if (timing && pass.render_pass && open_images[0] && open_images[0] == new_images[0] &&
        open_images[1] != new_images[1]) { // AzaharFrame gpumerge: the same colour image
        next_why = !new_images[1]      ? VideoCore::GpuPasses::Why::DepthOff
                   : !open_images[1]   ? VideoCore::GpuPasses::Why::DepthOn
                                       : VideoCore::GpuPasses::Why::Target;
    }
    images = new_images;
    aspects = framebuffer->Aspects();
    shadow_rendering = framebuffer->shadow_rendering;
    next_framebuffer = framebuffer; // AzaharFrame gpupasses: a game pass (bookkeeping only)
    BeginRendering(new_pass);
}

void RenderManager::BeginRendering(const RenderPass& new_pass) {
    const Framebuffer* const framebuffer = std::exchange(next_framebuffer, nullptr);
    const VideoCore::GpuPasses::Why why = std::exchange(next_why, VideoCore::GpuPasses::Why::None);
    if (pass == new_pass) [[likely]] {
        num_draws++;
        return;
    }
    // AzaharFrame gpumerge (eyes): two passes open, one of them recorded aside (gpu_merge.h).
    if (merge.eyes || run) {
        const VideoCore::GpuMerge::Pass key = KeyOf(new_pass, framebuffer);
        switch (VideoCore::GpuMerge::Decide(pass.render_pass ? &open_key : nullptr,
                                            run ? &parked.key : nullptr, key, merge.eyes)) {
        case VideoCore::GpuMerge::Step::Continue:
            num_draws++;
            return;
        case VideoCore::GpuMerge::Step::Switch:
            SwapOpen();
            num_draws++;
            return;
        case VideoCore::GpuMerge::Step::Start:
            StartRun(new_pass, framebuffer, key);
            return;
        case VideoCore::GpuMerge::Step::Close:
            CloseRun(VideoCore::GpuPasses::Why::Target);
            break;
        case VideoCore::GpuMerge::Step::Begin:
            break;
        }
    }

    // AzaharFrame gpupasses: why the pass in progress ends (bookkeeping only).
    EndRendering(pass.framebuffer != new_pass.framebuffer
                     ? (why != VideoCore::GpuPasses::Why::None ? why
                                                               : VideoCore::GpuPasses::Why::Target)
                     : VideoCore::GpuPasses::Why::Area);
    if (timing) {
        StartPass(new_pass, framebuffer); // before the pass: outside it
    }
    scheduler.Record([info = new_pass](vk::CommandBuffer cmdbuf) {
        const vk::RenderPassBeginInfo renderpass_begin_info = {
            .renderPass = info.render_pass,
            .framebuffer = info.framebuffer,
            .renderArea = info.render_area,
            .clearValueCount = info.do_clear ? 2u : 0u,
            .pClearValues = info.clears.data(),
        };
        if (info.density_offset) {
            const vk::SubpassBeginInfo subpass_begin{.contents = vk::SubpassContents::eInline};
            cmdbuf.beginRenderPass2KHR(renderpass_begin_info, subpass_begin);
        } else {
            cmdbuf.beginRenderPass(renderpass_begin_info, vk::SubpassContents::eInline);
        }
    });

    pass = new_pass;
    // AzaharFrame gpumerge: the open pass's attachments (`images` is emptied when a pass ends, so
    // it holds them again only from the pass's second draw).
    open_images = framebuffer ? framebuffer->Images() : std::array<vk::Image, 4>{};
    open_aspects = framebuffer ? framebuffer->Aspects() : std::array<vk::ImageAspectFlags, 4>{};
    open_shadow = framebuffer && framebuffer->shadow_rendering;
    open_key = KeyOf(new_pass, framebuffer);
}

// AzaharFrame gpumerge (eyes): see gpu_merge.h.
VideoCore::GpuMerge::Pass RenderManager::KeyOf(const RenderPass& p,
                                               const Framebuffer* framebuffer) const {
    const auto id = [](auto handle) {
        u64 v = 0;
        std::memcpy(&v, &handle, std::min(sizeof(v), sizeof(handle)));
        return v;
    };
    VideoCore::GpuMerge::Pass key;
    key.framebuffer = id(static_cast<VkFramebuffer>(p.framebuffer));
    key.render_pass = id(static_cast<VkRenderPass>(p.render_pass));
    key.area = {p.render_area.offset.x, p.render_area.offset.y, p.render_area.extent.width,
                p.render_area.extent.height};
    key.clear = p.do_clear != 0;
    // A game's framebuffer as it is (a density map's pass is another framebuffer: never paired).
    if (framebuffer && p.framebuffer == framebuffer->Handle()) {
        const auto images = framebuffer->Images();
        key.color = id(static_cast<VkImage>(images[0]));
        key.depth = id(static_cast<VkImage>(images[1]));
        key.width = framebuffer->RateWidth();
        key.height = framebuffer->RateHeight();
        key.game = true;
        key.shadow = framebuffer->shadow_rendering;
    }
    return key;
}

void RenderManager::SwapOpen() {
    std::swap(pass, parked.pass);
    std::swap(open_images, parked.images);
    std::swap(open_aspects, parked.aspects);
    std::swap(open_shadow, parked.shadow);
    std::swap(open_key, parked.key);
    std::swap(timed.pass, parked.segment);
    std::swap(timed.game, parked.game);
    std::swap(timed.shadow, parked.seg_shadow);
    std::swap(timed.screen, parked.screen);
    std::swap(timed.target_screen, parked.target_screen);
    std::swap(timed.world_draws, parked.world_draws);
    std::swap(timed.pending, parked.pending);
    on_aside = !on_aside;
    scheduler.SetAside(on_aside);
    // What is bound was bound in the other stream: the next draw binds all of it again.
    scheduler.MakeDirty(StateFlags::Pipeline | StateFlags::DescriptorSets);
}

void RenderManager::StartRun(const RenderPass& new_pass, const Framebuffer* framebuffer,
                             const VideoCore::GpuMerge::Pass& key) {
    // The open pass stays open (parked); the new one is begun aside and becomes the open one.
    parked = {};
    parked.key = key;
    run = true;
    SwapOpen(); // the open pass to `parked`, recording aside from here
    pass = {};
    if (timing) {
        StartPass(new_pass, framebuffer);
    }
    scheduler.Record([info = new_pass](vk::CommandBuffer cmdbuf) {
        const vk::RenderPassBeginInfo renderpass_begin_info = {
            .renderPass = info.render_pass,
            .framebuffer = info.framebuffer,
            .renderArea = info.render_area,
            .clearValueCount = info.do_clear ? 2u : 0u,
            .pClearValues = info.clears.data(),
        };
        if (info.density_offset) {
            const vk::SubpassBeginInfo subpass_begin{.contents = vk::SubpassContents::eInline};
            cmdbuf.beginRenderPass2KHR(renderpass_begin_info, subpass_begin);
        } else {
            cmdbuf.beginRenderPass(renderpass_begin_info, vk::SubpassContents::eInline);
        }
    });
    pass = new_pass;
    open_images = framebuffer->Images();
    open_aspects = framebuffer->Aspects();
    open_shadow = framebuffer->shadow_rendering;
    open_key = key;
}

void RenderManager::EndOpen(VideoCore::GpuPasses::Why why) {
    // Its own images, and those of the framebuffer asked for next (as the plain path's barrier).
    const vk::Offset2D fdm_offset =
        pass.density_offset ? ComputePassDensityOffset(pass.density_rect) : vk::Offset2D{};
    RecordPassEnd(scheduler, PassPair(open_images, images), PassPair(open_aspects, aspects),
                  open_shadow,
                  shadow_rendering, pass.density_offset, fdm_offset);
    pass.render_pass = VK_NULL_HANDLE;
    pass.density_offset = false;
    open_images = {};
    open_aspects = {};
    open_shadow = false;
    if (timing) {
        EndPass(why);
    }
}

void RenderManager::CloseRun(VideoCore::GpuPasses::Why why) {
    if (!run) {
        return;
    }
    // The stream's pass ends first, then the one recorded aside, which goes in after it.
    if (on_aside) {
        SwapOpen();
    }
    EndOpen(why);
    SwapOpen(); // to the pass recorded aside, recording aside
    EndOpen(why);
    on_aside = false;
    scheduler.SetAside(false);
    scheduler.PlayAside();
    scheduler.MakeDirty(StateFlags::Pipeline | StateFlags::DescriptorSets);
    run = false;
    parked = {};
    pass = {};
}

void RenderManager::Sampling(std::span<const vk::Image> sampled) {
    if (!run) {
        return;
    }
    for (const vk::Image image : sampled) {
        u64 v = 0;
        const VkImage raw = image;
        std::memcpy(&v, &raw, std::min(sizeof(v), sizeof(raw)));
        if (VideoCore::GpuMerge::Samples(open_key, parked.key, v)) {
            CloseRun(VideoCore::GpuPasses::Why::Target);
            return;
        }
    }
}

void RenderManager::EndRendering(VideoCore::GpuPasses::Why why) {
    CloseRun(why); // AzaharFrame gpumerge: both passes of a run end
    if (!pass.render_pass) {
        if (timing) {
            ExpectWork(why); // AzaharFrame gpupasses
        }
        return;
    }

    const bool use_density_offset = pass.density_offset;
    const vk::Offset2D density_offset =
        use_density_offset ? ComputePassDensityOffset(pass.density_rect) : vk::Offset2D{};
    // The ending pass's own attachments (`open_images`) and, as upstream and 1.6.0 did, those of
    // the framebuffer asked for next (`images`, already the next one on a target switch): the
    // next pass may draw into an image a pass before it drew into, and without these accesses it
    // can start from old contents (Kid Icarus: Uprising's grass and ground blinking in one eye;
    // 280e321ea). The 12-07 change to the ending pass's images only brought the blink back.
    // AZAHARFRAME_PASS_BARRIER=open keeps that one for comparison. Duplicates are dropped.
    const bool have_open = static_cast<bool>(open_images[0]) || static_cast<bool>(open_images[1]);
    const bool next_too = PassBarrierNextToo();
    const auto end_images =
        have_open ? PassPair(open_images, next_too ? images : std::array<vk::Image, kPassImages>{})
                  : PassPair(images, {});
    const auto end_aspects = have_open ? PassPair(open_aspects, aspects) : PassPair(aspects, {});
    RecordPassEnd(scheduler, end_images, end_aspects, have_open ? open_shadow : shadow_rendering,
                  shadow_rendering, use_density_offset, density_offset);

    // Reset state.
    pass.render_pass = VK_NULL_HANDLE;
    pass.density_offset = false;
    open_images = {}; // AzaharFrame gpumerge
    open_aspects = {};
    open_shadow = false;
    images = {};
    aspects = {};
    shadow_rendering = false;

    // AzaharFrame gpupasses: the pass's timestamp, after it (and in its command buffer).
    const bool timed_pass = timing;
    const VideoCore::GpuPasses::Why next = timed_pass ? EndPass(why) : why;

    // The Mali guide recommends flushing at the end of each major renderpass
    // Testing has shown this has a significant effect on rendering performance
    if (num_draws > MinDrawsToFlush && instance.ShouldFlush()) {
        scheduler.Flush();
        num_draws = 0;
        // AzaharFrame flushpass: how many extra submits it made, every 10 s at most.
        static u64 flushes = 0;
        static auto since = std::chrono::steady_clock::now();
        ++flushes;
        const auto now = std::chrono::steady_clock::now();
        if (now - since >= std::chrono::seconds(10)) {
            LOG_INFO(Render_Vulkan, "flushpass: {} submits after a render pass in {:.1f} s",
                     flushes, std::chrono::duration<double>(now - since).count());
            flushes = 0;
            since = now;
        }
    }
    if (timed_pass) {
        ExpectWork(next); // the work outside passes after it (in the new buffer after a flush)
    }
}

// AzaharFrame gpupasses: the bookkeeping of AZAHARFRAME_GPU_PASSES=1 (vk_gpu_passes.h). Only
// marks are recorded (a timestamp each, outside render passes); nothing else changes.
namespace {
namespace GP = VideoCore::GpuPasses;

template <typename Handle>
u64 HandleId(Handle handle) {
    u64 id = 0;
    std::memcpy(&id, &handle, std::min(sizeof(id), sizeof(handle)));
    return id;
}

u8 FormatId(VideoCore::PixelFormat format) {
    return format == PixelFormat::Invalid ? GP::kNoFormat : static_cast<u8>(format);
}

constexpr std::size_t kMostTargets = 512; ///< targets a frame tracked for re-opened passes
} // namespace

void RenderManager::Mark(const GP::Segment& segment) {
    scheduler.Record([segment, timer = &scheduler.PassTimer()](vk::CommandBuffer cmdbuf) {
        timer->Mark(cmdbuf, segment);
    });
}

void RenderManager::CloseWork() {
    if (!timed.work_open) {
        return;
    }
    GP::Segment segment;
    segment.frame = timed.frame;
    segment.bucket = timed.work == GP::Bucket::Count ? GP::Bucket::Other : timed.work;
    segment.ops = timed.work_ops;
    Mark(segment);
    timed.work_open = false;
    timed.work_ops = 0;
}

void RenderManager::SwitchWork(GP::Bucket bucket) {
    if (timed.work_open && timed.work != bucket) {
        CloseWork();
    }
    timed.work = bucket;
    timed.work_open = true;
    ++timed.work_ops;
}

void RenderManager::ExpectWork(GP::Why why) {
    if (pass.render_pass) {
        if (why != GP::Why::None) {
            timed.pending = why; // the pass in progress ends for it
        }
        return;
    }
    const GP::Bucket bucket = GP::BucketOf(why);
    if (bucket != GP::Bucket::Count) {
        SwitchWork(bucket);
    } else if (why == GP::Why::Submit) {
        CloseWork(); // the command buffer's end: its own timestamp follows
        timed.work = GP::Bucket::Count;
    }
}

void RenderManager::StartPass(const RenderPass& new_pass, const Framebuffer* framebuffer) {
    CloseWork(); // the work outside passes before it
    if (framebuffer) {
        timed.work = GP::Bucket::Count; // a game pass: the operation before it is over
    }
    GP::Segment& p = timed.pass;
    p = {};
    p.frame = timed.frame;
    p.pass = true;
    p.area = new_pass.render_area.extent.width * new_pass.render_area.extent.height;
    p.clear = new_pass.do_clear != 0;
    p.load = !p.clear;
    p.store = true;
    timed.game = framebuffer != nullptr;
    timed.shadow = false;
    timed.screen = GP::Screen::None;
    timed.target_screen = GP::Screen::None;
    timed.world_draws = 0;
    timed.pending = GP::Why::None;
    if (framebuffer) {
        const u32 scale = std::max(framebuffer->Scale(), 1u);
        p.width = framebuffer->RateWidth();
        p.height = framebuffer->RateHeight();
        p.scaled = scale > 1;
        p.foveated =
            static_cast<bool>(Density(framebuffer)) ||
            framebuffer->fsr_picture &&
            Settings::values.vr_immersive_mode.GetValue() >= 2 &&
            VideoCore::Foveation::EffectiveLevel(
                Settings::values.vr_foveated_rendering.GetValue(),
                VideoCore::Gaze::g_available.load(std::memory_order_relaxed)) > 0;
        timed.shadow = framebuffer->shadow_rendering;
        const auto images = framebuffer->Images();
        p.target = HandleId(static_cast<VkImage>(images[0] ? images[0] : images[1]));
        if (timed.shadow) {
            p.attachments = 0; // a storage image, no attachment to load or store
            p.load = p.store = false;
        } else {
            p.color = FormatId(framebuffer->Format(SurfaceType::Color));
            p.depth = FormatId(framebuffer->Format(SurfaceType::Depth));
            p.attachments = static_cast<u8>((p.color != GP::kNoFormat ? 1 : 0) +
                                            (p.depth != GP::kNoFormat ? 1 : 0));
        }
        timed.target_screen = GP::ScreenOf(p.width / scale, p.height / scale);
    } else {
        // A helper's pass (a conversion, a filter): its framebuffer only.
        p.width = new_pass.render_area.extent.width;
        p.height = new_pass.render_area.extent.height;
        p.attachments = 1;
        p.target = HandleId(static_cast<VkFramebuffer>(new_pass.framebuffer));
    }
    for (auto& t : timed.targets) {
        if (t.id == p.target) {
            p.index = t.passes;
            if (p.load && p.attachments > 0) {
                p.reopen = t.last_end == GP::Why::None ? GP::Why::Other : t.last_end;
            }
            t.passes = static_cast<u8>(std::min<u32>(t.passes + 1u, 255u));
            return;
        }
    }
    if (timed.targets.size() < kMostTargets) {
        timed.targets.push_back({p.target, 1, GP::Why::None});
    }
}

GP::Why RenderManager::EndPass(GP::Why why) {
    using W = GP::Why;
    // A reason announced while the pass was open wins over the generic ones.
    const bool generic = why == W::None || why == W::Target || why == W::Area ||
                         why == W::Submit || why == W::Other || why == W::DepthOff ||
                         why == W::DepthOn;
    const W effective = timed.pending != W::None && generic ? timed.pending : why;
    timed.pending = W::None;
    GP::Segment& p = timed.pass;
    p.end = effective == W::None ? W::Other : effective;
    if (timed.game) {
        const GP::Screen screen =
            timed.screen != GP::Screen::None ? timed.screen : timed.target_screen;
        p.bucket = GP::GameBucket(timed.shadow, screen, timed.world_draws);
    } else {
        p.bucket = timed.work != GP::Bucket::Count ? timed.work : GP::Bucket::Copy;
    }
    Mark(p);
    for (auto& t : timed.targets) {
        if (t.id == p.target) {
            t.last_end = p.end;
            break;
        }
    }
    if (!timed.game && timed.work != GP::Bucket::Count) {
        timed.work_open = true; // the operation the helper's pass belongs to goes on
    }
    return effective;
}

void RenderManager::NoteDraw(bool world, u32 viewport_width, u32 viewport_height) {
    if (!pass.render_pass) {
        return;
    }
    ++timed.pass.draws;
    if (world) {
        ++timed.world_draws;
    } else {
        ++timed.pass.flat;
    }
    if (timed.screen == GP::Screen::None) {
        timed.screen = GP::ScreenOf(viewport_width, viewport_height);
    }
}

vk::RenderPass RenderManager::GetRenderpass(VideoCore::PixelFormat color,
                                            VideoCore::PixelFormat depth, bool is_clear,
                                            u8 sample_count) {
    std::scoped_lock lock{cache_mutex};

    const u32 color_index =
        color == VideoCore::PixelFormat::Invalid ? NumColorFormats : static_cast<u32>(color);
    const u32 depth_index =
        depth == VideoCore::PixelFormat::Invalid
            ? NumDepthFormats
            : (static_cast<u32>(depth - VideoCore::PixelFormat::NumColorFormat));

    ASSERT_MSG(color_index <= NumColorFormats && depth_index <= NumDepthFormats,
               "Invalid color index {} and/or depth_index {}", color_index, depth_index);

    ASSERT_MSG(sample_count && std::has_single_bit(sample_count) && sample_count <= MaxSamples,
               "Invalid sample count {}", static_cast<u32>(sample_count));

    const u32 samples_index = static_cast<u32>(std::bit_width(sample_count) - 1);

    vk::UniqueRenderPass& renderpass =
        cached_renderpasses[color_index][depth_index][samples_index][is_clear];
    if (!renderpass) {
        const vk::Format color_format = instance.GetTraits(color).native;
        const vk::Format depth_format = instance.GetTraits(depth).native;
        const vk::AttachmentLoadOp load_op =
            is_clear ? vk::AttachmentLoadOp::eClear : vk::AttachmentLoadOp::eLoad;

        renderpass = (sample_count > 1)
                         ? CreateRenderPassMSAA(color_format, depth_format, load_op,
                                                static_cast<vk::SampleCountFlagBits>(sample_count))
                         : CreateRenderPass(color_format, depth_format, load_op);
    }

    return *renderpass;
}

namespace {
// AzaharVR foveation: the full rate centre in the picture's rate image (0..1 along its columns and
// rows), from the gaze or straight ahead, and it in texels (a change under one texel is none).
void CentreFor(u32 width, u32 height, float& cx, float& cy) {
    static int flip = -1;
    static u32 flip_checked = 0;
    if (flip < 0 || (++flip_checked % 120) == 0) { // the switch is read live, now and then
        const auto v = Common::FrameTestSwitches::Value("AZAHARFRAME_XR_FOVEATION_FLIP");
        flip = v ? std::atoi(v->c_str()) & 3 : 0;
    }
    float u = 0.5f, v = 0.5f;
    if (Settings::values.vr_immersive_mode.GetValue() < 2) {
        // Floating-screen / Wide / Synthetic True 3D: use 3D gaze-ray intersection on the top
        // screen quad (falls back to (0.5, 0.5) when gaze is off-screen or unavailable).
        if (VideoCore::Gaze::g_wanted.load(std::memory_order_relaxed)) {
            VideoCore::Gaze::TopScreenPoint(u, v);
        }
    } else {
        VideoCore::Gaze::Centre(u, v);
    }
    VideoCore::Gaze::PictureToImage(u, v, width, height, flip, cx, cy);
}

u32 CentreKey(float cx, float cy, u32 w, u32 h) {
    const u32 x = static_cast<u32>(std::clamp(cx, -0.5f, 1.5f) * static_cast<float>(w) + 64.0f);
    const u32 y = static_cast<u32>(std::clamp(cy, -0.5f, 1.5f) * static_cast<float>(h) + 64.0f);
    return (x << 16) | (y & 0xFFFF);
}

// Eye-tracked / fixed foveation works in both head-locked Full modes (view-space gaze) and
// floating-screen / Wide / Synthetic True 3D modes (3D gaze-ray top-screen intersection).
VideoCore::Foveation::Params CurrentFoveationParams() {
    return VideoCore::Foveation::EffectiveParams(
        Settings::values.vr_foveated_rendering.GetValue(),
        VideoCore::Gaze::g_available.load(std::memory_order_relaxed) ||
            VideoCore::Gaze::g_fixed.load(std::memory_order_relaxed),
        Settings::values.vr_foveation_inner_radius.GetValue(),
        Settings::values.vr_foveation_middle_radius.GetValue(),
        Settings::values.vr_foveation_middle_rate.GetValue(),
        Settings::values.vr_foveation_outer_rate.GetValue());
}
} // namespace

vk::RenderPass RenderManager::GetDrawRenderpass(VideoCore::PixelFormat color,
                                                VideoCore::PixelFormat depth, bool density,
                                                u8 sample_count) {
    if (sample_count > 1) { // no rate or density attachment: not foveated
        return GetRenderpass(color, depth, false, sample_count);
    }
    if (density) {
        return GetRenderpassDensity(color, depth);
    }
    if (instance.IsFragmentShadingRateSupported() &&
        (color != VideoCore::PixelFormat::Invalid || depth != VideoCore::PixelFormat::Invalid)) {
        return GetRenderpassFsr(color, depth);
    }
    return GetRenderpass(color, depth, false);
}

// AzaharVR foveation: the render pass of GetRenderpass(color, depth, false) plus a shading rate
// attachment (read only, kept in its layout). A pass with the attachment is not compatible with
// one without it, so with the switch on every game framebuffer and pipeline uses this pass
// (GetDrawRenderpass); the passes that are not the eye picture get GetFullRateView's image.
vk::RenderPass RenderManager::GetRenderpassFsr(VideoCore::PixelFormat color,
                                               VideoCore::PixelFormat depth) {
    std::scoped_lock lock{cache_mutex};
    const u32 color_index =
        color == VideoCore::PixelFormat::Invalid ? NumColorFormats : static_cast<u32>(color);
    const u32 depth_index =
        depth == VideoCore::PixelFormat::Invalid
            ? NumDepthFormats
            : (static_cast<u32>(depth - VideoCore::PixelFormat::NumColorFormat));
    vk::UniqueRenderPass& renderpass = cached_fsr_renderpasses[color_index][depth_index];
    if (renderpass) {
        return *renderpass;
    }
    const vk::Format color_format = instance.GetTraits(color).native;
    const vk::Format depth_format = instance.GetTraits(depth).native;
    u32 count = 0;
    std::array<vk::AttachmentDescription2, 3> attachments;
    vk::AttachmentReference2 color_ref{};
    vk::AttachmentReference2 depth_ref{};
    bool use_color = false;
    bool use_depth = false;
    if (color_format != vk::Format::eUndefined) {
        attachments[count] = vk::AttachmentDescription2{
            .format = color_format,
            .loadOp = vk::AttachmentLoadOp::eLoad,
            .storeOp = vk::AttachmentStoreOp::eStore,
            .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
            .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
            .initialLayout = vk::ImageLayout::eGeneral,
            .finalLayout = vk::ImageLayout::eGeneral,
        };
        color_ref = vk::AttachmentReference2{.attachment = count++,
                                             .layout = vk::ImageLayout::eGeneral};
        use_color = true;
    }
    if (depth_format != vk::Format::eUndefined) {
        attachments[count] = vk::AttachmentDescription2{
            .format = depth_format,
            .loadOp = vk::AttachmentLoadOp::eLoad,
            .storeOp = vk::AttachmentStoreOp::eStore,
            .stencilLoadOp = vk::AttachmentLoadOp::eLoad,
            .stencilStoreOp = vk::AttachmentStoreOp::eStore,
            .initialLayout = vk::ImageLayout::eGeneral,
            .finalLayout = vk::ImageLayout::eGeneral,
        };
        depth_ref = vk::AttachmentReference2{.attachment = count++,
                                             .layout = vk::ImageLayout::eGeneral};
        use_depth = true;
    }
    attachments[count] = vk::AttachmentDescription2{
        .format = vk::Format::eR8Uint,
        .loadOp = vk::AttachmentLoadOp::eLoad,
        .storeOp = vk::AttachmentStoreOp::eStore,
        .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
        .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
        .initialLayout = vk::ImageLayout::eFragmentShadingRateAttachmentOptimalKHR,
        .finalLayout = vk::ImageLayout::eFragmentShadingRateAttachmentOptimalKHR,
    };
    const vk::AttachmentReference2 rate_ref{
        .attachment = count++,
        .layout = vk::ImageLayout::eFragmentShadingRateAttachmentOptimalKHR,
    };
    const u32 texel = instance.FragmentShadingRateTexelSize();
    const vk::FragmentShadingRateAttachmentInfoKHR rate_info{
        .pFragmentShadingRateAttachment = &rate_ref,
        .shadingRateAttachmentTexelSize = {texel, texel},
    };
    const vk::SubpassDescription2 subpass{
        .pNext = &rate_info,
        .pipelineBindPoint = vk::PipelineBindPoint::eGraphics,
        .colorAttachmentCount = use_color ? 1u : 0u,
        .pColorAttachments = &color_ref,
        .pDepthStencilAttachment = use_depth ? &depth_ref : nullptr,
    };
    const vk::RenderPassCreateInfo2 info{
        .attachmentCount = count,
        .pAttachments = attachments.data(),
        .subpassCount = 1,
        .pSubpasses = &subpass,
    };
    renderpass = instance.GetDevice().createRenderPass2KHRUnique(info);
    return *renderpass;
}

// AzaharVR foveation: the picture's rate image, uploaded the first time it is asked for.
vk::ImageView RenderManager::GetShadingRateView(u32 width, u32 height) {
    {
        std::scoped_lock lock{cache_mutex};
        for (const RateImage& r : rate_images) {
            if (r.width == width && r.height == height) {
                return r.view;
            }
        }
    }
    const u32 texel = instance.FragmentShadingRateTexelSize();
    const u32 w = (width + texel - 1) / texel;
    const u32 h = (height + texel - 1) / texel;
    float cx, cy;
    CentreFor(width, height, cx, cy);
    const VideoCore::Foveation::Params params = CurrentFoveationParams();
    std::vector<u8> data =
        VideoCore::Foveation::MakeRateImage(params, width, height, texel, cy, cx);
    data.resize((data.size() + 3) & ~std::size_t{3}); // a buffer update is in words

    RateImage r;
    r.width = width;
    r.height = height;
    r.centre_key = CentreKey(cx, cy, w, h);
    r.params = params;
    r.rect_x = 0;
    r.rect_y = 0;
    r.rect_w = width;
    r.rect_h = height;
    const VkImageCreateInfo image_info = static_cast<VkImageCreateInfo>(vk::ImageCreateInfo{
        .imageType = vk::ImageType::e2D,
        .format = vk::Format::eR8Uint,
        .extent = {w, h, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
        .usage = vk::ImageUsageFlagBits::eFragmentShadingRateAttachmentKHR |
                 vk::ImageUsageFlagBits::eTransferDst,
        .initialLayout = vk::ImageLayout::eUndefined,
    });
    const VmaAllocationCreateInfo alloc_info = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    VkImage raw_image{};
    const VkResult image_result = vmaCreateImage(instance.GetAllocator(), &image_info, &alloc_info,
                                                 &raw_image, &r.allocation, nullptr);
    ASSERT_MSG(image_result == VK_SUCCESS, "foveation: the rate image could not be made");
    r.image = vk::Image{raw_image};
    r.view = instance.GetDevice().createImageView({
        .image = r.image,
        .viewType = vk::ImageViewType::e2D,
        .format = vk::Format::eR8Uint,
        .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
    });
    // The rates reach the image through this buffer, written in the command stream
    // (vkCmdUpdateBuffer), so a new set never overwrites one a pass before it still reads.
    const VkBufferCreateInfo buffer_info = static_cast<VkBufferCreateInfo>(vk::BufferCreateInfo{
        .size = data.size(),
        .usage = vk::BufferUsageFlagBits::eTransferSrc | vk::BufferUsageFlagBits::eTransferDst,
    });
    VkBuffer raw_buffer{};
    const VkResult buffer_result =
        vmaCreateBuffer(instance.GetAllocator(), &buffer_info, &alloc_info, &raw_buffer,
                        &r.staging_allocation, nullptr);
    ASSERT_MSG(buffer_result == VK_SUCCESS, "foveation: the rate image's buffer was not made");
    r.staging = vk::Buffer{raw_buffer};

    EndRendering(VideoCore::GpuPasses::Why::Foveation); // a copy is not recorded inside a pass
    RecordRateUpload(r, std::move(data), true);
    std::scoped_lock lock{cache_mutex};
    rate_images.push_back(r);
    return r.view;
}

vk::ImageView RenderManager::GetFullRateView() {
    std::scoped_lock lock{cache_mutex};
    if (full_rate.image) {
        return full_rate.view;
    }
    const u32 texel = instance.FragmentShadingRateTexelSize();
    const auto& limits = instance.GetPhysicalDevice().getProperties().limits;
    const u32 w = (std::min(limits.maxFramebufferWidth, 16384u) + texel - 1) / texel;
    const u32 h = (std::min(limits.maxFramebufferHeight, 16384u) + texel - 1) / texel;
    const VkImageCreateInfo image_info = static_cast<VkImageCreateInfo>(vk::ImageCreateInfo{
        .imageType = vk::ImageType::e2D,
        .format = vk::Format::eR8Uint,
        .extent = {w, h, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
        .usage = vk::ImageUsageFlagBits::eFragmentShadingRateAttachmentKHR |
                 vk::ImageUsageFlagBits::eTransferDst,
        .initialLayout = vk::ImageLayout::eUndefined,
    });
    const VmaAllocationCreateInfo alloc_info = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    VkImage raw_image{};
    const VkResult result = vmaCreateImage(instance.GetAllocator(), &image_info, &alloc_info,
                                           &raw_image, &full_rate.allocation, nullptr);
    ASSERT_MSG(result == VK_SUCCESS, "foveation: the full rate image could not be made");
    full_rate.image = vk::Image{raw_image};
    full_rate.view = instance.GetDevice().createImageView({
        .image = full_rate.image,
        .viewType = vk::ImageViewType::e2D,
        .format = vk::Format::eR8Uint,
        .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
    });
    // 0 is the 1x1 rate. A clear: the image is far larger than an update can write.
    EndRendering(VideoCore::GpuPasses::Why::Foveation);
    scheduler.Record([image = full_rate.image](vk::CommandBuffer cmdbuf) {
        const vk::ImageSubresourceRange range{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        const vk::ImageMemoryBarrier to_clear{
            .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
            .oldLayout = vk::ImageLayout::eUndefined,
            .newLayout = vk::ImageLayout::eTransferDstOptimal,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = range,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                               vk::PipelineStageFlagBits::eTransfer, {}, {}, {}, to_clear);
        const vk::ClearColorValue zero{}; // all bits 0: the rate 1x1
        cmdbuf.clearColorImage(image, vk::ImageLayout::eTransferDstOptimal, zero, range);
        const vk::ImageMemoryBarrier to_rate{
            .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
            .dstAccessMask = vk::AccessFlagBits::eFragmentShadingRateAttachmentReadKHR,
            .oldLayout = vk::ImageLayout::eTransferDstOptimal,
            .newLayout = vk::ImageLayout::eFragmentShadingRateAttachmentOptimalKHR,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = range,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                               vk::PipelineStageFlagBits::eFragmentShadingRateAttachmentKHR, {},
                               {}, {}, to_rate);
    });
    return full_rate.view;
}

void RenderManager::RecordRateUpload(const RateImage& r, std::vector<u8> data, bool first) {
    const u32 texel = instance.FragmentShadingRateTexelSize();
    const u32 w = (r.width + texel - 1) / texel;
    const u32 h = (r.height + texel - 1) / texel;
    scheduler.Record([image = r.image, staging = r.staging, w, h, first,
                      data = std::move(data)](vk::CommandBuffer cmdbuf) {
        const vk::ImageSubresourceRange range{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        const vk::MemoryBarrier transfer_barrier{
            .srcAccessMask = vk::AccessFlagBits::eTransferRead | vk::AccessFlagBits::eTransferWrite,
            .dstAccessMask = vk::AccessFlagBits::eTransferRead | vk::AccessFlagBits::eTransferWrite,
        };
        const vk::ImageMemoryBarrier to_copy{
            .srcAccessMask = first ? vk::AccessFlags{}
                                   : vk::AccessFlagBits::eFragmentShadingRateAttachmentReadKHR,
            .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
            .oldLayout = first ? vk::ImageLayout::eUndefined
                               : vk::ImageLayout::eFragmentShadingRateAttachmentOptimalKHR,
            .newLayout = vk::ImageLayout::eTransferDstOptimal,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = range,
        };
        cmdbuf.pipelineBarrier(
            first ? vk::PipelineStageFlags{vk::PipelineStageFlagBits::eTransfer}
                  : (vk::PipelineStageFlagBits::eFragmentShadingRateAttachmentKHR |
                     vk::PipelineStageFlagBits::eTransfer),
            vk::PipelineStageFlagBits::eTransfer, {}, transfer_barrier, {}, to_copy);
        // Vulkan caps vkCmdUpdateBuffer at 65536 bytes per call (at 6x with 8x8 texels the rate
        // image is 192x384 = 73728 bytes), so chunk into <= 64 KiB slices.
        constexpr std::size_t kMaxUpdateBytes = 65536;
        for (std::size_t off = 0; off < data.size(); off += kMaxUpdateBytes) {
            const std::size_t chunk = std::min(kMaxUpdateBytes, data.size() - off);
            cmdbuf.updateBuffer(staging, off, chunk, data.data() + off);
        }
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                               vk::PipelineStageFlagBits::eTransfer, {}, transfer_barrier, {}, {});
        const vk::BufferImageCopy region{
            .imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1},
            .imageExtent = {w, h, 1},
        };
        cmdbuf.copyBufferToImage(staging, image, vk::ImageLayout::eTransferDstOptimal, region);
        const vk::ImageMemoryBarrier to_rate{
            .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
            .dstAccessMask = vk::AccessFlagBits::eFragmentShadingRateAttachmentReadKHR,
            .oldLayout = vk::ImageLayout::eTransferDstOptimal,
            .newLayout = vk::ImageLayout::eFragmentShadingRateAttachmentOptimalKHR,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = range,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                               vk::PipelineStageFlagBits::eFragmentShadingRateAttachmentKHR, {},
                               {}, {}, to_rate);
    });
}

void RenderManager::RefreshShadingRate(u32 width, u32 height, Common::Rectangle<u32> draw_rect) {
    const u32 rw = draw_rect.GetWidth();
    const u32 rh = draw_rect.GetHeight();
    const bool use_draw_rect = rw * 2 >= width && rh * 2 >= height &&
                               draw_rect.left + rw <= width && draw_rect.bottom + rh <= height;
    const bool gaze_live = VideoCore::Gaze::g_wanted.load(std::memory_order_relaxed);
    const VideoCore::Foveation::Params params = CurrentFoveationParams();
    const u32 texel = instance.FragmentShadingRateTexelSize();
    const u32 w = (width + texel - 1) / texel;
    const u32 h = (height + texel - 1) / texel;
    float cx, cy;
    u32 rx = 0, ry = 0, act_w = width, act_h = height;
    RateImage found;
    {
        std::scoped_lock lock{cache_mutex};
        RateImage* hit = nullptr;
        for (RateImage& r : rate_images) {
            if (r.width == width && r.height == height) {
                hit = &r;
                break;
            }
        }
        if (!hit) {
            return;
        }
        if (use_draw_rect) {
            rx = draw_rect.left;
            ry = draw_rect.bottom;
            act_w = rw;
            act_h = rh;
        } else {
            rx = hit->rect_x;
            ry = hit->rect_y;
            act_w = hit->rect_w ? hit->rect_w : width;
            act_h = hit->rect_h ? hit->rect_h : height;
        }
        const bool rect_changed =
            rx != hit->rect_x || ry != hit->rect_y || act_w != hit->rect_w || act_h != hit->rect_h;
        const bool params_changed = params != hit->params;
        if (!gaze_live && !rect_changed && !params_changed) {
            return; // fixed centre, params, and active picture rectangle already uploaded
        }
        CentreFor(act_w, act_h, cx, cy);
        const u32 key = CentreKey(cx, cy, w, h);
        if (!rect_changed && !params_changed && hit->centre_key == key) {
            return;
        }
        hit->centre_key = key;
        hit->params = params;
        hit->rect_x = rx;
        hit->rect_y = ry;
        hit->rect_w = act_w;
        hit->rect_h = act_h;
        found = *hit;
    }
    std::vector<u8> data = VideoCore::Foveation::MakeRateImage(
        params, width, height, texel, cy, cx, rx, ry, act_w, act_h);
    data.resize((data.size() + 3) & ~std::size_t{3});
    EndRendering(VideoCore::GpuPasses::Why::Foveation);
    RecordRateUpload(found, std::move(data), false);
}

// AzaharVR foveation: the fragment density map of the standalone headsets (and zero-stall FDM
// offset on Turnip/Adreno).
vk::ImageView RenderManager::Density(const Framebuffer* framebuffer) const {
    std::array<u32, 4> unused{};
    return DensityFor(framebuffer, unused);
}

vk::ImageView RenderManager::DensityFor(const Framebuffer* framebuffer,
                                        std::array<u32, 4>& rect_out) const {
    if (!framebuffer->density_picture) {
        return {};
    }
    for (const DensityImage& d : density_now) {
        if (d.width == framebuffer->RateWidth() && d.height == framebuffer->RateHeight()) {
            rect_out = d.rect;
            return d.view;
        }
    }
    return {};
}

vk::Offset2D RenderManager::ComputePassDensityOffset(const std::array<u32, 4>& rect) const {
    if (rect[2] == 0 || rect[3] == 0) {
        return {};
    }
    float cx = 0.5f, cy = 0.5f;
    CentreFor(rect[2], rect[3], cx, cy);
    const vk::Extent2D gran = instance.DensityOffsetGranularity();
    const VideoCore::Foveation::DensityOffset off = VideoCore::Foveation::ComputeDensityOffset(
        cx, cy, rect[2], rect[3], gran.width, gran.height);
    return vk::Offset2D{off.x, off.y};
}

void RenderManager::PrepareDensity(const Framebuffer* framebuffer,
                                   Common::Rectangle<u32> draw_rect) {
    if (!framebuffer->density_picture) {
        return;
    }
    const u32 width = framebuffer->RateWidth();
    const u32 height = framebuffer->RateHeight();
    const VideoCore::Foveation::Params params = CurrentFoveationParams();
    auto now = std::find_if(density_now.begin(), density_now.end(), [&](const DensityImage& d) {
        return d.width == width && d.height == height;
    });
    if (now == density_now.end()) {
        if (params.level <= 0) {
            return;
        }
        density_now.push_back({.width = width, .height = height, .rect = {0, 0, width, height}});
        now = std::prev(density_now.end());
    }
    // The picture's part of a padded surface: the area of a draw over at least half of it.
    std::array<u32, 4> rect = now->rect;
    const u32 rw = draw_rect.GetWidth();
    const u32 rh = draw_rect.GetHeight();
    if (rw * 2 >= width && rh * 2 >= height && draw_rect.left + rw <= width &&
        draw_rect.bottom + rh <= height) {
        rect = {draw_rect.left, draw_rect.bottom, rw, rh};
    }
    if (now->params == params && now->rect == rect) {
        return;
    }
    now->params = params;
    now->rect = rect;
    now->view = params.level > 0 ? MakeDensity(width, height, rect, params) : vk::ImageView{};
}

vk::ImageView RenderManager::MakeDensity(u32 width, u32 height, const std::array<u32, 4>& rect,
                                         const VideoCore::Foveation::Params& params) {
    for (const DensityImage& d : density_images) {
        if (d.width == width && d.height == height && d.rect == rect && d.params == params) {
            return d.view;
        }
    }
    const u32 texel = instance.DensityTexelSize();
    const u32 w = (width + texel - 1) / texel;
    const u32 h = (height + texel - 1) / texel;
    float cx = 0.5f, cy = 0.5f;
    // With VK_QCOM_fragment_density_map_offset, bake one centered density map once and shift its
    // foveation center in hardware via per-pass 2D offsets (zero texture re-uploads).
    if (!instance.IsFragmentDensityMapOffsetSupported()) {
        CentreFor(rect[2], rect[3], cx, cy);
    }
    const std::vector<u8> rates = VideoCore::Foveation::MakeRateImage(
        params, width, height, texel, cy, cx, rect[0], rect[1], rect[2], rect[3]);
    const std::vector<u8> data = VideoCore::Foveation::DensityFromRates(rates);

    DensityImage made{.width = width, .height = height, .rect = rect, .params = params};
    const vk::ImageCreateFlags fdm_flags =
        instance.IsFragmentDensityMapOffsetSupported()
            ? vk::ImageCreateFlags{vk::ImageCreateFlagBits::eFragmentDensityMapOffsetQCOM}
            : vk::ImageCreateFlags{};
    const VkImageCreateInfo image_info = static_cast<VkImageCreateInfo>(vk::ImageCreateInfo{
        .flags = fdm_flags,
        .imageType = vk::ImageType::e2D,
        .format = vk::Format::eR8G8Unorm,
        .extent = {w, h, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
        .usage = vk::ImageUsageFlagBits::eFragmentDensityMapEXT |
                 vk::ImageUsageFlagBits::eTransferDst,
        .initialLayout = vk::ImageLayout::eUndefined,
    });
    const VmaAllocationCreateInfo alloc_info = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    VkImage raw_image{};
    VkResult result = vmaCreateImage(instance.GetAllocator(), &image_info, &alloc_info, &raw_image,
                                     &made.allocation, nullptr);
    if (result != VK_SUCCESS) {
        LOG_ERROR(Render_Vulkan, "foveation: the density map was not made ({})",
                  static_cast<int>(result));
        return {};
    }
    made.image = vk::Image{raw_image};
    const VkBufferCreateInfo buffer_info = static_cast<VkBufferCreateInfo>(vk::BufferCreateInfo{
        .size = data.size(),
        .usage = vk::BufferUsageFlagBits::eTransferSrc,
    });
    const VmaAllocationCreateInfo staging_info = {
        .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                 VMA_ALLOCATION_CREATE_MAPPED_BIT,
        .usage = VMA_MEMORY_USAGE_AUTO,
    };
    VkBuffer staging{};
    VmaAllocation staging_allocation{};
    VmaAllocationInfo mapped{};
    result = vmaCreateBuffer(instance.GetAllocator(), &buffer_info, &staging_info, &staging,
                             &staging_allocation, &mapped);
    if (result != VK_SUCCESS) {
        vmaDestroyImage(instance.GetAllocator(), raw_image, made.allocation);
        LOG_ERROR(Render_Vulkan, "foveation: the density map's buffer was not made ({})",
                  static_cast<int>(result));
        return {};
    }
    std::memcpy(mapped.pMappedData, data.data(), data.size());
    vmaFlushAllocation(instance.GetAllocator(), staging_allocation, 0, VK_WHOLE_SIZE);
    made.view = instance.GetDevice().createImageView({
        .image = made.image,
        .viewType = vk::ImageViewType::e2D,
        .format = vk::Format::eR8G8Unorm,
        .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
    });

    EndRendering(VideoCore::GpuPasses::Why::Foveation);
    scheduler.Record([image = made.image, buffer = vk::Buffer{staging}, w,
                      h](vk::CommandBuffer cmdbuf) {
        const vk::ImageSubresourceRange range{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        const vk::ImageMemoryBarrier to_copy{
            .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
            .oldLayout = vk::ImageLayout::eUndefined,
            .newLayout = vk::ImageLayout::eTransferDstOptimal,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = range,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                               vk::PipelineStageFlagBits::eTransfer, {}, {}, {}, to_copy);
        const vk::BufferImageCopy region{
            .imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1},
            .imageExtent = {w, h, 1},
        };
        cmdbuf.copyBufferToImage(buffer, image, vk::ImageLayout::eTransferDstOptimal, region);
        const vk::ImageMemoryBarrier to_map{
            .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
            .dstAccessMask = vk::AccessFlagBits::eFragmentDensityMapReadEXT,
            .oldLayout = vk::ImageLayout::eTransferDstOptimal,
            .newLayout = vk::ImageLayout::eFragmentDensityMapOptimalEXT,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = range,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                               vk::PipelineStageFlagBits::eFragmentDensityProcessEXT, {}, {}, {},
                               to_map);
    });
    scheduler.Finish();
    vmaDestroyBuffer(instance.GetAllocator(), staging, staging_allocation);
    LOG_INFO(Render_Vulkan,
             "foveation: density map {}x{} for {}x{}, the picture at {},{} {}x{}, level {} "
             "({}%/{}%, rates {}/{})",
             w, h, width, height, rect[0], rect[1], rect[2], rect[3], params.level,
             params.inner_pct, params.middle_pct, params.middle_rate, params.outer_rate);
    density_images.push_back(made);
    return made.view;
}

vk::RenderPass RenderManager::GetRenderpassDensity(VideoCore::PixelFormat color,
                                                   VideoCore::PixelFormat depth) {
    std::scoped_lock lock{cache_mutex};
    const u32 color_index =
        color == VideoCore::PixelFormat::Invalid ? NumColorFormats : static_cast<u32>(color);
    const u32 depth_index =
        depth == VideoCore::PixelFormat::Invalid
            ? NumDepthFormats
            : (static_cast<u32>(depth - VideoCore::PixelFormat::NumColorFormat));
    vk::UniqueRenderPass& renderpass = cached_density_renderpasses[color_index][depth_index];
    if (renderpass) {
        return *renderpass;
    }
    const vk::Format color_format = instance.GetTraits(color).native;
    const vk::Format depth_format = instance.GetTraits(depth).native;
    if (instance.IsFragmentDensityMapOffsetSupported()) {
        u32 count = 0;
        std::array<vk::AttachmentDescription2, 3> attachments;
        vk::AttachmentReference2 color_ref{};
        vk::AttachmentReference2 depth_ref{};
        const bool use_color = color_format != vk::Format::eUndefined;
        const bool use_depth = depth_format != vk::Format::eUndefined;
        if (use_color) {
            attachments[count] = vk::AttachmentDescription2{
                .format = color_format,
                .loadOp = vk::AttachmentLoadOp::eLoad,
                .storeOp = vk::AttachmentStoreOp::eStore,
                .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
                .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
                .initialLayout = vk::ImageLayout::eGeneral,
                .finalLayout = vk::ImageLayout::eGeneral,
            };
            color_ref = vk::AttachmentReference2{.attachment = count++,
                                                 .layout = vk::ImageLayout::eGeneral};
        }
        if (use_depth) {
            attachments[count] = vk::AttachmentDescription2{
                .format = depth_format,
                .loadOp = vk::AttachmentLoadOp::eLoad,
                .storeOp = vk::AttachmentStoreOp::eStore,
                .stencilLoadOp = vk::AttachmentLoadOp::eLoad,
                .stencilStoreOp = vk::AttachmentStoreOp::eStore,
                .initialLayout = vk::ImageLayout::eGeneral,
                .finalLayout = vk::ImageLayout::eGeneral,
            };
            depth_ref = vk::AttachmentReference2{.attachment = count++,
                                                 .layout = vk::ImageLayout::eGeneral};
        }
        attachments[count] = vk::AttachmentDescription2{
            .format = vk::Format::eR8G8Unorm,
            .loadOp = vk::AttachmentLoadOp::eLoad,
            .storeOp = vk::AttachmentStoreOp::eDontCare,
            .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
            .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
            .initialLayout = vk::ImageLayout::eFragmentDensityMapOptimalEXT,
            .finalLayout = vk::ImageLayout::eFragmentDensityMapOptimalEXT,
        };
        const vk::RenderPassFragmentDensityMapCreateInfoEXT density_info{
            .fragmentDensityMapAttachment = {.attachment = count++,
                                             .layout =
                                                 vk::ImageLayout::eFragmentDensityMapOptimalEXT},
        };
        const vk::SubpassDescription2 subpass{
            .pipelineBindPoint = vk::PipelineBindPoint::eGraphics,
            .colorAttachmentCount = use_color ? 1u : 0u,
            .pColorAttachments = &color_ref,
            .pDepthStencilAttachment = use_depth ? &depth_ref : nullptr,
        };
        renderpass = instance.GetDevice().createRenderPass2KHRUnique({
            .pNext = &density_info,
            .attachmentCount = count,
            .pAttachments = attachments.data(),
            .subpassCount = 1,
            .pSubpasses = &subpass,
        });
        return *renderpass;
    }
    u32 count = 0;
    std::array<vk::AttachmentDescription, 3> attachments;
    vk::AttachmentReference color_ref{};
    vk::AttachmentReference depth_ref{};
    const bool use_color = color_format != vk::Format::eUndefined;
    const bool use_depth = depth_format != vk::Format::eUndefined;
    if (use_color) {
        attachments[count] = vk::AttachmentDescription{
            .format = color_format,
            .loadOp = vk::AttachmentLoadOp::eLoad,
            .storeOp = vk::AttachmentStoreOp::eStore,
            .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
            .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
            .initialLayout = vk::ImageLayout::eGeneral,
            .finalLayout = vk::ImageLayout::eGeneral,
        };
        color_ref = {.attachment = count++, .layout = vk::ImageLayout::eGeneral};
    }
    if (use_depth) {
        attachments[count] = vk::AttachmentDescription{
            .format = depth_format,
            .loadOp = vk::AttachmentLoadOp::eLoad,
            .storeOp = vk::AttachmentStoreOp::eStore,
            .stencilLoadOp = vk::AttachmentLoadOp::eLoad,
            .stencilStoreOp = vk::AttachmentStoreOp::eStore,
            .initialLayout = vk::ImageLayout::eGeneral,
            .finalLayout = vk::ImageLayout::eGeneral,
        };
        depth_ref = {.attachment = count++, .layout = vk::ImageLayout::eGeneral};
    }
    attachments[count] = vk::AttachmentDescription{
        .format = vk::Format::eR8G8Unorm,
        .loadOp = vk::AttachmentLoadOp::eLoad,
        .storeOp = vk::AttachmentStoreOp::eDontCare,
        .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
        .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
        .initialLayout = vk::ImageLayout::eFragmentDensityMapOptimalEXT,
        .finalLayout = vk::ImageLayout::eFragmentDensityMapOptimalEXT,
    };
    const vk::RenderPassFragmentDensityMapCreateInfoEXT density_info{
        .fragmentDensityMapAttachment = {.attachment = count++,
                                         .layout =
                                             vk::ImageLayout::eFragmentDensityMapOptimalEXT},
    };
    const vk::SubpassDescription subpass{
        .pipelineBindPoint = vk::PipelineBindPoint::eGraphics,
        .colorAttachmentCount = use_color ? 1u : 0u,
        .pColorAttachments = &color_ref,
        .pDepthStencilAttachment = use_depth ? &depth_ref : nullptr,
    };
    renderpass = instance.GetDevice().createRenderPassUnique({
        .pNext = &density_info,
        .attachmentCount = count,
        .pAttachments = attachments.data(),
        .subpassCount = 1,
        .pSubpasses = &subpass,
    });
    return *renderpass;
}

vk::UniqueRenderPass RenderManager::CreateRenderPass(vk::Format color, vk::Format depth,
                                                     vk::AttachmentLoadOp load_op) const {

    boost::container::static_vector<vk::AttachmentDescription, 2> attachments{};
    bool use_color = false;
    vk::AttachmentReference color_attachment_ref{};
    bool use_depth = false;
    vk::AttachmentReference depth_attachment_ref{};

    if (color != vk::Format::eUndefined) {
        attachments.emplace_back(vk::AttachmentDescription{
            .format = color,
            .samples = vk::SampleCountFlagBits::e1,
            .loadOp = load_op,
            .storeOp = vk::AttachmentStoreOp::eStore,
            .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
            .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
            .initialLayout = vk::ImageLayout::eGeneral,
            .finalLayout = vk::ImageLayout::eGeneral,
        });

        color_attachment_ref = vk::AttachmentReference{
            .attachment = static_cast<u32>(attachments.size() - 1),
            .layout = vk::ImageLayout::eGeneral,
        };

        use_color = true;
    }

    if (depth != vk::Format::eUndefined) {
        attachments.emplace_back(vk::AttachmentDescription{
            .format = depth,
            .samples = vk::SampleCountFlagBits::e1,
            .loadOp = load_op,
            .storeOp = vk::AttachmentStoreOp::eStore,
            .stencilLoadOp = load_op,
            .stencilStoreOp = vk::AttachmentStoreOp::eStore,
            .initialLayout = vk::ImageLayout::eGeneral,
            .finalLayout = vk::ImageLayout::eGeneral,
        });

        depth_attachment_ref = vk::AttachmentReference{
            .attachment = static_cast<u32>(attachments.size() - 1),
            .layout = vk::ImageLayout::eGeneral,
        };

        use_depth = true;
    }

    const vk::SubpassDescription subpass = {
        .pipelineBindPoint = vk::PipelineBindPoint::eGraphics,
        .inputAttachmentCount = 0,
        .pInputAttachments = nullptr,
        .colorAttachmentCount = use_color ? 1u : 0u,
        .pColorAttachments = &color_attachment_ref,
        .pDepthStencilAttachment = use_depth ? &depth_attachment_ref : nullptr,
    };

    const vk::RenderPassCreateInfo renderpass_info = {
        .attachmentCount = static_cast<u32>(attachments.size()),
        .pAttachments = attachments.data(),
        .subpassCount = 1,
        .pSubpasses = &subpass,
        .dependencyCount = 0,
        .pDependencies = nullptr,
    };

    return instance.GetDevice().createRenderPassUnique(renderpass_info);
}

vk::UniqueRenderPass RenderManager::CreateRenderPassMSAA(
    vk::Format color, vk::Format depth, vk::AttachmentLoadOp load_op,
    vk::SampleCountFlagBits sample_count) const {
    boost::container::static_vector<vk::AttachmentDescription2, 4> attachments{};

    vk::AttachmentReference2 color_resolve_attachment = {.attachment = VK_ATTACHMENT_UNUSED};
    vk::AttachmentReference2 depth_resolve_attachment = {.attachment = VK_ATTACHMENT_UNUSED};

    bool use_color = false;
    vk::AttachmentReference2 color_attachment_ref{};
    bool use_depth = false;
    vk::AttachmentReference2 depth_attachment_ref{};

    if (color != vk::Format::eUndefined) {
        attachments.emplace_back(vk::AttachmentDescription2{
            .format = color,
            .samples = vk::SampleCountFlagBits::e1,
            .loadOp = load_op,
            .storeOp = vk::AttachmentStoreOp::eStore,
            .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
            .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
            .initialLayout = vk::ImageLayout::eGeneral,
            .finalLayout = vk::ImageLayout::eGeneral,
        });

        color_attachment_ref = vk::AttachmentReference2{
            .attachment = static_cast<u32>(attachments.size() - 1),
            .layout = vk::ImageLayout::eGeneral,
            .aspectMask = vk::ImageAspectFlagBits::eColor,
        };

        use_color = true;
    }

    if (depth != vk::Format::eUndefined) {
        attachments.emplace_back(vk::AttachmentDescription2{
            .format = depth,
            .samples = vk::SampleCountFlagBits::e1,
            .loadOp = load_op,
            .storeOp = vk::AttachmentStoreOp::eStore,
            .stencilLoadOp = load_op,
            .stencilStoreOp = vk::AttachmentStoreOp::eStore,
            .initialLayout = vk::ImageLayout::eGeneral,
            .finalLayout = vk::ImageLayout::eGeneral,
        });

        depth_attachment_ref = vk::AttachmentReference2{
            .attachment = static_cast<u32>(attachments.size() - 1),
            .layout = vk::ImageLayout::eGeneral,
            .aspectMask = vk::ImageAspectFlagBits::eDepth,
        };

        use_depth = true;
    }

    // In the case of MSAA, each attachment gets an additional MSAA attachment that now becomes the
    // main attachment and the original attachments now get resolved into
    if (sample_count > vk::SampleCountFlagBits::e1) {
        if (color != vk::Format::eUndefined) {
            attachments.emplace_back(vk::AttachmentDescription2{
                .format = color,
                .samples = sample_count,
                .loadOp = load_op,
                .storeOp = vk::AttachmentStoreOp::eStore,
                .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
                .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
                .initialLayout = vk::ImageLayout::eGeneral,
                .finalLayout = vk::ImageLayout::eGeneral,
            });

            color_resolve_attachment = color_attachment_ref;

            color_attachment_ref = vk::AttachmentReference2{
                .attachment = static_cast<u32>(attachments.size() - 1),
                .layout = vk::ImageLayout::eGeneral,
            };
        }

        if (depth != vk::Format::eUndefined) {
            attachments.emplace_back(vk::AttachmentDescription2{
                .format = depth,
                .samples = sample_count,
                .loadOp = load_op,
                .storeOp = vk::AttachmentStoreOp::eStore,
                .stencilLoadOp = load_op,
                .stencilStoreOp = vk::AttachmentStoreOp::eStore,
                .initialLayout = vk::ImageLayout::eGeneral,
                .finalLayout = vk::ImageLayout::eGeneral,
            });

            depth_resolve_attachment = depth_attachment_ref;

            depth_attachment_ref = vk::AttachmentReference2{
                .attachment = static_cast<u32>(attachments.size() - 1),
                .layout = vk::ImageLayout::eGeneral,
            };
        }
    }

    const vk::StructureChain<vk::SubpassDescription2, vk::SubpassDescriptionDepthStencilResolve>
        subpass = {
            vk::SubpassDescription2{
                .pipelineBindPoint = vk::PipelineBindPoint::eGraphics,
                .inputAttachmentCount = 0,
                .pInputAttachments = nullptr,
                .colorAttachmentCount = use_color ? 1u : 0u,
                .pColorAttachments = &color_attachment_ref,
                .pResolveAttachments = &color_resolve_attachment,
                .pDepthStencilAttachment = use_depth ? &depth_attachment_ref : nullptr,
            },
            vk::SubpassDescriptionDepthStencilResolve{
                .depthResolveMode = vk::ResolveModeFlagBits::eSampleZero,
                .stencilResolveMode = vk::ResolveModeFlagBits::eSampleZero,
                .pDepthStencilResolveAttachment = &depth_resolve_attachment},
        };

    const vk::RenderPassCreateInfo2 renderpass_info = {
        .attachmentCount = static_cast<u32>(attachments.size()),
        .pAttachments = attachments.data(),
        .subpassCount = 1,
        .pSubpasses = &subpass.get(),
        .dependencyCount = 0,
        .pDependencies = nullptr,
    };

    return instance.GetDevice().createRenderPass2KHRUnique(renderpass_info);
}

} // namespace Vulkan
