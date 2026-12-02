// Copyright 2016-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#include <map>
#include <QListWidgetItem>
#include "citra_qt/configuration/configure_audio.h"
#include "citra_qt/configuration/configure_camera.h"
#include "citra_qt/configuration/configure_debug.h"
#include "citra_qt/configuration/configure_dialog.h"
#include "citra_qt/configuration/configure_enhancements.h"
#include "citra_qt/configuration/configure_general.h"
#include "citra_qt/configuration/configure_graphics.h"
#include "citra_qt/configuration/configure_hotkeys.h"
#include "citra_qt/configuration/configure_hotkeys_controller.h"
#include "citra_qt/configuration/configure_input.h"
#include "citra_qt/configuration/configure_layout.h"
#include "citra_qt/configuration/configure_network.h"
#include "citra_qt/configuration/configure_storage.h"
#include "citra_qt/configuration/configure_system.h"
#include "citra_qt/configuration/configure_ui.h"
#include "citra_qt/configuration/frame_fit.h" // AzaharFrame qtfit
#ifdef ENABLE_FRAME_XR
#include "citra_qt/configuration/configure_frame_gamepads.h" // AzaharFrame qtfit
#endif
#include "citra_qt/hotkeys.h"
#include "common/settings.h"
#include "core/core.h"
#include "ui_configure.h"

ConfigureDialog::ConfigureDialog(QWidget* parent, HotkeyRegistry& registry_, Core::System& system_,
                                 QString gl_renderer, std::span<const QString> physical_devices,
                                 bool enable_web_config)
    : QDialog(parent), ui{std::make_unique<Ui::ConfigureDialog>()}, registry{registry_},
      system{system_}, is_powered_on{system.IsPoweredOn()},
      general_tab{std::make_unique<ConfigureGeneral>(this)},
      system_tab{std::make_unique<ConfigureSystem>(system, this)},
      input_tab{std::make_unique<ConfigureInput>(system, this)},
      hotkeys_tab{std::make_unique<ConfigureHotkeys>(this)},
      hotkeys_controller_tab{std::make_unique<ConfigureControllerHotkeys>(this)},
      graphics_tab{
          std::make_unique<ConfigureGraphics>(gl_renderer, physical_devices, is_powered_on, this)},
      enhancements_tab{std::make_unique<ConfigureEnhancements>(this)},
      layout_tab{std::make_unique<ConfigureLayout>(this)},
      audio_tab{std::make_unique<ConfigureAudio>(is_powered_on, this)},
      camera_tab{std::make_unique<ConfigureCamera>(this)},
      debug_tab{std::make_unique<ConfigureDebug>(is_powered_on, this)},
      storage_tab{std::make_unique<ConfigureStorage>(is_powered_on, this)},
      web_tab{std::make_unique<ConfigureWeb>(this)}, ui_tab{std::make_unique<ConfigureUi>(this)} {
    Settings::SetConfiguringGlobal(true);

    ui->setupUi(this);

    // AzaharFrame qtfit: each page in a scroll area (configuration/frame_fit.h)
    ui->tabWidget->addTab(new FrameFit::PageArea(general_tab.get(), this), tr("General"));
    ui->tabWidget->addTab(new FrameFit::PageArea(system_tab.get(), this), tr("System"));
    ui->tabWidget->addTab(new FrameFit::PageArea(input_tab.get(), this), tr("Input"));
    ui->tabWidget->addTab(new FrameFit::PageArea(hotkeys_controller_tab.get(), this), tr("Controller Hotkeys"));
    ui->tabWidget->addTab(new FrameFit::PageArea(hotkeys_tab.get(), this), tr("Keyboard Hotkeys"));
    ui->tabWidget->addTab(new FrameFit::PageArea(graphics_tab.get(), this), tr("Graphics"));
    ui->tabWidget->addTab(new FrameFit::PageArea(enhancements_tab.get(), this), tr("Enhancements"));
    ui->tabWidget->addTab(new FrameFit::PageArea(layout_tab.get(), this), tr("Layout"));
    ui->tabWidget->addTab(new FrameFit::PageArea(audio_tab.get(), this), tr("Audio"));
    ui->tabWidget->addTab(new FrameFit::PageArea(camera_tab.get(), this), tr("Camera"));
    ui->tabWidget->addTab(new FrameFit::PageArea(debug_tab.get(), this), tr("Debug"));
    ui->tabWidget->addTab(new FrameFit::PageArea(storage_tab.get(), this), tr("Storage"));
    ui->tabWidget->addTab(new FrameFit::PageArea(web_tab.get(), this), tr("Network"));
    ui->tabWidget->addTab(new FrameFit::PageArea(ui_tab.get(), this), tr("UI"));
#ifdef ENABLE_FRAME_XR // AzaharFrame qtfit: Controls > VR Gamepads
    gamepads_tab = std::make_unique<ConfigureFrameGamepads>(this);
    ui->tabWidget->addTab(new FrameFit::PageArea(gamepads_tab.get(), this), tr("VR Gamepads"));
#endif

    hotkeys_tab->Populate(registry);
    hotkeys_controller_tab->Populate(registry);
    PopulateSelectionList();

    connect(ui_tab.get(), &ConfigureUi::LanguageChanged, this, &ConfigureDialog::OnLanguageChanged);
    connect(ui->selectorList, &QListWidget::itemSelectionChanged, this,
            &ConfigureDialog::UpdateVisibleTabs);

    FrameFit::ToScreen(this); // AzaharFrame qtfit: was adjustSize(), taller than any screen
    ui->selectorList->setCurrentRow(0);

    // Set up used key list synchronisation
    connect(input_tab.get(), &ConfigureInput::InputKeysChanged, hotkeys_tab.get(),
            &ConfigureHotkeys::OnInputKeysChanged);
    connect(hotkeys_tab.get(), &ConfigureHotkeys::HotkeysChanged, input_tab.get(),
            &ConfigureInput::OnHotkeysChanged);
    connect(input_tab.get(), &ConfigureInput::ClearHotkey, hotkeys_tab.get(),
            &ConfigureHotkeys::OnClearBinding);
    connect(hotkeys_tab.get(), &ConfigureHotkeys::ClearInputBinding, input_tab.get(),
            &ConfigureInput::OnClearBinding);
    // Synchronise lists upon initialisation
    input_tab->EmitInputKeysChanged();
    hotkeys_tab->EmitHotkeysChanged();
}

