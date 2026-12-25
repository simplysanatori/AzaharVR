// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame emerald: see frame_homebrew.h.

#include "citra_qt/frame_homebrew.h"

#include <filesystem>
#include <fstream>
#include <QAction>
#include <QDateTime>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QTimer>
#include "citra_qt/frame_dqxi.h" // AzaharVR dqxi
#include "citra_qt/frame_emerald.h"
#include "citra_qt/frame_handheld_homebrew.h" // AzaharVR homebrew
#include "common/file_util.h"
#include "common/logging/log.h"
#include "core/core.h"
#include "frame_xr/frame_xr.h"
#include "frame_xr/menu/homebrew_tab.h"
#include "frame_cores/utf8_path.h"

namespace {
FrameHomebrew* g_instance = nullptr;
std::function<void()> g_refresh_list;
const HomebrewPackager* g_booted = nullptr; // AzaharFrame emhb: whose game was started last

QString Id(const HomebrewPackager* p) {
    return QString::fromUtf8(p->Info().id.data(), static_cast<qsizetype>(p->Info().id.size()));
}

QString Title(const HomebrewPackager* p) {
    return QString::fromUtf8(p->Info().title.data(), static_cast<qsizetype>(p->Info().title.size()));
}
} // namespace

FrameHomebrew::FrameHomebrew(QWidget* window_, QMenuBar* bar, QMenu* before,
                             std::function<void()> refresh_list)
    : QObject(window_), window(window_) {
    g_instance = this;
    g_refresh_list = std::move(refresh_list);
    menu = new QMenu(tr("Homebrew"), bar);
    bar->insertMenu(before->menuAction(), menu);

    std::vector<HomebrewPackager*> found;
    for (const Homebrew::PackageInfo& info : Homebrew::Packages()) {
        if (info.id == "emerald3ds") {
            found.push_back(new FrameEmerald(info, this));
        } else if (info.id == Homebrew::Dqxi::kPackageId) { // AzaharVR dqxi
            found.push_back(new FrameDqxi(info, this));
        }
    }
    LoadHandheldList(found); // AzaharVR homebrew: the DS / GBA / Game Boy list, when there is one
    for (HomebrewPackager* p : found) {
        packagers.push_back(p);
        QAction* action = menu->addAction(QString{});
        actions.push_back(action);
        connect(action, &QAction::triggered, this, [this, p] {
            if (p->GetStatus().update) {
                p->Update(window);
            } else {
                p->Install(window);
            }
        });
        // AzaharFrame emhb: Uninstall, shown while anything of it is there
        QAction* uninstall = menu->addAction(tr("Uninstall %1").arg(Title(p)));
        uninstall_actions.push_back(uninstall);
        connect(uninstall, &QAction::triggered, this, [this, p] { Uninstall(p); });
        connect(p, &HomebrewPackager::Changed, this, &FrameHomebrew::Refresh);
    }
    // AzaharFrame ui3: Check for Updates, the result in a message box (as Install's)
    menu->addSeparator();
    check_action = menu->addAction(tr("Check for Updates"));
    connect(check_action, &QAction::triggered, this, [this] { CheckNow(QString{}, false); });
    // "Checked 5 Minutes Ago" stays true on the VR row (the model only goes out when it changes)
    auto* minute = new QTimer(this);
    connect(minute, &QTimer::timeout, this, &FrameHomebrew::Refresh);
    minute->start(60 * 1000);
    Refresh();
    QTimer::singleShot(3000, this, &FrameHomebrew::StartAutomatic);
}

void FrameHomebrew::StartAutomatic() {
    for (HomebrewPackager* p : packagers) {
        if (p->Automatic() && !p->GetStatus().busy) {
            p->Install(window);
        }
    }
}

std::function<void()> FrameHomebrew::RefreshList() {
    return g_refresh_list ? g_refresh_list : [] {};
}

