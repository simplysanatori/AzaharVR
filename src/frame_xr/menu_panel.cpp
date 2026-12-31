// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <utility>

#include <fmt/format.h>
#include "common/cpu_affinity.h" // AzaharVR cpuwide // AzaharVR pchelp
#include "common/file_util.h"
#include "common/frame_product.h"
#include "common/diorama_layers.h"
#include "common/layer_depth.h"
#include "common/logging/log.h"
#include "common/param_package.h"
#include "common/settings.h"
#include "common/stall_telemetry.h"     // AzaharFrame bfidr: the display's rate
#include "frame_xr/refresh_rate.h"
#include "frame_xr/bfi_helpers.h"        // AzaharFrame bfidr
#include "frame_xr/dynamic_resolution.h" // AzaharFrame menuux
#include "video_core/renderer_vulkan/vk_foveation.h" // AzaharVR foveation
#include "video_core/vr_cache_save.h"        // AzaharFrame flash3
#include "video_core/vr_gaze.h"              // AzaharVR foveation
#include "video_core/vr_hud_spacing.h"          // AzaharFrame hudmove
#include "frame_xr/immersive.h"          // AzaharFrame fovonce: MeasureCameraAgain
#include "frame_xr/immersive_layout.h"   // AzaharFrame kiu: Horizontal and Vertical Scale
#include "frame_xr/immersive_names.h"    // AzaharFrame projdef: Motion Clarity's toast
#include "common/pokedaisy_companion.h" // PokeDaisy's Companion, 3DS or DS
#include "frame_xr/input/default_bindings.h"
#include "frame_xr/input/pc_scheme.h"
#include "frame_xr/input/devices.h" // AzaharFrame pads
#include "frame_xr/input/geometry.h"
#include "frame_xr/input/gyro_aim.h" // AzaharFrame kiugyro
#include "frame_xr/input/reticle.h" // AzaharFrame reticle: Reticle Speed
#include "frame_xr/menu/md3.h"
#include "frame_xr/menu_panel.h"
#include "frame_xr/motion_clarity.h" // AzaharFrame bfidr: UnevenHz
#include "frame_xr/optimize_probe.h" // AzaharVR: Optimize
#include "frame_xr/per_game.h" // AzaharFrame useglobal
#include "frame_xr/render_margin.h" // AzaharFrame fovaxis
#include "frame_xr/session.h"
#include "frame_xr/vis/frame_gen_logic.h"
#include "frame_xr/swkbd.h" // AzaharVR: the Games tab's search
#include "frame_xr/ui_sound.h" // AzaharFrame menuux: Edit Controls' click
#include "frame_xr/vis/controller_models.h"
#include "frame_xr/vis/help_content.h"
#include "frame_xr/vis/help_layout.h" // AzaharVR pchelp
#include "frame_xr/vis/controls_picture.h" // AzaharVR ctlpng
#include "frame_xr/vis/menu_diagram.h"
#include "frame_xr/vis/visuals.h"
#include "frame_xr/vis/wrist_screen.h" // Arm Position's range
#include "frame_xr/kiu_first_person.h" // AzaharFrame kiu131: Bottom Screen
#include "frame_xr/kiu_hooks.h" // AzaharFrame kiuhs3a
#include "input_common/frame_xr.h" // AzaharFrame pads: the mouse for the Pointer Test

namespace FrameXr {

namespace {

using Menu::Id;
using Menu::Lock;
using Menu::Target;

// 1.75 pixels a dp: 1470 x 980, under the 1000 rows past which SteamVR's foveated rendering
// starts to soften a quad on the Frame.
constexpr float kPxPerDp = 1.75f;
constexpr int kTexW = static_cast<int>(Menu::kPanelW * kPxPerDp + 0.5f);
constexpr int kTexH = static_cast<int>(Menu::kPanelH * kPxPerDp + 0.5f);
constexpr float kPress = 0.55f, kLetGo = 0.40f; ///< trigger hysteresis
constexpr float kTooltipRest = 0.6f;            ///< seconds (owner option A)
constexpr std::array<uint32_t, 7> kCurveSteps{0, 15, 30, 45, 60, 75, 90};
constexpr std::array<uint32_t, 3> kScaleSteps{100, 150, 200};

Input::Posef ToInput(const XrPosef& p) {
    return {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
            {p.position.x, p.position.y, p.position.z}};
}

XrPosef ToXr(const Input::Posef& p) {
    return {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
            {p.position.x, p.position.y, p.position.z}};
}

template <std::size_t N>
int NearestStep(const std::array<uint32_t, N>& steps, uint32_t value) {
    int best = 0;
    for (int i = 1; i < static_cast<int>(N); i++) {
        const auto d = [&](int k) {
            return std::abs(static_cast<int>(steps[static_cast<std::size_t>(k)]) -
                            static_cast<int>(value));
        };
        if (d(i) < d(best)) {
            best = i;
        }
    }
    return best;
}

std::string OffsetText(float x, float y) {
    std::string s;
    const auto part = [&s](float v, const char* plus, const char* minus) {
        if (std::fabs(v) < 0.05f) {
            return;
        }
        if (!s.empty()) {
            s += ", ";
        }
        s += fmt::format("{} {:.1f}°", v > 0 ? plus : minus, std::fabs(v));
    };
    part(x, "Right", "Left");
    part(y, "Up", "Down");
    return s.empty() ? std::string{"None"} : s;
}

// AzaharFrame padsui: the menu's 3DS button indices are Settings::NativeButton's.
static_assert(Menu::DsButton::A == Settings::NativeButton::A &&
              Menu::DsButton::Select == Settings::NativeButton::Select &&
              Menu::DsButton::ZL == Settings::NativeButton::ZL &&
              Menu::DsButton::ZR == Settings::NativeButton::ZR &&
              Menu::DsButton::Home == Settings::NativeButton::Home &&
              Menu::DsButton::MicBlow == Settings::NativeButton::MicBlow &&
              Menu::DsButton::QuickMenu == Settings::NativeButton::QuickMenu &&
              Menu::DsButton::TurnPage == Settings::NativeButton::TurnPage &&
              Menu::kRemapButtons == Settings::NativeButton::NumButtons);

// AzaharFrame remap: the controls profile's 3DS buttons as a table (the Frame control driving
// each), and back. Only buttons bound to the frame_xr engine are in the table; the others are left
// as they are.
// AzaharFrame padsui: the mouse's mapping holds MouseInputs, as the menu's table does.
Menu::RemapTable MouseTableOf(const Input::GamepadMapping& m) {
    Menu::RemapTable t = Menu::kNoMapping;
    for (std::size_t i = 0; i < t.size() && i < m.buttons.size(); i++) {
        t[i] = m.buttons[i];
    }
    return t;
}

// AzaharFrame keys: the keyboard's stick keys and modifier in the menu's terms, and back.
Menu::RemapKeys KeysOf(const Input::GamepadMapping& m) {
    Menu::RemapKeys k = Menu::kNoKeys;
    for (std::size_t i = 0; i < m.stick_keys.size(); i++) {
        k[i] = m.stick_keys[i];
    }
    k[Menu::kModifierSlot] = m.modifier;
    return k;
}

void SetKeys(Input::GamepadMapping& m, const Menu::RemapKeys& k) {
    for (std::size_t i = 0; i < m.stick_keys.size(); i++) {
        m.stick_keys[i] = k[i];
    }
    m.modifier = k[Menu::kModifierSlot];
}

// What an Edit Controls change did, for the log.
const char* EditEventName(Menu::Remap::Event e) {
    using Event = Menu::Remap::Event;
    return e == Event::Swapped ? "swapped" : e == Event::Added ? "added" :
           e == Event::Removed ? "removed" : "moved";
}

Menu::RemapTable TableOf(const std::array<std::string, Menu::kRemapButtons>& buttons) {
    Menu::RemapTable t;
    t.fill(-1);
    for (std::size_t i = 0; i < buttons.size(); i++) {
        const Common::ParamPackage p(buttons[i]);
        if (p.Get("engine", "") == "frame_xr" && p.Has("button")) {
            t[i] = static_cast<int8_t>(p.Get("button", -1));
        }
    }
    return t;
}

void ApplyTable(std::array<std::string, Menu::kRemapButtons>& buttons, const Menu::RemapTable& now,
                const Menu::RemapTable& before) {
    for (std::size_t i = 0; i < buttons.size(); i++) {
        if (now[i] == before[i]) {
            continue;
        }
        if (now[i] < 0) {
            buttons[i].clear();
            continue;
        }
        Common::ParamPackage p(buttons[i]);
        if (p.Get("engine", "") != "frame_xr") {
            p = Common::ParamPackage{};
            p.Set("engine", "frame_xr");
        }
        p.Set("button", static_cast<int>(now[i]));
        buttons[i] = p.Serialize();
    }
}

// AzaharFrame padsui: the profile's Circle Pad and C-Stick as stick routes (stick_route.h), and
// back. A stick bound to another engine is -1 and left as it is.
Menu::RemapSticks SticksOf(const std::array<std::string, 2>& analogs) {
    Menu::RemapSticks t{-1, -1};
    for (std::size_t i = 0; i < analogs.size(); i++) {
        const Common::ParamPackage p(analogs[i]);
        if (p.Get("engine", "") == "frame_xr" && p.Has("analog")) {
            Input::StickRoute r;
            r.stick = p.Get("analog", -1);
            r.swap_xy = p.Get("swap_xy", 0) != 0;
            r.invert_x = p.Get("invert_x", 0) != 0;
            r.invert_y = p.Get("invert_y", 0) != 0;
            t[i] = Input::EncodeStickRoute(r);
        }
    }
    return t;
}

void ApplySticks(std::array<std::string, 2>& analogs, const Menu::RemapSticks& now,
                 const Menu::RemapSticks& before) {
    for (std::size_t i = 0; i < analogs.size(); i++) {
        if (now[i] == before[i] || now[i] < 0) {
            continue;
        }
        const Input::StickRoute r = Input::DecodeStickRoute(now[i]);
        Common::ParamPackage p;
        p.Set("engine", "frame_xr");
        p.Set("analog", r.stick);
        if (r.swap_xy) {
            p.Set("swap_xy", 1);
        }
        if (r.invert_x) {
            p.Set("invert_x", 1);
        }
        if (r.invert_y) {
            p.Set("invert_y", 1);
        }
        analogs[i] = p.Serialize();
    }
}

/// The release's VERSION file beside the program, or "" for a build from source.
std::string ReadVersion() {
    std::error_code ec;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (ec) {
        return {};
    }
    std::ifstream f(exe.parent_path() / "VERSION");
    std::string line;
    std::getline(f, line);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
        line.pop_back();
    }
    return line;
}

template <typename T, bool R>
void Apply(Settings::SwitchableSetting<T, R>& s, T value, bool per_game) {
    if (per_game) {
        s.SetGlobal(false);
    }
    s.SetValue(value);
}

// AzaharFrame useglobal: the per-game rows (Menu::PerGameSetting) and their values against the
// settings (per_game.h).
using Menu::PerGameSetting;
using PerGame::UsesGlobal;

/// AzaharFrame useglobal: the Qt side's name for a per-game row's setting.
MenuSetting SettingOf(Id id) {
    switch (id) {
    case Id::HideBottomScreen:
        return MenuSetting::HideBottomScreen;
    case Id::GazeDimSecondary:
        return MenuSetting::GazeDimSecondary;
    case Id::GazeDimAmount:
        return MenuSetting::GazeDimAmount;
    case Id::ScreenShape:
        return MenuSetting::ScreenShape;
    case Id::ScreenGap:
        return MenuSetting::ScreenGap;
    case Id::ScreenLayout:
        return MenuSetting::ScreenLayout;
    case Id::FreeScreenPosition:
        return MenuSetting::FreeScreenPosition;
    case Id::LockToHead:
        return MenuSetting::LockToHead;
    case Id::LockToHeadSmoothing:
        return MenuSetting::LockToHeadSmoothing;
    case Id::SecondaryScreenSize:
        return MenuSetting::SecondaryScreenSize;
    case Id::Background:
        return MenuSetting::Background;
    case Id::KeyColor:
        return MenuSetting::KeyColor;
    case Id::PcFaceButtons: // AzaharVR
        return MenuSetting::PcFaceButtons;
    case Id::ScreenCurve:
        return MenuSetting::ScreenCurve;
    case Id::ImmersiveMode:
        return MenuSetting::ImmersiveMode;
    case Id::MarginX: // AzaharFrame fovaxis
        return MenuSetting::MarginX;
    case Id::MarginY:
        return MenuSetting::MarginY;
    case Id::GameFov:
        return MenuSetting::GameFov;
    case Id::CameraPullback:
        return MenuSetting::CameraPullback;
    case Id::MatchCamera:
        return MenuSetting::MatchCamera;
    case Id::ScaleX:
        return MenuSetting::ScaleX;
    case Id::ScaleY:
        return MenuSetting::ScaleY;
    case Id::ScaleMode: // AzaharFrame fovscale
        return MenuSetting::ScaleMode;
    case Id::HudSpacingX: // AzaharFrame hudmove
        return MenuSetting::HudSpacingX;
    case Id::HudSpacingY:
        return MenuSetting::HudSpacingY;
    case Id::WorldScale:
        return MenuSetting::WorldScale;
    case Id::FollowScreen: // AzaharFrame natural
        return MenuSetting::FollowScreen;
    case Id::SeeThroughSky: // AzaharVR passthrough
        return MenuSetting::SeeThroughSky;
    case Id::UseAllCpuCores: // AzaharVR cpuwide
        return MenuSetting::UseAllCpuCores;
    case Id::MotionClarity: // AzaharFrame flash; fixa: vr_motion_clarity_immersive
        return MenuSetting::MotionClarityImmersive;
    case Id::MotionClarityNormal: // AzaharFrame fixa
        return MenuSetting::MotionClarityNormal;
    case Id::MenuPausesGame: // AzaharVR
        return MenuSetting::MenuPausesGame;
    case Id::MenuSounds:
        return MenuSetting::MenuSounds;
    case Id::MatchBottom: // AzaharFrame fixa
    case Id::MatchBottomNormal:
        return MenuSetting::MatchBottom;
    case Id::ScreenAsPanel: // AzaharFrame projdef
        return MenuSetting::ScreensInProjection;
    case Id::RefreshRate: // AzaharVR
        return MenuSetting::RefreshRate;
    case Id::FoveatedRendering: // AzaharVR foveation
        return MenuSetting::FoveatedRendering;
    case Id::FoveationInnerRadius:
        return MenuSetting::FoveationInnerRadius;
    case Id::FoveationMiddleRadius:
        return MenuSetting::FoveationMiddleRadius;
    case Id::FoveationMiddleRate:
        return MenuSetting::FoveationMiddleRate;
    case Id::FoveationOuterRate:
        return MenuSetting::FoveationOuterRate;
    case Id::Depth3d:
        return MenuSetting::Depth3d;
    case Id::InternalResolution:
        return MenuSetting::InternalResolution;
    case Id::TextureFilter:
        return MenuSetting::TextureFilter;
    case Id::AsyncShaders:
        return MenuSetting::AsyncShaders;
    case Id::AccurateImageCopies: // AzaharFrame accxfer
        return MenuSetting::AccurateImageCopies;
    case Id::EvenFramePacing: // AzaharVR timing
        return MenuSetting::EvenFramePacing;
    case Id::New3dsClock: // AzaharVR timing
        return MenuSetting::New3dsClock;
    case Id::FastForwardAudio: // AzaharFrame ffaudio
        return MenuSetting::FastForwardAudio;
    case Id::Autosave:
        return MenuSetting::Autosave;
    case Id::AutosaveEvery:
        return MenuSetting::AutosaveEvery;
    case Id::TouchpadTouch: // AzaharFrame reticle: the Controls tab's rows
        return MenuSetting::TouchpadTouch;
    case Id::TouchpadSide: // AzaharVR input
        return MenuSetting::TouchpadSide;
    case Id::TouchpadTouchLeft:
        return MenuSetting::TouchpadTouchLeft;
    case Id::PointerDot:
        return MenuSetting::PointerDot;
    case Id::BottomScreenReticle:
        return MenuSetting::BottomScreenReticle;
    case Id::ReticleAtEdge:
        return MenuSetting::ReticleAtEdge;
    case Id::ReticleSpeed:
        return MenuSetting::ReticleSpeed;
    case Id::ReticleCenter: // AzaharFrame fixes7
        return MenuSetting::ReticleCenter;
    case Id::ReticleStick:
        return MenuSetting::ReticleStick;
    case Id::ReticleEdgeCStick: // AzaharFrame kiu
        return MenuSetting::ReticleEdgeCStick;
    case Id::MotionControls:
        return MenuSetting::MotionControls;
    case Id::GyroAim: // AzaharFrame kiugyro
        return MenuSetting::GyroAim;
    case Id::GyroSensitivity:
        return MenuSetting::GyroSensitivity;
    case Id::TurnZone:
        return MenuSetting::TurnZone;
    case Id::TurnSpeed:
        return MenuSetting::TurnSpeed;
    case Id::TurnSpeedVertical: // AzaharFrame fixa
        return MenuSetting::TurnSpeedVertical;
    case Id::Recoil:
        return MenuSetting::Recoil;
    case Id::WeaponInHand: // AzaharFrame kiuguns
        return MenuSetting::WeaponInHand;
    case Id::LaserSight:
        return MenuSetting::LaserSight;
    case Id::MuzzleFlash: // AzaharFrame kiuflash
        return MenuSetting::MuzzleFlash;
    case Id::Projectiles: // AzaharFrame kiuflash
        return MenuSetting::Projectiles;
    case Id::ProjectileSize:
        return MenuSetting::ProjectileSize;
    case Id::ProjectileSpeed:
        return MenuSetting::ProjectileSpeed;
    case Id::RecoilCharged: // AzaharFrame kiufix
        return MenuSetting::RecoilCharged;
    case Id::RecoilRapid:
        return MenuSetting::RecoilRapid;
    case Id::WeaponSize:
        return MenuSetting::WeaponSize;
    case Id::TurnZoneFrom: // AzaharFrame kiuaim3
        return MenuSetting::TurnZoneFrom;
    case Id::KeepOnScreen:
        return MenuSetting::KeepOnScreen;
    case Id::GripFreesAim:
        return MenuSetting::GripFreesAim;
    case Id::TriggerLayout: // AzaharFrame kiufire
        return MenuSetting::TriggerLayout;
    case Id::KiuBottomScreen: // AzaharFrame kiu131
        return MenuSetting::KiuBottomScreen;
    case Id::WristScreenSize: // AzaharVR
        return MenuSetting::WristScreenSize;
    case Id::KiuBottomSize:
        return MenuSetting::KiuBottomSize;
    case Id::WristScreenOpacity: // AzaharVR
        return MenuSetting::WristScreenOpacity;
    case Id::KiuBottomOpacity:
        return MenuSetting::KiuBottomOpacity;
    case Id::WristScreenAngle: // AzaharVR
        return MenuSetting::WristScreenAngle;
    case Id::KiuWristAngle: // AzaharFrame kiu140
        return MenuSetting::KiuWristAngle;
    case Id::WristScreenAlong: // AzaharVR
        return MenuSetting::WristScreenAlong;
    case Id::KiuWristAlong: // AzaharFrame kiu140
        return MenuSetting::KiuWristAlong;
    case Id::KiuCutscenes: // AzaharFrame kiu140
        return MenuSetting::KiuCutscenes;
    case Id::KiuHud: // AzaharFrame kiu140
        return MenuSetting::KiuHud;
    case Id::KiuHudSize: // AzaharFrame kiu140
        return MenuSetting::KiuHudSize;
    case Id::KiuHudOpacity: // AzaharFrame kiuhs3a
        return MenuSetting::KiuHudOpacity;
    case Id::KiuArm: // AzaharFrame kiu140
        return MenuSetting::KiuArm;
    case Id::KiuHudLinked: // AzaharFrame kiu140
        return MenuSetting::KiuHudLinked;
    case Id::KiuHudAcross: // AzaharFrame kiu140
        return MenuSetting::KiuHudAcross;
    case Id::KiuHudHeight: // AzaharFrame kiu140
        return MenuSetting::KiuHudHeight;
    case Id::KiuBarAcross: // AzaharFrame kiu140
        return MenuSetting::KiuBarAcross;
    case Id::KiuBarHeight: // AzaharFrame kiu140
        return MenuSetting::KiuBarHeight;
    case Id::KiuScoreAcross: // AzaharFrame kiu140
        return MenuSetting::KiuScoreAcross;
    case Id::KiuScoreHeight: // AzaharFrame kiu140
        return MenuSetting::KiuScoreHeight;
    case Id::KiuSubtitleHeight: // AzaharFrame kiu140
        return MenuSetting::KiuSubtitleHeight;
    case Id::KiuSubtitleSize: // AzaharFrame kiu140
        return MenuSetting::KiuSubtitleSize;
    case Id::KiuPowerMenu: // AzaharFrame kiuaim
        return MenuSetting::KiuPowerMenu;
    case Id::KiuPowerMenuAcross:
        return MenuSetting::KiuPowerMenuAcross;
    case Id::KiuPowerMenuHeight:
        return MenuSetting::KiuPowerMenuHeight;
    case Id::KiuPowerMenuOpacity:
        return MenuSetting::KiuPowerMenuOpacity;
    case Id::KiuStickClick: // AzaharFrame kiucam
        return MenuSetting::KiuStickClick;
    case Id::KiuDodge:
        return MenuSetting::KiuDodge;
    case Id::Kiu60Fps: // AzaharFrame kiu60
        return MenuSetting::Kiu60Fps;
    case Id::Pd3dsCamera:
        return MenuSetting::Pd3dsCamera;
    case Id::Pd3dsCompanion:
        return MenuSetting::Pd3dsCompanion;
    case Id::Pd3dsCompanionLocation:
        return MenuSetting::Pd3dsCompanionLocation;
    case Id::PdCompanionFlat:
        return MenuSetting::PdCompanionFlat;
    case Id::Pd3dsZoom:
        return MenuSetting::Pd3dsZoom;
    case Id::PokeHudUpscaling:
        return MenuSetting::PokeHudUpscaling;
    case Id::KiuHideOffHand: // AzaharFrame kiuhands
        return MenuSetting::KiuHideOffHand;
    case Id::KiuTalkPortraits: // AzaharFrame kiuaim
        return MenuSetting::KiuTalkPortraits;
    case Id::KiuBottomHudHearts: // AzaharFrame kiuhud2
        return MenuSetting::KiuBottomHudHearts;
    case Id::KiuBottomHudItems:
        return MenuSetting::KiuBottomHudItems;
    case Id::KiuBottomHudPopup:
        return MenuSetting::KiuBottomHudPopup;
    case Id::KiuTalkPortraitsOpacity:
        return MenuSetting::KiuTalkPortraitsOpacity;
    case Id::KiuPortraitsBoth:
        return MenuSetting::KiuPortraitsBoth;
    case Id::KiuPortraitsLinked:
        return MenuSetting::KiuPortraitsLinked;
    case Id::KiuPortraitsAcross:
        return MenuSetting::KiuPortraitsAcross;
    case Id::KiuPortraitsHeight:
        return MenuSetting::KiuPortraitsHeight;
    case Id::WristSide:
        return MenuSetting::WristSide;
    case Id::KiuReticleSize:
        return MenuSetting::KiuReticleSize;
    case Id::KiuMarkerSize: // AzaharVR
        return MenuSetting::KiuMarkerSize;
    case Id::KiuOverShoulder:
        return MenuSetting::KiuOverShoulder;
    case Id::KiuPitOpacity: // AzaharFrame kiu133
        return MenuSetting::KiuPitOpacity;
    case Id::KiuSnapTurn:
        return MenuSetting::KiuSnapTurn;
    case Id::WeaponScale:
        return MenuSetting::WeaponScale;
    case Id::WeaponOpacity: // AzaharFrame kiuopacity
        return MenuSetting::WeaponOpacity;
    case Id::ProjectileOpacity:
        return MenuSetting::ProjectileOpacity;
    case Id::MuzzleFlashSize: // AzaharFrame kiuweap2
        return MenuSetting::MuzzleFlashSize;
    case Id::DsConsoleMode: // AzaharVR: DS and GBA games
        return MenuSetting::DsConsoleMode;
    case Id::DsTouchEnabled:
        return MenuSetting::DsTouchEnabled;
    case Id::DsScreenRotation:
        return MenuSetting::DsScreenRotation;
    case Id::DsPrimaryScreen: // AzaharVR ds-follow3d
        return MenuSetting::DsPrimaryScreen;
    case Id::GbaSolarLevel:
        return MenuSetting::GbaSolarLevel;
    case Id::SecondScreen:
        return MenuSetting::SecondScreen;
    case Id::AllowGameEditing:
        return MenuSetting::AllowGameEditing;
    case Id::RotatePages:
        return MenuSetting::RotatePages;
    case Id::MapRefresh:
        return MenuSetting::MapRefresh;
    case Id::LayerDepth:
        return MenuSetting::LayerDepth;
    case Id::Ds3dDepth:
        return MenuSetting::Ds3dDepth;
    case Id::InvertDepth:
        return MenuSetting::InvertDepth;
    case Id::DepthEdges:
        return MenuSetting::DepthEdges;
    case Id::DepthOn:
        return MenuSetting::DepthOn;
    case Id::DepthFollows:
        return MenuSetting::DepthFollows;
    case Id::StereoStyle:
        return MenuSetting::StereoStyle;
    case Id::DominantEye:
        return MenuSetting::DominantEye;
    case Id::DioramaVolume:
        return MenuSetting::DioramaVolume;
    case Id::DioramaShadows:
        return MenuSetting::DioramaShadows;
    case Id::DioramaAutoDepth:
        return MenuSetting::DioramaAutoDepth;
    case Id::HudDepth:
        return MenuSetting::HudDepth;
    case Id::Convergence:
        return MenuSetting::Convergence;
    case Id::EyeTrackedConvergence:
        return MenuSetting::EyeTrackedConvergence;
    case Id::HoloWindow:
        return MenuSetting::HoloWindow;
    case Id::EyeConvergenceSpeed:
        return MenuSetting::EyeConvergenceSpeed;
    case Id::StereoDebugTint:
        return MenuSetting::StereoDebugTint;
    case Id::Synthetic3d:
        return MenuSetting::Synthetic3d;
    case Id::CameraZoom:
        return MenuSetting::CameraZoom;
    case Id::Shader:
        return MenuSetting::Shader;
    case Id::ShaderStrength:
        return MenuSetting::ShaderStrength;
    case Id::CrtCurvature:
        return MenuSetting::CrtCurvature;
    case Id::ShaderSecondary:
        return MenuSetting::ShaderSecondary;
    case Id::SuperResolution:
        return MenuSetting::SuperResolution;
    case Id::SuperResolutionSharpness:
        return MenuSetting::SuperResolutionSharpness;
    case Id::MetaSuperResolution:
        return MenuSetting::MetaSuperResolution;
    case Id::FrameGen:
        return MenuSetting::FrameGen;
    case Id::FrameGenFlow:
        return MenuSetting::FrameGenFlow;
    case Id::DioramaShader:
        return MenuSetting::DioramaShader;
    case Id::ColorCorrection:
        return MenuSetting::ColorCorrection;
    case Id::GbPalette:
        return MenuSetting::GbPalette;
    case Id::GbaMapSplit:
        return MenuSetting::GbaMapSplit;
    case Id::CustomLayers:
        return MenuSetting::CustomLayers;
    case Id::LayerBackground1:
        return MenuSetting::LayerBackground1;
    case Id::LayerBackground2:
        return MenuSetting::LayerBackground2;
    case Id::LayerBackground3:
        return MenuSetting::LayerBackground3;
    case Id::LayerBackground4:
        return MenuSetting::LayerBackground4;
    case Id::LayerSprites:
        return MenuSetting::LayerSprites;
    case Id::ShowControllers:
        return MenuSetting::ShowControllers;
    case Id::ControllersInFront:
        return MenuSetting::ControllersInFront;
    case Id::AutosaveKeep:
    default: // UseGlobal checks PerGameSetting first
        return MenuSetting::AutosaveKeep;
    }
}

/// AzaharFrame zipinstall: Install from Zip's page shows (over the segment and page it came from).
bool ZipShown(const Menu::MenuModel& model, const Menu::MenuView& view) {
    const auto& zip = model.mods.zip;
    if (!zip.open) {
        return false;
    }
    if (zip.target == Menu::ZipTarget::Shaders ||
        zip.target == Menu::ZipTarget::LosslessDll) { // AzaharVR
        return view.tab == Menu::Tab::Settings && view.section == Menu::SettingsSection::Graphics;
    }
    if (view.tab != Menu::Tab::Mods) {
        return false;
    }
    if (zip.target == Menu::ZipTarget::Cheats) { // AzaharFrame ui2
        return view.mods_segment == Menu::ModsSegment::Cheats;
    }
    if (zip.target == Menu::ZipTarget::Hand) { // AzaharFrame kiu140
        return view.mods_segment == Menu::ModsSegment::AngelsAim;
    }
    if (zip.target == Menu::ZipTarget::Textures) {
        return view.mods_segment == Menu::ModsSegment::Textures && // AzaharFrame ui2
               view.textures_page == Menu::TexturesPage::Download;
    }
    return view.mods_segment == Menu::ModsSegment::Mods && view.mods_page == Menu::ModsPage::Install;
}

// AzaharFrame cheatstab: the Mods tab's values from the Qt side (SetInGameMenuCheats and so on).
std::mutex g_mods_mutex;
Menu::ModsTabModel g_mods;
Menu::HomebrewTabModel g_homebrew; // AzaharFrame emerald, under g_mods_mutex

} // namespace

void SetInGameMenuCheats(const Menu::CheatsModel& cheats) {
    std::scoped_lock lock{g_mods_mutex};
    g_mods.cheats = cheats;
}

void SetInGameMenuModsList(const Menu::ModsListModel& mods) {
    std::scoped_lock lock{g_mods_mutex};
    g_mods.mods = mods;
}

void SetInGameMenuTextures(const Menu::TexturesModel& textures) {
    std::scoped_lock lock{g_mods_mutex};
    g_mods.textures = textures;
}

void SetInGameMenuZip(const Menu::ZipModel& zip) { // AzaharFrame zipinstall
    std::scoped_lock lock{g_mods_mutex};
    g_mods.zip = zip;
}

