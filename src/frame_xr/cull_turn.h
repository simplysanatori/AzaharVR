// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR dq8: what a game's own culling needs to see what Immersive mode draws: the turn the
// renderer gives the game's view (mode 3 multiplies it by the head's rotation, immersive.cpp
// FillInverseView, rasterizer_accelerated.cpp) and the margin it draws past the game's picture
// (Render Margin, or Horizontal and Vertical Scale as field of view). The XR thread publishes
// both each frame; a game fix reads them at each VBlank and hands them to the game's frustum.
// Shared by the built-in culling fixes (Dragon Quest VIII here; Super Mario 3D Land's lane has
// the same rotation math, to be moved onto this).

#pragma once

#include <array>
#include <cstdint>

namespace FrameXr::CullTurn {

/// A rotation for a game's view, row-major 3x3 (R[i][k] at 3i+k), multiplied in from the left
/// (V' = R V) as the renderer does: the identity leaves the view as it is.
using Turn = std::array<float, 9>;
inline constexpr Turn kNoTurn{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};

/// The renderer's mode 3 multiplies the game's view by inv_view's rotation part:
/// V' = R V, R[i][k] = inv_view[4k + i] (rasterizer_accelerated.cpp, translation zeroed).
Turn FromInverseView(const std::array<float, 16>& inv_view);

/// V' = R V on all four columns (V row-major 3x4, world to camera), each element a product then
/// two multiply-adds in this order, as the games' stubs compute it.
std::array<float, 12> TurnedView(const std::array<float, 12>& v, const Turn& r);

/// What the picture is drawn with now.
struct View {
    Turn turn = kNoTurn;
    float factor_x = 1.0f; ///< drawn this much wider across than the game's picture
    float factor_y = 1.0f; ///< and up and down
    bool turning = false;  ///< the picture turns with the head (mode 3)
    bool operator==(const View&) const = default;
};

/// Any thread (the XR thread, each frame): the margins drawn (1 without Immersive) and the
/// inverse view mode 3's renderer uses (nullptr when the picture doesn't turn with the head).
void Publish(float factor_x, float factor_y, const std::array<float, 16>* inv_view);

/// What Publish gave last, and how many times it was called (a count that stops: Flat, VR
/// stopped).
struct Published {
    View view;
    uint32_t count = 0;
};
Published Latest();

/// The view a game fix should use, one Step per VBlank. In VBlanks, not time, so a pause doesn't
/// drop it: none published for 120 VBlanks counts as no margin and no turn; and a view that
/// needs nothing (margin 1, not turning) counts after 60 VBlanks of it, so a state load
/// (Immersive off for a moment) doesn't take a fix out and put it back.
class Hold {
public:
    View Step(const Published& p);

private:
    uint32_t seen = 0;
    int quiet = 0;
    int idle = 0;
    View held;
};

/// Whether a view needs anything of the game's culling.
bool Needed(const View& v);

} // namespace FrameXr::CullTurn
