// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Curated handheld/CRT shaders (ported from libretro/slang-shaders; see THIRD_PARTY_NOTICES.md)
// plus runtime RetroArch .slang / .slangp loader via glslang.

#include "video_core/renderer_vulkan/vk_post_process.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>

#include <vk_mem_alloc.h>

#include "common/logging/log.h"
#include "video_core/renderer_vulkan/vk_descriptor_update_queue.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_resource_pool.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"

namespace Vulkan {
namespace {

constexpr std::array<vk::DescriptorSetLayoutBinding, 1> kBuiltinBindings = {{
    {0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment},
}};

constexpr std::array<vk::DescriptorSetLayoutBinding, 2> kSgsr2Bindings = {{
    {0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment},
    {1, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment},
}};

struct BuiltinPush {
    float src_w;
    float src_h;
    float dst_w;
    float dst_h;
    float base_w;
    float base_h;
    float cc_mode;
    float frame_count;
    float strength;
    float curvature;
    float preserve_alpha;
    float pad1;
    float uv_left;
    float uv_top;
    float uv_right;
    float uv_bottom;
};

constexpr std::string_view kBuiltinVert = R"(
#version 450 core
layout(location = 0) out vec2 v_uv;
void main() {
    vec2 pos = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    v_uv = pos;
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Common GLSL header shared by all built-in curated fragment shaders, including exact profi200 /
// hunterk handheld colour-correction matrices (GBA, GBC, DS Lite, DS Phat).
constexpr std::string_view kBuiltinFragHeader = R"(
#version 450 core
precision highp float;

layout(set = 0, binding = 0) uniform sampler2D u_tex;
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 fragColor;

layout(push_constant) uniform PC {
    vec4 size_io;   // xy: src size, zw: dst size
    vec4 size_base; // xy: native console pixel size, z: cc_mode, w: frame_count
    vec4 params;    // x: strength (0..1), y: curvature (0..1), z: preserve_alpha (0 or 1)
    vec4 uv_rect;   // xy: (left, top), zw: (right, bottom)
} pc;

vec3 ApplyColorCorrection(vec3 srgb) {
    int mode = int(pc.size_base.z + 0.5);
    if (mode <= 0) {
        return srgb;
    }
    vec3 lin = pow(max(srgb, vec3(0.0)), vec3(2.2));
    mat3 m;
    float lum = 1.0;
    if (mode == 1) { // GBA (profi200)
        lum = 0.91;
        m = mat3(
            0.905,  0.100,  0.1575,
            0.195,  0.650,  0.1425,
           -0.100,  0.250,  0.700);
    } else if (mode == 2) { // GBC
        lum = 0.94;
        m = mat3(
            0.788,  0.078,  0.000,
            0.235,  0.706,  0.216,
           -0.023,  0.216,  0.784);
    } else if (mode == 3) { // DS Lite (profi200)
        lum = 0.935;
        m = mat3(
            0.930,  0.025,  0.008,
            0.140,  0.900, -0.030,
           -0.070,  0.075,  1.022);
    } else { // DS Phat (profi200)
        lum = 0.905;
        m = mat3(
            0.835,  0.100,  0.105,
            0.270,  0.6375, 0.175,
           -0.105,  0.2625, 0.720);
    }
    vec3 corr = clamp(m * (lin * lum), 0.0, 1.0);
    return pow(corr, vec3(1.0 / 2.2));
}

// Preserve premultiplied alpha ONLY when requested (alt-core See-Through Sky keying).
// Opaque framebuffers (notably 3DS PICA200, where games like Dragon Quest VIII leave alpha=0
// under drop shadows and decals) ignore source alpha and output opaque alpha=1.
vec4 SampleColor(vec2 uv) {
    vec2 mapped_uv = mix(pc.uv_rect.xy, pc.uv_rect.zw, uv);
    vec4 s = texture(u_tex, mapped_uv);
    if (pc.params.z > 0.5) {
        vec3 rgb = s.a > 0.001 ? clamp(s.rgb / s.a, 0.0, 1.0) : vec3(0.0);
        return vec4(ApplyColorCorrection(rgb), s.a);
    }
    return vec4(ApplyColorCorrection(s.rgb), 1.0);
}
)";

// 0: Colour Correction only (passthrough when cc_mode == 0)
constexpr std::string_view kFragColorOnly = R"(
void main() {
    vec4 s = SampleColor(v_uv);
    fragColor = vec4(s.rgb * s.a, s.a);
}
)";

// 1: Dot Matrix (ported from libretro/slang-shaders handheld/shaders/dot.slang, Public Domain)
constexpr std::string_view kFragDotMatrix = R"(
void main() {
    vec2 base = max(pc.size_base.xy, vec2(1.0));
    vec2 pix = v_uv * base;
    vec2 cell = fract(pix);
    vec2 center_uv = (floor(pix) + 0.5) / base;
    vec4 s = SampleColor(center_uv);
    vec3 c = s.rgb;

    // Classic crisp Game Boy dot matrix: subtle rounded square dot inside each hardware pixel
    vec2 d = abs(cell - 0.5);
    float edge_x = smoothstep(0.47, 0.36, d.x);
    float edge_y = smoothstep(0.47, 0.36, d.y);
    float dot_mask = mix(0.68, 1.0, edge_x * edge_y);

    // Slight bright LCD backing tint in the pixel gap so dark areas keep authentic contrast
    vec3 gap_col = mix(c * 0.72, vec3(0.06, 0.07, 0.05) + c * 0.65, 0.25);
    vec3 styled = clamp(mix(gap_col, c * 1.04, dot_mask), 0.0, 1.0);
    vec3 out_rgb = mix(c, styled, clamp(pc.params.x, 0.0, 1.0));
    fragColor = vec4(out_rgb * s.a, s.a);
}
)";

// 2: LCD (lcd3x, ported from libretro/slang-shaders handheld/shaders/lcd3x.slang, Public Domain)
constexpr std::string_view kFragLcd3x = R"(
void main() {
    vec2 base = max(pc.size_base.xy, vec2(1.0));
    vec2 pix = v_uv * base;
    vec2 center_uv = (floor(pix) + 0.5) / base;
    vec4 s = SampleColor(center_uv);
    vec3 col = s.rgb;

    const float kBrightenScanlines = 16.0;
    const float kBrightenLcd = 4.0;
    const vec3 kOffsets = 3.141592654 * vec3(1.0 / 2.0, 1.0 / 2.0 - 2.0 / 3.0, 1.0 / 2.0 - 4.0 / 3.0);

    vec2 angle = 2.0 * 3.141592654 * pix;
    float yfactor = (kBrightenScanlines + sin(angle.y)) / (kBrightenScanlines + 1.0);
    vec3 xfactors = (kBrightenLcd + sin(angle.x + kOffsets)) / (kBrightenLcd + 1.0);
    vec3 styled = clamp(yfactor * xfactors * col * 1.08, 0.0, 1.0);
    vec3 out_rgb = mix(col, styled, clamp(pc.params.x, 0.0, 1.0));
    fragColor = vec4(out_rgb * s.a, s.a);
}
)";

// 3: LCD Grid (zfast_lcd, ported from libretro/slang-shaders handheld/shaders/zfast_lcd.slang, GPL-2+)
constexpr std::string_view kFragZfastLcd = R"(
void main() {
    vec2 base = max(pc.size_base.xy, vec2(1.0));
    vec2 pix = v_uv * base;
    vec2 cell = fract(pix);
    vec2 center_uv = (floor(pix) + 0.5) / base;
    vec4 s = SampleColor(center_uv);
    vec3 col = s.rgb;

    // Crisp low-cost LCD border darkening along each hardware pixel boundary
    float border_x = smoothstep(0.0, 0.14, cell.x) * smoothstep(1.0, 0.86, cell.x);
    float border_y = smoothstep(0.0, 0.14, cell.y) * smoothstep(1.0, 0.86, cell.y);
    float grid = mix(0.76, 1.0, border_x * border_y);

    // Subtle RGB subpixel triad shimmer
    float sub = fract(cell.x * 3.0);
    int tri = int(floor(cell.x * 3.0));
    vec3 mask = tri == 0 ? vec3(1.06, 0.96, 0.96)
              : tri == 1 ? vec3(0.96, 1.06, 0.96)
                         : vec3(0.96, 0.96, 1.06);
    float soft_sub = mix(0.96, 1.0, smoothstep(0.0, 0.25, sub) * smoothstep(1.0, 0.75, sub));
    vec3 styled = clamp(col * grid * mask * soft_sub * 1.04, 0.0, 1.0);
    vec3 out_rgb = mix(col, styled, clamp(pc.params.x, 0.0, 1.0));
    fragColor = vec4(out_rgb * s.a, s.a);
}
)";

// 4: SimpleTex LCD (inspired by libretro/slang-shaders simpletex_lcd, GPL-2+)
constexpr std::string_view kFragSimpleTexLcd = R"(
float PaperNoise(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

void main() {
    vec2 base = max(pc.size_base.xy, vec2(1.0));
    vec2 pix = v_uv * base;
    vec2 cell = fract(pix);
    vec2 center_uv = (floor(pix) + 0.5) / base;
    vec4 s = SampleColor(center_uv);
    vec3 col = s.rgb;

    // Soft matte LCD grid + subtle paper grain
    float gx = smoothstep(0.0, 0.16, cell.x) * smoothstep(1.0, 0.84, cell.x);
    float gy = smoothstep(0.0, 0.16, cell.y) * smoothstep(1.0, 0.84, cell.y);
    float grid = mix(0.84, 1.0, gx * gy);
    float grain = (PaperNoise(floor(gl_FragCoord.xy)) - 0.5) * 0.035;
    vec3 styled = clamp(col * grid + grain * (0.35 + 0.65 * dot(col, vec3(0.3, 0.59, 0.11))), 0.0, 1.0);
    vec3 out_rgb = mix(col, styled, clamp(pc.params.x, 0.0, 1.0));
    fragColor = vec4(out_rgb * s.a, s.a);
}
)";

// 5: CRT (crt-pi, ported from libretro/slang-shaders crt/shaders/crt-pi.slang, GPL-2+)
constexpr std::string_view kFragCrtPi = R"(
void main() {
    vec2 base = max(pc.size_base.xy, vec2(1.0));
    bool rotated = base.y > base.x; // 3DS LCD buffers are rotated 90 degrees (240x400)
    vec2 uv_in = v_uv;
    float k_curv = clamp(pc.params.y, 0.0, 1.0) * 0.10;
    if (k_curv > 0.001) {
        vec2 c = uv_in * 2.0 - 1.0;
        c *= 1.0 + vec2(c.y * c.y, c.x * c.x) * k_curv;
        uv_in = c * 0.5 + 0.5;
        if (any(lessThan(uv_in, vec2(0.0))) || any(greaterThan(uv_in, vec2(1.0)))) {
            fragColor = vec4(0.0, 0.0, 0.0, 0.0);
            return;
        }
    }
    vec2 texcoord = uv_in * base;
    vec2 texcoord_in_pixels = floor(texcoord) + 0.5;
    vec2 f = fract(texcoord) - 0.5;

    float h_axis = rotated ? f.y : f.x;
    float v_axis = rotated ? f.x : f.y;
    float hx = h_axis * h_axis * h_axis * 4.0;
    vec2 sample_uv = rotated
        ? vec2(texcoord_in_pixels.x / base.x, (texcoord_in_pixels.y + hx * 0.35) / base.y)
        : vec2((texcoord_in_pixels.x + hx * 0.35) / base.x, texcoord_in_pixels.y / base.y);
    vec4 s = SampleColor(clamp(sample_uv, 0.0, 1.0));
    vec3 col = s.rgb;

    vec3 lin = pow(max(col, vec3(0.0)), vec3(2.2));
    float lum = dot(lin, vec3(0.299, 0.587, 0.114));
    float scan_weight = exp(-v_axis * v_axis * mix(11.0, 6.5, lum));
    float scan = mix(0.38, 1.18, scan_weight);

    float mx = mod(floor(rotated ? gl_FragCoord.y : gl_FragCoord.x), 3.0);
    vec3 mask = mx < 0.5 ? vec3(1.06, 0.94, 0.94)
              : mx < 1.5 ? vec3(0.94, 1.06, 0.94)
                         : vec3(0.94, 0.94, 1.06);
    vec3 crt_rgb = pow(clamp(lin * scan * mask, 0.0, 1.0), vec3(1.0 / 2.2));
    vec3 out_rgb = mix(col, crt_rgb, clamp(pc.params.x, 0.0, 1.0));
    fragColor = vec4(out_rgb * s.a, s.a);
}
)";