void FrameHomebrew::Refresh() {
    FrameXr::Menu::HomebrewTabModel model;
    const s64 now = QDateTime::currentSecsSinceEpoch();
    bool can_check = false;
    for (std::size_t i = 0; i < packagers.size(); i++) {
        const HomebrewPackager::Status s = packagers[i]->GetStatus();
        const Homebrew::PackageInfo& info = packagers[i]->Info();
        const std::string title(info.title);
        // "Install Pokémon Emerald 3DS", "Update ...", "Reinstall ..."; AzaharFrame emhb: "Repair ..."
        const char* verb = s.repair       ? "Repair "
                           : !s.installed ? "Install "
                           : s.update     ? "Update "
                                          : "Reinstall ";
        actions[i]->setText(QString::fromStdString(verb + title));
        actions[i]->setEnabled(!s.busy);
        uninstall_actions[i]->setVisible(s.can_uninstall); // AzaharFrame emhb
        uninstall_actions[i]->setEnabled(s.can_uninstall && !s.busy);

        FrameXr::Menu::HomebrewItem item;
        item.id = std::string(info.id);
        item.title = title;
        item.author = std::string(info.author);
        if (!s.detail.isEmpty()) {
            item.author += " · " + s.detail.toStdString(); // "ZallaxDev · English"
        }
        item.installed = s.installed;
        item.update = s.update;
        item.busy = s.busy;
        item.progress = s.progress;
        item.status = s.status.toStdString();
        item.checking = s.checking; // AzaharFrame ui3
        item.version = s.version.toStdString();
        item.latest = s.latest.toStdString();
        item.checked = Homebrew::CheckedText(s.checked, now);
        item.repair = s.repair; // AzaharFrame emhb
        item.can_uninstall = s.can_uninstall;
        item.can_check = packagers[i]->SupportsCheck(); // AzaharVR homebrew
        can_check |= s.installed && !s.busy && !s.checking && item.can_check;
        // AzaharFrame emhb: Uninstall's dialog, while its package can still be uninstalled
        if (vr_dialog.package == Id(packagers[i]) && (s.busy || !s.can_uninstall)) {
            vr_dialog = {}; // nothing left to uninstall, or it got busy meanwhile
        }
        if (vr_dialog.package == Id(packagers[i])) {
            FrameXr::Menu::HomebrewDialog& d = model.dialog;
            d.id = item.id;
            if (vr_dialog.running) {
                d.title = "Stop the Game First";
                d.body = tr("%1 is running. Stop it, then uninstall it from the Homebrew menu.")
                             .arg(Title(packagers[i]))
                             .toStdString();
                d.confirm = "OK";
            } else {
                d.title = tr("Uninstall %1?").arg(Title(packagers[i])).toStdString();
                d.body = packagers[i]->UninstallBody(s.has_save, vr_dialog.delete_save).toStdString();
                d.check = s.has_save ? "Also Delete Save Data" : "";
                d.checked = s.has_save && vr_dialog.delete_save;
                d.confirm = "Uninstall";
                d.cancel = "Cancel";
            }
        }
        model.items.push_back(std::move(item));
    }
    if (check_action != nullptr) {
        check_action->setEnabled(can_check);
    }
    FrameXr::SetInGameMenuHomebrew(model);
}

void FrameHomebrew::CheckForUpdates() {
    for (HomebrewPackager* p : packagers) {
        p->Rescan(); // AzaharFrame emhb: the game list loaded: its folders may hold a copy now
        p->CheckForUpdate();
    }
    Refresh();
}

HomebrewPackager* FrameHomebrew::Find(const QString& package) const { // AzaharFrame emhb
    for (HomebrewPackager* p : packagers) {
        if (Id(p) == package) {
            return p;
        }
    }
    return nullptr;
}

bool FrameHomebrew::Running(const HomebrewPackager* p) const { // AzaharFrame emhb
    return g_booted == p && Core::System::GetInstance().IsPoweredOn();
}

void FrameHomebrew::Uninstall(HomebrewPackager* p) { // AzaharFrame emhb: the Homebrew menu
    if (p->GetStatus().busy) {
        return;
    }
    if (Running(p)) {
        QMessageBox::information(
            window, tr("Stop the Game First"),
            tr("%1 is running. Stop it, then uninstall it from the Homebrew menu.").arg(Title(p)));
        return;
    }
    p->Uninstall(window);
}

void FrameHomebrew::VrUninstall(const QString& package, int code) { // AzaharFrame emhb
    HomebrewPackager* p = Find(package);
    if (p == nullptr) {
        vr_dialog = {};
        Refresh();
        return;
    }
    switch (code) {
    case 0: // Uninstall pressed
        p->Rescan();
        if (!p->GetStatus().busy && p->GetStatus().can_uninstall) {
            vr_dialog = {package, Running(p), false};
            LOG_INFO(Frontend, "xr: in-game menu: Homebrew: Uninstall {}{}", package.toStdString(),
                     vr_dialog.running ? " (running: not now)" : "");
        }
        break;
    case 1: // Also Delete Save Data
        if (vr_dialog.package == package) {
            vr_dialog.delete_save = !vr_dialog.delete_save;
        }
        break;
    case 3: // Uninstall (or OK)
        if (vr_dialog.package == package && !vr_dialog.running && !Running(p)) {
            const bool delete_save = vr_dialog.delete_save;
            LOG_INFO(Frontend, "xr: in-game menu: Homebrew: Uninstall {} confirmed (save {})",
                     package.toStdString(), delete_save ? "deleted" : "kept");
            vr_dialog = {};
            const QString done = tr("%1 Uninstalled").arg(Title(p));
            p->UninstallNow(delete_save, [done](const QString& error) {
                FrameXr::ShowToastText((error.isEmpty() ? done : error).toStdString(),
                                       FrameXr::ToastTime::Long);
            });
        }
        vr_dialog = {};
        break;
    default: // Cancel, B
        vr_dialog = {};
        break;
    }
    Refresh();
}

