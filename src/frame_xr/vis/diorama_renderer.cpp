// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_xr/vis/diorama_renderer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <fmt/format.h>
#include "common/logging/log.h"
#include "common/mmpx.h"
#include "common/settings.h"
#include "frame_xr/vis/diorama_draw.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"

namespace FrameXr::Vis {
namespace {

uint32_t FindMemoryType(vk::PhysicalDevice phys, uint32_t bits, vk::MemoryPropertyFlags flags) {
    const auto props = phys.getMemoryProperties();
    for (uint32_t i = 0; i < props.memoryTypeCount; ++i) {
        if ((bits & (1u << i)) != 0 && (props.memoryTypes[i].propertyFlags & flags) == flags) {
            return i;
        }
    }
    return UINT32_MAX;
}

} // namespace

std::vector<ExtrudedWallVertex> BuildExtrudedWallVertices(
    const Common::Diorama::OwnedLayer& layer, uint32_t width, uint32_t height,
    float screen_width_m, float screen_height_m, float curve_radius, float z_front,
    float thickness_m, uint32_t array_layer, std::size_t max_quads) {
    std::vector<ExtrudedWallVertex> verts;
    if (width == 0 || height == 0 || thickness_m <= 0.0f ||
        layer.pixels.size() < static_cast<std::size_t>(width) * height) {
        return verts;
    }

    const auto is_opaque = [&](int x, int y) -> bool {
        if (x < 0 || y < 0 || x >= static_cast<int>(width) || y >= static_cast<int>(height)) {
            return false;
        }
        const uint32_t px =
            layer.pixels[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)];
        return (px >> 24) >= 16u;
    };

    const float z_back = z_front - thickness_m;
    const float inv_w = 1.0f / static_cast<float>(width);
    const float inv_h = 1.0f / static_cast<float>(height);
    const float flayer = static_cast<float>(array_layer);
    const float half_w = screen_width_m * 0.5f;
    const float half_h = screen_height_m * 0.5f;
    const bool curved = curve_radius > 0.0f;
    const float r_front = curved ? std::max(0.05f, curve_radius - z_front) : 0.0f;
    const float r_back = curved ? std::max(0.05f, curve_radius - z_back) : 0.0f;

    // Precompute per-column X/Z for front and back planes (<= width+1 trig calls vs ~98k/frame).
    struct ColXZ {
        float fx, fz, bx, bz;
    };
    std::vector<ColXZ> cols(static_cast<std::size_t>(width) + 1);
    for (uint32_t x = 0; x <= width; ++x) {
        const float u = static_cast<float>(x) * inv_w * 2.0f - 1.0f;
        if (!curved) {
            const float px = u * half_w;
            cols[x] = {px, z_front, px, z_back};
        } else {
            const float phi = u * half_w / curve_radius;
            const float s = std::sin(phi);
            const float c = std::cos(phi);
            cols[x] = {r_front * s, curve_radius - r_front * c, r_back * s,
                       curve_radius - r_back * c};
        }
    }

    std::size_t quads = 0;
    const auto emit_wall = [&](uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1, float sample_u,
                               float sample_v, float shade) {
        if (quads >= max_quads) {
            return;
        }
        const float py0 = ((1.0f - static_cast<float>(y0) * inv_h) * 2.0f - 1.0f) * half_h;
        const float py1 = ((1.0f - static_cast<float>(y1) * inv_h) * 2.0f - 1.0f) * half_h;
        const ColXZ& c0 = cols[x0];
        const ColXZ& c1 = cols[x1];

        const ExtrudedWallVertex vf0{c0.fx, py0, c0.fz, sample_u, sample_v, flayer, shade};
        const ExtrudedWallVertex vf1{c1.fx, py1, c1.fz, sample_u, sample_v, flayer, shade};
        const ExtrudedWallVertex vb0{c0.bx, py0, c0.bz, sample_u, sample_v, flayer, shade * 0.72f};
        const ExtrudedWallVertex vb1{c1.bx, py1, c1.bz, sample_u, sample_v, flayer, shade * 0.72f};
        verts.push_back(vf0);
        verts.push_back(vb0);
        verts.push_back(vb1);
        verts.push_back(vf0);
        verts.push_back(vb1);
        verts.push_back(vf1);
        ++quads;
    };

    for (uint32_t y = 0; y < height && quads < max_quads; ++y) {
        const float sample_v = (static_cast<float>(y) + 0.5f) * inv_h;
        for (uint32_t x = 0; x < width && quads < max_quads; ++x) {
            if (!is_opaque(static_cast<int>(x), static_cast<int>(y))) {
                continue;
            }
            const float sample_u = (static_cast<float>(x) + 0.5f) * inv_w;
            const int ix = static_cast<int>(x);
            const int iy = static_cast<int>(y);

            if (!is_opaque(ix - 1, iy)) {
                emit_wall(x, y, x, y + 1, sample_u, sample_v, 0.82f);
            }
            if (!is_opaque(ix + 1, iy)) {
                emit_wall(x + 1, y + 1, x + 1, y, sample_u, sample_v, 0.88f);
            }
            if (!is_opaque(ix, iy - 1)) {
                emit_wall(x + 1, y, x, y, sample_u, sample_v, 0.94f);
            }
            if (!is_opaque(ix, iy + 1)) {
                emit_wall(x, y + 1, x + 1, y + 1, sample_u, sample_v, 0.76f);
            }
        }
    }
    return verts;
}

struct DioramaRenderer::Impl {
    vk::Device device{};
    vk::PhysicalDevice phys{};
    vk::RenderPass render_pass{};
    vk::SampleCountFlagBits samples = vk::SampleCountFlagBits::e1;

