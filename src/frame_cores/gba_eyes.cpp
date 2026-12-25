// Adapter for mGBA (endrift, MPL-2.0)
// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_cores/gba_eyes.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <cstddef>
#include <cstring>
#include <mutex>

#include "common/layer_depth.h"
#include "common/logging/log.h"

extern "C" {
#include <mgba/core/core.h>
#include <mgba/internal/gba/gba.h>
// The last one's second guard opens where it should close: this block is its guard.
#undef CXX_GUARD_START
#undef CXX_GUARD_END
#define CXX_GUARD_START
#define CXX_GUARD_END
#include <mgba/internal/gba/renderers/video-software.h>
}

#include "video_core/vr_see_through.h" // AzaharVR passthrough

namespace FrameCores {
namespace {

constexpr uint32_t kWidth = GBA_VIDEO_HORIZONTAL_PIXELS;
constexpr uint32_t kHeight = GBA_VIDEO_VERTICAL_PIXELS;
constexpr uint32_t kOpaque = 0xFF000000u;
constexpr uint32_t kPriorities = 4;
constexpr uint32_t kFarthest = kPriorities - 1;
constexpr int kShown = 4;            ///< of a background's `enabled`: mGBA's ENABLED_MAX

using Backgrounds = std::array<GBAVideoSoftwareBackground, 4>;

/// The backgrounds a video mode has, a bit each.
constexpr std::array<uint32_t, 8> kModeBackgrounds{0b1111, 0b0111, 0b1100, 0b0100, 0b0100, 0b0100};

using DrawLine = void (*)(GBAVideoRenderer*, int);

/// mGBA's own, which it does not export.
DrawLine SoftwareLine() {
    static const DrawLine line = [] {
        const auto renderer = std::make_unique<GBAVideoSoftwareRenderer>();
        GBAVideoSoftwareRendererCreate(renderer.get());
        return renderer->d.drawScanline;
    }();
    return line;
}

/// Whether mGBA is about to draw line `y` again, or leaves it as it was: what its drawScanline
/// goes by.
bool LineChanges(const GBAVideoSoftwareRenderer& game, int y) {
    const auto& cache = game.cache[y];
    if ((game.scanlineDirty[y >> 5] >> (y & 31)) & 1u ||
        std::memcmp(game.nextIo, cache.io, sizeof(game.nextIo)) != 0) {
        return true;
    }
    if ((game.dispcnt & 7u) != 0) {
        for (int i = 0; i < 2; ++i) {
            if (cache.scale[i][0] != game.bg[2 + i].sx || cache.scale[i][1] != game.bg[2 + i].sy) {
                return true;
            }
        }
    }
    for (int i = 0; i < 2; ++i) {
        const auto& window = game.winN[i];
        bool on = window.on;
        if (y == window.v.start + window.offsetY) {
            on = true;
        }
        if (y == window.v.end + window.offsetY) {
            on = false;
        }
        if (cache.windowOn[i] != on) {
            return true;
        }
    }
    return false;
}

/// The flags of the layer pixel `x` of the line just drawn shows (its priority, background or
/// sprite). `row` has them only where nothing is behind that layer: mGBA drops them once the
/// pixel is settled (patches/top-layer.patch keeps them).
uint32_t TopLayer(const GBAVideoSoftwareRenderer& drawn, uint32_t x) {
    return static_cast<uint32_t>(drawn.topLayer[x]) << 24;
}

using Common::LayerDepth::Eye;
using Common::LayerDepth::kSpriteLayer;

/// A layer's shift at each priority: the four backgrounds', then the sprites'.
using ShiftTable =
    std::array<std::array<int32_t, kPriorities>, Common::LayerDepth::kCustomLayers>;

/// An eye's renderer and its picture.
struct EyeRenderer {
    Eye eye{};
    GBAVideoSoftwareRenderer own{};
    std::array<uint32_t, kWidth * kHeight> pixels{}; ///< XBGR8888
    std::array<uint32_t, kWidth> within{};           ///< DrawWithin's line
    /// AzaharVR passthrough: See-Through Sky: the pixels of the backmost layer (1), for EndFrame.
    std::array<uint8_t, kWidth * kHeight> keyed{};
    int32_t key_priority = -1; ///< the line's backgrounds keyed with the backdrop; -1 none
    ShiftTable shifts{};
    bool custom = false; ///< Custom Layer Depth: a priority's layers can be apart
    bool ends = false;    ///< the layers end in it, as in the game's own picture
    bool at_left = false; ///< where; else at the right
    bool unshifted = false; ///< dominant eye: all layer shifts are 0, copy game line directly
    Common::LayerDepth::EdgeMode edge_mode = Common::LayerDepth::EdgeMode::Black;

    Backgrounds drawn_before{}; ///< the line's backgrounds as Draw saw them, for Finish
    std::array<GBAVideoRendererSprite, 128> drawn_sprites{};
    int drawn_oam_max = 0;
    bool one_map = false; ///< the line's backgrounds 1 to 3 are one surface (IsOneMap)
    bool gen3_overworld = false; ///< gen-3 Pokemon overworld (BG3 is ground, never passthrough sky)
    bool split_all = false; ///< Map Layer Split: separate every hardware BG by index
    int32_t max_seam = 0;       ///< widest interior gap two shifted layers can open

