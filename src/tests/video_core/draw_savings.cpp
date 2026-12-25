// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR: what is left out of a PICA draw (video_core/draw_savings.h): which draws get their
// depth from the viewport, and the shaders both generators make for it.

#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include <catch2/catch_test_macros.hpp>
#include "video_core/draw_savings.h"
#include "video_core/pica/regs_internal.h"
#include "video_core/shader/generator/glsl_fs_shader_gen.h"
#include "video_core/shader/generator/pica_fs_config.h"
#include "video_core/shader/generator/spv_fs_shader_gen.h"

namespace DS = VideoCore::DrawSavings;
using DS::DepthPath;

namespace {

/// Has the SPIR-V an instruction `op` whose operand `at` is `value`?
bool Has(const std::vector<u32>& spirv, u32 op, u32 at, u32 value) {
    for (std::size_t i = 5; i < spirv.size();) {
        const u32 words = spirv[i] >> 16;
        if (words == 0) {
            return false;
        }
        if ((spirv[i] & 0xFFFF) == op && at < words && spirv[i + at] == value) {
            return true;
        }
        i += words;
    }
    return false;
}

constexpr u32 kOpExecutionMode = 16;
constexpr u32 kDepthReplacing = 12;
constexpr u32 kOpDecorate = 71;
constexpr u32 kFragDepth = 22; // the built-in

Pica::Shader::Profile VulkanProfile() {
    Pica::Shader::Profile profile{};
    profile.is_vulkan = true;
    profile.has_separable_shaders = true;
    return profile;
}

} // namespace

TEST_CASE("Draw savings: the depth range through the viewport", "[video_core][draw_savings]") {
    const auto check = [](DS::DepthRange r, DepthPath path, float min, float max) {
        CHECK(r.path == path);
        CHECK(r.min == min);
        CHECK(r.max == max);
        CHECK(r.FromViewport() == (path == DepthPath::Viewport));
    };
    // The usual: depth = -(z/w)
    check(DS::DepthRangeOf(false, false, -1.0f, 0.0f, false), DepthPath::Viewport, 0.0f, 1.0f);
    // A part of the range, and one plane
    check(DS::DepthRangeOf(false, false, -0.5f, 0.25f, false), DepthPath::Viewport, 0.25f, 0.75f);
    check(DS::DepthRangeOf(false, false, 0.0f, 0.5f, false), DepthPath::Viewport, 0.5f, 0.5f);
    // Reversed: only where the driver is known to take it, else the shader's depth and 0..1
    check(DS::DepthRangeOf(false, false, 1.0f, 1.0f, true), DepthPath::Viewport, 1.0f, 0.0f);
    check(DS::DepthRangeOf(false, false, 1.0f, 1.0f, false), DepthPath::Reversed, 0.0f, 1.0f);
    // Out of 0..1 at either end
    check(DS::DepthRangeOf(false, false, -1.0f, 0.001f, true), DepthPath::OutOfRange, 0.0f, 1.0f);
    check(DS::DepthRangeOf(false, false, -1.0f, -0.001f, true), DepthPath::OutOfRange, 0.0f, 1.0f);
    check(DS::DepthRangeOf(false, false, 1.0f, 0.0f, true), DepthPath::OutOfRange, 0.0f, 1.0f);
    const float inf = std::numeric_limits<float>::infinity();
    check(DS::DepthRangeOf(false, false, -inf, 0.0f, true), DepthPath::OutOfRange, 0.0f, 1.0f);
    // Not a number, in either or made of both
    const float nan = std::numeric_limits<float>::quiet_NaN();
    check(DS::DepthRangeOf(false, false, nan, 0.0f, true), DepthPath::NotANumber, 0.0f, 1.0f);
    check(DS::DepthRangeOf(false, false, -1.0f, nan, true), DepthPath::NotANumber, 0.0f, 1.0f);
    check(DS::DepthRangeOf(false, false, inf, inf, true), DepthPath::NotANumber, 0.0f, 1.0f);
    // W-buffering and shadow maps, whatever their range
    check(DS::DepthRangeOf(true, false, -1.0f, 0.0f, true), DepthPath::WBuffer, 0.0f, 1.0f);
    check(DS::DepthRangeOf(false, true, -1.0f, 0.0f, true), DepthPath::Shadow, 0.0f, 1.0f);
}

TEST_CASE("Draw savings: the depth range from the registers", "[video_core][draw_savings]") {
    auto regs = std::make_unique<Pica::RegsInternal>();
    auto& r = regs->rasterizer;
    r.depthmap_enable.Assign(Pica::RasterizerRegs::DepthBuffering::ZBuffering);
    r.viewport_depth_range.Assign(0xBF0000); // -1
    r.viewport_depth_near_plane.Assign(0);
    const DS::DepthRange z = DS::DepthRangeOf(r, false, false);
    CHECK(z.path == DepthPath::Viewport);
    CHECK(z.min == 0.0f);
    CHECK(z.max == 1.0f);
    r.depthmap_enable.Assign(Pica::RasterizerRegs::DepthBuffering::WBuffering);
    CHECK(DS::DepthRangeOf(r, false, true).path == DepthPath::WBuffer);
    r.depthmap_enable.Assign(Pica::RasterizerRegs::DepthBuffering::ZBuffering);
    DS::g_viewport_depth = 0;
    CHECK(DS::DepthRangeOf(r, false, true).path == DepthPath::Off);
    DS::g_viewport_depth = 1;
}

