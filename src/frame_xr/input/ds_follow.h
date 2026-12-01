// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <cstdint>
#include <optional>

#include "common/ds_three_d_screen.h"

// AzaharVR ds-follow3d: DS games, Primary Screen (Settings::values.ds_primary_screen). With 3D
// Screen the screen that has the 3D picture (common/ds_three_d_screen.h, from the DS core) takes the
// Primary slot, through the same focus as Swap Screens (ScreenView::Follow). No OpenXR, Qt or
// emulator calls.
//
// Swap Screens still works: the player's swap lasts until the game moves its 3D picture to the
// other screen, which puts the 3D screen in the Primary slot again. A game that keeps its 3D
// where it is keeps the player's choice, also through frames without 3D.
namespace FrameXr::Input {

/// Settings::values.ds_primary_screen
enum class DsPrimaryScreen : uint32_t {
    Top = 0,    ///< the DS's top screen, as the 3DS's games have it (Swap Screens changes it)
    ThreeD = 1, ///< the screen with the 3D picture
};

class DsFollow {
public:
    using Screen = Common::DsThreeD::Screen;

    /// Each XR frame of a DS game in which focus may change (no screen held by a grip, no touch
    /// down; a frame left out keeps its change for the next one). `follow`: Primary Screen is 3D
    /// Screen. Returns the focus to take now (true: the bottom screen in the Primary slot), or
    /// nothing. Turning 3D Screen off puts the top screen back in the Primary slot.
    std::optional<bool> Update(bool follow, Screen screen) {
        if (!follow) {
            const bool was = following_;
            following_ = false;
            applied_ = Screen::Unknown;
            if (was) {
                return false;
            }
            return std::nullopt;
        }
        following_ = true;
        if (screen == Screen::Unknown || screen == applied_) {
            return std::nullopt;
        }
        applied_ = screen;
        return screen == Screen::Bottom;
    }

    /// A game ended.
    void Reset() {
        *this = DsFollow{};
    }

private:
    bool following_ = false;
    Screen applied_ = Screen::Unknown; ///< the 3D screen last put in the Primary slot
};

} // namespace FrameXr::Input
