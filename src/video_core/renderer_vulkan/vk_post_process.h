// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Shared Vulkan post-processing shader pass:
// - 6 curated 1-pass handheld/CRT shaders (Dot Matrix, LCD3x, zfast LCD, SimpleTex LCD, crt-pi,
//   zfast CRT) with integrated handheld Colour Correction (GBA, GBC, DS Lite, DS Phat).
// - Runtime RetroArch .slang / .slangp loader using glslang with #include resolution.

#pragma once

#include <array>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common/common_types.h"
#include "video_core/renderer_vulkan/vk_common.h"

namespace Vulkan {

class DescriptorHeap;
class DescriptorUpdateQueue;
class Instance;
class Scheduler;

enum class PostShaderId : u32 {
    Off = 0,
    DotMatrix = 1,
    Lcd3x = 2,
    ZfastLcd = 3,
    SimpleTexLcd = 4,
    CrtPi = 5,
    ZfastCrt = 6,
    Custom = 7,
    CrtGeom = 8,
};

enum class ColorCorrectionMode : u32 {
    Off = 0,
    Gba = 1,
    Gbc = 2,
    DsLite = 3,
    DsPhat = 4,
};

struct SlangPassSpec {
    std::string shader_path;
    bool filter_linear = true;
};

struct SlangPresetSpec {
    std::vector<SlangPassSpec> passes;
    std::unordered_map<std::string, float> param_overrides;
};

struct SlangSplitResult {
    std::string vertex_glsl;
    std::string fragment_glsl;
    std::vector<std::pair<std::string, float>> params; ///< name -> default/overridden value
    std::vector<std::string> push_members;             ///< declaration order inside push_constant
    std::vector<std::string> ubo_members;              ///< declaration order inside binding 0 UBO
    u32 ubo_binding = 0;
    u32 source_binding = 2;
    u32 original_binding = 3;
    bool has_ubo = false;
    bool has_push = false;
};

/// Pure CPU helpers (unit-tested without Vulkan).
SlangPresetSpec ParseSlangPresetFile(const std::filesystem::path& path);
SlangSplitResult SplitSlangSource(std::string_view source,
                                  const std::unordered_map<std::string, float>& overrides = {});

/// Computes the post-process output resolution for a screen of native size (`base_w` x `base_h`)
/// and current source texture size (`src_w` x `src_h`). Screen-space grid/CRT shaders render at
/// least 4x native (capped at 1600x1200) so subpixel grids and scanlines stay crisp.
std::pair<u32, u32> PostProcessOutputSize(u32 base_w, u32 base_h, u32 src_w, u32 src_h,
                                          PostShaderId shader);

class PostProcess {
public:
    PostProcess(const Instance& instance, Scheduler& scheduler,
                DescriptorUpdateQueue& update_queue);
    ~PostProcess();

    PostProcess(const PostProcess&) = delete;
    PostProcess& operator=(const PostProcess&) = delete;

    vk::Framebuffer MakeFramebuffer(vk::ImageView view, u32 width, u32 height);

    /// Draws `source` (in `src_layout`) into `target` (`dst_w` x `dst_h`, left in
    /// `eShaderReadOnlyOptimal`). `uv_rect` maps `[0,1]^2` into `{left, top, right, bottom}` of
    /// `source`. `preserve_alpha` un-premultiplies and preserves `source.a` (only for keyed
    /// See-Through Sky alt-core textures; 3DS framebuffers carry arbitrary PICA destination alpha
    /// and must pass `false`). Returns true when drawn; false falls back to raw source picture.
    bool Draw(PostShaderId shader, ColorCorrectionMode cc, std::string_view custom_path,
              vk::ImageView source, vk::Framebuffer target, u32 src_w, u32 src_h, u32 base_w,
              u32 base_h, u32 dst_w, u32 dst_h, u32 frame_count,
              vk::ImageLayout src_layout = vk::ImageLayout::eShaderReadOnlyOptimal,
              float strength = 1.0f, float curvature = 0.5f,
              std::array<float, 4> uv_rect = {0.0f, 0.0f, 1.0f, 1.0f},
              bool preserve_alpha = false);

private:
    struct CustomPass;
    struct CustomChain;

    vk::Pipeline BuiltinPipeline(u32 index);
    bool LoadCustomChain(std::string_view path);
    bool DrawCustom(vk::ImageView source, vk::Framebuffer target, u32 src_w, u32 src_h,
                    u32 dst_w, u32 dst_h, u32 frame_count, vk::ImageLayout src_layout);

    static constexpr std::size_t kBuiltinCount = 8; // 0 = CC-only, 1..6 + 7 (CrtGeom) curated shaders

    const Instance& instance;
    Scheduler& scheduler;
    DescriptorUpdateQueue& update_queue;

    std::unique_ptr<DescriptorHeap> heap;
    vk::UniquePipelineLayout layout;
    vk::UniqueRenderPass render_pass;
    vk::UniqueSampler linear_sampler;
    vk::UniqueSampler nearest_sampler;
    vk::UniqueShaderModule builtin_vert;
    std::array<vk::UniqueShaderModule, kBuiltinCount> builtin_frags;
    std::array<vk::UniquePipeline, kBuiltinCount> builtin_pipelines;
    std::array<bool, kBuiltinCount> builtin_failed{};

    // RetroArch .slang / .slangp runtime chain
    std::string loaded_custom_path;
    bool custom_failed = false;
    std::unique_ptr<CustomChain> custom_chain;
};

} // namespace Vulkan
