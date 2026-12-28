// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Patches for whole DS games (frame_cores/ds_mods.h): the release's answer, installing, on and
// off, updating, and a start of the game with one on. The game and the patch are made here.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/homebrew/net.h"
#include "core/mods/catalog.h"
#include "core/mods/library.h"
#include "frame_cores/alt_core_host.h"
#include "frame_cores/ds_mods.h"
#include "frame_cores/rom_info.h"

using namespace FrameCores;
using namespace FrameCores::DsMods;
namespace fs = std::filesystem;

namespace {

struct Dir {
    fs::path path;
    Dir() {
        std::random_device rd;
        path = fs::temp_directory_path() /
               ("dsmods_test_" + std::to_string(rd()) + "_" + std::to_string(rd()));
        fs::create_directories(path);
    }
    ~Dir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void Write(const fs::path& path, const std::string& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary)
        .write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

/// A DS game that fills the Primary Screen with one colour.
std::string Rom(const char* code, std::uint32_t colour) {
    std::string rom(0x10000, '\0');
    const auto put = [&rom](std::size_t at, std::uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            rom[at + i] = static_cast<char>(value >> (i * 8));
        }
    };
    std::memcpy(rom.data(), "DSMODTEST", 9);
    std::memcpy(rom.data() + 0x0C, code, 4);
    const std::array<std::uint32_t, 8> header{0x8000, 0x02000000, 0x02000000, 0x100,
                                              0x8200, 0x02380000, 0x02380000, 0x100};
    for (std::size_t i = 0; i < header.size(); ++i) {
        put(0x20 + i * 4, header[i]);
    }
    put(0x80, 0x10000);
    put(0x84, 0x4000);
    // DISPCNT = 1 << 16, then the backdrop's colour for ever
    const std::uint32_t arm9[] = {0xE3A00301, 0xE3A01801, 0xE5801000, 0xE59F1008,
                                  0xE3A03405, 0xE1C310B0, 0xEAFFFFFD, colour};
    const std::uint32_t arm7[] = {0xEAFFFFFE};
    for (std::size_t i = 0; i < std::size(arm9); ++i) {
        put(0x8000 + i * 4, arm9[i]);
    }
    put(0x8200, arm7[0]);
    rom[0x15E] = 0x34;
    rom[0x15F] = 0x12;
    return rom;
}

std::uint32_t Crc32(const std::string& data) {
    return Mods::Crc32(reinterpret_cast<const u8*>(data.data()), data.size());
}

/// A BPS patch that holds all of the new file.
std::string Patch(const std::string& from, const std::string& to) {
    std::string out = "BPS1";
    const auto number = [&out](std::uint64_t value) {
        for (;;) {
            const std::uint8_t x = value & 0x7F;
            value >>= 7;
            if (value == 0) {
                out += static_cast<char>(0x80 | x);
                return;
            }
            out += static_cast<char>(x);
            --value;
        }
    };
    const auto word = [&out](std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8) {
            out += static_cast<char>(value >> shift);
        }
    };
    number(from.size());
    number(to.size());
    number(0);
    number((to.size() - 1) << 2 | 1); // TargetRead
    out += to;
    word(Crc32(from));
    word(Crc32(to));
    word(Crc32(out));
    return out;
}

Mods::DsEntry EntryFor(const std::string& rom) {
    Mods::DsEntry e;
    e.id = "test-mod";
    e.name = "Test: Mod";
    e.game_code = rom.substr(0x0C, 4);
    e.header_crc16 = 0x1234;
    e.rom_size = rom.size();
    e.rom_sha256 = Homebrew::Sha256Hex(rom);
    e.source.type = Mods::Source::Type::GithubRelease;
    e.source.repo = "someone/mod";
    e.source.tag = "latest";
    e.source.asset_pattern = "Mod-*.xdelta";
    return e;
}

Release ReleaseOf(const std::string& patch, const std::string& version) {
    return {version, "https://github.com/someone/mod/releases/download/x/Mod-x.xdelta",
            Homebrew::Sha256Hex(patch), patch.size()};
}

Download Gives(const std::string& patch) {
    return [patch](const std::string&, const std::string& dest, std::uint64_t) {
        Write(dest, patch);
        return std::string{};
    };
}

