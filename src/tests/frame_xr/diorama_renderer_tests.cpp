// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "common/diorama_layers.h"
#include "common/dynamic_depth_router.h"
#include "frame_xr/vis/diorama_picker.h"
#include "frame_xr/vis/diorama_renderer.h"
#include "frame_xr/vis/proj_path.h"
#include "frame_xr/vis/proj_screen.h"

using Catch::Approx;
using namespace Common::Diorama;
using namespace FrameXr::Vis;

TEST_CASE("Diorama: CurvedDioramaPoint matches ScreenPoint at z=0 and stays concentric",
          "[frame_xr][diorama]") {
    constexpr float width = 2.0f;
    constexpr float height = 1.2f;

    for (const float radius : {0.0f, 1.5f, 3.0f}) {
        for (const float u : {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f}) {
            for (const float v : {-1.0f, 0.0f, 1.0f}) {
                const auto p0 = CurvedDioramaPoint(u, v, width, height, radius, 0.0f);
                const auto sp = ScreenPoint(u, v, width, height, radius);
                CHECK(p0[0] == Approx(sp[0]).margin(1e-5f));
                CHECK(p0[1] == Approx(sp[1]).margin(1e-5f));
                CHECK(p0[2] == Approx(sp[2]).margin(1e-5f));

                // Deeper layers (z < 0) sit strictly farther behind the front plane
                const auto p_back = CurvedDioramaPoint(u, v, width, height, radius, -0.15f);
                if (radius == 0.0f) {
                    CHECK(p_back[2] == Approx(-0.15f));
                } else {
                    // Radial distance from cylinder center (0, y, radius) increases by |z_off|
                    const float d0 = std::hypot(p0[0], radius - p0[2]);
                    const float db = std::hypot(p_back[0], radius - p_back[2]);
                    CHECK(db - d0 == Approx(0.15f).margin(1e-4f));
                }
            }
        }
    }
}

TEST_CASE("Diorama: ComputeSpanMeters and LayerZOffsetMeters respect comfort caps and invert",
          "[frame_xr][diorama]") {
    CHECK(ComputeSpanMeters(0, 2.0f, 2.0f) == 0.0f);
    const float s1 = ComputeSpanMeters(1, 2.0f, 2.0f);
    const float s2 = ComputeSpanMeters(2, 2.0f, 2.0f);
    const float s3 = ComputeSpanMeters(3, 2.0f, 2.0f);
    const float s4 = ComputeSpanMeters(4, 2.0f, 2.0f);
    const float s5 = ComputeSpanMeters(5, 2.0f, 2.0f);
    const float s6 = ComputeSpanMeters(6, 2.0f, 2.0f);
    CHECK(s1 > 0.0f);
    CHECK(s2 > s1);
    CHECK(s3 > s2);
    CHECK(s4 > s3);
    CHECK(s5 > s4);
    CHECK(s6 > s5);
    // Upper levels stretch noticeably deeper than linear 0.04 * level * width
    CHECK(s6 > 2.0f * s3);
    // Comfort cap never exceeds 60% of viewing distance
    CHECK(ComputeSpanMeters(6, 10.0f, 1.0f) <= 0.601f);

    Config cfg{};
    cfg.depth_level = 3;
    LayerView hud{};
    hud.depth_norm = 0.0f;
    hud.layer_id = 5;
    LayerView bg{};
    bg.depth_norm = 1.0f;
    bg.layer_id = 0;

    CHECK(LayerZOffsetMeters(hud, cfg, s3) == Approx(0.0f));
    CHECK(LayerZOffsetMeters(bg, cfg, s3) == Approx(-s3));

    cfg.invert_depth = true;
    CHECK(LayerZOffsetMeters(hud, cfg, s3) == Approx(s3));
    CHECK(LayerZOffsetMeters(bg, cfg, s3) == Approx(0.0f));
}

TEST_CASE("Diorama: Mailbox publishes, swizzles BGRA, and snapshots cleanly",
          "[frame_xr][diorama]") {
    Mailbox box;
    CHECK_FALSE(box.HasFrame());

    std::vector<uint32_t> px_bgra(16, 0xFF112233u); // B=0x33, G=0x22, R=0x11, A=0xFF
    std::vector<uint16_t> owners(16, 7u);
    StackView sv{};
    sv.width = 4;
    sv.height = 4;
    sv.count = 2;
    sv.layers[0] = {px_bgra.data(), owners.data(), 4, 4, 4, true, 1.0f, 0, true, false, false};
    sv.layers[1] = {px_bgra.data(), nullptr, 4, 4, 4, false, 0.0f, 1, false, true, false};

    box.Publish(sv);
    REQUIRE(box.HasFrame());

    OwnedStack snap{};
    REQUIRE(box.Snapshot(snap));
    CHECK(snap.width == 4u);
    CHECK(snap.height == 4u);
    CHECK(snap.count == 2u);
    CHECK(snap.layers[0].pixels[0] == 0xFF332211u); // swizzled BGRA -> RGBA
    CHECK(snap.layers[1].pixels[0] == 0xFF112233u); // untouched RGBA
    REQUIRE(snap.layers[0].owners.size() == 16u);
    CHECK(snap.layers[0].owners[0] == 7u);
    CHECK(snap.layers[1].owners.empty());

    box.Clear();
    CHECK_FALSE(box.HasFrame());
}

