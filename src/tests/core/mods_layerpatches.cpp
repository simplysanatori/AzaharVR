// Copyright Azahar for Frame contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharVR layerpatches: BPS and PACA on hand-made bytes (damaged and hostile ones too), a package
// built against a made-up game, that game read from its container, and the mod library's install
// and reinstall of such a package. The hidden test at the end checks a real package against files
// made elsewhere.

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <catch2/catch_test_macros.hpp>
#include <fmt/format.h>
#include "common/zstd_compression.h"
#include "core/ctgp7/cia_build.h"
#include "core/file_sys/patch.h"
#include "core/loader/loader.h"
#include "core/mods/layerpatches.h"
#include "core/mods/library.h"

namespace fs = std::filesystem;
using namespace Mods;
namespace LP = Mods::LayerPatches;
using Bytes = std::vector<u8>;

namespace {

constexpr u64 kTid = 0x0004000000ABCD00ULL;
constexpr const char* kTidText = "0004000000ABCD00";

std::string TempDir(const char* name) {
    const std::string dir = std::string("/tmp/azf_layerpatches_test_") + name + "/";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    return dir;
}

std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void Write(const fs::path& path, const std::string& data) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << data;
}

/// Every file under `dir` with its content.
std::map<std::string, std::string> Tree(const std::string& dir) {
    std::map<std::string, std::string> out;
    std::error_code ec;
    if (fs::exists(dir, ec)) {
        for (const auto& e : fs::recursive_directory_iterator(dir)) {
            if (e.is_regular_file()) {
                out[e.path().lexically_relative(dir).generic_string()] = Read(e.path());
            }
        }
    }
    return out;
}

Bytes B(std::string_view s) {
    return {s.begin(), s.end()};
}
std::string S(const Bytes& b) {
    return {b.begin(), b.end()};
}

void Le(std::string& s, u64 v, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        s += static_cast<char>((v >> (8 * i)) & 0xFF);
    }
}

/// A zip of stored (uncompressed) members.
std::string MakeZip(const std::vector<ArchiveFile>& files) {
    std::string out, cd;
    for (const auto& [name, data] : files) {
        const u32 crc = Crc32(data);
        const auto offset = out.size();
        Le(out, 0x04034b50, 4), Le(out, 20, 2), Le(out, 0, 8), Le(out, crc, 4);
        Le(out, data.size(), 4), Le(out, data.size(), 4), Le(out, name.size(), 2), Le(out, 0, 2);
        out += name + data;
        Le(cd, 0x02014b50, 4), Le(cd, 20, 2), Le(cd, 20, 2), Le(cd, 0, 8), Le(cd, crc, 4);
        Le(cd, data.size(), 4), Le(cd, data.size(), 4), Le(cd, name.size(), 2), Le(cd, 0, 12);
        Le(cd, offset, 4);
        cd += name;
    }
    const auto cd_offset = out.size();
    out += cd;
    Le(out, 0x06054b50, 4), Le(out, 0, 4), Le(out, files.size(), 2), Le(out, files.size(), 2);
    Le(out, cd.size(), 4), Le(out, cd_offset, 4), Le(out, 0, 2);
    return out;
}

// ---- BPS

std::string Number(u64 v) {
    std::string out;
    while (true) {
        const u8 x = v & 0x7F;
        v >>= 7;
        if (v == 0) {
            out += static_cast<char>(x | 0x80);
            return out;
        }
        out += static_cast<char>(x);
        v--;
    }
}
std::string Command(int kind, u64 length) {
    return Number((length - 1) << 2 | static_cast<u64>(kind));
}
std::string Offset(s64 v) {
    return Number(static_cast<u64>(v < 0 ? -v : v) << 1 | (v < 0 ? 1 : 0));
}
std::string BpsOf(u64 source_size, u32 source_crc, u64 target_size, u32 target_crc,
                  const std::string& commands, const std::string& metadata = "") {
    std::string p = "BPS1" + Number(source_size) + Number(target_size) + Number(metadata.size()) +
                    metadata + commands;
    Le(p, source_crc, 4), Le(p, target_crc, 4);
    Le(p, Crc32(p), 4);
    return p;
}
/// The simplest patch: what stays at the front from the source, the rest from the patch.
std::string MakeBps(const std::string& source, const std::string& target,
                    const std::string& metadata = "") {
    std::size_t same = 0;
    while (same < source.size() && same < target.size() && source[same] == target[same]) {
        same++;
    }
    std::string commands;
    if (same > 0) {
        commands += Command(0, same);
    }
    if (same < target.size()) {
        commands += Command(1, target.size() - same) + target.substr(same);
    }
    return BpsOf(source.size(), Crc32(source), target.size(), Crc32(target), commands, metadata);
}

LP::BpsResult Apply(const std::string& patch, const std::string& source,
                    std::string* out = nullptr) {
    const auto info = LP::ReadBps(patch);
    if (!info) {
        return LP::BpsResult::BadPatch;
    }
    Bytes made;
    const Bytes from = B(source);
    const auto r = LP::ApplyBps(patch, *info, from, made);
    if (out != nullptr) {
        *out = S(made);
    }
    return r;
}

// ---- PACA

std::string Pack(const std::string& content) { // the unpacked form
    std::string out = "PACK";
    Le(out, content.size() + 8, 4);
    return out + content;
}
std::string Packed(const std::string& unpacked, u64 tokens) {
    Bytes out;
    REQUIRE(LP::PackPaca(B(unpacked), tokens, out));
    return S(out);
}
/// Text that compresses, never the same for two seeds.
std::string Text(unsigned seed, std::size_t size) {
    static const char* words[] = {"slime ", "metal ", "yggdrasil ", "sword ",
                                  "of ",    "light ", "aaaaaaaa"};
    std::mt19937 rng(seed);
    std::string out;
    while (out.size() < size) {
        out += words[rng() % 7];
        if (rng() % 5 == 0) {
            out += static_cast<char>(rng());
        }
    }
    out.resize(size);
    return out;
}

// ---- A made-up game

struct Files {
    std::string code = Text(1, 5000);
    std::map<std::string, std::string> romfs{
        {"a.bin", "the first file"},
        {"dir/b.txt", Text(2, 9000)},
        {"dir/deep/c.pack", Packed(Pack(Text(3, 20000)), 900)}};
};

