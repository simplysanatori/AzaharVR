// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://github.com/lidor30/pokedaisy
// RomFS paths, GARC/LZ11/text/move/personal/type/zone/wild/icon decoders adapted from
// PokeDaisy's N3dsLayout.kt, Gen6Text.kt, Gen6Icons.kt, and Gen5Lz.kt.
//
// Zero copyrighted game text or art is bundled: everything is read live from the player's own
// running 3DS title via an abstract RomFS reader callback. Pure C++20 (unit-tested directly).

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "frame_xr/input/pokedaisy_3ds.h"

namespace FrameXr::Input::PokeDaisy3ds {

// ---- Per-engine RomFS layout (XY / ORAS / SM) ----

enum class GameFamily : uint8_t {
    XY,
    ORAS,
    SM,
};

struct RomFsLayout {
    GameFamily family = GameFamily::XY;
    std::string_view text_prefix = "a/0/7/";
    // Index by save language (1..8): 0 means fallback to English.
    std::array<int, 9> text_archive_for_lang{};
    int species_file = 80;
    int moves_file = 13;
    int items_file = 96;
    int abilities_file = 34;
    int natures_file = 47;
    int types_file = 17;
    int places_file = 72;
    std::string_view moves_path = "a/2/1/2";
    bool moves_packed = false;
    std::string_view personal_path = "a/2/1/8";
    std::string_view zones_path = "a/0/1/2";
    int zone_records_file = -1; // negative = from end
    uint32_t zone_record_size = 0x38;
    uint16_t zone_place_mask = 0x1FF;
    std::string_view icon_path = "a/0/9/3";
    bool icons_gen7 = false;
    uint16_t max_species = 721;

