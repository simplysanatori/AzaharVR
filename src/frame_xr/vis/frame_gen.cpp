// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_xr/vis/frame_gen.h"

#include <algorithm>
#include <cstdlib>
#include <string>

#include "common/file_util.h"
#include "common/logging/log.h"
#include "frame_xr/session.h"
#include "frame_xr/vis/frame_gen_place.h"
#include "frame_xr/vis/lsfg/lsfg.h"

namespace FrameXr::Vis {

static_assert(kFramePlacedMaxGenerations == LSFG_MAX_GENERATIONS);

namespace {

struct GpuImage {
    vk::Image image;
    vk::DeviceMemory memory;
    vk::ImageView unorm_view;
    uint32_t width = 0;
    uint32_t height = 0;
    bool initialized = false;
};

uint32_t FindMemoryType(const vk::PhysicalDeviceMemoryProperties& props, uint32_t bits,
                        vk::MemoryPropertyFlags want) {
    for (uint32_t i = 0; i < props.memoryTypeCount; i++) {
        if ((bits & (1u << i)) && (props.memoryTypes[i].propertyFlags & want) == want) {
            return i;
        }
    }
    return UINT32_MAX;
}

bool CreateRgbaImage(vk::Device device, const vk::PhysicalDeviceMemoryProperties& mem_props,
                     uint32_t width, uint32_t height, vk::ImageUsageFlags usage, GpuImage& out) {
    out = {};
    const vk::ImageCreateInfo ci{
        .flags = vk::ImageCreateFlagBits::eMutableFormat | vk::ImageCreateFlagBits::eExtendedUsage,
        .imageType = vk::ImageType::e2D,
        .format = vk::Format::eR8G8B8A8Unorm,
        .extent = {width, height, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
        .usage = usage,
        .sharingMode = vk::SharingMode::eExclusive,
        .initialLayout = vk::ImageLayout::eUndefined,
    };
    try {
        out.image = device.createImage(ci);
        const auto mr = device.getImageMemoryRequirements(out.image);
        const uint32_t mt =
            FindMemoryType(mem_props, mr.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal);
        if (mt == UINT32_MAX) {
            device.destroyImage(out.image);
            out.image = nullptr;
            return false;
        }
        out.memory = device.allocateMemory({.allocationSize = mr.size, .memoryTypeIndex = mt});
        device.bindImageMemory(out.image, out.memory, 0);
        out.unorm_view = device.createImageView({
            .image = out.image,
            .viewType = vk::ImageViewType::e2D,
            .format = vk::Format::eR8G8B8A8Unorm,
            .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
        });
        out.width = width;
        out.height = height;
        out.initialized = false;
        return true;
    } catch (const std::exception& e) {
        LOG_ERROR(Frontend, "xr: lsfg: image {}x{} create failed: {}", width, height, e.what());
        if (out.unorm_view) {
            device.destroyImageView(out.unorm_view);
        }
        if (out.image) {
            device.destroyImage(out.image);
        }
        if (out.memory) {
            device.freeMemory(out.memory);
        }
        out = {};
        return false;
    }
}

void DestroyRgbaImage(vk::Device device, GpuImage& im) {
    if (im.unorm_view) {
        device.destroyImageView(im.unorm_view);
    }
    if (im.image) {
        device.destroyImage(im.image);
    }
    if (im.memory) {
        device.freeMemory(im.memory);
    }
    im = {};
}

void TransitionImage(vk::CommandBuffer cb, vk::Image image, vk::ImageLayout old_layout,
                     vk::ImageLayout new_layout, vk::PipelineStageFlags src_stage,
                     vk::AccessFlags src_access, vk::PipelineStageFlags dst_stage,
                     vk::AccessFlags dst_access) {
    const vk::ImageMemoryBarrier barrier{
        .srcAccessMask = src_access,
        .dstAccessMask = dst_access,
        .oldLayout = old_layout,
        .newLayout = new_layout,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
    };
    cb.pipelineBarrier(src_stage, dst_stage, {}, {}, {}, barrier);
}

struct EyeChain {
    lsfg_chain* chain = nullptr;
    std::array<GpuImage, LSFG_MAX_GENERATIONS> out{};
    GpuImage real_cur{};
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t flow_pct = 0;
    uint64_t count = 0;
    uint64_t last_serial = 0;
    FrameGenPacer pacer{};
    // A new screen size (Dynamic Resolution's steps) waits kRebuildSettleFrames before the chain
    // is rebuilt: each rebuild waits for the GPU and starts the frame history again.
    uint32_t pending_w = 0;
    uint32_t pending_h = 0;
    int pending_frames = 0;
    FrameGenRetry retry{};
};

constexpr int kRebuildSettleFrames = 45;

const char* StateName(FrameGenState s) {
    switch (s) {
    case FrameGenState::Off:
        return "off";
    case FrameGenState::Active:
        return "active";
    case FrameGenState::MissingDll:
        return "no Lossless.dll";
    case FrameGenState::UnsupportedGpu:
        return "GPU not supported";
    case FrameGenState::Error:
        return "error";
    }
    return "?";
}

/// SetFrameGenState, logged when it changes.
void SetState(FrameGenState s) {
    const FrameGenState old = GetFrameGenState();
    if (old != s) {
        LOG_INFO(Frontend, "xr: lsfg: {} -> {}", StateName(old), StateName(s));
    }
    SetFrameGenState(s);
}

} // namespace

struct FrameGen::Impl {
    vk::PhysicalDevice physical;
    vk::Device device;
    vk::Queue queue;
    uint32_t queue_family = 0;
    QueueLock* queue_lock = nullptr;
    vk::PhysicalDeviceMemoryProperties mem_props{};
    vk::DeviceSize ubo_align = 256;