LP::Game GameOf(const Files& f) {
    LP::Game g;
    g.title_id = kTid;
    g.code = B(f.code);
    g.read = [files = f.romfs](const std::string& path, Bytes& out) {
        const auto it = files.find(path);
        if (it == files.end()) {
            return false;
        }
        out = B(it->second);
        return true;
    };
    return g;
}

std::string PackageJson(const std::string& extra = "", const char* title = "0004000000abcd00") {
    return fmt::format(
        R"({{"format":1,"title_id":"{}","name":"Test Words","id":"test-en","version":"1.0",)"
        R"("author":"T","description":"x","update_version":"none"{}}})",
        title, extra);
}

std::string PacaMetadata(u64 tokens, const std::string& finished) {
    return fmt::format(R"({{"src":"paca","dst":{{"paca":{}}},"size":{},"crc":{}}})", tokens,
                       finished.size(), Crc32(finished));
}

/// A package for that game: a new code.bin, one plain file, one PACA. `mark` makes another release.
struct Release {
    std::vector<ArchiveFile> package;
    std::map<std::string, std::string> made; // what must come out
};
Release MakeRelease(const Files& game, const std::string& mark) {
    Release r;
    Bytes unpacked;
    REQUIRE(LP::UnpackPaca(B(game.romfs.at("dir/deep/c.pack")), unpacked));
    const std::string old_c = S(unpacked), new_c = Pack(Text(3, 12000) + mark + Text(4, 7000));
    const std::string finished = Packed(new_c, 1000);
    const std::string new_b = game.romfs.at("dir/b.txt").substr(0, 4000) + mark;
    const std::string code = MakeBps(game.code, mark + game.code.substr(mark.size()));
    r.package = {
        {"README.md", "words"},
        {"patch.json", PackageJson()},
        {"banner.bin.bps", "not looked at"},
        {"code.bps", code},
        {"romfs/dir/b.txt.bps", MakeBps(game.romfs.at("dir/b.txt"), new_b)},
        {"romfs/dir/deep/c.pack.bps", MakeBps(old_c, new_c, PacaMetadata(1000, finished))}};
    r.made = {{"code.bps", code}, {"romfs/dir/b.txt", new_b}, {"romfs/dir/deep/c.pack", finished}};
    return r;
}

std::map<std::string, std::string> Made(const LP::Built& b) {
    std::map<std::string, std::string> out;
    for (const auto& f : b.files) {
        out[f.path] = f.data;
    }
    return out;
}

LP::Built BuildIt(const std::vector<ArchiveFile>& package, const Files& game = {}) {
    return LP::Build(package, GameOf(game), {}, nullptr);
}

// ---- The same game as a file

void Align(std::string& s, std::size_t to) {
    s.resize((s.size() + to - 1) / to * to, '\0');
}
void Set32(std::string& s, std::size_t at, u32 v) {
    std::memcpy(s.data() + at, &v, 4);
}

std::string MakeRomFS(const std::map<std::string, std::string>& files) {
    constexpr u32 kNone = 0xFFFFFFFF;
    struct Entry {
        std::string name;
        u32 at;
    };
    std::string dirs, table, data;
    const auto name16 = [](std::string& out, const std::string& name) {
        Le(out, name.size() * 2, 4);
        for (const char c : name) {
            Le(out, static_cast<u8>(c), 2);
        }
        Align(out, 4);
    };
    std::map<std::string, std::vector<std::string>> children{{"", {}}}; // folder -> folders in it
    std::map<std::string, u32> dir_at, last_child, last_file;
    for (const auto& [path, content] : files) {
        for (std::size_t i = path.find('/'); i != std::string::npos; i = path.find('/', i + 1)) {
            children[path.substr(0, i)];
        }
    }
    for (const auto& [path, unused] : children) { // a folder sorts before what is in it
        const auto slash = path.rfind('/');
        const std::string parent = slash == std::string::npos ? "" : path.substr(0, slash);
        const u32 at = static_cast<u32>(dirs.size());
        dir_at[path] = at;
        Le(dirs, dir_at[parent], 4), Le(dirs, kNone, 4), Le(dirs, kNone, 4), Le(dirs, kNone, 4),
            Le(dirs, kNone, 4);
        name16(dirs, slash == std::string::npos ? path : path.substr(slash + 1));
        if (!path.empty()) {
            Set32(dirs, last_child.count(parent) ? last_child[parent] + 4 : dir_at[parent] + 8, at);
            last_child[parent] = at;
        }
    }
    for (const auto& [path, content] : files) {
        const auto slash = path.rfind('/');
        const std::string parent = slash == std::string::npos ? "" : path.substr(0, slash);
        const u32 at = static_cast<u32>(table.size());
        Align(data, 16);
        Le(table, dir_at[parent], 4), Le(table, kNone, 4), Le(table, data.size(), 8),
            Le(table, content.size(), 8);
        Le(table, kNone, 4);
        name16(table, slash == std::string::npos ? path : path.substr(slash + 1));
        data += content;
        if (last_file.count(parent)) {
            Set32(table, last_file[parent] + 4, at);
        } else {
            Set32(dirs, dir_at[parent] + 0xC, at);
        }
        last_file[parent] = at;
    }
    std::string out;
    const u64 dirs_at = 0x28, table_at = dirs_at + dirs.size(),
              data_at = (table_at + table.size() + 15) / 16 * 16;
    Le(out, 0x28, 4), Le(out, 0x28, 8), Le(out, dirs_at, 4), Le(out, dirs.size(), 4),
        Le(out, table_at, 8);
    Le(out, table_at, 4), Le(out, table.size(), 4), Le(out, data_at, 4);
    out += dirs + table;
    Align(out, 16);
    return out + data;
}