ConfigureDialog::~ConfigureDialog() = default;

void ConfigureDialog::SetConfiguration() {
    general_tab->SetConfiguration();
    system_tab->SetConfiguration();
    input_tab->LoadConfiguration();
    graphics_tab->SetConfiguration();
    enhancements_tab->SetConfiguration();
    layout_tab->SetConfiguration();
    audio_tab->SetConfiguration();
    camera_tab->SetConfiguration();
    debug_tab->SetConfiguration();
    web_tab->SetConfiguration();
    ui_tab->SetConfiguration();
    storage_tab->SetConfiguration();
}

void ConfigureDialog::ApplyConfiguration() {
    general_tab->ApplyConfiguration();
    system_tab->ApplyConfiguration();
    input_tab->ApplyConfiguration();
    input_tab->ApplyProfile();
    hotkeys_tab->ApplyConfiguration(registry);
    hotkeys_controller_tab->ApplyConfiguration(registry);
    graphics_tab->ApplyConfiguration();
    enhancements_tab->ApplyConfiguration();
    layout_tab->ApplyConfiguration();
    audio_tab->ApplyConfiguration();
    camera_tab->ApplyConfiguration();
    debug_tab->ApplyConfiguration();
    web_tab->ApplyConfiguration();
    ui_tab->ApplyConfiguration();
    storage_tab->ApplyConfiguration();
    system.ApplySettings();
    Settings::LogSettings();
}

