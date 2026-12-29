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

TEST_CASE("PostProcessOutputSize caps the 3DS's turned pictures like upright ones",
          "[video_core][super_resolution]") {
    using Vulkan::PostProcessOutputSize;
    using Vulkan::PostShaderId;
    const auto id = PostShaderId::DotMatrix;
    CHECK(PostProcessOutputSize(240, 400, 960, 1600, id) == std::pair<u32, u32>{960, 1600});
    CHECK(PostProcessOutputSize(240, 320, 960, 1280, id) == std::pair<u32, u32>{960, 1280});
    CHECK(PostProcessOutputSize(240, 400, 240, 400, id) == std::pair<u32, u32>{960, 1600});
    CHECK(PostProcessOutputSize(240, 400, 1440, 2400, id) == std::pair<u32, u32>{960, 1600});
    CHECK(PostProcessOutputSize(256, 192, 2048, 1536, id) == std::pair<u32, u32>{1600, 1200});
}

TEST_CASE("The passes read the shown part of a surface along the right axes",
          "[video_core][super_resolution]") {
    using Rect = Common::Rectangle<float>;
    CHECK(Vulkan::PassUvRect(Rect{0.0f, 0.0f, 1.0f, 1.0f}) ==
          std::array<float, 4>{0.0f, 0.0f, 1.0f, 1.0f});
    // A 240 wide picture in a surface 256 wide: u ends at 0.9375, v is whole
    CHECK(Vulkan::PassUvRect(Rect{0.0f, 0.0f, 1.0f, 0.9375f}) ==
          std::array<float, 4>{0.0f, 0.0f, 0.9375f, 1.0f});
}

TEST_CASE("UsedBindings finds what a custom shader reads", "[video_core][super_resolution]") {
    const auto used = [](std::string_view body) {
        const std::string code = std::string{R"(#version 450
layout(set = 0, binding = 2) uniform sampler2D Source;
layout(set = 0, binding = 4) uniform sampler2D PassOutput0;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
vec4 Read(sampler2D s) { return texture(s, uv); }
)"} + std::string{body};
        const auto spv = Vulkan::CompileGLSL(code, vk::ShaderStageFlagBits::eFragment);
        REQUIRE_FALSE(spv.empty());
        return Vulkan::UsedBindings(spv);
    };
    CHECK(used("void main() { color = texture(Source, uv); }") == std::vector<u32>{2});
    CHECK(used("void main() { color = texture(Source, uv) + texture(PassOutput0, uv); }") ==
          std::vector<u32>{2, 4});
    CHECK(used("void main() { color = texture(Source, uv) + Read(PassOutput0); }") ==
          std::vector<u32>{2, 4});
    CHECK(Vulkan::UsedBindings({}).empty());
}

TEST_CASE("SplitSlangSource keeps Original apart from OriginalHistory",
          "[video_core][super_resolution]") {
    const std::string original = "layout(set = 0, binding = 3) uniform sampler2D Original;\n";
    const std::string history = "layout(set = 0, binding = 5) uniform sampler2D OriginalHistory1;\n";
    CHECK(Vulkan::SplitSlangSource(original + history).original_binding == 3);
    CHECK(Vulkan::SplitSlangSource(history + original).original_binding == 3);
    CHECK(Vulkan::SplitSlangSource(history).original_binding == 5);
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