// 6: Fast CRT (zfast_crt, ported from libretro/slang-shaders crt/shaders/zfast_crt.slang, GPL-2+)
constexpr std::string_view kFragZfastCrt = R"(
void main() {
    vec2 base = max(pc.size_base.xy, vec2(1.0));
    bool rotated = base.y > base.x;
    vec2 uv_in = v_uv;
    float k_curv = clamp(pc.params.y, 0.0, 1.0) * 0.10;
    if (k_curv > 0.001) {
        vec2 c = uv_in * 2.0 - 1.0;
        c *= 1.0 + vec2(c.y * c.y, c.x * c.x) * k_curv;
        uv_in = c * 0.5 + 0.5;
        if (any(lessThan(uv_in, vec2(0.0))) || any(greaterThan(uv_in, vec2(1.0)))) {
            fragColor = vec4(0.0, 0.0, 0.0, 0.0);
            return;
        }
    }
    vec2 pix = uv_in * base;
    vec2 p = floor(pix) + 0.5;
    vec2 f = pix - p;
    vec2 uv = (p + f * f * f * 2.0) / base;
    vec4 s = SampleColor(clamp(uv, 0.0, 1.0));
    vec3 col = s.rgb;

    float lum = max(max(col.r, col.g), col.b);
    float scan_y = abs(rotated ? f.x : f.y);
    float scan = 1.0 - mix(0.36, 0.14, lum) * smoothstep(0.15, 0.5, scan_y);
    float mask_odd = mod(floor(rotated ? gl_FragCoord.y : gl_FragCoord.x), 2.0);
    vec3 mask = mix(vec3(1.04, 0.96, 1.04), vec3(0.96, 1.04, 0.96), mask_odd);
    vec3 styled = clamp(col * scan * mask * 1.06, 0.0, 1.0);
    vec3 out_rgb = mix(col, styled, clamp(pc.params.x, 0.0, 1.0));
    fragColor = vec4(out_rgb * s.a, s.a);
}
)";

// 7: CRT Geom (inspired by libretro/slang-shaders crt/shaders/crt-geom.slang, GPL-2+)
// Curved CRT glass barrel geometry, rounded tube corners, subtle corner vignette, beam scanlines,
// and RGB aperture grille. Respects rotated 3DS buffers and live Curvature + Strength sliders.
constexpr std::string_view kFragCrtGeom = R"(
void main() {
    vec2 base = max(pc.size_base.xy, vec2(1.0));
    bool rotated = base.y > base.x;
    float curv_amt = clamp(pc.params.y, 0.0, 1.0);
    float strength = clamp(pc.params.x, 0.0, 1.0);

    // Barrel CRT tube warp around screen center
    vec2 c = v_uv * 2.0 - 1.0;
    float k = 0.04 + curv_amt * 0.24;
    vec2 warped = c * (1.0 + vec2(c.y * c.y, c.x * c.x) * k);
    vec2 uv = warped * 0.5 + 0.5;

    // Rounded CRT glass corners + soft anti-aliased mask
    vec2 corner_box = abs(warped);
    float radius = 0.04 + curv_amt * 0.10;
    vec2 q = max(corner_box - (1.0 - radius), vec2(0.0));
    float corner_dist = length(q) - radius;
    float edge_mask = 1.0 - smoothstep(-0.012, 0.004, corner_dist);
    if (edge_mask <= 0.001 || any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) {
        fragColor = vec4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    vec2 pix = uv * base;
    vec2 p = floor(pix) + 0.5;
    vec2 f = fract(pix) - 0.5;
    float h_axis = rotated ? f.y : f.x;
    float v_axis = rotated ? f.x : f.y;

    // Cubic horizontal beam interpolation (sharp pixels with smooth CRT phosphor rolloff)
    float hx = h_axis * h_axis * h_axis * 4.0;
    vec2 sample_uv = rotated
        ? vec2(p.x / base.x, (p.y + hx * 0.40) / base.y)
        : vec2((p.x + hx * 0.40) / base.x, p.y / base.y);
    vec4 s = SampleColor(clamp(sample_uv, 0.0, 1.0));
    vec3 raw = s.rgb;

    // Linear-light beam scanlines (brighter lines bloom wider, darker lines stay crisp)
    vec3 lin = pow(max(raw, vec3(0.0)), vec3(2.2));
    float lum = dot(lin, vec3(0.299, 0.587, 0.114));
    float beam = exp(-v_axis * v_axis * mix(13.0, 5.5, lum));
    float scan = mix(0.28, 1.24, beam);

    // Subtle RGB phosphor triad mask
    float mx = mod(floor(rotated ? gl_FragCoord.y : gl_FragCoord.x), 3.0);
    vec3 mask = mx < 0.5 ? vec3(1.08, 0.93, 0.93)
              : mx < 1.5 ? vec3(0.93, 1.08, 0.93)
                         : vec3(0.93, 0.93, 1.08);

    // Gentle glass corner vignette
    float vig = 1.0 - dot(warped * warped, vec2(0.11 + curv_amt * 0.08));
    vec3 crt = pow(clamp(lin * scan * mask * clamp(vig, 0.65, 1.05), 0.0, 1.0), vec3(1.0 / 2.2));
    vec3 out_rgb = mix(raw, crt, strength);
    float out_a = s.a * edge_mask;
    fragColor = vec4(out_rgb * out_a, out_a);
}
)";

// 8: AMD FidelityFX Contrast Adaptive Sharpening (CAS, MIT License).
// 9-tap soft-min/soft-max local contrast adaptive sharpening & spatial upscaling.
constexpr std::string_view kFragAmdCas = R"(
void main() {
    vec2 src = max(pc.size_io.xy, vec2(1.0));
    vec2 inv = 1.0 / src;
    vec2 half_px = 0.5 * inv;
    vec2 lo = half_px;
    vec2 hi = vec2(1.0) - half_px;

    vec4 center = SampleColor(clamp(v_uv, lo, hi));
    vec3 c  = center.rgb;
    vec3 n  = SampleColor(clamp(v_uv + vec2( 0.0, -inv.y), lo, hi)).rgb;
    vec3 s  = SampleColor(clamp(v_uv + vec2( 0.0,  inv.y), lo, hi)).rgb;
    vec3 w  = SampleColor(clamp(v_uv + vec2(-inv.x,  0.0), lo, hi)).rgb;
    vec3 e  = SampleColor(clamp(v_uv + vec2( inv.x,  0.0), lo, hi)).rgb;
    vec3 nw = SampleColor(clamp(v_uv + vec2(-inv.x, -inv.y), lo, hi)).rgb;
    vec3 ne = SampleColor(clamp(v_uv + vec2( inv.x, -inv.y), lo, hi)).rgb;
    vec3 sw = SampleColor(clamp(v_uv + vec2(-inv.x,  inv.y), lo, hi)).rgb;
    vec3 se = SampleColor(clamp(v_uv + vec2( inv.x,  inv.y), lo, hi)).rgb;

    vec3 mn = min(min(min(n, s), min(e, w)), c);
    vec3 mn2 = min(mn, min(min(nw, ne), min(sw, se)));
    mn += mn2;

    vec3 mx = max(max(max(n, s), max(e, w)), c);
    vec3 mx2 = max(mx, max(max(nw, ne), max(sw, se)));
    mx += mx2;

    vec3 rcp_mx = 1.0 / max(mx, vec3(1e-5));
    vec3 amp = sqrt(clamp(min(mn, 2.0 - mx) * rcp_mx, 0.0, 1.0));
    float peak = -1.0 / mix(8.0, 5.0, clamp(pc.params.x, 0.0, 1.0));
    vec3 w_rgb = amp * peak;
    vec3 rcp_w = 1.0 / (1.0 + 4.0 * w_rgb);
    vec3 out_rgb = clamp((c + w_rgb * (n + s + e + w)) * rcp_w, 0.0, 1.0);
    fragColor = vec4(out_rgb * center.a, center.a);
}
)";

// 9: Qualcomm Snapdragon Game Super Resolution 1.0 (SGSR 1, BSD-3-Clause).
// Single-pass edge-directed Lanczos-2 spatial upscaling with anti-ringing and adaptive sharpening.
constexpr std::string_view kFragSgsr1 = R"(
float SgsrLuma(vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

float FastLanczos2(float x) {
    float wa = x - 4.0;
    float wb = x * wa - wa;
    wa *= wa;
    return wb * wa;
}

void main() {
    vec2 src = max(pc.size_io.xy, vec2(1.0));
    vec2 inv = 1.0 / src;
    vec2 lo = 0.5 * inv;
    vec2 hi = vec2(1.0) - lo;

    vec2 grid = v_uv * src - 0.5;
    vec2 base_px = floor(grid);
    vec2 f = clamp(grid - base_px, 0.0, 1.0);
    vec2 uv00 = (base_px + 0.5) * inv;

    vec4 s00 = SampleColor(clamp(uv00, lo, hi));
    vec4 s10 = SampleColor(clamp(uv00 + vec2(inv.x, 0.0), lo, hi));
    vec4 s01 = SampleColor(clamp(uv00 + vec2(0.0, inv.y), lo, hi));
    vec4 s11 = SampleColor(clamp(uv00 + inv, lo, hi));

    // Outer cross neighbors for directional edge estimation and sharpening
    vec3 s_n = SampleColor(clamp(v_uv + vec2(0.0, -inv.y), lo, hi)).rgb;
    vec3 s_s = SampleColor(clamp(v_uv + vec2(0.0,  inv.y), lo, hi)).rgb;
    vec3 s_w = SampleColor(clamp(v_uv + vec2(-inv.x, 0.0), lo, hi)).rgb;
    vec3 s_e = SampleColor(clamp(v_uv + vec2( inv.x, 0.0), lo, hi)).rgb;

    float l00 = SgsrLuma(s00.rgb);
    float l10 = SgsrLuma(s10.rgb);
    float l01 = SgsrLuma(s01.rgb);
    float l11 = SgsrLuma(s11.rgb);

    // Local gradient direction (perpendicular to edge)
    float gx = (l10 - l00) + (l11 - l01);
    float gy = (l01 - l00) + (l11 - l10);
    float grad_len = length(vec2(gx, gy));
    float edge_factor = smoothstep(0.02, 0.16, grad_len);
    vec2 dir = grad_len > 1e-4 ? vec2(gx, gy) / grad_len : vec2(0.0);

    // Project sub-texel offsets along the gradient to preserve sharp diagonal edges
    vec2 d00 = vec2(0.0, 0.0) - f;
    vec2 d10 = vec2(1.0, 0.0) - f;
    vec2 d01 = vec2(0.0, 1.0) - f;
    vec2 d11 = vec2(1.0, 1.0) - f;

    // Anisotropic stretch: gentle narrowing across gradient so 2x2 Lanczos weights never collapse
    float aniso = mix(1.0, 1.32, edge_factor);
    vec2 tang = vec2(-dir.y, dir.x);
    vec2 p00 = vec2(dot(d00, dir) * aniso, dot(d00, tang));
    vec2 p10 = vec2(dot(d10, dir) * aniso, dot(d10, tang));
    vec2 p01 = vec2(dot(d01, dir) * aniso, dot(d01, tang));
    vec2 p11 = vec2(dot(d11, dir) * aniso, dot(d11, tang));

    // Smooth Lanczos2 lobe over normalized distance (clamped to [0, 0.99] so edges stay smooth)
    float w00 = max(FastLanczos2(clamp(dot(p00, p00) * 0.5, 0.0, 0.99)), 1e-4);
    float w10 = max(FastLanczos2(clamp(dot(p10, p10) * 0.5, 0.0, 0.99)), 1e-4);
    float w01 = max(FastLanczos2(clamp(dot(p01, p01) * 0.5, 0.0, 0.99)), 1e-4);
    float w11 = max(FastLanczos2(clamp(dot(p11, p11) * 0.5, 0.0, 0.99)), 1e-4);
    float wsum = w00 + w10 + w01 + w11;

    vec3 bil = mix(mix(s00.rgb, s10.rgb, f.x), mix(s01.rgb, s11.rgb, f.x), f.y);
    float out_a = mix(mix(s00.a, s10.a, f.x), mix(s01.a, s11.a, f.x), f.y);
    vec3 recon = (s00.rgb * w00 + s10.rgb * w10 + s01.rgb * w01 + s11.rgb * w11) / wsum;

    // Anti-ringing clamp to the 2x2 neighborhood
    vec3 mn_q = min(min(s00.rgb, s10.rgb), min(s01.rgb, s11.rgb));
    vec3 mx_q = max(max(s00.rgb, s10.rgb), max(s01.rgb, s11.rgb));
    recon = clamp(recon, mn_q, mx_q);

    // Contrast-adaptive luma-attenuated sharpening (avoids UI text halos and dark/bright clipping)
    float sharp = clamp(pc.params.x, 0.0, 1.0);
    vec3 avg_cross = 0.25 * (s_n + s_s + s_w + s_e);
    vec3 detail = recon - avg_cross;
    vec3 mn_all = min(mn_q, min(min(s_n, s_s), min(s_w, s_e)));
    vec3 mx_all = max(mx_q, max(max(s_n, s_s), max(s_w, s_e)));
    vec3 amp = sqrt(clamp(min(mn_all, 1.0 - mx_all) / max(mx_all, vec3(1e-4)), 0.0, 1.0));
    float gain = sharp * mix(0.25, 0.55, edge_factor);
    vec3 out_rgb = clamp(recon + detail * amp * gain, mn_all, mx_all);
    fragColor = vec4(out_rgb * out_a, out_a);
}
)";

