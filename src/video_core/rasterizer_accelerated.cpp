// Copyright 2023-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iterator>
#include "common/alignment.h"
#include "common/settings.h"
#include "common/math_util.h"
#include "core/memory.h"
#include "video_core/pica/pica_core.h"
#include "video_core/gpu_pass_stats.h" // AzaharFrame gpumerge
#include "video_core/rasterizer_accelerated.h"
#include "video_core/vr_auto_shape.h" // AzaharFrame fixes7
#include "video_core/kiu_hud.h" // AzaharFrame kiu140
#include "video_core/kiu_screen_texture.h" // AzaharVR
#include "video_core/kiu_sheets.h" // AzaharFrame kiu140
#include "video_core/kiu_view_tap.h" // AzaharFrame kiu2d
#include "video_core/vr_immersive.h" // AzaharFrame depth
#include "video_core/vr_content_repeat.h" // AzaharFrame bfikit
#include "video_core/vr_view_matrix.h" // AzaharFrame

#include <set>
#include <fmt/format.h>
#include "common/logging/log.h" // AzaharFrame depth

namespace VideoCore {

DiskResourceLoadCallback RasterizerInterface::switch_disk_resources_callback{};

using Pica::f24;

static Common::Vec4f ColorRGBA8(const u32 color) {
    const auto rgba =
        Common::Vec4u{color >> 0 & 0xFF, color >> 8 & 0xFF, color >> 16 & 0xFF, color >> 24 & 0xFF};
    return rgba / 255.0f;
}

static Common::Vec3f LightColor(const Pica::LightingRegs::LightColor& color) {
    return Common::Vec3u{color.r, color.g, color.b} / 255.0f;
}

constexpr float VR_IPD  = 0.065f; // AzaharFrame ipd: only until the headset's is known (SetVRIpd)

RasterizerAccelerated::HardwareVertex::HardwareVertex(const Pica::OutputVertex& v,
                                                      bool flip_quaternion) {
    position[0] = v.pos.x.ToFloat32();
    position[1] = v.pos.y.ToFloat32();
    position[2] = v.pos.z.ToFloat32();
    position[3] = v.pos.w.ToFloat32();
    color[0] = v.color.x.ToFloat32();
    color[1] = v.color.y.ToFloat32();
    color[2] = v.color.z.ToFloat32();
    color[3] = v.color.w.ToFloat32();
    tex_coord0[0] = v.tc0.x.ToFloat32();
    tex_coord0[1] = v.tc0.y.ToFloat32();
    tex_coord1[0] = v.tc1.x.ToFloat32();
    tex_coord1[1] = v.tc1.y.ToFloat32();
    tex_coord2[0] = v.tc2.x.ToFloat32();
    tex_coord2[1] = v.tc2.y.ToFloat32();
    tex_coord0_w = v.tc0_w.ToFloat32();
    normquat[0] = v.quat.x.ToFloat32();
    normquat[1] = v.quat.y.ToFloat32();
    normquat[2] = v.quat.z.ToFloat32();
    normquat[3] = v.quat.w.ToFloat32();
    view[0] = v.view.x.ToFloat32();
    view[1] = v.view.y.ToFloat32();
    view[2] = v.view.z.ToFloat32();

    if (flip_quaternion) {
        normquat = -normquat;
    }
}

RasterizerAccelerated::RasterizerAccelerated(Memory::MemorySystem& memory_, Pica::PicaCore& pica_)
    : memory{memory_}, pica{pica_}, regs{pica.regs.internal} {}

/**
 * This is a helper function to resolve an issue when interpolating opposite quaternions. See below
 * for a detailed description of this issue (yuriks):
 *
 * For any rotation, there are two quaternions Q, and -Q, that represent the same rotation. If you
 * interpolate two quaternions that are opposite, instead of going from one rotation to another
 * using the shortest path, you'll go around the longest path. You can test if two quaternions are
 * opposite by checking if Dot(Q1, Q2) < 0. In that case, you can flip either of them, therefore
 * making Dot(Q1, -Q2) positive.
 *
 * This solution corrects this issue per-vertex before passing the quaternions to OpenGL. This is
 * correct for most cases but can still rotate around the long way sometimes. An implementation
 * which did `lerp(lerp(Q1, Q2), Q3)` (with proper weighting), applying the dot product check
 * between each step would work for those cases at the cost of being more complex to implement.
 *
 * Fortunately however, the 3DS hardware happens to also use this exact same logic to work around
 * these issues, making this basic implementation actually more accurate to the hardware.
 */
static bool AreQuaternionsOpposite(Common::Vec4<f24> qa, Common::Vec4<f24> qb) {
    Common::Vec4f a{qa.x.ToFloat32(), qa.y.ToFloat32(), qa.z.ToFloat32(), qa.w.ToFloat32()};
    Common::Vec4f b{qb.x.ToFloat32(), qb.y.ToFloat32(), qb.z.ToFloat32(), qb.w.ToFloat32()};

    return (Common::Dot(a, b) < 0.f);
}

void RasterizerAccelerated::AddTriangle(const Pica::OutputVertex& v0, const Pica::OutputVertex& v1,
                                        const Pica::OutputVertex& v2) {
    vertex_batch.emplace_back(v0, false);
    vertex_batch.emplace_back(v1, AreQuaternionsOpposite(v0.quat, v1.quat));
    vertex_batch.emplace_back(v2, AreQuaternionsOpposite(v0.quat, v2.quat));
}

RasterizerAccelerated::VertexArrayInfo RasterizerAccelerated::AnalyzeVertexArray(
    bool is_indexed, u32 stride_alignment) [[hot]] {
    const auto& vertex_attributes = regs.pipeline.vertex_attributes;

    u32 vertex_min;
    u32 vertex_max;
    if (is_indexed) {
        const auto& index_info = regs.pipeline.index_array;
        const PAddr address = vertex_attributes.GetPhysicalBaseAddress() + index_info.offset;
        const u8* index_address_8 = memory.GetPhysicalPointer(address);
        if (index_address_8 == nullptr) {
            // Mario & Luigi: Superstar Saga sets an invalid base address
            // for the vertex attributes. Return early if that is the case.
            return {0, 0, 0};
        }
        const u16* index_address_16 = reinterpret_cast<const u16*>(index_address_8);
        const bool index_u16 = index_info.format != 0;

        vertex_min = 0xFFFF;
        vertex_max = 0;
        const u32 count = regs.pipeline.num_vertices;
        const u32 index_size = index_u16 ? 2 : 1;
        const u32 size = count * index_size;
        const VideoCore::GpuPasses::ReadbackTally::Scope why{"indices"}; // AzaharFrame gpumerge
        FlushRegion(address, size);

        if (index_u16) {
            const auto res = Common::FindMinMax({index_address_16, static_cast<size_t>(count)});
            vertex_min = static_cast<u32>(res.first);
            vertex_max = static_cast<u32>(res.second);
        } else {
            const auto res = Common::FindMinMax({index_address_8, static_cast<size_t>(count)});
            vertex_min = static_cast<u32>(res.first);
            vertex_max = static_cast<u32>(res.second);
        }
    } else {
        vertex_min = regs.pipeline.vertex_offset;
        vertex_max = regs.pipeline.vertex_offset + regs.pipeline.num_vertices - 1;
    }

    const u32 vertex_num = vertex_max - vertex_min + 1;
    u32 vs_input_size = 0;
    for (const auto& loader : vertex_attributes.attribute_loaders) {
        if (loader.component_count != 0) {
            const u32 aligned_stride =
                Common::AlignUp(static_cast<u32>(loader.byte_count), stride_alignment);
            vs_input_size += Common::AlignUp(aligned_stride * vertex_num, 4);
        }
    }

    return {vertex_min, vertex_max, vs_input_size};
}

#ifdef ENABLE_FREECAM
void RasterizerAccelerated::SetFreeCam(const std::array<f32, 16>& matrix, bool skip_2d) {
    static_assert(sizeof(vs_data.freecam_matrix) == sizeof(matrix));
    std::memcpy(vs_data.freecam_matrix.data(), matrix.data(), sizeof(matrix));
    vs_data.freecam_skip_2d = skip_2d ? 1u : 0u;
    vs_data_dirty = true;
}
#endif

bool RasterizerAccelerated::WideCameraWhole() {
    namespace VI = VideoCore::Immersive;
    const u32 reg = VI::g_drawn_angle.reg.load(std::memory_order_relaxed);
    const auto& f = pica.vs_setup.uniforms.f;
    if (vr_factor_y <= VI::kSceneFactor || reg < 4 || reg + 2 >= f.size() ||
        !VI::g_wide_draws_whole.load(std::memory_order_relaxed)) {
        vr_wide_told = false;
        return false;
    }
    if (f24::FromRaw(regs.rasterizer.viewport_size_x).ToFloat32() * 2.0f != 240.0f ||
        f24::FromRaw(regs.rasterizer.viewport_size_y).ToFloat32() * 2.0f != 400.0f) {
        return false;
    }
    float rows[4][4], m[3][3];
    for (u32 i = 0; i < 4; ++i) {
        for (u32 j = 0; j < 4; ++j) {
            rows[i][j] = f[reg - 4 + i][j].ToFloat32();
            if (i < 3 && j < 3) {
                m[i][j] = f[reg + i][j].ToFloat32();
            }
        }
    }
    VI::Projection drawn;
    const bool whole = VI::LooksLikeWorldView(m) && VI::ProjectionFromRows(rows, drawn) &&
                       VI::WideDrawnWhole(drawn.tan_half_y,
                                          VI::g_drawn_angle.want.load(std::memory_order_relaxed),
                                          vr_factor_y);
    if (whole && !std::exchange(vr_wide_told, true)) {
        LOG_INFO(Render, "kiu: the battle's camera drawn at 1x, the picture's factors still {:.2f} x "
                         "{:.2f}",
                 vr_factor, vr_factor_y);
    }
    return whole;
}

void RasterizerAccelerated::SyncHudSpacing() {
    // The viewport's size registers hold half the width and height (f24).
    const float width = f24::FromRaw(regs.rasterizer.viewport_size_x).ToFloat32() * 2.0f;
    const float height = f24::FromRaw(regs.rasterizer.viewport_size_y).ToFloat32() * 2.0f;
    // AzaharFrame kiu140: text being drawn into a texture of its own (the subtitles' 512 x 128: wide,
    // where the screens and what is made from them are tall) is as the game draws it: drawn
    // smaller, the old words stayed round the new ones.
    const bool text = VideoCore::Immersive::g_text_as_drawn.load(std::memory_order_relaxed) &&
                      VideoCore::KiuHud::IsTextTarget(width, height);
    const bool of_bottom = HudSpacing::g_bottom_pictures.Draw( // AzaharVR
        regs.framebuffer.framebuffer.GetColorBufferPhysicalAddress(), width, height);
    const HudSpacing::Scales s = text || of_bottom
                                     ? HudSpacing::Scales{}
                                     : HudSpacing::ForDraw(hud_spacing, width, height);
    const float far_plane = s.far_plane ? 1.0f : 0.0f;
    if (vs_data.vr_hud_across != s.across || vs_data.vr_hud_up_down != s.up_down ||
        vs_data.vr_hud_far_plane != far_plane) {
        vs_data.vr_hud_across = s.across;
        vs_data.vr_hud_up_down = s.up_down;
        vs_data.vr_hud_far_plane = far_plane;
        vs_data_dirty = true;
    }
    // AzaharFrame kiu140: the bottom screen on view in immersive mode keeps its own size.
    const bool bottom =
        VideoCore::Immersive::g_bottom_as_drawn.load(std::memory_order_relaxed) && of_bottom;
    if (bottom != vr_bottom_draw) {
        vr_bottom_draw = bottom;
        if (vr_immersive_mode > 1) {
            pica.vs_setup.uniforms_dirty = true; // the camera in them is patched or not
        }
    }
    const bool as_drawn = bottom || text;
    // AzaharVR: the binoculars and the 2D on them; the next world draw or another picture ends it.
    if (scope_target != 0 &&
        (regs.framebuffer.output_merger.depth_test_enable != 0 ||
         regs.framebuffer.framebuffer.GetColorBufferPhysicalAddress() != scope_target)) {
        scope_target = 0;
    }
    const ScopeMask::Factors all = scope_target != 0
                                       ? scope_factors
                                       : ScopeMask::Factors{.up = vr_factor_y, .across = vr_factor};
    const bool whole = as_drawn || WideCameraWhole(); // AzaharVR
    const float factor = whole ? 1.0f : all.across;
    const float factor_y = whole ? 1.0f : all.up;
    const float zoom =
        (as_drawn || regs.framebuffer.IsShadowRendering())
            ? 1.0f
            : static_cast<float>(std::clamp(Settings::values.vr_camera_zoom.GetValue(), 100u, 160u)) /
                  100.0f;
    if (vs_data.vr_immersive_mode_factor != factor ||
        vs_data.vr_immersive_mode_factor_y != factor_y || vs_data.vr_camera_zoom != zoom) {
        vs_data.vr_immersive_mode_factor = factor;
        vs_data.vr_immersive_mode_factor_y = factor_y;
        vs_data.vr_camera_zoom = zoom;
        vs_data_dirty = true;
    }
}

void RasterizerAccelerated::SyncDrawUniforms() {
    auto& dirty = pica.dirty_regs;

    SyncHudSpacing(); // AzaharFrame hudmove

    // The register that contains the flip bit also contains the framebuffer dimentions
    // that we don't depend on. So avoid the dirty table and check manually
    const bool is_flipped = regs.framebuffer.framebuffer.IsFlipped();
    const bool prev_flipped = std::exchange(vs_data.flip_viewport, is_flipped);
    vs_data_dirty |= is_flipped != prev_flipped;

    // Sync clip plane uniforms
    if (dirty.CheckClipping()) {
        const auto raw_clip_coef = regs.rasterizer.GetClipCoef();
        vs_data.enable_clip1 = regs.rasterizer.clip_enable != 0;
        vs_data.clip_coef = {raw_clip_coef.x.ToFloat32(), raw_clip_coef.y.ToFloat32(),
                             raw_clip_coef.z.ToFloat32(), raw_clip_coef.w.ToFloat32()};
        vs_data_dirty = true;
    }

    // Sync depth testing uniforms
    if (dirty.CheckDepth()) {
        fs_data.depth_scale = f24::FromRaw(regs.rasterizer.viewport_depth_range).ToFloat32();
        fs_data.depth_offset = f24::FromRaw(regs.rasterizer.viewport_depth_near_plane).ToFloat32();
        fs_data_dirty = true;
    }

    // Sync alpha testing and blending uniforms
    if (dirty.CheckBlend()) {
        fs_data.alphatest_ref = regs.framebuffer.output_merger.alpha_test.ref;
        fs_data.blend_color = ColorRGBA8(regs.framebuffer.output_merger.blend_const.raw);
        fs_data_dirty = true;
    }

    // Sync texture unit uniforms
    if (dirty.CheckTexUnits()) {
        const auto pica_textures = regs.texturing.GetTextures();
        for (u32 tex_index = 0; tex_index < 3; tex_index++) {
            const auto& config = pica_textures[tex_index].config;
            fs_data.tex_lod_bias[tex_index] = config.lod.bias / 256.0f;
            fs_data.tex_border_color[tex_index] = ColorRGBA8(config.border_color.raw);
        }
        fs_data_dirty = true;
    }

    // Sync texenv uniforms
    if (dirty.CheckTexEnv()) {
        const auto tev_stages = regs.texturing.GetTevStages();
        for (std::size_t index = 0; index < tev_stages.size(); ++index) {
            fs_data.const_color[index] = ColorRGBA8(tev_stages[index].const_color);
        }
        fs_data.tev_combiner_buffer_color =
            ColorRGBA8(regs.texturing.tev_combiner_buffer_color.raw);
        fs_data_dirty = true;
    }

    // Sync global lighting uniforms
    if (dirty.CheckLightingAmbient()) {
        fs_data.lighting_global_ambient = LightColor(regs.lighting.global_ambient);
        fs_data_dirty = true;
    }

    // Sync light uniforms
    for (u32 light_index = 0; light_index < 8; light_index++) {
        if (!dirty.CheckLight(light_index)) {
            continue;
        }

        const auto& light = regs.lighting.light[light_index];
        fs_data.light_src[light_index].specular_0 = LightColor(light.specular_0);
        fs_data.light_src[light_index].specular_1 = LightColor(light.specular_1);
        fs_data.light_src[light_index].diffuse = LightColor(light.diffuse);
        fs_data.light_src[light_index].ambient = LightColor(light.ambient);
        fs_data.light_src[light_index].position = {
            Pica::f16::FromRaw(light.x).ToFloat32(),
            Pica::f16::FromRaw(light.y).ToFloat32(),
            Pica::f16::FromRaw(light.z).ToFloat32(),
        };
        fs_data.light_src[light_index].spot_direction = {
            light.spot_x / 2047.0f, light.spot_y / 2047.0f, light.spot_z / 2047.0f};
        fs_data.light_src[light_index].dist_atten_bias =
            Pica::f20::FromRaw(light.dist_atten_bias).ToFloat32();
        fs_data.light_src[light_index].dist_atten_scale =
            Pica::f20::FromRaw(light.dist_atten_scale).ToFloat32();
        fs_data_dirty = true;
    }

    // Sync fog uniforms
    if (dirty.CheckFogColor()) {
        fs_data.fog_color = {
            regs.texturing.fog_color.r.Value() / 255.0f,
            regs.texturing.fog_color.g.Value() / 255.0f,
            regs.texturing.fog_color.b.Value() / 255.0f,
        };
        fs_data_dirty = true;
    }

    // Sync proctex uniforms
    if (dirty.CheckProctex()) {
        fs_data.proctex_noise_f = {
            Pica::f16::FromRaw(regs.texturing.proctex_noise_frequency.u).ToFloat32(),
            Pica::f16::FromRaw(regs.texturing.proctex_noise_frequency.v).ToFloat32(),
        };
        fs_data.proctex_noise_a = {
            regs.texturing.proctex_noise_u.amplitude / 4095.0f,
            regs.texturing.proctex_noise_v.amplitude / 4095.0f,
        };
        fs_data.proctex_noise_p = {
            Pica::f16::FromRaw(regs.texturing.proctex_noise_u.phase).ToFloat32(),
            Pica::f16::FromRaw(regs.texturing.proctex_noise_v.phase).ToFloat32(),
        };
        fs_data.proctex_bias = Pica::f16::FromRaw(regs.texturing.proctex.bias_low |
                                                  (regs.texturing.proctex_lut.bias_high << 8))
                                   .ToFloat32();
        fs_data_dirty = true;
    }

    // Sync shadow uniforms
    if (dirty.CheckShadow()) {
        const auto& shadow = regs.framebuffer.shadow;
        fs_data.shadow_bias_constant = Pica::f16::FromRaw(shadow.constant).ToFloat32();
        fs_data.shadow_bias_linear = Pica::f16::FromRaw(shadow.linear).ToFloat32();
        fs_data.shadow_texture_bias = regs.texturing.shadow.bias << 1;
        fs_data_dirty = true;
    }

    // We have synched all uniforms, reset dirty state.
    pica.dirty_regs.Reset();
}

void RasterizerAccelerated::SetVRData(const int32_t &vrImmersiveMode, const float& immersiveModeFactor, int uoffset, const float& gamePosScaler, const float inv_view[16])
{
    vr_factor = immersiveModeFactor; // AzaharFrame kiu140: each draw takes it (SyncHudSpacing)

    // AzaharFrame: the view matrix register is patched while the PICA uniforms are uploaded,
    // so upload them again with the new pose (and once more after leaving a view mode).
    if (vrImmersiveMode > 1 || vr_immersive_mode > 1) {
        pica.vs_setup.uniforms_dirty = true;
    }

    vr_uoffset = uoffset;
    // AzaharFrame kiu2d: a new game frame (or a new mode) forgets the last frame's turns, so a
    // frame whose sprites come with no world (a pause, a menu) does not take an old one.
    for (auto& c : vr_soft_clip) {
        c.valid = false;
        ++c.age;
    }
    vr_immersive_mode = vrImmersiveMode;
    vr_game_pos_scaler = gamePosScaler;
    std::memcpy(vr_inv_view, inv_view, sizeof(float) * 16);
}

// AzaharFrame ipd: the headset's IPD for mode 3's eye separation (the eye scale x it; natural:
// 3D Depth x the leaning), from the XR thread's measurement (frame_xr/ipd_smoother.h); VR_IPD
// until it is known.
void RasterizerAccelerated::SetVRIpd(float ipd_m) {
    vr_ipd = VideoCore::Immersive::UsableIpd(ipd_m, VR_IPD);
    if (vr_immersive_mode == 3 && std::abs(vr_ipd - vr_ipd_logged) > 0.0005f) {
        vr_ipd_logged = vr_ipd;
        LOG_INFO(Render, "immersive mode 3: game eyes {:+.5f} / {:+.5f} (eye scale {:.4f} x "
                         "IPD {:.1f} mm / 2)",
                 VideoCore::Immersive::GameEyeOffset(vr_game_pos_scaler, vr_ipd, true),
                 VideoCore::Immersive::GameEyeOffset(vr_game_pos_scaler, vr_ipd, false),
                 vr_game_pos_scaler, vr_ipd * 1000.0f);
    }
}

// AzaharFrame immersive: see shader_uniforms.h.
void RasterizerAccelerated::SetVRFactorY(float factor_y) {
    vr_factor_y = factor_y; // AzaharFrame kiu140: each draw takes it (SyncHudSpacing)
}

bool RasterizerAccelerated::ReticleDraw() const {
    const auto& t0 = regs.texturing.texture0;
    if (regs.texturing.main_config.texture0_enable != 0 &&
        VideoCore::Immersive::IsMarker(t0.GetPhysicalAddress()) &&
        (t0.width != 256 || t0.height != 256 ||
         regs.texturing.texture0_format != Pica::TexturingRegs::TextureFormat::ETC1A4)) {
        return false; // AzaharVR Markers: not the markers' atlas
    }
    return regs.texturing.main_config.texture0_enable != 0 &&
           VideoCore::Immersive::DrawScale(regs.texturing.texture0.GetPhysicalAddress()) !=
               1.0f; // AzaharFrame kiumark: and the markers
}

namespace {
/// AzaharFrame kiuhud: AZAHARFRAME_KIU_HUD_COST (kiu_view_tap.h).
struct HudCost {
    explicit HudCost(std::atomic<u64>& count)
        : on{VideoCore::Immersive::g_hud_cost.load(std::memory_order_relaxed)} {
        if (on) {
            count.fetch_add(1, std::memory_order_relaxed);
            from = std::chrono::steady_clock::now();
        }
    }
    ~HudCost() {
        if (on) {
            VideoCore::Immersive::g_hud_cost_ns.fetch_add(
                static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                     std::chrono::steady_clock::now() - from)
                                     .count()),
                std::memory_order_relaxed);
        }
    }
    bool on;
    std::chrono::steady_clock::time_point from;
};
} // namespace

