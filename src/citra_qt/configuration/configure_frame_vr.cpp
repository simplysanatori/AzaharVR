// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <tuple>
#include <string_view>
#include <utility>
#include <vector>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStringList>
#include <QVBoxLayout>
#include "citra_qt/configuration/configuration_shared.h"
#include "citra_qt/configuration/configure_frame_vr.h"
#include "common/frame_product.h" // AzaharVR pchelp
#include "common/settings.h"
#include "common/stall_telemetry.h"    // AzaharFrame bfidr: the display's rate
#include "frame_xr/bfi_helpers.h"      // AzaharFrame bfidr
#include "frame_xr/immersive_layout.h" // AzaharFrame fov100: the scales' range
#include "frame_xr/immersive_names.h"  // AzaharFrame kiu
#include "frame_xr/input/controller_choice.h" // AzaharVR pchelp
#include "frame_xr/motion_clarity.h"   // AzaharFrame bfidr: UnevenHz
#include "frame_xr/kiu_scan.h"         // AzaharFrame kiurec: IsKidIcarus
#include "frame_xr/menu/name_chip.h"   // AzaharFrame kiurec: kRecommendedChip
#include "frame_xr/render_margin.h"    // AzaharFrame fovaxis
#include "video_core/vr_hud_spacing.h"    // AzaharFrame hudmove

namespace {

QWidget* MakeRow(QWidget* parent, const QString& name, const QString& label_text,
                 const QString& tooltip, std::initializer_list<QWidget*> fields) {
    auto* row = new QWidget(parent);
    row->setObjectName(name); // ConfigurationShared::SetHighlight styles by object name
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* label = new QLabel(label_text, row);
    layout->addWidget(label);
    layout->addStretch();
    for (QWidget* field : fields) {
        field->setParent(row);
        layout->addWidget(field);
    }
    row->setToolTip(tooltip);
    return row;
}

// The "Use global / this application" selector of the fields without a combo box of their own
// (as the Graphics tab's Delay Application Render Thread).
QComboBox* MakeScopeCombo(QWidget* parent) {
    auto* combo = new QComboBox(parent);
    combo->addItem(QObject::tr("Use global"));
    combo->addItem(QObject::tr("Use per-application"));
    return combo;
}

// AzaharFrame curve: the Screen Curve item nearest to `deg` (the combo's order: 0, 15, 30, 45,
// 60, 75, 90 degrees; frame_xr/input/screen_rig.h kCurveStepsDeg).
// AzaharFrame kiu: Horizontal and Vertical Scale (Settings::values.vr_immersive_scale_x and _y)
// are signed percent, -100 to +100 in 5 % steps (frame_xr/immersive_layout.h ScalePercent;
// AzaharFrame fov100, -30 to +30 before). The combo's item n is -100 + n x 5 %, so item 20 is 0 %.
constexpr s32 kScaleStep = FrameXr::Immersive::Layout::kScaleStepPercent;
constexpr s32 kScaleMax = FrameXr::Immersive::Layout::kMaxScalePercent;
int ScaleIndex(s32 percent) {
    const s32 p = std::clamp(percent, -kScaleMax, kScaleMax) + kScaleMax;
    return static_cast<int>((p + kScaleStep / 2) / kScaleStep);
}
s32 ScaleOfIndex(s32 index) {
    return std::clamp(index, 0, 2 * kScaleMax / kScaleStep) * kScaleStep - kScaleMax;
}
QComboBox* MakeScaleCombo(QWidget* parent) {
    auto* combo = new QComboBox(parent);
    for (s32 p = -kScaleMax; p <= kScaleMax; p += kScaleStep) {
        combo->addItem(p > 0 ? QStringLiteral("+%1%").arg(p) : QStringLiteral("%1%").arg(p));
    }
    return combo;
}

// AzaharFrame hudmove: HUD Spacing (Settings::values.vr_immersive_hud_spacing_x and _y), percent
// of the game's own in 1 % steps (video_core/vr_hud_spacing.h); item n is kMinSpacing + n.
int HudIndex(s32 percent) {
    return VideoCore::HudSpacing::ClampSpacing(percent) - VideoCore::HudSpacing::kMinSpacing;
}
s32 HudOfIndex(s32 index) {
    return VideoCore::HudSpacing::ClampSpacing(index + VideoCore::HudSpacing::kMinSpacing);
}
QComboBox* MakeHudCombo(QWidget* parent) {
    auto* combo = new QComboBox(parent);
    for (s32 p = VideoCore::HudSpacing::kMinSpacing; p <= VideoCore::HudSpacing::kMaxSpacing; p++) {
        combo->addItem(QStringLiteral("%1%").arg(p));
    }
    return combo;
}

int CurveIndex(u32 deg) {
    static constexpr int kSteps[] = {0, 15, 30, 45, 60, 75, 90};
    int best = deg == 0 ? 0 : 1;
    for (int i = 1; i < 7; i++) {
        if (std::abs(kSteps[i] - static_cast<int>(deg)) <
            std::abs(kSteps[best] - static_cast<int>(deg))) {
            best = i;
        }
    }
    return best;
}

} // namespace

