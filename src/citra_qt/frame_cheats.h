// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame cheatstab: the Qt side of the in-game menu's Cheats segment (Mods tab). It reads the
// running game's cheats (core/cheats/online.h) into the segment's model
// (frame_xr/menu/cheats_tab.h), publishes it to the menu (FrameXr::SetInGameMenuCheats), and does
// what the segment asks: a cheat on or off (live, saved) and Download (both sources, on a worker
// thread). GUI thread only.

#pragma once

#include <functional>
#include <string>
#include <vector>

#include <QObject>

#include "common/common_types.h"
#include "frame_xr/menu/cheats_tab.h"

namespace Core {
class System;
}
namespace FrameXr {
struct MenuRequest;
}

class FrameCheats : public QObject {
public:
    /// `menu_open`: whether the in-game menu is open (the list is read again every second
    /// then, for changes made in Azahar's window).
    FrameCheats(Core::System& system, std::function<bool()> menu_open, QObject* parent);
    /// AzaharVR sm3dl: saves the running game's own settings file (a built-in fix's switch).
    void SetSaveGameSettings(std::function<void()> save) {
        save_game_settings = std::move(save);
    }
    ~FrameCheats() override;

    /// The in-game menu opened on this game: read its cheats and publish them.
    void Open(u64 title_id, const std::string& game_path);
    /// One of the segment's commands (ToggleCheat, DownloadCheats).
    void Command(const FrameXr::MenuRequest& request);

private:
    void Publish();
    void Download();
    void SetCheat(int index, bool on);
    // AzaharFrame ui2: Add Cheat: the name, then the code (the game's keyboard in VR, dialogs in
    // Flat), then the cheat is added, off, and the file saved.
    void AddCheat();
    void AskName(u64 id);
    void AskCode(u64 id, const std::string& name);
    void AddFlat(u64 id);
    void StoreCheat(u64 id, const std::string& name, const std::string& code);
    /// The title of the game running now, 0 when none (AzaharFrame integ).
    u64 RunningTitle() const;

    Core::System& system;
    u64 title_id = 0;
    std::string game_path;
    FrameXr::Menu::DownloadState download = FrameXr::Menu::DownloadState::Idle;
    std::string status;
    FrameXr::Menu::CheatsModel model; ///< as last published
    bool published = false;
    std::function<bool()> menu_open;
    bool adding = false; ///< AzaharFrame ui2: Add Cheat's keyboard is open
    /// AzaharVR sm3dl: the list's entries after the game's own: which built-in fix each is
    /// (the list as last published), -1 for the game's cheats.
    std::vector<int> builtin_at;
    std::function<void()> save_game_settings;
};
