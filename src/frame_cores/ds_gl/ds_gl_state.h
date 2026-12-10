// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

/**
 * Three sets of what OpenGL has bound and set (0, which is there from the start, 1 and 2), as three
 * contexts of one share group: for three of melonDS's renderers, which bind some of their uniform
 * buffers once, when they are made.
 */
namespace DsGl {

constexpr int kStates = 3;

/// The gl* calls go on in this state.
void UseState(int state);
/// Deletes what was made in the states 1 and 2 and is still there, and forgets them. State 0 is in
/// use after that.
void FreeState();

/// What is done to a shader's source before it is compiled, from here on. nullptr: nothing.
using ShaderPatch = void (*)(std::string& source);
void PatchShaders(ShaderPatch patch);

/// Whether a program can be made of these two, without a device. `log`: why not.
bool Compiles(const std::string& vertex, const std::string& fragment, std::string& log);

/// Vertex data read with each vertex on a 4 byte step: `stride` rounded up to 4. melonDS's 2D
/// sprite vertices are 6 and 10 bytes apart, so every other one starts 2 bytes off a 4 byte
/// boundary. Vulkan allows that; suspected (not confirmed) of being read wrong by Qualcomm's
/// driver on the VIVE XR Elite, where sprites draw as solid blocks at Internal Resolution 2x and
/// up. AZAHARFRAME_DS_GL_PAD_VERTICES=0 (environment or test-switches.txt) turns it off (to compare).
uint32_t PaddedStride(uint32_t stride);
/// The bytes PadVertices writes for `bytes` of vertex data `stride` bytes apart.
size_t PaddedSize(size_t bytes, uint32_t stride);
/// Copies vertex data `stride` bytes apart to `to` with each vertex PaddedStride(stride) apart,
/// the gaps zeroed (a last, partial vertex copied as far as it goes).
void PadVertices(const uint8_t* from, size_t bytes, uint32_t stride, uint8_t* to);

/// melonDS's sprite programs give the fragment shader the sprite's number as a flat int, next to the
/// coordinate in the sprite. Suspected (not confirmed) of the VIVE XR Elite's driver: it takes the
/// coordinate as flat too, so the sprite is one colour. This sends the number as a float, the same
/// at every vertex. True: both sources changed; the vertex shader's last line is then
/// `dsgl_SpriteIndex = float(fSpriteIndex);`. AZAHARFRAME_DS_GL_FLAT_INDEX=1 (environment or
/// test-switches.txt) leaves it flat (to compare).
bool UnflattenIndex(std::string& vertex, std::string& fragment);

} // namespace DsGl
