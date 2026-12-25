// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// A DS game drawn with Layer Depth over 1x on a headset that has fallen behind: the frames whose
// pictures nobody would see are drawn without the eyes' pictures, and not shown. Pure
// (src/tests/frame_cores/nds_stereo_tests.cpp).

#pragma once

#include <algorithm>
#include <optional>
#include <string>

namespace FrameCores::NdsDepth {

/**
 * Whether the coming frame is drawn without the eyes' pictures (StereoGl), decided once at line
 * 215, before its 3D, which is drawn ahead, and held through it.
 *
 * Measured on a Quest 2 (Dragon Quest IX at 2x, Layer Depth on, 2026-12): after a load the headset
 * can stay at 18-19 frames a second for good, each of its frames with about 3 game frames of GPU
 * work (the runtime's App about 25 ms against a 13.9 ms refresh), and 42 of the 60 pictures a
 * second drawn aside are replaced before they are shown (XrHandoff, Path::Spill). Most of a frame's
 * GPU work at 2x is the eyes'. So where a picture drawn aside is still waiting to be shown as the
 * next frame starts (`waiting`), that frame's eyes are left out and it is not shown: the waiting
 * one is, and the headset gets that frame's GPU time back. The game's own picture is drawn whole
 * in it, as in any frame without the eyes' pictures. Sound, speed, input and saves are the game's
 * as before.
 *
 *   - At most kMostInRow frames in a row, kMostBehind while the headset is behind.
 *   - Behind is when pictures keep waiting (`level`), not one now and then. `waiting` is known a
 *     frame late: as a frame starts the one before is drawn and not yet handed over. So while
 *     behind the frame after a drawn one is always left out, which leaves about one drawn for each
 *     the headset shows. With two the Quest 2 had 17 to 22 ms of work in each of its frames and
 *     stayed at 18 a second.
 *   - Not when `allowed` is false: the test switch off, no XR session showing the screens, paused,
 *     a frame run while paused, the frames hidden after a load, a renderer drawing ahead between
 *     frames, a game whose frames end without line 262.
 *   - Not in a game that captures: in a frame without the eyes' pictures a capture is the game's
 *     own picture (StereoGl::VBlank copies it to the eyes), which the eyes then show as one flat
 *     layer (motion blur, 3D on both screens). None while the game has asked for a capture of the
 *     coming frame (`capture_asked`, DISPCAPCNT bit 31 at line 215), nor for kAfterCapture frames
 *     after one that captured.
 */
struct SkipUnseen {
    static constexpr int kMostInRow = 2;
    static constexpr int kMostBehind = 4;
    static constexpr int kAfterCapture = 600; ///< 10 seconds
    static constexpr int kRise = 3;           ///< of `level`, for a frame with a picture waiting
    static constexpr int kBehind = 24;        ///< `level` from which the headset is behind
    static constexpr int kMostLevel = 48;

    int in_row = 0; ///< frames left out in a row, up to the one decided last
    int since_capture = kAfterCapture;
    int level = 0; ///< up with each picture waiting, down by one with each frame without

    constexpr bool Behind() const {
        return level >= kBehind;
    }

    /// At line 215, for the coming frame. `waiting()` is asked only when nothing else says no.
    template <typename Waiting>
    constexpr bool Decide(bool allowed, bool capture_asked, Waiting&& waiting) {
        if (!allowed || capture_asked || since_capture < kAfterCapture) {
            in_row = level = 0;
            return false;
        }
        const bool waits = waiting();
        level = waits ? std::min(level + kRise, kMostLevel) : std::max(level - 1, 0);
        const bool skip = in_row < (Behind() ? kMostBehind : kMostInRow) &&
                          (waits || (Behind() && in_row == 0));
        in_row = skip ? in_row + 1 : 0;
        return skip;
    }

    /// At line 192 of every frame: whether it captured.
    constexpr void NoteFrame(bool captured) {
        since_capture = captured ? 0 : std::min(since_capture + 1, kAfterCapture);
    }
};

#ifdef AZAHARVR_QUEST
inline constexpr bool kSkipUnseenDefault = true; ///< the standalone headsets
#else
inline constexpr bool kSkipUnseenDefault = false;
#endif

/// The test switch AZAHARFRAME_DS_SKIP_UNSEEN (live): "0" off, "1" on; anything else, or unset:
/// `fallback` (kSkipUnseenDefault).
inline constexpr const char* kSkipUnseenSwitch = "AZAHARFRAME_DS_SKIP_UNSEEN";
inline bool SkipUnseenOn(const std::optional<std::string>& value,
                         bool fallback = kSkipUnseenDefault) {
    if (value && *value == "0") {
        return false;
    }
    if (value && *value == "1") {
        return true;
    }
    return fallback;
}

} // namespace FrameCores::NdsDepth
