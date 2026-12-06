// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://github.com/lidor30/pokedaisy
// Memory maps, CRO scene rules, field camera chains, and PK6/PK7 decoders adapted from
// PokeDaisy's Gen6Reader.kt, N3dsCart.kt, and N3dsSession.kt.
//
// Pure C++ core for the optional PokeDaisy 3DS mod (off by default; zero Azahar or OpenXR
// dependencies so unit tests run directly against fake guest RAM).

#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace FrameXr::Input::PokeDaisy3ds {

// ---- Supported 3DS Pokémon Title IDs (USA carts + X/Y Legacy v1.0) ----

inline constexpr uint64_t kTitlePokemonX = 0x0004000000055D00ull;
inline constexpr uint64_t kTitlePokemonY = 0x0004000000055E00ull;
inline constexpr uint64_t kTitlePokemonXLegacy = 0x000400000E4C3100ull;
inline constexpr uint64_t kTitlePokemonYLegacy = 0x000400000E4C3200ull;
inline constexpr uint64_t kTitleOmegaRuby = 0x000400000011C400ull;
inline constexpr uint64_t kTitleAlphaSapphire = 0x000400000011C500ull;
inline constexpr uint64_t kTitlePokemonSun = 0x0004000000164800ull;
inline constexpr uint64_t kTitlePokemonMoon = 0x0004000000175E00ull;

// ---- Guest memory abstraction (real Core::MemorySystem or fake RAM in tests) ----

class Reader {
public:
    virtual ~Reader() = default;
    virtual bool ReadBytes(uint32_t addr, uint8_t* out, std::size_t len) const = 0;

    bool Read8(uint32_t addr, uint8_t& out) const {
        return ReadBytes(addr, &out, 1);
    }
    bool Read16(uint32_t addr, uint16_t& out) const {
        std::array<uint8_t, 2> b{};
        if (!ReadBytes(addr, b.data(), b.size())) {
            return false;
        }
        out = static_cast<uint16_t>(b[0] | (static_cast<uint16_t>(b[1]) << 8));
        return true;
    }
    bool Read32(uint32_t addr, uint32_t& out) const {
        std::array<uint8_t, 4> b{};
        if (!ReadBytes(addr, b.data(), b.size())) {
            return false;
        }
        out = static_cast<uint32_t>(b[0]) | (static_cast<uint32_t>(b[1]) << 8) |
              (static_cast<uint32_t>(b[2]) << 16) | (static_cast<uint32_t>(b[3]) << 24);
        return true;
    }
};

class Writer {
public:
    virtual ~Writer() = default;
    virtual bool WriteBytes(uint32_t addr, const uint8_t* data, std::size_t len) = 0;
};

inline constexpr bool InHeap(uint32_t addr) {
    return (addr >= 0x08000000u && addr < 0x10000000u) ||
           (addr >= 0x30000000u && addr < 0x40000000u);
}

inline uint16_t ReadLe16(std::span<const uint8_t> buf, std::size_t off) {
    return static_cast<uint16_t>(buf[off] | (static_cast<uint16_t>(buf[off + 1]) << 8));
}

inline uint32_t ReadLe32(std::span<const uint8_t> buf, std::size_t off) {
    return static_cast<uint32_t>(buf[off]) | (static_cast<uint32_t>(buf[off + 1]) << 8) |
           (static_cast<uint32_t>(buf[off + 2]) << 16) |
           (static_cast<uint32_t>(buf[off + 3]) << 24);
}

inline float ReadLeFloat(std::span<const uint8_t> buf, std::size_t off) {
    return std::bit_cast<float>(ReadLe32(buf, off));
}

inline void WriteLeFloat(std::span<uint8_t> buf, std::size_t off, float v) {
    const uint32_t bits = std::bit_cast<uint32_t>(v);
    buf[off + 0] = static_cast<uint8_t>(bits & 0xFFu);
    buf[off + 1] = static_cast<uint8_t>((bits >> 8) & 0xFFu);
    buf[off + 2] = static_cast<uint8_t>((bits >> 16) & 0xFFu);
    buf[off + 3] = static_cast<uint8_t>((bits >> 24) & 0xFFu);
}

// ---- Per-game configuration ----

enum class PocketKind : uint8_t {
    Items = 0,
    KeyItems = 1,
    TmHm = 2,
    Medicine = 3,
    Berries = 4,
};

struct PocketDef {
    uint32_t offset = 0;
    uint32_t capacity = 0;
    PocketKind kind = PocketKind::Items;
};

struct CameraConfig {
    uint32_t root = 0;
    std::array<uint32_t, 3> path{};
    uint8_t path_len = 0;
    uint32_t setup_at = 0;
    uint32_t pitch_off = 0;
    uint32_t yaw_off = 0;
    uint32_t distance_off = 0;
    bool radians = false;   ///< Gen 6 uses degrees; Gen 7 uses radians
    bool turns_pad = true;  ///< Gen 6 walks fixed grid so Circle Pad rotates; Gen 7 turns itself
};

struct PathChain {
    std::array<uint32_t, 3> offsets{};
    uint8_t len = 0;
};

