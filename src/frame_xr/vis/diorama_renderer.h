// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Vulkan 3D Diorama renderer for 2D retro consoles (GB/GBC, GBA, DS 2D).
// Renders up to 8 extracted hardware RGBA8888 layers as concentric curved or flat 3D planes
// (plus 2.5D instanced thickness slices, luminance bas-relief, and extruded silhouette walls)
// directly inside AzaharVR's existing OpenXR projection layer pass (0 extra OpenXR layers).

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "common/diorama_layers.h"

namespace vk {
class CommandBuffer;
class Device;
class PhysicalDevice;
class RenderPass;
enum class SampleCountFlagBits : uint32_t;
} // namespace vk

namespace FrameXr::Vis {

/// 128-byte push-constant block (within Vulkan's guaranteed minimum across desktop & mobile GPUs).
struct DioramaPushConstants {
    std::array<float, 16> mvp{};    ///< proj * view * screen_pose (OpenGL clip space -> Vulkan)
    std::array<float, 4> shape{};   ///< x: half_w (m), y: half_h (m), z: curve_radius, w: cols
    std::array<float, 4> layer{};   ///< x: z_offset (m), y: array_layer, z: slice_dz, w: slices
    std::array<float, 4> volume{};  ///< x: volume_mode, y: relief_m, z: tex_scale, w: shader_strength
    std::array<float, 4> flags{};   ///< x: debug_tint, y: eye_index, z: depth_norm, w: highlight
};
static_assert(sizeof(DioramaPushConstants) == 128);

/// Vertex for extruded silhouette side-wall meshes (Phase 3 single-batch wall extrusion).
struct ExtrudedWallVertex {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float u = 0.0f;
    float v = 0.0f;
    float layer = 0.0f;
    float shade = 1.0f;
};

/// Computes how many mesh columns a diorama plane needs for smooth curvature (1 when flat).
constexpr uint32_t DioramaColumns(float curve_radius, bool high_detail = false) {
    if (high_detail) {
        return 48u;
    }
    return curve_radius > 0.0f ? 24u : 1u;
}

/// Computes how many mesh rows a diorama plane needs (1 for flat/slices/extruded, 32 for bas-relief).
constexpr uint32_t DioramaRows(Common::Diorama::VolumeMode mode) {
    return mode == Common::Diorama::VolumeMode::BasRelief ? 32u : 1u;
}

/// Computes GPU instance count for a layer (1 for flat/HUD/backdrop, 1 + slice_count for Slices,
/// 2 for Extruded back + front bulged caps).
constexpr uint32_t DioramaInstanceCount(const Common::Diorama::OwnedLayer& layer,
                                        const Common::Diorama::Config& cfg) {
    if (cfg.volume == Common::Diorama::VolumeMode::Extruded && !layer.is_backdrop && !layer.is_hud) {
        return 2u;
    }
    // Sprites only: a whole map in slices doubles every edge it has, to each eye
    if (cfg.volume != Common::Diorama::VolumeMode::Slices || !layer.is_sprite) {
        return 1u;
    }
    const uint32_t extra = cfg.slice_count > 8u ? 8u : cfg.slice_count;
    return 1u + (extra > 0u ? extra : 1u);
}

/// The size a layer `z_offset` metres from the screen (negative: behind) is drawn at, so from the
/// viewer `distance` metres away it fills the same frame as the screen.
constexpr float DioramaWindowScale(float z_offset, float distance) {
    if (!(distance > 0.05f)) {
        return 1.0f;
    }
    const float s = (distance - z_offset) / distance;
    return s < 0.25f ? 0.25f : s > 4.0f ? 4.0f : s;
}

/// True if a layer should be skipped when rendering (e.g. See-Through Sky skips the backdrop).
constexpr bool DioramaSkipLayer(const Common::Diorama::OwnedLayer& layer,
                                const Common::Diorama::Config& cfg) {
    return cfg.see_through_sky && layer.is_backdrop;
}

/// Shadows: the layers that cast onto layer `i` (bit j: layer j), the drawn ones in front of it
/// (smaller depth_norm), no backdrop or HUD; none onto a HUD layer.
inline uint32_t DioramaShadowCasters(const Common::Diorama::OwnedStack& stack, uint32_t count,
                                     uint32_t i, const Common::Diorama::Config& cfg) {
    if (cfg.shadow_mode == 0 || i >= count || stack.layers[i].is_hud ||
        DioramaSkipLayer(stack.layers[i], cfg)) {
        return 0;
    }
    uint32_t mask = 0;
    for (uint32_t j = 0; j < count && j < Common::Diorama::kMaxLayers; ++j) {
        const auto& c = stack.layers[j];
        if (j != i && !c.is_hud && !c.is_backdrop && !DioramaSkipLayer(c, cfg) &&
            c.depth_norm < stack.layers[i].depth_norm - 0.01f) {
            mask |= 1u << j;
        }
    }
    return mask;
}

/// pc.flags.x: debug tint bits 0-3, colour correction 4-6, shader 7-10, shadow casters 11-18,
/// shadow mode 19-20 (all below 2^24, exact in a float).
constexpr uint32_t PackDioramaFlags(uint32_t debug_tint, uint32_t color_correction,
                                    uint32_t shader_bits, uint32_t casters, uint32_t shadow_mode) {
    return (debug_tint & 15u) | ((color_correction & 7u) << 4) | ((shader_bits & 15u) << 7) |
           ((casters & 255u) << 11) | ((shadow_mode & 3u) << 19);
}

/// Builds single-batch silhouette extrusion side-wall quads (6 vertices per opaque-to-transparent
/// pixel boundary edge) for `layer` in screen local coordinates.
/// Pure CPU helper, unit-tested without Vulkan.
std::vector<ExtrudedWallVertex> BuildExtrudedWallVertices(
    const Common::Diorama::OwnedLayer& layer, uint32_t width, uint32_t height,
    float screen_width_m, float screen_height_m, float curve_radius, float z_front,
    float thickness_m, uint32_t array_layer, std::size_t max_quads = 16384);

namespace Shaders {

inline constexpr const char* kDioramaVert = R"(
#version 450
layout(push_constant) uniform PC {
    mat4 mvp;
    vec4 shape;   // x: half_w, y: half_h, z: curve_radius, w: cols (packed cols + rows*65536)
    vec4 layer;   // x: z_offset, y: array_layer, z: slice_dz, w: slice_count
    vec4 volume;  // x: volume_mode, y: relief_m, z: tex_scale (1 or 2), w: unused
    vec4 flags;   // x: debug_tint, y: eye_index, z: depth_norm, w: highlight
} pc;

layout(set = 0, binding = 0) uniform sampler2DArray u_layers;

layout(location = 0) out vec2 v_uv;
layout(location = 1) out float v_layer;
layout(location = 2) out float v_slice_shade;
layout(location = 3) out vec2 v_screen;

void main() {
    int packed_grid = int(pc.shape.w + 0.5);
    int cols = max(packed_grid & 0xFFFF, 1);
    int rows = max((packed_grid >> 16) & 0xFFFF, 1);
    int cell = gl_VertexIndex / 6;
    int corner = gl_VertexIndex % 6;
    int col = cell % cols;
    int row = cell / cols;

    float cx = (corner == 1 || corner == 2 || corner == 4) ? 1.0 : 0.0;
    float cy = (corner == 2 || corner == 4 || corner == 5) ? 1.0 : 0.0;

    float s = (float(col) + cx) / float(cols);
    float t = (float(row) + cy) / float(rows);
    float u = s * 2.0 - 1.0;
    float v = t * 2.0 - 1.0;
    vec2 uv = vec2(s, 1.0 - t);

    // Instance 0 is the backmost slice, instance (N-1) is the front face so back-to-front alpha
    // blending composites cleanly.
    float slice_count = max(pc.layer.w, 1.0);
    float slice_t = slice_count > 1.5 ? float(gl_InstanceIndex) / (slice_count - 1.0) : 1.0;
    float z_off = pc.layer.x - (1.0 - slice_t) * pc.layer.z;

    // Gentle interior-only luminance micro-relief for Bas-Relief (volume_mode == 2).
    // Extruded (volume_mode == 3) keeps crisp flat front/back caps flush with the extruded walls
    // so pixel art never warps or bulges.
    if (pc.volume.x > 1.5 && pc.volume.x < 2.5) {
        vec4 texel = textureLod(u_layers, vec3(uv, pc.layer.y), 0.0);
        if (texel.a > 0.05) {
            vec2 step_uv = 2.0 / max(vec2(textureSize(u_layers, 0).xy), vec2(1.0));
            float a_l = textureLod(u_layers, vec3(uv - vec2(step_uv.x, 0.0), pc.layer.y), 0.0).a;
            float a_r = textureLod(u_layers, vec3(uv + vec2(step_uv.x, 0.0), pc.layer.y), 0.0).a;
            float a_u = textureLod(u_layers, vec3(uv - vec2(0.0, step_uv.y), pc.layer.y), 0.0).a;
            float a_d = textureLod(u_layers, vec3(uv + vec2(0.0, step_uv.y), pc.layer.y), 0.0).a;
            float interior = step(0.05, min(min(a_l, a_r), min(a_u, a_d)));
            float lum = dot(texel.rgb, vec3(0.299, 0.587, 0.114));
            z_off += lum * pc.volume.y * interior;
        }
    }

    vec3 p;
    if (pc.shape.z > 0.0) {
        float phi = u * pc.shape.x / pc.shape.z;
        float r_layer = max(0.05, pc.shape.z - z_off);
        p = vec3(r_layer * sin(phi), v * pc.shape.y, pc.shape.z - r_layer * cos(phi));
    } else {
        p = vec3(u * pc.shape.x, v * pc.shape.y, z_off);
    }

    v_uv = uv;
    v_layer = pc.layer.y;
    v_slice_shade = mix(0.72, 1.0, slice_t);
    v_screen = vec2(u, v);

    vec4 c = pc.mvp * vec4(p, 1.0);
    gl_Position = vec4(c.x, -c.y, 0.5 * (c.z + c.w), c.w);
}
)";

inline constexpr const char* kExtrudedWallVert = R"(
#version 450
layout(push_constant) uniform PC {
    mat4 mvp;
    vec4 shape;
    vec4 layer;
    vec4 volume;
    vec4 flags;
} pc;

layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec2 in_meta; // x: array_layer, y: shade

layout(location = 0) out vec2 v_uv;
layout(location = 1) out float v_layer;
layout(location = 2) out float v_slice_shade;
layout(location = 3) out vec2 v_screen;

void main() {
    v_uv = in_uv;
    v_layer = in_meta.x;
    v_slice_shade = in_meta.y;
    v_screen = vec2(0.0);
    vec4 c = pc.mvp * vec4(in_pos, 1.0);
    gl_Position = vec4(c.x, -c.y, 0.5 * (c.z + c.w), c.w);
}
)";