// AzaharFrame kiurows: every game's list has Angel's Aim; the Aiming rows of Angel's Aim are the
// VR menu's, not this window's. AzaharFrame kiurec: the title id decides the Recommended suffix
// on Angel's Aim, in Kid Icarus: Uprising's own Properties only.
ConfigureFrameVr::ConfigureFrameVr(QWidget* parent, u64 title_id) : QGroupBox(parent) {
    setObjectName(QStringLiteral("frame_vr_group"));
    setTitle(tr("VR"));
    auto* layout = new QVBoxLayout(this);

    hide_bottom_check = new QCheckBox(tr("Hide Secondary Screen"), this);
    hide_bottom_check->setObjectName(QStringLiteral("frame_vr_hide_bottom_check"));
    // AzaharVR: texts that name controls name the controllers in use (Quest, XR Elite and Index
    // ones, or the Steam Frame's).
    const bool pc_controls =
        FrameXr::Input::PcControlsInUse(Settings::values.vr_controller_type.GetValue());
    hide_bottom_check->setToolTip(
        pc_controls
            ? tr("Shows only the Primary Screen in VR. A tap of the left stick click shows or "
                 "hides the Secondary Screen. Takes effect when the game starts.")
            : tr("Shows only the Primary Screen in VR. Press Left Bumper + Right Bumper + View to "
                 "show or hide the Secondary Screen. A tap of Left Stick Click shows or hides it "
                 "too. Takes effect when the game starts."));
    layout->addWidget(hide_bottom_check);

    // Global only. Values 0..1 are Settings::values.vr_face_buttons (frame_xr/input/mapper.h).
    face_combo = new QComboBox(this);
    face_combo->addItem(tr("By Position (Nintendo)"));
    face_combo->addItem(tr("By Label (Xbox)"));
    face_row = MakeRow(
        this, QStringLiteral("frame_vr_face_row"), tr("Face Buttons"),
#ifdef AZAHARVR_PC
        // AzaharVR: PC VR controllers always go by their labels (default_bindings.h).
        tr("How a gamepad's A, B, X and Y buttons map to the 3DS. By Position matches the 3DS "
           "layout. VR controllers always use their labels."),
#else
        tr("How the Frame's A, B, X and Y buttons map to the 3DS. By Position matches the 3DS "
           "layout."),
#endif
        {face_combo});
    layout->addWidget(face_row);

    // AzaharVR pchelp: global only, PC builds only. Values 0..4 are
    // Settings::values.vr_controller_type (frame_xr/input/controller_choice.h).
    if (Common::FrameProduct::kPc) {
        controller_type_combo = new QComboBox(this);
        for (const char* name : FrameXr::Input::kControllerTypeNames) {
            controller_type_combo->addItem(tr(name));
        }
        controller_type_row = MakeRow(this, QStringLiteral("frame_vr_controller_type_row"),
                                      tr(FrameXr::Input::kControllerTypeLabel),
                                      tr(FrameXr::Input::kControllerTypeTip),
                                      {controller_type_combo});
        layout->addWidget(controller_type_row);
    }

    // Global only. Values 0..2 are Settings::values.vr_background (frame_xr/hud.h).
    background_combo = new QComboBox(this);
    background_combo->addItem(tr("Black"));
    background_combo->addItem(tr("Passthrough"));
    background_combo->addItem(tr("Chroma Key")); // AzaharVR passthrough
    background_row = MakeRow(
        this, QStringLiteral("frame_vr_background_row"), tr("Background"),
        tr("What shows behind the screens. Passthrough shows the room, if SteamVR offers it. "
           "The in-game menu has a button for it too."),
        {background_combo});
    layout->addWidget(background_row);
    // AzaharVR passthrough: Key Color (global only, vr_chroma_key_color), while Chroma Key.
    key_color_combo = new QComboBox(this);
    key_color_combo->addItem(tr("Green"));
    key_color_combo->addItem(tr("Blue"));
    key_color_combo->addItem(tr("Magenta"));
    key_color_row = MakeRow(this, QStringLiteral("frame_vr_key_color_row"), tr("Key Colour"),
                            tr("The colour Virtual Desktop or OBS removes to show your room."),
                            {key_color_combo});
    layout->addWidget(key_color_row);
    connect(background_combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        key_color_row->setVisible(Settings::IsConfiguringGlobal() &&
                                  background_combo->currentIndex() == 2);
    });

    // Global only. The items are 100, 150 and 200 % of Settings::values.vr_window_scale; another
    // value in the file shows as the nearest one (citra_qt/frame_mirror.cpp).
    window_scale_combo = new QComboBox(this);
    window_scale_combo->addItem(tr("100%"), 100);
    window_scale_combo->addItem(tr("150%"), 150);
    window_scale_combo->addItem(tr("200%"), 200);
    window_scale_row = MakeRow(
        this, QStringLiteral("frame_vr_window_scale_row"), tr("Window Scale"),
        tr("Larger makes text and buttons bigger and shows less of the window at once. Flat "
           "mode is not affected."),
        {window_scale_combo});
    layout->addWidget(window_scale_row);

    // Values 0..3 are Settings::values.vr_motion_controls (frame_xr/input/motion.h). AzaharFrame
    // kiu: global and per game, as the rows of the VR group (a game's Properties have Use global).
    motion_combo = new QComboBox(this);
    motion_combo->addItem(tr("Off"));
    motion_combo->addItem(tr("Right Controller"));
    motion_combo->addItem(tr("Left Controller"));
    motion_combo->addItem(tr("Headset"));
    motion_row = MakeRow(
        this, QStringLiteral("frame_vr_motion_row"), tr("Motion Controls"),
        tr("Uses a controller or your head as the 3DS's gyroscope and accelerometer, for games "
           "that aim by moving the 3DS. Hold a controller like a 3DS, with its beam pointing "
           "into the screen, or turn and tilt your head. Going from Off to another choice takes "
           "effect the next time VR starts."),
        {motion_combo});
    layout->addWidget(motion_row);

    // AzaharFrame vrvis: the global values (a game's own are set in the in-game menu).
    show_controllers_check = new QCheckBox(tr("Show Controllers"), this);
    show_controllers_check->setObjectName(QStringLiteral("frame_vr_show_controllers_check"));
    show_controllers_check->setToolTip(
        tr("Shows the Steam Frame controllers in VR. They hide when you put them down."));
    layout->addWidget(show_controllers_check);
    // AzaharFrame ctrlfront: the global value. Values 0..3 are
    // Settings::values.vr_controllers_in_front (frame_xr/vis/model_plane.h).
    controllers_in_front_combo = new QComboBox(this);
    controllers_in_front_combo->addItem(tr("Off"));
    controllers_in_front_combo->addItem(tr("Primary"));
    controllers_in_front_combo->addItem(tr("Secondary"));
    controllers_in_front_combo->addItem(tr("Both"));
    controllers_in_front_row = MakeRow(
        this, QStringLiteral("frame_vr_controllers_in_front_row"),
        tr("Controllers in Front of Screen"),
        tr("Shows the controllers in front of a screen when they are nearer to you than it: the "
           "Primary Screen, the Secondary Screen or both. Off: the screens and menus always cover "
           "them."),
        {controllers_in_front_combo});
    layout->addWidget(controllers_in_front_row);
    show_stats_check = new QCheckBox(tr("Show Stats"), this);
    show_stats_check->setObjectName(QStringLiteral("frame_vr_show_stats_check"));
    show_stats_check->setToolTip(
        tr("Shows FPS, speed and frame times in VR. The Stats button above this window "
           "switches it too."));
    layout->addWidget(show_stats_check);
    // AzaharFrame statspos: global only. Values 0..1 are Settings::values.vr_stats_position
    // (frame_xr/vis/stats_place.h).
    stats_position_combo = new QComboBox(this);
    stats_position_combo->addItem(tr("In Front"));
    stats_position_combo->addItem(tr("On Wrist"));
    stats_position_row = MakeRow(this, QStringLiteral("frame_vr_stats_position_row"),
                                 tr("Stats Position"),
                                 tr("Where the stats show: in front of you, or on your left wrist."),
                                 {stats_position_combo});
    layout->addWidget(stats_position_row);
    // AzaharFrame kiu131: global only. Values 0..1 are Settings::values.vr_wrist_side
    // (frame_xr/vis/stats_place.h WristSide): every wrist display.
    wrist_side_combo = new QComboBox(this);
    wrist_side_combo->addItem(tr("Back"));
    wrist_side_combo->addItem(tr("Inside"));
    wrist_side_row = MakeRow(
        this, QStringLiteral("frame_vr_wrist_side_row"), tr("Wrist Side"),
        tr("Where wrist displays sit: on the back of your wrist, or on the inside."),
        {wrist_side_combo});
    layout->addWidget(wrist_side_row);

    // AzaharFrame curve: global only. The items are the steps of Settings::values.vr_screen_curve
    // (frame_xr/input/screen_rig.h kCurveStepsDeg); another value in the file shows as the
    // nearest one.
    curve_combo = new QComboBox(this);
    curve_combo->addItem(tr("Off"), 0);
    curve_combo->addItem(tr("15°"), 15);
    curve_combo->addItem(tr("30°"), 30);
    curve_combo->addItem(tr("45°"), 45);
    curve_combo->addItem(tr("60°"), 60);
    curve_combo->addItem(tr("75°"), 75);
    curve_combo->addItem(tr("90°"), 90);
    curve_row = MakeRow(this, QStringLiteral("frame_vr_curve_row"), tr("Screen Curve"),
                        pc_controls // AzaharVR
                            ? tr("Not in immersive mode. In VR: in Move Screens, grip a screen "
                                 "and push the other stick up or down.")
                            : tr("Not in immersive mode. In VR: grip a screen, D-pad up or down."),
                        {curve_combo});
    layout->addWidget(curve_row);

    // AzaharFrame layout
    screen_layout_combo = new QComboBox(this);
    screen_layout_combo->addItem(tr("Stacked"), 0);
    screen_layout_combo->addItem(tr("Side by Side"), 1);
    screen_layout_combo->addItem(tr("Wrist"), 2); // AzaharVR
    screen_layout_row =
        MakeRow(this, QStringLiteral("frame_vr_screen_layout_row"), tr("Screen Layout"),
                pc_controls // AzaharVR
                    ? tr("Where the smaller screen sits: below the main one, to its right, or on "
                         "your wrist. In VR: click both sticks together.")
                    : tr("Where the smaller screen sits: below the main one, to its right, or on "
                         "your wrist. In VR: hold the left stick click."),
                {screen_layout_combo});
    layout->addWidget(screen_layout_row);

    // Values 0..6 are Settings::values.vr_top_aspect (frame_xr/immersive.h).
    shape_combo = new QComboBox(this);
    shape_combo->addItem(tr("3DS (5:3)"));
    shape_combo->addItem(tr("Widescreen (16:9)"));
    shape_combo->addItem(tr("Ultrawide (21:9)"));
    shape_combo->addItem(tr("Standard (4:3)"));
    shape_combo->addItem(tr("3:2"));
    shape_combo->addItem(tr("16:10"));
    shape_combo->addItem(tr("Automatic")); // AzaharFrame fixes7: 6, frame_xr/auto_shape.h
    shape_row = MakeRow(
        this, QStringLiteral("frame_vr_shape_row"), tr("Aspect Ratio"), // draft: was Screen Shape
        tr("The Primary Screen's aspect ratio in VR, for games or mods that change it. "
           "Automatic follows the game's camera."), // draft
        {shape_combo});
    layout->addWidget(shape_row);

    // Settings::values.vr_immersive_mode (frame_xr/immersive.h). AzaharFrame kiumode: in the
    // names' order, Angel's Aim (stored 4) in every game's list and in Global (AzaharFrame
    // kiurows); the index is FrameXr::Immersive::Names::ModeIndexOf's.
    mode_combo = new QComboBox(this);
    for (const char* choice : FrameXr::Immersive::Names::kModeChoices) {
        QString text = tr(choice);
        // AzaharFrame kiurec: Kid Icarus: Uprising's own Properties: "(Recommended)" after Angel's
        // Aim (European game only; the lightest pattern here: a combo item has no icon; the text is the VR menu
        // badge's kRecommendedChip). Not in other games, not in Global (title id 0).
        if (title_id != 0 && FrameXr::Kiu::IsAngelsAimTitle(title_id) &&
            std::string_view(choice) == FrameXr::Immersive::Names::kModeAngelsAim) {
            text += QStringLiteral(" (%1)").arg(tr(FrameXr::Menu::kRecommendedChip));
        }
        mode_combo->addItem(text);
    }
    mode_row = MakeRow(
        this, QStringLiteral("frame_vr_mode_row"), tr("Immersive Mode"),
        pc_controls // AzaharVR
            ? tr("Wide draws a wider view that stays in the room. Full also moves the game camera "
                 "with your head. Many games show graphical glitches. A tap of the left stick "
                 "click shows the Secondary Screen.")
            : tr("Wide draws a wider view that stays in the room. Full also moves the game camera "
                 "with your head. Many games show graphical glitches. Press Left Bumper + Right "
                 "Bumper + View to show the Secondary Screen."),
        {mode_combo});
    layout->addWidget(mode_row);

    // AzaharFrame vrsize: global only (Settings::values.vr_immersive_offset_x, _y). Grip + D-pad
    // sets it in VR; here it shows, and Reset puts it back.
    offset_label = new QLabel(this);
    offset_reset = new QPushButton(tr("Reset"), this);
    offset_row = MakeRow(
        this, QStringLiteral("frame_vr_offset_row"), tr("Immersive Offset"),
        pc_controls // AzaharVR
            ? tr("Moves the immersive screen a little to fit your lenses, in every game. In VR, "
                 "open Move Screens, hold the immersive screen with a grip and push the other "
                 "stick left or right.")
            : tr("Moves the immersive screen a little to fit your lenses, in every game. In VR, "
                 "hold the immersive screen with a grip and press D-pad left or right."),
        {offset_label, offset_reset});
    layout->addWidget(offset_row);
    connect(offset_reset, &QPushButton::clicked, this, [this] {
        offset_reset_pending = true;
        ShowOffset(0.0f, 0.0f);
    });

    fov_scope = MakeScopeCombo(this);
    fov_spin = new QSpinBox(this);
    fov_spin->setRange(30, 110);
    fov_spin->setSuffix(QStringLiteral("\u00B0"));
    fov_row = MakeRow(this, QStringLiteral("frame_vr_fov_row"), tr("Immersive Game FOV"),
                      tr("The game camera's vertical field of view in degrees. Change it only if a "
                         "mod changes the game's FOV."),
                      {fov_scope, fov_spin});
    layout->addWidget(fov_row);

    // AzaharFrame depth, fovonce: values 0..2 are Settings::values.vr_immersive_match_camera_mode
    // (Off, Set Once, Always), live.
    match_camera_combo = new QComboBox(this);
    match_camera_combo->setObjectName(QStringLiteral("frame_vr_match_camera_combo"));
    match_camera_combo->addItem(tr("Off"));
    match_camera_combo->addItem(tr("Once"));
    match_camera_combo->addItem(tr("Always"));
    match_camera_row = MakeRow(this, QStringLiteral("frame_vr_match_camera_row"),
                               tr("Detect Game FOV"),
                               tr("Lines the game's view up with your head."), // approved
                               {match_camera_combo});
    layout->addWidget(match_camera_row);

    // AzaharFrame widerview: values 0..4 are Render Margin's levels (frame_xr/immersive_layout.h).
    // AzaharFrame fovaxis: one row per axis (frame_xr/render_margin.h; one Render Margin row on
    // vr_immersive_wider_view_level before, which an older build still reads).
    const auto margin_combo = [this] {
        auto* combo = new QComboBox(this);
        combo->addItem(tr("Off"));
        for (const char* step : {"1.1x", "1.2x", "1.3x", "1.4x"}) {
            combo->addItem(QString::fromLatin1(step));
        }
        return combo;
    };
    // AzaharFrame kiu: Render Margin (was Wider View); the names are in frame_xr/immersive_names.h.
    namespace Names = FrameXr::Immersive::Names;
    // AzaharFrame fovaxis: shown with Stretch only, under Scale Mode (UpdateWarpNotes; the rows
    // are added after it below), their values kept while hidden.
    margin_x_combo = margin_combo();
    margin_x_combo->setObjectName(QStringLiteral("frame_vr_margin_x_combo"));
    margin_x_row = MakeRow(this, QStringLiteral("frame_vr_margin_x_row"),
                           tr(Names::kRenderMarginHorizontal),
                           tr(Names::kRenderMarginHorizontalTip), {margin_x_combo});
    margin_y_combo = margin_combo();
    margin_y_combo->setObjectName(QStringLiteral("frame_vr_margin_y_combo"));
    margin_y_row = MakeRow(this, QStringLiteral("frame_vr_margin_y_row"),
                           tr(Names::kRenderMarginVertical), tr(Names::kRenderMarginVerticalTip),
                           {margin_y_combo});

    // AzaharFrame kiu: Horizontal and Vertical Scale (ScaleIndex). AzaharFrame fovaxis: "May
    // Warp" before the value past the caps against warping (UpdateWarpNotes).
    const auto warp_label = [this](const QString& name) {
        auto* label = new QLabel(tr(Names::kMayWarp), this);
        label->setObjectName(name);
        label->setStyleSheet(QStringLiteral("color: #d93025;"));
        label->setVisible(false);
        return label;
    };
    scale_x_combo = MakeScaleCombo(this);
    scale_x_warp = warp_label(QStringLiteral("frame_vr_scale_x_warp"));
    scale_x_row = MakeRow(this, QStringLiteral("frame_vr_scale_x_row"),
                          tr(Names::kHorizontalScale), tr(Names::kHorizontalScaleTip),
                          {scale_x_warp, scale_x_combo});
    layout->addWidget(scale_x_row);
    scale_y_combo = MakeScaleCombo(this);
    scale_y_warp = warp_label(QStringLiteral("frame_vr_scale_y_warp"));
    scale_y_row = MakeRow(this, QStringLiteral("frame_vr_scale_y_row"), tr(Names::kVerticalScale),
                          tr(Names::kVerticalScaleTip), {scale_y_warp, scale_y_combo});
    layout->addWidget(scale_y_row);
    // AzaharFrame fovscale: values 0..1 are Settings::values.vr_immersive_scale_mode (Stretch,
    // Field of View), live; each choice's tooltip on its item.
    scale_mode_combo = new QComboBox(this);
    scale_mode_combo->setObjectName(QStringLiteral("frame_vr_scale_mode_combo"));
    scale_mode_combo->addItem(tr(Names::kScaleStretch));
    scale_mode_combo->setItemData(0, tr(Names::kScaleStretchTip), Qt::ToolTipRole);
    scale_mode_combo->addItem(tr(Names::kScaleFieldOfView));
    scale_mode_combo->setItemData(1, tr(Names::kScaleFieldOfViewTip), Qt::ToolTipRole);
    scale_mode_row = MakeRow(this, QStringLiteral("frame_vr_scale_mode_row"),
                             tr(Names::kScaleMode), tr(Names::kScaleModeTip), {scale_mode_combo});
    layout->addWidget(scale_mode_row);
    layout->addWidget(margin_x_row); // AzaharFrame fovaxis: Render Margin, Stretch only
    layout->addWidget(margin_y_row);
    // AzaharFrame hudmove: HUD Spacing (experimental), after the screen's own rows
    hud_x_combo = MakeHudCombo(this);
    hud_x_combo->setObjectName(QStringLiteral("frame_vr_hud_x_combo"));
    hud_x_row = MakeRow(this, QStringLiteral("frame_vr_hud_x_row"),
                        tr(Names::kHudSpacingHorizontal), tr(Names::kHudSpacingHorizontalTip),
                        {hud_x_combo});
    layout->addWidget(hud_x_row);
    hud_y_combo = MakeHudCombo(this);
    hud_y_combo->setObjectName(QStringLiteral("frame_vr_hud_y_combo"));
    hud_y_row = MakeRow(this, QStringLiteral("frame_vr_hud_y_row"),
                        tr(Names::kHudSpacingVertical), tr(Names::kHudSpacingVerticalTip),
                        {hud_y_combo});
    layout->addWidget(hud_y_row);
    // AzaharFrame fovaxis: the scale rows' "May Warp" and Render Margin's rows follow what the
    // rows show.
    for (QComboBox* combo :
         {margin_x_combo, margin_y_combo, scale_x_combo, scale_y_combo, scale_mode_combo}) {
        connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this,
                [this] { UpdateWarpNotes(); });
    }

    // AzaharFrame natural: World Scale (Settings::values.vr_immersive_world_scale, percent): a
    // slider over Names::kWorldScaleStops with its value beside it ("100%" at 100); a
    // value between stops (the grips set any) stays as it is unless the slider is moved. Follow
    // Screen Size; the Full modes' 3D Depth (vr_immersive_depth). Names: frame_xr/immersive_names.h.
    world_scope = MakeScopeCombo(this);
    world_slider = new QSlider(Qt::Horizontal, this);
    world_slider->setRange(0, static_cast<int>(Names::kWorldScaleStops.size()) - 1);
    world_slider->setPageStep(6); // a doubling
    world_slider->setMinimumWidth(160);
    world_label = new QLabel(this);
    world_label->setMinimumWidth(70);
    connect(world_slider, &QSlider::valueChanged, this, [this](int i) {
        world_value = Names::kWorldScaleStops[static_cast<std::size_t>(
            std::clamp(i, 0, static_cast<int>(Names::kWorldScaleStops.size()) - 1))];
        world_label->setText(QString::fromStdString(Names::WorldScaleText(world_value)));
    });
    depth_row = MakeRow(this, QStringLiteral("frame_vr_depth_row"),
                        tr(Names::kWorldScale),
                        tr(Names::WorldScaleWindowTip(pc_controls)),
                        {world_scope, world_slider, world_label});
    layout->addWidget(depth_row);

    follow_check = new QCheckBox(tr(Names::kFollowScreen), this);
    follow_check->setObjectName(QStringLiteral("frame_vr_follow_screen_check"));
    follow_check->setToolTip(tr(Names::kFollowScreenWindowTip));
    layout->addWidget(follow_check);

    // AzaharFrame projdef: Primary Screen as Panel (the opposite of vr_screens_in_projection),
    // right before Motion Clarity, never locked.
    panel_check = new QCheckBox(tr(Names::kScreenAsPanel), this);
    panel_check->setObjectName(QStringLiteral("frame_vr_screen_as_panel_check"));
    panel_check->setToolTip(tr(Names::kScreenAsPanelTip));
    layout->addWidget(panel_check);

    // AzaharFrame flash, projdef; fixa: Motion Clarity (frame_xr/motion_clarity.h), two
    // independent boxes, never greyed: the Full modes' (vr_motion_clarity_immersive) and the Off
    // and Wide modes' (vr_motion_clarity_normal).
    clarity_immersive_check = new QCheckBox(tr(Names::kMotionClarityImmersiveWindow), this);
    clarity_immersive_check->setObjectName(QStringLiteral("frame_vr_motion_clarity_immersive_check"));
    clarity_immersive_check->setToolTip(tr(Names::kMotionClarityWindowTip));
    layout->addWidget(clarity_immersive_check);
    clarity_normal_check = new QCheckBox(tr(Names::kMotionClarityNormalWindow), this);
    clarity_normal_check->setObjectName(QStringLiteral("frame_vr_motion_clarity_normal_check"));
    clarity_normal_check->setToolTip(tr(Names::kMotionClarityNormalWindowTip));
    layout->addWidget(clarity_normal_check);
    // AzaharFrame bfidr: Black Frame Insertion's helpers (frame_xr/bfi_helpers.h): ticking its
    // box ticks Primary Screen as Panel too, so it shows; unticking it unticks the panel again
    // where Black Frame Insertion had turned it on. Never once the player clicked the panel's
    // box here. Dynamic Resolution (the VR menu's row) follows at OK (ApplyConfiguration).
    connect(panel_check, &QCheckBox::clicked, this, [this] { panel_clicked = true; });
    connect(clarity_immersive_check, &QCheckBox::clicked, this, [this] {
        if (panel_clicked) {
            return;
        }
        const bool on = clarity_immersive_check->checkState() == Qt::Checked;
        const bool off = clarity_immersive_check->checkState() == Qt::Unchecked;
        const bool global = Settings::IsConfiguringGlobal();
        const bool by_bfi = Settings::values.vr_bfi_set_panel.GetValue(global);
        if ((on && !panel_check->isChecked()) || (off && by_bfi && panel_check->isChecked())) {
            panel_check->setCheckState(on ? Qt::Checked : Qt::Unchecked);
            if (!global) {
                panel_state = on ? ConfigurationShared::CheckState::On
                                 : ConfigurationShared::CheckState::Off;
            }
        }
    });
    // AzaharFrame bfidr: while VR runs at a rate it does not flash at, both boxes say so: a note
    // after the label, never a lock.
    if (const int hz = FrameXr::MotionClarity::UnevenHz(
            Common::StallTelemetry::Get().display_period_ns.load(std::memory_order_relaxed))) {
        const QString note = QStringLiteral(" \u00b7 ") +
                             QString::fromStdString(Names::NeedsRefreshNote(hz));
        clarity_immersive_check->setText(tr(Names::kMotionClarityImmersiveWindow) + note);
        clarity_normal_check->setText(tr(Names::kMotionClarityNormalWindow) + note);
    }
    // AzaharFrame fixa: Match Bottom Screen Brightness (vr_motion_clarity_match_bottom), one box
    // for both, never greyed.
    match_bottom_check = new QCheckBox(tr(Names::kMatchBottom), this);
    match_bottom_check->setObjectName(QStringLiteral("frame_vr_match_bottom_check"));
    match_bottom_check->setToolTip(tr(Names::kMatchBottomTip));
    layout->addWidget(match_bottom_check);

    immersive_depth_scope = MakeScopeCombo(this);
    immersive_depth_spin = new QSpinBox(this);
    immersive_depth_spin->setRange(0, 100);
    immersive_depth_spin->setSuffix(QStringLiteral("%"));
    immersive_depth_row = MakeRow(this, QStringLiteral("frame_vr_immersive_depth_row"),
                                  tr(Names::kImmersiveDepth),
                                  tr(Names::kImmersiveDepthTip),
                                  {immersive_depth_scope, immersive_depth_spin});
    layout->addWidget(immersive_depth_row);

    register_scope = MakeScopeCombo(this);
    register_spin = new QSpinBox(this);
    register_spin->setRange(-1, 92);
    register_spin->setSpecialValueText(tr("Auto"));
    register_row = MakeRow(this, QStringLiteral("frame_vr_register_row"),
                           tr("View Matrix Register"),
                           tr("Full (6DoF): Other Games only. Auto finds it while you "
                              "play."),
                           {register_scope, register_spin});
    layout->addWidget(register_row);

    eye_scope = MakeScopeCombo(this);
    eye_edit = new QLineEdit(this);
    eye_edit->setPlaceholderText(tr("Auto (e.g. 87,2)"));
    eye_row = MakeRow(this, QStringLiteral("frame_vr_eye_row"), tr("Eye Indicator Register"),
                      tr("Full (6DoF): Other Games only. Register and index that tell "
                         "the eyes apart. Leave empty to find it automatically."),
                      {eye_scope, eye_edit});
    layout->addWidget(eye_row);

    SetupPerGameUI();
    SetConfiguration();
}