std::string ReleaseJson(const std::string& name, const std::string& url,
                        const std::string& more = {}) {
    return R"({"tag_name":"v2","assets":[{"name":"SHA256SUMS.txt","browser_download_url":"x"},)"
           R"({"name":")" +
           name + R"(","browser_download_url":")" + url + "\"" + more + "}]}";
}

} // namespace

TEST_CASE("DS mods: the list's part for DS games", "[frame_cores][dsmods]") {
    const auto entry = [](const std::string& id, const std::string& code, const std::string& crc,
                          const std::string& source) {
        return R"({"id":")" + id + R"(","name":"N","game_code":")" + code +
               R"(","header_crc16":")" + crc + R"(","size":65536,"sha256":")" +
               std::string(64, 'a') + R"(","source":)" + source + "}";
    };
    const std::string good = R"({"type":"github_release","repo":"a/b","asset_pattern":"*.xdelta"})";
    std::vector<std::string> warnings;
    const auto c = Mods::ParseCatalog(
        R"({"schema":1,"mods":[],"ds_mods":[)" + entry("one", "AAAP", "00FF", good) + "," +
            entry("one", "AAAP", "00FF", good) + "," + entry("../x", "AAAP", "00FF", good) + "," +
            entry("two", "AA/P", "00FF", good) + "," + entry("three", "AAAP", "FF", good) + "," +
            entry("four", "AAAP", "00FF", R"({"type":"https","url":"https://a.b/c.zip"})") + ",7]}",
        nullptr, &warnings);
    REQUIRE(c);
    REQUIRE(c->ds_mods.size() == 1);
    CHECK(c->has_ds_mods);
    CHECK(!Mods::ParseCatalog(R"({"schema":1,"mods":[]})")->has_ds_mods);
    CHECK(Mods::ParseCatalog(R"({"schema":1,"mods":[],"ds_mods":[]})")->has_ds_mods);
    CHECK(warnings.size() == 6);
    CHECK(c->ds_mods[0].header_crc16 == 0xFF);
    CHECK(c->ds_mods[0].source.tag == "latest");
    CHECK(c->ForDsGame("AAAP", 0xFF).size() == 1);
    CHECK(c->ForDsGame("AAAP", 0xFE).empty());
    CHECK(c->ForDsGame("AAAE", 0xFF).empty());

    warnings.clear();
    const auto built_in = Mods::ParseCatalog(Mods::DefaultCatalogJson(), nullptr, &warnings);
    REQUIRE(built_in);
    CHECK(warnings.empty());
    const auto dq = built_in->ForDsGame("YDQP", 0xF9CC);
    REQUIRE(dq.size() == 1);
    CHECK(dq[0].id == "dqix-waters-edition");
    CHECK(ReleaseUrl(dq[0]) == "https://api.github.com/repos/Water130/"
                               "Dragon-Quest-IX-Waters-Edition/releases/latest");
}

TEST_CASE("DS mods: a live list from before them keeps the built-in ones",
          "[frame_cores][dsmods]") {
    std::string part;
    Mods::Library library("/nonexistent/", Mods::DefaultCatalog(),
                          [&](const std::string&, const std::string&, std::size_t) {
                              Mods::HttpReply r;
                              r.status = 200;
                              r.body = R"({"schema":1,"mods":[{"id":"x","name":"X","title_ids":)"
                                       R"(["0004000000033500"],"author":"A","source":{"type":)"
                                       R"("owner_repo_path","path":"x/code.ips"}}])" +
                                       part + "}";
                              return r;
                          });
    REQUIRE(library.RefreshCatalog());
    CHECK(library.GetCatalog().Find("x"));
    CHECK(library.GetCatalog().ForDsGame("YDQP", 0xF9CC).size() == 1);
    part = R"(,"ds_mods":[])"; // one that has the part is all there is
    REQUIRE(library.RefreshCatalog());
    CHECK(library.GetCatalog().ds_mods.empty());
}

