// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "citra_qt/configuration/configure_frame_gamepads.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include "common/logging/log.h"
#include "common/settings.h"
#include "core/frontend/frame_desktop_pads.h"
#include "frame_xr/input/devices.h"
#include "frame_xr/input/gamepads.h"
#include "frame_xr/menu/pad_editor.h"

namespace {

namespace In = FrameXr::Input;
namespace Menu = FrameXr::Menu;

// Input::Devices for the editor: gamepads only (VR's Edit Controls has the mouse and keyboard).
class SystemPadBackend final : public Menu::PadBackend {
public:
    std::vector<Menu::PadDevice> Devices() override {
        std::vector<Menu::PadDevice> out;
        for (const In::DeviceInfo& d : In::Devices::List()) {
            if (d.kind == In::DeviceKind::Gamepad) {
                out.push_back({d.id, d.name,
                               Menu::NamesFor(static_cast<int>(d.type), d.steam_input),
                               d.connected});
            }
        }
        return out;
    }
    Menu::RemapTable Table(const std::string& id) override {
        return In::ControlTableOf(In::Devices::GetMapping(id), ByLabel(id));
    }
    Menu::RemapTable DefaultTable(const std::string& id) override {
        return In::ControlTableOf(In::Devices::GetDefaultMapping(id), ByLabel(id));
    }
    Menu::RemapSticks Sticks(const std::string& id) override {
        const In::GamepadMapping m = In::Devices::GetMapping(id);
        return {m.analogs[0], m.analogs[1]};
    }
    Menu::RemapSticks DefaultSticks(const std::string& id) override {
        const In::GamepadMapping m = In::Devices::GetDefaultMapping(id);
        return {m.analogs[0], m.analogs[1]};
    }
    bool Enabled(const std::string& id) override {
        return In::Devices::GetMapping(id).enabled;
    }
    bool SetEnabled(const std::string& id, bool enabled) override {
        In::GamepadMapping m = In::Devices::GetMapping(id);
        m.enabled = enabled;
        return In::Devices::SetMapping(id, m);
    }
    // As VR's Edit Controls saves a gamepad (menu_panel.cpp, EditChanged)
    bool Save(const std::string& id, const Menu::RemapTable& table,
              const Menu::RemapSticks& sticks) override {
        In::GamepadMapping m =
            In::WithControlTable(In::Devices::GetMapping(id), table, ByLabel(id));
        m.analogs = {sticks[0], sticks[1]};
        return In::Devices::SetMapping(id, m);
    }
    bool Reset(const std::string& id) override {
        return In::Devices::ResetMapping(id);
    }
    bool BeginListen(const std::string& id) override {
        listen_by_label = ByLabel(id);
        return In::Devices::BeginListen(id);
    }
    Heard Poll() override {
        using S = In::GamepadHub::ListenResult::State;
        const In::GamepadHub::ListenResult r = In::Devices::PollListen();
        Heard h;
        switch (r.state) {
        case S::Listening:
            h.state = Heard::State::Listening;
            break;
        case S::Pressed:
            h.state = Heard::State::Pressed;
            h.control = In::ControlOfPadInput(r.input, listen_by_label);
            break;
        case S::Gone:
            h.state = Heard::State::Gone;
            break;
        default:
            h.state = Heard::State::Idle;
            break;
        }
        for (std::size_t i = 0; i < h.sticks.size() && i < r.sticks.size(); i++) {
            h.sticks[i] = r.sticks[i];
        }
        return h;
    }
    void CancelListen() override {
        In::Devices::CancelListen();
    }

private:
    static bool ByLabel(const std::string& id) {
        for (const In::DeviceInfo& d : In::Devices::List()) {
            if (d.id == id) {
                return In::ReportsByLabel(d.type, d.steam_input);
            }
        }
        return false;
    }
    bool listen_by_label = false;
};

} // namespace

