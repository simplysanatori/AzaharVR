// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <algorithm>
#include <cmath>
#include "frame_xr/input/geometry.h"

// Lock to Head (Position tab): the game screens go with the head. Their stored place is then
// relative to the head instead of the room, and `at` is where "the head" is for them: the head
// itself with Smoothing at 0, a point that catches up with it otherwise. Pure; tested.

namespace FrameXr::Input {

/// From `a` to `b` by `t` (0..1), the short way round.
inline Quatf Slerp(const Quatf& a, Quatf b, float t) {
    float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (dot < 0.0f) {
        b = {-b.x, -b.y, -b.z, -b.w};
        dot = -dot;
    }
    float ka = 1.0f - t, kb = t;
    if (dot < 0.9995f) {
        const float angle = std::acos(dot);
        ka = std::sin((1.0f - t) * angle) / std::sin(angle);
        kb = std::sin(t * angle) / std::sin(angle);
    }
    return Normalized(Quatf{a.x * ka + b.x * kb, a.y * ka + b.y * kb, a.z * ka + b.z * kb,
                            a.w * ka + b.w * kb});
}

/// `inner`, given in the space of `outer`, in the space `outer` is given in.
inline Posef ComposePoses(const Posef& outer, const Posef& inner) {
    return {Normalized(Multiply(outer.orientation, inner.orientation)),
            Transform(outer, inner.position)};
}

struct HeadFollow {
    /// The time constant at Smoothing 100 %; it grows with the square, so the low steps are fine.
    static constexpr float kSlowestS = 1.0f;
    /// A head that moved this much between two frames was recentred or found again: go there.
    static constexpr float kJumpM = 0.5f;
    static constexpr float kJumpDeg = 40.0f;

    bool on = false;
    bool rigid = false; ///< on, with no smoothing: exactly at the head
    Posef at;           ///< the identity while off: the stored place is the room's

    static float TimeConstant(unsigned smoothing_pct) {
        const float s = static_cast<float>(std::min(smoothing_pct, 100u)) * 0.01f;
        return kSlowestS * s * s;
    }

    /// Once a display frame. Without a head (not tracked) the screens stay where they are.
    void Update(bool wanted, bool head_valid, const Posef& head, float dt_s,
                unsigned smoothing_pct) {
        if (!wanted) {
            *this = {};
            return;
        }
        rigid = false;
        if (!head_valid) {
            return;
        }
        const bool jumped = on && Jumped(last_head, head);
        on = true;
        last_head = head;
        const float tau = TimeConstant(smoothing_pct);
        if (tau <= 0.0f || jumped) {
            at = head;
            rigid = tau <= 0.0f;
            return;
        }
        const float t = 1.0f - std::exp(-std::max(dt_s, 0.0f) / tau);
        at.orientation = Slerp(at.orientation, head.orientation, t);
        at.position = at.position + (head.position - at.position) * t;
    }

private:
    static bool Jumped(const Posef& from, const Posef& to) {
        const Quatf turn = Multiply(Conjugate(from.orientation), to.orientation);
        const float half = std::acos(std::min(std::abs(turn.w), 1.0f));
        return Length(to.position - from.position) > kJumpM ||
               2.0f * half * 57.29578f > kJumpDeg;
    }

    Posef last_head;
};

} // namespace FrameXr::Input
