// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_xr/menu/core_rows.h"

#include <bit>

#include "frame_xr/menu/tab_menu.h"

namespace FrameXr::Menu {

namespace {

using Common::AltCore::DriverName;
using Common::AltCore::DriverOption;

enum class Need {
    Any,
    Bottom, ///< a Secondary Screen now
    Touch,
    Gyro,
    Stereo,
    Flat,
    Bfi,
    DynamicResolution,
    InternalResolution,
    TextureFilter,
    Autosave,
    // Rows a 3DS game never has
    ConsoleGroup, ///< any of the Console section's rows
    SolarSensor,
    ConsoleMode,
    DsTouch,
    MicBlow,
    Lid,
    Rotation,
    DsScreens, ///< AzaharVR ds-follow3d: a DS game with both screens
    SaveImport,
    SecondScreen, ///< two choices or more
    EditGame,
    GbaDsGroup,
    PokeDaisyGroup,
    LayerDepth,
    DepthPerScreen,
    HudDepth3D, ///< 3DS or DS (systems with 3D geometry + HUD depth / debug tint)
    AnyDepth,   ///< 3DS, or a core with Layer Depth (3D Convergence)
    PdCompanion, ///< 3DS or DS: PokeDaisy's Companion (its segment shows only for its games)
    PdCompanionFlat, ///< DS only so far: the Companion over the window's Secondary Screen
    GbOnly,     ///< Game Boy / Game Boy Color only (GB Palette)
    GbaOnly,    ///< Game Boy Advance only (Map Layer Split)
    ColorCorr,  ///< GB, GBA, or DS (LCD Colour Correction)
};

struct Rule {
    Id id;
    Need need;
};

constexpr Rule kRules[] = {
    // Position
    {Id::HideBottomScreen, Need::Bottom},
    {Id::GazeDimSecondary, Need::Bottom},
    {Id::GazeDimAmount, Need::Bottom},
    {Id::ScreenLayout, Need::Bottom},
    {Id::ScreenGap, Need::Bottom},
    {Id::WristScreenSize, Need::Bottom}, // AzaharVR
    {Id::WristScreenOpacity, Need::Bottom},
    {Id::WristScreenAngle, Need::Bottom},
    {Id::WristScreenAlong, Need::Bottom},
    {Id::PrimaryScreenSize, Need::Any},
    {Id::SecondaryScreenSize, Need::Bottom},
    {Id::FreeScreenPosition, Need::Any},
    {Id::LockToHead, Need::Any},
    {Id::LockToHeadSmoothing, Need::Any},
    {Id::MoveScreens, Need::Bottom},
    {Id::SwapScreens, Need::Bottom},
    {Id::ScreenCurve, Need::Any},
    {Id::MoveScreensMode, Need::Any}, // AzaharVR (PC schemes: MenuModel::pc_scheme)
    {Id::DsScreenRotation, Need::Rotation},
    // Settings, Console
    {Id::CoreHeader, Need::ConsoleGroup},
    {Id::GbaSolarLevel, Need::SolarSensor},
    {Id::DsConsoleMode, Need::ConsoleMode},
    {Id::SecondScreen, Need::SecondScreen},
    {Id::AllowGameEditing, Need::EditGame},
    {Id::GbaDsHeader, Need::GbaDsGroup},
    {Id::PokeDaisyHeader, Need::PokeDaisyGroup},
    {Id::PokeHudUpscaling, Need::PokeDaisyGroup},
    {Id::Pd3dsCompanion, Need::PdCompanion},
    {Id::Pd3dsCompanionLocation, Need::PdCompanion},
    {Id::PdCompanionFlat, Need::PdCompanionFlat},
    {Id::LayerDepth, Need::LayerDepth},
    {Id::Ds3dDepth, Need::DepthPerScreen},
    {Id::DepthOn, Need::DepthPerScreen},
    {Id::DepthFollows, Need::DepthPerScreen},
    {Id::InvertDepth, Need::LayerDepth},
    {Id::DepthEdges, Need::LayerDepth},
    {Id::StereoStyle, Need::LayerDepth},
    {Id::DominantEye, Need::LayerDepth},
    {Id::DioramaVolume, Need::LayerDepth},
    {Id::DioramaShadows, Need::LayerDepth},
    {Id::DioramaAutoDepth, Need::LayerDepth},
    {Id::HudDepth, Need::HudDepth3D},
    {Id::Convergence, Need::AnyDepth},
    {Id::EyeTrackedConvergence, Need::Stereo},
    {Id::HoloWindow, Need::Stereo},
    {Id::EyeConvergenceSpeed, Need::Stereo},
    {Id::StereoDebugTint, Need::LayerDepth},
    {Id::Shader, Need::Any},
    {Id::BrowseShader, Need::Any},
    {Id::ShaderStrength, Need::Any},
    {Id::CrtCurvature, Need::Any},
    {Id::ShaderSecondary, Need::Any},
    {Id::SuperResolution, Need::Any},
    {Id::SuperResolutionSharpness, Need::Any},
    {Id::MetaSuperResolution, Need::Any},
    {Id::FrameGen, Need::Any},
    {Id::ImportLosslessDll, Need::Any},
    {Id::FrameGenFlow, Need::Any},
    {Id::OptimizePreset, Need::Any},
    {Id::DioramaShader, Need::ColorCorr},
    {Id::ColorCorrection, Need::ColorCorr},
    {Id::GbPalette, Need::GbOnly},
    {Id::GbaMapSplit, Need::GbaOnly},
    {Id::CustomLayers, Need::GbaOnly},
    {Id::LayerBackground1, Need::GbaOnly},
    {Id::LayerBackground2, Need::GbaOnly},
    {Id::LayerBackground3, Need::GbaOnly},
    {Id::LayerBackground4, Need::GbaOnly},
    {Id::LayerSprites, Need::GbaOnly},
    {Id::SeeThroughSky, Need::Any}, // AzaharVR passthrough: Graphics (3DS; else under Layer Depth)
    {Id::DsTouchEnabled, Need::DsTouch},
    {Id::DsPrimaryScreen, Need::DsScreens}, // AzaharVR ds-follow3d
    {Id::DsMicBlow, Need::MicBlow},
    {Id::DsLidToggle, Need::Lid},
    {Id::ImportSave, Need::SaveImport},
    // Settings, General
    {Id::Background, Need::Any},
    {Id::MenuPausesGame, Need::Any}, // AzaharVR
    {Id::MenuSounds, Need::Any},
    {Id::WindowScale, Need::Any},
    {Id::FastForwardSpeed, Need::Any},
    {Id::FastForwardAudio, Need::Any},
    {Id::SavesHeader, Need::Autosave},
    {Id::Autosave, Need::Autosave},
    {Id::AutosaveEvery, Need::Autosave},
    {Id::AutosaveKeep, Need::Autosave},
    {Id::AutosaveCard, Need::Autosave}, // Load State's
    {Id::GamesHeader, Need::Any},       // the covers' rows, while there is a Games tab
    {Id::DownloadGameCovers, Need::Any},
    {Id::DownloadThumbnails, Need::Any},
    {Id::CoversRomM, Need::Any},
    {Id::CoversGridKey, Need::Any},
    {Id::MoreSettings, Need::Any},
    {Id::SwitchToFlat, Need::Flat}, // Main's
    {Id::HelpHeader, Need::Any},
    {Id::ReportProblem, Need::Any},
    {Id::AboutApp, Need::Any},
    // Settings, Graphics
    {Id::Depth3d, Need::Stereo},
    {Id::InternalResolution, Need::InternalResolution},
    {Id::DynamicResolution, Need::DynamicResolution},
    {Id::TextureFilter, Need::TextureFilter},
    {Id::ExperimentalHeader, Need::Any}, // gone while it has no row under it
    {Id::MotionClarityNormal, Need::Bfi},
    {Id::MatchBottomNormal, Need::Bfi},
    // Controls
    {Id::FaceButtons, Need::Any},
    {Id::PcFaceButtons, Need::Any}, // AzaharVR
    {Id::ControllerType, Need::Any}, // AzaharVR pchelp (PC builds: MenuModel::controller_type_row)
    {Id::ShowControllers, Need::Any},
    {Id::ControllersInFront, Need::Any},
    {Id::MotionControls, Need::Gyro},
    {Id::TouchpadTouch, Need::Touch},
    {Id::TouchpadSide, Need::Touch}, // AzaharVR input
    {Id::TouchpadTouchLeft, Need::Touch},
    {Id::PointerDot, Need::Touch},
    {Id::BottomScreenReticle, Need::Touch},
    {Id::ReticleSpeed, Need::Touch},
    {Id::ReticleAtEdge, Need::Touch},
    {Id::ReticleCenter, Need::Touch},
    {Id::ReticleStick, Need::Touch},
    {Id::ReticleEdgeCStick, Need::Touch},
    {Id::GyroAim, Need::Gyro},
    {Id::GyroSensitivity, Need::Gyro},
};

constexpr bool ForOthersOnly(Need need) {
    return need >= Need::ConsoleGroup && need != Need::HudDepth3D && need != Need::AnyDepth &&
           need != Need::PdCompanion;
}

bool Has(Need need, const CoreCaps& core) {
    switch (need) {
    case Need::Any:
        return true;
    case Need::Bottom:
        return core.screens.has_bottom;
    case Need::Touch:
        return core.has_touch;
    case Need::DsTouch:
        return core.has_touch && Common::AltCore::IsDs(core.kind);
    case Need::Gyro:
        return core.has_gyro;
    case Need::Stereo:
        return core.has_stereo_3d;
    case Need::Flat:
        return core.has_flat_mode;
    case Need::Bfi:
        return core.has_bfi;
    case Need::DynamicResolution:
        return core.has_dynamic_resolution;
    case Need::InternalResolution:
        return core.has_internal_resolution;
    case Need::TextureFilter:
        return core.has_texture_filter;
    case Need::Autosave:
        return kAltAutosave;
    case Need::ConsoleGroup:
        return core.has_solar_sensor || core.has_dsi_mode || Has(Need::DsTouch, core) ||
               Has(Need::DsScreens, core) ||
               core.has_mic_blow || core.has_lid_close || core.has_save_import ||
               Has(Need::SecondScreen, core) || core.can_edit_game ||
               core.driver_options != 0;
    case Need::SolarSensor:
        return core.has_solar_sensor;
    case Need::ConsoleMode:
        return core.has_dsi_mode;
    case Need::MicBlow:
        return core.has_mic_blow;
    case Need::Lid:
        return core.has_lid_close;
    case Need::Rotation:
        return core.has_screen_rotation;
    case Need::DsScreens:
        return Common::AltCore::IsDs(core.kind) && core.screens.has_bottom;
    case Need::SaveImport:
        return core.has_save_import;
    case Need::SecondScreen:
        return std::popcount(core.second_screen_choices) >= 2;
    case Need::EditGame:
        return core.can_edit_game;
    case Need::GbaDsGroup:
        return core.driver == DriverName::GbaDs && core.driver_options != 0;
    case Need::PokeDaisyGroup:
        return core.driver == DriverName::PokeDaisy && core.driver_options != 0;
    case Need::LayerDepth:
        return core.layer_depth;
    case Need::DepthPerScreen:
        return core.layer_depth && core.depth_per_screen;
    case Need::HudDepth3D:
        return core.layer_depth && core.depth_per_screen; // 3DS handled via !ForOthersOnly above
    case Need::AnyDepth:
        return core.layer_depth; // 3DS handled via !ForOthersOnly above
    case Need::GbOnly:
        return core.kind == Common::AltCore::CoreKind::GB;
    case Need::GbaOnly:
        return core.kind == Common::AltCore::CoreKind::GBA;
    case Need::ColorCorr:
        return !Is3ds(core);
    case Need::PdCompanion: // 3DS handled via !ForOthersOnly above
    case Need::PdCompanionFlat:
        return Common::AltCore::IsDs(core.kind);
    }
    return false;
}

} // namespace

static_assert(static_cast<int>(Id::QuickMenuStyle) - static_cast<int>(Id::RotatePages) + 1 ==
              static_cast<int>(DriverOption::Count));

std::optional<DriverOption> OptionOf(Id id) {
    const int at = static_cast<int>(id) - static_cast<int>(Id::RotatePages);
    if (at < 0 || at >= static_cast<int>(DriverOption::Count)) {
        return std::nullopt;
    }
    return static_cast<DriverOption>(at);
}

bool RowApplies(Id id, const CoreCaps& core) {
    if (const auto option = OptionOf(id)) {
        return !Is3ds(core) && (core.driver_options & DriverOptionBit(*option)) != 0;
    }
    for (const Rule& rule : kRules) {
        if (rule.id == id) {
            return Is3ds(core) ? !ForOthersOnly(rule.need) : Has(rule.need, core);
        }
    }
    return Is3ds(core);
}

namespace {
bool g_graphics_pages = true;
} // namespace

bool GraphicsRowsBehindPages() {
    return g_graphics_pages;
}

void SetGraphicsRowsBehindPages(bool on) {
    g_graphics_pages = on;
}

Id RowBehind(Id id, const CoreCaps&) {
    switch (id) {
    // A 3DS game's, then a DS, GBA or Game Boy game's layers
    case Id::HoloWindow:
    case Id::HudDepth:
    case Id::Convergence:
    case Id::EyeTrackedConvergence:
    case Id::EyeConvergenceSpeed:
    case Id::CameraZoom:
    case Id::SeeThroughSky:
    case Id::Ds3dDepth:
    case Id::DepthOn:
    case Id::DepthFollows:
    case Id::DominantEye:
    case Id::DioramaVolume:
    case Id::DioramaShadows:
    case Id::DioramaAutoDepth:
    case Id::GbaMapSplit:
    case Id::InvertDepth:
    case Id::DepthEdges:
    case Id::StereoDebugTint:
    case Id::CustomLayers:
    case Id::LayerBackground1:
    case Id::LayerBackground2:
    case Id::LayerBackground3:
    case Id::LayerBackground4:
    case Id::LayerSprites:
        return Id::More3dSettings;
    case Id::TextureFilter:
    case Id::SuperResolution:
    case Id::SuperResolutionSharpness:
    case Id::MetaSuperResolution:
    case Id::GbPalette:
    case Id::ColorCorrection:
        return Id::PictureSettings;
    case Id::DynamicResolution:
    case Id::RefreshRate:
    case Id::OptimizePreset:
    case Id::FrameGen:
    case Id::ImportLosslessDll:
    case Id::FrameGenFlow:
    case Id::FoveatedRendering:
    case Id::FoveationInnerRadius:
    case Id::FoveationMiddleRadius:
    case Id::FoveationMiddleRate:
    case Id::FoveationOuterRate:
    case Id::AsyncShaders:
    case Id::AccurateImageCopies:
    case Id::EvenFramePacing:
    case Id::New3dsClock:
    case Id::MotionClarityNormal:
    case Id::MatchBottomNormal:
        return Id::PerformanceSettings;
    default:
        return Id::None;
    }
}

bool TabApplies(Tab tab, const CoreCaps& core) {
    switch (tab) {
    case Tab::Homebrew:
        return Is3ds(core);
    case Tab::Mods: // the other consoles' Cheats
        return Is3ds(core) || core.has_alt_cheats;
    default:
        return true;
    }
}

} // namespace FrameXr::Menu