// Draft strings (AzaharFrame qtfit): the owner words them.
ConfigureFrameGamepads::ConfigureFrameGamepads(QWidget* parent)
    : QWidget(parent), backend(std::make_unique<SystemPadBackend>()),
      editor(std::make_unique<Menu::PadEditor>(*backend)) {
    setObjectName(QStringLiteral("ConfigureFrameGamepads")); // the test driver finds it
    auto* layout = new QVBoxLayout(this);

    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Gamepad")));
    device_combo = new QComboBox;
    device_combo->setToolTip(tr(
        "A gamepad's controls, on the desktop, in Flat and in VR. The same as Edit Controls in the "
        "VR menu."));
    device_combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    top->addWidget(device_combo, 1);
    use_device = new QCheckBox(tr("Use This Device"));
    top->addWidget(use_device);
    input_page_note = new QLabel;
    input_page_note->setPixmap(
        style()->standardIcon(QStyle::SP_MessageBoxInformation).pixmap(QSize(16, 16)));
    input_page_note->setToolTip(tr("This profile maps a gamepad on the Input page: on the "
                                   "desktop, those controls are used, these in Flat and VR."));
    top->addWidget(input_page_note);
    layout->addLayout(top);

    none_label = new QLabel(tr("No Gamepads Connected"));
    none_label->setAlignment(Qt::AlignCenter);
    layout->addWidget(none_label);

    chips_box = new QWidget;
    auto* grid = new QGridLayout(chips_box);
    grid->setContentsMargins(0, 0, 0, 0);
    const auto chip = [this](int target) {
        auto* b = new QPushButton;
        b->setObjectName(QStringLiteral("padChip%1").arg(target)); // the test driver finds it
        b->setMinimumWidth(110);
        connect(b, &QPushButton::clicked, this, [this, target] { Choose(target); });
        return b;
    };
    const auto group = [&](const QString& title,
                           std::initializer_list<std::pair<QString, int>> rows, int row,
                           int column) {
        auto* box = new QGroupBox(title);
        auto* form = new QGridLayout(box);
        int r = 0;
        for (const auto& [label, target] : rows) {
            form->addWidget(new QLabel(label), r, 0);
            QPushButton* b = chip(target);
            form->addWidget(b, r, 1);
            if (Menu::Remap::IsStick(target)) {
                stick_chips[target == Menu::DsButton::CirclePad ? 0 : 1] = b;
            } else {
                for (std::size_t i = 0; i < Menu::PadEditor::kButtons.size(); i++) {
                    if (Menu::PadEditor::kButtons[i] == target) {
                        button_chips[i] = b;
                    }
                }
            }
            r++;
        }
        form->setRowStretch(r, 1);
        grid->addWidget(box, row, column);
    };
    using namespace Menu::DsButton;
    group(tr("Face Buttons"), {{tr("A:"), A}, {tr("B:"), B}, {tr("X:"), X}, {tr("Y:"), Y}}, 0, 0);
    group(tr("Directional Pad"),
          {{tr("Up:"), Up}, {tr("Down:"), Down}, {tr("Left:"), Left}, {tr("Right:"), Right}}, 0, 1);
    group(tr("Shoulder Buttons"), {{tr("L:"), L}, {tr("R:"), R}, {tr("ZL:"), ZL}, {tr("ZR:"), ZR}},
          1, 0);
    group(tr("Misc."), {{tr("Start:"), Start}, {tr("Select:"), Select}, {tr("Home:"), Home}}, 1, 1);
    group(tr("Sticks"), {{tr("Circle Pad:"), CirclePad}, {tr("C-Stick:"), CStick}}, 2, 0);
    layout->addWidget(chips_box);

    status_label = new QLabel;
    status_label->setVisible(false);
    layout->addWidget(status_label);

    auto* bottom = new QHBoxLayout;
    bottom->addStretch(1);
    reset_button = new QPushButton(tr("Reset to Default"));
    bottom->addWidget(reset_button);
    layout->addLayout(bottom);
    layout->addStretch(1);

    listen_timer = new QTimer(this);
    listen_timer->setInterval(16);
    connect(listen_timer, &QTimer::timeout, this, &ConfigureFrameGamepads::Tick);
    refresh_timer = new QTimer(this);
    refresh_timer->setInterval(1000);
    connect(refresh_timer, &QTimer::timeout, this, [this] {
        if (editor->Listening() < 0 && In::Devices::Revision() != revision) {
            RefreshDevices();
        }
    });

    connect(device_combo, &QComboBox::currentIndexChanged, this,
            &ConfigureFrameGamepads::SelectDevice);
    connect(use_device, &QCheckBox::toggled, this, [this](bool on) {
        if (!editor->Selected().empty()) {
            backend->SetEnabled(editor->Selected(), on);
            revision = In::Devices::Revision();
            UpdateChips();
        }
    });
    connect(reset_button, &QPushButton::clicked, this, [this] {
        listen_timer->stop();
        editor->ResetToDefault();
        revision = In::Devices::Revision();
        UpdateChips();
    });

    RefreshDevices();
}

ConfigureFrameGamepads::~ConfigureFrameGamepads() = default;

void ConfigureFrameGamepads::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    RefreshDevices();
    refresh_timer->start();
}

