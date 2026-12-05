// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "video_core/vr_synthetic_stereo.h"

#include <cstdlib>

namespace VideoCore::SyntheticStereo {

HudSpacing::Clip ApplyVertex(HudSpacing::Clip p, const Params& params,
                             const Common::StereoProjection::ProjectionLine* ref_proj) {
    if (!std::isfinite(p.w) || !std::isfinite(p.y)) {
        return p;
    }

    // 1. 2D orthographic / far-plane HUD protection (same rules as HudSpacing::VrFactor)
    const bool is_flat = std::abs(p.w - 1.0f) < HudSpacing::kFlatW;
    const bool is_far_hud = params.far_plane_hud && HudSpacing::OnFarPlane(p.z, p.w);
    if (is_flat || is_far_hud) {
        const float hud_shift =
            HudSpacing::HudDepthShiftNdc(params.hud_depth, params.right_eye, false);
        return HudSpacing::ApplyHudDepth(p, hud_shift, params.far_plane_hud);
    }

    // 2. 3D perspective vertex stereo displacement
    if (p.w <= 1e-4f || params.separation_ndc <= 0.0f) {
        return p;
    }
    double eff_w = static_cast<double>(p.w);
    if (ref_proj && ref_proj->valid) {
        // Normalize clip z/w into [0, 1] range for alignment against reference projection
        const double z_norm = std::clamp(static_cast<double>(p.z) / static_cast<double>(p.w),
                                         0.0, 1.0);
        eff_w = Common::StereoProjection::AlignWToReference(*ref_proj, eff_w, z_norm, 1.0 / 256.0,
                                                            0.1, 4095.0);
    }

    const float eye_sign = params.right_eye ? 1.0f : -1.0f;
    const float conv = std::max(params.convergence_w, 0.1f);
    const float raw_shift =
        eye_sign * params.separation_ndc * (1.0f - conv / static_cast<float>(eff_w));
    const float cap = std::max(params.ipd_cap_ndc, 0.0f);
    const float clamped = std::clamp(raw_shift, -cap, cap);
    // 3DS top screen is drawn rotated 90 degrees -> clip.y is horizontal across
    p.y += clamped * p.w;
    return p;
}

void AutoConvergence::Reset() {
    count = 0;
    sum_log = 0.0;
    sum_sq = 0.0;
    smoothed = 4.0f;
    initialized = false;
}

void AutoConvergence::BeginFrame() {
    count = 0;
    sum_log = 0.0;
    sum_sq = 0.0;
}

void AutoConvergence::AddVertexW(float w) {
    if (!std::isfinite(w) || w < kMinW || w > kMaxW) {
        return;
    }
    // Exclude w ~= 1.0 orthographic 2D passes
    if (std::abs(w - 1.0f) < HudSpacing::kFlatW) {
        return;
    }
    const double lw = std::log2(static_cast<double>(w));
    sum_log += lw;
    sum_sq += lw * lw;
    ++count;
}

float AutoConvergence::EndFrame() {
    if (count < 4) {
        return smoothed;
    }
    const double mean = sum_log / static_cast<double>(count);
    const double var = std::max(0.0, sum_sq / static_cast<double>(count) - mean * mean);
    const double sd = std::sqrt(var);
    const float target =
        std::clamp(static_cast<float>(std::exp2(mean - sd)), kMinW, kMaxW);
    if (!initialized) {
        smoothed = target;
        initialized = true;
    } else {
        smoothed = smoothed * (1.0f - kSlewAlpha) + target * kSlewAlpha;
    }
    return smoothed;
}

void ConvergencePresets::Parse(std::string_view csv) {
    std::array<float, kMax> parsed{};
    std::size_t n = 0;
    std::size_t pos = 0;
    while (pos < csv.size() && n < kMax) {
        while (pos < csv.size() && (csv[pos] == ' ' || csv[pos] == ',' || csv[pos] == ';')) {
            ++pos;
        }
        if (pos >= csv.size()) {
            break;
        }
        std::size_t end = pos;
        while (end < csv.size() && csv[end] != ',' && csv[end] != ';' && csv[end] != ' ') {
            ++end;
        }
        const std::string token(csv.substr(pos, end - pos));
        pos = end;
        char* endptr = nullptr;
        const float v = std::strtof(token.c_str(), &endptr);
        if (endptr == token.c_str() || !std::isfinite(v) || v < 0.0f) {
            continue;
        }
        const float clamped = std::clamp(v, 0.0f, AutoConvergence::kMaxW);
        bool dup = false;
        for (std::size_t j = 0; j < n; ++j) {
            if (std::fabs(parsed[j] - clamped) < 1e-4f) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            parsed[n++] = clamped;
        }
    }
    if (n == 0) {
        values = {0.0f, 2.0f, 4.0f, 8.0f, 16.0f};
        count = 5;
    } else {
        values = parsed;
        count = n;
    }
    index = 0;
}

} // namespace VideoCore::SyntheticStereo
