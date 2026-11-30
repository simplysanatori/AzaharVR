// Copyright Azahar for Frame contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <utility>
#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#else // AzaharVR: Windows' own process and file calls for the POSIX code below
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <random>
#include <thread>
#include <windows.h>
#endif
#include "core/mods/archive.h"

namespace Mods {

#ifdef _WIN32 // AzaharVR: the two POSIX calls the tool paths use, as Windows can answer them
namespace {
constexpr int X_OK = 0;
/// 0 when `path` is a file (Windows has no execute bit; the tools are .exe files).
int access(const char* path, int) {
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec) ? 0 : -1;
}
/// Replaces the trailing XXXXXX with random letters and makes the folder; nullptr when it cannot.
char* mkdtemp(char* templ) {
    const std::size_t n = std::strlen(templ);
    if (n < 6 || std::strcmp(templ + n - 6, "XXXXXX") != 0) {
        return nullptr;
    }
    static constexpr char kChars[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    std::random_device rd;
    for (int attempt = 0; attempt < 100; ++attempt) {
        for (std::size_t i = n - 6; i < n; ++i) {
            templ[i] = kChars[rd() % (sizeof(kChars) - 1)];
        }
        std::error_code ec;
        if (std::filesystem::create_directory(templ, ec) && !ec) {
            return templ;
        }
    }
    return nullptr;
}
} // namespace
#endif

u32 Crc32(std::string_view data) {
    static const auto table = [] {
        std::array<u32, 256> t{};
        for (u32 i = 0; i < 256; ++i) {
            u32 c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            }
            t[i] = c;
        }
        return t;
    }();
    u32 crc = 0xFFFFFFFFu;
    for (const char ch : data) {
        crc = table[(crc ^ static_cast<u8>(ch)) & 0xFF] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

ArchiveKind DetectArchive(std::string_view b) {
    if (b.size() >= 4 && b.substr(0, 2) == "PK") {
        return ArchiveKind::Zip;
    }
    if (b.size() >= 6 && std::memcmp(b.data(), "7z\xBC\xAF\x27\x1C", 6) == 0) {
        return ArchiveKind::SevenZip;
    }
    if (b.size() >= 6 && b.substr(0, 4) == "Rar!") {
        return ArchiveKind::Rar;
    }
    return ArchiveKind::Unknown;
}

namespace {

// Inflate after Mark Adler's "puff": canonical Huffman codes decoded bit by bit.
struct Huffman {
    short count[16];
    short symbol[288];
};

struct State {
    const u8* in;
    std::size_t in_size;
    std::size_t in_pos = 0;
    u32 bit_buf = 0;
    int bit_cnt = 0;
    std::string* out;
    std::size_t max_out;
    bool error = false;
};

int Bits(State& s, int need) {
    long val = s.bit_buf;
    while (s.bit_cnt < need) {
        if (s.in_pos >= s.in_size) {
            s.error = true;
            return 0;
        }
        val |= static_cast<long>(s.in[s.in_pos++]) << s.bit_cnt;
        s.bit_cnt += 8;
    }
    s.bit_buf = static_cast<u32>(val >> need);
    s.bit_cnt -= need;
    return static_cast<int>(val & ((1L << need) - 1));
}

int Decode(State& s, const Huffman& h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; ++len) {
        code |= Bits(s, 1);
        if (s.error) {
            return -1;
        }
        const int count = h.count[len];
        if (code - count < first) {
            return h.symbol[index + (code - first)];
        }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    s.error = true;
    return -1;
}

// Returns 0 for a complete code, >0 incomplete, <0 over-subscribed.
int Construct(Huffman& h, const short* length, int n) {
    short offs[16];
    for (int len = 0; len <= 15; ++len) {
        h.count[len] = 0;
    }
    for (int sym = 0; sym < n; ++sym) {
        ++h.count[length[sym]];
    }
    if (h.count[0] == n) {
        return 0;
    }
    int left = 1;
    for (int len = 1; len <= 15; ++len) {
        left <<= 1;
        left -= h.count[len];
        if (left < 0) {
            return left;
        }
    }
    offs[1] = 0;
    for (int len = 1; len < 15; ++len) {
        offs[len + 1] = offs[len] + h.count[len];
    }
    for (int sym = 0; sym < n; ++sym) {
        if (length[sym] != 0) {
            h.symbol[offs[length[sym]]++] = static_cast<short>(sym);
        }
    }
    return left;
}

bool Codes(State& s, const Huffman& lencode, const Huffman& distcode) {
    static constexpr short lens[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                       31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static constexpr short lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                       2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static constexpr short dists[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,
                                        33,  49,  65,  97,  129, 193,  257,  385,  513,  769,
                                        1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static constexpr short dext[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                       6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
        int symbol = Decode(s, lencode);
        if (s.error || symbol < 0) {
            return false;
        }
        if (symbol < 256) {
            if (s.out->size() >= s.max_out) {
                return false;
            }
            s.out->push_back(static_cast<char>(symbol));
        } else if (symbol == 256) {
            return true;
        } else {
            symbol -= 257;
            if (symbol >= 29) {
                return false;
            }
            const int len = lens[symbol] + Bits(s, lext[symbol]);
            symbol = Decode(s, distcode);
            if (s.error || symbol < 0 || symbol >= 30) {
                return false;
            }
            const std::size_t dist = static_cast<std::size_t>(dists[symbol] + Bits(s, dext[symbol]));
            if (s.error || dist > s.out->size() || s.out->size() + len > s.max_out) {
                return false;
            }
            std::size_t from = s.out->size() - dist;
            for (int i = 0; i < len; ++i) {
                s.out->push_back((*s.out)[from + i]);
            }
        }
    }
}

bool Stored(State& s) {
    s.bit_buf = 0;
    s.bit_cnt = 0;
    if (s.in_pos + 4 > s.in_size) {
        return false;
    }
    unsigned len = s.in[s.in_pos] | (s.in[s.in_pos + 1] << 8);
    const unsigned nlen = s.in[s.in_pos + 2] | (s.in[s.in_pos + 3] << 8);
    s.in_pos += 4;
    if (len != (~nlen & 0xFFFF) || s.in_pos + len > s.in_size || s.out->size() + len > s.max_out) {
        return false;
    }
    s.out->append(reinterpret_cast<const char*>(s.in + s.in_pos), len);
    s.in_pos += len;
    return true;
}

bool Fixed(State& s) {
    static const auto codes = [] {
        std::pair<Huffman, Huffman> c;
        short lengths[288];
        int sym = 0;
        for (; sym < 144; ++sym) lengths[sym] = 8;
        for (; sym < 256; ++sym) lengths[sym] = 9;
        for (; sym < 280; ++sym) lengths[sym] = 7;
        for (; sym < 288; ++sym) lengths[sym] = 8;
        Construct(c.first, lengths, 288);
        for (sym = 0; sym < 30; ++sym) lengths[sym] = 5;
        Construct(c.second, lengths, 30);
        return c;
    }();
    return Codes(s, codes.first, codes.second);
}

bool Dynamic(State& s) {
    static constexpr short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    const int nlen = Bits(s, 5) + 257;
    const int ndist = Bits(s, 5) + 1;
    const int ncode = Bits(s, 4) + 4;
    if (s.error || nlen > 286 || ndist > 30) {
        return false;
    }
    short lengths[320] = {};
    for (int i = 0; i < ncode; ++i) {
        lengths[order[i]] = static_cast<short>(Bits(s, 3));
    }
    if (s.error) {
        return false;
    }
    Huffman lencode, distcode;
    if (Construct(lencode, lengths, 19) != 0) {
        return false;
    }
    int index = 0;
    while (index < nlen + ndist) {
        int symbol = Decode(s, lencode);
        if (s.error || symbol < 0) {
            return false;
        }
        if (symbol < 16) {
            lengths[index++] = static_cast<short>(symbol);
        } else {
            int len = 0, rep;
            if (symbol == 16) {
                if (index == 0) {
                    return false;
                }
                len = lengths[index - 1];
                rep = 3 + Bits(s, 2);
            } else if (symbol == 17) {
                rep = 3 + Bits(s, 3);
            } else {
                rep = 11 + Bits(s, 7);
            }
            if (s.error || index + rep > nlen + ndist) {
                return false;
            }
            while (rep--) {
                lengths[index++] = static_cast<short>(len);
            }
        }
    }
    if (lengths[256] == 0) {
        return false;
    }
    int err = Construct(lencode, lengths, nlen);
    if (err != 0 && (err < 0 || nlen != lencode.count[0] + lencode.count[1])) {
        return false;
    }
    err = Construct(distcode, lengths + nlen, ndist);
    if (err != 0 && (err < 0 || ndist != distcode.count[0] + distcode.count[1])) {
        return false;
    }
    return Codes(s, lencode, distcode);
}

u32 Le16(const u8* p) {
    return p[0] | (p[1] << 8);
}
u32 Le32(const u8* p) {
    return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<u32>(p[3]) << 24);
}

} // namespace

std::optional<std::string> Inflate(std::string_view in, std::size_t max_size) {
    std::string out;
    State s{reinterpret_cast<const u8*>(in.data()), in.size()};
    s.out = &out;
    s.max_out = max_size;
    int last;
    do {
        last = Bits(s, 1);
        const int type = Bits(s, 2);
        if (s.error) {
            return std::nullopt;
        }
        bool ok;
        switch (type) {
        case 0:
            ok = Stored(s);
            break;
        case 1:
            ok = Fixed(s);
            break;
        case 2:
            ok = Dynamic(s);
            break;
        default:
            ok = false;
        }
        if (!ok) {
            return std::nullopt;
        }
    } while (!last);
    return out;
}

std::optional<std::string> SafeRelativePath(std::string_view path) {
    std::string p(path);
    for (char& c : p) {
        if (c == '\\') {
            c = '/';
        }
    }
    std::string out;
    std::size_t start = 0;
    while (start <= p.size()) {
        const auto slash = p.find('/', start);
        const std::string part = p.substr(start, slash == std::string::npos ? slash : slash - start);
        if (part == "..") {
            return std::nullopt;
        }
        if (part.find(':') != std::string::npos || part.find('\0') != std::string::npos) {
            return std::nullopt;
        }
        if (part.empty() && start == 0 && !p.empty()) { // leading '/'
            return std::nullopt;
        }
        if (!part.empty() && part != ".") {
            if (!out.empty()) {
                out += '/';
            }
            out += part;
        }
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }
    return out;
}

ExtractResult ExtractZip(std::string_view zip, std::size_t max_total) {
    ExtractResult result;
    const auto fail = [&](const char* message) {
        result.files.clear();
        result.error = message;
        return result;
    };
    const u8* d = reinterpret_cast<const u8*>(zip.data());
    const std::size_t n = zip.size();
    if (n < 22) {
        return fail("Not a zip file");
    }
    // End of central directory: scan back over a possible comment
    std::size_t eocd = std::string::npos;
    const std::size_t lowest = n > 22 + 65535 ? n - 22 - 65535 : 0;
    for (std::size_t i = n - 22 + 1; i-- > lowest;) {
        if (Le32(d + i) == 0x06054b50u) {
            eocd = i;
            break;
        }
    }
    if (eocd == std::string::npos) {
        return fail("Not a zip file");
    }
    const u32 entries = Le16(d + eocd + 10);
    const u32 cd_size = Le32(d + eocd + 12);
    const u32 cd_offset = Le32(d + eocd + 16);
    if (entries == 0xFFFF || cd_size == 0xFFFFFFFFu || cd_offset == 0xFFFFFFFFu) {
        return fail("Zip64 archives are not supported");
    }
    if (static_cast<std::size_t>(cd_offset) + cd_size > n) {
        return fail("Damaged zip file");
    }
    std::size_t total = 0;
    std::size_t pos = cd_offset;
    for (u32 e = 0; e < entries; ++e) {
        if (pos + 46 > n || Le32(d + pos) != 0x02014b50u) {
            return fail("Damaged zip file");
        }
        const u32 flags = Le16(d + pos + 8);
        const u32 method = Le16(d + pos + 10);
        const u32 crc = Le32(d + pos + 16);
        const u32 csize = Le32(d + pos + 20);
        const u32 usize = Le32(d + pos + 24);
        const u32 name_len = Le16(d + pos + 28);
        const u32 extra_len = Le16(d + pos + 30);
        const u32 comment_len = Le16(d + pos + 32);
        const u32 local = Le32(d + pos + 42);
        if (pos + 46 + name_len + extra_len + comment_len > n) {
            return fail("Damaged zip file");
        }
        // AzaharFrame zipinstall: a Unix link or special file (made by Unix, mode in the high half
        // of the external attributes) is refused, as bsdtar's listing refuses it.
        const u32 made_by_host = Le16(d + pos + 4) >> 8;
        const u32 unix_mode = Le32(d + pos + 38) >> 16;
        if (made_by_host == 3 && (unix_mode & 0170000u) != 0 && (unix_mode & 0170000u) != 0100000u &&
            (unix_mode & 0170000u) != 0040000u) {
            return fail("The archive holds links or special files");
        }
        const std::string name(zip.substr(pos + 46, name_len));
        pos += 46 + name_len + extra_len + comment_len;
        if (!name.empty() && (name.back() == '/' || name.back() == '\\')) {
            continue;
        }
        if (flags & 1) {
            return fail("Encrypted zip files are not supported");
        }
        if (csize == 0xFFFFFFFFu || usize == 0xFFFFFFFFu || local == 0xFFFFFFFFu) {
            return fail("Zip64 archives are not supported");
        }
        const auto safe = SafeRelativePath(name);
        if (!safe || safe->empty()) {
            return fail("The archive holds an unsafe file path");
        }
        total += usize;
        if (total > max_total) {
            return fail("The archive is too large");
        }
        if (static_cast<std::size_t>(local) + 30 > n || Le32(d + local) != 0x04034b50u) {
            return fail("Damaged zip file");
        }
        const std::size_t data_pos = static_cast<std::size_t>(local) + 30 + Le16(d + local + 26) +
                                     Le16(d + local + 28);
        if (data_pos + csize > n) {
            return fail("Damaged zip file");
        }
        const std::string_view raw = zip.substr(data_pos, csize);
        ArchiveFile file{*safe, {}};
        if (method == 0) {
            if (csize != usize) {
                return fail("Damaged zip file");
            }
            file.data.assign(raw);
        } else if (method == 8) {
            auto out = Inflate(raw, usize);
            if (!out || out->size() != usize) {
                return fail("Damaged zip file");
            }
            file.data = std::move(*out);
        } else {
            return fail("This zip file uses an unsupported compression method");
        }
        if (Crc32(file.data) != crc) {
            return fail("Zip file checksum mismatch");
        }
        result.files.push_back(std::move(file));
    }
    return result;
}

namespace {

namespace fs = std::filesystem;

const char* KindName(ArchiveKind kind) {
    switch (kind) {
    case ArchiveKind::SevenZip:
        return "7z";
    case ArchiveKind::Rar:
        return "rar";
    case ArchiveKind::Zip:
        return "zip";
    default:
        return "This archive";
    }
}

// 7-Zip's progress line ("\b\b\b 42% 118 - name"): its last percent. A number cut between two
// reads is left for the next line.
void NotePercent(std::string_view text, std::atomic_int& percent) {
    for (std::size_t at = text.rfind('%'); at != std::string_view::npos && at > 0;
         at = text.rfind('%', at - 1)) {
        std::size_t from = at;
        while (from > 0 && text[from - 1] >= '0' && text[from - 1] <= '9') {
            from--;
        }
        if (from == at || from == 0 || at - from > 3) {
            continue;
        }
        int value = 0;
        for (std::size_t k = from; k < at; k++) {
            value = value * 10 + (text[k] - '0');
        }
        if (text[from - 1] == ' ' && value <= 100) {
            percent = std::max(percent.load(), value); // a file name may hold a smaller one
            return;
        }
    }
}

#ifndef _WIN32
struct RunResult {
    bool started = false;
    bool timed_out = false;
    bool too_much_output = false;
    bool cancelled = false; // AzaharFrame texdl
    int status = -1; // exit code
    std::string output; // stdout and stderr
};

// No shell: posix_spawn with a fixed argv. The environment is ours minus everything that steers the
// dynamic loader, so bsdtar resolves libarchive and friends from the system, never from the app
// folder's lib/ (the launcher already unsets LD_LIBRARY_PATH; this covers other callers).
RunResult Run(const std::string& tool, const std::vector<std::string>& args, int timeout_seconds,
              std::size_t max_output, const std::atomic_bool* cancel = nullptr,
              std::atomic_int* percent = nullptr) {
    RunResult r;
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) {
        return r;
    }
    std::vector<std::string> env_store;
    for (char** e = environ; e != nullptr && *e != nullptr; ++e) {
        // AzaharFrame modcat2: also minus the locale; bsdtar turns a name with non-ASCII characters
        // ("1⁄2", U+2044) into a file name only under a UTF-8 locale, so it always gets one
        const bool locale = std::strncmp(*e, "LC_", 3) == 0 || std::strncmp(*e, "LANG=", 5) == 0 ||
                            std::strncmp(*e, "LANGUAGE=", 9) == 0;
        if (std::strncmp(*e, "LD_", 3) != 0 && !locale) {
            env_store.emplace_back(*e);
        }
    }
    env_store.emplace_back("LC_ALL=C.UTF-8");
    std::vector<char*> envp;
    for (auto& s : env_store) {
        envp.push_back(s.data());
    }
    envp.push_back(nullptr);
    std::vector<std::string> argv_store{tool};
    argv_store.insert(argv_store.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (auto& s : argv_store) {
        argv.push_back(s.data());
    }
    argv.push_back(nullptr);

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 2);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    pid_t pid = 0;
    const int rc = posix_spawn(&pid, tool.c_str(), &fa, nullptr, argv.data(), envp.data());
    posix_spawn_file_actions_destroy(&fa);
    close(fds[1]);
    if (rc != 0) {
        close(fds[0]);
        return r;
    }
    r.started = true;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_seconds);
    bool killed = false;
    for (;;) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                              deadline - std::chrono::steady_clock::now()).count();
        if (left <= 0) {
            r.timed_out = true;
            kill(pid, SIGKILL);
            killed = true;
            break;
        }
        if (cancel != nullptr && cancel->load()) { // AzaharFrame texdl
            r.cancelled = true;
            kill(pid, SIGKILL);
            killed = true;
            break;
        }
        pollfd p{fds[0], POLLIN, 0};
        const int pr = poll(&p, 1, static_cast<int>(std::min<long long>(left, cancel ? 250 : 1000)));
        if (pr < 0 && errno != EINTR) {
            break;
        }
        if (pr > 0) {
            char buf[4096];
            const ssize_t n = read(fds[0], buf, sizeof(buf));
            if (n <= 0) {
                break; // end of output
            }
            if (percent != nullptr) { // the progress line, not kept
                NotePercent({buf, static_cast<std::size_t>(n)}, *percent);
                continue;
            }
            if (r.output.size() + static_cast<std::size_t>(n) > max_output) {
                r.too_much_output = true;
                kill(pid, SIGKILL);
                killed = true;
                break;
            }
            r.output.append(buf, static_cast<std::size_t>(n));
        }
    }
    close(fds[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    if (!killed && WIFEXITED(st)) {
        r.status = WEXITSTATUS(st);
    }
    return r;
}
#else // AzaharVR: the same on Windows: CreateProcessW with no window, output through a pipe
struct RunResult {
    bool started = false;
    bool timed_out = false;
    bool too_much_output = false;
    bool cancelled = false;
    int status = -1; // exit code
    std::string output; // stdout and stderr
};

/// One argument quoted as the C runtime's command line parser reads it back.
std::wstring QuoteArg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring out = L"\"";
    for (auto it = arg.begin();; ++it) {
        std::size_t slashes = 0;
        while (it != arg.end() && *it == L'\\') {
            ++it;
            ++slashes;
        }
        if (it == arg.end()) {
            out.append(slashes * 2, L'\\');
            break;
        }
        if (*it == L'"') {
            out.append(slashes * 2 + 1, L'\\');
        } else {
            out.append(slashes, L'\\');
        }
        out.push_back(*it);
    }
    out.push_back(L'"');
    return out;
}

/// The program's strings are in the ANSI code page (UTF-8 under the manifest), as the paths are.
std::wstring Wide(const std::string& s) {
    if (s.empty()) {
        return {};
    }
    const int n = MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

RunResult Run(const std::string& tool, const std::vector<std::string>& args, int timeout_seconds,
              std::size_t max_output, const std::atomic_bool* cancel = nullptr,
              std::atomic_int* percent = nullptr) {
    RunResult r;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE read_end = nullptr;
    HANDLE write_end = nullptr;
    if (!CreatePipe(&read_end, &write_end, &sa, 0)) {
        return r;
    }
    SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);
    HANDLE null_in = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                 OPEN_EXISTING, 0, nullptr);
    // Only these two handles go to the tool, whatever else this process holds open.
    HANDLE inherit[2] = {write_end, null_in};
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::vector<char> attr_buf(attr_size);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
    const bool attrs_initialized = InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size);
    const bool attrs_ok =
        attrs_initialized &&
        UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit,
                                  null_in != INVALID_HANDLE_VALUE ? sizeof(inherit) : sizeof(HANDLE),
                                  nullptr, nullptr);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdOutput = write_end;
    si.StartupInfo.hStdError = write_end;
    si.StartupInfo.hStdInput = null_in != INVALID_HANDLE_VALUE ? null_in : nullptr;
    si.lpAttributeList = attrs_ok ? attrs : nullptr;
    const std::wstring exe = Wide(tool);
    std::wstring cmd = QuoteArg(exe);
    for (const auto& a : args) {
        cmd += L' ';
        cmd += QuoteArg(Wide(a));
    }
    PROCESS_INFORMATION pi{};
    const BOOL ok = attrs_ok && CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                               CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                                               nullptr, nullptr, &si.StartupInfo, &pi);
    if (attrs_initialized) {
        DeleteProcThreadAttributeList(attrs);
    }
    CloseHandle(write_end);
    if (null_in != INVALID_HANDLE_VALUE) {
        CloseHandle(null_in);
    }
    if (!ok) {
        CloseHandle(read_end);
        return r;
    }
    CloseHandle(pi.hThread);
    r.started = true;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_seconds);
    bool killed = false;
    const auto stop = [&](bool& flag) {
        flag = true;
        TerminateProcess(pi.hProcess, 1);
        killed = true;
    };
    for (;;) {
        if (std::chrono::steady_clock::now() >= deadline) {
            stop(r.timed_out);
            break;
        }
        if (cancel != nullptr && cancel->load()) {
            stop(r.cancelled);
            break;
        }
        DWORD avail = 0;
        if (!PeekNamedPipe(read_end, nullptr, 0, nullptr, &avail, nullptr)) {
            break; // the tool has ended and closed its end
        }
        if (avail == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        char buf[4096];
        DWORD n = 0;
        if (!ReadFile(read_end, buf, std::min<DWORD>(avail, sizeof(buf)), &n, nullptr) || n == 0) {
            break;
        }
        if (percent != nullptr) { // the progress line, not kept
            NotePercent({buf, static_cast<std::size_t>(n)}, *percent);
            continue;
        }
        if (r.output.size() + n > max_output) {
            stop(r.too_much_output);
            break;
        }
        r.output.append(buf, n);
    }
    CloseHandle(read_end);
    // A tool that closed its output but runs on still answers to the time limit and to Cancel
    for (;;) {
        if (WaitForSingleObject(pi.hProcess, 50) != WAIT_TIMEOUT) {
            break;
        }
        if (!killed && std::chrono::steady_clock::now() >= deadline) {
            stop(r.timed_out);
        } else if (!killed && cancel != nullptr && cancel->load()) {
            stop(r.cancelled);
        }
    }
    // Windows' tools write CR LF; the listings are read line by line as on Linux
    r.output.erase(std::remove(r.output.begin(), r.output.end(), '\r'), r.output.end());
    DWORD code = 0;
    if (!killed && GetExitCodeProcess(pi.hProcess, &code)) {
        r.status = static_cast<int>(code);
    }
    CloseHandle(pi.hProcess);
    return r;
}
#endif

