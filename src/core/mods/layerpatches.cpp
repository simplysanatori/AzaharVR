// Copyright Azahar for Frame contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <fmt/format.h>
#include <json.hpp>
#include "common/file_derived.h"
#include "common/file_util.h"
#include "common/logging/log.h"
#include "common/string_util.h"
#include "core/file_sys/cia_container.h"
#include "core/file_sys/layered_fs.h"
#include "core/file_sys/ncch_container.h"
#include "core/loader/loader.h"
#include "core/mods/catalog.h"
#include "core/mods/layerpatches.h"

namespace Mods::LayerPatches {

namespace {

// No file of a 3DS game's package comes near these; they keep a hostile one from filling the
// memory.
constexpr u64 kMaxFile = 128ull * 1024 * 1024;
constexpr u64 kMaxTotal = 512ull * 1024 * 1024;
constexpr std::size_t kMaxMetadata = 4096;
constexpr std::size_t kMaxPackageJson = 256 * 1024;

u32 Read32(const u8* p) {
    u32 v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

u64 Read64(const u8* p) {
    u64 v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

void Put32(u8* p, u32 v) {
    std::memcpy(p, &v, sizeof(v));
}

bool Stopped(const std::atomic_bool* cancel) {
    return cancel != nullptr && cancel->load(std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------------------------
// BPS

constexpr std::size_t kBpsFooter = 12;

/// A BPS number. False past `end` or beyond any size a file could have.
bool ReadNumber(std::string_view patch, std::size_t& at, std::size_t end, u64& out) {
    u64 value = 0;
    for (int shift = 0; shift < 42; shift += 7) {
        if (at >= end) {
            return false;
        }
        const u8 x = static_cast<u8>(patch[at++]);
        value += static_cast<u64>(x & 0x7F) << shift;
        if (x & 0x80) {
            out = value;
            return true;
        }
        value += 1ull << (shift + 7);
    }
    return false;
}

/// Moves a copy command's position by a signed number and checks the copy stays inside `size`.
bool Move(u64& position, u64 number, u64 length, u64 size) {
    const u64 distance = number >> 1;
    if (number & 1) {
        if (distance > position) {
            return false;
        }
        position -= distance;
    } else {
        position += distance; // both are small (ReadNumber), so no overflow
    }
    return position <= size && length <= size - position;
}

} // namespace

std::optional<BpsInfo> ReadBps(std::string_view patch) {
    if (patch.size() < 4 + 3 + kBpsFooter || patch.substr(0, 4) != "BPS1") {
        return std::nullopt;
    }
    const u8* footer = reinterpret_cast<const u8*>(patch.data()) + patch.size() - kBpsFooter;
    if (Crc32(patch.substr(0, patch.size() - 4)) != Read32(footer + 8)) {
        return std::nullopt;
    }
    BpsInfo info;
    info.source_crc = Read32(footer);
    info.target_crc = Read32(footer + 4);
    const std::size_t end = patch.size() - kBpsFooter;
    std::size_t at = 4;
    u64 metadata = 0;
    if (!ReadNumber(patch, at, end, info.source_size) ||
        !ReadNumber(patch, at, end, info.target_size) || !ReadNumber(patch, at, end, metadata) ||
        metadata > end - at || info.source_size > kMaxFile || info.target_size > kMaxFile) {
        return std::nullopt;
    }
    info.metadata = patch.substr(at, metadata);
    info.commands = at + metadata;
    return info;
}

BpsResult ApplyBps(std::string_view patch, const BpsInfo& info, std::span<const u8> source,
                   std::vector<u8>& out) {
    if (source.size() != info.source_size ||
        Crc32(source.data(), source.size()) != info.source_crc) {
        return BpsResult::WrongSource;
    }
    out.assign(info.target_size, 0);
    const std::size_t end = patch.size() - kBpsFooter;
    std::size_t at = info.commands;
    u64 made = 0, source_at = 0, target_at = 0;
    while (at < end) {
        u64 command = 0, number = 0;
        if (!ReadNumber(patch, at, end, command)) {
            return BpsResult::BadPatch;
        }
        const u64 length = (command >> 2) + 1;
        if (length > out.size() - made) {
            return BpsResult::BadPatch;
        }
        switch (command & 3) {
        case 0: // the source at the same place
            if (made > source.size() || length > source.size() - made) {
                return BpsResult::BadPatch;
            }
            std::memcpy(out.data() + made, source.data() + made, length);
            break;
        case 1: // bytes of the patch
            if (length > end - at) {
                return BpsResult::BadPatch;
            }
            std::memcpy(out.data() + made, patch.data() + at, length);
            at += length;
            break;
        case 2: // the source elsewhere
            if (!ReadNumber(patch, at, end, number) ||
                !Move(source_at, number, length, source.size())) {
                return BpsResult::BadPatch;
            }
            std::memcpy(out.data() + made, source.data() + source_at, length);
            source_at += length;
            break;
        case 3: // what was made already, up to and into this copy itself (a run)
            if (!ReadNumber(patch, at, end, number) ||
                !Move(target_at, number, length, out.size()) || target_at >= made) {
                return BpsResult::BadPatch;
            }
            for (u64 i = 0; i < length; i++) {
                out[made + i] = out[target_at + i];
            }
            target_at += length;
            break;
        }
        made += length;
    }
    if (made != out.size() || Crc32(out.data(), out.size()) != info.target_crc) {
        return BpsResult::BadPatch;
    }
    return BpsResult::Ok;
}

// ---------------------------------------------------------------------------------------------
// PACA and the backward LZSS

namespace {

constexpr std::size_t kPacaHeader = 8;
constexpr std::size_t kLzFooter = 8;
constexpr u32 kMinMatch = 3;
constexpr u32 kMaxMatch = 18;
constexpr u32 kMinDistance = 3;
constexpr u32 kMaxDistance = 4098;
constexpr int kMaxTries = 128;

/// Unpacks the backward LZSS in place, as the game does: `buffer` holds the packed bytes and is
/// grown. `skip` bytes in front of them stay as they are.
bool LzUnpack(std::vector<u8>& buffer, std::size_t skip) {
    if (buffer.size() < skip + kLzFooter) {
        return false;
    }
    const std::size_t packed = buffer.size() - skip;
    const u32 sizes = Read32(buffer.data() + buffer.size() - 8);
    const u64 grown = Read32(buffer.data() + buffer.size() - 4);
    const std::size_t footer = sizes >> 24;
    const std::size_t length = sizes & 0xFFFFFF;
    if (footer < kLzFooter || length < footer || length > packed || packed + grown > kMaxFile) {
        return false;
    }
    buffer.resize(skip + packed + grown);
    u8* const b = buffer.data() + skip;
    std::size_t in = packed - footer;
    const std::size_t stop = packed - length;
    std::size_t out = packed + grown;
    const std::size_t size = out;
    while (in > stop) {
        u8 flags = b[--in];
        for (int i = 0; i < 8 && in > stop; i++, flags <<= 1) {
            if (flags & 0x80) {
                if (in - stop < 2) {
                    return false;
                }
                in -= 2;
                const u32 pair = b[in] | (b[in + 1] << 8);
                const u32 count = (pair >> 12) + kMinMatch;
                const u32 distance = (pair & 0xFFF) + kMinDistance;
                if (out < count || out + distance > size) {
                    return false;
                }
                for (u32 j = 0; j < count; j++) {
                    out--;
                    b[out] = b[out + distance];
                }
            } else {
                const u8 byte = b[--in];
                if (out == 0) {
                    return false;
                }
                b[--out] = byte;
            }
        }
    }
    return out == stop; // what is in front was never packed
}

} // namespace

bool UnpackPaca(std::span<const u8> in, std::vector<u8>& out) {
    if (in.size() < kPacaHeader + kLzFooter || std::memcmp(in.data(), "PACA", 4) != 0) {
        return false;
    }
    out.assign(in.begin(), in.end());
    if (!LzUnpack(out, kPacaHeader) || out.size() != Read32(in.data() + 4)) {
        return false;
    }
    out[3] = 'K';
    return true;
}

bool PackPaca(std::span<const u8> in, u64 tokens, std::vector<u8>& out,
              const std::atomic_bool* cancel) {
    if (in.size() < kPacaHeader || in.size() > kMaxFile || std::memcmp(in.data(), "PACK", 4) != 0 ||
        Read32(in.data() + 4) != in.size()) {
        return false;
    }
    // Back to front: `data` is the reversed content, `stream` the packed bytes in the order the
    // game reads them.
    const std::vector<u8> data(in.rbegin(), in.rend() - kPacaHeader);
    const u32 size = static_cast<u32>(data.size());
    std::vector<u8> stream;
    stream.reserve(size / 2);

    // Earlier positions by a hash of the three bytes there, newest first. `older` is a ring: a
    // position further back than the window is never looked at.
    constexpr u32 kRing = 8192;
    static_assert(kRing > kMaxDistance);
    constexpr u32 kNone = 0xFFFFFFFF;
    std::vector<u32> newest(1 << 16, kNone), older(kRing, kNone);
    const auto three = [&](u32 at) -> u32 {
        return data[at] | (data[at + 1] << 8) | (data[at + 2] << 16);
    };
    const auto slot = [](u32 bytes) -> u32 { return (bytes * 0x9E3779B1u) >> 16; };

    u32 at = 0;
    std::size_t flags_at = 0;
    s64 most_saved = 0; // by any token so far
    for (u64 token = 0; token < tokens && at < size; token++) {
        if ((token & 0xFFF) == 0 && Stopped(cancel)) {
            return false;
        }
        const u32 bit = static_cast<u32>(token & 7);
        if (bit == 0) {
            flags_at = stream.size();
            stream.push_back(0);
        }
        u32 best = 0, best_distance = 0;
        const u32 longest = std::min(kMaxMatch, size - at);
        if (longest >= kMinMatch) {
            const u32 bytes = three(at);
            int tries = 0;
            u32 before = at;
            for (u32 c = newest[slot(bytes)]; c != kNone && c < before && at - c <= kMaxDistance;
                 before = c, c = older[c % kRing]) {
                if (three(c) != bytes) {
                    continue; // another three bytes with the same hash
                }
                if (++tries > kMaxTries) {
                    break;
                }
                if (at - c < kMinDistance) {
                    continue;
                }
                u32 length = kMinMatch;
                while (length < longest && data[c + length] == data[at + length]) {
                    length++;
                }
                if (length > best) {
                    best = length;
                    best_distance = at - c;
                    if (best == longest) {
                        break;
                    }
                }
            }
        }
        u32 passed = 1;
        if (best != 0) {
            const u32 distance = best_distance - kMinDistance;
            stream[flags_at] |= static_cast<u8>(0x80 >> bit);
            stream.push_back(static_cast<u8>((best - kMinMatch) << 4 | distance >> 8));
            stream.push_back(static_cast<u8>(distance));
            passed = best;
        } else {
            stream.push_back(data[at]);
        }
        for (; passed > 0; passed--, at++) {
            if (size - at >= kMinMatch) {
                const u32 s = slot(three(at));
                older[at % kRing] = newest[s];
                newest[s] = at;
            }
        }
        most_saved = std::max(most_saved, static_cast<s64>(at) - static_cast<s64>(stream.size()));
    }

    const std::size_t raw = size - at;
    const std::size_t packed = raw + stream.size() + kLzFooter;
    if (packed > size || stream.size() + kLzFooter > 0xFFFFFF) {
        return false;
    }
    out.resize(kPacaHeader + packed);
    std::memcpy(out.data(), in.data(), kPacaHeader + raw);
    out[3] = 'A';
    std::reverse_copy(stream.begin(), stream.end(), out.begin() + kPacaHeader + raw);
    u8* footer = out.data() + out.size() - kLzFooter;
    Put32(footer, static_cast<u32>(kLzFooter << 24 | (stream.size() + kLzFooter)));
    Put32(footer + 4, static_cast<u32>(size - packed));
    // The game unpacks in place. When tokens after the best one gave some of the saving back, it
    // writes over bytes it has yet to read, which only works when they are the same ones.
    if (most_saved > static_cast<s64>(at) - static_cast<s64>(stream.size())) {
        std::vector<u8> back;
        return UnpackPaca(out, back) && std::equal(back.begin(), back.end(), in.begin(), in.end());
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// The game

namespace {

constexpr u64 kBlock = 0x200;
constexpr u32 kNoEntry = 0xFFFFFFFF;

/// The game's file and where each of its RomFS files is in it.
struct OpenRom {
    std::unique_ptr<FileSys::NCCHContainer> ncch;
    std::mutex mutex; // the compressed and encrypted containers' files keep a state between reads
    struct Place {
        u64 offset, size;
    };
    std::unordered_map<std::string, Place> files;

    bool ReadAt(u64 offset, void* out, std::size_t size) {
        std::lock_guard lock{mutex};
        return size == 0 ||
               ncch->GetFile()->ReadAtBytes(static_cast<u8*>(out), size, offset) == size;
    }
};

/// The names and places of the files in the RomFS's directory tables, checked against their sizes.
bool ReadRomFS(OpenRom& rom, u64 base) {
    constexpr u32 kMaxTable = 64 * 1024 * 1024;
    constexpr std::size_t kDirEntry = 0x18, kFileEntry = 0x20;
    FileSys::RomFSHeader header{};
    if (!rom.ReadAt(base, &header, sizeof(header)) || header.header_length != sizeof(header) ||
        header.directory_metadata_table.length > kMaxTable ||
        header.file_metadata_table.length > kMaxTable) {
        return false;
    }
    if (header.directory_metadata_table.length < kDirEntry) {
        return false; // the root has an entry too
    }
    std::vector<u8> dirs(header.directory_metadata_table.length);
    std::vector<u8> files(header.file_metadata_table.length);
    if (!rom.ReadAt(base + header.directory_metadata_table.offset, dirs.data(), dirs.size()) ||
        !rom.ReadAt(base + header.file_metadata_table.offset, files.data(), files.size())) {
        return false;
    }
    // an entry of `table` with its name after `head` bytes, nullopt when it isn't inside
    const auto name_of = [](const std::vector<u8>& table, u32 at,
                            std::size_t head) -> std::optional<std::string> {
        if (at > table.size() || table.size() - at < head) {
            return std::nullopt;
        }
        const u32 length = Read32(table.data() + at + head - 4);
        if (length % 2 != 0 || length > table.size() - at - head) {
            return std::nullopt;
        }
        std::u16string name(length / 2, u'\0');
        std::memcpy(name.data(), table.data() + at + head, length);
        return Common::UTF16ToUTF8(name);
    };
    struct Dir {
        u32 at;
        std::string path; // "" or with a '/' at the end
    };
    std::vector<Dir> todo{{0, ""}};
    std::size_t dirs_left = dirs.size() / kDirEntry; // a damaged table can go round in circles
    std::size_t files_left = files.size() / kFileEntry;
    while (!todo.empty()) {
        const Dir dir = std::move(todo.back());
        todo.pop_back();
        for (u32 f = Read32(dirs.data() + dir.at + 0xC); f != kNoEntry;) {
            const auto name = name_of(files, f, kFileEntry);
            if (!name || files_left-- == 0) {
                return false;
            }
            rom.files[dir.path + *name] = {base + header.file_data_offset +
                                               Read64(files.data() + f + 8),
                                           Read64(files.data() + f + 0x10)};
            f = Read32(files.data() + f + 4);
        }
        for (u32 d = Read32(dirs.data() + dir.at + 8); d != kNoEntry;) {
            const auto name = name_of(dirs, d, kDirEntry);
            if (!name || dirs_left-- == 0) {
                return false;
            }
            todo.push_back({d, dir.path + *name + '/'});
            d = Read32(dirs.data() + d + 4);
        }
    }
    return true;
}

/// The game's own .code, unpacked. Read here and not by NCCHContainer::LoadSectionExeFS, which
/// prefers a mod's code.bin and takes a mod's exheader.bin.
bool ReadCode(OpenRom& rom, std::vector<u8>& code) {
    const auto& ncch = rom.ncch->ncch_header;
    ExHeader_Header exheader{};
    ExeFs_Header exefs{};
    const u64 base = ncch.exefs_offset * kBlock;
    if (ncch.extended_header_size == 0 || ncch.exefs_size == 0 ||
        !rom.ReadAt(sizeof(NCCH_Header), &exheader, sizeof(exheader)) ||
        !rom.ReadAt(base, &exefs, sizeof(exefs))) {
        return false;
    }
    for (const auto& section : exefs.section) {
        if (std::strncmp(section.name, ".code", sizeof(section.name)) != 0) {
            continue;
        }
        if (section.size > kMaxFile) {
            return false;
        }
        code.resize(section.size);
        return rom.ReadAt(base + sizeof(exefs) + section.offset, code.data(), code.size()) &&
               ((exheader.codeset_info.flags.flag & 1) == 0 || LzUnpack(code, 0));
    }
    return false;
}

/// The program in a .cia, empty when `path` isn't one. `encrypted` when it can't be read as it is.
std::unique_ptr<FileSys::NCCHContainer> OpenCia(const std::string& path, bool& encrypted) {
    std::unique_ptr<FileUtil::IOFileBase> file = std::make_unique<FileUtil::IOFile>(path, "rb");
    if (FileUtil::Z3DSReadIOFile::IsZ3DSIOFile(file.get())) {
        file = std::make_unique<FileUtil::Z3DSReadIOFile>(std::move(file));
    }
    u32 header_size = 0;
    if (file->ReadAtBytes(&header_size, sizeof(header_size), 0) != sizeof(header_size) ||
        header_size != FileSys::CIA_HEADER_SIZE) {
        return nullptr;
    }
    FileSys::CIAContainer cia;
    if (cia.Load(std::move(file)) != Loader::ResultStatus::Success) {
        return nullptr;
    }
    encrypted = cia.GetTitleMetadata().HasEncryptedContent(cia.GetHeader());
    return encrypted ? nullptr
                     : std::make_unique<FileSys::NCCHContainer>(cia.GetContentFile(0).get());
}

} // namespace

std::optional<Game> OpenGame(const std::string& path, std::string* error) {
    const auto fail = [&](const char* why) {
        LOG_ERROR(Core, "layerpatches: the game's file: {}", why);
        if (error != nullptr) {
            *error = why;
        }
        return std::nullopt;
    };
    if (path.empty() || !FileUtil::Exists(path)) {
        return fail(kNoGameFile);
    }
    try {
        // Only the container's header is used: what NCCHContainer reads after it can come from the
        // mods folder or from files beside the game.
        auto rom = std::make_shared<OpenRom>();
        rom->ncch = std::make_unique<FileSys::NCCHContainer>(path);
        auto status = rom->ncch->LoadHeader();
        if (status != Loader::ResultStatus::Success &&
            status != Loader::ResultStatus::ErrorEncrypted) {
            bool encrypted = false;
            rom->ncch = OpenCia(path, encrypted);
            status = encrypted              ? Loader::ResultStatus::ErrorEncrypted
                     : rom->ncch == nullptr ? Loader::ResultStatus::ErrorInvalidFormat
                                            : rom->ncch->LoadHeader();
        }
        if (status == Loader::ResultStatus::ErrorEncrypted) {
            return fail(kEncryptedGame);
        }
        Game game;
        const auto& header = rom->ncch->ncch_header;
        // The RomFS starts with the header of its hashes; the files' part is always 0x1000 in
        if (status != Loader::ResultStatus::Success || !ReadCode(*rom, game.code) ||
            header.romfs_size == 0 || !ReadRomFS(*rom, header.romfs_offset * kBlock + 0x1000)) {
            return fail(kUnreadableGame);
        }
        game.title_id = header.program_id;
        game.read = [rom](const std::string& romfs_path, std::vector<u8>& out) {
            const auto it = rom->files.find(romfs_path);
            if (it == rom->files.end() || it->second.size > kMaxFile) {
                return false;
            }
            out.resize(it->second.size);
            return rom->ReadAt(it->second.offset, out.data(), out.size());
        };
        return game;
    } catch (const std::bad_alloc&) {
        return fail(kNoMemory);
    } catch (const std::exception&) {
        return fail(kUnreadableGame);
    }
}

// ---------------------------------------------------------------------------------------------
// The build

namespace {

struct Job {
    std::string path; // in the RomFS
    std::string_view patch;
    BpsInfo info;
    // The metadata
    bool unpack = false;
    std::optional<u64> tokens; // packed again, so many tokens
    std::optional<u64> size;
    std::optional<u32> crc;
};

/// A build stops with a reason for the player; the details are logged where it is thrown.
struct Failure {
    std::string why;
};

[[noreturn]] void Fail(const char* why, std::string_view what, std::string_view detail) {
    LOG_ERROR(Core, "layerpatches: {}: {} ({})", what, detail, why);
    throw Failure{why};
}

/// A patch's metadata. Anything not known here would make a wrong file, so it refuses the package.
void ReadMetadata(Job& job) {
    const std::string_view text = job.info.metadata;
    if (text.empty()) {
        return;
    }
    if (text.size() > kMaxMetadata) {
        Fail(kBadPackage, job.path, "metadata too long");
    }
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object()) {
        Fail(kBadPackage, job.path, "metadata not readable");
    }
    for (const auto& [key, value] : j.items()) {
        if (key == "src" && value == "paca") {
            job.unpack = true;
        } else if (key == "dst" && value.is_object() && value.size() == 1 &&
                   value.contains("paca") && value["paca"].is_number_unsigned()) {
            job.tokens = value["paca"].get<u64>();
        } else if (key == "size" && value.is_number_unsigned()) {
            job.size = value.get<u64>();
        } else if (key == "crc" && value.is_number_unsigned() && value.get<u64>() <= 0xFFFFFFFF) {
            job.crc = value.get<u32>();
        } else {
            Fail(kNewerPackage, job.path, "unknown metadata");
        }
    }
}

/// patch.json: what the package is and which game it is for.
void ReadPackageJson(std::string_view text, const Game& game, Built& built) {
    constexpr const char* kFile = "patch.json";
    const auto j = text.size() > kMaxPackageJson
                       ? nlohmann::json(nlohmann::json::value_t::discarded)
                       : nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object()) {
        Fail(kBadPackage, kFile, "not readable");
    }
    const auto text_of = [&](const char* key) {
        const auto it = j.find(key);
        return it != j.end() && it->is_string() ? it->get<std::string>() : std::string{};
    };
    if (const auto it = j.find("format"); it == j.end() || !it->is_number_unsigned() || *it != 1) {
        Fail(kNewerPackage, kFile, "another format");
    }
    if (const auto it = j.find("update_version"); it != j.end() && *it != "none") {
        Fail(kNewerPackage, kFile, "made for the game with an update");
    }
    if (Common::ToLower(text_of("title_id")) != Common::ToLower(TitleIdText(game.title_id))) {
        Fail(kWrongGame, kFile, "made for another title");
    }
    built.id = text_of("id");
    built.version = text_of("version");
    built.name = text_of("name");
}

/// One finished RomFS file.
std::string Make(const Job& job, const Game& game, const std::atomic_bool* cancel) {
    std::vector<u8> source, made;
    if (!game.read(job.path, source)) {
        Fail(kWrongGame, job.path, "not in the game");
    }
    if (job.unpack) {
        if (!UnpackPaca(source, made)) {
            Fail(kWrongGame, job.path, "not a PACA file");
        }
        source.swap(made);
    }
    switch (ApplyBps(job.patch, job.info, source, made)) {
    case BpsResult::Ok:
        break;
    case BpsResult::WrongSource:
        Fail(kWrongGame, job.path, "the game's file is another one");
    case BpsResult::BadPatch:
        Fail(kBadPackage, job.path, "the patch doesn't apply");
    }
    if (job.tokens) {
        std::vector<u8>& packed = source;
        if (!PackPaca(made, *job.tokens, packed, cancel)) {
            if (Stopped(cancel)) {
                throw Failure{"Cancelled"};
            }
            Fail(kBadPackage, job.path, "can't be packed");
        }
        made.swap(packed);
    }
    if ((job.size && *job.size != made.size()) ||
        (job.crc && *job.crc != Crc32(made.data(), made.size()))) {
        Fail(kBadPackage, job.path, "the finished file isn't the one the package names");
    }
    return {made.begin(), made.end()};
}

/// The package's patches, read and checked; nothing of the game's files yet.
std::vector<Job> ReadPackage(const std::vector<ArchiveFile>& package, const Game& game,
                             Built& built) {
    constexpr std::string_view kRomfs = "romfs/", kPatch = ".bps";
    const auto json = std::find_if(package.begin(), package.end(),
                                   [](const ArchiveFile& f) { return f.path == "patch.json"; });
    if (json == package.end()) {
        Fail(kBadPackage, "patch.json", "not in the package");
    }
    ReadPackageJson(json->data, game, built);

    std::vector<Job> jobs;
    std::set<std::string_view> seen;
    u64 total = 0;
    const ArchiveFile* code = nullptr;
    for (const ArchiveFile& f : package) {
        const std::string_view path = f.path;
        if (!seen.insert(path).second) {
            Fail(kBadPackage, path, "twice in the package");
        }
        if (path == "code.bps") {
            code = &f;
            continue;
        }
        if (!path.starts_with(kRomfs)) {
            // The banner and the icon are for a home menu; a readme or a licence is no patch
            if (path.ends_with(kPatch) && path != "banner.bin.bps" && path != "icon.bin.bps") {
                Fail(kNewerPackage, path, "a patch of an unknown kind");
            }
            continue;
        }
        const auto safe = SafeRelativePath(path);
        if (!path.ends_with(kPatch) || path.size() <= kRomfs.size() + kPatch.size()) {
            Fail(kNewerPackage, path, "not a patch");
        }
        if (!safe || *safe != path) {
            Fail(kBadPackage, path, "not a path in the game");
        }
        Job job;
        job.path = path.substr(kRomfs.size(), path.size() - kRomfs.size() - kPatch.size());
        job.patch = f.data;
        const auto info = ReadBps(job.patch);
        if (!info) {
            Fail(kBadPackage, path, "not a valid patch");
        }
        job.info = *info;
        ReadMetadata(job);
        total += job.info.target_size;
        if (total > kMaxTotal) {
            Fail(kBadPackage, path, "the files are too large");
        }
        jobs.push_back(std::move(job));
    }
    if (code == nullptr && jobs.empty()) {
        Fail(kBadPackage, "the package", "no patches");
    }
    if (code != nullptr) {
        // Azahar applies it when the game starts, and takes no metadata. Applied here to know that
        // it will
        const auto info = ReadBps(code->data);
        std::vector<u8> patched;
        if (!info || !info->metadata.empty()) {
            Fail(kBadPackage, code->path, "not a valid patch");
        }
        switch (ApplyBps(code->data, *info, game.code, patched)) {
        case BpsResult::Ok:
            break;
        case BpsResult::WrongSource:
            Fail(kWrongGame, code->path, "the game's code is another one");
        case BpsResult::BadPatch:
            Fail(kBadPackage, code->path, "the patch doesn't apply");
        }
        built.files.push_back(*code);
    }
    return jobs;
}

/// Makes the files on a few threads. A game may be running, so most cores are left alone.
void MakeAll(const std::vector<Job>& jobs, const Game& game, std::vector<ArchiveFile>& files,
             const std::function<void(u64, u64)>& progress, const std::atomic_bool* cancel) {
    const std::size_t first = files.size();
    files.resize(first + jobs.size());
    u64 total = 0;
    for (const Job& job : jobs) {
        total += job.info.target_size;
    }

    std::mutex mutex;
    std::condition_variable changed;
    std::string error; // the first one
    std::size_t running = 0;
    std::atomic<std::size_t> next{0};
    std::atomic<u64> done{0};
    std::atomic_bool stop{false};
    const auto work = [&] {
        std::string why;
        try {
            for (std::size_t i; !stop && !Stopped(cancel) && (i = next++) < jobs.size();) {
                files[first + i] = {"romfs/" + jobs[i].path, Make(jobs[i], game, cancel)};
                done += jobs[i].info.target_size;
            }
        } catch (const Failure& f) {
            why = f.why;
        } catch (const std::bad_alloc&) {
            why = kNoMemory;
        } catch (const std::exception& e) {
            LOG_ERROR(Core, "layerpatches: {}", e.what());
            why = kBadPackage;
        }
        std::lock_guard lock{mutex};
        if (!why.empty()) {
            stop = true;
            if (error.empty()) {
                error = why;
            }
        }
        running--;
        changed.notify_all();
    };

    const std::size_t wanted = std::min<std::size_t>(
        std::clamp(std::thread::hardware_concurrency() / 2, 1u, 4u), jobs.size());
    std::vector<std::thread> threads;
    running = wanted;
    for (std::size_t i = 0; i < wanted; i++) {
        try {
            threads.emplace_back(work);
        } catch (const std::system_error&) {
            work(); // no thread to be had: here
        }
    }
    {
        std::unique_lock lock{mutex};
        while (running > 0) {
            changed.wait_for(lock, std::chrono::milliseconds(100));
            if (progress) {
                lock.unlock();
                progress(done, total);
                lock.lock();
            }
        }
    }
    for (auto& t : threads) {
        t.join();
    }
    if (Stopped(cancel)) {
        throw Failure{"Cancelled"};
    }
    if (!error.empty()) {
        throw Failure{error};
    }
    if (progress) {
        progress(total, total);
    }
}

} // namespace

Built Build(const std::vector<ArchiveFile>& package, const Game& game,
            const std::function<void(u64, u64)>& progress, const std::atomic_bool* cancel) {
    Built built;
    std::string why;
    try {
        const auto jobs = ReadPackage(package, game, built);
        MakeAll(jobs, game, built.files, progress, cancel);
        return built;
    } catch (const Failure& f) {
        why = f.why;
    } catch (const std::bad_alloc&) {
        why = kNoMemory;
    } catch (const std::exception& e) {
        LOG_ERROR(Core, "layerpatches: {}", e.what());
        why = kBadPackage;
    }
    built = {};
    built.error = std::move(why);
    return built;
}

} // namespace Mods::LayerPatches
