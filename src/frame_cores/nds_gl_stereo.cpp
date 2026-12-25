// Adapter for melonDS (melonDS team, GPL-3.0-or-later)
// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_cores/nds_gl_stereo.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
#include <string>
#include <utility>

#include "GPU2D_OpenGL.h"
#include "GPU3D_OpenGL.h"
#include "NDS.h"

#include "common/frame_test_switches.h"
#include "common/logging/log.h"
#include "frame_cores/ds_gl/ds_gl_state.h"
#include "frame_cores/nds_gl_edge.h"
#include "frame_cores/nds_gl_seal.h"
#include "frame_cores/nds_stereo_3d.h"
#include "video_core/vr_see_through.h" // AzaharVR passthrough

namespace FrameCores {
namespace {

using melonDS::s32;
using melonDS::u16;
using melonDS::u32;

constexpr int kLines = 192;

/// The private members of melonDS's renderer that the right eye needs. (An explicit instantiation
/// may name them.)
template <auto Member, typename Tag>
struct Opened {
    friend constexpr auto Open(Tag) {
        return Member;
    }
};
struct ScanlinesTag {};
struct LayersTag {};
struct OamTag {};
struct OamDirtyTag {};
struct SpriteDispCntTag {};
struct CompositorTag {};
struct ClearPlaneTag {};
struct ClearBitmapTag {};
struct Framebuffer3DTag {};
struct Wide {};
struct Small {};
struct LayersLineTag {};
struct SpritesLineTag {};
struct FinalLineTag {};
struct CaptureLineTag {};
struct AllLayersTag {};
struct AllLayerFbsTag {};
struct LayersVramTag {};
struct LayersPaletteTag {};
struct AtlasTag {};
struct AtlasFbTag {};
struct SpritesDirtyTag {};
constexpr auto Open(ScanlinesTag);
constexpr auto Open(LayersTag);
constexpr auto Open(OamTag);
constexpr auto Open(OamDirtyTag);
constexpr auto Open(SpriteDispCntTag);
constexpr auto Open(CompositorTag);
constexpr auto Open(ClearPlaneTag);
constexpr auto Open(ClearBitmapTag);
constexpr auto Open(Framebuffer3DTag);
constexpr auto Open(Wide);
constexpr auto Open(Small);
constexpr auto Open(LayersLineTag);
constexpr auto Open(SpritesLineTag);
constexpr auto Open(FinalLineTag);
constexpr auto Open(CaptureLineTag);
constexpr auto Open(AllLayersTag);
constexpr auto Open(AllLayerFbsTag);
constexpr auto Open(LayersVramTag);
constexpr auto Open(LayersPaletteTag);
constexpr auto Open(AtlasTag);
constexpr auto Open(AtlasFbTag);
constexpr auto Open(SpritesDirtyTag);
template struct Opened<&melonDS::GLRenderer2D::ScanlineConfig, ScanlinesTag>;
template struct Opened<&melonDS::GLRenderer2D::LayerConfig, LayersTag>;
template struct Opened<&melonDS::GLRenderer2D::OAM, OamTag>;
template struct Opened<&melonDS::GLRenderer2D::SpriteConfigDirty, OamDirtyTag>;
template struct Opened<&melonDS::GLRenderer2D::SpriteDispCnt, SpriteDispCntTag>;
template struct Opened<&melonDS::GLRenderer2D::CompositorShader, CompositorTag>;
template struct Opened<&melonDS::GLRenderer3D::ClearShaderPlain, ClearPlaneTag>;
template struct Opened<&melonDS::GLRenderer3D::ClearShaderBitmap, ClearBitmapTag>;
template struct Opened<&melonDS::GLRenderer3D::MainFramebuffer, Framebuffer3DTag>;
template struct Opened<&melonDS::GLRenderer::CaptureOutput256FB, Wide>;
template struct Opened<&melonDS::GLRenderer::CaptureOutput128FB, Small>;
template struct Opened<&melonDS::GLRenderer2D::LastLine, LayersLineTag>;
template struct Opened<&melonDS::GLRenderer2D::LastSpriteLine, SpritesLineTag>;
template struct Opened<&melonDS::GLRenderer::LastLine, FinalLineTag>;
template struct Opened<&melonDS::GLRenderer::LastCapLine, CaptureLineTag>;
template struct Opened<&melonDS::GLRenderer2D::AllBGLayerTex, AllLayersTag>;
template struct Opened<&melonDS::GLRenderer2D::AllBGLayerFB, AllLayerFbsTag>;
template struct Opened<&melonDS::GLRenderer2D::VRAMTex_BG, LayersVramTag>;
template struct Opened<&melonDS::GLRenderer2D::PalTex_BG, LayersPaletteTag>;
template struct Opened<&melonDS::GLRenderer2D::SpriteTex, AtlasTag>;
template struct Opened<&melonDS::GLRenderer2D::SpriteFB, AtlasFbTag>;
template struct Opened<&melonDS::GLRenderer2D::SpriteDirty, SpritesDirtyTag>;

/// Of the layer's states, the game's own renderer has the first.
struct InState {
    explicit InState(NdsDepth::Eye eye) {
        DsGl::UseState(1 + static_cast<int>(eye));
    }
    ~InState() {
        DsGl::UseState(0);
    }
    InState(const InState&) = delete;
    InState& operator=(const InState&) = delete;
};
static_assert(DsGl::kStates == 3);

/// The right eye's first: its scene's view is the left one's too.
constexpr std::array kEyes{NdsDepth::Eye::Right, NdsDepth::Eye::Left};

constexpr u32 kAllFlatCaptures = 0xFFFFFu;

constexpr bool IsFlatCapture(u32 flat_captures, u32 type, u32 tile_offset) {
    if (type == 8 && tile_offset < 4) {
        return (flat_captures & (1u << tile_offset)) != 0;
    }
    if (type == 7 && tile_offset < 16) {
        return (flat_captures & (1u << (4 + tile_offset))) != 0;
    }
    return false;
}

void MarkCaptureFlat(u32& flat_captures, u32 bank, bool wide, u32 part, bool flat) {
    const u32 mask = wide ? (1u << bank) : (1u << (4 + ((bank << 2) | part)));
    if (flat) {
        flat_captures |= mask;
    } else {
        flat_captures &= ~mask;
    }
}

void EndAtEdge(std::string& source) {
    if (!NdsGlEdge::Patch(source)) {
        LOG_ERROR(Core, "NdsCore: an eye has what is beyond its edge: another shader");
    }
    if (!NdsGlSeam::Patch(source)) {
        LOG_ERROR(Core, "NdsCore: 2D seam sealing is not in the eyes: another shader");
    }
    if (!NdsGlSky::Patch(source)) { // AzaharVR passthrough
        LOG_ERROR(Core, "NdsCore: See-Through Sky is not in the eyes: another shader");
    }
}

/// Where nothing is at the edge, for the next draw with the program.
void SetEdge(GLuint program, const std::array<GLuint, 4>& edge,
             const NdsDepth::LayerShifts& shifts, bool stretch) {
    glUseProgram(program);
    glUniform4ui(glGetUniformLocation(program, "uEdge"), edge[0], edge[1], edge[2], edge[3]);
    const GLint stretch_loc = glGetUniformLocation(program, "uEdgeStretch");
    if (stretch_loc >= 0) {
        glUniform1i(stretch_loc, stretch ? 1 : 0);
    }
    const GLint seam_loc = glGetUniformLocation(program, "uSeamShifts");
    if (seam_loc >= 0) {
        glUniform4ui(seam_loc, static_cast<GLuint>(shifts[0]), static_cast<GLuint>(shifts[1]),
                     static_cast<GLuint>(shifts[2]), static_cast<GLuint>(shifts[3]));
    }
}

/// Drawing a line moves the windows' state on: all start from the same.
struct Windows {
    u32 a0, a1, b0, b1;
};

Windows ReadWindows(const melonDS::GPU& gpu) {
    return {gpu.GPU2D_A.Win0Active, gpu.GPU2D_A.Win1Active, gpu.GPU2D_B.Win0Active,
            gpu.GPU2D_B.Win1Active};
}

void WriteWindows(melonDS::GPU& gpu, const Windows& windows) {
    gpu.GPU2D_A.Win0Active = static_cast<melonDS::u8>(windows.a0);
    gpu.GPU2D_A.Win1Active = static_cast<melonDS::u8>(windows.a1);
    gpu.GPU2D_B.Win0Active = static_cast<melonDS::u8>(windows.b0);
    gpu.GPU2D_B.Win1Active = static_cast<melonDS::u8>(windows.b1);
}

/// melonDS's 3D, of either eye, with the gaps between its polygons filled.
class SealedGl3D final : public melonDS::GLRenderer3D {
public:
    using melonDS::GLRenderer3D::GLRenderer3D;