/// The game's NCCH (a .cxi or .app file), its code packed as most games' is.
std::string MakeNcch(const Files& game, u64 title_id = kTid, bool encrypted = false) {
    const std::string code = Packed(Pack(game.code), 700).substr(8);
    std::string exefs(0x200, '\0');
    exefs.replace(0, 5, ".code");
    Set32(exefs, 12, static_cast<u32>(code.size()));
    exefs += code;
    Align(exefs, 0x200);
    std::string romfs = std::string(0x1000, '\0') + MakeRomFS(game.romfs);
    Align(romfs, 0x200);
    std::string n(0x200 + 0x800, '\0');
    n.replace(0x100, 4, "NCCH");
    std::memcpy(n.data() + 0x118, &title_id, 8);
    Set32(n, 0x180, 0x400);
    n[0x188 + 7] = encrypted ? 0 : 4;
    n[0x200 + 13] = 1; // the code is compressed
    Set32(n, 0x1A0, static_cast<u32>(n.size() / 0x200));
    Set32(n, 0x1A4, static_cast<u32>(exefs.size() / 0x200));
    Set32(n, 0x1B0, static_cast<u32>((n.size() + exefs.size()) / 0x200));
    Set32(n, 0x1B4, static_cast<u32>(romfs.size() / 0x200));
    n += exefs + romfs;
    n += std::string(0x200, '\0'); // longer than its content: no early prototype
    Set32(n, 0x104, static_cast<u32>(n.size() / 0x200));
    return n;
}

/// A cartridge image with it.
std::string MakeNcsd(const std::string& ncch) {
    std::string img(0x4000, '\0');
    img.replace(0x100, 4, "NCSD");
    Set32(img, 0x120, 0x4000 / 0x200);
    Set32(img, 0x124, static_cast<u32>(ncch.size() / 0x200));
    return img + ncch;
}

bool SameGame(const LP::Game& g, const Files& f) {
    if (g.title_id != kTid || S(g.code) != f.code) {
        return false;
    }
    for (const auto& [path, content] : f.romfs) {
        Bytes got;
        if (!g.read(path, got) || S(got) != content) {
            return false;
        }
    }
    Bytes none;
    return !g.read("dir", none) && !g.read("no.bin", none);
}

// ---- The library

const char* kCatalog = R"({"schema":1,"mods":[
 {"id":"words","name":"Test Words","title_ids":["0004000000ABCD00"],"author":"T","requires":"layerpatches",
  "source":{"type":"github_release","repo":"t/words","tag":"latest","asset_pattern":"words-*.zip"},
  "install":{"rules":[{"from":"code.bps","to":"code.bps"},{"from":"romfs/","to":"romfs/"}]}},
 {"id":"other","name":"Other","title_ids":["0004000000ABCD00"],"author":"B",
  "source":{"type":"github_repo_path","repo":"o/r","ref":"main","path":"b.txt"},
  "install":{"rules":[{"from":"b.txt","to":"romfs/dir/b.txt"}]}},
 {"id":"extra","name":"Extra","title_ids":["0004000000ABCD00"],"author":"B",
  "source":{"type":"github_repo_path","repo":"o/r","ref":"main","path":"a.bin"},
  "install":{"rules":[{"from":"a.bin","to":"romfs/a.bin"}]}}
]})";

/// The library, its network (one release, or none) and the game's file.
struct Fixture {
    std::string dir;
    Files game;
    std::string tag = "v1", zip;
    std::function<void()> on_zip;
    Library library;

    explicit Fixture(const char* name)
        : dir(TempDir(name)), zip(MakeZip(MakeRelease(game, "one").package)),
          library(
              dir, *ParseCatalog(kCatalog),
              [this](const std::string&, const std::string& path, std::size_t) {
                  HttpReply r;
                  r.status = 200;
                  if (path == "/repos/t/words/releases/latest" && !tag.empty()) {
                      r.body = fmt::format(
                          R"({{"tag_name":"{}","assets":[{{"name":"words-x.zip","browser_download_url":)"
                          R"("https://github.com/t/words/releases/download/x/words-x.zip"}}]}})",
                          tag);
                  } else if (path.ends_with("/words-x.zip")) {
                      r.body = zip;
                      if (on_zip) {
                          on_zip();
                      }
                  } else if (path.ends_with("/b.txt") || path.ends_with("/a.bin")) {
                      r.body = "OTHER";
                  } else {
                      r.status = 404;
                  }
                  return r;
              }) {
        Write(dir + "game.cxi", MakeNcch(game));
        library.SetGameSource(
            [this](u64 title_id) { return title_id == kTid ? dir + "game.cxi" : std::string{}; });
    }
    std::string Mods() const {
        return library.ModsDir(kTid);
    }
    std::map<std::string, std::string> Offer(const std::string& new_tag, const std::string& mark) {
        const auto r = MakeRelease(game, mark);
        tag = new_tag;
        zip = MakeZip(r.package);
        return r.made;
    }
    ModInfo Info(const std::string& id = "words") {
        for (const auto& m : library.ListLoaded(kTid)) {
            if (m.id == id) {
                return m;
            }
        }
        return {};
    }
    /// The folders of the title in the library
    std::vector<std::string> Kept() const {
        std::vector<std::string> out;
        for (const auto& e : fs::directory_iterator(library.LibraryDir(kTid))) {
            out.push_back(e.path().filename().string());
        }
        std::sort(out.begin(), out.end());
        return out;
    }
};
using V = std::vector<std::string>;

} // namespace

// ---------------------------------------------------------------------------------------------

TEST_CASE("LayerPatches: BPS, every command", "[layerpatches]") {
    const std::string source = "0123456789abcdef";
    // same place, patch, source elsewhere (forwards, back), a run from the target
    const std::string target = "0123XYcdef4567"
                               "4567XYXYXYXY";
    const std::string commands = Command(0, 4) + Command(1, 2) + "XY" + Command(2, 4) + Offset(12) +
                                 Command(2, 4) + Offset(-12) + Command(3, 4) + Offset(10) +
                                 Command(1, 2) + "XY" + Command(3, 6) + Offset(4);
    const std::string patch = BpsOf(16, Crc32(source), target.size(), Crc32(target), commands);
    std::string out;
    REQUIRE(Apply(patch, source, &out) == LP::BpsResult::Ok);
    CHECK(out == target);

    // Azahar's own reads it the same way (it applies code.bps when the game starts)
    Bytes buffer = B(source);
    REQUIRE(FileSys::Patch::ApplyBpsPatch(B(patch), buffer) == Loader::ResultStatus::Success);
    CHECK(S(buffer) == target);

    // numbers of more than one byte, and the metadata
    const std::string big = Text(7, 40000), other = big.substr(0, 30000) + "end";
    const std::string with = MakeBps(big, other, "{\"a\":1}");
    REQUIRE(LP::ReadBps(with));
    CHECK(LP::ReadBps(with)->metadata == "{\"a\":1}");
    REQUIRE(Apply(with, big, &out) == LP::BpsResult::Ok);
    CHECK(out == other);
    // an empty file
    CHECK(Apply(MakeBps("", ""), "") == LP::BpsResult::Ok);
}