void SetInGameMenuAngelsAim(const Menu::AngelsAimModel& angels_aim) { // AzaharFrame kiufix
    std::scoped_lock lock{g_mods_mutex};
    g_mods.angels_aim = angels_aim;
}

void SetInGameMenuCtgp7(const Menu::Ctgp7Model& ctgp7) { // AzaharFrame ctgp7
    std::scoped_lock lock{g_mods_mutex};
    g_mods.ctgp7 = ctgp7;
}

Menu::ModsDialog g_notice; // AzaharFrame savestate, under g_mods_mutex
// AzaharFrame autosave: Load State's card and its list, and the Undo Load snackbar's text
std::vector<Menu::AutosaveCard> g_autosaves; // under g_mods_mutex
std::string g_undo_load;

void SetInGameMenuAutosaves(const std::vector<Menu::AutosaveCard>& autosaves,
                            const std::string& undo_load) {
    std::scoped_lock lock{g_mods_mutex};
    g_autosaves = autosaves;
    g_undo_load = undo_load;
}

void SetInGameMenuNotice(const std::string& title, const std::string& body,
                         const std::string& confirm, const std::string& cancel,
                         const std::string& extra,
                         const std::vector<std::pair<std::string, std::string>>& rows) {
    std::scoped_lock lock{g_mods_mutex};
    g_notice = {};
    if (!title.empty()) {
        g_notice.kind = Menu::ModsDialogKind::Notice;
        g_notice.mod = title;
        g_notice.other = body;
        g_notice.confirm = confirm;
        g_notice.cancel = cancel;
        g_notice.extra = extra; // AzaharFrame memwarn
        g_notice.rows = rows;
    }
}

void SetInGameMenuHomebrew(const Menu::HomebrewTabModel& homebrew) { // AzaharFrame emerald
    std::scoped_lock lock{g_mods_mutex};
    g_homebrew = homebrew;
}

// AzaharVR: the Games tab's list (frame_games.cpp), under g_mods_mutex
Menu::GamesTabModel g_games;

void SetInGameMenuGames(std::shared_ptr<const Menu::GamesSnapshot> games,
                        const std::string& running, bool download_covers) {
    std::scoped_lock lock{g_mods_mutex};
    g_games.list = std::move(games);
    g_games.download_covers = download_covers;
    g_games.running = running;
}

void SetInGameMenuCoverLogins(Common::CoverText::Login romm, Common::CoverText::Login grid_key) {
    std::scoped_lock lock{g_mods_mutex};
    g_games.romm = romm;
    g_games.grid_key = grid_key;
}

namespace {
void SetGamesSearch(const std::string& text) {
    std::scoped_lock lock{g_mods_mutex};
    g_games.search = text;
}

// AzaharVR pchelp: the Controls tab's picture as text, while the controllers in use have no
// drawings (no models found, MakeSchemeMenuDiagramArt): the page's rows in two columns, each
// heading in the accent colour, each action after its column's widest control.
void DrawMenuHelpRows(Menu::Kit& k, const Menu::Rect& area, const std::vector<Vis::HelpRow>& rows) {
    using Menu::Type;
    namespace Tok = Menu::Tok;
    constexpr float kGap = 32.0f;
    constexpr float kRowH = Menu::TabMenu::kControlsTextRowH;
    const std::size_t split = Vis::HelpColumnBreak(rows);
    const float col_w = (area.W() - kGap) * 0.5f;
    for (int col = 0; col < 2; col++) {
        const std::size_t begin = col == 0 ? 0 : split;
        const std::size_t end = col == 0 ? split : rows.size();
        const float x0 = area.x0 + static_cast<float>(col) * (col_w + kGap);
        float label_w = 0.0f;
        for (std::size_t i = begin; i < end; i++) {
            if (rows[i].kind == Vis::HelpRow::Kind::Row) {
                label_w = std::max(label_w, k.TextWidth(Type::RailLabel, rows[i].control));
            }
        }
        label_w = std::min(label_w, col_w * 0.62f);
        const float action_x = x0 + label_w + 16.0f;
        float cy = area.y0 + kRowH * 0.5f + 4.0f;
        for (std::size_t i = begin; i < end; i++, cy += kRowH) {
            const Vis::HelpRow& r = rows[i];
            if (r.kind == Vis::HelpRow::Kind::Heading) {
                k.TextMid(x0, cy, Type::Label, Tok::kPrimary, k.Fit(Type::Label, r.control, col_w));
                continue;
            }
            k.TextMid(x0, cy, Type::RailLabel, Tok::kOnSurface,
                      k.Fit(Type::RailLabel, r.control, label_w));
            k.TextMid(action_x, cy, Type::Tooltip, Tok::kOnSurfaceVariant,
                      k.Fit(Type::Tooltip, r.action, x0 + col_w - action_x));
        }
    }
}
} // namespace

struct MenuPanel::Shared {
    std::mutex mutex;
    std::condition_variable cv;
    bool quit = false;
    // A redraw asked for.
    bool job = false;
    uint64_t job_seq = 0;
    Menu::MenuModel job_model;
    Menu::MenuView job_view;
    // The newest drawing.
    uint64_t done_seq = 0;
    std::vector<uint32_t> pixels;
    Menu::MenuLayout layout;
    Menu::Page layout_page = Menu::Page::Tabs;
    bool layout_browser = false;
    // The game's title and slots (the Qt side).
    std::string title;
    std::vector<MenuSaveSlot> slots;
    bool per_game = false;
    // The controller drawings of the Controls tab (made on the drawing thread once).
    std::atomic<bool> art_ready{false};
    /// AzaharVR pchelp: the controllers the Controls tab's drawings were last made for (-1 none
    /// yet, an Input::ControllerScheme), and whether there were any (else the help as text).
    std::atomic<int> art_for{-1};
    std::atomic<bool> art_ok{false};
};

MenuPanel::MenuPanel() : shared(std::make_unique<Shared>()) {
    model.version = ReadVersion();
}

MenuPanel::~MenuPanel() {
    DestroyXr();
}

void MenuPanel::Create(Runtime& rt) {
    chain.Create(rt.session, rt.vulkan->Device(), rt.vulkan->PhysicalDevice(),
                 rt.vulkan->QueueFamily(), rt.queue_lock, rt.swapchain_format, kTexW, kTexH);
    posted_any = false;
    uploaded = 0;
    if (!worker.joinable()) {
        {
            std::scoped_lock lock{shared->mutex};
            shared->quit = false;
        }
        worker = std::thread([this] { Worker(); });
    }
    LOG_INFO(Frontend, "xr: in-game menu: {}x{} swapchain", kTexW, kTexH);
}

void MenuPanel::DestroyXr() {
    if (worker.joinable()) {
        {
            std::scoped_lock lock{shared->mutex};
            shared->quit = true;
        }
        shared->cv.notify_all();
        worker.join();
    }
    chain.Destroy();
    open = false;
}

void MenuPanel::SetInfo(const std::string& title, const std::vector<MenuSaveSlot>& slots,
                        bool per_game) {
    std::scoped_lock lock{shared->mutex};
    shared->title = title;
    shared->slots = slots;
    shared->per_game = per_game;
}

void MenuPanel::Open(const XrPosef& at, float width,
                     std::vector<std::vector<std::pair<std::string, std::string>>> rows) {
    pose = at;
    width_m = width;
    stats = std::move(rows);
    open = true;
    layers_shown = 0;
    view.tab = Menu::Tab::Main;
    view.page = Menu::Page::Tabs;
    // AzaharFrame autosave: Per-Game every time the menu opens (owner rule): a change to a
    // per-game row is for the game being played, unless Global is picked from the scope's menu.
    // BuildModel makes it Global when the game cannot have settings of its own.
    scope = Menu::OpeningScope(true);
    view.hover = view.pressed = {};
    view.open_menu = view.tooltip = view.dragging = Id::None;
    view.tooltip_index = -1;
    Resume();
    UiSound::Prepare();
    // AzaharFrame flash3: the driver pipeline cache is saved now (queued off the emulation
    // thread, at most every 30 s, only when it grew), so a crash later keeps what was built.
    VideoCore::PipelineCacheSave::Request("the VR menu opened");
}

void MenuPanel::ShowSettings() {
    view.tab = Menu::Tab::Settings;
}

void MenuPanel::Resume() {
    open = true;
    press_hand = -1;
    rest_id = Id::None;
    view.pressed = {};
    bar_press.End(); // AzaharFrame scroll
    list_drag.Cancel();
    stick_scroll.Reset();
    // Buttons held from opening (Menu, a trigger, B in the window) click nothing until let go.
    a_down = b_down = true;
    trigger_down = {true, true};
    LOG_INFO(Frontend, "xr: in-game menu: the tab menu shows");
}

void MenuPanel::BeginEdit() {
    const Vis::HelpBindings given = Vis::CurrentHelpBindings();
    const Vis::HelpBindings b = given.valid ? given : Vis::DefaultHelpBindings();
    for (std::size_t i = 0; i < edit_buttons.size(); i++) {
        edit_buttons[i] = b.buttons[i];
    }
    edit_table = TableOf(edit_buttons);
    for (std::size_t i = 0; i < edit_analogs.size(); i++) {
        edit_analogs[i] = b.analogs[i];
    }
    edit_sticks = SticksOf(edit_analogs);
    std::array<std::string, Menu::kRemapButtons> defaults;
    const Vis::HelpBindings d = Vis::DefaultHelpBindings();
    for (std::size_t i = 0; i < defaults.size(); i++) {
        defaults[i] = d.buttons[i];
    }
    remap.SetShare(Settings::values.vr_share_buttons.GetValue() != 0); // Share Buttons
    remap.Begin(edit_table, TableOf(defaults), Menu::RemapSource::Frame, edit_sticks,
                SticksOf({d.analogs[0], d.analogs[1]}));
    edit_prev = {};
    edit_b_prev = true;
    // AzaharFrame pads: Edit Controls starts on the Frame controllers.
    edit_device = Input::kFrameDeviceId;
    if (edit_pad_listening) {
        Input::Devices::CancelListen();
        edit_pad_listening = false;
    }
    UiSound::Prepare(); // AzaharFrame menuux: the click loaded before the first edit
    LOG_INFO(Frontend, "xr: in-game menu: Edit Controls");
}

// AzaharFrame pads: Edit Controls on a gamepad (its mapping from the registry, in the menu's
// terms) or the mouse (AzaharFrame padsui: its MouseInputs as they are, Touch Screen and Open
// Menu besides).
void MenuPanel::BeginDeviceEdit(const std::string& id, bool by_label) {
    if (edit_pad_listening) {
        Input::Devices::CancelListen();
        edit_pad_listening = false;
    }
    edit_device = id;
    edit_pad_by_label = by_label;
    remap.SetShare(Settings::values.vr_share_buttons.GetValue() != 0); // Share Buttons
    if (id == Input::kMouseDeviceId) {
        const Input::GamepadMapping now = Input::Devices::GetMapping(id);
        const Input::GamepadMapping def = Input::Devices::GetDefaultMapping(id);
        remap.Begin(MouseTableOf(now), MouseTableOf(def), Menu::RemapSource::Mouse, {-1, -1},
                    {-1, -1}, {now.touch, now.open_menu}, {def.touch, def.open_menu});
        mouse_test_started = false;
    } else if (id == Input::kKeyboardDeviceId) {
        // AzaharFrame keys: its key codes as they are; Open Menu, the stick keys, the modifier.
        const Input::GamepadMapping now = Input::Devices::GetMapping(id);
        const Input::GamepadMapping def = Input::Devices::GetDefaultMapping(id);
        remap.Begin(MouseTableOf(now), MouseTableOf(def), Menu::RemapSource::Keyboard, {-1, -1},
                    {-1, -1}, {-1, now.open_menu}, {-1, def.open_menu}, KeysOf(now),
                    KeysOf(def));
    } else {
        const Input::GamepadMapping now = Input::Devices::GetMapping(id);
        const Input::GamepadMapping def = Input::Devices::GetDefaultMapping(id);
        remap.Begin(Input::ControlTableOf(now, by_label), Input::ControlTableOf(def, by_label),
                    Menu::RemapSource::Pad, {now.analogs[0], now.analogs[1]},
                    {def.analogs[0], def.analogs[1]});
    }
    edit_prev = {};
    LOG_INFO(Frontend, "xr: in-game menu: Edit Controls: another device");
}

// A change of the table is written to the controls profile at once (the Qt side keeps it in the
// profile and the config), and the diagram shows it in the next frame.
void MenuPanel::EditChanged(Menu::Remap::Event e, Host& host) {
    using Event = Menu::Remap::Event;
    if (e != Event::Moved && e != Event::Swapped && e != Event::Added && e != Event::Removed &&
        e != Event::Reset) {
        return;
    }
    UiSound::PlayClick(); // AzaharFrame menuux: Steam's soft click, off this thread
    // AzaharFrame pads: a gamepad's mapping goes to user/controller-mappings.txt.
    if (edit_device != Input::kFrameDeviceId) {
        if (edit_device == Input::kMouseDeviceId) {
            // AzaharFrame padsui: the mouse's buttons, Touch Screen and Open Menu; Reset to
            // Default leaves its Mouse Mode and Recentre at Edge as they are.
            const Input::GamepadMapping cur = Input::Devices::GetMapping(edit_device);
            Input::GamepadMapping m = cur;
            for (std::size_t i = 0; i < m.buttons.size() && i < remap.Table().size(); i++) {
                m.buttons[i] = remap.Table()[i];
            }
            m.touch = remap.Extras()[0];
            m.open_menu = remap.Extras()[1];
            const bool saved = Input::Devices::SetMapping(edit_device, m);
            LOG_INFO(Frontend, "xr: in-game menu: Edit Controls: mouse {}{}",
                     e == Event::Reset ? "Reset to Default" : EditEventName(e),
                     saved ? "" : " (not saved)");
            return;
        }
        if (edit_device == Input::kKeyboardDeviceId) {
            // AzaharFrame keys: its keys, Open Menu, the stick keys and the modifier; Reset to
            // Default leaves Use This Device as it is.
            Input::GamepadMapping m = Input::Devices::GetMapping(edit_device);
            for (std::size_t i = 0; i < m.buttons.size() && i < remap.Table().size(); i++) {
                m.buttons[i] = remap.Table()[i];
            }
            m.open_menu = remap.Extras()[1];
            SetKeys(m, remap.Keys());
            const bool saved = Input::Devices::SetMapping(edit_device, m);
            LOG_INFO(Frontend, "xr: in-game menu: Edit Controls: keyboard {}{}",
                     e == Event::Reset ? "Reset to Default" : EditEventName(e),
                     saved ? "" : " (not saved)");
            return;
        }
        Input::GamepadMapping m = Input::WithControlTable(Input::Devices::GetMapping(edit_device),
                                                          remap.Table(), edit_pad_by_label);
        m.analogs = {remap.Sticks()[0], remap.Sticks()[1]}; // AzaharFrame padsui: stick routes
        const bool saved = e == Event::Reset ? (Input::Devices::ResetMapping(edit_device), true)
                                             : Input::Devices::SetMapping(edit_device, m);
        LOG_INFO(Frontend, "xr: in-game menu: Edit Controls: gamepad {}{}",
                 e == Event::Reset ? "Reset to Default" : EditEventName(e),
                 saved ? "" : " (not saved)");
        return;
    }
    ApplyTable(edit_buttons, remap.Table(), edit_table);
    edit_table = remap.Table();
    ApplySticks(edit_analogs, remap.Sticks(), edit_sticks); // AzaharFrame padsui
    edit_sticks = remap.Sticks();
    const Vis::HelpBindings given = Vis::CurrentHelpBindings();
    const Vis::HelpBindings b = given.valid ? given : Vis::DefaultHelpBindings();
    SetControlBindings(std::vector<std::string>(edit_buttons.begin(), edit_buttons.end()),
                       std::vector<std::string>(edit_analogs.begin(), edit_analogs.end()),
                       b.profile_name);
    MenuRequest r;
    r.command = MenuCommand::SetButtons;
    r.buttons.assign(edit_buttons.begin(), edit_buttons.end());
    r.analogs.assign(edit_analogs.begin(), edit_analogs.end());
    if (host.request) {
        host.request(r);
    }
    LOG_INFO(Frontend, "xr: in-game menu: Edit Controls: {}",
             e == Event::Reset ? "Reset to Default" : EditEventName(e));
}

// A Frame button pressed while a chip listens (the XR thread's raw input): B cancels, the others
// move the chip's 3DS buttons to it. Presses are edges; the game is paused, so it sees none.
void MenuPanel::EditInput(const Input::InputFrame& frame, bool have_input, float dt,
                          Host& host) {
    using Input::Control;
    // AzaharVR: a PC controller (Touch, Index, Focus 3 / XR Elite): its presses as the game gets
    // them (pc_scheme.h ListenFrame: grips as L and R, ...), and its buttons by label.
    const bool pc = scheme != Input::ControllerScheme::Frame;
    const Input::InputFrame in = Input::PcScheme::ListenFrame(scheme, frame, edit_prev_in);
    edit_prev_in = in;
    const bool pos = pc ? model.pc_face_buttons == 1 // AzaharVR: their own Face Buttons
                        : model.face_buttons == 0;
    // AzaharVR: Alternate swaps B and Y in the game (PcScheme::Game), so Y binds B's job (B
    // itself still cancels here, as A does By Position).
    const bool alt = pc && model.pc_face_buttons == 2;
    const std::array<bool, 11> now = {
        have_input && in.a,
        have_input && in.x,
        have_input && in.y,
        have_input && in.menu,
        have_input && in.view,
        have_input && in.dpad_up,
        have_input && in.dpad_down,
        have_input && in.dpad_left,
        have_input && in.dpad_right,
        have_input && in.hand[0].bumper,
        have_input && in.hand[1].bumper,
    };
    // By position the Frame's A drives the pad's B (mapper.cpp), and so on.
    const std::array<Control, 11> as = {
        pos ? Control::B : Control::A, pos ? Control::Y : Control::X,
        alt ? Control::B : pos ? Control::X : Control::Y,
        Control::Menu,     Control::View,   Control::DpadUp,  Control::DpadDown,
        Control::DpadLeft, Control::DpadRight,
        // AzaharVR trigswap: the grips are ZL and ZR there
        pc && Input::SchemeTable(scheme).triggers_are_lr ? Control::TriggerL : Control::BumperL,
        pc && Input::SchemeTable(scheme).triggers_are_lr ? Control::TriggerR : Control::BumperR};
    // AzaharFrame pads: a gamepad being edited: its own next press (devices.h); the Frame's
    // buttons are not its buttons (B still cancels, the beam still clicks).
    if (remap.Source() == Menu::RemapSource::Mouse) {
        // AzaharFrame padsui: the mouse being edited: its next click, button or wheel notch.
        if (remap.Listening() >= 0) {
            // AzaharFrame input2: in Pointer mode its touch input is the pointer's select (the
            // click that works this menu): never a binding, and never kept from the pointer, so
            // Cancel and the other chips still click. In Bottom Screen mode it may be bound, but
            // not in the first 300 ms (Remap::kSelectGuardSeconds).
            const Input::GamepadMapping mm = Input::Devices::GetMapping(edit_device);
            const bool pointer = mm.mode == static_cast<uint8_t>(Input::MouseMode::Pointer);
            remap.SetPointerSelect(mm.touch, pointer);
            if (!edit_pad_listening) {
                edit_pad_listening =
                    Input::Devices::BeginListen(edit_device, pointer ? mm.touch : -1);
            }
            if (edit_pad_listening) {
                using State = Input::GamepadHub::ListenResult::State;
                const Input::GamepadHub::ListenResult r = Input::Devices::PollListen();
                if (r.state == State::Pressed) {
                    edit_pad_listening = false;
                    EditChanged(remap.Press(r.input), host);
                } else if (r.state != State::Listening) {
                    edit_pad_listening = false;
                    EditChanged(remap.Cancel(), host); // the mouse went away
                }
            }
            EditChanged(remap.Tick(dt), host);
        } else if (edit_pad_listening) {
            Input::Devices::CancelListen();
            edit_pad_listening = false;
        }
        edit_prev = now;
        return;
    }
    // AzaharFrame input2: a gamepad never works the menu, and the Frame's triggers (the beams'
    // select) cannot be bound (Remap::Listenable): no pointer select to guard.
    remap.SetPointerSelect(-1, false);
    if (remap.Source() == Menu::RemapSource::Keyboard) {
        // AzaharFrame keys: the keyboard being edited: its next key (a stick: four in turn; the
        // hub's listening ends with each, so it starts again for the next).
        if (remap.Listening() >= 0) {
            if (!edit_pad_listening) {
                edit_pad_listening = Input::Devices::BeginListen(edit_device);
            }
            if (edit_pad_listening) {
                using State = Input::GamepadHub::ListenResult::State;
                const Input::GamepadHub::ListenResult r = Input::Devices::PollListen();
                if (r.state == State::Pressed) {
                    edit_pad_listening = false;
                    EditChanged(remap.Press(r.input), host);
                } else if (r.state != State::Listening) {
                    edit_pad_listening = false;
                    EditChanged(remap.Cancel(), host); // the keyboard went away
                }
            }
            EditChanged(remap.Tick(dt), host);
        } else if (edit_pad_listening) {
            Input::Devices::CancelListen();
            edit_pad_listening = false;
        }
        edit_prev = now;
        return;
    }
    if (remap.Source() == Menu::RemapSource::Pad) {
        if (remap.Listening() >= 0) {
            if (!edit_pad_listening) {
                edit_pad_listening = Input::Devices::BeginListen(edit_device);
            }
            if (edit_pad_listening) {
                using State = Input::GamepadHub::ListenResult::State;
                const Input::GamepadHub::ListenResult r = Input::Devices::PollListen();
                if (remap.ListeningStick()) {
                    // AzaharFrame padsui: a 3DS stick listens: the pad's sticks, two pushes. A
                    // button pressed meanwhile ends the hub's listening: listen again.
                    if (r.state == State::Listening) {
                        for (std::size_t i = 0; i < r.sticks.size(); i++) {
                            EditChanged(remap.Stick(static_cast<int>(i), r.sticks[i]), host);
                        }
                    } else if (r.state == State::Pressed) {
                        edit_pad_listening = false;
                    } else {
                        edit_pad_listening = false;
                        EditChanged(remap.Cancel(), host); // the pad went away
                    }
                    if (remap.Listening() < 0 && edit_pad_listening) {
                        Input::Devices::CancelListen();
                        edit_pad_listening = false;
                    }
                } else if (r.state == State::Pressed) {
                    edit_pad_listening = false;
                    const int control = Input::ControlOfPadInput(r.input, edit_pad_by_label);
                    if (control >= 0) {
                        EditChanged(remap.Press(control), host);
                    } // Guide, Misc1, the touchpad click: keep listening
                } else if (r.state != State::Listening) {
                    edit_pad_listening = false;
                    EditChanged(remap.Cancel(), host); // the pad went away
                }
            }
            EditChanged(remap.Tick(dt), host);
        } else if (edit_pad_listening) {
            Input::Devices::CancelListen();
            edit_pad_listening = false;
        }
        edit_prev = now;
        return;
    }
    if (remap.ListeningStick()) {
        // AzaharFrame padsui: a 3DS stick listens: each Frame stick, as the hand reads it. The
        // gestures stay on the physical sticks (mapper.cpp); only the 3DS stick's source moves.
        for (int h = 0; h < 2 && have_input; h++) {
            EditChanged(remap.Stick(h, in.hand[static_cast<std::size_t>(h)].stick), host);
        }
        EditChanged(remap.Tick(dt), host);
    } else if (remap.Listening() >= 0) {
        for (std::size_t i = 0; i < now.size(); i++) {
            if (now[i] && !edit_prev[i]) {
                EditChanged(remap.Press(static_cast<int>(as[i])), host);
                break;
            }
        }
        EditChanged(remap.Tick(dt), host);
    }
    edit_prev = now;
}

void MenuPanel::Close() {
    if (!open) {
        return;
    }
    remap.Done();
    if (edit_pad_listening) { // AzaharFrame pads
        Input::Devices::CancelListen();
        edit_pad_listening = false;
    }
    view.remap = remap.View();
    open = false;
    view.open_menu = view.dragging = Id::None;
    view.confirm = {}; // AzaharFrame compat: "This May Not Work" goes with the menu
    view.open_link.clear(); // and so do "Open <host>?" and "Requires CTGP-7"
    view.requires_ctgp7 = false;
    press_hand = -1;
    bar_press.End(); // AzaharFrame scroll
    list_drag.Cancel();
}

