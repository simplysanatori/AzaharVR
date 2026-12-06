// Adapter for mGBA (endrift, MPL-2.0)
// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_cores/gb_eyes.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>

#include "common/logging/log.h"
#include "video_core/vr_see_through.h"

extern "C" {
#include <mgba/core/core.h>
#include <mgba/internal/gb/gb.h>
#include <mgba/internal/gb/renderers/software.h>
#include <mgba/internal/gb/video.h>
}

namespace FrameCores {
namespace {

constexpr uint32_t kOpaque = 0xFF000000u;
/// The Game Boy background sits 2 steps back (3 of 240 on GBA == 2 of 160 on GB).
constexpr uint32_t kBackgroundSteps = 2;
constexpr uint32_t kPaletteMask = 0xFFu;
constexpr uint32_t kSpritePalettes = 0x20;
constexpr int kPalBg = 0;
constexpr int kPalObj = 0x20;
constexpr int kPalHighlight = 0x80;

using DrawRangeFn = void (*)(struct GBVideoRenderer*, int, int, int);

DrawRangeFn SoftwareDrawRange() {
    static const DrawRangeFn fn = [] {
        GBVideoSoftwareRenderer probe{};
        GBVideoSoftwareRendererCreate(&probe);
        return probe.d.drawRange;
    }();
    return fn;
}

inline uint32_t WithAlpha(mColor c) {
    return static_cast<uint32_t>(c) | kOpaque;
}

inline int SgbAttrPalette(const GBVideoSoftwareRenderer& r, int x, int y) {
    if ((r.model & (GB_MODEL_SGB | GB_MODEL_CGB)) != GB_MODEL_SGB || !r.d.sgbAttributes) {
        return 0;
    }
    int p = r.d.sgbAttributes[(x >> 5) + 5 * (y >> 3)];
    p >>= 6 - ((x / 4) & 0x6);
    return (p & 3) << 2;
}

} // namespace

struct GbEyes::Impl {
    struct Slot {
        std::atomic<const GBVideoRenderer*> renderer{nullptr};
        Impl* eyes = nullptr;
    };
    static std::array<Slot, 8> slots;
    static std::mutex slots_mutex;

    GBVideoRenderer* renderer = nullptr;
    uint32_t depth = 0;
    float max_shift = Common::LayerDepth::kNoLimit;
    bool extract_layers = false;
    bool on = false;
    bool drawing = false;
    bool has_layers = false;

    int32_t total_shift = 0;
    std::array<int32_t, 2> bg_shifts{};
    std::array<bool, 2> eye_unshifted{};
    Common::LayerDepth::EdgeMode edge_mode = Common::LayerDepth::EdgeMode::Black;
    Common::LayerDepth::DominantEye dominant_eye = Common::LayerDepth::DominantEye::Balanced;

    // 6 full-frame 160x144 RGBA8888 layer buffers (for 3D Diorama)
    std::array<std::array<uint32_t, kWidth * kHeight>, kGbLayerCount> layers{};

    // Composited Left & Right eye framebuffers + See-Through Sky masks
    std::array<std::array<uint32_t, kWidth * kHeight>, 2> eye_pixels{};
    std::array<std::array<uint8_t, kWidth * kHeight>, 2> eye_keyed{};
    std::array<bool, kHeight> line_drawn{};
    std::array<bool, kHeight> line_full_win{};
    /// True when the previous frame used a full-screen Window (`WY == 0, WX <= 0` for >= 96 lines)
    /// together with active sprites (e.g., Gen 1 Pokémon dialogue boxes and battles). Shifting
    /// `offsetWx` keeps overworld sprites in 3D during dialogue and avoids snapping flat, while
    /// leaving sprite-free full-screen Windows flat and edge-free.
    bool line_has_sprites = false;
    bool shift_fullscreen_win = false;

    bool WantStereo() const {
        return renderer && depth > 0 && max_shift > 0.0f && !extract_layers;
    }

    bool WantActive() const {
        return WantStereo() || (renderer && extract_layers);
    }

