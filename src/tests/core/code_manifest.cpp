// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

// AzaharVR timing: a mod's code.json (core/file_sys/code_manifest.h)

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>
#include <catch2/catch_test_macros.hpp>
#include <fmt/format.h>

#include "core/file_sys/code_manifest.h"
#include "core/file_sys/mod_skip.h"
#include "core/file_sys/ncch_container.h"
#include "core/mods/library.h"

namespace {

namespace CM = FileSys::CodeManifest;
namespace fs = std::filesystem;

const std::string kHashA(64, 'a');
const std::string kHashB(64, 'b');

std::string Read(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// One mod whose code patch is the maintainer's file, `extra` in its entry.
std::string Catalog(const std::string& extra) {
    return R"({"schema":1,"mods":[{"id":"grown","name":"Grown","title_ids":["0004000000033500"],
      "author":"me","licence":"MIT",)" +
           extra +
           R"("source":{"type":"owner_repo_path","path":"games/g/patch/0004000000033500/code.ips"},
      "install":{"rules":[{"from":"code.ips","to":"exefs/code.ips"}]}}]})";
}

} // namespace

TEST_CASE("Code manifest: parsing", "[mods][codemanifest]") {
    const auto m = CM::Parse(R"({"format":1,"bss_size":"0x5C2000","exheader_sha256":[")" +
                             std::string(64, 'A') + R"("],"code_sha256":[")" + kHashB + R"("]})");
    REQUIRE(m.has_value());
    CHECK(m->bss_size == 0x5C2000);
    CHECK(m->exheader_sha256 == std::vector<std::string>{kHashA}); // lower case
    CHECK(m->code_sha256 == std::vector<std::string>{kHashB});

    // and back
    const auto again = CM::Parse(CM::ToJson(*m));
    REQUIRE(again.has_value());
    CHECK(again->bss_size == m->bss_size);
    CHECK(again->exheader_sha256 == m->exheader_sha256);
    CHECK(again->code_sha256 == m->code_sha256);

    // a number, or no size at all
    CHECK(CM::Parse(R"({"format":1,"bss_size":4096,"code_sha256":[")" + kHashA + R"("]})")->bss_size ==
          4096);
    CHECK(CM::Parse(R"({"format":1,"code_sha256":[")" + kHashA + R"("]})")->bss_size == 0);

    const std::string gate = R"("code_sha256":[")" + kHashA + R"("]})";
    for (const std::string& bad :
         {std::string{}, std::string{"[]"}, std::string{"{"}, std::string{R"({"format":1})"},
          std::string{R"({"format":1,"bss_size":4096,"code_sha256":[]})"},
          std::string{R"({"format":1,"code_sha256":["abc"]})"},
          std::string{R"({"format":1,"code_sha256":[5]})"},
          R"({"format":1,"code_sha256":[")" + std::string(64, 'g') + R"("]})",
          "{" + gate, R"({"format":2,)" + gate, R"({"format":"1",)" + gate,
          R"({"format":1,"bss_size":-1,)" + gate, R"({"format":1,"bss_size":"5C2000",)" + gate,
          R"({"format":1,"bss_size":"0x",)" + gate, R"({"format":1,"bss_size":"0xZZ",)" + gate,
          R"({"format":1,"bss_size":"0x10000000",)" + gate}) {
        INFO(bad);
        std::string error;
        CHECK_FALSE(CM::Parse(bad, &error).has_value());
        CHECK_FALSE(error.empty());
    }
}

TEST_CASE("Code manifest: the gates", "[mods][codemanifest]") {
    auto exheader = std::make_unique<ExHeader_Header>();
    std::memset(static_cast<void*>(exheader.get()), 0x5A, sizeof(ExHeader_Header));
    exheader->codeset_info.bss_size = 0x1000;
    const std::string hash = CM::ExheaderHash(*exheader);
    CHECK(hash.size() == 64);

    // The .bss size is no part of it (at 0x3C, as a manifest's author zeroes it), the rest is
    std::vector<u8> bytes(sizeof(ExHeader_Header));
    std::memcpy(bytes.data(), exheader.get(), bytes.size());
    std::memset(bytes.data() + 0x3C, 0, 4);
    CHECK(CM::CodeHash(bytes) == hash);
    exheader->codeset_info.bss_size = 0x5C2000;
    CHECK(CM::ExheaderHash(*exheader) == hash);
    exheader->codeset_info.stack_size ^= 1;
    CHECK(CM::ExheaderHash(*exheader) != hash);

    // SHA-256 of "abc"
    const std::vector<u8> abc{'a', 'b', 'c'};
    const std::string abc_hash = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    CHECK(CM::CodeHash(abc) == abc_hash);
    CHECK(CM::CodeHash({}).empty());

    CM::Manifest m;
    m.exheader_sha256 = {kHashA, hash};
    CHECK(CM::Matches(m, hash, kHashB));
    CHECK_FALSE(CM::Matches(m, kHashB, abc_hash));
    m.code_sha256 = {abc_hash};
    CHECK(CM::Matches(m, kHashB, abc_hash)); // either is enough
    CHECK_FALSE(CM::Matches(m, "", ""));
    CHECK_FALSE(CM::Matches(m, abc_hash, hash)); // each against its own list
}