    /// `depth`: between the eyes. `custom_layers`: Custom Layer Depth moved some.
    void SetShifts(const ShiftTable& depth, bool custom_layers,
                   Common::LayerDepth::EdgeMode mode,
                   Common::LayerDepth::DominantEye dominant) {
        edge_mode = mode;
        custom = custom_layers;
        bool any_shift = false;
        bool columns = false;
        int32_t lowest = INT32_MAX;
        int32_t highest = INT32_MIN;
        for (std::size_t layer = 0; layer < shifts.size(); ++layer) {
            for (std::size_t i = 0; i < kPriorities; ++i) {
                const int32_t shift =
                    Common::LayerDepth::EyeShift(depth[layer][i], eye, dominant);
                shifts[layer][i] = shift;
                any_shift = any_shift || shift != 0;
                columns = columns || Common::LayerDepth::EdgeColumns(depth[layer][i], mode) != 0;
                lowest = std::min(lowest, shift);
                highest = std::max(highest, shift);
            }
        }
        unshifted = !any_shift;
        max_seam = highest - lowest;
        ends = any_shift && columns;
        at_left = eye == Eye::Right;
    }

    int32_t Columns(int32_t shift) const {
        return ends ? std::abs(shift) : 0;
    }

    int32_t BackgroundShift(std::size_t background, uint32_t priority) const {
        return shifts[background][DepthOf(background, priority)];
    }

    int32_t SpriteShift(uint32_t priority) const {
        return shifts[kSpriteLayer][priority];
    }

    /// The priority a background is as far away as.
    uint32_t DepthOf(std::size_t background, uint32_t priority) const {
        if (split_all) {
            return static_cast<uint32_t>(std::min<std::size_t>(background, kFarthest));
        }
        return one_map && background != 0 ? kFarthest : priority;
    }

    static bool OneMap(const GBAVideoSoftwareRenderer& game) {
        if ((game.dispcnt & 7u) != 0) {
            return false;
        }
        const auto layer = [&game](int i) {
            const auto& bg = game.bg[i];
            return GbaMapLayer{bg.charBase, bg.screenBase, static_cast<uint32_t>(bg.size), bg.x, bg.y};
        };
        return IsOneMap(layer(1), layer(2), layer(3));
    }

    /// With all the game's renderer has at this line (what a driver hid too), but the line cache
    /// and the pictures.
    /// `gen3`: the game's map can be in three backgrounds.
    void Draw(const GBAVideoSoftwareRenderer& game, int y, bool gen3, bool split_all_bg) {
        std::memcpy(&own, &game, offsetof(GBAVideoSoftwareRenderer, cache));
        own.cache[y] = game.cache[y];
        own.nextY = game.nextY;
        own.lastHighlightAmount = game.lastHighlightAmount;
        own.d.cache = nullptr;
        own.temporaryBuffer = nullptr;
        own.outputBuffer = pixels.data();
        own.outputBufferStride = static_cast<int>(kWidth);
        own.scanlineDirty[y >> 5] |= 1u << (y & 31);
        gen3_overworld = gen3 && OneMap(game);
        split_all = split_all_bg;
        one_map = !split_all_bg && gen3_overworld;
        const uint32_t mode = own.dispcnt & 7u;
        for (std::size_t i = 0; i < std::size(own.bg); ++i) {
            own.bg[i].yCache = -1;
            const int32_t shift = BackgroundShift(i, own.bg[i].priority);
            if (IsGbaAffineBg(mode, i)) {
                ShiftGbaAffine(own.bg[i].sx, own.bg[i].sy, own.bg[i].dx, own.bg[i].dy, shift);
            } else {
                own.bg[i].offsetX = shift;
            }
        }
        // Shift each OAM sprite by its own hardware priority (0..3), matching DS Layer Depth.
        if (own.oamDirty && own.d.oam) {
            own.oamMax = GBAVideoRendererCleanOAM(own.d.oam->obj, own.sprites, own.objOffsetY);
            own.oamDirty = false;
        }
        own.objOffsetX = 0;
        drawn_oam_max = std::clamp(own.oamMax, 0, static_cast<int>(drawn_sprites.size()));
        for (int i = 0; i < drawn_oam_max; ++i) {
            const uint32_t prio = GBAObjAttributesCGetPriority(own.sprites[i].obj.c);
            const int32_t shift = SpriteShift(prio);
            if (shift != 0) {
                const uint16_t x = static_cast<uint16_t>(
                    (static_cast<int32_t>(GBAObjAttributesBGetX(own.sprites[i].obj.b)) + shift) &
                    0x1FF);
                own.sprites[i].obj.b =
                    static_cast<uint16_t>((own.sprites[i].obj.b & ~0x1FFu) | x);
            }
        }
        std::copy_n(own.sprites, drawn_oam_max, drawn_sprites.begin());
        drawn_before = std::to_array(own.bg);
        key_priority = BackmostPriority(drawn_before);
        SoftwareLine()(&own.d, y);
        Key(y, 0, static_cast<int32_t>(kWidth));
    }

