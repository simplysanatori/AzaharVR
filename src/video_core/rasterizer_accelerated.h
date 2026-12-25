// Copyright 2023-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#pragma once

#include <array>
#include <set>
#include <string>
#include <vector>
#include "video_core/kiu_hud.h" // AzaharFrame kiuhud
#include "video_core/kiu_hud_fade.h" // AzaharFrame kiuhs3a
#include "video_core/rasterizer_interface.h"
#include "video_core/scope_mask.h" // AzaharVR
#include "video_core/shader/generator/pica_fs_config.h"
#include "video_core/shader/generator/shader_uniforms.h"
#include "common/logging/log.h"     // AzaharFrame hudmove
#include "video_core/vr_hud_spacing.h" // AzaharFrame hudmove

namespace Memory {
class MemorySystem;
}

namespace Pica {
class PicaCore;
}

namespace VideoCore {

class RasterizerAccelerated : public RasterizerInterface {
public:
    explicit RasterizerAccelerated(Memory::MemorySystem& memory, Pica::PicaCore& pica);
    virtual ~RasterizerAccelerated() = default;

    void AddTriangle(const Pica::OutputVertex& v0, const Pica::OutputVertex& v1,
                     const Pica::OutputVertex& v2) override;

#ifdef ENABLE_FREECAM
    void SetFreeCam(const std::array<f32, 16>& matrix, bool skip_2d) override;
#endif

protected:
    /// Sync vertex and framgent uniforms from PICA registers
    void SyncDrawUniforms();
    /// AzaharFrame hudmove: HUD Spacing's scales for this draw into the vertex uniforms
    /// (vr_hud_spacing.h ForDraw: none in the bottom screen's viewport).
    /// AzaharFrame kiu140: and the periphery factors; a bottom screen's draw shown while immersive
    /// mode is engaged gets none, nor the head's camera (vr_bottom_draw).
    void SyncHudSpacing();

    void SetVRData(const int32_t  &vrImmersiveMode, const float& immersiveModeFactor, int uoffset, const float& gamePosScaler, const float inv_view[16]) override;
    void SetVRFactorY(float factor_y) override; // AzaharFrame immersive
    void SetVRIpd(float ipd_m) override;         // AzaharFrame ipd
    /// AzaharFrame hudmove: HUD Spacing's scales for the next draws (VrFactor); one that is not
    /// usable is taken as 1 (vr_hud_spacing.h UsableScale). Each draw takes them into the vertex
    /// uniforms (SyncHudSpacing). Logged when the drawing starts or stops using them (emulation
    /// thread), not at each step of a change.
    void SetVRHudSpacing(float across, float up_down, bool far_plane) override {
        HudSpacing::Scales s{HudSpacing::UsableScale(across), HudSpacing::UsableScale(up_down),
                             far_plane};
        if (s.IsIdentity()) {
            s.far_plane = false;
        }
        if (s.IsIdentity() != hud_spacing.IsIdentity()) {
            LOG_INFO(Render,
                     "immersive: HUD Spacing {} (2D scales {:.2f} across, {:.2f} up and down{})",
                     s.IsIdentity() ? "off" : "drawing", s.across, s.up_down,
                     s.far_plane ? ", and on the far plane" : "");
        }
        hud_spacing = s;
    }

protected:
    /// Structure that the hardware rendered vertices are composed of
    struct HardwareVertex {
        HardwareVertex() = default;
        HardwareVertex(const Pica::OutputVertex& v, bool flip_quaternion);

        Common::Vec4f position;
        Common::Vec4f color;
        Common::Vec2f tex_coord0;
        Common::Vec2f tex_coord1;
        Common::Vec2f tex_coord2;
        float tex_coord0_w;
        Common::Vec4f normquat;
        Common::Vec3f view;
    };

    struct VertexArrayInfo {
        u32 vs_input_index_min;
        u32 vs_input_index_max;
        u32 vs_input_size;

        bool Invalid() const {
            return vs_input_index_min == 0 && vs_input_index_max == 0 && vs_input_size == 0;
        }
    };

    /// Retrieve the range and the size of the input vertex
    VertexArrayInfo AnalyzeVertexArray(bool is_indexed, u32 stride_alignment = 1);

protected:
    Memory::MemorySystem& memory;
    Pica::PicaCore& pica;
    Pica::RegsInternal& regs;
    std::vector<HardwareVertex> vertex_batch;
    Pica::Shader::UserConfig user_config{};
    Pica::Shader::Generator::VSUniformData vs_data{};
    Pica::Shader::Generator::FSUniformData fs_data{};
    bool vs_data_dirty = true;
    bool fs_data_dirty = true;

