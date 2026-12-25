// Copyright 2023-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#pragma once

#include <chrono> // AzaharFrame flash3

#include <bitset>
#include <mutex>
#include <unordered_set>

#include "video_core/rasterizer_interface.h"
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#include "video_core/renderer_vulkan/vk_resource_pool.h"
#include "video_core/renderer_vulkan/vk_shader_disk_cache.h"
#include "video_core/shader/generator/pica_fs_config.h"
#include "video_core/shader/generator/profile.h"
#include "video_core/shader/generator/shader_gen.h"

namespace Pica {
struct RegsInternal;
struct ShaderSetup;
} // namespace Pica

namespace Vulkan {

class Instance;
class Scheduler;
class RenderManager;
class DescriptorUpdateQueue;

enum class DescriptorHeapType : u32 {
    Buffer,
    Texture,
    Utility,
};

/**
 * Stores a collection of rasterizer pipelines used during rendering.
 */
class PipelineCache {
    static constexpr u32 NumRasterizerSets = 3;
    static constexpr u32 NumDescriptorHeaps = 3;
    static constexpr u32 NumDynamicOffsets = 3;

public:
    explicit PipelineCache(const Instance& instance, Scheduler& scheduler,
                           RenderManager& renderpass_cache, DescriptorUpdateQueue& update_queue);
    ~PipelineCache();

    /// Acquires and binds a free descriptor set from the appropriate heap.
    vk::DescriptorSet Acquire(DescriptorHeapType type) {
        const u32 index = static_cast<u32>(type);
        const auto descriptor_set = descriptor_heaps[index].Commit();
        bound_descriptor_sets[index] = descriptor_set;
        return descriptor_set;
    }

    /// Next-gen 3D: True 3D's right draw had its own set of this heap; the left's again.
    void RestoreBound(DescriptorHeapType type, vk::DescriptorSet set) {
        bound_descriptor_sets[static_cast<u32>(type)] = set;
    }

    /// Sets the dynamic offset for the uniform buffer at binding
    void UpdateRange(u8 binding, u32 offset) {
        offsets[binding] = offset;
    }

    /// AzaharVR: kiu sky's replay (vk_kiu_sky.cpp): a set of this heap left unbound, what is bound
    /// now, and a kept pipeline bound as it is (its own shaders) with these sets and offsets.
    vk::DescriptorSet CommitUnbound(DescriptorHeapType type) {
        return descriptor_heaps[static_cast<u32>(type)].Commit();
    }
    const std::array<vk::DescriptorSet, NumRasterizerSets>& BoundSets() const {
        return bound_descriptor_sets;
    }
    const std::array<u32, NumDynamicOffsets>& Offsets() const {
        return offsets;
    }
    /// Records every dynamic state, the pipeline and the sets; false (nothing recorded) if that
    /// pipeline was never made or is not built yet. The next BindPipeline binds all again.
    bool BindKept(const PipelineInfo& info,
                  const std::array<vk::DescriptorSet, NumRasterizerSets>& sets,
                  const std::array<u32, NumDynamicOffsets>& kept_offsets);

    /// Loads the driver pipeline cache and the disk shader cache
    void LoadCache(const std::atomic_bool& stop_loading = std::atomic_bool{false},
                   const VideoCore::DiskResourceLoadCallback& callback = {});

    /// Switches the driver pipeline cache and the shader disk cache to the specified title
    void SwitchCache(u64 title_id, const std::atomic_bool& stop_loading = std::atomic_bool{false},
                     const VideoCore::DiskResourceLoadCallback& callback = {});

    /// Returns true when the emulator crashed the last time it loaded the caches of the title
    bool LoadCacheCrashed(u64 title_id) const;

    /// Binds a pipeline using the provided information
    bool BindPipeline(PipelineInfo& info, bool wait_built = false);

    Pica::Shader::Generator::ExtraVSConfig CalcExtraConfig(
        const Pica::Shader::Generator::PicaVSConfig& config);

    /// Binds a PICA decompiled vertex shader
    bool UseProgrammableVertexShader(const Pica::RegsInternal& regs, Pica::ShaderSetup& setup,
                                     const VertexLayout& layout);

    /// Binds a passthrough vertex shader
    void UseTrivialVertexShader();

    /// Binds a PICA decompiled geometry shader
    bool UseFixedGeometryShader(const Pica::RegsInternal& regs);

    /// Binds a passthrough geometry shader
    void UseTrivialGeometryShader();

    /// Binds a fragment shader generated from PICA state
    void UseFragmentShader(const Pica::RegsInternal& regs, const Pica::Shader::UserConfig& user,
                           const Pica::Shader::FragmentSavings& savings);

    /// Queries which channels need min/max blend emulation in the fragment shader
    void QueryBlendEmulation(const Pica::RegsInternal& regs, bool& rgb_emulation,
                             bool& alpha_emulation) const;

    /// Gets the current program ID
    u64 GetProgramID() const {
        return current_program_id;
    }

    void SetProgramID(u64 program_id) {
        current_program_id = program_id;
    }

    void SetAccurateMul(bool _accurate_mul) {
        profile.enable_accurate_mul = _accurate_mul;
    }

