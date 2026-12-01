// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame kiuhud2: the bottom screen's HUD pieces' own draws (video_core/kiu_hud2.h), kept on
// the rasterizer's side as the talk's (vk_kiu_talk.h), to draw them again with the game's alpha
// (RendererVulkan::DrawKiuHud2) and without the backdrop.

#pragma once

#include <array>
#include <string>
#include <utility>
#include <vector>

#include "video_core/kiu_hud2.h"
#include "video_core/kiu_talk.h"
#include "video_core/pica/regs_internal.h"

namespace Memory {
class MemorySystem;
}

namespace Vulkan {

/// The emulation thread.
class KiuHud2Draws {
public:
    struct Sprite {
        VideoCore::KiuTalk::Quad quad;
        VideoCore::KiuHud2::Region region = VideoCore::KiuHud2::Region::None;
        bool plain = true;    ///< textured (else the colour alone: left out)
        int tev = 1;          ///< the pass's (vk_kiu_talk.cpp): 1 texture times colour, 3 words,
                              ///< 4 / 5: texture 0's colour, alpha texture 1's alpha / red,
                              ///< 6: an icon on white (alpha from 1 - red, 1 - green)
        uint32_t set = 0;     ///< which of the draws' texture pairs (Pairs)
        std::string stages;   ///< the trace's: the TEV stages that do something
        uint32_t texture = 0; ///< which of the draws' textures
        uint32_t draw = 0;    ///< which draw of the region
        uint32_t sources = 0, modifiers = 0, ops = 0; ///< its last TEV stage (the trace's)
        uint32_t format = 0;                          ///< texture 0's
    };

    void Tick() {
        ++tick;
    }
    /// A draw from the vertex buffers, about to be drawn: kept when it is a piece's.
    void Note(const Pica::RegsInternal& regs, Memory::MemorySystem& memory);
    /// The game's last bottom screen's (it draws every other frame).
    bool Fresh() const {
        return tick - drawn <= 6;
    }
    /// The item held's: only its last draw (the icon, not its tab).
    bool Keep(const Sprite& s) const {
        return s.region != VideoCore::KiuHud2::Region::Held || s.draw + 1 == held_draws;
    }
    const std::vector<Sprite>& Sprites() const {
        return sprites;
    }
    const std::vector<Pica::TexturingRegs::FullTextureConfig>& Textures() const {
        return textures;
    }
    /// Each draw's textures: 0 and 1 (1 the same as 0 when it has none), indices into Textures().
    const std::vector<std::pair<uint32_t, uint32_t>>& Pairs() const {
        return pairs;
    }

private:
    void NewPicture();

    std::vector<Sprite> sprites;
    std::vector<Pica::TexturingRegs::FullTextureConfig> textures;
    std::vector<std::pair<uint32_t, uint32_t>> pairs;
    uint32_t held_draws = 0;
    std::string traced;
    u64 tick = 0, drawn = 0;
    u32 offset = UINT32_MAX;
    static constexpr std::size_t kMost = 160;
};

} // namespace Vulkan