struct GameConfig {
    bool is_gen7 = false;
    uint32_t party = 0;
    uint32_t party_stride = 0x1E4;
    uint32_t party_stats_at = 0x158;
    uint32_t my_status = 0;
    uint32_t language_at = 0x2D;
    uint32_t bag = 0;
    std::array<PocketDef, 6> pockets{};
    uint8_t pocket_count = 0;
    uint32_t zone = 0;
    uint32_t static_module = 0;
    uint32_t field_menu_root = 0;
    uint32_t field_menu_offset = 0x40;
    uint32_t field_menu_word = 0;
    PathChain field_menu_path{};
    uint32_t field_hold = 0;
    PathChain field_hold_path{};
    uint32_t field_hold_mask = 2;
    uint32_t battle_ui = 0;
    uint32_t panel_player = 0xDC;
    uint32_t panel_foe = 0xE4;
    uint32_t bag_ui_at = 0;
    uint32_t battle_menu = 0;
    PathChain battle_menu_path{};
    uint32_t battle_submenu = 0;
    PathChain battle_submenu_path{};
    uint32_t battler_player = 0;
    uint32_t battler_foe = 0;
    uint32_t battle_moves_at = 0x116;
    CameraConfig camera{};
    std::string_view field_module = "DllField";
    std::string_view battle_module = "DllBattle";
};

inline constexpr std::array<PocketDef, 6> kGen6Pockets{{
    {0x400, 400, PocketKind::Items},
    {0xA40, 96, PocketKind::KeyItems},
    {0xBC0, 106, PocketKind::TmHm},
    {0xD68, 64, PocketKind::Medicine},
    {0xE68, 64, PocketKind::Berries},
    {},
}};

inline constexpr std::array<PocketDef, 6> kGen7Pockets{{
    {0x000, 430, PocketKind::Items},
    {0x6B8, 184, PocketKind::KeyItems},
    {0x998, 108, PocketKind::TmHm},
    {0xB48, 64, PocketKind::Medicine},
    {0xC48, 72, PocketKind::Berries},
    {0xD68, 30, PocketKind::KeyItems}, // Z-Crystals
}};

inline constexpr GameConfig kConfigPokemonX{
    .is_gen7 = false,
    .party = 0x08CE1CE8u,
    .party_stride = 0x1E4u,
    .party_stats_at = 0x158u,
    .my_status = 0x08C79C2Cu,
    .language_at = 0x2Du,
    .bag = 0x08C67154u,
    .pockets = kGen6Pockets,
    .pocket_count = 5,
    .zone = 0x08C6709Eu,
    .static_module = 0x012B6000u,
    .field_menu_root = 0x08C54044u,
    .field_menu_offset = 0x40u,
    .field_hold = 0x08D03400u,
    .field_hold_mask = 2u,
    .battle_ui = 0x08515980u,
    .bag_ui_at = 0x170u,
    .camera =
        {
            .root = 0x08C54044u,
            .path = {0xD8u, 0x21Cu, 0xB0Cu},
            .path_len = 3,
            .setup_at = 0x64u,
            .pitch_off = 0x04u,
            .yaw_off = 0x08u,
            .distance_off = 0x1Cu,
            .radians = false,
            .turns_pad = true,
        },
};

inline constexpr GameConfig kConfigPokemonXLegacy{
    .is_gen7 = false,
    .party = kConfigPokemonX.party + 0x10u,
    .party_stride = 0x1E4u,
    .party_stats_at = 0x158u,
    .my_status = kConfigPokemonX.my_status + 0x10u,
    .language_at = 0x2Du,
    .bag = kConfigPokemonX.bag + 0x10u,
    .pockets = kGen6Pockets,
    .pocket_count = 5,
    .zone = kConfigPokemonX.zone + 0x10u,
    .static_module = 0x012BA000u,
    .field_menu_root = kConfigPokemonX.field_menu_root,
    .field_menu_offset = 0x40u,
    .field_hold = kConfigPokemonX.field_hold + 0x10u,
    .field_hold_mask = 2u,
    .battle_ui = 0x08515B00u,
    .bag_ui_at = 0x170u,
    .camera = kConfigPokemonX.camera,
};

inline constexpr GameConfig kConfigPokemonOras{
    .is_gen7 = false,
    .party = 0x08CF727Cu,
    .party_stride = 0x1E4u,
    .party_stats_at = 0x158u,
    .my_status = 0x08C7D350u,
    .language_at = 0x2Du,
    .bag = 0x08C6A880u,
    .pockets = kGen6Pockets,
    .pocket_count = 5,
    .zone = 0x08C6A7B2u,
    .static_module = 0x01307000u,
    .field_menu_root = 0x08C57660u,
    .field_menu_offset = 0x4Cu,
    .field_hold = 0x08D1E3FCu,
    .field_hold_mask = 2u,
    .battle_ui = 0x0852FCF0u,
    .camera =
        {
            .root = 0x08C57660u,
            .path = {0xE8u, 0x5Cu, 0xAF8u},
            .path_len = 3,
            .setup_at = 0x64u,
            .pitch_off = 0x04u,
            .yaw_off = 0x08u,
            .distance_off = 0x1Cu,
            .radians = false,
            .turns_pad = true,
        },
};

inline constexpr GameConfig kConfigPokemonSm{
    .is_gen7 = true,
    .party = 0x34195E10u,
    .party_stride = 0x1E4u,
    .party_stats_at = 0x158u,
    .my_status = 0x330D67D0u,
    .language_at = 0x35u,
    .bag = 0x330D5934u,
    .pockets = kGen7Pockets,
    .pocket_count = 6,
    .zone = 0x300019ACu,
    .static_module = 0x00869000u,
    .field_menu_word = 0x300002A0u,
    .field_menu_path = {{0x2A8u, 0x235u, 0u}, 2},
    .field_hold = 0x30001A9Cu,
    .field_hold_path = {{0x7Cu, 0x14Cu, 0u}, 2},
    .field_hold_mask = 1u,
    .battle_menu = 0x30000380u,
    .battle_menu_path = {{0x1D0u, 0xC08u, 0u}, 2},
    .battle_submenu = 0x30000380u,
    .battle_submenu_path = {{0x1B8u, 0x170u, 0u}, 2},
    .battler_player = 0x30000404u,
    .battler_foe = 0x30000420u,
    .battle_moves_at = 0x1FCu,
    .camera =
        {
            .root = 0x300002A0u,
            .path = {0x2A8u, 0u, 0u},
            .path_len = 1,
            .setup_at = 0x374u,
            .pitch_off = 0x10u,
            .yaw_off = 0x14u,
            .distance_off = 0x20u,
            .radians = true,
            .turns_pad = false,
        },
    .field_module = "FieldRo",
    .battle_module = "Battle",
};

