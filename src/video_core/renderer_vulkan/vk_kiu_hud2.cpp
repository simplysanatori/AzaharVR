// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame kiuhud2: vk_kiu_hud2.h.

#include <algorithm>
#include <cstring>
#include <fmt/format.h>

#include "common/logging/log.h"
#include "core/memory.h"
#include "video_core/renderer_vulkan/vk_kiu_hud2.h"

namespace Vulkan {

namespace K2 = VideoCore::KiuHud2;
namespace KT = VideoCore::KiuTalk;

void KiuHud2Draws::NewPicture() {
    if (K2::g_live.trace.load(std::memory_order_relaxed)) {
        std::string now;
        for (const Sprite& s : sprites) {
            now += fmt::format(" {}{}{} t{} f{} [{}] c{:08X} {:.0f},{:.0f}..{:.0f},{:.0f}",
                               static_cast<int>(s.region), s.plain ? "" : "c", s.draw, s.tev,
                               s.format, s.stages, s.quad.color[0], s.quad.x[0], s.quad.y[0],
                               s.quad.x[3], s.quad.y[3]);
        }
        if (now != traced) {
            LOG_INFO(Render_Vulkan, "kiu hud2: {} sprites, {} textures:{}", sprites.size(),
                     textures.size(), now);
            traced = std::move(now);
        }
    }
    sprites.clear();
    textures.clear();
    pairs.clear();
    held_draws = 0;
}

void KiuHud2Draws::Note(const Pica::RegsInternal& regs, Memory::MemorySystem& memory) {
    const VideoCore::KiuHud::Batch batch = K2::g_live.GetBatch();
    if (batch.quads == 0) {
        NewPicture();
        offset = UINT32_MAX;
        return;
    }
    const auto& va = regs.pipeline.vertex_attributes;
    const auto& loader = va.attribute_loaders[0];
    const auto& index_array = regs.pipeline.index_array;
    const u32 base = va.GetPhysicalBaseAddress();
    // The bottom screen's, of the batch, its indices 16 bit and its vertices 24 bytes.
    if (Pica::f24::FromRaw(regs.rasterizer.viewport_size_y).ToFloat32() * 2.0f != 320.0f ||
        index_array.format.Value() == 0 ||
        !VideoCore::KiuHud::InBatch(batch, base, index_array.offset, regs.pipeline.num_vertices) ||
        loader.byte_count != 24) {
        return;
    }
    if (index_array.offset <= offset) { // a picture's draws go up through the batch's indices
        NewPicture();
    }
    offset = index_array.offset;
    drawn = tick;

    const u8* const index = memory.GetPhysicalPointer(base + index_array.offset);
    if (!index) {
        return;
    }
    const auto read = [&](u32 q, KT::Quad& out) {
        u16 first = 0xFFFF;
        for (u32 k = 0; k < 6; ++k) {
            u16 i;
            std::memcpy(&i, index + (q * 6 + k) * 2, 2);
            first = std::min(first, i);
        }
        for (u32 k = 0; k < 4; ++k) { // top left, top right, bottom left, bottom right
            const u8* const v =
                memory.GetPhysicalPointer(base + loader.data_offset + (first + k) * 24u);
            if (!v) {
                return false;
            }
            float f[6];
            std::memcpy(f, v, sizeof f);
            std::memcpy(&out.color[k], v + 12, 4);
            out.x[k] = f[0];
            out.y[k] = f[1];
            out.u[k] = f[4];
            out.v[k] = f[5];
        }
        return KT::Finite(out);
    };
    const u32 quads = regs.pipeline.num_vertices / 6;
    if (quads == 0 || sprites.size() + quads > kMost) {
        return;
    }
    // The draw's bounds say whose it is.
    std::vector<KT::Quad> read_quads(quads);
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (u32 q = 0; q < quads; ++q) {
        if (!read(q, read_quads[q])) {
            return;
        }
        for (int k = 0; k < 4; ++k) {
            x0 = std::min(x0, read_quads[q].x[k]);
            x1 = std::max(x1, read_quads[q].x[k]);
            y0 = std::min(y0, read_quads[q].y[k]);
            y1 = std::max(y1, read_quads[q].y[k]);
        }
    }
    const K2::Region region = K2::RegionOf(x0, y0, x1, y1);
    if (region == K2::Region::None) {
        return;
    }
    // Only what is drawn over (source alpha, one minus source alpha), as the game's 2D is.
    using Factor = Pica::FramebufferRegs::BlendFactor;
    const auto& om = regs.framebuffer.output_merger;
    if (om.alphablend_enable == 0 ||
        om.alpha_blending.factor_source_rgb != Factor::SourceAlpha ||
        om.alpha_blending.factor_dest_rgb != Factor::OneMinusSourceAlpha) {
        return;
    }
    const auto& tex = regs.texturing;
    Sprite s;
    s.region = region;
    s.plain = tex.main_config.texture0_enable != 0;
    s.draw = region == K2::Region::Held ? held_draws++ : 0;
    s.format = static_cast<u32>(tex.texture0_format.Value());
    const auto stages = tex.GetTevStages();
    int last = -1;
    int texture1_alpha = -1; // the modifier texture 1 is read with for alpha (0 alpha, 2 red)
    for (int i = 0; i < 6; ++i) {
        const auto& st = stages[i];
        if (st.sources_raw == 0x0FFF0FFF && st.modifiers_raw == 0 && st.ops_raw == 0 &&
            st.scales_raw == 0) {
            continue;
        }
        last = i;
        if (K2::g_live.trace.load(std::memory_order_relaxed)) {
            s.stages += fmt::format("{}{}:{:08X}/{:08X}/{:08X}/{:X}", s.stages.empty() ? "" : " ",
                                    i, st.sources_raw, st.modifiers_raw, st.ops_raw,
                                    st.scales_raw);
        }
        for (u32 k = 0; k < 3; ++k) { // the alpha sources (bits 16 to 27), modifiers (12 to 22)
            if ((st.sources_raw >> (16 + 4 * k) & 0xF) == 4) {
                texture1_alpha = static_cast<int>(st.modifiers_raw >> (12 + 4 * k) & 7);
            }
        }
    }
    // An icon (ETC1, no alpha) on white, the pop-up's and the item held's (census, the owner's
    // states): a stage of the texture times the constant, alpha (1 - red) + (1 - green), then one
    // of that times the colour, alpha twice that times the colour's.
    bool icon = false;
    for (int i = 0; i + 1 < 6; ++i) {
        icon = icon || (stages[i].sources_raw == 0x0F330FE3 &&
                        stages[i].modifiers_raw == 0x00053000 &&
                        stages[i].ops_raw == 0x00020001 && i + 1 == last &&
                        stages[last].sources_raw == 0x00FF0F0F &&
                        stages[last].modifiers_raw == 0 && stages[last].ops_raw == 0x00090001);
    }
    if (last >= 0) {
        s.sources = stages[last].sources_raw;
        s.modifiers = stages[last].modifiers_raw;
        s.ops = stages[last].ops_raw;
    }
    // The words (census, the pop-up's): the colour, alpha the texture's red times the colour's.
    if (s.sources == 0x0F030FE0 && s.modifiers == 0x00002000 && s.ops == 0x00010000) {
        s.tev = 3;
    }
    // A boss's card (kiubosscard, the Chapter 1 and 2 bosses): the texture times the colour, alpha the
    // colour's (the texture's own is a grey copy of the art).
    if (region == K2::Region::Boss && s.sources == 0x0FE00F03 && s.modifiers == 0 &&
        s.ops == 0x00000001) {
        s.tev = 7;
    }
    // An icon without alpha of its own (ETC1) whose alpha is texture 1's (the pop-up's, the item
    // held's).
    if (icon) {
        s.tev = 6;
    }
    const bool with1 = tex.main_config.texture1_enable != 0 && texture1_alpha >= 0;
    if (with1 && s.tev == 1) {
        s.tev = texture1_alpha == 2 ? 5 : 4;
    }
    const auto all = tex.GetTextures();
    const u32 t0 = static_cast<u32>(textures.size());
    textures.push_back(all[0]);
    u32 t1 = t0;
    if (with1) {
        t1 = static_cast<u32>(textures.size());
        textures.push_back(all[1]);
    }
    s.texture = t0;
    s.set = static_cast<u32>(pairs.size());
    pairs.emplace_back(t0, t1);
    for (const KT::Quad& q : read_quads) {
        s.quad = q;
        sprites.push_back(s);
    }
}

} // namespace Vulkan