    void UpdateShifts() {
        const bool inverted = Common::LayerDepth::Get().inverted.load(std::memory_order_relaxed);
        edge_mode = Common::LayerDepth::Get().edge_mode.load(std::memory_order_relaxed);
        dominant_eye = Common::LayerDepth::Get().dominant_eye.load(std::memory_order_relaxed);

        total_shift = Common::LayerDepth::Directed(
            Common::LayerDepth::LayerShift(depth, kBackgroundSteps, kBackgroundSteps, kWidth,
                                           max_shift),
            inverted);

        for (int e = 0; e < 2; ++e) {
            const auto eye = static_cast<Common::LayerDepth::Eye>(e);
            bg_shifts[e] = Common::LayerDepth::EyeShift(total_shift, eye, dominant_eye);
            eye_unshifted[e] = bg_shifts[e] == 0;
        }
    }

    static void Hook(GBVideoRenderer* r, int start_x, int end_x, int y) {
        for (const Slot& slot : slots) {
            if (slot.renderer.load(std::memory_order_acquire) == r) {
                slot.eyes->DrawRange(*reinterpret_cast<GBVideoSoftwareRenderer*>(r), start_x, end_x,
                                     y);
                return;
            }
        }
        SoftwareDrawRange()(r, start_x, end_x, y);
    }