    void RenderFrame() override {
        seal.Add(GPU3D, GetScaleFactor());
        GLRenderer3D::RenderFrame();
        // Depth and attributes: for its own fog and edges alone, and drawn over by the next.
        DsGl::Discard(this->*Open(Framebuffer3DTag{}));
        seal.Remove(GPU3D);
    }

private:
    NdsGlSeal seal;
};

} // namespace

/// An engine's layers for an eye. What melonDS's renderer has taken down of the game's
/// registers and sprites is moved, not the game's own.
class StereoGl::Eye2D final : public melonDS::GLRenderer2D {
public:
    using melonDS::GLRenderer2D::GLRenderer2D;

    ~Eye2D() override {
        if (flat_sprites) {
            this->*Open(AtlasTag{}) = own_atlas;
            this->*Open(AtlasFbTag{}) = own_atlas_fb;
        }
        if (shares_layers) {
            // The game's own renderer's: it deletes them
            std::fill(std::begin(this->*Open(AllLayersTag{})),
                      std::end(this->*Open(AllLayersTag{})), 0u);
        }
    }

    /// After Init. The backgrounds melonDS prerenders from video memory and palettes, before
    /// they are scrolled, are the same for every renderer: the eye samples those of the game's own
    /// renderer (`flat`, the same engine), which draws each line after the eyes (DrawScanline), and
    /// draws, loads and keeps none of its own. Its prerendering draws into no framebuffer and its
    /// loads go to no texture: ds_gl leaves both out.
    void ShareLayers(melonDS::GLRenderer2D& flat) {
        GLuint(&layers)[22] = this->*Open(AllLayersTag{});
        GLuint(&fbs)[22] = this->*Open(AllLayerFbsTag{});
        GLuint& vram = this->*Open(LayersVramTag{});
        GLuint& palette = this->*Open(LayersPaletteTag{});
        glDeleteFramebuffers(22, fbs);
        glDeleteTextures(22, layers);
        glDeleteTextures(1, &vram);
        glDeleteTextures(1, &palette);
        const GLuint(&flat_layers)[22] = flat.*Open(AllLayersTag{});
        std::copy(std::begin(flat_layers), std::end(flat_layers), std::begin(layers));
        std::fill(std::begin(fbs), std::end(fbs), 0u);
        vram = 0;
        palette = 0;
        shares_layers = true;
    }

