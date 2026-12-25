// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#include "core/frame_cover_logins.h"

#include <array>
#include <random>
#include <utility>
#include <vector>
#include <fmt/format.h>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "OnlineLibrary/RomM.h"
#include "OnlineLibrary/SteamGridDB.h"
#include "common/file_util.h"
#include "core/frame_online_http.h"

namespace Core::Covers {

namespace {

constexpr const char* kRomMFile = "RomM.key";
constexpr const char* kGridFile = "SteamGridDB.key";
constexpr std::size_t kMaxFile = 4096; ///< a bigger file is no login

/// A whole file or none, that only the player can read from its first byte on.
bool WritePrivate(const std::string& dir, const std::string& name, const std::string& text) {
    if (!FileUtil::CreateFullPath(dir)) {
        return false;
    }
    const std::string path = dir + name;
    const std::string part = path + ".part";
#ifdef _WIN32 // the user folder's own rights
    if (FileUtil::WriteStringToFile(false, part, text) != text.size()) {
        FileUtil::Delete(part);
        return false;
    }
    FileUtil::Delete(path); // it renames over nothing
#else
    ::chmod(dir.c_str(), 0700);
    ::unlink(part.c_str());
    const int fd = ::open(part.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) {
        return false;
    }
    std::size_t done = 0;
    while (done < text.size()) {
        const ssize_t n = ::write(fd, text.data() + done, text.size() - done);
        if (n <= 0) {
            break;
        }
        done += static_cast<std::size_t>(n);
    }
    if (::close(fd) != 0 || done != text.size()) {
        ::unlink(part.c_str());
        return false;
    }
#endif
    if (!FileUtil::Rename(part, path)) {
        FileUtil::Delete(part);
        return false;
    }
    return true;
}

std::string ReadPrivate(const std::string& path) {
    std::string text;
    if (!FileUtil::Exists(path) || FileUtil::GetSize(path) > kMaxFile) {
        return text;
    }
#ifndef _WIN32
    ::chmod(path.c_str(), 0600); // one the player copied here
#endif
    FileUtil::ReadFileToString(false, path, text);
    return text;
}

std::string Trimmed(const std::string& text) {
    constexpr const char* kSpace = " \t\r\n";
    const std::size_t begin = text.find_first_not_of(kSpace);
    return begin == std::string::npos
               ? std::string{}
               : text.substr(begin, text.find_last_not_of(kSpace) - begin + 1);
}

std::string MakeDevice() {
    std::random_device random;
    std::string name = "azaharvr-";
    for (int i = 0; i < 4; i++) {
        name += fmt::format("{:08x}", static_cast<std::uint32_t>(random()));
    }
    return name;
}

} // namespace

Logins::Logins(std::string dir_) : dir{std::move(dir_)} {
#ifndef _WIN32
    if (FileUtil::Exists(dir)) {
        ::chmod(dir.c_str(), 0700);
    }
#endif
    std::array<std::string, 3> lines;
    std::string text = ReadPrivate(dir + kRomMFile);
    for (std::string& line : lines) {
        const std::size_t end = text.find('\n');
        line = Trimmed(text.substr(0, end));
        text = end == std::string::npos ? std::string{} : text.substr(end + 1);
    }
    romm.device = lines[2].empty() ? MakeDevice() : lines[2];
    if (const auto server = CheckServer(lines[0])) {
        romm.server = server.value();
        romm.token = lines[1];
        romm_state = romm.token.empty() ? LoginState::NoToken : LoginState::Saved;
    }
    grid_key = Trimmed(ReadPrivate(dir + kGridFile));
    if (!CheckGridKey(grid_key)) {
        grid_key.clear();
    }
    grid_state = grid_key.empty() ? LoginState::None : LoginState::Saved;
}

RomMLogin Logins::RomM() const {
    std::scoped_lock lock{mutex};
    return romm;
}

std::string Logins::GridKey() const {
    std::scoped_lock lock{mutex};
    return grid_key;
}

LoginState Logins::RomMState() const {
    std::scoped_lock lock{mutex};
    return romm_state;
}

LoginState Logins::GridState() const {
    std::scoped_lock lock{mutex};
    return grid_state;
}

std::uint32_t Logins::RomMSerial() const {
    std::scoped_lock lock{mutex};
    return romm_serial;
}

std::uint32_t Logins::GridSerial() const {
    std::scoped_lock lock{mutex};
    return grid_serial;
}

bool Logins::SetRomM(const std::string& server, const std::string& token) {
    {
        std::scoped_lock lock{mutex};
        const std::string kept = server.empty() ? std::string{} : token;
        if (!WritePrivate(dir, kRomMFile, server + '\n' + kept + '\n' + romm.device + '\n')) {
            return false;
        }
        romm.server = server;
        romm.token = kept;
        romm_state = server.empty() ? LoginState::None
                     : kept.empty() ? LoginState::NoToken
                                    : LoginState::Saved;
        romm_serial++;
    }
    Changed();
    return true;
}

bool Logins::SetGridKey(const std::string& key) {
    {
        std::scoped_lock lock{mutex};
        const std::string path = dir + kGridFile;
        if (key.empty() ? FileUtil::Exists(path) && !FileUtil::Delete(path)
                        : !WritePrivate(dir, kGridFile, key)) {
            return false;
        }
        grid_key = key;
        grid_state = key.empty() ? LoginState::None : LoginState::Saved;
        grid_serial++;
    }
    Changed();
    return true;
}

void Logins::AnswerRomM(std::uint32_t serial, bool accepted) {
    {
        std::scoped_lock lock{mutex};
        const LoginState now = accepted ? LoginState::Accepted : LoginState::Refused;
        if (serial != romm_serial || romm.token.empty() || romm_state == now) {
            return;
        }
        romm_state = now;
    }
    Changed();
}

void Logins::AnswerGrid(std::uint32_t serial, bool accepted) {
    {
        std::scoped_lock lock{mutex};
        const LoginState now = accepted ? LoginState::Accepted : LoginState::Refused;
        if (serial != grid_serial || grid_key.empty() || grid_state == now) {
            return;
        }
        grid_state = now;
    }
    Changed();
}

void Logins::OnChange(std::function<void()> changed_) {
    std::scoped_lock lock{mutex};
    changed = std::move(changed_);
}

void Logins::Changed() {
    std::function<void()> call;
    {
        std::scoped_lock lock{mutex};
        call = changed;
    }
    if (call) {
        call();
    }
}

OnlineLibrary::Result<std::string> CheckServer(const std::string& typed) {
    return OnlineLibrary::NormalizeServerUrl(
        typed, {.allow_plain_http = Online::IsLoopback(Trimmed(typed))});
}

std::string ServerName(const std::string& server) {
    const std::size_t scheme = server.find("://");
    return scheme == std::string::npos ? server : server.substr(scheme + 3);
}

bool CheckGridKey(const std::string& key) {
    return OnlineLibrary::SteamGridDB::Client::Create(key, {}).ok();
}

SignInResult SignInToRomM(const std::string& server, const std::string& device,
                          const SignInIo& io) {
    using OnlineLibrary::ErrorCode;
    namespace RomM = OnlineLibrary::RomM;
    const auto failed = [](ErrorCode code) {
        return SignInResult{
            code == ErrorCode::Cancelled ? SignInEnd::Cancelled : SignInEnd::Failed, code, {}};
    };
    auto client =
        RomM::Client::Create(server, io.http, {.allow_plain_http = Online::IsLoopback(server)});
    if (!client) {
        return failed(client.error().code);
    }
    RomM::DeviceInfo info;
    info.client_device_identifier = device;
    info.name = "Azahar VR";
    info.client = "azahar-vr";
    const auto start =
        client.value().StartDeviceAuth(info, {"me.read", "platforms.read", "roms.read"});
    if (!start) {
        return failed(start.error().code);
    }
    const std::string& page = start.value().verification_url;
    io.show(page.substr(0, page.find('?')), start.value().user_code);

    std::uint32_t interval = start.value().interval;
    int unanswered = 0;
    for (std::uint32_t waited = 0; waited < start.value().expires_in; waited += interval) {
        if (!io.wait(std::chrono::seconds(interval))) {
            return {SignInEnd::Cancelled, ErrorCode::Cancelled, {}};
        }
        const auto poll = client.value().PollDeviceAuth(start.value().device_code, interval);
        if (!poll) {
            // The player may be a while at it: one lost answer is not the end
            if (poll.error().code == ErrorCode::NoConnection && ++unanswered < 5) {
                continue;
            }
            return failed(poll.error().code);
        }
        unanswered = 0;
        interval = poll.value().interval;
        switch (poll.value().state) {
        case RomM::DevicePollState::Pending:
        case RomM::DevicePollState::SlowDown:
            break;
        case RomM::DevicePollState::Denied:
            return {SignInEnd::Denied, {}, {}};
        case RomM::DevicePollState::Expired:
            return {SignInEnd::Expired, {}, {}};
        case RomM::DevicePollState::Approved: {
            // Signed in is what the server says to the token itself
            const std::string& token = poll.value().token.access_token;
            if (const auto set = client.value().SetToken(token); !set) {
                return failed(set.error().code);
            }
            if (const auto check = client.value().CheckToken(); !check) {
                return failed(check.error().code);
            }
            return {SignInEnd::SignedIn, {}, token};
        }
        }
    }
    return {SignInEnd::Expired, {}, {}};
}

} // namespace Core::Covers