    /// After the game's own line has run: seal interior parallax-opened gaps where no layer wrote,
    /// then clip each layer at the picture's edge.
    void Finish(const GBAVideoSoftwareRenderer& game, int y, bool gen3) {
        if (unshifted) {
            const auto line = static_cast<std::size_t>(y);
            std::copy_n(game.outputBuffer +
                            static_cast<std::ptrdiff_t>(y) * game.outputBufferStride,
                        kWidth, pixels.begin() + static_cast<std::ptrdiff_t>(line * kWidth));
            int32_t kp = -1;
            // On a Gen-3 Pokemon overworld, BG3 holds ground/path tiles (not sky): only key the
            // true unwritten backdrop so trees and stone paths don't turn into see-through holes.
            if (!(gen3 && OneMap(game))) {
                int32_t farthest = -1;
                int32_t nearest = static_cast<int32_t>(kPriorities);
                for (std::size_t i = 0; i < std::size(game.bg); ++i) {
                    if ((kModeBackgrounds[game.dispcnt & 7u] >> i & 1u) != 0 &&
                        game.bg[i].enabled == kShown && !game.d.disableBG[i]) {
                        const auto priority = static_cast<int32_t>(game.bg[i].priority);
                        farthest = std::max(farthest, priority);
                        nearest = std::min(nearest, priority);
                    }
                }
                kp = farthest > nearest ? farthest : -1;
            }
            uint8_t* const keys = keyed.data() + line * kWidth;
            for (int32_t x = 0; x < static_cast<int32_t>(kWidth); ++x) {
                const uint32_t v = TopLayer(game, static_cast<uint32_t>(x));
                const bool backdrop = (v & FLAG_UNWRITTEN) == FLAG_UNWRITTEN;
                const bool back_bg = kp >= 0 && (v & FLAG_IS_BACKGROUND) != 0 &&
                                     static_cast<int32_t>((v & FLAG_PRIORITY) >> OFFSET_PRIORITY) == kp;
                keys[x] = backdrop || back_bg ? 1 : 0;
            }
            return;
        }
        SealSeams(game, y);
        EndLayers(game, drawn_before, y);
    }

    /// Shifting adjacent backgrounds apart can expose narrow unwritten strips (the backdrop, often
    /// black) where the unshifted picture had no interior backdrop at all. Fill those gaps from
    /// the farther neighbour so foreground tiles do not tear black lines into tiled maps.
    void SealSeams(const GBAVideoSoftwareRenderer& game, int y) {
        if (max_seam <= 0 || (own.dispcnt & 7u) != 0 ||
            GBARegisterDISPCNTIsForcedBlank(own.dispcnt)) {
            return;
        }
        const auto width = static_cast<int32_t>(kWidth);
        int32_t first_written = 0;
        while (first_written < width && (game.row[first_written] & FLAG_UNWRITTEN) == FLAG_UNWRITTEN) {
            ++first_written;
        }
        int32_t last_written = width - 1;
        while (last_written > first_written &&
               (game.row[last_written] & FLAG_UNWRITTEN) == FLAG_UNWRITTEN) {
            --last_written;
        }
        if (first_written >= last_written) {
            return;
        }
        for (int32_t gx = first_written + 1; gx < last_written; ++gx) {
            if ((game.row[gx] & FLAG_UNWRITTEN) == FLAG_UNWRITTEN) {
                return; // the unshifted line genuinely shows the backdrop inside its picture
            }
        }
        uint32_t* const line = pixels.data() + static_cast<std::size_t>(y) * kWidth;
        uint8_t* const keys = keyed.data() + static_cast<std::size_t>(y) * kWidth;
        const auto pixel_shift = [this](uint32_t v) -> int32_t {
            const uint32_t priority = (v & FLAG_PRIORITY) >> OFFSET_PRIORITY;
            if ((v & FLAG_IS_BACKGROUND) == 0) {
                return SpriteShift(priority);
            }
            return BackgroundShift(custom ? (v & FLAG_INDEX) >> 28 : priority, priority);
        };
        const auto depth_rank = [&](uint32_t v) -> int32_t {
            const int32_t prio = static_cast<int32_t>((v & FLAG_PRIORITY) >> OFFSET_PRIORITY);
            const int32_t rank = prio * 2 + ((v & FLAG_IS_BACKGROUND) != 0 ? 1 : 0);
            // Custom Layer Depth: the one moved more is the farther one
            return custom ? std::abs(pixel_shift(v)) * 8 + rank : rank;
        };
        for (int32_t x = 1; x < width - 1;) {
            if ((own.row[x] & FLAG_UNWRITTEN) != FLAG_UNWRITTEN) {
                ++x;
                continue;
            }
            const int32_t run_l = x;
            while (x < width && (own.row[x] & FLAG_UNWRITTEN) == FLAG_UNWRITTEN) {
                ++x;
            }
            const int32_t run_r = x;
            if (run_r >= width) {
                continue;
            }
            const uint32_t left_v = TopLayer(own, static_cast<uint32_t>(run_l - 1));
            const uint32_t right_v = TopLayer(own, static_cast<uint32_t>(run_r));
            const int32_t gap = pixel_shift(right_v) - pixel_shift(left_v);
            if (gap <= 0 || run_r - run_l > gap) {
                continue;
            }
            const int32_t src = depth_rank(left_v) >= depth_rank(right_v) ? run_l - 1 : run_r;
            for (int32_t fx = run_l; fx < run_r; ++fx) {
                line[fx] = line[src];
                keys[fx] = keys[src];
            }
        }
    }

    /// AzaharVR passthrough: the priority of the line's farthest backgrounds, when backgrounds at a
    /// nearer one are there too (a game with one layer of backgrounds keeps it); else -1.
    int32_t BackmostPriority(const Backgrounds& bgs) const {
        if (gen3_overworld) {
            // Gen-3 Pokemon overworld splits ground/trees/paths across BG1..BG3: never key BG3.
            return -1;
        }
        int32_t farthest = -1;
        int32_t nearest = static_cast<int32_t>(kPriorities);
        for (std::size_t i = 0; i < bgs.size(); ++i) {
            if ((kModeBackgrounds[own.dispcnt & 7u] >> i & 1u) != 0 &&
                bgs[i].enabled == kShown && !own.d.disableBG[i]) {
                const auto priority = static_cast<int32_t>(bgs[i].priority);
                farthest = std::max(farthest, priority);
                nearest = std::min(nearest, priority);
            }
        }
        return farthest > nearest ? farthest : -1;
    }