TEST_CASE("Draw savings: the perf line", "[video_core][draw_savings]") {
    DS::TakeDepthDraws();
    for (int i = 0; i < 3; i++) {
        DS::Note(DepthPath::Viewport);
    }
    DS::Note(DepthPath::Reversed);
    CHECK(DS::Line(DS::TakeDepthDraws()) ==
          "4 draws, viewport depth 3 (75.0%), W-buffer 0, shader depth 1 (out of range 0, not a "
          "number 0, reversed 1, shadow 0, off 0)");
    CHECK(DS::TakeDepthDraws() == DS::DepthCounts{});
}

TEST_CASE("Draw savings: a shader without depth", "[video_core][draw_savings]") {
    const auto regs = std::make_unique<Pica::RegsInternal>();
    const auto profile = VulkanProfile();
    for (const bool from_viewport : {false, true}) {
        Pica::Shader::FSConfig config{*regs};
        config.framebuffer.depth_from_viewport.Assign(from_viewport);
        const std::string glsl =
            Pica::Shader::Generator::GLSL::GenerateFragmentShader(config, {}, profile);
        CHECK((glsl.find("gl_FragDepth") == std::string::npos) == from_viewport);
        const auto spirv =
            Pica::Shader::Generator::SPIRV::GenerateFragmentShader(config, profile);
        CHECK(Has(spirv, kOpExecutionMode, 2, kDepthReplacing) == !from_viewport);
        CHECK(Has(spirv, kOpDecorate, 3, kFragDepth) == !from_viewport);
    }
}

TEST_CASE("Draw savings: a shader without colour", "[video_core][draw_savings]") {
    const auto regs = std::make_unique<Pica::RegsInternal>();
    regs->rasterizer.scissor_test.mode.Assign(Pica::RasterizerRegs::ScissorMode::Include);
    regs->lighting.disable.Assign(0);
    const auto profile = VulkanProfile();
    std::vector<std::size_t> hashes;
    for (const bool from_viewport : {false, true}) {
        Pica::Shader::FSConfig config{*regs};
        config.framebuffer.depth_from_viewport.Assign(from_viewport);
        const std::string whole =
            Pica::Shader::Generator::GLSL::GenerateFragmentShader(config, {}, profile);
        config.KeepDepthOnly();
        CHECK(config.framebuffer.color_unused == 1);
        CHECK(config.framebuffer.depth_from_viewport == (from_viewport ? 1u : 0u));
        const std::string glsl =
            Pica::Shader::Generator::GLSL::GenerateFragmentShader(config, {}, profile);
        const auto body = [](const std::string& s) { return s.substr(s.find("void main()")); };
        // The scissor and, unless the viewport has it, the depth stay; the colour is gone
        CHECK(body(glsl).find("discard") != std::string::npos);
        CHECK((body(glsl).find("gl_FragDepth = depth") == std::string::npos) == from_viewport);
        CHECK(body(whole).find("combiner_output") != std::string::npos);
        CHECK(body(glsl).find("combiner_output") == std::string::npos);
        CHECK(body(glsl).find("diffuse_sum") == std::string::npos);
        const auto spirv =
            Pica::Shader::Generator::SPIRV::GenerateFragmentShader(config, profile);
        CHECK(Has(spirv, kOpExecutionMode, 2, kDepthReplacing) == !from_viewport);
        hashes.push_back(config.Hash());
    }
    CHECK(hashes[0] != hashes[1]);
}

TEST_CASE("Draw savings: a shader without black light terms", "[video_core][draw_savings]") {
    auto regs = std::make_unique<Pica::RegsInternal>();
    regs->lighting.disable.Assign(0);
    regs->lighting.max_light_index.Assign(0);
    regs->lighting.light[0].diffuse.r.Assign(255);
    const auto profile = VulkanProfile();
    Pica::Shader::FSConfig config{*regs};
    const auto count = [&](const char* what) {
        const std::string glsl =
            Pica::Shader::Generator::GLSL::GenerateFragmentShader(config, {}, profile);
        std::size_t n = 0;
        for (std::size_t at = glsl.find("void main()");
             (at = glsl.find(what, at)) != std::string::npos; at++) {
            n++;
        }
        return n;
    };
    // Off (nothing noted): every term is there (the diffuse sum gets the global ambient too)
    CHECK(count("diffuse_sum.rgb +=") == 2);
    CHECK(count("specular_sum.rgb +=") == 1);
    CHECK(count("].ambient") == 1);
    const std::size_t lookups = count("LookupLightingLUT");
    const std::size_t words =
        Pica::Shader::Generator::SPIRV::GenerateFragmentShader(config, profile).size();
    config.lighting.NoteBlack(regs->lighting);
    CHECK(config.lighting.lights[0].diffuse_zero == 0);
    CHECK(config.lighting.lights[0].ambient_zero == 1);
    CHECK(count("diffuse_sum.rgb +=") == 2);
    CHECK(count("specular_sum.rgb +=") == 0);
    CHECK(count("].ambient") == 0);
    CHECK(count("LookupLightingLUT") < lookups);
    CHECK(Pica::Shader::Generator::SPIRV::GenerateFragmentShader(config, profile).size() < words);
}
