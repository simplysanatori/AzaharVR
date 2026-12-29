// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Internal: what the XR thread does with the controllers each frame. In a game:
// the Frame controllers drive the virtual pad and the bottom-screen touch
// (frame_xr/input), grab and push the top screen (the bottom one follows it), the
// right stick click resets both in front of the head, holding View stops the game.
// Without a game: Azahar's own Qt window mirrored on a panel (frame_xr/qt_mirror) or,
// when the Qt side set no home panel, the application picker panel (frame_xr/picker),
// pointed at with either controller. A pointer dot is drawn where the ray hits a panel.

#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "frame_xr/frame_xr.h"
#include "frame_xr/immersive_layout.h" // 1.2.0 fix lane B: Layout::ScaleChord
#include "frame_xr/input/actions.h"
#include "frame_xr/input/hand_joints.h"
#include "frame_xr/kiu_camera_tap.h" // AzaharFrame kiucam
#include "frame_xr/kiu_first_person.h" // AzaharFrame kiupanel: Hand
#include "frame_xr/input/chord_latch.h"
#include "frame_xr/input/flat_vr_hold.h" // AzaharFrame flat
#include "frame_xr/input/input_bridge.h"
#include "frame_xr/input/key_device.h"   // AzaharFrame keys
#include "frame_xr/input/mouse_pointer.h" // AzaharFrame padsui
#include "frame_xr/input/pose_guard.h"    // AzaharFrame ctrlglitch
#include "frame_xr/input/reticle.h"       // AzaharFrame mouse
#include "frame_xr/input/screen_rig.h"  // AzaharFrame vrsize
#include "frame_xr/input/ds_follow.h"   // AzaharVR ds-follow3d
#include "frame_xr/input/screen_view.h" // AzaharFrame screenswap
#include "frame_xr/keyboard/keyboard_panel.h" // AzaharFrame keyboard
#include "frame_xr/menu_panel.h"            // AzaharFrame tabmenu
#include "frame_xr/swkbd_panel.h"           // AzaharFrame kbd
#include "frame_xr/overlays.h"
#include "frame_xr/qt_mirror/mirror_panel.h"
#include "frame_xr/side_panel_place.h" // AzaharVR sidepanel
#include "frame_xr/startup_escape.h" // AzaharFrame memguard
#include "frame_xr/vis/visuals.h" // AzaharFrame vrvis
#include "frame_xr/vis/panel_hold.h" // AzaharFrame kiu140
#include "frame_xr/vis/wrist_screen.h" // AzaharFrame kiuwrist

namespace frame_xr::picker {
class Library;
class Picker;
} // namespace frame_xr::picker

namespace FrameXr {

class Runtime;
namespace Immersive {
struct ScreenLayers;
}

class VrUi {
public:
    VrUi();
    ~VrUi();

    /// Once, with the instance: the picker library (kept across sessions).
    void Init();
    /// After a session exists: actions (suggest + attach), uploads. Again for each session.
    bool Create(Runtime& runtime);
    /// Before the session is destroyed: what Create made.
    void DestroyXr();
    /// With the instance: everything.
    void Destroy();

    /// XR thread, about 120 times a second while flat (no session): the gamepad from
    /// SetFlatInput through the same mapper as in VR (no aim: no touch, no pointing).
    void FlatFrame(int64_t now_ns);
    void FlatMenuFrame(const Input::InputFrame& in, int64_t now_ns); // AzaharFrame flat4
    /// AzaharFrame flat: for the flat summary line, the gamepad input since the last call
    /// ("gamepad, 12 changes", "no gamepad"). XR thread.
    std::string TakeFlatInputSummary();
    /// XR thread: a session was made (true) or ended (false). Tells the Qt side.
    void NotifyVr(bool vr);