    vk::Sampler sampler{};
    vk::Sampler nearest_sampler{}; ///< crisp pixel-art sampling for GB Diorama layers (no alpha-bleed halos)
    std::vector<uint32_t> scaled; ///< the HUD after MMPX 2x (UploadHud)
    vk::DescriptorSetLayout set_layout{};
    vk::DescriptorPool desc_pool{};
    vk::DescriptorSet desc_set{};
    vk::PipelineLayout pipeline_layout{};
    vk::Pipeline pipeline{};
    vk::Pipeline wall_pipeline{}; ///< solid extruded silhouette side-wall pipeline

    /// Reusable host-visible vertex buffer for VolumeMode::Extruded side walls.
    static constexpr std::size_t kMaxWallQuads = 24576;
    static constexpr std::size_t kMaxWallVerts = kMaxWallQuads * 6;
    vk::Buffer wall_vb{};
    vk::DeviceMemory wall_vb_mem{};
    void* wall_vb_mapped = nullptr;
    struct WallCacheKey {
        uint64_t serial = 0;
        float width = 0.0f;
        float height = 0.0f;
        float curve = 0.0f;
        float dist = 0.0f;
        float span = 0.0f;
        float thickness = 0.0f;
        bool invert = false;
        bool see_through = false;
        std::array<float, Common::Diorama::kMaxLayers> layer_depth_bias{};
        bool operator==(const WallCacheKey&) const = default;
    };
    WallCacheKey wall_key{};
    std::array<std::pair<uint32_t, uint32_t>, Common::Diorama::kMaxLayers> wall_ranges{};
    float uploaded_tex_scale = 1.0f;

    /// Persistent worker pool for parallel MMPX 2x layer upscaling (avoids per-frame pthread_create).
    struct MmpxPool {
        struct Task {
            const uint32_t* src = nullptr;
            uint8_t* dst = nullptr;
            uint32_t w = 0;
            uint32_t h = 0;
            std::size_t bytes = 0;
        };
        static constexpr std::size_t kWorkers = 3;
        std::array<std::thread, kWorkers> workers;
        std::array<std::vector<uint32_t>, Common::Diorama::kMaxLayers> scratch;
        std::array<Task, Common::Diorama::kMaxLayers> tasks{};
        uint32_t next_task = 0;
        uint32_t task_count = 0;
        uint32_t remaining = 0;
        uint64_t generation = 0;
        bool stop = false;
        bool started = false;
        std::mutex mtx;
        std::condition_variable cv_work;
        std::condition_variable cv_done;

        ~MmpxPool() {
            Shutdown();
        }
        void EnsureStarted() {
            if (started) {
                return;
            }
            started = true;
            for (std::size_t t = 0; t < kWorkers; ++t) {
                workers[t] = std::thread([this] { WorkerLoop(); });
            }
        }
        void Shutdown() {
            if (!started) {
                return;
            }
            {
                std::lock_guard lock(mtx);
                stop = true;
            }
            cv_work.notify_all();
            for (auto& w : workers) {
                if (w.joinable()) {
                    w.join();
                }
            }
            started = false;
            stop = false;
        }
        void Run(uint32_t count) {
            if (count == 0) {
                return;
            }
            if (count == 1) {
                RunTask(0);
                return;
            }
            EnsureStarted();
            {
                std::lock_guard lock(mtx);
                task_count = count;
                next_task = 0;
                remaining = count;
                ++generation;
            }
            cv_work.notify_all();
            // Help run tasks on the calling thread too while workers run in parallel.
            DrainTasks();
            std::unique_lock lock(mtx);
            cv_done.wait(lock, [this] { return remaining == 0; });
        }

    private:
        void RunTask(uint32_t idx) {
            const Task& t = tasks[idx];
            auto& buf = scratch[idx];
            Common::Mmpx2x(t.src, t.w, t.h, buf);
            std::memcpy(t.dst, buf.data(), t.bytes);
        }
        void DrainTasks() {
            while (true) {
                uint32_t idx = 0;
                {
                    // Under the lock: a worker still here from the last Run never mixes the two.
                    std::lock_guard lock(mtx);
                    if (next_task >= task_count) {
                        return;
                    }
                    idx = next_task++;
                }
                RunTask(idx);
                std::lock_guard lock(mtx);
                if (--remaining == 0) {
                    cv_done.notify_one();
                }
            }
        }
        void WorkerLoop() {
            uint64_t seen = 0;
            while (true) {
                {
                    std::unique_lock lock(mtx);
                    cv_work.wait(lock, [this, seen] { return stop || generation != seen; });
                    if (stop) {
                        return;
                    }
                    seen = generation;
                }
                DrainTasks();
            }
        }
    };
    MmpxPool mmpx_pool;

    vk::Image array_image{};
    vk::DeviceMemory array_memory{};
    vk::ImageView array_view{};
    uint32_t tex_w = 0;
    uint32_t tex_h = 0;

    vk::Buffer staging_buf{};
    vk::DeviceMemory staging_mem{};
    void* staging_mapped = nullptr;
    vk::DeviceSize staging_size = 0;

    uint64_t uploaded_serial = 0;
    bool ready = false;

    /// Why the last Upload stopped ("": it did not) and the HUD's, each said once per change.
    SayOnChange<std::string> upload_said;
    SayOnChange<std::string> hud_said;
    bool UploadStopped(const std::string& why) {
        if (upload_said.Take(why)) {
            LOG_ERROR(Frontend, "DioramaRenderer: the layers are not uploaded: {}", why);
        }
        return false;
    }

    /// The HUD over the picture at its own size (OwnedStack::hud): one layer, its own set.
    vk::DescriptorSet hud_set{};
    vk::Image hud_image{};
    vk::DeviceMemory hud_memory{};
    vk::ImageView hud_view{};
    vk::Buffer hud_staging{};
    vk::DeviceMemory hud_staging_mem{};
    void* hud_mapped = nullptr;
    uint32_t hud_w = 0;
    uint32_t hud_h = 0;
    bool hud_valid = false; ///< the last stack's HUD is in hud_image