ConfigureFrameVr::~ConfigureFrameVr() = default;

void ConfigureFrameVr::SetupPerGameUI() {
    // Face Buttons is not per game (AzaharFrame kiu: Motion Controls is).
    face_row->setVisible(Settings::IsConfiguringGlobal());
    if (controller_type_row) { // AzaharVR pchelp
        controller_type_row->setVisible(Settings::IsConfiguringGlobal());
    }
    window_scale_row->setVisible(Settings::IsConfiguringGlobal());
    background_row->setVisible(Settings::IsConfiguringGlobal());
    key_color_row->setVisible(Settings::IsConfiguringGlobal() &&
                              background_combo->currentIndex() == 2); // AzaharVR passthrough
    offset_row->setVisible(Settings::IsConfiguringGlobal()); // AzaharFrame vrsize
    show_controllers_check->setVisible(Settings::IsConfiguringGlobal()); // AzaharFrame vrvis
    controllers_in_front_row->setVisible(Settings::IsConfiguringGlobal()); // AzaharFrame ctrlfront
    show_stats_check->setVisible(Settings::IsConfiguringGlobal());       // AzaharFrame vrvis
    stats_position_row->setVisible(Settings::IsConfiguringGlobal()); // AzaharFrame statspos
    wrist_side_row->setVisible(Settings::IsConfiguringGlobal());     // AzaharFrame kiu131
    if (Settings::IsConfiguringGlobal()) {
        register_scope->setVisible(false);
        eye_scope->setVisible(false);
        fov_scope->setVisible(false);
        immersive_depth_scope->setVisible(false); // AzaharFrame natural
        world_scope->setVisible(false);
        // AzaharFrame kiu: never locked. While the running game has its own value, a row still
        // edits the global value (ApplyConfiguration), the game keeps its own, and a plain hint
        // says so.
        const auto hint = [this](QWidget* widget, bool using_global) {
            if (!using_global) {
                widget->setToolTip(
                    tr("The running game has its own value. This sets the one for other games."));
            }
        };
        hint(hide_bottom_check, Settings::values.vr_hide_bottom_screen.UsingGlobal());
        hint(shape_combo, Settings::values.vr_top_aspect.UsingGlobal());
        hint(background_combo, Settings::values.vr_background.UsingGlobal());
        hint(key_color_combo, Settings::values.vr_chroma_key_color.UsingGlobal());
        hint(show_controllers_check, Settings::values.vr_show_controllers.UsingGlobal());
        hint(controllers_in_front_combo, Settings::values.vr_controllers_in_front.UsingGlobal());
        hint(screen_layout_combo, Settings::values.vr_screen_layout.UsingGlobal());
        hint(curve_combo, Settings::values.vr_screen_curve.UsingGlobal());
        hint(fov_spin, Settings::values.vr_immersive_game_fov.UsingGlobal());
        hint(match_camera_combo, Settings::values.vr_immersive_match_camera_mode.UsingGlobal());
        // AzaharFrame fovaxis: Render Margin per axis (two keys each: render_margin.h)
        hint(margin_x_combo, !FrameXr::Immersive::Margin::GameHasOwn(
                                 FrameXr::Immersive::Margin::Axis::Horizontal));
        hint(margin_y_combo, !FrameXr::Immersive::Margin::GameHasOwn(
                                 FrameXr::Immersive::Margin::Axis::Vertical));
        hint(scale_x_combo, Settings::values.vr_immersive_scale_x.UsingGlobal());
        hint(scale_y_combo, Settings::values.vr_immersive_scale_y.UsingGlobal());
        hint(scale_mode_combo, Settings::values.vr_immersive_scale_mode.UsingGlobal());
        hint(hud_x_combo, Settings::values.vr_immersive_hud_spacing_x.UsingGlobal()); // hudmove
        hint(hud_y_combo, Settings::values.vr_immersive_hud_spacing_y.UsingGlobal());
        hint(mode_combo, Settings::values.vr_immersive_mode.UsingGlobal());
        hint(register_spin, Settings::values.vr_si_mode_register_offset.UsingGlobal());
        hint(eye_edit, Settings::values.vr_immersive_eye_indicator.UsingGlobal());
        hint(motion_combo, Settings::values.vr_motion_controls.UsingGlobal());
        hint(world_slider, Settings::values.vr_immersive_world_scale.UsingGlobal()); // natural
        hint(follow_check, Settings::values.vr_immersive_follow_screen.UsingGlobal());
        hint(clarity_immersive_check, // AzaharFrame projdef
             Settings::values.vr_motion_clarity_immersive.UsingGlobal());
        hint(clarity_normal_check, // AzaharFrame fixa
             Settings::values.vr_motion_clarity_normal.UsingGlobal());
        hint(match_bottom_check, Settings::values.vr_motion_clarity_match_bottom.UsingGlobal());
        hint(panel_check, Settings::values.vr_screens_in_projection.UsingGlobal()); // projdef
        hint(immersive_depth_spin, Settings::values.vr_immersive_depth.UsingGlobal());
        return;
    }

    ConfigurationShared::SetColoredTristate(
        hide_bottom_check, Settings::values.vr_hide_bottom_screen, hide_bottom_state);
    ConfigurationShared::SetColoredComboBox(
        match_camera_combo, match_camera_row,
        static_cast<int>(std::min<u32>(
            Settings::values.vr_immersive_match_camera_mode.GetValue(true), 2))); // fovonce
    ConfigurationShared::SetColoredComboBox(
        shape_combo, shape_row, static_cast<int>(Settings::values.vr_top_aspect.GetValue(true)));
    ConfigurationShared::SetColoredComboBox(
        curve_combo, curve_row, CurveIndex(Settings::values.vr_screen_curve.GetValue(true)));
    ConfigurationShared::SetColoredComboBox(
        screen_layout_combo, screen_layout_row,
        static_cast<int>(std::min<u32>(Settings::values.vr_screen_layout.GetValue(true), 2)));
    ConfigurationShared::SetColoredComboBox( // AzaharFrame fovaxis
        margin_x_combo, margin_x_row,
        static_cast<int>(
            FrameXr::Immersive::Margin::GlobalLevel(FrameXr::Immersive::Margin::Axis::Horizontal)));
    ConfigurationShared::SetColoredComboBox(
        margin_y_combo, margin_y_row,
        static_cast<int>(
            FrameXr::Immersive::Margin::GlobalLevel(FrameXr::Immersive::Margin::Axis::Vertical)));
    ConfigurationShared::SetColoredComboBox(
        scale_x_combo, scale_x_row,
        ScaleIndex(Settings::values.vr_immersive_scale_x.GetValue(true)));
    ConfigurationShared::SetColoredComboBox(
        scale_y_combo, scale_y_row,
        ScaleIndex(Settings::values.vr_immersive_scale_y.GetValue(true)));
    ConfigurationShared::SetColoredComboBox( // AzaharFrame fovscale
        scale_mode_combo, scale_mode_row,
        static_cast<int>(std::min<u32>(Settings::values.vr_immersive_scale_mode.GetValue(true), 1)));
    ConfigurationShared::SetColoredComboBox( // AzaharFrame hudmove
        hud_x_combo, hud_x_row, HudIndex(Settings::values.vr_immersive_hud_spacing_x.GetValue(true)));
    ConfigurationShared::SetColoredComboBox(
        hud_y_combo, hud_y_row, HudIndex(Settings::values.vr_immersive_hud_spacing_y.GetValue(true)));
    ConfigurationShared::SetColoredComboBox( // AzaharFrame kiumode: by the shown order
        mode_combo, mode_row,
        FrameXr::Immersive::Names::ModeIndexOf(Settings::values.vr_immersive_mode.GetValue(true)));
    ConfigurationShared::SetColoredComboBox( // AzaharFrame kiu
        motion_combo, motion_row,
        static_cast<int>(Settings::values.vr_motion_controls.GetValue(true)));
    ConfigurationShared::SetColoredTristate(
        follow_check, Settings::values.vr_immersive_follow_screen, follow_state);
    ConfigurationShared::SetColoredTristate( // AzaharFrame projdef
        clarity_immersive_check, Settings::values.vr_motion_clarity_immersive,
        clarity_immersive_state);
    ConfigurationShared::SetColoredTristate( // AzaharFrame fixa
        clarity_normal_check, Settings::values.vr_motion_clarity_normal, clarity_normal_state);
    ConfigurationShared::SetColoredTristate( // AzaharFrame fixa
        match_bottom_check, Settings::values.vr_motion_clarity_match_bottom, match_bottom_state);
    {
        // AzaharFrame projdef: the box is the setting's opposite.
        const auto& s = Settings::values.vr_screens_in_projection;
        ConfigurationShared::SetColoredTristate(panel_check, s.UsingGlobal(), !s.GetValue(),
                                                !s.GetValue(true), panel_state);
    }
    connect(world_scope, qOverload<int>(&QComboBox::activated), this, [this](int index) {
        world_slider->setEnabled(index == 1);
        ConfigurationShared::SetHighlight(depth_row, index == 1);
    });

    connect(immersive_depth_scope, qOverload<int>(&QComboBox::activated), this, [this](int index) {
        immersive_depth_spin->setEnabled(index == 1);
        ConfigurationShared::SetHighlight(immersive_depth_row, index == 1);
    });
    connect(register_scope, qOverload<int>(&QComboBox::activated), this, [this](int index) {
        register_spin->setEnabled(index == 1);
        ConfigurationShared::SetHighlight(register_row, index == 1);
    });
    connect(fov_scope, qOverload<int>(&QComboBox::activated), this, [this](int index) {
        fov_spin->setEnabled(index == 1);
        ConfigurationShared::SetHighlight(fov_row, index == 1);
    });
    connect(eye_scope, qOverload<int>(&QComboBox::activated), this, [this](int index) {
        eye_edit->setEnabled(index == 1);
        ConfigurationShared::SetHighlight(eye_row, index == 1);
    });
}

