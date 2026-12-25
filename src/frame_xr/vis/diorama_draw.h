// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Whether the 3D Diorama draws the top screen this frame. Whatever stops it (no pipeline, no
// layers, an upload that failed), the normal screen is drawn in its place: a player never loses
// the Primary Screen to it. And what the log says about it, once per change, so a player's log
// tells which case it was. Pure (unit-tested: src/tests/frame_xr/diorama_renderer_tests.cpp).

#pragma once

#include <cstdint>
#include <optional>
#include <utility>

namespace FrameXr::Vis {

enum class DioramaDraw : uint8_t {
    Off,         ///< not asked for: 3D Style is not the Diorama
    NotReady,    ///< its pipelines were not made (DioramaRenderer::Init logs where it stopped)
    NoLayers,    ///< the game's core has given no layers
    NotUploaded, ///< the layers are not on the GPU (DioramaRenderer::Upload logs why)
    Drawn,       ///< the Diorama; every other answer is the normal screen
};

constexpr const char* DioramaDrawText(DioramaDraw d) {
    switch (d) {
    case DioramaDraw::Off:
        return "off";
    case DioramaDraw::NotReady:
        return "its pipelines were not made";
    case DioramaDraw::NoLayers:
        return "no layers from the game's core";
    case DioramaDraw::NotUploaded:
        return "its layers did not get to the GPU";
    case DioramaDraw::Drawn:
        return "drawn";
    }
    return "";
}

/// `snapshot` takes the core's newest layers, `upload` puts them on the GPU; each is called only
/// where everything before it went well, and false from either is the normal screen.
template <typename Snapshot, typename Upload>
DioramaDraw DecideDiorama(bool wanted, bool ready, Snapshot&& snapshot, Upload&& upload) {
    if (!wanted) {
        return DioramaDraw::Off;
    }
    if (!ready) {
        return DioramaDraw::NotReady;
    }
    if (!std::forward<Snapshot>(snapshot)()) {
        return DioramaDraw::NoLayers;
    }
    return std::forward<Upload>(upload)() ? DioramaDraw::Drawn : DioramaDraw::NotUploaded;
}

/// True when `now` is not what was said last: a state goes to the log once per change, and one that
/// flips every frame at most kMost times.
template <typename T>
class SayOnChange {
public:
    static constexpr uint32_t kMost = 40;
    bool Take(const T& now) {
        if (last_ == now || said_ >= kMost) {
            return false;
        }
        last_ = now;
        ++said_;
        return true;
    }

private:
    std::optional<T> last_;
    uint32_t said_ = 0;
};

} // namespace FrameXr::Vis