// AzaharFrame integ3: bsdtar keeps an archive's modes (less the umask), and a folder stored
// read-only (r-x, as some Windows-made 7z and RAR files have them) cannot be emptied, so the
// temporary folder stayed behind and an unpacked pack could not be deleted. Every folder and file
// under `dir` is made the owner's to read and write (folders also to enter), top down.
void OwnerWritable(const std::string& dir) {
    std::error_code ec;
    constexpr auto kDir = fs::perms::owner_all;
    constexpr auto kFile = fs::perms::owner_read | fs::perms::owner_write;
    fs::permissions(dir, kDir, fs::perm_options::add, ec);
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::none, ec), end; !ec && it != end;
         it.increment(ec)) {
        const auto st = it->symlink_status(ec);
        if (ec) {
            break;
        }
        if (fs::is_directory(st)) {
            fs::permissions(it->path(), kDir, fs::perm_options::add, ec); // before it is entered
        } else if (fs::is_regular_file(st)) {
            fs::permissions(it->path(), kFile, fs::perm_options::add, ec);
        }
        ec.clear();
    }
}

struct TempDir {
    std::string path;
    ~TempDir() {
        if (!path.empty()) {
            OwnerWritable(path);
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    }
};


// AzaharFrame texdl: the listing checks of ExtractWithBsdtar, shared with ExtractFileToDir. "" = fine.
std::string CheckListing(const std::string& tool, const std::string& archive, ArchiveKind kind,
                         std::size_t max_total, int timeout_seconds,
                         const std::atomic_bool* cancel = nullptr) {
    const auto names = Run(tool, {"-tf", archive}, timeout_seconds, 64u * 1024 * 1024, cancel);
    if (!names.started) {
        return (std::string(KindName(kind)) + " needs bsdtar, which wasn't found");
    }
    if (names.cancelled) {
        return "Cancelled";
    }
    if (names.timed_out) {
        return ("Unpacking took too long");
    }
    if (names.too_much_output) {
        return ("The archive holds too many files");
    }
    if (names.status != 0) {
        return ("The archive is damaged or not readable");
    }
    const auto verbose = Run(tool, {"-tvf", archive}, timeout_seconds, 128u * 1024 * 1024, cancel);
    if (verbose.cancelled) {
        return "Cancelled";
    }
    if (verbose.status != 0 || verbose.timed_out || verbose.too_much_output) {
        return ("The archive is damaged or not readable");
    }
    std::istringstream ns(names.output);
    std::string line;
    std::size_t count = 0;
    while (std::getline(ns, line)) {
        if (line.empty()) {
            continue;
        }
        // AzaharFrame catalog3: big translations hold 17,000 files; only a sane cap
        if (++count > 200000) {
            return ("The archive holds too many files");
        }
        const auto safe = SafeRelativePath(line);
        if (!safe || (safe->empty() && line != "./")) {
            return ("The archive holds an unsafe file path");
        }
    }
    std::istringstream vs(verbose.output);
    std::size_t listed_total = 0;
    while (std::getline(vs, line)) {
        if (line.empty()) {
            continue;
        }
        if (line[0] != '-' && line[0] != 'd') { // links, devices, fifos
            return ("The archive holds links or special files");
        }
        // mode links owner group size ...
        std::istringstream ls(line);
        std::string mode, links, owner, group, size;
        ls >> mode >> links >> owner >> group >> size;
        if (!size.empty() && std::all_of(size.begin(), size.end(), [](char ch) { return ch >= '0' && ch <= '9'; }) &&
            size.size() < 16) {
            listed_total += static_cast<std::size_t>(std::stoull(size));
            if (listed_total > max_total) {
                return ("The archive is too large");
            }
        }
    }
    if (count == 0) {
        return ("The archive is empty");
    }

    return {};
}

} // namespace