inline const GameConfig* ConfigFor(uint64_t title_id) {
    switch (title_id) {
    case kTitlePokemonX:
    case kTitlePokemonY:
        return &kConfigPokemonX;
    case kTitlePokemonXLegacy:
    case kTitlePokemonYLegacy:
        return &kConfigPokemonXLegacy;
    case kTitleOmegaRuby:
    case kTitleAlphaSapphire:
        return &kConfigPokemonOras;
    case kTitlePokemonSun:
    case kTitlePokemonMoon:
        return &kConfigPokemonSm;
    default:
        return nullptr;
    }
}

inline bool IsSupportedTitle(uint64_t title_id) {
    return ConfigFor(title_id) != nullptr;
}

inline std::string_view GameName(uint64_t title_id) {
    switch (title_id) {
    case kTitlePokemonX:
        return "Pokemon X";
    case kTitlePokemonY:
        return "Pokemon Y";
    case kTitlePokemonXLegacy:
        return "Pokemon X Legacy";
    case kTitlePokemonYLegacy:
        return "Pokemon Y Legacy";
    case kTitleOmegaRuby:
        return "Pokemon Omega Ruby";
    case kTitleAlphaSapphire:
        return "Pokemon Alpha Sapphire";
    case kTitlePokemonSun:
        return "Pokemon Sun";
    case kTitlePokemonMoon:
        return "Pokemon Moon";
    default:
        return {};
    }
}

// ---- Pointer chain resolution ----

inline std::optional<uint32_t> ResolveChained(uint32_t root, const PathChain& path,
                                              const Reader& reader) {
    if (root == 0) {
        return std::nullopt;
    }
    if (path.len == 0) {
        return root;
    }
    uint32_t a = 0;
    if (!reader.Read32(root, a)) {
        return std::nullopt;
    }
    for (uint8_t i = 0; i + 1 < path.len; ++i) {
        if (!InHeap(a) || !reader.Read32(a + path.offsets[i], a)) {
            return std::nullopt;
        }
    }
    if (!InHeap(a)) {
        return std::nullopt;
    }
    return a + path.offsets[path.len - 1];
}

// ---- 3DS CRO module chain & scene detection ----

inline constexpr uint32_t kCroMagic = 0x304F5243u; // "CRO0"

/// Walks the 3DS static module (CRS) -> loaded CRO linked list.
inline std::vector<std::string> ReadModuleNames(uint32_t static_module, const Reader& reader) {
    std::vector<std::string> out;
    if (static_module == 0) {
        return out;
    }
    uint32_t magic = 0;
    if (!reader.Read32(static_module + 0x80u, magic) || magic != kCroMagic) {
        return out;
    }
    uint32_t cur = 0;
    if (!reader.Read32(static_module + 0x88u, cur)) {
        return out;
    }
    for (int n = 0; n < 32 && cur != 0; ++n) {
        uint32_t name_ptr = 0;
        uint32_t next_ptr = 0;
        if (!reader.Read32(cur + 0x84u, name_ptr) || !reader.Read32(cur + 0x88u, next_ptr)) {
            break;
        }
        std::string name;
        for (uint32_t i = 0; i < 48; ++i) {
            uint8_t ch = 0;
            if (!reader.Read8(name_ptr + i, ch) || ch < 0x20 || ch > 0x7E) {
                break;
            }
            name.push_back(static_cast<char>(ch));
        }
        if (!name.empty()) {
            out.push_back(std::move(name));
        }
        cur = next_ptr;
    }
    return out;
}

enum class Scene : uint8_t {
    Unknown,
    Field,
    Menu,
    Screen,
    Battle,
};

inline bool ContainsModule(std::span<const std::string> names, std::string_view target) {
    return std::any_of(names.begin(), names.end(),
                       [target](const std::string& n) { return n == target; });
}

inline bool IsFieldTouchModule(std::string_view name) {
    static constexpr std::array<std::string_view, 9> kFieldTouch{{
        "DllReport",
        "DllPssMainMenu",
        "DllPssCharaMenu",
        "DllPssConfig",
        "DllPssFavorite",
        "DllPssIconSelect",
        "DllPssPlaySelect",
        "DllPssRuleSelect",
        "DllPssAssistPower",
    }};
    return std::any_of(kFieldTouch.begin(), kFieldTouch.end(),
                       [name](std::string_view v) { return v == name; });
}

inline bool IsNotScreenModule(const GameConfig& cfg, std::string_view name) {
    if (cfg.is_gen7) {
        static constexpr std::array<std::string_view, 8> kSmNotScreens{{
            "Title",
            "TitleMenu",
            "Background",
            "SequencePlayer",
            "LangSelect",
            "HeroSelect",
            "Object",
            "FieldMenu",
        }};
        return std::any_of(kSmNotScreens.begin(), kSmNotScreens.end(),
                           [name](std::string_view v) { return v == name; });
    }
    static constexpr std::array<std::string_view, 4> kGen6NotScreens{{
        "DllTitle",
        "DllBackGround",
        "DllSequence",
        "DllStartMenu",
    }};
    return std::any_of(kGen6NotScreens.begin(), kGen6NotScreens.end(),
                       [name](std::string_view v) { return v == name; });
}

