// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame qtfit: Configure > Controls > Gamepads: Edit Controls for a gamepad, on the desktop.
// A gamepad's controls live in user/controller-mappings.txt (Input::Devices): VR merges them in
// its hub, a desktop start in the 3DS services (core/frontend/frame_desktop_pads.h), on top of the
// keys, unless the profile maps a gamepad on the Input page. VR's Edit Controls edits the same file
// the same way (pick a 3DS button, press the gamepad's button, a 3DS button that had it takes the
// old one). Changes are saved at once, as in VR. The logic is frame_xr/menu/pad_editor.h (unit
// tested); this is its view.

#pragma once

#include <array>
#include <memory>
#include <QElapsedTimer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QTimer;

namespace FrameXr::Menu {
class PadBackend;
class PadEditor;
} // namespace FrameXr::Menu

class ConfigureFrameGamepads : public QWidget {
    Q_OBJECT

public:
    explicit ConfigureFrameGamepads(QWidget* parent = nullptr);
    ~ConfigureFrameGamepads() override;

    void RetranslateUI() {}

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void RefreshDevices();
    void SelectDevice(int index);
    void Choose(int target);
    void Tick();
    void UpdateChips();

    std::unique_ptr<FrameXr::Menu::PadBackend> backend;
    std::unique_ptr<FrameXr::Menu::PadEditor> editor;

    QComboBox* device_combo = nullptr;
    QCheckBox* use_device = nullptr;
    QLabel* none_label = nullptr;
    QLabel* input_page_note = nullptr; ///< the profile maps a gamepad on the Input page
    QLabel* status_label = nullptr;
    QWidget* chips_box = nullptr;
    QPushButton* reset_button = nullptr;
    std::array<QPushButton*, 15> button_chips{};
    std::array<QPushButton*, 2> stick_chips{};

    QTimer* listen_timer = nullptr;  ///< ~60 Hz while a 3DS button listens
    QTimer* refresh_timer = nullptr; ///< 1 s: gamepads plugged in, VR's Edit Controls' changes
    QElapsedTimer since_tick;
    uint32_t revision = 0;
};