std::string FindBsdtar() {
    static std::once_flag once;
    static std::string found;
    std::call_once(once, [] {
#ifndef _WIN32
        std::vector<std::string> dirs{"/usr/bin", "/bin", "/usr/local/bin"};
        if (const char* path = std::getenv("PATH")) {
            std::string p(path);
            std::size_t start = 0;
            while (start <= p.size()) {
                const auto colon = p.find(':', start);
                const std::string d = p.substr(start, colon == std::string::npos ? colon : colon - start);
                if (!d.empty() && d.front() == '/') {
                    dirs.push_back(d);
                }
                if (colon == std::string::npos) {
                    break;
                }
                start = colon + 1;
            }
        }
        for (const auto& d : dirs) {
            const std::string candidate = d + "/bsdtar";
            if (access(candidate.c_str(), X_OK) == 0 && fs::is_regular_file(candidate)) {
                found = candidate;
                return;
            }
        }
#else // AzaharVR: Windows 10 and 11 ship bsdtar as System32\tar.exe (libarchive: zip, 7z, RAR)
        wchar_t dir[MAX_PATH];
        const UINT n = GetSystemDirectoryW(dir, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            const fs::path candidate = fs::path(std::wstring(dir, n)) / L"tar.exe";
            std::error_code ec;
            if (fs::is_regular_file(candidate, ec)) {
                found = candidate.string();
            }
        }
#endif
    });
    return found;
}