    void DestroyHud() {
        if (!device) {
            return;
        }
        if (hud_view) {
            device.destroyImageView(hud_view);
            hud_view = nullptr;
        }
        if (hud_image) {
            device.destroyImage(hud_image);
            hud_image = nullptr;
        }
        if (hud_memory) {
            device.freeMemory(hud_memory);
            hud_memory = nullptr;
        }
        if (hud_mapped && hud_staging_mem) {
            device.unmapMemory(hud_staging_mem);
            hud_mapped = nullptr;
        }
        if (hud_staging) {
            device.destroyBuffer(hud_staging);
            hud_staging = nullptr;
        }
        if (hud_staging_mem) {
            device.freeMemory(hud_staging_mem);
            hud_staging_mem = nullptr;
        }
        hud_w = hud_h = 0;
        hud_valid = false;
    }

    /// Throws where it cannot be made (as EnsureTexture).
    void EnsureHud(uint32_t w, uint32_t h) {
        if (w == hud_w && h == hud_h && hud_image && hud_view && hud_staging) {
            return;
        }
        DestroyHud();
        hud_image = device.createImage({
            .imageType = vk::ImageType::e2D,
            .format = vk::Format::eR8G8B8A8Srgb,
            .extent = {w, h, 1},
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = vk::SampleCountFlagBits::e1,
            .tiling = vk::ImageTiling::eOptimal,
            .usage = vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled,
            .sharingMode = vk::SharingMode::eExclusive,
            .initialLayout = vk::ImageLayout::eUndefined,
        });
        const auto req = device.getImageMemoryRequirements(hud_image);
        const uint32_t mem_type =
            FindMemoryType(phys, req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal);
        if (mem_type == UINT32_MAX) {
            throw std::runtime_error("no device-local memory type for its image");
        }
        hud_memory = device.allocateMemory({.allocationSize = req.size, .memoryTypeIndex = mem_type});
        device.bindImageMemory(hud_image, hud_memory, 0);
        hud_view = device.createImageView({
            .image = hud_image,
            .viewType = vk::ImageViewType::e2DArray, // the shader's sampler2DArray, one layer
            .format = vk::Format::eR8G8B8A8Srgb,
            .subresourceRange = {.aspectMask = vk::ImageAspectFlagBits::eColor,
                                 .baseMipLevel = 0,
                                 .levelCount = 1,
                                 .baseArrayLayer = 0,
                                 .layerCount = 1},
        });
        const vk::DeviceSize bytes = static_cast<vk::DeviceSize>(w) * h * sizeof(uint32_t);
        hud_staging = device.createBuffer({
            .size = bytes,
            .usage = vk::BufferUsageFlagBits::eTransferSrc,
            .sharingMode = vk::SharingMode::eExclusive,
        });
        const auto sreq = device.getBufferMemoryRequirements(hud_staging);
        const uint32_t smem_type = FindMemoryType(
            phys, sreq.memoryTypeBits,
            vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
        if (smem_type == UINT32_MAX) {
            throw std::runtime_error("no host-visible memory type for its staging buffer");
        }
        hud_staging_mem =
            device.allocateMemory({.allocationSize = sreq.size, .memoryTypeIndex = smem_type});
        device.bindBufferMemory(hud_staging, hud_staging_mem, 0);
        hud_mapped = device.mapMemory(hud_staging_mem, 0, bytes);
        const vk::DescriptorImageInfo img_desc{
            .sampler = sampler,
            .imageView = hud_view,
            .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
        };
        device.updateDescriptorSets(vk::WriteDescriptorSet{
                                        .dstSet = hud_set,
                                        .dstBinding = 0,
                                        .descriptorCount = 1,
                                        .descriptorType = vk::DescriptorType::eCombinedImageSampler,
                                        .pImageInfo = &img_desc,
                                    },
                                    {});
        hud_w = w;
        hud_h = h;
    }

    void DestroyTexture() {
        if (!device) {
            return;
        }
        if (array_view) {
            device.destroyImageView(array_view);
            array_view = nullptr;
        }
        if (array_image) {
            device.destroyImage(array_image);
            array_image = nullptr;
        }
        if (array_memory) {
            device.freeMemory(array_memory);
            array_memory = nullptr;
        }
        if (staging_mapped && staging_mem) {
            device.unmapMemory(staging_mem);
            staging_mapped = nullptr;
        }
        if (staging_buf) {
            device.destroyBuffer(staging_buf);
            staging_buf = nullptr;
        }
        if (staging_mem) {
            device.freeMemory(staging_mem);
            staging_mem = nullptr;
        }
        staging_size = 0;
        tex_w = 0;
        tex_h = 0;
        uploaded_serial = 0;
    }

    /// Throws where it cannot be made (`w` and `h` are a valid stack's, never 0).
    void EnsureTexture(uint32_t w, uint32_t h) {
        if (w == tex_w && h == tex_h && array_image && array_view && staging_buf) {
            return;
        }
        DestroyTexture();

        const vk::ImageCreateInfo img_info{
            .imageType = vk::ImageType::e2D,
            .format = vk::Format::eR8G8B8A8Srgb, // sRGB pixels into the sRGB eye images (was washed out)
            .extent = {w, h, 1},
            .mipLevels = 1,
            .arrayLayers = static_cast<uint32_t>(Common::Diorama::kMaxLayers),
            .samples = vk::SampleCountFlagBits::e1,
            .tiling = vk::ImageTiling::eOptimal,
            .usage = vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled,
            .sharingMode = vk::SharingMode::eExclusive,
            .initialLayout = vk::ImageLayout::eUndefined,
        };
        array_image = device.createImage(img_info);
        const auto req = device.getImageMemoryRequirements(array_image);
        const uint32_t mem_type =
            FindMemoryType(phys, req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal);
        if (mem_type == UINT32_MAX) {
            throw std::runtime_error("no device-local memory type for their image");
        }
        array_memory = device.allocateMemory({.allocationSize = req.size, .memoryTypeIndex = mem_type});
        device.bindImageMemory(array_image, array_memory, 0);

        array_view = device.createImageView({
            .image = array_image,
            .viewType = vk::ImageViewType::e2DArray,
            .format = vk::Format::eR8G8B8A8Srgb, // sRGB pixels into the sRGB eye images (was washed out)
            .subresourceRange =
                {
                    .aspectMask = vk::ImageAspectFlagBits::eColor,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = static_cast<uint32_t>(Common::Diorama::kMaxLayers),
                },
        });

        const vk::DeviceSize bytes = static_cast<vk::DeviceSize>(w) * h * sizeof(uint32_t) *
                                     Common::Diorama::kMaxLayers;
        staging_buf = device.createBuffer({
            .size = bytes,
            .usage = vk::BufferUsageFlagBits::eTransferSrc,
            .sharingMode = vk::SharingMode::eExclusive,
        });
        const auto sreq = device.getBufferMemoryRequirements(staging_buf);
        const uint32_t smem_type = FindMemoryType(
            phys, sreq.memoryTypeBits,
            vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
        if (smem_type == UINT32_MAX) {
            throw std::runtime_error("no host-visible memory type for their staging buffer");
        }
        staging_mem =
            device.allocateMemory({.allocationSize = sreq.size, .memoryTypeIndex = smem_type});
        device.bindBufferMemory(staging_buf, staging_mem, 0);
        staging_mapped = device.mapMemory(staging_mem, 0, bytes);
        staging_size = bytes;

        const vk::DescriptorImageInfo img_desc{
            .sampler = nearest_sampler,
            .imageView = array_view,
            .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
        };
        const vk::WriteDescriptorSet write{
            .dstSet = desc_set,
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = vk::DescriptorType::eCombinedImageSampler,
            .pImageInfo = &img_desc,
        };
        device.updateDescriptorSets(write, {});

        tex_w = w;
        tex_h = h;
        uploaded_serial = 0;
    }
};

DioramaRenderer::DioramaRenderer() : impl(std::make_unique<Impl>()) {}

DioramaRenderer::~DioramaRenderer() {
    Destroy();
}

bool DioramaRenderer::Init(vk::Device device, vk::PhysicalDevice phys, vk::RenderPass render_pass,
                           vk::SampleCountFlagBits samples) {
    Destroy();
    impl->device = device;
    impl->phys = phys;
    impl->render_pass = render_pass;
    impl->samples = samples;

    try {
        impl->sampler = device.createSampler({
            .magFilter = vk::Filter::eLinear,
            .minFilter = vk::Filter::eLinear,
            .mipmapMode = vk::SamplerMipmapMode::eNearest,
            .addressModeU = vk::SamplerAddressMode::eClampToEdge,
            .addressModeV = vk::SamplerAddressMode::eClampToEdge,
            .addressModeW = vk::SamplerAddressMode::eClampToEdge,
        });
        impl->nearest_sampler = device.createSampler({
            .magFilter = vk::Filter::eNearest,
            .minFilter = vk::Filter::eNearest,
            .mipmapMode = vk::SamplerMipmapMode::eNearest,
            .addressModeU = vk::SamplerAddressMode::eClampToEdge,
            .addressModeV = vk::SamplerAddressMode::eClampToEdge,
            .addressModeW = vk::SamplerAddressMode::eClampToEdge,
        });

        const vk::DescriptorSetLayoutBinding binding{
            .binding = 0,
            .descriptorType = vk::DescriptorType::eCombinedImageSampler,
            .descriptorCount = 1,
            .stageFlags = vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
        };
        impl->set_layout = device.createDescriptorSetLayout({
            .bindingCount = 1,
            .pBindings = &binding,
        });

        const vk::DescriptorPoolSize pool_size{
            .type = vk::DescriptorType::eCombinedImageSampler,
            .descriptorCount = 2, // the layers, the HUD
        };
        impl->desc_pool = device.createDescriptorPool({
            .maxSets = 2,
            .poolSizeCount = 1,
            .pPoolSizes = &pool_size,
        });
        const std::array<vk::DescriptorSetLayout, 2> set_layouts{impl->set_layout, impl->set_layout};
        const auto sets = device.allocateDescriptorSets({
            .descriptorPool = impl->desc_pool,
            .descriptorSetCount = 2,
            .pSetLayouts = set_layouts.data(),
        });
        impl->desc_set = sets[0];
        impl->hud_set = sets[1];

        const vk::PushConstantRange pc_range{
            .stageFlags = vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
            .offset = 0,
            .size = sizeof(DioramaPushConstants),
        };
        impl->pipeline_layout = device.createPipelineLayout({
            .setLayoutCount = 1,
            .pSetLayouts = &impl->set_layout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &pc_range,
        });

        const vk::ShaderModule vert =
            Vulkan::Compile(Shaders::kDioramaVert, vk::ShaderStageFlagBits::eVertex, device);
        const vk::ShaderModule wall_vert =
            Vulkan::Compile(Shaders::kExtrudedWallVert, vk::ShaderStageFlagBits::eVertex, device);
        const vk::ShaderModule frag =
            Vulkan::Compile(Shaders::kDioramaFrag, vk::ShaderStageFlagBits::eFragment, device);
        if (!vert || !wall_vert || !frag) {
            if (vert) {
                device.destroyShaderModule(vert);
            }
            if (wall_vert) {
                device.destroyShaderModule(wall_vert);
            }
            if (frag) {
                device.destroyShaderModule(frag);
            }
            LOG_ERROR(Frontend, "DioramaRenderer: Init failed: the shaders did not compile");
            Destroy();
            return false;
        }

        const std::array<vk::PipelineShaderStageCreateInfo, 2> stages{{
            {.stage = vk::ShaderStageFlagBits::eVertex, .module = vert, .pName = "main"},
            {.stage = vk::ShaderStageFlagBits::eFragment, .module = frag, .pName = "main"},
        }};
        const vk::PipelineVertexInputStateCreateInfo vi{};
        const vk::PipelineInputAssemblyStateCreateInfo ia{
            .topology = vk::PrimitiveTopology::eTriangleList,
        };
        const vk::PipelineViewportStateCreateInfo vp{.viewportCount = 1, .scissorCount = 1};
        const vk::PipelineRasterizationStateCreateInfo rs{
            .polygonMode = vk::PolygonMode::eFill,
            .cullMode = vk::CullModeFlagBits::eNone,
            .frontFace = vk::FrontFace::eCounterClockwise,
            .lineWidth = 1.0f,
        };
        const vk::PipelineMultisampleStateCreateInfo ms{
            .rasterizationSamples = samples,
        };
        const vk::PipelineDepthStencilStateCreateInfo ds{
            .depthTestEnable = VK_TRUE,
            .depthWriteEnable = VK_TRUE,
            .depthCompareOp = vk::CompareOp::eLessOrEqual,
        };
        const vk::PipelineColorBlendAttachmentState blend_att{
            .blendEnable = VK_TRUE,
            .srcColorBlendFactor = vk::BlendFactor::eOne,
            .dstColorBlendFactor = vk::BlendFactor::eOneMinusSrcAlpha,
            .colorBlendOp = vk::BlendOp::eAdd,
            .srcAlphaBlendFactor = vk::BlendFactor::eOne,
            .dstAlphaBlendFactor = vk::BlendFactor::eOneMinusSrcAlpha,
            .alphaBlendOp = vk::BlendOp::eAdd,
            .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                              vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA,
        };
        const vk::PipelineColorBlendStateCreateInfo cb{
            .attachmentCount = 1,
            .pAttachments = &blend_att,
        };
        const std::array<vk::DynamicState, 2> dyn_states{
            vk::DynamicState::eViewport, vk::DynamicState::eScissor};
        const vk::PipelineDynamicStateCreateInfo dyn{
            .dynamicStateCount = static_cast<uint32_t>(dyn_states.size()),
            .pDynamicStates = dyn_states.data(),
        };

        auto res = device.createGraphicsPipeline(
            nullptr,
            {
                .stageCount = static_cast<uint32_t>(stages.size()),
                .pStages = stages.data(),
                .pVertexInputState = &vi,
                .pInputAssemblyState = &ia,
                .pViewportState = &vp,
                .pRasterizationState = &rs,
                .pMultisampleState = &ms,
                .pDepthStencilState = &ds,
                .pColorBlendState = &cb,
                .pDynamicState = &dyn,
                .layout = impl->pipeline_layout,
                .renderPass = render_pass,
                .subpass = 0,
            });
        const std::array<vk::PipelineShaderStageCreateInfo, 2> wall_stages{{
            {.stage = vk::ShaderStageFlagBits::eVertex, .module = wall_vert, .pName = "main"},
            {.stage = vk::ShaderStageFlagBits::eFragment, .module = frag, .pName = "main"},
        }};
        const vk::VertexInputBindingDescription wall_binding{
            .binding = 0,
            .stride = sizeof(ExtrudedWallVertex),
            .inputRate = vk::VertexInputRate::eVertex,
        };
        const std::array<vk::VertexInputAttributeDescription, 3> wall_attrs{{
            {.location = 0,
             .binding = 0,
             .format = vk::Format::eR32G32B32Sfloat,
             .offset = offsetof(ExtrudedWallVertex, x)},
            {.location = 1,
             .binding = 0,
             .format = vk::Format::eR32G32Sfloat,
             .offset = offsetof(ExtrudedWallVertex, u)},
            {.location = 2,
             .binding = 0,
             .format = vk::Format::eR32G32Sfloat,
             .offset = offsetof(ExtrudedWallVertex, layer)},
        }};
        const vk::PipelineVertexInputStateCreateInfo wall_vi{
            .vertexBindingDescriptionCount = 1,
            .pVertexBindingDescriptions = &wall_binding,
            .vertexAttributeDescriptionCount = static_cast<uint32_t>(wall_attrs.size()),
            .pVertexAttributeDescriptions = wall_attrs.data(),
        };
        auto wall_res = device.createGraphicsPipeline(
            nullptr,
            {
                .stageCount = static_cast<uint32_t>(wall_stages.size()),
                .pStages = wall_stages.data(),
                .pVertexInputState = &wall_vi,
                .pInputAssemblyState = &ia,
                .pViewportState = &vp,
                .pRasterizationState = &rs,
                .pMultisampleState = &ms,
                .pDepthStencilState = &ds,
                .pColorBlendState = &cb,
                .pDynamicState = &dyn,
                .layout = impl->pipeline_layout,
                .renderPass = render_pass,
                .subpass = 0,
            });
        device.destroyShaderModule(vert);
        device.destroyShaderModule(wall_vert);
        device.destroyShaderModule(frag);
        if (res.result != vk::Result::eSuccess || wall_res.result != vk::Result::eSuccess) {
            if (res.result == vk::Result::eSuccess) {
                device.destroyPipeline(res.value);
            }
            if (wall_res.result == vk::Result::eSuccess) {
                device.destroyPipeline(wall_res.value);
            }
            LOG_ERROR(Frontend, "DioramaRenderer: Init failed: the pipelines: {}, walls {}",
                      vk::to_string(res.result), vk::to_string(wall_res.result));
            Destroy();
            return false;
        }
        impl->pipeline = res.value;
        impl->wall_pipeline = wall_res.value;

        const vk::DeviceSize wall_bytes =
            static_cast<vk::DeviceSize>(Impl::kMaxWallVerts) * sizeof(ExtrudedWallVertex);
        impl->wall_vb = device.createBuffer({
            .size = wall_bytes,
            .usage = vk::BufferUsageFlagBits::eVertexBuffer,
            .sharingMode = vk::SharingMode::eExclusive,
        });
        const auto wreq = device.getBufferMemoryRequirements(impl->wall_vb);
        const uint32_t wmem_type = FindMemoryType(
            phys, wreq.memoryTypeBits,
            vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
        if (wmem_type == UINT32_MAX) {
            LOG_ERROR(Frontend, "DioramaRenderer: Init failed: no host-visible memory type for "
                                "the walls");
            Destroy();
            return false;
        }
        impl->wall_vb_mem =
            device.allocateMemory({.allocationSize = wreq.size, .memoryTypeIndex = wmem_type});
        device.bindBufferMemory(impl->wall_vb, impl->wall_vb_mem, 0);
        impl->wall_vb_mapped = device.mapMemory(impl->wall_vb_mem, 0, wall_bytes);
        impl->ready = true;
        return true;
    } catch (const std::exception& e) {
        LOG_ERROR(Frontend, "DioramaRenderer: Init failed: {}", e.what());
        Destroy();
        return false;
    }
}

void DioramaRenderer::Destroy() {
    if (!impl || !impl->device) {
        return;
    }
    impl->DestroyTexture();
    impl->DestroyHud();
    auto& d = impl->device;
    if (impl->wall_vb_mapped && impl->wall_vb_mem) {
        d.unmapMemory(impl->wall_vb_mem);
        impl->wall_vb_mapped = nullptr;
    }
    if (impl->wall_vb) {
        d.destroyBuffer(impl->wall_vb);
        impl->wall_vb = nullptr;
    }
    if (impl->wall_vb_mem) {
        d.freeMemory(impl->wall_vb_mem);
        impl->wall_vb_mem = nullptr;
    }
    if (impl->wall_pipeline) {
        d.destroyPipeline(impl->wall_pipeline);
        impl->wall_pipeline = nullptr;
    }
    if (impl->pipeline) {
        d.destroyPipeline(impl->pipeline);
        impl->pipeline = nullptr;
    }
    if (impl->pipeline_layout) {
        d.destroyPipelineLayout(impl->pipeline_layout);
        impl->pipeline_layout = nullptr;
    }
    if (impl->desc_pool) {
        d.destroyDescriptorPool(impl->desc_pool);
        impl->desc_pool = nullptr;
        impl->desc_set = nullptr;
        impl->hud_set = nullptr;
    }
    if (impl->set_layout) {
        d.destroyDescriptorSetLayout(impl->set_layout);
        impl->set_layout = nullptr;
    }
    if (impl->nearest_sampler) {
        d.destroySampler(impl->nearest_sampler);
        impl->nearest_sampler = nullptr;
    }
    if (impl->sampler) {
        d.destroySampler(impl->sampler);
        impl->sampler = nullptr;
    }
    impl->mmpx_pool.Shutdown();
    impl->device = nullptr;
    impl->ready = false;
}

bool DioramaRenderer::Ready() const {
    return impl && impl->ready;
}

bool DioramaRenderer::Upload(vk::CommandBuffer cmd, const Common::Diorama::OwnedStack& stack) {
    if (!impl->ready || !stack.Valid()) {
        return impl->UploadStopped(impl->ready ? "the stack is empty" : "not ready");
    }
    // With a Texture Filter, each layer MMPX 2x (as the flat picture is drawn smoother); None: the
    // game's own pixels
    const bool upscale = Settings::RunningGraphics().texture_filter.GetValue() !=
                         Settings::TextureFilter::NoFilter;
    const uint32_t scale = upscale ? 2u : 1u;
    const uint32_t tex_w = stack.width * scale;
    const uint32_t tex_h = stack.height * scale;
    try {
        impl->EnsureTexture(tex_w, tex_h);
    } catch (const std::exception& e) { // vk::SystemError too (out of memory)
        impl->DestroyTexture();
        return impl->UploadStopped(fmt::format("{}x{}: {}", tex_w, tex_h, e.what()));
    }
    if (impl->upload_said.Take("")) {
        LOG_INFO(Frontend, "DioramaRenderer: the layers' image is ready, {}x{}", tex_w, tex_h);
    }
    if (impl->uploaded_serial == stack.serial) {
        return true;
    }

    const uint32_t layer_count =
        std::min<uint32_t>(stack.count, static_cast<uint32_t>(Common::Diorama::kMaxLayers));
    const std::size_t src_bytes =
        static_cast<std::size_t>(stack.width) * stack.height * sizeof(uint32_t);
    const std::size_t layer_bytes = static_cast<std::size_t>(tex_w) * tex_h * sizeof(uint32_t);
    auto* dst = static_cast<uint8_t*>(impl->staging_mapped);
    const auto t0 = std::chrono::steady_clock::now();
    uint32_t mmpx_tasks = 0;
    for (uint32_t i = 0; i < layer_count; ++i) {
        const auto& src = stack.layers[i].pixels;
        uint8_t* out = dst + static_cast<std::size_t>(i) * layer_bytes;
        const bool whole = src.size() * sizeof(uint32_t) >= src_bytes;
        const bool empty = whole && std::all_of(src.begin(), src.begin() + src_bytes / 4,
                                                [](uint32_t c) { return (c >> 24) == 0; });
        if (whole && upscale && !empty) {
            impl->mmpx_pool.tasks[mmpx_tasks++] = {src.data(), out, stack.width, stack.height,
                                                   layer_bytes};
        } else if (whole && !upscale) {
            std::memcpy(out, src.data(), layer_bytes);
        } else {
            std::memset(out, 0, layer_bytes);
        }
    }
    impl->mmpx_pool.Run(mmpx_tasks);
    impl->uploaded_tex_scale = static_cast<float>(scale);
    if (upscale) {
        static uint32_t logged = 0;
        if (logged++ % 600 == 0) { // every ten seconds or so
            LOG_INFO(Render_Vulkan, "Diorama: MMPX 2x of {} layers took {} us", layer_count,
                     std::chrono::duration_cast<std::chrono::microseconds>(
                         std::chrono::steady_clock::now() - t0)
                         .count());
        }
    }

    const vk::ImageMemoryBarrier to_dst{
        .srcAccessMask = vk::AccessFlagBits::eShaderRead,
        .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
        .oldLayout = vk::ImageLayout::eUndefined,
        .newLayout = vk::ImageLayout::eTransferDstOptimal,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = impl->array_image,
        .subresourceRange =
            {
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = layer_count,
            },
    };
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eVertexShader |
                            vk::PipelineStageFlagBits::eFragmentShader,
                        vk::PipelineStageFlagBits::eTransfer, {}, {}, {}, to_dst);

    const vk::BufferImageCopy region{
        .bufferOffset = 0,
        .bufferRowLength = 0,
        .bufferImageHeight = 0,
        .imageSubresource =
            {
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .mipLevel = 0,
                .baseArrayLayer = 0,
                .layerCount = layer_count,
            },
        .imageOffset = {0, 0, 0},
        .imageExtent = {tex_w, tex_h, 1},
    };
    cmd.copyBufferToImage(impl->staging_buf, impl->array_image,
                          vk::ImageLayout::eTransferDstOptimal, region);

    const vk::ImageMemoryBarrier to_read{
        .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
        .dstAccessMask = vk::AccessFlagBits::eShaderRead,
        .oldLayout = vk::ImageLayout::eTransferDstOptimal,
        .newLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = impl->array_image,
        .subresourceRange =
            {
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = layer_count,
            },
    };
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                        vk::PipelineStageFlagBits::eVertexShader |
                            vk::PipelineStageFlagBits::eFragmentShader,
                        {}, {}, {}, to_read);

    UploadHud(cmd, stack, upscale);
    impl->uploaded_serial = stack.serial;
    return true;
}

void DioramaRenderer::UploadHud(vk::CommandBuffer cmd, const Common::Diorama::OwnedStack& stack,
                                bool upscale) {
    impl->hud_valid = false;
    const uint32_t scale = upscale ? 2u : 1u;
    const uint32_t hud_w = stack.hud_width * scale;
    const uint32_t hud_h = stack.hud_height * scale;
    if (stack.hud.empty()) {
        return;
    }
    try {
        impl->EnsureHud(hud_w, hud_h);
    } catch (const std::exception& e) {
        impl->DestroyHud();
        if (impl->hud_said.Take(e.what())) {
            LOG_ERROR(Frontend, "DioramaRenderer: the HUD is not drawn: {}", e.what());
        }
        return;
    }
    if (upscale) {
        Common::Mmpx2x(stack.hud.data(), stack.hud_width, stack.hud_height, impl->scaled);
        std::memcpy(impl->hud_mapped, impl->scaled.data(), impl->scaled.size() * sizeof(uint32_t));
    } else {
        std::memcpy(impl->hud_mapped, stack.hud.data(), stack.hud.size() * sizeof(uint32_t));
    }
    const vk::ImageSubresourceRange range{.aspectMask = vk::ImageAspectFlagBits::eColor,
                                          .baseMipLevel = 0,
                                          .levelCount = 1,
                                          .baseArrayLayer = 0,
                                          .layerCount = 1};
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eVertexShader |
                            vk::PipelineStageFlagBits::eFragmentShader,
                        vk::PipelineStageFlagBits::eTransfer, {}, {}, {},
                        vk::ImageMemoryBarrier{
                            .srcAccessMask = vk::AccessFlagBits::eShaderRead,
                            .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
                            .oldLayout = vk::ImageLayout::eUndefined,
                            .newLayout = vk::ImageLayout::eTransferDstOptimal,
                            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                            .image = impl->hud_image,
                            .subresourceRange = range,
                        });
    cmd.copyBufferToImage(impl->hud_staging, impl->hud_image, vk::ImageLayout::eTransferDstOptimal,
                          vk::BufferImageCopy{
                              .imageSubresource = {.aspectMask = vk::ImageAspectFlagBits::eColor,
                                                   .mipLevel = 0,
                                                   .baseArrayLayer = 0,
                                                   .layerCount = 1},
                              .imageExtent = {hud_w, hud_h, 1},
                          });
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                        vk::PipelineStageFlagBits::eVertexShader |
                            vk::PipelineStageFlagBits::eFragmentShader,
                        {}, {}, {},
                        vk::ImageMemoryBarrier{
                            .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
                            .dstAccessMask = vk::AccessFlagBits::eShaderRead,
                            .oldLayout = vk::ImageLayout::eTransferDstOptimal,
                            .newLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
                            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                            .image = impl->hud_image,
                            .subresourceRange = range,
                        });
    impl->hud_valid = true;
}

