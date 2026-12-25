// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR dqxi: see frame_game_source.h.

#include "citra_qt/frame_game_source.h"

#include <map>
#include <mutex>
#include <utility>
#include <vector>
#include <QStandardItemModel>
#include "citra_qt/game_list_p.h"
#include "common/file_util.h"
#include "core/hle/service/am/am.h"
#include "core/hle/service/fs/archive.h"
#include "core/mods/library.h"

namespace FrameGameSource {

namespace {

std::mutex g_mutex;
std::multimap<u64, std::string> g_listed; ///< in the list's order
std::map<u64, std::string> g_picked;
std::pair<u64, std::string> g_running;
bool g_list_known = false;

bool IsFile(const std::string& path) {
    return !path.empty() && FileUtil::Exists(path) && !FileUtil::IsDirectory(path);
}

/// Azahar installs a .cia and doesn't start one, so any other file goes before it.
bool IsCia(const std::string& path) {
    const QString p = QString::fromStdString(path).toLower();
    return p.endsWith(QStringLiteral("cia"));
}

void Collect(const QStandardItem* item, std::multimap<u64, std::string>& out) {
    if (item->type() == static_cast<int>(GameListItemType::Game)) {
        const u64 id = item->data(GameListItemPath::ProgramIdRole).toULongLong();
        if (id != 0) {
            out.emplace(id, item->data(GameListItemPath::FullPathRole).toString().toStdString());
        }
        return;
    }
    for (int i = 0; i < item->rowCount(); i++) {
        if (const QStandardItem* child = item->child(i, 0)) {
            Collect(child, out);
        }
    }
}

} // namespace

void Register() {
    Mods::Default().SetGameSource([](u64 title_id) { return Find(title_id); });
}

void SetList(const QStandardItemModel* model) {
    std::multimap<u64, std::string> found;
    if (model != nullptr) {
        Collect(model->invisibleRootItem(), found);
    }
    std::lock_guard lock{g_mutex};
    g_listed = std::move(found);
    g_list_known = true;
}

bool ListKnown() {
    std::lock_guard lock{g_mutex};
    return g_list_known;
}

void SetRunning(u64 title_id, const std::string& path) {
    std::lock_guard lock{g_mutex};
    g_running = {title_id, path};
}

u64 LastStarted() {
    std::lock_guard lock{g_mutex};
    return g_running.first;
}

void SetPicked(u64 title_id, const std::string& path) {
    std::lock_guard lock{g_mutex};
    g_picked[title_id] = path;
}

std::string Find(u64 title_id) {
    std::vector<std::string> files;
    std::string picked;
    {
        std::lock_guard lock{g_mutex};
        // the library knows when the game stopped
        if (g_running.first == title_id && Mods::Default().RunningTitle() == title_id) {
            files.push_back(g_running.second);
        }
        if (const auto it = g_picked.find(title_id); it != g_picked.end()) {
            picked = it->second;
        }
        if (!IsCia(picked)) {
            files.push_back(picked);
        }
        const auto [first, last] = g_listed.equal_range(title_id);
        for (auto it = first; it != last; ++it) {
            files.push_back(it->second);
        }
    }
    for (const std::string& file : files) {
        if (IsFile(file)) {
            return file;
        }
    }
    const std::string installed =
        Service::AM::GetTitleContentPath(Service::FS::MediaType::SDMC, title_id);
    if (IsFile(installed)) {
        return installed;
    }
    return IsFile(picked) ? picked : std::string{};
}

} // namespace FrameGameSource
