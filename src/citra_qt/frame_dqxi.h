// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR dqxi: the Dragon Quest XI (English) package (core/homebrew/dqxi.h): its dialogs and steps.
// Install: the player's own Dragon Quest XI (found, else asked for; its folder offered to the game list),
// then the mod library downloads World Tree Translation's latest release from GitHub and builds the
// game's changed files from it. The game's file is only read. Installed, turned off or gone is what the
// library says, so the Mods tab and this row always agree; Update and Reinstall are the library's
// Reinstall, which keeps the old files until the new ones are done; Uninstall removes the translation,
// never the game or its save. While the game runs the library stages it for the next start.

#pragma once

#include <functional>
#include <vector>
#include <QString>
#include "citra_qt/frame_homebrew.h"
#include "core/homebrew/dqxi.h"

class FrameDqxi : public HomebrewPackager {
    Q_OBJECT
public:
    FrameDqxi(const Homebrew::PackageInfo& info, QObject* parent);
    ~FrameDqxi() override;

    Status GetStatus() const override;
    void Install(QWidget* parent) override;
    void Update(QWidget* parent) override;
    void CheckForUpdate() override;
    void CheckNow(std::function<void(Homebrew::CheckResult)> done) override;
    bool ApplyBootSettings(const QString& path) override;
    void Rescan() override;
    void Uninstall(QWidget* parent) override;
    void UninstallNow(bool delete_save, std::function<void(QString)> done) override;
    QString UninstallBody(bool has_save, bool delete_save) const override;

    /// Developer and test runs: AZAHARFRAME_HOMEBREW_AUTO=dqxi runs AZAHARFRAME_HOMEBREW_AUTO_DO
    /// ("install" by default, "update": Check for Updates, then Update, "uninstall") at start with no
    /// dialog; the game is the one found, or AZAHARFRAME_HOMEBREW_ROM. AZAHARFRAME_HOMEBREW_AUTO_RUNNING=1
    /// waits until the game runs, AZAHARFRAME_HOMEBREW_AUTO_FOLDER=1 answers Yes to Add Its Folder,
    /// AZAHARFRAME_HOMEBREW_AUTO_CANCEL=N presses Cancel at N %. The result is logged, and
    /// AZAHARFRAME_HOMEBREW_AUTO_QUIT=1 then quits (a running game asks first).
    bool Automatic() const override {
        return automatic;
    }

    /// The Mods tab read a game's mods again (frame_mods.cpp): this one may have come, gone or been
    /// turned on or off there.
    static void ModsListed(u64 title_id, const std::vector<Mods::ModInfo>& loaded);
    /// Its mods changed some other way (frame_crash_guard.cpp).
    static void ModsChanged(u64 title_id);
    /// The Mods tab's lists read again, after an install or uninstall here (citra_qt.cpp).
    static void SetModsRefresher(std::function<void()> refresh);

private:
    enum class Job { Install, Reinstall, Update };

    void SetInstalled(const Homebrew::Dqxi::Installed& found, const QString& game);
    /// The game's file, found or asked for; "" when there is none (the player was told, or cancelled).
    QString FindGame(QWidget* parent, const QString& title);
    /// Why a file can't be used, "" when it can.
    QString Refusal(const QString& file) const;
    /// Offers the folder of a game the list doesn't show.
    void OfferFolder(QWidget* parent, const QString& file);
    bool ConfirmSource(QWidget* parent, const QString& title);
    void Start(QWidget* parent, Job job, bool replace);
    void Ended(QWidget* parent, Job job, const Mods::InstallOutcome& outcome);
    void Finish(QWidget* parent, const QString& error, const QString& done_text);
    void Warn(QWidget* parent, const QString& title, const QString& text);
    void SetBusy(bool busy, const QString& status, int progress = -1);
    void Fetch();
    void SaveState();
    void RunAutomatic(QWidget* parent);

    std::string state_file;
    Homebrew::Dqxi::State state;
    Homebrew::Dqxi::Installed installed;
    QString game;        ///< the player's game file, "" not found
    bool scanned = false; ///< `installed` was read once
    bool looked = false;  ///< and `game`, with the game list read: "" is not found, not just not yet
    bool scanning = false, scan_again = false;
    bool check_due = false; ///< the daily check waits for the scan
    bool busy = false;
    int progress = -1;
    QString status;
    bool checking = false;
    bool automatic = false;
    std::vector<std::function<void(Homebrew::CheckResult)>> waiting;
    Homebrew::ManualCheck manual;
    s64 check_tried = 0; ///< the daily check's last try of this run (Emerald3ds::CheckDue)
};