    bool init_done = false;
    bool gpu_supported = false;
    bool mods_loaded = false;
    int64_t next_dll_probe_ns = 0;
    lsfg_modules mods{};
    std::array<EyeChain, 2> eyes{};
    // Uneven cadences place the frames at the refreshes (frame_gen_place.h, from PSXR's frame
    // gen); even ones keep the pacer's. One for both eyes: the first eye processed decides.
    FrameGenPlacement place{};
    bool show_refresh = true; ///< this refresh may take a new game frame
    int place_pick = 0;       ///< placed: this refresh's slot (the first eye's)
    FrameGenRateCounter rate_counter{};
    uint32_t chain_builds = 0;
    uint32_t stats_windows = 0;

    static VkResult SubmitCb(VkQueue q, const VkSubmitInfo* info, VkFence fence, void* user) {
        auto* self = static_cast<Impl*>(user);
        auto fn = VULKAN_HPP_DEFAULT_DISPATCHER.vkQueueSubmit;
        if (self && self->queue_lock) {
            return self->queue_lock->With([&] { return fn(q, 1, info, fence); });
        }
        return fn(q, 1, info, fence);
    }

    static void LogCb(int is_error, const char* msg, void*) {
        if (is_error) {
            LOG_ERROR(Frontend, "xr: {}", msg);
        } else {
            LOG_INFO(Frontend, "xr: {}", msg);
        }
    }

    bool CheckDeviceCaps() {
        const auto feats = physical.getFeatures2<vk::PhysicalDeviceFeatures2,
                                                 vk::PhysicalDeviceShaderFloat16Int8FeaturesKHR,
                                                 vk::PhysicalDeviceRobustness2FeaturesEXT>();
        const auto& f0 = feats.get<vk::PhysicalDeviceFeatures2>().features;
        const auto& f16 = feats.get<vk::PhysicalDeviceShaderFloat16Int8FeaturesKHR>();
        const auto& rob = feats.get<vk::PhysicalDeviceRobustness2FeaturesEXT>();
        const char* missing = nullptr;
        if (!f16.shaderFloat16) {
            missing = "shaderFloat16";
        } else if (!f0.shaderStorageImageExtendedFormats) {
            missing = "shaderStorageImageExtendedFormats";
        } else if (!f0.shaderStorageImageWriteWithoutFormat) {
            missing = "shaderStorageImageWriteWithoutFormat";
        } else if (!rob.nullDescriptor) {
            missing = "nullDescriptor (VK_EXT_robustness2)";
        }
        const std::array<vk::Format, 3> fmts = {
            vk::Format::eR8G8B8A8Unorm,
            vk::Format::eR8Unorm,
            vk::Format::eR16G16B16A16Sfloat,
        };
        for (const vk::Format fmt : fmts) {
            if (missing) {
                break;
            }
            const auto fp = physical.getFormatProperties(fmt);
            const auto need = vk::FormatFeatureFlagBits::eStorageImage |
                              vk::FormatFeatureFlagBits::eSampledImageFilterLinear;
            if ((fp.optimalTilingFeatures & need) != need) {
                missing = "storage+linear R8/RGBA8/RGBA16F";
            }
        }
        if (missing) {
            LOG_WARNING(Frontend, "xr: lsfg: GPU lacks {}", missing);
            return false;
        }
        return true;
    }

