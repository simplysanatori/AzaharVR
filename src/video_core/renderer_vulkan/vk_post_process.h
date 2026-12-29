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
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common/common_types.h"
#include "common/math_util.h"
#include "video_core/renderer_vulkan/vk_common.h"

VK_DEFINE_HANDLE(VmaAllocation)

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

enum class SuperResMode : u32 {
    Off = 0,
    AmdCas = 1,
    Sgsr1 = 2,
    Sgsr2 = 3,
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

/// The part of a shown surface as the passes take it (u0, v0, u1, v1): in a ScreenInfo's texcoords
/// left and right are v, top and bottom u (the 3DS's pictures lie on their side).
std::array<float, 4> PassUvRect(const Common::Rectangle<float>& texcoords);

/// The descriptor bindings a compiled shader reads (declared alone does not count), sorted.
std::vector<u32> UsedBindings(std::span<const u32> spv);

/// Computes the post-process output resolution for a screen of native size (`base_w` x `base_h`)
/// and current source texture size (`src_w` x `src_h`). Screen-space grid/CRT shaders render at
/// least 4x native (capped at 1600x1200, turned for a tall picture: the 3DS's are drawn on their
/// side) so subpixel grids and scanlines stay crisp.
std::pair<u32, u32> PostProcessOutputSize(u32 base_w, u32 base_h, u32 src_w, u32 src_h,
                                          PostShaderId shader);

/// Computes the integer VR output scale multiplier for a given internal resolution factor
/// (e.g. 1x->2x, 2x->4x, 3x->5x, 4x->6x, 5x->6x, 6x+->same) when Super Resolution is active.
u32 SuperResScale(u32 res_scale, SuperResMode mode);

/// Computes the Super Resolution output target size for (`src_w` x `src_h`) with native console
/// size (`base_w` x `base_h`). Upscales low internal resolutions (e.g. 2x -> 4x, 3x -> 5x) while
/// capping the target at 2400x1440 (orientation-independent) and never downscaling.
std::pair<u32, u32> SuperResOutputSize(u32 base_w, u32 base_h, u32 src_w, u32 src_h,
                                       SuperResMode mode);

/// Pure CPU helper returning the GLSL fragment source for a built-in shader or Super Resolution
/// pass (unit-tested with glslang).
std::string SuperResFragSource(SuperResMode mode);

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

    /// Draws Super Resolution (AMD FidelityFX CAS, Qualcomm SGSR 1.0, or Qualcomm SGSR 2
    /// temporal reconstruction), optionally combined with handheld Colour Correction. When
    /// `mode == SuperResMode::Sgsr2` and `target_image` is valid, maintains a per-slot
    /// high-resolution temporal history buffer (`history_slot` in 0..3). Leaves `target` in
    /// `eShaderReadOnlyOptimal`.
    bool DrawSuperRes(SuperResMode mode, ColorCorrectionMode cc, vk::ImageView source,
                      vk::Framebuffer target, u32 src_w, u32 src_h, u32 base_w, u32 base_h,
                      u32 dst_w, u32 dst_h,
                      vk::ImageLayout src_layout = vk::ImageLayout::eShaderReadOnlyOptimal,
                      float sharpness = 0.75f,
                      std::array<float, 4> uv_rect = {0.0f, 0.0f, 1.0f, 1.0f},
                      bool preserve_alpha = false, vk::Image target_image = VK_NULL_HANDLE,
                      u32 history_slot = 0);

private:
    struct CustomPass;
    struct CustomChain;
    struct Sgsr2History {
        vk::Image image{};
        VmaAllocation alloc{};
        vk::ImageView view{};
        u32 width = 0;
        u32 height = 0;
        bool valid = false;
    };

    vk::Pipeline BuiltinPipeline(u32 index);
    vk::Pipeline Sgsr2Pipeline();
    Sgsr2History& EnsureSgsr2History(u32 slot, u32 width, u32 height);
    void DestroySgsr2History();
    bool LoadCustomChain(std::string_view path);
    bool DrawCustom(vk::ImageView source, vk::Framebuffer target, u32 src_w, u32 src_h,
                    u32 dst_w, u32 dst_h, u32 frame_count, vk::ImageLayout src_layout);

    static constexpr std::size_t kBuiltinCount = 10; // 0 CC, 1..7 curated shaders, 8 AMD CAS, 9 SGSR 1.0
    static constexpr std::size_t kSgsr2Slots = 4;    // 0 left, 1 right, 2 bottom/sec L, 3 sec R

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

    // SGSR 2 temporal Super Resolution pipeline & per-eye ping-pong history buffers
    std::unique_ptr<DescriptorHeap> sgsr2_heap;
    vk::UniquePipelineLayout sgsr2_layout;
    vk::UniqueShaderModule sgsr2_frag;
    vk::UniquePipeline sgsr2_pipeline;
    bool sgsr2_failed = false;
    std::array<Sgsr2History, kSgsr2Slots> sgsr2_history{};

    // RetroArch .slang / .slangp runtime chain
    std::string loaded_custom_path;
    bool custom_failed = false;
    std::unique_ptr<CustomChain> custom_chain;
};

} // namespace Vulkan
