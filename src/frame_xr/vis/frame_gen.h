// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Lossless Scaling Frame Generation (LSFG) runner for AzaharVR's projection screen pass.
#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "frame_xr/vis/frame_gen_logic.h"
#include "frame_xr/vis/proj_screen_layer.h"
#include "frame_xr/xr_includes.h"

namespace FrameXr {
class QueueLock;
}

namespace FrameXr::Vis {

class FrameGen {
public:
    FrameGen();
    ~FrameGen();

    FrameGen(const FrameGen&) = delete;
    FrameGen& operator=(const FrameGen&) = delete;

    void Init(vk::PhysicalDevice physical, vk::Device device, vk::Queue queue,
              uint32_t queue_family, QueueLock* queue_lock);

    /// Runs LSFG on `screens` (when mode != 0) and swaps `screens.eye[e].image` to the paced
    /// generated or held real frame in VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL.
    /// Safe to call every XR refresh; allocates nothing and does nothing when mode == 0.
    void Process(vk::CommandBuffer cb, ProjScreens& screens, int64_t now_ns, uint32_t mode,
                 uint32_t flow_pct, float display_hz = 0.0f);

    void Destroy();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace FrameXr::Vis
