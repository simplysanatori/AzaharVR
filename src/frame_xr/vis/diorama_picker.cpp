// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_xr/vis/diorama_picker.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace FrameXr::Vis {
namespace {

constexpr uint32_t kPickAlphaThresh = 16u;

} // namespace

DioramaPickHit PickDioramaLayer(const Common::Diorama::OwnedStack& stack, float u, float v,
                                bool see_through_sky) {
    DioramaPickHit res{};
    if (!stack.Valid() || !std::isfinite(u) || !std::isfinite(v) || u < 0.0f || u > 1.0f ||
        v < 0.0f || v > 1.0f) {
        return res;
    }
    const uint32_t px = std::min(static_cast<uint32_t>(u * static_cast<float>(stack.width)),
                                 stack.width - 1);
    const uint32_t py = std::min(static_cast<uint32_t>(v * static_cast<float>(stack.height)),
                                 stack.height - 1);
    const std::size_t idx = static_cast<std::size_t>(py) * stack.width + px;

    const uint32_t count =
        std::min<uint32_t>(stack.count, static_cast<uint32_t>(Common::Diorama::kMaxLayers));
    for (int li = static_cast<int>(count) - 1; li >= 0; --li) {
        const auto& layer = stack.layers[static_cast<std::size_t>(li)];
        if (see_through_sky && layer.is_backdrop) {
            continue;
        }
        if (idx >= layer.pixels.size()) {
            continue;
        }
        if ((layer.pixels[idx] >> 24) >= kPickAlphaThresh) {
            res.hit = true;
            res.layer_index = static_cast<uint32_t>(li);
            res.layer_id = layer.layer_id;
            res.owner_id =
                idx < layer.owners.size() ? layer.owners[idx] : Common::Diorama::kOwnerNone;
            res.pixel_x = px;
            res.pixel_y = py;
            return res;
        }
    }
    return res;
}

DioramaPickHit DioramaPicker::Hover(const Common::Diorama::OwnedStack& stack, float u, float v,
                                    bool see_through_sky) {
    if (!locked) {
        selected = PickDioramaLayer(stack, u, v, see_through_sky);
        Common::Diorama::Get().hovered_owner.store(
            selected.hit ? selected.owner_id : Common::Diorama::kOwnerNone,
            std::memory_order_relaxed);
    }
    return selected;
}

void DioramaPicker::SetLocked(bool lock) {
    locked = lock && selected.hit;
}

float DioramaPicker::NudgeDepth(float stick_y, float dt_sec,
                                std::array<float, Common::Diorama::kMaxLayers>& biases) const {
    if (!selected.hit || selected.layer_id >= Common::Diorama::kMaxLayers) {
        return 0.0f;
    }
    const std::size_t id = selected.layer_id;
    if (!std::isfinite(stick_y) || !std::isfinite(dt_sec) || dt_sec <= 0.0f ||
        std::fabs(stick_y) < kDeadzone) {
        return biases[id];
    }
    // Positive stick_y (push forward) increases depth_norm -> pushes layer deeper into diorama.
    const float mag = (std::fabs(stick_y) - kDeadzone) / (1.0f - kDeadzone);
    const float signed_mag = stick_y >= 0.0f ? mag : -mag;
    biases[id] = std::clamp(biases[id] + signed_mag * kSpeedPerSec * dt_sec, kMinBias, kMaxBias);
    Common::Diorama::Get().layer_depth_bias[id].store(biases[id], std::memory_order_relaxed);
    return biases[id];
}

void DioramaPicker::ResetBiases(std::array<float, Common::Diorama::kMaxLayers>& biases) {
    biases.fill(0.0f);
    for (std::size_t i = 0; i < Common::Diorama::kMaxLayers; ++i) {
        Common::Diorama::Get().layer_depth_bias[i].store(0.0f, std::memory_order_relaxed);
    }
}

bool DioramaPicker::SaveProfile(const std::filesystem::path& path, const DioramaProfile& profile) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    const auto tmp = std::filesystem::path(path) += ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) {
            return false;
        }
        out << "style=" << static_cast<uint32_t>(profile.style) << "\n";
        out << "volume=" << static_cast<uint32_t>(profile.volume) << "\n";
        out << "auto_depth=" << static_cast<uint32_t>(profile.auto_depth) << "\n";
        out << "invert_depth=" << (profile.invert_depth ? 1 : 0) << "\n";
        for (std::size_t i = 0; i < Common::Diorama::kMaxLayers; ++i) {
            out << "layer_bias_" << i << "=" << profile.layer_bias[i] << "\n";
        }
        out.flush();
        if (!out.good()) {
            return false;
        }
    }
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

bool DioramaPicker::LoadProfile(const std::filesystem::path& path, DioramaProfile& profile) {
    std::ifstream in(path);
    if (!in) {
        return false;
    }
    DioramaProfile parsed{};
    std::string line;
    while (std::getline(in, line)) {
        const auto eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = line.substr(0, eq);
        const std::string val = line.substr(eq + 1);
        char* end = nullptr;
        if (key == "style") {
            const unsigned long v = std::strtoul(val.c_str(), &end, 10);
            if (end != val.c_str() && v <= 1) {
                parsed.style = static_cast<Common::Diorama::StereoStyle>(v);
            }
        } else if (key == "volume") {
            const unsigned long v = std::strtoul(val.c_str(), &end, 10);
            if (end != val.c_str() && v <= 3) {
                parsed.volume = static_cast<Common::Diorama::VolumeMode>(v);
            }
        } else if (key == "auto_depth") {
            const unsigned long v = std::strtoul(val.c_str(), &end, 10);
            if (end != val.c_str() && v <= 2) {
                parsed.auto_depth = static_cast<Common::Diorama::AutoDepthMode>(v);
            }
        } else if (key == "invert_depth") {
            parsed.invert_depth = std::strtol(val.c_str(), &end, 10) != 0;
        } else if (key.rfind("layer_bias_", 0) == 0) {
            const unsigned long idx = std::strtoul(key.c_str() + 11, &end, 10);
            if (end != key.c_str() + 11 && idx < Common::Diorama::kMaxLayers) {
                char* fend = nullptr;
                const float f = std::strtof(val.c_str(), &fend);
                if (fend != val.c_str() && std::isfinite(f)) {
                    parsed.layer_bias[idx] = std::clamp(f, kMinBias, kMaxBias);
                }
            }
        }
    }
    profile = parsed;
    return true;
}

} // namespace FrameXr::Vis