inline constexpr const char* kDioramaFrag = R"(
#version 450
layout(push_constant) uniform PC {
    mat4 mvp;
    vec4 shape;
    vec4 layer;
    vec4 volume;
    vec4 flags;
} pc;

layout(set = 0, binding = 0) uniform sampler2DArray u_layers;

layout(location = 0) in vec2 v_uv;
layout(location = 1) in float v_layer;
layout(location = 2) in float v_slice_shade;
layout(location = 3) in vec2 v_screen;
layout(location = 0) out vec4 fragColor;

vec3 LayerDebugColor(float idx) {
    int i = int(idx + 0.5) & 7;
    if (i == 0) return vec3(0.25, 0.45, 0.95);
    if (i == 1) return vec3(0.20, 0.80, 0.85);
    if (i == 2) return vec3(0.30, 0.88, 0.40);
    if (i == 3) return vec3(0.95, 0.85, 0.20);
    if (i == 4) return vec3(0.98, 0.48, 0.18);
    if (i == 5) return vec3(0.95, 0.25, 0.65);
    if (i == 6) return vec3(0.70, 0.35, 0.95);
    return vec3(0.95, 0.95, 0.95);
}

vec3 ApplyHandheldColorCorrection(vec3 rgb, int cc_mode) {
    // sRGB texture was already decoded to linear by VK_FORMAT_R8G8B8A8_SRGB.
    // Exact profi200 / hunterk matrices (operating in linear light).
    mat3 m;
    float lum = 1.0;
    if (cc_mode == 1) { // GBA
        lum = 0.91;
        m = mat3(
            0.905,  0.100,  0.1575,
            0.195,  0.650,  0.1425,
           -0.100,  0.250,  0.700);
    } else if (cc_mode == 2) { // GBC
        lum = 0.94;
        m = mat3(
            0.788,  0.078,  0.000,
            0.235,  0.706,  0.216,
           -0.023,  0.216,  0.784);
    } else if (cc_mode == 3) { // DS Lite
        lum = 0.935;
        m = mat3(
            0.930,  0.025,  0.008,
            0.140,  0.900, -0.030,
           -0.070,  0.075,  1.022);
    } else if (cc_mode == 4) { // DS Phat
        lum = 0.905;
        m = mat3(
            0.835,  0.100,  0.105,
            0.270,  0.6375, 0.175,
           -0.105,  0.2625, 0.720);
    } else {
        return rgb;
    }
    return clamp(m * (rgb * lum), 0.0, 1.0);
}

