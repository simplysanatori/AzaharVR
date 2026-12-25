// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame: CitraVR's immersive mode on the Steam Frame (see IMMERSIVE.md).
//
// Also "Hide Bottom Screen" (Settings::values.vr_hide_bottom_screen, per game): the bottom screen
// is not drawn and cannot be touched or grabbed, with or without immersive mode.
//
// "VR Screen Shape" (Settings::values.vr_top_aspect, per game) sets the top screen's width over
// its height: 5:3 (the 3DS), 16:9, 21:9, 4:3, 3:2 or 16:10, for games and mods that draw widescreen squeezed into
// the 400x240 top screen. "Immersive Game FOV" (vr_immersive_game_fov, per game) is the game
// camera's vertical angle that sizes the immersive screen. Both are read every frame while a game runs.
//
// Settings::values.vr_immersive_mode (CitraVR's key, per game in the Qt window):
//   0  Off.
//   1  Wide: the game draws a 3x wider view (the shader divides gl_Position.xy by 3) on a big
//      top screen 0.5 m ahead, fixed in the room. No head tracking in the game.
//   2  Full, Ocarina of Time 3D / Majora's Mask 3D: the game's view matrix follows the head
//      (rotation and position) and the 1.4x wider view fills a head-locked top screen.
//   3  Full, other games: as 2, with the register found by CitraVR's heuristic (or set by
//      hand), and each eye's screen centred on that eye.
//
// Threads: Install / Uninstall on the GUI thread (frame_xr Start / Shutdown). Everything
// else runs on the XR thread: the frame callback publishes the head pose for the emulation
// thread (video_core/vr_immersive.h); the frame loop asks where the screens go; the
// controller code passes the input on.

#pragma once

#include <string>

#include <cstdint>
#include <optional>
#include "frame_xr/frame_xr.h"
#include "frame_xr/kiu_first_person.h" // AzaharFrame kiu1s: Cut

namespace FrameXr::Input {
struct InputFrame;
}

