// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR ctlpng: see controls_picture.h.

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <mutex>

#include <lodepng.h>

#include "common/frame_test_switches.h"
#include "common/logging/log.h"
#include "frame_xr/input/default_bindings.h" // ControllerScheme
#include "frame_xr/vis/controls_picture.h"

#if defined(AZAHARVR_PC) || defined(AZAHARVR_QUEST)
#include "controls_pictures.inc"
#define AZAHARVR_CONTROLS_PICTURES 1
#endif

namespace FrameXr::Vis {

/// The card's empty margins cut off (the picture is drawn as large as fits).
static void TrimMargins(ControlsPicture& p) {
    if (p.width < 32 || p.height < 32) {
        return;
    }
    // The card's colour, halfway down its left edge; what differs from it is the drawing.
    const uint8_t* bg = &p.rgba[(static_cast<std::size_t>(p.height / 2) * p.width + 8) * 4];
    int x0 = p.width, y0 = p.height, x1 = -1, y1 = -1;
    for (int y = 0; y < p.height; y++) {
        for (int x = 0; x < p.width; x++) {
            const uint8_t* q = &p.rgba[(static_cast<std::size_t>(y) * p.width + x) * 4];
            if (q[3] < 200) {
                continue; // the card's rounded corners
            }
            const int d = std::max({std::abs(q[0] - bg[0]), std::abs(q[1] - bg[1]),
                                    std::abs(q[2] - bg[2])});
            if (d > 24) {
                x0 = std::min(x0, x);
                x1 = std::max(x1, x);
                y0 = std::min(y0, y);
                y1 = std::max(y1, y);
            }
        }
    }
    if (x1 < x0 || y1 < y0) {
        return;
    }
    constexpr int kMargin = 12;
    x0 = std::max(0, x0 - kMargin);
    y0 = std::max(0, y0 - kMargin);
    x1 = std::min(p.width - 1, x1 + kMargin);
    y1 = std::min(p.height - 1, y1 + kMargin);
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    std::vector<uint8_t> out(static_cast<std::size_t>(w) * h * 4);
    for (int y = 0; y < h; y++) {
        std::copy_n(&p.rgba[(static_cast<std::size_t>(y0 + y) * p.width + x0) * 4],
                    static_cast<std::size_t>(w) * 4, &out[static_cast<std::size_t>(y) * w * 4]);
    }
    p.rgba = std::move(out);
    p.width = w;
    p.height = h;
}

const ControlsPicture* ControlsPictureFor(ControllerScheme scheme) {
#ifdef AZAHARVR_CONTROLS_PICTURES
    static std::mutex mutex;
    static ControlsPicture quest, xr_elite;
    static bool quest_tried = false, xr_elite_tried = false;
    const unsigned char* png = nullptr;
    std::size_t size = 0;
    ControlsPicture* out = nullptr;
    bool* tried = nullptr;
    switch (scheme) {
    case ControllerScheme::Touch:
        png = kControlsQuestPng;
        size = sizeof(kControlsQuestPng);
        out = &quest;
        tried = &quest_tried;
        break;
    case ControllerScheme::Focus3:
        png = kControlsXrElitePng;
        size = sizeof(kControlsXrElitePng);
        out = &xr_elite;
        tried = &xr_elite_tried;
        break;
    default:
        return nullptr;
    }
    std::scoped_lock lock{mutex};
    if (!*tried) {
        *tried = true;
        unsigned w = 0, h = 0;
        if (const unsigned error = lodepng::decode(out->rgba, w, h, png, size); error != 0) {
            LOG_WARNING(Frontend, "xr: controls picture: {}", lodepng_error_text(error));
            out->rgba.clear();
        } else {
            out->width = static_cast<int>(w);
            out->height = static_cast<int>(h);
            TrimMargins(*out);
        }
    }
    return out->rgba.empty() ? nullptr : out;
#else
    (void)scheme;
    return nullptr;
#endif
}

bool ForceControlsPicture() {
    return Common::FrameTestSwitches::Value("AZAHARFRAME_CONTROLS_PICTURE") == "1";
}

ControlsPicture FitControlsPicture(const ControlsPicture& picture, int width, int height) {
    ControlsPicture out;
    if (picture.width <= 0 || picture.height <= 0 || width <= 0 || height <= 0) {
        return out;
    }
    const float scale = std::min(static_cast<float>(width) / picture.width,
                                 static_cast<float>(height) / picture.height);
    out.width = std::max(1, static_cast<int>(std::lround(picture.width * scale)));
    out.height = std::max(1, static_cast<int>(std::lround(picture.height * scale)));
    out.rgba.assign(static_cast<std::size_t>(out.width) * out.height * 4, 0);
    // Each output pixel averages the source pixels it covers (premultiplied, so edges stay clean).
    const float step_x = static_cast<float>(picture.width) / out.width;
    const float step_y = static_cast<float>(picture.height) / out.height;
    for (int y = 0; y < out.height; y++) {
        const int y0 = static_cast<int>(y * step_y);
        const int y1 =
            std::max(y0 + 1, std::min(picture.height, static_cast<int>((y + 1) * step_y)));
        for (int x = 0; x < out.width; x++) {
            const int x0 = static_cast<int>(x * step_x);
            const int x1 =
                std::max(x0 + 1, std::min(picture.width, static_cast<int>((x + 1) * step_x)));
            float sum[4] = {0, 0, 0, 0};
            for (int sy = y0; sy < y1; sy++) {
                const uint8_t* p =
                    &picture.rgba[(static_cast<std::size_t>(sy) * picture.width + x0) * 4];
                for (int sx = x0; sx < x1; sx++, p += 4) {
                    const float a = p[3] / 255.0f;
                    sum[0] += p[0] * a;
                    sum[1] += p[1] * a;
                    sum[2] += p[2] * a;
                    sum[3] += p[3];
                }
            }
            const float n = static_cast<float>((y1 - y0) * (x1 - x0));
            uint8_t* q = &out.rgba[(static_cast<std::size_t>(y) * out.width + x) * 4];
            for (int c = 0; c < 4; c++) {
                q[c] = static_cast<uint8_t>(std::clamp(std::lround(sum[c] / n), 0L, 255L));
            }
        }
    }
    return out;
}

} // namespace FrameXr::Vis
