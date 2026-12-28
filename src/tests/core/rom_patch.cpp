// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharVR dsmods: BPS and xdelta3 patches (core/homebrew/rom_patch.h), against xdelta3 3.1.0's own
// output and an independent BPS encoder (rom_patch_fixtures.h), and against damaged patches.

#include <algorithm>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <catch2/catch_test_macros.hpp>
#include "common/file_util.h"
#include "core/homebrew/net.h"
#include "core/homebrew/rom_patch.h"
#include "tests/core/rom_patch_fixtures.h"

namespace RP = Homebrew::RomPatch;
namespace F = RomPatchFixtures;

namespace {

std::vector<u8> Base() {
    std::vector<u8> out(F::kBaseSize);
    u32 x = F::kSeed;
    for (auto& b : out) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        b = static_cast<u8>(x & 0xff);
    }
    return out;
}

std::string Sha256(const std::vector<u8>& data) {
    return Homebrew::Sha256Hex(
        std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
}

template <std::size_t N>
std::vector<u8> Bytes(const std::array<u8, N>& a) {
    return {a.begin(), a.end()};
}

struct Named {
    const char* name;
    std::vector<u8> patch;
    bool checked; ///< every window carries a checksum (xdelta3), or the format always does (BPS)
};

std::vector<Named> All() {
    return {
        {"xdelta3, no secondary compression", Bytes(F::kXdeltaPlain), true},
        {"xdelta3, DJW", Bytes(F::kXdeltaDjw), true},
        {"xdelta3, FGK", Bytes(F::kXdeltaFgk), true},
        {"xdelta3, LZMA", Bytes(F::kXdeltaLzma), true},
        {"xdelta3, LZMA, 16 KiB windows", Bytes(F::kXdeltaLzmaSmallWindows), true},
        {"xdelta3, no checksums", Bytes(F::kXdeltaNoChecksum), false},
        {"BPS", Bytes(F::kBps), true},
    };
}

} // namespace

TEST_CASE("ROM patch: what a patch is", "[rompatch]") {
    CHECK(RP::Detect(Bytes(F::kBps)) == RP::Format::Bps);
    CHECK(RP::Detect(Bytes(F::kXdeltaLzma)) == RP::Format::Xdelta);
    const std::vector<u8> ips{'P', 'A', 'T', 'C', 'H'};
    CHECK(RP::Detect(ips) == RP::Format::Unknown);
    CHECK(RP::Detect({}) == RP::Format::Unknown);
    std::vector<u8> out;
    CHECK(RP::ApplyToVector(Base(), ips, &out) == "The patch is not a BPS or xdelta file");
    CHECK(out.empty());
}

TEST_CASE("ROM patch: every kind gives xdelta3's own result", "[rompatch]") {
    const std::vector<u8> base = Base();
    for (const auto& p : All()) {
        INFO(p.name);
        std::vector<u8> out;
        REQUIRE(RP::ApplyToVector(base, p.patch, &out).empty());
        CHECK(out.size() == F::kTargetSize);
        CHECK(Sha256(out) == F::kTargetSha256);
    }
}

TEST_CASE("ROM patch: the wrong game is refused", "[rompatch]") {
    std::vector<u8> base = Base();
    base[12345] ^= 0x40; // one byte the patches copy from
    std::vector<u8> out;
    CHECK(RP::ApplyToVector(base, Bytes(F::kBps), &out) ==
          "The patch is for a different version of the game");
    for (const auto& p : All()) {
        if (!p.checked || RP::Detect(p.patch) != RP::Format::Xdelta) {
            continue;
        }
        INFO(p.name);
        CHECK(!RP::ApplyToVector(base, p.patch, &out).empty()); // a window's checksum fails
        CHECK(out.empty());
    }
    std::vector<u8> shorter = Base();
    shorter.resize(shorter.size() - 1);
    CHECK(!RP::ApplyToVector(shorter, Bytes(F::kBps), &out).empty());
}