vec3 ApplyDioramaShader(vec3 rgb, vec2 uv, int shader_id, float strength) {
    if (shader_id <= 0 || strength <= 0.001) {
        return rgb;
    }
    float tex_scale = max(pc.volume.z, 1.0);
    vec2 base = max(vec2(textureSize(u_layers, 0).xy) / tex_scale, vec2(1.0));
    vec2 pix = uv * base;
    vec2 cell = fract(pix);
    vec3 styled = rgb;
    if (shader_id == 1) { // Dot Matrix
        vec2 d = abs(cell - 0.5);
        float m = mix(0.62, 1.0, smoothstep(0.47, 0.35, d.x) * smoothstep(0.47, 0.35, d.y));
        styled = rgb * m * 1.04;
    } else if (shader_id == 2) { // LCD (lcd3x)
        vec2 angle = 2.0 * 3.141592654 * pix;
        float yf = (16.0 + sin(angle.y)) / 17.0;
        vec3 xf = (4.0 + sin(angle.x + 3.141592654 * vec3(0.5, -1.0 / 6.0, -5.0 / 6.0))) / 5.0;
        styled = rgb * yf * xf * 1.08;
    } else if (shader_id == 3) { // LCD Grid (zfast)
        float bx = smoothstep(0.0, 0.14, cell.x) * smoothstep(1.0, 0.86, cell.x);
        float by = smoothstep(0.0, 0.14, cell.y) * smoothstep(1.0, 0.86, cell.y);
        int tri = int(floor(cell.x * 3.0));
        vec3 mask = tri == 0 ? vec3(1.06, 0.96, 0.96)
                  : tri == 1 ? vec3(0.96, 1.06, 0.96)
                             : vec3(0.96, 0.96, 1.06);
        styled = rgb * mix(0.74, 1.0, bx * by) * mask * 1.04;
    } else if (shader_id == 4) { // SimpleTex LCD
        float gx = smoothstep(0.0, 0.16, cell.x) * smoothstep(1.0, 0.84, cell.x);
        float gy = smoothstep(0.0, 0.16, cell.y) * smoothstep(1.0, 0.84, cell.y);
        styled = rgb * mix(0.82, 1.0, gx * gy);
    } else if (shader_id == 5 || shader_id == 6 || shader_id == 8) { // CRT scanlines + triad
        float fy = cell.y - 0.5;
        float lum = dot(rgb, vec3(0.299, 0.587, 0.114));
        float scan = mix(0.36, 1.18, exp(-fy * fy * mix(11.0, 6.0, lum)));
        float mx = mod(floor(pix.x * 3.0), 3.0);
        vec3 mask = mx < 0.5 ? vec3(1.06, 0.94, 0.94)
                  : mx < 1.5 ? vec3(0.94, 1.06, 0.94)
                             : vec3(0.94, 0.94, 1.06);
        styled = rgb * scan * mask;
        if (shader_id == 8) { // CRT Geom: subtle glass-tube vignette per plane
            vec2 vig_d = uv * 2.0 - 1.0;
            float vig = clamp(1.0 - dot(vig_d, vig_d) * 0.14, 0.72, 1.0);
            styled *= vig;
        }
    }
    return clamp(mix(rgb, styled, clamp(strength, 0.0, 1.0)), 0.0, 1.0);
}

