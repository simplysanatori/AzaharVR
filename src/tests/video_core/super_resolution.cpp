// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <catch2/catch_test_macros.hpp>
#include "video_core/renderer_vulkan/vk_post_process.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"

using Vulkan::SuperResMode;
using Vulkan::SuperResOutputSize;
using Vulkan::SuperResScale;

TEST_CASE("SuperResScale maps internal resolutions to clean VR upscale multipliers",
          "[video_core][super_resolution]") {
    CHECK(SuperResScale(2, SuperResMode::Off) == 2);
    CHECK(SuperResScale(1, SuperResMode::AmdCas) == 2);
    CHECK(SuperResScale(2, SuperResMode::AmdCas) == 4);
    CHECK(SuperResScale(3, SuperResMode::AmdCas) == 5);
    CHECK(SuperResScale(4, SuperResMode::AmdCas) == 6);
    CHECK(SuperResScale(5, SuperResMode::Sgsr1) == 6);
    CHECK(SuperResScale(6, SuperResMode::Sgsr1) == 6);
    CHECK(SuperResScale(8, SuperResMode::Sgsr1) == 8);
    CHECK(SuperResScale(2, SuperResMode::Sgsr2) == 4);
    CHECK(SuperResScale(3, SuperResMode::Sgsr2) == 5);
    CHECK(SuperResScale(4, SuperResMode::Sgsr2) == 6);
}

TEST_CASE("SuperResOutputSize handles portrait 3DS and landscape DS/GBA without downscaling",
          "[video_core][super_resolution]") {
    // 3DS rotated portrait framebuffer: 240x400 native
    CHECK(SuperResOutputSize(240, 400, 480, 800, SuperResMode::Off) ==
          std::pair<u32, u32>{480, 800});
    CHECK(SuperResOutputSize(240, 400, 480, 800, SuperResMode::AmdCas) ==
          std::pair<u32, u32>{960, 1600});
    CHECK(SuperResOutputSize(240, 400, 720, 1200, SuperResMode::Sgsr1) ==
          std::pair<u32, u32>{1200, 2000});
    CHECK(SuperResOutputSize(240, 400, 960, 1600, SuperResMode::AmdCas) ==
          std::pair<u32, u32>{1440, 2400});
    CHECK(SuperResOutputSize(240, 400, 1440, 2400, SuperResMode::Sgsr1) ==
          std::pair<u32, u32>{1440, 2400});

    // DS landscape: 256x192 native
    CHECK(SuperResOutputSize(256, 192, 512, 384, SuperResMode::Sgsr1) ==
          std::pair<u32, u32>{1024, 768});
    CHECK(SuperResOutputSize(256, 192, 768, 576, SuperResMode::AmdCas) ==
          std::pair<u32, u32>{1280, 960});
    CHECK(SuperResOutputSize(240, 400, 480, 800, SuperResMode::Sgsr2) ==
          std::pair<u32, u32>{960, 1600});
}

TEST_CASE("Super Resolution built-in GLSL shaders compile to valid SPIR-V",
          "[video_core][super_resolution]") {
    const auto cas_spv = Vulkan::CompileGLSL(Vulkan::SuperResFragSource(SuperResMode::AmdCas),
                                             vk::ShaderStageFlagBits::eFragment);
    REQUIRE_FALSE(cas_spv.empty());
    CHECK(cas_spv[0] == 0x07230203u); // SPIR-V magic

    const auto sgsr_spv = Vulkan::CompileGLSL(Vulkan::SuperResFragSource(SuperResMode::Sgsr1),
                                              vk::ShaderStageFlagBits::eFragment);
    REQUIRE_FALSE(sgsr_spv.empty());
    CHECK(sgsr_spv[0] == 0x07230203u); // SPIR-V magic

    const auto sgsr2_spv = Vulkan::CompileGLSL(Vulkan::SuperResFragSource(SuperResMode::Sgsr2),
                                               vk::ShaderStageFlagBits::eFragment);
    REQUIRE_FALSE(sgsr2_spv.empty());
    CHECK(sgsr2_spv[0] == 0x07230203u); // SPIR-V magic
}