void MenuPanel::BuildModel(const Host& host) {
    auto& v = Settings::values;
    Menu::MenuModel m;
    bool per_game_ok;
    {
        std::scoped_lock lock{shared->mutex};
        m.game_title = shared->title;
        per_game_ok = shared->per_game;
        m.quick_load_available = false;
        for (const MenuSaveSlot& s : shared->slots) {
            if (s.slot == 0) {
                m.quick_load_available = true;
            } else {
                m.save_slots.push_back({s.slot, s.time, s.other});
            }
        }
    }
    if (!per_game_ok) {
        scope = 0;
    }
    { // AzaharFrame cheatstab
        std::scoped_lock lock{g_mods_mutex};
        m.mods = g_mods;
        // AzaharFrame kiuusa: first person's rows also where the hooks found the code of a
        // mapped build, USA Rev 1. The European game's rows show by its title
        // (citra_qt/frame_mods.cpp).
        if (m.mods.angels_aim.shown && Kiu::FirstPerson::CodeMapped()) {
            m.mods.angels_aim.mapped = true;
        }
        m.mods.pokedaisy.shown = Common::PokeDaisyCompanion::SupportedGameRunning();
        m.mods.pokedaisy.nds = Common::PokeDaisyCompanion::SupportedNdsRunning();
        m.homebrew = g_homebrew; // AzaharFrame emerald
        m.games = g_games;       // AzaharVR: shared, not copied
        m.notice = g_notice;     // AzaharFrame savestate
        m.autosaves = g_autosaves; // AzaharFrame autosave
        m.undo_load = g_undo_load;
    }
    if (view.tab == Menu::Tab::Homebrew && // AzaharFrame ui3: its own tab
        // AzaharFrame emerald: the progress ring turns
        std::any_of(m.homebrew.items.begin(), m.homebrew.items.end(),
                    [](const Menu::HomebrewItem& i) { return (i.busy && i.progress < 0) || i.checking; })) {
        m.homebrew.spin = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                               std::chrono::steady_clock::now().time_since_epoch())
                                               .count() /
                                           66);
    }
    if (m.mods.cheats.download == Menu::DownloadState::Downloading && view.tab == Menu::Tab::Mods &&
        view.mods_segment == Menu::ModsSegment::Cheats) {
        // The progress indicators turn, 15 steps a second (a redraw each step) while they show.
        m.mods.cheats.spin =
            static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch())
                                 .count() /
                             66);
    }
    // AzaharFrame ctgp7: the CTGP-7 segment only while it shows (Mario Kart 7 open); its bar moves
    if (!m.mods.ctgp7.shown) {
        if (view.mods_segment == Menu::ModsSegment::Ctgp7) {
            view.mods_segment = Menu::ModsSegment::Cheats;
        }
        view.requires_ctgp7 = false;
    }
    // (AzaharFrame kiufix: the Angel's Aim segment too: AimPageKeep, below.)
    if (!m.mods.angels_aim.shown) {
        view.angels_intro = false; // AzaharFrame kiuweap2: its prompt goes with the game
    }
    if (!m.mods.pokedaisy.shown && view.mods_segment == Menu::ModsSegment::PokeDaisy) {
        view.mods_segment = Menu::ModsSegment::Cheats;
    }
    if (m.mods.ctgp7.busy && m.mods.ctgp7.permille < 0 && view.tab == Menu::Tab::Mods &&
        view.mods_segment == Menu::ModsSegment::Ctgp7) {
        m.mods.ctgp7.spin = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                 std::chrono::steady_clock::now().time_since_epoch())
                                                 .count() /
                                             66);
    }
    // Position: the running console's own (settings.h Graphics)
    const Settings::ConsoleGraphics position = Settings::Graphics(
        Common::AltCore::GroupOf(GetCoreCapabilities().kind));
    m.hide_bottom_screen = position.hide_bottom_screen.GetValue();
    m.gaze_available = VideoCore::Gaze::g_available.load(std::memory_order_relaxed);
    m.gaze_dim_secondary = v.vr_gaze_dim_secondary.GetValue();
    m.gaze_dim_amount = static_cast<int>(std::clamp<u32>(v.vr_gaze_dim_amount.GetValue(), 0, 100));
    m.eye_tracked_convergence = v.vr_eye_tracked_convergence.GetValue();
    m.holo_window = v.vr_holo_window.GetValue();
    m.eye_convergence_speed =
        static_cast<int>(std::clamp<u32>(v.vr_eye_convergence_speed.GetValue(), 5, 100));
    m.screen_shape = static_cast<int>(std::min<u32>(v.vr_top_aspect.GetValue(), 6)); // fixes7
    m.screen_curve = NearestStep(kCurveSteps, position.screen_curve.GetValue());
    m.screen_layout = static_cast<int>(std::min<u32>(position.screen_layout.GetValue(), 2));
    m.screen_gap = static_cast<int>(std::min<u32>(position.screen_gap.GetValue(), 20));
    m.second_free = host.second_free;
    m.primary_screen_size = std::clamp(host.primary_size_pct, 50, 1000);
    m.secondary_screen_size =
        host.second_free
            ? std::clamp(host.secondary_size_pct, 25, 1000)
            : static_cast<int>(std::clamp<u32>(v.vr_secondary_screen_scale.GetValue(), 25, 1000));
    m.free_screen_position = v.vr_free_screen_position.GetValue();
    m.lock_to_head = v.vr_lock_to_head.GetValue();
    m.lock_to_head_smoothing =
        static_cast<int>(std::min<u32>(v.vr_lock_to_head_smoothing.GetValue(), 100));
    m.pc_scheme = scheme != Input::ControllerScheme::Frame; // AzaharVR: Move Screens
    m.move_screens = static_cast<int>(std::min<u32>(v.vr_move_screens.GetValue(), 2)); // menu
    m.touchpad_touch = v.vr_touchpad_touch.GetValue() == 2 ? 1 : 0; // AzaharFrame menuux
    // AzaharVR input
    m.two_touchpads = Input::Devices::Hub().TwoTouchpads();
    m.touchpad_side = static_cast<int>(std::min<u32>(v.vr_touchpad_side.GetValue(), 2));
    m.touchpad_touch_left = v.vr_touchpad_touch_left.GetValue() == 2 ? 1 : 0;
    m.pointer_dot = static_cast<int>(std::min<u32>(v.vr_pointer_dot.GetValue(), 2));
    m.bottom_screen_reticle = // AzaharFrame mouse (4 = Eye Gaze when gaze available)
        static_cast<int>(std::min<u32>(v.vr_bottom_screen_reticle.GetValue(),
                                       m.gaze_available ? 4u : 3u));
    m.reticle_at_edge = static_cast<int>(std::min<u32>(v.vr_reticle_at_edge.GetValue(), 1));
    m.reticle_speed = static_cast<int>(std::lround( // AzaharFrame reticle: tenths
        Input::ClampReticleSpeed(v.vr_reticle_speed.GetValue()) * 10.0f));
    m.reticle_center = v.vr_reticle_center_until_pressed.GetValue(); // AzaharFrame fixes7
    m.reticle_stick = v.vr_reticle_stick_moves.GetValue();
    m.reticle_edge_cstick = v.vr_reticle_edge_cstick.GetValue(); // AzaharFrame kiu
    if (remap.Editing()) {
        // AzaharFrame padsui + pads: Edit Controls' devices from the registry (Frame Controllers,
        // each gamepad, the mouse), each with its 3DS mapping in the menu's terms; the one being
        // edited shows the state machine's table.
        const Vis::HelpBindings given = Vis::CurrentHelpBindings();
        const Vis::HelpBindings hb = given.valid ? given : Vis::DefaultHelpBindings();
        std::array<std::string, Menu::kRemapButtons> profile_buttons;
        for (std::size_t i = 0; i < profile_buttons.size(); i++) {
            profile_buttons[i] = hb.buttons[i];
        }
        const Menu::RemapSticks profile_sticks = SticksOf({hb.analogs[0], hb.analogs[1]});
        m.devices.selected = -1;
        for (const Input::DeviceInfo& d : Input::Devices::List()) {
            Menu::EditDevice e;
            e.key = d.id;
            e.name = d.name;
            e.has_touchpad = d.has_touchpad;
            e.connected = d.connected; // AzaharFrame padsui: the row's status dot
            if (d.kind == Input::DeviceKind::Frame) {
                e.kind = Menu::DeviceKind::Frame;
                // AzaharVR: a PC controller's names (grips, Right Stick Click, Menu role)
                e.names = scheme == Input::ControllerScheme::Frame   ? Menu::ButtonNames::Frame
                          : scheme == Input::ControllerScheme::Index ? Menu::ButtonNames::PcVrIndex
                                                                     : Menu::ButtonNames::PcVr;
                e.mapping = TableOf(profile_buttons);
                e.sticks = profile_sticks;
            } else if (d.kind == Input::DeviceKind::Mouse) {
                // AzaharFrame padsui: the mouse's buttons, Touch Screen and Open Menu.
                e.kind = Menu::DeviceKind::Mouse;
                e.names = Menu::ButtonNames::Mouse;
                const Input::GamepadMapping gm = Input::Devices::GetMapping(d.id);
                e.mapping = MouseTableOf(gm);
                e.sticks = {-1, -1};
                e.extras = {gm.touch, gm.open_menu};
                e.mouse_mode = gm.mode;
                e.recentre = gm.recentre;
                e.speed = gm.speed;
                e.enabled = gm.enabled;
            } else if (d.kind == Input::DeviceKind::Keyboard) {
                // AzaharFrame keys: its keys, Open Menu, the stick keys and the modifier.
                e.kind = Menu::DeviceKind::Keyboard;
                e.names = Menu::ButtonNames::Keyboard;
                const Input::GamepadMapping gm = Input::Devices::GetMapping(d.id);
                e.mapping = MouseTableOf(gm);
                e.sticks = {-1, -1};
                e.extras = {-1, gm.open_menu};
                e.keys = KeysOf(gm);
                e.enabled = gm.enabled;
            } else {
                e.kind = Menu::DeviceKind::Gamepad;
                e.names = Menu::NamesFor(static_cast<int>(d.type), d.steam_input);
                const Input::GamepadMapping gm = Input::Devices::GetMapping(d.id);
                e.mapping = Input::ControlTableOf(gm, Input::ReportsByLabel(d.type, d.steam_input));
                e.sticks = {gm.analogs[0], gm.analogs[1]};
                e.recentre = gm.recentre; // AzaharFrame padsui
                e.enabled = gm.enabled;
            }
            if (d.id == edit_device) {
                m.devices.selected = static_cast<int>(m.devices.list.size());
                e.mapping = remap.Table();
                e.sticks = remap.Sticks();
                if (e.kind == Menu::DeviceKind::Mouse || e.kind == Menu::DeviceKind::Keyboard) {
                    e.extras = remap.Extras();
                    e.keys = remap.Keys(); // AzaharFrame keys (none for the mouse)
                }
            }
            m.devices.list.push_back(std::move(e));
        }
        if (m.devices.selected < 0) {
            // The device went from the list (it never does while the program runs): the Frame's.
            m.devices.selected = 0;
            edit_device = Input::kFrameDeviceId;
            BeginEdit();
            m.devices.list[0].mapping = remap.Table();
            m.devices.list[0].sticks = remap.Sticks();
        }
        // The Pointer Test: the chosen gamepad's touchpad, or the mouse over the window.
        const Menu::EditDevice& sel = m.devices.list[static_cast<std::size_t>(m.devices.selected)];
        if (sel.kind == Menu::DeviceKind::Mouse) {
            // AzaharFrame padsui: in Bottom Screen mode, a cursor of the menu's own, moved as the
            // game's would be (relative, clamped); its touch input pressed is a touch. In Pointer
            // mode the ray is the test.
            const Input::MouseFrame mf = Input::Devices::Hub().LastMouse();
            if (!mouse_test_started) {
                mouse_test = {0.5f, 0.5f};
                mouse_test_started = true;
            }
            const float gain = Input::MouseScreenGain(mf.speed);
            mouse_test.x = std::clamp(mouse_test.x + mf.motion.x * gain / 320.0f, 0.0f, 1.0f);
            mouse_test.y = std::clamp(mouse_test.y + mf.motion.y * gain / 240.0f, 0.0f, 1.0f);
            m.devices.pointer = {mf.present && sel.mouse_mode != 1, mf.Touch(), mouse_test.x,
                                 mouse_test.y};
        } else if (sel.kind == Menu::DeviceKind::Gamepad && sel.has_touchpad) {
            // AzaharVR input: of two pads the chosen one; with Both the left one while it is
            // touched and the right one is not.
            Input::TouchpadFrame tf;
            Input::PickTouchpads(Input::Devices::GetTouchpad(sel.key),
                                 v.vr_touchpad_side.GetValue(),
                                 Input::TouchpadModeFrom(v.vr_touchpad_touch.GetValue()),
                                 Input::TouchpadModeFrom(v.vr_touchpad_touch_left.GetValue()), tf);
            const bool left = !(tf.pad.contact || tf.pad.click) && tf.left_pad.present;
            const Input::PadSample& pad = left ? tf.left_pad : tf.pad;
            const bool click_mode = // AzaharFrame menuux
                (left ? tf.left_mode : tf.mode) == Input::TouchpadMode::Click;
            m.devices.pointer = {pad.contact || pad.click, click_mode ? pad.click : pad.contact,
                                 std::clamp(pad.x, 0.0f, 1.0f), std::clamp(pad.y, 0.0f, 1.0f)};
        }
    }
    const float ox = v.vr_immersive_offset_x.GetValue(), oy = v.vr_immersive_offset_y.GetValue();
    m.immersive_offset = OffsetText(ox, oy);
    m.immersive_offset_set = std::fabs(ox) >= 0.05f || std::fabs(oy) >= 0.05f;
    m.show_stats = v.vr_show_stats.GetValue();
    m.stats_position = static_cast<int>(std::min<u32>(v.vr_stats_position.GetValue(), 1));
    // The rows of the stats panel, in their groups (AzaharVR statsorder: stats_rows.h).
    m.stats = stats;
    m.version = model.version;
    m.controls_page = controls_page;
    m.scope = scope;
    m.background = static_cast<int>(std::min<u32>(v.vr_background.GetValue(), 2));
    m.menu_pauses_game = v.vr_menu_pauses_game.GetValue(); // AzaharVR
    m.menu_sounds = v.vr_menu_sounds.GetValue();
    m.streamer = host.streamer;
    m.passthrough_ok = host.passthrough_ok;                    // AzaharVR passthrough
    m.key_color = static_cast<int>(std::min<u32>(v.vr_chroma_key_color.GetValue(), 2));
    m.see_through_sky = v.vr_see_through_sky.GetValue();
    m.cpu_narrowed = Common::CpuAffinity::Narrowed(); // AzaharVR cpuwide
    m.use_all_cpu_cores = v.vr_use_all_cpu_cores.GetValue();
    m.face_buttons = static_cast<int>(std::min<u32>(v.vr_face_buttons.GetValue(), 1));
    m.share_buttons = v.vr_share_buttons.GetValue() != 0;
    m.pc_face_buttons = static_cast<int>(std::min<u32>(v.vr_pc_face_buttons.GetValue(), 2));
    // AzaharVR pchelp: Controllers (PC builds only), and on the Controls tab the picture as the
    // help's rows while these controllers have no drawings (counted again when what they say
    // changes).
    m.controller_type_row = Common::FrameProduct::kHasControllerSchemes;
    m.controller_type = static_cast<int>(std::min<u32>(v.vr_controller_type.GetValue(), 4));
    m.controls_scheme = static_cast<uint8_t>(scheme);
    // The Frame's build keeps an empty picture without drawings, as before.
    const bool force_picture =
        Vis::ForceControlsPicture() && Vis::ControlsPictureFor(scheme) != nullptr; // AzaharVR ctlpng
    const bool art_none = Common::FrameProduct::kHasControllerSchemes &&
                          shared->art_for.load(std::memory_order_acquire) == static_cast<int>(scheme) &&
                          (!shared->art_ok.load(std::memory_order_relaxed) || force_picture);
    if (view.tab == Menu::Tab::Controls && art_none) {
        const Vis::HelpBindings bindings = Vis::CurrentHelpBindings();
        const Vis::HelpContext ctx{.face_by_position = m.face_buttons == 0,
                                   .pc_faces = m.pc_face_buttons,
                                   .in_menu = true,
                                   .game_running = true,
                                   .console = m.core.kind,
                                   .scheme = scheme};
        if (!text_rows_counted || ctx.scheme != text_rows_ctx.scheme ||
            ctx.console != text_rows_ctx.console ||
            bindings.buttons != text_rows_bindings.buttons ||
            bindings.analogs != text_rows_bindings.analogs ||
            bindings.valid != text_rows_bindings.valid) {
            const Vis::HelpPage page = Vis::BuildHelp(bindings, ctx);
            text_rows = {static_cast<int>(page.game.size()), static_cast<int>(page.window.size())};
            text_rows_bindings = bindings;
            text_rows_ctx = ctx;
            text_rows_counted = true;
        }
        m.controls_text_rows = text_rows;
        if (const Vis::ControlsPicture* picture = Vis::ControlsPictureFor(scheme)) {
            m.controls_text_rows[0] = 0; // AzaharVR ctlpng: In Game is the README's picture
            m.controls_picture_aspect = static_cast<float>(picture->height) / picture->width;
        }
    }
    m.motion_controls = static_cast<int>(std::min<u32>(v.vr_motion_controls.GetValue(), 3));
    m.gyro_aim = static_cast<int>(std::min<u32>(v.vr_gyro_aim.GetValue(), 2)); // AzaharFrame kiugyro
    m.gyro_sensitivity = static_cast<int>(
        std::lround(Input::ClampGyroSensitivity(v.vr_gyro_sensitivity.GetValue()) * 10.0f));
    m.turn_zone = static_cast<int>(
        std::min<u32>(v.vr_light_gun_turn_zone.GetValue(), Input::kTurnZoneMaxPercent));
    m.turn_speed = static_cast<int>(
        std::lround(Input::ClampTurnSpeed(v.vr_light_gun_turn_speed.GetValue()) * 10.0f));
    m.turn_speed_vertical = static_cast<int>(std::lround( // AzaharFrame fixa
        Input::ClampTurnSpeedVertical(v.vr_light_gun_turn_speed_vertical.GetValue()) * 10.0f));
    m.recoil = v.vr_light_gun_recoil.GetValue();
    m.weapon_in_hand = v.vr_light_gun_weapon.GetValue(); // AzaharFrame kiuguns
    m.laser_sight = v.vr_light_gun_laser.GetValue();
    m.muzzle_flash = v.vr_light_gun_flash.GetValue(); // AzaharFrame kiuflash
    m.projectiles = v.vr_light_gun_projectile.GetValue();
    m.projectile_size =
        static_cast<int>(std::clamp<u32>(v.vr_light_gun_projectile_size.GetValue(), 50, 200));
    m.projectile_speed =
        static_cast<int>(std::clamp<u32>(v.vr_light_gun_projectile_speed.GetValue(), 50, 200));
    m.recoil_charged = static_cast<int>(std::min<u32>(v.vr_light_gun_recoil_charged.GetValue(), 100));
    m.recoil_rapid = static_cast<int>(std::min<u32>(v.vr_light_gun_recoil_rapid.GetValue(), 100));
    m.weapon_size = static_cast<int>(std::min<u32>(v.vr_light_gun_weapon_size.GetValue(), 1));
    m.weapon_scale =
        static_cast<int>(std::clamp<u32>(v.vr_light_gun_weapon_scale.GetValue(), 50, 150));
    m.keep_on_screen = v.vr_light_gun_lock.GetValue(); // AzaharFrame kiuaim3
    m.grip_frees_aim = static_cast<int>(std::min<u32>(v.vr_light_gun_grip.GetValue(), 1));
    m.turn_zone_from =
        static_cast<int>(std::min<u32>(v.vr_light_gun_turn_zone_from.GetValue(), 1));
    m.weapon_opacity = // AzaharFrame kiuopacity
        static_cast<int>(std::clamp<u32>(v.vr_light_gun_weapon_opacity.GetValue(), 20, 100));
    m.projectile_opacity =
        static_cast<int>(std::clamp<u32>(v.vr_light_gun_projectile_opacity.GetValue(), 20, 100));
    m.flash_size = // AzaharFrame kiuweap2
        static_cast<int>(std::clamp<u32>(v.vr_light_gun_muzzle_flash_size.GetValue(), 50, 300));
    m.trigger_layout = // AzaharFrame kiufire
        static_cast<int>(std::min<u32>(v.vr_kiu_trigger_layout.GetValue(), 1));
    // AzaharFrame kiutoggles: the settings themselves (a test switch, when set, wins where they
    // are read, not here: the rows show what the player chose).
    // AzaharFrame kiu131: Bottom Screen as it acts (its old two settings while it is Off).
    m.kiu_bottom_screen = static_cast<int>(Kiu::FirstPerson::BottomScreenModeFor(
        v.vr_kiu_bottom_screen.GetValue(), v.vr_kiu_wrist_screen.GetValue(),
        v.vr_kiu_talk_panel.GetValue()));
    m.wrist_screen_size = static_cast<int>(v.vr_wrist_screen_size.GetValue()); // AzaharVR
    m.wrist_screen_opacity = static_cast<int>(v.vr_wrist_screen_opacity.GetValue()); // AzaharVR
    m.wrist_screen_angle = static_cast<int>(v.vr_wrist_screen_angle.GetValue()); // AzaharVR
    m.wrist_screen_along = static_cast<int>(v.vr_wrist_screen_arm.GetValue()); // AzaharVR
    m.kiu_bottom_size = static_cast<int>(std::clamp<u32>(v.vr_kiu_bottom_size.GetValue(), 50, 200));
    m.kiu_bottom_opacity =
        static_cast<int>(std::clamp<u32>(v.vr_kiu_bottom_opacity.GetValue(), 20, 100));
    const auto moved = [](const auto& s) { return std::abs(s.GetValue() - s.GetDefault()) > 0.05f; };
    m.kiu_bottom_moved = moved(v.vr_kiu_bottom_x) || moved(v.vr_kiu_bottom_y);
    m.kiu_wrist_angle = static_cast<int>(v.vr_kiu_wrist_angle.GetValue()); // AzaharFrame kiu140
    m.kiu_wrist_along = static_cast<int>(v.vr_kiu_wrist_along.GetValue()); // AzaharFrame kiu140
    m.kiu_cutscenes = static_cast<int>(v.vr_kiu_cutscenes.GetValue()); // AzaharFrame kiu140
    m.kiu_hud = static_cast<int>(v.vr_kiu_hud.GetValue()); // AzaharFrame kiu140
    m.kiu_hud_size = static_cast<int>(v.vr_kiu_hud_size.GetValue()); // AzaharFrame kiu140
    m.kiu_hud_opacity = static_cast<int>(v.vr_kiu_hud_opacity.GetValue()); // AzaharFrame kiuhs3a
    m.kiu_arm = static_cast<int>(v.vr_kiu_arm.GetValue()); // AzaharFrame kiu140
    m.kiu_hud_linked = static_cast<int>(v.vr_kiu_hud_linked.GetValue()); // AzaharFrame kiu140
    m.kiu_hud_across = static_cast<int>(v.vr_kiu_hud_across.GetValue()); // AzaharFrame kiu140
    m.kiu_hud_height = static_cast<int>(v.vr_kiu_hud_height.GetValue()); // AzaharFrame kiu140
    m.kiu_bar_across = static_cast<int>(v.vr_kiu_bar_across.GetValue()); // AzaharFrame kiu140
    m.kiu_bar_height = static_cast<int>(v.vr_kiu_bar_height.GetValue()); // AzaharFrame kiu140
    m.kiu_score_across = static_cast<int>(v.vr_kiu_score_across.GetValue()); // AzaharFrame kiu140
    m.kiu_score_height = static_cast<int>(v.vr_kiu_score_height.GetValue()); // AzaharFrame kiu140
    m.kiu_subtitle_height = static_cast<int>(v.vr_kiu_subtitle_height.GetValue()); // AzaharFrame kiu140
    m.kiu_subtitle_size = static_cast<int>(v.vr_kiu_subtitle_size.GetValue()); // AzaharFrame kiu140
    m.kiu_power_menu = static_cast<int>(std::min<u32>(v.vr_kiu_power_menu.GetValue(), 4)); // AzaharFrame kiuaim
    m.kiu_power_menu_across = static_cast<int>(v.vr_kiu_power_menu_across.GetValue());
    m.kiu_power_menu_height = static_cast<int>(v.vr_kiu_power_menu_height.GetValue());
    m.kiu_power_menu_opacity =
        static_cast<int>(std::clamp<u32>(v.vr_kiu_power_menu_opacity.GetValue(), 20, 100));
    m.kiu_stick_click = static_cast<int>(std::min<u32>(v.vr_kiu_stick_click.GetValue(), 1)); // AzaharFrame kiucam
    m.kiu_dodge = static_cast<int>(std::min<u32>(v.vr_kiu_dodge.GetValue(), 2));
    m.kiu_60fps = v.vr_kiu_60fps.GetValue() ? 1 : 0; // AzaharFrame kiu60
    m.pd3ds_camera = v.vr_pd3ds_camera.GetValue() ? 1 : 0;
    m.pd3ds_zoom = static_cast<int>(std::min<u32>(v.vr_pd3ds_zoom.GetValue(), 2));
    m.poke_hud_upscaling =
        static_cast<int>(std::min<u32>(v.vr_pokedaisy_hud_upscaling.GetValue(), 3));
    m.pd3ds_companion = v.vr_pd3ds_companion.GetValue() ? 1 : 0;
    m.pd3ds_companion_location =
        static_cast<int>(std::min<u32>(v.vr_pd3ds_companion_location.GetValue(), 1));
    m.pd_companion_flat = v.pd_companion_flat.GetValue() ? 1 : 0;
    m.kiu_hide_off_hand = static_cast<int>(v.vr_kiu_hide_off_hand.GetValue()); // AzaharFrame kiuhands
    m.kiu_talk_portraits = v.vr_kiu_talk_portraits.GetValue() ? 1 : 0; // AzaharFrame kiuaim
    m.kiu_bottom_hud_hearts = v.vr_kiu_bottom_hud_hearts.GetValue(); // AzaharFrame kiuhud2
    m.kiu_bottom_hud_items = v.vr_kiu_bottom_hud_items.GetValue();
    m.kiu_bottom_hud_popup = v.vr_kiu_bottom_hud_popup.GetValue();
    m.kiu_talk_portraits_opacity = static_cast<int>(
        std::clamp<u32>(v.vr_kiu_talk_portraits_opacity.GetValue(), 20, 100));
    m.kiu_portraits_both = v.vr_kiu_portraits_both.GetValue() ? 1 : 0;
    m.kiu_portraits_linked = v.vr_kiu_portraits_linked.GetValue() ? 1 : 0;
    m.kiu_portraits_across = static_cast<int>(v.vr_kiu_portraits_across.GetValue());
    m.kiu_portraits_height = static_cast<int>(v.vr_kiu_portraits_height.GetValue());
    m.wrist_side = static_cast<int>(std::min<u32>(v.vr_wrist_side.GetValue(), 1));
    m.kiu_reticle_size =
        static_cast<int>(std::clamp<u32>(v.vr_kiu_reticle_size.GetValue(), 30, 150));
    m.kiu_marker_size = // AzaharVR
        static_cast<int>(std::clamp<u32>(v.vr_kiu_marker_size.GetValue(), 15, 100));
    m.kiu_view = Kiu::FirstPerson::ViewFor(v.vr_kiu_over_shoulder.GetValue(),
                                           v.vr_kiu_game_camera.GetValue()); // AzaharFrame kiu133
    m.kiu_pit_opacity =
        static_cast<int>(std::clamp<u32>(v.vr_kiu_pit_opacity.GetValue(), 20, 100));
    m.kiu_snap_turn = Menu::SnapTurnIndexOf(static_cast<int>(v.vr_kiu_snap_turn.GetValue()));
    m.angels_intro_shown = v.vr_angels_aim_intro_shown.GetValue();
    m.show_controllers = v.vr_show_controllers.GetValue();
    m.controllers_in_front = // AzaharFrame ctrlfront
        static_cast<int>(std::min<u32>(v.vr_controllers_in_front.GetValue(), 3));
    m.window_scale = NearestStep(kScaleSteps, v.vr_window_scale.GetValue());
    // AzaharFrame depth3d; natural: in the Full modes the Full modes' own 3D Depth.
    m.depth_3d = static_cast<int>(
        v.vr_immersive_mode.GetValue() >= 2
            ? Immersive::Layout::NaturalDepthPercent(
                  !v.vr_immersive_depth.UsingGlobal(), v.vr_immersive_depth.GetValue(),
                  !v.factor_3d.UsingGlobal(), v.factor_3d.GetValue())
            : std::min<u32>(v.factor_3d.GetValue(), 100));
    // AzaharFrame menuux: the renderer's settings.
    // the running console's own (settings.h Graphics)
    const Settings::ConsoleGraphics own = Settings::Graphics(
        Common::AltCore::GroupOf(GetCoreCapabilities().kind));
    m.internal_resolution = static_cast<int>(std::min<u32>(own.resolution_factor.GetValue(), 18));
    m.dynamic_resolution = v.vr_dynamic_resolution.GetValue();
    m.texture_filter = 0; // a filter the console has not (GB/GBA's Bicubic): None, as drawn
    {
        const auto filters = Menu::TextureFiltersFor(GetCoreCapabilities()); // m.core is later
        for (std::size_t i = 0; i < filters.size(); i++) {
            if (static_cast<int>(own.texture_filter.GetValue()) == filters[i]) {
                m.texture_filter = static_cast<int>(i);
            }
        }
    }
    m.async_shaders = v.async_shader_compilation.GetValue();
    m.accurate_image_copies = // AzaharFrame accxfer, xfergpu: 0 Off, 1 Automatic, 2 On
        std::min(static_cast<int>(v.image_copy_accuracy.GetValue()), 2);
    m.even_frame_pacing = v.pace_render_ahead.GetValue(); // AzaharVR timing
    m.new_3ds_clock = v.new_3ds_clock.GetValue();
    m.fast_forward_audio = static_cast<int>(Settings::FastForwardAudioIndex(
        v.fast_forward_audio.GetValue())); // AzaharFrame ffaudio, ffspeed: the row's order
    m.fast_forward_speed = 0;
    {
        const double ff = v.turbo_limit.GetValue();
        double best = 1e9;
        for (std::size_t i = 0; i < Menu::kFastForwardSpeeds.size(); i++) {
            const double d = std::fabs(ff - Menu::kFastForwardSpeeds[i]);
            if (d < best) {
                best = d;
                m.fast_forward_speed = static_cast<int>(i);
            }
        }
    }
    // AzaharFrame compat: mods turned off after the game closed unexpectedly: the Mods tab's Mods
    // segment shows their snackbar, once per notice
    if (m.mods.mods.turned_off_serial != turned_off_seen) {
        turned_off_seen = m.mods.mods.turned_off_serial;
        if (!m.mods.mods.turned_off.empty()) {
            view.tab = Menu::Tab::Mods;
            view.mods_segment = Menu::ModsSegment::Mods;
            view.mods_page = Menu::ModsPage::Loaded;
            view.page = Menu::Page::Tabs;
        }
    }
    // AzaharFrame texui: the two switches straight from the settings (the rest is the Qt side's)
    m.mods.textures.custom_textures = v.custom_textures.GetValue();
    m.mods.textures.preload = v.preload_textures.GetValue();
    // AzaharFrame stall: also while Install Mods waits for its first answer (the catalog still
    // Idle): the ring turns from the start, and never stands still.
    {
        // AzaharFrame jsoncrash: the page asks again until something answers (see ShouldAskCatalog)
        const long long now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count();
        // AzaharFrame ctgp7b: the CTGP-7 segment lists the catalog's mods for CTGP-7 too
        const bool shown = view.tab == Menu::Tab::Mods &&
                           ((view.mods_segment == Menu::ModsSegment::Mods &&
                             view.mods_page == Menu::ModsPage::Install) ||
                            (view.mods_segment == Menu::ModsSegment::Ctgp7 && m.mods.ctgp7.shown) ||
                            // AzaharFrame kiufix: Angel's Aim lists the C-Stick & Gyro mod
                            (view.mods_segment == Menu::ModsSegment::AngelsAim &&
                             m.mods.angels_aim.shown));
        if (!shown) {
            catalog_ask_ms = -1;
        } else if (Menu::ShouldAskCatalog(m.mods.mods.catalog, shown, now_ms, catalog_ask_ms)) {
            catalog_ask_ms = now_ms;
            if (host.request) {
                MenuRequest r;
                r.command = MenuCommand::LoadModCatalog;
                host.request(r);
            }
        }
    }
    {
        // The Textures segment shows (the game's packs): which of them have an update is said once.
        // Asked again until it arrives, as above
        const long long now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count();
        const bool shown = view.tab == Menu::Tab::Mods &&
                           view.mods_segment == Menu::ModsSegment::Textures;
        if (!shown) {
            textures_told_ms = -1;
        } else if (Menu::ShouldTellTextures(m.mods.textures.shown, now_ms, textures_told_ms)) {
            textures_told_ms = now_ms;
            if (host.request) {
                MenuRequest r;
                r.command = MenuCommand::TexturesShown;
                host.request(r);
            }
        }
    }
    bool spinning = m.mods.mods.catalog == Menu::CatalogState::Loading ||
                    (m.mods.mods.catalog != Menu::CatalogState::Ready &&
                     m.mods.mods.catalog != Menu::CatalogState::Failed &&
                     view.mods_page == Menu::ModsPage::Install);
    for (const auto& o : m.mods.mods.available) {
        spinning |= o.state == Menu::OfferState::Installing;
    }
    if (spinning && view.tab == Menu::Tab::Mods &&
        (view.mods_segment == Menu::ModsSegment::Mods ||
         view.mods_segment == Menu::ModsSegment::Ctgp7)) { // AzaharFrame ctgp7b: its mods' rings
        // The progress rings turn, 15 steps a second (a redraw each step) while they show.
        m.mods.mods.spin = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                std::chrono::steady_clock::now().time_since_epoch())
                                                .count() /
                                            66);
    }
    if ((m.mods.zip.working || m.mods.zip.loading) && view.tab == Menu::Tab::Mods) {
        // AzaharFrame zipinstall: Install from Zip's ring
        m.mods.zip.spin = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                               std::chrono::steady_clock::now().time_since_epoch())
                                               .count() /
                                           66);
    }
    if (m.mods.textures.downloading && view.tab == Menu::Tab::Mods &&
        view.mods_segment == Menu::ModsSegment::Textures &&
        view.textures_page == Menu::TexturesPage::Download) {
        m.mods.textures.spin = static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                .count() /
            66);
    }
    if (m.mods.textures.parts.optimize.state == Menu::OptimizeState::Checking &&
        view.tab == Menu::Tab::Mods && view.textures_page == Menu::TexturesPage::Parts) {
        // AzaharFrame ui3: Optimize for Frame's ring while the estimate runs
        m.mods.textures.parts.optimize.spin = static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                .count() /
            66);
    }
    // AzaharFrame kiumode: the stored value (4 Angel's Aim; the row shows it by ModeIndexOf)
    m.immersive_mode = static_cast<int>(std::min<u32>(v.vr_immersive_mode.GetValue(), 4));
    // AzaharFrame fovaxis: Render Margin per axis (the level each one shows: render_margin.h)
    m.margin_x = static_cast<int>(Immersive::Margin::Level(Immersive::Margin::Axis::Horizontal));
    m.margin_y = static_cast<int>(Immersive::Margin::Level(Immersive::Margin::Axis::Vertical));
    m.game_fov = v.vr_immersive_game_fov.GetValue();
    m.camera_pullback = v.vr_immersive_pullback.GetValue();
    // AzaharFrame depth, fovonce: 0 Off, 1 Set Once, 2 Always
    m.match_camera =
        static_cast<int>(std::min<u32>(v.vr_immersive_match_camera_mode.GetValue(), 2));
    // AzaharFrame kiu: signed percent
    m.scale_x = FrameXr::Immersive::Layout::ScalePercent(v.vr_immersive_scale_x.GetValue());
    m.scale_y = FrameXr::Immersive::Layout::ScalePercent(v.vr_immersive_scale_y.GetValue());
    m.scale_mode = v.vr_immersive_scale_mode.GetValue() == 0 ? 0 : 1; // AzaharFrame fovscale
    m.hud_spacing_x = VideoCore::HudSpacing::ClampSpacing(v.vr_immersive_hud_spacing_x.GetValue()); // hudmove
    m.hud_spacing_y = VideoCore::HudSpacing::ClampSpacing(v.vr_immersive_hud_spacing_y.GetValue());
    {
        // AzaharFrame fovaxis: past the caps against warping: "May Warp" on the scale's row.
        const auto warp = Immersive::Layout::ScalesMayWarp(
            static_cast<u32>(m.margin_x), static_cast<u32>(m.margin_y), m.scale_x, m.scale_y,
            m.scale_mode == 0 ? Immersive::Layout::ScaleMode::Stretch
                              : Immersive::Layout::ScaleMode::FieldOfView);
        m.scale_x_warp = warp.x;
        m.scale_y_warp = warp.y;
    }
    // AzaharFrame natural: World Scale's nearest stop, Follow Screen Size.
    m.world_scale_stop = Immersive::Layout::WorldScaleStop(v.vr_immersive_world_scale.GetValue());
    m.follow_screen = v.vr_immersive_follow_screen.GetValue();
    m.motion_clarity_immersive = v.vr_motion_clarity_immersive.GetValue(); // AzaharFrame projdef
    m.motion_clarity_normal = v.vr_motion_clarity_normal.GetValue();       // AzaharFrame fixa
    m.match_bottom = v.vr_motion_clarity_match_bottom.GetValue();           // AzaharFrame fixa
    m.bfi_uneven_hz = MotionClarity::UnevenHz( // AzaharFrame bfidr
        Common::StallTelemetry::Get().display_period_ns.load(std::memory_order_relaxed));
    m.screen_as_panel = !v.vr_screens_in_projection.GetValue();            // AzaharFrame projdef
    m.refresh_rates = RefreshRate::g_offered.load(std::memory_order_relaxed); // AzaharVR
    m.refresh_rate = RefreshRate::IndexOf(m.refresh_rates, static_cast<int>(v.vr_refresh_rate.GetValue()));
    m.foveated_rendering =
        static_cast<int>(std::min<u32>(v.vr_foveated_rendering.GetValue(), 3)); // AzaharVR foveation
    m.foveation_inner_radius =
        static_cast<int>(std::clamp<u32>(v.vr_foveation_inner_radius.GetValue(), 10, 80));
    m.foveation_middle_radius =
        static_cast<int>(std::clamp<u32>(v.vr_foveation_middle_radius.GetValue(), 20, 100));
    m.foveation_middle_rate =
        static_cast<int>(std::min<u32>(v.vr_foveation_middle_rate.GetValue(), 4));
    m.foveation_outer_rate =
        static_cast<int>(std::min<u32>(v.vr_foveation_outer_rate.GetValue(), 4));
    // AzaharFrame autosave: the running game's values (its own, else the global ones)
    m.autosave = v.autosave_enabled.GetValue();
    m.autosave_every = 0;
    for (std::size_t i = 0; i < Menu::kAutosaveEvery.size(); i++) {
        if (static_cast<u32>(Menu::kAutosaveEvery[i]) <= v.autosave_every.GetValue()) {
            m.autosave_every = static_cast<int>(i);
        }
    }
    m.autosave_keep = static_cast<int>(std::clamp<u32>(v.autosave_keep.GetValue(), 1, 10));

    PerGame::FillGameValues(m); // AzaharFrame useglobal; reticle: the scope control's count
    const auto lock = [&m](Id id, Lock l) { m.locked[static_cast<std::size_t>(id)] = l; };
    // AzaharVR: with no Per-Game to choose (a .3dsx has no per-game file) a value set for this run
    // (homebrew/emerald3ds.h) stays open: a change is for the run too, the saved one is kept.
    for (int i = 0; i < Menu::kIdCount; i++) {
        const Id id = static_cast<Id>(i);
        if (PerGameSetting(id) && per_game_ok && scope == 0 && !UsesGlobal(id)) {
            lock(id, Lock::GameValue);
        }
    }
    // Settings that are the same in every game stay usable in Per-Game and change the global
    // value (SetSetting); only the per-game ones follow the choice.
    if (!host.curve_ok) {
        lock(Id::ScreenCurve, Lock::Unavailable);
    }
    // AzaharVR passthrough: no lock on Background now: without Passthrough it is Black or
    // Chroma Key (Menu::BackgroundOptions).
    if (!VideoCore::Gaze::g_available.load(std::memory_order_relaxed) &&
        !VideoCore::Gaze::g_fixed.load(std::memory_order_relaxed)) {
        lock(Id::FoveatedRendering, Lock::Unavailable);
        lock(Id::FoveationInnerRadius, Lock::Unavailable);
        lock(Id::FoveationMiddleRadius, Lock::Unavailable);
        lock(Id::FoveationMiddleRate, Lock::Unavailable);
        lock(Id::FoveationOuterRate, Lock::Unavailable);
    }
    if (!per_game_ok) {
        lock(Id::Scope, Lock::NoGame); // AzaharFrame reticle: the toggle shows Global alone
    }
    // AzaharFrame vis: no controller models in passthrough (vis/layer_plan.h); the switch keeps
    // its saved value, greyed.
    if (host.passthrough_ok && m.background == 1) {
        lock(Id::ShowControllers, Lock::InPassthrough);
        lock(Id::ControllersInFront, Lock::InPassthrough); // AzaharFrame ctrlfront
    }
    m.aim_calibrated = host.aim_calibrated; // AzaharFrame kiufix
    m.aim_calibration_ok = host.aim_calibration_ok;
    {
        // AzaharVR: the running game's console, and the DS and GBA rows
        m.core = GetCoreCapabilities();
        m.ds_console_mode = static_cast<int>(v.ds_console_mode.GetValue());
        m.ds_touch_enabled = v.ds_touch_enabled.GetValue();
        m.ds_screen_rotation = static_cast<int>(v.ds_screen_rotation.GetValue());
        m.ds_primary_screen = static_cast<int>(v.ds_primary_screen.GetValue());
        m.gba_solar_level = static_cast<int>(v.gba_solar_level.GetValue());
        m.gba_second_screen = static_cast<int>(v.gba_second_screen.GetValue());
        m.gba_allow_editing = v.gba_allow_editing.GetValue();
        m.gba_rotate_pages = v.gba_rotate_pages.GetValue();
        m.gba_map_refresh = static_cast<int>(v.gba_map_refresh.GetValue());
        m.layer_depth = static_cast<int>(own.layer_depth.GetValue());
        m.ds_3d_depth = static_cast<int>(own.ds_3d_depth.GetValue());
        m.invert_depth = own.invert_depth.GetValue();
        m.depth_edges = static_cast<int>(own.depth_edges.GetValue());
        m.depth_on = static_cast<int>(own.depth_on.GetValue());
        m.depth_by_slot = own.depth_by_slot.GetValue();
        m.stereo_style = static_cast<int>(own.stereo_style.GetValue());
        m.dominant_eye = static_cast<int>(own.dominant_eye.GetValue());
        m.diorama_volume = static_cast<int>(own.diorama_volume.GetValue());
        m.diorama_shadows = static_cast<int>(own.diorama_shadows.GetValue());
        m.diorama_auto_depth = static_cast<int>(own.diorama_auto_depth.GetValue());
        m.hud_depth = own.hud_depth.GetValue();
        m.convergence = own.convergence.GetValue();
        m.stereo_debug_tint = static_cast<int>(own.stereo_debug_tint.GetValue());
        m.synthetic_3d = static_cast<int>(v.vr_synthetic_3d.GetValue());
        m.camera_zoom = static_cast<int>(v.vr_camera_zoom.GetValue());
        m.shader = static_cast<int>(own.shader.GetValue());
        m.shader_strength = static_cast<int>(own.shader_strength.GetValue());
        m.crt_curvature = static_cast<int>(own.crt_curvature.GetValue());
        m.shader_secondary = own.shader_secondary.GetValue();
        m.super_resolution = static_cast<int>(own.super_resolution.GetValue());
        m.super_resolution_sharpness =
            static_cast<int>(own.super_resolution_sharpness.GetValue());
        m.meta_super_resolution = static_cast<int>(v.vr_meta_super_resolution.GetValue());
        m.has_meta_super_resolution = FrameXr::HasExtension("XR_FB_composition_layer_settings");
        m.frame_gen_row = Vis::FrameGenOfferedHere();
        m.frame_gen = static_cast<int>(v.vr_frame_gen.GetValue());
        m.frame_gen_flow = static_cast<int>(v.vr_frame_gen_flow.GetValue());
        m.frame_gen_state = static_cast<int>(Vis::GetFrameGenState());
        m.diorama_shader = own.diorama_shader.GetValue();
        {
            const std::string p = own.custom_shader.GetValue();
            if (!p.empty()) {
                const auto slash = p.find_last_of("/\\");
                m.custom_shader = slash == std::string::npos ? p : p.substr(slash + 1);
            }
        }
        m.color_correction = static_cast<int>(own.color_correction.GetValue());
        m.gb_palette = static_cast<int>(v.gb_palette.GetValue());
        m.gba_map_split = v.gba_map_layer_split.GetValue();
        m.custom_layers = v.gba_custom_layers.GetValue();
        m.layer_offsets = {v.gba_layer_offset_bg0.GetValue(), v.gba_layer_offset_bg1.GetValue(),
                           v.gba_layer_offset_bg2.GetValue(), v.gba_layer_offset_bg3.GetValue(),
                           v.gba_layer_offset_sprites.GetValue()};
        // The layers the game draws and those moved already; none goes while the menu is open
        if (const uint32_t in_use =
                Common::LayerDepth::Get().in_use.load(std::memory_order_relaxed)) {
            layers_shown |= in_use;
            for (std::size_t i = 0; i < m.layer_offsets.size(); ++i) {
                layers_shown |= m.layer_offsets[i] != 0 ? 1u << i : 0u;
            }
        }
        m.layers_shown = layers_shown;
        const DsHeld held = GetDsHeld();
        m.ds_lid_closed = held.lid_closed;
        if (!Menu::TabShown(view.tab, m)) {
            view.tab = Menu::Tab::Main;
        }
        if (!Menu::ControlsSectionShown(view.controls_section, m.core)) {
            view.controls_section = Menu::ControlsSection::Buttons;
            view.scroll[static_cast<std::size_t>(Menu::Tab::Controls)] = 0.0f;
        }
        const auto section =
            Menu::OpeningSection(view.section, m, m.core.kind != model.core.kind);
        if (section != view.section) {
            view.section = section;
            view.scroll[static_cast<std::size_t>(Menu::Tab::Settings)] = 0.0f;
        }
    }
    // AzaharFrame kiuaim: the page's open group only while it can show (last: it reads the rows)
    Menu::AimPageKeep(m, view);
    Menu::RowsPageKeep(m, view);
    browser_return.Update(m.mods.zip, view);
    model = std::move(m);
}