    /// XR thread, once per frame after the views were located. Applies drags to the
    /// screen placement and appends the picker / pointer quads to `layers`.
    void Frame(Runtime& runtime, const FrameInfo& info, std::vector<Quad>& layers);
    /// AzaharVR xreblue: the last Frame's input, screen/menu frame and visuals, in ms (the frame
    /// loop's "frame work" split, app.cpp PhasesText).
    double split_ms[3]{};
    /// AzaharFrame vrvis, app.cpp after Frame: the controller models' layer (or null) and the
    /// beams and pointer dots that go over it.
    const XrCompositionLayerBaseHeader* TopLayers(std::vector<Quad>& top, std::size_t used) const {
        return visuals.TopLayers(top, used);
    }
    std::size_t MaxLayers() const {
        return visuals.MaxLayers();
    }
    /// AzaharFrame ctrlfront, app.cpp: whether a panel quad of this swapchain hides the part of
    /// a controller behind it (vis/model_plane.h): not the in-game menu's dim quad, the pointer
    /// dots or the mouse ring, which are see-through.
    bool HidesControllers(XrSwapchain swapchain) const {
        return swapchain != dim_chain.handle && swapchain != cursor_chain.handle &&
               swapchain != ring_chain.handle;
    }
    void SetOccluders(std::vector<Vis::Occluder>&& occluders) {
        visuals.SetOccluders(std::move(occluders));
    }
    /// AzaharFrame projscreen (vis/proj_screen.h), app.cpp: before Frame; after the screens.
    /// `diorama`, `frame_gen`: the projection path was chosen for the 3D Diorama, Frame Generation.
    void SetScreensInProjection(bool on, float scale, bool diorama, bool frame_gen) {
        visuals.SetScreensInProjection(on, scale, diorama, frame_gen);
        in_projection = on; // AzaharFrame kiucam
    }
    /// AzaharFrame kiucam, app.cpp: the fade round a camera switch in Angel's Aim, 1 to 0.
    float CameraBrightness(int64_t display_time) const {
        return camera_switch.Brightness(display_time);
    }
    Vis::ProjLayer ProjectionScreens(Runtime& runtime, const Vis::ProjScreens& screens) {
        return visuals.ProjectionScreens(runtime, screens);
    }

    /// AzaharFrame screenswap, XR thread (app.cpp, while building the layers): where each 3DS
    /// screen goes for the screens immersive.cpp gives (Immersive::Screens), with the focus
    /// (right stick click) and hiding (left stick click) applied. When `swapped` is false the
    /// screens go where `shown` says, and only `bottom_visible` is new (the bottom screen hidden
    /// by the left stick click).
    struct ScreenDraw {
        bool swapped = false; ///< the bottom screen is in focus: use the poses and sizes below
        bool top_visible = true;
        bool bottom_visible = true;
        XrPosef top_pose{{0, 0, 0, 1}, {0, 0, 0}};
        XrExtent2Df top_size{};
        XrPosef bottom_pose{{0, 0, 0, 1}, {0, 0, 0}};
        XrExtent2Df bottom_size{};
        /// AzaharFrame curve: above 0, the screen is a cylinder layer of this radius (screen_rig.h).
        float top_curve = 0.0f;
        float bottom_curve = 0.0f;
    };
    ScreenDraw ScreenDrawFor(const Immersive::ScreenLayers& shown) const;
    bool BottomFocused() const {
        return screen_view.bottom_focus();
    }
    /// AzaharFrame flash, XR thread after Frame: the game is played on view: running, no VR menu
    /// (or the pause it holds), no game keyboard. Motion Clarity flashes only then (menus and a
    /// paused game stay steady).
    bool PlayOnView() const {
        return game_running && !menu_open && !menu_shown && !swkbd_shown;
    }
    /// AzaharFrame flash, XR thread after Frame: what the panels are now (the VR menu or the
    /// game's keyboard, the game, home with Azahar's window, home with the picker), for the fixed
    /// layer positions (layer_slots.h): a new one starts a new list.
    uint32_t LayerContext() const {
        if (menu_shown || swkbd_shown) {
            return menu_window ? 2 : 1;
        }
        if (game_running) {
            return kGameContext;
        }
        return mirror.Enabled() ? 4 : 5;
    }
    /// AzaharFrame flash2: LayerContext while the game is played (no VR menu or keyboard).
    static constexpr uint32_t kGameContext = 3;
    /// AzaharFrame curve: the Screen Curve (degrees) for the screens as `shown`: 0 unless they
    /// are the normal screens (not the immersive ones) and the runtime takes cylinder layers.
    uint32_t CurveFor(const Immersive::ScreenLayers& shown) const;
    /// Bends the screens as Screen Curve and Screen Gap have them.
    void BendScreens(Input::ScreenQuads& quads, const Immersive::ScreenLayers& shown) const;

