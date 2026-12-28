// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_cores/ds_mods.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>

#include <fmt/format.h>
#include <json.hpp>

#include "common/logging/log.h"
#include "core/homebrew/net.h"
#include "core/homebrew/rom_patch.h"
#include "frame_cores/rom_info.h"
#include "frame_cores/utf8_path.h"

namespace FrameCores::DsMods {

namespace {

namespace fs = std::filesystem;

constexpr const char* kManifest = "mod.json";
constexpr const char* kPlayed = "played.txt";

fs::path FolderOf(const std::string& game_dir, const std::string& id) {
    return FsPath(game_dir) / "mods" / FsPath(id);
}

bool PlainName(std::string_view s) {
    return !s.empty() && s.size() <= 120 && s.front() != '.' &&
           s.find_first_of("/\\:*?\"<>|") == std::string_view::npos &&
           std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 0x20; });
}

std::string SafeName(std::string name) {
    for (char& c : name) {
        if (!PlainName(std::string("x") + c)) {
            c = ' ';
        }
    }
    if (name.size() > 100) {
        name.resize(100);
    }
    return PlainName(name) ? name : std::string("Mod");
}

bool WriteFile(const fs::path& path, std::string_view text) {
    std::error_code ec;
    const auto part = fs::path(path) += ".part";
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out) {
            fs::remove(part, ec);
            return false;
        }
    }
    fs::rename(part, path, ec);
    return !ec;
}

std::optional<Installed> Read(const fs::path& folder) {
    std::ifstream in(folder / kManifest, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    const auto j = nlohmann::json::parse(in, nullptr, /*allow_exceptions=*/false);
    if (!j.is_object()) {
        return std::nullopt;
    }
    const auto text = [&](const char* key) {
        const auto it = j.find(key);
        return it != j.end() && it->is_string() ? it->get<std::string>() : std::string{};
    };
    Installed mod;
    mod.id = FsUtf8(folder.filename());
    mod.name = text("name");
    mod.version = text("version");
    mod.file = text("file");
    if (const auto it = j.find("size"); it != j.end() && it->is_number_unsigned()) {
        mod.size = it->get<std::uint64_t>();
    }
    if (const auto it = j.find("on"); it != j.end() && it->is_boolean()) {
        mod.on = it->get<bool>();
    }
    std::error_code ec;
    if (!PlainName(mod.file) || fs::file_size(folder / FsPath(mod.file), ec) != mod.size || ec) {
        return std::nullopt;
    }
    return mod;
}

bool Write(const fs::path& folder, const Installed& mod) {
    const nlohmann::json j = {{"name", mod.name},
                              {"version", mod.version},
                              {"file", mod.file},
                              {"size", mod.size},
                              {"on", mod.on}};
    return WriteFile(folder / kManifest, j.dump(1));
}

/// The game file itself, or the one in a .zip.
bool ReadGame(const std::string& path, std::uint64_t size, std::vector<std::uint8_t>& out) {
    std::string end = path.size() > 4 ? path.substr(path.size() - 4) : std::string{};
    std::transform(end.begin(), end.end(), end.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (end == ".zip") {
        return ExtractRomFromZip(path, out) && out.size() == size;
    }
    std::error_code ec;
    if (fs::file_size(FsPath(path), ec) != size || ec) {
        return false;
    }
    out.resize(size);
    std::ifstream in(FsPath(path), std::ios::binary);
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size));
    return static_cast<std::uint64_t>(in.gcount()) == size;
}

constexpr std::size_t kSecureArea = 0x4000, kSecureBytes = 0x800;
constexpr std::uint32_t kDecrypted = 0xE7FFDEFF; ///< the first two words of a decrypted one
constexpr std::size_t kBios7Bytes = 0x4000, kKeyTable = 0x30, kKeyWords = 0x412;

std::uint32_t Word(const std::uint8_t* p) {
    return p[0] | p[1] << 8 | p[2] << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}

std::vector<std::uint8_t> ReadBios7(const std::string& path) {
    std::ifstream in(FsPath(path), std::ios::binary);
    std::vector<std::uint8_t> out(kBios7Bytes + 1);
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    out.resize(static_cast<std::size_t>(in.gcount()));
    return out;
}

