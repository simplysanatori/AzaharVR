// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// Covers from the player's RomM server, libretro-thumbnails and SteamGridDB
// (core/frame_cover_sources.h), against fake servers: no network.

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>
#include <catch2/catch_test_macros.hpp>
#include <fmt/format.h>

#include "OnlineLibrary/RomM.h"
#include "core/frame_cover_logins.h"
#include "core/frame_cover_sources.h"
#include "core/frame_online_http.h"

using namespace Core::Covers;
using Common::GameSystem;
using OnlineLibrary::HttpRequest;
using OnlineLibrary::HttpResponse;
using OnlineLibrary::TransportFailure;
namespace fs = std::filesystem;

namespace {

const std::string kPng = std::string("\x89PNG\r\n\x1a\n", 8) + "rest of a png";
const std::string kToken = "rmm_test_token_0123";
const std::string kKey = "0123456789abcdef0123456789abcdef";
const std::string kServer = "https://romm.example";

struct Folder {
    fs::path dir =
        fs::temp_directory_path() / ("azaharvr-sources-test-" + std::to_string(std::time(nullptr)) +
                                     "-" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
    ~Folder() {
        fs::remove_all(dir);
    }
    std::string Path(const char* name) const {
        return (dir / name).string() + "/";
    }
};

HttpResponse Reply(int status, std::string body = {}) {
    HttpResponse r;
    r.status = status;
    r.body = std::move(body);
    return r;
}

struct FakeGame {
    std::string file, name, cover, outside;
};

/// The three sites, and what each was asked.
struct World {
    std::map<std::string, std::vector<FakeGame>> platforms; ///< by slug
    std::map<std::string, HttpResponse> romm_pictures;      ///< by path; else a PNG
    int romm_status = 200;                                  ///< of its API
    bool romm_gone = false, grid_gone = false, github_gone = false;
    int grid_status = 200;
    std::vector<std::string> grid_games; ///< the names it knows
    std::vector<std::string> github;     ///< the names it has
    HttpResponse grid_picture = Reply(200, kPng);
    std::vector<std::string> romm_asked, grid_asked, github_asked, elsewhere;
    bool token_ok = true; ///< the token went to the server alone, the key to the API alone

    static HttpResponse Gone() {
        HttpResponse r;
        r.failure = TransportFailure::NoConnection;
        return r;
    }

    HttpResponse RomM(const std::string& path) {
        if (romm_gone) {
            return Gone();
        }
        if (path.starts_with("/api/") && romm_status != 200) {
            return Reply(romm_status, "{}");
        }
        if (path == "/api/platforms") {
            std::string out;
            int id = 0;
            for (const auto& [slug, games] : platforms) {
                out +=
                    fmt::format(R"({}{{"id":{},"slug":"{}"}})", out.empty() ? "" : ",", ++id, slug);
            }
            return Reply(200, "[" + out + "]");
        }
        if (path.starts_with("/api/roms?")) {
            const auto number = [&path](const std::string& key) {
                return std::atoi(path.c_str() + path.find(key) + key.size());
            };
            const int platform = number("platform_ids="), offset = number("offset="),
                      limit = number("limit=");
            const auto& games = std::next(platforms.begin(), platform - 1)->second;
            std::string out;
            for (int i = offset; i < std::min<int>(offset + limit, static_cast<int>(games.size()));
                 i++) {
                const FakeGame& g = games[static_cast<std::size_t>(i)];
                out += fmt::format(
                    R"({}{{"id":{},"platform_id":{},"fs_name":"{}","name":"{}","path_cover_large":"{}","url_cover":"{}"}})",
                    out.empty() ? "" : ",", platform * 10000 + i, platform, g.file, g.name, g.cover,
                    g.outside);
            }
            return Reply(200, fmt::format(R"({{"total":{},"items":[{}]}})", games.size(), out));
        }
        const auto it = romm_pictures.find(path);
        return it != romm_pictures.end() ? it->second : Reply(200, kPng + "romm");
    }

