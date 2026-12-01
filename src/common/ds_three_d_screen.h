// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string_view>

// AzaharVR ds-follow3d: Primary Screen: 3D Screen (Settings::values.ds_primary_screen). A DS has
// one 3D engine, in 2D engine A, and the game chooses which screen engine A is shown on (POWCNT1
// bit 15, melonDS's GPU::ScreenSwap: true puts engine A on the top screen). The DS core watches it
// every frame and says which screen has the 3D picture; the XR side (frame_xr/input/ds_follow.h)
// puts that screen in the Primary slot. No melonDS, OpenXR or Qt here.
namespace Common::DsThreeD {

/// Which of the DS's screens has the 3D picture: not known yet (or on both, or none so far), the
/// top one, the bottom one.
enum class Screen : int8_t {
    Unknown = -1,
    Top = 0,
    Bottom = 1,
};

/// Whether engine A shows a 3D picture this frame: engine A is on (POWCNT1 bit 1), its display
/// mode is the normal one (DISPCNT bits 16-17 = 1: layers; 0 is off, 2 and 3 show VRAM or main
/// memory), BG0 is on and is the 3D layer (DISPCNT bits 8 and 3), and the 3D rendering engine is
/// on (POWCNT1 bit 2).
constexpr bool ShowsThreeD(uint32_t dispcnt_a, bool engine_a_on, bool rendering_on) {
    const bool layers = ((dispcnt_a >> 16) & 3u) == 1u;
    const bool bg0_is_3d = (dispcnt_a & (1u << 3)) != 0 && (dispcnt_a & (1u << 8)) != 0;
    return engine_a_on && rendering_on && layers && bg0_is_3d;
}

/// The 3D screen, frame by frame, without flicker: a new screen counts once engine A has shown 3D
/// on it for kHoldFrames frames in a row. Frames without 3D (fades, 2D menus, a boot logo) are
/// left out: they neither count nor break a run. A game that draws 3D on both screens (engine A
/// changes screen every frame and the other one shows a captured picture) never holds one screen,
/// so the answer stays what it was.
class Watch {
public:
    static constexpr int kHoldFrames = 3; ///< 50 ms at 60 frames a second

    /// After each emulated frame. `shows_3d`: ShowsThreeD. `a_on_top`: GPU::ScreenSwap.
    constexpr Screen Feed(bool shows_3d, bool a_on_top) {
        if (!shows_3d) {
            return stable_;
        }
        const Screen now = a_on_top ? Screen::Top : Screen::Bottom;
        if (now == stable_) {
            run_ = 0;
            return stable_;
        }
        if (now != candidate_) {
            candidate_ = now;
            run_ = 0;
        }
        if (++run_ >= kHoldFrames) {
            stable_ = now;
            run_ = 0;
        }
        return stable_;
    }

    constexpr Screen Stable() const {
        return stable_;
    }

    constexpr void Reset() {
        *this = Watch{};
    }

private:
    Screen stable_ = Screen::Unknown;
    Screen candidate_ = Screen::Unknown;
    int run_ = 0;
};

/// Between the DS core (emulation thread, every frame) and the XR thread.
struct Shared {
    std::atomic<Screen> screen{Screen::Unknown};
};

inline Shared& Get() {
    static Shared shared;
    return shared;
}

/// Games whose Primary Screen starts as 3D Screen (where the game has no value of its own and the
/// global one is still the default: citra_qt BootAltGame), by the cartridge header's game code.
/// Dragon Quest IX: Sentinels of the Starry Skies, codes as src/frame_cores/widescreen_index.cpp
/// lists them (TWiLight Menu++'s index): YDQE USA, YDQJ Japan, YDQP Europe.
inline constexpr std::array<std::string_view, 3> kThreeDScreenGames{"YDQE", "YDQJ", "YDQP"};

constexpr bool StartsOnThreeDScreen(std::string_view game_code) {
    for (const std::string_view code : kThreeDScreenGames) {
        if (code == game_code) {
            return true;
        }
    }
    return false;
}

} // namespace Common::DsThreeD