TEST_CASE("Diorama: PathChoice routes Diorama into existing projection pass (0 extra XR layers)",
          "[frame_xr][diorama]") {
    PathChoice choice;
    PathInputs in{};
    in.game_on_view = true;
    in.full_mode = false; // Normal non-Full view on GBA/GB/DS
    in.diorama = false;
    CHECK_FALSE(choice.Next(in));
    CHECK(choice.Why() == PathWhy::NotFull);

    in.diorama = true;
    CHECK(choice.Next(in));
    CHECK(choice.Why() == PathWhy::Diorama);
}

TEST_CASE("Diorama: See-Through Sky skips backdrop and Slices scales GPU instance count",
          "[frame_xr][diorama]") {
    OwnedLayer backdrop{};
    backdrop.is_backdrop = true;
    OwnedLayer sprites{};
    sprites.is_sprite = true;
    OwnedLayer hud{};
    hud.is_hud = true;

    Config cfg{};
    cfg.see_through_sky = true;
    cfg.volume = VolumeMode::Slices;
    cfg.slice_count = 4;

    CHECK(DioramaSkipLayer(backdrop, cfg));
    CHECK_FALSE(DioramaSkipLayer(sprites, cfg));
    CHECK(DioramaInstanceCount(sprites, cfg) == 5u);
    CHECK(DioramaInstanceCount(hud, cfg) == 1u);
    CHECK(DioramaInstanceCount(backdrop, cfg) == 1u);
    OwnedLayer map{}; // a scene layer: one plane (slices double its edges)
    CHECK(DioramaInstanceCount(map, cfg) == 1u);
}

TEST_CASE("Diorama: BuildExtrudedWallVertices generates 4 walls for an isolated opaque pixel",
          "[frame_xr][diorama]") {
    OwnedLayer layer{};
    layer.pixels.assign(9, 0u);
    layer.pixels[4] = 0xFF88CCFFu; // center pixel of 3x3 grid

    const auto verts = BuildExtrudedWallVertices(layer, 3, 3, 1.0f, 1.0f, 0.0f, -0.05f, 0.01f, 2);
    // 4 boundary edges * 6 vertices per quad = 24 vertices
    REQUIRE(verts.size() == 24u);
    for (const auto& v : verts) {
        CHECK(v.layer == 2.0f);
        CHECK((v.z == Approx(-0.05f) || v.z == Approx(-0.06f)));
    }
}

TEST_CASE("Phase 3: DynamicDepthRouter classifies HUD, DeepScene, Y-Sort sprites, and hysteresis",
          "[frame_xr][diorama]") {
    OwnedStack stack{};
    stack.width = 40;
    stack.height = 40;
    stack.count = 3;

    // Layer 0: dense full-frame playfield
    stack.layers[0].pixels.assign(1600, 0xFF336699u);
    stack.layers[0].layer_id = 0;
    stack.layers[0].depth_norm = 0.8f;

    // Layer 1: sprite near bottom of screen (high bottom_y -> steps closer in TopDownYSort)
    stack.layers[1].pixels.assign(1600, 0u);
    for (uint32_t y = 32; y < 38; ++y) {
        for (uint32_t x = 18; x < 24; ++x) {
            stack.layers[1].pixels[y * 40 + x] = 0xFF22CC44u;
        }
    }
    stack.layers[1].is_sprite = true;
    stack.layers[1].layer_id = 1;
    stack.layers[1].depth_norm = 0.4f;

    // Layer 2: sparse HUD scattered in top-left and bottom-right corners (high sparsity)
    stack.layers[2].pixels.assign(1600, 0u);
    for (uint32_t y = 1; y < 4; ++y) {
        for (uint32_t x = 1; x < 5; ++x) {
            stack.layers[2].pixels[y * 40 + x] = 0xFFFFFFFFu;
        }
    }
    for (uint32_t y = 36; y < 39; ++y) {
        for (uint32_t x = 34; x < 39; ++x) {
            stack.layers[2].pixels[y * 40 + x] = 0xFFFFFFFFu;
        }
    }
    stack.layers[2].layer_id = 2;
    stack.layers[2].depth_norm = 0.2f;

    DynamicDepthRouter router;
    const auto b_low = router.Update(stack, AutoDepthMode::TopDownYSort);
    CHECK(router.RoleOf(0) == LayerRole::DeepScene);
    CHECK(router.RoleOf(1) == LayerRole::ActorSprite);
    CHECK(router.RoleOf(2) == LayerRole::HudOverlay);
    CHECK(b_low[0] > 0.0f);  // dense playfield pushed deeper
    CHECK(b_low[2] < 0.0f);  // sparse HUD pulled closer
    // The sprite stays on the playfield behind it: same push, wherever it is on screen
    CHECK(b_low[1] == b_low[0]);

    stack.layers[1].pixels.assign(1600, 0u);
    for (uint32_t y = 2; y < 8; ++y) {
        for (uint32_t x = 18; x < 24; ++x) {
            stack.layers[1].pixels[y * 40 + x] = 0xFF22CC44u;
        }
    }
    DynamicDepthRouter router_top;
    const auto b_high = router_top.Update(stack, AutoDepthMode::TopDownYSort);
    CHECK(b_high[1] == b_high[0]);

    // Ambilight edge sampling picks up the border color (0xFF336699 -> R=0x99, G=0x66, B=0x33)
    const auto amb = SampleAmbilightEdge(stack);
    CHECK(amb[0] == Approx(0x99 / 255.0f).margin(0.05f));
    CHECK(amb[1] == Approx(0x66 / 255.0f).margin(0.05f));
    CHECK(amb[2] == Approx(0x33 / 255.0f).margin(0.05f));
}