VideoCore::KiuHud::As RasterizerAccelerated::HudDraw(bool tip) const {
    using VideoCore::KiuHud::As;
    const HudCost cost{VideoCore::Immersive::g_hud_cost_asked};
    if (!VideoCore::KiuHud::g_live.on.load(std::memory_order_relaxed) || vr_immersive_mode < 2 ||
        regs.pipeline.use_gs != Pica::PipelineRegs::UseGS::No) {
        return As::Not;
    }
    using F = Pica::FramebufferRegs::BlendFactor;
    const auto& om = regs.framebuffer.output_merger;
    VideoCore::KiuHud::Draw d;
    d.top_viewport = f24::FromRaw(regs.rasterizer.viewport_size_x).ToFloat32() * 2.0f == 240.0f &&
                     f24::FromRaw(regs.rasterizer.viewport_size_y).ToFloat32() * 2.0f == 400.0f;
    if (!d.top_viewport) {
        return As::Not;
    }
    d.depth_test = om.depth_test_enable != 0;
    // The HUD's own two blends (over, and its bars masked by the picture's alpha); added light isn't.
    const F from = om.alpha_blending.factor_source_rgb, to = om.alpha_blending.factor_dest_rgb;
    d.blended = om.alphablend_enable != 0 &&
                ((from == F::SourceAlpha && to == F::OneMinusSourceAlpha) ||
                 (from == F::DestAlpha && to == F::OneMinusDestAlpha));
    d.textured = regs.texturing.main_config.texture0_enable != 0;
    d.texture = regs.texturing.texture0.GetPhysicalAddress();
    d.vertices = regs.pipeline.num_vertices;
    d.width = regs.texturing.texture0.width;
    d.height = regs.texturing.texture0.height;
    d.format = static_cast<u32>(regs.texturing.texture0_format.Value());
    // The reticle is the hand's, not the HUD's.
    const u32 reticle = VideoCore::Immersive::g_reticle_texture.load(std::memory_order_relaxed);
    // AzaharFrame kiu1s: a battle whose 2D batch is known: its draws are told exactly.
    const auto batch = VideoCore::KiuHud::g_batch.Get();
    const bool in = batch.quads != 0 && regs.pipeline.index_array.format.Value() != 0 &&
                    VideoCore::KiuHud::InBatch(
                        batch, regs.pipeline.vertex_attributes.GetPhysicalBaseAddress(),
                        regs.pipeline.index_array.offset, d.vertices);
    if (VideoCore::KiuHud::g_live.cards.load(std::memory_order_relaxed) &&
        VideoCore::KiuHud::MayBeCard(d)) {
        return As::Card;
    }
    // AzaharFrame kiutip: Midstage Loading's tip.
    if (VideoCore::KiuHud::g_live.words.load(std::memory_order_relaxed)) {
        const auto& moment = VideoCore::KiuHud::g_moment;
        if (tip && moment.loading.load(std::memory_order_relaxed) &&
            VideoCore::KiuHud::MayBeTip(d)) {
            return As::Tip;
        }
    }
    return VideoCore::KiuHud::Decide(d, in, batch.quads != 0,
                                     VideoCore::KiuHud::g_live.page.load(std::memory_order_relaxed),
                                     reticle != 0 && d.textured && d.texture == reticle);
}

