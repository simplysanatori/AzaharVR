// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "frame_xr/input/pokedaisy_3ds.h"

namespace PD = FrameXr::Input::PokeDaisy3ds;

namespace {

class FakeMem final : public PD::Reader, public PD::Writer {
public:
    void Write8(uint32_t addr, uint8_t v) {
        mem_[addr] = v;
    }
    void Write16(uint32_t addr, uint16_t v) {
        mem_[addr + 0] = static_cast<uint8_t>(v & 0xFFu);
        mem_[addr + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    }
    void Write32(uint32_t addr, uint32_t v) {
        mem_[addr + 0] = static_cast<uint8_t>(v & 0xFFu);
        mem_[addr + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        mem_[addr + 2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
        mem_[addr + 3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    }
    void WriteFloat(uint32_t addr, float v) {
        Write32(addr, std::bit_cast<uint32_t>(v));
    }
    float ReadFloat(uint32_t addr) const {
        uint32_t bits = 0;
        REQUIRE(Read32(addr, bits));
        return std::bit_cast<float>(bits);
    }
    void WriteStr(uint32_t addr, std::string_view s) {
        for (std::size_t i = 0; i < s.size(); ++i) {
            mem_[addr + static_cast<uint32_t>(i)] = static_cast<uint8_t>(s[i]);
        }
        mem_[addr + static_cast<uint32_t>(s.size())] = 0;
    }
    void ZeroRange(uint32_t addr, std::size_t len) {
        for (std::size_t i = 0; i < len; ++i) {
            mem_[addr + static_cast<uint32_t>(i)] = 0;
        }
    }

    bool ReadBytes(uint32_t addr, uint8_t* out, std::size_t len) const override {
        for (std::size_t i = 0; i < len; ++i) {
            const auto it = mem_.find(addr + static_cast<uint32_t>(i));
            if (it == mem_.end()) {
                return false;
            }
            out[i] = it->second;
        }
        return true;
    }

    bool WriteBytes(uint32_t addr, const uint8_t* data, std::size_t len) override {
        ++write_calls;
        for (std::size_t i = 0; i < len; ++i) {
            mem_[addr + static_cast<uint32_t>(i)] = data[i];
        }
        return true;
    }

    int write_calls = 0;

private:
    std::unordered_map<uint32_t, uint8_t> mem_;
};

/// Encrypts a plain 0x104 PK6/PK7 party buffer (inverse of DecryptPk) for round-trip tests.
std::array<uint8_t, PD::kPkPartySize> EncryptPk(std::array<uint8_t, PD::kPkPartySize> plain) {
    uint16_t sum = 0;
    for (std::size_t i = 8; i < PD::kPkStoredSize; i += 2) {
        sum = static_cast<uint16_t>(sum + PD::ReadLe16(plain, i));
    }
    plain[6] = static_cast<uint8_t>(sum & 0xFFu);
    plain[7] = static_cast<uint8_t>((sum >> 8) & 0xFFu);

    const uint32_t ec = PD::ReadLe32(plain, 0);
    std::array<uint8_t, PD::kPkPartySize> shuf = plain;
    const auto& order = PD::kBlockOrders[((ec >> 13) & 31u) % 24u];
    for (std::size_t k = 0; k < 4; ++k) {
        const std::size_t src = order[k];
        std::memcpy(shuf.data() + 8 + 56 * k, plain.data() + 8 + 56 * src, 56);
    }

    std::array<uint8_t, PD::kPkPartySize> enc = shuf;
    uint32_t seed = ec;
    for (std::size_t i = 8; i < PD::kPkPartySize; i += 2) {
        if (i == PD::kPkStoredSize) {
            seed = ec;
        }
        seed = seed * 0x41C64E6Du + 0x6073u;
        const uint16_t w = static_cast<uint16_t>(PD::ReadLe16(shuf, i) ^ static_cast<uint16_t>(seed >> 16));
        enc[i] = static_cast<uint8_t>(w & 0xFFu);
        enc[i + 1] = static_cast<uint8_t>((w >> 8) & 0xFFu);
    }
    return enc;
}

} // namespace

TEST_CASE("PokeDaisy3ds: title recognition covers all 8 supported games and rejects others",
          "[pokedaisy3ds]") {
    CHECK(PD::IsSupportedTitle(PD::kTitlePokemonX));
    CHECK(PD::IsSupportedTitle(PD::kTitlePokemonY));
    CHECK(PD::IsSupportedTitle(PD::kTitlePokemonXLegacy));
    CHECK(PD::IsSupportedTitle(PD::kTitlePokemonYLegacy));
    CHECK(PD::IsSupportedTitle(PD::kTitleOmegaRuby));
    CHECK(PD::IsSupportedTitle(PD::kTitleAlphaSapphire));
    CHECK(PD::IsSupportedTitle(PD::kTitlePokemonSun));
    CHECK(PD::IsSupportedTitle(PD::kTitlePokemonMoon));
    CHECK_FALSE(PD::IsSupportedTitle(0x0004000000030200ull)); // Kid Icarus: Uprising
    CHECK(PD::ConfigFor(0x0004000000030200ull) == nullptr);
}

TEST_CASE("PokeDaisy3ds: CRO module chain walker and Gen 6 / Gen 7 scene classification",
          "[pokedaisy3ds]") {
    FakeMem mem;
    const auto& cfg = *PD::ConfigFor(PD::kTitlePokemonX);

    // Build CRS -> CRO1 ("DllField") -> CRO2 ("DllReport")
    mem.Write32(cfg.static_module + 0x80u, PD::kCroMagic);
    mem.Write32(cfg.static_module + 0x88u, 0x08100000u);
    mem.Write32(0x08100000u + 0x84u, 0x08100200u);
    mem.Write32(0x08100000u + 0x88u, 0x08101000u);
    mem.WriteStr(0x08100200u, "DllField");
    mem.Write32(0x08101000u + 0x84u, 0x08101200u);
    mem.Write32(0x08101000u + 0x88u, 0u);
    mem.WriteStr(0x08101200u, "DllReport");

    const auto mods = PD::ReadModuleNames(cfg.static_module, mem);
    REQUIRE(mods.size() == 2);
    CHECK(mods[0] == "DllField");
    CHECK(mods[1] == "DllReport");
    CHECK(PD::ClassifyScene(cfg, mods, mem) == PD::Scene::Menu);

    // Field alone without menu open -> Field
    mem.Write32(0x08100000u + 0x88u, 0u);
    mem.Write32(cfg.field_menu_root, 0x08600000u);
    mem.ZeroRange(0x08600000u + cfg.field_menu_offset, 0x28);
    CHECK(PD::ClassifyScene(cfg, PD::ReadModuleNames(cfg.static_module, mem), mem) ==
          PD::Scene::Field);

    // X menu open -> Menu
    mem.Write32(0x08600000u + cfg.field_menu_offset, 0x08700000u);
    mem.Write8(0x08600000u + cfg.field_menu_offset + 0x24u, 1);
    CHECK(PD::ClassifyScene(cfg, PD::ReadModuleNames(cfg.static_module, mem), mem) ==
          PD::Scene::Menu);

    // Gen 7 chained menu byte & text-box hold guard
    const auto& sm = *PD::ConfigFor(PD::kTitlePokemonSun);
    mem.Write32(sm.field_menu_word, 0x30100000u);
    mem.Write32(0x30100000u + 0x2A8u, 0x30200000u);
    mem.Write8(0x30200000u + 0x235u, 1);
    mem.Write32(sm.field_hold, 0x30300000u);
    mem.Write32(0x30300000u + 0x7Cu, 0x30400000u);
    mem.Write8(0x30400000u + 0x14Cu, 2); // free (bit 0 clear)
    std::vector<std::string> sm_mods{"FieldRo"};
    CHECK(PD::ClassifyScene(sm, sm_mods, mem) == PD::Scene::Menu);
    mem.Write8(0x30400000u + 0x14Cu, 3); // text box held (bit 0 set)
    CHECK(PD::ClassifyScene(sm, sm_mods, mem) == PD::Scene::Field);
}

TEST_CASE("PokeDaisy3ds: FieldCamera stays inert when disabled, clamps yaw/pitch, eases zoom, "
          "rotates Circle Pad, and restores vanilla before SaveState",
          "[pokedaisy3ds]") {
    FakeMem mem;
    const auto& cfg = *PD::ConfigFor(PD::kTitlePokemonX);

    // Camera chain: [root] -> +0xD8 -> +0x21C -> +0xB0C -> +0x64
    const uint32_t obj0 = 0x08600000u;
    const uint32_t obj1 = 0x08610000u;
    const uint32_t obj2 = 0x08620000u;
    const uint32_t ctrl = 0x08630000u;
    const uint32_t setup = ctrl + cfg.camera.setup_at;
    mem.Write32(cfg.camera.root, obj0);
    mem.Write32(obj0 + 0xD8u, obj1);
    mem.Write32(obj1 + 0x21Cu, obj2);
    mem.Write32(obj2 + 0xB0Cu, ctrl);
    mem.ZeroRange(setup, 0x24);
    mem.WriteFloat(setup + cfg.camera.pitch_off, -40.0f);
    mem.WriteFloat(setup + cfg.camera.yaw_off, 0.0f);
    mem.WriteFloat(setup + cfg.camera.distance_off, 240.0f);
    mem.Write16(cfg.zone, 259);

    PD::FieldCamera cam;

    // 1. Disabled: zero writes to guest RAM.
    PD::CameraInput in;
    in.enabled = false;
    in.field_active = true;
    in.stick_x = 1.0f;
    in.target_zoom = 1.75f;
    CHECK_FALSE(cam.Step(cfg, mem, mem, in, 0.016f));
    CHECK(mem.write_calls == 0);

    // 2. Enabled: turn right & zoom out.
    in.enabled = true;
    for (int i = 0; i < 60; ++i) {
        cam.Step(cfg, mem, mem, in, 0.016f);
    }
    CHECK(cam.YawOffsetDeg() == Catch::Approx(PD::FieldCamera::kYawMaxDeg));
    CHECK(cam.ShownZoom() == Catch::Approx(1.75f));
    CHECK(mem.ReadFloat(setup + cfg.camera.yaw_off) == Catch::Approx(40.0f));
    CHECK(mem.ReadFloat(setup + cfg.camera.distance_off) == Catch::Approx(240.0f * 1.75f));
    CHECK(cam.CirclePadTurnDeg() == Catch::Approx(40.0f));

    // Circle Pad Up (0, 1) turned by +40 deg rotates away from the camera.
    const auto pad = PD::RotateCirclePad(0.0f, 1.0f, cam.CirclePadTurnDeg());
    CHECK(pad.x > 0.6f);
    CHECK(pad.y > 0.7f);

    // 3. RestoreVanilla writes exact original camera back before SaveState.
    REQUIRE(cam.RestoreVanilla(cfg, mem, mem));
    CHECK(mem.ReadFloat(setup + cfg.camera.pitch_off) == Catch::Approx(-40.0f));
    CHECK(mem.ReadFloat(setup + cfg.camera.yaw_off) == Catch::Approx(0.0f));
    CHECK(mem.ReadFloat(setup + cfg.camera.distance_off) == Catch::Approx(240.0f));

    // 4. Zone change resets yaw/pitch offset cleanly.
    mem.Write16(cfg.zone, 67);
    in.stick_x = 0.0f;
    for (int i = 0; i < 40; ++i) {
        cam.Step(cfg, mem, mem, in, 0.02f);
    }
    CHECK(cam.YawOffsetDeg() == Catch::Approx(0.0f));
    CHECK(cam.PitchOffsetDeg() == Catch::Approx(0.0f));
}

TEST_CASE("PokeDaisy3ds: Gen 7 camera converts radians and does not rotate Circle Pad",
          "[pokedaisy3ds]") {
    FakeMem mem;
    const auto& sm = *PD::ConfigFor(PD::kTitlePokemonSun);

    const uint32_t obj0 = 0x30500000u;
    const uint32_t ctrl = 0x30600000u;
    const uint32_t setup = ctrl + sm.camera.setup_at;
    mem.Write32(sm.camera.root, obj0);
    mem.Write32(obj0 + 0x2A8u, ctrl);
    mem.ZeroRange(setup, 0x28);
    mem.WriteFloat(setup + sm.camera.pitch_off, -0.613f);
    mem.WriteFloat(setup + sm.camera.yaw_off, 0.0f);
    mem.WriteFloat(setup + sm.camera.distance_off, 756.8f);
    mem.Write16(sm.zone, 77);

    PD::FieldCamera cam;
    PD::CameraInput in;
    in.enabled = true;
    in.field_active = true;
    in.stick_x = 1.0f;
    in.target_zoom = 1.35f;
    for (int i = 0; i < 30; ++i) {
        cam.Step(sm, mem, mem, in, 0.016f);
    }
    const float expected_yaw_rad =
        static_cast<float>(cam.YawOffsetDeg() * (std::numbers::pi / 180.0));
    CHECK(mem.ReadFloat(setup + sm.camera.yaw_off) == Catch::Approx(expected_yaw_rad).margin(1e-4f));
    CHECK(mem.ReadFloat(setup + sm.camera.distance_off) ==
          Catch::Approx(756.8f * cam.ShownZoom()).margin(0.5f));
    CHECK(cam.CirclePadTurnDeg() == Catch::Approx(0.0f));
}

TEST_CASE("PokeDaisy3ds: PK6/PK7 decryptor and bag sample reader round-trip cleanly",
          "[pokedaisy3ds]") {
    std::array<uint8_t, PD::kPkPartySize> plain{};
    // EC = 0x12345678
    plain[0] = 0x78;
    plain[1] = 0x56;
    plain[2] = 0x34;
    plain[3] = 0x12;
    // Species = 650 (Chespin), Held item = 155 (Oran Berry)
    plain[0x08] = static_cast<uint8_t>(650 & 0xFF);
    plain[0x09] = static_cast<uint8_t>(650 >> 8);
    plain[0x0A] = 155;
    // Nickname "Chespin" UTF-16LE at 0x40
    const char* nick = "Chespin";
    for (std::size_t i = 0; nick[i]; ++i) {
        plain[0x40 + i * 2] = static_cast<uint8_t>(nick[i]);
    }
    // Move 0 = 33 (Tackle), PP = 35
    plain[0x5A] = 33;
    plain[0x62] = 35;
    // Party stats: Level 12, HP 32/38
    plain[0xEC] = 12;
    plain[0xF0] = 32;
    plain[0xF2] = 38;

    const auto enc = EncryptPk(plain);
    const auto mon = PD::DecodeMon(enc);
    REQUIRE(mon.has_value());
    CHECK(mon->species == 650);
    CHECK(mon->held_item == 155);
    CHECK(mon->nickname_ascii == "Chespin");
    CHECK(mon->moves[0] == 33);
    CHECK(mon->pp[0] == 35);
    CHECK(mon->level == 12);
    CHECK(mon->hp == 32);
    CHECK(mon->max_hp == 38);

    // Corrupted checksum must be rejected.
    auto bad = enc;
    bad[6] ^= 0xFF;
    CHECK_FALSE(PD::DecodeMon(bad).has_value());

    // Gen 7 bit-packed bag entry (id=4 Poke Ball, count=15)
    FakeMem mem;
    const auto& sm = *PD::ConfigFor(PD::kTitlePokemonSun);
    mem.ZeroRange(sm.party, sm.party_stride * 6u);
    mem.WriteBytes(sm.party, enc.data(), PD::kPkStoredSize);
    mem.WriteBytes(sm.party + sm.party_stats_at, enc.data() + PD::kPkStoredSize,
                   PD::kPkPartySize - PD::kPkStoredSize);
    mem.Write8(sm.my_status + sm.language_at, 2); // English
    mem.Write16(sm.zone, 77);
    for (uint8_t p = 0; p < sm.pocket_count; ++p) {
        mem.ZeroRange(sm.bag + sm.pockets[p].offset, sm.pockets[p].capacity * 4u);
    }
    mem.Write32(sm.bag + sm.pockets[0].offset, 4u | (15u << 10));

    const auto sample = PD::ReadSample(sm, mem);
    REQUIRE(sample.has_value());
    REQUIRE(sample->party.size() == 1);
    CHECK(sample->party[0].species == 650);
    CHECK(sample->language == 2);
    CHECK(sample->zone == 77);
    REQUIRE(sample->bag.size() == 1);
    CHECK(sample->bag[0].id == 4);
    CHECK(sample->bag[0].count == 15);
}