void MenuPanel::ApplyOptimize(const Optimize::Plan& plan, Host& host) { // AzaharVR
    const bool dynamic = GetCoreCapabilities().has_dynamic_resolution;
    if (dynamic) {
        // Before it comes on (its start reads the level) and before the new setting (which starts
        // it from the ceiling, the factor itself where it can be).
        DynamicResolution::SetGameLevel(plan.seed ? plan.factor : 0);
        if (!Settings::values.vr_dynamic_resolution.GetValue()) {
            SetSetting(Id::DynamicResolution, 1, host);
        }
    }
    SetSetting(Id::InternalResolution, std::max(0, plan.setting - 1), host);
    ShowToastText(Optimize::ResultToast(plan, dynamic), ToastTime::Long);
}

void MenuPanel::SetSetting(Id id, int value, Host& host) {
    auto& v = Settings::values;
    const bool per_game = scope == 1 && PerGameSetting(id);
    MenuRequest r;
    r.command = MenuCommand::SetSetting;
    r.per_game = per_game;
    r.value = value;
    // AzaharFrame bfidr: a change besides the row's own (Black Frame Insertion's helpers), sent to
    // the Qt side to be saved at the same scope.
    const auto send = [&host](MenuSetting setting, int val, bool scope_game) {
        MenuRequest h;
        h.command = MenuCommand::SetSetting;
        h.setting = setting;
        h.value = val;
        h.per_game = scope_game;
        if (host.request) {
            host.request(h);
        }
    };
    // AzaharFrame bfidr: what Black Frame Insertion turned on, at a scope (bfi_helpers.h).
    const auto set_marks = [&](const BfiHelpers::State& s, bool scope_game) {
        if (s.dynamic_resolution_by_bfi == v.vr_bfi_set_dynamic_resolution.GetValue() &&
            s.panel_by_bfi == v.vr_bfi_set_panel.GetValue()) {
            return;
        }
        Apply(v.vr_bfi_set_dynamic_resolution, s.dynamic_resolution_by_bfi, scope_game);
        Apply(v.vr_bfi_set_panel, s.panel_by_bfi, scope_game);
        send(MenuSetting::BfiHelperMarks,
             (s.dynamic_resolution_by_bfi ? 1 : 0) | (s.panel_by_bfi ? 2 : 0), scope_game);
    };
    const auto helpers = [&v] {
        return BfiHelpers::State{v.vr_dynamic_resolution.GetValue(),
                                 !v.vr_screens_in_projection.GetValue(),
                                 v.vr_bfi_set_dynamic_resolution.GetValue(),
                                 v.vr_bfi_set_panel.GetValue()};
    };
    const u32 u = static_cast<u32>(std::max(value, 0));
    switch (id) {
    case Id::HideBottomScreen:
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).hide_bottom_screen, value != 0, per_game);
        r.setting = MenuSetting::HideBottomScreen;
        ShowToastText("Hide Secondary Screen: Restart Game to Apply", ToastTime::Long);
        break;
    case Id::GazeDimSecondary:
        Apply(v.vr_gaze_dim_secondary, value != 0, per_game);
        r.setting = MenuSetting::GazeDimSecondary;
        break;
    case Id::GazeDimAmount:
        r.value = std::clamp(value, 0, 100);
        Apply(v.vr_gaze_dim_amount, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::GazeDimAmount;
        break;
    case Id::ScreenShape:
        Apply(v.vr_top_aspect, std::min<u32>(u, 6), per_game); // AzaharFrame fixes7: 6 Automatic
        r.setting = MenuSetting::ScreenShape;
        break;
    case Id::ScreenCurve:
        r.value = static_cast<int>(kCurveSteps[std::min<std::size_t>(u, kCurveSteps.size() - 1)]);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).screen_curve, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::ScreenCurve;
        break;
    case Id::ScreenLayout: // AzaharFrame layout
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).screen_layout, std::min<u32>(u, 2), per_game);
        r.setting = MenuSetting::ScreenLayout;
        break;
    case Id::ScreenGap:
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).screen_gap, std::min<u32>(u, 20), per_game);
        r.setting = MenuSetting::ScreenGap;
        break;
    case Id::PrimaryScreenSize:
        if (host.set_primary_size) {
            host.set_primary_size(std::clamp(value, 50, 1000));
        }
        return;
    case Id::SecondaryScreenSize:
        r.value = std::clamp(value, 25, 1000);
        if (host.second_free && host.set_secondary_size) {
            host.set_secondary_size(r.value);
            return;
        }
        Apply(v.vr_secondary_screen_scale, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::SecondaryScreenSize;
        break;
    case Id::FreeScreenPosition:
        Apply(v.vr_free_screen_position, value != 0, per_game);
        r.setting = MenuSetting::FreeScreenPosition;
        break;
    case Id::LockToHead:
        Apply(v.vr_lock_to_head, value != 0, per_game);
        r.setting = MenuSetting::LockToHead;
        break;
    case Id::LockToHeadSmoothing:
        r.value = std::clamp(value, 0, 100);
        Apply(v.vr_lock_to_head_smoothing, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::LockToHeadSmoothing;
        break;
    case Id::MoveScreens: // AzaharFrame menu, global
        Apply(v.vr_move_screens, std::min<u32>(u, 2), false);
        r.setting = MenuSetting::MoveScreens;
        ShowToastText(Menu::LabelFor(id) + ": " + Menu::OptionsFor(id)[std::min<u32>(u, 2)]);
        break;
    case Id::TouchpadTouch: // AzaharFrame menu; menuux: 0 Tap (1), 1 Click (2); reticle: per game
        r.value = u >= 1 ? 2 : 1;
        Apply(v.vr_touchpad_touch, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::TouchpadTouch;
        break;
    case Id::TouchpadSide: // AzaharVR input
        Apply(v.vr_touchpad_side, std::min<u32>(u, 2), per_game);
        r.setting = MenuSetting::TouchpadSide;
        LOG_INFO(Frontend, "xr: in-game menu: Touchpad Side = {}",
                 Menu::OptionsFor(id)[std::min<u32>(u, 2)]);
        break;
    case Id::TouchpadTouchLeft: // 0 Tap (1), 1 Click (2)
        r.value = u >= 1 ? 2 : 1;
        Apply(v.vr_touchpad_touch_left, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::TouchpadTouchLeft;
        break;
    case Id::PointerDot:
        Apply(v.vr_pointer_dot, std::min<u32>(u, 2), per_game);
        r.setting = MenuSetting::PointerDot;
        LOG_INFO(Frontend, "xr: in-game menu: Pointer Dot = {}",
                 Menu::OptionsFor(id)[std::min<u32>(u, 2)]);
        break;
    // AzaharFrame menuux: the renderer's settings. A new Internal Resolution or Texture Filter
    // takes effect at the next frame (the rasterizer cache starts again: a short hitch).
    case Id::InternalResolution:
        r.value = std::clamp(value + 1, 1, Menu::kMaxResolution);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).resolution_factor, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::InternalResolution;
        DynamicResolution::Reset(); // from the new value, no step off
        break;
    case Id::DynamicResolution:
        // AzaharFrame bfidr: at the scope it has (Black Frame Insertion may have turned it on
        // for this game), and the player's own choice from now on.
        r.per_game = !v.vr_dynamic_resolution.UsingGlobal();
        Apply(v.vr_dynamic_resolution, value != 0, r.per_game);
        set_marks(BfiHelpers::OnPlayer(helpers(), true, false), r.per_game);
        r.setting = MenuSetting::DynamicResolution;
        // AzaharFrame ui2: off is the full factor at once; on again carries on where it was.
        DynamicResolution::SetEnabled(value != 0);
        break;
    case Id::TextureFilter:
        {
            const auto filters = Menu::TextureFiltersFor(model.core);
            r.value = filters[std::min<std::size_t>(u, filters.size() - 1)];
        }
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).texture_filter,
              static_cast<Settings::TextureFilter>(r.value), per_game);
        r.setting = MenuSetting::TextureFilter;
        break;
    case Id::AsyncShaders:
        Apply(v.async_shader_compilation, value != 0, per_game);
        r.setting = MenuSetting::AsyncShaders;
        ShowToastText("Async Shader Compilation: Restart Game to Apply", ToastTime::Long);
        break;
    case Id::AccurateImageCopies: // AzaharFrame accxfer, xfergpu: from the next image copy
        r.value = static_cast<int>(std::min<u32>(u, 2));
        Apply(v.image_copy_accuracy, static_cast<Settings::ImageCopyAccuracy>(r.value), per_game);
        r.setting = MenuSetting::AccurateImageCopies;
        break;
    case Id::EvenFramePacing: // AzaharVR timing: from the next picture
        Apply(v.pace_render_ahead, value != 0, per_game);
        r.setting = MenuSetting::EvenFramePacing;
        break;
    case Id::New3dsClock: // AzaharVR timing: from the next VBlank
        Apply(v.new_3ds_clock, value != 0, per_game);
        r.setting = MenuSetting::New3dsClock;
        break;
    case Id::FastForwardAudio: // AzaharFrame ffaudio: from the next sound block
        r.value = static_cast<int>(std::min<u32>(u, 3)); // the row's index
        Apply(v.fast_forward_audio, Settings::FastForwardAudioFromIndex(u), per_game);
        r.setting = MenuSetting::FastForwardAudio;
        break;
    case Id::FastForwardSpeed:
        r.value =
            Menu::kFastForwardSpeeds[std::min<std::size_t>(u, Menu::kFastForwardSpeeds.size() - 1)];
        Apply(v.turbo_limit, static_cast<double>(r.value), false);
        r.setting = MenuSetting::FastForwardSpeed;
        break;
    // AzaharFrame autosave: per game in Per-Game (the game's file gets them), else global
    case Id::Autosave:
        Apply(v.autosave_enabled, value != 0, per_game);
        r.setting = MenuSetting::Autosave;
        break;
    case Id::AutosaveEvery:
        r.value = Menu::kAutosaveEvery[std::min<std::size_t>(u, Menu::kAutosaveEvery.size() - 1)];
        Apply(v.autosave_every, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::AutosaveEvery;
        break;
    case Id::AutosaveKeep:
        r.value = std::clamp(value, 1, 10);
        Apply(v.autosave_keep, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::AutosaveKeep;
        break;
    case Id::ReticleAtEdge: // AzaharFrame mouse; reticle: per game
        Apply(v.vr_reticle_at_edge, std::min<u32>(u, 1), per_game);
        r.setting = MenuSetting::ReticleAtEdge;
        LOG_INFO(Frontend, "xr: in-game menu: At Edge = {}",
                 Menu::OptionsFor(id)[std::min<u32>(u, 1)]);
        break;
    case Id::BottomScreenReticle: // AzaharFrame mouse; reticle: per game
        // 3 Headset, 4 Eye Gaze
        Apply(v.vr_bottom_screen_reticle, std::min<u32>(u, 4), per_game);
        r.setting = MenuSetting::BottomScreenReticle;
        LOG_INFO(Frontend, "xr: in-game menu: Bottom Screen Reticle = {}",
                 Menu::BottomScreenReticleOptions(true)[std::min<u32>(u, 4)]);
        break;
    case Id::ReticleSpeed: { // AzaharFrame reticle: tenths of 1x from the slider
        r.value = std::clamp(value, 5, 40);
        Apply(v.vr_reticle_speed, static_cast<float>(r.value) / 10.0f, per_game);
        r.setting = MenuSetting::ReticleSpeed;
        LOG_INFO(Frontend, "xr: in-game menu: Reticle Speed = {:.1f}x",
                 static_cast<float>(r.value) / 10.0f);
        break;
    }
    case Id::ReticleCenter: // AzaharFrame fixes7: per game
        Apply(v.vr_reticle_center_until_pressed, value != 0, per_game);
        r.setting = MenuSetting::ReticleCenter;
        LOG_INFO(Frontend, "xr: in-game menu: Aim Only While Pressed = {}", value != 0);
        break;
    case Id::ReticleStick:
        Apply(v.vr_reticle_stick_moves, value != 0, per_game);
        r.setting = MenuSetting::ReticleStick;
        LOG_INFO(Frontend, "xr: in-game menu: Right Stick Moves Touch = {}", value != 0);
        break;
    case Id::ReticleEdgeCStick: // AzaharFrame kiu
        Apply(v.vr_reticle_edge_cstick, value != 0, per_game);
        r.setting = MenuSetting::ReticleEdgeCStick;
        LOG_INFO(Frontend, "xr: in-game menu: C-Stick at Edge = {}", value != 0);
        break;
    case Id::CustomTextures: // AzaharFrame texui: the game's own value when it has one
        r.per_game = !v.custom_textures.UsingGlobal();
        Apply(v.custom_textures, value != 0, r.per_game);
        r.setting = MenuSetting::CustomTextures;
        break;
    case Id::TexturePreload:
        r.per_game = !v.preload_textures.UsingGlobal();
        Apply(v.preload_textures, value != 0, r.per_game);
        r.setting = MenuSetting::PreloadTextures;
        break;
    case Id::CursorSpeed: { // AzaharFrame padsui: the mouse's, kept with its mapping, live
        Input::GamepadMapping cm = Input::Devices::GetMapping(Input::kMouseDeviceId);
        cm.speed = static_cast<uint8_t>(std::clamp(value, 0, Input::kNumCursorSpeeds - 1));
        Input::Devices::SetMapping(Input::kMouseDeviceId, cm);
        LOG_INFO(Frontend, "xr: in-game menu: Cursor Speed = {}", cm.speed);
        return;
    }
    case Id::ImmersiveOffsetReset:
        Apply(v.vr_immersive_offset_x, 0.0f, false);
        Apply(v.vr_immersive_offset_y, 0.0f, false);
        r.setting = MenuSetting::ImmersiveOffsetReset;
        break;
    case Id::ShowStats:
        Apply(v.vr_show_stats, value != 0, false);
        r.setting = MenuSetting::ShowStats;
        break;
    case Id::StatsPosition: // AzaharFrame statspos, global
        Apply(v.vr_stats_position, std::min<u32>(u, 1), false);
        r.setting = MenuSetting::StatsPosition;
        break;
    case Id::Background: // AzaharVR passthrough: an index of BackgroundOptions
        r.value = Menu::BackgroundValue(model.passthrough_ok, value);
        Apply(v.vr_background, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::Background;
        break;
    case Id::KeyColor: // AzaharVR passthrough
        r.value = static_cast<int>(std::min<u32>(u, 2));
        Apply(v.vr_chroma_key_color, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KeyColor;
        break;
    case Id::FaceButtons:
        Apply(v.vr_face_buttons, u, false);
        r.setting = MenuSetting::FaceButtons;
        break;
    case Id::ShareButtons: // AzaharVR: Edit Controls, global
        Apply(v.vr_share_buttons, std::min<u32>(u, 1), false);
        remap.SetShare(v.vr_share_buttons.GetValue() != 0);
        r.setting = MenuSetting::ShareButtons;
        break;
    case Id::PcFaceButtons: // AzaharVR: per game
        Apply(v.vr_pc_face_buttons, std::min<u32>(u, 2), per_game);
        r.setting = MenuSetting::PcFaceButtons;
        break;
    case Id::ControllerType: // AzaharVR pchelp: global; the XR thread logs the scheme it picks
        Apply(v.vr_controller_type, std::min<u32>(u, 4), false);
        r.setting = MenuSetting::ControllerType;
        break;
    case Id::MotionControls: // AzaharFrame kiu: per game in Per-Game
        Apply(v.vr_motion_controls, std::min<u32>(u, 3), per_game);
        r.setting = MenuSetting::MotionControls;
        break;
    case Id::GyroAim: // AzaharFrame kiugyro: Aiming; per game in Per-Game
        // The shown index to the stored value (Direct Aim 2, Gyro Aim 1).
        r.value = Menu::AimingValueAt(static_cast<int>(std::min<u32>(u, 2)));
        Apply(v.vr_gyro_aim, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::GyroAim;
        LOG_INFO(Frontend, "xr: in-game menu: Aiming = {}",
                 Menu::OptionsFor(id)[std::min<u32>(u, 2)]);
        break;
    case Id::GyroSensitivity: // tenths of 1x from the slider
        r.value = std::clamp(value, 2, 40);
        Apply(v.vr_gyro_sensitivity, static_cast<float>(r.value) / 10.0f, per_game);
        r.setting = MenuSetting::GyroSensitivity;
        break;
    case Id::TurnZone: // percent
        r.value = std::clamp(value, 0, static_cast<int>(Input::kTurnZoneMaxPercent));
        Apply(v.vr_light_gun_turn_zone, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::TurnZone;
        break;
    case Id::TurnSpeed: // tenths of 1x (AzaharFrame fixa: Horizontal Turn Speed)
        r.value = std::clamp(value, 2, 40);
        Apply(v.vr_light_gun_turn_speed, static_cast<float>(r.value) / 10.0f, per_game);
        r.setting = MenuSetting::TurnSpeed;
        break;
    case Id::TurnSpeedVertical: // AzaharFrame fixa: tenths of 1x
        r.value = std::clamp(value, 2, 40);
        Apply(v.vr_light_gun_turn_speed_vertical, static_cast<float>(r.value) / 10.0f, per_game);
        r.setting = MenuSetting::TurnSpeedVertical;
        break;
    case Id::Recoil: // per game in Per-Game
        Apply(v.vr_light_gun_recoil, value != 0, per_game);
        r.setting = MenuSetting::Recoil;
        break;
    case Id::WeaponInHand: // AzaharFrame kiuguns: per game in Per-Game
        Apply(v.vr_light_gun_weapon, value != 0, per_game);
        r.setting = MenuSetting::WeaponInHand;
        break;
    case Id::LaserSight: // AzaharFrame kiuguns: per game in Per-Game
        Apply(v.vr_light_gun_laser, value != 0, per_game);
        r.setting = MenuSetting::LaserSight;
        break;
    case Id::MuzzleFlash: // AzaharFrame kiuflash: per game in Per-Game
        Apply(v.vr_light_gun_flash, value != 0, per_game);
        r.setting = MenuSetting::MuzzleFlash;
        break;
    case Id::Projectiles: // AzaharFrame kiuflash: per game in Per-Game
        Apply(v.vr_light_gun_projectile, value != 0, per_game);
        r.setting = MenuSetting::Projectiles;
        break;
    case Id::ProjectileSize: // AzaharFrame kiuflash: percent, per game in Per-Game
        r.value = std::clamp(value, 50, 200);
        Apply(v.vr_light_gun_projectile_size, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::ProjectileSize;
        break;
    case Id::ProjectileSpeed:
        r.value = std::clamp(value, 50, 200);
        Apply(v.vr_light_gun_projectile_speed, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::ProjectileSpeed;
        break;
    case Id::RecoilCharged: // AzaharFrame kiufix: percent, per game in Per-Game
        r.value = std::clamp(value, 0, 100);
        Apply(v.vr_light_gun_recoil_charged, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::RecoilCharged;
        break;
    case Id::RecoilRapid:
        r.value = std::clamp(value, 0, 100);
        Apply(v.vr_light_gun_recoil_rapid, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::RecoilRapid;
        break;
    case Id::WeaponSize:
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_light_gun_weapon_size, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::WeaponSize;
        break;
    case Id::TurnZoneFrom: // AzaharFrame kiuaim3
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_light_gun_turn_zone_from, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::TurnZoneFrom;
        break;
    case Id::KeepOnScreen:
        Apply(v.vr_light_gun_lock, value != 0, per_game);
        r.setting = MenuSetting::KeepOnScreen;
        break;
    case Id::GripFreesAim:
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_light_gun_grip, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::GripFreesAim;
        break;
    case Id::WeaponScale:
        r.value = std::clamp(value, 50, 150);
        Apply(v.vr_light_gun_weapon_scale, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::WeaponScale;
        break;
    case Id::WeaponOpacity: // AzaharFrame kiuopacity: percent, per game in Per-Game
        r.value = std::clamp(value, 20, 100);
        Apply(v.vr_light_gun_weapon_opacity, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::WeaponOpacity;
        break;
    case Id::ProjectileOpacity:
        r.value = std::clamp(value, 20, 100);
        Apply(v.vr_light_gun_projectile_opacity, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::ProjectileOpacity;
        break;
    case Id::MuzzleFlashSize: // AzaharFrame kiuweap2: percent, per game in Per-Game
        r.value = std::clamp(value, 50, 300);
        Apply(v.vr_light_gun_muzzle_flash_size, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::MuzzleFlashSize;
        break;
    case Id::TriggerLayout: // AzaharFrame kiufire: the shown index (Fire and Power, Original)
        r.value = Menu::TriggerLayoutValueAt(std::clamp(value, 0, 1));
        Apply(v.vr_kiu_trigger_layout, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::TriggerLayout;
        break;
    case Id::KiuBottomScreen: // AzaharFrame kiu131: live; the two settings it replaced cleared
        r.value = std::clamp(value, 0, 2);
        Apply(v.vr_kiu_bottom_screen, static_cast<u32>(r.value), per_game);
        // At both scopes (the game's own value and the global one), so neither decides again.
        Kiu::FirstPerson::ClearOldBottomKeys();
        r.setting = MenuSetting::KiuBottomScreen; // the Qt side clears and saves them too
        break;
    case Id::WristScreenSize: // AzaharVR
        r.value = std::clamp(value, 50, 200);
        Apply(v.vr_wrist_screen_size, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::WristScreenSize;
        break;
    case Id::WristScreenOpacity: // AzaharVR
        r.value = std::clamp(value, 20, 100);
        Apply(v.vr_wrist_screen_opacity, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::WristScreenOpacity;
        break;
    case Id::WristScreenAngle: // AzaharVR
        r.value = std::clamp(value, 0, 360);
        Apply(v.vr_wrist_screen_angle, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::WristScreenAngle;
        break;
    case Id::WristScreenAlong: // AzaharVR: Arm Position
        r.value = std::clamp(value, Vis::kArmPositionMin, Vis::kArmPositionMax);
        Apply(v.vr_wrist_screen_arm, r.value, per_game);
        r.setting = MenuSetting::WristScreenAlong;
        break;
    case Id::KiuBottomSize:
        r.value = std::clamp(value, 50, 200);
        Apply(v.vr_kiu_bottom_size, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuBottomSize;
        break;
    case Id::KiuBottomOpacity:
        r.value = std::clamp(value, 20, 100);
        Apply(v.vr_kiu_bottom_opacity, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuBottomOpacity;
        break;
    case Id::KiuBottomReset: { // the default place, saved where the grip saves it: the game's
        const bool game = GameTitleId() != 0;
        const auto tenths = [](const auto& s) { // what the Qt side takes
            return static_cast<int>(std::lround(s.GetDefault() * 10.0f));
        };
        Apply(v.vr_kiu_bottom_x, v.vr_kiu_bottom_x.GetDefault(), game); // AzaharVR: the default place
        Apply(v.vr_kiu_bottom_y, v.vr_kiu_bottom_y.GetDefault(), game);
        send(MenuSetting::KiuBottomX, tenths(v.vr_kiu_bottom_x), game);
        r.per_game = game;
        r.value = tenths(v.vr_kiu_bottom_y);
        r.setting = MenuSetting::KiuBottomY;
        break;
    }
    case Id::KiuWristAngle: // AzaharFrame kiu140
        r.value = std::clamp(value, 0, 360);
        Apply(v.vr_kiu_wrist_angle, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuWristAngle;
        break;
    case Id::KiuWristAlong: // AzaharFrame kiu140
        r.value = std::clamp(value, -12, 25);
        Apply(v.vr_kiu_wrist_along, r.value, per_game);
        r.setting = MenuSetting::KiuWristAlong;
        break;
    case Id::KiuCutscenes: // AzaharFrame kiu140
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_kiu_cutscenes, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuCutscenes;
        break;
    case Id::KiuHud: // AzaharFrame kiu140
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_kiu_hud, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuHud;
        break;
    case Id::KiuHudSize: // AzaharFrame kiu140
        r.value = std::clamp(value, 40, 200);
        Apply(v.vr_kiu_hud_size, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuHudSize;
        break;
    case Id::KiuHudOpacity: // AzaharFrame kiuhs3a
        r.value = std::clamp(value, 20, 100);
        Apply(v.vr_kiu_hud_opacity, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuHudOpacity;
        break;
    case Id::KiuArm: // AzaharFrame kiu140
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_kiu_arm, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuArm;
        break;
    case Id::KiuHudLinked: // AzaharFrame kiu140
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_kiu_hud_linked, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuHudLinked;
        break;
    case Id::KiuHudAcross: // AzaharFrame kiu140
        r.value = std::clamp(value, -40, 40);
        Apply(v.vr_kiu_hud_across, r.value, per_game);
        r.setting = MenuSetting::KiuHudAcross;
        break;
    case Id::KiuHudHeight: // AzaharFrame kiu140
        r.value = std::clamp(value, -40, 40);
        Apply(v.vr_kiu_hud_height, r.value, per_game);
        r.setting = MenuSetting::KiuHudHeight;
        break;
    case Id::KiuBarAcross: // AzaharFrame kiu140
        r.value = std::clamp(value, -40, 40);
        Apply(v.vr_kiu_bar_across, r.value, per_game);
        r.setting = MenuSetting::KiuBarAcross;
        break;
    case Id::KiuBarHeight: // AzaharFrame kiu140
        r.value = std::clamp(value, -40, 40);
        Apply(v.vr_kiu_bar_height, r.value, per_game);
        r.setting = MenuSetting::KiuBarHeight;
        break;
    case Id::KiuScoreAcross: // AzaharFrame kiu140
        r.value = std::clamp(value, -40, 40);
        Apply(v.vr_kiu_score_across, r.value, per_game);
        r.setting = MenuSetting::KiuScoreAcross;
        break;
    case Id::KiuScoreHeight: // AzaharFrame kiu140
        r.value = std::clamp(value, -40, 40);
        Apply(v.vr_kiu_score_height, r.value, per_game);
        r.setting = MenuSetting::KiuScoreHeight;
        break;
    case Id::KiuSubtitleHeight: // AzaharFrame kiu140
        r.value = std::clamp(value, -40, 40);
        Apply(v.vr_kiu_subtitle_height, r.value, per_game);
        r.setting = MenuSetting::KiuSubtitleHeight;
        break;
    case Id::KiuSubtitleSize: // AzaharFrame kiu140
        r.value = std::clamp(value, 50, 250);
        Apply(v.vr_kiu_subtitle_size, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuSubtitleSize;
        break;
    case Id::KiuPowerMenu: // AzaharFrame kiuaim
        r.value = std::clamp(value, 0, 4);
        Apply(v.vr_kiu_power_menu, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuPowerMenu;
        break;
    case Id::KiuPowerMenuAcross:
        r.value = std::clamp(value, -40, 40);
        Apply(v.vr_kiu_power_menu_across, r.value, per_game);
        r.setting = MenuSetting::KiuPowerMenuAcross;
        break;
    case Id::KiuPowerMenuHeight:
        r.value = std::clamp(value, -40, 40);
        Apply(v.vr_kiu_power_menu_height, r.value, per_game);
        r.setting = MenuSetting::KiuPowerMenuHeight;
        break;
    case Id::KiuPowerMenuOpacity:
        r.value = std::clamp(value, 20, 100);
        Apply(v.vr_kiu_power_menu_opacity, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuPowerMenuOpacity;
        break;
    case Id::KiuStickClick: // AzaharFrame kiucam
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_kiu_stick_click, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuStickClick;
        break;
    case Id::KiuDodge:
        r.value = std::clamp(value, 0, 2);
        Apply(v.vr_kiu_dodge, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuDodge;
        break;
    case Id::Kiu60Fps: // AzaharFrame kiu60
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_kiu_60fps, r.value != 0, per_game);
        r.setting = MenuSetting::Kiu60Fps;
        Kiu::Hooks::NoteSixtyFps(); // AzaharFrame kiuhs3a: the toast now, over the menu
        break;
    case Id::Pd3dsCamera:
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_pd3ds_camera, r.value != 0, per_game);
        r.setting = MenuSetting::Pd3dsCamera;
        break;
    case Id::Pd3dsZoom:
        r.value = std::clamp(value, 0, 2);
        Apply(v.vr_pd3ds_zoom, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::Pd3dsZoom;
        break;
    case Id::PokeHudUpscaling:
        r.value = std::clamp(value, 0, 3);
        Apply(v.vr_pokedaisy_hud_upscaling, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::PokeHudUpscaling;
        break;
    case Id::Pd3dsCompanion:
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_pd3ds_companion, r.value != 0, per_game);
        r.setting = MenuSetting::Pd3dsCompanion;
        break;
    case Id::Pd3dsCompanionLocation:
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_pd3ds_companion_location, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::Pd3dsCompanionLocation;
        break;
    case Id::PdCompanionFlat:
        r.value = std::clamp(value, 0, 1);
        Apply(v.pd_companion_flat, r.value != 0, per_game);
        r.setting = MenuSetting::PdCompanionFlat;
        break;
    case Id::KiuHideOffHand: // AzaharFrame kiuhands
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_kiu_hide_off_hand, r.value != 0, per_game);
        r.setting = MenuSetting::KiuHideOffHand;
        break;
    case Id::KiuTalkPortraits: // AzaharFrame kiuaim
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_kiu_talk_portraits, r.value != 0, per_game);
        r.setting = MenuSetting::KiuTalkPortraits;
        break;
    case Id::KiuBottomHudHearts: // AzaharFrame kiuhud2
        Apply(v.vr_kiu_bottom_hud_hearts, value != 0, per_game);
        r.setting = MenuSetting::KiuBottomHudHearts;
        break;
    case Id::KiuBottomHudItems:
        Apply(v.vr_kiu_bottom_hud_items, value != 0, per_game);
        r.setting = MenuSetting::KiuBottomHudItems;
        break;
    case Id::KiuBottomHudPopup:
        Apply(v.vr_kiu_bottom_hud_popup, value != 0, per_game);
        r.setting = MenuSetting::KiuBottomHudPopup;
        break;
    case Id::KiuTalkPortraitsOpacity:
        r.value = std::clamp(value, 20, 100);
        Apply(v.vr_kiu_talk_portraits_opacity, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuTalkPortraitsOpacity;
        break;
    case Id::KiuPortraitsBoth:
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_kiu_portraits_both, r.value != 0, per_game);
        r.setting = MenuSetting::KiuPortraitsBoth;
        break;
    case Id::KiuPortraitsLinked:
        r.value = std::clamp(value, 0, 1);
        Apply(v.vr_kiu_portraits_linked, r.value != 0, per_game);
        r.setting = MenuSetting::KiuPortraitsLinked;
        break;
    case Id::KiuPortraitsAcross:
        r.value = std::clamp(value, -40, 40);
        Apply(v.vr_kiu_portraits_across, r.value, per_game);
        r.setting = MenuSetting::KiuPortraitsAcross;
        break;
    case Id::KiuPortraitsHeight:
        r.value = std::clamp(value, -40, 40);
        Apply(v.vr_kiu_portraits_height, r.value, per_game);
        r.setting = MenuSetting::KiuPortraitsHeight;
        break;
    case Id::KiuReticleSize:
        r.value = std::clamp(value, 30, 150);
        Apply(v.vr_kiu_reticle_size, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuReticleSize;
        break;
    case Id::KiuMarkerSize: // AzaharVR
        r.value = std::clamp(value, 15, 100);
        Apply(v.vr_kiu_marker_size, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuMarkerSize;
        break;
    case Id::WristSide: // global, every wrist display
        Apply(v.vr_wrist_side, std::min<u32>(u, 1), false);
        r.setting = MenuSetting::WristSide;
        break;
    case Id::KiuOverShoulder: // read at each VBlank; AzaharFrame kiu133: Camera, both keys
        r.value = std::clamp(value, 0, 2);
        Apply(v.vr_kiu_over_shoulder, Kiu::FirstPerson::ViewOverShoulder(r.value), per_game);
        Apply(v.vr_kiu_game_camera, Kiu::FirstPerson::ViewGameCamera(r.value), per_game);
        r.setting = MenuSetting::KiuOverShoulder;
        break;
    case Id::KiuPitOpacity: // AzaharFrame kiu133
        r.value = std::clamp(value, 20, 100);
        Apply(v.vr_kiu_pit_opacity, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuPitOpacity;
        break;
    case Id::KiuSnapTurn: // the shown index; sent and stored in degrees
        r.value = Menu::SnapTurnDegreesAt(value);
        Apply(v.vr_kiu_snap_turn, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::KiuSnapTurn;
        break;
    case Id::ShowControllers:
        Apply(v.vr_show_controllers, value != 0, per_game);
        r.setting = MenuSetting::ShowControllers;
        break;
    case Id::ControllersInFront: // AzaharFrame ctrlfront
        Apply(v.vr_controllers_in_front, std::min<u32>(u, 3), per_game);
        r.setting = MenuSetting::ControllersInFront;
        break;
    case Id::WindowScale:
        r.value = static_cast<int>(kScaleSteps[std::min<std::size_t>(u, kScaleSteps.size() - 1)]);
        Apply(v.vr_window_scale, static_cast<u32>(r.value), false);
        r.setting = MenuSetting::WindowScale;
        break;
    case Id::ImmersiveMode: { // AzaharFrame kiumode: the shown index; Angel's Aim in every game
        const u32 stored = Immersive::Names::ModeValueAt(value, v.vr_immersive_mode.GetValue());
        r.value = static_cast<int>(stored);
        Apply(v.vr_immersive_mode, stored, per_game);
        r.setting = MenuSetting::ImmersiveMode;
        break;
    }
    case Id::MarginX: // AzaharFrame fovaxis: Render Margin per axis (render_margin.h)
    case Id::MarginY: {
        const auto axis = id == Id::MarginX ? Immersive::Margin::Axis::Horizontal
                                            : Immersive::Margin::Axis::Vertical;
        r.value = static_cast<int>(std::min<u32>(u, 4));
        Immersive::Margin::Set(axis, static_cast<u32>(r.value), per_game);
        r.setting = id == Id::MarginX ? MenuSetting::MarginX : MenuSetting::MarginY;
        break;
    }
    case Id::GameFov:
        Apply(v.vr_immersive_game_fov, static_cast<s32>(value), per_game);
        r.setting = MenuSetting::GameFov;
        break;
    case Id::CameraPullback:
        r.value = std::clamp(value, -100, 300);
        Apply(v.vr_immersive_pullback, static_cast<s32>(r.value), per_game);
        r.setting = MenuSetting::CameraPullback;
        break;
    case Id::MatchCamera: // AzaharFrame depth, fovonce: live; Off, Set Once, Always
        r.value = static_cast<int>(std::min<u32>(u, 2));
        Apply(v.vr_immersive_match_camera_mode, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::MatchCamera;
        // Set Once chosen, also again: the game on view measures its camera anew.
        if (r.value == static_cast<int>(Settings::MatchGameCamera::SetOnce)) {
            v.vr_immersive_fov_measured.SetGlobal(true);
            Immersive::MeasureCameraAgain();
        }
        break;
    case Id::ScaleX: // AzaharFrame kiu: signed percent from the slider, live
        r.value = FrameXr::Immersive::Layout::ScalePercent(value);
        Apply(v.vr_immersive_scale_x, static_cast<s32>(r.value), per_game);
        r.setting = MenuSetting::ScaleX;
        break;
    case Id::ScaleY:
        r.value = FrameXr::Immersive::Layout::ScalePercent(value);
        Apply(v.vr_immersive_scale_y, static_cast<s32>(r.value), per_game);
        r.setting = MenuSetting::ScaleY;
        break;
    case Id::HudSpacingX: // AzaharFrame hudmove: percent from the slider, live
    case Id::HudSpacingY:
        r.value = VideoCore::HudSpacing::ClampSpacing(value);
        Apply(id == Id::HudSpacingX ? v.vr_immersive_hud_spacing_x : v.vr_immersive_hud_spacing_y,
              static_cast<s32>(r.value), per_game);
        r.setting = id == Id::HudSpacingX ? MenuSetting::HudSpacingX : MenuSetting::HudSpacingY;
        break;
    case Id::ScaleMode: // AzaharFrame fovscale: live; Stretch, Field of View
        r.value = u == 0 ? 0 : 1;
        Apply(v.vr_immersive_scale_mode, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::ScaleMode;
        break;
    case Id::WorldScale: { // AzaharFrame natural: `value` the slider's stop; eased in
        const auto& stops = Immersive::Layout::kWorldScaleStops;
        const float percent = stops[std::min<std::size_t>(u, stops.size() - 1)];
        Apply(v.vr_immersive_world_scale, percent, per_game);
        r.value = static_cast<int>(std::lround(percent * 100.0f));
        r.setting = MenuSetting::WorldScale;
        ShowToastText(Immersive::Layout::WorldScaleToast(percent));
        break;
    }
    case Id::FollowScreen: // AzaharFrame natural
        Apply(v.vr_immersive_follow_screen, value != 0, per_game);
        r.setting = MenuSetting::FollowScreen;
        break;
    case Id::SeeThroughSky: // AzaharVR passthrough
        Apply(v.vr_see_through_sky, value != 0, per_game);
        r.setting = MenuSetting::SeeThroughSky;
        break;
    case Id::MotionClarity: { // AzaharFrame flash, projdef; fixa: the Full modes (path follows it)
        const bool was = v.vr_motion_clarity_immersive.GetValue();
        const bool on = value != 0;
        Apply(v.vr_motion_clarity_immersive, on, per_game);
        r.setting = MenuSetting::MotionClarityImmersive;
        // AzaharFrame bfidr: its helpers on with it (and put back with it), at its scope, sent
        // after the row's own change; the toast says so, else the warning once each time it is
        // turned on.
        const BfiHelpers::State before = helpers();
        const BfiHelpers::Change c = BfiHelpers::OnBfi(was, on, before);
        const bool dr = c.state.dynamic_resolution != before.dynamic_resolution;
        const bool panel = c.state.panel != before.panel;
        if (host.request) {
            host.request(r);
        }
        if (dr) {
            Apply(v.vr_dynamic_resolution, c.state.dynamic_resolution, per_game);
            DynamicResolution::SetEnabled(c.state.dynamic_resolution);
            send(MenuSetting::DynamicResolution, c.state.dynamic_resolution ? 1 : 0, per_game);
        }
        if (panel) {
            Apply(v.vr_screens_in_projection, !c.state.panel, per_game);
            send(MenuSetting::ScreensInProjection, c.state.panel ? 0 : 1, per_game);
        }
        set_marks(c.state, per_game);
        if ((dr || panel) && on) {
            ShowToastText(Immersive::Names::BfiHelpersToast(dr, panel, on), ToastTime::Long);
        } else if (on && !was) {
            ShowToastText(Immersive::Names::kMotionClarityImmersiveToast, ToastTime::Long);
        }
        LOG_INFO(Frontend, "xr: in-game menu: {} = {}{}{}{}", Menu::LabelFor(id), value,
                 per_game ? " (this game)" : "", dr ? ", Dynamic Resolution with it" : "",
                 panel ? ", Primary Screen as Panel with it" : "");
        return; // sent above
    }
    case Id::UseAllCpuCores: // AzaharVR cpuwide: global; applied by the host (citra_qt)
        Apply(v.vr_use_all_cpu_cores, value != 0, false);
        r.setting = MenuSetting::UseAllCpuCores;
        break;
    case Id::MenuPausesGame: // AzaharVR: global; the game pauses or plays from the next opening
        Apply(v.vr_menu_pauses_game, value != 0, false);
        r.setting = MenuSetting::MenuPausesGame;
        break;
    case Id::MenuSounds:
        Apply(v.vr_menu_sounds, value != 0, false);
        if (value != 0) {
            UiSound::Play(UiSound::Cue::ToggleOn);
        }
        r.setting = MenuSetting::MenuSounds;
        break;
    case Id::MotionClarityNormal: // AzaharFrame fixa: the Off and Wide modes', live
        if (value != 0 && !v.vr_motion_clarity_normal.GetValue()) {
            ShowToastText(Immersive::Names::kMotionClarityImmersiveToast, ToastTime::Long);
        }
        Apply(v.vr_motion_clarity_normal, value != 0, per_game);
        r.setting = MenuSetting::MotionClarityNormal;
        break;
    case Id::MatchBottom: // AzaharFrame fixa: Match Bottom Screen Brightness, live
    case Id::MatchBottomNormal:
        Apply(v.vr_motion_clarity_match_bottom, value != 0, per_game);
        r.setting = MenuSetting::MatchBottom;
        break;
    case Id::ScreenAsPanel: { // AzaharFrame projdef: live (the path follows it); `value` 1 = panel
        const bool in_projection = value == 0;
        // rel120: the toast only where the change shows: a Full mode, without the Full modes'
        // Motion Clarity (which takes the panel whatever this says; vis/proj_path.h).
        const bool shows = v.vr_immersive_mode.GetValue() >= 2 &&
                           !v.vr_motion_clarity_immersive.GetValue();
        if (shows && in_projection != v.vr_screens_in_projection.GetValue()) {
            ShowToastText(in_projection ? Immersive::Names::kScreenAsPanelOffToast
                                        : Immersive::Names::kScreenAsPanelOnToast,
                          ToastTime::Long);
        }
        Apply(v.vr_screens_in_projection, in_projection, per_game);
        set_marks(BfiHelpers::OnPlayer(helpers(), false, true), per_game); // AzaharFrame bfidr
        r.setting = MenuSetting::ScreensInProjection;
        r.value = in_projection ? 1 : 0;
        break;
    }
    case Id::RefreshRate: // AzaharVR: an index of RefreshRateOptions (live: the frame loop)
        r.value = RefreshRate::HzOf(model.refresh_rates, value);
        Apply(v.vr_refresh_rate, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::RefreshRate;
        break;
    case Id::FoveatedRendering: { // AzaharVR foveation: 0 Off, 1 Low, 2 Medium, 3 High (live)
        r.value = static_cast<int>(std::min<u32>(u, 3));
        Apply(v.vr_foveated_rendering, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::FoveatedRendering;
        if (r.value > 0) {
            const auto p = VideoCore::Foveation::PresetParams(r.value);
            if (host.request) {
                host.request(r);
            }
            Apply(v.vr_foveation_inner_radius, p.inner_pct, per_game);
            send(MenuSetting::FoveationInnerRadius, static_cast<int>(p.inner_pct), per_game);
            Apply(v.vr_foveation_middle_radius, p.middle_pct, per_game);
            send(MenuSetting::FoveationMiddleRadius, static_cast<int>(p.middle_pct), per_game);
            Apply(v.vr_foveation_middle_rate, p.middle_rate, per_game);
            send(MenuSetting::FoveationMiddleRate, static_cast<int>(p.middle_rate), per_game);
            Apply(v.vr_foveation_outer_rate, p.outer_rate, per_game);
            send(MenuSetting::FoveationOuterRate, static_cast<int>(p.outer_rate), per_game);
            LOG_INFO(Frontend, "xr: in-game menu: Foveated Rendering = {}{} (preset {}%/{}% {}/{})",
                     r.value, per_game ? " (this game)" : "", p.inner_pct, p.middle_pct,
                     p.middle_rate, p.outer_rate);
            return;
        }
        break;
    }
    case Id::FoveationInnerRadius:
        r.value = std::clamp(value, 10, 80);
        Apply(v.vr_foveation_inner_radius, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::FoveationInnerRadius;
        break;
    case Id::FoveationMiddleRadius:
        r.value = std::clamp(value, 20, 100);
        Apply(v.vr_foveation_middle_radius, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::FoveationMiddleRadius;
        break;
    case Id::FoveationMiddleRate:
        r.value = static_cast<int>(std::min<u32>(u, 4));
        Apply(v.vr_foveation_middle_rate, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::FoveationMiddleRate;
        break;
    case Id::FoveationOuterRate:
        r.value = static_cast<int>(std::min<u32>(u, 4));
        Apply(v.vr_foveation_outer_rate, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::FoveationOuterRate;
        break;
    case Id::Depth3d: // AzaharFrame depth3d: the HID's 3D slider reads it on every pad update
        // AzaharFrame natural: in the Full modes their own 3D Depth (percent of the natural 3D).
        if (v.vr_immersive_mode.GetValue() >= 2) {
            Apply(v.vr_immersive_depth, std::min<u32>(u, 100), per_game);
        } else {
            Apply(v.factor_3d, std::min<u32>(u, 100), per_game);
        }
        r.setting = MenuSetting::Depth3d;
        break;
    // AzaharVR: DS and GBA games; the Qt side gives the running game the new value.
    case Id::DsConsoleMode:
        r.value = static_cast<int>(std::min<u32>(u, 2));
        Apply(v.ds_console_mode, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::DsConsoleMode;
        ShowToastText("Console Mode: Restart Game to Apply", ToastTime::Long);
        break;
    case Id::DsTouchEnabled:
        Apply(v.ds_touch_enabled, value != 0, per_game);
        r.setting = MenuSetting::DsTouchEnabled;
        break;
    case Id::DsScreenRotation:
        r.value = static_cast<int>(std::min<u32>(u, 2));
        Apply(v.ds_screen_rotation, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::DsScreenRotation;
        break;
    case Id::DsPrimaryScreen: // AzaharVR ds-follow3d: controls.cpp reads it every frame
        r.value = static_cast<int>(std::min<u32>(u, 1));
        Apply(v.ds_primary_screen, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::DsPrimaryScreen;
        break;
    case Id::GbaSolarLevel:
        r.value = std::clamp(value, 0, 10);
        Apply(v.gba_solar_level, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::GbaSolarLevel;
        break;
    case Id::SecondScreen: // an index of the game's choices
        r.value = Menu::SecondScreenValue(model.core, value);
        Apply(v.gba_second_screen, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::SecondScreen;
        ShowToastText("Second Screen: Restart Game to Apply", ToastTime::Long);
        break;
    case Id::AllowGameEditing:
        r.value = value != 0 ? 1 : 0;
        if (value == 0) {
            Apply(v.gba_allow_editing, false, per_game);
        } // on: the Qt side asks once, then sets it (the switch follows the setting)
        r.setting = MenuSetting::AllowGameEditing;
        break;
    case Id::RotatePages:
        Apply(v.gba_rotate_pages, value != 0, per_game);
        r.setting = MenuSetting::RotatePages;
        break;
    case Id::MapRefresh:
        r.value = std::clamp(value, 0, 3);
        Apply(v.gba_map_refresh, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::MapRefresh;
        break;
    case Id::LayerDepth:
        r.value = std::clamp(value, 0, static_cast<int>(Common::LayerDepth::kMaxLevel));
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).layer_depth, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::LayerDepth;
        break;
    case Id::Ds3dDepth:
        r.value = std::clamp(value, 0, 100);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).ds_3d_depth,
              static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::Ds3dDepth;
        break;
    case Id::InvertDepth:
        r.value = value != 0 ? 1 : 0;
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).invert_depth, r.value != 0, per_game);
        r.setting = MenuSetting::InvertDepth;
        break;
    case Id::DepthEdges:
        r.value = std::clamp(value, 0, 3);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).depth_edges,
              static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::DepthEdges;
        break;
    case Id::DepthOn:
        r.value = std::clamp(value, 0, 2);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).depth_on,
              static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::DepthOn;
        break;
    case Id::DepthFollows:
        r.value = value != 0 ? 1 : 0;
        Apply(
            Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).depth_by_slot,
            r.value != 0, per_game);
        r.setting = MenuSetting::DepthFollows;
        break;
    case Id::StereoStyle:
        r.value = std::clamp(value, 0, 1);
        Apply(
            Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).stereo_style,
            static_cast<u32>(r.value), per_game);
        Common::Diorama::Get().style.store(static_cast<Common::Diorama::StereoStyle>(r.value),
                                           std::memory_order_relaxed);
        Common::Diorama::Get().depth_level.store(
            Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind))
                .layer_depth.GetValue(),
            std::memory_order_relaxed);
        r.setting = MenuSetting::StereoStyle;
        break;
    case Id::DominantEye:
        r.value = std::clamp(value, 0, 2);
        Apply(
            Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).dominant_eye,
            static_cast<u32>(r.value), per_game);
        Common::LayerDepth::Get().dominant_eye.store(
            static_cast<Common::LayerDepth::DominantEye>(r.value), std::memory_order_relaxed);
        r.setting = MenuSetting::DominantEye;
        break;
    case Id::DioramaVolume:
        r.value = std::clamp(value, 0, 3);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind))
                  .diorama_volume,
              static_cast<u32>(r.value), per_game);
        Common::Diorama::Get().volume.store(static_cast<Common::Diorama::VolumeMode>(r.value),
                                            std::memory_order_relaxed);
        r.setting = MenuSetting::DioramaVolume;
        break;
    case Id::DioramaShadows:
        r.value = std::clamp(value, 0, 2);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind))
                  .diorama_shadows,
              static_cast<u32>(r.value), per_game);
        Common::Diorama::Get().shadow_mode.store(static_cast<uint32_t>(r.value),
                                                 std::memory_order_relaxed);
        r.setting = MenuSetting::DioramaShadows;
        break;
    case Id::DioramaAutoDepth:
        r.value = std::clamp(value, 0, 2);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind))
                  .diorama_auto_depth,
              static_cast<u32>(r.value), per_game);
        Common::Diorama::Get().auto_depth.store(
            static_cast<Common::Diorama::AutoDepthMode>(r.value), std::memory_order_relaxed);
        r.setting = MenuSetting::DioramaAutoDepth;
        break;
    case Id::HudDepth:
        r.value = VideoCore::HudSpacing::ClampHudDepth(value);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).hud_depth,
              static_cast<s32>(r.value), per_game);
        r.setting = MenuSetting::HudDepth;
        break;
    case Id::Convergence:
        r.value = VideoCore::HudSpacing::ClampConvergence(value); // -100..+100
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind)).convergence,
              static_cast<s32>(r.value), per_game);
        r.setting = MenuSetting::Convergence;
        break;
    case Id::EyeTrackedConvergence:
        Apply(v.vr_eye_tracked_convergence, value != 0, per_game);
        r.setting = MenuSetting::EyeTrackedConvergence;
        break;
    case Id::HoloWindow:
        Apply(v.vr_holo_window, value != 0, per_game);
        r.setting = MenuSetting::HoloWindow;
        break;
    case Id::EyeConvergenceSpeed:
        r.value = std::clamp(value, 5, 100);
        Apply(v.vr_eye_convergence_speed, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::EyeConvergenceSpeed;
        break;
    case Id::StereoDebugTint:
        r.value = std::clamp(value, 0, 3);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind))
                  .stereo_debug_tint,
              static_cast<u32>(r.value), per_game);
        Common::Diorama::Get().debug_tint.store(static_cast<Common::Diorama::DebugTint>(r.value),
                                                std::memory_order_relaxed);
        r.setting = MenuSetting::StereoDebugTint;
        break;
    case Id::Synthetic3d:
        r.value = std::clamp(value, 0, 2);
        Apply(v.vr_synthetic_3d, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::Synthetic3d;
        break;
    case Id::CameraZoom:
        r.value = std::clamp(value, 100, 160);
        Apply(v.vr_camera_zoom, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::CameraZoom;
        break;
    case Id::Shader: {
        const auto caps = GetCoreCapabilities();
        const auto choices = Menu::ShadersFor(caps);
        const int idx = std::clamp(value, 0, static_cast<int>(choices.size()) - 1);
        const int shader_id = choices[static_cast<std::size_t>(idx)];
        r.value = shader_id;
        auto& setting = Settings::Graphics(Common::AltCore::GroupOf(caps.kind)).shader;
        Apply(setting, static_cast<u32>(r.value), per_game);
        const bool d_on =
            Settings::Graphics(Common::AltCore::GroupOf(caps.kind)).diorama_shader.GetValue();
        Common::Diorama::Get().shader_id.store(d_on && r.value != 7 ? static_cast<u32>(r.value) : 0u,
                                               std::memory_order_relaxed);
        r.setting = MenuSetting::Shader;
        // If switching to Custom (.slang) with no file picked yet, open the VR shader browser
        if (shader_id == 7 &&
            Settings::Graphics(Common::AltCore::GroupOf(caps.kind)).custom_shader.GetValue().empty()) {
            if (host.request) {
                host.request(r);
            }
            MenuRequest browse;
            browse.command = MenuCommand::InstallFromZip;
            browse.value = static_cast<int>(Menu::ZipTarget::Shaders);
            browse.per_game = per_game;
            if (host.request) {
                host.request(browse);
            }
            LOG_INFO(Frontend, "xr: in-game menu: Shader = 7 (opening shader browser)");
            return;
        }
        break;
    }
    case Id::ColorCorrection: {
        const auto caps = GetCoreCapabilities();
        const int max_cc = Common::AltCore::IsDs(caps.kind) ? 2 : 1;
        r.value = std::clamp(value, 0, max_cc);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(caps.kind)).color_correction,
              static_cast<u32>(r.value), per_game);
        uint32_t diorama_cc = 0;
        if (r.value > 0) {
            if (Common::AltCore::IsDs(caps.kind)) {
                diorama_cc = r.value == 2 ? 4u : 3u; // DS Phat : DS Lite
            } else if (caps.kind == Common::AltCore::CoreKind::GB) {
                diorama_cc = 2u; // GBC
            } else {
                diorama_cc = 1u; // GBA
            }
        }
        Common::Diorama::Get().color_correction.store(diorama_cc, std::memory_order_relaxed);
        r.setting = MenuSetting::ColorCorrection;
        break;
    }
    case Id::ShaderStrength: {
        const auto caps = GetCoreCapabilities();
        r.value = std::clamp(value, 0, 100);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(caps.kind)).shader_strength,
              static_cast<u32>(r.value), per_game);
        Common::Diorama::Get().shader_strength.store(static_cast<float>(r.value) / 100.0f,
                                                     std::memory_order_relaxed);
        r.setting = MenuSetting::ShaderStrength;
        break;
    }
    case Id::CrtCurvature: {
        const auto caps = GetCoreCapabilities();
        r.value = std::clamp(value, 0, 100);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(caps.kind)).crt_curvature,
              static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::CrtCurvature;
        break;
    }
    case Id::ShaderSecondary: {
        const auto caps = GetCoreCapabilities();
        r.value = value ? 1 : 0;
        Apply(Settings::Graphics(Common::AltCore::GroupOf(caps.kind)).shader_secondary,
              r.value != 0, per_game);
        r.setting = MenuSetting::ShaderSecondary;
        break;
    }
    case Id::SuperResolution: {
        const auto caps = GetCoreCapabilities();
        r.value = std::clamp(value, 0, 3);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(caps.kind)).super_resolution,
              static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::SuperResolution;
        break;
    }
    case Id::SuperResolutionSharpness: {
        const auto caps = GetCoreCapabilities();
        r.value = std::clamp(value, 0, 100);
        Apply(Settings::Graphics(Common::AltCore::GroupOf(caps.kind)).super_resolution_sharpness,
              static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::SuperResolutionSharpness;
        break;
    }
    case Id::MetaSuperResolution: {
        r.value = std::clamp(value, 0, 2);
        Apply(Settings::values.vr_meta_super_resolution, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::MetaSuperResolution;
        break;
    }
    case Id::FrameGen: {
        r.value = std::clamp(value, 0, 5);
        Apply(Settings::values.vr_frame_gen, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::FrameGen;
        break;
    }
    case Id::FrameGenFlow: {
        r.value = std::clamp(value, 25, 100);
        Apply(Settings::values.vr_frame_gen_flow, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::FrameGenFlow;
        break;
    }
    case Id::DioramaShader: {
        const auto caps = GetCoreCapabilities();
        r.value = value ? 1 : 0;
        auto g = Settings::Graphics(Common::AltCore::GroupOf(caps.kind));
        Apply(g.diorama_shader, r.value != 0, per_game);
        const u32 cur_sh = g.shader.GetValue();
        Common::Diorama::Get().shader_id.store(r.value != 0 && cur_sh != 7u ? cur_sh : 0u,
                                               std::memory_order_relaxed);
        r.setting = MenuSetting::DioramaShader;
        break;
    }
    case Id::GbPalette:
        r.value = std::clamp(value, 0, 9);
        Apply(v.gb_palette, static_cast<u32>(r.value), per_game);
        r.setting = MenuSetting::GbPalette;
        break;
    case Id::GbaMapSplit:
        r.value = value ? 1 : 0;
        Apply(v.gba_map_layer_split, r.value != 0, per_game);
        Common::Diorama::Get().split_all_bg.store(r.value != 0, std::memory_order_relaxed);
        r.setting = MenuSetting::GbaMapSplit;
        break;
    case Id::CustomLayers:
        r.value = value ? 1 : 0;
        Apply(v.gba_custom_layers, r.value != 0, per_game);
        Common::LayerDepth::Get().custom.store(r.value != 0, std::memory_order_relaxed);
        r.setting = MenuSetting::CustomLayers;
        break;
    case Id::LayerBackground1:
    case Id::LayerBackground2:
    case Id::LayerBackground3:
    case Id::LayerBackground4:
    case Id::LayerSprites: {
        const std::size_t layer = Menu::LayerOffsetIndex(id);
        const std::array offsets{&v.gba_layer_offset_bg0, &v.gba_layer_offset_bg1,
                                 &v.gba_layer_offset_bg2, &v.gba_layer_offset_bg3,
                                 &v.gba_layer_offset_sprites};
        r.value = std::clamp(value, -Common::LayerDepth::kMaxOffset,
                             Common::LayerDepth::kMaxOffset);
        Apply(*offsets[layer], static_cast<s32>(r.value), per_game);
        Common::LayerDepth::Get().offsets[layer].store(r.value, std::memory_order_relaxed);
        r.setting = SettingOf(id);
        break;
    }
    default:
        return;
    }
    LOG_INFO(Frontend, "xr: in-game menu: {} = {}{}", Menu::LabelFor(id), r.value,
             per_game ? " (this game)" : "");
    if (host.request) {
        host.request(r);
    }
}

// AzaharFrame useglobal: "Use Global Value": the game follows the global value again, at once;
// the Qt side takes the key out of the game's file.
void MenuPanel::UseGlobal(Id id, Host& host) {
    if (!PerGameSetting(id)) {
        return;
    }
    const auto& v = Settings::values;
    const auto& own = Settings::Graphics(Common::AltCore::GroupOf(GetCoreCapabilities().kind));
    const bool hide = own.hide_bottom_screen.GetValue();
    const bool async = v.async_shader_compilation.GetValue();
    const u32 console = v.ds_console_mode.GetValue();
    const u32 second = v.gba_second_screen.GetValue();
    if (!PerGame::UseGlobalValue(id)) {
        return;
    }
    if (id == Id::InternalResolution) {
        DynamicResolution::Reset(); // from the global value, no step off
    } else if (id == Id::HideBottomScreen && hide != own.hide_bottom_screen.GetValue()) {
        ShowToastText("Hide Secondary Screen: Restart Game to Apply", ToastTime::Long);
    } else if (id == Id::AsyncShaders && async != v.async_shader_compilation.GetValue()) {
        ShowToastText("Async Shader Compilation: Restart Game to Apply", ToastTime::Long);
    } else if (id == Id::DsConsoleMode && console != v.ds_console_mode.GetValue()) {
        ShowToastText("Console Mode: Restart Game to Apply", ToastTime::Long);
    } else if (id == Id::SecondScreen && second != v.gba_second_screen.GetValue()) {
        ShowToastText("Second Screen: Restart Game to Apply", ToastTime::Long);
    } else if (id == Id::Kiu60Fps) { // AzaharFrame kiuhs3a
        Kiu::Hooks::NoteSixtyFps();
    } else if (id == Id::SecondaryScreenSize && host.second_free && host.set_secondary_size) {
        host.set_secondary_size(
            static_cast<int>(std::clamp(v.vr_secondary_screen_scale.GetValue(), 25u, 1000u)));
    } else if (id == Id::StereoStyle || id == Id::DioramaVolume || id == Id::DioramaShadows ||
               id == Id::DioramaAutoDepth ||
               id == Id::StereoDebugTint || id == Id::LayerDepth || id == Id::InvertDepth ||
               id == Id::DepthEdges || id == Id::DominantEye) {
        Common::LayerDepth::Get().inverted.store(own.invert_depth.GetValue(),
                                                 std::memory_order_relaxed);
        Common::LayerDepth::Get().edge_mode.store(
            static_cast<Common::LayerDepth::EdgeMode>(own.depth_edges.GetValue()),
            std::memory_order_relaxed);
        Common::LayerDepth::Get().dominant_eye.store(
            static_cast<Common::LayerDepth::DominantEye>(own.dominant_eye.GetValue()),
            std::memory_order_relaxed);
        Common::Diorama::Get().style.store(
            static_cast<Common::Diorama::StereoStyle>(own.stereo_style.GetValue()),
            std::memory_order_relaxed);
        Common::Diorama::Get().volume.store(
            static_cast<Common::Diorama::VolumeMode>(own.diorama_volume.GetValue()),
            std::memory_order_relaxed);
        Common::Diorama::Get().shadow_mode.store(own.diorama_shadows.GetValue(),
                                                 std::memory_order_relaxed);
        Common::Diorama::Get().auto_depth.store(
            static_cast<Common::Diorama::AutoDepthMode>(own.diorama_auto_depth.GetValue()),
            std::memory_order_relaxed);
        Common::Diorama::Get().debug_tint.store(
            static_cast<Common::Diorama::DebugTint>(own.stereo_debug_tint.GetValue()),
            std::memory_order_relaxed);
        Common::Diorama::Get().depth_level.store(own.layer_depth.GetValue(),
                                                 std::memory_order_relaxed);
    }
    LOG_INFO(Frontend, "xr: in-game menu: {}: Use Global Value", Menu::LabelFor(id));
    MenuRequest r;
    r.command = MenuCommand::UseGlobalValue;
    r.setting = SettingOf(id);
    if (r.setting == MenuSetting::AutosaveKeep && id != Id::AutosaveKeep) {
        LOG_ERROR(Frontend, "xr: in-game menu: {}: no setting to clear", Menu::LabelFor(id));
        return; // else a row forgotten above clears Keep, and older autosaves go with it
    }
    r.per_game = true;
    if (host.request) {
        host.request(r);
    }
}

void MenuPanel::Click(Target t, Host& host) {
    const auto ask = [&host](MenuCommand c, int value = 0) {
        MenuRequest r;
        r.command = c;
        r.value = value;
        if (host.request) {
            host.request(r);
        }
    };
    const auto ask_text = [&host](MenuCommand c, const std::string& text, int value = 0) {
        MenuRequest r; // AzaharFrame texui: a pack's or a mod's id
        r.command = c;
        r.value = value;
        r.text = text;
        if (host.request) {
            host.request(r);
        }
    };
    // A click anywhere but on the open menu's items closes it (and does nothing else).
    if (view.open_menu != Id::None) {
        const Id menu = view.open_menu;
        view.open_menu = Id::None;
        if (t.id == menu && t.index >= 0) {
            if (menu == Id::ScopeMore && t.index == 0) {
                // AzaharFrame useglobal; reticle: every row of this tab (the Settings tab: this
                // section) the game has its own value for
                for (const Id id :
                     Menu::GameValueRows(model, view.tab, view.section, view.mods_segment,
                                         view.page)) {
                    UseGlobal(id, host);
                }
            } else if (menu == Id::AutosaveCard) { // AzaharFrame autosave: the card's list
                LOG_INFO(Frontend, "xr: in-game menu: Load Autosave {}", t.index + 1);
                // AzaharFrame advfix: the entry as drawn (its file and time), not its place
                const auto i = static_cast<std::size_t>(t.index);
                ask_text(MenuCommand::LoadAutosave,
                         i < model.autosaves.size() ? model.autosaves[i].id : std::string{},
                         t.index);
                view.page = Menu::Page::Tabs;
            } else if (menu == Id::GamesSort) { // AzaharVR: the Games tab
                view.games.sort = static_cast<Menu::GamesSort>(t.index);
            } else if (menu == Id::GameOption) {
                GamesAction(t.index, host);
            } else {
                SetSetting(menu, t.index, host);
            }
        }
        return;
    }
    if (t.index == Menu::kLabelIndex || t.index == Menu::kMenuAreaIndex) {
        return;
    }
    static constexpr std::array<const char*, 8> kTabNames{
        "Main", "Position", "Stats", "Controls", "Mods", "Homebrew", "Settings", "Games"}; // ui3
    static_assert(kTabNames.size() == static_cast<std::size_t>(Menu::Tab::Count));
    static constexpr std::array<const char*, 6> kSegmentNames{
        "Cheats", "Mods", "Textures", "CTGP-7", "Angel's Aim", "PokeDaisy"}; // ModsSegment
    if (t.id == Id::TabButton) {
        LOG_INFO(Frontend, "xr: in-game menu: {} tab",
                 kTabNames[static_cast<std::size_t>(
                     std::clamp(t.index, 0, static_cast<int>(kTabNames.size()) - 1))]);
    } else if (t.id == Id::ModsSegment) { // AzaharFrame cheatstab
        LOG_INFO(Frontend, "xr: in-game menu: Mods tab: {}",
                 kSegmentNames[static_cast<std::size_t>(std::clamp(t.index, 0, 5))]);
    } else {
        LOG_INFO(Frontend, "xr: in-game menu: {}{}", Menu::LabelFor(t.id),
                 t.index >= 0 ? fmt::format(" ({})", t.index) : std::string{});
    }
    if (t.id == Id::TabButton || t.id == Id::SettingsSection || t.id == Id::ModsSegment ||
        t.id == Id::ControlsSection) {
        UiSound::Play(UiSound::Cue::Tab);
    } else if (t.id == Id::SlotsBack || t.id == Id::Continue) {
        UiSound::Play(UiSound::Cue::Back);
    } else if (t.id != Id::MenuSounds) {
        UiSound::Play(UiSound::Cue::Click);
    }
    if (GamesClick(t, host)) { // AzaharVR: the Games tab
        return;
    }
    switch (t.id) {
    case Id::TabButton:
        remap.Done(); // AzaharFrame remap
        view.tab = static_cast<Menu::Tab>(t.index);
        view.page = Menu::Page::Tabs;
        break;
    case Id::Continue:
        ask(MenuCommand::Continue);
        break;
    case Id::QuickSave:
        ask(MenuCommand::QuickSave);
        break;
    case Id::QuickLoad:
        ask(MenuCommand::QuickLoad);
        break;
    case Id::SaveState:
        view.page = Menu::Page::SaveSlots;
        break;
    case Id::LoadState:
        view.page = Menu::Page::LoadSlots;
        break;
    case Id::SlotsBack:
        view.page = Menu::Page::Tabs;
        break;
    case Id::More3dSettings: // the Graphics section's pages
    case Id::PictureSettings:
    case Id::PerformanceSettings:
        if (Menu::GraphicsRowsBehindPages()) {
            view.page = Menu::PageOf(t.id);
        }
        break;
    case Id::Slot:
        ask(view.page == Menu::Page::SaveSlots ? MenuCommand::SaveSlot : MenuCommand::LoadSlot,
            t.index);
        view.page = Menu::Page::Tabs;
        break;
    // AzaharFrame autosave: Load State's card (owner's Option B)
    case Id::AutosaveCard:
        if (model.autosaves.size() == 1) {
            // Keep 1 (or the only one so far): loads it (AzaharFrame advfix: as drawn)
            ask_text(MenuCommand::LoadAutosave, model.autosaves.front().id, 0);
            view.page = Menu::Page::Tabs;
        } else if (model.autosaves.size() > 1) {
            view.open_menu = Id::AutosaveCard;
        }
        break;
    case Id::UseGlobal: // AzaharFrame useglobal: one row (no chip draws it since round 24)
        if (t.index > 0 && t.index < Menu::kIdCount) {
            UseGlobal(static_cast<Id>(t.index), host);
        }
        break;
    case Id::AutosaveSettings: // "Autosave: Off": the Saves rows
        view.tab = Menu::Tab::Settings;
        view.page = Menu::Page::Tabs;
        view.section = Menu::SettingsSection::General;
        view.scroll[static_cast<std::size_t>(Menu::Tab::Settings)] =
            static_cast<float>(Menu::RowsBefore(Id::SavesHeader, Menu::SettingsSection::General,
                                                model)) *
            Menu::kRowH;
        break;
    case Id::UndoLoad:
        ask(MenuCommand::UndoLoad);
        view.page = Menu::Page::Tabs;
        break;
    case Id::Autosave:
        SetSetting(t.id, model.autosave ? 0 : 1, host);
        break;
    case Id::Screenshot:
        ask(MenuCommand::Screenshot);
        break;
    case Id::Restart:
        ask(MenuCommand::Restart);
        break;
    case Id::AzaharWindow:
        ask(MenuCommand::ShowWindow);
        break;
    case Id::SwitchToFlat:
        ask(MenuCommand::SwitchToFlat);
        break;
    case Id::CloseGame:
        ask(MenuCommand::CloseGame);
        break;
    case Id::MoreSettings:
        ask(MenuCommand::MoreSettings);
        break;
    case Id::ReportProblem: // AzaharFrame crashreport
        ask(MenuCommand::ReportProblem);
        break;
    case Id::AboutApp:
        ask(MenuCommand::About);
        break;
    case Id::DownloadGameCovers: // AzaharVR
        ask(MenuCommand::GameCovers, model.games.download_covers ? 0 : 1);
        break;
    case Id::DownloadThumbnails:
        GamesDownload(host);
        break;
    case Id::CoversRomM:
        ask(MenuCommand::CoversRomM);
        break;
    case Id::CoversGridKey:
        ask(MenuCommand::CoversGridKey);
        break;
    // AzaharFrame cheatstab: the Mods tab and its Cheats segment
    case Id::ModsSegment:
        // AzaharFrame kiufix: the index is the segment's value (ModsSegmentsShown)
        if (t.index >= 0 && t.index <= static_cast<int>(Menu::ModsSegment::PokeDaisy) &&
            Menu::ShownSegment(model.mods, static_cast<Menu::ModsSegment>(t.index)) ==
                static_cast<Menu::ModsSegment>(t.index) &&
            static_cast<Menu::ModsSegment>(t.index) != view.mods_segment) {
            view.mods_segment = static_cast<Menu::ModsSegment>(t.index);
            view.scroll[static_cast<std::size_t>(Menu::Tab::Mods)] = 0.0f;
        }
        break;
    case Id::CheatsWindow:
        ask(MenuCommand::Cheats);
        break;
    case Id::HomebrewInstall: // AzaharFrame emerald: the Homebrew tab (citra_qt/frame_homebrew.cpp)
    case Id::HomebrewReinstall: // AzaharFrame ui3: Install again (Run without an update)
    case Id::HomebrewUpdate:
    case Id::HomebrewPlay:
    case Id::HomebrewCheck: // AzaharFrame ui3
        if (t.index >= 0 && t.index < static_cast<int>(model.homebrew.items.size())) {
            const MenuCommand c = t.id == Id::HomebrewInstall || t.id == Id::HomebrewReinstall
                                      ? MenuCommand::HomebrewInstall
                                  : t.id == Id::HomebrewUpdate ? MenuCommand::HomebrewUpdate
                                  : t.id == Id::HomebrewCheck  ? MenuCommand::HomebrewCheck
                                                               : MenuCommand::HomebrewPlay;
            ask_text(c, model.homebrew.items[static_cast<std::size_t>(t.index)].id);
        }
        break;
    case Id::HomebrewUninstall: // AzaharFrame emhb: its dialog's state is the Qt side's
        if (t.index >= 0 && t.index < static_cast<int>(model.homebrew.items.size())) {
            ask_text(MenuCommand::HomebrewUninstall,
                     model.homebrew.items[static_cast<std::size_t>(t.index)].id, 0);
        }
        break;
    case Id::HomebrewDialogCheck:
    case Id::HomebrewDialogCancel:
    case Id::HomebrewDialogConfirm:
        if (!model.homebrew.dialog.id.empty()) {
            ask_text(MenuCommand::HomebrewUninstall, model.homebrew.dialog.id,
                     t.id == Id::HomebrewDialogCheck    ? 1
                     : t.id == Id::HomebrewDialogCancel ? 2
                                                        : 3);
        }
        break;
    case Id::DownloadCheats:
        ask(MenuCommand::DownloadCheats);
        break;
    case Id::AddCheat: // AzaharFrame ui2: the keyboard shows over the menu (frame_cheats.cpp)
        ask(MenuCommand::AddCheat);
        break;
    case Id::InstallCheatFile: // AzaharFrame ui2: Install from Zip's browser, for a cheat file
        view.scroll[static_cast<std::size_t>(view.tab)] = 0.0f;
        ask(MenuCommand::InstallFromZip, static_cast<int>(Menu::ZipTarget::Cheats));
        break;
    case Id::CheatsOtherVersion: // AzaharFrame scroll: opens or closes, kept per game this session
        view.cheats_other_open = !view.cheats_other_open;
        cheats_other_open[model.game_title] = view.cheats_other_open;
        break;
    case Id::CheatGroup: {
        const auto cats = Menu::CheatCategories(model.mods.cheats);
        if (t.index >= 0 && t.index < static_cast<int>(cats.size())) {
            const std::string& cat = cats[static_cast<std::size_t>(t.index)];
            if (view.cheats_toggled_groups.count(cat) > 0) {
                view.cheats_toggled_groups.erase(cat);
            } else {
                view.cheats_toggled_groups.insert(cat);
            }
            cheats_toggled_groups[model.game_title] = view.cheats_toggled_groups;
        }
        break;
    }
    case Id::Cheat:
        if (t.index >= 0) {
            // AzaharFrame compat: a cheat for another version asks before it turns on
            const auto& cheats = model.mods.cheats.cheats;
            if (t.index < static_cast<int>(cheats.size())) {
                const auto& cheat = cheats[static_cast<std::size_t>(t.index)];
                if (cheat.unavailable) {
                    break; // AzaharVR sm3dl: not on this copy (its tooltip says so)
                }
                if (!cheat.enabled && !cheat.version_note.empty()) {
                    view.confirm = {Id::Cheat, t.index, cheat.name};
                    break;
                }
            }
            ask(MenuCommand::ToggleCheat, t.index);
        }
        break;
    // AzaharFrame texui: the Mods tab's Mods and Textures segments (citra_qt/frame_mods.cpp)
    case Id::CustomTextures:
        SetSetting(t.id, model.mods.textures.custom_textures ? 0 : 1, host);
        break;
    case Id::TexturePreload:
        if (model.mods.textures.preload) {
            SetSetting(t.id, 0, host);
        } else {
            // AzaharFrame memguard: "Preload Custom Textures" with the memory numbers first (the Qt
            // side fills the Textures dialog); Turn On sets it below
            ask(MenuCommand::AskPreload, 1);
        }
        break;
    case Id::TexturePack: // AzaharFrame texlayers: its checkbox, on or off
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.textures.packs.size())) {
            const auto& p = model.mods.textures.packs[static_cast<std::size_t>(t.index)];
            ask_text(MenuCommand::SelectTexturePack, p.id, p.active ? 0 : 1);
        }
        break;
    case Id::TextureLayer:
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.textures.layers.size())) {
            ask(MenuCommand::TextureLayer, t.index);
        }
        break;
    case Id::LayerUp:
    case Id::LayerDown:
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.textures.layers.size())) {
            ask_text(MenuCommand::MoveTextureLayer, t.id == Id::LayerUp ? "up" : "down", t.index);
        }
        break;
    case Id::PackDelete: // "Delete <name>?" first (the Qt side asks)
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.textures.packs.size())) {
            ask_text(MenuCommand::DeletePack,
                     model.mods.textures.packs[static_cast<std::size_t>(t.index)].id);
        }
        break;
    case Id::DownloadPacks:
    case Id::UpdateNote: // the snackbar's Update: the player starts it there
        view.textures_page = Menu::TexturesPage::Download;
        view.scroll[static_cast<std::size_t>(view.tab)] = 0.0f;
        ask(MenuCommand::LoadPackDownloads);
        break;
    case Id::TexturesBack:
        view.textures_page = Menu::TexturesPage::Packs;
        view.scroll[static_cast<std::size_t>(view.tab)] = 0.0f;
        break;
    // AzaharFrame texparts: a pack's Customize page
    case Id::PackCustomize:
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.textures.packs.size())) {
            view.textures_page = Menu::TexturesPage::Parts;
            view.scroll[static_cast<std::size_t>(view.tab)] = 0.0f;
            ask_text(MenuCommand::OpenTextureParts,
                     model.mods.textures.packs[static_cast<std::size_t>(t.index)].id);
        }
        break;
    case Id::PartsBack:
        view.textures_page = Menu::TexturesPage::Packs;
        view.scroll[static_cast<std::size_t>(view.tab)] = 0.0f;
        break;
    // AzaharFrame ui3: Optimize for Frame on the pack's page; the snackbar's Optimize opens it
    case Id::OptimizePack:
        ask_text(MenuCommand::OptimizePack, model.mods.textures.parts.pack_id);
        break;
    case Id::OptimizeStop:
        ask_text(MenuCommand::OptimizeStop, model.mods.textures.parts.pack_id);
        break;
    case Id::UseOriginal:
        ask_text(MenuCommand::UseOriginalPack, model.mods.textures.parts.pack_id);
        break;
    case Id::RemoveOriginal:
        ask_text(MenuCommand::RemoveOriginalPack, model.mods.textures.parts.pack_id);
        break;
    case Id::OptimizeNudge:
        if (!model.mods.textures.nudge_pack.empty()) {
            view.textures_page = Menu::TexturesPage::Parts;
            view.scroll[static_cast<std::size_t>(view.tab)] = 0.0f;
            ask_text(MenuCommand::OpenTextureParts, model.mods.textures.nudge_pack);
        }
        break;
    case Id::PartsAllOn:
    case Id::PartsAllOff:
        ask(MenuCommand::TexturePartsAll, t.id == Id::PartsAllOn ? 1 : 0);
        break;
    case Id::TexturePart:
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.textures.parts.rows.size())) {
            ask(MenuCommand::TexturePart, t.index);
        }
        break;
    case Id::PartUp:
    case Id::PartDown:
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.textures.parts.rows.size())) {
            ask_text(MenuCommand::MoveTexturePart, t.id == Id::PartUp ? "up" : "down", t.index);
        }
        break;
    case Id::PackDownload:
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.textures.downloads.size())) {
            const auto& o = model.mods.textures.downloads[static_cast<std::size_t>(t.index)];
            if (o.mismatch || o.unscanned) { // AzaharFrame compat: "This May Not Work" first
                view.confirm = {Id::PackDownload, t.index, o.id};
                break;
            }
            ask_text(MenuCommand::DownloadPack, o.id);
        }
        break;
    case Id::PackCancel:
        ask(MenuCommand::CancelPackDownload);
        break;
    case Id::ModCancel: // AzaharFrame integ3
        ask(MenuCommand::CancelModInstall);
        break;
    case Id::PackLink: // "Open <host>?" first
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.textures.downloads.size())) {
            const std::string& url =
                model.mods.textures.downloads[static_cast<std::size_t>(t.index)].url;
            if (!Menu::LinkText(url).empty()) {
                view.open_link = url;
            }
        }
        break;
    case Id::RestartGame:
        ask(MenuCommand::Restart);
        break;
    case Id::TurnBackOn: // AzaharFrame compat: the "Turned Off" snackbar's action
        ask(MenuCommand::TurnBackOn);
        break;
    // AzaharFrame zipinstall: Install from Zip (citra_qt/frame_mods.cpp)
    case Id::InstallFromZip:
        if (t.index == Menu::kAngelsAimHandFoundIndex) { // AzaharFrame kiu140: the zip in Downloads
            view.scroll[static_cast<std::size_t>(view.tab)] = 0.0f;
            ask_text(MenuCommand::InstallFromZip, model.mods.angels_aim.hand_zip,
                     static_cast<int>(Menu::ZipTarget::Hand));
            break;
        }
        if (t.index == static_cast<int>(Menu::ZipTarget::Textures) ||
            t.index == static_cast<int>(Menu::ZipTarget::Mods) ||
            t.index == static_cast<int>(Menu::ZipTarget::Cheats) || // AzaharFrame ui2
            t.index == static_cast<int>(Menu::ZipTarget::Hand)) {   // AzaharFrame kiu140
            view.scroll[static_cast<std::size_t>(view.tab)] = 0.0f;
            ask(MenuCommand::InstallFromZip, t.index);
        }
        break;
    case Id::ZipBack:
        view.scroll[static_cast<std::size_t>(view.tab)] = 0.0f;
        ask(MenuCommand::ZipClose);
        break;
    case Id::ZipChip:
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.zip.chips.size())) {
            view.scroll[static_cast<std::size_t>(view.tab)] = 0.0f;
            ask_text(MenuCommand::ZipBrowse,
                     model.mods.zip.chips[static_cast<std::size_t>(t.index)].path);
        }
        break;
    case Id::ZipUp:
        if (model.mods.zip.can_go_up) {
            view.scroll[static_cast<std::size_t>(view.tab)] = 0.0f;
            ask_text(MenuCommand::ZipBrowse, Menu::ParentFolder(model.mods.zip.folder));
        }
        break;
    case Id::ZipEntry:
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.zip.entries.size())) {
            const Menu::ZipEntry& e = model.mods.zip.entries[static_cast<std::size_t>(t.index)];
            const std::string& folder = model.mods.zip.folder;
            const std::string path = (folder.ends_with('/') ? folder : folder + "/") + e.name;
            if (e.folder) {
                view.scroll[static_cast<std::size_t>(view.tab)] = 0.0f;
                ask_text(MenuCommand::ZipBrowse, path);
            } else {
                ask_text(MenuCommand::ZipPick, path);
            }
        }
        break;
    case Id::ZipChoice:
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.zip.choices.size())) {
            ask(MenuCommand::ZipChoose, t.index);
        }
        break;
    case Id::InstallMods:
        view.mods_page = Menu::ModsPage::Install;
        view.scroll[static_cast<std::size_t>(view.tab)] = 0.0f;
        ask(MenuCommand::LoadModCatalog);
        break;
    case Id::ModsBack:
        view.mods_page = Menu::ModsPage::Loaded;
        view.scroll[static_cast<std::size_t>(view.tab)] = 0.0f;
        break;
    case Id::Mod:
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.mods.loaded.size())) {
            const auto& row = model.mods.mods.loaded[static_cast<std::size_t>(t.index)];
            ask_text(MenuCommand::SetModActive, row.id, row.active ? 0 : 1);
        }
        break;
    case Id::ModRemove:
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.mods.loaded.size())) {
            ask_text(MenuCommand::RemoveMod,
                     model.mods.mods.loaded[static_cast<std::size_t>(t.index)].id);
        }
        break;
    case Id::ModInstall:
        if (t.index >= 0 && t.index < static_cast<int>(model.mods.mods.available.size())) {
            const auto& o = model.mods.mods.available[static_cast<std::size_t>(t.index)];
            // AzaharFrame ctgp7: a mod for CTGP-7 while CTGP-7 isn't installed: "Requires CTGP-7"
            if (o.requires_ctgp7 && !model.mods.ctgp7.installed && model.mods.ctgp7.shown) {
                view.requires_ctgp7 = true;
                break;
            }
            if (o.mismatch || o.unscanned) { // AzaharFrame compat: "This May Not Work" first
                view.confirm = {Id::ModInstall, t.index, o.id};
                break;
            }
            ask_text(MenuCommand::InstallMod, o.id);
        }
        break;
    case Id::ModLink: { // "Open GitHub?" first
        const auto& mm = model.mods.mods;
        // AzaharFrame ctgp7b: the CTGP-7 segment's rows are the catalog's
        const bool install = view.mods_page == Menu::ModsPage::Install ||
                             view.mods_segment == Menu::ModsSegment::Ctgp7 ||
                             view.mods_segment == Menu::ModsSegment::AngelsAim; // kiufix
        const std::size_t n = install ? mm.available.size() : mm.loaded.size();
        if (t.index >= 0 && static_cast<std::size_t>(t.index) < n) {
            const std::string& url = install ? mm.available[static_cast<std::size_t>(t.index)].url
                                             : mm.loaded[static_cast<std::size_t>(t.index)].url;
            if (!Menu::LinkText(url).empty()) { // AzaharFrame modcat: GameBanana pages too
                view.open_link = url;
            }
        }
        break;
    }
    case Id::DialogExtra: // AzaharFrame memwarn: only a notice has one
        if (model.notice.kind != Menu::ModsDialogKind::None) {
            ask(MenuCommand::NoticeAnswer, 2);
        } else if (view.angels_intro) {
            // AzaharFrame kiuweap2: the prompt's Show Angel's Aim: the page's front view
            view.angels_intro = false;
            Menu::AimPageOpen(view, -1);
        } else if (view.mods_segment == Menu::ModsSegment::Ctgp7 && // AzaharFrame ctgp7
                   model.mods.ctgp7.dialog.kind != Menu::ModsDialogKind::None) {
            ask_text(MenuCommand::Ctgp7Dialog, view.dialog_check ? "checked" : "", 2);
            view.dialog_check = false;
        }
        break;
    case Id::DialogCheck: // AzaharFrame ctgp7: a dialog's checkbox
        view.dialog_check = !view.dialog_check;
        break;
    case Id::DialogConfirm:
    case Id::DialogCancel: {
        if (model.notice.kind != Menu::ModsDialogKind::None) { // AzaharFrame savestate: drawn on top
            ask(MenuCommand::NoticeAnswer, t.id == Id::DialogConfirm ? 1 : 0);
            break;
        }
        if (view.angels_intro) { // AzaharFrame kiuweap2: the prompt's OK
            view.angels_intro = false;
            break;
        }
        if (ZipShown(model, view) && model.mods.zip.dialog.kind != Menu::ModsDialogKind::None) {
            ask(MenuCommand::ZipDialog, t.id == Id::DialogConfirm ? 1 : 0); // AzaharFrame zipinstall
            break;
        }
        // AzaharFrame ctgp7: "Requires CTGP-7": Open CTGP-7 shows the segment
        if (view.requires_ctgp7 && view.mods_segment == Menu::ModsSegment::Mods) {
            view.requires_ctgp7 = false;
            if (t.id == Id::DialogConfirm && model.mods.ctgp7.shown) {
                LOG_INFO(Frontend, "xr: in-game menu: Requires CTGP-7: Open CTGP-7");
                view.mods_segment = Menu::ModsSegment::Ctgp7;
                view.mods_page = Menu::ModsPage::Loaded;
                view.scroll[static_cast<std::size_t>(Menu::Tab::Mods)] = 0.0f;
            }
            break;
        }
        // AzaharFrame ctgp7: the segment's question (the Qt side's). AzaharFrame ctgp7b: else the
        // Mods list's (its mods for CTGP-7: Replace, This May Not Work, ...) or Official Website's
        // link, as the Mods segment answers them (below)
        if (view.mods_segment == Menu::ModsSegment::Ctgp7 &&
            model.mods.ctgp7.dialog.kind != Menu::ModsDialogKind::None) {
            ask_text(MenuCommand::Ctgp7Dialog, view.dialog_check ? "checked" : "",
                     t.id == Id::DialogConfirm ? 1 : 0);
            view.dialog_check = false;
            break;
        }
        // AzaharFrame compat: "This May Not Work": Install Anyway, Download Anyway, Turn On Anyway
        // (the model's own question, drawn first, is answered first)
        if (view.confirm.id != Id::None) {
            const Menu::MenuView::Confirm c = std::exchange(view.confirm, {});
            const bool own = (view.mods_segment == Menu::ModsSegment::Textures
                                  ? model.mods.textures.dialog
                                  : model.mods.mods.dialog)
                                 .kind != Menu::ModsDialogKind::None;
            Menu::MenuView v = view;
            v.confirm = c;
            if (!own && Menu::CompatConfirmDialog(model, v).kind != Menu::ModsDialogKind::None) {
                if (t.id == Id::DialogConfirm) {
                    const int allowed = Menu::CompatConfirmFlags(model, v);
                    if (c.id == Id::ModInstall) {
                        ask_text(MenuCommand::InstallMod, c.key, allowed);
                    } else if (c.id == Id::PackDownload) {
                        ask_text(MenuCommand::DownloadPack, c.key, allowed);
                    } else if (c.id == Id::Cheat) {
                        ask(MenuCommand::ToggleCheat, c.index);
                    }
                    LOG_INFO(Frontend, "xr: in-game menu: {} anyway", c.key);
                }
                break;
            }
            if (!own) {
                break; // the row went: nothing to answer
            }
            view.confirm = c; // after the model's question
        }
        // The segment's own dialog (the Qt side's), else the link's (the view's).
        const bool textures = view.mods_segment == Menu::ModsSegment::Textures;
        const auto& dialog = textures ? model.mods.textures.dialog : model.mods.mods.dialog;
        const bool yes = t.id == Id::DialogConfirm;
        if (dialog.kind == Menu::ModsDialogKind::None && !view.open_link.empty()) {
            const std::string url = std::exchange(view.open_link, {});
            if (yes) {
                ask_text(MenuCommand::OpenUrl, url);
            }
        } else if (textures && dialog.kind == Menu::ModsDialogKind::Preload) {
            // AzaharFrame memguard: Turn On is the setting's own change (per game or global as
            // the switch is); the Qt side only closes its question
            if (yes) {
                LOG_INFO(Frontend, "xr: in-game menu: Preload Custom Textures: Turn On");
                SetSetting(Id::TexturePreload, 1, host);
            }
            ask(MenuCommand::TexturesDialog, 0);
        } else {
            ask(textures ? MenuCommand::TexturesDialog : MenuCommand::ModsDialog, yes ? 1 : 0);
        }
        break;
    }
    case Id::EditControls: // AzaharFrame remap
        BeginEdit();
        break;
    case Id::Ctgp7Install: // AzaharFrame ctgp7: the CTGP-7 segment (citra_qt/frame_ctgp7.cpp)
        ask(MenuCommand::Ctgp7Install);
        break;
    case Id::Ctgp7Launch:
        ask(MenuCommand::Ctgp7Launch);
        break;
    case Id::Ctgp7Cancel:
        ask(MenuCommand::Ctgp7Cancel);
        break;
    case Id::Ctgp7Uninstall:
        view.dialog_check = false;
        ask(MenuCommand::Ctgp7Uninstall);
        break;
    case Id::Ctgp7Website:
        view.open_link = Menu::kCtgp7Website; // "Open ctgp-7.github.io?" first
        break;
    case Id::RemapChip:
        remap.Choose(t.index);
        break;
    case Id::RemapCancel:
        remap.Cancel();
        break;
    case Id::RemapReset:
        EditChanged(remap.Reset(), host);
        break;
    case Id::RemapDone:
        remap.Done();
        break;
    case Id::MouseMode: { // AzaharFrame padsui: the mouse's, kept with its mapping
        Input::GamepadMapping mm = Input::Devices::GetMapping(Input::kMouseDeviceId);
        if (t.index >= 0 && t.index < Input::kNumMouseModes && mm.mode != static_cast<uint8_t>(t.index)) {
            mm.mode = static_cast<uint8_t>(t.index);
            Input::Devices::SetMapping(Input::kMouseDeviceId, mm);
            ShowToastText(Input::MouseModeToast(Input::MouseModeFrom(t.index)));
        }
        break;
    }
    case Id::UseDevice: { // AzaharFrame padsui: the device being edited; the Frame's is always on
        if (edit_device == Input::kFrameDeviceId) {
            break;
        }
        Input::GamepadMapping um = Input::Devices::GetMapping(edit_device);
        um.enabled = !um.enabled;
        Input::Devices::SetMapping(edit_device, um);
        LOG_INFO(Frontend, "xr: in-game menu: Use This Device {}", um.enabled ? "on" : "off");
        break;
    }
    case Id::RecentreAtEdge: { // AzaharFrame padsui: the device being edited
        if (edit_device == Input::kFrameDeviceId) {
            break;
        }
        Input::GamepadMapping rm = Input::Devices::GetMapping(edit_device);
        rm.recentre = !rm.recentre;
        Input::Devices::SetMapping(edit_device, rm);
        break;
    }
    case Id::EditDevice: { // AzaharFrame padsui + pads: another device's buttons
        if (t.index < 0 || t.index >= static_cast<int>(model.devices.list.size())) {
            break;
        }
        const Menu::EditDevice& d = model.devices.list[static_cast<std::size_t>(t.index)];
        if (d.key == edit_device) {
            break;
        }
        if (d.kind == Menu::DeviceKind::Frame) {
            BeginEdit();
        } else {
            BeginDeviceEdit(d.key, d.names == Menu::ButtonNames::Nintendo);
            if (d.kind == Menu::DeviceKind::Gamepad && d.has_touchpad) {
                Input::Devices::SetTouchpadDevice(d.key); // Touchpad Touch follows it
            }
        }
        break;
    }
    case Id::ResetPosition:
        if (host.reset_position) {
            host.reset_position();
        }
        break;
    case Id::FillView: // AzaharFrame fovaxis
        if (host.fill_view) {
            host.fill_view();
        }
        break;
    case Id::MoveScreensMode: // AzaharVR
        if (host.move_screens) {
            host.move_screens();
        }
        break;
    case Id::SwapScreens:
        if (host.swap_screens) {
            host.swap_screens();
        }
        break;
    case Id::HideBottomScreen:
        SetSetting(t.id, model.hide_bottom_screen ? 0 : 1, host);
        break;
    case Id::GazeDimSecondary:
        SetSetting(t.id, model.gaze_dim_secondary ? 0 : 1, host);
        break;
    case Id::EyeTrackedConvergence:
        SetSetting(t.id, model.eye_tracked_convergence ? 0 : 1, host);
        break;
    case Id::CustomLayers:
        SetSetting(t.id, model.custom_layers ? 0 : 1, host);
        break;
    case Id::HoloWindow:
        SetSetting(t.id, model.holo_window ? 0 : 1, host);
        break;
    case Id::FreeScreenPosition:
        SetSetting(t.id, model.free_screen_position ? 0 : 1, host);
        break;
    case Id::LockToHead:
        SetSetting(t.id, model.lock_to_head ? 0 : 1, host);
        break;
    case Id::ShareButtons: // Edit Controls
        SetSetting(Id::ShareButtons, model.share_buttons ? 0 : 1, host);
        break;
    case Id::ShowStats:
        SetSetting(t.id, model.show_stats ? 0 : 1, host);
        break;
    case Id::ReticleCenter: // AzaharFrame fixes7
        SetSetting(t.id, model.reticle_center ? 0 : 1, host);
        break;
    case Id::ReticleStick:
        SetSetting(t.id, model.reticle_stick ? 0 : 1, host);
        break;
    case Id::ReticleEdgeCStick: // AzaharFrame kiu
        SetSetting(t.id, model.reticle_edge_cstick ? 0 : 1, host);
        break;
    case Id::Recoil: // AzaharFrame kiugyro
        SetSetting(t.id, model.recoil ? 0 : 1, host);
        break;
    case Id::WeaponInHand: // AzaharFrame kiuguns
        SetSetting(t.id, model.weapon_in_hand ? 0 : 1, host);
        break;
    case Id::LaserSight: // AzaharFrame kiuguns
        SetSetting(t.id, model.laser_sight ? 0 : 1, host);
        break;
    case Id::MuzzleFlash: // AzaharFrame kiuflash
        SetSetting(t.id, model.muzzle_flash ? 0 : 1, host);
        break;
    case Id::Projectiles: // AzaharFrame kiuflash
        SetSetting(t.id, model.projectiles ? 0 : 1, host);
        break;
    case Id::KiuBottomHudHearts: // AzaharFrame kiuhud2
        SetSetting(t.id, model.kiu_bottom_hud_hearts ? 0 : 1, host);
        break;
    case Id::KiuBottomHudItems:
        SetSetting(t.id, model.kiu_bottom_hud_items ? 0 : 1, host);
        break;
    case Id::KiuBottomHudPopup:
        SetSetting(t.id, model.kiu_bottom_hud_popup ? 0 : 1, host);
        break;
    case Id::KeepOnScreen: // AzaharFrame kiuaim3
        SetSetting(t.id, model.keep_on_screen ? 0 : 1, host);
        break;
    case Id::CalibrateAim: // AzaharFrame kiufix (kiuaim2: Check Aim): the game on view, its targets
        if (host.calibrate_aim && model.aim_calibration_ok) {
            host.calibrate_aim();
            ask(MenuCommand::Continue);
        }
        break;
    case Id::CalibrateAimReset:
        if (host.reset_aim_calibration) {
            host.reset_aim_calibration();
        }
        break;
    case Id::AngelsAimLink: // AzaharFrame kiuaim: the Angel's Aim page's front view
        Menu::AimPageOpen(view, -1);
        break;
    case Id::AngelsAimGroup: // AzaharFrame kiuaim: a group's row, More, Back
        Menu::AimPagePress(model, view, t.index);
        break;
    case Id::AngelsAimSend: // AzaharFrame kiumenus: Azahar's window, Send Report's dialog
        ask(MenuCommand::AngelsAimReport);
        break;
    case Id::AngelsAimReport: // "Open GitHub?" first
        if (!model.mods.angels_aim.report_url.empty()) {
            view.open_link = model.mods.angels_aim.report_url;
        }
        break;
    case Id::ShowControllers:
        SetSetting(t.id, model.show_controllers ? 0 : 1, host);
        break;
    case Id::DynamicResolution: // AzaharFrame menuux
        SetSetting(t.id, model.dynamic_resolution ? 0 : 1, host);
        break;
    case Id::FollowScreen: // AzaharFrame natural
        SetSetting(t.id, model.follow_screen ? 0 : 1, host);
        break;
    case Id::SeeThroughSky: // AzaharVR passthrough
        SetSetting(t.id, model.see_through_sky ? 0 : 1, host);
        break;
    case Id::MotionClarity: // AzaharFrame flash; fixa: vr_motion_clarity_immersive
        SetSetting(t.id, model.motion_clarity_immersive ? 0 : 1, host);
        break;
    case Id::MotionClarityNormal: // AzaharFrame fixa
        SetSetting(t.id, model.motion_clarity_normal ? 0 : 1, host);
        break;
    case Id::UseAllCpuCores: // AzaharVR cpuwide
        SetSetting(t.id, model.use_all_cpu_cores ? 0 : 1, host);
        break;
    case Id::MenuPausesGame: // AzaharVR
        SetSetting(t.id, model.menu_pauses_game ? 0 : 1, host);
        break;
    case Id::MenuSounds:
        SetSetting(t.id, model.menu_sounds ? 0 : 1, host);
        break;
    case Id::MatchBottom: // AzaharFrame fixa
    case Id::MatchBottomNormal:
        SetSetting(t.id, model.match_bottom ? 0 : 1, host);
        break;
    case Id::ScreenAsPanel: // AzaharFrame projdef
        SetSetting(t.id, model.screen_as_panel ? 0 : 1, host);
        break;
    case Id::KiuBottomReset: // AzaharFrame kiu131
        SetSetting(t.id, 0, host);
        break;
    case Id::AsyncShaders:
        SetSetting(t.id, model.async_shaders ? 0 : 1, host);
        break;
    case Id::EvenFramePacing: // AzaharVR timing
        SetSetting(t.id, model.even_frame_pacing ? 0 : 1, host);
        break;
    case Id::New3dsClock: // AzaharVR timing
        SetSetting(t.id, model.new_3ds_clock ? 0 : 1, host);
        break;
    case Id::ImmersiveOffsetReset:
        SetSetting(t.id, 0, host);
        break;
    case Id::ScreenShape:
    case Id::ImmersiveMode:
    case Id::InternalResolution: // AzaharFrame menuux
    case Id::Shader:
    case Id::GbPalette:
    case Id::FastForwardAudio:   // AzaharFrame kiu2
    case Id::ControllerType:     // AzaharVR pchelp
        view.open_menu = t.id; // a menu button: its menu
        break;
    case Id::BottomScreenReticle: // AzaharFrame mouse
        if (t.index < 0) {
            view.open_menu = t.id; // AzaharVR: with Eye Gaze, a menu button
        } else {
            SetSetting(t.id, t.index, host);
        }
        break;
    case Id::BrowseShader:
    case Id::ImportLosslessDll: { // AzaharVR: the same browser, for Lossless.dll
        browser_return.Press(view);
        MenuRequest browse;
        browse.command = MenuCommand::InstallFromZip;
        browse.value = static_cast<int>(t.id == Id::ImportLosslessDll ? Menu::ZipTarget::LosslessDll
                                                                       : Menu::ZipTarget::Shaders);
        browse.per_game = scope != 0;
        if (host.request) {
            host.request(browse);
        }
        break;
    }
    case Id::ControlsPage:
        controls_page = t.index;
        break;
    case Id::ControlsSection:
        if (t.index >= 0 && t.index < static_cast<int>(Menu::ControlsSection::Count) &&
            static_cast<Menu::ControlsSection>(t.index) != view.controls_section) {
            view.controls_section = static_cast<Menu::ControlsSection>(t.index);
            view.scroll[static_cast<std::size_t>(Menu::Tab::Controls)] = 0.0f;
        }
        break;
    case Id::Scope: // AzaharFrame reticle: the scope toggle (Global, Per-Game), every tab's
        if (t.index >= 0) {
            scope = std::clamp(t.index, 0, 1);
            LOG_INFO(Frontend, "xr: in-game menu: scope: {}", scope ? "Per-Game" : "Global");
        }
        break;
    case Id::ScopeMore: // AzaharFrame reticle: ⋮: Use Global Values for All
        view.open_menu = Id::ScopeMore;
        break;
    case Id::SettingsSection: // AzaharFrame autosave: kept for the rest of the run
        if (t.index >= 0 && t.index < static_cast<int>(Menu::SettingsSection::Count) &&
            static_cast<Menu::SettingsSection>(t.index) != view.section) {
            view.section = static_cast<Menu::SettingsSection>(t.index);
            view.page = Menu::Page::Tabs;
            view.scroll[static_cast<std::size_t>(Menu::Tab::Settings)] = 0.0f;
        }
        break;
    case Id::ScreenLayout:
    case Id::MoveScreens:
    case Id::TouchpadTouch:
    case Id::TouchpadSide: // AzaharVR input
    case Id::TouchpadTouchLeft:
    case Id::PointerDot:
    case Id::ReticleAtEdge:
    case Id::StatsPosition:
    case Id::Background:
    case Id::KeyColor: // AzaharVR passthrough
    case Id::FaceButtons:
    case Id::PcFaceButtons: // AzaharVR
    case Id::MotionControls:
    case Id::GyroAim: // AzaharFrame kiugyro
    case Id::WeaponSize: // AzaharFrame kiufix
    case Id::GripFreesAim: // AzaharFrame kiuaim3
    case Id::TurnZoneFrom:
    case Id::TriggerLayout: // AzaharFrame kiufire
    case Id::KiuSnapTurn:   // AzaharFrame kiutoggles: Turning (Smooth, 30 to 90 degrees)
    case Id::KiuBottomScreen: // AzaharFrame kiu131: Off, Persistent, Wrist
    case Id::KiuOverShoulder: // AzaharFrame kiu133: Camera
    case Id::KiuCutscenes: // AzaharFrame kiu140
    case Id::KiuHud: // AzaharFrame kiu140
    case Id::KiuArm: // AzaharFrame kiu140
    case Id::KiuPowerMenu: // AzaharFrame kiuaim
    case Id::KiuHudLinked: // AzaharFrame kiu140
    case Id::KiuStickClick: // AzaharFrame kiucam
    case Id::KiuDodge:
    case Id::Kiu60Fps: // AzaharFrame kiu60
    case Id::Pd3dsCamera:
    case Id::Pd3dsZoom:
    case Id::Pd3dsCompanion:
    case Id::Pd3dsCompanionLocation:
    case Id::PdCompanionFlat:
    case Id::PokeHudUpscaling:
    case Id::KiuHideOffHand: // AzaharFrame kiuhands
    case Id::KiuTalkPortraits: // AzaharFrame kiuaim
    case Id::KiuPortraitsBoth:
    case Id::KiuPortraitsLinked:
    case Id::WristSide:       // Back, Inside
    case Id::WindowScale:
    case Id::MatchCamera: // AzaharFrame fovonce: Off | Set Once | Always
    case Id::ScaleMode:   // AzaharFrame fovscale: Stretch | Field of View
    case Id::RefreshRate:         // AzaharVR
    case Id::FoveatedRendering:   // AzaharVR foveation: Off | Low | Medium | High
    case Id::FoveationMiddleRate: // Full | 1/2 | 1/4 | 1/8 | 1/16
    case Id::FoveationOuterRate:
    case Id::ControllersInFront: // AzaharFrame ctrlfront: Off | Primary | Secondary | Both
    case Id::TextureFilter:    // AzaharFrame menuux
    case Id::AccurateImageCopies: // AzaharFrame xfergpu: Off | Automatic | On
    case Id::FastForwardSpeed:
    case Id::DsConsoleMode:
    case Id::DsScreenRotation:
    case Id::DsPrimaryScreen: // AzaharVR ds-follow3d
    case Id::SecondScreen:
    case Id::MapRefresh:
    case Id::DepthOn:
    case Id::DepthFollows:
    case Id::DepthEdges:
    case Id::StereoStyle:
    case Id::DominantEye:
    case Id::DioramaVolume:
    case Id::DioramaShadows:
    case Id::DioramaAutoDepth:
    case Id::StereoDebugTint:
    case Id::Synthetic3d: // Next-gen 3D: Off | Depth Shift | True 3D
    case Id::ColorCorrection:
    case Id::GbaMapSplit:
    case Id::SuperResolution:
    case Id::MetaSuperResolution:
    case Id::FrameGen:
        if (t.index >= 0) {
            // AzaharFrame kiuweap2: Aiming turned on in Kid Icarus: "Angel's Aim Is On", once
            // (a plain new key remembers it).
            if (t.id == Id::GyroAim &&
                Menu::AngelsIntroDue(model.gyro_aim, t.index, model.mods.angels_aim.shown,
                                     model.angels_intro_shown)) {
                view.angels_intro = true;
                Settings::values.vr_angels_aim_intro_shown.SetValue(true);
                MenuRequest r;
                r.command = MenuCommand::SetSetting;
                r.setting = MenuSetting::AngelsAimIntroShown;
                r.value = 1;
                if (host.request) {
                    host.request(r);
                }
                LOG_INFO(Frontend, "xr: in-game menu: Angel's Aim's prompt");
            }
            SetSetting(t.id, t.index, host);
        }
        break;
    case Id::DsTouchEnabled:
        SetSetting(Id::DsTouchEnabled, model.ds_touch_enabled ? 0 : 1, host);
        break;
    case Id::AllowGameEditing:
        SetSetting(Id::AllowGameEditing, model.gba_allow_editing ? 0 : 1, host);
        break;
    case Id::InvertDepth:
        SetSetting(Id::InvertDepth, model.invert_depth ? 0 : 1, host);
        break;
    case Id::ShaderSecondary:
        SetSetting(Id::ShaderSecondary, model.shader_secondary ? 0 : 1, host);
        break;
    case Id::DioramaShader:
        SetSetting(Id::DioramaShader, model.diorama_shader ? 0 : 1, host);
        break;
    case Id::RotatePages:
        SetSetting(Id::RotatePages, model.gba_rotate_pages ? 0 : 1, host);
        break;
    case Id::DsMicBlow:
        ask(MenuCommand::DsMicBlow);
        break;
    case Id::DsLidToggle: {
        DsHeld held = GetDsHeld();
        held.lid_closed = !held.lid_closed;
        SetDsHeld(held);
        ask(MenuCommand::DsLidToggle, held.lid_closed ? 1 : 0);
        break;
    }
    case Id::ImportSave:
        ask(MenuCommand::ImportSave);
        break;
    case Id::OptimizePreset: // AzaharVR: measures the game, then applies (ApplyOptimize)
        Optimize::Ask();
        ask(MenuCommand::Continue);
        break;
    default:
        // AzaharVR: the rows whose state the Secondary Screen's driver has
        if (const auto option = Menu::OptionOf(t.id)) {
            const bool on = (model.core.driver_options_on & DriverOptionBit(*option)) != 0;
            MenuRequest r;
            r.command = MenuCommand::DriverOption;
            r.option = *option;
            r.value = t.index >= 0 ? t.index : on ? 0 : 1;
            if (host.request) {
                host.request(r);
            }
        }
        break;
    }
}