    /// AzaharVR passthrough: which pixels of the line just drawn are its backmost layer: the
    /// backdrop (nothing drawn) or a background at key_priority on top.
    void Key(int y, int32_t from, int32_t to) {
        uint8_t* const line = keyed.data() + static_cast<std::size_t>(y) * kWidth;
        for (int32_t x = from; x < to; ++x) {
            const uint32_t v = TopLayer(own, static_cast<uint32_t>(x));
            const bool backdrop = (v & FLAG_UNWRITTEN) == FLAG_UNWRITTEN;
            const bool farthest =
                key_priority >= 0 && (v & FLAG_IS_BACKGROUND) != 0 &&
                static_cast<int32_t>((v & FLAG_PRIORITY) >> OFFSET_PRIORITY) == key_priority;
            line[x] = backdrop || farthest ? 1 : 0;
        }
    }

    /// The columns each of a line's layers leaves at its edge (0: the layer is not there).
    struct Edges {
        std::array<int32_t, 4> backgrounds{};
        std::array<int32_t, 4> sprites{};
        int32_t max_sprite = 0;
        int32_t backdrop = 0; ///< nothing moves it: it ends with the farthest background
    };

    /// Of the line just drawn. `before`: its backgrounds as they were then.
    Edges LineEdges(const Backgrounds& before, int y) const {
        Edges edges;
        for (std::size_t i = 0; i < before.size(); ++i) {
            if ((kModeBackgrounds[own.dispcnt & 7u] >> i & 1u) != 0 &&
                before[i].enabled == kShown && own.bg[i].enabled == kShown && !own.d.disableBG[i]) {
                edges.backgrounds[i] = Columns(BackgroundShift(i, before[i].priority));
                edges.backdrop = std::max(edges.backdrop, edges.backgrounds[i]);
            }
        }
        if (GBARegisterDISPCNTIsObjEnable(own.dispcnt) && !own.d.disableOBJ) {
            for (int i = 0; i < drawn_oam_max; ++i) {
                const auto& sp = drawn_sprites[static_cast<std::size_t>(i)];
                if (y >= sp.y && y < sp.endY) {
                    const uint32_t prio = GBAObjAttributesCGetPriority(sp.obj.c);
                    edges.sprites[prio] = Columns(SpriteShift(prio));
                    edges.max_sprite = std::max(edges.max_sprite, edges.sprites[prio]);
                }
            }
        }
        return edges;
    }

    /// Each layer of the line just drawn ends where it ends in the game's own picture: the columns
    /// beyond are drawn again without it.
    void EndLayers(const GBAVideoSoftwareRenderer& game, const Backgrounds& before, int y) {
        if (!ends || GBARegisterDISPCNTIsForcedBlank(own.dispcnt)) {
            return;
        }
        const Edges edges = LineEdges(before, y);
        const int32_t limit = std::max(edges.backdrop, edges.max_sprite);
        // Collect edge intervals; Stretch processes innermost -> outermost so each priority clamps
        // cleanly to its own boundary pixel.
        std::array<std::pair<int32_t, int32_t>, 8> spans{};
        std::size_t span_count = 0;
        for (int32_t column = 0; column < limit;) {
            int32_t end = limit;
            for (const int32_t edge :
                 {edges.backgrounds[0], edges.backgrounds[1], edges.backgrounds[2],
                  edges.backgrounds[3], edges.sprites[0], edges.sprites[1], edges.sprites[2],
                  edges.sprites[3]}) {
                if (edge > column) {
                    end = std::min(end, edge);
                }
            }
            spans[span_count++] = {column, end};
            column = end;
        }
        if (edge_mode == Common::LayerDepth::EdgeMode::Stretch) {
            for (std::size_t i = span_count; i > 0; --i) {
                const auto [column, end] = spans[i - 1];
                DrawWithin(game, before, edges, y, column, end);
            }
        } else {
            for (std::size_t i = 0; i < span_count; ++i) {
                const auto [column, end] = spans[i];
                DrawWithin(game, before, edges, y, column, end);
            }
        }
    }

