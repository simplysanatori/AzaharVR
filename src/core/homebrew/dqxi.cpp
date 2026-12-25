// Copyright AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharVR dqxi: see dqxi.h.

#include "core/homebrew/dqxi.h"

#include <algorithm>
#include <filesystem>
#include <json.hpp>
#include "core/homebrew/emerald3ds.h"

namespace Homebrew::Dqxi {

std::optional<Latest> ParseLatest(std::string_view json) {
    const auto release = Emerald3ds::ParseRelease(json);
    if (!release) {
        return std::nullopt;
    }
    Latest out;
    out.tag = release->tag;
    out.package =
        !release->draft && !release->prerelease &&
        std::any_of(release->assets.begin(), release->assets.end(), [](const auto& asset) {
            return Mods::GlobMatch(kAssetPattern, asset.name);
        });
    return out;
}

Installed FindInstalled(const std::vector<Mods::ModInfo>& loaded) {
    Installed out;
    for (const Mods::ModInfo& m : loaded) {
        if (m.id == kModId && m.managed && m.pending != "remove") {
            out.in_library = true;
            out.on = m.state == Mods::ModState::Active;
            out.version = m.version;
        }
    }
    return out;
}

bool AddMissingEntry(Mods::Catalog& catalog, const Mods::Catalog& built_in) {
    if (catalog.Find(kModId) != nullptr) {
        return false;
    }
    const Mods::CatalogEntry* entry = built_in.Find(kModId);
    if (entry == nullptr) {
        return false;
    }
    catalog.mods.push_back(*entry);
    return true;
}

bool EnsureEntry(Mods::Library& library) {
    Mods::Catalog catalog = library.GetCatalog();
    if (!AddMissingEntry(catalog, Mods::DefaultCatalog())) {
        return false;
    }
    library.SetCatalog(std::move(catalog));
    return true;
}

bool InGameFolders(std::string_view file, const std::vector<std::pair<std::string, bool>>& folders) {
    namespace fs = std::filesystem;
    const auto path = [](std::string_view s) { // UTF-8, also on Windows
        return fs::path(std::u8string(s.begin(), s.end())).lexically_normal();
    };
    const fs::path dir = path(file).parent_path();
    return std::any_of(folders.begin(), folders.end(), [&](const auto& folder) {
        if (folder.first.empty()) {
            return false;
        }
        fs::path root = path(folder.first);
        if (!root.has_filename()) { // "Games/" is "Games"
            root = root.parent_path();
        }
        if (dir == root) {
            return true;
        }
        const auto [r, d] = std::mismatch(root.begin(), root.end(), dir.begin(), dir.end());
        return folder.second && r == root.end();
    });
}

Progress ProgressOf(const Mods::State& state, int last) {
    using Phase = Mods::State::Phase;
    constexpr int kDownloaded = 200, kBuilt = 900, kCopying = 950;
    const auto part = [&state](int from, int to) {
        const u64 done = std::min(state.done, state.total);
        return state.total == 0 ? from : from + static_cast<int>(done * (to - from) / state.total);
    };
    Progress p{"Preparing", 0};
    switch (state.phase) {
    case Phase::Downloading:
        p = {"Downloading", part(0, kDownloaded)};
        break;
    case Phase::Extracting:
        p = {"Unpacking", kDownloaded};
        break;
    case Phase::Installing:
        if (state.total > 0 || (last > 0 && last <= kDownloaded)) {
            p = {"Building", part(kDownloaded, kBuilt)};
        } else {
            p = {"Installing", kCopying};
        }
        break;
    default:
        break;
    }
    p.permille = std::max(p.permille, last);
    return p;
}

std::string SerializeState(const State& s) {
    nlohmann::json j;
    j["game"] = s.game;
    j["latest_tag"] = s.latest_tag;
    j["last_check"] = s.last_check;
    return j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}

State ParseState(std::string_view json) {
    const auto j = nlohmann::json::parse(json, nullptr, false);
    State s;
    if (!j.is_object()) {
        return s;
    }
    const auto text = [&j](const char* key) {
        const auto it = j.find(key);
        return it != j.end() && it->is_string() ? it->get<std::string>() : std::string{};
    };
    s.game = text("game");
    s.latest_tag = text("latest_tag");
    if (const auto it = j.find("last_check"); it != j.end() && it->is_number_integer()) {
        s.last_check = it->get<s64>();
    }
    return s;
}

} // namespace Homebrew::Dqxi