TEST_CASE("DS mods: the release's answer", "[frame_cores][dsmods]") {
    const auto entry = EntryFor(Rom("AAAP", 0x1F));
    const std::string base = "https://github.com/someone/mod/releases/download/v2/";
    const std::string sha(64, 'c');
    const auto r = ParseRelease(entry, ReleaseJson("Mod-v2.xdelta", base + "Mod-v2.xdelta",
                                                   R"(,"size":99,"digest":"sha256:)" + sha + "\""));
    REQUIRE(r);
    CHECK(r->version == "v2");
    CHECK(r->url == base + "Mod-v2.xdelta");
    CHECK(r->size == 99);
    CHECK(r->sha256 == sha);
    CHECK(ParseRelease(entry, ReleaseJson("Mod-v2.xdelta", base + "x"))->sha256.empty());
    // Nothing else is taken
    CHECK(!ParseRelease(entry, ReleaseJson("Other.xdelta", base + "x")));
    CHECK(!ParseRelease(entry, ReleaseJson("Mod-v2.xdelta", "https://example.com/x")));
    CHECK(!ParseRelease(
        entry, ReleaseJson("Mod-v2.xdelta", "https://github.com/other/mod/releases/download/x")));
    CHECK(!ParseRelease(entry, ReleaseJson("Mod-v2.xdelta", base + "x", R"(,"size":99999999999)")));
    for (const char* bad : {"", "[]", "7", "{", R"({"tag_name":3,"assets":[]})",
                            R"({"tag_name":"v2"})", R"({"tag_name":"v2","assets":[1,null]})"}) {
        std::string error;
        CHECK(!ParseRelease(entry, bad, &error));
        CHECK(!error.empty());
    }
}

TEST_CASE("DS mods: a cartridge's secure area", "[frame_cores][dsmods]") {
    // Not encrypted, or no BIOS of the right size, or not one with the table: as it was
    std::vector<std::uint8_t> game(0x8000), bios(0x4000);
    game[0x21] = 0x40;
    const auto before = game;
    CHECK(!DecryptSecureArea(game, {}));
    CHECK(!DecryptSecureArea(game, std::vector<std::uint8_t>(0x4001)));
    CHECK(!DecryptSecureArea(game, bios));
    CHECK(game == before);
    std::vector<std::uint8_t> tiny(0x100);
    CHECK(!DecryptSecureArea(tiny, bios));

    // The player's own files, when they are given: a dump and the same game decrypted
    const char* const dump = std::getenv("DSMODS_ENCRYPTED");
    const char* const clean = std::getenv("DSMODS_DECRYPTED");
    const char* const bios7 = std::getenv("DSMODS_BIOS7");
    if (!dump || !clean || !bios7) {
        SKIP("no dump given");
    }
    const auto bytes = [](const char* path) {
        const std::string s = Read(path);
        return std::vector<std::uint8_t>(s.begin(), s.end());
    };
    auto own = bytes(dump);
    REQUIRE(DecryptSecureArea(own, bytes(bios7)));
    CHECK((own == bytes(clean)));
    CHECK(!DecryptSecureArea(own, bytes(bios7)));
}

