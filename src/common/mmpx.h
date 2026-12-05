// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#pragma once

#include <cstdint>
#include <vector>

namespace Common {

/// MMPX 2x (McGuire & Gagiu 2021) on the CPU: the same rules as the Texture Filter's MMPX shader
/// (host_shaders/texture_filtering/mmpx.frag), for pictures drawn outside it (the 3D Diorama's
/// layers). `src` is `w` x `h` RGBA8888; `dst` becomes 2w x 2h. Transparent pixels are a colour
/// like any other, so sprite edges stay where they were.
void Mmpx2x(const uint32_t* src, uint32_t w, uint32_t h, std::vector<uint32_t>& dst);

} // namespace Common
