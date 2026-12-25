// Copyright 2023-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#include <span>
#include <boost/container/static_vector.hpp>
#include <fmt/ranges.h>

#include <atomic>  // AzaharFrame
#include <chrono>  // AzaharFrame
#include <cstdlib> // AzaharFrame
#include "common/assert.h"
#include "common/settings.h"
#include "common/stall_telemetry.h" // AzaharFrame
#include "core/frontend/emu_window.h"
#include "video_core/custom_textures/custom_format.h"
#include "video_core/renderer_vulkan/vk_foveation.h" // AzaharVR foveation
#include "common/frame_product.h" // AzaharVR foveation
#include "video_core/vr_gaze.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_platform.h"
#include "video_core/vulkan_hooks.h" // AzaharFrame

#include <vk_mem_alloc.h>

namespace Vulkan {

// AzaharFrame flushpass (vk_instance.h ShouldFlush): Mali, Qualcomm's driver and Turnip get one
// submit per major render pass; AZAHARFRAME_FLUSH_PASSES=0/1 overrides it.
void Instance::SetFlushPasses() {
    flush_passes = driver_id == vk::DriverIdKHR::eArmProprietary ||
                   driver_id == vk::DriverIdKHR::eQualcommProprietary ||
                   driver_id == vk::DriverIdKHR::eMesaTurnip;
    if (const char* v = std::getenv("AZAHARFRAME_FLUSH_PASSES"); v && *v) {
        flush_passes = v[0] != '0';
    }
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true)) {
        LOG_INFO(Render_Vulkan, "flushpass: commands go to the GPU {}",
                 flush_passes ? "after each major render pass" : "once per frame");
    }
}

namespace {

// AzaharFrame: vkAllocateMemory, timed. On the Frame (Turnip, msm) an allocation holds up every
// vkQueueSubmit on the device for as long as it takes (about 18 ms for 256 MiB, far more when
// the system is short of memory), so the XR thread's xrEndFrame and the emulator's submits under
// the queue lock wait for it. The longest one goes into the XR thread's per-second line.
PFN_vkAllocateMemory g_real_allocate_memory = nullptr;

VKAPI_ATTR VkResult VKAPI_CALL TimedAllocateMemory(VkDevice device,
                                                   const VkMemoryAllocateInfo* info,
                                                   const VkAllocationCallbacks* callbacks,
                                                   VkDeviceMemory* memory) {
    const auto start = std::chrono::steady_clock::now();
    const VkResult result = g_real_allocate_memory(device, info, callbacks, memory);
    const u64 us = static_cast<u64>(std::chrono::duration_cast<std::chrono::microseconds>(
                                        std::chrono::steady_clock::now() - start)
                                        .count());
    auto& telemetry = Common::StallTelemetry::Get();
    telemetry.device_alloc_us.fetch_add(us, std::memory_order_relaxed);
    telemetry.device_alloc_count.fetch_add(1, std::memory_order_relaxed);
    Common::UpdateMax(telemetry.device_alloc_max_us, us);
    Common::UpdateMax(telemetry.device_alloc_max_bytes, info->allocationSize);
    if (us >= 20'000) {
        LOG_WARNING(Render_Vulkan, "vkAllocateMemory of {:.1f} MiB took {:.1f} ms",
                    info->allocationSize / 1048576.0, us / 1000.0);
    }
    return result;
}

// AzaharFrame: VMA's memory blocks. Its default for a large heap is 256 MiB, and a new block is
// one vkAllocateMemory that holds up the XR thread's queue calls (see TimedAllocateMemory):
// on the XR device, 32 MiB blocks (a 4096x4096 ASTC texture with its mips, 21 MiB, then gets
// an allocation of its own, as does anything over half a block). AZAHARFRAME_VMA_BLOCK_MIB sets
// another size (0: VMA's default), to compare.
VkDeviceSize PreferredBlockSize(VkDevice device) {
    constexpr VkDeviceSize MiB = 1024 * 1024;
    if (const char* v = std::getenv("AZAHARFRAME_VMA_BLOCK_MIB"); v && *v) {
        return static_cast<VkDeviceSize>(std::strtoull(v, nullptr, 10)) * MiB;
    }
    const VideoCore::VulkanHooks* hooks = VideoCore::GetVulkanHooks();
    return hooks && hooks->OwnsDevice(device) ? 32 * MiB : 0;
}

vk::Format MakeFormat(VideoCore::PixelFormat format) {
    switch (format) {
    case VideoCore::PixelFormat::RGBA8:
        return vk::Format::eR8G8B8A8Unorm;
    case VideoCore::PixelFormat::RGB8:
        return vk::Format::eB8G8R8Unorm;
    case VideoCore::PixelFormat::RGB5A1:
        return vk::Format::eR5G5B5A1UnormPack16;
    case VideoCore::PixelFormat::RGB565:
        return vk::Format::eR5G6B5UnormPack16;
    case VideoCore::PixelFormat::RGBA4:
        return vk::Format::eR4G4B4A4UnormPack16;
    case VideoCore::PixelFormat::D16:
        return vk::Format::eD16Unorm;
    case VideoCore::PixelFormat::D24:
        return vk::Format::eX8D24UnormPack32;
    case VideoCore::PixelFormat::D24S8:
        return vk::Format::eD24UnormS8Uint;
    case VideoCore::PixelFormat::Invalid:
        LOG_ERROR(Render_Vulkan, "Unknown texture format {}!", format);
        return vk::Format::eUndefined;
    default:
        return vk::Format::eR8G8B8A8Unorm; ///< Use default case for the texture formats
    }
}

vk::Format MakeCustomFormat(VideoCore::CustomPixelFormat format) {
    switch (format) {
    case VideoCore::CustomPixelFormat::RGBA8:
        return vk::Format::eR8G8B8A8Unorm;
    case VideoCore::CustomPixelFormat::BC1:
        return vk::Format::eBc1RgbaUnormBlock;
    case VideoCore::CustomPixelFormat::BC3:
        return vk::Format::eBc3UnormBlock;
    case VideoCore::CustomPixelFormat::BC5:
        return vk::Format::eBc5UnormBlock;
    case VideoCore::CustomPixelFormat::BC7:
        return vk::Format::eBc7UnormBlock;
    case VideoCore::CustomPixelFormat::ASTC4:
        return vk::Format::eAstc4x4UnormBlock;
    case VideoCore::CustomPixelFormat::ASTC6:
        return vk::Format::eAstc6x6UnormBlock;
    case VideoCore::CustomPixelFormat::ASTC8:
        return vk::Format::eAstc8x6UnormBlock;
    default:
        LOG_ERROR(Render_Vulkan, "Unknown custom format {}", format);
    }
    return vk::Format::eR8G8B8A8Unorm;
}

vk::Format MakeAttributeFormat(Pica::PipelineRegs::VertexAttributeFormat format, u32 count,
                               bool scaled = true) {
    static constexpr std::array attrib_formats_scaled = {
        vk::Format::eR8Sscaled,        vk::Format::eR8G8Sscaled,
        vk::Format::eR8G8B8Sscaled,    vk::Format::eR8G8B8A8Sscaled,
        vk::Format::eR8Uscaled,        vk::Format::eR8G8Uscaled,
        vk::Format::eR8G8B8Uscaled,    vk::Format::eR8G8B8A8Uscaled,
        vk::Format::eR16Sscaled,       vk::Format::eR16G16Sscaled,
        vk::Format::eR16G16B16Sscaled, vk::Format::eR16G16B16A16Sscaled,
        vk::Format::eR32Sfloat,        vk::Format::eR32G32Sfloat,
        vk::Format::eR32G32B32Sfloat,  vk::Format::eR32G32B32A32Sfloat,
    };
    static constexpr std::array attrib_formats_int = {
        vk::Format::eR8Sint,          vk::Format::eR8G8Sint,
        vk::Format::eR8G8B8Sint,      vk::Format::eR8G8B8A8Sint,
        vk::Format::eR8Uint,          vk::Format::eR8G8Uint,
        vk::Format::eR8G8B8Uint,      vk::Format::eR8G8B8A8Uint,
        vk::Format::eR16Sint,         vk::Format::eR16G16Sint,
        vk::Format::eR16G16B16Sint,   vk::Format::eR16G16B16A16Sint,
        vk::Format::eR32Sfloat,       vk::Format::eR32G32Sfloat,
        vk::Format::eR32G32B32Sfloat, vk::Format::eR32G32B32A32Sfloat,
    };

    const u32 index = static_cast<u32>(format);
    return (scaled ? attrib_formats_scaled : attrib_formats_int)[index * 4 + count - 1];
}

vk::ImageAspectFlags MakeAspect(VideoCore::SurfaceType type) {
    switch (type) {
    case VideoCore::SurfaceType::Color:
    case VideoCore::SurfaceType::Texture:
    case VideoCore::SurfaceType::Fill:
        return vk::ImageAspectFlagBits::eColor;
    case VideoCore::SurfaceType::Depth:
        return vk::ImageAspectFlagBits::eDepth;
    case VideoCore::SurfaceType::DepthStencil:
        return vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil;
    default:
        LOG_CRITICAL(Render_Vulkan, "Invalid surface type {}", type);
        UNREACHABLE();
    }

    return vk::ImageAspectFlagBits::eColor;
}

std::vector<std::string> GetSupportedExtensions(vk::PhysicalDevice physical) {
    const std::vector extensions = physical.enumerateDeviceExtensionProperties();
    std::vector<std::string> supported_extensions;
    supported_extensions.reserve(extensions.size());
    for (const auto& extension : extensions) {
        supported_extensions.emplace_back(extension.extensionName.data());
    }
    return supported_extensions;
}

std::string GetReadableVersion(u32 version) {
    return fmt::format("{}.{}.{}", VK_VERSION_MAJOR(version), VK_VERSION_MINOR(version),
                       VK_VERSION_PATCH(version));
}

} // Anonymous namespace

