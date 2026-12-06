// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.

// PokeDaisy 3DS Companion: the cart readers that need no game files.

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <vector>

#include "frame_xr/input/pokedaisy_3ds_romfs.h"

namespace PD = FrameXr::Input::PokeDaisy3ds;

namespace {
std::vector<uint8_t> Lz(std::initializer_list<uint8_t> bytes) {
    return std::vector<uint8_t>(bytes);
}
std::string Str(const std::vector<uint8_t>& v) {
    return std::string(v.begin(), v.end());
}
} // namespace

TEST_CASE("PokeDaisy 3DS: LZ10 and LZ11 decompress", "[pokedaisy3ds]") {
    // "ABC", then 6 bytes 3 back
    CHECK(Str(PD::DecompressLz(Lz({0x10, 9, 0, 0, 0x10, 'A', 'B', 'C', 0x30, 0x02}))) ==
          "ABCABCABC");
    CHECK(Str(PD::DecompressLz(Lz({0x11, 9, 0, 0, 0x10, 'A', 'B', 'C', 0x50, 0x02}))) ==
          "ABCABCABC");
    // LZ11's three-byte form: 19 bytes 1 back
    CHECK(Str(PD::DecompressLz(Lz({0x11, 20, 0, 0, 0x40, 'A', 0x00, 0x20, 0x00}))) ==
          std::string(20, 'A'));
    // MaybeUnlz leaves what isn't LZ11 as it is
    const auto plain = Lz({'x', 'y'});
    CHECK(PD::MaybeUnlz(plain) == plain);
}

TEST_CASE("PokeDaisy 3DS: broken LZ gives nothing", "[pokedaisy3ds]") {
    CHECK(PD::DecompressLz(Lz({0x12, 4, 0, 0, 0})).empty());               // not LZ
    CHECK(PD::DecompressLz(Lz({0x10, 4, 0, 0, 0x80, 0x00, 0x05})).empty()); // back before the start
    CHECK(PD::DecompressLz(Lz({0x11, 9, 0, 0, 0x00, 'A'})).empty());        // cut short
    CHECK(PD::DecompressLz(Lz({0x11})).empty());
}

TEST_CASE("PokeDaisy 3DS: type chart", "[pokedaisy3ds]") {
    constexpr uint8_t kNormal = 0, kFlying = 2, kGround = 4, kRock = 5, kGhost = 7, kFire = 9,
                      kWater = 10, kGrass = 11, kElectric = 12;
    CHECK(PD::kTypeNames[kFire] == "Fire");
    CHECK(PD::TypeMultiplierPct(kFire, kGrass, kGrass) == 200);
    CHECK(PD::TypeMultiplierPct(kWater, kFire, kFire) == 200);
    CHECK(PD::TypeMultiplierPct(kNormal, kGhost, kGhost) == 0);
    CHECK(PD::TypeMultiplierPct(kGround, kFlying, kFlying) == 0);
    CHECK(PD::TypeMultiplierPct(kElectric, kWater, kFlying) == 400);
    CHECK(PD::TypeMultiplierPct(kFire, kWater, kRock) == 25);
    CHECK(PD::TypeMultiplierPct(kFire, kGrass, 0xFF) == 200); // one type
    CHECK(PD::TypeMultiplierPct(0xFF, kGrass, kGrass) == 100); // unknown move type
}

TEST_CASE("PokeDaisy 3DS: malformed GARC header does not overflow", "[pokedaisy3ds]") {
    std::vector<uint8_t> garc(0x20, 0);
    garc[0] = 'C';
    garc[1] = 'R';
    garc[2] = 'A';
    garc[3] = 'G';
    // header_size = 0xFFFFFFFC (would wrap with + 8 in 32-bit math)
    garc[4] = 0xFC;
    garc[5] = 0xFF;
    garc[6] = 0xFF;
    garc[7] = 0xFF;
    CHECK(PD::ParseGarcFiles(garc).empty());
}