void RasterizerAccelerated::TraceWords(VideoCore::KiuHud::As as, const char* done) const {
    namespace H = VideoCore::KiuHud;
    const auto& t = regs.texturing;
    const bool words = as == H::As::Tip || as == H::As::Subtitle ||
                       (t.texture0.width == 512 && t.texture0.height == 128) ||
                       (t.texture0.width == 128 && t.texture0.height == 32);
    if (!words || t.main_config.texture0_enable == 0) {
        return;
    }
    H::WordsTrace::Seen seen{done, regs.framebuffer.framebuffer.GetColorBufferPhysicalAddress(),
                             1e9f, -1e9f, 0.0f, 0.0f};
    for (std::size_t i = 0; i < hud_flat.size(); ++i) {
        const H::Vertex& v = hud_flat[i];
        // A flat vertex left where it was is not scaled; a placed one has its picture's factor in it.
        const float up = v.x / v.w / (std::abs(v.w - 1.0f) < 1e-4f ? 1.0f : vr_factor_y);
        const float across = v.y / v.w / (std::abs(v.w - 1.0f) < 1e-4f ? 1.0f : vr_factor);
        seen.low = std::min(seen.low, up);
        seen.high = std::max(seen.high, up);
        seen.across = std::max(seen.across, std::abs(across));
        seen.alpha = std::max(seen.alpha, vertex_batch[i].color.w);
    }
    H::g_words_trace.Add(seen);
}

bool RasterizerAccelerated::ScopeMaskDraw() const {
    if (!ScopeMask::g_game.load(std::memory_order_relaxed) ||
        (vr_factor <= 1.0f && vr_factor_y <= 1.0f)) {
        return false;
    }
    const auto& om = regs.framebuffer.output_merger;
    const auto& tex = regs.texturing;
    return regs.pipeline.num_vertices <= ScopeMask::kVertices && om.depth_test_enable == 0 &&
           om.alphablend_enable != 0 && regs.pipeline.use_gs == Pica::PipelineRegs::UseGS::No &&
           tex.main_config.texture0_enable != 0 && tex.texture0.width == ScopeMask::kTexture &&
           tex.texture0.height == ScopeMask::kTexture &&
           tex.texture0_format == Pica::TexturingRegs::TextureFormat::A4 &&
           f24::FromRaw(regs.rasterizer.viewport_size_x).ToFloat32() * 2.0f == 240.0f &&
           f24::FromRaw(regs.rasterizer.viewport_size_y).ToFloat32() * 2.0f == 400.0f;
}

bool RasterizerAccelerated::HudCensusDraw() const {
    return VideoCore::Immersive::g_hud_census.load(std::memory_order_relaxed) != 0 &&
           regs.pipeline.use_gs == Pica::PipelineRegs::UseGS::No &&
           regs.pipeline.num_vertices <=
               (regs.framebuffer.output_merger.depth_test_enable != 0 ? 96u : 1024u) &&
           f24::FromRaw(regs.rasterizer.viewport_size_x).ToFloat32() * 2.0f == 240.0f &&
           f24::FromRaw(regs.rasterizer.viewport_size_y).ToFloat32() * 2.0f == 400.0f;
}

