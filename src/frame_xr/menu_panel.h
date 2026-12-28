// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame tabmenu
// Internal: the in-game menu in VR (menu/tab_menu.h) on a quad in front of the paused game, on
// the XR thread. Each frame it reads the settings into the menu's model, casts the controller
// rays at the quad, and turns trigger (or A) clicks, B, the sticks and a beam's rest into what
// the menu shows and does. The pixels are drawn on a thread of its own (a redraw takes a few
// milliseconds, too long for a frame) and uploaded without waiting (vis/async_overlay.h).
//
// What the menu does is mostly the Qt side's (FrontendHooks::menu_request): pausing, save
// states, the settings files. A setting is also set here at once, so the menu shows it in the
// next frame; the Qt side sets it again and saves it (per game when Per-Game is chosen).
//
// Controls: Trigger or A clicks (on release, where it was pressed); a held slider follows the
// beam. B closes an open drop-down menu, then a slot list or a page of Graphics, then the menu
// (Continue). Either stick up or down scrolls a list (faster the further it is pushed and the longer it is held; a
// tap moves a row); a press that moves drags the list, and the scrollbar can be held and dragged
// or clicked to page (AzaharFrame scroll, menu/list_scroll.h). A beam that rests 0.6 s on a
// setting shows a one-line tooltip.

#pragma once

#include <array>
#include <condition_variable>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "frame_xr/optimize_probe.h"
#include "frame_xr/frame_xr.h"
#include "frame_xr/input/default_bindings.h"
#include "frame_xr/input/input_frame.h"
#include "frame_xr/menu/remap.h"
#include "frame_xr/menu/tab_menu.h"
#include "frame_xr/vis/async_overlay.h"
#include "frame_xr/vis/help_content.h" // AzaharVR pchelp

namespace FrameXr {

class Runtime;

class MenuPanel {
public:
    MenuPanel();
    ~MenuPanel();

    /// What the menu needs from VrUi (XR thread).
    struct Host {
        std::function<void(const MenuRequest&)> request; ///< to the Qt side
        std::function<void()> reset_position;
        std::function<void()> swap_screens;
        std::function<void()> fill_view; ///< AzaharFrame fovaxis: Fill View (Immersive::FillView)
        /// AzaharVR: Position's Move Screens (PC schemes): the menu goes, the grips grab.
        std::function<void()> move_screens;
        /// AzaharFrame kiufix: Calibrate Aim (Direct Aim; kiuaim2: Check Aim): start it (the menu
        /// then closes), and its Reset (the game's map goes); whether the game has one, whether
        /// it can.
        std::function<void()> calibrate_aim;
        std::function<void()> reset_aim_calibration;
        bool aim_calibrated = false;
        bool aim_calibration_ok = false;
        bool curve_ok = true;       ///< the runtime takes cylinder layers (Screen Curve)
        bool passthrough_ok = true; ///< the runtime offers passthrough (Background)
        Menu::Streamer streamer = Menu::Streamer::Other; ///< PC: for Chroma Key's tip
        bool second_free = false;   ///< the Secondary Screen has a place of its own (Screen Gap)
        int primary_size_pct = 100; ///< live Primary Screen scale in percent (50..1000)
        int secondary_size_pct = 100; ///< live detached Secondary Screen scale in percent (25..1000)
        std::function<void(int)> set_primary_size;
        std::function<void(int)> set_secondary_size;
    };

    /// After a session exists: the swapchain, the drawing thread.
    void Create(Runtime& rt);
    /// Before the session is destroyed.
    void DestroyXr();

    /// Any thread (the Qt side, as the menu opens): the game's title, its save state slots
    /// (slot 0 is the quick save) and whether it can have settings of its own (a title id).
    void SetInfo(const std::string& title, const std::vector<MenuSaveSlot>& slots, bool per_game);

