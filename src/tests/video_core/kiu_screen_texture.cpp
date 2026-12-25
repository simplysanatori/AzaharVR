// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR: a texture the game lays over its screen through its camera
// (video_core/kiu_screen_texture.h): the light over the Chapter 2 boss's scene.

#include <cmath>
#include <cstring>
#include <catch2/catch_test_macros.hpp>
#include "video_core/kiu_screen_texture.h"

namespace {

using VideoCore::KiuScreenTexture::Spread;

// That scene's registers as the game set them (European game): the projection 86 to 89, the view
// 90 to 92, the first texture matrix 11 to 13 and the plain second one 14 to 16.
constexpr float kProj[4][4] = {{0.0f, 2.9760f, 0.0f, 0.0f},
                               {-1.7856f, 0.0f, -0.0009f, 0.0f},
                               {0.0f, 0.0f, 1.0001f, 3.5002f},
                               {0.0f, 0.0f, -1.0f, 0.0f}};
constexpr float kView[3][4] = {{-0.0018f, -0.0012f, 1.0f, 0.0051f},
                               {-0.1116f, 0.9937f, 0.0010f, 0.0f},
                               {-0.9937f, -0.1116f, -0.0019f, 0.0f}};
constexpr float kLight[3][4] = {{0.4953f, 0.0547f, 0.8938f, 0.0f},
                                {0.3308f, 1.5345f, 0.0024f, 0.0f},
                                {0.9937f, 0.1116f, 0.0019f, 0.0f}};
constexpr float kPlain[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
constexpr float kAcross = 2.7f, kUp = 3.4f;

struct Matrix {
    float m[3][4];
    explicit Matrix(const float (&from)[3][4]) {
        std::memcpy(m, from, sizeof(m));
    }
    bool Same(const Matrix& o) const {
        return std::memcmp(m, o.m, sizeof(m)) == 0;
    }
};

/// Where a direction is on the game's picture: x across, y up, -1 to 1 over its frame.
void Place(const float (&d)[3], float& x, float& y) {
    float v[3];
    for (int i = 0; i < 3; ++i) {
        v[i] = kView[i][0] * d[0] + kView[i][1] * d[1] + kView[i][2] * d[2];
    }
    x = 1.7856f * v[0] / -v[2];
    y = 2.9760f * v[1] / -v[2];
}
void Uv(const Matrix& t, const float (&d)[3], float& u, float& v) {
    float r[3];
    for (int i = 0; i < 3; ++i) {
        r[i] = t.m[i][0] * d[0] + t.m[i][1] * d[1] + t.m[i][2] * d[2];
    }
    u = r[0] / r[2];
    v = r[1] / r[2];
}

constexpr float kLook[][3] = {
    {1.0f, 0.1f, 0.0f}, {1.0f, 0.3f, 0.5f}, {1.0f, -0.6f, -1.2f}, {1.0f, 1.0f, 1.4f}};

} // namespace

TEST_CASE("kiu screen texture: the light covers what is drawn, not the game's frame",
          "[video_core][kiu_screen_texture]") {
    const Matrix game{kLight};
    Matrix wide{kLight};
    REQUIRE(Spread(kProj, kView, kAcross, kUp, wide.m));
    for (const auto& d : kLook) {
        float x, y, u, v;
        Place(d, x, y);
        Uv(game, d, u, v); // the game's: once over its frame
        REQUIRE(std::abs(u - (0.5f + 0.5f * x)) < 0.003f);
        REQUIRE(std::abs(v - (0.5f + 0.5f * y)) < 0.003f);
        Uv(wide, d, u, v); // once over all that is drawn (the shader divides x and y so)
        REQUIRE(std::abs(u - (0.5f + 0.5f * x / kAcross)) < 0.003f);
        REQUIRE(std::abs(v - (0.5f + 0.5f * y / kUp)) < 0.003f);
    }
}

TEST_CASE("kiu screen texture: a picture kept on its side is one too",
          "[video_core][kiu_screen_texture]") {
    // u up and v across (the game's own buffers lie on their side), v the other way.
    Matrix side{kLight};
    for (int j = 0; j < 4; ++j) {
        side.m[0][j] = kLight[1][j];
        side.m[1][j] = kLight[2][j] - kLight[0][j];
    }
    REQUIRE(Spread(kProj, kView, kAcross, kUp, side.m));
    for (const auto& d : kLook) {
        float x, y, u, v;
        Place(d, x, y);
        Uv(side, d, u, v);
        REQUIRE(std::abs(u - (0.5f + 0.5f * y / kUp)) < 0.003f);
        REQUIRE(std::abs(v - (0.5f - 0.5f * x / kAcross)) < 0.003f);
    }
}

TEST_CASE("kiu screen texture: off until Kid Icarus's hooks turn it on",
          "[video_core][kiu_screen_texture]") {
    REQUIRE_FALSE(VideoCore::KiuScreenTexture::g_on.load());
}

TEST_CASE("kiu screen texture: nothing else is touched", "[video_core][kiu_screen_texture]") {
    const auto untouched = [](const float(&proj)[4][4], const float(&from)[3][4], float across,
                              float up) {
        const Matrix before{from};
        Matrix m{from};
        return !Spread(proj, kView, across, up, m.m) && m.Same(before);
    };
    REQUIRE(untouched(kProj, kPlain, kAcross, kUp)); // a mesh's own texture
    REQUIRE(untouched(kProj, kLight, 1.0f, 1.0f));   // nothing drawn past the frame
    // A scrolled one (the floor's second: twice as many, moved).
    constexpr float scrolled[3][4] = {{2, 0, 0, 0}, {0, 2, 0, -0.5525f}, {0, 0, 0, 0}};
    REQUIRE(untouched(kProj, scrolled, kAcross, kUp));
    // A light's camera: elsewhere, or as wide as another.
    constexpr float turned[3][4] = {
        {0.8938f, 0.0f, 0.5f, 0.0f}, {0.0f, 1.488f, 0.5f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}};
    REQUIRE(untouched(kProj, turned, kAcross, kUp));
    constexpr float wider[4][4] = {{0.0f, 2.5f, 0.0f, 0.0f},
                                   {-1.5f, 0.0f, 0.0f, 0.0f},
                                   {0.0f, 0.0f, 1.0f, 3.5f},
                                   {0.0f, 0.0f, -1.0f, 0.0f}};
    REQUIRE(untouched(wider, kLight, kAcross, kUp));
    // No camera in the registers, or no number.
    constexpr float none[4][4] = {};
    REQUIRE(untouched(none, kLight, kAcross, kUp));
    REQUIRE(untouched(kProj, kLight, std::nanf(""), kUp));
    float bad[3][4];
    std::memcpy(bad, kLight, sizeof(bad));
    bad[2][1] = std::nanf("");
    REQUIRE_FALSE(Spread(kProj, kView, kAcross, kUp, bad));
}
