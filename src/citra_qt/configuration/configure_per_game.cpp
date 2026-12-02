// Copyright 2022-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

// Copyright 2020 yuzu Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#include <utility>
#include <vector>
#include <QMessageBox>
#include <QPushButton>
#include <QString>
#include <fmt/format.h>
#include "citra_qt/configuration/config.h"
#include "citra_qt/configuration/configure_audio.h"
#include "citra_qt/configuration/configure_cheats.h"
#include "citra_qt/configuration/configure_debug.h"
#include "citra_qt/configuration/configure_enhancements.h"
#include "citra_qt/configuration/configure_general.h"
#include "citra_qt/configuration/configure_graphics.h"
#include "citra_qt/configuration/configure_layout.h"
#include "citra_qt/configuration/configure_per_game.h"
#include "citra_qt/configuration/configure_system.h"
#include "citra_qt/configuration/frame_fit.h" // AzaharFrame qtfit
#include "citra_qt/util/util.h"
#include "common/file_util.h"
#include "core/core.h"
#include "core/loader/loader.h"
#include "core/loader/smdh.h"
#include "ui_configure_per_game.h"

ConfigurePerGame::ConfigurePerGame(QWidget* parent, u64 title_id_, const QString& file_name,
                                   QString gl_renderer, std::span<const QString> physical_devices,
                                   Core::System& system_)
    : QDialog(parent), ui(std::make_unique<Ui::ConfigurePerGame>()),
      filename{file_name.toStdString()}, title_id{title_id_}, system{system_} {
    const auto config_file_name = title_id == 0 ? std::string(FileUtil::GetFilename(filename))
                                                : fmt::format("{:016X}", title_id);
    game_config = std::make_unique<QtConfig>(config_file_name, QtConfig::ConfigType::PerGameConfig);

    const bool is_powered_on = system.IsPoweredOn();
    audio_tab = std::make_unique<ConfigureAudio>(is_powered_on, this);
    general_tab = std::make_unique<ConfigureGeneral>(this);
    enhancements_tab = std::make_unique<ConfigureEnhancements>(this);
    layout_tab = std::make_unique<ConfigureLayout>(this);
    graphics_tab =
        std::make_unique<ConfigureGraphics>(gl_renderer, physical_devices, is_powered_on, this,
                                            title_id); // AzaharFrame kiumode
    system_tab = std::make_unique<ConfigureSystem>(system, this);
    debug_tab = std::make_unique<ConfigureDebug>(is_powered_on, this);
    cheat_tab = std::make_unique<ConfigureCheats>(system.CheatEngine(), title_id, this);
    cheat_tab->SetGamePath(filename); // AzaharFrame cheats

    ui->setupUi(this);

    // AzaharFrame qtfit: each page in a scroll area (configuration/frame_fit.h)
    ui->tabWidget->addTab(new FrameFit::PageArea(general_tab.get(), this), tr("General"));
    ui->tabWidget->addTab(new FrameFit::PageArea(system_tab.get(), this), tr("System"));
    ui->tabWidget->addTab(new FrameFit::PageArea(enhancements_tab.get(), this), tr("Enhancements"));
    ui->tabWidget->addTab(new FrameFit::PageArea(layout_tab.get(), this), tr("Layout"));
    ui->tabWidget->addTab(new FrameFit::PageArea(graphics_tab.get(), this), tr("Graphics"));
    ui->tabWidget->addTab(new FrameFit::PageArea(audio_tab.get(), this), tr("Audio"));
    ui->tabWidget->addTab(new FrameFit::PageArea(debug_tab.get(), this), tr("Debug"));
    ui->tabWidget->addTab(new FrameFit::PageArea(cheat_tab.get(), this), tr("Cheats"));

    setFocusPolicy(Qt::ClickFocus);
    setWindowTitle(tr("Properties"));

    scene = new QGraphicsScene;
    ui->icon_view->setScene(scene);

    if (system.IsPoweredOn()) {
        QPushButton* apply_button = ui->buttonBox->addButton(QDialogButtonBox::Apply);
        connect(apply_button, &QAbstractButton::clicked, this,
                &ConfigurePerGame::HandleApplyButtonClicked);
    }

    connect(ui->button_reset_per_game, &QPushButton::clicked, this,
            &ConfigurePerGame::ResetDefaults);

    connect(ui->buttonBox, &QDialogButtonBox::accepted, this,
            &ConfigurePerGame::HandleAcceptedEvent);

    LoadConfiguration();
    FrameFit::ToScreen(this); // AzaharFrame qtfit: never taller than the screen
}