// AzaharFrame catalog3: Igor Pavlov's official 7-Zip (7zz, a static arm64 build) is the fallback for
// what bsdtar cannot read: Deflate64 zips, solid RAR4, RAR with odd streams, RAR5 with a 1 GB
// dictionary. Looked up as $AZAHAR_7ZZ, tools/7zz beside the program, then PATH (7zz, 7zzs).
std::string FindSevenZip() {
#ifdef _WIN32 // AzaharVR: 7-Zip's 7z.exe (the same commands as 7zz): $AZAHAR_7ZZ, tools\7z.exe
              // beside the program, the installed 7-Zip, then PATH
    const auto usable = [](const fs::path& c) {
        std::error_code e;
        return !c.empty() && fs::is_regular_file(c, e);
    };
    if (const char* env = std::getenv("AZAHAR_7ZZ"); env != nullptr && usable(env)) {
        return env;
    }
    std::vector<fs::path> candidates;
    wchar_t self[MAX_PATH];
    const DWORD len = GetModuleFileNameW(nullptr, self, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        candidates.push_back(fs::path(std::wstring(self, len)).parent_path() / L"tools" / L"7z.exe");
    }
    for (const char* var : {"ProgramW6432", "ProgramFiles"}) {
        if (const char* pf = std::getenv(var); pf != nullptr && *pf) {
            candidates.push_back(fs::path(pf) / "7-Zip" / "7z.exe");
        }
    }
    if (const char* path = std::getenv("PATH")) {
        std::string p(path);
        std::size_t start = 0;
        while (start <= p.size()) {
            const auto semi = p.find(';', start);
            const std::string d = p.substr(start, semi == std::string::npos ? semi : semi - start);
            if (!d.empty()) {
                candidates.push_back(fs::path(d) / "7z.exe");
                candidates.push_back(fs::path(d) / "7zz.exe");
            }
            if (semi == std::string::npos) {
                break;
            }
            start = semi + 1;
        }
    }
    for (const auto& c : candidates) {
        if (usable(c)) {
            return c.string();
        }
    }
    return {};
#else
    const auto usable = [](const std::string& c) {
        std::error_code e;
        return !c.empty() && access(c.c_str(), X_OK) == 0 && fs::is_regular_file(c, e);
    };
    if (const char* env = std::getenv("AZAHAR_7ZZ"); env != nullptr && usable(env)) {
        return env;
    }
    std::error_code ec;
    const fs::path self = fs::read_symlink("/proc/self/exe", ec);
    if (!ec) {
        const std::string c = (self.parent_path() / "tools" / "7zz").string();
        if (usable(c)) {
            return c;
        }
    }
    if (const char* path = std::getenv("PATH")) {
        std::string p(path);
        std::size_t start = 0;
        while (start <= p.size()) {
            const auto colon = p.find(':', start);
            const std::string d = p.substr(start, colon == std::string::npos ? colon : colon - start);
            if (!d.empty() && d.front() == '/') {
                for (const char* n : {"7zz", "7zzs"}) {
                    if (usable(d + "/" + n)) {
                        return d + "/" + n;
                    }
                }
            }
            if (colon == std::string::npos) {
                break;
            }
            start = colon + 1;
        }
    }
    return {};
#endif
}