    std::string TextArchivePath(uint8_t language) const {
        int num = (language < text_archive_for_lang.size()) ? text_archive_for_lang[language] : 0;
        if (num == 0) {
            num = text_archive_for_lang[2]; // English fallback
        }
        return std::string(text_prefix) + std::to_string(num);
    }
};

inline constexpr RomFsLayout kLayoutXY{
    .family = GameFamily::XY,
    .text_prefix = "a/0/7/",
    .text_archive_for_lang = {0, 3, 4, 5, 6, 7, 0, 8, 9},
    .species_file = 80,
    .moves_file = 13,
    .items_file = 96,
    .abilities_file = 34,
    .natures_file = 47,
    .types_file = 17,
    .places_file = 72,
    .moves_path = "a/2/1/2",
    .moves_packed = false,
    .personal_path = "a/2/1/8",
    .zones_path = "a/0/1/2",
    .zone_records_file = -1,
    .zone_record_size = 0x38,
    .zone_place_mask = 0x1FF,
    .icon_path = "a/0/9/3",
    .icons_gen7 = false,
    .max_species = 721,
};

inline constexpr RomFsLayout kLayoutOras{
    .family = GameFamily::ORAS,
    .text_prefix = "a/0/7/",
    .text_archive_for_lang = {0, 2, 3, 4, 5, 6, 0, 7, 8},
    .species_file = 98,
    .moves_file = 14,
    .items_file = 114,
    .abilities_file = 37,
    .natures_file = 51,
    .types_file = 18,
    .places_file = 90,
    .moves_path = "a/1/8/9",
    .moves_packed = true,
    .personal_path = "a/1/9/5",
    .zones_path = "a/0/1/3",
    .zone_records_file = -2,
    .zone_record_size = 0x38,
    .zone_place_mask = 0x1FF,
    .icon_path = "a/0/9/1",
    .icons_gen7 = false,
    .max_species = 721,
};

inline constexpr RomFsLayout kLayoutSm{
    .family = GameFamily::SM,
    .text_prefix = "a/0/3/",
    .text_archive_for_lang = {0, 1, 2, 3, 4, 5, 0, 6, 7},
    .species_file = 55,
    .moves_file = 113,
    .items_file = 36,
    .abilities_file = 96,
    .natures_file = 87,
    .types_file = 107,
    .places_file = 67,
    .moves_path = "a/0/1/1",
    .moves_packed = true,
    .personal_path = "a/0/1/7",
    .zones_path = "a/0/7/7",
    .zone_records_file = 0,
    .zone_record_size = 0x54,
    .zone_place_mask = 0xFFFF,
    .icon_path = "a/0/6/2",
    .icons_gen7 = true,
    .max_species = 807,
};

inline const RomFsLayout& LayoutForTitle(uint64_t title_id) {
    switch (title_id) {
    case kTitleOmegaRuby:
    case kTitleAlphaSapphire:
        return kLayoutOras;
    case kTitlePokemonSun:
    case kTitlePokemonMoon:
        return kLayoutSm;
    default:
        return kLayoutXY;
    }
}

// ---- LZ10 / LZ11 decompression ----

inline std::vector<uint8_t> DecompressLz(std::span<const uint8_t> d) {
    if (d.size() < 4) {
        return {};
    }
    const uint8_t type = d[0];
    if (type != 0x10 && type != 0x11) {
        return {};
    }
    uint32_t size = static_cast<uint32_t>(d[1]) | (static_cast<uint32_t>(d[2]) << 8) |
                    (static_cast<uint32_t>(d[3]) << 16);
    std::size_t p = 4;
    if (size == 0 && d.size() >= 8) {
        size = ReadLe32(d, 4);
        p = 8;
    }
    if (size == 0 || size > (16u << 20)) {
        return {};
    }
    std::vector<uint8_t> out(size);
    std::size_t o = 0;
    while (o < size) {
        if (p >= d.size()) {
            return {};
        }
        const uint8_t flags = d[p++];
        for (int bit = 7; bit >= 0 && o < size; --bit) {
            if (((flags >> bit) & 1u) == 0) {
                if (p >= d.size()) {
                    return {};
                }
                out[o++] = d[p++];
                continue;
            }
            uint32_t n = 0;
            uint32_t disp = 0;
            if (type == 0x10) {
                if (p + 2 > d.size()) {
                    return {};
                }
                const uint16_t v = static_cast<uint16_t>((d[p] << 8) | d[p + 1]);
                p += 2;
                n = (v >> 12) + 3u;
                disp = (v & 0xFFFu) + 1u;
            } else {
                if (p >= d.size()) {
                    return {};
                }
                const uint8_t a = d[p];
                switch (a >> 4) {
                case 0:
                    if (p + 3 > d.size()) {
                        return {};
                    }
                    n = (static_cast<uint32_t>(a & 0xFu) << 4) | (d[p + 1] >> 4);
                    n += 0x11u;
                    disp = (static_cast<uint32_t>(d[p + 1] & 0xFu) << 8) | d[p + 2];
                    disp += 1u;
                    p += 3;
                    break;
                case 1:
                    if (p + 4 > d.size()) {
                        return {};
                    }
                    n = (static_cast<uint32_t>(a & 0xFu) << 12) |
                        (static_cast<uint32_t>(d[p + 1]) << 4) | (d[p + 2] >> 4);
                    n += 0x111u;
                    disp = (static_cast<uint32_t>(d[p + 2] & 0xFu) << 8) | d[p + 3];
                    disp += 1u;
                    p += 4;
                    break;
                default:
                    if (p + 2 > d.size()) {
                        return {};
                    }
                    n = (a >> 4) + 1u;
                    disp = (static_cast<uint32_t>(a & 0xFu) << 8) | d[p + 1];
                    disp += 1u;
                    p += 2;
                    break;
                }
            }
            if (disp == 0 || disp > o) {
                return {};
            }
            for (uint32_t k = 0; k < n && o < size; ++k) {
                out[o] = out[o - disp];
                ++o;
            }
        }
    }
    return out;
}

inline std::vector<uint8_t> MaybeUnlz(std::span<const uint8_t> f) {
    if (!f.empty() && f[0] == 0x11) {
        return DecompressLz(f);
    }
    return {f.begin(), f.end()};
}

// ---- GARC ("CRAG") and packed ("WD" / "EA" / "ZO") containers ----

inline std::vector<std::vector<uint8_t>> ParseGarcFiles(std::span<const uint8_t> blob) {
    std::vector<std::vector<uint8_t>> out;
    if (blob.size() < 0x1C || std::memcmp(blob.data(), "CRAG", 4) != 0) {
        return out;
    }
    const uint32_t header_size = ReadLe32(blob, 4);
    const uint32_t data_off = ReadLe32(blob, 0x10);
    if (header_size + 8u > blob.size() || data_off > blob.size()) {
        return out;
    }
    std::size_t o = header_size;
    if (std::memcmp(blob.data() + o, "OTAF", 4) != 0) {
        return out;
    }
    o += ReadLe32(blob, o + 4);
    if (o + 12u > blob.size() || std::memcmp(blob.data() + o, "BTAF", 4) != 0) {
        return out;
    }
    const uint32_t count = ReadLe32(blob, o + 8);
    std::size_t p = o + 12u;
    out.reserve(std::min<uint32_t>(count, 4096u));
    for (uint32_t i = 0; i < count; ++i) {
        if (p + 4u > blob.size()) {
            break;
        }
        const uint32_t bits = ReadLe32(blob, p);
        p += 4u;
        bool have_first = false;
        std::vector<uint8_t> entry;
        for (int bit = 0; bit < 32; ++bit) {
            if (((bits >> bit) & 1u) == 0) {
                continue;
            }
            if (p + 12u > blob.size()) {
                return out;
            }
            const uint32_t start = ReadLe32(blob, p);
            const uint32_t end = ReadLe32(blob, p + 4u);
            p += 12u;
            if (!have_first && end >= start &&
                static_cast<uint64_t>(data_off) + end <= blob.size()) {
                entry.assign(blob.begin() + data_off + start, blob.begin() + data_off + end);
                have_first = true;
            }
        }
        out.push_back(std::move(entry));
    }
    return out;
}

inline std::vector<std::vector<uint8_t>> ParsePacked(std::span<const uint8_t> f) {
    std::vector<std::vector<uint8_t>> out;
    if (f.size() < 8) {
        return out;
    }
    const uint16_t n = ReadLe16(f, 2);
    if (4u + 4u * (static_cast<std::size_t>(n) + 1u) > f.size()) {
        return out;
    }
    out.reserve(n);
    for (uint16_t i = 0; i < n; ++i) {
        const uint32_t a = ReadLe32(f, 4u + 4u * i);
        const uint32_t z = ReadLe32(f, 8u + 4u * i);
        if (z < a || z > f.size()) {
            out.emplace_back();
        } else {
            out.emplace_back(f.begin() + a, f.begin() + z);
        }
    }
    return out;
}

// ---- Gen 6/7 XOR-encrypted UTF-16LE text decoder ----

inline void AppendUtf8(std::string& dst, uint32_t cp) {
    if (cp < 0x80u) {
        dst.push_back(static_cast<char>(cp));
    } else if (cp < 0x800u) {
        dst.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        dst.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        dst.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

inline std::vector<std::string> DecodeTextLines(std::span<const uint8_t> f) {
    std::vector<std::string> out;
    if (f.size() < 0x10) {
        return out;
    }
    const uint16_t line_count = ReadLe16(f, 2);
    const uint32_t base = ReadLe32(f, 0x0C);
    if (static_cast<uint64_t>(base) + 4u + static_cast<uint64_t>(line_count) * 8u > f.size()) {
        return out;
    }
    uint16_t key = 0x7C89u;
    out.reserve(line_count);
    for (uint16_t i = 0; i < line_count; ++i) {
        const uint32_t off = ReadLe32(f, base + 4u + i * 8u);
        const uint16_t len = ReadLe16(f, base + 8u + i * 8u);
        if (static_cast<uint64_t>(base) + off + static_cast<uint64_t>(len) * 2u > f.size()) {
            out.emplace_back();
            key = static_cast<uint16_t>(key + 0x2983u);
            continue;
        }
        std::vector<uint16_t> chars(len);
        uint16_t k = key;
        for (uint16_t j = 0; j < len; ++j) {
            chars[j] = static_cast<uint16_t>(ReadLe16(f, base + off + j * 2u) ^ k);
            k = static_cast<uint16_t>((k << 3) | (k >> 13));
        }
        key = static_cast<uint16_t>(key + 0x2983u);

        std::string s;
        for (uint16_t j = 0; j < len;) {
            const uint16_t c = chars[j];
            if (c == 0) {
                break;
            }
            if (c == 0x10) {
                const uint16_t arg_words = (j + 1 < len) ? chars[j + 1] : 0;
                j = static_cast<uint16_t>(j + 2u + arg_words);
                continue;
            }
            if (c == 0xE07F) {
                s.push_back(' ');
            } else if (c == 0xE08E) {
                AppendUtf8(s, 0x2642u); // male
            } else if (c == 0xE08F) {
                AppendUtf8(s, 0x2640u); // female
            } else {
                AppendUtf8(s, c);
            }
            ++j;
        }
        out.push_back(std::move(s));
    }
    return out;
}

// ---- Level-3 RomFS reader (works directly on FileSys::RomFSReader or raw RomFS bytes) ----

class RomFsView {
public:
    using ReadFn = std::function<std::size_t(uint64_t offset, std::size_t len, uint8_t* out)>;

    bool Open(ReadFn read_fn, uint64_t total_size) {
        read_ = std::move(read_fn);
        total_size_ = total_size;
        if (!read_ || total_size_ < 0x28) {
            return false;
        }
        std::array<uint8_t, 0x28> head{};
        if (read_(0, head.size(), head.data()) != head.size()) {
            return false;
        }
        uint64_t l3_base = 0;
        if (std::memcmp(head.data(), "IVFC", 4) == 0) {
            std::array<uint8_t, 0x60> iv{};
            if (total_size_ < iv.size() || read_(0, iv.size(), iv.data()) != iv.size()) {
                return false;
            }
            const uint64_t master = ReadLe32(iv, 8);
            const uint32_t shift = ReadLe32(iv, 0x4C);
            if (shift > 24) {
                return false;
            }
            const uint64_t block_size = 1ull << shift;
            l3_base = ((0x60ull + master + block_size - 1ull) / block_size) * block_size;
            if (l3_base + 0x28 > total_size_ ||
                read_(l3_base, head.size(), head.data()) != head.size()) {
                return false;
            }
        }
        if (ReadLe32(head, 0) != 0x28u) {
            return false;
        }
        const uint32_t dir_off = ReadLe32(head, 0x0C);
        const uint32_t dir_len = ReadLe32(head, 0x10);
        const uint32_t file_off = ReadLe32(head, 0x1C);
        const uint32_t file_len = ReadLe32(head, 0x20);
        const uint32_t data_off = ReadLe32(head, 0x24);
        if (dir_len > (32u << 20) || file_len > (32u << 20) ||
            l3_base + dir_off + dir_len > total_size_ ||
            l3_base + file_off + file_len > total_size_ || l3_base + data_off > total_size_) {
            return false;
        }
        dirs_.resize(dir_len);
        files_.resize(file_len);
        if (read_(l3_base + dir_off, dir_len, dirs_.data()) != dir_len ||
            read_(l3_base + file_off, file_len, files_.data()) != file_len) {
            return false;
        }
        data_base_ = l3_base + data_off;
        return true;
    }

    std::optional<std::pair<uint64_t, uint64_t>> Find(std::string_view path) const {
        if (dirs_.empty() || files_.empty()) {
            return std::nullopt;
        }
        while (!path.empty() && path.front() == '/') {
            path.remove_prefix(1);
        }
        while (!path.empty() && path.back() == '/') {
            path.remove_suffix(1);
        }
        if (path.empty()) {
            return std::nullopt;
        }
        std::vector<std::string_view> parts;
        while (!path.empty()) {
            const auto slash = path.find('/');
            if (slash == std::string_view::npos) {
                parts.push_back(path);
                break;
            }
            if (slash > 0) {
                parts.push_back(path.substr(0, slash));
            }
            path.remove_prefix(slash + 1);
        }
        if (parts.empty()) {
            return std::nullopt;
        }
        constexpr uint32_t kNone = 0xFFFFFFFFu;
        uint32_t dir = 0;
        for (std::size_t i = 0; i < parts.size(); ++i) {
            if (dir + 0x18u > dirs_.size()) {
                return std::nullopt;
            }
            if (i + 1 == parts.size()) {
                uint32_t file = ReadLe32(dirs_, dir + 0x0Cu);
                while (file != kNone && file + 0x20u <= files_.size()) {
                    if (EntryNameMatches(files_, file + 0x1Cu, parts[i])) {
                        const uint64_t off = ReadLe32(files_, file + 0x08u) |
                                             (static_cast<uint64_t>(ReadLe32(files_, file + 0x0Cu)) << 32);
                        const uint64_t sz = ReadLe32(files_, file + 0x10u) |
                                            (static_cast<uint64_t>(ReadLe32(files_, file + 0x14u)) << 32);
                        return std::make_pair(data_base_ + off, sz);
                    }
                    file = ReadLe32(files_, file + 0x04u);
                }
                return std::nullopt;
            }
            uint32_t child = ReadLe32(dirs_, dir + 0x08u);
            while (child != kNone && child + 0x18u <= dirs_.size() &&
                   !EntryNameMatches(dirs_, child + 0x14u, parts[i])) {
                child = ReadLe32(dirs_, child + 0x04u);
            }
            if (child == kNone) {
                return std::nullopt;
            }
            dir = child;
        }
        return std::nullopt;
    }

    std::vector<uint8_t> ReadFile(std::string_view path, uint64_t max_bytes = 64u << 20) const {
        const auto found = Find(path);
        if (!found || found->second == 0 || found->second > max_bytes ||
            found->first + found->second > total_size_) {
            return {};
        }
        std::vector<uint8_t> buf(static_cast<std::size_t>(found->second));
        if (read_(found->first, buf.size(), buf.data()) != buf.size()) {
            return {};
        }
        return buf;
    }

    /// Reads one GARC entry's first sub-file without loading the whole archive (for large files).
    std::vector<uint8_t> ReadGarcEntry(std::string_view path, uint32_t index) const {
        const auto found = Find(path);
        if (!found || found->second < 0x1C) {
            return {};
        }
        const uint64_t at = found->first;
        const uint64_t size = found->second;
        std::array<uint8_t, 0x1C> head{};
        if (read_(at, head.size(), head.data()) != head.size() ||
            std::memcmp(head.data(), "CRAG", 4) != 0) {
            return {};
        }
        const uint32_t data_off = ReadLe32(head, 0x10);
        if (data_off == 0 || data_off > size || data_off > (4u << 20)) {
            return {};
        }
        std::vector<uint8_t> tables(data_off);
        if (read_(at, data_off, tables.data()) != data_off) {
            return {};
        }
        std::size_t o = ReadLe32(tables, 4);
        if (o + 8u > tables.size() || std::memcmp(tables.data() + o, "OTAF", 4) != 0) {
            return {};
        }
        o += ReadLe32(tables, o + 4u);
        if (o + 12u > tables.size() || std::memcmp(tables.data() + o, "BTAF", 4) != 0) {
            return {};
        }
        const uint32_t count = ReadLe32(tables, o + 8u);
        if (index >= count) {
            return {};
        }
        std::size_t p = o + 12u;
        for (uint32_t i = 0; i < count; ++i) {
            if (p + 4u > tables.size()) {
                return {};
            }
            const uint32_t bits = ReadLe32(tables, p);
            p += 4u;
            bool first = true;
            for (int bit = 0; bit < 32; ++bit) {
                if (((bits >> bit) & 1u) == 0) {
                    continue;
                }
                if (p + 12u > tables.size()) {
                    return {};
                }
                if (i == index && first) {
                    const uint32_t start = ReadLe32(tables, p);
                    const uint32_t end = ReadLe32(tables, p + 4u);
                    if (end < start || static_cast<uint64_t>(data_off) + end > size) {
                        return {};
                    }
                    std::vector<uint8_t> out(end - start);
                    if (read_(at + data_off + start, out.size(), out.data()) != out.size()) {
                        return {};
                    }
                    return out;
                }
                first = false;
                p += 12u;
            }
            if (i == index) {
                return {};
            }
        }
        return {};
    }

private:
    static bool EntryNameMatches(std::span<const uint8_t> meta, std::size_t len_off,
                                 std::string_view wanted) {
        if (len_off + 4u > meta.size()) {
            return false;
        }
        const uint32_t byte_len = ReadLe32(meta, len_off);
        if (byte_len != wanted.size() * 2u || len_off + 4u + byte_len > meta.size()) {
            return false;
        }
        for (std::size_t i = 0; i < wanted.size(); ++i) {
            const uint16_t ch = ReadLe16(meta, len_off + 4u + i * 2u);
            if (ch != static_cast<uint8_t>(wanted[i])) {
                return false;
            }
        }
        return true;
    }

    ReadFn read_;
    uint64_t total_size_ = 0;
    std::vector<uint8_t> dirs_;
    std::vector<uint8_t> files_;
    uint64_t data_base_ = 0;
};

// ---- Gen 6/7 18-type effectiveness chart (Fairy included) ----

inline constexpr std::size_t kTypeCount = 18;

inline constexpr std::array<std::string_view, kTypeCount> kTypeNames{{
    "Normal", "Fighting", "Flying", "Poison", "Ground", "Rock", "Bug", "Ghost", "Steel",
    "Fire", "Water", "Grass", "Electric", "Psychic", "Ice", "Dragon", "Dark", "Fairy",
}};

inline constexpr std::array<uint32_t, kTypeCount> kTypeColorsRgb{{
    0x9FA19Fu, 0xFF8000u, 0x81B9EFu, 0x9141CBu, 0x915121u, 0xAFA981u, 0x91A119u, 0x704170u, 0x60A1B8u,
    0xE62829u, 0x2980EFu, 0x3FA129u, 0xFAC000u, 0xEF4179u, 0x3DCEF3u, 0x5060E1u, 0x624D4Eu, 0xEF70EFu,
}};

// Encoded as 0 = 0x, 1 = 0.5x, 2 = 1x, 4 = 2x (multiply by 50 -> 0, 50, 100, 200 percent).
inline constexpr std::array<std::array<uint8_t, kTypeCount>, kTypeCount> kTypeChartHalf{{
    // Nor Fgt Fly Poi Grd Rck Bug Gho Stl Fir Wat Gra Ele Psy Ice Dra Drk Fai
    {{2, 2, 2, 2, 2, 1, 2, 0, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2}}, // Normal
    {{4, 2, 1, 1, 2, 4, 1, 0, 4, 2, 2, 2, 2, 1, 4, 2, 4, 1}}, // Fighting
    {{2, 4, 2, 2, 2, 1, 4, 2, 1, 2, 2, 4, 1, 2, 2, 2, 2, 2}}, // Flying
    {{2, 2, 2, 1, 1, 1, 2, 1, 0, 2, 2, 4, 2, 2, 2, 2, 2, 4}}, // Poison
    {{2, 2, 0, 4, 2, 4, 1, 2, 4, 4, 2, 1, 4, 2, 2, 2, 2, 2}}, // Ground
    {{2, 1, 4, 2, 1, 2, 4, 2, 1, 4, 2, 2, 2, 2, 4, 2, 2, 2}}, // Rock
    {{2, 1, 1, 1, 2, 2, 2, 1, 1, 1, 2, 4, 2, 4, 2, 2, 4, 1}}, // Bug
    {{0, 2, 2, 2, 2, 2, 2, 4, 2, 2, 2, 2, 2, 4, 2, 2, 1, 2}}, // Ghost
    {{2, 2, 2, 2, 2, 4, 2, 2, 1, 1, 1, 2, 1, 2, 4, 2, 2, 4}}, // Steel
    {{2, 2, 2, 2, 2, 1, 4, 2, 4, 1, 1, 4, 2, 2, 4, 1, 2, 2}}, // Fire
    {{2, 2, 2, 2, 4, 4, 2, 2, 2, 4, 1, 1, 2, 2, 2, 1, 2, 2}}, // Water
    {{2, 2, 1, 1, 4, 4, 1, 2, 1, 1, 4, 1, 2, 2, 2, 1, 2, 2}}, // Grass
    {{2, 2, 4, 2, 0, 2, 2, 2, 2, 2, 4, 1, 1, 2, 2, 1, 2, 2}}, // Electric
    {{2, 4, 2, 4, 2, 2, 2, 2, 1, 2, 2, 2, 2, 1, 2, 2, 0, 2}}, // Psychic
    {{2, 2, 4, 2, 4, 2, 2, 2, 1, 1, 1, 4, 2, 2, 1, 4, 2, 2}}, // Ice
    {{2, 2, 2, 2, 2, 2, 2, 2, 1, 2, 2, 2, 2, 2, 2, 4, 2, 0}}, // Dragon
    {{2, 1, 2, 2, 2, 2, 2, 4, 2, 2, 2, 2, 2, 4, 2, 2, 1, 1}}, // Dark
    {{2, 4, 2, 1, 2, 2, 2, 2, 1, 1, 2, 2, 2, 2, 2, 4, 4, 2}}, // Fairy
}};

/// Returns percent multiplier (0, 25, 50, 100, 200, 400) for move type `atk` vs defender types.
inline constexpr int TypeMultiplierPct(uint8_t atk, uint8_t def1, uint8_t def2) {
    if (atk >= kTypeCount || def1 >= kTypeCount) {
        return 100;
    }
    const int m1 = static_cast<int>(kTypeChartHalf[atk][def1]) * 50;
    if (def2 == def1 || def2 >= kTypeCount) {
        return m1;
    }
    const int m2 = static_cast<int>(kTypeChartHalf[atk][def2]) * 50;
    return (m1 * m2) / 100;
}

// ---- Cart data structures & loaders ----

struct MoveData {
    uint8_t type = 0;
    uint8_t category = 0; // 0 Status, 1 Physical, 2 Special
    uint8_t power = 0;
};

struct SpeciesTypes {
    uint8_t type1 = 0;
    uint8_t type2 = 0;
};

struct WildSlot {
    uint16_t species = 0;
    uint8_t form = 0;
    uint8_t min_level = 0;
    uint8_t max_level = 0;
    uint8_t percent = 0;
};

struct WildTable {
    std::string method;
    std::vector<WildSlot> slots;
};

struct CartDatabase {
    bool loaded = false;
    uint8_t language = 2;
    std::vector<std::string> species_names;
    std::vector<std::string> move_names;
    std::vector<std::string> item_names;
    std::vector<std::string> ability_names;
    std::vector<std::string> nature_names;
    std::vector<std::string> type_names;
    std::vector<std::string> place_names;
    std::vector<MoveData> moves;
    std::vector<SpeciesTypes> personal;
    std::vector<uint16_t> zone_to_place;
    std::vector<std::vector<WildTable>> zone_wild;

    std::string_view SpeciesName(uint16_t id) const {
        return id < species_names.size() ? std::string_view{species_names[id]} : std::string_view{};
    }
    std::string_view MoveName(uint16_t id) const {
        return id < move_names.size() ? std::string_view{move_names[id]} : std::string_view{};
    }
    std::string_view ItemName(uint16_t id) const {
        return id < item_names.size() ? std::string_view{item_names[id]} : std::string_view{};
    }
    std::string_view AbilityName(uint16_t id) const {
        return id < ability_names.size() ? std::string_view{ability_names[id]} : std::string_view{};
    }
    std::string_view NatureName(uint8_t id) const {
        return id < nature_names.size() ? std::string_view{nature_names[id]} : std::string_view{};
    }
    std::string_view PlaceName(uint16_t zone) const {
        if (zone >= zone_to_place.size()) {
            return {};
        }
        const uint16_t line = zone_to_place[zone];
        return line < place_names.size() ? std::string_view{place_names[line]} : std::string_view{};
    }
};

/// Parses a Gen 6 (XY / ORAS) zone "ZO" bundle into wild encounter tables.
inline std::vector<WildTable> ParseGen6ZoneWild(std::span<const uint8_t> zo, bool oras) {
    std::vector<WildTable> out;
    if (zo.size() < 0x18 || zo[0] != 'Z' || zo[1] != 'O') {
        return out;
    }
    const uint16_t sections = ReadLe16(zo, 2);
    if (sections < 4) {
        return out;
    }
    const uint32_t start = ReadLe32(zo, 4u + 3u * 4u);
    const uint32_t end = ReadLe32(zo, 4u + 4u * 4u);
    const uint32_t header = oras ? 0x0Eu : 0x10u;
    if (end <= start || end - start < header + 4u || end > zo.size()) {
        return out;
    }

    static constexpr std::array<uint8_t, 12> kGrass{{20, 20, 10, 10, 10, 10, 5, 5, 4, 4, 1, 1}};
    static constexpr std::array<uint8_t, 5> kWater{{50, 30, 15, 4, 1}};
    static constexpr std::array<uint8_t, 3> kRod{{60, 35, 5}};

    struct TableDef {
        const char* name;
        const uint8_t* rates;
        std::size_t count;
    };
    static constexpr std::array<TableDef, 10> kXyTables{{
        {"Grass / Cave", kGrass.data(), kGrass.size()},
        {"Yellow Flowers", kGrass.data(), kGrass.size()},
        {"Purple Flowers", kGrass.data(), kGrass.size()},
        {"Red Flowers", kGrass.data(), kGrass.size()},
        {"Tall Grass", kGrass.data(), kGrass.size()},
        {"Surfing", kWater.data(), kWater.size()},
        {"Rock Smash", kWater.data(), kWater.size()},
        {"Old Rod", kRod.data(), kRod.size()},
        {"Good Rod", kRod.data(), kRod.size()},
        {"Super Rod", kRod.data(), kRod.size()},
    }};
    static constexpr std::array<TableDef, 8> kOrasTables{{
        {"Grass / Cave", kGrass.data(), kGrass.size()},
        {"Tall Grass", kGrass.data(), kGrass.size()},
        {nullptr, kRod.data(), 3}, // DexNav hidden slots (skipped)
        {"Surfing", kWater.data(), kWater.size()},
        {"Rock Smash", kWater.data(), kWater.size()},
        {"Old Rod", kRod.data(), kRod.size()},
        {"Good Rod", kRod.data(), kRod.size()},
        {"Super Rod", kRod.data(), kRod.size()},
    }};

    uint32_t at = start + header;
    auto read_slot = [&](uint8_t pct) -> std::optional<WildSlot> {
        if (at + 4u > end) {
            return std::nullopt;
        }
        const uint16_t raw = ReadLe16(zo, at);
        const uint8_t lo = zo[at + 2u];
        const uint8_t hi = zo[at + 3u];
        at += 4u;
        const uint16_t species = raw & 0x7FFu;
        if (species == 0) {
            return std::nullopt;
        }
        return WildSlot{species, static_cast<uint8_t>(raw >> 11), std::min(lo, hi), std::max(lo, hi),
                        pct};
    };

    const TableDef* defs = oras ? kOrasTables.data() : kXyTables.data();
    const std::size_t def_count = oras ? kOrasTables.size() : kXyTables.size();
    for (std::size_t d = 0; d < def_count; ++d) {
        std::vector<WildSlot> slots;
        for (std::size_t i = 0; i < defs[d].count; ++i) {
            if (auto s = read_slot(defs[d].rates[i])) {
                slots.push_back(*s);
            }
        }
        if (defs[d].name && !slots.empty()) {
            out.push_back({defs[d].name, std::move(slots)});
        }
    }

    std::vector<WildSlot> hordes;
    for (int h = 0; h < 3; ++h) {
        for (int k = 0; k < 5; ++k) {
            if (auto s = read_slot(kRod[static_cast<std::size_t>(h)])) {
                hordes.push_back(*s);
            }
        }
    }
    if (!hordes.empty()) {
        out.push_back({"Hordes", std::move(hordes)});
    }
    return out;
}

inline CartDatabase LoadCartDatabase(const RomFsView& fs, const RomFsLayout& layout,
                                     uint8_t language) {
    CartDatabase db;
    db.language = language;

    // 1. Text archive
    const auto text_blob = fs.ReadFile(layout.TextArchivePath(language));
    if (!text_blob.empty()) {
        const auto files = ParseGarcFiles(text_blob);
        auto get_lines = [&](int idx) -> std::vector<std::string> {
            if (idx >= 0 && static_cast<std::size_t>(idx) < files.size()) {
                return DecodeTextLines(files[static_cast<std::size_t>(idx)]);
            }
            return {};
        };
        db.species_names = get_lines(layout.species_file);
        db.move_names = get_lines(layout.moves_file);
        db.item_names = get_lines(layout.items_file);
        db.ability_names = get_lines(layout.abilities_file);
        db.nature_names = get_lines(layout.natures_file);
        db.type_names = get_lines(layout.types_file);
        db.place_names = get_lines(layout.places_file);
    }

    // 2. Moves
    const auto moves_blob = fs.ReadFile(layout.moves_path);
    if (!moves_blob.empty()) {
        auto files = ParseGarcFiles(moves_blob);
        std::vector<std::vector<uint8_t>> records;
        if (layout.moves_packed && !files.empty()) {
            records = ParsePacked(files[0]);
        } else {
            records = std::move(files);
        }
        db.moves.reserve(records.size());
        for (const auto& r : records) {
            if (r.size() >= 6) {
                db.moves.push_back({r[0], r[2], r[3]});
            } else {
                db.moves.push_back({});
            }
        }
    }

    // 3. Personal (species types)
    const auto personal_blob = fs.ReadFile(layout.personal_path);
    if (!personal_blob.empty()) {
        const auto files = ParseGarcFiles(personal_blob);
        db.personal.reserve(files.size());
        for (const auto& r : files) {
            if (r.size() >= 8) {
                db.personal.push_back({r[6], r[7]});
            } else {
                db.personal.push_back({});
            }
        }
    }

    // 4. Zones + Gen 6 Wild tables
    const auto zones_blob = fs.ReadFile(layout.zones_path);
    if (!zones_blob.empty()) {
        const auto files = ParseGarcFiles(zones_blob);
        const int at = layout.zone_records_file < 0
                           ? static_cast<int>(files.size()) + layout.zone_records_file
                           : layout.zone_records_file;
        if (at >= 0 && static_cast<std::size_t>(at) < files.size()) {
            const auto all = MaybeUnlz(files[static_cast<std::size_t>(at)]);
            if (!all.empty() && layout.zone_record_size > 0 &&
                (all.size() % layout.zone_record_size) == 0) {
                const std::size_t n = all.size() / layout.zone_record_size;
                db.zone_to_place.resize(n);
                for (std::size_t z = 0; z < n; ++z) {
                    const uint16_t raw = ReadLe16(all, z * layout.zone_record_size + 0x1Cu);
                    db.zone_to_place[z] = raw & layout.zone_place_mask;
                }
            }
        }
        if (layout.family != GameFamily::SM) {
            const bool oras = layout.family == GameFamily::ORAS;
            const std::size_t drop = oras ? 2u : 1u;
            if (files.size() > drop) {
                const std::size_t count = files.size() - drop;
                db.zone_wild.resize(count);
                for (std::size_t z = 0; z < count; ++z) {
                    const auto zo = MaybeUnlz(files[z]);
                    db.zone_wild[z] = ParseGen6ZoneWild(zo, oras);
                }
            }
        }
    }

    db.loaded = !db.species_names.empty();
    return db;
}

// ---- Party Icon Decoders (Gen 6 CLIM & Gen 7 BFLIM -> 40x30 RGBA8888) ----

inline constexpr int kIconW = 40;
inline constexpr int kIconH = 30;

inline uint8_t Expand5To8(uint32_t v) {
    return static_cast<uint8_t>(((v & 31u) * 255u) / 31u);
}

inline uint32_t Rgba5551ToRgba8888(uint16_t v) {
    if ((v & 1u) == 0) {
        return 0u;
    }
    const uint32_t r = Expand5To8(v >> 11);
    const uint32_t g = Expand5To8(v >> 6);
    const uint32_t b = Expand5To8(v >> 1);
    return 0xFF000000u | (b << 16) | (g << 8) | r; // little-endian R,G,B,A
}

/// Decodes a Gen 6 (XY / ORAS) party icon into 40x30 RGBA8888 (R in low byte).
inline std::vector<uint32_t> DecodeIconGen6(std::span<const uint8_t> raw) {
    const auto d = MaybeUnlz(raw);
    if (d.size() < 4) {
        return {};
    }
    const uint16_t n = ReadLe16(d, 2);
    if (n == 0 || n > 256 || d.size() < 4u + 2u * n) {
        return {};
    }
    std::vector<uint32_t> pal(n);
    for (uint16_t i = 0; i < n; ++i) {
        pal[i] = Rgba5551ToRgba8888(ReadLe16(d, 4u + 2u * i));
    }
    const bool wide = n > 16;
    const std::size_t base = 4u + 2u * n;
    std::vector<uint32_t> out(static_cast<std::size_t>(kIconW * kIconH), 0u);
    for (int t = 0; t < 32; ++t) {
        const int tx = (t % 8) * 8;
        const int ty = (t / 8) * 8;
        for (int i = 0; i < 64; ++i) {
            const std::size_t k = wide ? (base + static_cast<std::size_t>(t) * 64u + i)
                                       : (base + static_cast<std::size_t>(t) * 32u + (i / 2));
            const uint8_t byte = (k < d.size()) ? d[k] : 0;
            const uint8_t idx = wide ? byte : ((i & 1) ? (byte & 0x0Fu) : (byte >> 4));
            const int x = tx + ((i & 1) | ((i >> 1) & 2) | ((i >> 2) & 4));
            const int y = ty + (((i >> 1) & 1) | ((i >> 2) & 2) | ((i >> 3) & 4));
            if (x < kIconW && y < kIconH && idx < n) {
                out[static_cast<std::size_t>(y * kIconW + x)] = pal[idx];
            }
        }
    }
    return out;
}

/// Decodes a Gen 7 (Sun / Moon) turned BFLIM party icon into 40x30 RGBA8888 (R in low byte).
inline std::vector<uint32_t> DecodeIconGen7(std::span<const uint8_t> raw) {
    const auto d = MaybeUnlz(raw);
    if (d.size() < 0x1028) {
        return {};
    }
    const std::size_t foot = d.size() - 0x28u;
    if (std::memcmp(d.data() + foot, "FLIM", 4) != 0) {
        return {};
    }
    auto stored = [&](int y, int x) -> uint32_t {
        const int t = (y / 8) * 4 + (x / 8);
        const int ix = x % 8;
        const int iy = y % 8;
        int idx = 0;
        for (int bit = 0; bit < 3; ++bit) {
            idx |= (((ix >> bit) & 1) << (2 * bit)) | (((iy >> bit) & 1) << (2 * bit + 1));
        }
        const std::size_t off = static_cast<std::size_t>(t * 64 + idx) * 2u;
        if (off + 2u > foot) {
            return 0u;
        }
        return Rgba5551ToRgba8888(ReadLe16(d, off));
    };
    std::vector<uint32_t> out(static_cast<std::size_t>(kIconW * kIconH), 0u);
    for (int y = 0; y < kIconH; ++y) {
        for (int x = 0; x < kIconW; ++x) {
            out[static_cast<std::size_t>(y * kIconW + x)] = stored(x + 12, 30 - y);
        }
    }
    return out;
}

} // namespace FrameXr::Input::PokeDaisy3ds