TEST_CASE("LayerPatches: BPS, damaged and hostile", "[layerpatches]") {
    const std::string source = "0123456789abcdef", target = "01234567xyz";
    const std::string good = MakeBps(source, target);
    REQUIRE(Apply(good, source) == LP::BpsResult::Ok);
    // cut anywhere, one byte changed anywhere
    for (std::size_t i = 0; i < good.size(); i++) {
        CHECK_FALSE(LP::ReadBps(good.substr(0, i)));
        std::string bad = good;
        bad[i] ^= 0x10;
        CHECK_FALSE(LP::ReadBps(bad));
    }
    // another source: its bytes, its size
    CHECK(Apply(good, "0123456789abcdeF") == LP::BpsResult::WrongSource);
    CHECK(Apply(good, source + "g") == LP::BpsResult::WrongSource);
    CHECK(Apply(good, "") == LP::BpsResult::WrongSource);

    // right checksums around commands that reach outside
    const u32 crc = Crc32(source);
    const auto refused = [&](u64 target_size, const std::string& commands) {
        const std::string patch = BpsOf(16, crc, target_size, 0, commands);
        const auto info = LP::ReadBps(patch);
        Bytes out;
        const Bytes from = B(source);
        return !info || LP::ApplyBps(patch, *info, from, out) == LP::BpsResult::BadPatch;
    };
    const u64 huge = (1ull << 39) - 1;
    CHECK(refused(8, Command(0, 9)));              // more than the target
    CHECK(refused(32, Command(0, 17)));            // past the source
    CHECK(refused(32, Command(1, 20) + "short"));  // past the patch
    CHECK(refused(8, Command(2, 8) + Offset(9)));  // past the source
    CHECK(refused(8, Command(2, 8) + Offset(-1))); // before it
    CHECK(refused(8, Command(2, 8) + Offset(huge)));
    CHECK(refused(8, Command(3, 8) + Offset(0))); // nothing made yet
    CHECK(refused(8, Command(1, 1) + "x" + Command(3, 7) + Offset(1)));
    CHECK(refused(8, Command(1, 1) + "x" + Command(3, 7) + Offset(-1)));
    CHECK(refused(8, Command(0, huge)));
    CHECK(refused(8, Command(0, 4)));           // too short a file
    CHECK(refused(8, Command(0, 8)));           // another CRC than it says
    CHECK(refused(8, Command(2, 8)));           // no offset
    CHECK(refused(8, std::string(12, '\x7F'))); // a number without an end
    CHECK(refused(8, std::string("\x01", 1)));
    CHECK(refused(1ull << 40, Command(1, 1) + "x")); // sizes no game's file has
    CHECK(refused(200ull << 20, Command(1, 1) + "x" + Command(3, (200ull << 20) - 1) + Offset(0)));
    // metadata longer than the patch
    std::string p = "BPS1" + Number(1) + Number(1) + Number(5000) + "{}";
    Le(p, 0, 8), Le(p, Crc32(p), 4);
    CHECK_FALSE(LP::ReadBps(p));
}

TEST_CASE("LayerPatches: PACA there and back", "[layerpatches]") {
    int made = 0;
    for (const std::size_t size : {40u, 1000u, 60000u}) {
        const std::string unpacked = Pack(std::string(30, 'z') + Text(5, size));
        for (const u64 tokens : {20ull, 100ull, 101ull, 5000ull, 1000000ull}) {
            Bytes packed, back;
            if (!LP::PackPaca(B(unpacked), tokens, packed)) {
                continue; // nothing saved, or the game couldn't unpack it in place
            }
            made++;
            CHECK(packed.size() <= unpacked.size());
            CHECK(S(packed).substr(0, 4) == "PACA");
            REQUIRE(LP::UnpackPaca(packed, back));
            CHECK(S(back) == unpacked);
        }
    }
    CHECK(made >= 6);
    // a last part that doesn't compress gives saving back: refused as a whole, fine without it
    std::string noise;
    std::mt19937 rng(11);
    while (noise.size() < 600) {
        noise += static_cast<char>(rng());
    }
    Bytes none;
    CHECK_FALSE(LP::PackPaca(B(Pack(noise + std::string(900, 'z'))), 1000000, none));
    CHECK(Packed(Pack(noise + std::string(900, 'z')), 52).size() < 800);
    // by hand: seven times "abc" back to front is the bytes c, b, a, then 18 bytes from 3 back
    std::string want = "PACA";
    Le(want, 8 + 12 + 21, 4);
    want += std::string(12, '-') + std::string("\x00\xF0"
                                               "abc"
                                               "\x10",
                                               6);
    Le(want, 8 << 24 | (6 + 8), 4), Le(want, 21 - (6 + 8), 4);
    CHECK(Packed(Pack(std::string(12, '-') + "abcabcabcabcabcabcabc"), 4) == want);
    CHECK_FALSE(LP::PackPaca(B(Pack("abc")), 3, none));
    CHECK_FALSE(LP::PackPaca(B("PACA" + Pack("abc").substr(4)), 3, none));
    CHECK_FALSE(LP::PackPaca(B(Pack("abc") + "d"), 3, none));
    CHECK_FALSE(LP::PackPaca({}, 3, none));
}

TEST_CASE("LayerPatches: PACA, damaged and hostile", "[layerpatches]") {
    const std::string unpacked = Pack(Text(6, 3000));
    const std::string good = Packed(unpacked, 300);
    Bytes out;
    for (std::size_t i = 0; i < good.size(); i += 7) {
        CHECK_FALSE(LP::UnpackPaca(B(good.substr(0, i)), out));
    }
    std::mt19937 rng(1);
    for (int i = 0; i < 3000; i++) { // anything may come out, never a crash
        std::string bad = good;
        for (int n = 0; n < 3; n++) {
            bad[8 + rng() % (bad.size() - 8)] = static_cast<char>(rng());
        }
        LP::UnpackPaca(B(bad), out);
    }
    const auto with_footer = [&](u32 lengths, u32 grown) {
        std::string bad = good.substr(0, good.size() - 8);
        Le(bad, lengths, 4), Le(bad, grown, 4);
        return LP::UnpackPaca(B(bad), out);
    };
    CHECK_FALSE(with_footer(0x08FFFFFF, 100));
    CHECK_FALSE(with_footer(0x08000100, 0xFFFFFFFF));
    CHECK_FALSE(with_footer(0x00000100, 100));
    CHECK_FALSE(with_footer(0xFF000010, 100));
    CHECK_FALSE(with_footer(0x08000004, 100));
}