    /// After Init. Where the eye's sprites make the same list as the game's own renderer's
    /// (NdsDepth::SameSpriteList) and both prerender them on the same line, the eye samples that
    /// renderer's atlas and draws none (DrawScanline); elsewhere it prerenders its own, so its
    /// sprites' video memory and palettes stay its own.
    void ShareSprites(melonDS::GLRenderer2D& flat) {
        flat_sprites = &flat;
        own_atlas = this->*Open(AtlasTag{});
        own_atlas_fb = this->*Open(AtlasFbTag{});
    }

    /// Between frames.
    void Set(bool draw_, NdsDepth::Eye eye, const NdsDepth::LayerShifts& depth,
             Common::LayerDepth::EdgeMode edge_mode_, NdsDepth::DominantEye dominant_,
             u32 flat_captures_) {
        draw = draw_;
        flat_captures = flat_captures_;
        const NdsDepth::LayerShifts shifts_ = NdsDepth::EyeLayers(depth, eye, dominant_);
        if (shifts != shifts_ || edge_mode != edge_mode_ || dominant != dominant_) {
            shifts = shifts_;
            edge_mode = edge_mode_;
            dominant = dominant_;
            const NdsDepth::LayerShifts ends =
                NdsDepth::EdgeLayers(depth, eye, edge_mode, dominant);
            std::array<GLuint, 4> edge{};
            for (std::size_t i = 0; i < edge.size(); ++i) {
                edge[i] = static_cast<GLuint>(ends[i]);
            }
            SetEdge(this->*Open(CompositorTag{}), edge, shifts,
                    edge_mode == Common::LayerDepth::EdgeMode::Stretch);
            this->*Open(OamDirtyTag{}) = true;
        }
        // AzaharVR passthrough: See-Through Sky (nds_gl_edge.h NdsGlSky)
        const bool key = VideoCore::SeeThrough::CurrentMode() != VideoCore::SeeThrough::Mode::Off;
        if (key != sky_key) {
            sky_key = key;
            const GLuint program = this->*Open(CompositorTag{});
            glUseProgram(program);
            glUniform1i(glGetUniformLocation(program, "uSkyKey"), key ? 1 : 0);
        }
    }

    void DrawScanline(u32 line) override {
        if (!draw) {
            return;
        }
        if (!flat_sprites) {
            GLRenderer2D::DrawScanline(line);
            MoveBackgrounds(line);
            return;
        }
        // The game's own renderer draws this line after the eye: the atlas the eye samples is still
        // the one of the lines before, and the one it prerenders now is for the lines after.
        bool& dirty = this->*Open(SpritesDirtyTag{});
        const bool flat_dirty = flat_sprites->*Open(SpritesDirtyTag{});
        if (flat_dirty && !dirty && this->*Open(AtlasTag{}) != own_atlas) {
            dirty = true; // its sprites up to this line, before that atlas is drawn over
        }
        const bool prerenders = dirty;
        const bool shared =
            prerenders && flat_dirty &&
            NdsDepth::SameSpriteList(flat_sprites->*Open(OamTag{}), this->*Open(OamTag{}));
        if (prerenders) {
            this->*Open(AtlasFbTag{}) = shared ? 0u : own_atlas_fb;
        }
        GLRenderer2D::DrawScanline(line);
        MoveBackgrounds(line);
        if (prerenders) {
            this->*Open(AtlasTag{}) = shared ? flat_sprites->*Open(AtlasTag{}) : own_atlas;
        }
    }

    void DrawSprites(u32 line) override {
        if (!draw) {
            return;
        }
        bool& oam_dirty = this->*Open(OamDirtyTag{});
        oam_dirty |= GPU2D.DispCnt != this->*Open(SpriteDispCntTag{}); // the sprites' captures
        const bool taken = oam_dirty || (GPU.OAMDirty & (1u << GPU2D.Num)) != 0;
        GLRenderer2D::DrawSprites(line);
        if (taken) {
            MoveSprites();
        }
    }

    void VBlank() override {
        if (draw) {
            GLRenderer2D::VBlank();
        }
    }

private:
    /// 3D in BG0 scrolls by GPU3D's RenderXPos, and its depth is in its vertices.
    void MoveBackgrounds(u32 line) {
        auto& scanline = (this->*Open(ScanlinesTag{})).uScanline[line];
        const auto& layers = this->*Open(LayersTag{});
        for (int bg = (GPU2D.DispCnt & 8) != 0 ? 1 : 0; bg < 4; ++bg) {
            const u32 type = layers.uBGConfig[bg].Type;
            if (type >= 7 && !IsFlatCapture(flat_captures, type, layers.uBGConfig[bg].TileOffset)) {
                continue; // a capture whose stereo depth is already in it
            }
            const int shift = NdsDepth::BackgroundShift(GPU2D.BGCnt[bg], shifts);
            s32(&offset)[4] = scanline.BGOffset[bg];
            if (bg >= 2 && type >= 2) { // rotated and scaled, as the compositor has it
                const auto ref = NdsDepth::ShiftAffine({offset[0], offset[1]}, GPU2D.BGRotA[bg - 2],
                                                       GPU2D.BGRotC[bg - 2], shift);
                offset[0] = ref.x;
                offset[1] = ref.y;
            } else {
                offset[0] = NdsDepth::ShiftScroll(static_cast<u16>(offset[0]), shift);
            }
        }
    }

