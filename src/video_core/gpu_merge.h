// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame gpumerge: fewer render pass breaks on the game's targets. A tiler (the Frame's
// Adreno) stores a whole target out of its tile memory when a pass ends and loads it back when
// the next pass on it begins. Kid Icarus: Uprising draws its effects and HUD a piece at a time,
// each into the left eye's picture and then the right's, so the two pictures took turns: a pass
// of one or two draws each, a store and a load of the whole picture each time (GPU-MERGE.md).
//
// eyes: while a pass is open on one target and the next draw goes to another target of the same
//       size and formats (no attachment shared), the open pass stays open and the other target's
//       draws are recorded aside, as one pass that goes in after it when the run ends. A run ends
//       at anything else: work outside passes (a copy, a clear, an upload, a readback, a submit,
//       the presentation), a third target, a draw that samples either target, or one outside its
//       pass's area. Nothing reads what the other target's pass drew in between, so the order
//       of the two passes does not change a pixel.
// fov:  the foveation rate image moves to the gaze only where a pass on its picture begins,
//       never in the middle of one or of a run (it moved on any draw after the gaze had moved a
//       texel, and each move ended the pass).
//
// The test switch AZAHARFRAME_GPU_MERGE (live, read once a game frame): unset or 1 = both on,
// 0 = both off (as before), or a comma list of the ones to keep on ("eyes", "fov").
// Pure (unit-tested: src/tests/video_core/gpu_merge.cpp).

#pragma once

#include <algorithm>
#include <cstdint>
#include <string_view>

namespace VideoCore::GpuMerge {

inline constexpr const char* kSwitch = "AZAHARFRAME_GPU_MERGE";

struct Flags {
    bool eyes = true;
    bool fov = true;
    bool operator==(const Flags&) const = default;
};

/// The switch's value (nullptr or empty: unset).
inline Flags Parse(const char* text) {
    const std::string_view v = text ? std::string_view{text} : std::string_view{};
    if (v.empty() || v == "1") {
        return {};
    }
    Flags f{false, false};
    std::size_t start = 0;
    while (start <= v.size()) {
        const std::size_t end = std::min(v.find(',', start), v.size());
        const std::string_view word = v.substr(start, end - start);
        if (word == "eyes") {
            f.eyes = true;
        } else if (word == "fov") {
            f.fov = true;
        }
        start = end + 1;
    }
    return f;
}

/// A render area (offset and size, as vk::Rect2D holds it).
struct Area {
    std::int64_t x = 0;
    std::int64_t y = 0;
    std::int64_t width = 0;
    std::int64_t height = 0;
};

/// Whether `inner` lies inside `outer`.
constexpr bool Inside(const Area& outer, const Area& inner) {
    return inner.x >= outer.x && inner.y >= outer.y &&
           inner.x + inner.width <= outer.x + outer.width &&
           inner.y + inner.height <= outer.y + outer.height;
}

/// A render pass as the decision sees it (handles as numbers).
struct Pass {
    std::uint64_t framebuffer = 0;
    std::uint64_t render_pass = 0;
    Area area;
    std::uint64_t color = 0; ///< the colour attachment's image, 0 without one
    std::uint64_t depth = 0; ///< the depth attachment's image, 0 without one
    std::uint32_t width = 0; ///< the target's size
    std::uint32_t height = 0;
    bool game = false;   ///< one of the game's framebuffers (not a helper's pass)
    bool shadow = false; ///< shadow rendering (a storage image)
    bool clear = false;  ///< begins with a clear
};

/// A draw for `next` may go on in the pass `open` (the same framebuffer, inside its area).
constexpr bool Joins(const Pass& open, const Pass& next) {
    return open.framebuffer == next.framebuffer && open.render_pass == next.render_pass &&
           !open.clear && !next.clear && Inside(open.area, next.area);
}

/// Two passes may be open at once, one of them recorded aside: two of the game's targets of the
/// same size and formats, sharing no image.
constexpr bool Pairs(const Pass& open, const Pass& next) {
    const auto shares = [](std::uint64_t image, const Pass& p) {
        return image != 0 && (image == p.color || image == p.depth);
    };
    return open.game && next.game && !open.shadow && !next.shadow && !open.clear &&
           !next.clear && open.color != 0 && next.color != 0 &&
           open.framebuffer != next.framebuffer && open.render_pass == next.render_pass &&
           open.width == next.width && open.height == next.height && !shares(open.color, next) &&
           !shares(open.depth, next);
}

/// What a draw into `next` does, given the open pass (if any) and the pass recorded aside (if a
/// run is on).
enum class Step {
    Continue, ///< it goes on in the open pass
    Switch,   ///< it goes on in the pass recorded aside, which becomes the open one
    Start,    ///< a run begins: the open pass stays open, the draw's pass is recorded aside
    Close,    ///< the run ends (both passes end), then its pass begins as usual
    Begin,    ///< the open pass ends and its pass begins, as without this
};

constexpr Step Decide(const Pass* open, const Pass* aside, const Pass& next, bool eyes) {
    if (aside) {
        if (open && Joins(*open, next)) {
            return Step::Continue;
        }
        return Joins(*aside, next) ? Step::Switch : Step::Close;
    }
    if (eyes && open && Pairs(*open, next)) {
        return Step::Start;
    }
    return Step::Begin;
}

/// A run must end before a draw that samples `image` (either pass may hold what it reads).
constexpr bool Samples(const Pass& open, const Pass& aside, std::uint64_t image) {
    return image != 0 && (image == open.color || image == open.depth || image == aside.color ||
                          image == aside.depth);
}

} // namespace VideoCore::GpuMerge