    // GUI thread.
    void SetFrontendHooks(FrontendHooks hooks);
    /// AzaharVR ptguard: a global setting changed from the XR side, for the Qt side to save.
    void RequestSetting(MenuSetting setting, int value);
    void SetGameRunning(bool running);
    void SetLibraryDirs(const std::vector<LibraryDir>& dirs);
    // Any thread: the mirrored Qt window replaces the picker (frame_xr/qt_mirror).
    void SetHomePanel(std::function<void(const HomePanelEvent&)> on_event);
    void SetHomePanelImage(std::shared_ptr<const HomePanelImage> image);
    void SetHomePanelListNav(bool enabled) { // AzaharFrame gamelist
        mirror.SetListNav(enabled);
    }
    void SetInGameMenu(bool open);
    // AzaharFrame tabmenu: any thread.
    void SetInGameMenuWindow(bool window);
    void SetInGameMenuInfo(const std::string& title, const std::vector<MenuSaveSlot>& slots,
                           bool per_game);
    void SetFlatInput(FlatInputSource source);
    /// AzaharFrame flat: the "Switch to VR?" question opened (Qt) or closed. Any thread.
    void SetFlatVrPrompt(bool open);

private:
    void GameFrame(Runtime& runtime, const FrameInfo& info, const Input::InputFrame& in,
                   bool have_input, std::vector<Quad>& layers);
    void PickerFrame(Runtime& runtime, const FrameInfo& info, const Input::InputFrame& in,
                     bool have_input, std::vector<Quad>& layers);
    void MenuFrame(Runtime& runtime, const FrameInfo& info, const Input::InputFrame& in,
                   bool have_input, std::vector<Quad>& layers);
    void EnterMenu();
    void LeaveMenu(const Input::InputFrame& in);
    /// Buttons held as the in-game menu closed stay away from the game until let go.
    void FilterAfterMenu(Input::InputFrame& in);
    void ResetPlacement(Runtime& runtime);
    /// AzaharFrame kiucam: Angel's Aim's Camera (FirstPerson::ViewFor's number) as the menu's row
    /// sets it, for the game on view.
    void SwitchCamera(int view);
    /// AzaharFrame curve: grip + D-pad up (+1) or down (-1) on the normal screens.
    void StepScreenCurve(int dir);
    /// AzaharFrame layout: the next Screen Layout (left stick click held 1 s), with its toast.
    void CycleScreenLayout();
    /// AzaharFrame controls: the hint chip under the held screens (or low in front of you for
    /// the immersive screen).
    /// AzaharFrame move: with `held`, under that screen (Detach Screens), and without the curve
    /// unless `curve`.
    void ShowGripHint(bool immersive, const Input::ScreenQuads& quads, bool swapped,
                      const Input::PanelQuad* held = nullptr, bool curve = true);
    /// AzaharFrame move: once a frame. The per-game placement at a game's start, and the changes
    /// of Detach Screens (Off links the second slot again) and of Screen Layout (re-places it).
    void WatchPlacement(bool game_on);
    /// AzaharFrame move: this game's placement into screen-placement.txt (or out of it).
    void SavePlacement(const char* why);
    void SaveLinkedSecondary(); ///< the linked Secondary's size, if a grip changed it: per game
    void ErasePlacement();
    void WritePlacementFile();
    /// AzaharVR sidepanel: the PokeDaisy Side Panel held by a grip (its beam on it), once a frame
    /// in a game: moves and sizes it, saves it when let go, and takes that grip and stick out of
    /// `in` until the grip is let go.
    void HoldSidePanel(Runtime& rt, const FrameInfo& info, Input::InputFrame& in);
    /// This game's place into side-panel.txt (none: out of it).
    void SaveSidePanel();
    /// Both bumpers + View + Menu outside a game (the mapper finds it in a game): once per chord.
    bool ModeChord(const Input::InputFrame& in);
    /// Asks the Qt side to switch between VR and flat (FrontendHooks::toggle_vr).
    void RequestToggleVr(const char* where);
    /// View, then a bumper (the mapper's quick_save / quick_load): asks the Qt side.
    void RequestQuick(const Input::PanelCommands& cmd, const char* where);
    /// View, then the Right Trigger (the mapper's toggle_fast_forward): asks the Qt side.
    void RequestFastForward(const Input::PanelCommands& cmd, const char* where);
    /// Everything held stays away from the game until let go (a new mode, the menu closed).
    void SwallowHeld();
    void AddCursor(const XrPosef& pose, float size_m, std::vector<Quad>& layers);
    // AzaharFrame keyboard: Azahar's window and the headset keyboard under it (frame_xr/keyboard).
    void WindowFrame(Runtime& runtime, const FrameInfo& info, const Input::InputFrame& in,
                     bool have_input, std::vector<Quad>& layers, float dot_m);