Q_DECLARE_METATYPE(QList<QWidget*>);

void ConfigureDialog::PopulateSelectionList() {
    ui->selectorList->clear();

    const std::array<std::pair<QString, QList<QWidget*>>, 5> items{
        {{tr("General"), {general_tab.get(), web_tab.get(), debug_tab.get(), ui_tab.get()}},
         {tr("System"), {system_tab.get(), camera_tab.get(), storage_tab.get()}},
         {tr("Graphics"), {enhancements_tab.get(), layout_tab.get(), graphics_tab.get()}},
         {tr("Audio"), {audio_tab.get()}},
         {tr("Controls"),
          {input_tab.get(),
#ifdef ENABLE_FRAME_XR // AzaharFrame qtfit
           gamepads_tab.get(),
#endif
           hotkeys_controller_tab.get(), hotkeys_tab.get()}}}};

    for (const auto& entry : items) {
        auto* const item = new QListWidgetItem(entry.first);
        item->setData(Qt::UserRole, QVariant::fromValue(entry.second));

        ui->selectorList->addItem(item);
    }
}

void ConfigureDialog::OnLanguageChanged(const QString& locale) {
    emit LanguageChanged(locale);
    // first apply the configuration, and then restore the display
    ApplyConfiguration();
    RetranslateUI();
    SetConfiguration();
}

void ConfigureDialog::RetranslateUI() {
    int old_row = ui->selectorList->currentRow();
    int old_index = ui->tabWidget->currentIndex();
    ui->retranslateUi(this);
    PopulateSelectionList();
    // restore selection after repopulating
    ui->selectorList->setCurrentRow(old_row);
    ui->tabWidget->setCurrentIndex(old_index);

    general_tab->RetranslateUI();
    system_tab->RetranslateUI();
    input_tab->RetranslateUI();
    hotkeys_tab->RetranslateUI();
    hotkeys_controller_tab->RetranslateUI();
    graphics_tab->RetranslateUI();
    enhancements_tab->RetranslateUI();
    layout_tab->RetranslateUI();
    audio_tab->RetranslateUI();
    camera_tab->RetranslateUI();
    debug_tab->RetranslateUI();
    web_tab->RetranslateUI();
    ui_tab->RetranslateUI();
    storage_tab->RetranslateUI();
}

void ConfigureDialog::UpdateVisibleTabs() {
    const auto items = ui->selectorList->selectedItems();
    if (items.isEmpty())
        return;

    const std::map<QWidget*, QString> widgets = {
        {general_tab.get(), tr("General")},
        {system_tab.get(), tr("System")},
        {input_tab.get(), tr("Input")},
        {hotkeys_tab.get(), tr("Keyboard Hotkeys")},
        {hotkeys_controller_tab.get(), tr("Controller Hotkeys")},
        {enhancements_tab.get(), tr("Enhancements")},
        {layout_tab.get(), tr("Layout")},
        {graphics_tab.get(), tr("Advanced")},
        {audio_tab.get(), tr("Audio")},
        {camera_tab.get(), tr("Camera")},
        {debug_tab.get(), tr("Debug")},
        {storage_tab.get(), tr("Storage")},
        {web_tab.get(), tr("Network")},
        {ui_tab.get(), tr("UI")},
#ifdef ENABLE_FRAME_XR // AzaharFrame qtfit
        {gamepads_tab.get(), tr("VR Gamepads")},
#endif
    };

    ui->tabWidget->clear();

    const QList<QWidget*> tabs = qvariant_cast<QList<QWidget*>>(items[0]->data(Qt::UserRole));

    for (const auto tab : tabs) {
        // AzaharFrame qtfit: the page's scroll area, so the page stays in it
        QWidget* const area = FrameFit::AreaOf(tab);
        ui->tabWidget->addTab(area ? area : tab, widgets.at(tab));
    }
}
