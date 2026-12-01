// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR: how many xrEndFrame calls went out. On the Quest an image of a swapchain may only be
// waited for once the image released before it was in an xrEndFrame: with two releases between two
// xrEndFrames the three images come round to the one on view, and the runtime shows black
// ("xrWaitSwapchainImage: Missing previous frame submission, may result in blank frames").
//
// AzaharFrame frameblack: on every runtime now, in one of two strengths (the test switch
// AZAHARFRAME_XR_FRAME_ENDS, live):
//   - 1, one release an xrEndFrame (the standalone headsets' default, as before: proven there): a
//     screen's next image only after an xrEndFrame carried the one released before it;
//   - 2, never the image on view (every other product's default): a wait only when the next
//     image would be the one on view, i.e. the swapchain's images less one released with no
//     xrEndFrame since (two of three). On the desktop mock the first drew 50 of 60 game frames a
//     second aside and copied them in (the next game frame comes before the next xrEndFrame), a
//     full extra copy a frame on a GPU that is already the limit; the second waits only where
//     the first would have mattered;
//   - 0, off.
// The summary line counts the releases with no xrEndFrame since the one before, per screen.
//
// Every xrEndFrame counts, also a failed one or one that did not carry the screen (no layers,
// the screen hidden): a proxy for "an xrEndFrame carried this swapchain's last image". Counting
// only those would make a screen the runtime holds no image of (hidden, a menu, a failed end)
// wait out the 40 ms on every acquire for nothing; where the screen is carried, every
// successful xrEndFrame carries its last release.

#pragma once

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

namespace FrameXr {

/// AzaharFrame frameblack: the test switch and its strengths (FrameEndsFrom).
inline constexpr const char* kFrameEndsSwitch = "AZAHARFRAME_XR_FRAME_ENDS";
enum class FrameEndsMode { Off, OnView, OneRelease };
#ifdef AZAHARVR_QUEST
inline constexpr FrameEndsMode kFrameEndsDefault = FrameEndsMode::OneRelease;
#else
inline constexpr FrameEndsMode kFrameEndsDefault = FrameEndsMode::OnView;
#endif
inline FrameEndsMode FrameEndsFrom(const std::optional<std::string>& value,
                                   FrameEndsMode fallback = kFrameEndsDefault) {
    if (value && *value == "0") {
        return FrameEndsMode::Off;
    }
    if (value && *value == "1") {
        return FrameEndsMode::OneRelease;
    }
    if (value && *value == "2") {
        return FrameEndsMode::OnView;
    }
    return fallback;
}
inline const char* FrameEndsName(FrameEndsMode mode) {
    return mode == FrameEndsMode::Off          ? "0, off"
           : mode == FrameEndsMode::OneRelease ? "1, one release an xrEndFrame"
                                               : "2, never the image on view";
}
/// AzaharFrame frameblack: whether an acquire waits for an xrEndFrame after the last release: an
/// image of this swapchain released before (and none acquired since), xrEndFrames still coming (a
/// session running and not being ended: else the wait would only time out), and `unsent`
/// releases with no xrEndFrame since (UnsentNow) at the mode's count: one, or the swapchain's
/// `images` less one (the next image would be the one on view).
inline bool WaitsForEnd(FrameEndsMode mode, bool has_image, bool acquired, bool running,
                        bool detaching, uint32_t unsent, std::size_t images) {
    if (mode == FrameEndsMode::Off || !has_image || acquired || !running || detaching) {
        return false;
    }
    const uint32_t need =
        mode == FrameEndsMode::OneRelease
            ? 1u
            : static_cast<uint32_t>(std::max<std::size_t>(images, 2) - 1);
    return unsent >= need;
}
/// AzaharFrame frameblack: a release with no xrEndFrame since the one before it (`count_now`:
/// FrameEnds' count now; `released_at`: its count at the release before; `had_image`: there was
/// one).
inline bool ReleaseUnsent(bool had_image, uint64_t released_at, uint64_t count_now) {
    return had_image && count_now == released_at;
}
/// AzaharFrame frameblack: the releases with no xrEndFrame since, now: `run` (the releases in a
/// row with none between them, as of the last) while no xrEndFrame came after the last release.
inline uint32_t UnsentNow(uint32_t run, uint64_t released_at, uint64_t count_now) {
    return count_now == released_at ? run : 0;
}

class FrameEnds {
public:
    static FrameEnds& Get() {
        static FrameEnds ends;
        return ends;
    }

    /// The xrEndFrames so far.
    std::uint64_t Count() {
        std::scoped_lock lock{mutex};
        return count;
    }

    /// An xrEndFrame was called (any: the proxy above).
    void Note() {
        {
            std::scoped_lock lock{mutex};
            ++count;
        }
        cv.notify_all();
    }

    /// Waits until an xrEndFrame went out after `seen` (Count() at the release); false after
    /// `most` without one (the session is not running).
    bool WaitAfter(std::uint64_t seen, std::chrono::milliseconds most) {
        std::unique_lock lock{mutex};
        return cv.wait_for(lock, most, [&] { return count > seen; });
    }

private:
    std::mutex mutex;
    std::condition_variable cv;
    std::uint64_t count = 0;
};

} // namespace FrameXr