TEST_CASE("LayerPatches: a package becomes the finished files", "[layerpatches]") {
    const Files game;
    const auto release = MakeRelease(game, "new words");
    u64 last = 0, all = 0;
    std::atomic_bool cancel{false};
    const auto built = LP::Build(
        release.package, GameOf(game),
        [&](u64 done, u64 total) {
            CHECK(done >= last);
            last = done;
            all = total;
        },
        &cancel);
    REQUIRE(built.error.empty());
    CHECK(Made(built) == release.made);
    CHECK(built.id == "test-en");
    CHECK(built.version == "1.0");
    CHECK(built.name == "Test Words");
    CHECK(all > 0);
    CHECK(last == all);

    // each part of the metadata on its own
    Bytes u;
    REQUIRE(LP::UnpackPaca(B(game.romfs.at("dir/deep/c.pack")), u));
    const std::string c = S(u), d = Pack(Text(8, 6000));
    const auto one = [&](const std::string& file, const std::string& patch) {
        return BuildIt({{"patch.json", PackageJson()}, {"romfs/" + file + ".bps", patch}});
    };
    CHECK(Made(one("dir/deep/c.pack", MakeBps(c, d, R"({"src":"paca"})")))
              .at("romfs/dir/deep/c.pack") == d);
    CHECK(Made(one("a.bin", MakeBps("the first file", d, R"({"dst":{"paca":400}})")))
              .at("romfs/a.bin") == Packed(d, 400));
    CHECK(Made(one("a.bin", MakeBps("the first file", "x", "{}"))).at("romfs/a.bin") == "x");
}

TEST_CASE("LayerPatches: the wrong game is said and nothing is made", "[layerpatches]") {
    const Files game;
    const auto release = MakeRelease(game, "new words");
    const auto refused = [&](const LP::Built& b) {
        return b.error == LP::kWrongGame && b.files.empty();
    };
    Files other = game;
    other.code[100] ^= 1; // another build's code
    CHECK(refused(BuildIt(release.package, other)));
    other = game;
    other.romfs["dir/b.txt"] += "!"; // another file, no file, one that is no PACA
    CHECK(refused(BuildIt(release.package, other)));
    other.romfs.erase("dir/b.txt");
    CHECK(refused(BuildIt(release.package, other)));
    other = game;
    other.romfs["dir/deep/c.pack"] = "PACA?";
    CHECK(refused(BuildIt(release.package, other)));
    auto g = GameOf(game);
    g.title_id += 0x100;
    CHECK(refused(LP::Build(release.package, g, {}, nullptr)));
}

TEST_CASE("LayerPatches: bad packages are refused", "[layerpatches]") {
    const Files game;
    const std::string a = "the first file";
    const auto why = [&](const std::string& json, const std::string& path,
                         const std::string& patch) {
        const auto b = BuildIt({{"patch.json", json}, {path, patch}});
        CHECK(b.files.empty());
        return b.error;
    };
    const auto metadata = [&](const std::string& m) {
        return why(PackageJson(), "romfs/a.bin.bps", MakeBps(a, Pack(Text(1, 900)), m));
    };
    // metadata this build doesn't know would make a wrong file
    CHECK(metadata(R"({"src":"lz11"})") == LP::kNewerPackage);
    CHECK(metadata(R"({"dst":"paca"})") == LP::kNewerPackage);
    CHECK(metadata(R"({"dst":{"paca":100,"level":2}})") == LP::kNewerPackage);
    CHECK(metadata(R"({"dst":{"paca":-1}})") == LP::kNewerPackage);
    CHECK(metadata(R"({"size":908,"align":16})") == LP::kNewerPackage);
    CHECK(metadata(R"({"crc":4294967296})") == LP::kNewerPackage);
    CHECK(metadata("[]") == LP::kBadPackage);
    CHECK(metadata("{\"src\":") == LP::kBadPackage);
    CHECK(metadata(std::string(100000, '[')) == LP::kBadPackage);
    // the finished file isn't the one it names; one that can't be packed
    CHECK(metadata(R"({"size":907})") == LP::kBadPackage);
    CHECK(metadata(R"({"crc":1})") == LP::kBadPackage);
    CHECK(metadata(R"({"dst":{"paca":0}})") == LP::kBadPackage);
    CHECK(why(PackageJson(), "romfs/a.bin.bps", MakeBps(a, "no pack", R"({"dst":{"paca":5}})")) ==
          LP::kBadPackage);
    // patch.json
    const std::string good = MakeBps(a, "b");
    CHECK(BuildIt({{"patch.json", PackageJson()}, {"romfs/a.bin.bps", good}}).error.empty());
    CHECK(why("{", "romfs/a.bin.bps", good) == LP::kBadPackage);
    CHECK(why("{}", "romfs/a.bin.bps", good) == LP::kNewerPackage);
    CHECK(why(R"({"format":2,"title_id":"0004000000abcd00"})", "romfs/a.bin.bps", good) ==
          LP::kNewerPackage);
    CHECK(why(R"({"format":1})", "romfs/a.bin.bps", good) == LP::kWrongGame);
    CHECK(why(R"({"format":1,"title_id":"0004000000abcd00","update_version":"1.1"})",
              "romfs/a.bin.bps", good) == LP::kNewerPackage);
    CHECK(BuildIt({{"romfs/a.bin.bps", good}}).error == LP::kBadPackage);
    CHECK(BuildIt({{"patch.json", PackageJson()}}).error == LP::kBadPackage);
    // the files
    CHECK(why(PackageJson(), "romfs/a.bin.bps", good.substr(0, good.size() - 3)) ==
          LP::kBadPackage);
    CHECK(why(PackageJson(), "romfs/a.bin", "raw") == LP::kNewerPackage);
    CHECK(why(PackageJson(), "exheader.bin.bps", good) == LP::kNewerPackage);
    CHECK(why(PackageJson(), "romfs/../a.bin.bps", good) == LP::kBadPackage);
    CHECK(why(PackageJson(), "code.bps", MakeBps(game.code, "x", "{}")) ==
          LP::kBadPackage); // Azahar takes none
    CHECK(BuildIt(
              {{"patch.json", PackageJson()}, {"romfs/a.bin.bps", good}, {"romfs/a.bin.bps", good}})
              .error == LP::kBadPackage);
    // small patches that claim more than the memory should hold
    std::vector<ArchiveFile> bomb{{"patch.json", PackageJson()}};
    const u64 size = 100ull << 20;
    for (int i = 0; i < 6; i++) {
        bomb.push_back(
            {fmt::format("romfs/{}.bps", i),
             BpsOf(1, 0, size, 0, Command(1, 1) + "x" + Command(3, size - 1) + Offset(0))});
    }
    CHECK(BuildIt(bomb).error == LP::kBadPackage);
}