    /// XR thread: the menu opens here, this wide (metres); `stats` are the Stats tab's rows, a
    /// list per group (AzaharVR statsorder).
    void Open(const XrPosef& pose, float width_m,
              std::vector<std::vector<std::pair<std::string, std::string>>> stats);
    /// XR thread, after Open: on the Settings tab.
    void ShowSettings();
    /// XR thread: the menu closed (or shows Azahar's window instead).
    void Close();
    /// XR thread: back from Azahar's window, on the tab it was on.
    void Resume();
    /// XR thread: AzaharVR Optimize's result (optimize_probe.h): the game's remembered level,
    /// Dynamic Resolution on where the core has it, then Internal Resolution; at the scope the
    /// menu was on.
    void ApplyOptimize(const Optimize::Plan& plan, Host& host);
    bool IsOpen() const {
        return open;
    }

    /// XR thread, each frame the menu shows: input, a redraw when anything changed, the quad.
    /// `cursor` gets the pointer dot's pose while a beam is on the menu.
    void Frame(const FrameInfo& info, const Input::InputFrame& in, bool have_input, Host& host,
               std::vector<Quad>& layers, std::optional<XrPosef>& cursor);

    XrPosef Pose() const {
        return pose;
    }
    /// XR thread: AzaharVR menugrab: moved by a grip (VrUi::MoveMenuByGrip).
    void Move(const XrPosef& at) {
        pose = at;
    }
    float Width() const {
        return width_m;
    }
    /// AzaharFrame kbd: the game's keyboard (swkbd_panel.h) draws on this swapchain while the
    /// menu is closed; Forget then makes the menu draw itself again before it next shows.
    Vis::AsyncOverlay& Chain() {
        return chain;
    }
    void Forget() {
        posted_any = false;
        stale = true;
        stale_uploaded = false;
    }
    float Height() const {
        return width_m * Menu::kPanelH / Menu::kPanelW;
    }
    /// AzaharFrame kiuaim: the Angel's Aim page's Bottom Screen page is on view (XR thread).
    bool AimBottomPageOpen() const {
        return open && Menu::AimBottomPageOpen(model, view);
    }
    /// AzaharVR: the controller scheme in use (controls.cpp sets it each frame): Edit Controls
    /// listens to what the game gets from a PC controller (its grips as L and R, ...).
    Input::ControllerScheme scheme = Input::ControllerScheme::Frame;

private:
    struct Shared;
    void BuildModel(const Host& host);
    void Click(Menu::Target t, Host& host);
    void SetSetting(Menu::Id id, int value, Host& host);
    /// AzaharFrame useglobal: the row's setting follows the global value again (its chip).
    void UseGlobal(Menu::Id id, Host& host);
    /// The Games tab (games_tab.h): before the press, the left stick and the D-pad move its focus
    /// and A presses it. Returns whether A was the focus's.
    bool GamesInput(const Input::InputFrame& in, bool enabled, bool on_panel, float x, float y,
                    bool a_edge, Host& host);
    bool GamesClick(Menu::Target t, Host& host); ///< its part of Click: whether it was its own
    void GamesAction(int item, Host& host);      ///< an item of a tile's Options
    void GamesDownload(Host& host);              ///< Download Thumbnails, for the games shown
    void GamesTitleScroll(float dt);             ///< the pointed at tile's cut title
    void Worker();
    void BeginEdit();
    void EditChanged(Menu::Remap::Event e, Host& host);
    void EditInput(const Input::InputFrame& in, bool have_input, float dt, Host& host);

