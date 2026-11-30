// Copyright 2026 Azahar VR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <atomic>
#include "common/common_types.h"
#include "video_core/rasterizer_cache/surface_base.h"

/// Kid Icarus: Uprising fills the right eye's depth and then draws its eight glow targets over the
/// part of it the world was drawn into. What is left of the fill holds nothing there, yet it made the
/// cache read the depth back for each target (ValidateByReinterpretation), waiting for the GPU each
/// time, to be drawn over: half of a second's time at 2x on a Quest 2, 85 % at 3x.
namespace VideoCore::SpentFills {

/// ApplyPerProgramSettings: standalone headsets, that game.
inline std::atomic_bool g_on{false};

inline bool IsFor(u64 title_id) {
    return title_id == 0x0004000000030000 || title_id == 0x0004000000030100 ||
           title_id == 0x0004000000030200;
}

/// Whether a surface at `surface` holds nothing that is valid in `interval`.
inline bool Spent(const SurfaceInterval& interval, const SurfaceInterval& surface,
                  const SurfaceRegions& invalid) {
    return (SurfaceRegions{interval & surface} - invalid).empty();
}

} // namespace VideoCore::SpentFills