    void LookAgain() {
        next_dll_probe_ns = 0;
        for (EyeChain& e : eyes) {
            e.retry = {};
        }
    }

    bool EnsureModulesLoaded(int64_t now_ns) {
        if (g_frame_gen_recheck.exchange(false, std::memory_order_relaxed)) {
            LookAgain(); // Import Lossless.dll: look again now
            if (mods_loaded && !eyes[0].chain && !eyes[1].chain) {
                lsfg_modules_free(&mods); // the ones no chain could be built with
                mods_loaded = false;
            }
        }
        if (mods_loaded) {
            return true;
        }
        if (next_dll_probe_ns != 0 && now_ns < next_dll_probe_ns) {
            return false;
        }
        next_dll_probe_ns = now_ns + 2'000'000'000LL; // re-check every 2s if missing
        const std::string user_dir = FileUtil::GetUserPath(FileUtil::UserPath::UserDir);
        const char* home = std::getenv("HOME");
        const char* env_dll = std::getenv("AZAHARFRAME_LSFG_DLL");
#if defined(__ANDROID__)
        constexpr bool kAndroid = true;
#else
        constexpr bool kAndroid = false;
#endif
        const auto candidates = CandidateLosslessDllPaths(
            user_dir, home ? home : "", env_dll ? env_dll : "", kAndroid);
        int last_err = LSFG_NOT_INSTALLED;
        std::string tried_path;
        // The logs never carry the home folder's name.
        const std::string home_str = home ? home : "";
        auto shown = [&](const std::string& path) {
            if (!user_dir.empty() && path.rfind(user_dir, 0) == 0) {
                std::string rest = path.substr(user_dir.size());
                if (!rest.empty() && (rest[0] == '/' || rest[0] == '\\')) {
                    rest.erase(0, 1);
                }
                return "<user folder>/" + rest;
            }
            if (!home_str.empty() && path.rfind(home_str, 0) == 0) {
                return "~" + path.substr(home_str.size());
            }
            return path;
        };
        for (const std::string& path : candidates) {
            if (path.empty() || !FileUtil::Exists(path)) {
                continue;
            }
            tried_path = path;
            const int r = lsfg_dll_load(path.c_str(), &mods);
            if (r == LSFG_OK) {
                mods_loaded = true;
                LOG_INFO(Frontend, "xr: lsfg: loaded {} SPIR-V shaders from {}", mods.n,
                         shown(path));
                return true;
            }
            last_err = r;
            LOG_WARNING(Frontend, "xr: lsfg: {} failed: {}", shown(path), lsfg_status_name(r));
        }
        if (tried_path.empty()) {
            SetState(FrameGenState::MissingDll);
        } else {
            next_dll_probe_ns = now_ns + 60'000'000'000LL; // the whole file is read each time
            SetState(last_err == LSFG_NOT_INSTALLED ? FrameGenState::MissingDll
                                                    : FrameGenState::Error);
        }
        return false;
    }

    void WaitQueueIdle() {
        if (!queue) {
            return;
        }
        if (queue_lock) {
            queue_lock->With([&] {
                queue.waitIdle();
                return 0;
            });
        } else {
            queue.waitIdle();
        }
    }

    void DestroyEye(EyeChain& e) {
        if (!e.chain && !e.real_cur.image && !e.out[0].image) {
            return;
        }
        WaitQueueIdle();
        if (e.chain) {
            lsfg_chain_free(e.chain);
            e.chain = nullptr;
        }
        for (GpuImage& im : e.out) {
            DestroyRgbaImage(device, im);
        }
        DestroyRgbaImage(device, e.real_cur);
        e.width = 0;
        e.height = 0;
        e.flow_pct = 0;
        e.count = 0;
        e.last_serial = 0;
        e.pacer.Reset();
    }

