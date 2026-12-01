// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR: how many xrEndFrame calls went out. On the Quest an image of a swapchain may only be
// waited for once the image released before it was in an xrEndFrame: with two releases between two
// xrEndFrames the three images come round to the one on view, and the runtime shows black
// ("xrWaitSwapchainImage: Missing previous frame submission, may result in blank frames").
//
// AzaharFrame frameblack: the rule for every runtime (the Frame's and PC SteamVR too, the Quest and
// the XR Elite as before): a screen's next image is acquired only after an xrEndFrame carried the
// one released before it, so a swapchain never has two releases between two xrEndFrames. The
// test switch AZAHARFRAME_XR_FRAME_ENDS=0 (live) turns it off for an A/B; the summary line counts
// the releases that came with no xrEndFrame since the one before, per screen, either way.

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

namespace FrameXr {

/// AzaharFrame frameblack: the test switch's name, and whether the rule is on for its value (on
/// unless "0").
inline constexpr const char* kFrameEndsSwitch = "AZAHARFRAME_XR_FRAME_ENDS";
inline bool FrameEndsOn(const std::optional<std::string>& value) {
    return !(value && *value == "0");
}
/// AzaharFrame frameblack: whether an acquire waits for an xrEndFrame after the last release: the
/// rule on, an image of this swapchain released before (and none acquired since), and xrEndFrames
/// still coming (a session running and not being ended: else the wait would only time out).
inline bool WaitsForEnd(bool on, bool has_image, bool acquired, bool running, bool detaching) {
    return on && has_image && !acquired && running && !detaching;
}
/// AzaharFrame frameblack: a release with no xrEndFrame since the one before it (`count_now`:
/// FrameEnds' count now; `released_at`: its count at the release before; `had_image`: there was
/// one).
inline bool ReleaseUnsent(bool had_image, uint64_t released_at, uint64_t count_now) {
    return had_image && count_now == released_at;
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

    /// An xrEndFrame went out.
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
