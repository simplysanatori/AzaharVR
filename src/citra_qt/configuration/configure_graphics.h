// Copyright 2016-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#pragma once

#include <memory>
#include <span>
#include <QString>
#include <QWidget>
#include "common/common_types.h" // AzaharFrame kiumode: u64

namespace Ui {
class ConfigureGraphics;
}

namespace ConfigurationShared {
enum class CheckState;
}

class ConfigureFrameVr; // AzaharFrame

class ConfigureGraphics : public QWidget {
    Q_OBJECT

public:
    /// AzaharFrame kiumode: `title_id` the game whose Properties these are (0: global).
    explicit ConfigureGraphics(QString gl_renderer, std::span<const QString> physical_devices,
                               bool is_powered_on, QWidget* parent = nullptr, u64 title_id = 0);
    ~ConfigureGraphics() override;

    void ApplyConfiguration();
    void RetranslateUI();
    void SetConfiguration();

    void UpdateBackgroundColorButton(const QColor& color);

private:
    void SetupPerGameUI();
    /// AzaharFrame xfergpu: each Accurate Image Copies choice's tooltip (Qt::ToolTipRole), and
    /// the box's own for the current one
    void SetImageCopyAccuracyTips();
    void SetPhysicalDeviceComboVisibility(int index);

    ConfigurationShared::CheckState use_hw_shader;
    ConfigurationShared::CheckState shaders_accurate_mul;
    ConfigurationShared::CheckState shaders_fast_precision;
    ConfigurationShared::CheckState use_disk_shader_cache;
    ConfigurationShared::CheckState use_vsync;
    ConfigurationShared::CheckState use_skip_duplicate_frames;
    ConfigurationShared::CheckState use_limit_frames_ahead_of_gpu;
    ConfigurationShared::CheckState use_display_refresh_rate_detection;
    ConfigurationShared::CheckState async_shader_compilation;
    ConfigurationShared::CheckState async_presentation;
    ConfigurationShared::CheckState spirv_shader_gen;
    ConfigurationShared::CheckState disable_spirv_optimizer;
    ConfigurationShared::CheckState simulate_3ds_gpu_timings;
    ConfigurationShared::CheckState pace_render_ahead; // AzaharVR timing
    std::unique_ptr<Ui::ConfigureGraphics> ui;
    QColor bg_color;
    ConfigureFrameVr* frame_vr = nullptr; // AzaharFrame: the VR group (immersive mode)
};
