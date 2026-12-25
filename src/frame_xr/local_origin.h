// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR pcfloor: PC runtimes whose LOCAL space begins on the floor.
//
// The screens, Azahar's window, the grip's sphere and the saved placements all take LOCAL's origin
// for the viewer's eyes, as OpenXR has it. On SteamVR LOCAL is the seated universe, and ALVR sets
// that one's zero to its raw tracking origin (ChaperoneUpdater.cpp), which is on the floor by
// default (read in ALVR's source). The whole scene was on the floor: an XR Elite streamed to
// SteamVR 2.19.6 had the head 0.7 to 1.1 m over LOCAL's origin in its logs. The frame loop then
// makes `local_space` this much higher (Runtime::LevelLocalSpace), so all of it is at the eyes
// again.
//
// Only the height: ALVR takes the heading and the place on the floor from the headset's own
// recentre, so they are right as they are (in the same logs the head was within 10 cm of the
// origin sideways). A heading of ours, added to that, would turn the scene away again at the next
// recentre that SteamVR does not tell of.
//
// PC only (Common::FrameProduct::kPc). Pure (unit-tested in src/tests/frame_xr/local_origin.cpp).

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace FrameXr {

/// LOCAL's origin is on the floor, by the head's height over it and, where the runtime has a STAGE
/// space, the origin's own height over that floor (metres). From 0.9 m the head alone says so:
/// with the origin at the eyes of someone sitting, standing up is less. (STAGE is not asked then:
/// VDXR's may be LOCAL less a set eye height, wherever LOCAL is.) From 0.5 m it may be either,
/// someone who stood up or someone low over an origin on the floor, and STAGE tells them apart: an
/// origin under 0.6 m is lower than anyone's eyes on a seat.
inline bool OriginOnFloor(float head_y, std::optional<float> origin_above_floor) {
    return head_y >= 0.9f ||
           (head_y > 0.5f && origin_above_floor.has_value() && *origin_above_floor < 0.6f);
}

/// How much higher than the runtime's LOCAL origin the scene's is. Measured at the first tracked
/// head pose of a session; unless that was at the scene's eye level already, once more when the
/// headset is worn (it may lie on a desk until then). After that it stays until the runtime moves
/// LOCAL.
class LocalOrigin {
public:
    /// The head already this near the scene's eye level: the scene stays where it is.
    static constexpr float kKeepM = 0.25f;
    /// Worn: for this long the head is level and at one height, and not as still as on a desk.
    static constexpr std::int64_t kWornNs = 1'000'000'000;
    static constexpr float kSteadyM = 0.1f;
    static constexpr float kStillM = 0.005f;
    static constexpr float kLevel = 0.7f;

    struct Head {
        std::int64_t time = 0;
        bool tracked = false;
        std::array<float, 3> at{}; ///< in LOCAL as the runtime has it
        float up = 1.0f;           ///< how upright: 1 level, 0 on its side or face down
        std::optional<float> origin_above_floor;
    };
    enum class Result : std::uint8_t {
        None,  ///< nothing decided this frame
        Stays, ///< measured: Raise() is as it was
        Moved, ///< measured: Raise() is new
    };

    /// LOCAL's origin is a new one from display time `from` on (a session began, the runtime
    /// recentred): measured again there. Raise() is as before until then.
    void Measure(std::int64_t from) {
        from_ = from;
        measuring_ = true;
        placed_ = false;
    }
    /// No more measuring, at `raise`.
    void Settle(float raise) {
        raise_ = raise;
        measuring_ = false;
    }
    bool Measuring() const {
        return measuring_;
    }
    float Raise() const {
        return raise_;
    }

    /// Once a frame while Measuring().
    Result Update(const Head& head) {
        if (!measuring_ || head.time < from_) {
            return Result::None;
        }
        if (!head.tracked) {
            watching_ = false;
            return Result::None;
        }
        if (!placed_) {
            placed_ = true;
            watching_ = false;
            // At the scene's eye level already: worn, and the origin where it should be. Standing
            // up or sitting down from here on is the player's, never a floor origin.
            measuring_ = std::abs(head.at[1] - raise_) >= kKeepM;
            const Result r = Place(head, false);
            floor_ = raise_ > 0.0f;
            return r;
        }
        if (!Worn(head)) {
            return Result::None;
        }
        measuring_ = false;
        return Place(head, floor_);
    }

private:
    /// `on_floor`: this LOCAL's origin was found on the floor already (only the height is new).
    Result Place(const Head& head, bool on_floor) {
        const float y = head.at[1], was = raise_;
        if (std::abs(y - was) >= kKeepM) {
            raise_ =
                on_floor || OriginOnFloor(y, head.origin_above_floor) ? std::max(y, 0.0f) : 0.0f;
        }
        return raise_ == was ? Result::Stays : Result::Moved;
    }

    bool Worn(const Head& head) {
        if (!watching_ || head.up < kLevel) {
            watching_ = head.up >= kLevel;
            since_ = head.time;
            low_ = high_ = head.at;
            return false;
        }
        float most = 0.0f;
        for (std::size_t i = 0; i < 3; i++) {
            low_[i] = std::min(low_[i], head.at[i]);
            high_[i] = std::max(high_[i], head.at[i]);
            most = std::max(most, high_[i] - low_[i]);
        }
        const bool steady = high_[1] - low_[1] <= kSteadyM;
        if (steady && head.time - since_ < kWornNs) {
            return false;
        }
        watching_ = false; // the next second, or done
        return steady && most > kStillM;
    }

    float raise_ = 0.0f;
    bool measuring_ = false;
    bool placed_ = false; ///< measured once since Measure
    bool floor_ = false;  ///< ...and its origin found on the floor
    std::int64_t from_ = 0;
    bool watching_ = false; ///< `since_`, `low_` and `high_` are a second under way
    std::int64_t since_ = 0;
    std::array<float, 3> low_{}, high_{};
};

} // namespace FrameXr