ConfigurePerGame::~ConfigurePerGame() = default;

void ConfigurePerGame::ShowCheatsTab() {
    ui->tabWidget->setCurrentWidget(FrameFit::AreaOf(cheat_tab.get())); // AzaharFrame qtfit
}

void ConfigurePerGame::ResetDefaults() {
    const auto config_file_name = title_id == 0 ? filename : fmt::format("{:016X}", title_id);
    QMessageBox::StandardButton answer = QMessageBox::question(
        this, QStringLiteral("Azahar"),
        tr("Are you sure you want to <b>reset your settings for this application</b>?"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

    if (answer == QMessageBox::No) {
        return;
    }

    FileUtil::Delete(fmt::format("{}/custom/{}.ini",
                                 FileUtil::GetUserPath(FileUtil::UserPath::ConfigDir),
                                 config_file_name));
    close();
}

void ConfigurePerGame::HandleAcceptedEvent() {
    if (FrameFit::PageOf(ui->tabWidget->currentWidget()) == cheat_tab.get()) { // AzaharFrame qtfit
        cheat_tab->ApplyConfiguration();
    }
    accept();
}

void ConfigurePerGame::ApplyConfiguration() {
    general_tab->ApplyConfiguration();
    system_tab->ApplyConfiguration();
    enhancements_tab->ApplyConfiguration();
    layout_tab->ApplyConfiguration();
    graphics_tab->ApplyConfiguration();
    audio_tab->ApplyConfiguration();
    debug_tab->ApplyConfiguration();

    system.ApplySettings();
    Settings::LogSettings();

    game_config->Save();
}

void ConfigurePerGame::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QDialog::changeEvent(event);
}

void ConfigurePerGame::RetranslateUI() {
    ui->retranslateUi(this);
}

void ConfigurePerGame::HandleApplyButtonClicked() {
    ApplyConfiguration();
    if (FrameFit::PageOf(ui->tabWidget->currentWidget()) == cheat_tab.get()) { // AzaharFrame qtfit
        cheat_tab->ApplyConfiguration();
    }
}

void ConfigurePerGame::LoadConfiguration() {
    if (filename.empty()) {
        return;
    }

    ui->display_title_id->setText(
        QStringLiteral("%1").arg(title_id, 16, 16, QLatin1Char{'0'}).toUpper());

    std::unique_ptr<Loader::AppLoader> loader_ptr;
    Loader::AppLoader* loader;
    if (system.IsPoweredOn()) {
        loader = &system.GetAppLoader();
    } else {
        loader_ptr = Loader::GetLoader(filename);
        loader = loader_ptr.get();
    }

    std::string title;
    if (loader && loader->ReadTitle(title, false) == Loader::ResultStatus::Success)
        ui->display_name->setText(QString::fromStdString(title));

    std::vector<u8> bytes;
    if (loader && loader->ReadIcon(bytes, false) == Loader::ResultStatus::Success) {
        scene->clear();

        QPixmap map = GetQPixmapFromSMDH(bytes);
        scene->addPixmap(map.scaled(ui->icon_view->width(), ui->icon_view->height(),
                                    Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    }

    ui->display_filepath->setText(QString::fromStdString(filename));

    if (loader) { // none reads a DS, GBA or Game Boy game
        ui->display_format->setText(QString::fromStdString(Loader::GetFileTypeString(
            loader->GetFileType(), loader->IsFileCompressed(), loader->IsFileBundle())));
    }

    const auto valueText = ReadableByteSize(FileUtil::GetSize(filename));
    ui->display_size->setText(valueText);
}