    Input::Actions actions;
    Input::InputBridge bridge;
    Kiu::CameraTap::Switch camera_switch; ///< AzaharFrame kiucam, XR thread only
    bool menu_on_settings = false;        ///< the menu opens on its Settings tab next
    bool in_projection = false;           ///< the top screen goes to the projection layer
    Input::ScreenView screen_view; ///< AzaharFrame screenswap: focus and hiding, XR thread only
    Input::DsFollow ds_follow;     ///< AzaharVR ds-follow3d: DS Primary Screen: 3D Screen
    /// AzaharFrame vrsize: grip + D-pad turns the held screen a step (XR thread only).
    Input::ScreenRig::DpadNudger nudger;
    /// AzaharFrame curve: the runtime takes cylinder layers (XR_KHR_composition_layer_cylinder).
    bool cylinder_ok = false;
    bool normal_dragging = false; ///< a grip held the normal screens last frame (for the log)
    // AzaharFrame move: Detach Screens (input/screen_rig.h), XR thread only.
    Input::ScreenRig::FreeGrab free_grab;
    bool free_held = false;      ///< a grip moves a free slot
    bool free_held_main = false; ///< ... the main one
    bool free_rebase = false;    ///< the slot moved under the hand: take the grab again
    float free_distance = 0.0f;  ///< its distance from the eyes
    float linked_secondary_scale = 1.0f; ///< smooth stick resize accumulator for linked Secondary
    bool linked_secondary_dirty = false; ///< linked Secondary size changed during this grip hold
    /// This game's place is an old one from the floor, not yet turned: the origin was still being
    /// measured when it was read (WatchPlacement).
    bool placement_from_floor = false;
    bool placement_live = false; ///< this game's placement was loaded (WatchPlacement)
    uint64_t placement_title = 0;
    uint32_t seen_detach = 0;
    uint32_t seen_layout = 0;
    bool seen_free_pos = false;
    Input::ScreenRig::PlacementFile placement_file;
    bool placement_file_read = false;
    // AzaharVR sidepanel: the Side Panel's place in this game (none: beside the Primary Screen),
    // the file, the hand holding it (-1 none), the grips' hysteresis and the grips taken from the
    // game until let go. XR thread only.
    std::optional<SidePanel::Place> side_place;
    SidePanel::PlaceFile side_file;
    SidePanel::Grab side_grab;
    int side_hand = -1;
    std::array<bool, 2> side_grip_down{};
    std::array<bool, 2> side_grip_taken{};
    bool actions_ok = false;
    /// AzaharVR: the controller scheme of the interaction profile in use (the Frame's on the
    /// Frame's build, and until a profile is known), the profile-change count it was looked up
    /// at, the game whose left-stick D-pad mode the scheme holds, and a PC scheme's grips taken
    /// out of the game's frame until the bridge reads them (they are L and R, never a grab).
    Input::ControllerScheme controller_scheme = Input::ControllerScheme::Frame;
    uint32_t profile_changes_seen = 0;
    /// AzaharVR pchelp: the profile's own scheme, and the Controllers setting last applied over
    /// it (controller_choice.h); controller_scheme is the one chosen.
    Input::ControllerScheme detected_scheme =
#ifdef AZAHARVR_QUEST
        Input::ControllerScheme::Touch;
#else
        Input::ControllerScheme::Frame;
#endif
    uint32_t controller_type_seen = ~0u;
    uint64_t dpad_mode_title = 0;
    std::array<float, Input::kNumHands> pc_grips{};
    bool bridge_live = false;

