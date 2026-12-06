// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <array>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "common/stereo_projection.h"
#include "video_core/vr_hud_spacing.h"
#include "video_core/vr_synthetic_stereo.h"

using Catch::Approx;
using namespace VideoCore::SyntheticStereo;

TEST_CASE("Phase 5: SyntheticStereo only engages on opted-in 1-eye 3DS games",
          "[video_core][synthetic_3d]") {
    CHECK_FALSE(ShouldEngage(false, 1, 50)); // opt-in off
    CHECK_FALSE(ShouldEngage(true, 2, 50));  // native 2-eye game -> never overridden
    CHECK_FALSE(ShouldEngage(true, 0, 50));  // no world draws
    CHECK_FALSE(ShouldEngage(true, 1, 0));   // 3D depth at 0%
    CHECK(ShouldEngage(true, 1, 50));        // opted-in 1-eye game with depth > 0
}

TEST_CASE("Phase 5: SyntheticStereo shifts 3D vertices, aligns secondary projections, protects HUD",
          "[video_core][synthetic_3d]") {
    Params left{};
    left.separation_ndc = SeparationFromDepthPct(100);
    left.convergence_w = 5.0f;
    left.hud_depth = 50;
    left.right_eye = false;

    Params right = left;
    right.right_eye = true;

    // 1. Vertex at convergence (w == 5.0) has zero stereo shift
    const VideoCore::HudSpacing::Clip at_conv{0.0f, 1.0f, 5.0f, 3.0f};
    CHECK(ApplyVertex(at_conv, left).y == Approx(1.0f));
    CHECK(ApplyVertex(at_conv, right).y == Approx(1.0f));

    // 2. Distant world vertex (w == 50.0 > convergence) shifts left in left eye, right in right eye
    const VideoCore::HudSpacing::Clip far_v{0.0f, 0.0f, 50.0f, 45.0f};
    const auto far_l = ApplyVertex(far_v, left);
    const auto far_r = ApplyVertex(far_v, right);
    CHECK(far_l.y < 0.0f);
    CHECK(far_r.y > 0.0f);
    CHECK(far_r.y == Approx(-far_l.y));

    // 3. 2D interior HUD vertex (w == 1.0) skips world parallax and gets independent HUD Depth
    const VideoCore::HudSpacing::Clip hud{0.2f, 0.4f, 1.0f, 0.0f};
    const auto hud_l = ApplyVertex(hud, left);
    const auto hud_r = ApplyVertex(hud, right);
    CHECK(hud_r.y - 0.4f == Approx(VideoCore::HudSpacing::kMaxHudDepthNdc));
    CHECK(hud_l.y - 0.4f == Approx(-VideoCore::HudSpacing::kMaxHudDepthNdc));

    // 4. Full-screen pass (|x| or |y| >= 0.999, w == 1.0) stays completely untouched
    const VideoCore::HudSpacing::Clip mask{1.0f, -1.0f, 1.0f, 0.0f};
    CHECK(ApplyVertex(mask, right).y == -1.0f);
    CHECK(ApplyVertex(mask, left).y == -1.0f);

    // 5. Secondary projection alignment via Common::StereoProjection::ProjectionLine
    Common::StereoProjection::ProjectionLine ref{};
    ref.valid = true;
    ref.a = 100.0 / 99.0;
    ref.b = -100.0 / 99.0; // near=1, far=100
    ref.w_min = 1.0;
    ref.w_max = 100.0;
    // Secondary weapon vertex at w=2.0 with z/w=0.9 (which maps to w ~= 9.0 in reference)
    const VideoCore::HudSpacing::Clip sec{0.0f, 0.0f, 2.0f, 1.8f};
    const auto sec_r = ApplyVertex(sec, right, &ref);
    CHECK(sec_r.y > 0.0f); // pushed behind convergence=5.0 because aligned w ~= 9.0 > 5.0
}