namespace FrameXr::Immersive {

/// After the runtime exists (registers the frame callback, enables the resolution steps).
void Install();
/// Before the frame loop stops (publishes "off", removes the callback).
void Uninstall();
/// AzaharFrame integ9: XR thread, after the test-switch file changed: reads the switches that
/// apply live again (test_switches.h ApplyFor); the others keep the values of the start.
void ReloadTestSwitches();

/// The top screen's width over its height for the game on view (5:3, 16:9, 21:9, 4:3, 3:2 or 16:10; 5:3 when no
/// game has started). Read from the settings every frame while a game runs. Any thread.
float TopAspect();

/// Where the game screens go this frame. The bottom screen and, unless `top_space` is the VIEW
/// space, the top screen are in the LOCAL space.
struct ScreenLayers {
    XrSpace top_space = XR_NULL_HANDLE;
    XrPosef top_pose[2]{}; ///< left eye, right eye
    /// AzaharFrame heldquad: per eye too: a picture held on a later refresh is resized with the
    /// game camera's turn since it was drawn (Layout::HeldQuad), about each eye.
    XrExtent2Df top_size[2]{};
    bool show_top = true;
    /// The top screen is in LOCAL space and is not the immersive screen: it can be aimed at and
    /// grabbed.
    bool top_pointable = true;
    XrPosef bottom_pose{};
    XrExtent2Df bottom_size{};
    float bottom_curve = 0.0f; ///< the radius it is bent with (ScreenPlacement::bottom_curve)
    bool show_bottom = true;
    /// AzaharFrame kiuhs3a: a bottom screen layer an eye (above the left's, this the right's), kept
    /// while Angel's Aim's portraits may show, so the layers stay as many.
    bool bottom_per_eye = false;
    XrPosef bottom_pose_right{};
    XrExtent2Df bottom_size_right{};
    /// The bottom screen is farther away than the top one: submit it first. Quad layers are
    /// drawn in submission order, with no depth test, so the nearer one has to come last.
    bool bottom_first = false;
    /// AzaharFrame kiuwrist: the bottom screen is Angel's Aim's wrist screen (SetWristScreen):
    /// shown with first person engaged, on the off hand's wrist, its pose and size above.
    bool bottom_on_wrist = false;
    /// AzaharFrame kiupanel: the bottom screen as shown takes the beam (touches, the cursor,
    /// grabs). Not Angel's Aim's talk panel (AZAHARFRAME_KIU_FP_TALK): it is only for reading,
    /// so a low shot through it fires; the wrist screen is the one to touch.
    bool bottom_pointable = true;
    /// AzaharFrame kiu131: the bottom screen is Angel's Aim's Bottom Screen: Persistent (with
    /// the view, grabbed by a grip whose beam is on it: controls.cpp), and its opacity (also on
    /// the wrist; 1 elsewhere).
    bool bottom_persistent = false;
    float bottom_alpha = 1.0f;
    /// AzaharFrame kiu1s: the part of the bottom screen's picture that is shown (Angel's Aim's
    /// portraits), in its 320 x 240 pixels.
    Kiu::FirstPerson::Cut bottom_cut;
    /// AzaharFrame kiutalk: the characters alone instead, when the image has their strip
    /// (video_core/kiu_talk.h).
    bool bottom_talk = false;
    /// AzaharFrame kiutalkplace: Portrait Side: Both Sides: a card's share of the talk quad's width,
    /// one at each end (video_core/kiu_talk.h CellFor); 0: one card. And the off hand's side.
    float bottom_talk_cell = 0.0f;
    bool bottom_talk_right = false;
    /// AzaharFrame kiu1s: the bottom screen is Angel's Aim's pause panel, in front, to point at.
    bool pause_panel = false;
    /// AzaharFrame kiu1s: both screens are where the game's menu puts them (Angel's Aim's menu
    /// panel): the grips move neither.
    bool screens_fixed = false;
    /// AzaharFrame kiuaim: the bottom screen is Angel's Aim's Bottom Screen kept on view while
    /// the menu's Bottom Screen page is open (Layout::PlacePreviewFor): its layer goes after the
    /// menu's, it takes no beam, and its picture is the last one (the game is paused).
    bool bottom_preview = false;
    /// AzaharFrame flash: the top screen is the Full modes' screen, engaged: the game draws its
    /// picture for the head pose (modes 2 and 3, not paused by the menu or the bottom screen).
    /// Motion Clarity flashes it (motion_clarity.h).
    bool head_driven = false;
    /// AzaharFrame flash2: the game on view is in a Full mode (2 or 3), engaged or paused for a
    /// while (the VR menu, the game's keyboard, the bottom screen shown or in focus, the head not
    /// tracked). Motion Clarity is in effect all that time, so its brightness does not step.
    bool full_mode = false;
};

/// XR thread, while building the layers and the pointer targets. Not in immersive mode: the
/// normal placement in `local_space`.
ScreenLayers Screens(XrSpace local_space, XrSpace view_space, const ScreenPlacement& placement);

/// XR thread, once per game frame before the mapper runs, with the frame the mapper will get.
/// While the immersive screen is on view the grips move and resize it (immersive_layout.h);
/// the grips, and the stick of the hand that holds the screen, are then taken out of `in`.
void OnGameInput(Input::InputFrame& in);

/// Whether Left Bumper + Right Bumper + View may show or hide the bottom screen now: a game is
/// on view and either immersive mode or "Hide Bottom Screen" is on. The mapper then reports the
/// chord and keeps that View press from the game (PanelGeometry::bottom_toggle_enabled).
bool CanToggleBottom();
/// AzaharVR: Immersive Mode is on for the game on view this frame (Wide or a Full mode). XR thread.
bool Engaged();

/// AzaharFrame projdef: the inputs of the top screen's path (vis/proj_path.h), after this frame's
/// callbacks: a game's screens are on view (and the session visible), and its Immersive Mode is a
/// Full mode (2 or 3), whether engaged or paused. XR thread.
struct PathState {
    bool game_on_view = false;
    bool full_mode = false;
};
PathState ScreensPathState();

/// AzaharFrame kiuwrist: Angel's Aim's Secondary Screen on the off hand's wrist
/// (vis/wrist_screen.h), from the controls each game frame before they ask for Screens: shown
/// (in LOCAL space) or not, for the display frame `display_time`. Screens shows the bottom screen
/// there while first person is engaged, without pausing it; another frame's is ignored. XR
/// thread.
/// AzaharVR: Screen Layout is Wrist, with the Secondary Screen in its own slot: Screens shows it
/// there (SetWristScreen) and nowhere else. XR thread, each frame before SetWristScreen.
void SetWristLayout(bool on);
void SetWristScreen(bool shown, const XrPosef& pose, XrExtent2Df size, XrTime display_time);

/// AzaharFrame kiu1s: one of Kid Icarus's own menus is up in Angel's Aim and shows both screens
/// instead of the view (AZAHARFRAME_KIU_MENU_SCREENS, _MENU_PANEL). XR thread.
bool GameMenu();

/// The in-game menu (Azahar's window over the paused game) is open: immersive modes 2 and 3
/// pause, as when the bottom screen is shown. XR thread.
void SetMenuOpen(bool open);
/// AzaharFrame kiuaim: the menu's Bottom Screen page is open and its switch on (the controls,
/// each frame). Screens keeps Angel's Aim's Bottom Screen on view meanwhile. XR thread.
void SetPlacePreview(bool wanted);

/// Left Bumper + Right Bumper + View: shows the bottom screen, or hides it again. In immersive
/// modes 2 and 3 showing it pauses immersive mode, as in CitraVR. XR thread.
void ToggleBottom();

/// The bottom screen is the screen in focus (it has the top screen's place; the screen layout
/// itself is not changed here). Immersive mode pauses while it is, as when the bottom screen
/// shows, and resumes after. Cleared when no game is on view. XR thread.
void SetBottomFocused(bool focused);
/// Any thread.
bool BottomFocused();

/// A grip holds the immersive screen now (OnGameInput). The stick click taps do not swap or
/// hide the screens then (a swap would cancel the move half way). XR thread.
bool HoldingScreen();

/// AzaharFrame aa6dof2: a grip is down on Angel's Aim's screen, which stays at true size
/// (Layout::GripOnScreen): it holds nothing, and the D-pad under it changes nothing:
/// NudgeOffset, StepWiderView, StepDepth3d, StepScale and FillView show the toast instead and
/// change and save nothing. XR thread.
bool GripOnFixedScreen();

/// AzaharFrame vrsize: grip + D-pad. While a grip holds the immersive screen, turns it by that
/// many kOffsetStepDeg steps of the global Immersive Offset (immersive_layout.h; all immersive
/// modes, every game), writes Settings::values.vr_immersive_offset_x and _y and shows the
/// toast. True when the offset changed (the caller has the config saved). XR thread.
bool NudgeOffset(int right_steps, int up_steps);

/// AzaharFrame ipd: true once after the XR thread saved a new IPD in
/// Settings::values.vr_last_ipd_mm (the caller has the config saved). XR thread.
bool TakeIpdSaved();

/// The headset's IPD in metres (ipd_smoother.h). XR thread.
float IpdM();

/// AzaharFrame widerview: grip + D-pad up (+1) or down (-1) while a grip holds the immersive
/// screen (Full modes): one Render Margin step (Settings::values.vr_immersive_wider_view_level, set
/// for this game; the default size grows with it, so the picture keeps its scale) and the
/// toast. Changed: the caller has the game's config saved. XR thread.
enum class WiderStep { None, Changed };
WiderStep StepWiderView(int dir);

/// AzaharFrame immersive2, kiu: both grips + D-pad while a grip holds the immersive screen (Full
/// modes): `wider_steps` (D-pad right +1, left -1) steps Horizontal Scale
/// (Settings::values.vr_immersive_scale_x), else `taller_steps` (up +1, down -1) steps Vertical
/// Scale (vr_immersive_scale_y), Layout::kScaleStepPercent each, set for this game and live; the
/// toast shows the value. Changed: the caller has the game's config saved. XR thread.
/// 1.2.0 fix lane B: both at once (a diagonal) in one toast; "(Max)" or "(Min)" at an end; with
/// no grip holding the screen, the toast "Hold the Screen First" (never a silent drop).
WiderStep StepScale(int wider_steps, int taller_steps);

/// AzaharFrame fovaxis: true when grip + D-pad up or down steps 3D Depth now (StepDepth3d) while
/// a grip holds the immersive screen: a Full mode with Field of View (Layout::GripUpDownFor);
/// else Render Margin (StepWiderView, which says Full Modes Only outside them). XR thread.
bool GripUpDownSteps3dDepth();

/// AzaharFrame fovaxis: grip + D-pad up or down with Field of View (Full modes): `steps` steps of
/// the Full modes' 3D Depth (Settings::values.vr_immersive_depth, Layout::SteppedDepth from what
/// is shown now, Layout::NaturalDepthPercent), set for this game as the in-game menu's row does,
/// live; the toast "3D Depth: 80%". Changed: the caller has the game's config saved. XR thread.
WiderStep StepDepth3d(int steps);

/// AzaharFrame fovaxis: Fill View (the VR menu's button): sets this game's head-locked size and
/// both scales once so the screen covers the view (Layout::FillView), live, and shows the toast.
/// True when it set them (the caller has the game's config saved). Full modes only. XR thread.
bool FillView();

/// AzaharFrame widerview: the saved head-locked size of a game (immersive-placement.txt), for
/// converting the old Wider View switch (QtConfig). Nothing when none is saved. Any thread.
std::optional<float> SavedHeadSize(uint64_t title_id);

/// AzaharFrame immersive: SteamVR's recenter (the LOCAL space moves at `change_time`): the
/// view is re-centred on the head; the immersive screen keeps its placement. XR thread.
void OnRecentred(XrTime change_time);

/// Right Stick Click held for 1 second (reset_panels, `stick_hold`) or Reset Position, in every
/// mode: re-centres the view on the head. In immersive mode the immersive screen goes back to
/// its default placement for this game (the saved one is forgotten) on Reset Position, and on
/// the stick hold only while a grip holds it; otherwise it keeps its placement. Reset Position
/// also puts the Immersive Offset back to the middle. True when a setting changed (to be
/// saved). XR thread.
bool OnResetPanels(bool stick_hold);

/// AzaharFrame fovonce: Match Game Camera's Set Once was chosen (again): the game on view
/// measures its camera anew (the caller clears vr_immersive_fov_measured). Any thread.
void MeasureCameraAgain();

/// AzaharFrame fovonce: the Immersive Game FOV Set Once has just written for the game on view
/// (the settings have it; its file should get it), once. XR thread.
std::optional<int> TakeMeasuredFov();

/// AzaharFrame natural: World Scale or the game's own 3D, set while the game plays (the grips,
/// the migration from 1.2.0, the first measure of the game's eyes), for the game's own file:
/// `world_scale` percent (below 0: unchanged; with `migrated`, vr_immersive_world_set too) and
/// `eye_per_far` (vr_immersive_eye_per_far; below 0: unchanged). The Qt side saves it.
struct WorldScaleSave {
    float world_scale = -1.0f;
    float eye_per_far = -1.0f;
    bool migrated = false;
};
std::optional<WorldScaleSave> TakeWorldScaleSave();

} // namespace FrameXr::Immersive
