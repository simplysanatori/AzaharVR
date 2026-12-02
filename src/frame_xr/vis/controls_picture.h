// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR ctlpng: the Controls pictures of docs/images (controls-quest.png, controls-xr-elite.png,
// the README's) built into the PC and Quest programs, for the Controls tab's In Game page and the
// Controls panel in a game when there are no models to draw these controllers from (the Quest
// and XR Elite headsets: no SteamVR on them).

#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include "frame_xr/menu/md3.h"
#include "frame_xr/vis/controller_diagram.h"

namespace FrameXr::Vis {

struct ControlsPicture {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba; ///< straight alpha, rows top down
};

/// The picture of `scheme`'s controllers (Touch, Focus 3), decoded the first time it is asked
/// for; nullptr for the others or in the Frame's program.
const ControlsPicture* ControlsPictureFor(ControllerScheme scheme);

/// The test switch AZAHARFRAME_CONTROLS_PICTURE=1: the picture even where models are found (to
/// see it on a headset that has them).
bool ForceControlsPicture();

/// The Controls tab's In Game page: `picture` as large as fits in `area`, in its middle.
inline void DrawControlsPicture(Menu::Kit& kit, const Menu::Rect& area,
                                const ControlsPicture& picture) {
    const float scale =
        std::min((area.x1 - area.x0) / picture.width, (area.y1 - area.y0) / picture.height);
    const float w = picture.width * scale, h = picture.height * scale;
    const float x0 = (area.x0 + area.x1 - w) * 0.5f, y0 = (area.y0 + area.y1 - h) * 0.5f;
    kit.Image(picture.rgba.data(), picture.width, picture.height, {x0, y0, x0 + w, y0 + h});
}

/// `picture` scaled to fit in `width` x `height` (its shape kept, averaged), premultiplied.
ControlsPicture FitControlsPicture(const ControlsPicture& picture, int width, int height);

} // namespace FrameXr::Vis
