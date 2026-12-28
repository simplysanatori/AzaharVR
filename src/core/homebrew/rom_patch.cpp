// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#include "core/homebrew/rom_patch.h"

#include <array>
#include <cstring>
#include <mutex>
#include <optional>
#include "common/file_util.h"
#include "core/homebrew/rom_patch_xdelta.h"
#define XZ_USE_CRC64 // as emerald3ds_build.cpp: declares xz_crc64_init
#include "core/homebrew/xz/xz.h"

namespace Homebrew::RomPatch {

namespace {

void InitCrc() {
    static std::once_flag once;
    std::call_once(once, [] {
        xz_crc32_init();
        xz_crc64_init();
    });
}

u32 Crc32(std::span<const u8> data) {
    InitCrc();
    return xz_crc32(data.data(), data.size(), 0);
}

u32 ReadLe32(const u8* p) {
    return static_cast<u32>(p[0]) | (static_cast<u32>(p[1]) << 8) |
           (static_cast<u32>(p[2]) << 16) | (static_cast<u32>(p[3]) << 24);
}

// BPS (byuu's format): "BPS1", three numbers (source size, target size, metadata size), the
// metadata, the actions, then the source's, target's and patch's CRC-32.
class BpsReader {
public:
    BpsReader(std::span<const u8> patch, std::size_t end) : patch_(patch), end_(end) {}

