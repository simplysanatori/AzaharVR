// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR: work left out of a PICA draw where the picture stays the same (the ideas and most of
// the code are Azahar RF's, rfandango/azahar-rf). Each has a switch in the ini's [VR] section
// (citra_qt's QtConfig::ReadVrValues, no menu row, on by default), read when the app starts.

#pragma once

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <string>
#include <fmt/format.h>
#include "common/common_types.h"
#include "video_core/pica/regs_rasterizer.h"

namespace VideoCore::DrawSavings {

/// vr_draw_skip_copy_blend: no blending where it only copies the source.
inline std::atomic<bool> g_skip_copy_blend{true};

/// vr_draw_viewport_depth: the PICA depth range through the viewport. 0 off, 1 on, 2 (a test
/// aid) a reversed range too on every driver.
inline std::atomic<u32> g_viewport_depth{1};

/// vr_draw_depth_only_shader: no lighting or combiners in a draw that writes no colour.
inline std::atomic<bool> g_depth_only_shader{true};

/// vr_draw_skip_black_lights: the terms of a light whose colour is black left out of the shader.
inline std::atomic<bool> g_skip_black_lights{true};

/// How a draw gets its depth: through the viewport, or written by the shader, and why.
enum class DepthPath : u32 {
    Viewport,
    WBuffer,    ///< depth over w: not linear in the rasterized depth
    OutOfRange, ///< an end outside 0..1, which a viewport cannot hold
    NotANumber,
    Reversed, ///< nearer is larger, on a driver not known to take that
    Shadow,   ///< a shadow map: no depth attachment
    Off,      ///< the switch
    Count,
};

struct DepthRange {
    DepthPath path = DepthPath::Off;
    float min = 0.0f; ///< the viewport's; 0..1 whenever the shader writes depth
    float max = 1.0f;

    bool FromViewport() const {
        return path == DepthPath::Viewport;
    }
};

/// The PICA maps depth as z/w * scale + offset. The rasterized depth is -z/w in 0..1, so with
/// Z-buffering depth = offset - scale * rasterized depth, which the viewport transform does by
/// itself where both ends are in 0..1. The fragment shader then leaves depth alone, and the GPU
/// can reject hidden fragments before it runs.
inline DepthRange DepthRangeOf(bool w_buffer, bool shadow, float scale, float offset,
                               bool reversed_ok) {
    if (shadow) {
        return {DepthPath::Shadow};
    }
    if (w_buffer) {
        return {DepthPath::WBuffer};
    }
    const float min = offset;
    const float max = offset - scale;
    if (std::isnan(min) || std::isnan(max)) {
        return {DepthPath::NotANumber};
    }
    if (!(min >= 0.0f && min <= 1.0f && max >= 0.0f && max <= 1.0f)) {
        return {DepthPath::OutOfRange};
    }
    if (min > max && !reversed_ok) {
        return {DepthPath::Reversed};
    }
    return {DepthPath::Viewport, min, max};
}

inline DepthRange DepthRangeOf(const Pica::RasterizerRegs& regs, bool shadow, bool turnip) {
    const u32 mode = g_viewport_depth.load(std::memory_order_relaxed);
    if (mode == 0) {
        return {DepthPath::Off};
    }
    return DepthRangeOf(regs.depthmap_enable == Pica::RasterizerRegs::DepthBuffering::WBuffering,
                        shadow, Pica::f24::FromRaw(regs.viewport_depth_range).ToFloat32(),
                        Pica::f24::FromRaw(regs.viewport_depth_near_plane).ToFloat32(),
                        turnip || mode >= 2);
}

/// Draws by DepthPath since the last Take (the "xr: perf draws" line, frame_xr/app.cpp).
using DepthCounts = std::array<u32, static_cast<std::size_t>(DepthPath::Count)>;
inline std::array<std::atomic<u32>, static_cast<std::size_t>(DepthPath::Count)> g_depth_draws{};

inline void Note(DepthPath path) {
    g_depth_draws[static_cast<std::size_t>(path)].fetch_add(1, std::memory_order_relaxed);
}

inline DepthCounts TakeDepthDraws() {
    DepthCounts out{};
    for (std::size_t i = 0; i < out.size(); i++) {
        out[i] = g_depth_draws[i].exchange(0, std::memory_order_relaxed);
    }
    return out;
}

/// Draws given a shader without colour since the last Take.
inline std::atomic<u32> g_colorless_draws{0};

/// "1200 draws, viewport depth 1100 (91.7%), W-buffer 0, shader depth 100 (out of range 100, not
/// a number 0, reversed 0, shadow 0, off 0)"
inline std::string Line(const DepthCounts& c) {
    const auto n = [&c](DepthPath p) { return c[static_cast<std::size_t>(p)]; };
    u32 all = 0;
    for (const u32 v : c) {
        all += v;
    }
    const u32 by_viewport = n(DepthPath::Viewport);
    const u32 w = n(DepthPath::WBuffer);
    return fmt::format("{} draws, viewport depth {} ({:.1f}%), W-buffer {}, shader depth {} (out "
                       "of range {}, not a number {}, reversed {}, shadow {}, off {})",
                       all, by_viewport, all ? 100.0 * by_viewport / all : 0.0, w,
                       all - by_viewport - w, n(DepthPath::OutOfRange), n(DepthPath::NotANumber),
                       n(DepthPath::Reversed), n(DepthPath::Shadow), n(DepthPath::Off));
}

} // namespace VideoCore::DrawSavings
