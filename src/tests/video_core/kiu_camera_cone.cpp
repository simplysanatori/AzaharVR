// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR: the camera's cone of streaks in Angel's Aim (video_core/kiu_view_tap.h): hidden there
// unless AZAHARFRAME_KIU_HIDE_TRAILS=0, and which draws are the cone.

#include <catch2/catch_test_macros.hpp>
#include "video_core/kiu_view_tap.h"

namespace {

using VideoCore::Immersive::CameraConeDraw;
using VideoCore::Immersive::CameraConeHidden;
using VideoCore::Immersive::g_hide_camera_cone;

TEST_CASE("KiuCameraCone: hidden in Angel's Aim unless the switch is 0", "[video_core][kiu]") {
    CHECK(CameraConeHidden(true, nullptr));
    CHECK(CameraConeHidden(true, ""));
    CHECK(CameraConeHidden(true, "1"));
    CHECK_FALSE(CameraConeHidden(true, "0"));
    CHECK(CameraConeHidden(true, "00")); // only 0 itself
    CHECK_FALSE(CameraConeHidden(false, nullptr));
    CHECK_FALSE(CameraConeHidden(false, "1"));
    CHECK_FALSE(CameraConeHidden(false, "0"));
}

TEST_CASE("KiuCameraCone: the cone's two draws only, while hidden", "[video_core][kiu]") {
    g_hide_camera_cone.store(true);
    CHECK(CameraConeDraw(0x18402B00u, 128, 128, 12, 36, false)); // the dark one
    CHECK(CameraConeDraw(0x1843B080u, 64, 64, 1, 36, false));    // the bright one
    CHECK_FALSE(CameraConeDraw(0x18402B00u, 128, 128, 12, 36, true)); // depth tested
    CHECK_FALSE(CameraConeDraw(0x18402B00u, 128, 128, 12, 30, false));
    CHECK_FALSE(CameraConeDraw(0x18402B00u, 64, 64, 12, 36, false));
    CHECK_FALSE(CameraConeDraw(0x1843B080u, 64, 64, 12, 36, false));
    CHECK_FALSE(CameraConeDraw(0x18566480u, 256, 256, 12, 36, false));
    g_hide_camera_cone.store(false);
    CHECK_FALSE(CameraConeDraw(0x18402B00u, 128, 128, 12, 36, false));
    CHECK_FALSE(CameraConeDraw(0x1843B080u, 64, 64, 1, 36, false));
}

} // namespace