inline Scene ClassifyScene(const GameConfig& cfg, std::span<const std::string> modules,
                           const Reader& reader) {
    if (modules.empty()) {
        return Scene::Unknown;
    }
    if (ContainsModule(modules, cfg.field_module)) {
        if (!cfg.is_gen7 &&
            std::any_of(modules.begin(), modules.end(),
                        [](const std::string& n) { return IsFieldTouchModule(n); })) {
            return Scene::Menu;
        }
        if (cfg.field_menu_word != 0) {
            const auto menu_addr = ResolveChained(cfg.field_menu_word, cfg.field_menu_path, reader);
            const auto hold_addr = ResolveChained(cfg.field_hold, cfg.field_hold_path, reader);
            uint8_t menu_byte = 0;
            uint8_t hold_byte = 0;
            const bool have_menu = menu_addr && reader.Read8(*menu_addr, menu_byte);
            const bool have_hold = hold_addr && reader.Read8(*hold_addr, hold_byte);
            const bool held = have_hold && ((hold_byte & cfg.field_hold_mask) != 0);
            return (have_menu && menu_byte != 0 && !held) ? Scene::Menu : Scene::Field;
        }
        if (cfg.field_menu_root != 0) {
            uint32_t field_obj = 0;
            if (reader.Read32(cfg.field_menu_root, field_obj) && InHeap(field_obj)) {
                std::array<uint8_t, 0x28> menu_bytes{};
                if (reader.ReadBytes(field_obj + cfg.field_menu_offset, menu_bytes.data(),
                                     menu_bytes.size())) {
                    const uint32_t ptr = ReadLe32(menu_bytes, 0);
                    if (ptr != 0 && menu_bytes[0x24] == 1) {
                        return Scene::Menu;
                    }
                }
            }
        }
        return Scene::Field;
    }
    if (ContainsModule(modules, cfg.battle_module)) {
        if (ContainsModule(modules, "DllStrInput")) {
            return Scene::Screen;
        }
        return (cfg.battle_ui != 0 || cfg.battle_menu != 0) ? Scene::Battle : Scene::Screen;
    }
    const bool all_not_screens = std::all_of(
        modules.begin(), modules.end(),
        [&cfg](const std::string& n) { return IsNotScreenModule(cfg, n); });
    return all_not_screens ? Scene::Unknown : Scene::Screen;
}

// ---- Field Camera + Zoom + Gen 6 Circle Pad Rotation ----

struct CameraInput {
    bool enabled = false;        ///< Master opt-in switch (Mods > PokeDaisy)
    bool field_active = false;   ///< True when scene is Field or Menu (DllField/FieldRo loaded)
    float stick_x = 0.0f;        ///< Right stick X in [-1, 1], right positive
    float stick_y = 0.0f;        ///< Right stick Y in [-1, 1], up positive
    float target_zoom = 1.0f;    ///< Distance multiplier (1.0, 1.35, 1.75)
    bool reset_angles = false;   ///< Optional one-shot recenter
};

struct Stick2D {
    float x = 0.0f;
    float y = 0.0f;
};

/// Rotates a Circle Pad vector by the camera's yaw offset so Up walks away from the camera.
inline Stick2D RotateCirclePad(float x, float y, float turn_deg) {
    if (turn_deg == 0.0f) {
        return {x, y};
    }
    constexpr float kStickTurnSign = -1.0f;
    const double rad = static_cast<double>(turn_deg * kStickTurnSign) *
                       (std::numbers::pi / 180.0);
    const float c = static_cast<float>(std::cos(rad));
    const float s = static_cast<float>(std::sin(rad));
    return {
        std::clamp(x * c - y * s, -1.0f, 1.0f),
        std::clamp(x * s + y * c, -1.0f, 1.0f),
    };
}

class FieldCamera {
public:
    static constexpr float kYawSpeedDps = 90.0f;
    static constexpr float kPitchSpeedDps = 45.0f;
    static constexpr float kYawMaxDeg = 40.0f;
    static constexpr float kPitchUpDeg = 8.0f;
    static constexpr float kPitchDownDeg = 15.0f;
    static constexpr float kPitchLowestDeg = -75.0f;
    static constexpr float kPitchHighestDeg = -12.0f;
    static constexpr float kZoomRatePerSec = 3.0f;
    static constexpr float kStickDeadzone = 0.12f;
    static constexpr std::array<float, 3> kZoomSteps{{1.0f, 1.35f, 1.75f}};

    void Reset() {
        setup_addr_ = 0;
        base_.fill(std::numeric_limits<float>::quiet_NaN());
        written_.fill(std::numeric_limits<float>::quiet_NaN());
        zoom_shown_ = 1.0f;
        yaw_off_ = 0.0f;
        pitch_off_ = 0.0f;
        stick_turn_deg_ = 0.0f;
        last_zone_ = -1;
        resolve_accum_sec_ = 1.0f;
    }

    /// Resolves the live camera setup address in guest RAM; 0 if unavailable.
    static uint32_t ResolveSetup(const CameraConfig& cam, const Reader& reader) {
        if (cam.root == 0) {
            return 0;
        }
        uint32_t a = 0;
        if (!reader.Read32(cam.root, a)) {
            return 0;
        }
        for (uint8_t i = 0; i < cam.path_len; ++i) {
            if (!InHeap(a) || !reader.Read32(a + cam.path[i], a)) {
                return 0;
            }
        }
        return InHeap(a) ? (a + cam.setup_at) : 0;
    }

