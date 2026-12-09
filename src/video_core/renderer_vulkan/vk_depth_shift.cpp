// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Next-gen 3D: Synthetic 3D's Depth Shift (vk_depth_shift.h).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <string_view>

#include "common/assert.h"
#include "common/logging/log.h"
#include "common/settings.h"
#include "video_core/renderer_vulkan/vk_depth_shift.h"
#include "video_core/renderer_vulkan/vk_descriptor_update_queue.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_render_manager.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/renderer_vulkan/vk_texture_runtime.h"
#include "video_core/vr_depth_shift.h"
#include "video_core/vr_gaze.h"
#include "video_core/vr_hud_spacing.h"
#include "video_core/vr_see_through.h"

#include <vk_mem_alloc.h>

namespace Vulkan {

namespace DS = VideoCore::DepthShift;
namespace ST = VideoCore::SeeThrough;

namespace {

constexpr std::size_t kMaxEntries = 4; ///< the top screen's framebuffers
constexpr vk::Format kFormat = vk::Format::eR8G8B8A8Unorm;
constexpr vk::Format kMapFormat = vk::Format::eR16G16Sfloat; ///< colour attachment everywhere

constexpr std::string_view VERT = R"(
#version 450 core

void main() {
    float x = float((gl_VertexIndex & 1) << 2);
    float y = float((gl_VertexIndex & 2) << 1);
    gl_Position = vec4(x - 1.0, y - 1.0, 0.0, 1.0);
}
)";

// map: the source pixel of an output pixel (vr_see_through.h MapTransfer). src: the source's size,
// the clear depth, reversed. shift: the eye's signed shift in source pixels, the axis (0 x, 1 y),
// the source's range along it. conv: the middle of the source (x0, y0, x1, y1). extra: the sky's
// tolerance, the near limit. The shift as vr_depth_shift.h Nearness and ShiftOf; a pixel shows
// the source point that lands on it via a front-to-back coarse-to-fine parallax search.
constexpr std::string_view FRAG = R"(
#version 450 core

layout (location = 0) out vec4 color;
layout (set = 0, binding = 0) uniform sampler2D color_tex;
layout (set = 0, binding = 1) uniform sampler2D depth_tex;
layout (set = 0, binding = 2) uniform sampler2D before_tex;
layout (push_constant, std140) uniform Info {
    vec4 map;
    vec4 src;
    vec4 shift;
    vec4 conv;
    vec4 extra;
    vec4 layer;
};

float FetchDepth(vec2 p) {
    ivec2 lim = ivec2(src.xy) - 1;
    ivec2 t = clamp(ivec2(floor(p)), ivec2(0), lim);
    float d = texelFetch(depth_tex, t, 0).r;
    // 2x vertical AA (e.g. DQ8's 480x400 -> 240x400 transfer, map.y ~= 2.0): pair adjacent rows
    // along the non-shift axis so point-sampled depth never drops odd rows vs linear color.
    if (abs(map.y) > 1.5 && shift.y > 0.5) {
        ivec2 t2 = clamp(t + ivec2(1, 0), ivec2(0), lim);
        float d2 = texelFetch(depth_tex, t2, 0).r;
        bool sky1 = abs(d - src.z) <= extra.x;
        bool sky2 = abs(d2 - src.z) <= extra.x;
        if (sky1 && !sky2) {
            return d2;
        }
        if (!sky1 && !sky2) {
            return src.w > 0.5 ? max(d, d2) : min(d, d2);
        }
    }
    return d;
}

float Near(vec2 p) {
    float d = FetchDepth(p);
    if (abs(d - src.z) <= extra.x) {
        return 0.0;
    }
    return src.w > 0.5 ? d : 1.0 - d;
}

// W-buffering (layer.w > 0.5): linear distance u in (0, 1] (0.0 = sky, -1.0 = flat 2D near layer)
float LinearDist(vec2 p) {
    float d = FetchDepth(p);
    if (abs(d - src.z) <= extra.x) {
        return 0.0;
    }
    float u = src.w > 0.5 ? 1.0 - d : d;
    return u <= 1e-5 ? -1.0 : u;
}

bool PixelDiffLayer(ivec2 t) {
    vec4 d = abs(texelFetch(color_tex, t, 0) - texelFetch(before_tex, t, 0));
    return max(max(d.r, d.g), d.b) > layer.y;
}

// layer.x 1: before_tex is the scene before its 2D layers; what differs from it is a layer.
// Require a cardinal neighbor to also differ so isolated 1-px dither/outline/post-process
// deltas on 3D characters never stamp unshifted ghost lines onto the background.
bool IsLayer(vec2 p) {
    if (layer.x < 0.5) {
        return false;
    }
    ivec2 lim = ivec2(src.xy) - 1;
    ivec2 t = clamp(ivec2(floor(p)), ivec2(0), lim);
    if (!PixelDiffLayer(t)) {
        return false;
    }
    return PixelDiffLayer(clamp(t + ivec2(1, 0), ivec2(0), lim)) ||
           PixelDiffLayer(clamp(t - ivec2(1, 0), ivec2(0), lim)) ||
           PixelDiffLayer(clamp(t + ivec2(0, 1), ivec2(0), lim)) ||
           PixelDiffLayer(clamp(t - ivec2(0, 1), ivec2(0), lim));
}

float ShiftOf(float q, float qc) {
    if (q >= 1.0 - extra.x) {
        return 0.0; // at the near plane: a flat layer (a 2D picture, text), kept at the screen
    }
    return qc > 0.0 ? clamp(1.0 - q / qc, -extra.y, 1.0) : 1.0;
}

float ShiftOfW(float u, float uc) {
    if (u < 0.0) {
        return 0.0; // at the near plane: a flat 2D layer, kept at the screen
    }
    if (u == 0.0) {
        return 1.0; // sky / far plane
    }
    return uc > 0.0 ? clamp(1.0 - uc / u, -extra.y, 1.0) : 1.0;
}

float SampleShift(vec2 p, bool wbuf, float qc) {
    return wbuf ? ShiftOfW(LinearDist(p), qc) : ShiftOf(Near(p), qc);
}

vec2 ClampAlong(vec2 p, vec2 dir) {
    float a = clamp(dot(p, dir), shift.z, shift.w);
    return p + dir * (a - dot(p, dir));
}

void main() {
    vec2 o = gl_FragCoord.xy;
    vec2 s = vec2(map.x + map.y * o.x, map.z + map.w * o.y);
    vec2 dir = shift.y > 0.5 ? vec2(0.0, 1.0) : vec2(1.0, 0.0);
    // A 2D layer over the scene: at the screen, or moved by HUD Depth (layer.z, this eye)
    vec2 h = ClampAlong(s - dir * layer.z, dir);
    if (IsLayer(h)) {
        color = texture(color_tex, h / src.xy);
        return;
    }
    // Fast path when unshifted (e.g. True 3D right-eye copy or depth 0%): skip all depth fetches.
    if (abs(shift.x) <= 1e-4 && extra.z <= 0.5) {
        color = IsLayer(s) ? texture(before_tex, s / src.xy) : texture(color_tex, s / src.xy);
        return;
    }
    bool wbuf = layer.w > 0.5;
    float qc = extra.w;
    if (qc <= 0.0) {
        if (wbuf) {
            float sum_inv = 0.0;
            float max_inv = 0.0;
            float n = 0.0;
            for (int j = 0; j < 3; j++) {
                for (int i = 0; i < 3; i++) {
                    float u = LinearDist(mix(conv.xy, conv.zw, vec2(float(i), float(j)) * 0.5));
                    if (u > 1e-5) {
                        float inv_u = 1.0 / u;
                        sum_inv += inv_u;
                        max_inv = max(max_inv, inv_u);
                        n += 1.0;
                    }
                }
            }
            float mid_inv = n > 0.0 ? mix(sum_inv / n, max_inv, 0.25) : 0.0;
            qc = mid_inv > 0.0 ? clamp(1.0 / mid_inv, 0.0, 1.0) : 0.0;
        } else {
            float total = 0.0;
            float nearest = 0.0;
            float n = 0.0;
            for (int j = 0; j < 3; j++) {
                for (int i = 0; i < 3; i++) {
                    float q = Near(mix(conv.xy, conv.zw, vec2(float(i), float(j)) * 0.5));
                    if (q > 0.0 && q < 1.0 - extra.x) { // not sky, not a flat layer
                        total += q;
                        nearest = max(nearest, q);
                        n += 1.0;
                    }
                }
            }
            qc = n > 0.0 ? mix(total / n, nearest, 0.25) : 0.0;
        }
    }
    // Front-to-back adaptive coarse-to-fine parallax search along [-extra.y, +1.0]:
    // scales step count with pixel shift so thin objects (swords, branches) stay <= ~2.3 px/step.
    vec2 p = s;
    if (abs(shift.x) > 1e-4) {
        const float t_min = -extra.y;
        const float t_max = 1.0;
        const int kSteps = clamp(int(ceil(abs(shift.x) * (t_max - t_min) * 0.5)), 12, 28);
        const float dt = (t_max - t_min) / float(kSteps);
        const float kJumpThresh = 0.08;
        float prev_t = t_min;
        vec2 prev_p = ClampAlong(s - dir * (shift.x * prev_t), dir);
        float prev_sh = SampleShift(prev_p, wbuf, qc);
        float prev_err = prev_sh - prev_t;
        bool found = false;
        for (int i = 1; i <= kSteps; i++) {
            float cur_t = t_min + dt * float(i);
            vec2 cur_p = ClampAlong(s - dir * (shift.x * cur_t), dir);
            float cur_sh = SampleShift(cur_p, wbuf, qc);
            float cur_err = cur_sh - cur_t;
            if (prev_err >= 0.0 && cur_err <= 0.0) {
                float lo_t = prev_t, hi_t = cur_t;
                vec2 lo_p = prev_p, hi_p = cur_p;
                float lo_sh = prev_sh, hi_sh = cur_sh;
                float lo_err = prev_err, hi_err = cur_err;
                for (int r = 0; r < 3; r++) {
                    float mid_t = 0.5 * (lo_t + hi_t);
                    vec2 mid_p = ClampAlong(s - dir * (shift.x * mid_t), dir);
                    float mid_sh = SampleShift(mid_p, wbuf, qc);
                    float mid_err = mid_sh - mid_t;
                    if (mid_err >= 0.0) {
                        lo_t = mid_t; lo_p = mid_p; lo_sh = mid_sh; lo_err = mid_err;
                    } else {
                        hi_t = mid_t; hi_p = mid_p; hi_sh = mid_sh; hi_err = mid_err;
                    }
                }
                if (abs(hi_sh - lo_sh) > kJumpThresh) {
                    float bg_sh = max(lo_sh, hi_sh);
                    vec2 bg_p = ClampAlong(s - dir * (shift.x * bg_sh), dir);
                    float bg_check = SampleShift(bg_p, wbuf, qc);
                    if (bg_check >= bg_sh - kJumpThresh) {
                        p = bg_p;
                    } else {
                        // A hole the object opened: the background it hid is not in the picture.
                        // Its edge column repeated across the hole is the smear seen as a ghost, so
                        // the background is mirrored about the edge (a texture, not a streak).
                        vec2 edge_p = lo_sh > hi_sh ? lo_p : hi_p;
                        float bg_dir = (lo_sh > hi_sh) ? (lo_t - hi_t) : (hi_t - lo_t);
                        float away = sign(shift.x * bg_dir); // from the object into the background
                        float px = max(src.x, src.y) / 400.0; // native pixels at this scale
                        float depth_in = min(abs(dot(bg_p - edge_p, dir)), 48.0 * px);
                        vec2 mirrored = ClampAlong(edge_p - dir * (away * (depth_in + 1.0 * px)), dir);
                        vec2 nudged = ClampAlong(edge_p - dir * (away * 2.0 * px), dir);
                        if (SampleShift(mirrored, wbuf, qc) >= bg_sh - kJumpThresh) {
                            p = mirrored;
                        } else {
                            p = (SampleShift(nudged, wbuf, qc) >= bg_sh - kJumpThresh) ? nudged
                                                                                       : edge_p;
                        }
                    }
                } else {
                    float denom = lo_err - hi_err;
                    float frac = denom > 1e-5 ? clamp(lo_err / denom, 0.0, 1.0) : 0.5;
                    float hit_t = mix(lo_t, hi_t, frac);
                    p = ClampAlong(s - dir * (shift.x * hit_t), dir);
                }
                found = true;
                break;
            }
            prev_t = cur_t;
            prev_p = cur_p;
            prev_sh = cur_sh;
            prev_err = cur_err;
        }
        if (!found) {
            float max_sh = -2.0;
            for (int i = 0; i <= 4; i++) {
                float t = mix(t_min, t_max, float(i) * 0.25);
                vec2 q = ClampAlong(s - dir * (shift.x * t), dir);
                float sh = SampleShift(q, wbuf, qc);
                if (sh >= max_sh) { // the farther of equals: sky at the far shift
                    max_sh = sh;
                    p = q;
                }
            }
        }
    }
    // Under a layer: the scene as it was before the layers
    color = IsLayer(p) ? texture(before_tex, p / src.xy) : texture(color_tex, p / src.xy);
    if (extra.z > 0.5) { // AZAHARVR_DEPTH_SHIFT_VIEW=1: the shift (grey, mid none), sky red, q_c blue
        if (wbuf) {
            float u0 = LinearDist(s);
            color = u0 != 0.0 ? vec4(vec3(ShiftOfW(u0, qc) * 0.4 + 0.5), 1.0)
                              : vec4(1.0, 0.0, 0.0, 1.0);
        } else {
            float q0 = Near(s);
            color = q0 > 0.0 ? vec4(vec3(ShiftOf(q0, qc) * 0.4 + 0.5), 1.0)
                             : vec4(1.0, 0.0, 0.0, 1.0);
        }
        color.b = qc * 50.0;
    }
}
)";