void ConfigureFrameVr::SetConfiguration() {
    const auto& mode = Settings::values.vr_immersive_mode;
    const auto& world = Settings::values.vr_immersive_world_scale; // AzaharFrame natural
    const auto& reg = Settings::values.vr_si_mode_register_offset;
    const auto& eye = Settings::values.vr_immersive_eye_indicator;

    // AzaharFrame: the global window shows the global values, also while a running game
    // overrides some (those rows are disabled). GetValue() alone gave the game's own value
    // there, and if the game stopped while the window was open (the in-game menu in VR can stop
    // it), OK would then have saved that value as the global one.
    const bool global = Settings::IsConfiguringGlobal();
    hide_bottom_check->setChecked(Settings::values.vr_hide_bottom_screen.GetValue(global));
    follow_check->setChecked(Settings::values.vr_immersive_follow_screen.GetValue(global));
    clarity_immersive_check->setChecked( // AzaharFrame projdef
        Settings::values.vr_motion_clarity_immersive.GetValue(global));
    clarity_normal_check->setChecked( // AzaharFrame fixa
        Settings::values.vr_motion_clarity_normal.GetValue(global));
    match_bottom_check->setChecked( // AzaharFrame fixa
        Settings::values.vr_motion_clarity_match_bottom.GetValue(global));
    panel_check->setChecked( // AzaharFrame projdef: the opposite of the setting
        !Settings::values.vr_screens_in_projection.GetValue(global));
    SetMatchCameraTips(); // AzaharFrame fovonce
    register_spin->setValue(reg.GetValue(global));
    fov_spin->setValue(Settings::values.vr_immersive_game_fov.GetValue(global));
    immersive_depth_spin->setValue(
        static_cast<int>(Settings::values.vr_immersive_depth.GetValue(global)));
    {
        // AzaharFrame natural: the value as it is, the slider at its nearest stop.
        const float value = FrameXr::Immersive::Names::ClampWorldScale(world.GetValue(global));
        world_slider->blockSignals(true);
        world_slider->setValue(FrameXr::Immersive::Names::WorldScaleStop(value));
        world_slider->blockSignals(false);
        world_value = value;
        world_label->setText(
            QString::fromStdString(FrameXr::Immersive::Names::WorldScaleText(value)));
    }
    eye_edit->setText(QString::fromStdString(eye.GetValue(global)));

    if (global) {
        shape_combo->setCurrentIndex(
            static_cast<int>(Settings::values.vr_top_aspect.GetValue(true)));
        scale_x_combo->setCurrentIndex(
            ScaleIndex(Settings::values.vr_immersive_scale_x.GetValue(true)));
        scale_y_combo->setCurrentIndex(
            ScaleIndex(Settings::values.vr_immersive_scale_y.GetValue(true)));
        scale_mode_combo->setCurrentIndex(static_cast<int>( // AzaharFrame fovscale
            std::min<u32>(Settings::values.vr_immersive_scale_mode.GetValue(true), 1)));
        hud_x_combo->setCurrentIndex( // AzaharFrame hudmove
            HudIndex(Settings::values.vr_immersive_hud_spacing_x.GetValue(true)));
        hud_y_combo->setCurrentIndex(
            HudIndex(Settings::values.vr_immersive_hud_spacing_y.GetValue(true)));
        // AzaharFrame fovaxis: what each axis has in the global scope
        margin_x_shown = static_cast<int>(
            FrameXr::Immersive::Margin::GlobalLevel(FrameXr::Immersive::Margin::Axis::Horizontal));
        margin_y_shown = static_cast<int>(
            FrameXr::Immersive::Margin::GlobalLevel(FrameXr::Immersive::Margin::Axis::Vertical));
        margin_x_combo->setCurrentIndex(margin_x_shown);
        margin_y_combo->setCurrentIndex(margin_y_shown);
        mode_loaded = mode.GetValue(true); // AzaharFrame kiumode
        mode_combo->setCurrentIndex(FrameXr::Immersive::Names::ModeIndexOf(mode_loaded));
        match_camera_combo->setCurrentIndex(static_cast<int>(
            std::min<u32>(Settings::values.vr_immersive_match_camera_mode.GetValue(true), 2)));
        face_combo->setCurrentIndex(static_cast<int>(Settings::values.vr_face_buttons.GetValue()));
        if (controller_type_combo) { // AzaharVR pchelp
            controller_type_combo->setCurrentIndex(static_cast<int>(
                std::min<u32>(Settings::values.vr_controller_type.GetValue(), 4)));
        }
        motion_combo->setCurrentIndex( // AzaharFrame kiu: the global value, not a game's
            static_cast<int>(Settings::values.vr_motion_controls.GetValue(true)));
        background_combo->setCurrentIndex(
            static_cast<int>(std::min<u32>(Settings::values.vr_background.GetValue(true), 2)));
        key_color_combo->setCurrentIndex(static_cast<int>( // AzaharVR passthrough
            std::min<u32>(Settings::values.vr_chroma_key_color.GetValue(true), 2)));
        show_controllers_check->setChecked(Settings::values.vr_show_controllers.GetValue(true));
        controllers_in_front_combo->setCurrentIndex(static_cast<int>(
            std::min<u32>(Settings::values.vr_controllers_in_front.GetValue(true), 3))); // ctrlfront
        show_stats_check->setChecked(Settings::values.vr_show_stats.GetValue());
        stats_position_combo->setCurrentIndex(
            static_cast<int>(Settings::values.vr_stats_position.GetValue())); // statspos
        wrist_side_combo->setCurrentIndex(static_cast<int>(
            std::min<u32>(Settings::values.vr_wrist_side.GetValue(), 1))); // AzaharFrame kiu131
        window_scale_combo->setCurrentIndex(std::clamp(
            (static_cast<int>(Settings::values.vr_window_scale.GetValue()) - 100 + 25) / 50, 0, 2));
        curve_combo->setCurrentIndex(CurveIndex(Settings::values.vr_screen_curve.GetValue(true)));
        screen_layout_combo->setCurrentIndex(
            std::min<int>(static_cast<int>(Settings::values.vr_screen_layout.GetValue(true)), 2));
        offset_reset_pending = false;
        ShowOffset(Settings::values.vr_immersive_offset_x.GetValue(),
                   Settings::values.vr_immersive_offset_y.GetValue());
        UpdateWarpNotes(); // AzaharFrame fovaxis
        return;
    }

    ConfigurationShared::SetPerGameSetting(shape_combo, &Settings::values.vr_top_aspect);
    ConfigurationShared::SetHighlight(shape_row, !Settings::values.vr_top_aspect.UsingGlobal());
    // The game's own Screen Curve shows as its nearest item
    curve_combo->setCurrentIndex(Settings::values.vr_screen_curve.UsingGlobal()
                                     ? ConfigurationShared::USE_GLOBAL_INDEX
                                     : CurveIndex(Settings::values.vr_screen_curve.GetValue()) +
                                           ConfigurationShared::USE_GLOBAL_OFFSET);
    ConfigurationShared::SetHighlight(curve_row, !Settings::values.vr_screen_curve.UsingGlobal());
    ConfigurationShared::SetPerGameSetting(screen_layout_combo, &Settings::values.vr_screen_layout);
    ConfigurationShared::SetHighlight(screen_layout_row,
                                      !Settings::values.vr_screen_layout.UsingGlobal());
    for (auto [combo, setting] :
         {std::pair{scale_x_combo, &Settings::values.vr_immersive_scale_x},
          std::pair{scale_y_combo, &Settings::values.vr_immersive_scale_y}}) {
        combo->setCurrentIndex(setting->UsingGlobal()
                                   ? ConfigurationShared::USE_GLOBAL_INDEX
                                   : ScaleIndex(setting->GetValue()) +
                                         ConfigurationShared::USE_GLOBAL_OFFSET);
    }
    {
        // AzaharFrame fovaxis: the game's own level of an axis (its own axis value or its own
        // Render Margin), else Use global.
        namespace M = FrameXr::Immersive::Margin;
        const auto show = [](QComboBox* combo, QWidget* row, M::Axis axis) {
            const bool own = M::GameHasOwn(axis);
            const int index = own ? static_cast<int>(M::Level(axis)) +
                                        ConfigurationShared::USE_GLOBAL_OFFSET
                                  : ConfigurationShared::USE_GLOBAL_INDEX;
            combo->setCurrentIndex(index);
            ConfigurationShared::SetHighlight(row, own);
            return index;
        };
        margin_x_shown = show(margin_x_combo, margin_x_row, M::Axis::Horizontal);
        margin_y_shown = show(margin_y_combo, margin_y_row, M::Axis::Vertical);
    }
    ConfigurationShared::SetHighlight(scale_x_row,
                                      !Settings::values.vr_immersive_scale_x.UsingGlobal());
    ConfigurationShared::SetHighlight(scale_y_row,
                                      !Settings::values.vr_immersive_scale_y.UsingGlobal());
    ConfigurationShared::SetPerGameSetting(scale_mode_combo, // AzaharFrame fovscale
                                           &Settings::values.vr_immersive_scale_mode);
    for (auto [combo, row, setting] : // AzaharFrame hudmove
         {std::tuple{hud_x_combo, hud_x_row, &Settings::values.vr_immersive_hud_spacing_x},
          std::tuple{hud_y_combo, hud_y_row, &Settings::values.vr_immersive_hud_spacing_y}}) {
        combo->setCurrentIndex(setting->UsingGlobal()
                                   ? ConfigurationShared::USE_GLOBAL_INDEX
                                   : HudIndex(setting->GetValue()) +
                                         ConfigurationShared::USE_GLOBAL_OFFSET);
        ConfigurationShared::SetHighlight(row, !setting->UsingGlobal());
    }
    ConfigurationShared::SetHighlight(scale_mode_row,
                                      !Settings::values.vr_immersive_scale_mode.UsingGlobal());
    fov_scope->setCurrentIndex(Settings::values.vr_immersive_game_fov.UsingGlobal() ? 0 : 1);
    {
        const bool own = !Settings::values.vr_immersive_depth.UsingGlobal();
        immersive_depth_scope->setCurrentIndex(own ? 1 : 0);
        immersive_depth_spin->setEnabled(own);
        ConfigurationShared::SetHighlight(immersive_depth_row, own);
    }
    fov_spin->setEnabled(!Settings::values.vr_immersive_game_fov.UsingGlobal());
    ConfigurationShared::SetHighlight(fov_row,
                                      !Settings::values.vr_immersive_game_fov.UsingGlobal());
    mode_loaded = mode.GetValue(); // AzaharFrame kiumode: by the shown order
    mode_combo->setCurrentIndex(
        mode.UsingGlobal() ? ConfigurationShared::USE_GLOBAL_INDEX
                           : FrameXr::Immersive::Names::ModeIndexOf(mode_loaded) +
                                 ConfigurationShared::USE_GLOBAL_OFFSET);
    ConfigurationShared::SetHighlight(mode_row, !mode.UsingGlobal());
    ConfigurationShared::SetPerGameSetting(match_camera_combo,
                                           &Settings::values.vr_immersive_match_camera_mode);
    ConfigurationShared::SetHighlight(
        match_camera_row, !Settings::values.vr_immersive_match_camera_mode.UsingGlobal());
    world_scope->setCurrentIndex(world.UsingGlobal() ? 0 : 1);
    world_slider->setEnabled(!world.UsingGlobal());
    ConfigurationShared::SetHighlight(depth_row, !world.UsingGlobal());
    // AzaharFrame kiu: Motion Controls, the game's own value or Use global
    ConfigurationShared::SetPerGameSetting(motion_combo, &Settings::values.vr_motion_controls);
    ConfigurationShared::SetHighlight(motion_row,
                                      !Settings::values.vr_motion_controls.UsingGlobal());

    register_scope->setCurrentIndex(reg.UsingGlobal() ? 0 : 1);
    register_spin->setEnabled(!reg.UsingGlobal());
    ConfigurationShared::SetHighlight(register_row, !reg.UsingGlobal());
    eye_scope->setCurrentIndex(eye.UsingGlobal() ? 0 : 1);
    eye_edit->setEnabled(!eye.UsingGlobal());
    ConfigurationShared::SetHighlight(eye_row, !eye.UsingGlobal());
    UpdateWarpNotes(); // AzaharFrame fovaxis
}

