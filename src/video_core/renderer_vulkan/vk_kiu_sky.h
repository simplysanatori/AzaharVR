// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR: the sky's colour for Angel's Aim's clear (video_core/kiu_sky.h): a picture's area
// averaged on the GPU (a blit to 16x16, then halved to 1x1) and copied to a mapped buffer, read
// once the GPU is past it; nothing waits for it.

#pragma once

#include <array>
#include <memory>
#include <optional>
#include <vector>

#include "common/common_types.h"
#include "common/math_util.h"
#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#include "video_core/shader/generator/shader_uniforms.h"

VK_DEFINE_HANDLE(VmaAllocation)

namespace Vulkan {

class Instance;
class RenderManager;
class Scheduler;
class Surface;
struct Handle;

/// AzaharVR: one eye's sky draw, kept to be drawn again where the game leaves its sky out
/// (video_core/kiu_sky.h): its data as the GPU read it, and its textures' copies.
struct KiuSkyKept {
    PipelineInfo info{};
    std::vector<u8> vertices; ///< the bindings' data back to back
    std::array<u32, 16> starts{};
    std::array<u32, 16> sizes{};
    u32 bindings = 0;
    std::vector<u8> indices;
    vk::IndexType index_type = vk::IndexType::eUint16;
    bool indexed = false;
    u32 count = 0;
    s32 vertex_offset = 0;
    Pica::Shader::Generator::VSPicaUniformData vs_pica{};
    Pica::Shader::Generator::VSUniformData vs{};
    Pica::Shader::Generator::FSUniformData fs{};
    int view_index = -1; ///< the patched camera's register
    std::array<s32, 3> textures{-1, -1, -1}; ///< KiuSkyTextures' copies (-1: the unit is off)
    std::array<vk::Sampler, 3> samplers{};
};

/// AzaharVR: copies of the sky's textures, kept while a kept draw names them (the game's own may be
/// freed or overwritten while it leaves its sky out). Made again only when the texture changes.
class KiuSkyTextures {
public:
    static constexpr u32 kCopies = 16;

    KiuSkyTextures(const Instance& instance, Scheduler& scheduler, RenderManager& renderpass_cache);
    ~KiuSkyTextures();
    KiuSkyTextures(const KiuSkyTextures&) = delete;
    KiuSkyTextures& operator=(const KiuSkyTextures&) = delete;

    /// The copy of `surface` as it is now (made now, ending the render pass, if none is): its
    /// index, or -1. `in_use`: the copies the kept draws name, never replaced.
    s32 Get(Surface& surface, const std::array<bool, kCopies>& in_use);
    vk::ImageView View(s32 copy) const;
    /// All dropped (freed once the GPU is past them).
    void Reset();

private:
    void Retire(std::unique_ptr<Handle> handle);

    struct Copy {
        std::unique_ptr<Handle> handle;
        vk::Image source{};
        u64 tick = 0; ///< the surface's modification tick
        u32 width = 0, height = 0, levels = 0;
        vk::Format format{};
        u64 used = 0; ///< serial of the last Get that returned it
    };
    const Instance& instance;
    Scheduler& scheduler;
    RenderManager& renderpass_cache;
    std::array<Copy, kCopies> copies;
    std::vector<std::pair<u64, std::unique_ptr<Handle>>> retired; ///< (GPU tick, image)
    u64 serial = 0;
};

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