// The shift map (AZAHARVR_DEPTH_SHIFT_MAP, on by default): one pass per transfer, at the source's
// pixels, shared by both eyes. r: the pixel's shift as FRAG's SampleShift (2.0: a flat layer at the
// near plane, read as 0 and never spread), taken from a nearer neighbour within shift.x source
// pixels when that one is nearer by more than kEdgeJump (an edge): the game's outline and the
// edge's mixed pixels lie just outside the depth silhouette with the background's depth, and moved
// with the background they showed as a copy of the outline beside the object. g: 1 where IsLayer,
// or where a pixel that looks the same as the scene under it (a white text box over a white coat)
// has layer pixels on all four sides within 64 of the game's pixels (shift.z: scaled pixels per
// game pixel; shift.w 0: off): shifted as scene, it drew bits of the scene under the box onto it.
constexpr std::string_view MAP_FRAG = R"(
#version 450 core

layout (location = 0) out vec4 color;
layout (set = 0, binding = 0) uniform sampler2D color_tex;
layout (set = 0, binding = 1) uniform sampler2D depth_tex;
layout (set = 0, binding = 2) uniform sampler2D before_tex;
layout (push_constant, std140) uniform Info {
    vec4 map;
    vec4 src;
    vec4 shift;
    vec4 conv;
    vec4 extra;
    vec4 layer;
};

float FetchDepth(vec2 p) {
    ivec2 lim = ivec2(src.xy) - 1;
    ivec2 t = clamp(ivec2(floor(p)), ivec2(0), lim);
    float d = texelFetch(depth_tex, t, 0).r;
    if (abs(map.y) > 1.5 && shift.y > 0.5) { // 2x vertical AA (FRAG's FetchDepth)
        ivec2 t2 = clamp(t + ivec2(1, 0), ivec2(0), lim);
        float d2 = texelFetch(depth_tex, t2, 0).r;
        bool sky1 = abs(d - src.z) <= extra.x;
        bool sky2 = abs(d2 - src.z) <= extra.x;
        if (sky1 && !sky2) {
            return d2;
        }
        if (!sky1 && !sky2) {
            return src.w > 0.5 ? max(d, d2) : min(d, d2);
        }
    }
    return d;
}

float Near(vec2 p) {
    float d = FetchDepth(p);
    if (abs(d - src.z) <= extra.x) {
        return 0.0;
    }
    return src.w > 0.5 ? d : 1.0 - d;
}

float LinearDist(vec2 p) {
    float d = FetchDepth(p);
    if (abs(d - src.z) <= extra.x) {
        return 0.0;
    }
    float u = src.w > 0.5 ? 1.0 - d : d;
    return u <= 1e-5 ? -1.0 : u;
}

bool PixelDiffLayer(ivec2 t) {
    vec4 d = abs(texelFetch(color_tex, t, 0) - texelFetch(before_tex, t, 0));
    return max(max(d.r, d.g), d.b) > layer.y;
}

bool IsLayer(vec2 p) {
    if (layer.x < 0.5) {
        return false;
    }
    ivec2 lim = ivec2(src.xy) - 1;
    ivec2 t = clamp(ivec2(floor(p)), ivec2(0), lim);
    if (!PixelDiffLayer(t)) {
        return false;
    }
    return PixelDiffLayer(clamp(t + ivec2(1, 0), ivec2(0), lim)) ||
           PixelDiffLayer(clamp(t - ivec2(1, 0), ivec2(0), lim)) ||
           PixelDiffLayer(clamp(t + ivec2(0, 1), ivec2(0), lim)) ||
           PixelDiffLayer(clamp(t - ivec2(0, 1), ivec2(0), lim));
}

// A layer pixel with a layer neighbour (IsLayer's rule: lone differing pixels on 3D characters
// are not a layer)
bool LayerAt(ivec2 t, ivec2 lim) {
    return PixelDiffLayer(t) &&
           (PixelDiffLayer(clamp(t + ivec2(1, 0), ivec2(0), lim)) ||
            PixelDiffLayer(clamp(t - ivec2(1, 0), ivec2(0), lim)) ||
            PixelDiffLayer(clamp(t + ivec2(0, 1), ivec2(0), lim)) ||
            PixelDiffLayer(clamp(t - ivec2(0, 1), ivec2(0), lim)));
}