    OverlayUploader uploader;
    OverlayChain picker_chain;
    OverlayChain cursor_chain;
    std::shared_ptr<frame_xr::picker::Library> library;
    std::unique_ptr<frame_xr::picker::Picker> picker;
    bool picker_shown = false;
    MirrorPanel mirror; ///< the home panel when the Qt side set one, instead of the picker
    KeyboardPanel keyboard; ///< AzaharFrame keyboard: shown only with the home panel (Y)
    Vis::Visuals visuals;   ///< AzaharFrame vrvis: help, stats, beams, controller models
    /// AzaharFrame statspos: the screens as drawn this frame (GameFrame), for the stats.
    std::vector<Input::PanelQuad> stats_screens;

    // The in-game menu: the home panel over the paused game (Menu held 1 s).
    std::atomic<bool> menu_open{false}; ///< set by the Qt side once the game paused
    /// AzaharFrame tabmenu: the menu (false) or Azahar's window (true) shows; the Qt side's.
    std::atomic<bool> menu_window{false};
    MenuPanel tab_menu;
    /// The tab menu's work: VrUi's part of it (the screens) and the Qt side's (MenuFrame).
    void TabMenuFrame(Runtime& runtime, const FrameInfo& info, const Input::InputFrame& in,
                      bool have_input, std::vector<Quad>& layers);
    bool menu_shown = false;
    /// AzaharVR: Move Screens (Position's button, PC schemes; docs/PCVR_PLAN.md 3.4): the menu is
    /// away and the game stays paused; GameFrame runs on MoveScreensInput's frame with the bridge
    /// screens-only, so the grips do what the Frame's do in a game. B or Menu: the menu again.
    bool move_screens_mode = false;
    bool move_screens_pending = false; ///< the button was pressed (acted on after the menu's frame)
    /// AzaharVR menugrab: started by a Frame grip on a screen over the menu, which ends it when
    /// let go (no button, no hint).
    bool move_screens_by_grip = false;
    bool move_screens_grip_start = false; ///< move_screens_pending is a grip's (MoveMenuByGrip)
    Input::MoveScreensInput move_input;
    void StartMoveScreens(bool by_grip = false);
    void EndMoveScreens(bool to_menu);
    void MoveScreensFrame(Runtime& runtime, const FrameInfo& info, const Input::InputFrame& in,
                          bool have_input, std::vector<Quad>& layers);
    // AzaharFrame kbd: the game's keyboard (swkbd_panel.h) over the waiting game, as the menu.
    SwkbdPanel swkbd;
    bool swkbd_shown = false;
    void EnterSwkbd();
    void LeaveSwkbd(const Input::InputFrame& in);
    void SwkbdFrame(Runtime& rt, const FrameInfo& info, const Input::InputFrame& in,
                    bool have_input, std::vector<Quad>& layers);
    /// AzaharFrame crashreport: no game, Azahar's window shows: the keyboard (a dialog's text
    /// box) goes under the window, which stays in view.
    bool SwkbdUnderWindow() const;
    MirrorPanel::Placement home_place{};
    bool dim_pushed = false; ///< this frame's layers have it (Frame counts what the window added)
    OverlayChain dim_chain; ///< a dark see-through quad between the game screens and the panel
    // AzaharFrame padsui: the mouse (input/mouse.h): this frame's, its Pointer mode ray, the
    // ring that fills while Left and Right Click are held to switch the mode, and where the
    // ring goes (the cursor last drawn).
    Input::MouseFrame mouse_frame;
    Input::KeyboardFrame keyboard_frame; // AzaharFrame keys
    Input::MousePointer mouse_pointer;
    Input::BottomScreenReticle reticle; ///< AzaharFrame mouse: Bottom Screen Reticle
    bool eye_reticle_down = false;      ///< Eye Gaze: touching
    bool eye_on_bottom = false;         ///< where the eyes were when last seen (a blink keeps it)
    Input::GazeTriggers gaze_triggers;  ///< Eye Gaze: the touch's or the game's
    Input::Vec2f eye_reticle_pt{0.5f, 0.5f};
    int64_t eye_reticle_seen_ns = 0;    ///< Last display time gaze hit the bottom screen
    void SaveVrSettingSoon();           ///< AzaharFrame mouse
    int reticle_hand_logged = -2;
    Input::GripClutch gyro_clutch; ///< AzaharFrame kiugyro: Gyro Aim's grip
    int gyro_aim_logged = -1;      ///< AzaharFrame kiugyro: Gyro Aim and its controller, as logged
    bool gyro_clutch_logged = false;
    Input::AimGrip aim_grip;      ///< AzaharFrame kiuaim3: Direct Aim's grip (Grip Frees Aim)
    /// 1.2.0 RC2: the other controller's grip (with hysteresis); held, it frees the aiming one.
    Input::GripClutch other_grip_clutch;
    bool aim_rest_logged = false; ///< AzaharFrame kiuaim3: Keep Reticle on Screen's resting guard
    /// AzaharFrame kiuwrist: Angel's Aim's Secondary Screen on the off hand's wrist, shown this
    /// game frame (the bottom panel the mapper touches is it then), and how many lines it logged.
    Vis::WristScreen wrist_screen;
    /// AzaharFrame kiuaim: places it for this display frame (Immersive::SetWristScreen)
    void PlaceWristScreen(const FrameInfo& info, const Input::InputFrame& in);
    bool wrist_on = false;
    int wrist_logs = 0;
    /// AzaharFrame kiupanel: the switch on in Angel's Aim this frame; the aim held while the
    /// beam is on the wrist screen, and the ray it holds (the last one published unheld).
    bool wrist_wanted = false;
    int64_t wrist_hand_seen = 0; ///< AzaharVR: the last display time the wrist's hand was tracked
    Input::HandJoints hand_joints; ///< AzaharFrame kiu140
    int pit_arm_hand = -1; ///< AzaharFrame kiu140: the hand Pit's Arm was last drawn on (-1: none)
    Vis::WristAimHold wrist_aim_hold;
    Kiu::FirstPerson::Hand wrist_held_hand;
    /// AzaharFrame kiu131: Bottom Screen: Persistent held by a grip (the hand, or -1), the hold
    /// (AzaharFrame kiu140: place and size), the grips' hysteresis and the place while held (saved
    /// when let go).
    int bottom_grab_hand = -1;
    Vis::PanelHold bottom_hold;
    bool bottom_grip_down[2]{};
    float bottom_grab_right = 0.0f, bottom_grab_down = 0.0f;
    Input::Recoil recoil;          ///< AzaharFrame kiugyro: Light Gun's recoil
    Input::ShotRecoil shot_recoil; ///< AzaharFrame kiuguns: Recoil on the game's own shots
    Vis::MuzzleFlash muzzle_flash; ///< AzaharFrame kiuflash: Muzzle Flash on the same shots
    Vis::ShotSignal shot_signal;   ///< AzaharFrame kiuflash: the projectiles' this frame
    bool muzzle_flash_logged = false;
    bool projectiles_hand_logged = false; ///< AzaharFrame aa6dof2: the shots come from the hand
    bool recoil_real_logged = false;
    bool laser_logged = false; // AzaharFrame kiufix
    // AzaharFrame kiuaim2: Check Aim: the running game's map (its own file), and the steps.
    Input::AimMap aim_map;
    uint64_t aim_map_title = 0;
    Input::AimCheckFlow check_flow;
    Input::GripClutch check_trigger; ///< the aiming controller's trigger, pressed with hysteresis
    bool check_trigger_was = true;
    bool check_prompt = false;
    int reticle_modes_logged = -1; ///< AzaharFrame fixes7: the reticle switches, as logged
    bool edge_stick_logged = false; ///< AzaharFrame kiu: C-Stick at Edge pushing (logged)
    int reticle_hand_shown = -1; ///< AzaharFrame polish: ReticleDrivingHand, last frame
    OverlayChain ring_chain;
    bool mouse_mark_valid = false;
    XrPosef mouse_mark{};
    float mouse_mark_size = 0.0f;
    void MouseTick(const FrameInfo& info, Input::InputFrame& in, bool have_input);
    void KeyboardTick(const FrameInfo& info); // AzaharFrame keys
    /// AzaharFrame ctrlglitch: the controllers' poses for what is drawn of them (model, weapon,
    /// beam) through the pose guards (input/pose_guard.h); the log line every 10 s.
    void GuardDrawnPoses(const FrameInfo& info, Input::InputFrame& vis_in, bool have_input);
    std::array<Input::PoseGuard, 2> pose_guards;
    int64_t pose_guard_log_ns = 0;
    void AddMouseRing(const FrameInfo& info, std::vector<Quad>& layers);
    /// A hold of one button (the mapper, which times Menu and View in a game, does not run
    /// while the menu shows). Arms only once the button was let go.
    struct Hold {
        bool armed = false;
        bool down = false;
        bool fired = false;
        XrTime since = 0;
        bool Update(bool pressed, XrTime now, XrTime need);
    };
    Hold menu_hold;
    Hold view_hold;
    /// AzaharVR menugrab: the Frame's grip moves the in-game menu it points at (MoveMenuByGrip):
    /// the hand that holds it (-1: none), where the menu is in that hand's space, and the grips
    /// as they were (a grip held as the menu opens grabs nothing until let go).
    int menu_grab_hand = -1;
    Input::Vec3f menu_grab_local{};
    std::array<bool, 2> menu_grip_was{true, true};
    void MoveMenuByGrip(const Input::InputFrame& in);
    struct Swallow {
        bool a, b, x, y, menu, view, trigger[2], grip[2], bumper[2];
    };
    Swallow swallow{};
    XrPosef picker_pose{{0, 0, 0, 1}, {0, 0, -2}};