    void MoveSprites() {
        u16(&oam)[512] = this->*Open(OamTag{});
        int captures[16];
        GPU2D.GetCaptureInfo_OBJ(captures);
        for (int i = 0; i < 512; i += 4) {
            if (!ShowsCapture(&oam[i], captures)) {
                oam[i + 1] = NdsDepth::ShiftSprite(oam[i], oam[i + 1], oam[i + 2], shifts);
            }
        }
    }

    /// As GLRenderer2D::UpdateOAM finds out.
    bool ShowsCapture(const u16* sprite, const int* captures) const {
        if (((sprite[0] >> 10) & 3) != 3 || (GPU2D.DispCnt & (1 << 6)) != 0) {
            return false;
        }
        static constexpr int kHeights[16] = {8,  8,  16, 8, 16, 8,  32, 8,
                                             32, 16, 32, 8, 64, 32, 64, 8};
        const int height = kHeights[(sprite[0] >> 14) | ((sprite[1] & 0xC000) >> 12)];
        const bool wide = (GPU2D.DispCnt & (1 << 5)) != 0;
        const int tile = sprite[2] & 0x3FF;
        const int start = wide ? ((tile & 0x01F) << 4) + ((tile & 0x3E0) << 7)
                               : ((tile & 0x00F) << 4) + ((tile & 0x3F0) << 7);
        const int end = start + height * (wide ? 512 : 256);
        const int mask = GPU2D.Num != 0 ? 0x7 : 0xF;
        for (int block = start >> 14; block < (end + 0x3FFF) >> 14; ++block) {
            if (captures[block & mask] != -1) {
                return true;
            }
        }
        return false;
    }

    bool draw = false;
    bool shares_layers = false;
    const melonDS::GLRenderer2D* flat_sprites = nullptr; ///< ShareSprites
    GLuint own_atlas = 0;
    GLuint own_atlas_fb = 0;
    NdsDepth::LayerShifts shifts{};
    Common::LayerDepth::EdgeMode edge_mode = Common::LayerDepth::EdgeMode::Black;
    NdsDepth::DominantEye dominant = NdsDepth::DominantEye::Balanced;
    bool sky_key = false; ///< AzaharVR passthrough: the compositor's uSkyKey
    u32 flat_captures = 0;
};

/// An engine's layers for the game's own picture. Its lines are drawn as melonDS draws them; what
/// is put together at line 192 can be left out (NdsDepth::DrawsFlat).
class StereoGl::Flat2D final : public melonDS::GLRenderer2D {
public:
    using melonDS::GLRenderer2D::GLRenderer2D;

    void VBlank() override {
        if (draw) {
            GLRenderer2D::VBlank();
            return;
        }
        // What VBlank leaves for the next frame, which starts its sprites and layers at line 0
        this->*Open(SpritesLineTag{}) = 0;
        this->*Open(LayersLineTag{}) = 0;
    }

    bool draw = true; ///< at line 192
};

/// The polygons, before the renderer among the bases, which reads them.
struct StereoGl::HasScene {
    HasScene(melonDS::GPU3D& game, NdsDepth::Eye eye)
        : scene{std::make_unique<NdsEye3D>(game, eye)} {}
    std::unique_ptr<NdsEye3D> scene;
};

class StereoGl::EyeRenderer final : private HasScene, public melonDS::GLRenderer {
public:
    EyeRenderer(melonDS::NDS& nds, NdsDepth::Eye eye_)
        : HasScene{nds.GPU.GPU3D, eye_}, melonDS::GLRenderer(nds, false), eye{eye_} {
        Rend2D_A = std::make_unique<Eye2D>(GPU.GPU2D_A, *this);
        Rend2D_B = std::make_unique<Eye2D>(GPU.GPU2D_B, *this);
        Rend3D = std::make_unique<SealedGl3D>(scene->Scene(), *this);
    }

    NdsEye3D& Scene() {
        return *scene;
    }

    /// Engine A's and engine B's of the game's own renderer (Eye2D::ShareLayers).
    void ShareLayers(melonDS::GLRenderer2D& flat_a, melonDS::GLRenderer2D& flat_b) {
        static_cast<Eye2D&>(*Rend2D_A).ShareLayers(flat_a);
        static_cast<Eye2D&>(*Rend2D_B).ShareLayers(flat_b);
    }

    /// Eye2D::ShareSprites.
    void ShareSprites(melonDS::GLRenderer2D& flat_a, melonDS::GLRenderer2D& flat_b) {
        static_cast<Eye2D&>(*Rend2D_A).ShareSprites(flat_a);
        static_cast<Eye2D&>(*Rend2D_B).ShareSprites(flat_b);
    }

    void Set(int engine, bool draw, const NdsDepth::LayerShifts& depth,
             Common::LayerDepth::EdgeMode edge_mode, NdsDepth::DominantEye dominant,
             u32 flat_captures) {
        static_cast<Eye2D&>(engine == 0 ? *Rend2D_A : *Rend2D_B)
            .Set(draw, eye, depth, edge_mode, dominant, flat_captures);
    }

    GLuint Output() {
        void* top = nullptr;
        void* bottom = nullptr;
        GetFramebuffers(&top, &bottom);
        return *static_cast<const GLuint*>(top);
    }

    /// The columns, of its own, that the 3D's clear plane is in (nds_gl_edge.h).
    void SetClearEdge(int begin, int end) {
        const auto& scene3d = static_cast<melonDS::GLRenderer3D&>(*Rend3D);
        for (const GLuint program :
             {scene3d.*Open(ClearPlaneTag{}), scene3d.*Open(ClearBitmapTag{})}) {
            glUseProgram(program);
            glUniform4ui(glGetUniformLocation(program, "uEdge"), static_cast<GLuint>(begin),
                         static_cast<GLuint>(end), 0, 0);
        }
    }