void FrameHomebrew::Run(const QString& package, bool update) {
    for (HomebrewPackager* p : packagers) {
        if (QString::fromUtf8(p->Info().id.data(), static_cast<qsizetype>(p->Info().id.size())) !=
                package ||
            p->GetStatus().busy) {
            continue;
        }
        if (update && p->GetStatus().update) {
            p->Update(window);
        } else {
            p->Install(window);
        }
    }
}

void FrameHomebrew::CheckNow(const QString& package, bool vr) { // AzaharFrame ui3
    for (HomebrewPackager* p : packagers) {
        const QString id =
            QString::fromUtf8(p->Info().id.data(), static_cast<qsizetype>(p->Info().id.size()));
        const HomebrewPackager::Status s = p->GetStatus();
        if ((!package.isEmpty() && id != package) || !s.installed || s.busy ||
            !p->SupportsCheck()) {
            continue;
        }
        const QString title = QString::fromUtf8(p->Info().title.data(),
                                                static_cast<qsizetype>(p->Info().title.size()));
        QPointer<QWidget> parent(window);
        p->CheckNow([vr, title, parent](Homebrew::CheckResult result) {
            const std::string_view text = Homebrew::ResultText(result);
            if (vr) {
                FrameXr::ShowToastText(std::string(text), FrameXr::ToastTime::Long);
                return;
            }
            if (!parent) {
                return;
            }
            const QString body = QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
            if (result == Homebrew::CheckResult::Failed) {
                QMessageBox::warning(parent, title, body);
            } else if (result == Homebrew::CheckResult::UpdateAvailable) {
                QMessageBox::information(parent, title,
                                         body + QStringLiteral(". ") +
                                             tr("Choose Update %1 in the Homebrew menu.").arg(title));
            } else {
                QMessageBox::information(parent, title, body);
            }
        });
    }
}

QString FrameHomebrew::GamePath(const QString& package) const {
    for (HomebrewPackager* p : packagers) {
        if (QString::fromUtf8(p->Info().id.data(), static_cast<qsizetype>(p->Info().id.size())) ==
            package) {
            const auto s = p->GetStatus();
            return s.installed ? s.game_path : QString{};
        }
    }
    return {};
}

void FrameHomebrew::ApplyBootSettings(const QString& path) {
    if (g_instance == nullptr) {
        return;
    }
    g_booted = nullptr; // AzaharFrame emhb
    for (HomebrewPackager* p : g_instance->packagers) {
        if (p->ApplyBootSettings(path)) {
            g_booted = p;
            return;
        }
    }
}

/// AzaharVR homebrew: the DS / GBA / Game Boy list (core/homebrew/handheld_catalogue.h), a file in
/// the user folder: <user folder>/homebrew/handheld-catalogue.json. Nothing is read from the network,
/// and no file means no rows, as before.
void FrameHomebrew::LoadHandheldList(std::vector<HomebrewPackager*>& out) {
    namespace H = Homebrew::Handheld;
    const std::filesystem::path base =
        FrameCores::FsPath(FileUtil::GetUserPath(FileUtil::UserPath::UserDir)) / "homebrew";
    std::ifstream in(base / "handheld-catalogue.json", std::ios::binary);
    if (!in) {
        return;
    }
    std::string text(H::kMaxCatalogueBytes + 1, '\0');
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(in.gcount()));
    const H::Catalogue list = H::Parse(text);
    if (!list.error.empty()) {
        LOG_WARNING(Frontend, "homebrew: the DS / GBA list was not used: {}", list.error);
        return;
    }
    for (const std::string& why : list.rejected) {
        LOG_WARNING(Frontend, "homebrew: an entry of the DS / GBA list was left out: {}", why);
    }
    for (const H::Entry& entry : list.entries) {
        out.push_back(
            new FrameHandheldHomebrew(entry, FrameCores::FsUtf8(base / "handheld"), this));
    }
}
