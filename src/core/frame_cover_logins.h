// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// The player's own logins for covers (core/frame_cover_sources.h): their RomM server and their
// SteamGridDB key. Each is in a file of its own that only the player can read, in the user folder's
// online/, never in the settings file, and written as Boto VR writes it, so a copied file works:
//   RomM.key         the server's address, the token, this install's name for the server: a line
//   each SteamGridDB.key  the key
// Nothing here is ever logged.

#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

#include "OnlineLibrary/Common.h"
#include "common/cover_strings.h"

namespace Core::Covers {

struct RomMLogin {
    std::string server; ///< "https://romm.example", "" none
    std::string token;  ///< "" not signed in
    std::string device; ///< this install, for the server: it stays when the server is removed
    bool operator==(const RomMLogin&) const = default;
};

using LoginState = Common::CoverText::Login;
using Common::CoverText::Usable;

/// Any thread.
class Logins {
public:
    /// `dir`: the folder, with a / at its end.
    explicit Logins(std::string dir);

    RomMLogin RomM() const;
    std::string GridKey() const;
    LoginState RomMState() const;
    LoginState GridState() const;
    /// Goes up with each other server, sign-in or key.
    std::uint32_t RomMSerial() const;
    std::uint32_t GridSerial() const;

    /// False: not written, and nothing is changed. An empty server or key removes it.
    bool SetRomM(const std::string& server, const std::string& token);
    bool SetGridKey(const std::string& key);

    /// What the server said to the login of `serial`.
    void AnswerRomM(std::uint32_t serial, bool accepted);
    void AnswerGrid(std::uint32_t serial, bool accepted);

    /// Called after each change, on the thread that made it.
    void OnChange(std::function<void()> changed);

private:
    void Changed();

    std::string dir;
    mutable std::mutex mutex;
    RomMLogin romm;
    std::string grid_key;
    LoginState romm_state = LoginState::None, grid_state = LoginState::None;
    std::uint32_t romm_serial = 0, grid_serial = 0;
    std::function<void()> changed;
};

/// The address as it is kept ("romm.example" is https), or why not: only this machine may be http.
OnlineLibrary::Result<std::string> CheckServer(const std::string& typed);
/// "romm.example" of its address.
std::string ServerName(const std::string& server);
/// Whether it can be a SteamGridDB key by its look.
bool CheckGridKey(const std::string& key);

/// Signing in to a RomM server with its code: shown here, allowed by the player on the server's
/// page.
struct SignInIo {
    OnlineLibrary::HttpFn http;
    /// Waits between two questions; false: cancelled.
    std::function<bool(std::chrono::seconds)> wait;
    std::function<void(const std::string& address, const std::string& code)> show;
};
enum class SignInEnd { SignedIn, Cancelled, Denied, Expired, Failed };
struct SignInResult {
    SignInEnd end = SignInEnd::Failed;
    OnlineLibrary::ErrorCode error{}; ///< Failed: why
    std::string token;                ///< SignedIn: one the server has taken
};
/// Blocks until the player allowed it, refused it, cancelled, or the code ran out.
SignInResult SignInToRomM(const std::string& server, const std::string& device, const SignInIo& io);

} // namespace Core::Covers
