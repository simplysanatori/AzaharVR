// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <string>

/**
 * melonDS's two sprite programs (2DSpritePre: each sprite in its 64x64 cell of an atlas; 2DSprite:
 * from there to the screen), with the place in the sprite worked out of where the pixel is drawn.
 *
 * On the VIVE XR Elite (Adreno 650, driver 512.734) melonDS's own draw every sprite over 1x in one
 * colour, that of its centre. Which part of them its driver gets wrong is not known. These give the
 * same picture without what may be: the interpolated coordinate, the choice by bool of the flip and
 * the branch for rotated and scaled sprites. (Where a pixel of a rotated and scaled sprite, or of a
 * 128 wide capture, is right on the edge of two texels, it may be the other one.)
 */
namespace DsGl {

/// The uniform PositionSprites adds: pixels of the target for one of the DS's. Set at each draw.
inline constexpr const char* kSpriteScale = "dsgl_Scale";

/// 2DSpritePreFS. False: another shader, which stays as it is.
bool PositionSpriteAtlas(std::string& fragment);
/// 2DSpriteVS and 2DSpriteFS. False: other shaders, which stay as they are.
bool PositionSprites(std::string& vertex, std::string& fragment);

} // namespace DsGl