    /// The renderers' pictures are swapped together.
    void SetBackBuffer(int to) {
        BackBuffer = to;
    }

private:
    const NdsDepth::Eye eye;
};

void StereoGl::Unseen::All() {
    for (auto& bank : vram) {
        bank.fill(0); // what is mapped anew counts as changed
    }
    const auto none = [](auto& mapping) { mapping.fill(0x8000); };
    none(abg);
    none(aobj);
    none(bbg);
    none(bobj);
    none(abg_pal);
    none(bbg_pal);
    none(aobj_pal);
    none(bobj_pal);
    none(texture);
    none(tex_pal);
    oam = ~0u;
    palette = ~0u;
}

void StereoGl::Unseen::Note(const melonDS::GPU& gpu) {
    for (std::size_t bank = 0; bank < vram.size(); ++bank) {
        for (std::size_t i = 0; i < vram[bank].size(); ++i) {
            vram[bank][i] |= gpu.VRAMDirty[bank].Data[i];
        }
    }
    oam |= gpu.OAMDirty;
    palette |= gpu.PaletteDirty;
}

void StereoGl::Unseen::Swap(melonDS::GPU& gpu) {
    for (std::size_t bank = 0; bank < vram.size(); ++bank) {
        static_assert(sizeof(vram[0]) == sizeof(gpu.VRAMDirty[0].Data));
        std::swap_ranges(vram[bank].begin(), vram[bank].end(), gpu.VRAMDirty[bank].Data);
    }
    const auto swap = [](auto& mine, auto& tracking) {
        static_assert(sizeof(mine) == sizeof(tracking.Mapping));
        std::swap_ranges(mine.begin(), mine.end(), tracking.Mapping);
    };
    swap(abg, gpu.VRAMDirty_ABG);
    swap(aobj, gpu.VRAMDirty_AOBJ);
    swap(bbg, gpu.VRAMDirty_BBG);
    swap(bobj, gpu.VRAMDirty_BOBJ);
    swap(abg_pal, gpu.VRAMDirty_ABGExtPal);
    swap(bbg_pal, gpu.VRAMDirty_BBGExtPal);
    swap(aobj_pal, gpu.VRAMDirty_AOBJExtPal);
    swap(bobj_pal, gpu.VRAMDirty_BOBJExtPal);
    swap(texture, gpu.VRAMDirty_Texture);
    swap(tex_pal, gpu.VRAMDirty_TexPal);
    std::swap(oam, gpu.OAMDirty);
    std::swap(palette, gpu.PaletteDirty);
}

StereoGl::StereoGl(melonDS::NDS& nds) : melonDS::GLRenderer(nds, false) {
    Rend2D_A = std::make_unique<Flat2D>(GPU.GPU2D_A, *this);
    Rend2D_B = std::make_unique<Flat2D>(GPU.GPU2D_B, *this);
    Rend3D = std::make_unique<SealedGl3D>(GPU.GPU3D, *this);
    // A test switch, read again each time a DS game goes over 1x
    const auto skip = Common::FrameTestSwitches::Value("AZAHARFRAME_DS_FLAT_SKIP");
    keep_flat = skip && *skip == "0";
    // A test switch, read again each time a DS game goes over 1x
    const auto share = Common::FrameTestSwitches::Value("AZAHARFRAME_DS_SHARE_LAYERS");
    share_layers = !(share && *share == "0");
    if (!share_layers) {
        LOG_INFO(Core, "NdsCore: AZAHARFRAME_DS_SHARE_LAYERS=0: each eye prerenders its own "
                       "backgrounds");
    }
    if (keep_flat) {
        LOG_INFO(Core, "NdsCore: AZAHARFRAME_DS_FLAT_SKIP=0: the game's own picture is drawn whole "
                       "with Layer Depth too");
    }
}

StereoGl::~StereoGl() {
    DropEyes();
}

NdsEye3D& StereoGl::SceneOf(NdsDepth::Eye eye) {
    return Of(eye).renderer->Scene();
}

/// What an eye's renderer does after the game's did it: in its own state of OpenGL, with what of
/// the game's memory it has not seen. Everything is as before after it.
template <typename F>
void StereoGl::With(NdsDepth::Eye eye, F&& f) {
    EyeState& of = Of(eye);
    const InState state{eye};
    of.unseen.Swap(GPU);
    f(*of.renderer);
    of.unseen.Swap(GPU);
}

template <typename F>
void StereoGl::WithEyes(F&& f) {
    for (const NdsDepth::Eye eye : kEyes) {
        With(eye, f);
    }
}

void StereoGl::NoteUnseen() {
    for (EyeState& of : eyes) {
        of.unseen.Note(GPU);
    }
}

bool StereoGl::MakeEyes() {
    bool ok = true;
    for (const NdsDepth::Eye eye : kEyes) {
        EyeState& of = Of(eye);
        const InState state{eye};
        of.renderer = std::make_unique<EyeRenderer>(GPU.NDS, eye);
        DsGl::PatchShaders(&EndAtEdge);
        ok = of.renderer->Init();
        DsGl::PatchShaders(nullptr);
        if (!ok) {
            break;
        }
        if (share_layers) {
            of.renderer->ShareLayers(static_cast<melonDS::GLRenderer2D&>(*Rend2D_A),
                                     static_cast<melonDS::GLRenderer2D&>(*Rend2D_B));
            of.renderer->ShareSprites(static_cast<melonDS::GLRenderer2D&>(*Rend2D_A),
                                      static_cast<melonDS::GLRenderer2D&>(*Rend2D_B));
        }
        of.renderer->Reset();
        of.renderer->SetRenderSettings(settings);
        of.renderer->SetBackBuffer(BackBuffer);
        of.unseen.All();
        of.drawn.reset();
    }
    if (!ok) {
        DropEyes();
        return false;
    }
    for (const EyeState& of : eyes) {
        for (u32 bank = 0; bank < 4; ++bank) {
            CopyCaptures(*this, *of.renderer, bank, true);
            CopyCaptures(*this, *of.renderer, bank, false);
        }
    }
    // The coming frame's 3D and its first line's sprites were drawn ahead
    watch = {};
    begun = false;
    flat_captures = kAllFlatCaptures;
    StartScene();
    BeginFrame();
    WithEyes([](EyeRenderer& eye) { eye.DrawSprites(0); });
    return true;
}

void StereoGl::DropEyes() {
    if (!eyes[0].renderer && !eyes[1].renderer) {
        return;
    }
    for (const NdsDepth::Eye eye : kEyes) {
        const InState state{eye};
        Of(eye).renderer.reset();
    }
    DsGl::FreeState();
    shown_depth = {};
    ready = {};
    complete = {};
    flat_captures = 0;
    flat_whole = flat_shown = {true, true};
    next_skip = skip = ended_skip = unshown = false;
}

/// A bank of the captures of one renderer to another's.
void StereoGl::CopyCaptures(const melonDS::GLRenderer& from, melonDS::GLRenderer& to, u32 bank,
                            bool wide) {
    const InState state{NdsDepth::Eye::Right};
    glDisable(GL_SCISSOR_TEST);
    glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    const int size = (wide ? 256 : 128) * settings.ScaleFactor;
    for (u32 part = 0; part < (wide ? 1u : 4u); ++part) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, wide ? (from.*Open(Wide{}))[bank]
                                                    : (from.*Open(Small{}))[bank << 2 | part]);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,
                          wide ? (to.*Open(Wide{}))[bank] : (to.*Open(Small{}))[bank << 2 | part]);
        glBlitFramebuffer(0, 0, size, size, 0, 0, size, size, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool StereoGl::SetDepth(const NdsDepth::Depth& depth) {
    wanted = depth;
    if (!depth.on) {
        DropEyes();
        return true;
    }
    return HasEyes() || MakeEyes();
}

GLuint StereoGl::OwnPicture(int screen) {
    void* top = nullptr;
    void* bottom = nullptr;
    GetFramebuffers(&top, &bottom);
    const EyeState& left = Of(NdsDepth::Eye::Left);
    if (flat_shown[static_cast<std::size_t>(screen)] || !left.renderer) {
        return *static_cast<const GLuint*>(top);
    }
    return left.renderer->Output();
}

GLuint StereoGl::Picture(NdsDepth::Eye eye, int screen) const {
    const EyeState& of = eyes[static_cast<std::size_t>(eye)];
    return of.renderer && ready[static_cast<std::size_t>(screen)] ? of.renderer->Output() : 0;
}

void StereoGl::Reset() {
    GLRenderer::Reset();
    for (const NdsDepth::Eye eye : kEyes) {
        EyeState& of = Of(eye);
        if (of.renderer) {
            const InState state{eye};
            of.renderer->Reset();
        }
        of.unseen.All();
        of.drawn.reset();
    }
    if (!saving) {
        Forget();
    }
}

void StereoGl::Forget() {
    for (const EyeState& of : eyes) {
        if (of.renderer) {
            of.renderer->Scene().Cut();
        }
    }
    watch = {};
    shown_depth = {};
    begun = false;
    next_scene = scene = no_scene = false;
    lines = -1;
    complete = {};
    ready = {};
    flat_captures = 0;
    if (skip && HasEyes()) {
        draws = shown_draws; // the lines up to the next frame's start are drawn for them again
        SetEyes();
    }
    next_skip = skip = ended_skip = unshown = false;
    skip_unseen.in_row = 0;
}

void StereoGl::PostSavestate() {
    // After a load the coming frame's 3D is not drawn; after a save it is there still. A load, and
    // only that, has reset the texture tracking.
    saving = GPU.VRAMDirty_Texture.Mapping[0] != 0x8000;
    GLRenderer::PostSavestate(); // Reset
    for (const NdsDepth::Eye eye : kEyes) {
        if (Of(eye).renderer) {
            const InState state{eye};
            Of(eye).renderer->PostSavestate();
        }
    }
    saving = false;
}

void StereoGl::SetRenderSettings(melonDS::RendererSettings& to) {
    settings = to;
    GLRenderer::SetRenderSettings(to);
    for (const NdsDepth::Eye eye : kEyes) {
        EyeState& of = Of(eye);
        of.drawn.reset();
        if (of.renderer) {
            const InState state{eye};
            of.renderer->SetRenderSettings(to);
        }
    }
}

/// Line 215, for the frame that begins at 262.
void StereoGl::StartScene() {
    // Whether that frame is drawn without the eyes' pictures (SkipUnseen): only here, at line 215
    // itself (a renderer made or changed between frames draws the next frame's 3D ahead too), and
    // not in a game whose frames end without line 262, where a frame begins.
    const bool allowed = waiting && *waiting && GPU.VCount == 215 && !ends_early;
    next_skip = skip_unseen.Decide(allowed, (GPU.CaptureCnt & (1u << 31)) != 0,
                                   [this] { return (*waiting)(); });
    const bool needed = watch.SceneNeeded(GPU.ScreenSwap, wanted.screens);
    const int screen = watch.NextOnTop() ? 0 : 1;
    next_scene = false;
    const bool shows = NdsDepth::ShowsScene(GPU.GPU2D_A.DispCnt);
    const NdsEye3D* first = nullptr;
    for (const NdsDepth::Eye eye : kEyes) {
        EyeState& of = Of(eye);
        NdsEye3D& eye_scene = of.renderer->Scene();
        const auto last = std::exchange(of.drawn, std::nullopt);
        if (!shows) {
            eye_scene.NoScene(screen);
        } else if (needed) {
            const NdsDepth::SceneShift shift = eye_scene.Prepare(wanted, screen, first);
            first = &eye_scene;
            // Where the clear plane ends on the screen, in the scene, whose lines are scrolled
            const bool ends =
                wanted.edge_mode == Common::LayerDepth::EdgeMode::Black &&
                NdsDepth::EdgeLayers(wanted.layers, eye, wanted.edge_mode, wanted.dominant)[3] != 0;
            const int scroll = NdsDepth::ScrollOf(GPU.GPU3D.RenderXPos);
            const NdsDepth::SceneEnds at = eye_scene.Ends(scroll);
            const int moved = scroll + eye_scene.Offset();
            Drawn now{shift, eye_scene.Offset()};
            if (ends && at.begin > 0) {
                now.begin = std::max(0, at.begin + moved);
            }
            if (ends && at.end < NdsDepth::kWidth) {
                now.end = std::max(1, at.end + moved);
            }
            if (next_skip) {
                // Prepared, as the view follows the game's over frames; not drawn. Where the
                // game's scene is the one before, the eye's last still stands for it.
                if (last && *last == now && GPU.GPU3D.RenderFrameIdentical) {
                    of.drawn = last;
                }
                continue;
            }
            of.drawn = now;
            eye_scene.Scene().RenderFrameIdentical =
                last && *last == now && GPU.GPU3D.RenderFrameIdentical;
            With(eye, [&](EyeRenderer& renderer) {
                renderer.SetClearEdge(now.begin * settings.ScaleFactor,
                                      now.end * settings.ScaleFactor);
                renderer.Start3DRendering();
            });
            next_scene = true;
        }
    }
}

void StereoGl::Start3DRendering() {
    NoteUnseen();
    GLRenderer::Start3DRendering();
    if (HasEyes()) {
        StartScene();
    }
}

void StereoGl::BeginFrame() {
    if (!begun) {
        watch.BeginFrame(GPU.ScreenSwap);
        scene = std::exchange(next_scene, false);
        skip = std::exchange(next_skip, false);
        ended_shift = next_shift;
    }
    begun = true;
    for (EyeState& of : eyes) {
        of.scene_offset = scene ? of.renderer->Scene().Offset() : 0;
    }
    next_shift = wanted.layers[3];
    a_on_top = watch.a_on_top;
    lines = 0;
    no_scene = false;
    draws = shown_draws = shown_depth.Note(wanted, GPU, a_on_top, true);
    if (skip) {
        draws = {}; // nor anything else of the eyes' until the frame has ended (SwapBuffers)
    }
    SetEyes();
}

void StereoGl::SetEyes() {
    for (const NdsDepth::Eye eye : kEyes) {
        const InState state{eye};
        for (int engine = 0; engine < 2; ++engine) {
            Of(eye).renderer->Set(engine, draws[static_cast<std::size_t>(engine)], wanted.layers,
                                  wanted.edge_mode, wanted.dominant, flat_captures);
        }
    }
}

std::array<bool, 2> StereoGl::Whole() const {
    return NdsDepth::WholeScreens(lines == kLines, draws, no_scene, a_on_top);
}

void StereoGl::DrawSprites(u32 line) {
    NoteUnseen();
    GLRenderer::DrawSprites(line);
    if (!HasEyes()) {
        return;
    }
    if (line == 0) {
        // At line 262, before SwapBuffers: sprites are drawn a line ahead, so a frame starts here
        if (!begun) {
            complete = Whole();
            ended_skip = skip;
        }
        BeginFrame();
    }
    if (!skip) {
        WithEyes([line](EyeRenderer& eye) { eye.DrawSprites(line); });
    }
}

void StereoGl::DrawScanline(u32 line) {
    NoteUnseen();
    if (!HasEyes()) {
        GLRenderer::DrawScanline(line);
        return;
    }
    begun = false;
    // The eyes first: what they put together of the lines before samples the backgrounds the game's
    // own renderer prerendered for those (Eye2D::ShareLayers), before it prerenders this line's.
    // Left out, they take up the next frame's at its line 0 (melonDS's renderers draw nothing at
    // line 0 but what is of that line).
    if (!skip) {
        const Windows windows = ReadWindows(GPU);
        const u16 scroll = GPU.GPU3D.RenderXPos;
        for (const NdsDepth::Eye eye : kEyes) {
            WriteWindows(GPU, windows);
            GPU.GPU3D.RenderXPos = NdsDepth::ScrollScene(scroll, Of(eye).scene_offset);
            With(eye, [line](EyeRenderer& renderer) { renderer.DrawScanline(line); });
        }
        GPU.GPU3D.RenderXPos = scroll;
        WriteWindows(GPU, windows);
    }
    GLRenderer::DrawScanline(line);

    const bool bg0_on = (GPU.GPU2D_A.LayerEnable & 1) != 0;
    no_scene |= draws[0] && !scene && NdsDepth::LineShowsScene(GPU.GPU2D_A.DispCnt, bg0_on);
    if (GPU.ScreenSwap != a_on_top || lines < 0) {
        lines = -1;
    } else {
        ++lines;
    }
}

void StereoGl::VBlank() {
    NoteUnseen();
    // The frame's lines are all drawn: what shows the eyes' pictures is known (as at line 262)
    const NdsDepth::FlatDraws flat =
        NdsDepth::DrawsFlat(HasEyes(), GPU.CaptureEnable, keep_flat, a_on_top, Whole());
    auto& flat_a = static_cast<Flat2D&>(*Rend2D_A);
    auto& flat_b = static_cast<Flat2D&>(*Rend2D_B);
    flat_a.draw = flat.engines[0];
    flat_b.draw = flat.engines[1];
    if (flat.final_pass) {
        GLRenderer::VBlank();
    } else {
        // As GLRenderer::VBlank, without the screens' final pass (no capture: it would draw them)
        Rend2D_A->VBlank();
        Rend2D_B->VBlank();
        this->*Open(FinalLineTag{}) = 0;
        this->*Open(CaptureLineTag{}) = 0;
    }
    flat_a.draw = flat_b.draw = true;
    flat_whole = flat.screens;
    if (!HasEyes()) {
        return;
    }
    skip_unseen.NoteFrame(GPU.CaptureEnable);
    if (skip) {
        ++flat_counts.skipped;
    } else {
        ++flat_counts.eyes_frames;
        flat_counts.final_passes_left_out += flat.final_pass ? 0 : 1;
        flat_counts.engines_left_out += (flat.engines[0] ? 0 : 1) + (flat.engines[1] ? 0 : 1);
        WithEyes([](EyeRenderer& eye) { eye.VBlank(); });
    }
    if (GPU.CaptureEnable) {
        const u32 bank = (GPU.CaptureCnt >> 16) & 3;
        const u32 part = (GPU.CaptureCnt >> 18) & 3;
        const bool wide = ((GPU.CaptureCnt >> 20) & 3) != 0;
        const u32 dstmode = (GPU.CaptureCnt >> 29) & 3;
        const bool need_copy = !draws[0] || no_scene || lines < 0 ||
                               (NdsDepth::Captures3D(GPU.CaptureCnt) && !scene);
        if (need_copy) {
            // The eyes have no picture of this frame's engine A (or its off-screen 3D)
            for (const EyeState& of : eyes) {
                CopyCaptures(*this, *of.renderer, bank, wide);
            }
            if (wide) {
                MarkCaptureFlat(flat_captures, bank, true, 0, true);
            } else {
                for (u32 p = 0; p < 4; ++p) {
                    MarkCaptureFlat(flat_captures, bank, false, p, true);
                }
            }
        } else if (dstmode == 1) {
            const bool src_b_vram = (GPU.CaptureCnt & (1u << 25)) == 0;
            const u32 src_b_bank = (GPU.GPU2D_A.DispCnt >> 18) & 3;
            const bool src_b_cap = src_b_vram && (GPU.VRAMMap_LCDC & (1u << src_b_bank)) != 0 &&
                                   GPU.GetCaptureBlock_LCDC(src_b_bank << 17) != -1;
            const bool src_flat = !src_b_cap || IsFlatCapture(flat_captures, 8, src_b_bank);
            MarkCaptureFlat(flat_captures, bank, wide, part, src_flat);
        } else {
            MarkCaptureFlat(flat_captures, bank, wide, part, false);
        }
    }
}

void StereoGl::VBlankEnd() {
    GLRenderer::VBlankEnd();
    if (HasEyes() && !skip) {
        WithEyes([](EyeRenderer& eye) { eye.VBlankEnd(); });
    }
}

void StereoGl::AllocCapture(u32 bank, u32 start, u32 len) {
    GLRenderer::AllocCapture(bank, start, len);
    if (HasEyes()) {
        WithEyes([&](EyeRenderer& eye) { eye.AllocCapture(bank, start, len); });
    }
}

void StereoGl::SwapBuffers() {
    GLRenderer::SwapBuffers();
    for (std::size_t screen = 0; screen < 2; ++screen) {
        if (!flat_whole[screen] && !complete[screen]) {
            // A frame that ended at line 511 (VCOUNT set past 262 after line 192): no line 262, so
            // the eyes' pictures are not shown, and the left eye's stands for the own one. Such a
            // game gets its own picture whole from here on.
            if (flat_counts.missed++ == 0) {
                LOG_WARNING(Core, "NdsCore: a frame ended without line 262: the game's own picture "
                                  "is the left eye's there, and drawn whole from now on");
            }
            keep_flat = true;
        }
    }
    flat_shown = std::exchange(flat_whole, {true, true});
    ++flat_counts.frames;
    if (HasEyes()) {
        for (const EyeState& of : eyes) {
            of.renderer->SwapBuffers();
        }
        ready = std::exchange(complete, {});
        shown_shift = ended_shift;
    }
    unshown = std::exchange(ended_skip, false);
    if (HasEyes() && !begun) {
        // A frame that ended without line 262 (VCOUNT set past it): no frame begins, the next one
        // is drawn with this one's screens. None is left out from then on.
        ends_early = true;
        if (skip) {
            unshown = true;
            skip = false;
            draws = shown_draws;
            SetEyes();
        }
    }
}

} // namespace FrameCores
