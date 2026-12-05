// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <cmath>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "common/settings_transaction.h"
#include "common/stereo_projection.h"
#include "frame_cores/nds_depth.h"
#include "video_core/vr_hud_spacing.h"

using Catch::Approx;
using namespace Common::StereoProjection;

namespace {

// Standard perspective depth: z = f / (f - n) - (f * n) / ((f - n) * w)
std::vector<Sample> MakePerspectiveSamples(double near_z, double far_z,
                                           std::initializer_list<double> ws) {
    const double a = far_z / (far_z - near_z);
    const double b = -(far_z * near_z) / (far_z - near_z);
    std::vector<Sample> out;
    for (double w : ws) {
        out.push_back({w, a + b / w});
    }
    return out;
}

} // namespace

TEST_CASE("StereoProjection: RANSAC fits perspective line cleanly despite gross outliers",
          "[common][stereo_projection]") {
    const double near_z = 1.0;
    const double far_z = 100.0;
    const double expected_a = far_z / (far_z - near_z);
    const double expected_b = -(far_z * near_z) / (far_z - near_z);

    auto samples = MakePerspectiveSamples(near_z, far_z,
                                          {2.0, 4.0, 8.0, 12.0, 20.0, 35.0, 60.0, 90.0});
    // Inject 3 gross HUD / skybox outliers
    samples.push_back({1.0, 0.99});
    samples.push_back({5.0, 0.01});
    samples.push_back({50.0, 0.10});

    const ProjectionLine line = FitRansacLine(samples);
    REQUIRE(line.valid);
    CHECK(line.a == Approx(expected_a).margin(1e-4));
    CHECK(line.b == Approx(expected_b).margin(1e-3));
    CHECK(line.inliers == 8u);
}

TEST_CASE("StereoProjection: rejects orthographic and flat-Z polygons",
          "[common][stereo_projection]") {
    std::vector<Sample> ortho{{1.0, 0.2}, {1.0, 0.5}, {1.0, 0.8}};
    CHECK_FALSE(FitRansacLine(ortho).valid);

    std::vector<Sample> flat_z{{2.0, 0.5}, {10.0, 0.5}, {50.0, 0.5}};
    CHECK_FALSE(FitRansacLine(flat_z).valid);
}

TEST_CASE("StereoProjection: Tracker clusters multiple projections and aligns secondary passes",
          "[common][stereo_projection]") {
    // World projection: near=1, far=200 (10 draws)
    const auto world = MakePerspectiveSamples(1.0, 200.0, {2.0, 5.0, 15.0, 40.0, 120.0});
    // First-person weapon projection: near=0.1, far=10 (2 draws)
    const auto weapon = MakePerspectiveSamples(0.1, 10.0, {0.2, 0.5, 1.5, 4.0});

    Tracker tracker;
    tracker.BeginFrame();
    for (int i = 0; i < 10; ++i) {
        tracker.AddSamples(world, 1u);
    }
    for (int i = 0; i < 2; ++i) {
        tracker.AddSamples(weapon, 1u);
    }
    tracker.EndFrame();

    REQUIRE(tracker.Reference().valid);
    CHECK(tracker.ClusterCount() == 2u);

    // A world vertex stays untouched
    const double world_z = tracker.Reference().PredictZ(20.0);
    CHECK(tracker.AlignW(20.0, world_z) == Approx(20.0).margin(1e-4));

    // A weapon vertex drawn at weapon_w = 0.5 has z_weapon = 10/9.9 - 1/(9.9*0.5) = 0.8081.
    // Aligned into the world projection (near=1, far=200), z = 0.8081 corresponds to w ~= 5.1.
    const double weapon_z = 10.0 / 9.9 - (10.0 * 0.1) / (9.9 * 0.5);
    const double aligned_w = tracker.AlignW(0.5, weapon_z);
    CHECK(aligned_w > 4.0);
    CHECK(aligned_w < 6.5);
    CHECK(tracker.Reference().PredictZ(aligned_w) == Approx(weapon_z).margin(1e-3));

    // Multi-frame hold: survives a brief 2-frame fade/empty frame without dropping reference
    tracker.BeginFrame();
    tracker.EndFrame();
    CHECK(tracker.Reference().valid);
    tracker.BeginFrame();
    tracker.EndFrame();
    CHECK(tracker.Reference().valid);
    tracker.Reset();
    CHECK_FALSE(tracker.Reference().valid);
}

TEST_CASE("Phase 4: SettingsTransaction previews live and cleanly rolls back or commits",
          "[common][stereo_projection]") {
    int depth = 50;
    float conv = 4.0f;
    {
        Common::SettingsTransaction tx;
        tx.Preview(depth, 80);
        tx.Preview(depth, 95); // repeated edits preserve original 50
        tx.Preview(conv, 12.0f);
        CHECK(depth == 95);
        CHECK(conv == 12.0f);
        CHECK(tx.TrackedCount() == 2u);
        // Scope exits without Commit() -> automatic Rollback()
    }
    CHECK(depth == 50);
    CHECK(conv == 4.0f);

    {
        Common::SettingsTransaction tx;
        tx.Preview(depth, 75);
        tx.Commit();
    }
    CHECK(depth == 75);
}

TEST_CASE("Phase 4: Independent HUD Depth and 2nd-layer parallax for 3DS and DS",
          "[common][stereo_projection]") {
    using namespace VideoCore::HudSpacing;
    CHECK(HudDepthShiftNdc(0, false) == 0.0f);
    CHECK(HudDepthShiftNdc(0, true) == 0.0f);

    const float l = HudDepthShiftNdc(50, false, false);
    const float r = HudDepthShiftNdc(50, true, false);
    CHECK(r == Approx(kMaxHudDepthNdc));
    CHECK(l == Approx(-kMaxHudDepthNdc));

    // 2nd-layer HUD receives 60% stronger separation
    CHECK(HudDepthShiftNdc(50, true, true) == Approx(kMaxHudDepthNdc * 1.6f));

    // ApplyHudDepth shifts 2D interior HUD vertices, leaves 3D world & full-screen passes alone
    const Clip hud_in{0.2f, 0.5f, 1.0f, 0.0f};
    const Clip hud_moved = ApplyHudDepth(hud_in, r, false);
    CHECK(hud_moved.y == Approx(0.5f + r));
    CHECK(hud_moved.x == hud_in.x);

    const Clip fullscreen{1.0f, 1.0f, 1.0f, 0.0f};
    CHECK(ApplyHudDepth(fullscreen, r, false).y == 1.0f);

    const Clip world{2.0f, 3.0f, 10.0f, 5.0f};
    CHECK(ApplyHudDepth(world, r, false).y == 3.0f);

    // DS HUD Depth pixel shift
    CHECK(FrameCores::NdsDepth::HudDepthPixelShift(0) == 0);
    CHECK(FrameCores::NdsDepth::HudDepthPixelShift(50) == 6);
    CHECK(FrameCores::NdsDepth::HudDepthPixelShift(-50) == -6);
}