ExtractResult ExtractWithBsdtar(std::string_view bytes, ArchiveKind kind, std::size_t max_total,
                                int timeout_seconds, const std::string& tool_override) {
    ExtractResult result;
    const auto fail = [&](std::string message) {
        result.files.clear();
        result.error = std::move(message);
        return result;
    };
    const std::string tool = tool_override.empty() ? FindBsdtar() : tool_override;
    if (tool.empty() || access(tool.c_str(), X_OK) != 0) {
        return fail(std::string(KindName(kind)) + " needs bsdtar, which wasn't found");
    }
    std::string templ = (fs::temp_directory_path() / "azahar-mod-XXXXXX").string();
    if (mkdtemp(templ.data()) == nullptr) {
        return fail("Cannot make a temporary folder");
    }
    TempDir temp{templ};
    const std::string archive = temp.path + "/archive.bin";
    const std::string out_dir = temp.path + "/out";
    {
        std::ofstream f(archive, std::ios::binary);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!f) {
            return fail("Cannot write the temporary file");
        }
    }
    std::error_code ec;
    fs::create_directory(out_dir, ec);

    // 1. Names and the long listing, checked before anything is written.
    if (const auto problem = CheckListing(tool, archive, kind, max_total, timeout_seconds); !problem.empty()) {
        return fail(problem);
    }

    // 2. Extract with no owner or mode from the archive.
    const auto ex = Run(tool, {"-xf", archive, "-C", out_dir, "--no-same-owner", "--no-same-permissions"},
                        timeout_seconds, 1024 * 1024);
    OwnerWritable(out_dir); // AzaharFrame integ3: read-only folders from the archive
    if (ex.timed_out) {
        return fail("Unpacking took too long");
    }
    if (ex.status != 0) {
        return fail("The archive could not be unpacked");
    }

    // 3. Read back; the extracted tree is checked again (symlinks, escapes, sizes).
    std::size_t total = 0;
    const fs::path root = fs::weakly_canonical(out_dir, ec);
    for (fs::recursive_directory_iterator it(out_dir, fs::directory_options::none, ec), end; !ec && it != end;
         it.increment(ec)) {
        const auto st = it->symlink_status(ec);
        if (ec) {
            break;
        }
        if (fs::is_symlink(st) || (!fs::is_directory(st) && !fs::is_regular_file(st))) {
            return fail("The archive holds links or special files");
        }
        if (fs::is_directory(st)) {
            continue;
        }
        const std::string rel = it->path().lexically_relative(root).generic_string();
        const auto safe = SafeRelativePath(rel);
        if (!safe || safe->empty() || safe->rfind("../", 0) == 0) {
            return fail("The archive holds an unsafe file path");
        }
        const auto size = fs::file_size(it->path(), ec);
        total += size;
        if (ec || total > max_total) {
            return fail("The archive is too large");
        }
        std::ifstream f(it->path(), std::ios::binary);
        ArchiveFile file{*safe, {}};
        file.data.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        if (file.data.size() != size) {
            return fail("The archive could not be unpacked");
        }
        result.files.push_back(std::move(file));
    }
    if (ec) {
        return fail("The archive could not be unpacked");
    }
    return result;
}