    void DestroyAllEyes() {
        for (EyeChain& e : eyes) {
            DestroyEye(e);
        }
        place.Reset();
    }

    bool EnsureEye(EyeChain& e, uint32_t width, uint32_t height, uint32_t flow_pct,
                   int64_t now_ns) {
        if (!e.chain && e.retry.Blocked(width, height, flow_pct, now_ns)) {
            return false;
        }
        if (e.chain && e.width == width && e.height == height && e.flow_pct == flow_pct) {
            if (e.pending_frames > 0) {
                // Back to the chain's size before a rebuild: its history is old by now
                e.pending_frames = 0;
                e.count = 0;
                e.last_serial = 0;
                e.pacer.Reset();
            }
            return true;
        }
        if (e.chain && e.flow_pct == flow_pct) {
            if (width != e.pending_w || height != e.pending_h) {
                e.pending_w = width;
                e.pending_h = height;
                e.pending_frames = 0;
            }
            if (++e.pending_frames < kRebuildSettleFrames) {
                return false; // the real frame shows meanwhile
            }
        }
        e.pending_frames = 0;
        DestroyEye(e);
        e.retry.Failed(width, height, flow_pct, now_ns); // until it is built
        const vk::ImageUsageFlags out_usage = vk::ImageUsageFlagBits::eStorage |
                                              vk::ImageUsageFlagBits::eSampled |
                                              vk::ImageUsageFlagBits::eTransferDst |
                                              vk::ImageUsageFlagBits::eColorAttachment;
        const vk::ImageUsageFlags real_usage = vk::ImageUsageFlagBits::eSampled |
                                               vk::ImageUsageFlagBits::eTransferDst |
                                               vk::ImageUsageFlagBits::eColorAttachment;
        VkImageView raw_views[LSFG_MAX_GENERATIONS]{};
        for (int g = 0; g < LSFG_MAX_GENERATIONS; g++) {
            if (!CreateRgbaImage(device, mem_props, width, height, out_usage, e.out[g])) {
                DestroyEye(e);
                return false;
            }
            raw_views[g] = static_cast<VkImageView>(e.out[g].unorm_view);
        }
        if (!CreateRgbaImage(device, mem_props, width, height, real_usage, e.real_cur)) {
            DestroyEye(e);
            return false;
        }
        lsfg_vk_ctx ctx{};
        ctx.device = static_cast<VkDevice>(device);
        ctx.queue = static_cast<VkQueue>(queue);
        ctx.queue_family = queue_family;
        ctx.ubo_align = ubo_align;
        ctx.mem_props = static_cast<VkPhysicalDeviceMemoryProperties>(mem_props);
        ctx.get_device_proc_addr = VULKAN_HPP_DEFAULT_DISPATCHER.vkGetDeviceProcAddr;
        ctx.queue_submit = &SubmitCb;
        ctx.log_msg = &LogCb;
        ctx.user = this;
        e.chain = lsfg_chain_new(&ctx, &mods, VkExtent2D{width, height},
                                 FrameGenFlowScale(flow_pct), raw_views);
        if (!e.chain) {
            DestroyEye(e);
            return false;
        }
        e.width = width;
        e.height = height;
        e.flow_pct = flow_pct;
        e.retry = {};
        chain_builds++;
        LOG_INFO(Frontend, "xr: lsfg: chain {}x{}, flow scale {}% (build {})", width, height,
                 flow_pct, chain_builds);
        e.count = 0;
        e.last_serial = 0;
        e.pacer.Reset();
        return true;
    }

