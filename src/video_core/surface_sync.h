// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame eyeshaders: barriers a new surface's first render pass waits on (EYE-SHADERS.md).
// Kid Icarus: Uprising draws its glow into targets inside the right eye's depth buffer; the cache
// makes them again each frame (more often while the GPU is behind, when a freed one cannot be
// taken back yet), and each new one went into its first render pass with nothing waiting for:
//
// first: what a clear, copy or upload wrote into it. A surface's barriers named the attachment
//        stages only once it had been a framebuffer, so the fill before its first pass was made
//        visible to transfers and shaders, not to the pass that loads it.
// init:  its image's first layout (undefined to general), ordered before nothing after it.
// copy:  the copy for a draw that samples its own target: the target's barrier after it let the
//        next pass write, not load (both eyes' pictures).
//
// The test switch AZAHARFRAME_SURFACE_SYNC (live, read once a game frame): unset or 1 = all on,
// 0 = all off (as before), or a comma list of the ones to keep on ("first", "init", "copy").
// Pure (unit-tested: src/tests/video_core/surface_sync.cpp).

#pragma once

#include <atomic>
#include <string_view>

namespace VideoCore::SurfaceSync {

inline constexpr const char* kSwitch = "AZAHARFRAME_SURFACE_SYNC";

struct Flags {
    bool first = true;
    bool init = true;
    bool copy = true;
    bool operator==(const Flags&) const = default;
};

inline Flags Parse(const char* value) {
    if (!value) {
        return {};
    }
    const std::string_view v{value};
    if (v.empty() || v == "1") {
        return {};
    }
    Flags f{false, false, false};
    std::string_view rest = v;
    while (!rest.empty()) {
        const auto comma = rest.find(',');
        const std::string_view item = rest.substr(0, comma);
        f.first |= item == "first";
        f.init |= item == "init";
        f.copy |= item == "copy";
        rest = comma == std::string_view::npos ? std::string_view{} : rest.substr(comma + 1);
    }
    return f;
}

/// Read by the renderer's thread, set once a game frame (RenderManager).
inline std::atomic<bool> g_first{true};
inline std::atomic<bool> g_init{true};
inline std::atomic<bool> g_copy{true};

inline void Set(const Flags& f) {
    g_first.store(f.first, std::memory_order_relaxed);
    g_init.store(f.init, std::memory_order_relaxed);
    g_copy.store(f.copy, std::memory_order_relaxed);
}

/// Whether a surface's barriers name its attachment's stages and accesses: once it has been a
/// framebuffer, or (first) whenever it can be one.
inline bool AttachmentStages(bool is_framebuffer, bool can_be_attachment, bool first) {
    return is_framebuffer || (first && can_be_attachment);
}

} // namespace VideoCore::SurfaceSync
