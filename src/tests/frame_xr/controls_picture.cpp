// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <cstdlib>
#include <string>
#include <catch2/catch_test_macros.hpp>
#include <lodepng.h>
#include "frame_xr/input/default_bindings.h"
#include "frame_xr/vis/controls_picture.h"

using namespace FrameXr::Vis;
using FrameXr::Input::ControllerScheme;

TEST_CASE("Controls picture: the README's pictures for Quest and XR Elite only",
          "[frame_xr][ctlpng]") {
#if defined(AZAHARVR_PC) || defined(AZAHARVR_QUEST)
    const ControlsPicture* elite = ControlsPictureFor(ControllerScheme::Focus3);
    const ControlsPicture* quest = ControlsPictureFor(ControllerScheme::Touch);
    REQUIRE(elite != nullptr);
    REQUIRE(quest != nullptr);
    // controls-xr-elite.png is 1300 x 786; the card's empty margins are cut off
    CHECK(elite->width == 1161);
    CHECK(elite->height == 565);
    CHECK(elite->rgba.size() == std::size_t{1161} * 565 * 4);
    CHECK(ControlsPictureFor(ControllerScheme::Focus3) == elite); // decoded once
    CHECK(ControlsPictureFor(ControllerScheme::Index) == nullptr);
    CHECK(ControlsPictureFor(ControllerScheme::Frame) == nullptr);

    // Fitted into the Controls panel's room (1192 x 776): its shape kept, premultiplied
    const ControlsPicture fit = FitControlsPicture(*elite, 1192, 776);
    CHECK(fit.width == 1192);
    CHECK(fit.height == 580);
    for (std::size_t i = 0; i < fit.rgba.size(); i += 4) {
        REQUIRE(fit.rgba[i] <= fit.rgba[i + 3]);
    }
    if (const char* out = std::getenv("AZAHARVR_TEST_PICTURE_OUT"); out && *out) {
        lodepng::encode(std::string(out) + "/controls-picture-fit.png", fit.rgba,
                        static_cast<unsigned>(fit.width), static_cast<unsigned>(fit.height));
    }
#else
    CHECK(ControlsPictureFor(ControllerScheme::Focus3) == nullptr);
#endif
}