void ConfigureFrameVr::ShowOffset(float right_deg, float up_deg) {
    // As the toast in VR: "Right 1.5°, Up 0.5°", or None.
    QStringList parts;
    if (right_deg != 0.0f) {
        parts << (right_deg > 0.0f ? tr("Right %1\u00B0") : tr("Left %1\u00B0"))
                     .arg(QString::number(std::abs(right_deg), 'f', 1));
    }
    if (up_deg != 0.0f) {
        parts << (up_deg > 0.0f ? tr("Up %1\u00B0") : tr("Down %1\u00B0"))
                     .arg(QString::number(std::abs(up_deg), 'f', 1));
    }
    offset_label->setText(parts.isEmpty() ? tr("None") : parts.join(QStringLiteral(", ")));
    offset_reset->setEnabled(!parts.isEmpty());
}

// AzaharFrame fovonce: each choice's tooltip (shown for the item pointed at in the open list, and
// for the box itself while it is picked); "Use global configuration" shows the global choice's.
void ConfigureFrameVr::SetMatchCameraTips() {
    const std::array<QString, 3> tips{
        tr("Uses Immersive Game FOV as set."),
        tr("Measures it once while you play and saves it. Choose again to remeasure."),
        tr("Keeps measuring and eases into changes."),
    };
    QComboBox* box = match_camera_combo;
    const bool per_game = !Settings::IsConfiguringGlobal();
    const int first = per_game ? ConfigurationShared::USE_GLOBAL_OFFSET : 0;
    for (int i = 0; i < static_cast<int>(tips.size()); i++) {
        box->setItemData(first + i, tips[static_cast<std::size_t>(i)], Qt::ToolTipRole);
    }
    if (per_game) {
        const auto global = std::min<std::size_t>(
            Settings::values.vr_immersive_match_camera_mode.GetValue(true), 2);
        box->setItemData(ConfigurationShared::USE_GLOBAL_INDEX, tips[global], Qt::ToolTipRole);
    }
    const auto follow = [box] {
        if (box->isEnabled()) { // a locked box keeps the lock's tooltip
            box->setToolTip(box->currentData(Qt::ToolTipRole).toString());
        }
    };
    follow();
    if (!box->property("frame_tips").toBool()) {
        box->setProperty("frame_tips", true);
        connect(box, qOverload<int>(&QComboBox::currentIndexChanged), box, follow);
    }
}