Instance::Instance(bool enable_validation, bool dump_command_buffers)
    : library{OpenLibrary()},
      instance{CreateInstance(*library, Frontend::WindowSystemType::Headless, enable_validation,
                              dump_command_buffers)},
      physical_devices{instance->enumeratePhysicalDevices()} {}

Instance::Instance(Frontend::EmuWindow& window, u32 physical_device_index)
    : library{OpenLibrary(&window)},
      instance{CreateInstance(*library, window.GetWindowInfo().type,
                              Settings::values.renderer_debug.GetValue(),
                              Settings::values.dump_command_buffers.GetValue())},
      debug_callback{CreateDebugCallback(*instance, debug_utils_supported)},
      physical_devices{instance->enumeratePhysicalDevices()} {
    const std::size_t num_physical_devices = static_cast<u16>(physical_devices.size());
    ASSERT_MSG(physical_device_index < num_physical_devices,
               "Invalid physical device index {} provided when only {} devices exist",
               physical_device_index, num_physical_devices);

    physical_device = physical_devices[physical_device_index];
    // AzaharFrame: the OpenXR runtime decides the GPU when it made the instance.
    if (auto* hooks = VideoCore::GetVulkanHooks(); hooks && hooks->OwnsInstance(*instance)) {
        if (const VkPhysicalDevice wanted = hooks->PickPhysicalDevice(*instance)) {
            physical_device = vk::PhysicalDevice{wanted};
        }
    }
    available_extensions = GetSupportedExtensions(physical_device);
    properties = physical_device.getProperties();
    if (properties.apiVersion < TargetVulkanApiVersion) {
        throw std::runtime_error(fmt::format(
            "Vulkan {}.{} is required, but only {}.{} is supported by device!",
            VK_VERSION_MAJOR(TargetVulkanApiVersion), VK_VERSION_MINOR(TargetVulkanApiVersion),
            VK_VERSION_MAJOR(properties.apiVersion), VK_VERSION_MINOR(properties.apiVersion)));
    }

    CreateDevice();
    CreateFormatTable();
    CollectToolingInfo();
    CreateCustomFormatTable();
    CreateAttribTable();
}

Instance::~Instance() {
    vmaDestroyAllocator(allocator);
    // AzaharFrame: handles made by the XR frontend live for the whole process.
    if (auto* hooks = VideoCore::GetVulkanHooks()) {
        if (device && hooks->OwnsDevice(*device)) {
            static_cast<void>(device.release());
        }
        if (instance && hooks->OwnsInstance(*instance)) {
            debug_callback = {};
            static_cast<void>(instance.release());
        }
    }
}

const FormatTraits& Instance::GetTraits(VideoCore::PixelFormat pixel_format) const {
    if (pixel_format == VideoCore::PixelFormat::Invalid) [[unlikely]] {
        return null_traits;
    }
    return format_table[static_cast<u32>(pixel_format)];
}