// AzaharFrame catalog3: the same guards as bsdtar's path, over 7zz's technical listing
// (`l -slt`): safe paths, no links or special files, file count and total size capped. "" = fine.
static std::string CheckListing7z(const std::string& tool, const std::string& archive, std::uint64_t max_total,
                                  int timeout_seconds, const std::atomic_bool* cancel) {
    const auto ls = Run(tool, {"l", "-slt", "-ba", "-sccUTF-8", "-y", archive}, timeout_seconds,
                        256u * 1024 * 1024, cancel);
    if (!ls.started || ls.status != 0 || ls.timed_out) {
        return ls.cancelled ? "Cancelled" : "The archive is damaged or not readable";
    }
    if (ls.too_much_output) {
        return "The archive holds too many files";
    }
    std::istringstream in(ls.output);
    std::string line, path, attr;
    std::uint64_t size = 0, total = 0;
    std::size_t count = 0;
    bool have = false, link = false, folder = false;
    const auto flush = [&]() -> std::string {
        if (!have) {
            return {};
        }
        have = false;
        if (++count > 200000) {
            return "The archive holds too many files";
        }
        const auto safe = SafeRelativePath(path);
        if (!safe || (safe->empty() && path != "./")) {
            return "The archive holds an unsafe file path";
        }
        const auto mode = attr.find_last_of(' ');
        const char kindc = (mode != std::string::npos && mode + 1 < attr.size()) ? attr[mode + 1] : '-';
        if (link || (kindc != '-' && kindc != 'd' && kindc != 'D' && kindc != 'A' && kindc != 'R')) {
            return "The archive holds links or special files";
        }
        if (!folder) {
            total += size;
            if (total > max_total) {
                return "The archive is too large";
            }
        }
        path.clear();
        attr.clear();
        size = 0;
        link = folder = false;
        return {};
    };
    while (std::getline(in, line)) {
        if (line.empty()) {
            if (auto e = flush(); !e.empty()) {
                return e;
            }
            continue;
        }
        const auto eq = line.find(" = ");
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = line.substr(0, eq), val = line.substr(eq + 3);
        if (key == "Path") {
            if (have) {
                if (auto e = flush(); !e.empty()) {
                    return e;
                }
            }
            have = true;
            path = val;
        } else if (key == "Size") {
            size = val.empty() ? 0 : std::strtoull(val.c_str(), nullptr, 10);
        } else if (key == "Folder") {
            folder = val == "+";
        } else if (key == "Attributes") {
            attr = val;
        } else if (key == "Symbolic Link" || key == "Hard Link") {
            link = !val.empty();
        }
    }
    if (auto e = flush(); !e.empty()) {
        return e;
    }
    return count == 0 ? "The archive is empty" : std::string{};
}