void main() {
    vec4 c = texture(u_layers, vec3(v_uv, v_layer));
    if (c.a < 0.02) {
        discard;
    }
    int flags_bits = int(pc.flags.x + 0.5);
    int dbg = flags_bits & 15;
    int cc_mode = (flags_bits >> 4) & 7;
    int sh_id = (flags_bits >> 7) & 15;
    int casters = (flags_bits >> 11) & 255;
    int shadow_mode = (flags_bits >> 19) & 3;
    vec3 rgb = ApplyHandheldColorCorrection(c.rgb, cc_mode);
    rgb = ApplyDioramaShader(rgb, v_uv, sh_id, pc.volume.w) * v_slice_shade;

    // Shadows: the layers in front, offset away from a light at the top left. Soft: one tap per
    // caster; Strong: four taps (a softer, wider edge) and darker.
    if (shadow_mode > 0 && casters != 0) {
        vec2 texel = 1.0 / max(vec2(textureSize(u_layers, 0).xy), vec2(1.0));
        float tex_scale = max(pc.volume.z, 1.0);
        vec2 off = vec2(2.0, 3.0) * tex_scale * texel; // native pixels, at any upscale
        float shadow = 0.0;
        for (int j = 0; j < 8; j++) {
            if ((casters & (1 << j)) == 0) {
                continue;
            }
            vec2 uv = v_uv - off;
            float a;
            if (shadow_mode == 1) {
                a = texture(u_layers, vec3(uv, float(j))).a;
            } else {
                vec2 d = 1.5 * tex_scale * texel;
                a = 0.25 * (texture(u_layers, vec3(uv + vec2(-d.x, -d.y), float(j))).a +
                            texture(u_layers, vec3(uv + vec2(d.x, -d.y), float(j))).a +
                            texture(u_layers, vec3(uv + vec2(-d.x, d.y), float(j))).a +
                            texture(u_layers, vec3(uv + vec2(d.x, d.y), float(j))).a);
            }
            shadow = max(shadow, a);
        }
        rgb *= 1.0 - shadow * (shadow_mode == 1 ? 0.30 : 0.45);
    }

    // Debug tint modes (Phase 4): 1 Cyan/Red, 2 Depth Heat, 3 Layer ID
    if (dbg == 1) {
        vec3 eye_tint = pc.flags.y < 0.5 ? vec3(0.2, 1.0, 1.0) : vec3(1.0, 0.25, 0.25);
        rgb = mix(rgb, rgb * eye_tint, 0.65);
    } else if (dbg == 2) {
        float d = clamp(pc.flags.z, 0.0, 1.0);
        vec3 heat = mix(vec3(1.0, 0.3, 0.1), vec3(0.1, 0.4, 1.0), d);
        rgb = mix(rgb, heat, 0.45);
    } else if (dbg == 3) {
        rgb = mix(rgb, LayerDebugColor(v_layer), 0.45);
    }

    // Hover highlight for VR Laser Layer Picker (Phase 3)
    if (pc.flags.w > 0.01) {
        rgb = mix(rgb, vec3(1.0, 0.92, 0.35), clamp(pc.flags.w, 0.0, 0.65));
    }

    // Premultiplied alpha output matching ControllerModels' projection pass
    fragColor = vec4(rgb * c.a, c.a);
}
)";

} // namespace Shaders

