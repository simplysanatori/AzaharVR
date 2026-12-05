// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <cmath>
#include <cstring>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "common/diorama_layers.h"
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
    CHECK(s1 > 0.0f);
    CHECK(s2 > s1);
    CHECK(s3 >= s2);
    // Comfort cap never exceeds 35% of viewing distance
    CHECK(ComputeSpanMeters(6, 10.0f, 1.0f) <= 0.351f);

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