/// The cartridge protocol's KEY1, a Blowfish with the BIOS's table (GBATEK, "DS Encryption by
/// Gamecode/Idcode").
class Key1 {
public:
    Key1(const std::vector<std::uint8_t>& bios7, std::uint32_t code, int level)
        : words(kKeyWords), key{code, code / 2, code * 2} {
        for (std::size_t i = 0; i < kKeyWords; ++i) {
            words[i] = Word(&bios7[kKeyTable + i * 4]);
        }
        Mix();
        Mix();
        if (level >= 3) {
            key[1] *= 2;
            key[2] /= 2;
            Mix();
        }
    }

    void Encrypt(std::uint32_t* pair) const {
        Run(pair, 0, 1, 0x10, 0x11);
    }
    void Decrypt(std::uint32_t* pair) const {
        Run(pair, 0x11, -1, 1, 0);
    }

private:
    void Run(std::uint32_t* pair, int at, int step, int last_x, int last_y) const {
        std::uint32_t y = pair[0], x = pair[1];
        for (int i = 0; i < 0x10; ++i, at += step) {
            const std::uint32_t z = words[at] ^ x;
            x = words[0x012 + (z >> 24)] + words[0x112 + (z >> 16 & 0xFF)];
            x = (x ^ words[0x212 + (z >> 8 & 0xFF)]) + words[0x312 + (z & 0xFF)];
            x ^= y;
            y = z;
        }
        pair[0] = x ^ words[last_x];
        pair[1] = y ^ words[last_y];
    }

    void Mix() {
        Encrypt(&key[1]);
        Encrypt(&key[0]);
        for (std::size_t i = 0; i < 0x12; ++i) {
            const std::uint32_t k = key[i % 2];
            words[i] ^= k >> 24 | (k >> 8 & 0xFF00) | (k << 8 & 0xFF0000) | k << 24;
        }
        std::uint32_t pair[2]{};
        for (std::size_t i = 0; i < kKeyWords; i += 2) {
            Encrypt(pair);
            words[i] = pair[1];
            words[i + 1] = pair[0];
        }
    }

    std::vector<std::uint32_t> words;
    std::uint32_t key[3];
};

/// The player's progress, for a mod with no battery save of its own. False: it cannot be copied.
bool BringSave(const fs::path& game_save, const fs::path& save) {
    std::error_code ec;
    if (fs::exists(save, ec) || !fs::is_regular_file(game_save, ec)) {
        return true;
    }
    // Under another name until it is whole: a save that is there is never copied again
    const fs::path part = fs::path(save) += ".part";
    fs::copy_file(game_save, part, fs::copy_options::overwrite_existing, ec);
    if (!ec) {
        fs::rename(part, save, ec);
    }
    if (ec) {
        LOG_ERROR(Core, "ds mods: the game's save is not copied: {}", ec.message());
        std::error_code ignored;
        fs::remove(part, ignored);
        return false;
    }
    return true;
}

std::string ReadPatch(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

} // namespace

std::vector<Installed> List(const std::string& game_dir) {
    std::vector<Installed> out;
    std::error_code ec;
    for (fs::directory_iterator it(FsPath(game_dir) / "mods", ec), end; !ec && it != end;
         it.increment(ec)) {
        std::error_code ignored;
        if (it->is_directory(ignored)) {
            if (auto mod = Read(it->path())) {
                out.push_back(std::move(*mod));
            }
        }
    }
    std::sort(out.begin(), out.end(),
              [](const Installed& a, const Installed& b) { return a.id < b.id; });
    return out;
}

bool SetOn(const std::string& game_dir, const std::string& id, bool on) {
    bool found = false, ok = true;
    for (Installed& mod : List(game_dir)) {
        const bool want = mod.id == id ? on : mod.on && !on;
        found |= mod.id == id;
        if (mod.on != want) {
            mod.on = want;
            ok &= Write(FolderOf(game_dir, mod.id), mod);
        }
    }
    return found && ok;
}

bool Remove(const std::string& game_dir, const std::string& id) {
    for (const Installed& mod : List(game_dir)) {
        if (mod.id == id) {
            const fs::path folder = FolderOf(game_dir, id);
            std::error_code ec, ec2;
            fs::remove(folder / kManifest, ec);
            fs::remove(folder / FsPath(mod.file), ec2);
            fs::remove(folder, ec2); // only when nothing was saved
            return !ec;
        }
    }
    return false;
}

