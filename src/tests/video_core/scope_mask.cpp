// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "video_core/scope_mask.h"

using Catch::Approx;
using VideoCore::ScopeMask::Factors;
using VideoCore::ScopeMask::Fit;

namespace {

struct V {
    float x, y, w;
};

/// Two quads side by side over +-up, +-across (parts of the screen), `off` to a side, at depth w.
std::array<V, 12> Mask(float up, float across, float w, float off = 0.0f) {
    std::array<V, 12> out{};
    std::size_t n = 0;
    for (const float side : {-1.0f, 0.0f}) {
        const float a0 = (side * across + off) * w, a1 = ((side + 1.0f) * across + off) * w;
        const float u = up * w;
        for (const V v :
             {V{-u, a0, w}, V{u, a0, w}, V{u, a1, w}, V{-u, a0, w}, V{u, a1, w}, V{-u, a1, w}}) {
            out[n++] = v;
        }
    }
    return out;
}

template <std::size_t N>
auto FitOf(const std::array<V, N>& v, Factors all) {
    return Fit(v.size(), [&](std::size_t i) { return v[i]; }, all);
}

} // namespace

TEST_CASE("ScopeMask: the binoculars cover the widened picture", "[video_core]") {
    // As the game draws them, and Immersive's factors
    for (const float off : {-0.02f, 0.0f, 0.02f}) { // the two eyes
        const auto f = FitOf(Mask(1.26f, 1.53f, 294.7f, off), {.up = 1.6f, .across = 1.5f});
        REQUIRE(f);
        CHECK(1.26f / f->up >= 1.0f);
        CHECK((1.53f - 0.02f) / f->across >= 1.0f);
        CHECK(f->across <= 0.87f * 1.53f);                            // no second pair of holes
        CHECK(f->across / f->up == Approx(1.5f / 1.6f).margin(0.03)); // their shape
    }
}

TEST_CASE("ScopeMask: never smaller or larger than the picture asks for", "[video_core]") {
    const auto mask = Mask(1.26f, 1.53f, 294.7f);
    const auto little = FitOf(mask, {.up = 1.1f, .across = 1.05f});
    REQUIRE(little);
    CHECK(little->up == Approx(1.1f));
    CHECK(little->across == Approx(1.05f));
    const auto wide = FitOf(mask, {.up = 1.0f, .across = 1.5f});
    REQUIRE(wide);
    CHECK(wide->up == Approx(1.0f));
    CHECK(wide->across <= 0.87f * 1.53f);
    const auto none = FitOf(mask, {});
    REQUIRE(none);
    CHECK(none->up == 1.0f);
    CHECK(none->across == 1.0f);
}

TEST_CASE("ScopeMask: other draws are not a mask", "[video_core]") {
    const Factors all{.up = 1.6f, .across = 1.5f};
    CHECK_FALSE(FitOf(Mask(0.5f, 0.5f, 294.7f), all));  // a picture on the screen
    CHECK_FALSE(FitOf(Mask(1.26f, 1.0f, 294.7f), all)); // not past its sides
    CHECK_FALSE(FitOf(Mask(1.26f, 1.53f, 1.0f), all));  // flat: keeps its place itself
    auto tilted = Mask(1.26f, 1.53f, 294.7f);
    tilted[3].w *= 1.5f;
    CHECK_FALSE(FitOf(tilted, all));
    const auto mask = Mask(1.26f, 1.53f, 294.7f);
    CHECK_FALSE(Fit(6, [&](std::size_t i) { return mask[i]; }, all));
}