bool Enclosed(vec2 p) {
    if (layer.x < 0.5 || shift.w < 0.5) {
        return false;
    }
    ivec2 lim = ivec2(src.xy) - 1;
    ivec2 t = clamp(ivec2(floor(p)), ivec2(0), lim);
    const ivec2 dirs[4] = ivec2[4](ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1));
    for (int i = 0; i < 4; i++) {
        bool hit = false;
        float d = 2.0 * shift.z;
        for (int k = 0; k < 6 && !hit; k++) {
            hit = LayerAt(clamp(t + dirs[i] * int(d), ivec2(0), lim), lim);
            d *= 2.0;
        }
        if (!hit) {
            return false;
        }
    }
    return true;
}

// The shift, 2.0 for a flat layer at the near plane (FRAG's ShiftOf / ShiftOfW give it 0)
float RawShift(vec2 p, bool wbuf, float qc) {
    if (wbuf) {
        float u = LinearDist(p);
        if (u < 0.0) {
            return 2.0;
        }
        if (u == 0.0) {
            return 1.0;
        }
        return qc > 0.0 ? clamp(1.0 - qc / u, -extra.y, 1.0) : 1.0;
    }
    float q = Near(p);
    if (q >= 1.0 - extra.x) {
        return 2.0;
    }
    return qc > 0.0 ? clamp(1.0 - q / qc, -extra.y, 1.0) : 1.0;
}

void main() {
    vec2 p = gl_FragCoord.xy;
    bool wbuf = layer.w > 0.5;
    float qc = extra.w;
    if (qc <= 0.0) { // no probe yet: FRAG's own convergence
        if (wbuf) {
            float sum_inv = 0.0;
            float max_inv = 0.0;
            float n = 0.0;
            for (int j = 0; j < 3; j++) {
                for (int i = 0; i < 3; i++) {
                    float u = LinearDist(mix(conv.xy, conv.zw, vec2(float(i), float(j)) * 0.5));
                    if (u > 1e-5) {
                        float inv_u = 1.0 / u;
                        sum_inv += inv_u;
                        max_inv = max(max_inv, inv_u);
                        n += 1.0;
                    }
                }
            }
            float mid_inv = n > 0.0 ? mix(sum_inv / n, max_inv, 0.25) : 0.0;
            qc = mid_inv > 0.0 ? clamp(1.0 / mid_inv, 0.0, 1.0) : 0.0;
        } else {
            float total = 0.0;
            float nearest = 0.0;
            float n = 0.0;
            for (int j = 0; j < 3; j++) {
                for (int i = 0; i < 3; i++) {
                    float q = Near(mix(conv.xy, conv.zw, vec2(float(i), float(j)) * 0.5));
                    if (q > 0.0 && q < 1.0 - extra.x) {
                        total += q;
                        nearest = max(nearest, q);
                        n += 1.0;
                    }
                }
            }
            qc = n > 0.0 ? mix(total / n, nearest, 0.25) : 0.0;
        }
    }
    float f = RawShift(p, wbuf, qc);
    if (f < 1.5 && shift.x > 0.5) {
        // An edge's rim rides with the nearer side: eight ways, three distances each
        const float kEdgeJump = 0.15;
        float best = f;
        for (int k = 1; k <= 3; k++) {
            float r = shift.x * float(k) / 3.0;
            float rd = r * 0.70710678;
            vec2 offs[8] = vec2[8](vec2(r, 0.0), vec2(-r, 0.0), vec2(0.0, r), vec2(0.0, -r),
                                   vec2(rd, rd), vec2(-rd, rd), vec2(rd, -rd), vec2(-rd, -rd));
            for (int i = 0; i < 8; i++) {
                float n = RawShift(p + offs[i], wbuf, qc);
                if (n < 1.5 && n < f - kEdgeJump) {
                    best = min(best, n);
                }
            }
        }
        f = best;
    }
    color = vec4(f, IsLayer(p) || Enclosed(p) ? 1.0 : 0.0, 0.0, 1.0);
}
)";

// Depth Shift's eye pass over the shift map (MAP_FRAG, in place of the depth at binding 1): FRAG's
// search with one fetch per sample, the layers from the map's g.
constexpr std::string_view MAPPED_FRAG = R"(
#version 450 core

layout (location = 0) out vec4 color;
layout (set = 0, binding = 0) uniform sampler2D color_tex;
layout (set = 0, binding = 1) uniform sampler2D map_tex;
layout (set = 0, binding = 2) uniform sampler2D before_tex;
layout (push_constant, std140) uniform Info {
    vec4 map;
    vec4 src;
    vec4 shift;
    vec4 conv;
    vec4 extra;
    vec4 layer;
};

vec2 MapAt(vec2 p) {
    ivec2 t = clamp(ivec2(floor(p)), ivec2(0), ivec2(src.xy) - 1);
    return texelFetch(map_tex, t, 0).rg;
}

float SampleShift(vec2 p) {
    float f = MapAt(p).r;
    return f > 1.5 ? 0.0 : f; // a flat layer: at the screen
}

bool IsLayer(vec2 p) {
    return layer.x > 0.5 && MapAt(p).g > 0.5;
}

vec2 ClampAlong(vec2 p, vec2 dir) {
    float a = clamp(dot(p, dir), shift.z, shift.w);
    return p + dir * (a - dot(p, dir));
}

void main() {
    vec2 o = gl_FragCoord.xy;
    vec2 s = vec2(map.x + map.y * o.x, map.z + map.w * o.y);
    vec2 dir = shift.y > 0.5 ? vec2(0.0, 1.0) : vec2(1.0, 0.0);
    vec2 h = ClampAlong(s - dir * layer.z, dir);
    if (IsLayer(h)) {
        color = texture(color_tex, h / src.xy);
        return;
    }
    if (abs(shift.x) <= 1e-4 && extra.z <= 0.5) {
        color = IsLayer(s) ? texture(before_tex, s / src.xy) : texture(color_tex, s / src.xy);
        return;
    }
    vec2 p = s;
    if (abs(shift.x) > 1e-4) {
        const float t_min = -extra.y;
        const float t_max = 1.0;
        const int kSteps = clamp(int(ceil(abs(shift.x) * (t_max - t_min) * 0.5)), 12, 28);
        const float dt = (t_max - t_min) / float(kSteps);
        const float kJumpThresh = 0.08;
        float prev_t = t_min;
        vec2 prev_p = ClampAlong(s - dir * (shift.x * prev_t), dir);
        float prev_sh = SampleShift(prev_p);
        float prev_err = prev_sh - prev_t;
        bool found = false;
        for (int i = 1; i <= kSteps; i++) {
            float cur_t = t_min + dt * float(i);
            vec2 cur_p = ClampAlong(s - dir * (shift.x * cur_t), dir);
            float cur_sh = SampleShift(cur_p);
            float cur_err = cur_sh - cur_t;
            if (prev_err >= 0.0 && cur_err <= 0.0) {
                float lo_t = prev_t, hi_t = cur_t;
                vec2 lo_p = prev_p, hi_p = cur_p;
                float lo_sh = prev_sh, hi_sh = cur_sh;
                float lo_err = prev_err, hi_err = cur_err;
                for (int r = 0; r < 3; r++) {
                    float mid_t = 0.5 * (lo_t + hi_t);
                    vec2 mid_p = ClampAlong(s - dir * (shift.x * mid_t), dir);
                    float mid_sh = SampleShift(mid_p);
                    float mid_err = mid_sh - mid_t;
                    if (mid_err >= 0.0) {
                        lo_t = mid_t; lo_p = mid_p; lo_sh = mid_sh; lo_err = mid_err;
                    } else {
                        hi_t = mid_t; hi_p = mid_p; hi_sh = mid_sh; hi_err = mid_err;
                    }
                }
                if (abs(hi_sh - lo_sh) > kJumpThresh) {
                    float bg_sh = max(lo_sh, hi_sh);
                    vec2 bg_p = ClampAlong(s - dir * (shift.x * bg_sh), dir);
                    float bg_check = SampleShift(bg_p);
                    if (bg_check >= bg_sh - kJumpThresh) {
                        p = bg_p;
                    } else {
                        // A hole: the background mirrored about the edge (FRAG). The map's edge
                        // already lies past the object's rim, so the mirror reads clean background.
                        vec2 edge_p = lo_sh > hi_sh ? lo_p : hi_p;
                        float bg_dir = (lo_sh > hi_sh) ? (lo_t - hi_t) : (hi_t - lo_t);
                        float away = sign(shift.x * bg_dir);
                        float px = max(src.x, src.y) / 400.0;
                        float depth_in = min(abs(dot(bg_p - edge_p, dir)), 48.0 * px);
                        vec2 mirrored = ClampAlong(edge_p - dir * (away * (depth_in + 1.0 * px)), dir);
                        vec2 nudged = ClampAlong(edge_p - dir * (away * 2.0 * px), dir);
                        if (SampleShift(mirrored) >= bg_sh - kJumpThresh) {
                            p = mirrored;
                        } else {
                            p = (SampleShift(nudged) >= bg_sh - kJumpThresh) ? nudged : edge_p;
                        }
                    }
                } else {
                    float denom = lo_err - hi_err;
                    float frac = denom > 1e-5 ? clamp(lo_err / denom, 0.0, 1.0) : 0.5;
                    float hit_t = mix(lo_t, hi_t, frac);
                    p = ClampAlong(s - dir * (shift.x * hit_t), dir);
                }
                found = true;
                break;
            }
            prev_t = cur_t;
            prev_p = cur_p;
            prev_sh = cur_sh;
            prev_err = cur_err;
        }
        if (!found) {
            float max_sh = -2.0;
            for (int i = 0; i <= 4; i++) {
                float t = mix(t_min, t_max, float(i) * 0.25);
                vec2 q = ClampAlong(s - dir * (shift.x * t), dir);
                float sh = SampleShift(q);
                if (sh >= max_sh) {
                    max_sh = sh;
                    p = q;
                }
            }
        }
    }
    color = IsLayer(p) ? texture(before_tex, p / src.xy) : texture(color_tex, p / src.xy);
    if (extra.z > 0.5) { // AZAHARVR_DEPTH_SHIFT_VIEW=1: the shift (grey, mid none), red flat/sky
        float f0 = MapAt(s).r;
        color = f0 < 0.999 ? vec4(vec3(f0 * 0.4 + 0.5), 1.0) : vec4(1.0, 0.0, 0.0, 1.0);
        color.g = MapAt(s).g > 0.5 ? 1.0 : color.g; // layers green
    }
}
)";