static std::string CheckExtracted(const std::string& out_dir, std::uint64_t max_total) {
    std::error_code ec;
    std::uint64_t total = 0;
    for (fs::recursive_directory_iterator it(out_dir, fs::directory_options::none, ec), end; !ec && it != end;
         it.increment(ec)) {
        const auto st = it->symlink_status(ec);
        if (ec) {
            break;
        }
        if (fs::is_symlink(st) || (!fs::is_directory(st) && !fs::is_regular_file(st))) {
            return "The archive holds links or special files";
        }
        if (fs::is_regular_file(st)) {
            total += fs::file_size(it->path(), ec);
            if (ec || total > max_total) {
                return "The archive is too large";
            }
        }
    }
    return ec ? "The archive could not be unpacked" : std::string{};
}

static std::string ExtractFileToDirSevenZip(const std::string& tool, const std::string& archive_path,
                                            const std::string& out_dir, std::uint64_t max_total,
                                            int timeout_seconds, const std::atomic_bool* cancel,
                                            std::atomic_int* percent = nullptr) {
    if (auto problem = CheckListing7z(tool, archive_path, max_total, timeout_seconds, cancel); !problem.empty()) {
        return problem;
    }
    std::error_code ec;
    fs::create_directories(out_dir, ec);
    if (ec) {
        return "Cannot make the folder for the pack";
    }
    const auto ex = Run(tool, {"x", "-y", "-aoa", "-bso0", percent != nullptr ? "-bsp1" : "-bsp0", "-sccUTF-8",
                                "-o" + out_dir, archive_path},
                        timeout_seconds, 1024 * 1024, cancel, percent);
    OwnerWritable(out_dir);
    if (ex.cancelled) {
        return "Cancelled";
    }
    if (ex.timed_out) {
        return "Unpacking took too long";
    }
    if (ex.status != 0) {
        return "The archive could not be unpacked";
    }
    return CheckExtracted(out_dir, max_total);
}

