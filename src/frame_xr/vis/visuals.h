// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame
// What the player sees of the controllers and the emulator besides the screens and Azahar's
// window, on the XR thread (VrUi in controls.cpp calls it; app.cpp submits its layers):
//
//   - the controls help panel, to the left of Azahar's window (home panel and in-game menu),
//     labelled from the controls profile in use (help_content.h). Shown the first time VR starts
//     (remembered by the file frame-vr-controls-shown in the user folder), and by the Controls
//     button or ShowControlsHelp / ToggleControlsHelp;
//   - the Controls and Stats buttons above the window's top left corner;
//   - the stats panel ("Show Stats"), while a game runs: in front of you and fixed in the room,
//     moved with a grip, or on the left wrist ("Stats Position", stats_place.h);
//   - a beam from each controller to what it points at, fading when the controller is idle, and
//     a short faint one into nothing next to Azahar's window; the pointer dots go with them;
//   - the controllers themselves ("Show Controllers", controller_models.h).
//
// Swapchains: the atlas (help, buttons, beam), the stats (both positions) and the models: three.

#pragma once

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "frame_xr/frame_xr.h"
#include "frame_xr/vis/muzzle_flash.h" // AzaharFrame kiuflash
#include "frame_xr/vis/projectile.h"   // AzaharFrame kiuflash
#include "frame_xr/input/geometry.h"
#include "frame_xr/input/input_frame.h"
#include "frame_xr/input/mouse_pointer.h" // AzaharFrame padsui
#include "frame_xr/vis/beam.h"
#include "frame_xr/vis/model_plane.h" // AzaharFrame ctrlfront
#include "frame_xr/vis/proj_screen_layer.h" // AzaharFrame projscreen

namespace FrameXr {
class Runtime;
}

namespace FrameXr::Vis {

/// app.cpp, once a second while in VR: the frame loop's counters (LogSummary).
struct XrSecond {
    double seconds = 0.0;
    uint32_t display_frames = 0;
    uint32_t late = 0;          ///< top screen images released after their frame
    double wait_max_ms = 0.0;   ///< the longest xrWaitFrame period
    float gpu_busy_pct = -1.0f; ///< hardware GPU utilization % of display period (-1: unavailable)
};
void NoteXrSecond(const XrSecond& second);
/// AzaharFrame statspos: a re-centre (SteamVR's, or the 1 s right stick click hold): the stats,
/// In Front, are placed in front of you again. Any thread.
void RecentreStats();

enum class Where { Home, Menu, Game };

/// AzaharFrame tabmenu: the controls profile in use (SetControlBindings), for the in-game menu's
/// Controls tab. Any thread.
struct HelpBindings;
HelpBindings CurrentHelpBindings();

/// Azahar's window (or the picker) as shown this frame.
struct Window {
    bool shown = false;
    XrPosef pose{{0, 0, 0, 1}, {0, 0, -2}};
    float width = 1.6f;
    float height = 1.0f;
    /// AzaharVR statsmenu: the in-game menu's panel (or Azahar's window, as the menu) this frame;
    /// the stats In Front show beside it (stats_place.h StatsBesidePose).
    struct Panel {
        bool shown = false;
        XrPosef pose{{0, 0, 0, 1}, {0, 0, -1}};
        float width = 0.0f;
        float height = 0.0f;
    } menu;
};

class Visuals {
public:
    Visuals();
    ~Visuals();

    /// After a session exists (each session).
    void Create(Runtime& rt);
    /// Before the session is destroyed.
    void DestroyXr();
    /// GUI thread (FrontendHooks::show_stats_changed).
    void SetStatsChanged(std::function<void(bool)> callback);

    /// Home and in-game menu, before Azahar's window and the keyboard see the controllers: a hand
    /// on the help panel or the buttons is taken out of `in` and works them.
    void TakeInput(const FrameInfo& info, Where where, Input::InputFrame& in, bool have_input);
    /// After everything else of the frame: the panels into `layers`; the pointer dots (quads of
    /// `dot`) out of it, to go over the models with the beams (TopLayers). `dim` is the in-game
    /// menu's dark quad, which no beam stops at. `screens`: the game's screens as drawn (LOCAL),
    /// which the stats are never placed behind, as the panels in `layers`.
    void Frame(Runtime& rt, const FrameInfo& info, Where where, const Window& window,
               const std::vector<Input::PanelQuad>& screens, const Input::InputFrame& in,
               bool have_input, std::vector<Quad>& layers, XrSwapchain dot, XrSwapchain dim);
    /// AzaharFrame statspos: the stats panel In Front as shown last frame (moved by a grip this
    /// frame), for the mapper: a beam on it hits no screen behind it. Not visible when it does
    /// not show.
    Input::PanelQuad StatsOccluder() const;
    /// AzaharFrame kiuwrist: the stats are on and set On Wrist (the left controller), whether or
    /// not they face you now.
    bool StatsOnWrist() const;
    /// app.cpp, after the other layers (`used` of them): the models' projection layer (or null)
    /// and the quads that go over it, as many as the runtime's layer limit leaves room for: the
    /// pointer dots first, then the models, then the beams. AzaharFrame ctrlfront: unless
    /// "Controllers in Front of Screen" is Off the models are two quads, the first in `top`, and
    /// no projection layer.
    const XrCompositionLayerBaseHeader* TopLayers(std::vector<Quad>& top, std::size_t used) const;
    /// AzaharFrame ctrlfront: app.cpp, each frame: the screens and panels under the models (LOCAL),
    /// whose depth the next picture of the models is drawn against.
    void SetOccluders(std::vector<Occluder>&& occluders);
    /// The runtime's limit of layers a frame (maxLayerCount, LayerLimitFor).
    std::size_t MaxLayers() const;
    /// AzaharFrame projscreen (proj_screen.h): before Frame, AZAHARFRAME_XR_SCREENS_IN_PROJECTION
    /// and the eye buffer's scale; then, once the screens are placed, the layer with the top screen
    /// drawn into it (ControllerModels::FrameScreens). XR thread.
    void SetScreensInProjection(bool on, float scale, bool diorama, bool frame_gen = false);
    ProjLayer ProjectionScreens(Runtime& rt, const ProjScreens& screens);
    /// AzaharFrame tabmenu: the stats as the stats panel would show them now (the in-game menu's
    /// Stats tab, as it opens: the last second the game ran), AzaharVR statsorder: a list per
    /// group (stats_rows.h), in order. XR thread.
    std::vector<std::vector<std::pair<std::string, std::string>>> MenuStats();