TEST_CASE("ROM patch: a cut-off patch fails, at every length", "[rompatch]") {
    const std::vector<u8> base = Base();
    std::vector<u8> whole;
    REQUIRE(RP::ApplyToVector(base, Bytes(F::kXdeltaPlain), &whole).empty());
    for (const auto& p : All()) {
        INFO(p.name);
        for (std::size_t len = 0; len < p.patch.size(); len += (len < 64 ? 1 : 7)) {
            INFO("length " << len);
            std::vector<u8> out;
            const std::string error = RP::ApplyToVector(base, std::span(p.patch).first(len), &out);
            if (error.empty()) {
                // VCDIFF has no end marker: cut exactly between windows, an xdelta3 patch is a
                // shorter patch (xdelta3 -d takes it too). Then it gives the game's first windows
                // and nothing else; Hackdex::Install checks the download's whole size for this.
                CHECK(RP::Detect(p.patch) == RP::Format::Xdelta);
                CHECK(out.size() < whole.size());
                CHECK(std::equal(out.begin(), out.end(), whole.begin()));
            } else {
                CHECK(out.empty());
            }
        }
    }
}

TEST_CASE("ROM patch: a damaged patch fails or still gives the right game", "[rompatch]") {
    const std::vector<u8> base = Base();
    for (const auto& p : All()) {
        if (!p.checked) {
            continue;
        }
        INFO(p.name);
        for (std::size_t at = 0; at < p.patch.size(); at += 37) {
            for (const u8 bit : {u8{0x01}, u8{0x80}}) {
                std::vector<u8> bad = p.patch;
                bad[at] ^= bit;
                std::vector<u8> out;
                const std::string error = RP::ApplyToVector(base, bad, &out);
                INFO("byte " << at << " bit " << int{bit} << ": " << error);
                // Only bytes no checksum covers (xdelta3's file name header) may change and
                // still apply; then the game must be exactly right.
                if (error.empty()) {
                    CHECK(Sha256(out) == F::kTargetSha256);
                } else {
                    CHECK(out.empty());
                }
            }
        }
    }
}

TEST_CASE("ROM patch: the size limit", "[rompatch]") {
    const std::vector<u8> base = Base();
    for (const auto& p : All()) {
        INFO(p.name);
        std::vector<u8> out;
        CHECK(RP::ApplyToVector(base, p.patch, &out, F::kTargetSize - 1) ==
              "The patched game would be too big");
        CHECK(RP::ApplyToVector(base, p.patch, &out, F::kTargetSize).empty());
    }
}

TEST_CASE("ROM patch: into a file, whole or not at all", "[rompatch]") {
    const auto dir = std::filesystem::temp_directory_path() / "azvr-rompatch-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::string dest = (dir / "Hack.nds").string();
    const std::vector<u8> base = Base();

    REQUIRE(RP::ApplyToFile(base, Bytes(F::kXdeltaLzma), dest).empty());
    std::string written;
    REQUIRE(FileUtil::ReadFileToString(false, dest, written) == F::kTargetSize);
    CHECK(Homebrew::Sha256Hex(written) == F::kTargetSha256);
    CHECK(!FileUtil::Exists(dest + ".part"));

    // A failure replaces nothing with a half file and leaves no ".part".
    std::vector<u8> cut = Bytes(F::kBps);
    cut.resize(cut.size() / 2);
    const std::string other = (dir / "Other.gba").string();
    CHECK(!RP::ApplyToFile(base, cut, other).empty());
    CHECK(!FileUtil::Exists(other));
    CHECK(!FileUtil::Exists(other + ".part"));

    // The sink stopping is an error too.
    CHECK(RP::Apply(base, Bytes(F::kXdeltaPlain), [](std::span<const u8>) { return false; }) ==
          "Could not write the patched game");
    std::filesystem::remove_all(dir);
}