void ConfigureFrameGamepads::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    refresh_timer->stop();
    listen_timer->stop();
    editor->Stop();
    UpdateChips();
}

void ConfigureFrameGamepads::RefreshDevices() {
    revision = In::Devices::Revision();
    const std::string keep = editor->Selected();
    const std::vector<Menu::PadDevice> pads = backend->Devices();
    {
        const QSignalBlocker block(device_combo);
        device_combo->clear();
        int select = -1;
        for (const Menu::PadDevice& d : pads) {
            QString name = QString::fromStdString(d.name);
            if (!d.connected) {
                name = tr("%1 (Not Connected)").arg(name);
            }
            device_combo->addItem(name, QString::fromStdString(d.id));
            if (d.id == keep) {
                select = device_combo->count() - 1;
            }
        }
        if (select < 0 && device_combo->count() > 0) {
            select = 0;
        }
        device_combo->setCurrentIndex(select);
    }
    SelectDevice(device_combo->currentIndex());
}

void ConfigureFrameGamepads::SelectDevice(int index) {
    listen_timer->stop();
    const std::string id =
        index >= 0 ? device_combo->itemData(index).toString().toStdString() : std::string{};
    editor->Select(id); // again for the same pad: its mapping as saved now
    UpdateChips();
}

void ConfigureFrameGamepads::Choose(int target) {
    editor->SetShare(Settings::values.vr_share_buttons.GetValue() != 0); // Share Buttons
    editor->Choose(target);
    if (editor->Listening() >= 0) {
        since_tick.restart();
        listen_timer->start();
    }
    UpdateChips();
}

void ConfigureFrameGamepads::Tick() {
    const float seconds = static_cast<float>(since_tick.restart()) / 1000.0f;
    const Menu::Remap::Event e = editor->Update(seconds);
    using Event = Menu::Remap::Event;
    if (e == Event::Moved || e == Event::Swapped || e == Event::Added || e == Event::Removed) {
        revision = In::Devices::Revision(); // our own change: no refresh for it
        LOG_INFO(Frontend, "Configure: Gamepads: {} {}", editor->Selected(),
                 e == Event::Swapped ? "swapped" : e == Event::Added ? "added"
                 : e == Event::Removed ? "removed" : "moved");
    }
    if (editor->Listening() < 0) {
        listen_timer->stop();
    }
    UpdateChips();
}

void ConfigureFrameGamepads::UpdateChips() {
    const bool have = !editor->Selected().empty();
    none_label->setVisible(!have);
    // A VR profile is VR's (its gamepads are these); a desktop one with a gamepad of its own
    // leaves these to VR. Read when the page shows, so a profile changed meanwhile counts.
    const auto& profile = Settings::values.current_input_profile;
    bool vr_profile = false;
    for (const std::string& b : profile.buttons) {
        vr_profile = vr_profile || b.find("engine:frame_xr") != std::string::npos;
    }
    input_page_note->setVisible(!vr_profile && !Input::FrameDesktopPads::Applies(profile));
    chips_box->setVisible(have);
    reset_button->setEnabled(have);
    use_device->setEnabled(have);
    {
        const QSignalBlocker block(use_device);
        use_device->setChecked(have && backend->Enabled(editor->Selected()));
    }
    const int listening = editor->Listening();
    const int countdown = editor->Countdown();
    const auto text = [&](int target) {
        if (target == listening) {
            QString t = !Menu::Remap::IsStick(target) ? tr("Press a Button")
                        : editor->Step() == 0         ? tr("Push the Stick Up")
                                                      : tr("Push the Stick Right");
            return countdown > 0 ? QStringLiteral("%1 (%2)").arg(t).arg(countdown) : t;
        }
        const std::string name = editor->Name(target);
        return name.empty() ? tr("[not set]") : QString::fromStdString(name);
    };
    for (std::size_t i = 0; i < button_chips.size(); i++) {
        if (button_chips[i]) {
            button_chips[i]->setText(text(Menu::PadEditor::kButtons[i]));
            button_chips[i]->setDown(Menu::PadEditor::kButtons[i] == listening);
        }
    }
    for (std::size_t i = 0; i < stick_chips.size(); i++) {
        if (stick_chips[i]) {
            stick_chips[i]->setText(text(Menu::PadEditor::kSticks[i]));
            stick_chips[i]->setDown(Menu::PadEditor::kSticks[i] == listening);
        }
    }
    status_label->setVisible(editor->SaveFailed());
    status_label->setText(tr("Could not save the gamepad's controls."));
}