// AzaharFrame fovaxis: "May Warp" on a scale's row when what the rows show now goes past the
// caps against warping (Layout::ScalesMayWarp); a row on Use global counts with the global
// value.
void ConfigureFrameVr::UpdateWarpNotes() {
    namespace M = FrameXr::Immersive::Margin;
    namespace L = FrameXr::Immersive::Layout;
    const bool per_game = !Settings::IsConfiguringGlobal();
    const auto picked = [per_game](const QComboBox* combo, int global) {
        const int index = combo->currentIndex();
        if (!per_game) {
            return index;
        }
        return index == ConfigurationShared::USE_GLOBAL_INDEX
                   ? global
                   : index - ConfigurationShared::USE_GLOBAL_OFFSET;
    };
    const auto& v = Settings::values;
    const int mx = picked(margin_x_combo, static_cast<int>(M::GlobalLevel(M::Axis::Horizontal)));
    const int my = picked(margin_y_combo, static_cast<int>(M::GlobalLevel(M::Axis::Vertical)));
    const int sx = ScaleOfIndex(picked(scale_x_combo, ScaleIndex(v.vr_immersive_scale_x.GetValue(true))));
    const int sy = ScaleOfIndex(picked(scale_y_combo, ScaleIndex(v.vr_immersive_scale_y.GetValue(true))));
    const int mode = picked(scale_mode_combo,
                            static_cast<int>(std::min<u32>(v.vr_immersive_scale_mode.GetValue(true), 1)));
    const L::WarpAxes warp = L::ScalesMayWarp(
        static_cast<u32>(std::clamp(mx, 0, 4)), static_cast<u32>(std::clamp(my, 0, 4)), sx, sy,
        mode == 0 ? L::ScaleMode::Stretch : L::ScaleMode::FieldOfView);
    scale_x_warp->setVisible(warp.x);
    scale_y_warp->setVisible(warp.y);
    margin_x_row->setVisible(mode == 0); // Render Margin: Stretch only, values kept
    margin_y_row->setVisible(mode == 0);
}