    /// Steps the camera controller. Returns true if camera values were actively written.
    bool Step(const GameConfig& cfg, const Reader& reader, Writer& writer,
              const CameraInput& input, float dt_sec) {
        const float dt = std::clamp(dt_sec, 0.0f, 0.1f);
        if (!input.enabled) {
            if (HasWritten()) {
                RestoreVanilla(cfg, reader, writer);
            }
            yaw_off_ = 0.0f;
            pitch_off_ = 0.0f;
            zoom_shown_ = 1.0f;
            stick_turn_deg_ = 0.0f;
            return false;
        }

        const CameraConfig& cam = cfg.camera;
        resolve_accum_sec_ += dt;
        if (setup_addr_ == 0 || !input.field_active || resolve_accum_sec_ >= 0.5f) {
            resolve_accum_sec_ = 0.0f;
            const uint32_t next_setup = input.field_active ? ResolveSetup(cam, reader) : 0;
            if (next_setup == 0) {
                setup_addr_ = 0;
                stick_turn_deg_ = 0.0f;
                return false;
            }
            setup_addr_ = next_setup;
            uint16_t zone = 0;
            if (cfg.zone != 0 && reader.Read16(cfg.zone, zone)) {
                if (last_zone_ != -1 && static_cast<int>(zone) != last_zone_) {
                    yaw_off_ = 0.0f;
                    pitch_off_ = 0.0f;
                }
                last_zone_ = static_cast<int>(zone);
            }
        }

        const std::array<uint32_t, 3> fields{cam.pitch_off, cam.yaw_off, cam.distance_off};
        const uint32_t min_off = std::min({fields[0], fields[1], fields[2]});
        const uint32_t max_off = std::max({fields[0], fields[1], fields[2]});
        const std::size_t block_len = static_cast<std::size_t>(max_off) + 4u;
        std::array<uint8_t, 64> block_buf{};
        if (block_len > block_buf.size() || !reader.ReadBytes(setup_addr_, block_buf.data(), block_len)) {
            setup_addr_ = 0;
            return false;
        }
        const std::span<uint8_t> block{block_buf.data(), block_len};

        const float angle_to_deg =
            cam.radians ? static_cast<float>(180.0 / std::numbers::pi) : 1.0f;
        std::array<float, 3> values{};
        for (std::size_t i = 0; i < 3; ++i) {
            const float raw = ReadLeFloat(block, fields[i]);
            values[i] = (i == 2) ? raw : (raw * angle_to_deg);
        }

        // Sanity guard: distance must be positive and pitch must look downward.
        if (!(values[2] > 0.0f) || !(values[0] < 0.0f)) {
            setup_addr_ = 0;
            resolve_accum_sec_ = 1.0f;
            return false;
        }

        // Compare with a tiny tolerance so Gen 7 degree<->radian float round-trips don't
        // misidentify our own last write as a game-initiated camera change.
        constexpr float kBaseEps = 1e-3f;
        for (std::size_t i = 0; i < 3; ++i) {
            if (std::isnan(base_[i]) || std::isnan(written_[i]) ||
                std::abs(values[i] - written_[i]) > kBaseEps) {
                base_[i] = values[i];
            }
        }

        if (input.reset_angles) {
            yaw_off_ = 0.0f;
            pitch_off_ = 0.0f;
        }

        const float want_zoom = input.field_active ? std::clamp(input.target_zoom, 1.0f, 2.0f) : 1.0f;
        const float zoom_step = kZoomRatePerSec * dt;
        if (std::abs(want_zoom - zoom_shown_) <= zoom_step) {
            zoom_shown_ = want_zoom;
        } else {
            zoom_shown_ += (want_zoom > zoom_shown_ ? zoom_step : -zoom_step);
        }

        const float lx = (input.field_active && std::abs(input.stick_x) >= kStickDeadzone)
                             ? input.stick_x
                             : 0.0f;
        const float ly = (input.field_active && std::abs(input.stick_y) >= kStickDeadzone)
                             ? input.stick_y
                             : 0.0f;
        if (lx != 0.0f || ly != 0.0f) {
            yaw_off_ = std::clamp(yaw_off_ + lx * kYawSpeedDps * dt, -kYawMaxDeg, kYawMaxDeg);
            pitch_off_ =
                std::clamp(pitch_off_ + ly * kPitchSpeedDps * dt, -kPitchDownDeg, kPitchUpDeg);
        }
        stick_turn_deg_ = cam.turns_pad ? yaw_off_ : 0.0f;

        const float pitch_lo = std::min(kPitchLowestDeg, base_[0]);
        const float pitch_hi = std::max(kPitchHighestDeg, base_[0]);
        const std::array<float, 3> targets{{
            std::clamp(base_[0] + pitch_off_, pitch_lo, pitch_hi),
            base_[1] + yaw_off_,
            base_[2] * zoom_shown_,
        }};

        const bool untouched = (yaw_off_ == 0.0f && pitch_off_ == 0.0f && zoom_shown_ == 1.0f);
        if (untouched && !HasWritten()) {
            return false;
        }

        bool dirty = false;
        for (std::size_t i = 0; i < 3; ++i) {
            if (targets[i] != values[i]) {
                dirty = true;
                break;
            }
        }
        if (dirty) {
            for (std::size_t i = 0; i < 3; ++i) {
                const float out_val = (i == 2) ? targets[i] : (targets[i] / angle_to_deg);
                WriteLeFloat(block, fields[i], out_val);
            }
            writer.WriteBytes(setup_addr_ + min_off, block.data() + min_off, block_len - min_off);
            written_ = targets;
        }
        if (untouched) {
            written_.fill(std::numeric_limits<float>::quiet_NaN());
        }
        return dirty;
    }