    // XR thread.
    Vis::AsyncOverlay chain;
    XrPosef pose{{0, 0, 0, 1}, {0, 0, -1}};
    float width_m = 1.0f;
    bool open = false;
    uint32_t layers_shown = 0; ///< MenuModel::layers_shown, since the menu opened
    Menu::MenuModel model;
    Menu::MenuView view;
    Menu::MenuLayout layout; ///< as last drawn
    std::vector<std::vector<std::pair<std::string, std::string>>> stats;
    int scope = 0;
    int controls_page = 0;
    /// AzaharVR pchelp: the Controls tab's text rows (MenuModel::controls_text_rows), and the
    /// controllers, console and bindings they were counted for.
    std::array<int, 2> text_rows{};
    Vis::HelpBindings text_rows_bindings;
    Vis::HelpContext text_rows_ctx;
    bool text_rows_counted = false;
    std::array<bool, 2> trigger_down{};
    bool a_down = false, b_down = false;
    int active_hand = 1;
    int press_hand = -1; ///< the hand that holds a press (-1: none)
    // AzaharFrame scroll: the lists' scrolling (menu/list_scroll.h): the sticks, the scrollbar
    // held, the list dragged by a press (and its fling); the same in every list.
    Menu::Scrolling::StickScroll stick_scroll;
    Menu::Scrolling::BarPress bar_press;
    Menu::Scrolling::DragScroll list_drag;
    // The Games tab's focus: a held direction, and where the beam was as it last moved.
    Menu::Focus::DirRepeat games_dir;
    bool games_shown = false;
    bool games_x_down = true;
    Menu::Target games_pointed;  ///< the tile whose cut title scrolls by, and for how long
    float games_pointed_s = 0.0f;
    float games_x = 0.0f, games_y = 0.0f;
    Menu::GamesTabModel games_seen;
    Menu::GamesView games_view_seen;
    float press_s = 0.0f; ///< seconds the press has held (the drag's clock)
    Menu::Tab scroll_tab = Menu::Tab::Main;
    float scroll_seen = 0.0f; ///< the scroll as the last frame left it
    /// What `layout` was drawn for: a page just opened or left isn't drawn yet.
    Menu::Page layout_page = Menu::Page::Tabs;
    bool layout_browser = false;
    Menu::BrowserReturn browser_return;
    /// The Cheats list's For Another Version section, open or not, per game (by title) for
    /// this session only (never saved).
    std::map<std::string, bool> cheats_other_open;
    std::map<std::string, std::set<std::string>> cheats_toggled_groups;
    std::string cheats_other_game;
    Menu::Id rest_id = Menu::Id::None; ///< what the beam rests on, for the tooltip
    int rest_index = -1; ///< AzaharFrame modcat: the resting target's index (ModVersion)
    long long textures_told_ms = -1; ///< when TexturesShown was sent for the segment showing now
    long long catalog_ask_ms = -1; ///< AzaharFrame jsoncrash: when Install Mods last asked for its list
    int turned_off_seen = 0; ///< AzaharFrame compat: ModsListModel::turned_off_serial last shown
    float rest_s = 0.0f;
    XrTime last_time = 0;
    int64_t last_hover_sound_ns = 0;
    uint64_t posted = 0;   ///< redraws asked for
    uint64_t uploaded = 0; ///< the newest drawn pixels uploaded
    bool posted_any = false;
    bool stale = false, stale_uploaded = false; ///< AzaharFrame kbd: Forget
    // AzaharFrame remap: Edit Controls. `edit_buttons` is the profile's 3DS buttons as last
    // written; `edit_table` the same as the state machine's table (to see what changed).
    Menu::Remap remap;
    std::array<std::string, Menu::kRemapButtons> edit_buttons;
    Menu::RemapTable edit_table{};
    // AzaharFrame padsui: the profile's Circle Pad and C-Stick, the same as stick routes.
    std::array<std::string, 2> edit_analogs;
    Menu::RemapSticks edit_sticks = Menu::kDefaultSticks;
    std::array<bool, 11> edit_prev{};
    Input::InputFrame edit_prev_in{}; ///< AzaharVR: PcScheme::ListenFrame's last frame
    bool edit_b_prev = true;
    /// AzaharFrame pads: the device Edit Controls edits ("frame", a gamepad's id, "mouse"), and
    /// whether its next button is being listened for (frame_xr/input/devices.h).
    std::string edit_device{"frame"};
    bool edit_pad_by_label = false;
    bool edit_pad_listening = false;
    /// AzaharFrame padsui: the mouse's Pointer Test cursor (0..1 on the bottom screen).
    Input::Vec2f mouse_test{0.5f, 0.5f};
    bool mouse_test_started = false;
    void BeginDeviceEdit(const std::string& id, bool by_label);
    Menu::MenuModel posted_model;
    Menu::MenuView posted_view;

    // The drawing thread and what it shares with the XR thread.
    std::unique_ptr<Shared> shared;
    std::thread worker;
};

} // namespace FrameXr