    /// From `column` of the edge to before `end` of the line, with the layers that have something
    /// there.
    void DrawWithin(const GBAVideoSoftwareRenderer& game, const Backgrounds& before,
                    const Edges& edges, int y, int32_t column, int32_t end) {
        std::ranges::copy(before, own.bg);
        // What a layer that is beyond would have been blended with is blended with nothing instead
        bool blends = game.target2Bd != 0;
        for (std::size_t i = 0; i < before.size(); ++i) {
            const bool beyond = column < edges.backgrounds[i];
            own.d.disableBG[i] = game.d.disableBG[i] || beyond;
            blends |= beyond && before[i].target2;
        }
        own.d.disableOBJ = game.d.disableOBJ;
        if (!own.d.disableOBJ) {
            std::copy_n(drawn_sprites.begin(), drawn_oam_max, own.sprites);
            own.oamMax = drawn_oam_max;
            own.oamDirty = false;
            for (int i = 0; i < drawn_oam_max; ++i) {
                const uint32_t prio = GBAObjAttributesCGetPriority(own.sprites[i].obj.c);
                if (column < edges.sprites[prio]) {
                    own.sprites[i].endY = 0;
                }
            }
        }
        const bool no_backdrop = column < edges.backdrop;
        own.normalPalette[0] = no_backdrop ? 0 : game.normalPalette[0];
        own.target1Bd = no_backdrop ? 0 : game.target1Bd;
        own.target2Bd = no_backdrop ? blends : game.target2Bd;
        own.outputBuffer = within.data();
        own.outputBufferStride = 0;
        own.scanlineDirty[y >> 5] |= 1u << (y & 31);
        SoftwareLine()(&own.d, y);
        uint32_t* const line = pixels.data() + static_cast<std::size_t>(y) * kWidth;
        uint8_t* const keys = keyed.data() + static_cast<std::size_t>(y) * kWidth;
        const auto width = static_cast<int32_t>(kWidth);
        const int32_t from = at_left ? column : width - end;
        const int32_t to = at_left ? end : width - column;
        const bool stretch = edge_mode == Common::LayerDepth::EdgeMode::Stretch;
        const int32_t clamp_x = std::clamp(at_left ? to : from - 1, 0, width - 1);
        Key(y, from, to); // AzaharVR passthrough: nothing beyond is keyed too
        for (int32_t x = from; x < to; ++x) {
            const bool beyond = no_backdrop && (own.row[x] & FLAG_UNWRITTEN) == FLAG_UNWRITTEN;
            if (beyond && stretch) {
                line[x] = line[clamp_x];
                keys[x] = keys[clamp_x];
            } else {
                line[x] = beyond ? Common::LayerDepth::kBeyond : within[x];
            }
        }
    }
};

} // namespace

struct GbaEyes::Impl {
    /// mGBA's renderer has no room for a context: its hook finds the eyes by the renderer. Read on
    /// any thread a game runs on, written while that game stands still.
    struct Slot {
        std::atomic<const GBAVideoRenderer*> renderer{nullptr};
        Impl* eyes = nullptr;
    };
    static std::array<Slot, 8> slots;
    static std::mutex slots_mutex;

    GBAVideoRenderer* renderer = nullptr;
    bool gen3 = false; ///< IsGen3Pokemon
    std::array<uint32_t, kWidth * kHeight> game_pixels{}; ///< XBGR8888
    std::bitset<kHeight> redraw; ///< lines the eyes have not, or not with these shifts
    ShiftTable shifts{}; ///< between the eyes
    int32_t farthest_shift = 0; ///< the farthest place's, whether or not a layer is there
    Common::LayerDepth::LayerOffsets offsets{}; ///< Custom Layer Depth's
    Common::LayerDepth::EdgeMode edge_mode = Common::LayerDepth::EdgeMode::Black;
    Common::LayerDepth::DominantEye dominant_eye = Common::LayerDepth::DominantEye::Balanced;
    bool split_all_bg = false;
    std::array<EyeRenderer, 2> eyes{EyeRenderer{Eye::Left}, EyeRenderer{Eye::Right}};
    uint32_t depth = 0;
    float max_shift = Common::LayerDepth::kNoLimit;
    bool extract_layers = false;
    bool has_layers = false;
    bool on = false; ///< drew the last frame
    bool drawing = false;

    /// The layers seen on each line as it is now, a bit each, and the frame each was last seen in.
    std::array<uint8_t, kHeight> line_layers{};
    std::array<uint32_t, Common::LayerDepth::kCustomLayers> last_seen{};
    uint32_t frames = 0;
    static constexpr uint32_t kSeenFrames = 600; ///< ten seconds: a layer that blinks stays

    /// Of the line the game's renderer has just drawn.
    static uint8_t LayersOn(const GBAVideoSoftwareRenderer& game) {
        uint32_t seen = 0;
        for (uint32_t x = 0; x < kWidth; ++x) {
            const uint32_t v = TopLayer(game, x);
            if ((v & FLAG_UNWRITTEN) != FLAG_UNWRITTEN) {
                seen |= 1u << ((v & FLAG_IS_BACKGROUND) != 0 ? (v & FLAG_INDEX) >> 28
                                                             : kSpriteLayer);
            }
        }
        return static_cast<uint8_t>(seen);
    }

    void PublishLayers() {
        uint32_t now = 0;
        for (const uint8_t line : line_layers) {
            now |= line;
        }
        ++frames;
        uint32_t in_use = 0;
        for (std::size_t i = 0; i < last_seen.size(); ++i) {
            if ((now >> i & 1u) != 0) {
                last_seen[i] = frames;
            }
            if (last_seen[i] != 0 && frames - last_seen[i] < kSeenFrames) {
                in_use |= 1u << i;
            }
        }
        Common::LayerDepth::Get().in_use.store(in_use, std::memory_order_relaxed);
    }

    static constexpr std::size_t kDioramaLayers = 6;
    std::array<std::array<uint32_t, kWidth * kHeight>, kDioramaLayers> diorama_pixels{};
    /// The sprites' pixels on each plane they stand on (GbaSpritePlane): this frame's, the last
    /// whole frame's. The sprite layer goes at the depth of the one most of them stand on.
    std::array<uint32_t, kDioramaLayers> sprite_planes{};
    std::array<uint32_t, kDioramaLayers> sprite_planes_last{};
    /// Custom Layer Depth: every background has a layer of its own (background i's is
    /// kBackgroundLayer[i]), for the whole frame, and its pixels on each plane as the sprites'.
    static constexpr std::array<std::size_t, 4> kBackgroundLayer{5, 3, 2, 1};
    bool custom_layers = false;
    std::array<std::array<uint32_t, kDioramaLayers>, 4> bg_planes{};
    std::array<std::array<uint32_t, kDioramaLayers>, 4> bg_planes_last{};
    uint32_t one_map_lines = 0;
    uint32_t one_map_lines_last = 0;