void RasterizerAccelerated::HudCensus(const char* done) {
    const u32 key = VideoCore::Immersive::g_hud_census.load(std::memory_order_relaxed) * 0x10000u +
                    VideoCore::Immersive::g_hud_census_state.load(std::memory_order_relaxed);
    if (key != hud_census_key) {
        hud_census_key = key;
        hud_census_seen.clear();
    }
    if (hud_census_seen.size() > 1500 || vertex_batch.empty()) {
        return;
    }
    const auto& om = regs.framebuffer.output_merger;
    const auto batch = VideoCore::KiuHud::g_batch.Get();
    const u32 base = regs.pipeline.vertex_attributes.GetPhysicalBaseAddress();
    const u32 index = regs.pipeline.index_array.offset;
    int quad = -1;
    if (batch.quads != 0 && base == batch.vertex_base && index >= batch.index_offset) {
        quad = static_cast<int>((index - batch.index_offset) / 12);
    }
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, u0 = 1e9f, u1 = -1e9f, v0 = 1e9f,
          v1 = -1e9f;
    bool flat = true;
    for (const auto& v : vertex_batch) {
        flat = flat && std::abs(v.position.w - 1.0f) < 1e-4f;
        x0 = std::min(x0, v.position.x);
        x1 = std::max(x1, v.position.x);
        y0 = std::min(y0, v.position.y);
        y1 = std::max(y1, v.position.y);
        u0 = std::min(u0, v.tex_coord0.x);
        u1 = std::max(u1, v.tex_coord0.x);
        v0 = std::min(v0, v.tex_coord0.y);
        v1 = std::max(v1, v.tex_coord0.y);
    }
    const auto& c = vertex_batch[0].color;
    const auto& sc = regs.rasterizer.scissor_test;
    const bool tex = regs.texturing.main_config.texture0_enable != 0;
    std::string line = fmt::format(
        "tex {:08X} {}x{} f{} blend {} {}>{} verts {} base {:08X} idx {:X} stride {} attrs {:X} quad {} {} up {:.1f}..{:.1f} "
        "across {:.1f}..{:.1f} uv {:.2f}..{:.2f},{:.2f}..{:.2f} rgba {:.1f},{:.1f},{:.1f},{:.1f} "
        "scissor {} {},{}..{},{} depth {} to {:08X}: {}",
        tex ? regs.texturing.texture0.GetPhysicalAddress() : 0u,
        tex ? regs.texturing.texture0.width.Value() : 0u,
        tex ? regs.texturing.texture0.height.Value() : 0u,
        static_cast<u32>(regs.texturing.texture0_format.Value()), om.alphablend_enable.Value(),
        static_cast<u32>(om.alpha_blending.factor_source_rgb.Value()),
        static_cast<u32>(om.alpha_blending.factor_dest_rgb.Value()), vertex_batch.size(), base,
        index, static_cast<u32>(regs.pipeline.vertex_attributes.attribute_loaders[0].byte_count),
        regs.pipeline.vertex_attributes.max_attribute_index.Value() + 1,
        quad, flat ? "flat" : "deep", x0, x1, y0, y1, u0, u1, v0, v1, c.x, c.y, c.z, c.w,
        static_cast<u32>(sc.mode.Value()), sc.x1.Value(), sc.y1.Value(), sc.x2.Value(),
        sc.y2.Value(), om.depth_test_enable.Value(),
        regs.framebuffer.framebuffer.GetColorBufferPhysicalAddress(), done);
    // One line a kind: the same texture, blend, size, first quad, and place to a third of the frame.
    const std::string kind = fmt::format(
        "{:08X} {} {} {} {} {} {} {} {} {} {} {} {}", tex ? regs.texturing.texture0.GetPhysicalAddress() : 0u,
        static_cast<u32>(om.alpha_blending.factor_dest_rgb.Value()), vertex_batch.size(), base, quad,
        flat, static_cast<int>(std::floor((x0 + x1) * 0.75f)), static_cast<int>(std::floor((y0 + y1) * 0.75f)),
        static_cast<int>(u0 * 8.0f), static_cast<int>(v0 * 8.0f), om.depth_test_enable.Value(),
        static_cast<int>(c.x * 2.0f + c.y * 4.0f + c.z * 8.0f), done);
    const bool all = (key >> 16) >= 100; // AZAHARFRAME_KIU_HUD_CENSUS=100 and up: the deep ones too
    if ((flat || om.depth_test_enable == 0 || all) && (flat || all || vertex_batch.size() <= 96) &&
        hud_census_seen.insert(kind).second) {
        LOG_INFO(Render, "kiu census {:X}: {}", key, line);
        // A draw through a camera: its place in the frame, and the camera's rows and the first
        // bone's, as the game set them.
        const int r = Settings::values.vr_si_mode_register_offset.GetValue();
        if (!flat && r >= 4 && r + 5 < 96) {
            float n0 = 1e9f, n1 = -1e9f, m0 = 1e9f, m1 = -1e9f, w0 = 1e9f, w1 = -1e9f;
            for (const auto& v : vertex_batch) {
                w0 = std::min(w0, v.position.w);
                w1 = std::max(w1, v.position.w);
                n0 = std::min(n0, v.position.x / v.position.w);
                n1 = std::max(n1, v.position.x / v.position.w);
                m0 = std::min(m0, v.position.y / v.position.w);
                m1 = std::max(m1, v.position.y / v.position.w);
            }
            std::string rows;
            for (const int at : {r - 4, r - 3, r, r + 1, r + 2, r + 3, r + 4, r + 5, 25, 26, 27}) {
                const auto& f = pica.vs_setup.uniforms.f[at];
                rows += fmt::format(" c{} {:.3f},{:.3f},{:.3f},{:.3f}", at, f.x.ToFloat32(),
                                    f.y.ToFloat32(), f.z.ToFloat32(), f.w.ToFloat32());
            }
            LOG_INFO(Render, "kiu census {:X}: tex {:08X} verts {} ndc up {:.2f}..{:.2f} across "
                     "{:.2f}..{:.2f} w {:.1f}..{:.1f}:{}", key,
                     tex ? regs.texturing.texture0.GetPhysicalAddress() : 0u, vertex_batch.size(),
                     n0, n1, m0, m1, w0, w1, rows);
        }
    }
}

bool RasterizerAccelerated::SheetDraw() const {
    if (VideoCore::KiuSheets::g_mode.load(std::memory_order_relaxed) ==
            VideoCore::KiuSheets::Mode::Off ||
        regs.pipeline.use_gs != Pica::PipelineRegs::UseGS::No) {
        return false;
    }
    using F = Pica::FramebufferRegs::BlendFactor;
    const auto& om = regs.framebuffer.output_merger;
    const auto& va = regs.pipeline.vertex_attributes;
    const auto& loader = va.attribute_loaders[0];
    const auto& index = regs.pipeline.index_array;
    VideoCore::KiuSheets::Draw d;
    d.indices = regs.pipeline.num_vertices;
    d.stride = loader.byte_count;
    d.depth_test = om.depth_test_enable != 0;
    d.added = om.alphablend_enable != 0 && om.alpha_blending.factor_source_rgb == F::SourceAlpha &&
              om.alpha_blending.factor_dest_rgb == F::One;
    d.textured = regs.texturing.main_config.texture0_enable != 0;
    d.indexed_u8 = index.format == 0;
    d.top_viewport = f24::FromRaw(regs.rasterizer.viewport_size_x).ToFloat32() * 2.0f == 240.0f &&
                     f24::FromRaw(regs.rasterizer.viewport_size_y).ToFloat32() * 2.0f == 400.0f;
    const VideoCore::KiuSheets::Sheet* const sheet = VideoCore::KiuSheets::MayBeSheet(d);
    if (!sheet) {
        return false;
    }
    // Without the turn its vertices would stay where the game's camera puts them: the GPU's then.
    if (!VideoCore::Immersive::g_soft_draw_turn.load(std::memory_order_relaxed)) {
        return false;
    }
    const u32 buffer = regs.framebuffer.framebuffer.GetColorBufferPhysicalAddress();
    if (std::none_of(vr_soft_clip.begin(), vr_soft_clip.end(),
                     [&](const SoftClip& c) { return c.valid && c.buffer == buffer; })) {
        return false;
    }
    const PAddr base = va.GetPhysicalBaseAddress();
    const auto bytes = [&](PAddr at, u32 size) -> const u8* {
        const u8* const first = memory.GetPhysicalPointer(at);
        return first && memory.GetPhysicalPointer(at + size - 1) == first + size - 1 ? first : nullptr;
    };
    return VideoCore::KiuSheets::IsSheet(
        *sheet, bytes(base + loader.data_offset, sheet->vertices * sheet->stride),
        bytes(base + index.offset, sheet->indices));
}

void RasterizerAccelerated::AddSheetRim() {
    std::vector<VideoCore::KiuSheets::Vertex> in(vertex_batch.size());
    for (std::size_t i = 0; i < in.size(); ++i) {
        const HardwareVertex& v = vertex_batch[i];
        in[i].pos = {v.position.x, v.position.y, v.position.z, v.position.w};
        in[i].color = {v.color.x, v.color.y, v.color.z, v.color.w};
        in[i].more = {v.tex_coord0.x, v.tex_coord0.y, v.tex_coord1.x, v.tex_coord1.y,
                      v.tex_coord2.x, v.tex_coord2.y, v.tex_coord0_w, v.view.x,
                      v.view.y,       v.view.z};
    }
    const VideoCore::KiuSheets::Sky sky = VideoCore::KiuSheets::g_sky.Get();
    const auto rim =
        sky.on ? VideoCore::KiuSheets::SkyStrips(in, sky)
               : VideoCore::KiuSheets::Rim(
                     in, VideoCore::KiuSheets::g_out.load(std::memory_order_relaxed));
    vertex_batch.reserve(vertex_batch.size() + rim.size());
    for (const VideoCore::KiuSheets::Added& a : rim) {
        HardwareVertex v = vertex_batch[a.from];
        const auto& p = a.v.pos;
        const auto& c = a.v.color;
        const auto& m = a.v.more;
        v.position = {p[0], p[1], p[2], p[3]};
        v.color = {c[0], c[1], c[2], c[3]};
        v.tex_coord0 = {m[0], m[1]};
        v.tex_coord1 = {m[2], m[3]};
        v.tex_coord2 = {m[4], m[5]};
        v.tex_coord0_w = m[6];
        v.view = {m[7], m[8], m[9]};
        vertex_batch.push_back(v);
    }
}