const FormatTraits& Instance::GetTraits(VideoCore::CustomPixelFormat pixel_format) const {
    return custom_format_table[static_cast<u32>(pixel_format)];
}

const FormatTraits& Instance::GetTraits(Pica::PipelineRegs::VertexAttributeFormat format,
                                        u32 count) const {
    if (count == 0) [[unlikely]] {
        ASSERT_MSG(false, "Unable to retrieve traits for invalid attribute component count");
    }
    const u32 index = static_cast<u32>(format);
    return attrib_table[index * 4 + count - 1];
}

std::string Instance::GetDriverVersionName() {
    // Extracted from
    // https://github.com/SaschaWillems/vulkan.gpuinfo.org/blob/5dddea46ea1120b0df14eef8f15ff8e318e35462/functions.php#L308-L314
    const u32 version = properties.driverVersion;
    if (driver_id == vk::DriverId::eNvidiaProprietary) {
        const u32 major = (version >> 22) & 0x3ff;
        const u32 minor = (version >> 14) & 0x0ff;
        const u32 secondary = (version >> 6) & 0x0ff;
        const u32 tertiary = version & 0x003f;
        return fmt::format("{}.{}.{}.{}", major, minor, secondary, tertiary);
    }
    if (driver_id == vk::DriverId::eIntelProprietaryWindows) {
        const u32 major = version >> 14;
        const u32 minor = version & 0x3fff;
        return fmt::format("{}.{}", major, minor);
    }
    return GetReadableVersion(version);
}

FormatTraits Instance::DetermineTraits(VideoCore::PixelFormat pixel_format, vk::Format format) {
    const vk::ImageAspectFlags format_aspect = MakeAspect(VideoCore::GetFormatType(pixel_format));
    const vk::FormatProperties format_properties = physical_device.getFormatProperties(format);

    const vk::FormatFeatureFlagBits attachment_usage =
        (format_aspect & vk::ImageAspectFlagBits::eDepth)
            ? vk::FormatFeatureFlagBits::eDepthStencilAttachment
            : vk::FormatFeatureFlagBits::eColorAttachmentBlend;

    const vk::FormatFeatureFlags storage_usage = vk::FormatFeatureFlagBits::eStorageImage;
    const vk::FormatFeatureFlags transfer_usage = vk::FormatFeatureFlagBits::eSampledImage;
    const vk::FormatFeatureFlags blit_usage =
        vk::FormatFeatureFlagBits::eBlitSrc | vk::FormatFeatureFlagBits::eBlitDst;

    const bool supports_transfer =
        (format_properties.optimalTilingFeatures & transfer_usage) == transfer_usage;
    const bool supports_blit = (format_properties.optimalTilingFeatures & blit_usage) == blit_usage;
    const bool supports_attachment =
        (format_properties.optimalTilingFeatures & attachment_usage) == attachment_usage &&
        pixel_format != VideoCore::PixelFormat::RGB8;
    const bool supports_storage =
        (format_properties.optimalTilingFeatures & storage_usage) == storage_usage;
    const bool needs_conversion =
        // Requires component flip.
        pixel_format == VideoCore::PixelFormat::RGBA8 ||
        // Requires (de)interleaving.
        pixel_format == VideoCore::PixelFormat::D24S8;

    // Find the most inclusive usage flags for this format
    vk::ImageUsageFlags best_usage{};
    if (supports_blit || supports_transfer) {
        best_usage |= vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst |
                      vk::ImageUsageFlagBits::eTransferSrc;
    }
    // Attachment flag is only needed for color and depth formats.
    if (supports_attachment &&
        VideoCore::GetFormatType(pixel_format) != VideoCore::SurfaceType::Texture) {
        best_usage |= (format_aspect & vk::ImageAspectFlagBits::eDepth)
                          ? vk::ImageUsageFlagBits::eDepthStencilAttachment
                          : vk::ImageUsageFlagBits::eColorAttachment;
    }
    // Storage flag is only needed for shadow rendering with RGBA8 texture.
    // Keeping it disables can boost performance on mobile drivers.
    if (supports_storage && pixel_format == VideoCore::PixelFormat::RGBA8) {
        best_usage |= vk::ImageUsageFlagBits::eStorage;
    }

    return FormatTraits{
        .transfer_support = supports_transfer,
        .blit_support = supports_blit,
        .attachment_support = supports_attachment,
        .storage_support = supports_storage,
        .needs_conversion = needs_conversion,
        .usage = best_usage,
        .aspect = format_aspect,
        .native = format,
    };
}

void Instance::CreateFormatTable() {
    constexpr std::array pixel_formats = {
        VideoCore::PixelFormat::RGBA8,  VideoCore::PixelFormat::RGB8,
        VideoCore::PixelFormat::RGB5A1, VideoCore::PixelFormat::RGB565,
        VideoCore::PixelFormat::RGBA4,  VideoCore::PixelFormat::IA8,
        VideoCore::PixelFormat::RG8,    VideoCore::PixelFormat::I8,
        VideoCore::PixelFormat::A8,     VideoCore::PixelFormat::IA4,
        VideoCore::PixelFormat::I4,     VideoCore::PixelFormat::A4,
        VideoCore::PixelFormat::ETC1,   VideoCore::PixelFormat::ETC1A4,
        VideoCore::PixelFormat::D16,    VideoCore::PixelFormat::D24,
        VideoCore::PixelFormat::D24S8,
    };

    for (const auto& pixel_format : pixel_formats) {
        const vk::Format format = MakeFormat(pixel_format);
        FormatTraits traits = DetermineTraits(pixel_format, format);

        const bool is_suitable =
            traits.transfer_support && traits.attachment_support &&
            (traits.blit_support || traits.aspect & vk::ImageAspectFlagBits::eDepth);

        // Fall back if the native format is not suitable.
        if (!is_suitable) {
            // Always fallback to RGBA8 or D32(S8) for convenience
            auto fallback = vk::Format::eR8G8B8A8Unorm;
            if (traits.aspect & vk::ImageAspectFlagBits::eDepth) {
                fallback = vk::Format::eD32Sfloat;
                if (traits.aspect & vk::ImageAspectFlagBits::eStencil) {
                    fallback = vk::Format::eD32SfloatS8Uint;
                }
            }
            LOG_WARNING(Render_Vulkan, "Format {} unsupported, falling back unconditionally to {}",
                        vk::to_string(format), vk::to_string(fallback));
            traits = DetermineTraits(pixel_format, fallback);
            // Always requires conversion if backing format does not match.
            traits.needs_conversion = true;
        }

        const u32 index = static_cast<u32>(pixel_format);
        format_table[index] = traits;
    }
}