TEST_CASE("Phase 5: Packed stereo UV clamp prevents PostFX cross-eye seam bleed",
          "[video_core][synthetic_3d]") {
    constexpr uint32_t full_w = 800; // 400px per eye
    const float half_px = 0.5f / static_cast<float>(full_w);

    // Left eye strictly inside [half_px, 0.5 - half_px]
    CHECK(ClampPackedStereoU(0.0f, false, full_w) == Approx(half_px));
    CHECK(ClampPackedStereoU(0.5f, false, full_w) == Approx(0.5f - half_px));
    CHECK(ClampPackedStereoU(0.75f, false, full_w) == Approx(0.5f - half_px));

    // Right eye strictly inside [0.5 + half_px, 1.0 - half_px]
    CHECK(ClampPackedStereoU(0.25f, true, full_w) == Approx(0.5f + half_px));
    CHECK(ClampPackedStereoU(0.5f, true, full_w) == Approx(0.5f + half_px));
    CHECK(ClampPackedStereoU(1.0f, true, full_w) == Approx(1.0f - half_px));
}

TEST_CASE("Phase 5: AutoConvergence and ConvergencePresets track and cycle smoothly",
          "[video_core][synthetic_3d]") {
    AutoConvergence ac;
    ac.BeginFrame();
    for (float w : {4.0f, 8.0f, 16.0f, 32.0f, 64.0f, 1.0f}) { // 1.0 ignored as 2D
        ac.AddVertexW(w);
    }
    const float c1 = ac.EndFrame();
    CHECK(c1 > 2.0f);
    CHECK(c1 < 16.0f);

    ConvergencePresets presets;
    presets.Parse("0, 3, 6, 12");
    CHECK(presets.Current() == 0.0f);
    CHECK(presets.Next() == 3.0f);
    CHECK(presets.Next() == 6.0f);
    CHECK(presets.Next() == 12.0f);
    CHECK(presets.Next() == 0.0f);
}

// Next-gen 3D: Synthetic 3D's Depth Shift (vr_depth_shift.h)
#include "video_core/vr_depth_shift.h"

TEST_CASE("Depth Shift: far points shift fully, the convergence depth not at all, near points the "
          "other way",
          "[video_core][synthetic_3d]") {
    namespace DS = VideoCore::DepthShift;
    CHECK(DS::ShiftOf(0.0f, 0.2f) == 1.0f);              // the sky and the far plane
    CHECK(DS::ShiftOf(0.2f, 0.2f) == 0.0f);              // at the convergence depth
    CHECK(DS::ShiftOf(0.3f, 0.2f) < 0.0f);               // nearer: out of the screen
    CHECK(DS::ShiftOf(10.0f, 0.2f) == -DS::kNearLimit);  // held
    CHECK(DS::ShiftOf(0.5f, 0.0f) == 1.0f);              // the middle all sky: all far
    CHECK(DS::ShiftPixels(100, 400.0f) == Catch::Approx(8.8f));
    CHECK(DS::ShiftPixels(0, 400.0f) == 0.0f);
    CHECK(DS::ShiftPixels(250, 400.0f) == DS::ShiftPixels(100, 400.0f));
    // 2x vertical AA (e.g. Dragon Quest VIII: 480x400 -> 240x400): screen width still runs along Y
    // because the destination 3DS LCD rect is 240x400 (dst_h >= dst_w).
    CHECK(DS::ScreenWidthAlongY(960, 1600));
    CHECK(DS::ScreenWidthAlongY(240, 400));
    CHECK_FALSE(DS::ScreenWidthAlongY(400, 240));
}

TEST_CASE("Depth Shift: the sky's depth says which way the depth runs, mono screens only",
          "[video_core][synthetic_3d]") {
    namespace DS = VideoCore::DepthShift;
    CHECK_FALSE(DS::Reversed(1.0f));
    CHECK(DS::Reversed(0.0f));
    CHECK(DS::Nearness(1.0f, false) == 0.0f);
    CHECK(DS::Nearness(0.0f, true) == 0.0f);
    CHECK(DS::IsMono(0x18000000, 0));
    CHECK(DS::IsMono(0x18000000, 0x18000000));
    CHECK_FALSE(DS::IsMono(0x18000000, 0x18046500));
}