void ConfigureFrameVr::ApplyConfiguration() {
    // AzaharFrame bfidr: Black Frame Insertion and its helpers as they were before this window's
    // values (the global ones in the global window, the game's in its own).
    const bool configuring_global = Settings::IsConfiguringGlobal();
    const bool bfi_was = Settings::values.vr_motion_clarity_immersive.GetValue(configuring_global);
    const bool panel_was = !Settings::values.vr_screens_in_projection.GetValue(configuring_global);
    if (Settings::IsConfiguringGlobal()) {
        if (offset_reset_pending) { // AzaharFrame vrsize
            offset_reset_pending = false;
            Settings::values.vr_immersive_offset_x.SetValue(0.0f);
            Settings::values.vr_immersive_offset_y.SetValue(0.0f);
        }
        Settings::values.vr_face_buttons.SetValue(static_cast<u32>(face_combo->currentIndex()));
        if (controller_type_combo) { // AzaharVR pchelp
            Settings::values.vr_controller_type.SetValue(
                static_cast<u32>(std::max(controller_type_combo->currentIndex(), 0)));
        }
        {
            auto& bg = Settings::values.vr_background;
            const bool bg_own = !bg.UsingGlobal();
            bg.SetGlobal(true);
            bg.SetValue(static_cast<u32>(background_combo->currentIndex()));
            bg.SetGlobal(!bg_own);
        }
        {
            auto& kc = Settings::values.vr_chroma_key_color;
            const bool kc_own = !kc.UsingGlobal();
            kc.SetGlobal(true);
            kc.SetValue(static_cast<u32>(std::max(key_color_combo->currentIndex(), 0)));
            kc.SetGlobal(!kc_own);
        }
        {
            auto& s = Settings::values.vr_show_controllers;
            const bool own = !s.UsingGlobal();
            s.SetGlobal(true);
            s.SetValue(show_controllers_check->isChecked());
            s.SetGlobal(!own);
        }
        {
            auto& s = Settings::values.vr_controllers_in_front;
            const bool own = !s.UsingGlobal();
            s.SetGlobal(true);
            s.SetValue(static_cast<u32>(controllers_in_front_combo->currentIndex()));
            s.SetGlobal(!own);
        }
        Settings::values.vr_show_stats.SetValue(show_stats_check->isChecked());
        Settings::values.vr_stats_position.SetValue(
            static_cast<u32>(stats_position_combo->currentIndex())); // AzaharFrame statspos
        Settings::values.vr_wrist_side.SetValue(
            static_cast<u32>(wrist_side_combo->currentIndex())); // AzaharFrame kiu131
        // AzaharFrame curve: kept as it is while the item shown is still its nearest one.
        // The global value, also while the running game has its own.
        auto& curve = Settings::values.vr_screen_curve;
        if (CurveIndex(curve.GetValue(true)) != curve_combo->currentIndex()) {
            const bool game_own = !curve.UsingGlobal();
            curve.SetGlobal(true);
            curve.SetValue(static_cast<u32>(curve_combo->currentData().toInt()));
            curve.SetGlobal(!game_own);
        }
        // Kept as it is when the item shown is still the nearest one (a value typed into the file).
        const int percent = window_scale_combo->currentData().toInt();
        if (std::clamp((static_cast<int>(Settings::values.vr_window_scale.GetValue()) - 75) / 50,
                       0, 2) != window_scale_combo->currentIndex()) {
            Settings::values.vr_window_scale.SetValue(static_cast<u32>(percent));
        }
    }
    // AzaharFrame kiu: in the global settings every row edits the global value, also while the
    // running game has its own: ApplyPerGameSetting writes only a setting that uses the global
    // value there (SetValue would change the game's), so each is switched to it for the writes
    // and back after, and the game keeps its value.
    std::vector<std::function<void()>> game_values;
    const auto as_global = [&game_values](auto& setting) {
        if (Settings::IsConfiguringGlobal() && !setting.UsingGlobal()) {
            setting.SetGlobal(true);
            game_values.push_back([&setting] { setting.SetGlobal(false); });
        }
    };
    as_global(Settings::values.vr_hide_bottom_screen);
    as_global(Settings::values.vr_immersive_match_camera_mode);
    as_global(Settings::values.vr_top_aspect);
    as_global(Settings::values.vr_screen_layout); // AzaharFrame layout
    as_global(Settings::values.vr_motion_controls);
    as_global(Settings::values.vr_immersive_game_fov);
    as_global(Settings::values.vr_immersive_scale_x);
    as_global(Settings::values.vr_immersive_scale_y);
    as_global(Settings::values.vr_immersive_scale_mode); // AzaharFrame fovscale
    as_global(Settings::values.vr_immersive_hud_spacing_x); // AzaharFrame hudmove
    as_global(Settings::values.vr_immersive_hud_spacing_y);
    as_global(Settings::values.vr_immersive_mode);
    as_global(Settings::values.vr_immersive_positional_game_scaler);
    as_global(Settings::values.vr_immersive_world_scale); // AzaharFrame natural
    as_global(Settings::values.vr_immersive_follow_screen);
    as_global(Settings::values.vr_motion_clarity_immersive); // AzaharFrame projdef
    as_global(Settings::values.vr_motion_clarity_normal);    // AzaharFrame fixa
    as_global(Settings::values.vr_motion_clarity_match_bottom); // AzaharFrame fixa
    as_global(Settings::values.vr_screens_in_projection);    // AzaharFrame projdef
    as_global(Settings::values.vr_immersive_depth);
    as_global(Settings::values.vr_si_mode_register_offset);
    as_global(Settings::values.vr_immersive_eye_indicator);
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_hide_bottom_screen,
                                             hide_bottom_check, hide_bottom_state);
    {
        // AzaharFrame fovonce: Set Once newly chosen for this game: it measures its camera again.
        auto& match = Settings::values.vr_immersive_match_camera_mode;
        const u32 before = match.GetValue();
        ConfigurationShared::ApplyPerGameSetting(&match, match_camera_combo);
        if (!Settings::IsConfiguringGlobal() && before != match.GetValue() &&
            match.GetValue() == static_cast<u32>(Settings::MatchGameCamera::SetOnce)) {
            Settings::values.vr_immersive_fov_measured.SetGlobal(true);
        }
    }
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_top_aspect, shape_combo);
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_screen_layout, screen_layout_combo);
    if (!Settings::IsConfiguringGlobal()) {
        // Screen Curve: a value set in the headset between two items stays while the item shown
        // is its nearest one.
        auto& curve = Settings::values.vr_screen_curve;
        const u32 own = curve.GetValue();
        const bool had_own = !curve.UsingGlobal();
        ConfigurationShared::ApplyPerGameSetting(&curve, curve_combo, [&](int item) {
            return had_own && CurveIndex(own) == item
                       ? static_cast<int>(own)
                       : curve_combo->itemData(item + ConfigurationShared::USE_GLOBAL_OFFSET)
                             .toInt();
        });
    }
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_motion_controls,
                                             motion_combo); // AzaharFrame kiu
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_immersive_game_fov, fov_scope,
                                             [this](s32) { return fov_spin->value(); });
    {
        // AzaharFrame fovaxis: Render Margin per axis, written only when changed, so an axis
        // that follows Render Margin keeps following it (render_margin.h).
        namespace M = FrameXr::Immersive::Margin;
        const auto apply = [](QComboBox* combo, int shown, M::Axis axis) {
            const int index = combo->currentIndex();
            if (index == shown) {
                return;
            }
            if (Settings::IsConfiguringGlobal()) {
                // The global value, also while the running game has its own.
                auto& key = axis == M::Axis::Horizontal
                                ? Settings::values.vr_immersive_render_margin_x
                                : Settings::values.vr_immersive_render_margin_y;
                const bool was_global = key.UsingGlobal();
                key.SetGlobal(true);
                key.SetValue(std::clamp(index, 0, 4));
                key.SetGlobal(was_global);
            } else if (index == ConfigurationShared::USE_GLOBAL_INDEX) {
                M::UseGlobal(axis);
            } else {
                M::Set(axis,
                       static_cast<u32>(std::clamp(
                           index - ConfigurationShared::USE_GLOBAL_OFFSET, 0, 4)),
                       true);
            }
        };
        apply(margin_x_combo, margin_x_shown, M::Axis::Horizontal);
        apply(margin_y_combo, margin_y_shown, M::Axis::Vertical);
    }
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_immersive_scale_x, scale_x_combo,
                                             [](s32 index) { return ScaleOfIndex(index); });
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_immersive_scale_y, scale_y_combo,
                                             [](s32 index) { return ScaleOfIndex(index); });
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_immersive_scale_mode,
                                             scale_mode_combo); // AzaharFrame fovscale
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_immersive_hud_spacing_x, // hudmove
                                             hud_x_combo, [](s32 index) { return HudOfIndex(index); });
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_immersive_hud_spacing_y,
                                             hud_y_combo, [](s32 index) { return HudOfIndex(index); });
    ConfigurationShared::ApplyPerGameSetting( // AzaharFrame kiumode: the shown order
        &Settings::values.vr_immersive_mode, mode_combo, [this](s32 index) {
            return FrameXr::Immersive::Names::ModeValueAt(index, mode_loaded);
        });
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_immersive_world_scale,
                                             world_scope, [this](s32) { return world_value; });
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_immersive_follow_screen,
                                             follow_check, follow_state);
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_motion_clarity_immersive,
                                             clarity_immersive_check,
                                             clarity_immersive_state); // AzaharFrame projdef
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_motion_clarity_normal,
                                             clarity_normal_check,
                                             clarity_normal_state); // AzaharFrame fixa
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_motion_clarity_match_bottom,
                                             match_bottom_check,
                                             match_bottom_state); // AzaharFrame fixa
    {
        // AzaharFrame projdef: the box is the setting's opposite.
        auto& s = Settings::values.vr_screens_in_projection;
        if (Settings::IsConfiguringGlobal()) {
            if (s.UsingGlobal()) {
                s.SetValue(!panel_check->isChecked());
            }
        } else if (panel_state == ConfigurationShared::CheckState::Global) {
            s.SetGlobal(true);
        } else {
            s.SetGlobal(false);
            s.SetValue(!panel_check->isChecked());
        }
    }
    {
        // AzaharFrame bfidr: Black Frame Insertion's helpers at its scope (bfi_helpers.h): on with
        // it, put back with it unless changed since; the panel's box clicked here is the player's
        // choice.
        namespace H = FrameXr::BfiHelpers;
        auto& v = Settings::values;
        const bool g = configuring_global;
        const bool panel_now = !v.vr_screens_in_projection.GetValue(g);
        const bool bfi_now = v.vr_motion_clarity_immersive.GetValue(g);
        // The panel's box is the player's when they clicked it, or when it changed while Black
        // Frame Insertion did not; else a change came with Black Frame Insertion's box.
        const bool player_panel = panel_clicked || (panel_now != panel_was && bfi_now == bfi_was);
        H::State st{v.vr_dynamic_resolution.GetValue(g), player_panel ? panel_now : panel_was,
                    v.vr_bfi_set_dynamic_resolution.GetValue(g), v.vr_bfi_set_panel.GetValue(g)};
        st = H::OnPlayer(st, false, player_panel && panel_now != panel_was);
        H::Change c = H::OnBfi(bfi_was, bfi_now, st);
        if (player_panel) {
            c.state.panel = panel_now;
            c.state.panel_by_bfi = false;
        }
        const auto put = [g](auto& s, bool value) {
            if (s.GetValue(g) == value) {
                return;
            }
            if (g) {
                if (s.UsingGlobal()) {
                    s.SetValue(value);
                }
            } else {
                s.SetGlobal(false);
                s.SetValue(value);
            }
        };
        put(v.vr_dynamic_resolution, c.state.dynamic_resolution);
        put(v.vr_screens_in_projection, !c.state.panel);
        put(v.vr_bfi_set_dynamic_resolution, c.state.dynamic_resolution_by_bfi);
        put(v.vr_bfi_set_panel, c.state.panel_by_bfi);
        panel_clicked = false;
    }
    ConfigurationShared::ApplyPerGameSetting(
        &Settings::values.vr_immersive_depth, immersive_depth_scope,
        [this](s32) { return static_cast<u32>(immersive_depth_spin->value()); });
    ConfigurationShared::ApplyPerGameSetting(&Settings::values.vr_si_mode_register_offset,
                                             register_scope,
                                             [this](s32) { return register_spin->value(); });
    ConfigurationShared::ApplyPerGameSetting(
        &Settings::values.vr_immersive_eye_indicator, eye_scope,
        [this](s32) { return eye_edit->text().trimmed().toStdString(); });
    for (const auto& back : game_values) {
        back(); // AzaharFrame kiu: the running game's own values again
    }
}