// ---- AzaharVR: the Games tab (menu/games_tab.h) ----

bool MenuPanel::GamesClick(Target t, Host& host) {
    Menu::GamesView& v = view.games;
    switch (t.id) {
    case Id::TabButton:
        if (t.index == static_cast<int>(Menu::Tab::Games)) {
            Menu::GamesOpened(model.games, v);
        }
        return false;
    case Id::GameTile:
    case Id::GameOptions: // of the game as drawn, whatever the list is by now
        if (layout.games && t.index >= 0 && t.index < static_cast<int>(layout.games->games.size())) {
            v.menu_game = layout.games->games[static_cast<std::size_t>(t.index)].path;
            v.menu_item = 0;
            v.menu_covers = false;
            if (t.id == Id::GameOptions) {
                view.open_menu = Id::GameOption;
            } else {
                GamesAction(static_cast<int>(Menu::GameAction::Play), host);
            }
        }
        return true;
    case Id::GameChip: {
        const auto chip = static_cast<Common::SystemFilter>(t.index);
        // A search has All's place: the chosen chip again is All
        v.chip = chip == v.chip && !model.games.search.empty() ? Common::SystemFilter::All : chip;
        return true;
    }
    case Id::GamesSearch:
    case Id::GamesSearchChip: {
        Swkbd::Spec spec;
        spec.hint = Menu::GamesProposed::kSearch;
        spec.max_length = 60;
        spec.buttons = {{"Cancel", 0, false}, {Menu::GamesProposed::kSearch, 1, true}};
        spec.initial = model.games.search;
        spec.over_menu = true;
        OpenGameKeyboard(std::move(spec), [](const SwkbdOutcome& o) {
            if (o.shown && o.button == 1) {
                SetGamesSearch(o.text);
            }
        });
        return true;
    }
    case Id::GamesSearchClear:
        SetGamesSearch({});
        return true;
    case Id::GamesAddFolder: {
        MenuRequest r;
        r.command = MenuCommand::AddGameFolder;
        if (host.request) {
            host.request(r);
        }
        return true;
    }
    case Id::GamesSort:
        view.open_menu = Id::GamesSort;
        v.menu_item = static_cast<int>(v.sort);
        return true;
    default:
        return false;
    }
}