TEST_CASE("Synthetic 3D: layers stay flat, the subject at the screen", "[synthetic_3d]") {
    namespace DS = VideoCore::DepthShift;
    constexpr float tol = 1.0f / 65536.0f;
    CHECK(DS::IsLayer(1.0f, tol));                       // drawn at the near plane: a 2D layer
    CHECK_FALSE(DS::IsLayer(0.9f, tol));
    CHECK(DS::PixelShift(1.0f, 0.2f, tol) == 0.0f);      // text over the scene stays at the screen
    CHECK(DS::PixelShift(0.0f, 0.2f, tol) == 1.0f);      // the sky far
    const std::array<float, 5> middle{0.0f, 0.01f, 0.3f, 1.0f, 0.05f};
    CHECK(DS::NearestOf(middle, tol) == 0.3f);           // the nearest, not the layer or the sky
    const std::array<float, 3> empty{0.0f, 1.0f, 0.0f};
    CHECK(DS::NearestOf(empty, tol) == 0.0f);
}

TEST_CASE("Synthetic 3D: convergence eases and lets go of an empty middle", "[synthetic_3d]") {
    VideoCore::DepthShift::ConvergenceEase ease;
    CHECK(ease.Add(0.4f, true) == 0.4f);                 // the first at once
    const float eased = ease.Add(0.2f, true);
    CHECK(eased < 0.4f);
    CHECK(eased > 0.2f);                                 // then over frames
    for (int i = 0; i < VideoCore::DepthShift::ConvergenceEase::kEmptyFrames - 1; i++) {
        CHECK(ease.Add(0.0f, false) == eased);           // a moment of nothing: kept
    }
    CHECK(ease.Add(0.0f, false) == 0.0f);                // nothing for a while: let go
    CHECK(ease.Add(0.3f, true) == 0.3f);                 // a new scene at once
}

TEST_CASE("3D Convergence: opposite sideways moves, the right eye's right for farther",
          "[synthetic_3d]") {
    using VideoCore::HudSpacing::ConvergenceOffset;
    REQUIRE(ConvergenceOffset(0, 2.0f, true) == 0.0f);
    REQUIRE(ConvergenceOffset(50, 2.0f, true) == Catch::Approx(0.015f));
    REQUIRE(ConvergenceOffset(50, 2.0f, false) == Catch::Approx(-0.015f));
    REQUIRE(ConvergenceOffset(-50, 2.0f, true) == Catch::Approx(-0.015f));
    REQUIRE(ConvergenceOffset(25, 2.0f, true) == Catch::Approx(0.0075f));
    // beyond the range: clamped
    REQUIRE(ConvergenceOffset(100, 2.0f, true) == Catch::Approx(0.03f));
    REQUIRE(ConvergenceOffset(-100, 2.0f, false) == Catch::Approx(0.03f));
    REQUIRE(ConvergenceOffset(500, 2.0f, true) == Catch::Approx(0.03f));
}

TEST_CASE("Synthetic 3D: W-buffering linear depth produces true stereo pop and flat layers",
          "[video_core][synthetic_3d]") {
    namespace DS = VideoCore::DepthShift;
    // Linear eye depth u = z / far (e.g. Dragon Quest VIII: hero at u=0.01, midground at u_c=0.02,
    // town at u=0.05, distant hills at u=0.20, near-plane 2D layer at u=0.0).
    CHECK(DS::LinearDepth(0.02f, false) == Catch::Approx(0.02f));
    CHECK(DS::LinearDepth(0.98f, true) == Catch::Approx(0.02f));
    CHECK(DS::IsLayerW(0.0f));
    CHECK_FALSE(DS::IsLayerW(0.01f));
    CHECK(DS::PixelShiftW(0.0f, 0.02f) == 0.0f);                // 2D near layer stays flat
    CHECK(DS::ShiftOfW(0.02f, 0.02f) == Catch::Approx(0.0f));   // midground sits at screen plane
    CHECK(DS::ShiftOfW(0.01f, 0.02f) == Catch::Approx(-1.0f));  // hero pops cleanly out of screen
    CHECK(DS::ShiftOfW(0.004f, 0.02f) == Catch::Approx(-1.5f)); // very close clamped at -kNearLimit
    CHECK(DS::ShiftOfW(0.05f, 0.02f) == Catch::Approx(0.6f));   // buildings recede behind screen
    CHECK(DS::ShiftOfW(0.20f, 0.02f) == Catch::Approx(0.9f));   // hills deep in background
    CHECK(DS::ShiftOfW(0.05f, 0.0f) == 1.0f);                   // no convergence yet -> far
}
