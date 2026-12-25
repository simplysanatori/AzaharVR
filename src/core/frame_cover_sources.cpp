// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#include "core/frame_cover_sources.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <set>
#include <utility>

#include "OnlineLibrary/SteamGridDB.h"
#include "common/logging/log.h"
#include "core/frame_cover_logins.h"
#include "core/frame_online_http.h"

namespace Core::Covers {

namespace {

using OnlineLibrary::ErrorCode;
namespace Api = OnlineLibrary::RomM;

constexpr std::uint32_t kPage = 200;
constexpr std::uint32_t kMaxServerGames = 50000; ///< of a platform: a list without end

std::string Lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

/// A server's file name as FrameGames names ours: no extension, and none of a ROM in a zip.
std::string StemOfFile(const std::string& file) {
    std::string stem = file.substr(0, file.rfind('.'));
    static constexpr std::array<std::string_view, 6> kRoms{".gba", ".gb",  ".gbc",
                                                           ".nds", ".dsi", ".srl"};
    const std::size_t dot = stem.rfind('.');
    if (dot != std::string::npos &&
        std::find(kRoms.begin(), kRoms.end(), Lower(stem.substr(dot))) != kRoms.end()) {
        stem.resize(dot);
    }
    return stem;
}

/// TitleKey, with the letters it leaves out: two Japanese titles are not the same because both have
/// the number 3 in them. "" for a title too short to tell.
std::string MatchKey(std::string_view name) {
    std::string key = TitleKey(name);
    std::string others;
    const std::string_view title = name.substr(0, name.find_first_of("(["));
    for (std::size_t i = 0; i < title.size(); i++) {
        const auto at = [&title](std::size_t n) {
            return n < title.size() ? static_cast<unsigned char>(title[n]) : 0;
        };
        const unsigned char c = at(i);
        if (c < 0x80) {
            continue;
        }
        if (c == 0xC3 && at(i + 1) >= 0xA8 && at(i + 1) <= 0xAB) { // é è ê ë: TitleKey's e
            i++;
        } else if (c == 0xE2 && (at(i + 1) == 0x80 || at(i + 1) == 0x81)) { // – ’ …
            i += 2;
        } else if (c == 0xE2 && at(i + 1) == 0x84 && at(i + 2) == 0xA2) { // ™
            i += 2;
        } else if (c == 0xC2 && at(i + 1) == 0xAE) { // ®
            i++;
        } else {
            others += title[i];
        }
    }
    if (key.size() + others.size() < 2) {
        return {};
    }
    return others.empty() ? key : key + '/' + others;
}

const char* Why(ErrorCode code) {
    switch (code) {
    case ErrorCode::NoConnection:
        return "no answer";
    case ErrorCode::Unauthorized:
    case ErrorCode::Forbidden:
        return "the login was refused";
    case ErrorCode::RateLimited:
        return "too many requests";
    case ErrorCode::Cancelled:
        return "stopped";
    case ErrorCode::Redirect:
        return "a redirect";
    default:
        return "an answer that cannot be used";
    }
}

} // namespace

std::optional<Common::GameSystem> SystemOfSlug(std::string_view slug) {
    using Common::GameSystem;
    static constexpr std::array<std::pair<std::string_view, GameSystem>, 7> kSlugs{{
        {"3ds", GameSystem::N3DS},
        {"new-nintendo-3ds", GameSystem::N3DS},
        {"nds", GameSystem::DS},
        {"nintendo-dsi", GameSystem::DS},
        {"gba", GameSystem::GBA},
        {"gb", GameSystem::GB},
        {"gbc", GameSystem::GBC},
    }};
    for (const auto& [name, system] : kSlugs) {
        if (slug == name) {
            return system;
        }
    }
    return std::nullopt;
}

ServerGame MakeServerGame(const Api::Rom& rom) {
    ServerGame game;
    game.file = rom.multi_file ? rom.fs_name : StemOfFile(rom.fs_name);
    game.file_key = MatchKey(game.file);
    game.name_key = MatchKey(rom.name);
    game.cover = rom.cover_url;
    return game;
}

const ServerGame* MatchServerGame(const std::vector<ServerGame>& games, std::string_view stem) {
    const auto only = [&games](const auto& is) -> std::pair<const ServerGame*, int> {
        const ServerGame* found = nullptr;
        int count = 0;
        for (const ServerGame& game : games) {
            if (is(game)) {
                found = &game;
                count++;
            }
        }
        return {count == 1 ? found : nullptr, count};
    };
    const auto [named, count] = only([&](const ServerGame& game) { return game.file == stem; });
    if (count > 0) {
        return named;
    }
    const std::string key = MatchKey(stem);
    if (key.empty()) {
        return nullptr;
    }
    return only(
               [&](const ServerGame& game) { return game.file_key == key || game.name_key == key; })
        .first;
}

std::string SearchTitle(std::string_view stem) {
    std::string title(stem.substr(0, stem.find_first_of("([")));
    std::replace(title.begin(), title.end(), '_', ' ');
    // "5400 - Ni no Kuni": as TitleKey
    if (const auto dash = title.find(" - "); title.size() > 7 && dash != std::string::npos &&
                                             dash <= 5 &&
                                             std::isdigit(static_cast<unsigned char>(title[0]))) {
        title.erase(0, dash + 3);
    }
    while (title.ends_with(' ')) {
        title.pop_back();
    }
    const std::string lower = Lower(title);
    for (const std::string_view article : {", the", ", a", ", an"}) {
        for (std::size_t at = lower.find(article); at != std::string::npos;
             at = lower.find(article, at + 1)) {
            const std::size_t end = at + article.size();
            if (end != title.size() && lower.compare(end, 3, " - ") != 0) {
                continue;
            }
            return title.substr(at + 2, article.size() - 2) + ' ' + title.substr(0, at) +
                   title.substr(end);
        }
    }
    return title;
}

Sources::Sources(Library& library_, Logins* logins_, Get get_, OnlineLibrary::HttpFn http_,
                 IsImage is_image_)
    : library{library_}, logins{logins_}, get{std::move(get_)}, http{std::move(http_)},
      is_image{std::move(is_image_)} {}

void Sources::NewRun() {
    romm = {};
    libretro_stopped = grid_stopped = false;
}

void Sources::ReadLogins() {
    if (logins == nullptr) {
        return;
    }
    if (const auto serial = logins->RomMSerial(); serial != romm_serial) {
        romm = {};
        romm_serial = serial;
    }
    if (const auto serial = logins->GridSerial(); serial != grid_serial) {
        grid_stopped = false;
        grid_serial = serial;
    }
}

Sources::Answer Sources::Download(const Game& game, Art art, std::time_t now) {
    ReadLogins();
    if (library.Has(game, art)) {
        return {Outcome::Got, {}};
    }
    const Sites asked = library.Asked(game, art, now);
    Answer answer;
    bool failed = false; // for this game alone
    bool left = false;   // a site goes on
    const auto ask = [&](bool wanted, bool& stopped, bool Sites::* site, const auto& from) {
        if (!wanted) {
            return false;
        }
        const Outcome outcome = stopped ? Outcome::Stop : from();
        stopped = outcome == Outcome::Stop;
        left |= !stopped;
        failed |= outcome == Outcome::Failed;
        answer.failed.*site = stopped || outcome == Outcome::Failed;
        return outcome == Outcome::Got;
    };
    if (ask(asked.romm && logins != nullptr, romm.stopped, &Sites::romm,
            [&] { return FromRomM(game, now); }) ||
        ask(asked.libretro, libretro_stopped, &Sites::libretro,
            [&] { return Covers::Download(get, library, game, art, now, is_image); }) ||
        ask(asked.steamgriddb && logins != nullptr, grid_stopped, &Sites::steamgriddb,
            [&] { return FromGrid(game, now); })) {
        answer.outcome = Outcome::Got;
    } else if (answer.failed.Any()) {
        answer.outcome = left ? Outcome::Failed : Outcome::Stop;
    }
    return answer;
}

Outcome Sources::RomMFailed(ErrorCode code) {
    LOG_INFO(Frontend, "Covers: RomM: {}", Why(code));
    if (code == ErrorCode::Unauthorized || code == ErrorCode::Forbidden) {
        logins->AnswerRomM(romm_serial, false);
    }
    return Outcome::Stop;
}

Outcome Sources::GridFailed(ErrorCode code) {
    LOG_INFO(Frontend, "Covers: SteamGridDB: {}", Why(code));
    if (code == ErrorCode::Unauthorized) {
        logins->AnswerGrid(grid_serial, false);
    }
    return Outcome::Stop;
}

const std::vector<ServerGame>* Sources::ServerGames(Common::GameSystem system) {
    if (const auto it = romm.games.find(system); it != romm.games.end()) {
        return &it->second;
    }
    if (!romm.client) {
        const RomMLogin login = logins->RomM();
        auto client = Api::Client::Create(login.server, http,
                                          {.allow_plain_http = Online::IsLoopback(login.server)});
        if (!client) {
            RomMFailed(client.error().code);
            return nullptr;
        }
        if (const auto set = client.value().SetToken(login.token); !set) {
            RomMFailed(ErrorCode::Unauthorized);
            return nullptr;
        }
        romm.client.emplace(std::move(client.value()));
        romm.token = login.token;
    }
    if (!romm.platforms) {
        auto platforms = romm.client->ListPlatforms();
        if (!platforms) {
            RomMFailed(platforms.error().code);
            return nullptr;
        }
        romm.platforms = std::move(platforms.value());
        logins->AnswerRomM(romm_serial, true);
    }
    std::vector<ServerGame> games;
    std::set<std::int64_t> seen; // a page may repeat one of the page before
    for (const Api::Platform& platform : *romm.platforms) {
        if (SystemOfSlug(platform.slug) != system) {
            continue;
        }
        for (std::uint32_t offset = 0; offset < kMaxServerGames;) {
            const auto page = romm.client->ListRoms(
                {.platform_id = platform.id, .search = {}, .limit = kPage, .offset = offset});
            if (!page) { // half a list is none
                RomMFailed(page.error().code);
                return nullptr;
            }
            for (const Api::Rom& rom : page.value().items) {
                if (seen.insert(rom.id).second) {
                    games.push_back(MakeServerGame(rom));
                }
            }
            offset += static_cast<std::uint32_t>(page.value().items.size());
            if (page.value().items.empty() || offset >= page.value().total) {
                break;
            }
        }
    }
    LOG_INFO(Frontend, "Covers: RomM: {} games of a system", games.size());
    return &romm.games.emplace(system, std::move(games)).first->second;
}

Outcome Sources::FromRomM(const Game& game, std::time_t now) {
    const std::vector<ServerGame>* const games = ServerGames(game.system);
    if (games == nullptr) {
        return Outcome::Stop;
    }
    const auto missing = [&] {
        if (logins->RomMSerial() == romm_serial) { // not for another one that came meanwhile
            library.MarkBoxMissing(Site::RomM, game, now);
        }
        return Outcome::NotThere;
    };
    const ServerGame* const match = MatchServerGame(*games, game.stem);
    // A cover kept elsewhere is not the server's own: not asked for, with or without the token
    if (match == nullptr || match->cover.empty() ||
        OnlineLibrary::UrlOrigin(match->cover) !=
            OnlineLibrary::UrlOrigin(romm.client->base_url())) {
        return missing();
    }
    OnlineLibrary::HttpRequest request;
    request.url = match->cover;
    request.headers = {{"Authorization", "Bearer " + romm.token}, {"Accept", "image/*"}};
    request.max_bytes = kMaxOwnBytes;
    const OnlineLibrary::HttpResponse reply = http(request);
    using OnlineLibrary::TransportFailure;
    if (reply.failure == TransportFailure::TooLarge) {
        return missing();
    }
    if (reply.failure != TransportFailure::None) {
        return RomMFailed(reply.failure == TransportFailure::Cancelled ? ErrorCode::Cancelled
                                                                       : ErrorCode::NoConnection);
    }
    switch (reply.status) {
    case 200:
        break;
    case 401:
        return RomMFailed(ErrorCode::Unauthorized);
    case 403:
        return RomMFailed(ErrorCode::Forbidden);
    case 429:
        return RomMFailed(ErrorCode::RateLimited);
    case 404:
        return missing();
    default: // a redirect too: none is followed
        LOG_INFO(Frontend, "Covers: {}: RomM: status {}", game.stem, reply.status);
        return Outcome::Failed;
    }
    if (ImageOf(reply.body) == Image::None || !is_image(reply.body)) {
        return missing();
    }
    return library.StoreBox(Site::RomM, game, reply.body) ? Outcome::Got : Outcome::Failed;
}

Outcome Sources::FromGrid(const Game& game, std::time_t now) {
    namespace Grid = OnlineLibrary::SteamGridDB;
    const auto missing = [&] {
        if (logins->GridSerial() == grid_serial) { // not for another one that came meanwhile
            library.MarkBoxMissing(Site::SteamGridDB, game, now);
        }
        return Outcome::NotThere;
    };
    auto client = Grid::Client::Create(logins->GridKey(), http);
    if (!client) {
        return GridFailed(ErrorCode::Unauthorized);
    }
    const auto found = client.value().FindGame(SearchTitle(game.stem));
    if (!found) {
        return found.error().code == ErrorCode::NotFound ? missing()
                                                         : GridFailed(found.error().code);
    }
    logins->AnswerGrid(grid_serial, true);
    if (!found.value()) {
        return missing();
    }
    const auto grid = client.value().BestGrid(found.value()->id);
    if (!grid) {
        return grid.error().code == ErrorCode::NotFound ? missing() : GridFailed(grid.error().code);
    }
    if (!grid.value()) {
        return missing();
    }
    const auto picture = client.value().DownloadPicture(*grid.value(), kMaxOwnBytes);
    if (!picture) {
        const OnlineLibrary::Error& error = picture.error();
        if (error.code == ErrorCode::NotFound || error.code == ErrorCode::TooLarge ||
            (error.code == ErrorCode::BadResponse && error.http_status == 0)) { // no image
            return missing();
        }
        return error.code == ErrorCode::BadResponse ? Outcome::Failed : GridFailed(error.code);
    }
    if (!is_image(picture.value())) {
        return missing();
    }
    return library.StoreBox(Site::SteamGridDB, game, picture.value()) ? Outcome::Got
                                                                      : Outcome::Failed;
}

} // namespace Core::Covers