void MenuPanel::GamesAction(int item, Host& host) {
    using Menu::GameAction;
    MenuRequest r;
    r.text = view.games.menu_game;
    const auto action = static_cast<GameAction>(item);
    if (view.games.menu_covers || action >= GameAction::AnotherCover) {
        if (!view.games.menu_covers && action == GameAction::AnotherCover) { // its own items next
            view.games.menu_covers = true;
            view.games.menu_item = 0;
            view.open_menu = Id::GameOption;
            return;
        }
        r.command = MenuCommand::GameCover;
        r.value = view.games.menu_covers            ? item // Box, Title, Snap
                  : action == GameAction::NoCover   ? static_cast<int>(GameCoverAction::None)
                  : action == GameAction::OwnImage  ? static_cast<int>(GameCoverAction::Own)
                                                    : static_cast<int>(GameCoverAction::Reset);
        view.games.menu_covers = false;
        if (host.request) {
            host.request(r);
        }
        return;
    }
    r.command = item == static_cast<int>(Menu::GameAction::Favourite) ? MenuCommand::FavouriteGame
                : r.text == model.games.running                       ? MenuCommand::Continue
                                                                      : MenuCommand::PlayGame;
    if (host.request) {
        host.request(r);
    }
}

void MenuPanel::GamesDownload(Host& host) {
    MenuRequest r;
    r.command = MenuCommand::DownloadThumbnails;
    for (const int i : Menu::GamesShown(model.games, view.games)) {
        r.text += model.games.list->games[static_cast<std::size_t>(i)].path + '\n';
    }
    if (host.request) {
        host.request(r);
    }
}