    /// Writes the game's original camera values back before saving a state.
    bool RestoreVanilla(const GameConfig& cfg, const Reader& reader, Writer& writer) {
        if (setup_addr_ == 0 || !HasWritten()) {
            return false;
        }
        for (float v : base_) {
            if (std::isnan(v)) {
                return false;
            }
        }
        const CameraConfig& cam = cfg.camera;
        const std::array<uint32_t, 3> fields{cam.pitch_off, cam.yaw_off, cam.distance_off};
        const uint32_t max_off = std::max({fields[0], fields[1], fields[2]});
        const uint32_t min_off = std::min({fields[0], fields[1], fields[2]});
        const std::size_t block_len = static_cast<std::size_t>(max_off) + 4u;
        std::vector<uint8_t> block(block_len);
        if (!reader.ReadBytes(setup_addr_, block.data(), block.size())) {
            return false;
        }
        const float angle_to_deg =
            cam.radians ? static_cast<float>(180.0 / std::numbers::pi) : 1.0f;
        for (std::size_t i = 0; i < 3; ++i) {
            const float out_val = (i == 2) ? base_[i] : (base_[i] / angle_to_deg);
            WriteLeFloat(block, fields[i], out_val);
        }
        const bool ok =
            writer.WriteBytes(setup_addr_ + min_off, block.data() + min_off, block_len - min_off);
        if (ok) {
            written_.fill(std::numeric_limits<float>::quiet_NaN());
        }
        return ok;
    }

    float CirclePadTurnDeg() const {
        return stick_turn_deg_;
    }
    float YawOffsetDeg() const {
        return yaw_off_;
    }
    float PitchOffsetDeg() const {
        return pitch_off_;
    }
    float ShownZoom() const {
        return zoom_shown_;
    }
    bool HasWritten() const {
        return !std::isnan(written_[0]) || !std::isnan(written_[1]) || !std::isnan(written_[2]);
    }

private:
    uint32_t setup_addr_ = 0;
    std::array<float, 3> base_{{
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::quiet_NaN(),
    }};
    std::array<float, 3> written_{{
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::quiet_NaN(),
    }};
    float zoom_shown_ = 1.0f;
    float yaw_off_ = 0.0f;
    float pitch_off_ = 0.0f;
    float stick_turn_deg_ = 0.0f;
    int last_zone_ = -1;
    float resolve_accum_sec_ = 1.0f;
};

// ---- PK6 / PK7 party & bag decoding (foundation for Tier 2 Companion) ----

inline constexpr std::size_t kPkStoredSize = 0xE8;
inline constexpr std::size_t kPkPartySize = 0x104;

struct PartyMon {
    uint32_t encryption_constant = 0;
    uint16_t species = 0;
    uint8_t form = 0;
    bool female = false;
    bool genderless = false;
    uint16_t held_item = 0;
    uint8_t ability = 0;
    uint8_t nature = 0;
    uint32_t exp = 0;
    std::string nickname_ascii;
    std::array<uint16_t, 4> moves{};
    std::array<uint8_t, 4> pp{};
    bool is_egg = false;
    bool shiny = false;
    uint32_t status = 0;
    uint8_t level = 0;
    uint16_t hp = 0;
    uint16_t max_hp = 0;
    std::array<uint16_t, 5> stats{}; // Atk, Def, Spe, SpA, SpD
};

struct BagItem {
    uint16_t id = 0;
    uint16_t count = 0;
    PocketKind pocket = PocketKind::Items;
};

struct CompanionSample {
    std::vector<PartyMon> party;
    std::vector<BagItem> bag;
    uint8_t language = 0;
    uint16_t zone = 0;
};

inline constexpr std::array<std::array<uint8_t, 4>, 24> kBlockOrders{{
    {0, 1, 2, 3}, {0, 1, 3, 2}, {0, 2, 1, 3}, {0, 2, 3, 1}, {0, 3, 1, 2}, {0, 3, 2, 1},
    {1, 0, 2, 3}, {1, 0, 3, 2}, {1, 2, 0, 3}, {1, 2, 3, 0}, {1, 3, 0, 2}, {1, 3, 2, 0},
    {2, 0, 1, 3}, {2, 0, 3, 1}, {2, 1, 0, 3}, {2, 1, 3, 0}, {2, 3, 0, 1}, {2, 3, 1, 0},
    {3, 0, 1, 2}, {3, 0, 2, 1}, {3, 1, 0, 2}, {3, 1, 2, 0}, {3, 2, 0, 1}, {3, 2, 1, 0},
}};

/// Decrypts, unshuffles, and checksum-verifies a 0x104-byte PK6/PK7 party record.
inline std::optional<std::array<uint8_t, kPkPartySize>> DecryptPk(
    std::span<const uint8_t> raw) {
    if (raw.size() < kPkPartySize) {
        return std::nullopt;
    }
    const uint32_t ec = ReadLe32(raw, 0);
    std::array<uint8_t, kPkPartySize> dec{};
    std::memcpy(dec.data(), raw.data(), kPkPartySize);

    uint32_t seed = ec;
    for (std::size_t i = 8; i < kPkPartySize; i += 2) {
        if (i == kPkStoredSize) {
            seed = ec;
        }
        seed = seed * 0x41C64E6Du + 0x6073u;
        const uint16_t w = static_cast<uint16_t>(ReadLe16(raw, i) ^ static_cast<uint16_t>(seed >> 16));
        dec[i] = static_cast<uint8_t>(w & 0xFFu);
        dec[i + 1] = static_cast<uint8_t>((w >> 8) & 0xFFu);
    }

    std::array<uint8_t, kPkPartySize> plain = dec;
    const auto& order = kBlockOrders[((ec >> 13) & 31u) % 24u];
    for (std::size_t k = 0; k < 4; ++k) {
        const std::size_t dest = order[k];
        std::memcpy(plain.data() + 8 + 56 * dest, dec.data() + 8 + 56 * k, 56);
    }

    uint16_t sum = 0;
    for (std::size_t i = 8; i < kPkStoredSize; i += 2) {
        sum = static_cast<uint16_t>(sum + ReadLe16(plain, i));
    }
    if (sum != ReadLe16(plain, 6)) {
        return std::nullopt;
    }
    return plain;
}

