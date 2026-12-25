// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#include <algorithm>
#include <array>
#include <mutex>
#include <utility>
#include <cryptopp/sha.h>
#include <fmt/format.h>
#include <json.hpp>
#include "core/file_sys/code_manifest.h"
#include "core/file_sys/ncch_container.h"
#include "core/memory.h"

namespace FileSys::CodeManifest {

namespace {

std::mutex g_mutex;
std::string g_notice;

std::string Sha256Hex(const u8* data, std::size_t size) {
    std::array<u8, CryptoPP::SHA256::DIGESTSIZE> digest;
    CryptoPP::SHA256().CalculateDigest(digest.data(), data, size);
    std::string hex;
    hex.reserve(digest.size() * 2);
    for (const u8 b : digest) {
        hex += fmt::format("{:02x}", b);
    }
    return hex;
}

bool ReadHashes(const nlohmann::json& j, const char* key, std::vector<std::string>& out) {
    const auto it = j.find(key);
    if (it == j.end()) {
        return true;
    }
    if (!it->is_array()) {
        return false;
    }
    for (const auto& h : *it) {
        std::string hex = h.is_string() ? h.get<std::string>() : std::string{};
        if (hex.size() != CryptoPP::SHA256::DIGESTSIZE * 2) {
            return false;
        }
        for (char& c : hex) {
            if (c >= 'A' && c <= 'F') {
                c = static_cast<char>(c - 'A' + 'a');
            }
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
                return false;
            }
        }
        out.push_back(std::move(hex));
    }
    return true;
}

} // namespace

std::optional<Manifest> Parse(std::string_view json, std::string* error) {
    const auto fail = [error](const char* why) -> std::optional<Manifest> {
        if (error) {
            *error = why;
        }
        return std::nullopt;
    };
    const auto j = nlohmann::json::parse(json, nullptr, false);
    if (!j.is_object()) {
        return fail("not a JSON object");
    }
    const auto format = j.find("format");
    if (format == j.end() || !format->is_number_integer() || format->get<s64>() != 1) {
        return fail("not format 1");
    }
    Manifest m;
    if (const auto bss = j.find("bss_size"); bss != j.end()) {
        u64 size = 0;
        if (bss->is_number_unsigned()) {
            size = bss->get<u64>();
        } else if (bss->is_string()) {
            const std::string text = bss->get<std::string>();
            if (text.size() < 3 || text.size() > 10 || text.compare(0, 2, "0x") != 0 ||
                text.find_first_not_of("0123456789abcdefABCDEF", 2) != std::string::npos) {
                return fail("bad bss_size");
            }
            size = std::stoull(text.substr(2), nullptr, 16);
        } else {
            return fail("bad bss_size");
        }
        if (size > Memory::PROCESS_IMAGE_MAX_SIZE) {
            return fail("bss_size is too large");
        }
        m.bss_size = static_cast<u32>(size);
    }
    if (!ReadHashes(j, "exheader_sha256", m.exheader_sha256) ||
        !ReadHashes(j, "code_sha256", m.code_sha256)) {
        return fail("bad SHA-256");
    }
    if (m.exheader_sha256.empty() && m.code_sha256.empty()) {
        return fail("no SHA-256 of the game it is for");
    }
    return m;
}

std::string ToJson(const Manifest& manifest) {
    nlohmann::json j;
    j["format"] = 1;
    if (manifest.bss_size != 0) {
        j["bss_size"] = fmt::format("0x{:X}", manifest.bss_size);
    }
    if (!manifest.exheader_sha256.empty()) {
        j["exheader_sha256"] = manifest.exheader_sha256;
    }
    if (!manifest.code_sha256.empty()) {
        j["code_sha256"] = manifest.code_sha256;
    }
    return j.dump(2) + "\n";
}

std::string ExheaderHash(const ExHeader_Header& exheader) {
    ExHeader_Header copy = exheader;
    copy.codeset_info.bss_size = 0;
    return Sha256Hex(reinterpret_cast<const u8*>(&copy), sizeof(copy));
}

std::string CodeHash(std::span<const u8> code) {
    return code.empty() ? std::string{} : Sha256Hex(code.data(), code.size());
}

bool Matches(const Manifest& manifest, std::string_view exheader_hash, std::string_view code_hash) {
    const auto has = [](const std::vector<std::string>& list, std::string_view hash) {
        return !hash.empty() && std::find(list.begin(), list.end(), hash) != list.end();
    };
    return has(manifest.exheader_sha256, exheader_hash) || has(manifest.code_sha256, code_hash);
}

std::optional<u32> BssSize(const Manifest& manifest, u32 game_bss, u32 data_end) {
    if (manifest.bss_size <= game_bss) {
        return game_bss;
    }
    const u64 end = u64{data_end} + ((u64{manifest.bss_size} + 0xFFF) & ~u64{0xFFF});
    if (end > Memory::PROCESS_IMAGE_VADDR_END) {
        return std::nullopt;
    }
    return manifest.bss_size;
}

void SetNotice(std::string text) {
    std::scoped_lock lock{g_mutex};
    g_notice = std::move(text);
}

std::string TakeNotice() {
    std::scoped_lock lock{g_mutex};
    return std::exchange(g_notice, {});
}

} // namespace FileSys::CodeManifest
