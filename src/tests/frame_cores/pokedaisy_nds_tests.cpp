// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://pokedaisy.com
//
// PokeDaisy's DS companion (frame_cores/pokedaisy_nds.h) on synthetic memory and records only:
// no cart, no RAM capture.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <random>
#include <vector>

#include "common/pokedaisy_companion.h"
#include "common/settings.h"
#include "frame_cores/pokedaisy_nds.h"

#include "companion.h"
#include "data_gen.h"
#include "pk_nds_field.h"

namespace {

using FrameCores::PokeDaisyNds;
namespace PD = Common::PokeDaisyCompanion;

constexpr std::size_t kMainRam = 4u << 20;

std::vector<uint8_t> NoiseRam(uint32_t seed) {
    std::vector<uint8_t> ram(kMainRam);
    std::mt19937 rng(seed);
    for (std::size_t i = 0; i < ram.size(); i += 4) {
        uint32_t w = rng();
        // About a quarter of the words point into main RAM, so the field read follows pointers.
        if ((w & 3) == 0) {
            w = 0x02000000u | (w & 0x003FFFFCu);
        }
        std::memcpy(&ram[i], &w, 4);
    }
    return ram;
}

void Put16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}

void Put32(uint8_t* p, uint32_t v) {
    Put16(p, static_cast<uint16_t>(v));
    Put16(p + 2, static_cast<uint16_t>(v >> 16));
}

uint16_t Get16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | p[1] << 8);
}

/// The Gen 4 / 5 record's stream cipher (an LCRNG, the same both ways).
void Crypt(uint8_t* p, std::size_t n, uint32_t seed) {
    for (std::size_t i = 0; i < n; i += 2) {
        seed = seed * 0x41C64E6Du + 0x6073u;
        Put16(p + i, static_cast<uint16_t>(Get16(p + i) ^ (seed >> 16)));
    }
}

struct MonSpec {
    uint32_t pid;
    uint16_t species;
    uint8_t level;
    uint16_t hp, max_hp;
    std::array<uint16_t, 4> moves;
    uint32_t ot;
};

/// An encrypted party record built from its fields, as the games keep one.
std::vector<uint8_t> MakeRecord(const MonSpec& m, bool unova) {
    const std::size_t size = unova ? pd_ds_data::unova_monSize : pd_ds_data::monSize;
    std::vector<uint8_t> raw(size, 0);
    std::array<std::array<uint8_t, 32>, 4> block{}; // A, B, C, D
    Put16(block[0].data(), m.species);
    Put32(block[0].data() + 0x0C, m.ot);
    for (int i = 0; i < 4; i++) {
        Put16(block[1].data() + 2 * i, m.moves[static_cast<std::size_t>(i)]);
        block[1][8 + static_cast<std::size_t>(i)] = 10;
    }
    Put16(block[2].data(), 0xFFFF); // no nickname: the species' name
    const char* order = pd_ds_data::orders[((m.pid >> 13) & 31) % 24];
    uint8_t* blocks = raw.data() + 8;
    for (int at = 0; at < 4; at++) {
        std::memcpy(blocks + 32 * at, block[static_cast<std::size_t>(order[at] - 'A')].data(), 32);
    }
    uint16_t sum = 0;
    for (int i = 0; i < 128; i += 2) {
        sum = static_cast<uint16_t>(sum + Get16(blocks + i));
    }
    Put32(raw.data(), m.pid);
    Put16(raw.data() + 6, sum);
    Crypt(blocks, 128, sum);
    uint8_t* party = raw.data() + pd_ds_data::boxSize;
    party[4] = m.level;
    Put16(party + 6, m.hp);
    Put16(party + 8, m.max_hp);
    Crypt(party, size - pd_ds_data::boxSize, m.pid);
    return raw;
}

} // namespace

TEST_CASE("PokeDaisy DS: field tables by the cart's header", "[pokedaisy_nds]") {
    CHECK(pk_nds_field_game("CPUE", 1) != nullptr); // Platinum (USA) rev 1
    CHECK(pk_nds_field_game("IRBO", 0) != nullptr); // Black (USA)
    CHECK(pk_nds_field_game("ZZZZ", 0) == nullptr);

    std::vector<uint8_t> header(0x200, 0);
    CHECK(pk_nds_field_game_rom(header.data(), static_cast<uint32_t>(header.size())) == nullptr);
    std::memcpy(header.data() + 0x0C, "CPUE", 4);
    header[0x1E] = 1; // the header's revision
    CHECK(pk_nds_field_game_rom(header.data(), static_cast<uint32_t>(header.size())) != nullptr);
}

