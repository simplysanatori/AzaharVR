// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "citra_qt/frame_alt_mods.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <QApplication>

#include "citra_qt/frame_open_link.h"
#include "common/file_util.h"
#include "common/logging/log.h"
#include "core/cheats/online.h"
#include "core/homebrew/net.h"
#include "core/mods/library.h"
#include "frame_cores/alt_core_host.h"
#include "frame_cores/ds_mods.h"
#include "frame_cores/widescreen.h"
#include "frame_xr/frame_xr.h"
#include "frame_xr/menu/mods_segments.h"

namespace FrameAltMods {

namespace {

namespace Menu = FrameXr::Menu;
namespace Patch = FrameCores::DsMods;
namespace Wide = FrameCores::Widescreen;

constexpr const char* kId = "widescreen";
constexpr const char* kName = "Widescreen (16:10)";
constexpr const char* kAuthor = "TWiLight Menu++ Contributors";
/// As its README and its list of games credit them.
constexpr const char* kNotes =
    "By RadDude McCoolguy, fintogive, KazoWAR, Vague Rant, gamemasterplc, Rocket Robz, "
    "ChampionLeake, DeadSkullzJr, spellboundtriangle, LedyBacer, CheatFreak47, deisuke1234 and "
    "icup321.";

std::uint64_t g_key = 0;  ///< the game of what follows
bool g_listed = false;    ///< Install Mods was opened
bool g_loading = false;   ///< its list is on its way
std::string g_installing; ///< the mod being installed, "" none
std::string g_phase;
std::atomic<bool> g_stop{false}; ///< Cancel was pressed; read on the install's thread
std::string g_failed_id;         ///< the mod whose install failed last, and why
std::string g_failed;
std::map<std::string, Patch::Release> g_releases; ///< by mod: the newest, of this run

struct Game {
    std::uint64_t key = 0;
    std::string code; ///< its game code and its header's CRC16
    std::uint16_t crc16 = 0;
    std::string dir;
    std::string rom;                    ///< the player's file
    std::string bios7;                  ///< the DS's ARM7 BIOS, when the player has it there
    const Wide::Entry* entry = nullptr; ///< the widescreen hack; null: the game has none
    bool running_wide = false;          ///< it is on in this run
    std::vector<Mods::DsEntry> patches; ///< the mod list's for this game
    std::vector<Patch::Installed> installed;
    std::string running_patch; ///< the one this run plays, "" none