TEST_CASE("LayerPatches: cancel", "[layerpatches]") {
    const Files game;
    const auto release = MakeRelease(game, "x");
    std::atomic_bool cancel{true};
    auto built = LP::Build(release.package, GameOf(game), {}, &cancel);
    CHECK(built.error == "Cancelled");
    CHECK(built.files.empty());
    // in the middle: the game's first file read sets it
    cancel = false;
    auto g = GameOf(game);
    g.read = [&, read = g.read](const std::string& path, Bytes& out) {
        cancel = true;
        return read(path, out);
    };
    built = LP::Build(release.package, g, {}, &cancel);
    CHECK(built.error == "Cancelled");
    CHECK(built.files.empty());
    // and the packer itself stops
    Bytes out;
    CHECK_FALSE(LP::PackPaca(B(Pack(Text(9, 5000))), 100000, out, &cancel));
}

TEST_CASE("LayerPatches: the game from its file", "[layerpatches]") {
    const std::string dir = TempDir("open");
    const Files game;
    const std::string ncch = MakeNcch(game);
    std::string error;
    Write(dir + "game.cxi", ncch);
    Write(dir + "game_card", MakeNcsd(ncch));
    REQUIRE(Ctgp7::Cia::Build(dir + "game_card", dir + "game_installer", nullptr, {}).empty());
    using Magic = std::array<u8, 4>;
    REQUIRE(FileUtil::CompressZ3DSFile(dir + "game.cxi", dir + "game.zcxi",
                                       Magic{'N', 'C', 'C', 'H'}, 0x10000));
    REQUIRE(FileUtil::CompressZ3DSFile(dir + "game_installer", dir + "z_installer",
                                       Magic{'C', 'I', 'A', '\0'}, 0x10000));
    for (const char* name :
         {"game.cxi", "game_card", "game_installer", "game.zcxi", "z_installer"}) {
        const auto g = LP::OpenGame(dir + name, &error);
        INFO(name << " " << error);
        REQUIRE(g);
        CHECK(SameGame(*g, game));
    }
    // what lies beside the game replaces its parts when it runs, never here
    Write(dir + "game.cxi.exefsdir/code.bin", "mod");
    Write(dir + "game.cxi.romfs", "mod");
    Write(dir + "game.cxi.exheader", std::string(0x800, '\0'));
    const auto g = LP::OpenGame(dir + "game.cxi", &error);
    REQUIRE(g);
    CHECK(SameGame(*g, game));

    CHECK_FALSE(LP::OpenGame(dir + "none.cxi", &error));
    CHECK(error == LP::kNoGameFile);
    CHECK_FALSE(LP::OpenGame("", nullptr));
    Write(dir + "enc.cxi", MakeNcch(game, kTid, true));
    CHECK_FALSE(LP::OpenGame(dir + "enc.cxi", &error));
    CHECK(error == LP::kEncryptedGame);
    Write(dir + "text.cxi", "hello");
    CHECK_FALSE(LP::OpenGame(dir + "text.cxi", &error));
    CHECK(error == LP::kUnreadableGame);
    // cut short and damaged ones: refused or read, never a crash
    for (std::size_t size = 0; size < ncch.size(); size += 509) {
        Write(dir + "cut.cxi", ncch.substr(0, size));
        LP::OpenGame(dir + "cut.cxi", &error);
    }
    const std::size_t tables = ncch.size() - MakeRomFS(game.romfs).size() - 0x600;
    std::mt19937 rng(2);
    for (int i = 0; i < 300; i++) {
        std::string bad = ncch;
        bad[tables + rng() % 0x800] = static_cast<char>(rng());
        Write(dir + "bad.cxi", bad);
        LP::OpenGame(dir + "bad.cxi", &error);
    }
}

// ---------------------------------------------------------------------------------------------
// The library

TEST_CASE("LayerPatches: installed as finished files", "[layerpatches][mods]") {
    Fixture f("install");
    const auto made = MakeRelease(f.game, "one").made;
    const auto out = f.library.Install(kTid, "words");
    INFO(out.error);
    REQUIRE(out.result == InstallResult::Ok);
    CHECK(Tree(f.Mods()) == made);
    // the catalogue's id and name and the release's tag, not what the package says of itself
    CHECK(f.Info().version == "v1");
    CHECK(f.Info().name == "Test Words");
    CHECK(f.library.Install(kTid, "words").result == InstallResult::AlreadyInstalled);
    REQUIRE(f.library.Remove(kTid, "words").ok);
    CHECK(Tree(f.Mods()).empty());
    CHECK(f.Kept().empty());
}

TEST_CASE("LayerPatches: nothing is installed when it can't be built", "[layerpatches][mods]") {
    Fixture f("refused");
    const auto fails = [&](const char* why) {
        const auto out = f.library.Install(kTid, "words");
        CHECK(out.result == InstallResult::Error);
        CHECK(out.error == why);
        CHECK(ShortFailure(out.error) == why); // the menu says it as it is
        CHECK(f.library.GetState().phase == State::Phase::Failed);
        CHECK(Tree(f.Mods()).empty());
        CHECK(Tree(f.dir + "mod-library/").empty());
    };
    Files other;
    other.code[5] ^= 1;
    Write(f.dir + "game.cxi", MakeNcch(other));
    fails(LP::kWrongGame);
    fs::remove(f.dir + "game.cxi");
    fails(LP::kNoGameFile);
    f.library.SetGameSource({});
    fails(LP::kNoGameFile);
    f.library.SetGameSource([&](u64) { return f.dir + "game.cxi"; });
    Write(f.dir + "game.cxi", MakeNcch(f.game));
    f.zip = MakeZip({{"patch.json", "{}"}});
    fails(LP::kNewerPackage);
    f.zip = MakeZip({{"readme.txt", "x"}});
    fails(LP::kBadPackage);
    CHECK(ShortFailure(LP::kEncryptedGame) == LP::kEncryptedGame);
    CHECK(ShortFailure(LP::kUnreadableGame) == LP::kUnreadableGame);
    CHECK(ShortFailure(LP::kNoMemory) == LP::kNoMemory);

    f.Offer("v1", "one"); // cancelled while it is built, after the download
    f.library.SetGameSource([&](u64) {
        f.library.Cancel();
        return f.dir + "game.cxi";
    });
    const auto out = f.library.Install(kTid, "words");
    CHECK(out.error == "Cancelled");
    CHECK(Tree(f.Mods()).empty());
    CHECK(Tree(f.dir + "mod-library/").empty());
}