    void ExtractRange(const GBVideoSoftwareRenderer& r, int start_x, int end_x, int y) {
        const int x0 = std::clamp(start_x, 0, static_cast<int>(kWidth));
        const int x1 = std::clamp(end_x, 0, static_cast<int>(kWidth));
        if (x0 >= x1 || y < 0 || y >= static_cast<int>(kHeight)) {
            return;
        }
        const std::size_t row_off = static_cast<std::size_t>(y) * kWidth;

        // Clear all 6 layer buckets for [x0, x1)
        const uint32_t default_backdrop = WithAlpha(r.palette[0]);
        for (int x = x0; x < x1; ++x) {
            const std::size_t idx = row_off + static_cast<std::size_t>(x);
            layers[0][idx] = default_backdrop;
            for (std::size_t li = 1; li < kGbLayerCount; ++li) {
                layers[li][idx] = 0;
            }
        }

        if (!r.d.vram) {
            return;
        }

        const bool is_cgb = r.model >= GB_MODEL_CGB;
        const bool bg_master = GBRegisterLCDCIsBgEnable(r.lcdc) || is_cgb;
        const bool tile_unsigned = GBRegisterLCDCIsTileData(r.lcdc);
        const uint8_t* tile_data_base = r.d.vram + (tile_unsigned ? 0 : 0x1000);

        const int wy = r.wy + r.currentWy;
        const int wx = r.wx + r.currentWx - 7;
        const bool win_on =
            bg_master && GBRegisterLCDCIsWindow(r.lcdc) && r.hasWindow && wx <= x1 && !r.d.disableWIN;

        auto sample_tilemap = [&](const uint8_t* maps, int rx0, int rx1, int sx, int sy,
                                  bool is_window, bool highlight) {
            if (rx0 >= rx1) {
                return;
            }
            const uint8_t* attrs_map = maps + GB_SIZE_VRAM_BANK0;
            const int top_y = ((sy >> 3) & 0x1F) * 0x20;
            const int bottom_y = sy & 7;
            for (int x = rx0; x < rx1; ++x) {
                const int map_x = x + sx;
                const int top_x = (map_x >> 3) & 0x1F;
                int bit_x = 7 - (map_x & 7);
                int local_y = bottom_y;
                const uint8_t* local_data = tile_data_base;

                const int tile_idx = tile_unsigned
                                         ? static_cast<int>(maps[top_y + top_x])
                                         : static_cast<int>(static_cast<int8_t>(maps[top_y + top_x]));

                int palette_base = kPalBg;
                bool bg_high_prio = false;
                if (is_cgb) {
                    const uint8_t attr = attrs_map[top_y + top_x];
                    palette_base = (attr & 7) << 2;
                    if ((attr & 0x08) != 0) {
                        local_data += GB_SIZE_VRAM_BANK0;
                    }
                    if ((attr & 0x20) != 0) {
                        bit_x = 7 - bit_x;
                    }
                    if ((attr & 0x40) != 0) {
                        local_y = 7 - local_y;
                    }
                    bg_high_prio = (attr & 0x80) != 0 && GBRegisterLCDCIsBgEnable(r.lcdc);
                }

                const uint8_t* tile_row = local_data + tile_idx * 16 + local_y * 2;
                const int color_id =
                    ((tile_row[0] >> bit_x) & 1) | (((tile_row[1] >> bit_x) & 1) << 1);

                const int pal_idx = palette_base | color_id | (highlight ? kPalHighlight : 0);
                const int sgb_p = SgbAttrPalette(r, x, y);
                const uint32_t rgba = WithAlpha(r.palette[sgb_p | r.lookup[pal_idx & 0xFF]]);
                const std::size_t dst = row_off + static_cast<std::size_t>(x);

                if (is_window) {
                    layers[static_cast<std::size_t>(GbLayerId::Window)][dst] = rgba;
                } else {
                    if (color_id == 0) {
                        layers[static_cast<std::size_t>(GbLayerId::Backdrop)][dst] = rgba;
                    } else if (bg_high_prio) {
                        layers[static_cast<std::size_t>(GbLayerId::BgHigh)][dst] = rgba;
                    } else {
                        layers[static_cast<std::size_t>(GbLayerId::BgLow)][dst] = rgba;
                    }
                }
            }
        };

        if (bg_master) {
            const uint8_t* bg_maps =
                r.d.vram + GB_BASE_MAP + (GBRegisterLCDCIsTileMap(r.lcdc) ? GB_SIZE_MAP : 0);
            if (win_on) {
                const int split = std::clamp(wx, x0, x1);
                if (split > x0 && !r.d.disableBG) {
                    sample_tilemap(bg_maps, x0, split, r.scx - r.offsetScx,
                                   r.scy + y - r.offsetScy, false, r.d.highlightBG);
                }
                const uint8_t* win_maps =
                    r.d.vram + GB_BASE_MAP +
                    (GBRegisterLCDCIsWindowTileMap(r.lcdc) ? GB_SIZE_MAP : 0);
                sample_tilemap(win_maps, split, x1, -wx - r.offsetWx, y - wy - r.offsetWy, true,
                               r.d.highlightWIN);
            } else if (!r.d.disableBG) {
                sample_tilemap(bg_maps, x0, x1, r.scx - r.offsetScx, r.scy + y - r.offsetScy,
                               false, r.d.highlightBG);
            }
        }

        // Sprites (OAM): split into SpritesBehind and SpritesFront
        if (GBRegisterLCDCIsObjEnable(r.lcdc) && !r.d.disableOBJ) {
            const int obj_h = GBRegisterLCDCIsObjSize(r.lcdc) ? 16 : 8;
            const int obj_count =
                std::clamp<int>(r.objMax, 0, static_cast<int>(GB_VIDEO_MAX_LINE_OBJ));
            for (int oi = obj_count - 1; oi >= 0; --oi) {
                const auto& spr = r.obj[oi];
                const int ox = static_cast<int>(spr.obj.x) - 8 + r.objOffsetX;
                const int oy = static_cast<int>(spr.obj.y) - 16 + r.objOffsetY;
                if (y < oy || y >= oy + obj_h || ox >= x1 || ox + 8 <= x0) {
                    continue;
                }
                int local_y = y - oy;
                const uint8_t attr = spr.obj.attr;
                if ((attr & 0x40) != 0) {
                    local_y = obj_h - 1 - local_y;
                }
                int tile = spr.obj.tile;
                if (obj_h == 16) {
                    tile &= ~1;
                }
                const uint8_t* obj_data = r.d.vram + ((is_cgb && (attr & 0x08)) ? GB_SIZE_VRAM_BANK0 : 0);
                const uint8_t* tile_row = obj_data + tile * 16 + local_y * 2;
                const int pal_slot = is_cgb ? (attr & 7) : ((attr >> 4) & 1);
                const int pal_base = kPalObj | (pal_slot << 2);
                const bool behind_bg = (attr & 0x80) != 0 && GBRegisterLCDCIsBgEnable(r.lcdc);
                const auto bucket =
                    behind_bg ? GbLayerId::SpritesBehind : GbLayerId::SpritesFront;
                const bool x_flip = (attr & 0x20) != 0;
                const bool highlight = r.d.highlightOBJ[spr.index & 0x3F];

                const int sx0 = std::max(x0, ox);
                const int sx1 = std::min(x1, ox + 8);
                for (int x = sx0; x < sx1; ++x) {
                    const int bit_x = x_flip ? (x - ox) : (7 - (x - ox));
                    const int color_id =
                        ((tile_row[0] >> bit_x) & 1) | (((tile_row[1] >> bit_x) & 1) << 1);
                    if (color_id == 0) {
                        continue;
                    }
                    const int pal_idx = pal_base | color_id | (highlight ? kPalHighlight : 0);
                    const int sgb_p = SgbAttrPalette(r, x, y);
                    const uint32_t rgba = WithAlpha(r.palette[sgb_p | r.lookup[pal_idx & 0xFF]]);
                    const std::size_t dst = row_off + static_cast<std::size_t>(x);
                    layers[static_cast<std::size_t>(bucket)][dst] = rgba;
                }
            }
        }
    }