TEST_CASE("Code manifest: the .bss size", "[mods][codemanifest]") {
    CM::Manifest m;
    CHECK(CM::BssSize(m, 0x1234, 0x00500000) == 0x1234u);
    m.bss_size = 0x1000;
    CHECK(CM::BssSize(m, 0x1234, 0x00500000) == 0x1234u); // never less than the game's
    m.bss_size = 0x5C2000;
    CHECK(CM::BssSize(m, 0x1234, 0x00500000) == 0x5C2000u);
    CHECK(CM::BssSize(m, 0x1234, 0x04000000 - 0x5C2000) == 0x5C2000u);
    CHECK_FALSE(CM::BssSize(m, 0x1234, 0x04000000 - 0x5C1000).has_value()); // past the image
}

TEST_CASE("Code manifest: a mod left out joins the ones before", "[mods][codemanifest]") {
    namespace Skip = FileSys::ModSkip;
    Skip::Set("/x/mods/1/", {"romfs/a"});
    Skip::Add("/x/mods/1", {"code.ips", "code.json"});
    CHECK(Skip::Count() == 3);
    CHECK(Skip::Skipped("/x/mods/1/romfs/a"));
    CHECK(Skip::Skipped("/x/mods/1/code.ips"));
    Skip::Add("/x/mods/2/", {"code.ips"}); // another game's folder: only its own
    CHECK(Skip::Count() == 1);
    CHECK_FALSE(Skip::Skipped("/x/mods/1/code.ips"));
    Skip::Clear();
    CHECK(Skip::Count() == 0);
}

TEST_CASE("Code manifest: in the catalogue and the mod library", "[mods][codemanifest]") {
    constexpr u64 tid = 0x0004000000033500;
    const std::string manifest =
        R"("code_manifest":{"format":1,"bss_size":"0x5C2000","code_sha256":[")" + kHashA + R"("]},)";
    const std::string needs = R"("requires":"code-manifest",)";

    // Without the "requires", an older build would install the patch bare: not an entry
    const auto bare = Mods::ParseCatalog(Catalog(manifest));
    CHECK((!bare.has_value() || bare->mods.empty()));
    const auto broken = Mods::ParseCatalog(Catalog(needs + R"("code_manifest":{"format":1},)"));
    CHECK((!broken.has_value() || broken->mods.empty()));

    const auto parsed = Mods::ParseCatalog(Catalog(needs + manifest));
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->mods.size() == 1);
    REQUIRE(parsed->mods[0].code_manifest.has_value());

    const std::string dir = "/tmp/azf_code_manifest_test/";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    const auto net = [](const std::string&, const std::string&, std::size_t) {
        Mods::HttpReply r;
        r.status = 200;
        r.body = "PATCH-GROWN";
        return r;
    };
    Mods::Library library(dir, *parsed, net);
    REQUIRE(library.Install(tid, "grown").result == Mods::InstallResult::Ok);
    const std::string mods = dir + "mods/0004000000033500/";
    CHECK(Read(mods + "exefs/code.ips") == "PATCH-GROWN");
    const auto written = CM::Parse(Read(mods + "exefs/code.json"));
    REQUIRE(written.has_value());
    CHECK(written->bss_size == 0x5C2000);
    CHECK(written->code_sha256 == std::vector<std::string>{kHashA});
    // it is the mod's own file: listed, and gone with it
    const auto loaded = library.ListLoaded(tid);
    REQUIRE(loaded.size() == 1);
    CHECK(std::count(loaded[0].files.begin(), loaded[0].files.end(), "exefs/code.json") == 1);
    CHECK(library.Remove(tid, "grown").ok);
    CHECK_FALSE(fs::exists(mods + "exefs/code.json"));

    // It belongs to the code patch: two mods can't have one each
    CHECK(Mods::ConflictKey("code.json") == Mods::ConflictKey("exefs/code.ips"));
    CHECK(Mods::IsModPath("code.json"));
    CHECK(Mods::IsModPath("exefs/code.json"));
    fs::remove_all(dir, ec);
}