TEST_CASE("LayerPatches: conflicts with another mod", "[layerpatches][mods]") {
    Fixture f("conflict");
    REQUIRE(f.library.Install(kTid, "other").result == InstallResult::Ok);
    const auto out = f.library.Install(kTid, "words");
    REQUIRE(out.result == InstallResult::Conflict);
    CHECK(out.conflict_id == "other");
    CHECK(out.conflict_path == "romfs/dir/b.txt");
    CHECK(Tree(f.Mods()).size() == 1);
    REQUIRE(f.library.Install(kTid, "words", true).result == InstallResult::Ok);
    CHECK(Tree(f.Mods()) == MakeRelease(f.game, "one").made);
    CHECK(f.Info("other").state == ModState::Inactive);
}

TEST_CASE("LayerPatches: Reinstall puts the newer release in place", "[layerpatches][mods]") {
    Fixture f("again");
    CHECK(f.library.Reinstall(kTid, "words").result == InstallResult::NotAvailable);
    CHECK(f.library.Reinstall(kTid, "nosuch").result == InstallResult::NotAvailable);
    REQUIRE(f.library.Install(kTid, "words").result == InstallResult::Ok);
    Write(f.Mods() + "romfs/mine.txt", "the player's"); // not ours: stays

    auto two = f.Offer("v2", "two");
    // the next release has no file where this one had one, and another one
    std::vector<ArchiveFile> package = MakeRelease(f.game, "two").package;
    package.erase(
        std::remove_if(package.begin(), package.end(),
                       [](const ArchiveFile& a) { return a.path == "romfs/dir/b.txt.bps"; }),
        package.end());
    package.push_back({"romfs/a.bin.bps", MakeBps("the first file", "a new first file")});
    two.erase("romfs/dir/b.txt");
    two["romfs/a.bin"] = "a new first file";
    f.zip = MakeZip(package);

    const auto out = f.library.Reinstall(kTid, "words");
    INFO(out.error);
    REQUIRE(out.result == InstallResult::Ok);
    CHECK_FALSE(out.staged);
    two["romfs/mine.txt"] = "the player's";
    CHECK(Tree(f.Mods()) == two);
    CHECK(f.Info().version == "v2");
    CHECK(f.Info().state == ModState::Active);
    CHECK(f.Kept() == V{"words"});
    // one that is off is on afterwards
    REQUIRE(f.library.Deactivate(kTid, "words").ok);
    f.Offer("v3", "three");
    REQUIRE(f.library.Reinstall(kTid, "words").result == InstallResult::Ok);
    CHECK(f.Info().version == "v3");
    CHECK(f.Info().state == ModState::Active);
    // a plain mod goes the same way
    REQUIRE(f.library.Install(kTid, "extra").result == InstallResult::Ok);
    CHECK(f.library.Reinstall(kTid, "extra").result == InstallResult::Ok);
}

TEST_CASE("LayerPatches: a Reinstall that fails leaves the installed one", "[layerpatches][mods]") {
    Fixture f("keep");
    REQUIRE(f.library.Install(kTid, "words").result == InstallResult::Ok);
    const auto before = Tree(f.dir);
    const auto unchanged = [&] {
        auto now = Tree(f.dir);
        now["game.cxi"] = before.at("game.cxi");
        return now == before && f.Info().version == "v1" && f.Kept() == V{"words"};
    };
    f.tag.clear(); // no release
    CHECK(f.library.Reinstall(kTid, "words").error == "No release found");
    CHECK(unchanged());
    f.Offer("v2", "two");
    const std::string zip = f.zip;
    f.zip.resize(f.zip.size() / 2);
    CHECK(f.library.Reinstall(kTid, "words").result == InstallResult::Error);
    CHECK(unchanged());
    f.zip = zip;
    Files other;
    other.romfs["dir/b.txt"] = "another";
    Write(f.dir + "game.cxi", MakeNcch(other));
    CHECK(f.library.Reinstall(kTid, "words").error == LP::kWrongGame);
    CHECK(unchanged());
    Write(f.dir + "game.cxi", MakeNcch(f.game));
    f.on_zip = [&] { f.library.Cancel(); };
    CHECK(f.library.Reinstall(kTid, "words").error == "Cancelled");
    CHECK(unchanged());
    f.on_zip = {};

    // the new one wants a file that another mod has
    REQUIRE(f.library.Install(kTid, "extra").result == InstallResult::Ok);
    auto package = MakeRelease(f.game, "two").package;
    package.push_back({"romfs/a.bin.bps", MakeBps("the first file", "x")});
    f.zip = MakeZip(package);
    const auto with_extra = Tree(f.dir);
    const auto out = f.library.Reinstall(kTid, "words");
    REQUIRE(out.result == InstallResult::Conflict);
    CHECK(out.conflict_id == "extra");
    CHECK(Tree(f.dir) == with_extra);

    // a file of it can't be put in the mods folder: the old ones come back
    REQUIRE(f.library.Remove(kTid, "extra").ok);
    fs::create_directories(f.Mods() + "romfs/a.bin/in the way");
    CHECK(f.library.Reinstall(kTid, "words").result == InstallResult::Error);
    CHECK(f.library.GetState().phase == State::Phase::Failed);
    CHECK(unchanged());
    CHECK(f.Info().state == ModState::Active);
}