// Qualcomm Snapdragon Game Super Resolution 2 (SGSR 2) inspired temporal GPU upscaler (BSD 3-Clause
// core math: 9-tap FastLanczos spatial reconstruction + YCoCg 3x3 variance clipping + local
// gradient optical-flow motion compensation + luma instability rejection + RCAS sharpening).
constexpr std::string_view kFragSgsr2 = R"(
#version 450 core
precision highp float;

layout(set = 0, binding = 0) uniform sampler2D u_tex;
layout(set = 0, binding = 1) uniform sampler2D u_hist;
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 fragColor;

layout(push_constant) uniform PC {
    vec4 size_io;   // xy: src size, zw: dst size
    vec4 size_base; // xy: native console pixel size, z: cc_mode, w: has_history (0 or 1)
    vec4 params;    // x: sharpness (0..1), y: unused, z: preserve_alpha (0 or 1)
    vec4 uv_rect;   // xy: (left, top), zw: (right, bottom)
} pc;

vec3 ApplyColorCorrection(vec3 srgb) {
    int mode = int(pc.size_base.z + 0.5);
    if (mode <= 0) {
        return srgb;
    }
    vec3 lin = pow(max(srgb, vec3(0.0)), vec3(2.2));
    mat3 m;
    float lum = 1.0;
    if (mode == 1) {
        lum = 0.91;
        m = mat3(0.905, 0.100, 0.1575, 0.195, 0.650, 0.1425, -0.100, 0.250, 0.700);
    } else if (mode == 2) {
        lum = 0.94;
        m = mat3(0.788, 0.078, 0.000, 0.235, 0.706, 0.216, -0.023, 0.216, 0.784);
    } else if (mode == 3) {
        lum = 0.935;
        m = mat3(0.930, 0.025, 0.008, 0.140, 0.900, -0.030, -0.070, 0.075, 1.022);
    } else {
        lum = 0.905;
        m = mat3(0.835, 0.100, 0.105, 0.270, 0.6375, 0.175, -0.105, 0.2625, 0.720);
    }
    vec3 corr = clamp(m * (lin * lum), 0.0, 1.0);
    return pow(corr, vec3(1.0 / 2.2));
}

vec4 SampleCurr(vec2 uv) {
    vec2 mapped = mix(pc.uv_rect.xy, pc.uv_rect.zw, clamp(uv, vec2(0.0), vec2(1.0)));
    vec4 s = texture(u_tex, mapped);
    if (pc.params.z > 0.5) {
        vec3 rgb = s.a > 0.001 ? clamp(s.rgb / s.a, 0.0, 1.0) : vec3(0.0);
        return vec4(ApplyColorCorrection(rgb), s.a);
    }
    return vec4(ApplyColorCorrection(s.rgb), 1.0);
}

vec3 SampleHist(vec2 uv) {
    vec4 h = texture(u_hist, clamp(uv, vec2(0.0), vec2(1.0)));
    if (pc.params.z > 0.5) {
        return h.a > 0.001 ? clamp(h.rgb / h.a, 0.0, 1.0) : vec3(0.0);
    }
    return h.rgb;
}

vec3 RgbToYCoCg(vec3 c) {
    return vec3(
         0.25 * c.r + 0.5 * c.g + 0.25 * c.b,
         0.50 * c.r             - 0.50 * c.b,
        -0.25 * c.r + 0.5 * c.g - 0.25 * c.b);
}

vec3 YCoCgToRgb(vec3 ycc) {
    float t = ycc.x - ycc.z;
    return clamp(vec3(t + ycc.y, ycc.x + ycc.z, t - ycc.y), 0.0, 1.0);
}

// Fast approximate Lanczos-2 weight (SGSR 2 Pass 3 style)
float FastLanczos(float x2) {
    float a = clamp(1.0 - 0.25 * x2, 0.0, 1.0);
    float b = clamp(1.0 - 0.5625 * x2, 0.0, 1.0);
    return (25.0 / 16.0 * (0.4 * x2 - 1.0) * (0.4 * x2 - 1.0) - (25.0 / 16.0 - 1.0)) * a * a * b;
}

vec3 ClipYCoCgAABB(vec3 hist, vec3 mn, vec3 mx) {
    vec3 center = 0.5 * (mn + mx);
    vec3 extents = max(0.5 * (mx - mn), vec3(1e-4));
    vec3 offset = hist - center;
    vec3 unit = abs(offset / extents);
    float max_unit = max(unit.x, max(unit.y, unit.z));
    if (max_unit > 1.0) {
        return center + offset / max_unit;
    }
    return hist;
}

void main() {
    vec2 src_sz = max(pc.size_io.xy, vec2(1.0));
    vec2 dst_sz = max(pc.size_io.zw, vec2(1.0));
    vec2 inv_src = 1.0 / src_sz;
    vec2 inv_dst = 1.0 / dst_sz;

    // 1. 9-tap FastLanczos spatial reconstruction + YCoCg 3x3 variance statistics
    vec2 p = v_uv * src_sz - 0.5;
    vec2 base_p = floor(p);
    vec2 f = p - base_p;

    vec3 lanczos_sum = vec3(0.0);
    float weight_sum = 0.0;
    vec3 m1 = vec3(0.0);
    vec3 m2 = vec3(0.0);
    vec3 mn_rgb = vec3(1.0);
    vec3 mx_rgb = vec3(0.0);
    vec3 c_center = vec3(0.0);
    float out_a = 1.0;

    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            vec2 off = vec2(float(dx), float(dy));
            vec2 sample_uv = (base_p + off + 0.5) * inv_src;
            vec4 sc = SampleCurr(sample_uv);
            vec3 rgb = sc.rgb;
            if (dx == 0 && dy == 0) {
                c_center = rgb;
                out_a = sc.a;
            }
            vec2 d = off - f;
            float w = max(FastLanczos(dot(d, d)), 0.0);
            lanczos_sum += rgb * w;
            weight_sum += w;

            vec3 ycc = RgbToYCoCg(rgb);
            m1 += ycc;
            m2 += ycc * ycc;
            mn_rgb = min(mn_rgb, rgb);
            mx_rgb = max(mx_rgb, rgb);
        }
    }
    vec3 spatial = weight_sum > 1e-4 ? clamp(lanczos_sum / weight_sum, mn_rgb, mx_rgb) : c_center;

    // 2. Temporal accumulation with local Lucas-Kanade sub-pixel flow + YCoCg variance clipping
    vec3 resolved = spatial;
    if (pc.size_base.w > 0.5) {
        vec3 mean_ycc = m1 / 9.0;
        vec3 var_ycc = max(m2 / 9.0 - mean_ycc * mean_ycc, vec3(0.0));
        vec3 sigma = sqrt(var_ycc);

        // Local high-res gradient on previous history for sub-pixel pan compensation
        vec3 h_c = SampleHist(v_uv);
        vec3 h_l = SampleHist(v_uv - vec2(inv_dst.x, 0.0));
        vec3 h_r = SampleHist(v_uv + vec2(inv_dst.x, 0.0));
        vec3 h_u = SampleHist(v_uv - vec2(0.0, inv_dst.y));
        vec3 h_d = SampleHist(v_uv + vec2(0.0, inv_dst.y));

        const vec3 kLuma = vec3(0.299, 0.587, 0.114);
        float y_curr = dot(spatial, kLuma);
        float y_hist = dot(h_c, kLuma);
        float gx = 0.5 * (dot(h_r, kLuma) - dot(h_l, kLuma));
        float gy = 0.5 * (dot(h_d, kLuma) - dot(h_u, kLuma));
        float dt = y_curr - y_hist;
        float denom = gx * gx + gy * gy + 0.018;
        vec2 mv_px = clamp((-dt / denom) * vec2(gx, gy), vec2(-1.5), vec2(1.5));
        vec2 hist_uv = v_uv + mv_px * inv_src;
        vec3 hist_rgb = SampleHist(hist_uv);

        // Luma instability & scene-cut detection: tightens clamp & rejects disoccluded history
        float luma_diff = abs(y_curr - dot(hist_rgb, kLuma));
        float luma_tol = max(sigma.x * 1.35, 0.035);
        float instability = clamp((luma_diff - luma_tol * 0.5) / max(luma_tol * 2.0, 0.04), 0.0, 1.0);
        float gamma = mix(1.15, 0.65, instability);

        vec3 hist_ycc = RgbToYCoCg(hist_rgb);
        vec3 clipped_ycc = ClipYCoCgAABB(hist_ycc, mean_ycc - gamma * sigma,
                                         mean_ycc + gamma * sigma);
        vec3 clipped_rgb = YCoCgToRgb(clipped_ycc);

        // High temporal lock on static/slow sub-pixel detail; rapid convergence on motion/cuts
        float hist_weight = mix(0.80, 0.08, instability);
        if (luma_diff > 0.35) {
            hist_weight = 0.0;
        }
        resolved = mix(spatial, clipped_rgb, hist_weight);
    }

    // 3. Contrast-adaptive edge sharpening (RCAS/SGSR-style, halo-clamped to local neighborhood)
    float sharp = clamp(pc.params.x, 0.0, 1.0);
    if (sharp > 0.005) {
        vec3 avg_rgb = YCoCgToRgb(m1 / 9.0);
        vec3 detail = resolved - avg_rgb;
        vec3 amp = sqrt(clamp(min(mn_rgb, 1.0 - mx_rgb) / max(mx_rgb, vec3(1e-4)), 0.0, 1.0));
        resolved = clamp(resolved + detail * amp * (sharp * 0.55), mn_rgb, mx_rgb);
    }
    fragColor = vec4(resolved * out_a, out_a);
}
)";