    /// Stores the generated pipeline cache. Normally called on destruction and
    /// title switch, but also invoked by the Android frontend on pause/quit,
    /// where the process can be killed before destructors run. Thread-safe:
    /// vkGetPipelineCacheData is internally synchronized (the cache is created
    /// without VK_PIPELINE_CACHE_CREATE_EXTERNALLY_SYNCHRONIZED_BIT) and the
    /// file write is guarded by save_mutex.
    void SaveDriverPipelineDiskCache();

    /// AzaharFrame flash3: queues a save of the driver pipeline cache on the pipeline workers
    /// (off the emulation thread), skipped when it was saved less than kEarlySaveGap ago or has
    /// not grown since it was loaded or saved. `why` is a string literal, for the log.
    void QueueSaveDriverPipelineDiskCache(const char* why);

private:
    /// BindPipeline's commands for a pipeline found (AzaharVR: kiu sky's replay too).
    void RecordBind(GraphicsPipeline* pipeline, const PipelineInfo& info,
                    const std::array<vk::DescriptorSet, NumRasterizerSets>& sets,
                    const std::array<u32, NumDynamicOffsets>& bind_offsets);

    /// AzaharFrame flash3: the early save itself (a pipeline worker); `title`: only if the cache is
    /// still that title's (0: whichever it is).
    void SaveDriverPipelineDiskCacheIfGrown(const char* why, u64 title);
    /// AzaharFrame flash3: writes the data to the title's .bin through a temporary file and a
    /// rename, so a stop in the middle never leaves a cut file. Under save_mutex.
    bool WriteDriverPipelineDiskCache(const std::vector<u8>& data, u64 title);

    friend ShaderDiskCache;

    /// Loads the driver pipeline cache
    void LoadDriverPipelineDiskCache(const std::atomic_bool& stop_loading = std::atomic_bool{false},
                                     const VideoCore::DiskResourceLoadCallback& callback = {});

    /// Loads the shader disk cache
    void LoadDiskCache(const std::atomic_bool& stop_loading = std::atomic_bool{false},
                       const VideoCore::DiskResourceLoadCallback& callback = {});

    /// Switches the disk cache at runtime to use a different title ID
    void SwitchDiskCache(u64 title_id, const std::atomic_bool& stop_loading,
                         const VideoCore::DiskResourceLoadCallback& callback);

    /// Marks the cache of the title as being loaded. Returns true when the flag was created.
    bool SetCacheLoadFlag(u64 title_id);

    /// Clears the load flag of the title once the cached pipelines are built
    void QueueClearCacheLoadFlag(u64 title_id);

    /// Returns the path of the file that marks the caches of the title as being loaded
    std::string GetLoadFlagPath(u64 title_id) const;

    /// Builds the rasterizer pipeline layout
    void BuildLayout();

    /// Returns true when the disk data can be used by the current driver
    bool IsCacheValid(std::span<const u8> cache_data) const;

    /// Create pipeline cache directories. Returns true on success.
    bool EnsureDirectories() const;

    /// Returns the Vulkan shader directory
    std::string GetVulkanDir() const;

    /// Returns the pipeline cache storage dir
    std::string GetPipelineCacheDir() const;

    /// Returns the transferable shader dir
    std::string GetTransferableDir() const;

private:
    const Instance& instance;
    Scheduler& scheduler;
    RenderManager& renderpass_cache;
    DescriptorUpdateQueue& update_queue;

    Pica::Shader::Profile profile{};
    vk::UniquePipelineCache driver_pipeline_cache;
    vk::UniquePipelineLayout pipeline_layout;
    /// Serializes concurrent SaveDriverPipelineDiskCache calls (frontend
    /// pause/quit paths can race with each other and with title switch).
    /// AzaharFrame flash3: and guards driver_pipeline_cache's replacement (a title switch) against
    /// the early saves on the pipeline workers, with the fields below.
    std::mutex save_mutex;
    /// AzaharFrame flash3: the title whose .bin driver_pipeline_cache was loaded from (when
    /// driver_cache_titled), its size when loaded or last saved, and when an early save last
    /// wrote it.
    u64 driver_cache_title{0};
    bool driver_cache_titled{false};
    std::size_t driver_cache_saved_size{0};
    std::chrono::steady_clock::time_point last_early_save{};
    static constexpr std::chrono::seconds kEarlySaveGap{30};
    std::size_t num_worker_threads;
    Common::ThreadWorker pipeline_workers;
    Common::ThreadWorker shader_workers;
    PipelineInfo current_info{};
    GraphicsPipeline* current_pipeline{};
    std::array<DescriptorHeap, NumDescriptorHeaps> descriptor_heaps;
    std::array<vk::DescriptorSet, NumRasterizerSets> bound_descriptor_sets{};
    std::array<u32, NumDynamicOffsets> offsets{};

    std::array<u64, MAX_SHADER_STAGES> shader_hashes;
    std::array<Shader*, MAX_SHADER_STAGES> current_shaders;

    Shader trivial_vertex_shader;

    u64 current_program_id{0};
    std::vector<std::shared_ptr<ShaderDiskCache>> disk_caches;
    std::shared_ptr<ShaderDiskCache> curr_disk_cache{};

    std::unordered_set<u64> load_flag_titles;
};

} // namespace Vulkan