    bool ProcessEye(vk::CommandBuffer cb, EyeChain& e, ProjScreenEye& se, int64_t now_ns,
                    uint32_t mode, uint32_t flow_pct, float display_hz, bool lead) {
        const uint32_t w = static_cast<uint32_t>(std::max(0, se.rect.extent.width));
        const uint32_t h = static_cast<uint32_t>(std::max(0, se.rect.extent.height));
        if (w < 32 || h < 32 || se.image == VK_NULL_HANDLE) {
            return false;
        }
        if (!EnsureEye(e, w, h, flow_pct, now_ns)) {
            return false;
        }
        const uint64_t fid = se.content_serial != 0 ? se.content_serial : se.serial;
        // Placed frames a rate k refreshes apart take a new game frame only on a show refresh.
        const bool new_frame =
            ((fid != e.last_serial) && show_refresh) || (e.count == 0);
        if (new_frame) {
            int ngen = std::clamp(e.pacer.OnGameFrame(now_ns, mode, display_hz), 0,
                                  static_cast<int>(LSFG_MAX_GENERATIONS));
            if (lead && place.OnGameFrame(now_ns, mode, static_cast<double>(e.pacer.interval_ns),
                                          display_hz)) {
                LOG_INFO(Frontend, "xr: lsfg: {:.1f} fps at {:.0f} Hz: {}",
                         1e9 / static_cast<double>(e.pacer.interval_ns), display_hz,
                         place.placed ? "frames placed at the refreshes" : "the pacer's placement");
            }
            if (place.placed) {
                ngen = place.ngen;
            }
            // The previous submit is done (one in flight), so the slot's blocks are free.
            for (int g = 0; g < ngen; g++) {
                lsfg_chain_set_timestamp(e.chain, static_cast<size_t>(ngen),
                                         static_cast<size_t>(g),
                                         place.placed ? place.alpha[g]
                                                      : static_cast<float>(g + 1) /
                                                            static_cast<float>(ngen + 1));
            }
            const vk::Image src_img{se.image};
            const vk::Image dst_in{lsfg_chain_input(e.chain, e.count)};
            const vk::ImageCopy region{
                .srcSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1},
                .srcOffset = {se.rect.offset.x, se.rect.offset.y, 0},
                .dstSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1},
                .dstOffset = {0, 0, 0},
                .extent = {w, h, 1},
            };
            // Copy from swapchain image (COLOR_ATTACHMENT_OPTIMAL) into LSFG input (GENERAL)
            // and into our held real_cur copy.
            TransitionImage(cb, src_img, vk::ImageLayout::eColorAttachmentOptimal,
                            vk::ImageLayout::eTransferSrcOptimal,
                            vk::PipelineStageFlagBits::eColorAttachmentOutput |
                                vk::PipelineStageFlagBits::eTransfer,
                            vk::AccessFlagBits::eColorAttachmentWrite |
                                vk::AccessFlagBits::eTransferWrite,
                            vk::PipelineStageFlagBits::eTransfer,
                            vk::AccessFlagBits::eTransferRead);
            TransitionImage(cb, e.real_cur.image,
                            e.real_cur.initialized ? vk::ImageLayout::eColorAttachmentOptimal
                                                   : vk::ImageLayout::eUndefined,
                            vk::ImageLayout::eTransferDstOptimal,
                            vk::PipelineStageFlagBits::eFragmentShader |
                                vk::PipelineStageFlagBits::eColorAttachmentOutput,
                            vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite,
                            vk::PipelineStageFlagBits::eTransfer,
                            vk::AccessFlagBits::eTransferWrite);
            cb.copyImage(src_img, vk::ImageLayout::eTransferSrcOptimal, dst_in,
                         vk::ImageLayout::eGeneral, region);
            cb.copyImage(src_img, vk::ImageLayout::eTransferSrcOptimal, e.real_cur.image,
                         vk::ImageLayout::eTransferDstOptimal, region);
            TransitionImage(cb, src_img, vk::ImageLayout::eTransferSrcOptimal,
                            vk::ImageLayout::eColorAttachmentOptimal,
                            vk::PipelineStageFlagBits::eTransfer, vk::AccessFlagBits::eTransferRead,
                            vk::PipelineStageFlagBits::eColorAttachmentOutput |
                                vk::PipelineStageFlagBits::eFragmentShader,
                            vk::AccessFlagBits::eColorAttachmentWrite |
                                vk::AccessFlagBits::eShaderRead);
            TransitionImage(cb, e.real_cur.image, vk::ImageLayout::eTransferDstOptimal,
                            vk::ImageLayout::eColorAttachmentOptimal,
                            vk::PipelineStageFlagBits::eTransfer,
                            vk::AccessFlagBits::eTransferWrite,
                            vk::PipelineStageFlagBits::eFragmentShader |
                                vk::PipelineStageFlagBits::eColorAttachmentOutput,
                            vk::AccessFlagBits::eShaderRead |
                                vk::AccessFlagBits::eColorAttachmentWrite);
            e.real_cur.initialized = true;