    bool Wanted() const {
        return renderer && depth > 0 && max_shift > 0.0f && !extract_layers;
    }

    bool Active() const {
        return Wanted() || (renderer && extract_layers);
    }

    void ExtractDioramaLine(const GBAVideoSoftwareRenderer& game, int y) {
        if (y < 0 || y >= static_cast<int>(kHeight)) {
            return;
        }
        const std::size_t row_off = static_cast<std::size_t>(y) * kWidth;
        const mColor* src =
            game.outputBuffer + static_cast<std::ptrdiff_t>(y) * game.outputBufferStride;
        const bool split_all =
            Common::Diorama::Get().split_all_bg.load(std::memory_order_relaxed);
        const bool one_map = !split_all && gen3 && EyeRenderer::OneMap(game);
        if (y == 0) {
            sprite_planes.fill(0);
            bg_planes = {};
            custom_layers = Common::LayerDepth::Get().custom.load(std::memory_order_relaxed);
            one_map_lines = 0;
        }
        if (one_map) {
            ++one_map_lines;
        }
        std::array<bool, 4> shown{};
        std::array<uint32_t, 4> bg_priority{};
        for (std::size_t i = 0; i < 4; ++i) {
            shown[i] = game.bg[i].enabled == kShown && !game.d.disableBG[i];
            bg_priority[i] = game.bg[i].priority;
        }

        for (uint32_t x = 0; x < kWidth; ++x) {
            const std::size_t idx = row_off + x;
            for (std::size_t l = 0; l < kDioramaLayers; ++l) {
                diorama_pixels[l][idx] = 0;
            }
            const uint32_t flags = TopLayer(game, x);
            const uint32_t rgb = static_cast<uint32_t>(src[x]) & 0x00FFFFFFu;
            // opaque: the game's output colour already holds any blend (rain, time of day);
            // half see-through again over the Diorama's black, blended tiles were dim boxes
            const uint32_t px = rgb | kOpaque;

            if ((flags & FLAG_UNWRITTEN) == FLAG_UNWRITTEN) {
                diorama_pixels[0][idx] = rgb | kOpaque;
            } else if ((flags & FLAG_IS_BACKGROUND) != 0) {
                const uint32_t prio = (flags & FLAG_PRIORITY) >> OFFSET_PRIORITY;
                static_assert(FLAG_INDEX == 0x30000000u);
                const uint32_t background = (flags & FLAG_INDEX) >> 28;
                std::size_t bucket = GbaDioramaPlane(prio, background, one_map, split_all);
                if (custom_layers) {
                    ++bg_planes[background][bucket];
                    bucket = kBackgroundLayer[background];
                }
                diorama_pixels[bucket][idx] = px;
            } else {
                const uint32_t prio = (flags & FLAG_PRIORITY) >> OFFSET_PRIORITY;
                diorama_pixels[4][idx] = px;
                ++sprite_planes[GbaSpritePlane(prio, shown, bg_priority, one_map, split_all)];
            }
        }
        if (y == static_cast<int>(kHeight) - 1) {
            sprite_planes_last = sprite_planes;
            bg_planes_last = bg_planes;
            one_map_lines_last = one_map_lines;
        }
    }

    static void Hook(GBAVideoRenderer* renderer, int y) {
        for (const Slot& slot : slots) {
            if (slot.renderer.load(std::memory_order_acquire) == renderer) {
                slot.eyes->Line(*reinterpret_cast<GBAVideoSoftwareRenderer*>(renderer), y);
                return;
            }
        }
        SoftwareLine()(renderer, y);
    }

    void Line(GBAVideoSoftwareRenderer& game, int y) {
        const auto line = static_cast<std::size_t>(y);
        if (!drawing) {
            redraw.set(line);
            SoftwareLine()(&game.d, y);
            return;
        }
        const bool draw = on && (redraw[line] || LineChanges(game, y));
        if (draw) {
            for (EyeRenderer& eye : eyes) {
                if (!eye.unshifted) {
                    eye.Draw(game, y, gen3, split_all_bg);
                }
            }
        }
        if (extract_layers) {
            // AzaharVR: mGBA leaves a line that did not change as it is, and `row` with another
            // line's layers in it: a still picture was cut up by the last line drawn.
            game.scanlineDirty[y >> 5] |= 1u << (y & 31);
        }
        SoftwareLine()(&game.d, y);
        if (draw || extract_layers) {
            line_layers[line] = LayersOn(game);
        }
        if (extract_layers) {
            ExtractDioramaLine(game, y);
        }
        if (draw) {
            for (EyeRenderer& eye : eyes) {
                eye.Finish(game, y, gen3);
            }
            std::copy_n(game.outputBuffer +
                            static_cast<std::ptrdiff_t>(y) * game.outputBufferStride,
                        kWidth, game_pixels.begin() + static_cast<std::ptrdiff_t>(line * kWidth));
            redraw.reset(line);
        }
    }

