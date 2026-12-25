// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// A cover from the first site that has it: the player's own RomM server (when signed in), then
// libretro-thumbnails (core/frame_covers.h), then SteamGridDB (with the player's own key). A site
// that fails (no answer, a login it refuses, a limit) is left alone for the rest of the run; the
// others go on. The token goes to the player's server alone, the key to SteamGridDB's API alone.

#pragma once

#include <cstdint>
#include <ctime>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "OnlineLibrary/RomM.h"
#include "core/frame_covers.h"

namespace Core::Covers {

class Logins;

/// The console of a RomM platform (its slug), none for the ones that are not ours.
std::optional<Common::GameSystem> SystemOfSlug(std::string_view slug);

/// A game of a RomM server, as it is matched.
struct ServerGame {
    std::string file;     ///< its file's name without extension, tags kept (a folder's: all of it)
    std::string file_key; ///< their titles, normalised ("" none)
    std::string name_key;
    std::string cover; ///< its address on the server ("" none)
};
ServerGame MakeServerGame(const OnlineLibrary::RomM::Rom& rom);
/// The server's game of a file named `stem`: the one of that name, else the only one of its title.
/// None when two could be it.
const ServerGame* MatchServerGame(const std::vector<ServerGame>& games, std::string_view stem);

/// A file's name as SteamGridDB is asked for it: "Legend of Zelda, The - A Link (USA)" is
/// "The Legend of Zelda - A Link".
std::string SearchTitle(std::string_view stem);

/// One thread's.
class Sources {
public:
    using IsImage = std::function<bool(const std::string& bytes)>;
    /// `logins` may be null: libretro-thumbnails alone.
    Sources(Library& library, Logins* logins, Get get, OnlineLibrary::HttpFn http,
            IsImage is_image);

    /// The player asked for a download: the sites that failed are asked again, and the server's
    /// games are listed again.
    void NewRun();

    struct Answer {
        Outcome outcome = Outcome::NotThere; ///< Stop: no site is left to ask
        Sites failed;                        ///< the ones that failed, now or before in this run
    };
    /// Looks for the picture and keeps it. The logins are read for each: a new one counts at once.
    Answer Download(const Game& game, Art art, std::time_t now);

private:
    struct RomM {
        bool stopped = false;
        std::optional<OnlineLibrary::RomM::Client> client;
        std::string token;
        std::optional<std::vector<OnlineLibrary::RomM::Platform>> platforms;
        std::map<Common::GameSystem, std::vector<ServerGame>> games; ///< listed in this run
    };

    void ReadLogins();
    Outcome FromRomM(const Game& game, std::time_t now);
    Outcome FromGrid(const Game& game, std::time_t now);
    /// The server's games of a system, listed once; null when that failed.
    const std::vector<ServerGame>* ServerGames(Common::GameSystem system);
    Outcome RomMFailed(OnlineLibrary::ErrorCode code);
    Outcome GridFailed(OnlineLibrary::ErrorCode code);

    Library& library;
    Logins* logins;
    Get get;
    OnlineLibrary::HttpFn http;
    IsImage is_image;

    RomM romm;
    std::uint32_t romm_serial = 0, grid_serial = 0;
    bool libretro_stopped = false, grid_stopped = false;
};

} // namespace Core::Covers
