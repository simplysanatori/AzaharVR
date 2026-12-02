// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

// AzaharFrame qtfit: any gamepad moves through Azahar's windows (the game list, the menus,
// Configure, Properties, message boxes) when no game takes it: on the desktop, in Flat and on
// VR's window. D-pad or left stick: move (Tab order; in lists, combo boxes, sliders and tab bars
// their own way), A: press, B: back (closes a menu or dialog), X: the item's menu (a game's
// Properties), LB/RB: tabs (Configure's pages too), LT/RT and the right stick: scroll, View
// tapped: the menu bar. The timing is frame_xr/input/qt_pad_nav.h.
//
// It steps aside where something else has the pad: a running game, the Gamepads page or a
// Controls binding listening for a press, Flat's own game list steps and Flat menu B (the
// driving pad, frame_xr/controls.cpp), and in VR the Frame's own controllers (they have the
// beam).

#include <functional>
#include <vector>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include "frame_xr/input/flat_pads.h"
#include "frame_xr/input/qt_pad_nav.h"

class QTimer;
class QWidget;

class FramePadNav : public QObject {
    Q_OBJECT

public:
    struct Hooks {
        std::function<bool()> game_takes_pads; ///< a game runs, no menu over it
        std::function<bool()> flat_takes_back; ///< Flat's B (the Flat menu) has the pad's B
        std::function<bool()> flat_takes_list; ///< Flat steps the game list itself
        std::function<bool()> flat_takes_all;  ///< Flat's own question ("Switch to VR?") shows
        /// VR and Flat: B through the window mirror (`main_window`: no menu or dialog open);
        /// false with no mirror (the desktop: FramePadNav's own Escape).
        std::function<bool(bool main_window)> back;
    };

    FramePadNav(QWidget* main_window, Hooks hooks, QObject* parent = nullptr);
    ~FramePadNav() override;

    /// Starts reading the gamepads (about 60 times a second).
    void Start();

    /// One step in the window the pad works in now (the tests call it directly).
    void Apply(FrameXr::Input::NavAction action);
    /// The right stick: scrolls the focused page `stick` (-1..1, up positive) for `dt_s`.
    void ScrollBy(float stick, float dt_s);
    /// That window: an open menu, else a modal dialog, else the active window; on VR's window
    /// (no active window there) the main window. nullptr when Azahar is not in front.
    QWidget* Target() const;

    /// The tests (frame_menu_sweep.cpp): how many of `window`'s controls that take focus the
    /// D-pad reaches from its focus (or its first control); `missed` names the others.
    static int Reachable(QWidget* window, int* total, QStringList* missed);

    /// Whether the windows have the pads now (Tick's last decision).
    bool Active() const {
        return active;
    }

protected:
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    void Tick();
    void UpdateRing();
    void Key(QWidget* window, int key, Qt::KeyboardModifiers mods = Qt::NoModifier);
    void Move(QWidget* window, QWidget* focus, FrameXr::Input::NavAction action);
    void Accept(QWidget* window, QWidget* focus);
    void Options(QWidget* focus);
    void ChangeTab(QWidget* window, QWidget* focus, int step);
    void Page(QWidget* window, QWidget* focus, int step);
    void OpenMenuBar(QWidget* window);
    void Back(QWidget* window);
    bool Listening(QWidget* window) const;

    QPointer<QWidget> main;
    Hooks hooks;
    QTimer* timer = nullptr;
    FrameXr::Input::PadNav nav;
    FrameXr::Input::FlatPadPicker picker; ///< the pad that changed last leads
    bool active = false;
    int pad = -1;
    std::vector<InputCommon::SDLPadInfo> infos;
    std::vector<InputCommon::SDLPadState> states;
    std::vector<InputCommon::SDLPadState> allowed;
    std::uint64_t generation = ~std::uint64_t{0};
    std::int64_t last_ns = 0;
    float scroll_rest = 0.0f;
    /// The pad's focus, drawn around the focused widget: a dialog in VR is never the active
    /// window (the main window keeps it for gamescope), so Qt draws no focus there.
    QPointer<QWidget> ring;
    bool ring_wanted = false; ///< since the pad's last step; a click hides it
};