    void UpdateShifts() {
        const bool inverted = Common::LayerDepth::Get().inverted.load(std::memory_order_relaxed);
        const Common::LayerDepth::EdgeMode now_mode =
            Common::LayerDepth::Get().edge_mode.load(std::memory_order_relaxed);
        const Common::LayerDepth::DominantEye now_dominant =
            Common::LayerDepth::Get().dominant_eye.load(std::memory_order_relaxed);
        const bool now_split =
            Common::Diorama::Get().split_all_bg.load(std::memory_order_relaxed);
        const Common::LayerDepth::LayerOffsets now_offsets = Common::LayerDepth::Get().Offsets();
        ShiftTable now;
        for (std::size_t layer = 0; layer < now.size(); ++layer) {
            for (uint32_t i = 0; i < kPriorities; ++i) {
                now[layer][i] = Common::LayerDepth::Directed(
                    Common::LayerDepth::MovedShift(depth, i, kFarthest, kWidth, max_shift,
                                                   now_offsets[layer]),
                    inverted);
            }
        }
        farthest_shift = Common::LayerDepth::Directed(
            Common::LayerDepth::LayerShift(depth, kFarthest, kFarthest, kWidth, max_shift),
            inverted);
        if (now != shifts || now_offsets != offsets || now_mode != edge_mode || now_dominant != dominant_eye ||
            now_split != split_all_bg) {
            shifts = now;
            offsets = now_offsets;
            const bool moved = now_offsets != Common::LayerDepth::LayerOffsets{};
            edge_mode = now_mode;
            dominant_eye = now_dominant;
            split_all_bg = now_split;
            for (EyeRenderer& eye : eyes) {
                eye.SetShifts(now, moved, now_mode, now_dominant);
            }
            redraw.set();
        }
    }

