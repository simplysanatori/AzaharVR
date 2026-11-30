// Copyright 2026 Azahar VR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <array>
#include <atomic>
#include <cstddef>

// AzaharVR: the display rates a standalone headset's player can choose (vr_refresh_rate).
namespace FrameXr::RefreshRate {

inline constexpr std::array<int, 3> kHz{72, 90, 120};

/// Bit i: the headset offers kHz[i].
template <class Rates>
unsigned Mask(const Rates& offered) {
    unsigned mask = 0;
    for (const float hz : offered) {
        for (std::size_t i = 0; i < kHz.size(); i++) {
            if (hz > static_cast<float>(kHz[i]) - 1.0f && hz < static_cast<float>(kHz[i]) + 1.0f) {
                mask |= 1u << i;
            }
        }
    }
    return mask;
}

/// A choice to make: two rates or more.
constexpr bool Shown(unsigned mask) {
    return (mask & (mask - 1)) != 0;
}

/// The rate of choice `index` (the offered ones, lowest first); 0: none offered.
constexpr int HzOf(unsigned mask, int index) {
    int hz = 0;
    for (std::size_t i = 0; i < kHz.size(); i++) {
        if ((mask & (1u << i)) != 0) {
            hz = kHz[i];
            if (index-- <= 0) {
                return hz;
            }
        }
    }
    return hz;
}

/// The choice the setting means: the highest offered up to it, else the lowest.
constexpr int IndexOf(unsigned mask, int setting_hz) {
    int index = 0;
    int at = 0;
    for (std::size_t i = 0; i < kHz.size(); i++) {
        if ((mask & (1u << i)) != 0) {
            if (kHz[i] <= setting_hz) {
                index = at;
            }
            at++;
        }
    }
    return index;
}

/// The rate to ask for; 0: leave it.
constexpr int Wanted(unsigned mask, int setting_hz) {
    return HzOf(mask, IndexOf(mask, setting_hz));
}

/// What the running session offers (standalone headsets; else 0).
inline std::atomic<unsigned> g_offered{0};

} // namespace FrameXr::RefreshRate