    /// AzaharFrame padsui: the mouse's ray (Mouse Mode: Pointer), whose hand is drawn as a dot
    /// only: no controller, no beam. Its dot goes where MousePointer::PlaceDot says.
    void SetMousePointer(Input::MousePointer* pointer);
    struct Mark {
        bool shown = false;
        XrPosef pose{};
        float size_m = 0.0f;
    };
    /// The mouse ray's dot as last drawn (for the mode-switch ring).
    Mark MouseDot() const;
    /// AzaharFrame kiugyro: Light Gun's laser sight this frame (Input::LaserSight): `hand`'s beam
    /// is drawn red to `point` (LOCAL, on the top screen) with a small red dot there, at full
    /// strength however still the hand is. Cleared by TakeInput; GameFrame sets it.
    void SetLaser(int hand, const Input::Vec3f& point);
    /// AzaharFrame kiuaim2: Check Aim's target this frame: drawn at `point` (LOCAL, on the top
    /// screen), `size_m` across, over the beams. Cleared by TakeInput; GameFrame sets it.
    void SetAimTarget(const Input::Vec3f& point, float size_m);
    /// AzaharFrame kiuaim2: the weapon's muzzle in `hand`'s aim space while the weapon is drawn
    /// there (the last frame's fit), for Direct Aim's one ray (Input::AimRay).
    std::optional<Input::Vec3f> WeaponMuzzle(int hand) const;
    /// AzaharFrame kiuinteg: the weapon's own axis as held, in `hand`'s aim space, with its
    /// muzzle (ControllerModels::WeaponAxis); none for a class fitted along the ray.
    std::optional<Input::Vec3f> WeaponAxis(int hand) const;
    /// AzaharFrame fixc: the weapon in `hand` aims along its barrel from its mouth (a cannon;
    /// ControllerModels::WeaponAlongBarrel): Gyro Aim's projectiles then fly along it too.
    bool WeaponAlongBarrel(int hand) const;
    /// AzaharFrame kiuguns: Kid Icarus: Uprising's equipped weapon (`id`, 0 to 107) is drawn in
    /// place of `hand`'s controller this frame (ControllerModels; the controller when the weapon
    /// is not ready). Cleared by TakeInput; GameFrame sets it. AzaharFrame kiuopacity:
    /// `opacity`, Weapon Opacity (0.2 to 1; see_through.h).
    void SetWeapon(int hand, int id, float opacity = 1.0f);
    /// AzaharFrame kiuhands: `hand` (-1: none) is not drawn this frame, whatever would be in its
    /// place (Pit's arm, the game's, the controller); where its arm would be stays known
    /// (PitForearm). Set each frame, after TakeInput.
    void SetHiddenHand(int hand);
    /// AzaharFrame kiu140: Pit's hand and forearm (pit_hand.h) in place of `hand`'s controller,
    /// while the weapon is drawn in the other. Cleared by TakeInput; GameFrame sets it.
    void SetPitArm(int hand);
    /// AzaharFrame kiu140: no controller models this frame (a Kid Icarus cutscene).
    void HideControllers(bool hide);
    /// AzaharFrame kiu140: where it was last drawn (controller_models.h PitForearm).
    bool PitForearm(int hand, Input::Vec3f* wrist, Input::Vec3f* elbow, float* radius) const;
    /// AzaharFrame kiuflash: the weapon's muzzle flash this frame (muzzle_flash.h), drawn with
    /// the weapon set by SetWeapon. Cleared by TakeInput; GameFrame sets it.
    void SetMuzzleFlash(const FlashFrame& flash);
    /// AzaharFrame kiuflash: the projectiles' signal this frame (projectile.h), for the weapon
    /// in `hand`. Cleared by TakeInput; GameFrame sets it.
    void SetShots(int hand, const ShotSignal& shots);
    /// AzaharFrame kiuguns: no beam or dot this frame where `hand` points at `over` (the top
    /// screen, Laser Sight off: Input::AimBeamFor). Cleared by TakeInput.
    void SetBeamHidden(int hand, const Input::PanelQuad& over);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace FrameXr::Vis