    /// The lines the game's renderer leaves as they are, until it draws them.
    void Begin() {
        const auto& game = *reinterpret_cast<const GBAVideoSoftwareRenderer*>(renderer);
        for (uint32_t y = 0; y < kHeight; ++y) {
            std::copy_n(game.outputBuffer +
                            static_cast<std::ptrdiff_t>(y) * game.outputBufferStride,
                        kWidth, game_pixels.begin() + static_cast<std::ptrdiff_t>(y * kWidth));
        }
        for (EyeRenderer& eye : eyes) {
            eye.pixels = game_pixels;
            eye.keyed.fill(0);
        }
        redraw.set();
    }
};

std::array<GbaEyes::Impl::Slot, 8> GbaEyes::Impl::slots;
std::mutex GbaEyes::Impl::slots_mutex;

GbaEyes::GbaEyes() : impl(std::make_unique<Impl>()) {}

GbaEyes::~GbaEyes() {
    Detach();
}

bool GbaEyes::Attach(mCore* game) {
    Detach();
    // AzaharVR: why not, for a player's log: the picture is flat then, Diorama or not
    const auto stopped = [](const char* why) {
        LOG_WARNING(Core, "GbaEyes: no layers for Layer Depth and the 3D Diorama: {}", why);
        return false;
    };
    if (game->platform(game) != mPLATFORM_GBA) {
        return stopped("not a GBA game");
    }
    if (game->videoLogger) {
        return stopped("a video logger has the renderer");
    }
    GBAVideoRenderer* renderer = static_cast<GBA*>(game->board)->video.renderer;
    if (!renderer || renderer->drawScanline != SoftwareLine()) {
        return stopped(renderer ? "something else draws the lines" : "no renderer");
    }
    std::scoped_lock lock{Impl::slots_mutex};
    for (auto& slot : Impl::slots) {
        if (!slot.renderer.load(std::memory_order_relaxed)) {
            slot.eyes = impl.get();
            slot.renderer.store(renderer, std::memory_order_release);
            impl->renderer = renderer;
            const auto& rom = static_cast<const GBA*>(game->board)->memory;
            impl->gen3 = rom.rom && rom.romSize >= 0xB0 &&
                         IsGen3Pokemon({reinterpret_cast<const char*>(rom.rom) + 0xAC, 4});
            renderer->drawScanline = &Impl::Hook;
            LOG_INFO(Core, "GbaEyes: the game's layers can be read{}",
                     impl->gen3 ? " (a third-generation Pokemon game)" : "");
            return true;
        }
    }
    LOG_ERROR(Core, "GbaEyes: too many games");
    return false;
}

void GbaEyes::Detach() {
    if (!impl->renderer) {
        return;
    }
    std::scoped_lock lock{Impl::slots_mutex};
    for (auto& slot : Impl::slots) {
        if (slot.renderer.load(std::memory_order_relaxed) == impl->renderer) {
            slot.renderer.store(nullptr, std::memory_order_release);
        }
    }
    if (impl->renderer->drawScanline == &Impl::Hook) { // else what is above it goes with the core
        impl->renderer->drawScanline = SoftwareLine();
    }
    impl->renderer = nullptr;
    impl->on = impl->drawing = false;
    impl->line_layers.fill(0);
    impl->last_seen.fill(0);
    impl->frames = 0;
    Common::LayerDepth::Get().in_use.store(0, std::memory_order_relaxed);
}

void GbaEyes::SetDepth(uint32_t level) {
    impl->depth = std::min(level, Common::LayerDepth::kMaxLevel);
    impl->on = impl->on && impl->Wanted();
}

void GbaEyes::SetMaxShift(float share) {
    impl->max_shift = share;
    impl->on = impl->on && impl->Wanted();
}

void GbaEyes::SetExtractLayers(bool on) {
    impl->extract_layers = on;
    if (!on) {
        impl->has_layers = false;
    }
}

void GbaEyes::BeginFrame() {
    if (!impl->Active()) {
        impl->has_layers = false;
        return;
    }
    if (impl->Wanted()) {
        impl->UpdateShifts();
        if (!impl->on) {
            impl->Begin();
            impl->on = true;
        }
    } else {
        impl->on = false;
    }
    impl->drawing = true;
}

void GbaEyes::EndFrame() {
    if (!impl->drawing) {
        return;
    }
    impl->drawing = false;
    impl->PublishLayers();
    impl->has_layers = impl->extract_layers;
    if (!impl->on) {
        return;
    }
    // AzaharVR passthrough: See-Through Sky: the backmost layer's alpha is 0 (its colour kept).
    const bool keyed = Keyed();
    for (EyeRenderer& eye : impl->eyes) {
        for (std::size_t i = 0; i < eye.pixels.size(); ++i) {
            eye.pixels[i] = keyed && eye.keyed[i] ? eye.pixels[i] & ~kOpaque
                                                  : eye.pixels[i] | kOpaque;
        }
    }
}

bool GbaEyes::Keyed() const {
    return impl->on && VideoCore::SeeThrough::CurrentMode() != VideoCore::SeeThrough::Mode::Off;
}

DriverPicture GbaEyes::Picture(Eye eye) const {
    const EyeRenderer& of = impl->eyes[static_cast<std::size_t>(eye)];
    return impl->on ? DriverPicture{of.pixels.data(), kWidth, kHeight, kWidth} : DriverPicture{};
}

DriverPicture GbaEyes::GamePicture() const {
    return impl->on ? DriverPicture{impl->game_pixels.data(), kWidth, kHeight, kWidth}
                    : DriverPicture{};
}

float GbaEyes::EdgeShift() const {
    return impl->on ? Common::LayerDepth::EdgeShift(impl->farthest_shift, kWidth,
                                                    impl->edge_mode, impl->dominant_eye)
                    : 0.0f;
}

bool GbaEyes::ExportDiorama(Common::Diorama::StackView& out) const {
    if (!impl->has_layers) {
        out = {};
        return false;
    }
    static constexpr std::array<float, Impl::kDioramaLayers> kDepths{
        1.0f, 0.80f, 0.60f, 0.40f, 0.25f, 0.0f};
    // Flatter, cohesive layout for top-down gen-3 Pokemon (`one_map`) so background tiles stay
    // solid while sprites and UI lift cleanly above the map instead of creating floating panels.
    static constexpr std::array<float, Impl::kDioramaLayers> kOneMapDepths{
        0.55f, 0.45f, 0.35f, 0.25f, 0.33f, 0.0f};
    const bool split_all = Common::Diorama::Get().split_all_bg.load(std::memory_order_relaxed);
    const bool is_one_map = !split_all && impl->one_map_lines_last > kHeight / 2;
    const auto& depths = is_one_map ? kOneMapDepths : kDepths;
    const float sprite_lift = is_one_map ? 0.12f : (split_all ? 0.05f : 0.02f);
    const auto most_on = [](const std::array<uint32_t, Impl::kDioramaLayers>& planes) {
        return static_cast<std::size_t>(std::max_element(planes.begin(), planes.end()) -
                                        planes.begin());
    };
    const Common::LayerDepth::LayerOffsets offsets = Common::LayerDepth::Get().Offsets();
    // Between the screen and just in front of the backdrop
    const auto moved = [&offsets](float depth, std::size_t layer) {
        return offsets[layer] == 0
                   ? depth
                   : std::clamp(depth + static_cast<float>(offsets[layer]) / 100.0f, 0.0f, 0.95f);
    };
    out = {};
    out.width = kWidth;
    out.height = kHeight;
    out.count = static_cast<uint32_t>(Impl::kDioramaLayers);
    for (std::size_t i = 0; i < Impl::kDioramaLayers; ++i) {
        auto& layer = out.layers[i];
        layer.pixels = impl->diorama_pixels[i].data();
        layer.width = kWidth;
        layer.height = kHeight;
        layer.stride_pixels = kWidth;
        layer.bgra = false;
        layer.depth_norm = depths[i];
        if (i == 4) {
            // On what they stand on, lifted cleanly in front
            const auto& planes = impl->sprite_planes_last;
            const std::size_t most = most_on(planes);
            if (planes[most] > 0 && most != 4) {
                layer.depth_norm = std::max(0.0f, depths[most] - sprite_lift);
            }
            layer.depth_norm = moved(layer.depth_norm, kSpriteLayer);
        }
        std::size_t plane = i; // the game's place for the layer
        if (impl->custom_layers && i != 0 && i != 4) {
            const auto bg = static_cast<std::size_t>(
                std::find(Impl::kBackgroundLayer.begin(), Impl::kBackgroundLayer.end(), i) -
                Impl::kBackgroundLayer.begin());
            const auto& planes = impl->bg_planes_last[bg];
            if (const std::size_t most = most_on(planes); planes[most] > 0) {
                plane = most;
            }
            layer.depth_norm = moved(depths[plane], bg);
        }
        layer.layer_id = static_cast<uint8_t>(i);
        layer.is_backdrop = i == 0;
        layer.is_sprite = i == 4;
        layer.is_hud = plane == 5;
    }
    return true;
}

} // namespace FrameCores