TEST_CASE("Phase 3: VR Laser Layer Picker hits topmost layer, nudges depth, and saves profile",
          "[frame_xr][diorama]") {
    OwnedStack stack{};
    stack.width = 10;
    stack.height = 10;
    stack.count = 2;

    stack.layers[0].pixels.assign(100, 0xFF112233u);
    stack.layers[0].owners.assign(100, 15u);
    stack.layers[0].layer_id = 0;
    stack.layers[0].is_backdrop = true;

    stack.layers[1].pixels.assign(100, 0u);
    stack.layers[1].owners.assign(100, kOwnerNone);
    stack.layers[1].pixels[55] = 0xFFFF00FFu; // (x=5, y=5)
    stack.layers[1].owners[55] = 9u;
    stack.layers[1].layer_id = 4;

    // Pointing at (0.55, 0.55) hits foreground sprite layer (owner 9)
    const auto hit_fg = PickDioramaLayer(stack, 0.55f, 0.55f, false);
    REQUIRE(hit_fg.hit);
    CHECK(hit_fg.layer_id == 4u);
    CHECK(hit_fg.owner_id == 9u);

    // Pointing at corner hits backdrop (owner 15), unless See-Through Sky skips backdrop
    const auto hit_bg = PickDioramaLayer(stack, 0.1f, 0.1f, false);
    REQUIRE(hit_bg.hit);
    CHECK(hit_bg.layer_id == 0u);
    CHECK_FALSE(PickDioramaLayer(stack, 0.1f, 0.1f, true).hit);

    DioramaPicker picker;
    std::array<float, kMaxLayers> biases{};
    picker.Hover(stack, 0.55f, 0.55f, false);
    picker.SetLocked(true);
    CHECK(picker.IsLocked());
    // Inside deadzone -> unchanged
    CHECK(picker.NudgeDepth(0.10f, 1.0f, biases) == 0.0f);
    // Push forward -> positive bias, clamped at kMaxBias
    CHECK(picker.NudgeDepth(1.0f, 0.5f, biases) > 0.1f);
    CHECK(picker.NudgeDepth(1.0f, 5.0f, biases) == Approx(DioramaPicker::kMaxBias));
    DioramaPicker::ResetBiases(biases);
    CHECK(biases[4] == 0.0f);

    // Profile disk persistence roundtrip
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = std::filesystem::temp_directory_path() /
                      ("azvr_diorama_profile_" + std::to_string(stamp) + ".ini");
    DioramaProfile saved{};
    saved.style = StereoStyle::Diorama3D;
    saved.volume = VolumeMode::BasRelief;
    saved.auto_depth = AutoDepthMode::TopDownYSort;
    saved.invert_depth = true;
    saved.layer_bias[4] = -0.25f;
    REQUIRE(DioramaPicker::SaveProfile(path, saved));

    DioramaProfile loaded{};
    REQUIRE(DioramaPicker::LoadProfile(path, loaded));
    CHECK(loaded.style == saved.style);
    CHECK(loaded.volume == saved.volume);
    CHECK(loaded.auto_depth == saved.auto_depth);
    CHECK(loaded.invert_depth == saved.invert_depth);
    CHECK(loaded.layer_bias[4] == Approx(-0.25f));
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

TEST_CASE("Diorama window box: every layer fills the screen's frame from the middle",
          "[diorama]") {
    using FrameXr::Vis::DioramaWindowScale;
    const float d = 1.5f;
    CHECK(DioramaWindowScale(0.0f, d) == Catch::Approx(1.0f));
    // 0.3 m behind the screen: 1.2x as big, so it spans the same angle.
    CHECK(DioramaWindowScale(-0.3f, d) == Catch::Approx(1.2f));
    // In front (Invert Depth): smaller.
    CHECK(DioramaWindowScale(0.3f, d) == Catch::Approx(0.8f));
    // No distance yet: unscaled.
    CHECK(DioramaWindowScale(-0.3f, 0.0f) == Catch::Approx(1.0f));
}