            // Always update optical-flow history so Target-FPS fractional beats stay seamless.
            lsfg_chain_shared(e.chain, static_cast<VkCommandBuffer>(cb), e.count);
            if (e.count >= 1 && ngen > 0) {
                for (int g = 0; g < ngen; g++) {
                    TransitionImage(cb, e.out[g].image,
                                    e.out[g].initialized ? vk::ImageLayout::eColorAttachmentOptimal
                                                         : vk::ImageLayout::eUndefined,
                                    vk::ImageLayout::eGeneral,
                                    vk::PipelineStageFlagBits::eFragmentShader |
                                        vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                    vk::AccessFlagBits::eMemoryRead |
                                        vk::AccessFlagBits::eMemoryWrite,
                                    vk::PipelineStageFlagBits::eComputeShader,
                                    vk::AccessFlagBits::eShaderWrite);
                }
                for (int g = 0; g < ngen; g++) {
                    lsfg_chain_generate(e.chain, static_cast<VkCommandBuffer>(cb), e.count,
                                        static_cast<size_t>(ngen), static_cast<size_t>(g));
                }
                for (int g = 0; g < ngen; g++) {
                    TransitionImage(cb, e.out[g].image, vk::ImageLayout::eGeneral,
                                    vk::ImageLayout::eColorAttachmentOptimal,
                                    vk::PipelineStageFlagBits::eComputeShader,
                                    vk::AccessFlagBits::eShaderWrite,
                                    vk::PipelineStageFlagBits::eFragmentShader |
                                        vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                    vk::AccessFlagBits::eShaderRead |
                                        vk::AccessFlagBits::eColorAttachmentWrite);
                    e.out[g].initialized = true;
                }
            }
            e.count++;
            e.last_serial = fid;
        }

        // The slot for the middle of the refresh, not its start: when the frames are a whole
        // number of refreshes apart (60 -> 120) the start lands on a slot boundary and timing
        // noise picks the slot before about half the time (a frame shown twice, the next one
        // skipped). From PSXR's frame gen.
        const int64_t half_refresh =
            static_cast<int64_t>(FrameGenPlacement::HalfRefreshNs(display_hz));
        int cur_ngen = e.pacer.cur_ngen;
        bool ready = e.count >= 2 && cur_ngen > 0 && e.out[0].initialized;
        int slot = e.pacer.PickSlot(now_ns + half_refresh, ready);
        if (place.placed) {
            cur_ngen = place.ngen;
            ready = e.count >= 2;
            if (lead) {
                place_pick = place.Pick(now_ns, display_hz, show_refresh, ready);
            }
            slot = std::min(place_pick, cur_ngen);
        }
        const bool is_gen = ready && slot < cur_ngen && e.out[slot].initialized;
        if (lead && (is_gen || e.real_cur.initialized)) {
            if (rate_counter.NotePresented(now_ns, e.count, is_gen ? slot : cur_ngen, is_gen)) {
                SetFrameGenLiveStats(rate_counter.published.generated_fps,
                                     rate_counter.published.total_fps);
                if (++stats_windows % 5 == 1) {
                    LOG_INFO(Frontend,
                             "xr: lsfg: {} frames/s shown, {} generated, {} per game frame, "
                             "{} chain builds{}",
                             rate_counter.published.total_fps, rate_counter.published.generated_fps,
                             cur_ngen, chain_builds,
                             place.placed ? "; placed at the refreshes" : "");
                }
            }
        }
        if (is_gen) {
            se.image = static_cast<VkImage>(e.out[slot].image);
            se.image_width = w;
            se.image_height = h;
            se.rect = {{0, 0}, {static_cast<int32_t>(w), static_cast<int32_t>(h)}};
            return true;
        }
        if (e.real_cur.initialized) {
            se.image = static_cast<VkImage>(e.real_cur.image);
            se.image_width = w;
            se.image_height = h;
            se.rect = {{0, 0}, {static_cast<int32_t>(w), static_cast<int32_t>(h)}};
            return ready;
        }
        return false;
    }
};