// AzaharFrame texdl: extraction to disk for big archives (texture packs, 0.5 to 6 GB). Same listing
// checks as ExtractWithBsdtar, then bsdtar writes straight into `out_dir`, which is checked again
// afterwards (no links, no special files, nothing outside, total under max_total).
std::string ExtractFileToDir(const std::string& archive_path, ArchiveKind kind, const std::string& out_dir,
                             std::uint64_t max_total, int timeout_seconds, const std::atomic_bool* cancel,
                             const std::string& tool_override, std::atomic_int* percent) {
    // AzaharFrame catalog3: 7zz takes over where bsdtar is missing or cannot read the archive
    // (never for a refusal by the guards: links, unsafe paths, size).
    const std::string tool = tool_override.empty() ? FindBsdtar() : tool_override;
    const std::string seven = tool_override.empty() ? FindSevenZip() : std::string{};
    const auto via_seven = [&](const std::string& first_error) -> std::string {
        if (seven.empty()) {
            return first_error;
        }
        std::error_code rec;
        fs::remove_all(out_dir, rec); // whatever the first tool wrote
        return ExtractFileToDirSevenZip(seven, archive_path, out_dir, max_total, timeout_seconds, cancel, percent);
    };
    const auto retryable = [](const std::string& e) {
        return e == "The archive is damaged or not readable" || e == "The archive could not be unpacked";
    };
    if (tool.empty() || access(tool.c_str(), X_OK) != 0) {
        return via_seven(std::string(KindName(kind)) + " needs bsdtar, which wasn't found");
    }
    if (const auto problem = CheckListing(tool, archive_path, kind, static_cast<std::size_t>(max_total),
                                          timeout_seconds, cancel);
        !problem.empty()) {
        return retryable(problem) ? via_seven(problem) : problem;
    }
    std::error_code ec;
    fs::create_directories(out_dir, ec);
    if (ec) {
        return "Cannot make the folder for the pack";
    }
    const auto ex = Run(tool, {"-xf", archive_path, "-C", out_dir, "--no-same-owner", "--no-same-permissions"},
                        timeout_seconds, 1024 * 1024, cancel);
    OwnerWritable(out_dir); // AzaharFrame integ3: the pack can be deleted again
    if (ex.cancelled) {
        return "Cancelled";
    }
    if (ex.timed_out) {
        return "Unpacking took too long";
    }
    if (ex.status != 0) {
        return via_seven("The archive could not be unpacked");
    }
    std::uint64_t total = 0;
    for (fs::recursive_directory_iterator it(out_dir, fs::directory_options::none, ec), end; !ec && it != end;
         it.increment(ec)) {
        const auto st = it->symlink_status(ec);
        if (ec) {
            break;
        }
        if (fs::is_symlink(st) || (!fs::is_directory(st) && !fs::is_regular_file(st))) {
            return "The archive holds links or special files";
        }
        if (fs::is_regular_file(st)) {
            total += fs::file_size(it->path(), ec);
            if (ec || total > max_total) {
                return "The archive is too large";
            }
        }
    }
    return ec ? "The archive could not be unpacked" : std::string{};
}

ExtractResult ExtractArchive(std::string_view bytes, ArchiveKind kind) {
    ExtractResult r = kind == ArchiveKind::Zip ? ExtractZip(bytes) : ExtractWithBsdtar(bytes, kind);
    // AzaharFrame catalog3: what the built-in zip reader or bsdtar cannot read (Deflate64, solid
    // RAR4, odd RAR streams) goes to 7zz, through the on-disk path and its guards.
    constexpr std::size_t kMax = 256u * 1024 * 1024;
    const bool zip_unsupported = kind == ArchiveKind::Zip && !r.error.empty() &&
                                 r.error.find("zip") != std::string::npos;
    const bool tool_failed = r.error == "The archive is damaged or not readable" ||
                             r.error == "The archive could not be unpacked" ||
                             r.error.find("needs bsdtar") != std::string::npos;
    if (r.error.empty() || !(zip_unsupported || tool_failed || kind == ArchiveKind::Zip) ||
        FindSevenZip().empty()) {
        return r;
    }
    std::string templ = (fs::temp_directory_path() / "azahar-mod7z-XXXXXX").string();
    if (mkdtemp(templ.data()) == nullptr) {
        return r;
    }
    TempDir temp{templ};
    const std::string archive = temp.path + "/archive.bin";
    {
        std::ofstream f(archive, std::ios::binary);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!f) {
            return r;
        }
    }
    const std::string out_dir = temp.path + "/out";
    if (!ExtractFileToDirSevenZip(FindSevenZip(), archive, out_dir, kMax, 120, nullptr).empty()) {
        return r; // keep the first error
    }
    ExtractResult alt;
    std::error_code ec;
    const fs::path root = fs::weakly_canonical(out_dir, ec);
    for (fs::recursive_directory_iterator it(out_dir, fs::directory_options::none, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (!it->is_regular_file(ec)) {
            continue;
        }
        const auto safe = SafeRelativePath(it->path().lexically_relative(root).generic_string());
        if (!safe || safe->empty()) {
            return r;
        }
        std::ifstream f(it->path(), std::ios::binary);
        alt.files.push_back({*safe, std::string(std::istreambuf_iterator<char>(f), {})});
    }
    if (ec || alt.files.empty()) {
        return r;
    }
    return alt;
}

} // namespace Mods
