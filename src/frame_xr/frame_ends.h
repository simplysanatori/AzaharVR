// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR: how many xrEndFrame calls went out. On the Quest an image of a swapchain may only be
// waited for once the image released before it was in an xrEndFrame: with two releases between two
// xrEndFrames the three images come round to the one on view, and the runtime shows black
// ("xrWaitSwapchainImage: Missing previous frame submission, may result in blank frames").

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace FrameXr {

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