/// Vulkan GPU resources for 3D Diorama rendering inside an existing projection render pass.
class DioramaRenderer {
public:
    DioramaRenderer();
    ~DioramaRenderer();
    DioramaRenderer(const DioramaRenderer&) = delete;
    DioramaRenderer& operator=(const DioramaRenderer&) = delete;

    bool Init(vk::Device device, vk::PhysicalDevice phys, vk::RenderPass render_pass,
              vk::SampleCountFlagBits samples);
    void Destroy();
    bool Ready() const;

    /// Uploads `stack`'s active RGBA8888 layers into the 8-layer VK_IMAGE_TYPE_2D array texture.
    /// Must be called outside a render pass before `Record`. False, and why in the log once: there
    /// is nothing to draw, so the normal screen has to be (diorama_draw.h).
    bool Upload(vk::CommandBuffer cmd, const Common::Diorama::OwnedStack& stack);

    /// Records back-to-front 3D diorama draw calls inside the active projection render pass (the
    /// stack's HUD, if any, last, at the screen).
    void Record(vk::CommandBuffer cmd, const std::array<float, 16>& mvp, float screen_width_m,
                float screen_height_m, float curve_radius, float screen_distance_m, float ipd_m,
                int eye_index, const Common::Diorama::OwnedStack& stack,
                const Common::Diorama::Config& cfg) const;

private:
    /// Uploads the stack's HUD (OwnedStack::hud) into its own texture, or marks none.
    void UploadHud(vk::CommandBuffer cmd, const Common::Diorama::OwnedStack& stack, bool upscale);
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace FrameXr::Vis