    std::optional<u64> Number() {
        u64 data = 0;
        u64 shift = 1;
        for (int i = 0; i < 10; i++) {
            if (pos_ >= end_) {
                return std::nullopt;
            }
            const u8 x = patch_[pos_++];
            data += static_cast<u64>(x & 0x7f) * shift;
            if (x & 0x80) {
                return data;
            }
            shift <<= 7;
            data += shift;
        }
        return std::nullopt; // longer than any real number
    }
    bool Skip(u64 n) {
        if (n > end_ - pos_) {
            return false;
        }
        pos_ += static_cast<std::size_t>(n);
        return true;
    }
    const u8* Take(u64 n) {
        if (n > end_ - pos_) {
            return nullptr;
        }
        const u8* p = patch_.data() + pos_;
        pos_ += static_cast<std::size_t>(n);
        return p;
    }
    bool AtEnd() const {
        return pos_ == end_;
    }

private:
    std::span<const u8> patch_;
    std::size_t end_;
    std::size_t pos_ = 4; // past "BPS1"
};

std::string ApplyBps(std::span<const u8> base, std::span<const u8> patch, const Sink& sink,
                     u64 max_output) {
    constexpr std::size_t kFooter = 12;
    if (patch.size() < 4 + 3 + kFooter) {
        return "The patch is cut off";
    }
    const std::size_t end = patch.size() - kFooter;
    const u8* footer = patch.data() + end;
    if (Crc32(patch.first(patch.size() - 4)) != ReadLe32(footer + 8)) {
        return "The patch is damaged (its checksum does not match)";
    }
    BpsReader r(patch, end);
    const auto source_size = r.Number();
    const auto target_size = r.Number();
    const auto metadata_size = r.Number();
    if (!source_size || !target_size || !metadata_size || !r.Skip(*metadata_size)) {
        return "The patch is damaged";
    }
    if (*source_size != base.size() || Crc32(base) != ReadLe32(footer)) {
        return "The patch is for a different version of the game";
    }
    if (*target_size > max_output) {
        return "The patched game would be too big";
    }
    std::vector<u8> target;
    try {
        target.resize(static_cast<std::size_t>(*target_size));
    } catch (const std::bad_alloc&) {
        return "Not enough memory to patch the game";
    }
    u64 out = 0;
    u64 source_rel = 0;
    u64 target_rel = 0;
    const auto relative = [&r](u64* offset, u64 limit) {
        const auto n = r.Number();
        if (!n) {
            return false;
        }
        const u64 delta = *n >> 1;
        if (*n & 1) {
            if (delta > *offset) {
                return false;
            }
            *offset -= delta;
        } else {
            if (delta > limit - *offset) {
                return false;
            }
            *offset += delta;
        }
        return true;
    };
    while (!r.AtEnd()) {
        const auto command = r.Number();
        if (!command) {
            return "The patch is damaged";
        }
        const u64 length = (*command >> 2) + 1;
        if (length > target.size() - out) {
            return "The patch is damaged (it writes past the game's end)";
        }
        switch (*command & 3) {
        case 0: // SourceRead: the base's bytes at the same place
            if (out + length > base.size()) {
                return "The patch is damaged (it reads past the game's end)";
            }
            std::memcpy(target.data() + out, base.data() + out, static_cast<std::size_t>(length));
            break;
        case 1: { // TargetRead: bytes from the patch
            const u8* p = r.Take(length);
            if (p == nullptr) {
                return "The patch is cut off";
            }
            std::memcpy(target.data() + out, p, static_cast<std::size_t>(length));
            break;
        }
        case 2: // SourceCopy: from anywhere in the base
            if (!relative(&source_rel, base.size()) || length > base.size() - source_rel) {
                return "The patch is damaged (it reads past the game's end)";
            }
            std::memcpy(target.data() + out, base.data() + source_rel,
                        static_cast<std::size_t>(length));
            source_rel += length;
            break;
        default: // TargetCopy: from what is already written, one byte at a time (may overlap)
            if (!relative(&target_rel, out) || target_rel >= out) {
                return "The patch is damaged";
            }
            for (u64 i = 0; i < length; i++) {
                target[static_cast<std::size_t>(out + i)] =
                    target[static_cast<std::size_t>(target_rel++)];
            }
            break;
        }
        out += length;
    }
    if (out != target.size()) {
        return "The patch is cut off";
    }
    if (Crc32(target) != ReadLe32(footer + 4)) {
        return "The patch did not apply (the result's checksum does not match)";
    }
    if (!sink(target)) {
        return "Could not write the patched game";
    }
    return {};
}

std::string ApplyXdelta(std::span<const u8> base, std::span<const u8> patch, const Sink& sink,
                        u64 max_output) {
    InitCrc(); // XZ Embedded's tables, for patches with LZMA secondary compression
    std::array<char, 256> error{};
    const auto write = [](void* ctx, const u8* data, std::size_t size) -> int {
        return (*static_cast<const Sink*>(ctx))(std::span<const u8>(data, size)) ? 0 : 1;
    };
    if (azvr_xd3_decode(base.data(), base.size(), patch.data(), patch.size(), write,
                        const_cast<Sink*>(&sink), max_output, error.data(), error.size()) != 0) {
        return error.data();
    }
    return {};
}

} // namespace

Format Detect(std::span<const u8> patch) {
    if (patch.size() >= 4 && std::memcmp(patch.data(), "BPS1", 4) == 0) {
        return Format::Bps;
    }
    if (patch.size() >= 4 && patch[0] == 0xD6 && patch[1] == 0xC3 && patch[2] == 0xC4) {
        return Format::Xdelta;
    }
    return Format::Unknown;
}

std::string Apply(std::span<const u8> base, std::span<const u8> patch, const Sink& sink,
                  u64 max_output) {
    switch (Detect(patch)) {
    case Format::Bps:
        return ApplyBps(base, patch, sink, max_output);
    case Format::Xdelta:
        return ApplyXdelta(base, patch, sink, max_output);
    default:
        return "The patch is not a BPS or xdelta file";
    }
}

std::string ApplyToVector(std::span<const u8> base, std::span<const u8> patch,
                          std::vector<u8>* out, u64 max_output) {
    out->clear();
    std::string error = Apply(
        base, patch,
        [out](std::span<const u8> bytes) {
            out->insert(out->end(), bytes.begin(), bytes.end());
            return true;
        },
        max_output);
    if (!error.empty()) {
        out->clear();
    }
    return error;
}

std::string ApplyToFile(std::span<const u8> base, std::span<const u8> patch,
                        const std::string& dest, u64 max_output) {
    const std::string part = dest + ".part";
    std::string error;
    {
        FileUtil::IOFile file(part, "wb");
        if (!file.IsOpen()) {
            return "Could not write the patched game";
        }
        error = Apply(
            base, patch,
            [&file](std::span<const u8> bytes) {
                return file.WriteBytes(bytes.data(), bytes.size()) == bytes.size();
            },
            max_output);
        if (error.empty() && !file.Close()) {
            error = "Could not write the patched game";
        }
    }
    if (error.empty()) {
        FileUtil::Delete(dest);
        if (!FileUtil::Rename(part, dest)) {
            error = "Could not write the patched game";
        }
    }
    if (!error.empty()) {
        FileUtil::Delete(part);
    }
    return error;
}

} // namespace Homebrew::RomPatch