    HttpResponse GridApi(const std::string& path) {
        if (grid_gone) {
            return Gone();
        }
        if (grid_status != 200) {
            return Reply(grid_status, "{}");
        }
        if (path.starts_with("/api/v2/search/")) {
            std::string out;
            for (std::size_t i = 0; i < grid_games.size(); i++) {
                out += fmt::format(R"({}{{"id":{},"name":"{}"}})", i == 0 ? "" : ",", i + 1,
                                   grid_games[i]);
            }
            return Reply(200, R"({"success":true,"data":[)" + out + "]}");
        }
        return Reply(200, R"({"success":true,"data":[{"id":7,"url":)"
                          R"("https://cdn2.steamgriddb.com/grid/x.png","mime":"image/png",)"
                          R"("width":600,"height":900,"nsfw":false,"humor":false,)"
                          R"("style":"alternate"}]})");
    }

    OnlineLibrary::HttpFn Http() {
        return [this](const HttpRequest& request) {
            const std::string origin = OnlineLibrary::UrlOrigin(request.url);
            const std::string path = request.url.substr(origin.size());
            const std::string auth = OnlineLibrary::FindHeader(request.headers, "Authorization");
            token_ok &= request.url.find(kToken) == std::string::npos &&
                        request.url.find(kKey) == std::string::npos;
            if (origin == kServer) {
                romm_asked.push_back(path);
                token_ok &= auth == "Bearer " + kToken;
                return RomM(path);
            }
            if (origin == "https://www.steamgriddb.com") {
                grid_asked.push_back(path);
                token_ok &= auth == "Bearer " + kKey;
                return GridApi(path);
            }
            token_ok &= auth.empty();
            if (origin == "https://cdn2.steamgriddb.com") {
                grid_asked.push_back(path);
                return grid_picture;
            }
            elsewhere.push_back(request.url);
            return Reply(200, kPng);
        };
    }

    Get GitHub() {
        return [this](const std::string& host, const std::string& path, std::size_t) {
            github_asked.push_back(host + path);
            Cheats::Online::RawReply r;
            if (github_gone) {
                r.error = "Could not establish connection";
                return r;
            }
            r.status = 404;
            for (const std::string& name : github) {
                if (path == SourceForName(GameSystem::GBA, name, Art::Box)->path ||
                    path == SourceForName(GameSystem::GBA, name, Art::Title)->path) {
                    r.status = 200;
                    r.body = kPng + "github";
                }
            }
            return r;
        };
    }
};

/// A player with the logins given.
struct Player {
    Folder folder;
    World world;
    Library library{folder.Path("covers")};
    Logins logins{folder.Path("online")};
    Sources sources{library, &logins, world.GitHub(), world.Http(), [](const std::string& bytes) {
                        return bytes.find("broken") == std::string::npos;
                    }};