    const Mods::DsEntry* PatchOf(const std::string& id) const {
        const auto it = std::find_if(patches.begin(), patches.end(),
                                     [&](const Mods::DsEntry& e) { return e.id == id; });
        return it != patches.end() ? &*it : nullptr;
    }
    const Patch::Installed* InstalledOf(const std::string& id) const {
        const auto it = std::find_if(installed.begin(), installed.end(),
                                     [&](const Patch::Installed& m) { return m.id == id; });
        return it != installed.end() ? &*it : nullptr;
    }
    /// The patch the next start plays, "" none.
    std::string NextPatch() const {
        const auto it = std::find_if(installed.begin(), installed.end(),
                                     [](const Patch::Installed& m) { return m.on; });
        return it != installed.end() ? it->id : std::string{};
    }
};

Game GameOf(FrameCores::AltCoreHost& host) {
    const FrameCores::RomInfo& info = host.GetRomInfo();
    const auto caps = host.GetCapabilities();
    Game game;
    game.key = info.title_id;
    game.code = info.game_code;
    game.crc16 = info.header_crc16;
    if (caps.has_mods) {
        game.dir = FrameCores::GameFolder(FileUtil::GetUserPath(FileUtil::UserPath::UserDir), info);
        game.rom = host.RomPath();
        game.bios7 = FileUtil::GetUserPath(FileUtil::UserPath::UserDir) + "ds/bios7.bin";
        game.entry = Wide::Find(Wide::BuiltIn(), info.game_code, info.header_crc16);
        game.running_wide = caps.screens.top_aspect == Wide::kAspect;
        game.patches = Mods::Default().GetCatalog().ForDsGame(info.game_code, info.header_crc16);
        game.installed = Patch::List(game.dir);
        game.running_patch = host.RunningDsMod();
    }
    return game;
}

void AddPatches(const Game& game, Menu::ModsListModel& m) {
    for (const Patch::Installed& mod : game.installed) {
        Menu::ModRow row;
        row.id = mod.id;
        row.name = mod.name;
        if (const Mods::DsEntry* entry = game.PatchOf(mod.id)) {
            row.author = entry->author;
            row.url = entry->homepage;
            row.recommended = entry->recommended;
        }
        row.detail = mod.version;
        row.managed = true;
        row.active = mod.on;
        m.loaded.push_back(std::move(row));
    }
    if (!g_listed) {
        return;
    }
    for (const Mods::DsEntry& entry : game.patches) {
        Menu::ModOffer offer;
        offer.id = entry.id;
        offer.name = entry.name;
        offer.author = entry.author;
        offer.url = entry.homepage;
        offer.notes = entry.notes;
        offer.recommended = entry.recommended;
        const auto release = g_releases.find(entry.id);
        const Patch::Installed* mod = game.InstalledOf(entry.id);
        if (release != g_releases.end()) {
            offer.mod_version = release->second.version;
        } else if (mod) {
            offer.mod_version = mod->version;
        }
        if (g_installing == entry.id) {
            offer.state = Menu::OfferState::Installing;
            offer.note = g_phase;
        } else if (mod && mod->on &&
                   mod->version == offer.mod_version) { // else there is a newer one
            offer.state = Menu::OfferState::Installed;
        } else if (g_failed_id == entry.id) {
            offer.note = "Install Failed: " + g_failed;
            offer.error = true;
        }
        m.available.push_back(std::move(offer));
    }
}

void AddWidescreen(const Game& game, Menu::ModsListModel& m) {
    const Wide::State state = Wide::StateOf(game.dir, *game.entry);
    if (state != Wide::State::None) {
        Menu::ModRow row;
        row.id = kId;
        row.name = kName;
        row.author = kAuthor;
        row.url = Wide::kSourceUrl;
        row.managed = true;
        row.active = state == Wide::State::On;
        m.loaded.push_back(std::move(row));
    }
    if (g_listed) {
        Menu::ModOffer offer;
        offer.id = kId;
        offer.name = kName;
        offer.author = kAuthor;
        offer.url = Wide::kSourceUrl;
        offer.notes = kNotes;
        if (g_installing == kId) {
            offer.state = Menu::OfferState::Installing;
            offer.note = g_phase;
        } else if (state == Wide::State::On) {
            offer.state = Menu::OfferState::Installed;
        } else if (g_failed_id == kId) {
            offer.note = "Install Failed: " + g_failed;
            offer.error = true;
        }
        m.available.push_back(std::move(offer));
    }
    if (game.running_patch.empty()) {
        m.needs_restart |= (state == Wide::State::On) != game.running_wide;
    }
}

/// Publishes when `key`'s game still runs. GUI thread.
void PublishAgain(std::uint64_t key, const std::function<FrameCores::AltCoreHost*()>& running) {
    if (FrameCores::AltCoreHost* now = g_key == key ? running() : nullptr) {
        Publish(*now);
    }
}

std::optional<Patch::Release> NewestOf(const Mods::DsEntry& entry, std::string* error) {
    const Homebrew::Reply reply = Homebrew::GetText(Patch::ReleaseUrl(entry), 4 * 1024 * 1024);
    if (reply.status != 200) {
        *error = !reply.error.empty()  ? reply.error
                 : reply.status == 404 ? "No release found"
                                       : "Server returned " + std::to_string(reply.status);
        return std::nullopt;
    }
    return Patch::ParseRelease(entry, reply.body, error);
}

/// The list of now, and the newest version of what it has for the game.
void LoadList(const Game& game, std::function<FrameCores::AltCoreHost*()> running) {
    const bool known = !game.patches.empty() &&
                       std::all_of(game.patches.begin(), game.patches.end(),
                                   [](const Mods::DsEntry& e) { return g_releases.count(e.id); });
    if (g_loading || known) { // GitHub is asked once a run
        return;
    }
    g_loading = true;
    std::thread([game, running = std::move(running)] {
        std::map<std::string, Patch::Release> releases;
        try {
            Mods::Default().RefreshCatalogOnce();
            for (const Mods::DsEntry& entry :
                 Mods::Default().GetCatalog().ForDsGame(game.code, game.crc16)) {
                std::string error;
                if (auto release = NewestOf(entry, &error)) {
                    releases.emplace(entry.id, std::move(*release));
                } else {
                    LOG_WARNING(Frontend, "xr: mods: {}: {}", entry.id, error);
                }
            }
        } catch (const std::exception& e) { // nothing above this thread would catch it
            LOG_ERROR(Frontend, "xr: mods: the DS list: {}", e.what());
        }
        QMetaObject::invokeMethod(
            qApp,
            [key = game.key, running, releases = std::move(releases)] {
                g_loading = false;
                for (const auto& [id, release] : releases) {
                    g_releases.insert_or_assign(id, release);
                }
                PublishAgain(key, running);
            },
            Qt::QueuedConnection);
    }).detach();
}

/// The end of an install, from its thread.
void Finished(std::uint64_t key, const std::string& id, const std::string& error,
              std::function<FrameCores::AltCoreHost*()> running) {
    QMetaObject::invokeMethod(
        qApp,
        [=] {
            LOG_INFO(Frontend, "xr: mods: install {}: {}", id, error.empty() ? "done" : error);
            g_installing.clear();
            const bool failed = !error.empty() && error != Patch::kCancelled;
            g_failed_id = failed ? id : std::string{};
            g_failed = !failed                         ? std::string{}
                       : error.rfind("Needs ", 0) == 0 ? error // ds_mods.h's own
                                                       : Mods::ShortFailure(error);
            PublishAgain(key, running);
        },
        Qt::QueuedConnection);
}

void InstallPatch(const Game& game, const Mods::DsEntry& entry,
                  std::function<FrameCores::AltCoreHost*()> running) {
    std::thread([game, entry, running = std::move(running)] {
        const auto phase = [&](std::string text) {
            QMetaObject::invokeMethod(
                qApp,
                [key = game.key, id = entry.id, text = std::move(text), running] {
                    if (g_installing == id && g_phase != text) {
                        g_phase = text;
                        PublishAgain(key, running);
                    }
                },
                Qt::QueuedConnection);
        };
        std::string error;
        const auto release = NewestOf(entry, &error);
        if (release) {
            int shown = 0;
            error = Patch::Install(
                entry, *release, game.rom, game.dir, game.bios7,
                [&](const std::string& url, const std::string& dest, std::uint64_t max_bytes) {
                    std::string failed = Homebrew::Download(
                        url, dest,
                        [&](u64 done, u64 total) {
                            const u64 all = total ? total : release->size;
                            const int percent =
                                all ? static_cast<int>(std::min<u64>(done * 100 / all, 100)) : 0;
                            if (percent != shown) {
                                shown = percent;
                                phase("Downloading \u00B7 " + std::to_string(percent) + "%");
                            }
                            return !g_stop;
                        },
                        max_bytes);
                    if (!g_stop) {
                        phase("Installing");
                    }
                    return failed;
                },
                [] { return g_stop.load(); });
            QMetaObject::invokeMethod(
                qApp,
                [id = entry.id, release = *release] { g_releases.insert_or_assign(id, release); },
                Qt::QueuedConnection);
        }
        Finished(game.key, entry.id, error, running);
    }).detach();
}

} // namespace

void Publish(FrameCores::AltCoreHost& host) {
    const Game game = GameOf(host);
    if (game.key != g_key) {
        g_key = game.key;
        g_listed = false;
        g_failed_id.clear();
        g_failed.clear();
    }
    Menu::ModsListModel m;
    AddPatches(game, m);
    // The hack is for the game as it was made: not offered beside a patched one
    if (game.entry && game.NextPatch().empty()) {
        AddWidescreen(game, m);
    }
    m.needs_restart |= game.NextPatch() != game.running_patch;
    m.catalog = !g_listed                          ? Menu::CatalogState::Idle
                : g_loading && m.available.empty() ? Menu::CatalogState::Loading
                                                   : Menu::CatalogState::Ready;
    m.busy = !g_installing.empty();
    FrameXr::SetInGameMenuModsList(m);
}

void Command(const FrameXr::MenuRequest& r, FrameCores::AltCoreHost& host,
             std::function<FrameCores::AltCoreHost*()> running) {
    using C = FrameXr::MenuCommand;
    const Game game = GameOf(host);
    const Mods::DsEntry* const patch = game.PatchOf(r.text);
    const Patch::Installed* const installed = game.InstalledOf(r.text);
    const bool wide = game.entry && r.text == kId;
    switch (r.command) {
    case C::LoadModCatalog:
        g_listed = true;
        LoadList(game, std::move(running));
        Publish(host);
        return;
    case C::OpenUrl:
        if ((r.text == Wide::kSourceUrl ||
             std::any_of(game.patches.begin(), game.patches.end(),
                         [&](const Mods::DsEntry& e) { return e.homepage == r.text; })) &&
            OpenLink::Open(QString::fromStdString(r.text)) == OpenLink::Result::LowMemory) {
            FrameXr::ShowToastText("Link Not Opened: Low Memory", FrameXr::ToastTime::Long);
        }
        return;
    case C::SetModActive:
    case C::RemoveMod:
        if ((installed || wide) && g_installing.empty()) {
            const bool remove = r.command == C::RemoveMod;
            const bool on = r.value != 0;
            const bool ok = installed ? (remove ? Patch::Remove(game.dir, r.text)
                                                : Patch::SetOn(game.dir, r.text, on))
                                      : (remove ? Wide::Remove(game.dir, *game.entry)
                                                : Wide::SetOn(game.dir, *game.entry, on));
            LOG_INFO(Frontend, "xr: mods: {} {}{}", r.text,
                     remove ? "removed"
                     : on   ? "on"
                            : "off",
                     ok ? "" : " failed");
            g_failed_id.clear();
            Publish(host);
        }
        return;
    case C::CancelModInstall:
        g_stop = true;
        return;
    case C::InstallMod:
        break;
    default:
        return;
    }
    if ((!patch && !wide) || !g_installing.empty()) {
        return;
    }
    if (wide && Wide::StateOf(game.dir, *game.entry) == Wide::State::Off) { // here already
        Wide::SetOn(game.dir, *game.entry, true);
        Publish(host);
        return;
    }
    if (patch && installed && !installed->on) {
        const auto release = g_releases.find(patch->id);
        if (release == g_releases.end() || release->second.version == installed->version) {
            Patch::SetOn(game.dir, patch->id, true);
            Publish(host);
            return;
        }
    }
    g_installing = r.text;
    g_stop = false;
    g_phase = patch ? "Downloading \u00B7 0%" : "Downloading";
    g_failed_id.clear();
    LOG_INFO(Frontend, "xr: mods: install {}", wide ? game.entry->file : r.text);
    Publish(host);
    if (patch) {
        InstallPatch(game, *patch, std::move(running));
        return;
    }
    std::thread([game, running = std::move(running)] {
        const std::string error =
            Wide::Install(Cheats::Online::HttpsGet, Wide::BuiltIn(), *game.entry, game.dir);
        Finished(game.key, kId, error, running);
    }).detach();
}

} // namespace FrameAltMods
