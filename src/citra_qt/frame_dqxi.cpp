// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR dqxi: see frame_dqxi.h.

#include "citra_qt/frame_dqxi.h"

#include <algorithm>
#include <thread>
#include <utility>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QTimer>
#include "citra_qt/frame_crash_guard.h"
#include "citra_qt/frame_game_source.h"
#include "citra_qt/frame_test_env.h"
#include "citra_qt/uisettings.h"
#include "common/atomic_file.h"
#include "common/file_util.h"
#include "common/logging/log.h"
#include "core/homebrew/emerald3ds.h"
#include "core/homebrew/net.h"
#include "core/mods/layerpatches.h"

namespace D = Homebrew::Dqxi;

namespace {

constexpr std::size_t kSmallReply = 2 * 1024 * 1024;

FrameDqxi* g_self = nullptr;
std::function<void()> g_refresh_mods;

s64 Now() {
    return QDateTime::currentSecsSinceEpoch();
}

QString Q(std::string_view s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

QString Name() {
    return QStringLiteral("Dragon Quest XI (English)");
}

/// Runs `work` on a thread of its own and `done(result)` on the GUI thread (while `self` lives).
template <typename Work, typename Done>
void OffThread(QObject* self, Work work, Done done) {
    QPointer<QObject> guard(self);
    std::thread([guard, work = std::move(work), done = std::move(done)]() mutable {
        auto result = work();
        QMetaObject::invokeMethod(
            qApp,
            [guard, done = std::move(done), result = std::move(result)]() mutable {
                if (guard) {
                    done(std::move(result));
                }
            },
            Qt::QueuedConnection);
    }).detach();
}

} // namespace

FrameDqxi::FrameDqxi(const Homebrew::PackageInfo& info, QObject* parent)
    : HomebrewPackager(info, parent),
      state_file(FileUtil::GetUserPath(FileUtil::UserPath::UserDir) + "dqxi/state.json") {
    g_self = this;
    std::string text;
    if (FileUtil::Exists(state_file) && FileUtil::ReadFileToString(true, state_file, text) > 0) {
        state = D::ParseState(text);
    }
    FrameGameSource::SetPicked(D::kTitleId, state.game);
    automatic = FrameTestEnv("AZAHARFRAME_HOMEBREW_AUTO") == Q(info.id);
    Rescan();
}

FrameDqxi::~FrameDqxi() {
    g_self = nullptr;
}

void FrameDqxi::SetModsRefresher(std::function<void()> refresh) {
    g_refresh_mods = std::move(refresh);
}

void FrameDqxi::ModsListed(u64 title_id, const std::vector<Mods::ModInfo>& loaded) {
    if (g_self != nullptr && title_id == D::kTitleId) {
        g_self->SetInstalled(D::FindInstalled(loaded), g_self->game);
    }
}

void FrameDqxi::ModsChanged(u64 title_id) {
    if (g_self != nullptr && title_id == D::kTitleId) {
        g_self->Rescan();
    }
}

void FrameDqxi::SaveState() {
    FileUtil::CreateFullPath(state_file);
    Common::WriteFileAtomic(state_file, D::SerializeState(state));
}

/// The library's answer and the game's file, off the GUI thread: an install holds the library while it
/// copies the game's files.
void FrameDqxi::Rescan() {
    if (scanning) {
        scan_again = true;
        return;
    }
    scanning = true;
    using Found = std::pair<D::Installed, QString>;
    const bool with_list = FrameGameSource::ListKnown();
    OffThread(
        this,
        [] {
            return Found{D::FindInstalled(Mods::Default().ListLoaded(D::kTitleId)),
                         QString::fromStdString(FrameGameSource::Find(D::kTitleId))};
        },
        [this, with_list](Found found) {
            scanning = false;
            if (std::exchange(scan_again, false)) {
                Rescan();
                return;
            }
            const bool first = !scanned || looked != with_list;
            scanned = true;
            looked = with_list;
            SetInstalled(found.first, found.second);
            if (first) {
                emit Changed();
            }
            if (std::exchange(check_due, false)) {
                CheckForUpdate();
            }
        });
}

void FrameDqxi::SetInstalled(const D::Installed& found, const QString& file) {
    if (found == installed && file == game) {
        return;
    }
    installed = found;
    game = file;
    LOG_INFO(Frontend, "dqxi: the translation is {}, the game's file {}",
             !installed.in_library ? "not installed"
                                   : (installed.on ? "on, " : "turned off, ") + installed.version,
             game.isEmpty() ? std::string("not found") : QFileInfo(game).fileName().toStdString());
    emit Changed();
}

HomebrewPackager::Status FrameDqxi::GetStatus() const {
    Status s;
    const bool no_game = looked && game.isEmpty();
    s.installed = installed.on && !no_game;
    s.repair = installed.on && no_game;
    s.can_uninstall = installed.in_library;
    s.busy = busy;
    s.progress = progress;
    s.status = status;
    s.checking = checking;
    s.game_path = game;
    if (s.installed) {
        s.version = QString::fromStdString(installed.version);
        s.checked = state.last_check;
        s.update = Homebrew::Emerald3ds::IsNewer(state.latest_tag, installed.version);
    } else if (s.repair) {
        s.detail = tr("Game Not Found");
    } else if (installed.in_library) {
        s.detail = tr("Turned Off");
    }
    if (s.update) {
        s.latest = QString::fromStdString(state.latest_tag);
    }
    return s;
}

bool FrameDqxi::ApplyBootSettings(const QString&) {
    return FrameGameSource::LastStarted() == D::kTitleId; // nothing to set
}

void FrameDqxi::Warn(QWidget* parent, const QString& title, const QString& text) {
    LOG_WARNING(Frontend, "dqxi: {}", text.toStdString());
    if (!automatic) {
        QMessageBox::warning(parent, title, text);
    }
}

// ---- The game ----

QString FrameDqxi::Refusal(const QString& file) const {
    std::string error;
    const auto opened = Mods::LayerPatches::OpenGame(file.toStdString(), &error);
    if (!opened) {
        return error.empty() ? tr("The file could not be read") : QString::fromStdString(error);
    }
    if (opened->title_id != D::kTitleId) {
        return tr("Not the Japanese Dragon Quest XI for 3DS");
    }
    return {};
}

QString FrameDqxi::FindGame(QWidget* parent, const QString& title) {
    QString file = automatic ? FrameTestEnv("AZAHARFRAME_HOMEBREW_ROM") : QString{};
    if (file.isEmpty()) {
        const QString found = QString::fromStdString(FrameGameSource::Find(D::kTitleId));
        if (!found.isEmpty()) {
            const QString why = Refusal(found);
            if (why.isEmpty()) {
                return found;
            }
            Warn(parent, title, QFileInfo(found).fileName() + QStringLiteral("\n") + why);
        }
        if (automatic) {
            return {};
        }
        file = QFileDialog::getOpenFileName(
            parent, tr("Choose Your Dragon Quest XI Game"), QDir::homePath(),
            tr("3DS Games (*.3ds *.cci *.cia *.cxi *.app *.zcci *.zcia *.zcxi);;All Files (*)"));
        if (file.isEmpty()) {
            return {};
        }
    }
    const QString why = Refusal(file);
    if (!why.isEmpty()) {
        Warn(parent, title, why);
        return {};
    }
    state.game = file.toStdString();
    SaveState();
    FrameGameSource::SetPicked(D::kTitleId, state.game);
    return file;
}

void FrameDqxi::OfferFolder(QWidget* parent, const QString& file) {
    std::vector<std::pair<std::string, bool>> folders;
    for (const UISettings::GameDir& d : UISettings::values.game_dirs) {
        if (d.path != QStringLiteral("INSTALLED") && d.path != QStringLiteral("SYSTEM")) {
            folders.emplace_back(QDir::cleanPath(d.path).toStdString(), d.deep_scan);
        }
    }
    // an installed title is in the list's own folder, and the list shows no .cia
    folders.emplace_back(QDir::cleanPath(QString::fromStdString(FileUtil::GetUserPath(
                                             FileUtil::UserPath::SDMCDir)))
                             .toStdString(),
                         true);
    const QFileInfo info(file);
    const QString path = QDir::cleanPath(info.absoluteFilePath());
    if (path.endsWith(QStringLiteral("cia"), Qt::CaseInsensitive) ||
        D::InGameFolders(path.toStdString(), folders)) {
        return;
    }
    bool add = FrameTestEnvInt("AZAHARFRAME_HOMEBREW_AUTO_FOLDER") == 1;
    if (!automatic) {
        QMessageBox box(QMessageBox::Question, tr("Add Its Folder to the Game List?"),
                        tr("The game list doesn't show %1 because it isn't in a game folder.\n\n%2")
                            .arg(info.fileName(), QDir::toNativeSeparators(info.absolutePath())),
                        QMessageBox::NoButton, parent);
        QPushButton* yes = box.addButton(tr("Add Folder"), QMessageBox::AcceptRole);
        box.addButton(tr("Not Now"), QMessageBox::RejectRole);
        box.setDefaultButton(yes);
        box.exec();
        add = box.clickedButton() == yes;
    }
    if (!add) {
        return;
    }
    const UISettings::GameDir game_dir{info.absolutePath(), false, true};
    if (!UISettings::values.game_dirs.contains(game_dir)) {
        UISettings::values.game_dirs.append(game_dir);
    }
    LOG_INFO(Frontend, "dqxi: the game's folder is a game folder now");
    FrameHomebrew::RefreshList()();
}

bool FrameDqxi::ConfirmSource(QWidget* parent, const QString& title) {
    if (automatic) {
        return true;
    }
    const QString version = state.latest_tag.empty()
                                ? tr("the latest release")
                                : Q(state.latest_tag);
    return QMessageBox::question(
               parent, title,
               tr("Download %1 from World-Tree-Translation/DragonQuestXI3DSTranslation on GitHub?\n\n"
                  "Your game's file is only read. The English files are built from it.")
                   .arg(version)) == QMessageBox::Yes;
}

// ---- Install, Reinstall, Update ----

void FrameDqxi::Install(QWidget* parent) {
    if (busy) {
        return;
    }
    if (automatic) {
        RunAutomatic(parent);
        return;
    }
    const QString title = tr("Install %1").arg(Name());
    const bool repair = GetStatus().repair;
    const QString file = FindGame(parent, title);
    if (file.isEmpty()) {
        return;
    }
    if (!installed.on || repair) {
        OfferFolder(parent, file);
    }
    if (repair) { // the translation is there, only the game was missing
        SetBusy(false, {});
        Rescan();
        return;
    }
    // turned off: it is in the library, nothing is downloaded
    if (!(installed.in_library && !installed.on) && !ConfirmSource(parent, title)) {
        return;
    }
    Start(parent, installed.on ? Job::Reinstall : Job::Install, false);
}

void FrameDqxi::Update(QWidget* parent) {
    if (busy) {
        return;
    }
    const QString title = tr("Update %1").arg(Name());
    if (FindGame(parent, title).isEmpty() || !ConfirmSource(parent, title)) {
        return;
    }
    Start(parent, Job::Update, false);
}

void FrameDqxi::Start(QWidget* parent, Job job, bool replace) {
    QPointer<QWidget> window(parent);
    auto* dialog = new QProgressDialog(tr("Preparing"), tr("Cancel"), 0, 1000, parent);
    dialog->setWindowTitle((job == Job::Update ? tr("Update %1") : tr("Install %1")).arg(Name()));
    dialog->setWindowModality(Qt::WindowModal);
    dialog->setMinimumDuration(0);
    dialog->setAutoClose(false);
    dialog->setAutoReset(false);
    dialog->setValue(0);
    int stop_at = automatic ? FrameTestEnvInt("AZAHARFRAME_HOMEBREW_AUTO_CANCEL") * 10 : 0;
    auto* timer = new QTimer(dialog);
    connect(timer, &QTimer::timeout, dialog, [this, dialog, stop_at]() mutable {
        const Mods::State st = Mods::Default().GetState();
        if (st.mod_id != D::kModId) {
            return; // not begun
        }
        const D::Progress p = D::ProgressOf(st, progress);
        const int value = p.permille;
        dialog->setLabelText(Q(p.text));
        // first: setValue handles events, the run's end among them, and that is not busy again
        SetBusy(true, Q(p.text), value);
        dialog->setValue(value);
        if (stop_at > 0 && value >= stop_at) {
            LOG_INFO(Frontend, "dqxi: automatic run: Cancel at {} ({})", value, p.text);
            stop_at = 0;
            emit dialog->canceled(); // as its button
        }
    });
    timer->start(100);
    connect(dialog, &QProgressDialog::canceled, this, [] { Mods::Default().Cancel(); });
    SetBusy(true, tr("Preparing"), 0);
    LOG_INFO(Frontend, "dqxi: {}{}",
             job == Job::Install ? "install" : job == Job::Update ? "update" : "reinstall",
             replace ? " (replace)" : "");
    OffThread(
        this,
        [job, replace] {
            Mods::Library& library = Mods::Default();
            if (D::EnsureEntry(library)) { // the live list doesn't have it yet
                LOG_INFO(Frontend, "dqxi: the mod list has no entry for it, the built-in one is used");
            }
            return job == Job::Install ? library.Install(D::kTitleId, D::kModId, replace)
                                       : library.Reinstall(D::kTitleId, D::kModId);
        },
        [this, window, job, dialog, timer](const Mods::InstallOutcome& outcome) {
            timer->stop();
            dialog->hide();
            dialog->deleteLater();
            Ended(window, job, outcome);
        });
}

void FrameDqxi::Ended(QWidget* parent, Job job, const Mods::InstallOutcome& outcome) {
    using Result = Mods::InstallResult;
    switch (outcome.result) {
    case Result::Ok:
    case Result::AlreadyInstalled:
        // new until the game has a clean run with it, as from the Mods tab
        FrameCrashGuard::NoteOn(D::kTitleId,
                                {Mods::CrashGuard::Item::Kind::Mod, D::kModId, Name().toStdString()});
        Finish(parent, {},
               outcome.staged ? tr("%1 Downloaded. Restart to Enable.").arg(Name())
               : job == Job::Update ? tr("%1 Updated").arg(Name())
                                    : tr("%1 Installed").arg(Name()));
        return;
    case Result::Conflict: { // never replaced silently
        const QString other = QString::fromStdString(outcome.conflict_name);
        LOG_INFO(Frontend, "dqxi: conflicts with {} ({})", outcome.conflict_id, outcome.conflict_path);
        if (outcome.conflict_unmanaged || job != Job::Install || automatic) {
            Finish(parent, tr("Remove %1 First").arg(other), {});
            return;
        }
        QMessageBox box(QMessageBox::Question, tr("Install %1?").arg(Name()),
                        tr("Replaces %1").arg(other), QMessageBox::NoButton, parent);
        QPushButton* go = box.addButton(tr("Replace"), QMessageBox::AcceptRole);
        QPushButton* cancel = box.addButton(tr("Cancel"), QMessageBox::RejectRole);
        box.setDefaultButton(cancel);
        box.setEscapeButton(cancel);
        box.exec();
        if (box.clickedButton() == go) {
            Start(parent, job, true);
        } else {
            Finish(parent, {}, {});
        }
        return;
    }
    case Result::NotAvailable:
    case Result::Error:
        break;
    }
    if (outcome.error == "Cancelled") {
        LOG_INFO(Frontend, "dqxi: cancelled");
        Finish(parent, {}, {});
        return;
    }
    Finish(parent, QString::fromStdString(outcome.error), {});
}

void FrameDqxi::Finish(QWidget* parent, const QString& error, const QString& done_text) {
    SetBusy(false, error);
    Rescan();
    if (g_refresh_mods) {
        g_refresh_mods();
    }
    if (automatic) {
        LOG_INFO(Frontend, "dqxi: automatic run ended: {}",
                 !error.isEmpty()       ? "failed: " + error.toStdString()
                 : done_text.isEmpty() ? std::string("nothing done")
                                       : done_text.toStdString());
        if (FrameTestEnvInt("AZAHARFRAME_HOMEBREW_AUTO_QUIT") == 1) {
            QTimer::singleShot(1000, qApp, &QApplication::quit); // the scan's line in the log first
        }
        return;
    }
    if (!error.isEmpty()) {
        Warn(parent, Name(), error);
    } else if (!done_text.isEmpty()) {
        QMessageBox::information(parent, Name(), done_text);
    }
}

void FrameDqxi::SetBusy(bool busy_, const QString& status_, int progress_) {
    const bool changed = busy != busy_ || status != status_ || progress / 10 != progress_ / 10;
    busy = busy_;
    status = status_;
    progress = progress_;
    if (changed) {
        emit Changed();
    }
}

// ---- Check for Updates ----

void FrameDqxi::CheckForUpdate() {
    if (scanning || !scanned) {
        check_due = true; // once the library has answered
        return;
    }
    if (busy || checking || !GetStatus().installed ||
        !Homebrew::Emerald3ds::CheckDue(state.last_check, check_tried, Now())) {
        return;
    }
    // Its time is saved with its answer (Fetch): a try with no network does not use up the day
    check_tried = Now();
    Fetch();
}

void FrameDqxi::CheckNow(std::function<void(Homebrew::CheckResult)> done) {
    if (busy || !GetStatus().installed) {
        return;
    }
    if (checking) { // the daily check, or a press a moment ago: its answer
        waiting.push_back(std::move(done));
        return;
    }
    const s64 now = Now();
    if (!manual.Due(now)) { // pressed again within the gap: the last answer, no request
        done(*manual.last_result);
        return;
    }
    manual.Asked(now);
    waiting.push_back(std::move(done));
    Fetch();
}

void FrameDqxi::Fetch() {
    checking = true;
    emit Changed();
    OffThread(
        this,
        [] {
            const Homebrew::Reply r = Homebrew::GetText(std::string(D::kLatestUrl), kSmallReply);
            return r.error.empty() ? D::ParseLatest(r.body) : std::nullopt;
        },
        [this](const std::optional<D::Latest>& latest) {
            checking = false;
            // a release with no package to install is not an update
            const std::string tag = !latest ? "" : latest->package ? latest->tag : installed.version;
            const Homebrew::CheckResult result = Homebrew::ResultOf(tag, installed.version);
            if (latest) {
                state.latest_tag = tag;
                state.last_check = Now();
                SaveState();
                LOG_INFO(Frontend, "dqxi: latest release {}{}, installed {}", latest->tag,
                         latest->package ? "" : " (with no package)", installed.version);
            } else {
                LOG_WARNING(Frontend, "dqxi: the update check had no answer");
            }
            manual.Answered(result);
            emit Changed();
            auto done = std::exchange(waiting, {});
            for (auto& d : done) {
                d(result);
            }
        });
}

// ---- Uninstall ----

QString FrameDqxi::UninstallBody(bool, bool) const {
    return tr("Removes the English translation. Your game and its save data are kept.");
}

void FrameDqxi::Uninstall(QWidget* parent) {
    if (busy || !installed.in_library) {
        return;
    }
    QMessageBox box(QMessageBox::NoIcon, tr("Uninstall %1?").arg(Name()), UninstallBody(false, false),
                    QMessageBox::NoButton, parent);
    QPushButton* cancel = box.addButton(tr("Cancel"), QMessageBox::RejectRole);
    QPushButton* go = box.addButton(tr("Uninstall"), QMessageBox::AcceptRole);
    box.setDefaultButton(cancel);
    box.setEscapeButton(cancel);
    box.exec();
    if (box.clickedButton() != go) {
        return;
    }
    QPointer<QWidget> window(parent);
    UninstallNow(false, [window](const QString& error) {
        if (!window) {
            return;
        }
        if (error.isEmpty()) {
            QMessageBox::information(window, Name(), tr("%1 Uninstalled").arg(Name()));
        } else {
            QMessageBox::warning(window, Name(), error);
        }
    });
}

void FrameDqxi::UninstallNow(bool, std::function<void(QString)> done) {
    if (busy) {
        return;
    }
    SetBusy(true, tr("Uninstalling"), 0);
    OffThread(
        this, [] { return Mods::Default().Remove(D::kTitleId, D::kModId); },
        [this, done = std::move(done)](const Mods::RemoveOutcome& r) {
            if (r.ok) {
                FrameCrashGuard::NoteOff(D::kTitleId, Mods::CrashGuard::Item::Kind::Mod, D::kModId);
                manual = {};
                LOG_INFO(Frontend, "dqxi: uninstalled");
            }
            const QString error = r.ok ? QString{} : tr("Couldn't Remove Every File");
            if (!r.ok) {
                LOG_WARNING(Frontend, "dqxi: uninstall: {}", r.error);
            }
            SetBusy(false, error);
            Rescan();
            if (g_refresh_mods) {
                g_refresh_mods();
            }
            if (done) {
                done(error);
            }
        });
}

// ---- The test driver ----

void FrameDqxi::RunAutomatic(QWidget* parent) {
    // The library and the game list are read first, and the game runs when the run asks for that
    const bool running = FrameTestEnvInt("AZAHARFRAME_HOMEBREW_AUTO_RUNNING") == 1;
    if (!looked || scanning ||
        (running && Mods::Default().RunningTitle() != D::kTitleId)) {
        QPointer<QWidget> window(parent);
        QTimer::singleShot(200, this, [this, window] { RunAutomatic(window); });
        return;
    }
    const QString what = FrameTestEnv("AZAHARFRAME_HOMEBREW_AUTO_DO");
    if (what == QStringLiteral("uninstall")) {
        QPointer<QWidget> window(parent);
        UninstallNow(false, [this, window](const QString& error) {
            Finish(window, error, error.isEmpty() ? tr("%1 Uninstalled").arg(Name()) : QString{});
        });
        return;
    }
    if (what == QStringLiteral("update")) {
        if (!GetStatus().installed) {
            Finish(parent, QStringLiteral("not installed"), {});
            return;
        }
        QPointer<QWidget> window(parent);
        CheckNow([this, window](Homebrew::CheckResult result) {
            if (result == Homebrew::CheckResult::UpdateAvailable) {
                Update(window);
            } else {
                Finish(window, {}, Q(Homebrew::ResultText(result)));
            }
        });
        return;
    }
    const QString file = FindGame(parent, tr("Install %1").arg(Name()));
    if (file.isEmpty()) {
        Finish(parent, QStringLiteral("no game"), {});
        return;
    }
    OfferFolder(parent, file);
    Start(parent, installed.on ? Job::Reinstall : Job::Install, false);
}