std::string BuiltinFragSource(u32 index) {
    std::string s{kBuiltinFragHeader};
    switch (index) {
    case 0:
        s += kFragColorOnly;
        break;
    case 1:
        s += kFragDotMatrix;
        break;
    case 2:
        s += kFragLcd3x;
        break;
    case 3:
        s += kFragZfastLcd;
        break;
    case 4:
        s += kFragSimpleTexLcd;
        break;
    case 5:
        s += kFragCrtPi;
        break;
    case 6:
        s += kFragZfastCrt;
        break;
    case 7:
        s += kFragCrtGeom;
        break;
    case 8:
        s += kFragAmdCas;
        break;
    case 9:
        s += kFragSgsr1;
        break;
    default:
        s += kFragColorOnly;
        break;
    }
    return s;
}

std::string_view TrimView(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1);
    }
    return s;
}

std::string StripQuotes(std::string_view s) {
    s = TrimView(s);
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
        s.remove_prefix(1);
        s.remove_suffix(1);
    }
    return std::string(s);
}

std::filesystem::path PathFromUtf8(std::string_view utf8) {
    return std::filesystem::path(
        std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

std::string PathToUtf8(const std::filesystem::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string LowerExt(const std::filesystem::path& p) {
    std::string ext = PathToUtf8(p.extension());
    for (char& ch : ext) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return ext;
}

std::string ReadTextFile(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        return {};
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// RetroArch standard fullscreen quad vertex (Position = [0..1, 0..1, 0, 1], TexCoord = [0..1, 0..1]).
struct SlangQuadVertex {
    float pos[4];
    float uv[2];
};

constexpr std::array<SlangQuadVertex, 6> kSlangQuad = {{
    {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}},
    {{1.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}},
    {{1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f}},
    {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}},
    {{1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f}},
    {{0.0f, 1.0f, 0.0f, 1.0f}, {0.0f, 1.0f}},
}};

// Column-major ortho(0, 1, 0, 1, -1, 1) matching RetroArch's Vulkan MVP matrix.
constexpr std::array<float, 16> kOrthoMvp = {
    2.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 2.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 1.0f, 0.0f,
   -1.0f,-1.0f, 0.0f, 1.0f,
};

void ParseBlockMembers(std::string_view block_body, std::vector<std::string>& out_members) {
    std::size_t pos = 0;
    while (pos < block_body.size()) {
        const std::size_t semi = block_body.find(';', pos);
        if (semi == std::string_view::npos) {
            break;
        }
        std::string_view stmt = TrimView(block_body.substr(pos, semi - pos));
        pos = semi + 1;
        // Strip single-line comments inside the block
        while (stmt.rfind("//", 0) == 0) {
            const auto nl = stmt.find('\n');
            if (nl == std::string_view::npos) {
                stmt = {};
                break;
            }
            stmt = TrimView(stmt.substr(nl + 1));
        }
        if (stmt.empty()) {
            continue;
        }
        // Last identifier token before ';' is the member name
        const auto sp = stmt.find_last_of(" \t\r\n");
        if (sp != std::string_view::npos) {
            std::string name(TrimView(stmt.substr(sp + 1)));
            if (!name.empty()) {
                out_members.push_back(std::move(name));
            }
        }
    }
}

void PackMemberBlock(const std::vector<std::string>& members,
                     const std::unordered_map<std::string, float>& param_map,
                     const std::array<float, 4>& src_sz, const std::array<float, 4>& orig_sz,
                     const std::array<float, 4>& out_sz, u32 frame_count,
                     std::vector<u8>& buf) {
    buf.clear();
    const auto align_to = [&](std::size_t a) {
        while (buf.size() % a != 0) {
            buf.push_back(0);
        }
    };
    const auto push_bytes = [&](const void* ptr, std::size_t n) {
        const auto* b = static_cast<const u8*>(ptr);
        buf.insert(buf.end(), b, b + n);
    };
    for (const std::string& m : members) {
        if (m == "MVP") {
            align_to(16);
            push_bytes(kOrthoMvp.data(), sizeof(kOrthoMvp));
        } else if (m == "SourceSize") {
            align_to(16);
            push_bytes(src_sz.data(), sizeof(src_sz));
        } else if (m == "OriginalSize") {
            align_to(16);
            push_bytes(orig_sz.data(), sizeof(orig_sz));
        } else if (m == "OutputSize" || m == "FinalViewportSize") {
            align_to(16);
            push_bytes(out_sz.data(), sizeof(out_sz));
        } else if (m == "FrameCount") {
            align_to(4);
            push_bytes(&frame_count, sizeof(frame_count));
        } else if (m == "FrameDirection") {
            align_to(4);
            const s32 dir = 1;
            push_bytes(&dir, sizeof(dir));
        } else {
            align_to(4);
            const auto it = param_map.find(m);
            const float v = it != param_map.end() ? it->second : 0.0f;
            push_bytes(&v, sizeof(v));
        }
    }
    align_to(16);
}

} // namespace

SlangPresetSpec ParseSlangPresetFile(const std::filesystem::path& path) {
    SlangPresetSpec spec{};
    const std::string ext = LowerExt(path);
    if (ext == ".slang") {
        spec.passes.push_back({PathToUtf8(path), true});
        return spec;
    }
    if (ext != ".slangp") {
        return spec;
    }
    const std::string text = ReadTextFile(path);
    if (text.empty()) {
        return spec;
    }
    const std::filesystem::path base_dir = path.parent_path();
    std::unordered_map<std::string, std::string> kv;
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        // Strip '#' comments outside quotes
        bool in_q = false;
        for (std::size_t i = 0; i < line.size(); ++i) {
            if (line[i] == '"') {
                in_q = !in_q;
            } else if (line[i] == '#' && !in_q) {
                line.resize(i);
                break;
            }
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key(TrimView(std::string_view(line).substr(0, eq)));
        const std::string val = StripQuotes(std::string_view(line).substr(eq + 1));
        if (!key.empty()) {
            kv[key] = val;
        }
    }
    int num_shaders = 0;
    if (const auto it = kv.find("shaders"); it != kv.end()) {
        try {
            num_shaders = std::clamp(std::stoi(it->second), 0, 8);
        } catch (...) {
            num_shaders = 0;
        }
    }
    for (int i = 0; i < num_shaders; ++i) {
        const std::string skey = "shader" + std::to_string(i);
        const auto it = kv.find(skey);
        if (it == kv.end() || it->second.empty()) {
            continue;
        }
        const std::filesystem::path resolved = (base_dir / PathFromUtf8(it->second)).lexically_normal();
        bool linear = true;
        if (const auto fl = kv.find("filter_linear" + std::to_string(i)); fl != kv.end()) {
            linear = (fl->second == "true" || fl->second == "1");
        }
        spec.passes.push_back({PathToUtf8(resolved), linear});
    }
    // Parse numeric parameter overrides (any key not starting with shader/filter_/scale_/etc.)
    for (const auto& [k, v] : kv) {
        if (k == "shaders" || k == "textures" || k.rfind("shader", 0) == 0 ||
            k.rfind("filter_", 0) == 0 || k.rfind("scale_", 0) == 0 || k.rfind("wrap_", 0) == 0 ||
            k.rfind("mipmap_", 0) == 0 || k.rfind("float_", 0) == 0 || k.rfind("srgb_", 0) == 0 ||
            k.rfind("alias", 0) == 0) {
            continue;
        }
        try {
            std::size_t idx = 0;
            const float f = std::stof(v, &idx);
            if (idx > 0) {
                spec.param_overrides[k] = f;
            }
        } catch (...) {
        }
    }
    return spec;
}

SlangSplitResult SplitSlangSource(std::string_view source,
                                  const std::unordered_map<std::string, float>& overrides) {
    SlangSplitResult res{};
    enum class Stage { Common, Vertex, Fragment };
    Stage stage = Stage::Common;

    std::string common_buf;
    std::string vert_buf;
    std::string frag_buf;
    bool has_original = false;

    std::size_t pos = 0;
    while (pos <= source.size()) {
        const std::size_t nl = source.find('\n', pos);
        std::string_view line = source.substr(pos, nl == std::string_view::npos ? source.size() - pos : nl - pos);
        pos = nl == std::string_view::npos ? source.size() + 1 : nl + 1;
        std::string_view trimmed = TrimView(line);

        if (trimmed.rfind("#pragma ", 0) == 0) {
            std::string_view rest = TrimView(trimmed.substr(8));
            if (rest.rfind("stage ", 0) == 0) {
                std::string_view st = TrimView(rest.substr(6));
                if (st == "vertex") {
                    stage = Stage::Vertex;
                } else if (st == "fragment") {
                    stage = Stage::Fragment;
                }
            } else if (rest.rfind("parameter ", 0) == 0) {
                // #pragma parameter NAME "Description" default min max [step]
                std::string_view p = TrimView(rest.substr(10));
                const auto sp = p.find_first_of(" \t");
                if (sp != std::string_view::npos) {
                    const std::string pname(p.substr(0, sp));
                    const auto q1 = p.find('"', sp);
                    const auto q2 = q1 != std::string_view::npos ? p.find('"', q1 + 1) : std::string_view::npos;
                    if (q2 != std::string_view::npos) {
                        std::string_view nums = TrimView(p.substr(q2 + 1));
                        try {
                            float def_val = std::stof(std::string(nums));
                            if (const auto ov = overrides.find(pname); ov != overrides.end()) {
                                def_val = ov->second;
                            }
                            res.params.emplace_back(pname, def_val);
                        } catch (...) {
                        }
                    }
                }
            }
            continue; // strip all #pragma lines (format, name, parameter, stage)
        }

        // Track sampler binding numbers for Source / Original
        if (trimmed.find("sampler2D") != std::string_view::npos &&
            trimmed.find("binding") != std::string_view::npos) {
            const auto bp = trimmed.find("binding");
            const auto eq = trimmed.find('=', bp);
            if (eq != std::string_view::npos) {
                try {
                    const u32 b = static_cast<u32>(std::stoul(std::string(TrimView(trimmed.substr(eq + 1)))));
                    if (trimmed.find("Source") != std::string_view::npos) {
                        res.source_binding = b;
                    } else if (trimmed.find("OriginalHistory") != std::string_view::npos) {
                        if (!has_original) { // no history is kept: this frame's picture
                            res.original_binding = b;
                        }
                    } else if (trimmed.find("Original") != std::string_view::npos) {
                        res.original_binding = b;
                        has_original = true;
                    }
                } catch (...) {
                }
            }
        }

        auto& dst = stage == Stage::Common ? common_buf : (stage == Stage::Vertex ? vert_buf : frag_buf);
        dst.append(line);
        dst.push_back('\n');
    }

    // Parse push_constant and binding-0 UBO member layouts from common + stage sources
    const std::string combined = common_buf + "\n" + vert_buf + "\n" + frag_buf;
    if (const auto pc_at = combined.find("push_constant"); pc_at != std::string::npos) {
        const auto lb = combined.find('{', pc_at);
        const auto rb = lb != std::string::npos ? combined.find('}', lb) : std::string::npos;
        if (rb != std::string::npos) {
            res.has_push = true;
            ParseBlockMembers(std::string_view(combined).substr(lb + 1, rb - lb - 1), res.push_members);
        }
    }
    if (const auto ubo_at = combined.find("std140"); ubo_at != std::string::npos) {
        const auto u_kw = combined.find("uniform", ubo_at);
        const auto lb = u_kw != std::string::npos ? combined.find('{', u_kw) : std::string::npos;
        const auto rb = lb != std::string::npos ? combined.find('}', lb) : std::string::npos;
        if (rb != std::string::npos) {
            res.has_ubo = true;
            ParseBlockMembers(std::string_view(combined).substr(lb + 1, rb - lb - 1), res.ubo_members);
        }
    }

    res.vertex_glsl = common_buf + vert_buf;
    res.fragment_glsl = common_buf + frag_buf;
    return res;
}

std::array<float, 4> PassUvRect(const Common::Rectangle<float>& texcoords) {
    return {texcoords.top, texcoords.left, texcoords.bottom, texcoords.right};
}

std::vector<u32> UsedBindings(std::span<const u32> spv) {
    constexpr u32 kOpFunctionCall = 57, kOpLoad = 61, kOpAccessChain = 65,
                  kOpInBoundsAccessChain = 66, kOpDecorate = 71, kDecorationBinding = 33;
    std::unordered_map<u32, u32> bindings; // variable -> binding
    std::vector<u32> used;
    const auto use = [&](u32 id) {
        if (const auto it = bindings.find(id); it != bindings.end()) {
            used.push_back(it->second);
        }
    };
    // The decorations come before the code
    for (std::size_t at = 5; at < spv.size();) {
        const std::size_t words = spv[at] >> 16;
        const u32 op = spv[at] & 0xffffu;
        if (words == 0 || at + words > spv.size()) {
            break;
        }
        if (op == kOpDecorate && words >= 4 && spv[at + 2] == kDecorationBinding) {
            bindings[spv[at + 1]] = spv[at + 3];
        } else if ((op == kOpLoad || op == kOpAccessChain || op == kOpInBoundsAccessChain) &&
                   words >= 4) {
            use(spv[at + 3]);
        } else if (op == kOpFunctionCall) { // a sampler handed to a function
            for (std::size_t i = 4; i < words; i++) {
                use(spv[at + i]);
            }
        }
        at += words;
    }
    std::sort(used.begin(), used.end());
    used.erase(std::unique(used.begin(), used.end()), used.end());
    return used;
}

std::pair<u32, u32> PostProcessOutputSize(u32 base_w, u32 base_h, u32 src_w, u32 src_h,
                                          PostShaderId shader) {
    if (shader == PostShaderId::Off) {
        return {src_w, src_h};
    }
    const u32 bw = base_w > 0 ? base_w : src_w;
    const u32 bh = base_h > 0 ? base_h : src_h;
    u32 w = std::max(src_w, bw * 4u);
    u32 h = std::max(src_h, bh * 4u);
    // Cap output target at 1600x1200 to keep per-eye GPU budget < 0.3 ms on mobile GPUs
    const u32 cap_w = w >= h ? 1600u : 1200u;
    const u32 cap_h = w >= h ? 1200u : 1600u;
    if (w > cap_w || h > cap_h) {
        const float s = std::min(static_cast<float>(cap_w) / static_cast<float>(w),
                                 static_cast<float>(cap_h) / static_cast<float>(h));
        w = std::max(1u, static_cast<u32>(std::round(static_cast<float>(w) * s)));
        h = std::max(1u, static_cast<u32>(std::round(static_cast<float>(h) * s)));
    }
    return {w, h};
}

u32 SuperResScale(u32 res_scale, SuperResMode mode) {
    if (mode == SuperResMode::Off || res_scale == 0) {
        return res_scale;
    }
    switch (res_scale) {
    case 1:
        return 2;
    case 2:
        return 4;
    case 3:
        return 5;
    case 4:
    case 5:
        return 6;
    default:
        return res_scale;
    }
}

std::pair<u32, u32> SuperResOutputSize(u32 base_w, u32 base_h, u32 src_w, u32 src_h,
                                       SuperResMode mode) {
    if (mode == SuperResMode::Off || src_w == 0 || src_h == 0) {
        return {src_w, src_h};
    }
    const u32 bw = base_w > 0 ? base_w : src_w;
    const u32 bh = base_h > 0 ? base_h : src_h;
    if (bw > 0 && bh > 0 && src_w % bw == 0 && src_h % bh == 0 && (src_w / bw) == (src_h / bh)) {
        const u32 out_scale = SuperResScale(src_w / bw, mode);
        return {bw * out_scale, bh * out_scale};
    }
    const bool low_res = src_w <= bw * 2u && src_h <= bh * 2u;
    const float mult = low_res ? 2.0f : 1.5f;
    u32 w = std::max(src_w, static_cast<u32>(std::round(static_cast<float>(src_w) * mult)));
    u32 h = std::max(src_h, static_cast<u32>(std::round(static_cast<float>(src_h) * mult)));
    const u32 cap_w = src_w >= src_h ? 2400u : 1440u;
    const u32 cap_h = src_w >= src_h ? 1440u : 2400u;
    if (w > cap_w || h > cap_h) {
        const float s = std::min(static_cast<float>(cap_w) / static_cast<float>(w),
                                 static_cast<float>(cap_h) / static_cast<float>(h));
        w = std::max(src_w, static_cast<u32>(std::round(static_cast<float>(w) * s)));
        h = std::max(src_h, static_cast<u32>(std::round(static_cast<float>(h) * s)));
    }
    return {w, h};
}

std::string SuperResFragSource(SuperResMode mode) {
    if (mode == SuperResMode::AmdCas) {
        return BuiltinFragSource(8);
    }
    if (mode == SuperResMode::Sgsr1) {
        return BuiltinFragSource(9);
    }
    if (mode == SuperResMode::Sgsr2) {
        return std::string{kFragSgsr2};
    }
    return BuiltinFragSource(0);
}

struct PostProcess::CustomPass {
    static constexpr u32 kUboSlots = 16;

    SlangSplitResult meta;
    std::unordered_map<std::string, float> param_map;
    bool filter_linear = true;
    vk::UniqueShaderModule vert;
    vk::UniqueShaderModule frag;
    std::unique_ptr<DescriptorHeap> desc_heap;
    vk::UniquePipelineLayout pipe_layout;
    vk::UniquePipeline pipeline;
    vk::Buffer ubo_buf{};
    VmaAllocation ubo_alloc{};
    u8* ubo_mapped = nullptr;
    std::size_t ubo_size = 0;
    std::size_t ubo_stride = 0;
    u32 ubo_slot = 0;
};

struct PostProcess::CustomChain {
    const Instance* instance = nullptr;
    std::vector<CustomPass> passes;
    vk::Buffer quad_vb{};
    VmaAllocation quad_alloc{};
    // Cached ping-pong intermediate targets keyed by (w, h) so 3DS Top & Bottom screens do not
    // recreate targets on every frame.
    struct Target {
        vk::Image image{};
        VmaAllocation alloc{};
        vk::ImageView view{};
        vk::Framebuffer fb{};
    };
    struct PingPair {
        u32 w = 0, h = 0;
        std::array<Target, 2> targets{};
    };
    std::vector<PingPair> ping_cache;

    void DestroyTargets() {
        if (!instance) {
            return;
        }
        const vk::Device dev = instance->GetDevice();
        for (auto& pair : ping_cache) {
            for (auto& t : pair.targets) {
                if (t.fb) {
                    dev.destroyFramebuffer(t.fb);
                    t.fb = nullptr;
                }
                if (t.view) {
                    dev.destroyImageView(t.view);
                    t.view = nullptr;
                }
                if (t.image) {
                    vmaDestroyImage(instance->GetAllocator(), t.image, t.alloc);
                    t.image = nullptr;
                    t.alloc = {};
                }
            }
        }
        ping_cache.clear();
    }

    ~CustomChain() {
        if (!instance) {
            return;
        }
        DestroyTargets();
        for (auto& p : passes) {
            if (p.ubo_buf) {
                vmaDestroyBuffer(instance->GetAllocator(), p.ubo_buf, p.ubo_alloc);
                p.ubo_buf = nullptr;
            }
        }
        if (quad_vb) {
            vmaDestroyBuffer(instance->GetAllocator(), quad_vb, quad_alloc);
            quad_vb = nullptr;
        }
    }
};

PostProcess::PostProcess(const Instance& instance_, Scheduler& scheduler_,
                         DescriptorUpdateQueue& update_queue_)
    : instance{instance_}, scheduler{scheduler_}, update_queue{update_queue_} {
    const vk::Device device = instance.GetDevice();
    heap = std::make_unique<DescriptorHeap>(instance, scheduler.GetMasterSemaphore(),
                                            kBuiltinBindings, 32);
    const vk::PushConstantRange push_range{
        .stageFlags = vk::ShaderStageFlagBits::eFragment,
        .offset = 0,
        .size = sizeof(BuiltinPush),
    };
    const vk::DescriptorSetLayout set_layout = heap->Layout();
    layout = device.createPipelineLayoutUnique({
        .setLayoutCount = 1,
        .pSetLayouts = &set_layout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &push_range,
    });

    const vk::AttachmentDescription attachment{
        .format = vk::Format::eR8G8B8A8Unorm,
        .samples = vk::SampleCountFlagBits::e1,
        .loadOp = vk::AttachmentLoadOp::eDontCare,
        .storeOp = vk::AttachmentStoreOp::eStore,
        .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
        .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
        .initialLayout = vk::ImageLayout::eUndefined,
        .finalLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
    };
    const vk::AttachmentReference color_ref{
        .attachment = 0,
        .layout = vk::ImageLayout::eColorAttachmentOptimal,
    };
    const vk::SubpassDescription subpass{
        .pipelineBindPoint = vk::PipelineBindPoint::eGraphics,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color_ref,
    };
    const std::array dependencies = {
        vk::SubpassDependency{
            .srcSubpass = VK_SUBPASS_EXTERNAL,
            .dstSubpass = 0,
            .srcStageMask = vk::PipelineStageFlagBits::eFragmentShader |
                            vk::PipelineStageFlagBits::eColorAttachmentOutput |
                            vk::PipelineStageFlagBits::eTransfer,
            .dstStageMask = vk::PipelineStageFlagBits::eFragmentShader |
                            vk::PipelineStageFlagBits::eColorAttachmentOutput,
            .srcAccessMask = vk::AccessFlagBits::eShaderRead |
                             vk::AccessFlagBits::eColorAttachmentWrite |
                             vk::AccessFlagBits::eTransferWrite,
            .dstAccessMask = vk::AccessFlagBits::eShaderRead |
                             vk::AccessFlagBits::eColorAttachmentWrite,
        },
        vk::SubpassDependency{
            .srcSubpass = 0,
            .dstSubpass = VK_SUBPASS_EXTERNAL,
            .srcStageMask = vk::PipelineStageFlagBits::eColorAttachmentOutput,
            .dstStageMask = vk::PipelineStageFlagBits::eFragmentShader,
            .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
            .dstAccessMask = vk::AccessFlagBits::eShaderRead,
        },
    };
    render_pass = device.createRenderPassUnique({
        .attachmentCount = 1,
        .pAttachments = &attachment,
        .subpassCount = 1,
        .pSubpasses = &subpass,
        .dependencyCount = static_cast<u32>(dependencies.size()),
        .pDependencies = dependencies.data(),
    });

    const auto make_sampler = [&](vk::Filter f) {
        return device.createSamplerUnique({
            .magFilter = f,
            .minFilter = f,
            .mipmapMode = vk::SamplerMipmapMode::eNearest,
            .addressModeU = vk::SamplerAddressMode::eClampToEdge,
            .addressModeV = vk::SamplerAddressMode::eClampToEdge,
            .maxAnisotropy = 1.0f,
            .minLod = 0.0f,
            .maxLod = 0.0f,
        });
    };
    linear_sampler = make_sampler(vk::Filter::eLinear);
    nearest_sampler = make_sampler(vk::Filter::eNearest);
    builtin_vert =
        vk::UniqueShaderModule{Compile(kBuiltinVert, vk::ShaderStageFlagBits::eVertex, device), device};
}

PostProcess::~PostProcess() {
    if (custom_chain || sgsr2_pipeline) {
        scheduler.Finish();
        custom_chain.reset();
        DestroySgsr2History();
    } else {
        DestroySgsr2History();
    }
}

void PostProcess::DestroySgsr2History() {
    const vk::Device device = instance.GetDevice();
    for (Sgsr2History& h : sgsr2_history) {
        if (h.view) {
            device.destroyImageView(h.view);
        }
        if (h.image) {
            vmaDestroyImage(instance.GetAllocator(), h.image, h.alloc);
        }
        h = {};
    }
}

PostProcess::Sgsr2History& PostProcess::EnsureSgsr2History(u32 slot, u32 width, u32 height) {
    Sgsr2History& h = sgsr2_history[slot % kSgsr2Slots];
    if (h.image && h.width == width && h.height == height) {
        return h;
    }
    const vk::Device device = instance.GetDevice();
    if (h.image) {
        scheduler.Finish();
        if (h.view) {
            device.destroyImageView(h.view);
        }
        vmaDestroyImage(instance.GetAllocator(), h.image, h.alloc);
        h = {};
    }
    const vk::ImageCreateInfo ci{
        .imageType = vk::ImageType::e2D,
        .format = vk::Format::eR8G8B8A8Unorm,
        .extent = {width, height, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
        .usage = vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst,
        .initialLayout = vk::ImageLayout::eUndefined,
    };
    const VmaAllocationCreateInfo ai{.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    VkImage raw{};
    const VkImageCreateInfo raw_ci = static_cast<VkImageCreateInfo>(ci);
    if (vmaCreateImage(instance.GetAllocator(), &raw_ci, &ai, &raw, &h.alloc, nullptr) ==
        VK_SUCCESS) {
        h.image = vk::Image{raw};
        h.view = device.createImageView({
            .image = h.image,
            .viewType = vk::ImageViewType::e2D,
            .format = vk::Format::eR8G8B8A8Unorm,
            .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
        });
        h.width = width;
        h.height = height;
        h.valid = false;
    }
    return h;
}

vk::Pipeline PostProcess::Sgsr2Pipeline() {
    if (sgsr2_failed) {
        return nullptr;
    }
    if (sgsr2_pipeline) {
        return *sgsr2_pipeline;
    }
    const vk::Device device = instance.GetDevice();
    sgsr2_heap = std::make_unique<DescriptorHeap>(instance, scheduler.GetMasterSemaphore(),
                                                  kSgsr2Bindings, 32);
    const vk::PushConstantRange push_range{
        .stageFlags = vk::ShaderStageFlagBits::eFragment,
        .offset = 0,
        .size = sizeof(BuiltinPush),
    };
    const vk::DescriptorSetLayout set_layout = sgsr2_heap->Layout();
    sgsr2_layout = device.createPipelineLayoutUnique({
        .setLayoutCount = 1,
        .pSetLayouts = &set_layout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &push_range,
    });
    sgsr2_frag = vk::UniqueShaderModule{
        Compile(kFragSgsr2, vk::ShaderStageFlagBits::eFragment, device), device};
    if (!sgsr2_frag) {
        sgsr2_failed = true;
        return nullptr;
    }
    const std::array stages = {
        vk::PipelineShaderStageCreateInfo{
            .stage = vk::ShaderStageFlagBits::eVertex,
            .module = *builtin_vert,
            .pName = "main",
        },
        vk::PipelineShaderStageCreateInfo{
            .stage = vk::ShaderStageFlagBits::eFragment,
            .module = *sgsr2_frag,
            .pName = "main",
        },
    };
    const vk::PipelineVertexInputStateCreateInfo vertex_input{};
    const vk::PipelineInputAssemblyStateCreateInfo input_assembly{
        .topology = vk::PrimitiveTopology::eTriangleList,
    };
    const vk::PipelineViewportStateCreateInfo viewport_state{
        .viewportCount = 1,
        .scissorCount = 1,
    };
    const vk::PipelineRasterizationStateCreateInfo rasterizer{
        .polygonMode = vk::PolygonMode::eFill,
        .cullMode = vk::CullModeFlagBits::eNone,
        .frontFace = vk::FrontFace::eClockwise,
        .lineWidth = 1.0f,
    };
    const vk::PipelineMultisampleStateCreateInfo multisampling{
        .rasterizationSamples = vk::SampleCountFlagBits::e1,
    };
    const vk::PipelineColorBlendAttachmentState blend_attachment{
        .blendEnable = false,
        .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                          vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA,
    };
    const vk::PipelineColorBlendStateCreateInfo color_blending{
        .attachmentCount = 1,
        .pAttachments = &blend_attachment,
    };
    const std::array dynamic_states = {vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    const vk::PipelineDynamicStateCreateInfo dynamic_info{
        .dynamicStateCount = static_cast<u32>(dynamic_states.size()),
        .pDynamicStates = dynamic_states.data(),
    };
    auto res = device.createGraphicsPipelineUnique(
        nullptr,
        vk::GraphicsPipelineCreateInfo{
            .stageCount = static_cast<u32>(stages.size()),
            .pStages = stages.data(),
            .pVertexInputState = &vertex_input,
            .pInputAssemblyState = &input_assembly,
            .pViewportState = &viewport_state,
            .pRasterizationState = &rasterizer,
            .pMultisampleState = &multisampling,
            .pColorBlendState = &color_blending,
            .pDynamicState = &dynamic_info,
            .layout = *sgsr2_layout,
            .renderPass = *render_pass,
            .subpass = 0,
        });
    if (res.result != vk::Result::eSuccess) {
        sgsr2_failed = true;
        return nullptr;
    }
    sgsr2_pipeline = std::move(res.value);
    return *sgsr2_pipeline;
}

vk::Framebuffer PostProcess::MakeFramebuffer(vk::ImageView view, u32 width, u32 height) {
    return instance.GetDevice().createFramebuffer({
        .renderPass = *render_pass,
        .attachmentCount = 1,
        .pAttachments = &view,
        .width = width,
        .height = height,
        .layers = 1,
    });
}

vk::Pipeline PostProcess::BuiltinPipeline(u32 index) {
    if (index >= kBuiltinCount || builtin_failed[index]) {
        return nullptr;
    }
    if (builtin_pipelines[index]) {
        return *builtin_pipelines[index];
    }
    const vk::Device device = instance.GetDevice();
    builtin_frags[index] = vk::UniqueShaderModule{
        Compile(BuiltinFragSource(index), vk::ShaderStageFlagBits::eFragment, device), device};
    if (!builtin_frags[index]) {
        builtin_failed[index] = true;
        return nullptr;
    }
    const std::array stages = {
        vk::PipelineShaderStageCreateInfo{
            .stage = vk::ShaderStageFlagBits::eVertex, .module = *builtin_vert, .pName = "main"},
        vk::PipelineShaderStageCreateInfo{.stage = vk::ShaderStageFlagBits::eFragment,
                                          .module = *builtin_frags[index],
                                          .pName = "main"},
    };
    const vk::PipelineVertexInputStateCreateInfo vi{};
    const vk::PipelineInputAssemblyStateCreateInfo ia{
        .topology = vk::PrimitiveTopology::eTriangleList};
    const vk::PipelineViewportStateCreateInfo vp{.viewportCount = 1, .scissorCount = 1};
    const vk::PipelineRasterizationStateCreateInfo rs{
        .polygonMode = vk::PolygonMode::eFill,
        .cullMode = vk::CullModeFlagBits::eNone,
        .frontFace = vk::FrontFace::eClockwise,
        .lineWidth = 1.0f,
    };
    const vk::PipelineMultisampleStateCreateInfo ms{
        .rasterizationSamples = vk::SampleCountFlagBits::e1};
    const vk::PipelineColorBlendAttachmentState blend{
        .blendEnable = false,
        .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                          vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA,
    };
    const vk::PipelineColorBlendStateCreateInfo cb{.attachmentCount = 1, .pAttachments = &blend};
    const std::array dyn_states = {vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    const vk::PipelineDynamicStateCreateInfo dyn{
        .dynamicStateCount = static_cast<u32>(dyn_states.size()),
        .pDynamicStates = dyn_states.data(),
    };
    auto res = device.createGraphicsPipelineUnique(
        nullptr, {
                     .stageCount = static_cast<u32>(stages.size()),
                     .pStages = stages.data(),
                     .pVertexInputState = &vi,
                     .pInputAssemblyState = &ia,
                     .pViewportState = &vp,
                     .pRasterizationState = &rs,
                     .pMultisampleState = &ms,
                     .pColorBlendState = &cb,
                     .pDynamicState = &dyn,
                     .layout = *layout,
                     .renderPass = *render_pass,
                     .subpass = 0,
                 });
    if (res.result != vk::Result::eSuccess) {
        builtin_failed[index] = true;
        return nullptr;
    }
    builtin_pipelines[index] = std::move(res.value);
    return *builtin_pipelines[index];
}

bool PostProcess::LoadCustomChain(std::string_view path) {
    if (path == loaded_custom_path) {
        return !custom_failed && custom_chain != nullptr;
    }
    loaded_custom_path = std::string(path);
    custom_failed = false;
    if (custom_chain) {
        scheduler.Finish();
        custom_chain.reset();
    }
    if (path.empty()) {
        custom_failed = true;
        return false;
    }

    const std::filesystem::path fs_path = PathFromUtf8(path);
    const SlangPresetSpec preset = ParseSlangPresetFile(fs_path);
    if (preset.passes.empty()) {
        LOG_WARNING(Render_Vulkan, "PostProcess: no shader passes found in {}", path);
        custom_failed = true;
        return false;
    }

    auto chain = std::make_unique<CustomChain>();
    chain->instance = &instance;
    const vk::Device device = instance.GetDevice();

    // Create shared fullscreen quad vertex buffer
    {
        const vk::BufferCreateInfo bi{
            .size = sizeof(kSlangQuad),
            .usage = vk::BufferUsageFlagBits::eVertexBuffer,
        };
        const VmaAllocationCreateInfo ai{
            .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                     VMA_ALLOCATION_CREATE_MAPPED_BIT,
            .usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
        };
        VkBuffer raw{};
        VmaAllocationInfo info{};
        const VkBufferCreateInfo raw_bi = static_cast<VkBufferCreateInfo>(bi);
        if (vmaCreateBuffer(instance.GetAllocator(), &raw_bi, &ai, &raw, &chain->quad_alloc,
                            &info) != VK_SUCCESS) {
            custom_failed = true;
            return false;
        }
        chain->quad_vb = vk::Buffer{raw};
        std::memcpy(info.pMappedData, kSlangQuad.data(), sizeof(kSlangQuad));
        vmaFlushAllocation(instance.GetAllocator(), chain->quad_alloc, 0, sizeof(kSlangQuad));
    }

    for (const SlangPassSpec& pass_spec : preset.passes) {
        const std::filesystem::path sp = PathFromUtf8(pass_spec.shader_path);
        const std::string src = ReadTextFile(sp);
        if (src.empty()) {
            LOG_WARNING(Render_Vulkan, "PostProcess: could not read {}", pass_spec.shader_path);
            custom_failed = true;
            return false;
        }
        SlangSplitResult split = SplitSlangSource(src, preset.param_overrides);
        std::string err;
        const std::string inc_dir = PathToUtf8(sp.parent_path());
        const auto vert_spv = CompileGLSLWithInclude(split.vertex_glsl, vk::ShaderStageFlagBits::eVertex,
                                                     inc_dir, &err);
        const auto frag_spv = CompileGLSLWithInclude(split.fragment_glsl, vk::ShaderStageFlagBits::eFragment,
                                                     inc_dir, &err);
        if (vert_spv.empty() || frag_spv.empty()) {
            LOG_WARNING(Render_Vulkan, "PostProcess: failed to compile {}", pass_spec.shader_path);
            custom_failed = true;
            return false;
        }

        // A texture this chain doesn't have (a lookup table, another pass's picture): a pipeline
        // whose layout lacks a binding its shader reads is not allowed, and can crash the driver
        for (const auto* spv : {&vert_spv, &frag_spv}) {
            for (const u32 binding : UsedBindings(*spv)) {
                if (binding != split.source_binding && binding != split.original_binding &&
                    !(split.has_ubo && binding == split.ubo_binding)) {
                    LOG_WARNING(Render_Vulkan,
                                "PostProcess: {} reads binding {}, which isn't supported",
                                pass_spec.shader_path, binding);
                    custom_failed = true;
                    return false;
                }
            }
        }

        CustomPass pass{};
        pass.filter_linear = pass_spec.filter_linear;
        for (const auto& [k, v] : split.params) {
            pass.param_map[k] = v;
        }
        pass.meta = std::move(split);
        pass.vert = vk::UniqueShaderModule{CompileSPV(vert_spv, device), device};
        pass.frag = vk::UniqueShaderModule{CompileSPV(frag_spv, device), device};
        if (!pass.vert || !pass.frag) {
            custom_failed = true;
            return false;
        }

        std::vector<vk::DescriptorSetLayoutBinding> bindings;
        if (pass.meta.has_ubo) {
            bindings.push_back({pass.meta.ubo_binding, vk::DescriptorType::eUniformBuffer, 1,
                                vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment});
        }
        bindings.push_back({pass.meta.source_binding, vk::DescriptorType::eCombinedImageSampler, 1,
                            vk::ShaderStageFlagBits::eFragment});
        if (pass.meta.original_binding != pass.meta.source_binding) {
            bindings.push_back({pass.meta.original_binding, vk::DescriptorType::eCombinedImageSampler,
                                1, vk::ShaderStageFlagBits::eFragment});
        }
        pass.desc_heap = std::make_unique<DescriptorHeap>(instance, scheduler.GetMasterSemaphore(),
                                                          bindings, 32);

        const vk::DescriptorSetLayout sl = pass.desc_heap->Layout();
        vk::PushConstantRange pc_range{
            .stageFlags = vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
            .offset = 0,
            .size = 128,
        };
        pass.pipe_layout = device.createPipelineLayoutUnique({
            .setLayoutCount = 1,
            .pSetLayouts = &sl,
            .pushConstantRangeCount = pass.meta.has_push ? 1u : 0u,
            .pPushConstantRanges = pass.meta.has_push ? &pc_range : nullptr,
        });

        const std::array stages = {
            vk::PipelineShaderStageCreateInfo{
                .stage = vk::ShaderStageFlagBits::eVertex, .module = *pass.vert, .pName = "main"},
            vk::PipelineShaderStageCreateInfo{.stage = vk::ShaderStageFlagBits::eFragment,
                                              .module = *pass.frag,
                                              .pName = "main"},
        };
        const vk::VertexInputBindingDescription vbind{
            .binding = 0,
            .stride = sizeof(SlangQuadVertex),
            .inputRate = vk::VertexInputRate::eVertex,
        };
        const std::array vattrs = {
            vk::VertexInputAttributeDescription{0, 0, vk::Format::eR32G32B32A32Sfloat, 0},
            vk::VertexInputAttributeDescription{1, 0, vk::Format::eR32G32Sfloat, 16},
        };
        const vk::PipelineVertexInputStateCreateInfo vi{
            .vertexBindingDescriptionCount = 1,
            .pVertexBindingDescriptions = &vbind,
            .vertexAttributeDescriptionCount = static_cast<u32>(vattrs.size()),
            .pVertexAttributeDescriptions = vattrs.data(),
        };
        const vk::PipelineInputAssemblyStateCreateInfo ia{
            .topology = vk::PrimitiveTopology::eTriangleList};
        const vk::PipelineViewportStateCreateInfo vp{.viewportCount = 1, .scissorCount = 1};
        const vk::PipelineRasterizationStateCreateInfo rs{
            .polygonMode = vk::PolygonMode::eFill,
            .cullMode = vk::CullModeFlagBits::eNone,
            .frontFace = vk::FrontFace::eCounterClockwise,
            .lineWidth = 1.0f,
        };
        const vk::PipelineMultisampleStateCreateInfo ms{
            .rasterizationSamples = vk::SampleCountFlagBits::e1};
        const vk::PipelineColorBlendAttachmentState blend{
            .blendEnable = false,
            .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                              vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA,
        };
        const vk::PipelineColorBlendStateCreateInfo cb{.attachmentCount = 1, .pAttachments = &blend};
        const std::array dyn_states = {vk::DynamicState::eViewport, vk::DynamicState::eScissor};
        const vk::PipelineDynamicStateCreateInfo dyn{
            .dynamicStateCount = static_cast<u32>(dyn_states.size()),
            .pDynamicStates = dyn_states.data(),
        };
        auto pres = device.createGraphicsPipelineUnique(
            nullptr, {
                         .stageCount = static_cast<u32>(stages.size()),
                         .pStages = stages.data(),
                         .pVertexInputState = &vi,
                         .pInputAssemblyState = &ia,
                         .pViewportState = &vp,
                         .pRasterizationState = &rs,
                         .pMultisampleState = &ms,
                         .pColorBlendState = &cb,
                         .pDynamicState = &dyn,
                         .layout = *pass.pipe_layout,
                         .renderPass = *render_pass,
                         .subpass = 0,
                     });
        if (pres.result != vk::Result::eSuccess) {
            custom_failed = true;
            return false;
        }
        pass.pipeline = std::move(pres.value);

        if (pass.meta.has_ubo) {
            pass.ubo_size = 512;
            const std::size_t align =
                std::max<std::size_t>(256, static_cast<std::size_t>(instance.UniformMinAlignment()));
            pass.ubo_stride = ((pass.ubo_size + align - 1) / align) * align;
            const vk::BufferCreateInfo bi{
                .size = pass.ubo_stride * CustomPass::kUboSlots,
                .usage = vk::BufferUsageFlagBits::eUniformBuffer,
            };
            const VmaAllocationCreateInfo ai{
                .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                         VMA_ALLOCATION_CREATE_MAPPED_BIT,
                .usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
            };
            VkBuffer raw{};
            VmaAllocationInfo info{};
            const VkBufferCreateInfo raw_bi = static_cast<VkBufferCreateInfo>(bi);
            if (vmaCreateBuffer(instance.GetAllocator(), &raw_bi, &ai, &raw, &pass.ubo_alloc,
                                &info) != VK_SUCCESS) {
                custom_failed = true;
                return false;
            }
            pass.ubo_buf = vk::Buffer{raw};
            pass.ubo_mapped = static_cast<u8*>(info.pMappedData);
        }
        chain->passes.push_back(std::move(pass));
    }

    LOG_INFO(Render_Vulkan, "PostProcess: loaded custom shader {} ({} pass{})", path,
             chain->passes.size(), chain->passes.size() == 1 ? "" : "es");
    custom_chain = std::move(chain);
    return true;
}

bool PostProcess::DrawCustom(vk::ImageView source, vk::Framebuffer target, u32 src_w, u32 src_h,
                             u32 dst_w, u32 dst_h, u32 frame_count, vk::ImageLayout src_layout) {
    if (!custom_chain || custom_chain->passes.empty()) {
        return false;
    }
    const vk::Device device = instance.GetDevice();
    const std::size_t n = custom_chain->passes.size();

    // Look up or create cached ping-pong intermediate targets for (dst_w, dst_h).
    CustomChain::PingPair* ping_pair = nullptr;
    if (n > 1) {
        for (auto& entry : custom_chain->ping_cache) {
            if (entry.w == dst_w && entry.h == dst_h) {
                ping_pair = &entry;
                break;
            }
        }
        if (!ping_pair) {
            if (custom_chain->ping_cache.size() >= 4) {
                scheduler.Finish();
                custom_chain->DestroyTargets();
            }
            CustomChain::PingPair created{.w = dst_w, .h = dst_h};
            for (auto& t : created.targets) {
                const vk::ImageCreateInfo img_info{
                    .imageType = vk::ImageType::e2D,
                    .format = vk::Format::eR8G8B8A8Unorm,
                    .extent = {dst_w, dst_h, 1},
                    .mipLevels = 1,
                    .arrayLayers = 1,
                    .samples = vk::SampleCountFlagBits::e1,
                    .tiling = vk::ImageTiling::eOptimal,
                    .usage = vk::ImageUsageFlagBits::eColorAttachment |
                             vk::ImageUsageFlagBits::eSampled,
                    .initialLayout = vk::ImageLayout::eUndefined,
                };
                const VmaAllocationCreateInfo ai{.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
                VkImage raw{};
                const VkImageCreateInfo raw_ci = static_cast<VkImageCreateInfo>(img_info);
                if (vmaCreateImage(instance.GetAllocator(), &raw_ci, &ai, &raw, &t.alloc,
                                   nullptr) != VK_SUCCESS) {
                    for (auto& prev : created.targets) {
                        if (prev.fb) {
                            device.destroyFramebuffer(prev.fb);
                        }
                        if (prev.view) {
                            device.destroyImageView(prev.view);
                        }
                        if (prev.image) {
                            vmaDestroyImage(instance.GetAllocator(), prev.image, prev.alloc);
                        }
                    }
                    return false;
                }
                t.image = vk::Image{raw};
                t.view = device.createImageView({
                    .image = t.image,
                    .viewType = vk::ImageViewType::e2D,
                    .format = vk::Format::eR8G8B8A8Unorm,
                    .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
                });
                t.fb = MakeFramebuffer(t.view, dst_w, dst_h);
            }
            custom_chain->ping_cache.push_back(created);
            ping_pair = &custom_chain->ping_cache.back();
        }
    }

    const std::array<float, 4> orig_sz{static_cast<float>(src_w), static_cast<float>(src_h),
                                       1.0f / std::max(1.0f, static_cast<float>(src_w)),
                                       1.0f / std::max(1.0f, static_cast<float>(src_h))};
    const std::array<float, 4> out_sz{static_cast<float>(dst_w), static_cast<float>(dst_h),
                                      1.0f / std::max(1.0f, static_cast<float>(dst_w)),
                                      1.0f / std::max(1.0f, static_cast<float>(dst_h))};

    vk::ImageView cur_src = source;
    u32 cur_w = src_w;
    u32 cur_h = src_h;

    std::vector<u8> pack_scratch;
    pack_scratch.reserve(512);

    for (std::size_t i = 0; i < n; ++i) {
        auto& pass = custom_chain->passes[i];
        const bool last = (i + 1 == n);
        const vk::Framebuffer dst_fb = last ? target : ping_pair->targets[i & 1].fb;
        const std::array<float, 4> s_sz{static_cast<float>(cur_w), static_cast<float>(cur_h),
                                        1.0f / std::max(1.0f, static_cast<float>(cur_w)),
                                        1.0f / std::max(1.0f, static_cast<float>(cur_h))};

        const vk::DescriptorSet ds = pass.desc_heap->Commit();

        if (pass.meta.has_ubo && pass.ubo_mapped) {
            PackMemberBlock(pass.meta.ubo_members, pass.param_map, s_sz, orig_sz, out_sz,
                            frame_count, pack_scratch);
            const std::size_t slot_off = static_cast<std::size_t>(pass.ubo_slot) * pass.ubo_stride;
            pass.ubo_slot = (pass.ubo_slot + 1u) % CustomPass::kUboSlots;
            u8* dst_ptr = pass.ubo_mapped + slot_off;
            std::memset(dst_ptr, 0, pass.ubo_size);
            std::memcpy(dst_ptr, pack_scratch.data(), std::min(pack_scratch.size(), pass.ubo_size));
            vmaFlushAllocation(instance.GetAllocator(), pass.ubo_alloc, slot_off, pass.ubo_size);
            update_queue.AddBuffer(ds, static_cast<u8>(pass.meta.ubo_binding), pass.ubo_buf,
                                   slot_off, pass.ubo_size, vk::DescriptorType::eUniformBuffer);
        }

        std::array<u8, 128> pc_fixed{};
        if (pass.meta.has_push) {
            PackMemberBlock(pass.meta.push_members, pass.param_map, s_sz, orig_sz, out_sz,
                            frame_count, pack_scratch);
            std::memcpy(pc_fixed.data(), pack_scratch.data(),
                        std::min(pack_scratch.size(), pc_fixed.size()));
        }

        const vk::Sampler samp = pass.filter_linear ? *linear_sampler : *nearest_sampler;
        const vk::ImageLayout cur_layout =
            (i == 0) ? src_layout : vk::ImageLayout::eShaderReadOnlyOptimal;
        update_queue.AddImageSampler(ds, static_cast<u8>(pass.meta.source_binding), 0, cur_src,
                                     samp, cur_layout);
        if (pass.meta.original_binding != pass.meta.source_binding) {
            update_queue.AddImageSampler(ds, static_cast<u8>(pass.meta.original_binding), 0, source,
                                         samp, src_layout);
        }

        scheduler.Record([rp = *render_pass, fb = dst_fb, pipe = *pass.pipeline,
                          pl = *pass.pipe_layout, ds, vb = custom_chain->quad_vb,
                          has_push = pass.meta.has_push, pc = pc_fixed, dst_w,
                          dst_h](vk::CommandBuffer cmdbuf) {
            const vk::Rect2D area{{0, 0}, {dst_w, dst_h}};
            cmdbuf.beginRenderPass(
                vk::RenderPassBeginInfo{.renderPass = rp, .framebuffer = fb, .renderArea = area},
                vk::SubpassContents::eInline);
            cmdbuf.setViewport(0, vk::Viewport{0.0f, 0.0f, static_cast<float>(dst_w),
                                               static_cast<float>(dst_h), 0.0f, 1.0f});
            cmdbuf.setScissor(0, area);
            cmdbuf.bindPipeline(vk::PipelineBindPoint::eGraphics, pipe);
            cmdbuf.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pl, 0, ds, {});
            if (has_push) {
                cmdbuf.pushConstants(pl,
                                     vk::ShaderStageFlagBits::eVertex |
                                         vk::ShaderStageFlagBits::eFragment,
                                     0, static_cast<u32>(pc.size()), pc.data());
            }
            const vk::DeviceSize off = 0;
            cmdbuf.bindVertexBuffers(0, vb, off);
            cmdbuf.draw(6, 1, 0, 0);
            cmdbuf.endRenderPass();
        });

        if (!last) {
            cur_src = ping_pair->targets[i & 1].view;
            cur_w = dst_w;
            cur_h = dst_h;
        }
    }
    return true;
}

bool PostProcess::Draw(PostShaderId shader, ColorCorrectionMode cc, std::string_view custom_path,
                       vk::ImageView source, vk::Framebuffer target, u32 src_w, u32 src_h,
                       u32 base_w, u32 base_h, u32 dst_w, u32 dst_h, u32 frame_count,
                       vk::ImageLayout src_layout, float strength, float curvature,
                       std::array<float, 4> uv_rect, bool preserve_alpha) {
    if (shader == PostShaderId::Off && cc == ColorCorrectionMode::Off) {
        return false;
    }
    if (shader == PostShaderId::Custom) {
        if (LoadCustomChain(custom_path) &&
            DrawCustom(source, target, src_w, src_h, dst_w, dst_h, frame_count, src_layout)) {
            return true;
        }
        // Fall back to colour-correction-only if custom shader failed
        if (cc == ColorCorrectionMode::Off) {
            return false;
        }
        shader = PostShaderId::Off;
    }

    const u32 idx = shader == PostShaderId::CrtGeom ? 7u : static_cast<u32>(shader);
    const vk::Pipeline pipe = BuiltinPipeline(idx);
    if (!pipe) {
        return false;
    }
    const vk::DescriptorSet set = heap->Commit();
    const vk::Sampler samp =
        (shader == PostShaderId::CrtPi || shader == PostShaderId::ZfastCrt ||
         shader == PostShaderId::CrtGeom)
            ? *linear_sampler
            : *nearest_sampler;
    update_queue.AddImageSampler(set, 0, 0, source, samp, src_layout);
    const BuiltinPush push{
        static_cast<float>(src_w),
        static_cast<float>(src_h),
        static_cast<float>(dst_w),
        static_cast<float>(dst_h),
        static_cast<float>(base_w > 0 ? base_w : src_w),
        static_cast<float>(base_h > 0 ? base_h : src_h),
        static_cast<float>(static_cast<u32>(cc)),
        static_cast<float>(frame_count),
        std::clamp(strength, 0.0f, 1.0f),
        std::clamp(curvature, 0.0f, 1.0f),
        preserve_alpha ? 1.0f : 0.0f,
        0.0f,
        uv_rect[0],
        uv_rect[1],
        uv_rect[2],
        uv_rect[3],
    };
    scheduler.Record([rp = *render_pass, fb = target, pipe, pl = *layout, set, push, dst_w,
                      dst_h](vk::CommandBuffer cmdbuf) {
        const vk::Rect2D area{{0, 0}, {dst_w, dst_h}};
        cmdbuf.beginRenderPass(vk::RenderPassBeginInfo{.renderPass = rp, .framebuffer = fb, .renderArea = area}, vk::SubpassContents::eInline);
        cmdbuf.setViewport(0, vk::Viewport{0.0f, 0.0f, static_cast<float>(dst_w),
                                           static_cast<float>(dst_h), 0.0f, 1.0f});
        cmdbuf.setScissor(0, area);
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eGraphics, pipe);
        cmdbuf.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pl, 0, set, {});
        cmdbuf.pushConstants(pl, vk::ShaderStageFlagBits::eFragment, 0, sizeof(push), &push);
        cmdbuf.draw(3, 1, 0, 0);
        cmdbuf.endRenderPass();
    });
    return true;
}

bool PostProcess::DrawSuperRes(SuperResMode mode, ColorCorrectionMode cc, vk::ImageView source,
                               vk::Framebuffer target, u32 src_w, u32 src_h, u32 base_w, u32 base_h,
                               u32 dst_w, u32 dst_h, vk::ImageLayout src_layout, float sharpness,
                               std::array<float, 4> uv_rect, bool preserve_alpha,
                               vk::Image target_image, u32 history_slot) {
    if (mode == SuperResMode::Off) {
        return false;
    }
    if (mode == SuperResMode::Sgsr2) {
        const vk::Pipeline pipe = Sgsr2Pipeline();
        if (!pipe) {
            return false;
        }
        Sgsr2History& hist = EnsureSgsr2History(history_slot, dst_w, dst_h);
        const bool have_hist = hist.valid && hist.view;
        const vk::DescriptorSet set = sgsr2_heap->Commit();
        update_queue.AddImageSampler(set, 0, 0, source, *linear_sampler, src_layout);
        update_queue.AddImageSampler(
            set, 1, 0, have_hist ? hist.view : source, *linear_sampler,
            have_hist ? vk::ImageLayout::eShaderReadOnlyOptimal : src_layout);
        const BuiltinPush push{
            static_cast<float>(src_w),
            static_cast<float>(src_h),
            static_cast<float>(dst_w),
            static_cast<float>(dst_h),
            static_cast<float>(base_w > 0 ? base_w : src_w),
            static_cast<float>(base_h > 0 ? base_h : src_h),
            static_cast<float>(static_cast<u32>(cc)),
            have_hist ? 1.0f : 0.0f,
            std::clamp(sharpness, 0.0f, 1.0f),
            0.0f,
            preserve_alpha ? 1.0f : 0.0f,
            0.0f,
            uv_rect[0],
            uv_rect[1],
            uv_rect[2],
            uv_rect[3],
        };
        const vk::Image hist_img = hist.image;
        const bool hist_was_valid = hist.valid;
        scheduler.Record([rp = *render_pass, fb = target, pipe, pl = *sgsr2_layout, set, push,
                          dst_w, dst_h, target_image, hist_img,
                          hist_was_valid](vk::CommandBuffer cmdbuf) {
            const vk::Rect2D area{{0, 0}, {dst_w, dst_h}};
            cmdbuf.beginRenderPass(
                vk::RenderPassBeginInfo{.renderPass = rp, .framebuffer = fb, .renderArea = area},
                vk::SubpassContents::eInline);
            cmdbuf.setViewport(0, vk::Viewport{0.0f, 0.0f, static_cast<float>(dst_w),
                                               static_cast<float>(dst_h), 0.0f, 1.0f});
            cmdbuf.setScissor(0, area);
            cmdbuf.bindPipeline(vk::PipelineBindPoint::eGraphics, pipe);
            cmdbuf.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pl, 0, set, {});
            cmdbuf.pushConstants(pl, vk::ShaderStageFlagBits::eFragment, 0, sizeof(push), &push);
            cmdbuf.draw(3, 1, 0, 0);
            cmdbuf.endRenderPass();

            if (target_image && hist_img) {
                const std::array pre_copy = {
                    vk::ImageMemoryBarrier{
                        .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
                        .dstAccessMask = vk::AccessFlagBits::eTransferRead,
                        .oldLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
                        .newLayout = vk::ImageLayout::eTransferSrcOptimal,
                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .image = target_image,
                        .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
                    },
                    vk::ImageMemoryBarrier{
                        .srcAccessMask = hist_was_valid ? vk::AccessFlagBits::eShaderRead
                                                        : vk::AccessFlags{},
                        .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
                        .oldLayout = hist_was_valid ? vk::ImageLayout::eShaderReadOnlyOptimal
                                                    : vk::ImageLayout::eUndefined,
                        .newLayout = vk::ImageLayout::eTransferDstOptimal,
                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .image = hist_img,
                        .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
                    },
                };
                cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput |
                                           vk::PipelineStageFlagBits::eFragmentShader,
                                       vk::PipelineStageFlagBits::eTransfer, vk::DependencyFlags{},
                                       {}, {}, pre_copy);
                const vk::ImageCopy region{
                    .srcSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1},
                    .srcOffset = {0, 0, 0},
                    .dstSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1},
                    .dstOffset = {0, 0, 0},
                    .extent = {dst_w, dst_h, 1},
                };
                cmdbuf.copyImage(target_image, vk::ImageLayout::eTransferSrcOptimal, hist_img,
                                 vk::ImageLayout::eTransferDstOptimal, region);
                const std::array post_copy = {
                    vk::ImageMemoryBarrier{
                        .srcAccessMask = vk::AccessFlagBits::eTransferRead,
                        .dstAccessMask = vk::AccessFlagBits::eShaderRead |
                                         vk::AccessFlagBits::eColorAttachmentWrite,
                        .oldLayout = vk::ImageLayout::eTransferSrcOptimal,
                        .newLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .image = target_image,
                        .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
                    },
                    vk::ImageMemoryBarrier{
                        .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
                        .dstAccessMask = vk::AccessFlagBits::eShaderRead,
                        .oldLayout = vk::ImageLayout::eTransferDstOptimal,
                        .newLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .image = hist_img,
                        .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
                    },
                };
                cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                       vk::PipelineStageFlagBits::eFragmentShader |
                                           vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                       vk::DependencyFlags{}, {}, {}, post_copy);
            }
        });
        if (target_image && hist.image) {
            hist.valid = true;
        }
        return true;
    }
    const u32 idx = mode == SuperResMode::AmdCas ? 8u : 9u;
    const vk::Pipeline pipe = BuiltinPipeline(idx);
    if (!pipe) {
        return false;
    }
    const vk::DescriptorSet set = heap->Commit();
    update_queue.AddImageSampler(set, 0, 0, source, *linear_sampler, src_layout);
    const BuiltinPush push{
        static_cast<float>(src_w),
        static_cast<float>(src_h),
        static_cast<float>(dst_w),
        static_cast<float>(dst_h),
        static_cast<float>(base_w > 0 ? base_w : src_w),
        static_cast<float>(base_h > 0 ? base_h : src_h),
        static_cast<float>(static_cast<u32>(cc)),
        0.0f,
        std::clamp(sharpness, 0.0f, 1.0f),
        0.0f,
        preserve_alpha ? 1.0f : 0.0f,
        0.0f,
        uv_rect[0],
        uv_rect[1],
        uv_rect[2],
        uv_rect[3],
    };
    scheduler.Record([rp = *render_pass, fb = target, pipe, pl = *layout, set, push, dst_w,
                      dst_h](vk::CommandBuffer cmdbuf) {
        const vk::Rect2D area{{0, 0}, {dst_w, dst_h}};
        cmdbuf.beginRenderPass(
            vk::RenderPassBeginInfo{.renderPass = rp, .framebuffer = fb, .renderArea = area},
            vk::SubpassContents::eInline);
        cmdbuf.setViewport(0, vk::Viewport{0.0f, 0.0f, static_cast<float>(dst_w),
                                           static_cast<float>(dst_h), 0.0f, 1.0f});
        cmdbuf.setScissor(0, area);
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eGraphics, pipe);
        cmdbuf.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pl, 0, set, {});
        cmdbuf.pushConstants(pl, vk::ShaderStageFlagBits::eFragment, 0, sizeof(push), &push);
        cmdbuf.draw(3, 1, 0, 0);
        cmdbuf.endRenderPass();
    });
    return true;
}

} // namespace Vulkan