inline std::optional<PartyMon> DecodeMon(std::span<const uint8_t> raw) {
    const auto plain = DecryptPk(raw);
    if (!plain) {
        return std::nullopt;
    }
    const std::span<const uint8_t> p{*plain};
    const uint16_t species = ReadLe16(p, 0x08);
    if (species == 0) {
        return std::nullopt;
    }
    PartyMon mon;
    mon.encryption_constant = ReadLe32(p, 0x00);
    mon.species = species;
    mon.form = static_cast<uint8_t>(p[0x1D] >> 3);
    mon.female = (p[0x1D] & 2u) != 0;
    mon.genderless = (p[0x1D] & 4u) != 0;
    mon.held_item = ReadLe16(p, 0x0A);
    mon.ability = p[0x14];
    mon.nature = p[0x1C];
    mon.exp = ReadLe32(p, 0x10);
    for (std::size_t i = 0; i < 12; ++i) {
        const uint16_t ch = ReadLe16(p, 0x40 + i * 2);
        if (ch == 0) {
            break;
        }
        mon.nickname_ascii.push_back((ch >= 0x20 && ch <= 0x7E) ? static_cast<char>(ch) : '?');
    }
    for (std::size_t i = 0; i < 4; ++i) {
        mon.moves[i] = ReadLe16(p, 0x5A + i * 2);
        mon.pp[i] = p[0x62 + i];
    }
    mon.is_egg = ((ReadLe32(p, 0x74) >> 30) & 1u) != 0;
    const uint32_t pid = ReadLe32(p, 0x18);
    const uint16_t tid = ReadLe16(p, 0x0C);
    const uint16_t sid = ReadLe16(p, 0x0E);
    mon.shiny = static_cast<uint16_t>(tid ^ sid ^ static_cast<uint16_t>(pid >> 16) ^
                                      static_cast<uint16_t>(pid & 0xFFFFu)) < 16u;
    mon.status = ReadLe32(p, 0xE8);
    mon.level = p[0xEC];
    mon.hp = ReadLe16(p, 0xF0);
    mon.max_hp = ReadLe16(p, 0xF2);
    for (std::size_t i = 0; i < 5; ++i) {
        mon.stats[i] = ReadLe16(p, 0xF4 + i * 2);
    }
    return mon;
}

inline std::optional<CompanionSample> ReadSample(const GameConfig& cfg, const Reader& reader) {
    CompanionSample sample;

    std::vector<uint8_t> party_buf(static_cast<std::size_t>(cfg.party_stride) * 6u);
    if (!reader.ReadBytes(cfg.party, party_buf.data(), party_buf.size())) {
        return std::nullopt;
    }
    for (std::size_t slot = 0; slot < 6; ++slot) {
        std::array<uint8_t, kPkPartySize> raw{};
        const std::size_t base = slot * cfg.party_stride;
        std::memcpy(raw.data(), party_buf.data() + base, kPkStoredSize);
        std::memcpy(raw.data() + kPkStoredSize, party_buf.data() + base + cfg.party_stats_at,
                    kPkPartySize - kPkStoredSize);
        if (auto mon = DecodeMon(raw)) {
            sample.party.push_back(std::move(*mon));
        }
    }

    reader.Read8(cfg.my_status + cfg.language_at, sample.language);
    reader.Read16(cfg.zone, sample.zone);

    for (uint8_t p_idx = 0; p_idx < cfg.pocket_count; ++p_idx) {
        const PocketDef& pocket = cfg.pockets[p_idx];
        std::vector<uint8_t> pbuf(static_cast<std::size_t>(pocket.capacity) * 4u);
        if (!reader.ReadBytes(cfg.bag + pocket.offset, pbuf.data(), pbuf.size())) {
            continue;
        }
        for (uint32_t i = 0; i < pocket.capacity; ++i) {
            uint16_t id = 0;
            uint16_t count = 0;
            if (cfg.is_gen7) {
                const uint32_t v = ReadLe32(pbuf, i * 4u);
                id = static_cast<uint16_t>(v & 0x3FFu);
                count = static_cast<uint16_t>((v >> 10) & 0x3FFu);
            } else {
                id = ReadLe16(pbuf, i * 4u);
                count = ReadLe16(pbuf, i * 4u + 2u);
            }
            if (id == 0) {
                break;
            }
            sample.bag.push_back({id, count, pocket.kind});
        }
    }

    return sample;
}

// ---- Battle controller & battler reader (Gen 6 & Gen 7, for live Battle Hints) ----

enum class BattleInputState : uint8_t {
    None = 0,
    ActionSelect = 1,
    MoveSelect = 2,
    BagOpen = 3,
    PartyOpen = 4,
};

struct BattleMove {
    uint16_t id = 0;
    uint8_t pp = 0;
    uint8_t max_pp = 0;
};

struct BattleMon {
    uint16_t species = 0;
    uint8_t level = 0;
    uint16_t hp = 0;
    uint16_t max_hp = 0;
    std::array<BattleMove, 4> moves{};
    uint8_t move_count = 0;
};