FrameGen::FrameGen() : impl(std::make_unique<Impl>()) {}
FrameGen::~FrameGen() {
    Destroy();
}

void FrameGen::Init(vk::PhysicalDevice physical, vk::Device device, vk::Queue queue,
                    uint32_t queue_family, QueueLock* queue_lock) {
    Destroy();
    impl->physical = physical;
    impl->device = device;
    impl->queue = queue;
    impl->queue_family = queue_family;
    impl->queue_lock = queue_lock;
    impl->mem_props = physical.getMemoryProperties();
    const auto props = physical.getProperties();
    impl->ubo_align = std::max<vk::DeviceSize>(props.limits.minUniformBufferOffsetAlignment, 16u);
    impl->gpu_supported = impl->CheckDeviceCaps();
    impl->init_done = true;
}

void FrameGen::Process(vk::CommandBuffer cb, ProjScreens& screens, int64_t now_ns, uint32_t mode,
                       uint32_t flow_pct, float display_hz) {
    if (!FrameGenEnabled(mode)) {
        impl->DestroyAllEyes();
        impl->LookAgain();
        impl->rate_counter.Reset();
        SetFrameGenLiveStats(0, 0);
        SetState(FrameGenState::Off);
        return;
    }
    if (!impl->init_done || !impl->gpu_supported) {
        impl->rate_counter.Reset();
        SetFrameGenLiveStats(0, 0);
        SetState(impl->init_done ? FrameGenState::UnsupportedGpu : FrameGenState::Off);
        return;
    }
    if (!impl->EnsureModulesLoaded(now_ns)) {
        impl->rate_counter.Reset();
        SetFrameGenLiveStats(0, 0);
        return;
    }
    if (!screens.Any()) {
        return;
    }
    const bool both = screens.eye[0].shown && screens.eye[1].shown;
    const bool same_input =
        both && screens.eye[0].image == screens.eye[1].image &&
        screens.eye[0].rect.offset.x == screens.eye[1].rect.offset.x &&
        screens.eye[0].rect.offset.y == screens.eye[1].rect.offset.y &&
        screens.eye[0].rect.extent.width == screens.eye[1].rect.extent.width &&
        screens.eye[0].rect.extent.height == screens.eye[1].rect.extent.height;

    impl->show_refresh = impl->place.ShowRefresh(now_ns, display_hz);
    bool ok = false;
    if (screens.eye[0].shown) {
        impl->ProcessEye(cb, impl->eyes[0], screens.eye[0], now_ns, mode, flow_pct, display_hz,
                         true);
        ok |= impl->eyes[0].chain != nullptr;
    }
    if (same_input) {
        // Mono core or identical eye views: mirror eye 0's generated output to eye 1 (half GPU cost)
        impl->DestroyEye(impl->eyes[1]);
        screens.eye[1].image = screens.eye[0].image;
        screens.eye[1].image_width = screens.eye[0].image_width;
        screens.eye[1].image_height = screens.eye[0].image_height;
        screens.eye[1].rect = screens.eye[0].rect;
    } else if (screens.eye[1].shown) {
        impl->ProcessEye(cb, impl->eyes[1], screens.eye[1], now_ns, mode, flow_pct, display_hz,
                         !screens.eye[0].shown);
        ok |= impl->eyes[1].chain != nullptr;
    }
    SetState(ok ? FrameGenState::Active : FrameGenState::Error);
}

void FrameGen::Destroy() {
    if (!impl) {
        return;
    }
    if (impl->device) {
        impl->DestroyAllEyes();
    }
    if (impl->mods_loaded) {
        lsfg_modules_free(&impl->mods);
        impl->mods_loaded = false;
    }
    impl->init_done = false;
    impl->LookAgain();
    impl->rate_counter.Reset();
    SetFrameGenLiveStats(0, 0);
    SetState(FrameGenStateAfterPass(GetFrameGenState()));
}

} // namespace FrameXr::Vis
