// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_xr/cull_turn.h"

#include <cmath>
#include <mutex>

namespace FrameXr::CullTurn {

namespace {

std::mutex g_lock;
Published g_latest;

float Factor(float f) {
    return std::isfinite(f) && f > 1.0f ? f : 1.0f;
}

} // namespace

Turn FromInverseView(const std::array<float, 16>& inv) {
    return {inv[0], inv[4], inv[8], inv[1], inv[5], inv[9], inv[2], inv[6], inv[10]};
}

std::array<float, 12> TurnedView(const std::array<float, 12>& v, const Turn& r) {
    std::array<float, 12> out{};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 4; j++) {
            float x = r[i * 3 + 0] * v[0 * 4 + j];
            x = x + r[i * 3 + 1] * v[1 * 4 + j];
            x = x + r[i * 3 + 2] * v[2 * 4 + j];
            out[i * 4 + j] = x;
        }
    }
    return out;
}

void Publish(float factor_x, float factor_y, const std::array<float, 16>* inv_view) {
    View v;
    v.factor_x = Factor(factor_x);
    v.factor_y = Factor(factor_y);
    if (inv_view != nullptr) {
        v.turn = FromInverseView(*inv_view);
        v.turning = true;
        for (const float x : v.turn) {
            if (!std::isfinite(x)) {
                v.turn = kNoTurn;
                v.turning = false;
                break;
            }
        }
    }
    std::lock_guard lock{g_lock};
    g_latest.view = v;
    g_latest.count++;
}

Published Latest() {
    std::lock_guard lock{g_lock};
    return g_latest;
}

bool Needed(const View& v) {
    return v.turning || v.factor_x > 1.0005f || v.factor_y > 1.0005f;
}

View Hold::Step(const Published& p) {
    quiet = p.count != seen ? 0 : quiet + 1;
    seen = p.count;
    const View now = quiet > 120 ? View{} : p.view;
    if (Needed(now)) {
        held = now;
        idle = 0;
    } else if (++idle > 60) {
        held = View{};
    }
    return held;
}

} // namespace FrameXr::CullTurn