    Player(bool romm, bool grid) {
        if (romm) {
            REQUIRE(logins.SetRomM(kServer, kToken));
        }
        if (grid) {
            REQUIRE(logins.SetGridKey(kKey));
        }
        Allow();
    }
    /// As FrameGames does after a change.
    void Allow() {
        library.SetLogins(Usable(logins.RomMState()), Usable(logins.GridState()));
    }
    Sources::Answer Ask(const Game& game, Art art = Art::Box, std::time_t now = 1000) {
        const auto answer = sources.Download(game, art, now);
        Allow();
        return answer;
    }
};

const Game kA{GameSystem::GBA, 0x1, "Game A (USA)"};
const Game kB{GameSystem::GBA, 0x2, "Game B (USA)"};
const Game kC{GameSystem::GBA, 0x3, "Game C (USA)"};

std::vector<ServerGame> Games(const std::vector<std::pair<std::string, std::string>>& names) {
    std::vector<ServerGame> out;
    for (const auto& [file, name] : names) {
        OnlineLibrary::RomM::Rom rom;
        rom.fs_name = file;
        rom.name = name;
        out.push_back(MakeServerGame(rom));
    }
    return out;
}

/// The file of the server's game it matched, "" none.
std::string Matched(const std::vector<ServerGame>& games, std::string_view stem) {
    const ServerGame* const match = MatchServerGame(games, stem);
    return match != nullptr ? match->file : std::string{};
}

} // namespace

TEST_CASE("Cover sources: a RomM platform's console", "[covers][romm]") {
    CHECK(SystemOfSlug("3ds") == GameSystem::N3DS);
    CHECK(SystemOfSlug("new-nintendo-3ds") == GameSystem::N3DS);
    CHECK(SystemOfSlug("nds") == GameSystem::DS);
    CHECK(SystemOfSlug("nintendo-dsi") == GameSystem::DS);
    CHECK(SystemOfSlug("gba") == GameSystem::GBA);
    CHECK(SystemOfSlug("gb") == GameSystem::GB);
    CHECK(SystemOfSlug("gbc") == GameSystem::GBC);
    CHECK_FALSE(SystemOfSlug("snes"));
    CHECK_FALSE(SystemOfSlug(""));
}

TEST_CASE("Cover sources: which of the server's games it is", "[covers][romm]") {
    const auto games = Games({{"Game A (USA).gba", "Game A"},
                              {"Game A (Europe).gba", "Game A"},
                              {"Legend of Game, The - Part 2 (USA).gba.zip", "Something Else"},
                              {"glf.nds", "Golf: The Game"},
                              {"Twice (USA).gba", "Twice"},
                              {"Twice (USA).zip", "Twice"},
                              {"5400 - Numbered (Japan).nds", "5400 - Numbered"},
                              {"\xE3\x82\xBC\xE3\x83\xAB\xE3\x83\x80 30.gba", ""}});
    CHECK(Matched(games, "Game A (USA)") == "Game A (USA)"); // its own name wins
    CHECK(Matched(games, "Game A (Japan)").empty());         // two of its title
    CHECK(Matched(games, "The Legend of Game - Part 2") == "Legend of Game, The - Part 2 (USA)");
    CHECK(Matched(games, "Golf - The Game (USA)") == "glf"); // by the server's name for it
    CHECK(Matched(games, "Twice (USA)").empty());            // two files of one name
    CHECK(Matched(games, "Numbered") == "5400 - Numbered (Japan)");
    CHECK(Matched(games, "Game").empty());
    CHECK(Matched(games, "Game A Deluxe").empty()); // a hack never gets its base game's
    CHECK(Matched(games, "30").empty());            // only the digits are the same
    CHECK(Matched(games, "\xE3\x82\xBC\xE3\x83\xAB\xE3\x83\x80 30 (Japan)").size() > 2);
    CHECK(Matched(games, "").empty());
    CHECK(Matched({}, "Game A (USA)").empty());

    OnlineLibrary::RomM::Rom folder; // several files: a folder's name has no extension
    folder.fs_name = "Game v1.1";
    folder.multi_file = true;
    CHECK(MakeServerGame(folder).file == "Game v1.1");
}

TEST_CASE("Cover sources: the title SteamGridDB is asked for", "[covers][steamgriddb]") {
    CHECK(SearchTitle("Legend of Zelda, The - A Link to the Past (USA)") ==
          "The Legend of Zelda - A Link to the Past");
    CHECK(SearchTitle("Final Fantasy Legend, The (USA) [!]") == "The Final Fantasy Legend");
    CHECK(SearchTitle("5400 - Ni no Kuni (Japan)") == "Ni no Kuni");
    CHECK(SearchTitle("1942 (USA)") == "1942");
    CHECK(SearchTitle("Kid_Icarus_Uprising") == "Kid Icarus Uprising");
    CHECK(SearchTitle("Rock, Theory (USA)") == "Rock, Theory");
    CHECK(SearchTitle("(USA)").empty());
}

TEST_CASE("Cover sources: the order", "[covers]") {
    Player p(true, true);
    p.world.platforms = {{"gba", {{"Game A (USA).gba", "Game A", "/assets/a.png?ts=2026 01", ""}}},
                         {"snes", {{"Game B (USA).sfc", "Game B", "/assets/no.png", ""}}}};
    p.world.github = {"Game A (USA)", "Game B (USA)"};
    p.world.grid_games = {"Game A", "Game B", "Game C"};

    CHECK(p.library.Asked(kA, Art::Box, 1000) == Sites{true, true, true});
    CHECK(p.Ask(kA).outcome == Outcome::Got); // the server's
    CHECK(p.library.Shown(kA).find("/romm/gba/") != std::string::npos);
    CHECK(p.world.github_asked.empty());
    CHECK(p.world.grid_asked.empty());
    CHECK(p.logins.RomMState() == LoginState::Accepted);

    CHECK(p.Ask(kB).outcome == Outcome::Got); // not there: libretro's
    CHECK(p.library.Shown(kB).find("/libretro-thumbnails/gba/") != std::string::npos);
    CHECK(p.world.grid_asked.empty());

    CHECK(p.Ask(kC).outcome == Outcome::Got); // in neither
    CHECK(p.library.Shown(kC).find("/steamgriddb/gba/") != std::string::npos);
    CHECK(p.logins.GridState() == LoginState::Accepted);
    CHECK(p.world.token_ok);

    // Each platform was listed once, and only the console's
    CHECK(std::count(p.world.romm_asked.begin(), p.world.romm_asked.end(), "/api/platforms") == 1);
    CHECK(std::count_if(p.world.romm_asked.begin(), p.world.romm_asked.end(),
                        [](const std::string& s) { return s.starts_with("/api/roms"); }) == 1);

    // There already: nobody is asked
    const auto before = p.world.romm_asked.size();
    CHECK(p.Ask(kA).outcome == Outcome::Got);
    CHECK_FALSE(p.library.Wanted(kA, 1000));
    CHECK(p.world.romm_asked.size() == before);

    // The other pictures are libretro's alone
    const auto grid = p.world.grid_asked.size();
    CHECK(p.library.Asked(kA, Art::Title, 1000) == Sites{false, true, false});
    CHECK(p.Ask(kC, Art::Title).outcome == Outcome::NotThere);
    CHECK(p.Ask(kA, Art::Title).outcome == Outcome::Got);
    CHECK(p.world.romm_asked.size() == before);
    CHECK(p.world.grid_asked.size() == grid);
}

TEST_CASE("Cover sources: without logins as before", "[covers]") {
    Player p(false, false);
    p.world.github = {"Game A (USA)"};
    CHECK(p.library.Asked(kA, Art::Box, 1000) == Sites{false, true, false});
    CHECK(p.Ask(kA).outcome == Outcome::Got);
    CHECK(p.Ask(kB).outcome == Outcome::NotThere);
    CHECK(p.world.romm_asked.empty());
    CHECK(p.world.grid_asked.empty());
    CHECK_FALSE(p.library.Wanted(kB, 1000));

    // A server without a sign-in is not asked either
    REQUIRE(p.logins.SetRomM(kServer, {}));
    p.Allow();
    CHECK(p.library.Asked(kC, Art::Box, 1000) == Sites{false, true, false});
}

TEST_CASE("Cover sources: the player's choices", "[covers]") {
    Player p(true, true);
    p.world.platforms = {{"gba", {{"Game A (USA).gba", "Game A", "/assets/a.png", ""}}}};
    p.library.Choose(kA, Choice::None);
    CHECK_FALSE(p.library.Wanted(kA, 1000));
    p.library.Choose(kA, Choice::Title);
    CHECK_FALSE(p.library.Wanted(kA, 1000));
    CHECK(p.library.SetOwn(kA, kPng).empty());
    CHECK_FALSE(p.library.Wanted(kA, 1000));
    CHECK(p.library.StoreBox(Site::RomM, kA, kPng));
    CHECK(p.library.Shown(kA).find("/own/") != std::string::npos);
    p.library.Choose(kA, Choice::Automatic);
    CHECK(p.library.Shown(kA).find("/romm/") != std::string::npos);
}

TEST_CASE("Cover sources: one that fails stops alone", "[covers]") {
    Player p(true, true);
    p.world.platforms = {{"gba", {{"Game A (USA).gba", "Game A", "/assets/a.png", ""}}}};
    p.world.github = {"Game A (USA)", "Game B (USA)", "Game C (USA)"};
    p.world.grid_games = {"Game C"};

    SECTION("the server does not answer") {
        p.world.romm_gone = true;
        CHECK(p.Ask(kA).outcome == Outcome::Got); // from the next
        CHECK(p.Ask(kB).outcome == Outcome::Got);
        CHECK(p.world.romm_asked.size() == 1); // once in this run
        CHECK(p.logins.RomMState() == LoginState::Saved);
        CHECK(p.library.Asked(kC, Art::Box, 1000).romm); // nothing is noted as missing there
        p.world.romm_gone = false;
        p.sources.NewRun();
        p.world.github.clear();
        CHECK(p.Ask(kC).outcome == Outcome::Got);
        CHECK(p.world.romm_asked.size() > 1);
    }
    SECTION("the server refuses the token") {
        p.world.romm_status = 401;
        const auto answer = p.Ask(kA);
        CHECK(answer.outcome == Outcome::Got);
        CHECK(answer.failed == Sites{true, false, false});
        CHECK(p.logins.RomMState() == LoginState::Refused);
        CHECK_FALSE(p.library.Asked(kB, Art::Box, 1000).romm);
    }
    SECTION("a limit in the middle of the pictures") {
        p.world.romm_pictures["/assets/a.png"] = Reply(429);
        CHECK(p.Ask(kA).outcome == Outcome::Got);
        const auto asked = p.world.romm_asked.size();
        CHECK(p.Ask(kB).outcome == Outcome::Got);
        CHECK(p.world.romm_asked.size() == asked);
        CHECK(p.logins.RomMState() == LoginState::Accepted);
    }
    SECTION("GitHub") {
        p.world.github_gone = true;
        const auto answer = p.Ask(kC);
        CHECK(answer.outcome == Outcome::Got); // SteamGridDB's
        CHECK(answer.failed == Sites{false, true, false});
        CHECK(p.Ask(kB).outcome == Outcome::Failed); // the others go on
        CHECK(p.world.github_asked.size() == 1);
    }
    SECTION("a wrong key") {
        p.world.grid_status = 401;
        p.world.github.clear();
        const auto answer = p.Ask(kC);
        CHECK(answer.failed == Sites{false, false, true});
        CHECK(p.logins.GridState() == LoginState::Refused);
        CHECK(p.Ask(kB).outcome == Outcome::NotThere);
        CHECK(p.world.grid_asked.size() == 1);
        // Another key is asked with at once
        REQUIRE(p.logins.SetGridKey(kKey));
        p.world.grid_status = 200;
        p.Allow();
        CHECK(p.Ask(kC).outcome == Outcome::Got);
    }
    SECTION("all of them") {
        p.world.romm_gone = p.world.github_gone = p.world.grid_gone = true;
        const auto answer = p.Ask(kA);
        CHECK(answer.outcome == Outcome::Stop);
        CHECK(answer.failed == Sites{true, true, true});
        CHECK(p.Ask(kB).outcome == Outcome::Stop);
        CHECK(p.world.romm_asked.size() + p.world.github_asked.size() + p.world.grid_asked.size() ==
              3);
        CHECK(p.library.Wanted(kA, 1000)); // the next time
    }
}

TEST_CASE("Cover sources: each site's own missing list", "[covers]") {
    Player p(true, true);
    p.world.platforms = {{"gba", {}}};
    CHECK(p.Ask(kA).outcome == Outcome::NotThere);
    CHECK_FALSE(p.library.Asked(kA, Art::Box, 1001).Any());
    CHECK_FALSE(p.library.Wanted(kA, 1001));
    CHECK(fs::exists(p.folder.Path("covers") + "romm/missing.txt"));
    CHECK(fs::exists(p.folder.Path("covers") + "steamgriddb/missing.txt"));
    {
        Library next(p.folder.Path("covers")); // the next start
        next.SetLogins(true, true);
        CHECK_FALSE(next.Wanted(kA, 1001));
        CHECK(next.Asked(kA, Art::Box, 1000 + kRetryMissing) == Sites{true, true, true});
        next.ForgetMissing(Site::RomM); // another server
        CHECK(next.Asked(kA, Art::Box, 1001) == Sites{true, false, false});
        CHECK(next.Wanted(kA, 1001));
    }
    Library again(p.folder.Path("covers"));
    again.SetLogins(true, true);
    CHECK(again.Asked(kA, Art::Box, 1001) == Sites{true, false, false}); // kept
    again.SetLogins(false, true);
    CHECK_FALSE(again.Wanted(kA, 1001));

    // Libretro's list from before there was a login does not hide the game from the others
    Player late(false, false);
    CHECK(late.Ask(kA).outcome == Outcome::NotThere);
    CHECK_FALSE(late.library.Wanted(kA, 1001));
    REQUIRE(late.logins.SetGridKey(kKey));
    late.Allow();
    CHECK(late.library.Asked(kA, Art::Box, 1001) == Sites{false, false, true});
    CHECK(late.library.Wanted(kA, 1001));
}

TEST_CASE("Cover sources: the server's pictures", "[covers][romm]") {
    Player p(true, false);
    auto& games = p.world.platforms["gba"];
    const auto ask = [&](const char* cover, const char* outside) {
        games = {{"Game A (USA).gba", "Game A", cover, outside}};
        p.sources.NewRun();
        p.library.ForgetMissing(Site::RomM);
        return p.Ask(kA).outcome;
    };
    // One kept elsewhere is not fetched, and the token goes nowhere else
    CHECK(ask("", "https://images.example/a.png") == Outcome::NotThere);
    CHECK(ask("//images.example/a.png", "") == Outcome::NotThere);
    CHECK(p.world.elsewhere.empty());
    CHECK(ask("", "") == Outcome::NotThere);
    p.world.romm_pictures["/assets/a.png"] = Reply(302);
    CHECK(ask("/assets/a.png", "") == Outcome::Failed); // no redirect is followed
    p.world.romm_pictures["/assets/a.png"] = Reply(404);
    CHECK(ask("/assets/a.png", "") == Outcome::NotThere);
    p.world.romm_pictures["/assets/a.png"] = Reply(200, "RIFF....WEBP");
    CHECK(ask("/assets/a.png", "") == Outcome::NotThere);
    p.world.romm_pictures["/assets/a.png"] = Reply(200, kPng + "broken");
    CHECK(ask("/assets/a.png", "") == Outcome::NotThere);
    CHECK(p.library.Shown(kA).empty());
    p.world.romm_pictures.clear();
    CHECK(ask("/assets/a.png", "https://images.example/a.png") == Outcome::Got);
    CHECK(p.world.token_ok);
    CHECK(p.world.elsewhere.empty());
}

TEST_CASE("Cover sources: a long list in pages", "[covers][romm]") {
    Player p(true, false);
    auto& games = p.world.platforms["gba"];
    for (int i = 0; i < 450; i++) {
        games.push_back({fmt::format("Filler {} (USA).gba", i), "", "", ""});
    }
    games.push_back({"Game A (USA).gba", "Game A", "/assets/a.png", ""});
    CHECK(p.Ask(kA).outcome == Outcome::Got);
    CHECK(p.world.romm_asked.size() == 1 + 3 + 1); // the platforms, three pages, the picture
    CHECK(p.Ask(kB).outcome == Outcome::NotThere);
    CHECK(p.world.romm_asked.size() == 5); // the list is kept for the run
    p.sources.NewRun();
    CHECK(p.Ask(kC).outcome == Outcome::NotThere);
    CHECK(p.world.romm_asked.size() == 9);
}

TEST_CASE("Cover sources: the texts name who is asked", "[covers]") {
    namespace Text = Common::CoverText;
    CHECK(Text::AskBody(1, false, {false, true, false}) ==
          "The cover for 1 game can be downloaded from libretro-thumbnails on GitHub.");
    CHECK(Text::AskBody(3, true, {true, true, true}) ==
          "Covers for the 3 games found can be downloaded from RomM, libretro-thumbnails on GitHub "
          "and SteamGridDB.");
    CHECK(Text::SiteNames({true, false, false}) == "RomM");
    CHECK(Text::SiteNames({false, true, true}) == "libretro-thumbnails on GitHub and SteamGridDB");
    CHECK(Text::SettingTip(false, false).ends_with("from libretro-thumbnails on GitHub."));
}

// Not in a normal run (hidden): a real server, read only. AZAHARVR_TEST_ROMM is its address,
// AZAHARVR_TEST_ROMM_TOKEN a file with a device sign-in's answer ("access_token"). Neither is
// printed.
TEST_CASE("Cover sources: a real RomM server", "[.romm-live]") {
    const char* const server = std::getenv("AZAHARVR_TEST_ROMM");
    const char* const file = std::getenv("AZAHARVR_TEST_ROMM_TOKEN");
    if (server == nullptr || file == nullptr) {
        SKIP("no server given");
    }
    std::ifstream in(file);
    const std::string json{std::istreambuf_iterator<char>(in), {}};
    const std::size_t key = json.find("\"access_token\"");
    const std::size_t begin = key == std::string::npos ? key : json.find('"', key + 14);
    REQUIRE(begin != std::string::npos);
    const std::string token = json.substr(begin + 1, json.find('"', begin + 1) - begin - 1);

    const auto http = Core::Online::MakeHttp({});
    auto client = OnlineLibrary::RomM::Client::Create(server, http, {.allow_plain_http = true});
    REQUIRE(client.ok());
    REQUIRE(client.value().SetToken(token).ok());
    const auto platforms = client.value().ListPlatforms();
    REQUIRE(platforms.ok());

    Folder folder;
    Library library(folder.Path("covers"));
    Logins logins(folder.Path("online"));
    REQUIRE(logins.SetRomM(server, token));
    library.SetLogins(true, false);
    Sources sources(
        library, &logins,
        [](const std::string&, const std::string&, std::size_t) {
            Cheats::Online::RawReply none; // this server alone
            none.status = 404;
            return none;
        },
        http, [](const std::string&) { return true; });
    int got = 0, asked = 0;
    for (const auto& platform : platforms.value()) {
        const auto system = SystemOfSlug(platform.slug);
        if (!system) {
            continue;
        }
        const auto page = client.value().ListRoms(
            {.platform_id = platform.id, .search = {}, .limit = 3, .offset = 0});
        REQUIRE(page.ok());
        for (const auto& rom : page.value().items) {
            const Game game{*system, static_cast<std::uint64_t>(rom.id), MakeServerGame(rom).file};
            const auto answer = sources.Download(game, Art::Box, 1000);
            fmt::print("{}: {}: {}\n", platform.slug, game.stem,
                       answer.outcome == Outcome::Got ? "got" : "not there or failed");
            CHECK_FALSE(answer.failed.Any());
            asked++;
            got += answer.outcome == Outcome::Got ? 1 : 0;
        }
    }
    fmt::print("{} covers of {} games\n", got, asked);
    CHECK(got > 0);
    CHECK(logins.RomMState() == LoginState::Accepted);
}