    void DrawEyeRange(GBVideoSoftwareRenderer& r, int e, int start_x, int end_x, int y) {
        const int x0 = std::clamp(start_x, 0, static_cast<int>(kWidth));
        const int x1 = std::clamp(end_x, 0, static_cast<int>(kWidth));
        if (x0 >= x1 || y < 0 || y >= static_cast<int>(kHeight)) {
            return;
        }
        const std::size_t row_off = static_cast<std::size_t>(y) * kWidth;
        const bool has_window = GBRegisterLCDCIsWindow(r.lcdc) && r.hasWindow;
        const int window_from = has_window ? r.wx + r.currentWx - 7 : x1;

        if (eye_unshifted[e]) {
            const mColor* game_row = r.outputBuffer + static_cast<std::ptrdiff_t>(y) * r.outputBufferStride;
            std::memcpy(eye_pixels[e].data() + row_off + x0, game_row + x0,
                        static_cast<std::size_t>(x1 - x0) * sizeof(uint32_t));
            uint8_t* const keys = eye_keyed[e].data() + row_off;
            for (int x = x0; x < x1; ++x) {
                const uint32_t entry = r.row[x] & kPaletteMask;
                keys[x] = x < window_from && entry == 0 ? 1 : 0;
            }
            return;
        }

        // Save minimal mutable software renderer fields so the game's state is untouched
        mColor* const saved_buf = r.outputBuffer;
        const size_t saved_stride = r.outputBufferStride;
        const int saved_offset_scx = r.offsetScx;
        const int saved_offset_wx = r.offsetWx;
        const int saved_last_x = r.lastX;
        const int saved_last_y = r.lastY;
        const bool saved_has_window = r.hasWindow;
        std::array<uint32_t, kWidth> saved_row{};
        std::memcpy(saved_row.data() + x0, r.row + x0,
                    static_cast<std::size_t>(x1 - x0) * sizeof(uint32_t));

        const int bg_shift = bg_shifts[e];
        const bool win_as_bg = shift_fullscreen_win && GBRegisterLCDCIsWindow(r.lcdc) &&
                               r.hasWindow && (r.wy + r.currentWy) <= 8 &&
                               (r.wx + r.currentWx - 7) <= 0 && !r.d.disableWIN;
        const bool saved_sgb_borders = r.sgbBorders;
        r.outputBuffer = eye_pixels[e].data();
        r.outputBufferStride = kWidth;
        r.sgbBorders = false;
        r.offsetScx = saved_offset_scx + bg_shift;
        if (win_as_bg) {
            r.offsetWx = saved_offset_wx + bg_shift;
        }

        SoftwareDrawRange()(&r.d, start_x, end_x, y);

        uint8_t* const keys = eye_keyed[e].data() + row_off;
        const int win_x_after = (GBRegisterLCDCIsWindow(r.lcdc) && r.hasWindow)
                                    ? r.wx + r.currentWx - 7
                                    : x1;
        for (int x = x0; x < x1; ++x) {
            const uint32_t entry = r.row[x] & kPaletteMask;
            keys[x] = x < win_x_after && entry == 0 ? 1 : 0;
        }

        const int columns =
            Common::LayerDepth::EdgeColumns(total_shift, edge_mode) != 0 ? std::abs(bg_shift) : 0;
        const int from = bg_shift >= 0 ? start_x : std::max(start_x, static_cast<int>(kWidth) - columns);
        const int to = bg_shift >= 0 ? std::min(columns, end_x) : end_x;
        const bool has_bg = GBRegisterLCDCIsBgEnable(r.lcdc) || r.model >= GB_MODEL_CGB;
        if (columns > 0 && from < to && has_bg && r.d.sgbRenderMode == 0) {
            const bool saved_disable_bg = r.d.disableBG;
            const bool saved_disable_win = r.d.disableWIN;
            r.d.disableBG = true;
            if (win_as_bg) {
                r.d.disableWIN = true;
            }
            SoftwareDrawRange()(&r.d, from, to, y);
            r.d.disableBG = saved_disable_bg;
            r.d.disableWIN = saved_disable_win;

            const bool stretch = edge_mode == Common::LayerDepth::EdgeMode::Stretch;
            const int clamp_x =
                std::clamp(bg_shift >= 0 ? to : from - 1, 0, static_cast<int>(kWidth) - 1);
            uint32_t* const line = eye_pixels[e].data() + row_off;
            const int edge_limit = win_as_bg ? to : std::min(win_x_after, to);
            for (int x = from; x < edge_limit; ++x) {
                if ((r.row[x] & kPaletteMask) < kSpritePalettes) {
                    if (stretch) {
                        line[x] = line[clamp_x];
                        keys[x] = keys[clamp_x];
                    } else {
                        line[x] = Common::LayerDepth::kBeyond;
                        keys[x] = 1;
                    }
                }
            }
        }

        // Restore game renderer state identically
        std::memcpy(r.row + x0, saved_row.data() + x0,
                    static_cast<std::size_t>(x1 - x0) * sizeof(uint32_t));
        r.outputBuffer = saved_buf;
        r.outputBufferStride = saved_stride;
        r.sgbBorders = saved_sgb_borders;
        r.offsetScx = saved_offset_scx;
        r.offsetWx = saved_offset_wx;
        r.lastX = saved_last_x;
        r.lastY = saved_last_y;
        r.hasWindow = saved_has_window;
    }

