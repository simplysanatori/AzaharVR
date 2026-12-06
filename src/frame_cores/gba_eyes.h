// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

#include "common/diorama_layers.h"
#include "common/layer_depth.h"
#include "frame_cores/frame_driver.h"

struct mCore;

namespace FrameCores {

/// Where a background takes its picture from.
struct GbaMapLayer {
    uint32_t tiles = 0; ///< character base
    uint32_t map = 0;   ///< screen base
    uint32_t size = 0;
    uint32_t x = 0;
    uint32_t y = 0;
};

/// The third-generation Pokemon games, and hacks of them, by the cartridge's code.
constexpr bool IsGen3Pokemon(std::string_view code) {
    return code.starts_with("AXV") || code.starts_with("AXP") || code.starts_with("BPR") ||
           code.starts_with("BPG") || code.starts_with("BPE");
}

/// Backgrounds 1 to 3 are one map: those games draw a place's 16x16 blocks with two of the three
/// each, whichever the block has, so the ground and a house are cut up between them. Apart, the
/// picture tears; they are one surface.
constexpr bool IsOneMap(const GbaMapLayer& a, const GbaMapLayer& b, const GbaMapLayer& c) {
    const auto together = [](const GbaMapLayer& l, const GbaMapLayer& r) {
        return l.tiles == r.tiles && l.size == r.size && l.x == r.x && l.y == r.y &&
               l.map != r.map;
    };
    return together(a, b) && together(b, c) && a.map != c.map;
}

/// 3D Diorama: the plane (1 farthest map .. 3, 5 the front) a background pixel goes on, by its
/// priority (0..3) and background (0..3). One map (IsOneMap): backgrounds 1 to 3 share the
/// farthest plane, as Layer Depth does, so the map isn't torn into strips. `split_all`: force
/// each hardware background onto its own plane (BG3->1, BG2->2, BG1->3, BG0->5) even when
/// priorities tie or IsOneMap is true.
constexpr std::size_t GbaDioramaPlane(uint32_t priority, uint32_t background, bool one_map,
                                      bool split_all = false) {
    if (split_all) {
        return background == 0 ? 5 : 4 - std::min<uint32_t>(background, 3u);
    }
    if (one_map && background != 0) {
        return 1;
    }
    return priority == 0 ? 5 : 4 - priority;
}

/// 3D Diorama: the plane a sprite of `sprite_priority` stands on: the background drawn right
/// behind it (the first shown one with a priority at or after its own; of one priority, the lowest
/// number is in front), else the scene's back plane (1). `shown[i]`/`priority[i]`: background i.
constexpr std::size_t GbaSpritePlane(uint32_t sprite_priority, const std::array<bool, 4>& shown,
                                     const std::array<uint32_t, 4>& priority, bool one_map,
                                     bool split_all = false) {
    for (uint32_t p = sprite_priority; p < 4; ++p) {
        for (uint32_t bg = 0; bg < 4; ++bg) {
            if (shown[bg] && priority[bg] == p) {
                return GbaDioramaPlane(p, bg, one_map, split_all);
            }
        }
    }
    return 1;
}

/// True when GBA background `bg` (0..3) uses affine/bitmap coordinates (`sx`, `sy`, `dx`, `dy`)
/// in video `mode` (DISPCNT & 7): Mode 1 BG2, Mode 2 BG2/3, and bitmap Modes 3..5 BG2.
constexpr bool IsGbaAffineBg(uint32_t mode, std::size_t bg) {
    return (mode == 1 && bg == 2) || (mode == 2 && (bg == 2 || bg == 3)) ||
           (mode >= 3 && mode <= 5 && bg == 2);
}

/// Shift an affine/bitmap GBA background right on screen by `shift` pixels.
/// mGBA samples column `outX` at `(sx + outX * dx, sy + outX * dy)`, so shifting the image right
/// by `shift` pixels subtracts `shift * (dx, dy)` from the scanline reference point.
constexpr void ShiftGbaAffine(int32_t& sx, int32_t& sy, int16_t dx, int16_t dy, int32_t shift) {
    sx -= shift * static_cast<int32_t>(dx);
    sy -= shift * static_cast<int32_t>(dy);
}

/// The two eyes' pictures of a GBA game (Layer Depth): a software renderer for each that draws each
/// line from what the game's has as it draws it, with the layers moved. They sit below whatever a
/// driver hooks above them, so a layer or sprite the driver leaves out is left out here too.
class GbaEyes {
public:
    GbaEyes();
    ~GbaEyes();

    GbaEyes(const GbaEyes&) = delete;
    GbaEyes& operator=(const GbaEyes&) = delete;

    /// Before a driver is made: one that hooks the renderer keeps what it finds there. False: the
    /// game is not drawn by mGBA's software renderer.
    bool Attach(mCore* game);
    /// After the driver is gone, before the core is.
    void Detach();

    /// 0: nothing is drawn. Up to 3.
    void SetDepth(uint32_t level);
    /// Common::LayerDepth::MaxShift; 0: nothing is drawn.
    void SetMaxShift(float share);
    /// Enable 6-layer RGBA8888 extraction (Backdrop, Prio 3..1, Sprites, Prio 0/HUD) for 3D Diorama.
    void SetExtractLayers(bool on);

    /// Around the game's own frame. Frames a driver runs to draw one again are not drawn here.
    void BeginFrame();
    void EndFrame();

    /// Of the last frame, until the next. None while off.
    DriverPicture Picture(Common::LayerDepth::Eye eye) const;
    /// The game's, as its renderer drew it: without what a driver painted on it since.
    DriverPicture GamePicture() const;
    /// AzaharVR passthrough: See-Through Sky: the eyes' pictures have alpha 0 on their backmost
    /// layer (the backdrop, and the farthest backgrounds where nearer ones are there too).
    bool Keyed() const;
    /// FrameOutput::layer_shift for the two.
    float EdgeShift() const;
    /// Populates a 6-layer back-to-front Diorama StackView (returns false if not extracted).
    bool ExportDiorama(Common::Diorama::StackView& out) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace FrameCores