void RasterizerAccelerated::MoveCard(const VideoCore::KiuHud::Place& place) {
    namespace H = VideoCore::KiuHud;
    std::vector<H::Vertex>& flat = hud_flat;
    if (H::IsVeil(flat.data(), flat.size())) {
        const auto veil = H::SoftVeil(flat.data(), flat.size());
        HardwareVertex dark = vertex_batch[0];
        for (const auto& v : vertex_batch) {
            if (v.color.w > dark.color.w) {
                dark = v;
            }
        }
        vertex_batch.assign(veil.size(), dark);
        flat.resize(veil.size());
        for (std::size_t i = 0; i < veil.size(); ++i) {
            flat[i] = veil[i].v;
            vertex_batch[i].color.w *= veil[i].alpha;
        }
    }
    // The end of the depth range its own test calls nearest (clip z over w is -1 to 0).
    using C = Pica::FramebufferRegs::CompareFunc;
    const auto func = regs.framebuffer.output_merger.depth_test_func.Value();
    const bool greater = func == C::GreaterThan || func == C::GreaterThanOrEqual;
    const bool rises = f24::FromRaw(regs.rasterizer.viewport_depth_range).ToFloat32() > 0.0f;
    H::MoveCard(flat.data(), flat.size(), place, vr_factor, vr_factor_y,
                greater == rises ? 0.0f : -1.0f);
    for (std::size_t i = 0; i < flat.size(); ++i) {
        vertex_batch[i].position = {flat[i].x, flat[i].y, flat[i].z, flat[i].w};
    }
}

void RasterizerAccelerated::PutInRoom() {
    // The last turn of this buffer's world, or the picture before's if this one's is not known yet;
    // none: with the head, as it was placed.
    const u32 buffer = regs.framebuffer.framebuffer.GetColorBufferPhysicalAddress();
    const SoftClip* clip = nullptr;
    for (const auto& c : vr_soft_clip) {
        if (c.buffer == buffer && c.age <= 2 && c.z_constant != 0.0f &&
            (!clip || c.serial > clip->serial)) {
            clip = &c;
        }
    }
    if (!clip) {
        return;
    }
    for (auto& v : vertex_batch) {
        // Placed (w 2) or a card's (w its distance); a page's dim, left as the game's (w 1), covers
        // the whole view and stays with it.
        if (v.position.w == 1.0f) {
            continue;
        }
        const KiuHud::Vertex r =
            KiuHud::InRoom({v.position.x, v.position.y, v.position.z, v.position.w}, clip->h,
                           clip->z_scale, clip->z_constant);
        v.position = {r.x, r.y, r.z, r.w};
    }
}

bool RasterizerAccelerated::MoveMarks(const VideoCore::KiuHud::Place& place) {
    namespace H = VideoCore::KiuHud;
    H::Draw d;
    d.vertices = static_cast<u32>(vertex_batch.size());
    d.width = regs.texturing.texture0.width;
    d.height = regs.texturing.texture0.height;
    d.format = static_cast<u32>(regs.texturing.texture0_format.Value());
    if (!H::MayBeMarks(d) ||
        !std::all_of(vertex_batch.begin(), vertex_batch.end(), [](const HardwareVertex& v) {
            return H::IsMarkColor(v.color.x, v.color.y, v.color.z);
        })) {
        return false;
    }
    std::array<H::MarkVertex, 8 * 6> marks;
    for (std::size_t i = 0; i < vertex_batch.size(); ++i) {
        const HardwareVertex& v = vertex_batch[i];
        marks[i] = {{v.position.x, v.position.y, v.position.z, v.position.w},
                    v.tex_coord0.x,
                    v.tex_coord0.y};
    }
    if (!H::MoveMarks(marks.data(), vertex_batch.size(), place, vr_factor, vr_factor_y)) {
        return false;
    }
    for (std::size_t i = 0; i < vertex_batch.size(); ++i) {
        HardwareVertex& v = vertex_batch[i];
        v.position = {marks[i].v.x, marks[i].v.y, marks[i].v.z, marks[i].v.w};
        v.tex_coord0 = {marks[i].s, marks[i].t};
    }
    return true;
}

void RasterizerAccelerated::TurnSoftwareVertices() {
    hud_piece = {}; // AzaharFrame kiuhs3a
    // AzaharFrame kiu140: a cloud sheet's soft rim; the turn below takes it with the sheet.
    if (!vertex_batch.empty() &&
        VideoCore::KiuSheets::g_mode.load(std::memory_order_relaxed) ==
            VideoCore::KiuSheets::Mode::Rim &&
        SheetDraw()) {
        AddSheetRim();
    }
    // AzaharFrame kiu140: a piece of the HUD, moved into the view (kiu_hud.h); never with the world.
    using VideoCore::KiuHud::As;
    const bool census = VideoCore::Immersive::g_hud_census.load(std::memory_order_relaxed) != 0;
    As as = vertex_batch.size() >= 3 ? HudDraw() : As::Not;
    bool tip = false; // AzaharFrame kiutip
    if (as != As::Not) {
        const HudCost cost{VideoCore::Immersive::g_hud_cost_moved};
        namespace H = VideoCore::KiuHud;
        hud_flat.resize(vertex_batch.size());
        std::vector<H::Vertex>& flat = hud_flat;
        for (std::size_t i = 0; i < flat.size(); ++i) {
            const auto& q = vertex_batch[i].position;
            flat[i] = {q.x, q.y, q.z, q.w};
        }
        const H::Place place = H::g_live.Get();
        if (as == As::Tip) { // AzaharFrame kiutip: the tip, or what the draw is without it
            tip = H::MoveTip(flat.data(), flat.size(), place, vr_factor, vr_factor_y);
            as = tip ? as : HudDraw(false);
        }
        if (VideoCore::Immersive::g_draw_log.load(std::memory_order_relaxed)) { // test aid
            std::string at;
            for (std::size_t k = 0; k < std::min<std::size_t>(flat.size(), 18); ++k) {
                at += fmt::format(" {:.3f},{:.3f},{:.3f},{:.3f}", flat[k].x, flat[k].y, flat[k].z,
                                  flat[k].w);
            }
            LOG_INFO(Render, "kiu hud: texture {:08X} {}:{}",
                     regs.texturing.texture0.GetPhysicalAddress(),
                     as == As::Subtitle ? "the subtitles"
                     : as == As::Piece  ? "a piece (exact)"
                                        : "a piece",
                     at);
        }
        const auto put = [&] {
            for (std::size_t i = 0; i < flat.size(); ++i) {
                vertex_batch[i].position = {flat[i].x, flat[i].y, flat[i].z, flat[i].w};
            }
        };
        const char* done = nullptr;
        bool placed = false; // vertex_batch itself is as it is to be
        if (as == As::Card) {
            if (H::IsCard(flat.data(), flat.size())) {
                MoveCard(place);
                placed = true;
                done = "card";
            }
        } else if (tip) {
            done = "tip";
        } else if (as == As::Not) {
            // Another plain quad of the loading's: as the game draws it.
        } else if (as == As::Page || place.page) {
            // A page (whatever the draw was taken for a VBlank ago): every quad to its frame.
            done = H::MovePage(flat.data(), flat.size(), place, vr_factor, vr_factor_y) != 0
                       ? "page"
                       : nullptr;
        } else if (as == As::Subtitle &&
                   H::MoveSubtitle(flat.data(), flat.size(), place, vr_factor, vr_factor_y)) {
            done = "subtitle";
        } else if ((as == As::Piece || as == As::Guess) && MoveMarks(place)) { // AzaharFrame kiuhs3
            placed = true;
            done = "marks";
        } else if (H::Movable(flat.data(), flat.size())) {
            if (as == As::Piece) { // AzaharFrame kiu1s: the whole draw is one piece
                const H::Group group =
                    H::MovePiece(flat.data(), flat.size(), place, vr_factor, vr_factor_y);
                hud_piece = KiuHudFade::PieceFor( // AzaharFrame kiuhs3a
                    KiuHudFade::g_opacity.load(std::memory_order_relaxed), place, group,
                    flat.data(), flat.size(), vr_factor, vr_factor_y);
                done = "piece, exact";
            } else if (as == As::WithScore) {
                H::MoveAs(flat.data(), flat.size(), place, vr_factor, vr_factor_y, H::Group::Score);
                done = "with the score";
            } else {
                const std::size_t step = flat.size() % 6 == 0 ? 6 : 3; // quads
                for (std::size_t i = 0; i + step <= flat.size(); i += step) {
                    H::Move(flat.data() + i, step, place, vr_factor, vr_factor_y);
                }
                done = "guess, by quad";
            }
        }
        if (census) {
            HudCensus(done ? done : "the 2D's, left (the whole frame, or not flat)");
        }
        if (H::g_words_trace.on.load(std::memory_order_relaxed) && !placed) {
            TraceWords(as, done ? done : "left");
        }
        if (done) {
            if (!placed) {
                put();
            }
            if (place.room) { // AzaharFrame kiuhs3
                PutInRoom();
            }
            return;
        }
        if (as == As::Piece) { // the battle UI's own over the whole frame (a fade): not the world's
            return;
        }
    } else if (census && HudCensusDraw()) {
        HudCensus("not hud");
    }
    // AzaharVR: Super Mario 3D Land's binoculars cover the whole picture.
    if (ScopeMaskDraw()) {
        const auto fit = ScopeMask::Fit(
            vertex_batch.size(), [this](std::size_t i) { return vertex_batch[i].position; },
            {.up = vr_factor_y, .across = vr_factor});
        if (fit) {
            scope_factors = *fit;
            scope_target = regs.framebuffer.framebuffer.GetColorBufferPhysicalAddress();
            // The game's black lets a twentieth of the scenery through, which shows in a headset
            // as the picture's edges. Its fade in and out stays.
            for (auto& v : vertex_batch) {
                v.color.w = v.color.w >= ScopeMask::kNearlyBlack ? 1.0f : v.color.w;
            }
        }
    }
    // AzaharFrame kiu131: Reticle Size: the reticle's draw about its middle on the screen.
    // AzaharFrame kiumark: a markers' draw holds several (6 vertices each): each about its own.
    if (!vertex_batch.empty() && ReticleDraw()) {
        const u32 tex = regs.texturing.texture0.GetPhysicalAddress();
        const bool marker = VideoCore::Immersive::IsMarker(tex);
        const float k = VideoCore::Immersive::DrawScale(tex);
        const std::size_t group =
            marker && vertex_batch.size() % 6 == 0 ? 6 : vertex_batch.size();
        for (std::size_t first = 0; first < vertex_batch.size(); first += group) {
            const auto begin = vertex_batch.begin() + first;
            const auto end_it = begin + group;
            float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, w_sum = 0.0f;
            int n = 0;
            for (auto it = begin; it != end_it; ++it) {
                if (it->position.w > 0.0f) {
                    x0 = std::min(x0, it->position.x / it->position.w);
                    x1 = std::max(x1, it->position.x / it->position.w);
                    y0 = std::min(y0, it->position.y / it->position.w);
                    y1 = std::max(y1, it->position.y / it->position.w);
                    w_sum += it->position.w;
                    ++n;
                }
            }
            if (n == 0) {
                continue;
            }
            float cx = 0.5f * (x0 + x1), cy = 0.5f * (y0 + y1);
            float k_draw = k;
            if (marker) {
                const float drop =
                    VideoCore::Immersive::g_marker_drop.load(std::memory_order_relaxed);
                switch (VideoCore::Immersive::g_marker_anchor.load(std::memory_order_relaxed)) {
                case 1: cx = x0 - drop * (x1 - x0); break;
                case 2: cx = x1 + drop * (x1 - x0); break;
                case 3: cy = y0 - drop * (y1 - y0); break;
                case 4: cy = y1 + drop * (y1 - y0); break;
                default: break;
                }
                const float far = VideoCore::Immersive::g_marker_far.load(std::memory_order_relaxed);
                if (far > 0.0f) {
                    k_draw *= std::clamp(far / (w_sum / static_cast<float>(n)), 0.25f, 1.0f);
                }
            }
            for (auto it = begin; it != end_it; ++it) {
                auto& v = *it;
                v.position.x = (cx + (v.position.x / v.position.w - cx) * k_draw) * v.position.w;
                v.position.y = (cy + (v.position.y / v.position.w - cy) * k_draw) * v.position.w;
            }
        }
    }
    if (vertex_batch.empty() ||
        !VideoCore::Immersive::g_soft_draw_turn.load(std::memory_order_relaxed)) {
        return;
    }
    // AzaharVR: a pass over the whole picture stays over it (kiu_view_tap.h).
    if (std::all_of(vertex_batch.begin(), vertex_batch.end(), [](const HardwareVertex& v) {
            return VideoCore::Immersive::IsWholePassCorner(v.position.x, v.position.y,
                                                           v.position.w);
        })) {
        const bool stays =
            VideoCore::Immersive::g_whole_pass_stays.load(std::memory_order_relaxed);
        if (VideoCore::Immersive::g_draw_log.load(std::memory_order_relaxed)) {
            LOG_INFO(Render, "kiu draw: a pass over the whole picture on the CPU, {}",
                     stays ? "not turned" : "turned");
        }
        if (stays) {
            return;
        }
    }
    const u32 buffer = regs.framebuffer.framebuffer.GetColorBufferPhysicalAddress();
    const SoftClip* clip = nullptr;
    for (const auto& c : vr_soft_clip) {
        if (c.valid && c.buffer == buffer) {
            clip = &c;
        }
    }
    if (!clip) {
        return;
    }
    for (auto& v : vertex_batch) {
        float pos[4] = {v.position.x, v.position.y, v.position.z, v.position.w};
        VideoCore::Immersive::ApplyClipCorrection(clip->h, pos);
        v.position = Common::Vec4f{pos[0], pos[1], pos[2], pos[3]};
    }
}