// The convergence probe: one pixel, balanced convergence of 25 points of the middle (75% mean,
// 25% nearest; in W-buffer mode layer.w > 0.5 encodes sqrt(u_c) for high small-distance precision)
// in two bytes (r high, g low; b: 1 when any was not sky).
constexpr std::string_view PROBE_FRAG = R"(
#version 450 core

layout (location = 0) out vec4 color;
layout (set = 0, binding = 1) uniform sampler2D depth_tex;
layout (push_constant, std140) uniform Info {
    vec4 map;
    vec4 src;
    vec4 shift;
    vec4 conv;
    vec4 extra;
    vec4 layer;
};

float Near(vec2 p) {
    ivec2 t = clamp(ivec2(floor(p)), ivec2(0), ivec2(src.xy) - 1);
    float d = texelFetch(depth_tex, t, 0).r;
    if (abs(d - src.z) <= extra.x) {
        return 0.0;
    }
    return src.w > 0.5 ? d : 1.0 - d;
}

float LinearDist(vec2 p) {
    ivec2 t = clamp(ivec2(floor(p)), ivec2(0), ivec2(src.xy) - 1);
    float d = texelFetch(depth_tex, t, 0).r;
    if (abs(d - src.z) <= extra.x) {
        return 0.0;
    }
    float u = src.w > 0.5 ? 1.0 - d : d;
    return u <= 1e-5 ? -1.0 : u;
}

void main() {
    float enc = 0.0;
    float n = 0.0;
    float min_v = 2.0;
    float max_v = -1.0;
    if (layer.w > 0.5) {
        float sum_inv = 0.0;
        float max_inv = 0.0;
        for (int j = 0; j < 5; j++) {
            for (int i = 0; i < 5; i++) {
                float u = LinearDist(mix(conv.xy, conv.zw, vec2(float(i), float(j)) * 0.25));
                if (u > 1e-5) { // not sky, not a flat layer
                    min_v = min(min_v, u);
                    max_v = max(max_v, u);
                    float inv_u = 1.0 / u;
                    sum_inv += inv_u;
                    max_inv = max(max_inv, inv_u);
                    n += 1.0;
                }
            }
        }
        float mid_inv = n > 0.0 ? mix(sum_inv / n, max_inv, 0.25) : 0.0;
        float uc = mid_inv > 0.0 ? clamp(1.0 / mid_inv, 0.0, 1.0) : 0.0;
        enc = sqrt(uc);
    } else {
        float total = 0.0;
        float nearest = 0.0;
        for (int j = 0; j < 5; j++) {
            for (int i = 0; i < 5; i++) {
                float q = Near(mix(conv.xy, conv.zw, vec2(float(i), float(j)) * 0.25));
                if (q > 0.0 && q < 1.0 - extra.x) { // not sky, not a flat layer
                    min_v = min(min_v, q);
                    max_v = max(max_v, q);
                    total += q;
                    nearest = max(nearest, q);
                    n += 1.0;
                }
            }
        }
        enc = n > 0.0 ? mix(total / n, nearest, 0.25) : 0.0;
    }
    // Reject completely flat uniform depth buffers (e.g. a fullscreen 2D fade/post-process quad
    // drawn at a constant Z value like d=0.02) so they never corrupt 3D scene convergence.
    bool valid_scene = n > 0.0 && (max_v - min_v) > 1e-4;
    float v = floor(clamp(enc, 0.0, 1.0) * 65535.0 + 0.5);
    float hi = floor(v / 256.0);
    color = vec4(hi / 255.0, (v - hi * 256.0) / 255.0, valid_scene ? 1.0 : 0.0, 1.0);
}
)";

constexpr std::array<vk::DescriptorSetLayoutBinding, 3> BINDINGS = {{
    {0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment},
    {1, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment},
    {2, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment},
}};

constexpr vk::ImageSubresourceRange kColorRange{
    .aspectMask = vk::ImageAspectFlagBits::eColor,
    .baseMipLevel = 0,
    .levelCount = 1,
    .baseArrayLayer = 0,
    .layerCount = 1,
};

/// Which way the right eye's picture moves along the source axis (+1 or -1).
/// AZAHARVR_DEPTH_SHIFT_SIDE=-1 turns it round, to compare.
float RightSide() {
    static const float side = [] {
        const char* v = std::getenv("AZAHARVR_DEPTH_SHIFT_SIDE");
        return v && std::string_view{v} == "-1" ? -1.0f : 1.0f;
    }();
    return side;
}

} // namespace

DepthShift::DepthShift(const Instance& instance_, Scheduler& scheduler_,
                       RenderManager& renderpass_cache_, DescriptorUpdateQueue& update_queue_)
    : instance{instance_}, scheduler{scheduler_}, renderpass_cache{renderpass_cache_},
      update_queue{update_queue_}, heap{instance, scheduler.GetMasterSemaphore(), BINDINGS, 16} {}

DepthShift::~DepthShift() {
    const vk::Device device = instance.GetDevice();
    for (Entry& e : entries) {
        for (Image& image : e.eyes) {
            retired.emplace_back(image, 0);
        }
    }
    retired.emplace_back(probe, 0);
    retired.emplace_back(shift_map, 0);
    if (probe_buffer) {
        vmaDestroyBuffer(instance.GetAllocator(), probe_buffer, probe_allocation);
    }
    for (auto& [image, tick] : retired) {
        if (image.framebuffer) {
            device.destroyFramebuffer(image.framebuffer);
        }
        if (image.view) {
            device.destroyImageView(image.view);
        }
        if (image.image) {
            vmaDestroyImage(instance.GetAllocator(), image.image, image.allocation);
        }
    }
    if (layout) {
        device.destroyPipeline(pipeline);
        device.destroyPipeline(probe_pipeline);
        device.destroyShaderModule(probe_fragment);
        device.destroyPipeline(map_pipeline);
        device.destroyPipeline(mapped_pipeline);
        device.destroyShaderModule(map_fragment);
        device.destroyShaderModule(mapped_fragment);
        device.destroyRenderPass(map_render_pass);
        device.destroyPipelineLayout(layout);
        device.destroyRenderPass(render_pass);
        device.destroyShaderModule(vertex);
        device.destroyShaderModule(fragment);
        device.destroySampler(linear);
        device.destroySampler(nearest);
    }
}