std::optional<Launch> Prepare(const std::string& game_dir, const std::string& rom_path) {
    for (const Installed& mod : List(game_dir)) {
        if (!mod.on) {
            continue;
        }
        const fs::path folder = FolderOf(game_dir, mod.id);
        const fs::path rom = folder / FsPath(mod.file);
        if (!BringSave(FsPath(game_dir) / FsPath(FsUtf8(FsPath(rom_path).stem()) + ".sav"),
                       fs::path(rom).replace_extension(".sav"))) {
            return std::nullopt; // the game as it was, with its save
        }
        std::string played;
        {
            std::ifstream in(folder / kPlayed, std::ios::binary);
            std::getline(in, played);
        }
        if (played != mod.version) {
            if (!played.empty()) {
                const fs::path aside = folder / FsPath("states " + SafeName(played));
                std::error_code ec;
                std::vector<fs::path> old;
                for (fs::directory_iterator it(folder, ec), end; !ec && it != end;
                     it.increment(ec)) {
                    if (it->path().extension() == ".cst" || it->path().filename() == "autosave") {
                        old.push_back(it->path());
                    }
                }
                if (!old.empty()) {
                    fs::create_directories(aside, ec);
                }
                for (const fs::path& path : old) {
                    fs::rename(path, aside / path.filename(), ec);
                    if (ec) {
                        LOG_ERROR(Core, "ds mods: {}: a state of {} stays: {}", mod.id, played,
                                  ec.message());
                    }
                }
            }
            WriteFile(folder / kPlayed, mod.version);
        }
        LOG_INFO(Core, "ds mods: playing {} {}", mod.id, mod.version);
        return Launch{mod.id, FsUtf8(rom), FsUtf8(folder)};
    }
    return std::nullopt;
}

std::string ReleaseUrl(const Mods::DsEntry& entry) {
    return fmt::format("https://api.github.com/repos/{}/releases/{}", entry.source.repo,
                       entry.source.tag == "latest" ? "latest" : "tags/" + entry.source.tag);
}

std::optional<Release> ParseRelease(const Mods::DsEntry& entry, std::string_view json,
                                    std::string* error) {
    const auto fail = [&](const char* why) {
        if (error) {
            *error = why;
        }
        return std::nullopt;
    };
    const auto j = nlohmann::json::parse(json, nullptr, /*allow_exceptions=*/false);
    if (!j.is_object()) {
        return fail("Release information not readable");
    }
    const auto text = [](const nlohmann::json& from, const char* key) {
        const auto it = from.find(key);
        return it != from.end() && it->is_string() ? it->get<std::string>() : std::string{};
    };
    Release out;
    out.version = text(j, "tag_name");
    const auto assets = j.find("assets");
    if (out.version.empty() || out.version.size() > 40 || assets == j.end() ||
        !assets->is_array()) {
        return fail("No release found");
    }
    for (const auto& a : *assets) {
        if (!a.is_object() || !Mods::GlobMatch(entry.source.asset_pattern, text(a, "name"))) {
            continue;
        }
        out.url = text(a, "browser_download_url");
        // of that repository's releases, and no other
        if (out.url.rfind(
                fmt::format("https://github.com/{}/releases/download/", entry.source.repo), 0) !=
            0) {
            return fail("No matching file in the release");
        }
        if (const auto it = a.find("size"); it != a.end() && it->is_number_unsigned()) {
            out.size = it->get<std::uint64_t>();
        }
        if (out.size > kMaxPatch) {
            return fail("Download too large");
        }
        const std::string digest = text(a, "digest");
        if (digest.rfind("sha256:", 0) == 0 && digest.size() == 7 + 64) {
            out.sha256 = digest.substr(7);
        }
        return out;
    }
    return fail("No matching file in the release");
}