void Instance::CreateCustomFormatTable() {
    // The traits are the same for RGBA8
    custom_format_table[0] = format_table[static_cast<u32>(VideoCore::PixelFormat::RGBA8)];

    constexpr std::array custom_formats = {
        VideoCore::CustomPixelFormat::BC1,   VideoCore::CustomPixelFormat::BC3,
        VideoCore::CustomPixelFormat::BC5,   VideoCore::CustomPixelFormat::BC7,
        VideoCore::CustomPixelFormat::ASTC4, VideoCore::CustomPixelFormat::ASTC6,
        VideoCore::CustomPixelFormat::ASTC8,
    };

    for (const auto& custom_format : custom_formats) {
        const vk::Format format = MakeCustomFormat(custom_format);
        const vk::FormatProperties format_properties = physical_device.getFormatProperties(format);

        // AzaharFrame: a compressed family is only usable when its device feature was enabled
        const bool is_astc = custom_format == VideoCore::CustomPixelFormat::ASTC4 ||
                             custom_format == VideoCore::CustomPixelFormat::ASTC6 ||
                             custom_format == VideoCore::CustomPixelFormat::ASTC8;
        const bool feature_enabled =
            is_astc ? features.textureCompressionASTC_LDR : features.textureCompressionBC;

        // Compressed formats don't support blit_dst in general so just check for transfer
        const vk::FormatFeatureFlags transfer_usage = vk::FormatFeatureFlagBits::eSampledImage;
        const bool supports_transfer =
            feature_enabled &&
            (format_properties.optimalTilingFeatures & transfer_usage) == transfer_usage;

        vk::ImageUsageFlags best_usage{};
        if (supports_transfer) {
            best_usage |= vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst |
                          vk::ImageUsageFlagBits::eTransferSrc;
        }

#ifdef AZAHARVR_PC // AzaharVR: ASTC is decoded to RGBA8 as it is read (material.cpp)
        if (!supports_transfer && is_astc) {
            LOG_INFO(Render_Vulkan,
                     "Custom texture format {} is not supported by this GPU; packs that use it "
                     "are decoded to RGBA8 as they are read",
                     VideoCore::CustomPixelFormatAsString(custom_format));
        } else
#endif
        if (!supports_transfer) {
            LOG_INFO(Render_Vulkan,
                     "Custom texture format {} is not supported by this GPU; packs that use it "
                     "keep the original textures",
                     VideoCore::CustomPixelFormatAsString(custom_format));
        }
#ifdef AZAHARVR_PC
        if (custom_format == VideoCore::CustomPixelFormat::ASTC4) {
            VideoCore::SetDecodeAstc(!supports_transfer);
        }
#endif

        const u32 index = static_cast<u32>(custom_format);
        custom_format_table[index] = FormatTraits{
            .transfer_support = supports_transfer,
            .usage = best_usage,
            .aspect = vk::ImageAspectFlagBits::eColor,
            .native = format,
        };
    }
}

void Instance::DetermineEmulation(Pica::PipelineRegs::VertexAttributeFormat format,
                                  bool& needs_cast) {
    // Check if (u)scaled formats can be used to emulate the 3 component format
    vk::Format four_comp_format = MakeAttributeFormat(format, 4);
    vk::FormatProperties format_properties = physical_device.getFormatProperties(four_comp_format);
    needs_cast = !(format_properties.bufferFeatures & vk::FormatFeatureFlagBits::eVertexBuffer);
}

void Instance::CreateAttribTable() {
    constexpr std::array attrib_formats = {
        Pica::PipelineRegs::VertexAttributeFormat::BYTE,
        Pica::PipelineRegs::VertexAttributeFormat::UBYTE,
        Pica::PipelineRegs::VertexAttributeFormat::SHORT,
        Pica::PipelineRegs::VertexAttributeFormat::FLOAT,
    };

    for (const auto& format : attrib_formats) {
        for (u32 count = 1; count <= 4; count++) {
            bool needs_cast{false};
            bool needs_emulation{false};
            vk::Format attrib_format = MakeAttributeFormat(format, count);
            vk::FormatProperties format_properties =
                physical_device.getFormatProperties(attrib_format);
            if (!(format_properties.bufferFeatures & vk::FormatFeatureFlagBits::eVertexBuffer)) {
                needs_cast = true;
                attrib_format = MakeAttributeFormat(format, count, false);
                format_properties = physical_device.getFormatProperties(attrib_format);
                if (!(format_properties.bufferFeatures &
                      vk::FormatFeatureFlagBits::eVertexBuffer)) {
                    ASSERT_MSG(
                        count == 3,
                        "Vertex attribute emulation is only supported for 3 component formats");
                    DetermineEmulation(format, needs_cast);
                    needs_emulation = true;
                }
            }

            const u32 index = static_cast<u32>(format) * 4 + count - 1;
            attrib_table[index] = FormatTraits{
                .needs_conversion = needs_cast,
                .needs_emulation = needs_emulation,
                .native = attrib_format,
            };
        }
    }
}