void DioramaRenderer::Record(vk::CommandBuffer cmd, const std::array<float, 16>& mvp,
                             float screen_width_m, float screen_height_m, float curve_radius,
                             float screen_distance_m, float ipd_m, int eye_index,
                             const Common::Diorama::OwnedStack& stack,
                             const Common::Diorama::Config& cfg) const {
    if (!impl->ready || !impl->array_view || !stack.Valid()) {
        return;
    }

    const float span_m =
        Common::Diorama::ComputeSpanMeters(cfg.depth_level, screen_width_m, screen_distance_m, ipd_m);
    const uint32_t layer_count =
        std::min<uint32_t>(stack.count, static_cast<uint32_t>(Common::Diorama::kMaxLayers));

    const bool is_extruded_mode = cfg.volume == Common::Diorama::VolumeMode::Extruded;
    const float extrude_thickness =
        std::clamp(std::max(cfg.slice_thickness_m, span_m * 0.08f), 0.012f, 0.045f);
    if (is_extruded_mode && impl->wall_vb_mapped) {
        const Impl::WallCacheKey key{stack.serial,    screen_width_m,    screen_height_m,
                                     curve_radius,    screen_distance_m, span_m,
                                     extrude_thickness, cfg.invert_depth, cfg.see_through_sky,
                                     cfg.layer_depth_bias};
        if (!(impl->wall_key == key)) {
            impl->wall_key = key;
            impl->wall_ranges.fill({0u, 0u});
            auto* dst = static_cast<ExtrudedWallVertex*>(impl->wall_vb_mapped);
            std::size_t cursor = 0;
            for (uint32_t i = 0; i < layer_count; ++i) {
                const auto& l = stack.layers[i];
                if (DioramaSkipLayer(l, cfg) || l.is_backdrop || l.is_hud) {
                    continue;
                }
                const std::size_t remaining_quads = (Impl::kMaxWallVerts - cursor) / 6;
                if (remaining_quads == 0) {
                    break;
                }
                const float z_off = Common::Diorama::LayerZOffsetMeters(l, cfg, span_m);
                const float window = DioramaWindowScale(z_off, screen_distance_m);
                const float layer_w = screen_width_m * (curve_radius > 0.0f ? 1.0f : window);
                const float layer_h = screen_height_m * window;
                const auto verts = BuildExtrudedWallVertices(
                    l, stack.width, stack.height, layer_w, layer_h, curve_radius, z_off,
                    extrude_thickness, i, remaining_quads);
                if (!verts.empty()) {
                    std::memcpy(dst + cursor, verts.data(),
                                verts.size() * sizeof(ExtrudedWallVertex));
                    impl->wall_ranges[i] = {static_cast<uint32_t>(cursor),
                                            static_cast<uint32_t>(verts.size())};
                    cursor += verts.size();
                }
            }
        }
    }

    cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, impl->pipeline);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, impl->pipeline_layout, 0,
                           impl->desc_set, {});

    for (uint32_t i = 0; i < layer_count; ++i) {
        const auto& l = stack.layers[i];
        if (DioramaSkipLayer(l, cfg)) {
            continue;
        }
        const float z_off = Common::Diorama::LayerZOffsetMeters(l, cfg, span_m);
        const bool is_relief =
            cfg.volume == Common::Diorama::VolumeMode::BasRelief && !l.is_backdrop && !l.is_hud;
        const bool is_extruded = is_extruded_mode && !l.is_backdrop && !l.is_hud;
        const bool high_detail = is_relief;
        const uint32_t cols = DioramaColumns(curve_radius, high_detail);
        const uint32_t rows = high_detail ? DioramaRows(cfg.volume) : 1u;
        const uint32_t instances = DioramaInstanceCount(l, cfg);

        // A window box: each layer scaled by its distance so, seen from the middle, every layer
        // fills the screen's frame exactly (back layers had shrunk inside it, their edges showing).
        // A curved screen's arc is already one angle at every layer; only its height scales.
        const float window = DioramaWindowScale(z_off, screen_distance_m);
        DioramaPushConstants pc{};
        pc.mvp = mvp;
        pc.shape = {screen_width_m * 0.5f * (curve_radius > 0.0f ? 1.0f : window),
                    screen_height_m * 0.5f * window, curve_radius,
                    static_cast<float>(cols | (rows << 16))};
        const float slice_dz =
            is_extruded
                ? extrude_thickness
                : (instances > 1
                       ? std::clamp(std::max(cfg.slice_thickness_m, span_m * 0.08f), 0.015f, 0.055f)
                       : 0.0f);
        pc.layer = {z_off, static_cast<float>(i), slice_dz, static_cast<float>(instances)};
        const float vol_mode = is_extruded ? 3.0f : (is_relief ? 2.0f : static_cast<float>(cfg.volume));
        const float relief_scaled = std::clamp(span_m * 0.025f, 0.004f, 0.012f);
        const float vol_relief = is_relief ? relief_scaled : 0.0f;
        pc.volume = {vol_mode, vol_relief, impl->uploaded_tex_scale, cfg.shader_strength};
        const uint32_t sh_bits = (!l.is_hud && cfg.shader_id <= 8u) ? cfg.shader_id : 0u;
        const uint32_t casters = DioramaShadowCasters(stack, layer_count, i, cfg);
        const uint32_t flags_packed =
            PackDioramaFlags(static_cast<uint32_t>(cfg.debug_tint), cfg.color_correction,
                             sh_bits, casters, casters != 0 ? cfg.shadow_mode : 0u);
        pc.flags = {static_cast<float>(flags_packed), static_cast<float>(eye_index),
                    l.depth_norm, 0.0f};

        // Draw extruded voxel silhouette side walls first so front/back caps close cleanly over them
        if (is_extruded && impl->wall_pipeline && impl->wall_ranges[i].second > 0) {
            const vk::DeviceSize vb_off = 0;
            cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, impl->wall_pipeline);
            cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, impl->pipeline_layout, 0,
                                   impl->desc_set, {});
            cmd.bindVertexBuffers(0, impl->wall_vb, vb_off);
            cmd.pushConstants(impl->pipeline_layout,
                              vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
                              0, sizeof(pc), &pc);
            cmd.draw(impl->wall_ranges[i].second, 1, impl->wall_ranges[i].first, 0);
            cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, impl->pipeline);
            cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, impl->pipeline_layout, 0,
                                   impl->desc_set, {});
        }

        cmd.pushConstants(impl->pipeline_layout,
                          vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0,
                          sizeof(pc), &pc);
        cmd.draw(cols * rows * 6u, instances, 0, 0);
    }

    // The HUD over the picture (PokeDaisy's), at its own size, in front at the screen
    if (impl->hud_valid) {
        const uint32_t cols = DioramaColumns(curve_radius, false);
        DioramaPushConstants pc{};
        pc.mvp = mvp;
        pc.shape = {screen_width_m * 0.5f, screen_height_m * 0.5f, curve_radius,
                    static_cast<float>(cols | (1u << 16))};
        pc.layer = {0.0f, 0.0f, 0.0f, 1.0f};
        pc.volume = {0.0f, 0.0f, impl->uploaded_tex_scale, 0.0f};
        pc.flags = {static_cast<float>(cfg.debug_tint), static_cast<float>(eye_index), 0.0f, 0.0f};
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, impl->pipeline_layout, 0,
                               impl->hud_set, {});
        cmd.pushConstants(impl->pipeline_layout,
                          vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0,
                          sizeof(pc), &pc);
        cmd.draw(cols * 6u, 1, 0, 0);
    }
}

} // namespace FrameXr::Vis