bool DecryptSecureArea(std::vector<std::uint8_t>& game, const std::vector<std::uint8_t>& bios7) {
    if (bios7.size() != kBios7Bytes || game.size() < kSecureArea + kSecureBytes ||
        Word(&game[0x20]) != kSecureArea || Word(&game[kSecureArea]) == kDecrypted) {
        return false;
    }
    std::uint32_t area[kSecureBytes / 4];
    for (std::size_t i = 0; i < std::size(area); ++i) {
        area[i] = Word(&game[kSecureArea + i * 4]);
    }
    const std::uint32_t code = Word(&game[0x0C]);
    Key1(bios7, code, 2).Decrypt(area);
    const Key1 key(bios7, code, 3);
    for (std::size_t i = 0; i < std::size(area); i += 2) {
        key.Decrypt(&area[i]);
    }
    if (std::memcmp(area, "encryObj", 8) != 0) {
        return false;
    }
    area[0] = area[1] = kDecrypted; // as the console leaves it
    for (std::size_t i = 0; i < kSecureBytes; ++i) {
        game[kSecureArea + i] = static_cast<std::uint8_t>(area[i / 4] >> (i % 4 * 8));
    }
    return true;
}

std::string Install(const Mods::DsEntry& entry, const Release& release, const std::string& rom_path,
                    const std::string& game_dir, const std::string& bios7_path,
                    const Download& download, const std::function<bool()>& stop) {
    std::vector<std::uint8_t> game;
    if (!ReadGame(rom_path, entry.rom_size, game)) {
        return kOtherFile;
    }
    const auto is_the_game = [&] {
        return Homebrew::Sha256Hex({reinterpret_cast<const char*>(game.data()), game.size()}) ==
               entry.rom_sha256;
    };
    if (!is_the_game()) {
        const bool encrypted = game.size() >= kSecureArea + kSecureBytes &&
                               Word(&game[kSecureArea]) != kDecrypted &&
                               Word(&game[0x20]) == kSecureArea;
        if (!DecryptSecureArea(game, ReadBios7(bios7_path))) {
            return encrypted ? kEncrypted : kOtherFile;
        }
        if (!is_the_game()) {
            return kOtherFile;
        }
    }

    const fs::path folder = FolderOf(game_dir, entry.id);
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec) {
        return "Cannot write the file";
    }
    // the patched game is about as big as the game
    if (const auto space = fs::space(folder, ec); !ec && space.available < entry.rom_size * 9 / 8) {
        return fmt::format("Not Enough Space: Needs {} MB Free", entry.rom_size * 9 / 8 >> 20);
    }

    const fs::path patch_path = folder / "patch.tmp";
    std::string error = download(release.url, FsUtf8(patch_path), kMaxPatch);
    if (stop && stop()) {
        error = kCancelled;
    }
    const std::string patch = error.empty() ? ReadPatch(patch_path) : std::string{};
    fs::remove(patch_path, ec);
    if (!error.empty()) {
        return error;
    }
    if (!release.sha256.empty() && Homebrew::Sha256Hex(patch) != release.sha256) {
        LOG_ERROR(Core, "ds mods: {}: the patch is not the release's", entry.id);
        return "Bad archive";
    }

    Installed mod;
    mod.id = entry.id;
    mod.name = entry.name;
    mod.version = release.version;
    mod.file = SafeName(entry.name) + ".nds";
    mod.on = true;
    const fs::path rom = folder / FsPath(mod.file);
    const fs::path fresh = folder / "new.tmp";
    error = Homebrew::RomPatch::ApplyToFile(
        game, {reinterpret_cast<const u8*>(patch.data()), patch.size()}, FsUtf8(fresh));
    if (!error.empty()) {
        LOG_ERROR(Core, "ds mods: {} {}: {}", entry.id, release.version, error);
        return "Bad archive";
    }
    if (stop && stop()) {
        fs::remove(fresh, ec);
        return kCancelled;
    }
    // Still the same game, as its core and its settings know it
    std::uint8_t code[4]{};
    {
        std::ifstream in(fresh, std::ios::binary);
        in.seekg(0x0C);
        in.read(reinterpret_cast<char*>(code), sizeof(code));
    }
    mod.size = fs::file_size(fresh, ec);
    if (ec || std::memcmp(code, entry.game_code.data(), sizeof(code)) != 0) {
        fs::remove(fresh, ec);
        return "Bad archive";
    }

    fs::rename(fresh, rom, ec);
    if (ec || !Write(folder, mod)) {
        std::error_code ignored;
        fs::remove(fresh, ignored);
        return "Cannot write the file";
    }
    return SetOn(game_dir, entry.id, true) ? std::string{} : "Cannot write the file";
}

} // namespace FrameCores::DsMods
