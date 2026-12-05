// Adapter for mGBA (endrift, MPL-2.0)
// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "common/diorama_layers.h"
#include "common/layer_depth.h"
#include "frame_cores/frame_driver.h"

struct mCore;

namespace FrameCores {

/// Hardware PPU buckets extracted from a single Game Boy / Game Boy Color scanline pass.
/// Ordered strictly back-to-front so visual occlusion matches 3D depth order:
/// Backdrop < SpritesBehind < BgLow < SpritesFront < BgHigh (CGB bit 7) < Window (HUD).
enum class GbLayerId : uint32_t {
    Backdrop = 0,
    SpritesBehind = 1,
    BgLow = 2,
    SpritesFront = 3,
    BgHigh = 4,
    Window = 5,
};

constexpr std::size_t kGbLayerCount = 6;
constexpr uint32_t kGbMaxDepthStep = 4;

/// Default depth step (0 = screen plane, kGbMaxDepthStep = farthest) for each GB/GBC bucket.
/// Sprites are on the background they stand on (apart, each eye sees them somewhere else); the
/// front ones a hair in front of it (GbEyes::ExportDiorama).
constexpr uint32_t GbLayerStep(GbLayerId id) {
    switch (id) {
    case GbLayerId::Backdrop:
        return 4;
    case GbLayerId::SpritesBehind:
        return 2;
    case GbLayerId::BgLow:
        return 2;
    case GbLayerId::SpritesFront:
        return 2;
    case GbLayerId::BgHigh:
        return 0;
    case GbLayerId::Window:
        return 0;
    }
    return 0;
}

/// Human-readable layer identifier matching RetroDepth / diorama profile conventions.
constexpr const char* GbLayerName(GbLayerId id) {
    switch (id) {
    case GbLayerId::Backdrop:
        return "backdrop";
    case GbLayerId::SpritesBehind:
        return "sprites_behind";
    case GbLayerId::BgLow:
        return "background";
    case GbLayerId::SpritesFront:
        return "sprites_front";
    case GbLayerId::BgHigh:
        return "bg_high";
    case GbLayerId::Window:
        return "window";
    }
    return "background";
}

/// Single-pass 6-layer Game Boy / GBC stereo renderer & diorama layer extractor.
/// Replaces ShadowEye: hooks mGBA's GBVideoSoftwareRenderer::drawRange directly on the game core
/// (no second GB core, no per-frame savestate copy), extracting 6 hardware layers with per-pixel
/// palette owner IDs and compositing Left/Right eye pictures with Dominant Eye, Invert Depth,
/// all 4 EdgeModes, and See-Through Sky passthrough keying.
class GbEyes {
public:
    static constexpr uint32_t kWidth = 160;
    static constexpr uint32_t kHeight = 144;
    static constexpr uint16_t kOwnerNone = 0xFFFFu;

    GbEyes();
    ~GbEyes();

    GbEyes(const GbEyes&) = delete;
    GbEyes& operator=(const GbEyes&) = delete;

    /// True if `game` uses mGBA's GB software renderer and can be hooked.
    static bool Fits(mCore* game);

    /// Attach to `game`'s GB video renderer. False if unsupported.
    bool Attach(mCore* game);
    /// Restore original drawRange hook.
    void Detach();

    /// 0: off. Up to Common::LayerDepth::kMaxLevel.
    void SetDepth(uint32_t level);
    /// Common::LayerDepth::MaxShift; 0: off.
    void SetMaxShift(float share);
    /// Force extraction of all 6 RGBA layer buffers even when Classic Shift is off (for Diorama).
    void SetExtractLayers(bool on);

    /// Bracket the game's core->runFrame(core).
    void BeginFrame();
    void EndFrame();

    /// Stereo eye pictures (XBGR8888 / ABGR8888 with alpha keyed when Keyed() is true).
    DriverPicture Picture(Common::LayerDepth::Eye eye) const;
    bool Keyed() const;
    float EdgeShift() const;

    /// Extracted 160x144 RGBA8888 layer pixels (alpha=255 opaque, 0 transparent) for 3D Diorama.
    const uint32_t* LayerPixels(GbLayerId id) const;
    /// Extracted 160x144 per-pixel owner IDs (0..7 BG pal, 8..15 OBJ pal, 16..23 Window, 0xFFFF none).
    const uint16_t* LayerOwners(GbLayerId id) const;
    bool HasLayers() const;
    /// Populates a 6-layer back-to-front Diorama StackView (returns false if layers not extracted).
    bool ExportDiorama(Common::Diorama::StackView& out) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace FrameCores
