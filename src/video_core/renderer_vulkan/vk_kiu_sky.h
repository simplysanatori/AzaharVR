// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR: the sky's colour for Angel's Aim's clear (video_core/kiu_sky.h): a picture's area
// averaged on the GPU (a blit to 16x16, then halved to 1x1) and copied to a mapped buffer, read
// once the GPU is past it; nothing waits for it.

#pragma once

#include <array>
#include <optional>

#include "common/common_types.h"
#include "common/math_util.h"
#include "video_core/renderer_vulkan/vk_common.h"

VK_DEFINE_HANDLE(VmaAllocation)

namespace Vulkan {

class Instance;
class RenderManager;
class Scheduler;

/// The emulation thread.
class KiuSkySampler {
public:
    KiuSkySampler(const Instance& instance, Scheduler& scheduler, RenderManager& renderpass_cache);
    ~KiuSkySampler();
    KiuSkySampler(const KiuSkySampler&) = delete;
    KiuSkySampler& operator=(const KiuSkySampler&) = delete;

    /// After a sky draw: `rect` of `image` (a colour surface, kept in the general layout) averaged
    /// into the next slot. Ends the render pass.
    void Sample(vk::Image image, const Common::Rectangle<u32>& rect);
    /// The newest sample the GPU has finished since the last call, if any.
    std::optional<std::array<u8, 4>> Take();

private:
    static constexpr u32 kSize = 16;
    static constexpr u32 kLevels = 5; // 16 to 1
    static constexpr u32 kSlots = 4;

    const Instance& instance;
    Scheduler& scheduler;
    RenderManager& renderpass_cache;
    vk::Image image{};
    VmaAllocation image_allocation{};
    vk::Buffer buffer{};
    VmaAllocation buffer_allocation{};
    const u8* mapped = nullptr;
    std::array<u64, kSlots> ticks{};
    std::array<bool, kSlots> pending{};
    u32 next = 0;
    bool fresh = true; ///< the small image's levels never written
};

} // namespace Vulkan