bool Instance::CreateDevice() {
    const vk::StructureChain feature_chain = physical_device.getFeatures2<
        vk::PhysicalDeviceFeatures2, vk::PhysicalDevicePortabilitySubsetFeaturesKHR,
        vk::PhysicalDeviceExtendedDynamicStateFeaturesEXT,
        vk::PhysicalDeviceTimelineSemaphoreFeaturesKHR,
        vk::PhysicalDeviceCustomBorderColorFeaturesEXT, vk::PhysicalDeviceIndexTypeUint8FeaturesEXT,
        vk::PhysicalDeviceRobustness2FeaturesEXT,
        vk::PhysicalDeviceFragmentShaderInterlockFeaturesEXT,
        vk::PhysicalDevicePipelineCreationCacheControlFeaturesEXT,
        vk::PhysicalDeviceFragmentShaderBarycentricFeaturesKHR,
        vk::PhysicalDeviceFragmentShadingRateFeaturesKHR,      // AzaharVR foveation
        vk::PhysicalDeviceFragmentDensityMapFeaturesEXT,
        vk::PhysicalDeviceFragmentDensityMapOffsetFeaturesQCOM,
        vk::PhysicalDeviceShaderFloat16Int8FeaturesKHR>();
    const vk::StructureChain properties_chain =
        physical_device
            .getProperties2<vk::PhysicalDeviceProperties2, vk::PhysicalDeviceDriverProperties,
                            vk::PhysicalDevicePortabilitySubsetPropertiesKHR,
                            vk::PhysicalDeviceExternalMemoryHostPropertiesEXT,
                            vk::PhysicalDeviceFragmentShadingRatePropertiesKHR, // AzaharVR
                            vk::PhysicalDeviceFragmentDensityMapPropertiesEXT,
                            vk::PhysicalDeviceFragmentDensityMapOffsetPropertiesQCOM>();
    const vk::PhysicalDeviceDriverProperties driver =
        properties_chain.get<vk::PhysicalDeviceDriverProperties>();

    driver_id = driver.driverID;
    vendor_name = driver.driverName.data();
    SetFlushPasses(); // AzaharFrame flushpass

    features = feature_chain.get().features;
    if (available_extensions.empty()) {
        LOG_CRITICAL(Render_Vulkan, "No extensions supported by device.");
        return false;
    }

    boost::container::static_vector<const char*, 32> enabled_extensions;
    const auto add_extension = [&](std::string_view extension, bool blacklist = false,
                                   std::string_view reason = "") -> bool {
        const auto result =
            std::find_if(available_extensions.begin(), available_extensions.end(),
                         [&](const std::string& name) { return name == extension; });

        if (result != available_extensions.end() && !blacklist) {
            LOG_INFO(Render_Vulkan, "Enabling extension: {}", extension);
            enabled_extensions.push_back(extension.data());
            return true;
        } else if (blacklist) {
            LOG_WARNING(Render_Vulkan, "Extension {} has been blacklisted because {}", extension,
                        reason);
            return false;
        }

        LOG_WARNING(Render_Vulkan, "Extension {} unavailable.", extension);
        return false;
    };

    const bool is_nvidia = driver_id == vk::DriverIdKHR::eNvidiaProprietary;
    const bool is_moltenvk = driver_id == vk::DriverIdKHR::eMoltenvk;
    const bool is_arm = driver_id == vk::DriverIdKHR::eArmProprietary;
    const bool is_qualcomm = driver_id == vk::DriverIdKHR::eQualcommProprietary;
    const bool is_turnip = driver_id == vk::DriverIdKHR::eMesaTurnip;

    add_extension(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    image_format_list = add_extension(VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME);
    create_renderpass2 = add_extension(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME);
    depth_stencil_resolve = add_extension(VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME);
    shader_stencil_export = add_extension(VK_EXT_SHADER_STENCIL_EXPORT_EXTENSION_NAME);
    external_memory_host = add_extension(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
    tooling_info = add_extension(VK_EXT_TOOLING_INFO_EXTENSION_NAME, is_moltenvk,
                                 "function pointer is not exposed by MoltenVK");
    const bool has_timeline_semaphores =
        add_extension(VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME, is_qualcomm || is_turnip,
                      "it is broken on Qualcomm drivers");
    const bool has_portability_subset = add_extension(VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME);
    const bool has_extended_dynamic_state =
        add_extension(VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME, is_arm || is_qualcomm,
                      "it is broken on Qualcomm and ARM drivers");
    const bool has_custom_border_color =
        add_extension(VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME, is_qualcomm,
                      "it is broken on most Qualcomm driver versions");
    const bool has_index_type_uint8 =
        add_extension(VK_EXT_INDEX_TYPE_UINT8_EXTENSION_NAME, is_moltenvk,
                      "uint8 index conversion causes memory leaks in MoltenVK");
    const bool has_robustness2 = add_extension(VK_EXT_ROBUSTNESS_2_EXTENSION_NAME);
    const bool has_fragment_shader_interlock =
        add_extension(VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME, is_nvidia,
                      "it is broken on Nvidia drivers");
    const bool has_pipeline_creation_cache_control =
        add_extension(VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME, is_nvidia,
                      "it is broken on Nvidia drivers");
    const bool has_fragment_shader_barycentric =
        add_extension(VK_KHR_FRAGMENT_SHADER_BARYCENTRIC_EXTENSION_NAME, is_moltenvk,
                      "the PerVertexKHR attribute is not supported by MoltenVK");
    // AzaharVR: the instance targets Vulkan 1.1, so the struct needs its extension enabled even
    // on a 1.2 device (VUID-VkDeviceCreateInfo-pNext-pNext otherwise).
    const bool has_float16_int8 = add_extension(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME);
    if (!has_float16_int8) {
        LOG_INFO(Render_Vulkan, "No VK_KHR_shader_float16_int8: Frame Generation is not available");
    }

    // AzaharVR foveation: prefer zero-stall VK_EXT_fragment_density_map +
    // VK_QCOM_fragment_density_map_offset whenever available (Steam Frame Turnip + Adreno),
    // falling back to VK_KHR_fragment_shading_rate on desktop GPUs without FDM offset.
    const auto has_avail = [&](std::string_view ext) {
        return std::find(available_extensions.begin(), available_extensions.end(), ext) !=
               available_extensions.end();
    };
    const bool eye_tracking_available =
        VideoCore::Gaze::g_available.load(std::memory_order_relaxed);
    const int foveation_asked = VideoCore::Foveation::EffectiveLevel(
        Settings::values.vr_foveated_rendering.GetValue(), eye_tracking_available);
    const bool foveation_ready =
        !Common::FrameProduct::kQuest &&
        (foveation_asked > 0 ||
         (eye_tracking_available && !VideoCore::Foveation::EnvOverride().has_value()));
    const auto& fdm_feats = feature_chain.get<vk::PhysicalDeviceFragmentDensityMapFeaturesEXT>();
    const auto& fdm_off_feats =
        feature_chain.get<vk::PhysicalDeviceFragmentDensityMapOffsetFeaturesQCOM>();
#ifdef __ANDROID__
    constexpr bool kFdmOffsetPlatform = true;
#else
    // AzaharVR: only tried on the standalone headsets; PC VR keeps shading-rate foveation
    constexpr bool kFdmOffsetPlatform = false;
#endif
    const bool can_fdm_offset =
        kFdmOffsetPlatform &&
        !is_turnip && // Mesa Turnip segfaults in vkCmdEndRenderPass2KHR with FDM offset
        fdm_feats.fragmentDensityMap && fdm_feats.fragmentDensityMapNonSubsampledImages &&
        fdm_off_feats.fragmentDensityMapOffset &&
        has_avail(VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME) &&
        has_avail(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME) &&
        (has_avail(VK_QCOM_FRAGMENT_DENSITY_MAP_OFFSET_EXTENSION_NAME) ||
         has_avail(VK_EXT_FRAGMENT_DENSITY_MAP_OFFSET_EXTENSION_NAME));
    const bool want_fdm = Common::FrameProduct::kQuest || (foveation_ready && can_fdm_offset);
    const bool has_fdm = want_fdm && add_extension(VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME);
    const bool has_rp2 = create_renderpass2; // enabled above
    bool has_fdm_offset = false;
    if (has_fdm && can_fdm_offset) {
        if (has_rp2) {
            has_fdm_offset =
                add_extension(VK_QCOM_FRAGMENT_DENSITY_MAP_OFFSET_EXTENSION_NAME) ||
                add_extension(VK_EXT_FRAGMENT_DENSITY_MAP_OFFSET_EXTENSION_NAME);
        }
    }
    bool has_fsr = false;
    if (foveation_ready && !has_fdm_offset) {
        has_fsr = has_rp2 && add_extension(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME);
    }

    const auto family_properties = physical_device.getQueueFamilyProperties();
    if (family_properties.empty()) {
        LOG_CRITICAL(Render_Vulkan, "Physical device reported no queues.");
        return false;
    }

#ifndef HAVE_LIBRETRO
    // Find graphics queue family. LibRetro builds skip this since queue_family_index
    // is already set by LibRetroVKInstance from the frontend-provided context.
    bool graphics_queue_found = false;
    for (std::size_t i = 0; i < family_properties.size(); i++) {
        const u32 index = static_cast<u32>(i);
        if (family_properties[i].queueFlags & vk::QueueFlagBits::eGraphics) {
            queue_family_index = index;
            graphics_queue_found = true;
        }
    }

    if (!graphics_queue_found) {
        LOG_CRITICAL(Render_Vulkan, "Unable to find graphics and/or present queues.");
        return false;
    }
#endif

    static constexpr std::array<f32, 1> queue_priorities = {1.0f};

    const vk::DeviceQueueCreateInfo queue_info = {
        .queueFamilyIndex = queue_family_index,
        .queueCount = static_cast<u32>(queue_priorities.size()),
        .pQueuePriorities = queue_priorities.data(),
    };

    vk::StructureChain device_chain = {
        vk::DeviceCreateInfo{
            .queueCreateInfoCount = 1u,
            .pQueueCreateInfos = &queue_info,
            .enabledExtensionCount = static_cast<u32>(enabled_extensions.size()),
            .ppEnabledExtensionNames = enabled_extensions.data(),
        },
        vk::PhysicalDeviceFeatures2{
            .features{
                .robustBufferAccess = features.robustBufferAccess,
                // DS games over 1x: the 3D pass writes its two targets through different masks
                .independentBlend = features.independentBlend,
                .geometryShader = features.geometryShader,
                .sampleRateShading = features.sampleRateShading,
                .logicOp = features.logicOp,
                .samplerAnisotropy = features.samplerAnisotropy,
                // AzaharFrame: compressed custom textures (BC on desktop, ASTC on Adreno)
                .textureCompressionASTC_LDR = features.textureCompressionASTC_LDR,
                .textureCompressionBC = features.textureCompressionBC,
                .fragmentStoresAndAtomics = features.fragmentStoresAndAtomics,
                .shaderStorageImageExtendedFormats = features.shaderStorageImageExtendedFormats,
                .shaderStorageImageMultisample = features.shaderStorageImageMultisample,
                .shaderStorageImageWriteWithoutFormat =
                    features.shaderStorageImageWriteWithoutFormat,
                .shaderClipDistance = features.shaderClipDistance,
            },
        },
        vk::PhysicalDevicePortabilitySubsetFeaturesKHR{},
        vk::PhysicalDeviceTimelineSemaphoreFeaturesKHR{},
        vk::PhysicalDeviceExtendedDynamicStateFeaturesEXT{},
        vk::PhysicalDeviceCustomBorderColorFeaturesEXT{},
        vk::PhysicalDeviceIndexTypeUint8FeaturesEXT{},
        vk::PhysicalDeviceRobustness2FeaturesEXT{},
        vk::PhysicalDeviceFragmentShaderInterlockFeaturesEXT{},
        vk::PhysicalDevicePipelineCreationCacheControlFeaturesEXT{},
        vk::PhysicalDeviceFragmentShaderBarycentricFeaturesKHR{},
        vk::PhysicalDeviceFragmentShadingRateFeaturesKHR{}, // AzaharVR foveation
        vk::PhysicalDeviceFragmentDensityMapFeaturesEXT{},
        vk::PhysicalDeviceFragmentDensityMapOffsetFeaturesQCOM{},
        vk::PhysicalDeviceShaderFloat16Int8FeaturesKHR{},
    };

#define PROP_GET(structName, prop, property) property = properties_chain.get<structName>().prop;

#define FEAT_SET(structName, feature, property)                                                    \
    if (feature_chain.get<structName>().feature) {                                                 \
        property = true;                                                                           \
        device_chain.get<structName>().feature = true;                                             \
    } else {                                                                                       \
        property = false;                                                                          \
        device_chain.get<structName>().feature = false;                                            \
    }

    if (has_portability_subset) {
        FEAT_SET(vk::PhysicalDevicePortabilitySubsetFeaturesKHR, triangleFans,
                 triangle_fan_supported)
        FEAT_SET(vk::PhysicalDevicePortabilitySubsetFeaturesKHR, imageViewFormatReinterpretation,
                 image_view_reinterpretation)
        PROP_GET(vk::PhysicalDevicePortabilitySubsetPropertiesKHR,
                 minVertexInputBindingStrideAlignment, min_vertex_stride_alignment)
    } else {
        device_chain.unlink<vk::PhysicalDevicePortabilitySubsetFeaturesKHR>();
    }

    if (has_timeline_semaphores) {
        FEAT_SET(vk::PhysicalDeviceTimelineSemaphoreFeaturesKHR, timelineSemaphore,
                 timeline_semaphores)
    } else {
        device_chain.unlink<vk::PhysicalDeviceTimelineSemaphoreFeaturesKHR>();
    }

    if (has_index_type_uint8) {
        FEAT_SET(vk::PhysicalDeviceIndexTypeUint8FeaturesEXT, indexTypeUint8, index_type_uint8)
    } else {
        device_chain.unlink<vk::PhysicalDeviceIndexTypeUint8FeaturesEXT>();
    }

    if (has_robustness2) {
        FEAT_SET(vk::PhysicalDeviceRobustness2FeaturesEXT, nullDescriptor, null_descriptor)
    } else {
        device_chain.unlink<vk::PhysicalDeviceRobustness2FeaturesEXT>();
    }

    if (has_fragment_shader_interlock) {
        FEAT_SET(vk::PhysicalDeviceFragmentShaderInterlockFeaturesEXT, fragmentShaderPixelInterlock,
                 fragment_shader_interlock)
    } else {
        device_chain.unlink<vk::PhysicalDeviceFragmentShaderInterlockFeaturesEXT>();
    }

    if (has_extended_dynamic_state) {
        FEAT_SET(vk::PhysicalDeviceExtendedDynamicStateFeaturesEXT, extendedDynamicState,
                 extended_dynamic_state)
    } else {
        device_chain.unlink<vk::PhysicalDeviceExtendedDynamicStateFeaturesEXT>();
    }

    if (has_custom_border_color) {
        FEAT_SET(vk::PhysicalDeviceCustomBorderColorFeaturesEXT, customBorderColors,
                 custom_border_color)
        FEAT_SET(vk::PhysicalDeviceCustomBorderColorFeaturesEXT, customBorderColorWithoutFormat,
                 custom_border_color)
    } else {
        device_chain.unlink<vk::PhysicalDeviceCustomBorderColorFeaturesEXT>();
    }

    if (has_pipeline_creation_cache_control) {
        FEAT_SET(vk::PhysicalDevicePipelineCreationCacheControlFeaturesEXT,
                 pipelineCreationCacheControl, pipeline_creation_cache_control)
    } else {
        device_chain.unlink<vk::PhysicalDevicePipelineCreationCacheControlFeaturesEXT>();
    }

    if (external_memory_host) {
        PROP_GET(vk::PhysicalDeviceExternalMemoryHostPropertiesEXT, minImportedHostPointerAlignment,
                 min_imported_host_pointer_alignment);
    }

    if (has_fragment_shader_barycentric) {
        FEAT_SET(vk::PhysicalDeviceFragmentShaderBarycentricFeaturesKHR, fragmentShaderBarycentric,
                 fragment_shader_barycentric)
    } else {
        device_chain.unlink<vk::PhysicalDeviceFragmentShaderBarycentricFeaturesKHR>();
    }

    if (has_float16_int8 &&
        feature_chain.get<vk::PhysicalDeviceShaderFloat16Int8FeaturesKHR>().shaderFloat16) {
        device_chain.get<vk::PhysicalDeviceShaderFloat16Int8FeaturesKHR>().shaderFloat16 = true;
        shader_float16 = true;
    } else {
        device_chain.unlink<vk::PhysicalDeviceShaderFloat16Int8FeaturesKHR>();
    }

    // AzaharVR foveation: needs both the pipeline and the attachment rates (and a texel size).
    if (has_fsr) {
        const auto& f = feature_chain.get<vk::PhysicalDeviceFragmentShadingRateFeaturesKHR>();
        const auto& p = properties_chain.get<vk::PhysicalDeviceFragmentShadingRatePropertiesKHR>();
        if (f.pipelineFragmentShadingRate && f.attachmentFragmentShadingRate) {
            device_chain.get<vk::PhysicalDeviceFragmentShadingRateFeaturesKHR>()
                .pipelineFragmentShadingRate = true;
            device_chain.get<vk::PhysicalDeviceFragmentShadingRateFeaturesKHR>()
                .attachmentFragmentShadingRate = true;
            fsr_texel_min = p.minFragmentShadingRateAttachmentTexelSize.width;
            fsr_texel_max = p.maxFragmentShadingRateAttachmentTexelSize.width;
            fragment_shading_rate = fsr_texel_min > 0 && fsr_texel_min <= fsr_texel_max;
        }
    }
    if (has_fdm) {
        const auto& f = feature_chain.get<vk::PhysicalDeviceFragmentDensityMapFeaturesEXT>();
        const auto& p = properties_chain.get<vk::PhysicalDeviceFragmentDensityMapPropertiesEXT>();
        if (f.fragmentDensityMap && f.fragmentDensityMapNonSubsampledImages) {
            auto& wanted = device_chain.get<vk::PhysicalDeviceFragmentDensityMapFeaturesEXT>();
            wanted.fragmentDensityMap = true;
            wanted.fragmentDensityMapNonSubsampledImages = true;
            density_texel = std::clamp(32u, std::max(p.minFragmentDensityTexelSize.width, 1u),
                                       std::max(p.maxFragmentDensityTexelSize.width, 1u));
            fragment_density_map = true;
            if (has_fdm_offset) {
                const auto& off_f =
                    feature_chain.get<vk::PhysicalDeviceFragmentDensityMapOffsetFeaturesQCOM>();
                const auto& off_p =
                    properties_chain.get<vk::PhysicalDeviceFragmentDensityMapOffsetPropertiesQCOM>();
                if (off_f.fragmentDensityMapOffset) {
                    device_chain.get<vk::PhysicalDeviceFragmentDensityMapOffsetFeaturesQCOM>()
                        .fragmentDensityMapOffset = true;
                    density_offset_granularity = vk::Extent2D{
                        std::max(off_p.fragmentDensityOffsetGranularity.width, 1u),
                        std::max(off_p.fragmentDensityOffsetGranularity.height, 1u),
                    };
                    fragment_density_map_offset = true;
                }
            }
        }
        LOG_INFO(Render_Vulkan,
                 "foveation: density map {} (map {}, plain images {}, texel {}, offset {} "
                 "granularity {}x{})",
                 fragment_density_map ? "ready" : "not usable", f.fragmentDensityMap,
                 f.fragmentDensityMapNonSubsampledImages, density_texel,
                 fragment_density_map_offset ? "zero-stall" : "static",
                 density_offset_granularity.width, density_offset_granularity.height);
    }
    if (!fragment_density_map) {
        device_chain.unlink<vk::PhysicalDeviceFragmentDensityMapFeaturesEXT>();
    }
    if (!fragment_density_map_offset) {
        device_chain.unlink<vk::PhysicalDeviceFragmentDensityMapOffsetFeaturesQCOM>();
    }
    VideoCore::Gaze::g_fixed.store(fragment_density_map, std::memory_order_relaxed);
    if (!fragment_shading_rate) {
        device_chain.unlink<vk::PhysicalDeviceFragmentShadingRateFeaturesKHR>();
    }
    if (fragment_shading_rate) {
        foveation_level = foveation_asked;
        LOG_INFO(Render_Vulkan, "foveation: {}, level {}, shading rate attachment texel {}x{}",
                 foveation_level > 0 ? "on" : "ready", foveation_level,
                 FragmentShadingRateTexelSize(), FragmentShadingRateTexelSize());
    } else if (fragment_density_map) {
        foveation_level = foveation_asked;
    } else if (foveation_asked > 0) {
        LOG_INFO(Render_Vulkan,
                 "foveation: level {} asked, but the device has no fragment shading rate "
                 "attachment; foveation off",
                 foveation_asked);
    } else {
        LOG_INFO(Render_Vulkan, "foveation: off");
    }

#undef PROP_GET
#undef FEAT_SET

    // Check layered rendering support on MoltenVK
    // MoltenVK maps Metal's layeredRendering capability to shaderOutputLayer
    if (is_moltenvk) {
        vk::PhysicalDeviceVulkan12Features vulkan12_features;
        vk::PhysicalDeviceFeatures2 features2;
        features2.pNext = &vulkan12_features;
        physical_device.getFeatures2(&features2);
        if (!vulkan12_features.shaderOutputLayer) {
            LOG_INFO(Render_Vulkan,
                     "Disabling layered rendering (shaderOutputLayer not supported by device)");
            layered_rendering_supported = false;
        }
    }

#ifdef HAVE_LIBRETRO
    // LibRetro builds: device already created by frontend, just return after feature detection
    return true;
#else
    try {
        // AzaharFrame: the XR frontend makes the device once and hands it to every Instance.
        VkDevice adopted = VK_NULL_HANDLE;
        if (auto* hooks = VideoCore::GetVulkanHooks(); hooks && hooks->OwnsInstance(*instance)) {
            adopted = hooks->CreateDevice(
                physical_device, static_cast<const VkDeviceCreateInfo&>(device_chain.get()),
                queue_family_index);
        }
        if (adopted != VK_NULL_HANDLE) {
            device = vk::UniqueDevice{vk::Device{adopted}};
        } else {
            device = physical_device.createDeviceUnique(device_chain.get());
        }
    } catch (vk::ExtensionNotPresentError& err) {
        LOG_CRITICAL(Render_Vulkan, "Some required extensions are not available {}", err.what());
        return false;
    }

    VULKAN_HPP_DEFAULT_DISPATCHER.init(*device);

    if (fragment_shading_rate && !VULKAN_HPP_DEFAULT_DISPATCHER.vkCreateRenderPass2KHR) {
        LOG_WARNING(Render_Vulkan,
                    "foveation: Vulkan device lacks vkCreateRenderPass2KHR; disabling foveation");
        fragment_shading_rate = false;
        foveation_level = 0;
    }

    graphics_queue = device->getQueue(queue_family_index, 0);
    present_queue = device->getQueue(queue_family_index, 0);

    CreateAllocator();
    return true;
#endif
}

void Instance::CreateAllocator() {
    // AzaharFrame: allocations are timed (TimedAllocateMemory)
    g_real_allocate_memory = reinterpret_cast<PFN_vkAllocateMemory>(
        VULKAN_HPP_DEFAULT_DISPATCHER.vkGetDeviceProcAddr(static_cast<VkDevice>(GetDevice()),
                                                        "vkAllocateMemory"));
    const VmaVulkanFunctions functions = {
        .vkGetInstanceProcAddr = VULKAN_HPP_DEFAULT_DISPATCHER.vkGetInstanceProcAddr,
        .vkGetDeviceProcAddr = VULKAN_HPP_DEFAULT_DISPATCHER.vkGetDeviceProcAddr,
        .vkAllocateMemory = g_real_allocate_memory ? TimedAllocateMemory : nullptr,
    };

    const VmaAllocatorCreateInfo allocator_info = {
        .physicalDevice = physical_device,
        .device = GetDevice(),
        .preferredLargeHeapBlockSize = PreferredBlockSize(static_cast<VkDevice>(GetDevice())),
        .pVulkanFunctions = &functions,
        .instance = GetInstance(),
        .vulkanApiVersion = TargetVulkanApiVersion,
    };

    const VkResult result = vmaCreateAllocator(&allocator_info, &allocator);
    if (result != VK_SUCCESS) {
        UNREACHABLE_MSG("Failed to initialize VMA with error {}", result);
    }
}

void Instance::CollectToolingInfo() {
    if (!tooling_info) {
        return;
    }
    const vk::StructureChain property_chain =
        physical_device
            .getProperties2<vk::PhysicalDeviceProperties2, vk::PhysicalDeviceDriverProperties>();
    const vk::PhysicalDeviceDriverProperties driver =
        property_chain.get<vk::PhysicalDeviceDriverProperties>();

    driver_id = driver.driverID;
    vendor_name = driver.driverName.data();
    SetFlushPasses(); // AzaharFrame flushpass

    const std::string model_name{GetModelName()};
    const std::string driver_version = GetDriverVersionName();
    const std::string driver_name = fmt::format("{} {}", vendor_name, driver_version);
    const std::string api_version = GetReadableVersion(properties.apiVersion);
    const std::string extensions = fmt::format("{}", fmt::join(available_extensions, ", "));

    LOG_INFO(Render_Vulkan, "VK_DRIVER: {}", driver_name);
    LOG_INFO(Render_Vulkan, "VK_DEVICE: {}", model_name);
    LOG_INFO(Render_Vulkan, "VK_VERSION: {}", api_version);
    const auto tools = physical_device.getToolPropertiesEXT();
    for (const vk::PhysicalDeviceToolProperties& tool : tools) {
        const std::string_view name = tool.name;
        LOG_INFO(Render_Vulkan, "Attached debugging tool: {}", name);
        has_renderdoc = has_renderdoc || name == "RenderDoc";
        has_nsight_graphics = has_nsight_graphics || name == "NVIDIA Nsight Graphics";
    }
}

} // namespace Vulkan
