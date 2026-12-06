// Adapter for melonDS (melonDS team, GPL-3.0-or-later)
// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_cores/nds_stereo_3d.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>

#include "GPU.h"
#include "GPU_Soft.h"

namespace FrameCores {
namespace {

using melonDS::s32;
using melonDS::u32;

static_assert(std::is_trivially_copyable_v<melonDS::Vertex>);
static_assert(std::is_trivially_copyable_v<melonDS::Polygon>);

constexpr u32 kMaxVertices = 10; // of a polygon
constexpr int kFine = 16;        // of a pixel: HiresPosition's

/// Not a degenerate one, which a state load can leave with its vertices unset.
bool IsDrawn(const melonDS::Polygon* polygon) {
    return polygon && !polygon->Degenerate && polygon->NumVertices > 0 &&
           polygon->NumVertices <= kMaxVertices && polygon->VTop < polygon->NumVertices &&
           polygon->VBottom < polygon->NumVertices;
}

} // namespace

NdsEye3D::NdsEye3D(melonDS::GPU3D& game, melonDS::SoftRenderer& parent, NdsDepth::Eye eye_)
    : melonDS::Renderer3D(game), owner{&parent}, eye{eye_} {}

NdsEye3D::NdsEye3D(melonDS::GPU3D& game, NdsDepth::Eye eye_)
    : melonDS::Renderer3D(game), eye{eye_} {}

NdsEye3D::~NdsEye3D() {
    Stop();
}

melonDS::GPU3D& NdsEye3D::Scene() {
    if (!scene) {
        scene = std::make_unique<melonDS::GPU3D>(GPU);
        static_assert(sizeof(scene->VertexRAM) / sizeof(melonDS::Vertex) == kVertices);
    }
    return *scene;
}

void NdsEye3D::Create(bool threaded) {
    // Once, with no polygons: the thread draws a frame as soon as it is made
    soft = std::make_unique<melonDS::SoftRenderer3D>(Scene(), *owner);
    soft->Reset(); // not threaded yet; its buffers start undefined
    soft->SetThreaded(threaded);
    running = threaded;
    taken = threaded ? 0 : kLines;
}

void NdsEye3D::Stop() {
    soft.reset(); // joins its thread
    scene.reset();
    running = false;
    taken = kLines;
    convergence = 0;
}

void NdsEye3D::Reset() {
    // Not SoftRenderer3D::Reset: it can wait for a frame that was already waited for
    Stop();
}

void NdsEye3D::Wait() {
    if (running) {
        soft->FinishRendering();
        running = false;
    }
}

void NdsEye3D::Drop() {
    Wait(); // all its lines are there now, so the loop does not block
    for (; taken < kLines; ++taken) {
        soft->GetLine(0);
    }
}

bool NdsEye3D::HasLine() const {
    // The game wrote VCOUNT: the left eye's 3D is gone for this frame as well
    return soft && taken < kLines && !GPU3D.AbortFrame;
}

u32* NdsEye3D::GetLine(int line) {
    if (!HasLine()) {
        return empty.data();
    }
    // BG0's scroll, which changes between lines
    scene->RenderXPos = NdsDepth::ScrollScene(GPU3D.RenderXPos, offset);
    u32* row = nullptr;
    // Also takes the lines that were not drawn, so that this one is finished
    do {
        row = soft->GetLine(line);
        ++taken;
    } while (taken <= line && taken < kLines);
    EndAtEdge(row, line);
    return row;
}

void NdsEye3D::Start(const NdsDepth::Depth& depth, int screen, bool threaded,
                     const NdsEye3D* same) {
    if (soft && soft->IsThreaded() != threaded) {
        Stop();
    }
    if (!soft) {
        Create(threaded);
    }
    Drop(); // the thread is idle from here on
    Prepare(depth, screen, same);
    soft->RenderFrame();
    running = threaded;
    taken = 0;
}

/// The frame's view.
NdsDepth::SceneView NdsEye3D::Follow(const NdsDepth::Depth& depth, int screen) {
    const melonDS::GPU2D& engine = GPU.GPU2D_A;
    const NdsDepth::SceneView seen = Measure();
    if (depth.convergence != 0) {
        return {depth.convergence, 0};
    }
    const bool blank = NdsDepth::IsBlank(GPU.MasterBrightnessA);
    NdsDepth::SceneView now =
        tracks[screen].Follow(seen, NdsDepth::MakeSetup(engine.DispCnt, engine.BGCnt[0]), blank);
    if (now.convergence == 0) {
        now.convergence = NdsDepth::kConvergence;
    }
    return now;
}

NdsDepth::SceneShift NdsEye3D::Prepare(const NdsDepth::Depth& depth, int screen,
                                       const NdsEye3D* same) {
    const melonDS::GPU2D& engine = GPU.GPU2D_A;
    if (same) {
        line = same->line;
        proj_tracker = same->proj_tracker;
        ortho_scene = same->ortho_scene;
        ortho_z_near = same->ortho_z_near;
        ortho_z_far = same->ortho_z_far;
        view = same->view;
    } else {
        view = Follow(depth, screen);
    }
    convergence = view.convergence;
    const NdsDepth::SceneRoom room =
        NdsDepth::MakeRoom(depth.layers, engine.DispCnt,
                           {engine.BGCnt[0], engine.BGCnt[1], engine.BGCnt[2], engine.BGCnt[3]});
    dominant = depth.dominant;
    hud_shift = NdsDepth::HudDepthPixelShift(depth.hud_depth);
    offset = NdsDepth::SceneOffset(room, eye, dominant);
    if (hud_shift != 0) {
        const int hud_eye = NdsDepth::EyeShift(room.nearest + hud_shift, eye, dominant);
        offset = std::max(offset, -hud_eye);
    }
    far_shift = NdsDepth::EyeShift(room.farthest, eye, dominant);
    left_end = far_shift >= 0;
    blank_edge = depth.edge_mode == Common::LayerDepth::EdgeMode::Black &&
                 (far_shift != 0 || offset != 0);
    Scene();
    const NdsDepth::SceneShift shift = NdsDepth::MakeScene(room, view, depth.scene_depth);
    FillScene(shift);
    return shift;
}

/// What is behind the scene has no more at the edge than the game has; it would be in the columns
/// it is moved by.
void NdsEye3D::EndAtEdge(u32* row, int line) const {
    if (!blank_edge) {
        return;
    }
    const NdsDepth::SceneEnds ends = Ends(NdsDepth::ScrollOf(GPU3D.RenderXPos));
    const auto clear = [&](int from, int to) {
        for (int x = from; x < to; ++x) {
            if (row[x] == ClearPixel(x + NdsDepth::ScrollOf(scene->RenderXPos), line)) {
                row[x] = 0;
            }
        }
    };
    clear(0, ends.begin);
    clear(ends.end, NdsDepth::kWidth);
}

/// As SoftRenderer3D's ClearBuffers and CalculateFogDensity have it.
u32 NdsEye3D::ClearPixel(int x, int line) const {
    u32 attr = scene->RenderClearAttr1;
    u32 depth = scene->RenderClearAttr2 & 0x7FFF;
    if ((scene->RenderDispCnt & (1 << 14)) != 0) {
        const u32 at = ((((scene->RenderClearAttr2 >> 24) + line) & 0xFF) << 9) +
                       ((((scene->RenderClearAttr2 >> 16) + x) & 0xFF) << 1);
        const u32 color = GPU.ReadVRAMFlat_Texture<melonDS::u16>(0x40000 + at);
        depth = GPU.ReadVRAMFlat_Texture<melonDS::u16>(0x60000 + at);
        attr = (color & 0x7FFF) | (depth & 0x8000) | ((color & 0x8000) != 0 ? 0x1F0000 : 0);
        depth &= 0x7FFF;
    }
    const u32 pixel = NdsDepth::ClearPixel(attr);
    if ((scene->RenderDispCnt & (1 << 7)) == 0 || (attr & (1 << 15)) == 0) {
        return pixel;
    }
    const u32 z = depth * 0x200 + 0x1FF;
    u32 id = 0;
    u32 part = 0;
    if (z >= scene->RenderFogOffset) {
        const u32 from = ((z - scene->RenderFogOffset) >> 2) << scene->RenderFogShift;
        id = std::min<u32>(from >> 17, 32);
        part = id < 32 ? from & 0x1FFFF : 0;
    }
    u32 density = (scene->RenderFogDensityTable[id] * (0x20000 - part) +
                   scene->RenderFogDensityTable[id + 1] * part) >>
                  17;
    density = density >= 127 ? 128 : density;
    return NdsDepth::FogPixel(pixel, scene->RenderFogColor, density,
                              (scene->RenderDispCnt & (1 << 6)) != 0);
}

void NdsEye3D::Cut() {
    Drop();
    tracks = {};
    proj_tracker.Reset();
}

void NdsEye3D::NoScene(int screen) {
    Drop();
    tracks[screen].Nothing();
}

/// The world's depth line, then the view: the w of every vertex of its polygons, once per polygon
/// it is in.
NdsDepth::SceneView NdsEye3D::Measure() {
    const u32 count = std::min<u32>(GPU3D.RenderNumPolygons, kPolygons);
    line = {};
    ortho_scene = false;
    ortho_z_near = 0;
    ortho_z_far = 0;
    proj_tracker.BeginFrame();
    std::array<Common::StereoProjection::Sample, kMaxVertices> poly_samples{};
    s32 z_min = 0xFFFFFF;
    s32 z_max = 0;
    u32 ortho_polys = 0;
    for (u32 i = 0; i < count; ++i) {
        const melonDS::Polygon* polygon = GPU3D.RenderPolygonRAM[i];
        if (!IsDrawn(polygon) || polygon->WBuffer) {
            continue;
        }
        u32 nearest = 0;
        u32 farthest = 0;
        std::size_t sc = 0;
        bool all_one_w = true;
        for (u32 v = 0; v < polygon->NumVertices; ++v) {
            const s32 w = polygon->Vertices[v]->Position[3];
            if (w != NdsDepth::kOneW) {
                all_one_w = false;
            }
            if (v > 0) {
                nearest = w < polygon->Vertices[nearest]->Position[3] ? v : nearest;
                farthest = w > polygon->Vertices[farthest]->Position[3] ? v : farthest;
            }
            if (w > 0 && sc < poly_samples.size()) {
                poly_samples[sc++] = {static_cast<double>(w),
                                      static_cast<double>(polygon->FinalZ[v]) /
                                          NdsDepth::DepthLine::kWhole};
            }
        }
        if (all_one_w && !polygon->IsShadowMask && !polygon->IsShadow) {
            bool has_world_z = false;
            for (u32 v = 0; v < polygon->NumVertices; ++v) {
                const s32 z = polygon->FinalZ[v];
                if (z > NdsDepth::kOrthoUiZMax && z < 0xFFFFFF) {
                    z_min = std::min(z_min, z);
                    z_max = std::max(z_max, z);
                    has_world_z = true;
                }
            }
            if (has_world_z) {
                ++ortho_polys;
            }
        }
        const s32 w_near = polygon->Vertices[nearest]->Position[3];
        const s32 w_far = polygon->Vertices[farthest]->Position[3];
        line.Add(w_near, polygon->FinalZ[nearest], w_far, polygon->FinalZ[farthest]);
        // Only feed polygons with a clear depth span (>= 15%) into the RANSAC projection tracker
        // so heavily quantized distant quads (e.g. trees/hills in Wizard of Oz) cannot outvote the
        // true world perspective projection.
        if (sc >= 2 && !polygon->IsShadowMask && !polygon->IsShadow && w_near > 0 &&
            static_cast<int64_t>(w_far) * 100 >= static_cast<int64_t>(w_near) * 115) {
            if (sc <= 4) {
                // Fast closed-form 2-point fit for standard 3-4 vertex DS polygons instead of
                // running a 32-iteration RANSAC loop per polygon.
                const double inv_near = 1.0 / static_cast<double>(w_near);
                const double inv_far = 1.0 / static_cast<double>(w_far);
                const double z_near =
                    static_cast<double>(polygon->FinalZ[nearest]) / NdsDepth::DepthLine::kWhole;
                const double z_far =
                    static_cast<double>(polygon->FinalZ[farthest]) / NdsDepth::DepthLine::kWhole;
                const double d_inv = inv_near - inv_far;
                if (std::abs(d_inv) > 1e-12 && std::abs(z_far - z_near) > 1e-5) {
                    const double b = (z_near - z_far) / d_inv;
                    const double a = z_near - b * inv_near;
                    proj_tracker.AddLine({true, a, b, static_cast<double>(w_near),
                                          static_cast<double>(w_far),
                                          static_cast<uint32_t>(sc)},
                                         1u);
                }
            } else {
                proj_tracker.AddSamples({poly_samples.data(), sc}, 1u);
            }
        }
    }
    proj_tracker.EndFrame();

    // Orthographic 3D room fallback (e.g. Pokemon HeartGold/SoulSilver/Platinum interiors &
    // gatehouses where all polygons have w == kOneW but FinalZ spans the 3D room):
    if (!line.known && ortho_polys >= 4u && (z_max - z_min) >= NdsDepth::kOrthoMinZSpan) {
        ortho_scene = true;
        ortho_z_near = z_min;
        ortho_z_far = z_max;
    }

    NdsDepth::SceneStats stats;
    for (u32 i = 0; i < count; ++i) {
        const melonDS::Polygon* polygon = GPU3D.RenderPolygonRAM[i];
        if (!IsDrawn(polygon)) {
            continue;
        }
        if (ortho_scene && !polygon->WBuffer) {
            for (u32 v = 0; v < polygon->NumVertices; ++v) {
                const s32 vw =
                    NdsDepth::OrthoVirtualW(polygon->FinalZ[v], ortho_z_near, ortho_z_far);
                if (vw != NdsDepth::kNearestW) {
                    stats.Add(vw);
                }
            }
            continue;
        }
        if (!Place(*polygon).world) {
            continue;
        }
        // Skip secondary-projection polygons (e.g. skyboxes / distant background hills whose
        // clip w doesn't match the dominant world perspective Z) so they never drag convergence.
        if (!polygon->WBuffer && !polygon->IsShadowMask && !polygon->IsShadow &&
            proj_tracker.Reference().valid) {
            const auto& ref = proj_tracker.Reference();
            const s32 w0 = polygon->Vertices[0]->Position[3];
            const double z0 =
                static_cast<double>(polygon->FinalZ[0]) / NdsDepth::DepthLine::kWhole;
            if (w0 > 0 && std::fabs(z0 - ref.PredictZ(static_cast<double>(w0))) > (1.0 / 32.0)) {
                continue;
            }
        }
        for (u32 v = 0; v < polygon->NumVertices; ++v) {
            stats.Add(polygon->Vertices[v]->Position[3]);
        }
    }
    return stats.View();
}

NdsDepth::PolygonPlace NdsEye3D::Place(const melonDS::Polygon& polygon) const {
    // DS stencil shadow volumes (IsShadowMask / IsShadow) must always follow their true world w
    // so shadows stay locked onto cast surfaces in both eyes without being misclassified as HUD.
    if (polygon.IsShadowMask || polygon.IsShadow) {
        return {true, 0, true};
    }
    std::array<s32, kMaxVertices> w{};
    for (u32 v = 0; v < polygon.NumVertices; ++v) {
        w[v] = polygon.Vertices[v]->Position[3];
    }
    NdsDepth::PolygonPlace place =
        NdsDepth::PlacePolygon(w.data(), polygon.NumVertices, polygon.FinalZ[0], polygon.WBuffer,
                               line);
    // Multi-projection alignment (PCSX2-style): when a secondary projection pass (e.g. skybox or
    // held weapon drawn with a different near/far plane) has valid reference clusters, align its
    // effective stereo w onto the dominant world projection. Only snap to `kNearestW` when the
    // polygon's Z actually lies in front of the world's nearest plane (never pop far billboards
    // into the viewer's face).
    if (!polygon.WBuffer && !place.world && proj_tracker.Reference().valid && w[0] > 0) {
        const auto& ref = proj_tracker.Reference();
        const double z_norm =
            static_cast<double>(polygon.FinalZ[0]) / NdsDepth::DepthLine::kWhole;
        const double aligned = proj_tracker.AlignW(static_cast<double>(w[0]), z_norm,
                                                   1.0 / 256.0, 1.0, NdsDepth::DepthLine::kMostW);
        const bool nearer_than_world =
            ref.b < 0.0 ? (z_norm <= ref.PredictZ(ref.w_min))
                        : (z_norm >= ref.PredictZ(ref.w_min));
        if (aligned < ref.w_min && nearer_than_world) {
            place.w = NdsDepth::kNearestW;
        } else {
            place.w = static_cast<int32_t>(
                std::clamp(aligned, std::max(1.0, ref.w_min),
                           static_cast<double>(NdsDepth::DepthLine::kMostW)));
        }
    }
    return place;
}

void NdsEye3D::FillScene(const NdsDepth::SceneShift& shift) {
    const melonDS::GPU3D& game = GPU3D;

    scene->RenderDispCnt = game.RenderDispCnt;
    scene->RenderAlphaRef = game.RenderAlphaRef;
    std::memcpy(scene->RenderToonTable, game.RenderToonTable, sizeof(scene->RenderToonTable));
    std::memcpy(scene->RenderEdgeTable, game.RenderEdgeTable, sizeof(scene->RenderEdgeTable));
    scene->RenderFogColor = game.RenderFogColor;
    scene->RenderFogOffset = game.RenderFogOffset;
    scene->RenderFogShift = game.RenderFogShift;
    std::memcpy(scene->RenderFogDensityTable, game.RenderFogDensityTable,
                sizeof(scene->RenderFogDensityTable));
    scene->RenderClearAttr1 = game.RenderClearAttr1;
    scene->RenderClearAttr2 = NdsDepth::ShiftClearImage(game.RenderClearAttr2, far_shift + offset);
    // Ours never is: the texture memory may have changed, and only the left eye's renderer knows
    scene->RenderFrameIdentical = false;

    ++frame;
    vertex_count = 0;
    u32 count = 0;
    // In the same order: opaque first, sorted by y, which does not change
    const u32 game_count = std::min<u32>(game.RenderNumPolygons, kPolygons);
    for (u32 i = 0; i < game_count; ++i) {
        const melonDS::Polygon* from = game.RenderPolygonRAM[i];
        if (!IsDrawn(from)) {
            continue;
        }
        melonDS::Polygon& to = scene->PolygonRAM[count];
        if (CopyPolygon(*from, to, shift)) {
            scene->RenderPolygonRAM[count++] = &to;
        }
    }
    scene->RenderNumPolygons = count;
}

bool NdsEye3D::CopyPolygon(const melonDS::Polygon& from, melonDS::Polygon& to,
                           const NdsDepth::SceneShift& shift) {
    const std::size_t count = from.NumVertices;
    const bool use_ortho = ortho_scene && !from.WBuffer;
    const NdsDepth::PolygonPlace place = use_ortho ? NdsDepth::PolygonPlace{true, 0, true}
                                                   : Place(from);
    const auto by_w = [&](int32_t w) {
        const int extra_hud = (w == NdsDepth::kNearestW) ? hud_shift : 0;
        return NdsDepth::EyeShift(NdsDepth::VertexShift(shift, w) + extra_hud, eye, dominant) +
               offset;
    };
    const int placed = by_w(place.w);

    const bool align_secondary = !use_ortho && !from.WBuffer && !from.IsShadowMask &&
                                 !from.IsShadow && proj_tracker.Reference().valid;
    const auto align_vertex_w = [&](int32_t raw_w, int32_t final_z) -> int32_t {
        if (!align_secondary || raw_w <= 0) {
            return raw_w;
        }
        const auto& ref = proj_tracker.Reference();
        const double z_norm = static_cast<double>(final_z) / NdsDepth::DepthLine::kWhole;
        const double pred = ref.PredictZ(static_cast<double>(raw_w));
        if (std::fabs(z_norm - pred) <= (1.0 / 64.0)) {
            return raw_w;
        }
        const double aligned =
            ref.SolveW(z_norm, 1.0, static_cast<double>(NdsDepth::DepthLine::kMostW));
        const bool nearer_than_world =
            ref.b < 0.0 ? (z_norm <= ref.PredictZ(ref.w_min))
                        : (z_norm >= ref.PredictZ(ref.w_min));
        if (aligned < ref.w_min && nearer_than_world) {
            return NdsDepth::kNearestW;
        }
        return static_cast<int32_t>(
            std::clamp(aligned, std::max(1.0, ref.w_min),
                       static_cast<double>(NdsDepth::DepthLine::kMostW)));
    };

    to = from;
    for (std::size_t i = 0; i < count; ++i) {
        const auto game_index = static_cast<std::size_t>(from.Vertices[i] - &GPU3D.VertexRAM[0]);
        if (game_index >= kVertices) {
            return false;
        }
        const int32_t w =
            use_ortho
                ? NdsDepth::OrthoVirtualW(from.FinalZ[i], ortho_z_near, ortho_z_far)
                : (place.each ? align_vertex_w(from.Vertices[i]->Position[3], from.FinalZ[i])
                              : place.w);
        const int by = place.each ? by_w(w) : placed;
        // HiresPosition's, which only a renderer over 1x reads
        const int extra_hud_fine = (w == NdsDepth::kNearestW) ? hud_shift * kFine : 0;
        const int fine =
            NdsDepth::EyeShift(NdsDepth::VertexShiftUnits(shift, w, kFine) + extra_hud_fine, eye,
                               dominant) +
            offset * kFine;
        Slot& slot = slots[game_index][place.each ? 0 : 1];
        if (slot.frame != frame || slot.shift != by || slot.fine != fine) {
            if (vertex_count == kVertices) {
                return false;
            }
            slot = {frame, static_cast<u32>(vertex_count++), by, fine};
            melonDS::Vertex& copy = scene->VertexRAM[slot.index];
            copy = *from.Vertices[i];
            copy.FinalPosition[0] = NdsDepth::ShiftVertexX(copy.FinalPosition[0], by);
            copy.HiresPosition[0] =
                std::clamp<s32>(copy.HiresPosition[0] + fine, 0, NdsDepth::kMaxX * kFine);
        }
        to.Vertices[i] = &scene->VertexRAM[slot.index];
    }

    // The software rasteriser does not read these; y, and so VTop and VBottom, stay. Between
    // vertices at the same bottom y it never matters which one VBottom is.
    to.XTop = to.Vertices[to.VTop]->FinalPosition[0];
    to.XBottom = to.Vertices[to.VBottom]->FinalPosition[0];
    return true;
}

std::array<bool, 2> ShownDepth::Note(const NdsDepth::Depth& depth, const melonDS::GPU& gpu,
                                     bool a_on_top, bool captures) {
    for (const melonDS::GPU2D* engine : {&gpu.GPU2D_A, &gpu.GPU2D_B}) {
        const int screen = (engine->Num == 0) == a_on_top ? 0 : 1;
        bool& shown = shows[static_cast<std::size_t>(screen)];
        if (!depth.on || !depth.screens[screen]) {
            shown = false;
        } else if (!shown) {
            melonDS::u16 oam[512];
            std::memcpy(oam, &gpu.OAM[engine->Num != 0 ? 0x400 : 0], sizeof(oam));
            shown = screen == 0 || NdsDepth::HasDepth(engine->DispCnt, engine->Num == 0,
                                                      engine->BGCnt, oam, depth.layers, captures);
        }
    }
    return {(*this)[a_on_top ? 0 : 1], (*this)[a_on_top ? 1 : 0]};
}

} // namespace FrameCores