    // VR data injected into PICA vertex shader uniforms for immersive modes.
    u32 vr_uoffset = 0;
    u32 vr_immersive_mode = 0;
    float vr_game_pos_scaler = 0.f;
    float vr_factor = 1.0f;       ///< AzaharFrame kiu140: the factor set (SetVRData), across
    float vr_factor_y = 1.0f;     ///< and up and down (SetVRFactorY)
    bool vr_wide_told = false;    ///< AzaharVR: WideCameraWhole logged for this factor
    bool vr_bottom_draw = false;  ///< this draw is the bottom screen's, kept as the game draws it
    float vr_ipd = 0.065f;        ///< AzaharFrame ipd: the headset's IPD (SetVRIpd)
    float vr_ipd_logged = 0.0f;   ///< the separation last logged (0: none yet)
    HudSpacing::Scales hud_spacing{}; ///< AzaharFrame hudmove: the scales set (SetVRHudSpacing)
    float vr_inv_view[16] = {};
    /// AzaharFrame oot: the uniforms uploaded last are the game's world camera, patched
    /// (each draw with them is noted: vr_immersive.h OnWorldDraw), and its projection (trace).
    bool vr_world_uniforms = false;
    bool vr_screen_texture = false; ///< AzaharVR: these uniforms had a texture over the screen
    std::array<u64, 16> vr_screen_textures{}; ///< those logged
    u32 vr_screen_textures_next = 0;
    int vr_world_view_index = -1; ///< AzaharVR: the patched camera's register (kiu_sky.h)
    float vr_world_tan_half_y = 0.0f;
    float vr_world_aspect = 0.0f;
    bool vr_world_far_valid = false; ///< AzaharFrame stereo: vr_world_far_ndc read
    float vr_world_far_ndc = 0.0f;   ///< AzaharFrame stereo: FarAcrossFromRows
    float vr_world_near_k = 0.0f;    ///< AzaharFrame dbl: NearTermFromRows (NaN: not read)
    float vr_world_across = 0.0f;    ///< AzaharFrame dbl: its horizontal scale
    float vr_world_p00 = 0.0f;       ///< AzaharFrame natural: the projection's scale across
    float vr_world_eye[3][4]{};      ///< AzaharFrame natural: the eye's camera before the patch
    /// AzaharFrame kiu2d: the clip-space turn (ClipCorrection) of the last patched world draw
    /// into each colour buffer (each eye's); the CPU-shaded draws into a buffer get its turn.
    struct SoftClip {
        float h[4][4]{};
        float z_scale = 0.0f, z_constant = 0.0f; ///< AzaharFrame kiuhs3: the projection's third row
        u32 buffer = 0;
        u32 serial = 0;
        u32 age = 0; ///< AzaharFrame kiuhs3: the pictures begun since (SetVRData)
        bool valid = false;
    };
    std::array<SoftClip, 4> vr_soft_clip{};
    u32 vr_soft_clip_serial = 0;

    struct HeuristicResult {
        int32_t view_matrixregister = -1;
        int32_t eye_indicator_register = -1;
        int32_t eye_indicator_reg_index = -1;
        bool search_started = false; ///< the register search below began with this rasterizer
    } vr_heuristic;

public:
    bool WideCameraWhole(); ///< AzaharVR: kiu_view_tap.h WideDrawnWhole
    void ApplyVRDataToPicaVSUniforms(Pica::Shader::Generator::VSPicaUniformData& vs_uniforms);
    /// AzaharVR: a texture laid over the game's screen covers all that is drawn past it
    /// (kiu_screen_texture.h); `projection`: its first register, the camera as the game set it.
    /// Whether there was one.
    bool SpreadScreenTextures(Pica::Shader::Generator::VSPicaUniformData& vs_uniforms,
                              int projection);
    /// Logs a draw with such a texture, once a texture and vertex count.
    void NoteScreenTexture();
    /// AzaharFrame kiu2d: turns the CPU-shaded vertices about to be drawn (vertex_batch) with
    /// mode 3's world (vr_soft_clip), when g_soft_draw_turn is on and they go to the buffer the
    /// world went to. The backends call it before drawing them.
    void TurnSoftwareVertices();
    /// AzaharFrame kiuhs3a: what TurnSoftwareVertices found of it for HUD Opacity.
    KiuHudFade::Piece hud_piece;
    /// AzaharFrame kiuhud: the hub's veil or heart bag (hud_flat holds it) to the page's frame.
    void MoveCard(const VideoCore::KiuHud::Place& place);
    /// AzaharFrame kiuhs3: the hub's 2D, placed (vertex_batch), fixed in the room (kiu_hud.h InRoom).
    void PutInRoom();
    /// AzaharFrame kiuhs3: the direction marks' draw at the edges of its frame; false: another draw.
    bool MoveMarks(const VideoCore::KiuHud::Place& place);
    /// AzaharFrame kiu131: whether this draw is the reticle Reticle Size scales (kiu_view_tap.h):
    /// such a draw is not accelerated, so its vertices can be scaled on the CPU.
    bool ReticleDraw() const;
    /// AzaharVR: whether this draw may be Super Mario 3D Land's binoculars (scope_mask.h): such a
    /// draw is not accelerated, so its vertices are known.
    bool ScopeMaskDraw() const;
    /// AzaharFrame kiu140: whether this draw may be a piece of Kid Icarus: Uprising's HUD, moved
    /// into the view on the CPU (kiu_hud.h).
    KiuHud::As HudDraw(bool tip = true) const;
    /// AzaharFrame kiutip: where a draw of words went (KiuHud::g_words_trace).
    void TraceWords(VideoCore::KiuHud::As as, const char* done) const;
    /// AzaharFrame kiuhud: the census (kiu_view_tap.h g_hud_census) wants this draw on the CPU.
    bool HudCensusDraw() const;
    void HudCensus(const char* done);
    /// AzaharFrame kiu140: whether this draw is one of Kid Icarus: Uprising's known cloud sheets,
    /// given a soft rim on the CPU (kiu_sheets.h), and the world's turn for it is known.
    bool SheetDraw() const;
    void AddSheetRim();

private:
    /// AzaharVR: the binoculars' factors, for them and the 2D drawn on them (SyncHudSpacing), and
    /// the picture they are in (0: none).
    ScopeMask::Factors scope_factors{};
    PAddr scope_target = 0;
    std::set<std::string> hud_census_seen; ///< AzaharFrame kiuhud
    std::vector<KiuHud::Vertex> hud_flat; ///< AzaharFrame kiuhud: kept, not made a draw
    u32 hud_census_key = 0;
};

} // namespace VideoCore