void MenuPanel::GamesTitleScroll(float dt) {
    Menu::GamesView& v = view.games;
    Target at{};
    if (view.tab == Menu::Tab::Games && view.open_menu == Id::None) {
        at = v.focus.shown ? Menu::GamesFocused(model, view) : view.hover;
    }
    if (at.id == Id::GameOptions) {
        at.id = Id::GameTile;
    }
    games_pointed_s = at == games_pointed ? games_pointed_s + dt : 0.0f;
    games_pointed = at;
    v.title_scroll = 0.0f;
    for (const auto& [index, overflow] : layout.cut_titles) {
        if (at == Target{Id::GameTile, index}) {
            v.title_scroll = Menu::TitleScroll(games_pointed_s, overflow);
        }
    }
}

bool MenuPanel::GamesInput(const Input::InputFrame& in, bool enabled, bool on_panel, float x,
                           float y, bool a_edge, Host& host) {
    namespace Focus = Menu::Focus;
    Menu::GamesView& v = view.games;
    // Another list, chip, sort or search: the focus stays on its game
    if (!(model.games == games_seen) || v.chip != games_view_seen.chip ||
        v.sort != games_view_seen.sort) {
        Menu::GamesChanged(model.games, v);
        if (v.chip != games_view_seen.chip || v.sort != games_view_seen.sort ||
            model.games.search != games_seen.search) {
            view.scroll[static_cast<std::size_t>(Menu::Tab::Games)] = 0.0f;
        }
        games_seen = model.games;
        games_view_seen = v;
    }
    enabled = enabled && view.tab == Menu::Tab::Games &&
              model.notice.kind == Menu::ModsDialogKind::None;
    const bool x_edge = enabled && in.x && !games_x_down;
    games_x_down = in.x;
    const Focus::Dir dpad = !enabled        ? Focus::Dir::None
                            : in.dpad_up    ? Focus::Dir::Up
                            : in.dpad_down  ? Focus::Dir::Down
                            : in.dpad_left  ? Focus::Dir::Left
                            : in.dpad_right ? Focus::Dir::Right
                                            : Focus::Dir::None;
    const Focus::Dir dir = games_dir.Update(enabled, dpad, in.hand[0].stick.x, in.hand[0].stick.y,
                                            in.time_ns);
    if (!enabled) {
        return false;
    }
    if (dir != Focus::Dir::None) {
        Menu::GamesMove(dir, model, view, layout);
        games_x = x;
        games_y = y;
        games_shown = on_panel;
        return false;
    }
    if (!v.focus.shown) {
        return false;
    }
    // The beam moved, or came onto the panel: it points again
    constexpr float kMoved = 16.0f; // dp, over a hand's trembling
    if (on_panel && (!games_shown || std::hypot(x - games_x, y - games_y) > kMoved)) {
        v.focus.shown = false;
        return false;
    }
    if (!on_panel) {
        games_shown = false;
    }
    if (x_edge && model.games.list == layout.games && view.open_menu == Id::None) { // Options
        if (const Target t = Menu::GamesFocused(model, view); t.id == Id::GameTile) {
            Click({Id::GameOptions, t.index}, host);
        }
        return a_edge;
    }
    if (!a_edge || model.games.list != layout.games) {
        return a_edge;
    }
    const Target t = Menu::GamesFocused(model, view);
    if (t.id != Id::None) {
        Click(t, host);
    }
    return true;
}