void DepthShift::Build() {
    const vk::Device device = instance.GetDevice();
    vertex = Compile(VERT, vk::ShaderStageFlagBits::eVertex, device);
    fragment = Compile(FRAG, vk::ShaderStageFlagBits::eFragment, device);
    probe_fragment = Compile(PROBE_FRAG, vk::ShaderStageFlagBits::eFragment, device);
    map_fragment = Compile(MAP_FRAG, vk::ShaderStageFlagBits::eFragment, device);
    mapped_fragment = Compile(MAPPED_FRAG, vk::ShaderStageFlagBits::eFragment, device);
    const vk::PushConstantRange range{vk::ShaderStageFlagBits::eFragment, 0, sizeof(Push)};
    layout = device.createPipelineLayout({.setLayoutCount = 1,
                                          .pSetLayouts = &heap.Layout(),
                                          .pushConstantRangeCount = 1,
                                          .pPushConstantRanges = &range});
    const auto sampler = [&](vk::Filter filter) {
        return device.createSampler({.magFilter = filter,
                                     .minFilter = filter,
                                     .mipmapMode = vk::SamplerMipmapMode::eNearest,
                                     .addressModeU = vk::SamplerAddressMode::eClampToEdge,
                                     .addressModeV = vk::SamplerAddressMode::eClampToEdge,
                                     .addressModeW = vk::SamplerAddressMode::eClampToEdge});
    };
    linear = sampler(vk::Filter::eLinear);
    nearest = sampler(vk::Filter::eNearest);
    const vk::AttachmentDescription attachment{
        .format = kFormat,
        .samples = vk::SampleCountFlagBits::e1,
        .loadOp = vk::AttachmentLoadOp::eLoad,
        .storeOp = vk::AttachmentStoreOp::eStore,
        .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
        .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
        .initialLayout = vk::ImageLayout::eGeneral,
        .finalLayout = vk::ImageLayout::eGeneral,
    };
    const vk::AttachmentReference reference{0, vk::ImageLayout::eGeneral};
    const vk::SubpassDescription subpass{
        .pipelineBindPoint = vk::PipelineBindPoint::eGraphics,
        .colorAttachmentCount = 1,
        .pColorAttachments = &reference,
    };
    render_pass = device.createRenderPass({.attachmentCount = 1,
                                           .pAttachments = &attachment,
                                           .subpassCount = 1,
                                           .pSubpasses = &subpass});
    vk::AttachmentDescription map_attachment = attachment;
    map_attachment.format = kMapFormat;
    map_render_pass = device.createRenderPass({.attachmentCount = 1,
                                               .pAttachments = &map_attachment,
                                               .subpassCount = 1,
                                               .pSubpasses = &subpass});
    std::array stages = {
        vk::PipelineShaderStageCreateInfo{
            .stage = vk::ShaderStageFlagBits::eVertex, .module = vertex, .pName = "main"},
        vk::PipelineShaderStageCreateInfo{
            .stage = vk::ShaderStageFlagBits::eFragment, .module = fragment, .pName = "main"},
    };
    const vk::PipelineVertexInputStateCreateInfo vertex_input{};
    const vk::PipelineInputAssemblyStateCreateInfo input_assembly = {
        .topology = vk::PrimitiveTopology::eTriangleList};
    const vk::PipelineViewportStateCreateInfo viewport = {.viewportCount = 1, .scissorCount = 1};
    const vk::PipelineRasterizationStateCreateInfo raster = {
        .polygonMode = vk::PolygonMode::eFill,
        .cullMode = vk::CullModeFlagBits::eNone,
        .lineWidth = 1.0f};
    const vk::PipelineMultisampleStateCreateInfo multisampling = {
        .rasterizationSamples = vk::SampleCountFlagBits::e1};
    const vk::PipelineDepthStencilStateCreateInfo depth_stencil = {
        .depthTestEnable = false, .depthWriteEnable = false};
    const vk::PipelineColorBlendAttachmentState blend = {
        .blendEnable = false,
        .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                          vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA};
    const vk::PipelineColorBlendStateCreateInfo blending = {.attachmentCount = 1,
                                                            .pAttachments = &blend};
    const std::array dynamic_states = {vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    const vk::PipelineDynamicStateCreateInfo dynamic = {
        .dynamicStateCount = static_cast<u32>(dynamic_states.size()),
        .pDynamicStates = dynamic_states.data()};
    vk::GraphicsPipelineCreateInfo info = {
        .stageCount = static_cast<u32>(stages.size()),
        .pStages = stages.data(),
        .pVertexInputState = &vertex_input,
        .pInputAssemblyState = &input_assembly,
        .pViewportState = &viewport,
        .pRasterizationState = &raster,
        .pMultisampleState = &multisampling,
        .pDepthStencilState = &depth_stencil,
        .pColorBlendState = &blending,
        .pDynamicState = &dynamic,
        .layout = layout,
        .renderPass = render_pass,
    };
    const auto [result, made] = device.createGraphicsPipeline({}, info);
    ASSERT_MSG(result == vk::Result::eSuccess, "Unable to build Depth Shift's pipeline");
    pipeline = made;
    stages[1].module = probe_fragment;
    const auto [probe_result, probe_made] = device.createGraphicsPipeline({}, info);
    ASSERT_MSG(probe_result == vk::Result::eSuccess, "Unable to build the convergence probe");
    probe_pipeline = probe_made;
    stages[1].module = mapped_fragment;
    const auto [mapped_result, mapped_made] = device.createGraphicsPipeline({}, info);
    ASSERT_MSG(mapped_result == vk::Result::eSuccess, "Unable to build Depth Shift's mapped pass");
    mapped_pipeline = mapped_made;
    stages[1].module = map_fragment;
    info.renderPass = map_render_pass;
    const auto [map_result, map_made] = device.createGraphicsPipeline({}, info);
    ASSERT_MSG(map_result == vk::Result::eSuccess, "Unable to build Depth Shift's shift map");
    map_pipeline = map_made;
}

DepthShift::Image DepthShift::MakeImage(u32 width, u32 height, bool shift_map_image) {
    if (!layout) {
        Build();
    }
    Image out;
    out.width = width;
    out.height = height;
    out.shift_map = shift_map_image;
    const vk::Format format = shift_map_image ? kMapFormat : kFormat;
    const vk::ImageCreateInfo image_info = {
        .imageType = vk::ImageType::e2D,
        .format = format,
        .extent = {width, height, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits::e1,
        .usage = vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eColorAttachment |
                 vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eTransferSrc,
    };
    const VmaAllocationCreateInfo alloc_info = {
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
    };
    VkImage unsafe_image{};
    const VkImageCreateInfo unsafe_info = static_cast<VkImageCreateInfo>(image_info);
    if (vmaCreateImage(instance.GetAllocator(), &unsafe_info, &alloc_info, &unsafe_image,
                       &out.allocation, nullptr) != VK_SUCCESS) {
        LOG_ERROR(Render_Vulkan, "Depth Shift: no memory for a {}x{} picture", width, height);
        return {};
    }
    out.image = vk::Image{unsafe_image};
    const vk::Device device = instance.GetDevice();
    out.view = device.createImageView({.image = out.image,
                                       .viewType = vk::ImageViewType::e2D,
                                       .format = format,
                                       .subresourceRange = kColorRange});
    out.framebuffer = device.createFramebuffer({.renderPass = shift_map_image ? map_render_pass
                                                                              : render_pass,
                                                .attachmentCount = 1,
                                                .pAttachments = &out.view,
                                                .width = width,
                                                .height = height,
                                                .layers = 1});
    // Black until a pass writes it, in the General layout it stays in.
    renderpass_cache.EndRendering(VideoCore::GpuPasses::Why::Clear);
    scheduler.Record([image = out.image](vk::CommandBuffer cmdbuf) {
        const vk::ImageMemoryBarrier to_general{
            .srcAccessMask = vk::AccessFlagBits::eNone,
            .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
            .oldLayout = vk::ImageLayout::eUndefined,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = kColorRange,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                               vk::PipelineStageFlagBits::eTransfer,
                               vk::DependencyFlagBits::eByRegion, {}, {}, to_general);
        cmdbuf.clearColorImage(image, vk::ImageLayout::eGeneral,
                               vk::ClearColorValue{std::array{0.0f, 0.0f, 0.0f, 1.0f}},
                               kColorRange);
        const vk::ImageMemoryBarrier ready{
            .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
            .dstAccessMask =
                vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eColorAttachmentWrite,
            .oldLayout = vk::ImageLayout::eGeneral,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = kColorRange,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                               vk::PipelineStageFlagBits::eFragmentShader |
                                   vk::PipelineStageFlagBits::eColorAttachmentOutput,
                               vk::DependencyFlagBits::eByRegion, {}, {}, ready);
    });
    return out;
}

void DepthShift::Retire(Image& image) {
    if (image.image) {
        retired.emplace_back(image, scheduler.CurrentTick());
    }
    image = {};
}

void DepthShift::Collect() {
    const vk::Device device = instance.GetDevice();
    for (auto it = retired.begin(); it != retired.end();) {
        if (!scheduler.IsFree(it->second)) {
            ++it;
            continue;
        }
        Image& image = it->first;
        if (image.framebuffer) {
            device.destroyFramebuffer(image.framebuffer);
        }
        device.destroyImageView(image.view);
        vmaDestroyImage(instance.GetAllocator(), image.image, image.allocation);
        it = retired.erase(it);
    }
}

namespace {
/// The convergence probe (True 3D, Depth Shift) reads the middle of the picture from this fraction to 1 minus it
/// on both axes (wider than Depth Shift's 35-65%: a scene with a gap in the middle).
constexpr float kProbeFrom = 0.2f;
/// Depth Shift: a pixel that differs from the scene before its 2D layers by more than this (of 1)
/// is a layer, kept at the screen. Above 2/255 for post-process/dither noise on 3D characters;
/// the neighbour rule in IsLayer drops lone pixels, so it stays low: at 14/255 a faint HUD or
/// effect layer counted as scene and left a shifted copy beside itself (a ghost).
constexpr float kLayerDifference = 5.0f / 255.0f;
} // namespace

namespace {
/// AZAHARVR_DEPTH_SHIFT_VIEW=1 (development): Depth Shift's pictures show the shift it reads.
bool ShowShift() {
    static const bool on = [] {
        const char* v = std::getenv("AZAHARVR_DEPTH_SHIFT_VIEW");
        return v && v[0] == '1';
    }();
    return on;
}
} // namespace

namespace {
/// AZAHARVR_DEPTH_SHIFT_MAP=0 (comparison): the eye passes read the depth themselves, without the
/// shift map and its edge spread (the pass before 2026-12-08).
bool UseShiftMap() {
    static const bool on = [] {
        const char* v = std::getenv("AZAHARVR_DEPTH_SHIFT_MAP");
        return !(v && v[0] == '0');
    }();
    return on;
}

/// How far an edge's nearer side spreads over the farther one in the shift map, in the game's own
/// pixels: the outline Pokemon X draws around a character sits there with the background's depth.
/// AZAHARVR_DEPTH_SHIFT_EDGE=<pixels> (0 none) to compare.
float EdgeSpread() {
    static const float px = [] {
        const char* v = std::getenv("AZAHARVR_DEPTH_SHIFT_EDGE");
        return v && *v ? std::clamp(static_cast<float>(std::atof(v)), 0.0f, 4.0f) : 2.0f;
    }();
    return px;
}

/// AZAHARVR_DEPTH_SHIFT_BOX=0 (comparison): no layer pixels taken from the layers around them
/// (MAP_FRAG's Enclosed).
bool CloseLayers() {
    static const bool on = [] {
        const char* v = std::getenv("AZAHARVR_DEPTH_SHIFT_BOX");
        return !(v && v[0] == '0');
    }();
    return on;
}
} // namespace

DepthShift::Push DepthShift::Wide(const Push& push) {
    // The probe's wider middle: BasePush's 35-65% -> kProbeFrom..1-kProbeFrom
    Push wide = push;
    const float cx0 = push.conv[0], cy0 = push.conv[1], cx1 = push.conv[2], cy1 = push.conv[3];
    const float k = (0.5f - kProbeFrom) / 0.15f;
    const float mx = (cx0 + cx1) * 0.5f, my = (cy0 + cy1) * 0.5f;
    wide.conv = {mx + (cx0 - mx) * k, my + (cy0 - my) * k, mx + (cx1 - mx) * k,
                 my + (cy1 - my) * k};
    return wide;
}

DepthShift::Entry* DepthShift::Prepare(u32 dst_id, u32 dst_width, u32 dst_height) {
    Collect();
    auto it = std::find_if(entries.begin(), entries.end(),
                           [&](const Entry& e) { return e.surface_id == dst_id; });
    if (it == entries.end()) {
        if (entries.size() >= kMaxEntries) {
            it = std::min_element(entries.begin(), entries.end(),
                                  [](const Entry& a, const Entry& b) { return a.used < b.used; });
            for (Image& image : it->eyes) {
                Retire(image);
            }
        } else {
            it = entries.emplace(entries.end());
        }
        it->surface_id = dst_id;
        it->valid = false;
    }
    Entry& entry = *it;
    entry.used = ++uses;
    for (Image& image : entry.eyes) {
        if (image.width != dst_width || image.height != dst_height) {
            Retire(image);
            image = MakeImage(dst_width, dst_height);
        }
    }
    entry.valid = entry.eyes[0].image && entry.eyes[1].image;
    return entry.valid ? &entry : nullptr;
}

namespace {
// Eye-tracked auto-convergence: if enabled and gaze is live on the top screen, returns a tight
// 30%x30% probe rectangle centred on the gaze point in source-image coordinates; else false.
bool EyeTrackedConvRect(bool along_y, float x0, float y0, float x1, float y1,
                        std::array<float, 4>& conv_out) {
    if (!Settings::values.vr_eye_tracked_convergence.GetValue()) {
        return false;
    }
    float u = 0.5f, v = 0.5f;
    if (!VideoCore::Gaze::TopScreenPoint(u, v)) {
        if (!VideoCore::Gaze::g_valid.load(std::memory_order_relaxed)) {
            return false;
        }
        u = VideoCore::Gaze::g_u.load(std::memory_order_relaxed);
        v = VideoCore::Gaze::g_v.load(std::memory_order_relaxed);
    }
    float cx = 0.5f, cy = 0.5f;
    VideoCore::Gaze::PictureToImage(u, v, along_y ? 240u : 400u, along_y ? 400u : 240u, 0, cx, cy);
    VideoCore::Gaze::ProbeRectFor(cx, cy, x0, y0, x1, y1, 0.15f, conv_out[0], conv_out[1],
                                  conv_out[2], conv_out[3]);
    return true;
}
} // namespace

DepthShift::Push DepthShift::BasePush(Surface& color, Surface& depth, int depth_bits,
                                      const Common::Rectangle<u32>& src_rect,
                                      const Common::Rectangle<u32>& dst_rect, float* shift_px,
                                      u32 depth_pct, bool* along_y_out) const {
    const u32 src_width = color.GetScaledWidth();
    const u32 src_height = color.GetScaledHeight();
    const float x0 = static_cast<float>(std::min(src_rect.left, src_rect.right));
    const float x1 = static_cast<float>(std::max(src_rect.left, src_rect.right));
    const float y0 = static_cast<float>(std::min(src_rect.bottom, src_rect.top));
    const float y1 = static_cast<float>(std::max(src_rect.bottom, src_rect.top));
    const bool along_y = DS::ScreenWidthAlongY(dst_rect.GetWidth(), dst_rect.GetHeight());
    const float lo = (along_y ? y0 : x0) + 0.5f;
    const float hi = (along_y ? y1 : x1) - 0.5f;
    const float src_w_along = along_y ? (y1 - y0) : (x1 - x0);
    *shift_px = DS::ShiftPixels(depth_pct, src_w_along);
    *along_y_out = along_y;
    // Slightly inset the mapped source sub-rect by the maximum per-eye far shift (~1-2%) while
    // keeping [lo, hi] at the full rendered bounds so far pixels shifted inward pull real rendered
    // margin instead of smearing the outermost border column horizontally.
    ST::Rect mapped_src{src_rect.left, src_rect.top, src_rect.right, src_rect.bottom};
    if (*shift_px > 0.5f && src_w_along > 16.0f) {
        const float frac = std::min(*shift_px / src_w_along, 0.025f);
        const auto inset_axis = [frac](u32 a, u32 b) -> std::pair<u32, u32> {
            const float span = static_cast<float>(b) - static_cast<float>(a);
            const float d = span * frac;
            return {static_cast<u32>(std::lround(static_cast<float>(a) + d)),
                    static_cast<u32>(std::lround(static_cast<float>(b) - d))};
        };
        const auto [ml, mr] = inset_axis(src_rect.left, src_rect.right);
        const auto [mb, mt] = inset_axis(src_rect.bottom, src_rect.top);
        mapped_src = {ml, mt, mr, mb};
    }
    const ST::Mapping map = ST::MapTransfer(
        mapped_src, {dst_rect.left, dst_rect.top, dst_rect.right, dst_rect.bottom});
    const float clear = depth.sky_clear_depth;
    std::array<float, 4> conv{x0 + 0.35f * (x1 - x0), y0 + 0.35f * (y1 - y0),
                              x0 + 0.65f * (x1 - x0), y0 + 0.65f * (y1 - y0)};
    EyeTrackedConvRect(along_y, x0, y0, x1, y1, conv);
    return Push{
        .map = {map.offset_x, map.scale_x, map.offset_y, map.scale_y},
        .src = {static_cast<float>(src_width), static_cast<float>(src_height), clear,
                DS::Reversed(clear) ? 1.0f : 0.0f},
        .shift = {0.0f, along_y ? 1.0f : 0.0f, lo, hi},
        .conv = conv,
        .extra = {ST::SkyTolerance(depth_bits), DS::kNearLimit,
                  ShowShift() ? 1.0f : 0.0f, 0.0f},
        .layer = {0.0f, 0.0f, 0.0f, depth.IsWBuffered() ? 1.0f : 0.0f},
    };
}


namespace {
vk::Rect2D AreaOf(const Common::Rectangle<u32>& dst_rect) {
    return vk::Rect2D{
        .offset = {static_cast<s32>(std::min(dst_rect.left, dst_rect.right)),
                   static_cast<s32>(std::min(dst_rect.bottom, dst_rect.top))},
        .extent = {dst_rect.GetWidth(), dst_rect.GetHeight()},
    };
}
} // namespace

void DepthShift::Make(Surface& color, Surface& depth, int depth_bits,
                      const Common::Rectangle<u32>& src_rect, u32 dst_id, u32 dst_width,
                      u32 dst_height, const Common::Rectangle<u32>& dst_rect, u32 depth_pct,
                      Surface* before) {
    Entry* entry = Prepare(dst_id, dst_width, dst_height);
    if (!entry) {
        return;
    }
    entry->right_only = false;
    float shift = 0.0f;
    bool along_y = false;
    Push base =
        BasePush(color, depth, depth_bits, src_rect, dst_rect, &shift, depth_pct, &along_y);
    const bool wbuffer = depth.IsWBuffered();
    const bool eye_conv = Settings::values.vr_eye_tracked_convergence.GetValue() &&
                          (VideoCore::Gaze::g_top_valid.load(std::memory_order_relaxed) ||
                           VideoCore::Gaze::g_valid.load(std::memory_order_relaxed));
    // The convergence as True 3D's (the probe, eased over frames); keep focused gaze box when
    // eye-tracked convergence is active instead of widening to 50% of the screen.
    Probe(color, depth, eye_conv ? base : Wide(base));
    base.extra[3] = Convergence(wbuffer);
    if (before && before->GetScaledWidth() == color.GetScaledWidth() &&
        before->GetScaledHeight() == color.GetScaledHeight()) {
        base.layer = {1.0f, kLayerDifference, 0.0f, wbuffer ? 1.0f : 0.0f};
    } else {
        before = nullptr;
    }
    if (logged_make < 3) { // the first few per game boot, for the log
        logged_make++;
        LOG_INFO(Render_Vulkan,
                 "Depth Shift: {}x{} pictures of surface {}, source {}x{} along {}, {:.1f} pixels "
                 "per eye, depth cleared to {} ({} bits, {}, W={}, Z={}), map {} {} {} {}",
                 dst_width, dst_height, dst_id, color.GetScaledWidth(), color.GetScaledHeight(),
                 along_y ? "y" : "x", shift, depth.sky_clear_depth, depth_bits,
                 wbuffer ? "W-buffer" : "Z-buffer", depth.depth_draws_w, depth.depth_draws_z,
                 base.map[0], base.map[1], base.map[2], base.map[3]);
    }
    // The shift map, both eyes' (vk_depth_shift.cpp MAP_FRAG): over the transfer's source
    const Image* map = nullptr;
    if (UseShiftMap()) {
        const u32 sw = color.GetScaledWidth();
        const u32 sh = color.GetScaledHeight();
        if (shift_map.width != sw || shift_map.height != sh) {
            Retire(shift_map);
            shift_map = MakeImage(sw, sh, true);
        }
        if (shift_map.image) {
            const u32 x0 = std::min(src_rect.left, src_rect.right);
            const u32 x1 = std::max(src_rect.left, src_rect.right);
            const u32 y0 = std::min(src_rect.bottom, src_rect.top);
            const u32 y1 = std::max(src_rect.bottom, src_rect.top);
            const u32 ax = x0 > 0 ? x0 - 1 : 0;
            const u32 ay = y0 > 0 ? y0 - 1 : 0;
            const vk::Rect2D area{{static_cast<s32>(ax), static_cast<s32>(ay)},
                                  {std::min(x1 + 1, sw) - ax, std::min(y1 + 1, sh) - ay}};
            Push map_push = base;
            map_push.shift[0] = EdgeSpread() * static_cast<float>(color.res_scale);
            map_push.shift[2] = static_cast<float>(color.res_scale);
            map_push.shift[3] = CloseLayers() ? 1.0f : 0.0f;
            Pass(map_pipeline, color, depth, shift_map, area, map_push, before);
            map = &shift_map;
        }
    }
    // HUD Depth: the layers' shift per eye, in the source's pixels along the screen's width
    const float hud_ndc = VideoCore::HudSpacing::HudDepthShiftNdc(
        Settings::values.vr_hud_depth.GetValue(), true);
    const float width_px = along_y ? std::abs(static_cast<float>(src_rect.top) -
                                              static_cast<float>(src_rect.bottom))
                                   : std::abs(static_cast<float>(src_rect.right) -
                                              static_cast<float>(src_rect.left));
    for (int eye = 0; eye < 2; eye++) {
        Push push = base;
        // In the output's direction: a flipped transfer runs the source the other way
        const float along = along_y ? base.map[3] : base.map[1];
        const float sign = RightSide() * (along < 0.0f ? -1.0f : 1.0f);
        const float side = (eye == 0 ? -1.0f : 1.0f) * sign;
        // Window Parallax: the head's sideways move moves both eyes (half eye distances)
        const float holo =
            std::clamp(DS::g_holo_frame.load(std::memory_order_relaxed), -1.0f, 1.0f);
        push.shift[0] = (side + holo * sign) * shift;
        push.layer[2] = side * hud_ndc * 0.5f * width_px;
        Pass(map ? mapped_pipeline : pipeline, color, depth,
             entry->eyes[static_cast<std::size_t>(eye)], AreaOf(dst_rect), push, before, map);
    }
}

void DepthShift::PublishAxis(const Common::Rectangle<u32>& src_rect,
                             const Common::Rectangle<u32>& dst_rect) {
    const ST::Mapping map = ST::MapTransfer({src_rect.left, src_rect.top, src_rect.right,
                                             src_rect.bottom},
                                            {dst_rect.left, dst_rect.top, dst_rect.right,
                                             dst_rect.bottom});
    const bool along_y = DS::ScreenWidthAlongY(dst_rect.GetWidth(), dst_rect.GetHeight());
    const float along = along_y ? map.scale_y : map.scale_x; // the screen's width (BasePush)
    DS::g_top_axis_sign.store(along < 0.0f ? -1.0f : 1.0f, std::memory_order_relaxed);
    DS::g_holo_frame.store(DS::g_holo_x.load(std::memory_order_relaxed), std::memory_order_relaxed);
}

void DepthShift::MakeRight(Surface& color, Surface* depth, int depth_bits,
                           const Common::Rectangle<u32>& src_rect, u32 dst_id, u32 dst_width,
                           u32 dst_height, const Common::Rectangle<u32>& dst_rect) {
    Entry* entry = Prepare(dst_id, dst_width, dst_height);
    if (!entry) {
        return;
    }
    entry->right_only = true;
    float shift = 0.0f;
    bool along_y = false;
    Surface& probe_surface = depth ? *depth : color;
    const Push push = // shift 0: the right eye's own picture, as the blit would show it
        BasePush(color, probe_surface, depth_bits, src_rect, dst_rect, &shift, 0, &along_y);
    Pass(pipeline, color, probe_surface, entry->eyes[1], AreaOf(dst_rect), push);
    if (depth && !scene_probed) {
        const bool eye_conv = Settings::values.vr_eye_tracked_convergence.GetValue() &&
                              (VideoCore::Gaze::g_top_valid.load(std::memory_order_relaxed) ||
                               VideoCore::Gaze::g_valid.load(std::memory_order_relaxed));
        Probe(color, *depth, eye_conv ? push : Wide(push));
    }
    scene_probed = false;
}

void DepthShift::ProbeScene(Surface& color, Surface& depth, const Common::Rectangle<u32>& rect) {
    const float clear = depth.sky_clear_depth;
    const float x0 = static_cast<float>(std::min(rect.left, rect.right));
    const float x1 = static_cast<float>(std::max(rect.left, rect.right));
    const float y0 = static_cast<float>(std::min(rect.bottom, rect.top));
    const float y1 = static_cast<float>(std::max(rect.bottom, rect.top));
    const u32 dw = depth.GetScaledWidth();
    const u32 dh = depth.GetScaledHeight();
    // Standard 240x400 PICA portrait OR 480x400 2x vertical AA (DQ8) both have screen width along Y.
    const bool along_y = dw < dh || (dw * 5 == dh * 6);
    std::array<float, 4> conv{x0 + kProbeFrom * (x1 - x0), y0 + kProbeFrom * (y1 - y0),
                              x0 + (1.0f - kProbeFrom) * (x1 - x0),
                              y0 + (1.0f - kProbeFrom) * (y1 - y0)};
    EyeTrackedConvRect(along_y, x0, y0, x1, y1, conv);
    const Push push{
        .map = {0.0f, 1.0f, 0.0f, 1.0f},
        .src = {static_cast<float>(dw), static_cast<float>(dh), clear,
                DS::Reversed(clear) ? 1.0f : 0.0f},
        .shift = {0.0f, 0.0f, 0.0f, 0.0f},
        .conv = conv,
        .extra = {ST::SkyTolerance(depth.pixel_format == VideoCore::PixelFormat::D16 ? 16 : 24),
                  DS::kNearLimit, 0.0f, 0.0f},
        .layer = {0.0f, 0.0f, 0.0f, depth.IsWBuffered() ? 1.0f : 0.0f},
    };
    Probe(color, depth, push);
    scene_probed = true;
}

void DepthShift::Probe(Surface& color, Surface& depth, const Push& push) {
    if (probe_pending && !scheduler.IsFree(probe_tick)) {
        return; // the last one is still on its way
    }
    if (probe_pending) {
        Convergence(); // take it before it is written again
    }
    if (!probe.image) {
        probe = MakeImage(1, 1);
        const vk::BufferCreateInfo buffer_info{
            .size = 4,
            .usage = vk::BufferUsageFlagBits::eTransferDst,
        };
        const VmaAllocationCreateInfo alloc_info{
            .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT |
                     VMA_ALLOCATION_CREATE_MAPPED_BIT,
            .usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
        };
        VkBuffer unsafe_buffer{};
        VmaAllocationInfo info{};
        const VkBufferCreateInfo unsafe_info = static_cast<VkBufferCreateInfo>(buffer_info);
        if (vmaCreateBuffer(instance.GetAllocator(), &unsafe_info, &alloc_info, &unsafe_buffer,
                            &probe_allocation, &info) != VK_SUCCESS) {
            LOG_ERROR(Render_Vulkan, "True 3D: no memory for the convergence probe");
            return;
        }
        probe_buffer = vk::Buffer{unsafe_buffer};
        probe_mapped = static_cast<u8*>(info.pMappedData);
    }
    if (!probe.image || !probe_mapped) {
        return;
    }
    // The probe's 1x1 viewport: gl_FragCoord is (0.5, 0.5), only conv and the depth matter.
    Pass(probe_pipeline, color, depth, probe, vk::Rect2D{{0, 0}, {1, 1}}, push);
    scheduler.Record([image = probe.image, buffer = probe_buffer](vk::CommandBuffer cmdbuf) {
        const vk::ImageMemoryBarrier to_transfer{
            .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
            .dstAccessMask = vk::AccessFlagBits::eTransferRead,
            .oldLayout = vk::ImageLayout::eGeneral,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = kColorRange,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput,
                               vk::PipelineStageFlagBits::eTransfer, vk::DependencyFlagBits{}, {},
                               {}, to_transfer);
        const vk::BufferImageCopy copy{
            .bufferOffset = 0,
            .imageSubresource{
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .mipLevel = 0,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
            .imageExtent = {1, 1, 1},
        };
        cmdbuf.copyImageToBuffer(image, vk::ImageLayout::eGeneral, buffer, copy);
        const vk::BufferMemoryBarrier to_host{
            .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
            .dstAccessMask = vk::AccessFlagBits::eHostRead,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = buffer,
            .offset = 0,
            .size = VK_WHOLE_SIZE,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                               vk::PipelineStageFlagBits::eHost, vk::DependencyFlagBits{}, {},
                               to_host, {});
    });
    probe_tick = scheduler.CurrentTick();
    probe_pending = true;
    probe_wbuffer = push.layer[3] > 0.5f;
}

float DepthShift::Convergence() {
    if (probe_pending && scheduler.IsFree(probe_tick)) {
        probe_pending = false;
        vmaInvalidateAllocation(instance.GetAllocator(), probe_allocation, 0, VK_WHOLE_SIZE);
        const float raw =
            static_cast<float>(probe_mapped[0] * 256 + probe_mapped[1]) / 65535.0f;
        const bool valid = probe_mapped[2] > 127;
        last_wbuffer = probe_wbuffer;
        const float ease =
            Settings::values.vr_eye_tracked_convergence.GetValue()
                ? DS::EyeConvergenceEase(Settings::values.vr_eye_convergence_speed.GetValue())
                : DS::ConvergenceEase::kEase;
        if (probe_wbuffer) {
            convergence_w = ease_w.Add(raw * raw, valid, ease);
            if (!logged_conv_w && convergence_w > 0.0f) {
                logged_conv_w = true;
                LOG_INFO(Render_Vulkan, "Depth Shift: converged (W-buffer, {:.5f})", convergence_w);
            }
        } else {
            convergence_z = ease_z.Add(raw, valid, ease);
            if (!logged_conv_z && convergence_z > 0.0f) {
                logged_conv_z = true;
                LOG_INFO(Render_Vulkan, "Depth Shift: converged (Z-buffer, {:.5f})", convergence_z);
            }
        }
    }
    return last_wbuffer ? convergence_w : convergence_z;
}

float DepthShift::Convergence(bool want_wbuffer) {
    Convergence();
    if (want_wbuffer) {
        if (convergence_w > 0.0f) {
            return convergence_w;
        }
        // Fallback if a W-buffered draw runs before a W-buffer probe completes while Z-probe ran
        if (convergence_z > 0.0f && convergence_z < 0.9999f) {
            return std::clamp(1.0f - convergence_z, 1e-4f, 0.5f);
        }
        return 0.0f;
    }
    return convergence_z;
}

void DepthShift::Pass(vk::Pipeline pass_pipeline, Surface& color, Surface& depth,
                      const Image& image, const vk::Rect2D& area, const Push& push,
                      Surface* before, const Image* map) {
    const auto set = heap.Commit();
    const vk::ImageView depth_view = map ? map->view
                                     : depth.type == VideoCore::SurfaceType::DepthStencil
                                         ? depth.DepthView()
                                         : depth.ImageView();
    update_queue.AddImageSampler(set, 0, 0, color.ImageView(), linear);
    update_queue.AddImageSampler(set, 1, 0, depth_view, nearest);
    update_queue.AddImageSampler(set, 2, 0, before ? before->ImageView() : color.ImageView(),
                                 linear);

    renderpass_cache.EndRendering(VideoCore::GpuPasses::Why::Convert);
    scheduler.Record([this, pass_pipeline, push, area, set, color_image = color.Image(),
                      before_image = before ? before->Image() : color.Image(),
                      depth_image = map ? map->image : depth.Image(),
                      depth_aspect = map ? vk::ImageAspectFlags{vk::ImageAspectFlagBits::eColor}
                                         : depth.Aspect(),
                      image](vk::CommandBuffer cmdbuf) {
        const std::array pre_barriers = {
            vk::ImageMemoryBarrier{
                .srcAccessMask = vk::AccessFlagBits::eDepthStencilAttachmentWrite |
                                 vk::AccessFlagBits::eColorAttachmentWrite |
                                 vk::AccessFlagBits::eTransferWrite,
                .dstAccessMask = vk::AccessFlagBits::eShaderRead,
                .oldLayout = vk::ImageLayout::eGeneral,
                .newLayout = vk::ImageLayout::eGeneral,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = depth_image,
                .subresourceRange{
                    .aspectMask = depth_aspect,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = VK_REMAINING_ARRAY_LAYERS,
                },
            },
            vk::ImageMemoryBarrier{
                .srcAccessMask =
                    vk::AccessFlagBits::eColorAttachmentWrite | vk::AccessFlagBits::eTransferWrite,
                .dstAccessMask = vk::AccessFlagBits::eShaderRead,
                .oldLayout = vk::ImageLayout::eGeneral,
                .newLayout = vk::ImageLayout::eGeneral,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = color_image,
                .subresourceRange{
                    .aspectMask = vk::ImageAspectFlagBits::eColor,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = VK_REMAINING_ARRAY_LAYERS,
                },
            },
            vk::ImageMemoryBarrier{
                .srcAccessMask =
                    vk::AccessFlagBits::eColorAttachmentWrite | vk::AccessFlagBits::eTransferWrite,
                .dstAccessMask = vk::AccessFlagBits::eShaderRead,
                .oldLayout = vk::ImageLayout::eGeneral,
                .newLayout = vk::ImageLayout::eGeneral,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = before_image,
                .subresourceRange{
                    .aspectMask = vk::ImageAspectFlagBits::eColor,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = VK_REMAINING_ARRAY_LAYERS,
                },
            },
            vk::ImageMemoryBarrier{
                .srcAccessMask =
                    vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eColorAttachmentWrite,
                .dstAccessMask =
                    vk::AccessFlagBits::eColorAttachmentRead | vk::AccessFlagBits::eColorAttachmentWrite,
                .oldLayout = vk::ImageLayout::eGeneral,
                .newLayout = vk::ImageLayout::eGeneral,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = image.image,
                .subresourceRange = kColorRange,
            },
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eLateFragmentTests |
                                   vk::PipelineStageFlagBits::eEarlyFragmentTests |
                                   vk::PipelineStageFlagBits::eColorAttachmentOutput |
                                   vk::PipelineStageFlagBits::eTransfer |
                                   vk::PipelineStageFlagBits::eFragmentShader,
                               vk::PipelineStageFlagBits::eFragmentShader |
                                   vk::PipelineStageFlagBits::eColorAttachmentOutput,
                               vk::DependencyFlagBits::eByRegion, {}, {}, pre_barriers);
        cmdbuf.beginRenderPass({.renderPass = image.shift_map ? map_render_pass : render_pass,
                                .framebuffer = image.framebuffer,
                                .renderArea = area},
                               vk::SubpassContents::eInline);
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eGraphics, pass_pipeline);
        cmdbuf.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, layout, 0, set, {});
        cmdbuf.pushConstants(layout, vk::ShaderStageFlagBits::eFragment, 0, sizeof(push), &push);
        cmdbuf.setViewport(0, vk::Viewport{0.0f, 0.0f, static_cast<float>(image.width),
                                           static_cast<float>(image.height), 0.0f, 1.0f});
        cmdbuf.setScissor(0, area);
        cmdbuf.draw(3, 1, 0, 0);
        cmdbuf.endRenderPass();
        const vk::ImageMemoryBarrier after{
            .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
            .dstAccessMask = vk::AccessFlagBits::eShaderRead,
            .oldLayout = vk::ImageLayout::eGeneral,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image.image,
            .subresourceRange = kColorRange,
        };
        cmdbuf.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput,
                               vk::PipelineStageFlagBits::eFragmentShader,
                               vk::DependencyFlagBits::eByRegion, {}, {}, after);
    });
    scheduler.MakeDirty(StateFlags::Pipeline);
}

void DepthShift::Invalidate(u32 dst_id) {
    for (Entry& e : entries) {
        if (e.surface_id == dst_id) {
            e.valid = false;
        }
    }
}

void DepthShift::Forget(u32 surface_id) {
    for (auto it = entries.begin(); it != entries.end();) {
        if (it->surface_id == surface_id) {
            for (Image& image : it->eyes) {
                Retire(image);
            }
            it = entries.erase(it);
        } else {
            ++it;
        }
    }
}

vk::ImageView DepthShift::ViewFor(u32 dst_id, int eye) const {
    for (const Entry& e : entries) {
        if (e.surface_id == dst_id && e.valid) {
            if (eye == 0 && e.right_only) {
                return {}; // True 3D: the left eye is the transferred picture
            }
            return e.eyes[eye == 0 ? 0 : 1].view;
        }
    }
    return {};
}

} // namespace Vulkan