TEST_CASE("LayerPatches: while the game runs", "[layerpatches][mods][running]") {
    Fixture f("running");
    const auto one = MakeRelease(f.game, "one").made;
    f.library.SetRunningTitle(kTid);
    auto out = f.library.Install(kTid, "words");
    REQUIRE(out.result == InstallResult::Ok);
    CHECK(out.staged);
    CHECK(Tree(f.Mods()).empty());
    // a newer one before the first ever went in
    const auto two = f.Offer("v2", "two");
    out = f.library.Reinstall(kTid, "words");
    REQUIRE(out.result == InstallResult::Ok);
    CHECK(out.staged);
    CHECK(Tree(f.Mods()).empty());
    CHECK(f.Kept() == V{"words"});
    f.library.SetRunningTitle(0);
    CHECK(f.library.ApplyPending() == 1);
    CHECK(Tree(f.Mods()) == two);
    CHECK(f.Info().version == "v2");

    // a newer one over the one the game uses: its files stay until it stops
    f.library.SetRunningTitle(kTid);
    const auto three = f.Offer("v3", "three");
    out = f.library.Reinstall(kTid, "words");
    REQUIRE(out.result == InstallResult::Ok);
    CHECK(out.staged);
    CHECK(Tree(f.Mods()) == two);
    CHECK(f.Info().version == "v3");
    CHECK(f.Info().pending == "activate");
    CHECK(f.library.ListLoaded(kTid).size() == 1);
    CHECK(f.library.ApplyPending() == 0);
    // one that fails after it changes nothing of that
    f.tag.clear();
    CHECK(f.library.Reinstall(kTid, "words").result == InstallResult::Error);
    CHECK(f.Info().version == "v3");
    f.library.SetRunningTitle(0);
    CHECK(f.library.ApplyPending() == 1);
    CHECK(Tree(f.Mods()) == three);
    CHECK(f.Info().version == "v3");
    CHECK(f.Info().pending.empty());
    CHECK(f.Kept() == V{"words"});

    // turned off again before the game stopped: the newer one goes, the mod is off
    f.library.SetRunningTitle(kTid);
    f.Offer("v4", "four");
    REQUIRE(f.library.Reinstall(kTid, "words").staged);
    REQUIRE(f.library.Deactivate(kTid, "words").ok);
    CHECK(f.Info().version == "v3");
    f.library.SetRunningTitle(0);
    CHECK(f.library.ApplyPending() == 1);
    CHECK(Tree(f.Mods()).empty());
    CHECK(f.Kept() == V{"words"});
}

// ---------------------------------------------------------------------------------------------

// A real package: LAYERPATCHES_GAME (the game's file), LAYERPATCHES_ZIP (the release) and
// LAYERPATCHES_ORACLE (a folder with every file as it must come out).
TEST_CASE("LayerPatches: a real package, byte for byte", "[.dqxi]") {
    const char* game_path = std::getenv("LAYERPATCHES_GAME");
    const char* zip_path = std::getenv("LAYERPATCHES_ZIP");
    const char* oracle = std::getenv("LAYERPATCHES_ORACLE");
    REQUIRE(game_path != nullptr);
    REQUIRE(zip_path != nullptr);
    REQUIRE(oracle != nullptr);
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::duration d) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(d).count();
    };
    const auto zip = ExtractZip(Read(zip_path));
    REQUIRE(zip.error.empty());
    std::string error;
    const auto t0 = Clock::now();
    const auto game = LP::OpenGame(game_path, &error);
    const auto t1 = Clock::now();
    INFO(error);
    REQUIRE(game);
    const auto built = LP::Build(zip.files, *game, {}, nullptr);
    const auto t2 = Clock::now();
    INFO(built.error);
    REQUIRE(built.error.empty());
    const auto want = Tree(std::string(oracle) + "/");
    std::size_t same = 0;
    for (const auto& f : built.files) {
        const auto it = want.find(f.path);
        const bool ok = it != want.end() && it->second == f.data;
        if (!ok) {
            UNSCOPED_INFO(f.path);
        }
        same += ok ? 1 : 0;
    }
    fmt::print("layerpatches: title {} code crc {:08x}, {}/{} files the same, opened in {} ms, "
               "built in {} ms\n",
               TitleIdText(game->title_id), Crc32(game->code.data(), game->code.size()), same,
               want.size(), ms(t1 - t0), ms(t2 - t1));
    CHECK(same == want.size());
    CHECK(built.files.size() == want.size());

    // and through the library, every path of it
    const std::string dir = TempDir("real"), tid = TitleIdText(game->title_id);
    const std::string body = Read(zip_path);
    const auto catalog = ParseCatalog(fmt::format(
        R"({{"schema":1,"mods":[{{"id":"real","name":"Real","title_ids":["{}"],"author":"T",)"
        R"("requires":"layerpatches","source":{{"type":"github_release","repo":"t/real","tag":"latest",)"
        R"("asset_pattern":"*.zip"}},"install":{{"rules":[{{"from":"code.bps","to":"code.bps"}},)"
        R"({{"from":"romfs/","to":"romfs/"}}]}}}}]}})",
        tid));
    REQUIRE(catalog);
    Library library(dir, *catalog, [&](const std::string&, const std::string& path, std::size_t) {
        HttpReply r;
        r.status = 200;
        r.body = path.ends_with(".zip")
                     ? body
                     : R"({"tag_name":"v9","assets":[{"name":"r.zip","browser_download_url":)"
                       R"("https://github.com/t/real/releases/download/v9/r.zip"}]})";
        return r;
    });
    library.SetGameSource([&](u64) { return std::string(game_path); });
    const auto t3 = Clock::now();
    const auto out = library.Install(game->title_id, "real");
    const auto t4 = Clock::now();
    INFO(out.error);
    REQUIRE(out.result == InstallResult::Ok);
    const bool installed_same = Tree(library.ModsDir(game->title_id)) == want;
    CHECK(installed_same);
    const auto loaded = library.ListLoaded(game->title_id);
    REQUIRE(loaded.size() == 1);
    CHECK(loaded[0].files.size() == want.size());
    CHECK(loaded[0].version == "v9");
    const auto again = library.Reinstall(game->title_id, "real");
    REQUIRE(again.result == InstallResult::Ok);
    CHECK((Tree(library.ModsDir(game->title_id)) == want));
    fmt::print("layerpatches: installed in {} ms (no download), {} files\n", ms(t4 - t3),
               loaded[0].files.size());
    std::error_code ec;
    fs::remove_all(dir, ec);
}