static void MatrixTranspose(float m[16], const float src[16]) {
    for (int i = 0; i < 4; ++i)
    {
        for (int j = 0; j < 4; ++j)
        {
            m[i * 4 + j] = src[j * 4 + i];
        }
    }
}

static void MatrixMultiply(float m[16], const float a[16], const float b[16]) {
    for (int i = 0; i < 4; ++i)
    {
        for (int j = 0; j < 4; ++j)
        {
            m[i * 4 + j] = a[j] * b[i*4] + a[j+4] * b[i*4+1] + a[j+8] * b[i*4+2] + a[j+12] * b[i*4+3];
        }
    }
}

bool RasterizerAccelerated::SpreadScreenTextures(
    Pica::Shader::Generator::VSPicaUniformData& vs_uniforms, int projection) {
    namespace KT = VideoCore::KiuScreenTexture;
    // As much past the game's frame as this draw's vertices go (the vertex shader's divisors).
    const float zoom = std::max(vs_data.vr_camera_zoom, 1.0f);
    const float across = vs_data.vr_immersive_mode_factor * zoom;
    const float up = vs_data.vr_immersive_mode_factor_y * zoom;
    if ((across < 1.001f && up < 1.001f) || projection < KT::kFirst + 3 * KT::kMatrices) {
        return false; // nothing past the frame: a battle's wide camera
    }
    auto& f = vs_uniforms.f;
    float proj[4][4];
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            proj[i][j] = f[projection + i][j];
        }
    }
    bool any = false;
    for (int n = 0; n < KT::kMatrices; ++n) {
        const int at = KT::kFirst + 3 * n;
        float m[3][4];
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 4; ++j) {
                m[i][j] = f[at + i][j];
            }
        }
        if (!KT::Spread(proj, vr_world_eye, across, up, m)) {
            continue;
        }
        for (int i = 0; i < 2; ++i) {
            for (int j = 0; j < 4; ++j) {
                f[at + i][j] = m[i][j];
            }
        }
        any = true;
    }
    return any;
}

void RasterizerAccelerated::NoteScreenTexture() {
    const auto& tx = regs.texturing;
    const u32 texture = tx.main_config.texture0_enable ? tx.texture0.GetPhysicalAddress() : 0u;
    const u64 key = static_cast<u64>(texture) << 32 | regs.pipeline.num_vertices;
    if (std::find(vr_screen_textures.begin(), vr_screen_textures.end(), key) !=
        vr_screen_textures.end()) {
        return;
    }
    vr_screen_textures[vr_screen_textures_next++ % vr_screen_textures.size()] = key;
    const auto& om = regs.framebuffer.output_merger;
    LOG_INFO(Render,
             "kiu screen texture: tex {:08X} {}x{} fmt {} wrap {},{} verts {} blend {} src {} dst {} "
             "depth test {} write {} covers all that is drawn, {:.2f} x {:.2f} of the game's frame",
             texture, tx.texture0.width.Value(), tx.texture0.height.Value(),
             static_cast<u32>(tx.texture0_format.Value()),
             static_cast<u32>(tx.texture0.wrap_s.Value()),
             static_cast<u32>(tx.texture0.wrap_t.Value()), regs.pipeline.num_vertices,
             om.alphablend_enable.Value(),
             static_cast<u32>(om.alpha_blending.factor_source_rgb.Value()),
             static_cast<u32>(om.alpha_blending.factor_dest_rgb.Value()),
             om.depth_test_enable.Value(), om.depth_write_enable.Value(),
             vs_data.vr_immersive_mode_factor, vs_data.vr_immersive_mode_factor_y);
}