void MenuPanel::Frame(const FrameInfo& info, const Input::InputFrame& in, bool have_input,
                      Host& host, std::vector<Quad>& layers, std::optional<XrPosef>& cursor) {
    if (!open) {
        return;
    }
    const XrTime now = info.display_time;
    const float dt =
        last_time ? std::min(0.1f, static_cast<float>(now - last_time) * 1e-9f) : 0.0f;
    last_time = now;
    chain.Poll();
    BuildModel(host);
    if (model.game_title != cheats_other_game) {
        // AzaharFrame scroll: another game: its own For Another Version section (closed at first)
        cheats_other_game = model.game_title;
        const auto it = cheats_other_open.find(cheats_other_game);
        view.cheats_other_open = it != cheats_other_open.end() && it->second;
        const auto git = cheats_toggled_groups.find(cheats_other_game);
        view.cheats_toggled_groups =
            git != cheats_toggled_groups.end() ? git->second : std::set<std::string>{};
    }

    // ---- The beams ----
    const Input::PanelQuad quad{ToInput(pose), width_m, Height(), true};
    std::array<Input::QuadHit, 2> hit{};
    std::array<bool, 2> edge{};
    for (int h = 0; h < Input::kNumHands; h++) {
        const auto& hand = in.hand[static_cast<std::size_t>(h)];
        const bool down = have_input && hand.trigger > (trigger_down[h] ? kLetGo : kPress);
        edge[h] = down && !trigger_down[h];
        trigger_down[h] = down;
        if (have_input && hand.active) {
            hit[h] = Input::IntersectQuad(Input::RayFromPose(hand.aim), quad);
        }
        if (edge[h] && hit[h].in_bounds) {
            active_hand = h;
        }
    }
    int p = -1;
    if (press_hand >= 0) {
        p = press_hand;
    } else if (hit[active_hand].in_bounds) {
        p = active_hand;
    } else if (hit[1 - active_hand].in_bounds) {
        p = 1 - active_hand;
    }
    Target hover{};
    float x = 0.0f, y = 0.0f;
    if (p >= 0 && hit[p].on_plane) {
        x = hit[p].u * Menu::kPanelW;
        y = hit[p].v * Menu::kPanelH;
        if (hit[p].in_bounds) {
            hover = layout.HitTest(x, y);
            Input::Posef dot = ToInput(pose);
            dot.position = hit[p].point_world;
            cursor = ToXr(dot);
        }
    }
    // A (right controller) clicks too, for the hand that points.
    const bool a = have_input && in.a;
    const bool listening = remap.Listening() >= 0; // AzaharFrame remap: A is then a button to map
    bool a_edge = a && !a_down && !listening;
    a_down = a;
    const bool b = have_input && in.b;
    const bool b_edge = b && !b_down;
    b_down = b;

    if (remap.Editing()) {
        EditInput(in, have_input, dt, host); // AzaharFrame remap
    }

    // ---- The Games tab's focus ---- (AzaharVR)
    if (GamesInput(in, have_input && press_hand < 0, p >= 0 && hit[p].in_bounds, x, y, a_edge,
                   host)) {
        a_edge = false;
    }
    if (view.games.focus.shown && view.tab == Menu::Tab::Games) {
        hover = {}; // one or the other
    }

    // ---- Press, drag, release ----
    // AzaharFrame scroll: the list of the tab shown; another tab (or a click that moved it)
    // stops a fling and a stick's build-up.
    const auto list_scroll = [this]() -> float& {
        return Menu::ShownScroll(view, ZipShown(model, view));
    };
    if (view.tab != scroll_tab || list_scroll() != scroll_seen) {
        scroll_tab = view.tab;
        list_drag.Stop();
        stick_scroll.Reset();
    }
    const bool can_scroll =
        layout.max_scroll > 0.0f && !layout.scroll_locked && view.open_menu == Id::None;
    const bool press_edge = press_hand < 0 && p >= 0 && (edge[p] || a_edge);
    if (press_edge) {
        list_drag.Stop(); // a press catches a coasting list
    }
    // AzaharFrame scroll: a press in the list's empty space can drag it too
    const bool on_list = press_edge && can_scroll && layout.bar.Valid() && hit[p].in_bounds &&
                         layout.bar.list.Contains(x, y);
    if (press_edge && hover.id == Id::Scrollbar && can_scroll && layout.bar.Valid()) {
        // AzaharFrame scroll: the thumb held (it follows the beam), or the track paged
        press_hand = p;
        view.pressed = hover;
        list_scroll() = bar_press.Begin(layout.bar, list_scroll(), y);
    } else if (press_edge && ((hover.id != Id::None && hover.id != Id::Scrollbar) || on_list)) {
        press_hand = p;
        view.pressed = hover;
        press_s = 0.0f;
        list_drag.Press(y, list_scroll(), press_s); // a press that moves scrolls the list
        if (Menu::SliderFor(hover.id).max > 1.0f && hover.index != Menu::kLabelIndex &&
            view.open_menu == Id::None) {
            view.dragging = hover.id;
        }
    }
    if (press_hand >= 0) {
        press_s += dt;
        if (bar_press.Active()) {
            if (p == press_hand && hit[p].on_plane && layout.bar.Valid()) {
                list_scroll() = bar_press.Update(layout.bar, list_scroll(), y, dt);
            }
        } else if (view.dragging != Id::None) {
            const float t = layout.SliderAt(view.dragging, x);
            if (t >= 0.0f) {
                view.drag_t = t;
                if (view.dragging == Id::ScreenGap) { // the screen moves while it is dragged
                    const int at = static_cast<int>(std::lround(t * 20.0f));
                    if (at != model.screen_gap) {
                        SetSetting(Id::ScreenGap, at, host);
                        model.screen_gap = at;
                    }
                } else if (view.dragging == Id::PrimaryScreenSize) {
                    const Menu::SliderRange sr = Menu::SliderFor(Id::PrimaryScreenSize);
                    const int at = static_cast<int>(std::clamp(
                        sr.min + std::round(t * (sr.max - sr.min) / sr.step) * sr.step, sr.min,
                        sr.max));
                    if (at != model.primary_screen_size) {
                        SetSetting(Id::PrimaryScreenSize, at, host);
                        model.primary_screen_size = at;
                    }
                } else if (view.dragging == Id::SecondaryScreenSize) {
                    const Menu::SliderRange sr = Menu::SliderFor(Id::SecondaryScreenSize);
                    const int at = static_cast<int>(std::clamp(
                        sr.min + std::round(t * (sr.max - sr.min) / sr.step) * sr.step, sr.min,
                        sr.max));
                    if (at != model.secondary_screen_size) {
                        SetSetting(Id::SecondaryScreenSize, at, host);
                        model.secondary_screen_size = at;
                    }
                }
            }
        } else if (can_scroll && p == press_hand && hit[p].on_plane) {
            // Dragged past the slop: the list follows the beam and nothing is clicked.
            float s = list_scroll();
            if (list_drag.Move(y, press_s, s, layout.max_scroll)) {
                list_scroll() = s;
                view.pressed = {};
            }
        }
        const bool let_go = !trigger_down[press_hand] && !a_down; // both let go
        if (let_go) {
            if (bar_press.Active()) {
                bar_press.End();
            } else if (list_drag.Dragging()) {
                // Let go while moving, it coasts on (no snapping to a row).
            } else if (view.dragging != Id::None) {
                const Menu::SliderRange r = Menu::SliderFor(view.dragging);
                const float value =
                    r.min + std::round(view.drag_t * (r.max - r.min) / r.step) * r.step;
                SetSetting(view.dragging, static_cast<int>(value), host);
                view.dragging = Id::None;
            } else if (view.pressed.id != Id::None && hover == view.pressed) {
                Click(hover, host);
            } else if (view.open_menu != Id::None && hover.id == Id::None) {
                view.open_menu = Id::None; // pressed off the menu
            }
            list_drag.Release(press_s);
            view.pressed = {};
            press_hand = -1;
        }
    } else if (p < 0 && (edge[0] || edge[1] || a_edge) && view.open_menu != Id::None) {
        view.open_menu = Id::None; // a click beside the panel closes a drop-down menu
    }
    if (bar_press.Active()) {
        hover = {Id::Scrollbar}; // AzaharFrame scroll: held, it stays wide wherever the beam is
    } else if (list_drag.Dragging()) {
        hover = {}; // no row lights up under a dragging beam
    }
    if (hover != view.hover && hover.id != Id::None && hover.id != Id::Scrollbar) {
        const int64_t now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count();
        if (now_ns - last_hover_sound_ns >= 65'000'000LL) {
            last_hover_sound_ns = now_ns;
            UiSound::Play(UiSound::Cue::Hover);
        }
    }
    view.hover = hover;

    // ---- B: back ----
    if (b_edge && remap.Editing()) {
        // AzaharFrame remap: B stops listening, then leaves Edit Controls
        if (remap.Cancel() == Menu::Remap::Event::None) {
            remap.Done();
        }
    } else if (b_edge) {
        // AzaharFrame texui: the Mods segment's dialog (Cancel), then Install Mods (back).
        // The Textures segment's the same way: its dialog, then Download Packs.
        const bool mods_shown = view.tab == Menu::Tab::Mods &&
                                view.mods_segment == Menu::ModsSegment::Mods;
        const bool textures_shown = view.tab == Menu::Tab::Mods &&
                                    view.mods_segment == Menu::ModsSegment::Textures;
        const bool ctgp7_shown = view.tab == Menu::Tab::Mods && // AzaharFrame ctgp7
                                 view.mods_segment == Menu::ModsSegment::Ctgp7;
        // AzaharFrame zipinstall: Install from Zip's page over the segment it came from
        const auto& zip = model.mods.zip;
        const bool zip_shown = ZipShown(model, view);
        if (view.open_menu != Id::None) {
            view.open_menu = Id::None;
        } else if (model.notice.kind != Menu::ModsDialogKind::None || view.angels_intro) {
            Click({Id::DialogCancel}, host); // drawn over every tab: answered first
        } else if (view.tab == Menu::Tab::Mods && !zip_shown &&
                   Menu::CompatConfirmDialog(model, view).kind != Menu::ModsDialogKind::None) {
            Click({Id::DialogCancel}, host); // AzaharFrame compat: "This May Not Work"
        } else if (zip_shown && zip.dialog.kind != Menu::ModsDialogKind::None) {
            Click({Id::DialogCancel}, host);
        } else if (zip_shown) {
            if (!zip.working) {
                Click({Id::ZipBack}, host);
            }
        } else if (mods_shown && view.requires_ctgp7) { // AzaharFrame ctgp7
            Click({Id::DialogCancel}, host);
        } else if (ctgp7_shown && (model.mods.ctgp7.dialog.kind != Menu::ModsDialogKind::None ||
                                   model.mods.mods.dialog.kind != Menu::ModsDialogKind::None || // AzaharFrame ctgp7b
                                   !view.open_link.empty())) {
            Click({Id::DialogCancel}, host);
        } else if (mods_shown && (model.mods.mods.dialog.kind != Menu::ModsDialogKind::None ||
                                  !view.open_link.empty())) {
            Click({Id::DialogCancel}, host);
        } else if (view.tab == Menu::Tab::Mods && // AzaharFrame kiufix: Angel's Aim's questions
                   view.mods_segment == Menu::ModsSegment::AngelsAim &&
                   (model.mods.mods.dialog.kind != Menu::ModsDialogKind::None ||
                    !view.open_link.empty())) {
            Click({Id::DialogCancel}, host);
        } else if (textures_shown &&
                   (model.mods.textures.dialog.kind != Menu::ModsDialogKind::None ||
                    !view.open_link.empty())) {
            Click({Id::DialogCancel}, host);
        } else if (view.tab == Menu::Tab::Mods && // AzaharFrame kiuaim: a group's page, More
                   view.mods_segment == Menu::ModsSegment::AngelsAim &&
                   Menu::AimPageBack(model, view)) {
        } else if (mods_shown && view.mods_page == Menu::ModsPage::Install) {
            Click({Id::ModsBack}, host);
        } else if (textures_shown && view.textures_page == Menu::TexturesPage::Download) {
            Click({Id::TexturesBack}, host);
        } else if (textures_shown && view.textures_page == Menu::TexturesPage::Parts) {
            Click({Id::PartsBack}, host); // AzaharFrame texparts
        } else if (view.tab == Menu::Tab::Homebrew && !model.homebrew.dialog.id.empty()) {
            Click({Id::HomebrewDialogCancel}, host); // AzaharFrame emhb: Uninstall's dialog
        } else if (view.page != Menu::Page::Tabs) {
            view.page = Menu::Page::Tabs;
        } else if (view.tab == Menu::Tab::Games && !model.games.search.empty() &&
                   model.notice.kind == Menu::ModsDialogKind::None) { // AzaharVR
            SetGamesSearch({});
        } else {
            LOG_INFO(Frontend, "xr: in-game menu: B continues the game");
            Click({Id::Continue}, host);
        }
    }

    // ---- Sticks: scroll the list (AzaharFrame scroll: menu/list_scroll.h) ----
    float sy = 0.0f;
    if (have_input) {
        for (const auto& hand : in.hand) {
            if (view.tab == Menu::Tab::Games && &hand == &in.hand[0]) {
                continue; // AzaharVR: the left one moves its focus
            }
            if (std::fabs(hand.stick.y) > std::fabs(sy)) {
                sy = hand.stick.y;
            }
        }
    }
    {
        // Either stick; the further it is pushed the faster, and held over it speeds up. A
        // held thumb or a dragged list has the scroll to itself; let go, the stick stops it.
        float& s = list_scroll();
        // (a page just opened or left isn't drawn yet: its list's end isn't known)
        const bool drawn =
            !Menu::GraphicsRowsBehindPages() || view.tab != Menu::Tab::Settings ||
            (layout_page == view.page && layout_browser == ZipShown(model, view));
        const bool can = drawn && layout.max_scroll > 0.0f && !layout.scroll_locked &&
                         view.open_menu == Id::None && !bar_press.Active() &&
                         !list_drag.Dragging();
        if (can) {
            const float view_h = layout.bar.Valid() ? layout.bar.list.H() : Menu::kPanelH * 0.6f;
            s = stick_scroll.Update(sy, dt, s, layout.max_scroll, view_h, layout.scroll_step);
            if (stick_scroll.Active()) {
                list_drag.Stop();
            }
            s = list_drag.Coast(s, layout.max_scroll, dt);
        } else {
            stick_scroll.Reset();
            if (layout.scroll_locked || view.open_menu != Id::None) {
                list_drag.Stop();
            }
        }
        if (drawn) {
            s = std::clamp(s, 0.0f, layout.max_scroll);
        }
        if (view.tab == Menu::Tab::Games && can && !stick_scroll.Active() &&
            !list_drag.Flinging() && press_hand < 0) { // AzaharVR: rests on a row's edge
            const float rest_at = Menu::GamesRestScroll(s, layout.max_scroll);
            s += (rest_at - s) * std::min(1.0f, dt * 14.0f);
            if (std::fabs(rest_at - s) < 0.5f) {
                s = rest_at;
            }
        }
        scroll_seen = s;
    }

    // ---- The tooltip: a beam resting on a setting ----
    const Target rests = view.tab == Menu::Tab::Games && view.games.focus.shown
                             ? Menu::GamesFocused(model, view) // AzaharVR: its focus rests too
                             : hover;
    const Id rest = rests.id;
    const bool indexed = rest == Id::GameTile || rest == Id::GameOptions || // AzaharVR
                         rest == Id::ModVersion || rest == Id::ModNote || rest == Id::PackNote ||
                         rest == Id::ModCompat || rest == Id::PackCompat || // AzaharFrame compat
                         rest == Id::PartUp || rest == Id::PartDown ||      // AzaharFrame texparts
                         rest == Id::LayerUp || rest == Id::LayerDown ||    // AzaharFrame texlayers
                         rest == Id::UseGlobal || // AzaharFrame useglobal: which row's chip
                         rest == Id::Scope ||     // AzaharFrame reticle: Per-Game's count
                         Menu::HasOptionTips(rest); // AzaharFrame xfergpu: a choice's own
    const int rest_idx = indexed ? rests.index : -1; // AzaharFrame modcat, modcat2
    if (rest != rest_id || rest_idx != rest_index) {
        rest_id = rest;
        rest_index = rest_idx;
        rest_s = 0.0f;
        view.tooltip = Id::None;
        view.tooltip_index = -1;
    } else if (rest != Id::None && view.pressed.id == Id::None) {
        rest_s += dt;
        const auto& offers = model.mods.mods.available;
        const auto& packs = model.mods.textures.downloads;
        const auto at_offer = [&](int i) -> const Menu::ModOffer* {
            return i >= 0 && i < static_cast<int>(offers.size()) ? &offers[static_cast<std::size_t>(i)] : nullptr;
        };
        bool row_text = false; // AzaharFrame modcat2: the chip's tooltip, a row's notes
        if (rest == Id::GameTile || rest == Id::GameOptions) { // AzaharVR: GameTooltip, "" shows none
            row_text = true;
        } else if (rest == Id::ModVersion) {
            row_text = at_offer(rest_idx) && !at_offer(rest_idx)->version_tip.empty();
        } else if (rest == Id::ModNote) {
            row_text = at_offer(rest_idx) && (!at_offer(rest_idx)->notes.empty() ||
                                              !at_offer(rest_idx)->mismatch_reason.empty());
        } else if (rest == Id::PackNote || rest == Id::PackCompat) {
            row_text = rest_idx >= 0 && rest_idx < static_cast<int>(packs.size()) &&
                       (rest == Id::PackNote ? !packs[static_cast<std::size_t>(rest_idx)].notes.empty() ||
                                                   !packs[static_cast<std::size_t>(rest_idx)].mismatch_reason.empty()
                                             : !packs[static_cast<std::size_t>(rest_idx)].mismatch_reason.empty());
        } else if (rest == Id::ModCompat) { // AzaharFrame compat
            row_text = at_offer(rest_idx) && !at_offer(rest_idx)->mismatch_reason.empty();
        } else if (rest == Id::PartUp || rest == Id::PartDown || // AzaharFrame texparts
                   rest == Id::LayerUp || rest == Id::LayerDown || // AzaharFrame texlayers
                   rest == Id::UseGlobal) { // AzaharFrame useglobal: "Use Global Value"
            // Move Up, Move Down
            row_text = true;
        } else if (rest == Id::Scope) { // AzaharFrame reticle: Per-Game, while picked
            row_text = rest_idx == 1 && model.scope == 1 &&
                       model.locked[static_cast<std::size_t>(Id::Scope)] == Lock::None;
        } else if (Menu::HasOptionTips(rest)) { // AzaharFrame xfergpu: a segment, or the label
            row_text = rest_idx >= 0 ? !Menu::ExplainOption(rest, rest_idx).empty()
                                     : !Menu::ExplainFor(rest).empty();
        }
        const bool has_text =
            row_text || (!indexed && !Menu::ExplainFor(rest).empty()) ||
            model.locked[static_cast<std::size_t>(rest)] != Lock::None;
        if (rest_s >= kTooltipRest && has_text) {
            view.tooltip = rest;
            view.tooltip_index = rest_idx;
        }
    }
    if (view.pressed.id != Id::None) {
        view.tooltip = Id::None;
        view.tooltip_index = -1;
    }

    view.remap = remap.View();
    GamesTitleScroll(dt); // AzaharVR

    // ---- A redraw when anything changed; the newest drawing to the swapchain ----
    if (chain.Valid() && (!posted_any || !(model == posted_model) || !(view == posted_view) ||
                          (view.tab == Menu::Tab::Controls && shared->art_ready.exchange(false)))) {
        posted_any = true;
        posted_model = model;
        posted_view = view;
        {
            std::scoped_lock lock{shared->mutex};
            shared->job = true;
            shared->job_seq = ++posted;
            shared->job_model = model;
            shared->job_view = view;
        }
        shared->cv.notify_one();
    }
    {
        std::scoped_lock lock{shared->mutex};
        if (shared->done_seq != uploaded && !shared->pixels.empty() && chain.Valid()) {
            uploaded = shared->done_seq;
            chain.Upload(reinterpret_cast<const uint8_t*>(shared->pixels.data()));
            layout = shared->layout;
            layout_page = shared->layout_page;
            layout_browser = shared->layout_browser;
            stale_uploaded = true; // AzaharFrame kbd
        }
    }
    if (stale && stale_uploaded && !chain.Busy()) {
        stale = false; // AzaharFrame kbd: the keyboard's pixels are gone
    }
    if (chain.HasImage() && info.should_render && !stale) {
        Quad q;
        q.swapchain = chain.Handle();
        q.image_rect = {{0, 0}, {kTexW, kTexH}};
        q.pose = pose;
        q.size = {width_m, Height()};
        q.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        layers.push_back(q);
    }
}

void MenuPanel::Worker() {
    Menu::Kit kit(kPxPerDp);
    Menu::TabMenu menu;
    Vis::MenuDiagramArt art;
    bool art_tried = false;
    Vis::HelpBindings bindings_drawn;
    bool face_drawn = true;
    int pc_faces_drawn = 0; // AzaharVR
    auto console_drawn = Common::AltCore::CoreKind::N3DS;
    Vis::HelpDiagram diagram;
    bool have_diagram = false;
    // AzaharVR pchelp: the controllers drawn for and the drawings' (made again when the
    // controllers change); without drawings the help's rows as text (PC builds,
    // MenuModel::controls_text_rows).
    auto scheme_drawn = Input::ControllerScheme::Frame;
    auto art_scheme = Input::ControllerScheme::Frame;
    bool art_ok = false;
    Vis::HelpPage text_page;
    menu.SetDiagram([&](Menu::Kit& k, const Menu::Rect& area, int page) {
        if (!have_diagram || !art_tried || art_scheme != scheme_drawn) {
            return; // the drawings of these controllers are still to come
        }
        const bool force_picture =
            Vis::ForceControlsPicture() && Vis::ControlsPictureFor(scheme_drawn) != nullptr;
        if (art_ok && !force_picture) {
            Vis::DrawMenuDiagram(k, area, diagram, static_cast<Vis::DiagramPageId>(page), art);
        } else if (const Vis::ControlsPicture* picture = Vis::ControlsPictureFor(scheme_drawn);
                   page == 0 && picture != nullptr) {
            // AzaharVR ctlpng: no models of these controllers: the README's picture of them
            Vis::DrawControlsPicture(k, area, *picture);
        } else if (Common::FrameProduct::kHasControllerSchemes) {
            DrawMenuHelpRows(k, area, page == 0 ? text_page.game : text_page.window);
        }
    });
    frame_xr::ui::Canvas canvas;
    while (true) {
        Menu::MenuModel m;
        Menu::MenuView v;
        uint64_t seq;
        {
            std::unique_lock lock{shared->mutex};
            shared->cv.wait(lock, [this] { return shared->quit || shared->job; });
            if (shared->quit) {
                return;
            }
            shared->job = false;
            seq = shared->job_seq;
            m = shared->job_model;
            v = shared->job_view;
        }
        if (v.tab == Menu::Tab::Controls) {
            // The diagram's labels follow the controls profile and Face Buttons.
            const Vis::HelpBindings bindings = Vis::CurrentHelpBindings();
            const bool face = m.face_buttons == 0;
            const int pc_faces = m.pc_face_buttons; // AzaharVR: Quest, XR Elite, Index
            const auto scheme = static_cast<Input::ControllerScheme>(m.controls_scheme);
            const bool same = bindings.buttons == bindings_drawn.buttons &&
                              bindings.analogs == bindings_drawn.analogs &&
                              bindings.valid == bindings_drawn.valid;
            if (!have_diagram || !same || face != face_drawn || pc_faces != pc_faces_drawn ||
                m.core.kind != console_drawn || scheme != scheme_drawn) {
                const Vis::HelpContext ctx{.face_by_position = face,
                                           .pc_faces = pc_faces,
                                           .in_menu = true,
                                           .game_running = true,
                                           .console = m.core.kind,
                                           .scheme = scheme};
                diagram = Vis::BuildHelpDiagram(bindings, ctx);
                text_page = Vis::BuildHelp(bindings, ctx); // for no drawings

                console_drawn = m.core.kind;
                bindings_drawn = bindings;
                face_drawn = face;
                pc_faces_drawn = pc_faces;
                scheme_drawn = scheme;
                have_diagram = true;
            }
        }
        const auto t0 = std::chrono::steady_clock::now();
        canvas.Init(kTexW, kTexH);
        kit.Begin(canvas);
        menu.Draw(kit, m, v);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - t0)
                            .count();
        {
            std::scoped_lock lock{shared->mutex};
            shared->pixels.swap(canvas.px);
            shared->layout = menu.Layout();
            shared->layout_page = v.page;
            shared->layout_browser = ZipShown(m, v);
            shared->done_seq = seq;
        }
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOG_INFO(Frontend, "xr: in-game menu: first drawing in {} ms", ms);
        }
        // The Controls tab's drawings after the first drawing (a few hundred ms). AzaharVR
        // pchelp: of the controllers in use (lane/pc-diagrams' MakeSchemeMenuDiagramArt), made
        // again when they change.
        if (const auto want = static_cast<Input::ControllerScheme>(m.controls_scheme);
            !art_tried || want != art_scheme) {
            art_tried = true;
            art_scheme = want;
            std::string error;
            if (auto made = Vis::MakeSchemeMenuDiagramArt(want, kPxPerDp * 0.6f, &error)) {
                art = std::move(*made);
                art_ok = true;
            } else {
                art = {};
                art_ok = false;
                LOG_WARNING(Frontend, "xr: in-game menu: no controller drawings ({}): {}",
                            Input::SchemeTable(want).name, error);
            }
            shared->art_ok.store(art_ok, std::memory_order_relaxed);
            shared->art_for.store(static_cast<int>(want), std::memory_order_release);
            shared->art_ready = true;
        }
    }
}

} // namespace FrameXr