struct BattleSnapshot {
    bool active = false;
    BattleInputState input = BattleInputState::None;
    std::optional<BattleMon> player;
    std::optional<BattleMon> foe;
};

inline std::optional<BattleMon> DecodeBattleMon(std::span<const uint8_t> rec, uint32_t moves_at) {
    if (rec.size() < moves_at + 4u * 14u) {
        return std::nullopt;
    }
    const uint16_t species = ReadLe16(rec, 0x0C);
    if (species == 0 || species > 809) {
        return std::nullopt;
    }
    BattleMon mon;
    mon.species = species;
    mon.max_hp = ReadLe16(rec, 0x0E);
    mon.hp = ReadLe16(rec, 0x10);
    mon.level = rec[0x18];
    for (uint8_t i = 0; i < 4; ++i) {
        const std::size_t o = moves_at + static_cast<std::size_t>(i) * 14u;
        const uint16_t id = ReadLe16(rec, o);
        if (id > 0 && id <= 1000) {
            mon.moves[mon.move_count++] = {id, rec[o + 2u], rec[o + 3u]};
        }
    }
    return mon;
}

inline BattleInputState DecodeGen6BattleInput(std::span<const uint8_t> ui, uint32_t bag_ui_at) {
    if (ui.size() < 0x18) {
        return BattleInputState::None;
    }
    switch (ui[0x17]) {
    case 1:
        return BattleInputState::ActionSelect;
    case 2:
        return BattleInputState::MoveSelect;
    default: {
        const uint32_t cmd = ReadLe32(ui, 0);
        const uint32_t mov = ReadLe32(ui, 4);
        const uint32_t up = ReadLe32(ui, 0x0C);
        if (cmd == 0 && mov == 0 && up == 0) {
            const uint32_t sub = ReadLe32(ui, 0x10);
            if (sub == 1) {
                const bool bag_up =
                    (bag_ui_at == 0) || (ui.size() >= bag_ui_at + 4u && InHeap(ReadLe32(ui, bag_ui_at)));
                return bag_up ? BattleInputState::BagOpen : BattleInputState::None;
            }
            if (sub == 2) {
                return BattleInputState::PartyOpen;
            }
        }
        return BattleInputState::None;
    }
    }
}

inline BattleInputState DecodeGen7BattleInput(uint8_t menu, uint8_t submenu) {
    if (menu == 5) {
        return BattleInputState::ActionSelect;
    }
    if (menu == 2) {
        return BattleInputState::MoveSelect;
    }
    if (menu == 1) {
        if (submenu == 3) {
            return BattleInputState::BagOpen;
        }
        if (submenu == 2) {
            return BattleInputState::PartyOpen;
        }
    }
    return BattleInputState::None;
}

inline BattleSnapshot ReadBattleSnapshot(const GameConfig& cfg, const Reader& reader) {
    BattleSnapshot snap;
    const std::size_t mon_bytes = static_cast<std::size_t>(cfg.battle_moves_at) + 4u * 14u;
    std::vector<uint8_t> rec(mon_bytes);

    if (cfg.is_gen7) {
        const auto m_addr = ResolveChained(cfg.battle_menu, cfg.battle_menu_path, reader);
        const auto s_addr = ResolveChained(cfg.battle_submenu, cfg.battle_submenu_path, reader);
        uint8_t m = 0;
        uint8_t s = 0;
        if (!m_addr || !reader.Read8(*m_addr, m)) {
            return snap;
        }
        if (s_addr) {
            reader.Read8(*s_addr, s);
        }
        snap.active = (m != 0);
        snap.input = DecodeGen7BattleInput(m, s);
        uint32_t p_ptr = 0;
        uint32_t f_ptr = 0;
        if (reader.Read32(cfg.battler_player, p_ptr) && InHeap(p_ptr) &&
            reader.ReadBytes(p_ptr, rec.data(), rec.size())) {
            snap.player = DecodeBattleMon(rec, cfg.battle_moves_at);
        }
        if (reader.Read32(cfg.battler_foe, f_ptr) && InHeap(f_ptr) &&
            reader.ReadBytes(f_ptr, rec.data(), rec.size())) {
            snap.foe = DecodeBattleMon(rec, cfg.battle_moves_at);
        }
        return snap;
    }

    if (cfg.battle_ui == 0) {
        return snap;
    }
    const std::size_t ui_bytes = std::max<std::size_t>(0x18u, cfg.bag_ui_at ? cfg.bag_ui_at + 4u : 0u);
    std::vector<uint8_t> ui(ui_bytes);
    if (!reader.ReadBytes(cfg.battle_ui, ui.data(), ui.size())) {
        return snap;
    }
    snap.input = DecodeGen6BattleInput(ui, cfg.bag_ui_at);
    const uint32_t panel = ReadLe32(ui, 0);
    if (InHeap(panel)) {
        snap.active = true;
        uint32_t p_ptr = 0;
        uint32_t f_ptr = 0;
        if (reader.Read32(panel + cfg.panel_player, p_ptr) && InHeap(p_ptr) &&
            reader.ReadBytes(p_ptr, rec.data(), rec.size())) {
            snap.player = DecodeBattleMon(rec, cfg.battle_moves_at);
        }
        if (reader.Read32(panel + cfg.panel_foe, f_ptr) && InHeap(f_ptr) &&
            reader.ReadBytes(f_ptr, rec.data(), rec.size())) {
            snap.foe = DecodeBattleMon(rec, cfg.battle_moves_at);
        }
    }
    return snap;
}

} // namespace FrameXr::Input::PokeDaisy3ds