TEST_CASE("DS mods: install, off and on, update, remove", "[frame_cores][dsmods]") {
    Dir dir;
    const std::string game = Rom("AAAP", 0x1F), one = Rom("AAAP", 0x3E0), two = Rom("AAAP", 0x7C00);
    const std::string patch = Patch(game, one);
    const auto entry = EntryFor(game);
    const std::string rom = (dir.path / "My Game.nds").string();
    const fs::path own = dir.path / "own", folder = own / "mods" / "test-mod";
    Write(rom, game);
    Write(own / "My Game.sav", "progress");
    const std::string g = own.string();
    const fs::path patched = folder / "Test  Mod.nds";

    CHECK(List(g).empty());
    CHECK(!Prepare(g, rom));
    CHECK(!SetOn(g, "test-mod", true));

    SECTION("what is not the game, or not the patch, installs nothing") {
        const std::string other = (dir.path / "Other.nds").string();
        std::string changed = game;
        changed[0x9000] = 1;
        Write(other, changed);
        bool asked = false;
        const Download watch = [&](const std::string&, const std::string&, std::uint64_t) {
            asked = true;
            return std::string("no");
        };
        CHECK(Install(entry, ReleaseOf(patch, "v1"), other, g, {}, watch) == kOtherFile);
        // a retail game's secure area, still encrypted, and no BIOS to decrypt it with
        changed = game;
        changed[0x21] = 0x40;
        changed[0x4000] = 1;
        Write(other, changed);
        CHECK(Install(entry, ReleaseOf(patch, "v1"), other, g, {}, watch) == kEncrypted);
        CHECK(!asked);
        CHECK(Install(entry, ReleaseOf(patch, "v1"), rom, g, {}, watch) == "no");
        CHECK(asked);
        CHECK(!Install(entry, ReleaseOf(patch, "v1"), rom, g, {}, Gives(patch + "x")).empty());
        std::string broken = patch;
        broken[5000] ^= 1;
        CHECK(!Install(entry, ReleaseOf(broken, "v1"), rom, g, {}, Gives(broken)).empty());
        const std::string another = Patch(game, Rom("BBBP", 0));
        CHECK(!Install(entry, ReleaseOf(another, "v1"), rom, g, {}, Gives(another)).empty());
        // Cancel, before and after the patch is applied
        for (const int at : {1, 2}) {
            int asks = 0;
            CHECK(Install(entry, ReleaseOf(patch, "v1"), rom, g, {}, Gives(patch),
                          [&] { return ++asks == at; }) == kCancelled);
        }
        CHECK(List(g).empty());
        CHECK(fs::is_empty(folder));
    }

    SECTION("a whole life") {
        REQUIRE(Install(entry, ReleaseOf(patch, "v1"), rom, g, {}, Gives(patch)).empty());
        CHECK(Read(rom) == game);
        CHECK(Read(patched) == one);
        // The save comes along at the first start: until then the game may still save
        CHECK(!fs::exists(folder / "Test  Mod.sav"));
        Write(own / "My Game.sav", "more progress");
        REQUIRE(List(g).size() == 1);
        CHECK(List(g)[0].on);
        CHECK(List(g)[0].version == "v1");

        // A save that cannot be copied: the game starts as it was
        fs::create_directories(folder / "Test  Mod.sav.part" / "x");
        CHECK(!Prepare(g, rom));
        CHECK(!fs::exists(folder / "Test  Mod.sav"));
        fs::remove_all(folder / "Test  Mod.sav.part");

        auto launch = Prepare(g, rom);
        REQUIRE(launch);
        CHECK(fs::path(launch->rom) == patched);
        CHECK(fs::path(launch->dir) == folder);
        CHECK(Read(folder / "Test  Mod.sav") == "more progress");
        CHECK(!fs::exists(folder / "Test  Mod.sav.part"));
        CHECK(Read(own / "My Game.sav") == "more progress");

        REQUIRE(SetOn(g, "test-mod", false));
        CHECK(!Prepare(g, rom));
        REQUIRE(SetOn(g, "test-mod", true));
        REQUIRE(Prepare(g, rom));

        // The same version again keeps its states; another puts them aside, and keeps the save
        Write(folder / "Test  Mod.sav", "further");
        Write(folder / "x.01.cst", "state");
        Write(folder / "autosave" / "x.cst", "auto");
        REQUIRE(Install(entry, ReleaseOf(patch, "v1"), rom, g, {}, Gives(patch)).empty());
        REQUIRE(Prepare(g, rom));
        CHECK(fs::exists(folder / "x.01.cst"));
        const std::string next = Patch(game, two);
        REQUIRE(Install(entry, ReleaseOf(next, "v2"), rom, g, {}, Gives(next)).empty());
        CHECK(fs::exists(folder / "x.01.cst")); // the old version may still run
        REQUIRE(Prepare(g, rom));
        CHECK(Read(patched) == two);
        CHECK(!fs::exists(folder / "x.01.cst"));
        CHECK(Read(folder / "states v1" / "x.01.cst") == "state");
        CHECK(Read(folder / "states v1" / "autosave" / "x.cst") == "auto");
        CHECK(Read(folder / "Test  Mod.sav") == "further");

        // A failed update leaves the installed one
        CHECK(!Install(entry, ReleaseOf(patch, "v3"), rom, g, {}, Gives("no patch")).empty());
        CHECK(Read(patched) == two);
        CHECK(List(g).at(0).version == "v2");

        REQUIRE(Remove(g, "test-mod"));
        CHECK(List(g).empty());
        CHECK(!Prepare(g, rom));
        CHECK(!fs::exists(patched));
        CHECK(Read(folder / "Test  Mod.sav") == "further");
        REQUIRE(Install(entry, ReleaseOf(patch, "v1"), rom, g, {}, Gives(patch)).empty());
        CHECK(Read(folder / "Test  Mod.sav") == "further");
    }

    SECTION("a changed folder starts nothing") {
        REQUIRE(Install(entry, ReleaseOf(patch, "v1"), rom, g, {}, Gives(patch)).empty());
        Write(patched, "short");
        CHECK(!Prepare(g, rom));
        Write(folder / "mod.json",
              R"({"name":"x","version":"v1","file":"../../../a","size":5,"on":true})");
        CHECK(!Prepare(g, rom));
        Write(folder / "mod.json", "{");
        CHECK(!Prepare(g, rom));
        CHECK(List(g).empty());
    }
}