TEST_CASE("PokeDaisy DS: Gen 4 and Gen 5 records decode from their encrypted form",
          "[pokedaisy_nds]") {
    for (const bool unova : {false, true}) {
        INFO("unova " << unova);
        const MonSpec spec{0x9A3C51E7u, 25, 37, 51, 77, {85, 98, 86, 21}, 0x1234ABCDu};
        const std::vector<uint8_t> raw = MakeRecord(spec, unova);
        DsMon mon;
        REQUIRE(
            ds_decode_mon(raw.data(), raw.size(), mon, unova ? DsGame::Black : DsGame::Platinum));
        CHECK(mon.species == 25);
        CHECK(mon.level == 37);
        CHECK(mon.hp == 51);
        CHECK(mon.maxHp == 77);
        CHECK(mon.moves == std::array<int, 4>{85, 98, 86, 21});
        CHECK(mon.otId == 0x1234ABCDu);

        std::vector<uint8_t> broken = raw;
        broken[20] ^= 0x40; // one bit of the blocks: the checksum no longer holds
        DsMon none;
        CHECK_FALSE(ds_decode_mon(broken.data(), broken.size(), none,
                                  unova ? DsGame::Black : DsGame::Platinum));
    }
}

TEST_CASE("PokeDaisy DS: with the companion on, nothing is written to the game's memory",
          "[pokedaisy_nds]") {
    Settings::values.vr_pd3ds_companion.SetValue(true);
    struct Cart {
        DsGame game;
        const char* code;
        int revision;
    };
    for (const Cart cart : {Cart{DsGame::Platinum, "CPUE", 1}, Cart{DsGame::Johto, "IPKE", 0},
                            Cart{DsGame::Black, "IRBO", 0}, Cart{DsGame::Black2, "IREO", 0}}) {
        INFO("cart " << cart.code);
        std::vector<uint8_t> ram = NoiseRam(static_cast<uint32_t>(cart.game) * 7919u);
        const std::vector<uint8_t> before = ram;

        PokeDaisyNds companion("");
        companion.StartKnown(static_cast<int>(cart.game), cart.code, cart.revision);
        REQUIRE(companion.Supported());
        REQUIRE(PD::SupportedNdsRunning());
        const uint64_t refused = companion.RefusedWrites();

        std::vector<uint32_t> picture(std::size_t{PD::kWidth} * PD::kHeight);
        for (int frame = 0; frame < 240; frame++) {
            companion.AfterFrame(ram.data(), ram.size());
            if (frame % 24 == 0) {
                // Every tab, row and button the pointer can reach, then a draw.
                for (float v = 0.02f; v < 1.0f; v += 0.08f) {
                    for (float u = 0.02f; u < 1.0f; u += 0.08f) {
                        PD::Tap(u, v);
                    }
                }
                REQUIRE(PD::Render(picture.data()));
            }
        }
        CHECK(companion.RefusedWrites() == refused); // the field read never asked to write
        CHECK(ram == before);                        // and nothing reached the game
        CHECK(std::any_of(picture.begin(), picture.end(),
                          [&](uint32_t px) { return px != picture.front(); }));
    }
    CHECK_FALSE(PD::SupportedGameRunning()); // gone with its game
}

TEST_CASE("PokeDaisy DS: the shared Companion's settings, and where it shows", "[pokedaisy_nds]") {
    auto& v = Settings::values;
    CHECK(v.vr_pd3ds_companion.GetDefault());
    CHECK(v.vr_pd3ds_companion_location.GetDefault() == 1u); // Side Panel
    CHECK_FALSE(v.pd_companion_flat.GetDefault());

    PokeDaisyNds companion("");
    companion.StartKnown(static_cast<int>(DsGame::Platinum), "CPUE", 1);
    v.vr_pd3ds_companion.SetValue(true);
    v.vr_pd3ds_companion_location.SetValue(1u);
    v.pd_companion_flat.SetValue(false);
    CHECK(PD::ShouldShowSidePanel());
    CHECK_FALSE(PD::ShouldReplaceSecondary());
    CHECK_FALSE(PD::ShowInFlat());

    v.vr_pd3ds_companion_location.SetValue(0u);
    CHECK(PD::ShouldReplaceSecondary()); // the game doesn't want its touch screen
    v.pd_companion_flat.SetValue(true);
    CHECK(PD::ShowInFlat());

    v.vr_pd3ds_companion.SetValue(false);
    CHECK_FALSE(PD::ShouldReplaceSecondary());
    CHECK_FALSE(PD::ShowInFlat());
    CHECK_FALSE(PD::Tap(0.5f, 0.5f));

    v.vr_pd3ds_companion.SetValue(v.vr_pd3ds_companion.GetDefault());
    v.vr_pd3ds_companion_location.SetValue(v.vr_pd3ds_companion_location.GetDefault());
    v.pd_companion_flat.SetValue(v.pd_companion_flat.GetDefault());
}
