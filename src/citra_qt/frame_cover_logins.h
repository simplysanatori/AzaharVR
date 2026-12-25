// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// The player's RomM server and SteamGridDB key for covers (core/frame_cover_logins.h): adding,
// signing in and removing, asked in the in-game menu (its keyboard and its dialog) or in Azahar's
// window. The rows are in the menu's Settings tab and in Configure > General > UI.

#pragma once

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <QObject>
#include <QPointer>

#include "common/cover_strings.h"
#include "core/frame_cover_logins.h"

class QDialog;
class QWidget;

class FrameCoverLogins final : public QObject {
    Q_OBJECT

public:
    /// What the in-game menu does for it. A dialog's answer is 1 (confirm), 2 (extra) or 0.
    struct MenuHooks {
        struct Dialog {
            QString title, body, confirm, cancel, extra;
            std::vector<std::pair<std::string, std::string>> rows;
        };
        std::function<bool()> open; ///< the menu is open
        std::function<void(const Dialog&, std::function<void(int)> answer)> ask;
        std::function<void()> close; ///< takes the dialog away without an answer
        std::function<void(const QString&)> toast;
    };

    FrameCoverLogins(const std::string& dir, MenuHooks menu);
    ~FrameCoverLogins() override;

    /// The one there is (null before the main window made it).
    static FrameCoverLogins* Instance();

    Core::Covers::Logins& Store() {
        return logins;
    }
    /// For the rows: Waiting while it signs in.
    Common::CoverText::Login RomM() const;
    Common::CoverText::Login GridKey() const;

    /// A row was pressed: in the in-game menu (`window` null), or in a window of Azahar's.
    void PressRomM(QWidget* window);
    void PressGridKey(QWidget* window);

signals:
    void Changed();

private:
    struct SignIn; ///< one try, on a thread of its own

    void AskServer(QWidget* window);
    void AskKey(QWidget* window);
    void UseServer(const std::string& typed, QWidget* window);
    void UseKey(const std::string& typed);
    void StartSignIn(QWidget* window);
    void ShowCode(const QString& address, const QString& code);
    void EndSignIn(const Core::Covers::SignInResult& result);
    void CancelSignIn();
    /// The menu's keyboard; `done` gets the text of its confirm button only.
    void Keyboard(const char* hint, const char* confirm, int max_length,
                  std::function<std::string(const std::string&)> check,
                  std::function<void(const std::string&)> done);
    void Ask(QWidget* window, const MenuHooks::Dialog& dialog, std::function<void(int)> answer);

    Core::Covers::Logins logins;
    MenuHooks menu;
    std::unique_ptr<SignIn> sign_in;
    int sign_ins = 0;    ///< the tries so far
    bool typing = false; ///< the menu's keyboard is open
};

/// The two rows for a window of Azahar's: label and value.
QWidget* MakeCoverLoginRows(QWidget* parent);