TEST_CASE("DS mods: the game starts patched, with its own folder", "[frame_cores][dsmods]") {
    Dir dir;
    const std::string game = Rom("AAAP", 0x1F), mod = Rom("AAAP", 0x3E0);
    const std::string rom = (dir.path / "My Game.nds").string();
    Write(rom, game);
    const std::string data = (dir.path / "data").string();
    const auto info = ProbeRom(rom);
    REQUIRE(info);
    const std::string own = GameFolder(data, *info);

    AltCoreHost host;
    const auto boot = [&] {
        REQUIRE(host.Boot(rom, data, /*headless_for_test=*/true, CoreBootOptions{}));
        REQUIRE(host.StepFrames(20));
        return host.LastFrame().primary.pixels[1000] & 0xFFFFFF;
    };
    const auto plain = boot();
    CHECK(plain != 0);
    CHECK(host.RunningDsMod().empty());
    CHECK(!host.GetCapabilities().has_mods);
    REQUIRE(host.AddCheat("Mine", "02310000 00000001"));

    const std::string patch = Patch(game, mod);
    REQUIRE(Install(EntryFor(game), ReleaseOf(patch, "v1"), rom, own, {}, Gives(patch)).empty());
    CHECK(boot() != plain);
    CHECK(host.RunningDsMod() == "test-mod");
    CHECK(host.GetCapabilities().has_mods);
    CHECK(host.RomPath() == rom); // still the player's game to everything else
    CHECK(host.GetRomInfo().title_id == info->title_id);
    CHECK(host.ListCheats().empty()); // codes for the game as it was

    REQUIRE(SetOn(own, "test-mod", false));
    CHECK(boot() == plain);
    CHECK(host.RunningDsMod().empty());
    CHECK(host.GetCapabilities().has_mods); // to turn it on again
    CHECK(host.ListCheats().size() == 1);
}

// By hand: DSMODS_GAME is the player's own European Dragon Quest IX (DSMODS_BIOS7 when its secure
// area is encrypted). Asks GitHub for the newest Water's Edition, installs it and starts it.
TEST_CASE("DS mods: the real one, from GitHub", "[.][dsmods-real]") {
    const char* const file = std::getenv("DSMODS_GAME");
    const char* const bios7 = std::getenv("DSMODS_BIOS7");
    if (!file) {
        SKIP("no game given");
    }
    Dir dir;
    const std::string rom = file, data = (dir.path / "data").string();
    const auto info = ProbeRom(rom);
    REQUIRE(info);
    const auto entries = Mods::DefaultCatalog().ForDsGame(info->game_code, info->header_crc16);
    REQUIRE(entries.size() == 1);
    const auto reply = Homebrew::GetText(ReleaseUrl(entries[0]), 4 * 1024 * 1024);
    REQUIRE(reply.status == 200);
    const auto release = ParseRelease(entries[0], reply.body);
    REQUIRE(release);
    INFO(release->version << " " << release->url);
    CHECK(release->sha256.size() == 64);
    const std::string own = GameFolder(data, *info);
    REQUIRE(Install(entries[0], *release, rom, own, bios7 ? bios7 : "",
                    [](const std::string& url, const std::string& dest, std::uint64_t max_bytes) {
                        return Homebrew::Download(
                            url, dest, [](u64, u64) { return true; }, max_bytes);
                    }) == "");
    AltCoreHost host;
    REQUIRE(host.Boot(rom, data, /*headless_for_test=*/true, CoreBootOptions{}));
    CHECK(host.RunningDsMod() == entries[0].id);
    REQUIRE(host.StepFrames(1200));
    const auto& screen = host.LastFrame().primary;
    bool drawn = false;
    for (std::uint32_t y = 0; y < screen.height && !drawn; ++y) {
        const auto* const line = screen.pixels + y * screen.width;
        drawn = std::adjacent_find(line, line + screen.width, std::not_equal_to<>()) !=
                line + screen.width;
    }
    CHECK(drawn);
    WARN(release->version << " installed and started");
}