    void DrawRange(GBVideoSoftwareRenderer& r, int start_x, int end_x, int y) {
        // Always run the game's own native scanline first (zero interference with game state)
        SoftwareDrawRange()(&r.d, start_x, end_x, y);

        if (!drawing) {
            return;
        }
        if (y >= 0 && y < static_cast<int>(kHeight)) {
            line_drawn[static_cast<std::size_t>(y)] = true;
            const bool has_bg = GBRegisterLCDCIsBgEnable(r.lcdc) || r.model >= GB_MODEL_CGB;
            if (has_bg && GBRegisterLCDCIsWindow(r.lcdc) && r.hasWindow &&
                (r.wy + r.currentWy) <= 8 && (r.wx + r.currentWx - 7) <= 0 && !r.d.disableWIN) {
                line_full_win[static_cast<std::size_t>(y)] = true;
            }
            if (GBRegisterLCDCIsObjEnable(r.lcdc) && !r.d.disableOBJ && r.objMax > 0) {
                line_has_sprites = true;
            }
        }
        if (extract_layers) {
            ExtractRange(r, start_x, end_x, y);
        }
        if (on) {
            DrawEyeRange(r, 0, start_x, end_x, y);
            DrawEyeRange(r, 1, start_x, end_x, y);
        }
    }
};

std::array<GbEyes::Impl::Slot, 8> GbEyes::Impl::slots{};
std::mutex GbEyes::Impl::slots_mutex{};

GbEyes::GbEyes() : impl(std::make_unique<Impl>()) {}

GbEyes::~GbEyes() {
    Detach();
}

bool GbEyes::Fits(mCore* game) {
    if (!game || game->platform(game) != mPLATFORM_GB) {
        return false;
    }
    auto* gb = static_cast<GB*>(game->board);
    return gb && gb->video.renderer && gb->video.renderer->drawRange == SoftwareDrawRange();
}

bool GbEyes::Attach(mCore* game) {
    Detach();
    if (!Fits(game)) {
        return false;
    }
    auto* gb = static_cast<GB*>(game->board);
    GBVideoRenderer* r = gb->video.renderer;
    std::lock_guard lock(Impl::slots_mutex);
    for (Impl::Slot& slot : Impl::slots) {
        if (!slot.renderer.load(std::memory_order_relaxed)) {
            slot.eyes = impl.get();
            slot.renderer.store(r, std::memory_order_release);
            r->drawRange = &Impl::Hook;
            impl->renderer = r;
            return true;
        }
    }
    LOG_ERROR(Core, "GbEyes: no free hook slots");
    return false;
}

void GbEyes::Detach() {
    if (!impl || !impl->renderer) {
        return;
    }
    GBVideoRenderer* r = impl->renderer;
    std::lock_guard lock(Impl::slots_mutex);
    for (Impl::Slot& slot : Impl::slots) {
        if (slot.renderer.load(std::memory_order_relaxed) == r) {
            r->drawRange = SoftwareDrawRange();
            slot.renderer.store(nullptr, std::memory_order_release);
            slot.eyes = nullptr;
            break;
        }
    }
    impl->renderer = nullptr;
    impl->on = false;
    impl->drawing = false;
    impl->has_layers = false;
    impl->line_has_sprites = false;
    impl->shift_fullscreen_win = false;
    impl->line_full_win.fill(false);
}

void GbEyes::SetDepth(uint32_t level) {
    impl->depth = std::min(level, Common::LayerDepth::kMaxLevel);
    if (impl->depth == 0) {
        impl->on = false;
    }
}

void GbEyes::SetMaxShift(float share) {
    impl->max_shift = share;
    if (impl->max_shift <= 0.0f) {
        impl->on = false;
    }
}

void GbEyes::SetExtractLayers(bool on) {
    impl->extract_layers = on;
    if (!on) {
        impl->has_layers = false;
    }
}

void GbEyes::BeginFrame() {
    impl->on = impl->WantStereo();
    impl->drawing = impl->WantActive();
    if (!impl->drawing) {
        impl->has_layers = false;
        return;
    }
    impl->line_drawn.fill(false);
    if (impl->on) {
        impl->UpdateShifts();
        impl->line_full_win.fill(false);
        impl->line_has_sprites = false;
        impl->eye_keyed[0].fill(0);
        impl->eye_keyed[1].fill(0);
    }
}

void GbEyes::EndFrame() {
    if (!impl->drawing) {
        return;
    }
    impl->drawing = false;
    impl->has_layers = impl->extract_layers;
    const auto& sw = *reinterpret_cast<const GBVideoSoftwareRenderer*>(impl->renderer);
    if (impl->extract_layers) {
        const uint32_t blank_bg = WithAlpha(sw.palette[0]);
        for (uint32_t y = 0; y < kHeight; ++y) {
            if (impl->line_drawn[y]) {
                continue;
            }
            const std::size_t row_off = static_cast<std::size_t>(y) * kWidth;
            std::fill_n(impl->layers[0].data() + row_off, kWidth, blank_bg);
            for (std::size_t li = 1; li < kGbLayerCount; ++li) {
                std::fill_n(impl->layers[li].data() + row_off, kWidth, 0u);
            }
        }
    }
    if (!impl->on) {
        return;
    }
    const std::size_t full_win_count = static_cast<std::size_t>(
        std::count(impl->line_full_win.begin(), impl->line_full_win.end(), true));
    impl->shift_fullscreen_win = impl->line_has_sprites && full_win_count >= 96;
    // Copy any lines where drawRange was not invoked (e.g. LCD-off / cleared frames)
    if (sw.outputBuffer && sw.outputBufferStride >= kWidth) {
        for (uint32_t y = 0; y < kHeight; ++y) {
            if (impl->line_drawn[y]) {
                continue;
            }
            const mColor* src =
                sw.outputBuffer + static_cast<std::ptrdiff_t>(y) * sw.outputBufferStride;
            std::memcpy(impl->eye_pixels[0].data() + static_cast<std::size_t>(y) * kWidth, src,
                        kWidth * sizeof(uint32_t));
            std::memcpy(impl->eye_pixels[1].data() + static_cast<std::size_t>(y) * kWidth, src,
                        kWidth * sizeof(uint32_t));
        }
    }
    const bool keying = Keyed();
    constexpr std::size_t kPixels = kWidth * kHeight;
    for (int e = 0; e < 2; ++e) {
        for (std::size_t i = 0; i < kPixels; ++i) {
            impl->eye_pixels[e][i] = keying && impl->eye_keyed[e][i]
                                         ? (impl->eye_pixels[e][i] & ~kOpaque)
                                         : (impl->eye_pixels[e][i] | kOpaque);
        }
    }
}

DriverPicture GbEyes::Picture(Common::LayerDepth::Eye eye) const {
    if (!impl->on) {
        return {};
    }
    const std::size_t e = static_cast<std::size_t>(eye);
    return {impl->eye_pixels[e].data(), kWidth, kHeight, kWidth};
}

bool GbEyes::Keyed() const {
    return impl->on && VideoCore::SeeThrough::CurrentMode() != VideoCore::SeeThrough::Mode::Off;
}

float GbEyes::EdgeShift() const {
    if (!impl->on) {
        return 0.0f;
    }
    return Common::LayerDepth::EdgeShift(impl->total_shift, kWidth, impl->edge_mode,
                                         impl->dominant_eye);
}

const uint32_t* GbEyes::LayerPixels(GbLayerId id) const {
    if (!impl->has_layers) {
        return nullptr;
    }
    return impl->layers[static_cast<std::size_t>(id)].data();
}

bool GbEyes::HasLayers() const {
    return impl->has_layers;
}

bool GbEyes::ExportDiorama(Common::Diorama::StackView& out) const {
    if (!impl->has_layers) {
        out = {};
        return false;
    }
    out = {};
    out.width = kWidth;
    out.height = kHeight;
    out.count = static_cast<uint32_t>(kGbLayerCount);
    for (std::size_t i = 0; i < kGbLayerCount; ++i) {
        const auto id = static_cast<GbLayerId>(i);
        auto& layer = out.layers[i];
        layer.pixels = impl->layers[i].data();
        layer.width = kWidth;
        layer.height = kHeight;
        layer.stride_pixels = kWidth;
        layer.bgra = false;
        layer.depth_norm =
            static_cast<float>(GbLayerStep(id)) / static_cast<float>(kGbMaxDepthStep);
        if (id == GbLayerId::SpritesFront) {
            layer.depth_norm = std::max(0.0f, layer.depth_norm - 0.02f);
        }
        layer.layer_id = static_cast<uint8_t>(i);
        layer.is_backdrop = id == GbLayerId::Backdrop;
        layer.is_hud = id == GbLayerId::Window || id == GbLayerId::BgHigh;
        layer.is_sprite = id == GbLayerId::SpritesBehind || id == GbLayerId::SpritesFront;
    }
    return true;
}

} // namespace FrameCores