    // Edges for the picker (the mapper keeps its own for the game).
    bool prev_select = false;
    bool prev_back = false;
    XrTime last_time = 0;
    uint64_t logged_generation = 0; // last library generation logged ("xr: picker: N games")
    bool stop_hold_logged = false;  // "xr: View hold started" logged for this press
    bool stopping_shown = false;    ///< AzaharFrame controls: "Stopping..." shown for this hold
    bool was_holding = false;       ///< a grip held a screen last game frame (the hint chip)
    /// AzaharFrame kiu2: each raw grip down for both grips + D-pad, with the Adjuster's
    /// hysteresis; 1.2.0 fix lane B: latched until both are up (Layout::ScaleChord).
    Immersive::Layout::ScaleChord scale_chord;
    bool both_grips_logged = false; ///< "both grips" logged for this hold
    int64_t last_hint_ns = 0;       ///< when the hint chip last showed

    bool chord_down = false; ///< ModeChord's edge
    /// After a VR / flat switch the chord's buttons stay away from everything until all four
    /// were let go, at least 1 s into the new mode (see ChordLatch).
    Input::ChordLatch mode_latch;
    /// AzaharFrame memguard: Menu or View held 3 s while a game starts
    StartupEscape startup_escape;
    void StartupEscapeTick(const FrameInfo& info, const Input::InputFrame& in, bool have_input);
    std::mutex flat_mutex;
    FlatInputSource flat_input;
    bool flat_had_input = false; ///< for the log line when the gamepad comes and goes
    Input::InputFrame flat_prev;  ///< AzaharFrame flat: the last frame, to count changes
    uint32_t flat_changes = 0;    ///< AzaharFrame flat: frames that differed, for the summary
    Input::FlatVrHold flat_vr_hold; ///< AzaharFrame flat: Menu held 3 s: "Switch to VR?"
    std::atomic<bool> flat_prompt{false}; ///< AzaharFrame flat: the question shows (Qt clears it)
    bool prompt_a_down = false;   ///< A's and B's edges while it shows
    bool prompt_b_down = false;
    void FlatPromptFrame(const Input::InputFrame& in); // AzaharFrame flat
    bool flat_menu_shown = false; ///< AzaharFrame flat4: FlatFrame is in the Flat menu
    bool flat_back_down = false;  ///< B's edge in the Flat menu
    Input::ListNav flat_list_nav; ///< AzaharFrame gamelist: the game list in Flat
    /// Test driver: what the game was sent in flat (LogFlatGameButtons).
    void LogFlatGameButtons(const Input::ControlState& controls);
    std::array<bool, Input::kNumControls> flat_sent{};

    std::mutex hooks_mutex;
    FrontendHooks hooks;
    std::atomic<bool> game_running{false};
    std::atomic<bool> launch_pending{false};
    XrTime launch_time = 0;
    bool rumble_active = false;
    XrTime rumble_last_ns = 0;
};

} // namespace FrameXr
