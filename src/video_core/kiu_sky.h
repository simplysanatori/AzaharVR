// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <array>
#include <atomic>
#include "common/common_types.h"

/// AzaharVR: the sky kept in Angel's Aim's First Person. Kid Icarus: Uprising leaves its sky dome
/// out for about ten frames where an air battle's section changes (Chapter 1: the canyon, the
/// grass before the city), with its own camera too. The flat game never clears its colour, so the
/// last frame's sky stays there; Angel's Aim clears what nothing draws (kiu_clear.h), which was
/// black. With this on, that clear is the sky's colour instead: the average of a picture just after
/// its sky was drawn (sampled on the GPU now and then, read back once done, never waited for), held
/// while the sky is missing, dropped after kExpirePictures pictures without one.
namespace VideoCore::KiuSky {

/// Set by frame_xr/kiu_hooks.cpp: First Person, unless AZAHARFRAME_KIU_KEEP_SKY=0.
inline std::atomic<bool> g_on{false};

/// The switch's value (null: not set) in First Person or not.
inline bool Wanted(bool first_person, const char* text) {
    return first_person && !(text && text[0] == '0' && text[1] == '\0');
}

/// A test aid: AZAHARFRAME_KIU_KEEP_SKY=<RRGGBB> clears to that colour instead (0xFF000000 | RGB
/// as RGBA bytes' order R, G, B), to see where the clear shows at all. 0: not a colour.
inline u32 TestColour(const char* text) {
    if (!text) {
        return 0;
    }
    u32 v = 0;
    for (int i = 0; i < 6; ++i) {
        const char c = text[i];
        const int d = c >= '0' && c <= '9'   ? c - '0'
                      : c >= 'a' && c <= 'f' ? c - 'a' + 10
                      : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                             : -1;
        if (d < 0) {
            return 0;
        }
        v = v * 16 + static_cast<u32>(d);
    }
    return text[6] == '\0' ? 0xFF000000u | v : 0;
}
inline std::atomic<u32> g_test_colour{0};

/// The game's sky dome: one mesh of 1440 indices for every dome seen (Chapter 1's three, each
/// with its own texture: 1846CF80, 1846E480, 18538400 in the European game), drawn through the
/// world's camera, textured, opaque and writing depth. Its projection has no far plane, but
/// neither has the world's, so that tells nothing.
constexpr u32 kDomeIndices = 1440;
inline bool SkyDraw(bool world, u32 indices, bool textured, bool opaque, bool depth_write) {
    return world && indices == kDomeIndices && textured && opaque && depth_write;
}

/// The colour held for the clear. One for both eyes; the render thread's only.
class Hold {
public:
    static constexpr u32 kExpirePictures = 120; ///< about 2 s of both eyes' pictures at 30 FPS
    static constexpr s64 kSampleNs = 250'000'000;

    /// A picture is cleared: the colour (RGBA, 0 to 1), black while none is held.
    std::array<float, 4> ClearColour() {
        if (since_sky < kExpirePictures) {
            ++since_sky;
        } else {
            held = false;
        }
        return held ? colour : std::array<float, 4>{};
    }
    /// A sky draw went into the picture.
    void SkyDrawn() {
        since_sky = 0;
    }
    /// Whether to sample now (at most every kSampleNs); taken if so.
    bool SampleDue(s64 now_ns) {
        if (sampled_ns != 0 && now_ns - sampled_ns < kSampleNs && now_ns >= sampled_ns) {
            return false;
        }
        sampled_ns = now_ns;
        return true;
    }
    /// A sample read back (RGBA8).
    void Sampled(const std::array<u8, 4>& rgba) {
        for (std::size_t i = 0; i < 4; ++i) {
            colour[i] = static_cast<float>(rgba[i]) / 255.0f;
        }
        held = since_sky < kExpirePictures;
    }
    bool Held() const {
        return held;
    }
    void Reset() {
        *this = Hold{};
    }

private:
    std::array<float, 4> colour{};
    bool held = false;
    u32 since_sky = kExpirePictures;
    s64 sampled_ns = 0;
};

} // namespace VideoCore::KiuSky