void RasterizerAccelerated::ApplyVRDataToPicaVSUniforms(Pica::Shader::Generator::VSPicaUniformData &vs_uniforms)
{
    // AzaharFrame oot: whether the draws with these uniforms go through the patched world camera.
    vr_world_uniforms = false;
    vr_screen_texture = false;
    // AzaharFrame kiu140: the angle the world is drawn with (kiu_view_tap.h DrawnAngle).
    if (const u32 r = VideoCore::Immersive::g_drawn_angle.reg.load(std::memory_order_relaxed);
        r >= 4 && !VideoCore::Immersive::g_drawn_angle.Enough() && r + 2 < vs_uniforms.f.size() &&
        f24::FromRaw(regs.rasterizer.viewport_size_x).ToFloat32() * 2.0f == 240.0f &&
        f24::FromRaw(regs.rasterizer.viewport_size_y).ToFloat32() * 2.0f == 400.0f) {
        float m[3][3], rows[4][4];
        for (u32 i = 0; i < 4; ++i) {
            for (u32 j = 0; j < 4; ++j) {
                rows[i][j] = vs_uniforms.f[r - 4 + i][j];
                if (i < 3 && j < 3) {
                    m[i][j] = vs_uniforms.f[r + i][j];
                }
            }
        }
        VideoCore::Immersive::Projection drawn;
        if (VideoCore::Immersive::LooksLikeWorldView(m) &&
            VideoCore::Immersive::ProjectionFromRows(rows, drawn)) {
            VideoCore::Immersive::g_drawn_angle.Count(drawn.tan_half_y);
        }
    }
    if (vr_bottom_draw) {
        return; // AzaharFrame kiu140: the bottom screen's own camera
    }
    // AzaharFrame fixes7: Screen Shape: Automatic samples the game camera's projection here, in
    // any view, before immersive mode patches anything (vr_auto_shape.h).
    if (VideoCore::Immersive::g_measure_shape.load(std::memory_order_relaxed)) {
        static VideoCore::Immersive::ShapeSampler sampler;
        sampler.Sample(vs_uniforms.f, vs_uniforms.f.size(), VideoCore::Immersive::SteadyUs(),
                       VideoCore::Immersive::g_measured_shape);
    }
    if (vr_immersive_mode)
    {
        auto &f = vs_uniforms.f;

        int viewMatrixIndex = -1;
        int mode = vr_immersive_mode;
        int matrixMode = vr_immersive_mode;
        if (vr_immersive_mode > 9)
        {
            mode = vr_immersive_mode / 10;
            matrixMode = vr_immersive_mode % 10;
        }
        switch (mode)
        {
            //OOT / MM specific
            case 2:
                if (((vs_uniforms.b & (1u << 1)) != 0) // this is essential
                    && f[0][3] != 1.0) // This fixes the HUD
                {
                    // AzaharFrame immersive: only draws through the game's perspective camera
                    // (registers 0 to 3); screen-space passes keep their own matrix
                    // (vr_view_matrix.h HasPerspectiveProjection).
                    float projection[4][4];
                    for (int i = 0; i < 4; ++i) {
                        for (int j = 0; j < 4; ++j) {
                            projection[i][j] = f[i][j];
                        }
                    }
                    if (!VideoCore::Immersive::HasPerspectiveProjection(projection)) {
                        return;
                    }
                    viewMatrixIndex = 4;
                }
                break;
            case 3:
                viewMatrixIndex = Settings::values.vr_si_mode_register_offset.GetValue();
                break;
            case 9:
                //TEST MODE
                viewMatrixIndex = vr_uoffset;
                break;
            default:
                return;
        }

        const bool findLeftRightEyeIndicator = Settings::values.vr_immersive_eye_indicator.GetValue().empty();

        /*
         * The following section is a "heuristic" algorithm that guesses (pretty well actually!) both the number of the
         * register for the view transformation matrix and also the left/right eye indicator register based on a bunch of
         * characteristics I gathered by looking at the register values for a few games. If it gets it wrong, then it is
         * still possible to supply your own values using the config options, but the default now should be using this
         * "auto-detect" routine.
         */
        // AzaharFrame depth: a known register no longer skips the eye indicator search.
        const VideoCore::Immersive::RegisterSearch search =
            VideoCore::Immersive::RegisterSearchFor(viewMatrixIndex, !findLeftRightEyeIndicator);
        if (search.Any() && mode >= 3)
        {
            struct regscore
            {
                regscore() {
                    neg = pos = 0;
                    score = bonus = 0.f;
                }
                int neg;
                int pos;
                std::set<float> values;
                float score;
                float bonus;
            };

            //static array to keep track of the way the data changes in each register location
            static regscore regscores[96 * 4];
            static regscore regscores2[96];

            // use a counter to ignore the first number of
            // times through here, as a lot of these will
            // just be things like intro videos etc
            static int counter = 0;
            constexpr int start = 5000;
            constexpr int stop = 250000;
            constexpr float EPSILON = 0.00001f;
            auto between = [=](float l, float v, float r) { return v <= r && v >= l; };
            static int identityMatrix[16] = {
                    1, 0, 0, 0,
                    0, 1, 0, 0,
                    0, 0, 1, 0,
                    0, 0, 0, 1
            };
            // AzaharFrame mk7flat: the search's scores and count are the process's, its result
            // this rasterizer's, and every boot, Restart and savestate of another build makes a
            // new rasterizer: once a search had run its course, the next one never searched and
            // mode 3 had no register (no head pose, no 3D) until the app was started again.
            if (!vr_heuristic.search_started) {
                vr_heuristic.search_started = true;
                counter = 0;
                std::fill(std::begin(regscores), std::end(regscores), regscore{});
                std::fill(std::begin(regscores2), std::end(regscores2), regscore{});
            }

            if (++counter > start)
            {
                //Stop collecting after a period of time as we should have a good hit by now
                //we don't want to waste precious CPU
                if (counter < stop)
                {
                    for (int r = 0; r < 96; ++r)
                    {
                        /*
                         * This block does the scoring for the possible view matrix register
                         */
                        if (search.view_matrix && r <= 91) // AzaharFrame depth
                        {
                            //Check that all the values are between -1 and 1
                            //don't include values that might be positional and values in the final 4x4 row
                            bool valid = true;
                            for (int i = 0; i < 3 && valid; ++i) {
                                for (int j = 0; j < 3 && valid; ++j) {
                                    valid = between(-1.f, f[r + i][j], 1.f);
                                }
                            }

                            //only proceed to score if register could legitimately be a view matrix
                            if (valid) {
                                regscores2[r].score += 1;

                                //bonus point if register appear to be an identity matrix
                                bool isIdentity = true;
                                for (int i = 0; i < 3 && isIdentity; ++i) {
                                    for (int j = 0; j < 3 && isIdentity; ++j) {
                                        isIdentity = (int)std::roundf(f[r + i][j]) == identityMatrix[i * 4 + j];
                                    }
                                }
                                if (isIdentity) {
                                    regscores2[r].score += 1;
                                }

                                //another bonus point if the absolute position values in the matrix are bigger than 1
                                if (fabsf(f[r].w) > 1.f && fabsf(f[r+1].w) > 1.f && fabsf(f[r+2].w) > 1.f) {
                                    regscores2[r].score += 1;
                                }

                                //another bonus point if the last position contains 0, 1, 2, 3 or 0, 0, 0, 1
                                if ((f[r + 3].x == 0.f && f[r + 3].y == 0.f && f[r + 3].z == 0.f &&
                                     f[r + 3].w == 1.f) ||
                                    (f[r + 3].x == 0.f && f[r + 3].y == 1.f && f[r + 3].z == 2.f &&
                                     f[r + 3].w == 3.f))
                                {
                                    regscores2[r].score += 1;
                                }

                                //Certain values in the register should never be exactly 0
                                if (f[r].x == 0.f || f[r + 1].y == 0.f || f[r + 2].z == 0.f) {
                                    regscores2[r].score -= 2;
                                }

                                // final bonus point if register is a commonly occuring one
                                if (r == 90 || r == 4 || r == 8) {
                                    regscores2[r].score += 1;
                                }
                            } else {
                                //Not possibly a view matrix, subtract a point as punishment, but don't go below 0
                                if (regscores2[r].score > 0)
                                    regscores2[r].score -= 1;
                            }
                        }

                        /*
                         * This block does the scoring for the possible left/right eye indicator register, typical characteristics
                         * of that register are:
                         *   * Its value has a more or less equal number of negative and positive values over time
                         *   * It is a small number greater than almost 0 and less than 0.1
                         *   * It only has a small amount of variance in its values (rounded to 5dp)
                         *   * Frequently selected registers get a small bonus, as they then become more likely to be the correct ones
                         */
                        // AzaharFrame depth: never inside a known view matrix (the patch
                        // below would not use it there).
                        const bool in_view = !search.view_matrix && r >= viewMatrixIndex &&
                                             r <= viewMatrixIndex + 3;
                        for (int i = 0; i <= 3 && search.eye_indicator && !in_view; ++i)
                        {
                            float value = fabsf(f[r][i]);

                            auto &regscore = regscores[r * 4 + i];

                            if (value < 0.1f && value > EPSILON)
                            {
                                if (f[r][i] < 0.f)
                                {
                                    regscore.neg++;
                                }
                                else
                                {
                                    regscore.pos++;
                                }

                                //Store the value rounded, we are looking for the register with the least variance
                                regscore.values.insert(
                                        floorf(value * 10000) / 10000);
                            }

                            // recalc score
                            if (regscore.neg > 0 &&
                                    regscore.pos > 0 &&
                                    regscore.values.size() > 0)
                            {
                                int max = std::max<int>(regscore.neg,
                                                        regscore.pos);
                                int min = std::min<int>(regscore.neg,
                                                        regscore.pos);
                                regscore.score =
                                        ((min * 1000.0f) /
                                         (float) (max *
                                                 regscore.values.size())) *
                                        ((float) (min + max) / (counter - start));

                                //If this register has only seen 1 or two legit values, then punish it
                                if (regscore.values.size() < 2)
                                {
                                    regscore.score /= 10.0f;
                                }

                                //Add on any bonuses this register has received
                                regscore.score += regscore.bonus;
                            }
                        }
                    }

                    //Now find the highest scoring registers/index
                    float topscore = 0.f;
                    float mat_topscore = 0.f;
                    for (int r = 0; r < 96; ++r)
                    {
                        if (regscores2[r].score > mat_topscore) {
                            vr_heuristic.view_matrixregister = r;
                            mat_topscore = regscores2[r].score;
                        }

                        for (int i = 0; i <= 3; ++i)
                        {
                            if (regscores[r * 4 + i].score > topscore)
                            {
                                vr_heuristic.eye_indicator_register = r;
                                vr_heuristic.eye_indicator_reg_index = i;
                                topscore = regscores[r * 4 + i].score;
                            }
                        }
                    }

                    if (mat_topscore != 0.f) {
                        regscores2[vr_heuristic.view_matrixregister].score += 0.05f; // small perk for being selected
                    }

                    if (topscore != 0.0f)
                    {
                        regscores[vr_heuristic.eye_indicator_register * 4 +
                                  vr_heuristic.eye_indicator_reg_index].bonus += 0.001f; // small perk for being selected
                    }
                }

                if (search.view_matrix) { // AzaharFrame depth: else the known one stays
                    viewMatrixIndex = vr_heuristic.view_matrixregister;
                }
                if (counter == stop) { // AzaharFrame depth
                    LOG_INFO(Render, "immersive mode 3: view matrix register {} ({}), eye "
                                     "indicator {} ({})",
                             viewMatrixIndex, search.view_matrix ? "found" : "set",
                             search.eye_indicator
                                 ? fmt::format("{},{}", vr_heuristic.eye_indicator_register,
                                               vr_heuristic.eye_indicator_reg_index)
                                 : Settings::values.vr_immersive_eye_indicator.GetValue(),
                             search.eye_indicator ? "found" : "set");
                }
            }
        }

        // AzaharFrame: in mode 3 only the draws that keep a camera in the register are patched
        // (vr_view_matrix.h); the others keep other data there, which the patch corrupted.
        if (viewMatrixIndex != -1 && vs_uniforms.f.size() > viewMatrixIndex + 3 &&
            matrixMode == 3) {
            float m[3][3];
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    m[i][j] = f[viewMatrixIndex + i][j];
                }
            }
            if (!VideoCore::Immersive::LooksLikeWorldView(m)) {
                return;
            }
        }

        // AzaharFrame depth: the game camera's angle and shape, from the projection in the four
        // registers before the view matrix of the draws patched here; the XR thread sizes the
        // head-locked screen with it, so the picture keeps the game's angle (vr_view_matrix.h).
        // Only while Match Game Camera is on (vr_immersive.h MeasureDraw): off, nothing is read.
        {
            static VideoCore::Immersive::ProjectionTracker tracker;
            VideoCore::Immersive::MeasureDraw(
                VideoCore::Immersive::g_measure_camera.load(std::memory_order_relaxed), f,
                vs_uniforms.f.size(), viewMatrixIndex, matrixMode, tracker,
                VideoCore::Immersive::g_measured_projection, VideoCore::Immersive::SteadyMs);
        }

        if (viewMatrixIndex != -1 && vs_uniforms.f.size() > viewMatrixIndex)
        {
            // AzaharFrame oot (frame trace only): the game's own uniforms of this world upload,
            // before the patch, so the trace can tell whether the game moved anything since the
            // swap before (a world redrawn at 60 with its logic at 30 repeats every other swap).
            if (VideoCore::Immersive::FrameTrace::Traced()) {
                VideoCore::Immersive::g_frame_trace.WorldUniforms(
                    VideoCore::Immersive::HashBytes(f.data(), sizeof(f[0]) * f.size()));
            }
            // AzaharFrame bfikit: always, for which swaps carry a new picture (vr_content_repeat.h):
            // all of them, and all but the camera's rows (the register and the 3 after it).
            {
                const std::size_t row = sizeof(f[0]);
                const std::size_t n = f.size();
                const std::size_t cam = static_cast<std::size_t>(viewMatrixIndex);
                const std::size_t cam_end = std::min(n, cam + 4);
                const auto* base = reinterpret_cast<const unsigned char*>(f.data());
                const uint64_t all = VideoCore::Immersive::HashWords(base, row * n);
                const uint64_t scene =
                    VideoCore::Immersive::HashWords(base, row * cam) * 31u +
                    VideoCore::Immersive::HashWords(base + row * cam_end, row * (n - cam_end));
                VideoCore::Immersive::g_content_repeat.Upload(all, scene);
            }
            // AzaharFrame dbl: the game's own near term of this draw, before the patch moves its
            // camera (vr_view_matrix.h NearTermFromRows): with the far points it tells where the
            // game's two eyes agree, which mode 3's eye distance is bounded by.
            vr_world_near_k = std::nanf("");
            vr_world_across = 0.0f;
            if (viewMatrixIndex >= 4 && vs_uniforms.f.size() > viewMatrixIndex + 2) {
                float rows[4][4];
                for (int i = 0; i < 4; ++i) {
                    for (int j = 0; j < 4; ++j) {
                        rows[i][j] = f[viewMatrixIndex - 4 + i][j];
                    }
                }
                const float view_t[3] = {f[viewMatrixIndex][3], f[viewMatrixIndex + 1][3],
                                         f[viewMatrixIndex + 2][3]};
                float k = 0.0f, across = 0.0f;
                if (VideoCore::Immersive::NearTermFromRows(rows, view_t, k, across)) {
                    vr_world_near_k = k;
                    vr_world_across = across;
                }
            }
            // AzaharFrame natural: the eye's camera as the game set it (3 rows, before the
            // patch), so the two eyes' difference gives the game's eye separation.
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 4; ++j) {
                    vr_world_eye[i][j] = f[viewMatrixIndex + i][j];
                }
            }
            // AzaharVR: a texture over the game's screen covers all that is drawn past it
            // (kiu_screen_texture.h).
            if (VideoCore::KiuScreenTexture::g_on.load(std::memory_order_relaxed) &&
                matrixMode == 3 && viewMatrixIndex >= 4) {
                vr_screen_texture = SpreadScreenTextures(vs_uniforms, viewMatrixIndex - 4);
            }
            if (matrixMode == 2)
            {
                f[viewMatrixIndex][0] = vr_inv_view[0];
                f[viewMatrixIndex][1] = vr_inv_view[4];
                f[viewMatrixIndex][2] = vr_inv_view[8];
                f[viewMatrixIndex + 1][0] = vr_inv_view[1];
                f[viewMatrixIndex + 1][1] = vr_inv_view[5];
                f[viewMatrixIndex + 1][2] = vr_inv_view[9];
                f[viewMatrixIndex + 2][0] = vr_inv_view[2];
                f[viewMatrixIndex + 2][1] = vr_inv_view[6];
                f[viewMatrixIndex + 2][2] = vr_inv_view[10];
            }
            else if (matrixMode == 3)
            {
                // First apply the view transformation matrix to the right location
                float v[16], v2[16], v3[16];
                MatrixTranspose(v, &f[viewMatrixIndex].x);
                std::memcpy(v2, vr_inv_view, sizeof(float) * 16);
                v2[12] = v2[13] = v2[14] = 0.f;
                MatrixMultiply(v3, v2, v);
                MatrixTranspose(&f[viewMatrixIndex].x, v3);

                // This following part is an improvement on just using the default stereo separation provided by the 3DS
                // The problem with the default is it doesn't work correctly when rotating the headset, whereas the following approach
                // applies a left/right separation from an (almost) centered camera POV.
                // This profile mode will set a depth scale of only 0.1%, and then use a defined vr uniform register
                // to identify if the left or right eye is being drawn and apply appropriate stereo separation
                //
                // The pair of values (e.g "87,2") represents the offset of the Vec4f in the vs pica uniforms and the
                // index into that Vec4 of the value that is check for: -ve for left eye and +ve for right eye
                float eye_indicator_register = vr_heuristic.eye_indicator_register;
                float eye_indicator_reg_index = vr_heuristic.eye_indicator_reg_index;
                //If the user _has_ defined this (unlikely!) then use the config setting
                if (!findLeftRightEyeIndicator)
                {
                    // Finding these offset/index values manually is easier to do using a desktop build of Citra in a debugger
                    // however the heuristic search appears to do a very good job of this so it is unlikely people
                    // will need to find and specify this config, but is still available to set if it fails to work for
                    // a game and someone identifies the appropriate values
                    const std::string vr_immersive_eye_indicator = Settings::values.vr_immersive_eye_indicator.GetValue();
                    eye_indicator_register = atoi(vr_immersive_eye_indicator.substr(0, vr_immersive_eye_indicator.find_first_of(',')).c_str());
                    eye_indicator_reg_index = atoi(vr_immersive_eye_indicator.substr(vr_immersive_eye_indicator.find_first_of(',')+1).c_str());
                }

                //If we found/know a viable register/index, then use it for left/right eye logic
                if (eye_indicator_register != -1 &&
                        eye_indicator_reg_index != -1 &&
                        eye_indicator_register < vs_uniforms.f.size() &&
                        (eye_indicator_register < viewMatrixIndex ||
                            eye_indicator_register > viewMatrixIndex + 3) &&
                        f[eye_indicator_register][eye_indicator_reg_index] != 0.0f)
                {
                    const bool isLeftEye = (f[eye_indicator_register][eye_indicator_reg_index] < 0.f);
                    // AzaharFrame dbl: the share of it the XR thread allows (StereoEyeLimit), so the
                    // game's nearest plane stays within the comfort range of its far scenery.
                    const float eye_scale = std::clamp(
                        VideoCore::Immersive::g_eye_scale.load(std::memory_order_relaxed), 0.0f,
                        1.0f);
                    f[viewMatrixIndex][3] += VideoCore::Immersive::GameEyeOffset(
                        vr_game_pos_scaler * eye_scale, vr_ipd, isLeftEye);
                }
            }

            f[viewMatrixIndex][3] += vr_inv_view[12];
            f[viewMatrixIndex + 1][3] += vr_inv_view[13];
            f[viewMatrixIndex + 2][3] += vr_inv_view[14];

            // AzaharFrame oot: the world camera, patched with the pose applied now
            // (vr_immersive.h ContentTrack); its projection's shape only for the frame trace.
            // AzaharFrame stereo: and where it puts the far scenery across (the game's own 3D
            // shears each eye's projection), so the XR thread can tell how far apart the two
            // eyes' far scenery is on the screen (vr_view_matrix.h StereoFrame).
            vr_world_uniforms = true;
            vr_world_view_index = viewMatrixIndex; // AzaharVR: kiu_sky.h
            // AzaharFrame kiu2d: the same turn in clip space, for the CPU-shaded draws that
            // follow into this buffer (vr_view_matrix.h ClipCorrection).
            if (matrixMode == 3 && viewMatrixIndex >= 4 &&
                VideoCore::Immersive::g_soft_draw_turn.load(std::memory_order_relaxed)) {
                float proj[4][4], patched[3][4];
                for (int i = 0; i < 4; ++i) {
                    for (int j = 0; j < 4; ++j) {
                        proj[i][j] = f[viewMatrixIndex - 4 + i][j];
                        if (i < 3) {
                            patched[i][j] = f[viewMatrixIndex + i][j];
                        }
                    }
                }
                // Per colour buffer: each eye's sprites can come after the other eye's world.
                const u32 buffer = regs.framebuffer.framebuffer.GetColorBufferPhysicalAddress();
                SoftClip* slot = &vr_soft_clip[0];
                for (auto& c : vr_soft_clip) {
                    if (c.valid && c.buffer == buffer) {
                        slot = &c;
                        break;
                    }
                    if (!c.valid || c.serial < slot->serial) {
                        slot = &c;
                    }
                }
                slot->valid =
                    VideoCore::Immersive::ClipCorrection(proj, vr_world_eye, patched, slot->h);
                slot->z_scale = slot->valid ? proj[2][2] : 0.0f;
                slot->z_constant = slot->valid ? proj[2][3] : 0.0f;
                slot->age = 0;
                slot->buffer = buffer;
                slot->serial = ++vr_soft_clip_serial;
            }
            vr_world_tan_half_y = 0.0f;
            vr_world_aspect = 0.0f;
            vr_world_far_valid = false;
            if (viewMatrixIndex >= 4) {
                float rows[4][4];
                for (int i = 0; i < 4; ++i) {
                    for (int j = 0; j < 4; ++j) {
                        rows[i][j] = f[viewMatrixIndex - 4 + i][j];
                    }
                }
                vr_world_far_valid = VideoCore::Immersive::FarAcrossFromRows(
                    rows, vr_world_far_ndc, vr_world_p00);
                VideoCore::Immersive::Projection p;
                if (VideoCore::Immersive::FrameTrace::Traced() &&
                    VideoCore::Immersive::ProjectionFromRows(rows, p)) {
                    vr_world_tan_half_y = p.tan_half_y;
                    vr_world_aspect = p.aspect;
                }
            }
        }
    }
}


} // namespace VideoCore
