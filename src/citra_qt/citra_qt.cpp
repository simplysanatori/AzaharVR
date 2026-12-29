// Copyright 2024-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#include <algorithm> // AzaharFrame
#include <array>     // AzaharFrame layout
#include <chrono>    // AzaharFrame
#include <clocale>
#include <cstdlib> // AzaharFrame fdm
#include <cstring> // AzaharFrame fdm
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <thread>
#include <unordered_map>
#include <QBuffer>
#include <QAbstractButton> // AzaharFrame qtfit
#include <QDialogButtonBox> // AzaharFrame qtfit: the Configure test pictures
#include <QListWidget>      // AzaharFrame qtfit
#include <QScreen>
#include <QScrollArea> // AzaharFrame qtfit: the pad nav test
#include <QScrollBar>
#include <QTabWidget>       // AzaharFrame qtfit
#include <QFileDialog>
#include <QFutureWatcher>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QTimer>
#include <QMessageBox>
#include <QPalette>
#include <QSysInfo>
#include <QtConcurrent/QtConcurrentMap>
#include <QtConcurrent/QtConcurrentRun>
#include <QtGui>
#include <QtWidgets>
#include <boost/algorithm/string/replace.hpp>
#include <fmt/format.h>
#include <fmt/ostream.h>
#ifdef __APPLE__
#include <unistd.h> // for chdir
#endif
#ifdef _WIN32
#include <shlobj.h>
#include <windows.h>
#else
#include <getopt.h>
#endif
#if defined(__unix__) && !defined(__ANDROID__)
#include <QVariant>
#include <QtDBus/QDBusInterface>
#include <QtDBus/QtDBus>
#include "citra_qt/frame_test_env.h"
#include "common/linux/gamemode.h"
#elif defined(_WIN32) || defined(__ANDROID__)
#include <QVariant>
#include "citra_qt/frame_test_env.h"
#endif
#include "citra_meta/common_strings.h"
#include "citra_qt/aboutdialog.h"
#include "citra_qt/frame_open_folder.h" // AzaharFrame qtfiles
#include "citra_qt/applets/mii_selector.h"
#include "citra_qt/applets/swkbd.h"
#include "citra_qt/bootmanager.h"
#include "citra_qt/frame_preload_confirm.h" // AzaharFrame memguard
#include "citra_qt/frame_memwarn.h"         // AzaharFrame memwarn
#include "video_core/vr_dynamic_resolution.h" // AzaharFrame hangwatch
#include "video_core/custom_textures/preload_budget.h" // AzaharFrame memguard
#include "video_core/custom_textures/custom_tex_manager.h" // AzaharFrame savemem
#ifdef ENABLE_QT_CAMERA
#include "citra_qt/camera/qt_multimedia_camera.h"
#endif
#include "citra_qt/camera/still_image_camera.h"
#ifdef ENABLE_ALT_CORES
#include "citra_qt/frame_alt_cheats.h" // lane/cheats-dl
#include "citra_qt/frame_alt_mods.h"
#include "frame_cores/alt_core_host.h"
#include "frame_cores/profile_input.h"
#include "frame_cores/rom_info.h"
#endif
#ifdef ENABLE_FRAME_XR
#include "frame_xr/menu/cheats_tab.h"
#endif
#include "citra_qt/citra_qt.h"
#include "citra_qt/compatibility_list.h"
#include "citra_qt/configuration/config.h"
#include "citra_qt/configuration/configure_audio.h"
#include "citra_qt/configuration/configure_dialog.h"
#include "citra_qt/configuration/configure_general.h"
#include "citra_qt/configuration/configure_graphics.h" // AzaharFrame accxfer: test pictures
#include "citra_qt/configuration/configure_per_game.h"
#include "citra_qt/debugger/console.h"
#include "citra_qt/debugger/graphics/graphics.h"
#include "citra_qt/debugger/graphics/graphics_breakpoints.h"
#include "citra_qt/debugger/graphics/graphics_cmdlists.h"
#include "citra_qt/debugger/graphics/graphics_surface.h"
#include "citra_qt/debugger/graphics/graphics_tracing.h"
#include "citra_qt/debugger/graphics/graphics_vertex_shader.h"
#include "citra_qt/debugger/ipc/recorder.h"
#include "citra_qt/debugger/lle_service_modules.h"
#if MICROPROFILE_ENABLED
#include "citra_qt/debugger/profiler.h"
#endif
#include "citra_qt/debugger/registers.h"
#include "citra_qt/debugger/wait_tree.h"
#ifdef ENABLE_DISCORD_RPC
#include "citra_qt/discord.h"
#endif
#ifdef ENABLE_FFMPEG
#include "citra_qt/dumping/dumping_dialog.h"
#endif
#include "citra_qt/game_list.h"
#include "citra_qt/hotkeys.h"
#include "citra_qt/loading_screen.h"
#include "citra_qt/movie/movie_play_dialog.h"
#include "citra_qt/movie/movie_record_dialog.h"
#include "citra_qt/multiplayer/state.h"
#include "citra_qt/qt_image_interface.h"
#include "citra_qt/qt_swizzle.h"
#include "citra_qt/uisettings.h"
#include "common/play_time_manager.h"
#include "common/cover_strings.h" // AzaharVR
#include "common/frame_app.h" // AzaharVR appnames
#include "common/frame_product.h" // AzaharVR
// AzaharVR: builds with ENABLE_FRAME_XR off (common/, built either way: WindowLayoutOption, FrameAutosaveGates)
#include "common/frame_flat.h" // AzaharFrame flat3: flat mode's own screen layout
#include "common/stall_telemetry.h" // AzaharFrame stall
#ifdef ENABLE_QT_UPDATE_CHECKER
#include "citra_qt/update_checker.h"
#include "citra_qt/frame_open_link.h" // AzaharVR updatecheck
#include "citra_qt/update_prompt.h" // AzaharVR updatecheck
#ifdef __ANDROID__
#include "citra_qt/quest_update.h"
#else
#include "citra_qt/desktop_update.h"
#endif
#include "citra_qt/update_version.h" // AzaharVR updatecheck
#endif
#include "citra_qt/util/clickable_label.h"
#include "citra_qt/util/graphics_device_info.h"
#include "citra_qt/util/util.h"
#include "common/arch.h"
#include "common/common_paths.h"
#include "common/dynamic_library.h"
#include "common/cpu_affinity.h" // AzaharVR cpuwide
#include "common/file_util.h"
#include "common/diorama_layers.h"
#include "common/layer_depth.h"
#include "video_core/vr_hud_spacing.h"
#include "common/literals.h"
#include "common/logging/backend.h"
#include "common/logging/log.h"
#include "common/memory_detect.h"
#include "common/scm_rev.h"
#include "common/scope_exit.h"
#if CITRA_ARCH(x86_64)
#include "common/x64/cpu_detect.h"
#endif
#include "common/settings.h"
#include "common/ds_three_d_screen.h" // AzaharVR ds-follow3d
#include "common/string_util.h"
#include "common/tar_file.h"
#include "common/zstd_compression.h"
#include "core/arm/exception_handler.h"
#include "core/core.h"
#include "core/dumping/backend.h"
#include "core/file_sys/archive_extsavedata.h"
#include "core/file_sys/archive_source_sd_savedata.h"
#include "core/frontend/alt_screens.h"
#include "core/frontend/applets/default_applets.h"
#include "core/hle/service/am/am.h"
#include "core/hle/service/fs/archive.h"
#include "core/hle/service/nfc/nfc.h"
#include "core/loader/loader.h"
#include "core/movie.h"
#include "core/save_backup.h" // AzaharFrame savestate
#include "core/savestate.h"
#include "core/system_titles.h"
#include "input_common/main.h"
#include "ui_main.h"
#include "video_core/gpu.h"
#include "video_core/renderer_base.h"
#include "video_core/vr_hud_spacing.h" // AzaharFrame hudmove

#ifdef __APPLE__
#include "common/apple_authorization.h"
#include "common/apple_utils.h"
Q_IMPORT_PLUGIN(QDarwinCameraPermissionPlugin);
#endif

#ifdef ENABLE_DISCORD_RPC
#include "citra_qt/discord_impl.h"
#endif

#ifdef QT_STATICPLUGIN
Q_IMPORT_PLUGIN(QWindowsIntegrationPlugin);
#endif

#ifdef HAVE_SDL2
#include <SDL.h>
#endif

#include "core/file_sys/code_manifest.h" // AzaharVR timing: a mod for another build

#ifdef ENABLE_FRAME_XR // AzaharFrame
#include <csignal>
#ifdef __linux__
#include <dlfcn.h>  // AzaharFrame integ3: the display server going away
#include <unistd.h> // AzaharFrame integ3
#endif
#include "citra_qt/frame_branding.h"
#include "citra_qt/frame_cheats.h" // AzaharFrame cheatstab
#include "citra_qt/frame_dqxi.h" // AzaharVR dqxi
#include "citra_qt/frame_game_source.h" // AzaharVR dqxi
#include "citra_qt/frame_homebrew.h" // AzaharFrame emerald
#include "citra_qt/frame_ctgp7.h"    // AzaharFrame ctgp7
#ifdef ENABLE_ALT_CORES
#include "citra_qt/frame_cover_logins.h"
#include "citra_qt/frame_games.h" // AzaharVR: the Games tab
#endif
#include "core/hle/service/hid/hid.h" // AzaharFrame ctgp7: the installer's A
#include "citra_qt/frame_mirror.h"
#include "citra_qt/frame_mods.h"
#include "citra_qt/frame_texture_pack.h"  // AzaharFrame texparts: HasPack
#include "citra_qt/frame_texture_parts.h" // AzaharFrame texparts
#include "core/custom_tex/packs.h" // AzaharFrame catalog3
#include "citra_qt/frame_crash_guard.h" // AzaharFrame compat
#include "citra_qt/frame_crash_dialog.h" // AzaharFrame crashreport
#include "common/frame_crash.h"          // AzaharFrame crashreport
#include "core/frame_crash_report.h"     // AzaharFrame crashreport
#include "core/frame_weapon_models.h"    // AzaharFrame kiuguns
#include "core/cheats/online.h"         // AzaharFrame compat: the game's version
#include "core/loader/smdh.h"           // AzaharFrame compat: its region
#include "core/mods/compat.h"           // AzaharFrame compat
#include "core/mods/catalog.h" // AzaharFrame texui
#include "core/mods/library.h" // AzaharFrame catalog3
#include "citra_qt/frame_mode.h"
#include "core/frontend/emu_window.h"
#include "frame_xr/frame_xr.h"
#ifdef AZAHARVR_PC // AzaharVR: EnsureControllerModels; the Frame's font
#include <QFont>
#include <QFontDatabase>
#include <QProcess>
#include "citra_qt/frame_tools.h"
#include "frame_xr/picker/logo_loader.h"
#include "frame_xr/vis/controller_models.h"
#endif
#include "frame_xr/immersive.h"
#include "frame_xr/immersive_layout.h" // AzaharFrame natural: NaturalDepthPercent
#include "frame_xr/immersive_names.h"
#include "frame_xr/menu/tab_menu.h" // AzaharFrame autosave: Load State's card
#include "frame_xr/auto_shape.h"       // AzaharFrame fixes7
#include "frame_xr/controls_presets.h" // AzaharFrame reticle
#include "frame_xr/kiu_scan.h"          // AzaharFrame kiuguns: IsKidIcarus
#include "frame_xr/kiu_hooks.h"         // AzaharFrame kiuhook
#include "frame_xr/input/pokedaisy_3ds.h" // PokeDaisy3ds::IsSupportedTitle
#include "frame_xr/pokedaisy_3ds.h"     // Optional PokeDaisy 3DS mod
#include "frame_xr/sm3dl_hooks.h"       // AzaharVR sm3dl
#include "frame_xr/dq8_hooks.h"         // AzaharVR dq8
#include "frame_xr/kiu_first_person.h"   // AzaharFrame kiu131: Bottom Screen's old keys
#include "core/file_sys/mod_skip.h"     // AzaharFrame kiu132: a C-Stick mod left out of a run
#include "core/mods/aspect.h"           // AzaharFrame fixes7
#include "frame_xr/presets.h" // AzaharFrame vrqol
#include "frame_xr/render_margin.h" // AzaharFrame fovaxis
#include "frame_xr/per_game_keys.h" // AzaharFrame fixa
#include "frame_xr/shader_notice.h" // AzaharFrame stall
#include "frame_xr/swkbd.h" // AzaharFrame kbd
#include "citra_qt/frame_menu_sweep.h" // AzaharFrame qtfit
#include "citra_qt/frame_pad_nav.h" // AzaharFrame qtfit
#include "core/frontend/frame_desktop_pads.h" // AzaharFrame qtfit
#include "frame_xr/input/devices.h"            // AzaharFrame qtfit
#include "input_common/frame_xr.h"

namespace {
// --vr: the OpenXR instance (frame_xr) for the whole run, starting in VR; --flat: the same,
// starting flat (no session until the VR / flat chord). Without either, OpenXR is left alone.
bool g_frame_xr_requested = false;
bool g_frame_xr_start_flat = false;
#ifdef __ANDROID__
void* g_quest_android_vm = nullptr;
void* g_quest_android_activity = nullptr;
#endif
// AzaharVR: PC: why VR could not start in this run (the VR button's tooltip).
FrameXr::StartProblem g_frame_xr_problem = FrameXr::StartProblem::None;
// AzaharVR: PC: the arguments to start the app with again once it has closed (RestartOnExit).
std::optional<QStringList> g_frame_restart_args;
// The launcher's profile for flat without XR (SDL). With XR both modes use the Frame profile.
constexpr char kFlatGamepadProfile[] = "Flat Gamepad";
// Switches between VR and flat (writes the mode file); the XR thread's answer, the mode now.
// g_frame_xr_switch is the one way to switch, GUI thread: the chord (FrontendHooks::toggle_vr),
// the in-game menu's buttons (FrameMenuRequest), the status bar's VR button and the tests.
std::function<void(bool vr)> g_frame_xr_switch;
// AzaharFrame crashreport: Report a Problem with the game running now (Help, the VR menu's
// Settings, General, Help); set in ConnectMenuEvents, GUI thread.
std::function<void()> g_frame_report_problem;
// AzaharFrame flat: the status bar's "VR" button, shown while flat with OpenXR at hand.
QPushButton* g_frame_vr_button = nullptr;
// AzaharFrame polish: its partner in VR, "FLAT", in the same place (right of Volume) while
// Azahar's window shows in the headset; the in-game menu's Switch to Flat does the same.
QPushButton* g_frame_flat_button = nullptr;
// Flat-screen stereoscopic 3D toggle (cycles 2D -> SBS -> SBS Full), shown only while flat.
QPushButton* g_frame_sbs_button = nullptr;
void UpdateFrameSbsButton() {
    if (!g_frame_sbs_button) {
        return;
    }
    const bool in_vr = FrameXr::IsStarted() && FrameXr::WantsVr() && FrameXr::VrShowing();
    const bool show = !in_vr;
    g_frame_sbs_button->setVisible(show);
    g_frame_sbs_button->setEnabled(show);
    const auto mode = Settings::values.render_3d.GetValue();
    switch (mode) {
    case Settings::StereoRenderOption::SideBySide:
        g_frame_sbs_button->setText(QStringLiteral("SBS"));
        g_frame_sbs_button->setStyleSheet(
            QStringLiteral("QPushButton { font-weight: bold; color: #1a9fff; }"));
        break;
    case Settings::StereoRenderOption::SideBySideFull:
        g_frame_sbs_button->setText(QStringLiteral("SBS Full"));
        g_frame_sbs_button->setStyleSheet(
            QStringLiteral("QPushButton { font-weight: bold; color: #1a9fff; }"));
        break;
    case Settings::StereoRenderOption::Off:
        g_frame_sbs_button->setText(QStringLiteral("2D"));
        g_frame_sbs_button->setStyleSheet(QStringLiteral("QPushButton { font-weight: bold; }"));
        break;
    default:
        g_frame_sbs_button->setText(QStringLiteral("3D"));
        g_frame_sbs_button->setStyleSheet(
            QStringLiteral("QPushButton { font-weight: bold; color: #1a9fff; }"));
        break;
    }
}
void UpdateFrameVrButton() {
    if (g_frame_vr_button) {
        // AzaharVR: on a PC also without OpenXR: it then starts the app again in VR.
        const bool show = FrameXr::IsStarted() ? !FrameXr::WantsVr() && !FrameXr::VrShowing()
                                               : Common::FrameProduct::kPc;
        g_frame_vr_button->setVisible(show);
        g_frame_vr_button->setEnabled(show);
    }
    if (g_frame_flat_button) {
        const bool show = FrameXr::IsStarted() && FrameXr::WantsVr() && FrameXr::VrShowing();
        g_frame_flat_button->setVisible(show);
        g_frame_flat_button->setEnabled(show);
    }
    UpdateFrameSbsButton();
}
// AzaharVR: PC: why VR could not start, for the player.
QString FrameVrProblemText(FrameXr::StartProblem problem) {
    switch (problem) {
    case FrameXr::StartProblem::None:
        break;
    case FrameXr::StartProblem::NotVulkan:
        return GMainWindow::tr("VR needs Vulkan. Change the Graphics API and try again.");
    case FrameXr::StartProblem::NoLoader:
#ifdef _WIN32
        return GMainWindow::tr("openxr_loader.dll is missing. Unzip Azahar VR again.");
#else
        return GMainWindow::tr("The OpenXR loader is not installed.");
#endif
    case FrameXr::StartProblem::NoRuntime:
        return GMainWindow::tr("Set SteamVR as the OpenXR runtime and try again.");
    case FrameXr::StartProblem::NoHeadset:
        return GMainWindow::tr("No headset found. Connect it in SteamVR and try again.");
    case FrameXr::StartProblem::Vulkan:
        return GMainWindow::tr("VR could not start on this graphics card. See the log.");
    }
    return {};
}
// AzaharVR: PC: VR was asked for and could not start: say why, once the window shows.
void ShowFrameVrProblem(GMainWindow* window, FrameXr::StartProblem problem) {
    g_frame_xr_problem = problem;
    if (g_frame_vr_button) {
        g_frame_vr_button->setToolTip(FrameVrProblemText(problem));
    }
    QTimer::singleShot(0, window, [window, problem] {
        QMessageBox::information(window, GMainWindow::tr("VR Not Available"),
                                 FrameVrProblemText(problem));
    });
}
// AzaharVR: PC: closes the app and starts it again in VR. VR needs its own Vulkan device from
// OpenXR, so it cannot begin in a run that started without.
void RestartInVr(GMainWindow* window, const QString& game) {
    g_frame_restart_args = QStringList{QStringLiteral("--vr")};
    if (!game.isEmpty()) {
        g_frame_restart_args->append(game);
    }
    LOG_INFO(Frontend, "xr: starting again in VR");
    if (!window->close()) {
        g_frame_restart_args.reset(); // the player chose to stay
    }
}
// AzaharVR: starts the app again when it goes out of scope, if asked to. Made before the window,
// so that the window has saved its settings by then.
struct RestartOnExit {
    ~RestartOnExit() {
        if (g_frame_restart_args) {
            QProcess::startDetached(QCoreApplication::applicationFilePath(),
                                    *g_frame_restart_args);
        }
    }
};
// AzaharVR: PC: the profile for this run, one for VR and one for a normal start, so neither
// overwrites the other. A normal start without one (1.3.0 replaced it) gets the keyboard back.
void ChoosePcInputProfile(bool vr) {
    auto& values = Settings::values;
    if (InputCommon::FrameXr::ProfileUsesFrameXr(values.current_input_profile) == vr) {
        return;
    }
    if (const auto index = InputCommon::FrameXr::FindProfile(values.input_profiles, vr)) {
        Settings::LoadProfile(*index);
    } else {
        Settings::CreateProfile(vr ? "VR" : "Keyboard");
        auto& profile = values.current_input_profile;
        if (vr) {
            InputCommon::FrameXr::ApplyDefaultProfile(profile);
        } else {
            for (int i = 0; i < Settings::NativeButton::NumButtons; ++i) {
                profile.buttons[i] =
                    InputCommon::GenerateKeyboardParam(QtConfig::default_buttons[i]);
            }
            for (int i = 0; i < Settings::NativeAnalog::NumAnalogs; ++i) {
                const auto& keys = QtConfig::default_analogs[i];
                profile.analogs[i] = InputCommon::GenerateAnalogParamFromKeys(
                    keys[0], keys[1], keys[2], keys[3], keys[4], 0.5f);
            }
            profile.motion_device =
                "engine:motion_emu,update_period:100,sensitivity:0.01,tilt_clamp:90.0";
        }
        Settings::SaveProfile(values.current_input_profile_index);
    }
    LOG_INFO(Frontend, "input profile {} ({})", values.current_input_profile.name,
             vr ? "VR" : "normal start");
}
std::function<void(bool vr)> g_frame_xr_mode_changed;
// SIGTERM / SIGINT: stop the game and quit, so the XR session ends cleanly.
volatile std::sig_atomic_t g_frame_xr_terminate = 0;
void FrameXrOnSignal(int) {
    g_frame_xr_terminate = 1;
}

#ifdef __linux__
// AzaharFrame integ3: the display server going away (gamescope or Xwayland ending, the session
// logging out or shutting down, a mock run's X server stopped with it) is not a crash of ours.
// Xlib's default handler calls exit() on whichever thread saw it (SDL's pump thread, in SDL3's
// X11 code), and the static destructors then run under the other threads: ~SDLState joined
// the pump thread from itself (std::system_error, SIGABRT), and the next start said "Azahar
// Crashed". Qt's own xcb reader calls exit(1) instead, which left the run marker ("Closed
// Unexpectedly"). Either way: log it, end the run cleanly and leave at once.
std::atomic<bool> g_frame_display_lost{false};

[[noreturn]] void FrameDisplayLost(const char* how) {
    if (g_frame_display_lost.exchange(true)) {
        for (;;) {
            pause(); // the first thread to see it ends the process
        }
    }
    LOG_WARNING(Frontend, "the display server went away ({}): quitting", how);
    Common::Log::Stop();
    FrameMode::MarkFlatRunning(false);
    Common::FrameCrash::CleanExit();
    std::_Exit(1);
}

int FrameXIoError(void*) {
    FrameDisplayLost("X I/O error");
}

// Called by exit(): Qt's xcb reader exits when the X connection broke. A normal quit has no
// QGuiApplication left by then (main's is gone), so this does nothing for it.
void FrameExitCheck() {
#if QT_CONFIG(xcb)
    if (!qApp || g_frame_display_lost) {
        return;
    }
    auto* x11 = qApp->nativeInterface<QNativeInterface::QX11Application>();
    if (!x11 || !x11->connection()) {
        return;
    }
    // libxcb came with Qt's xcb plugin (loaded locally): asked for by name, not globally
    void* xcb = dlopen("libxcb.so.1", RTLD_LAZY | RTLD_NOLOAD);
    if (!xcb) {
        return;
    }
    using HasError = int (*)(void*);
    const auto has_error = reinterpret_cast<HasError>(dlsym(xcb, "xcb_connection_has_error"));
    const bool broke = has_error && has_error(x11->connection()) != 0;
    dlclose(xcb);
    if (broke) {
        FrameDisplayLost("the X11 connection broke");
    }
#endif
}

// After Qt and SDL are up (each loads libX11 on X): Xlib's I/O error handler, and the exit() check.
void FrameInstallDisplayLossExit() {
    if (void* x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_NOLOAD)) {
        using Handler = int (*)(void*);
        using SetHandler = Handler (*)(Handler);
        if (const auto set = reinterpret_cast<SetHandler>(dlsym(x11, "XSetIOErrorHandler"))) {
            set(&FrameXIoError);
        }
        dlclose(x11);
    }
    std::atexit(&FrameExitCheck);
}
#endif
// Touches on the bottom screen panel (3DS pixels) into the render window's layout.
class FrameXrTouchSink final : public InputCommon::FrameXr::TouchSink {
public:
    explicit FrameXrTouchSink(Frontend::EmuWindow& window_) : window{window_} {}
    void TouchPressed(float x, float y) override {
        const auto [fx, fy] = Map(x, y);
        LOG_INFO(Frontend, "xr: touch down bottom {:.0f},{:.0f} -> window {},{}", x, y, fx, fy);
        last_log = std::chrono::steady_clock::now();
        window.TouchPressed(fx, fy);
    }
    void TouchMoved(float x, float y) override {
        const auto [fx, fy] = Map(x, y);
        // At most two lines a second while dragging.
        const auto now = std::chrono::steady_clock::now();
        if (now - last_log >= std::chrono::milliseconds(500)) {
            last_log = now;
            LOG_INFO(Frontend, "xr: touch move bottom {:.0f},{:.0f} -> window {},{}", x, y, fx,
                     fy);
        }
        window.TouchMoved(fx, fy);
    }
    void TouchReleased() override {
        LOG_INFO(Frontend, "xr: touch up");
        window.TouchReleased();
    }

private:
    std::pair<unsigned, unsigned> Map(float x, float y) const {
        const auto& r = window.GetFramebufferLayout().bottom_screen;
        const float u = std::clamp(x / 320.0f, 0.0f, 1.0f);
        const float v = std::clamp(y / 240.0f, 0.0f, 1.0f);
        return {r.left + static_cast<unsigned>(u * (r.GetWidth() - 1)),
                r.top + static_cast<unsigned>(v * (r.GetHeight() - 1))};
    }
    Frontend::EmuWindow& window;
    std::chrono::steady_clock::time_point last_log{};
};
std::unique_ptr<FrameXrTouchSink> g_frame_xr_touch_sink;
// The VR home panel: this window mirrored (frame_mirror.cpp); null with the picker.
QPointer<FrameMirror> g_frame_mirror;
// AzaharFrame texui: the in-game menu's Mods and Textures segments (frame_mods.cpp), made with the
// menu; the games started so far (a restart clears its snackbar).
QPointer<FrameMods> g_frame_mods;
int g_frame_runs = 0;
// AzaharFrame compat: the running game's region (the catalog's table, else the game's own region
// lock when it names one region) and version (the installed update's), for FrameMods.
Mods::Compat::Game FrameGameInfoOf(Core::System& system, const std::string& game_path) {
    using Mods::Compat::Region;
    Mods::Compat::Game g;
    u64 tid = 0;
    if (system.IsPoweredOn() && system.GetAppLoader().ReadProgramId(tid) == Loader::ResultStatus::Success) {
        g.title_id = tid;
    }
    g.region = Mods::Compat::RegionOfTitle(g.title_id);
    if (g.region == Region::Unknown && system.IsPoweredOn()) {
        std::vector<u8> smdh_data;
        if (system.GetAppLoader().ReadIcon(smdh_data, false) == Loader::ResultStatus::Success &&
            Loader::IsValidSMDH(smdh_data)) {
            Loader::SMDH smdh;
            std::memcpy(&smdh, smdh_data.data(), sizeof(Loader::SMDH));
            const auto regions = smdh.GetRegions();
            if (regions.size() == 1) {
                using G = Loader::SMDH::GameRegion;
                switch (regions.front()) {
                case G::NorthAmerica:
                    g.region = Region::Usa;
                    break;
                case G::Europe:
                case G::Australia:
                    g.region = Region::Europe;
                    break;
                case G::Japan:
                    g.region = Region::Japan;
                    break;
                case G::Korea:
                    g.region = Region::Korea;
                    break;
                case G::Taiwan:
                    g.region = Region::Taiwan;
                    break;
                case G::China:
                    g.region = Region::China;
                    break;
                }
            }
        }
    }
    if (g.title_id != 0) {
        const auto v = Cheats::Online::QueryInstalledVersion(g.title_id, game_path);
        // AzaharFrame versions: what the game shows (the table), else "Update Installed" or
        // "Rev N": never a number decoded from the raw version. The log keeps the raw number
        // and its decoded triple.
        if (v.version) {
            g.version = Mods::Compat::Version{v.version->major, v.version->minor};
        }
        g.unmapped = v.unmapped;
        g.raw_version = v.raw;
        g.version_state = v.State();
        g.version_source = v.LogText();
    }
    return g;
}
// AzaharFrame cheatstab: the in-game menu's Cheats segment (frame_cheats.cpp), made with the menu.
QPointer<FrameCheats> g_frame_cheats;
QPointer<FrameHomebrew> g_frame_homebrew; // AzaharFrame emerald
QPointer<FrameCtgp7> g_frame_ctgp7;       // AzaharFrame ctgp7
#ifdef ENABLE_ALT_CORES
QPointer<FrameGames> g_frame_games; // AzaharVR: the Games tab
#endif
// Opens (pausing the game) or closes (resuming it) the in-game menu: the home panel in a game.
std::function<void(bool open)> g_frame_xr_set_menu;
// Quick Save / Quick Load as the Emulation menu does them, with a message (the in-game menu's
// buttons, and View + a bumper); GUI thread. Set in GMainWindow::InitializeHotkeys-time code below.
std::function<void()> g_frame_xr_quick_save;
// AzaharFrame widerview: the per-application config of the game on view (BootGame), which
// FrontendHooks::game_setting_changed saves.
std::string g_frame_game_config_name;
// AzaharFrame natural: a 3D Depth MenuRequest from the 3D Factor shortcuts (MenuRequest::text):
// FrameMenuRequest takes it with the in-game menu closed.
constexpr const char* kFrameDepthShortcut = "3d-factor-shortcut";
std::function<void()> g_frame_xr_quick_load;
// AzaharFrame tabmenu: the in-game menu's requests (FrontendHooks::menu_request). GUI thread.
std::function<void(const FrameXr::MenuRequest&)> g_frame_xr_menu_request;
// AzaharFrame flat: "Switch to VR?" (Menu held 3 s in Flat): Azahar's own kind of question box,
// clicked or answered with A (Yes) and B (No) through FrontendHooks::flat_vr_prompt. Yes is the
// switch (g_frame_xr_switch); nothing else asks from Flat with the controller.
QPointer<QMessageBox> g_frame_vr_prompt;
bool g_frame_vr_prompt_from_game = false; ///< No goes back to the game (FlatVrPrompt::OpenFromGame)
void FrameVrPrompt(QWidget* parent, FrameXr::FlatVrPrompt what) {
    const bool from_game = what == FrameXr::FlatVrPrompt::OpenFromGame;
    if (what == FrameXr::FlatVrPrompt::Yes || what == FrameXr::FlatVrPrompt::No) {
        if (g_frame_vr_prompt) {
            g_frame_vr_prompt
                ->button(what == FrameXr::FlatVrPrompt::Yes ? QMessageBox::Yes : QMessageBox::No)
                ->click();
        } else {
            FrameXr::SetFlatVrPrompt(false);
        }
        return;
    }
    if (FrameXr::WantsVr() || FrameXr::VrShowing()) {
        FrameXr::SetFlatVrPrompt(false);
        return;
    }
    if (!g_frame_vr_prompt) {
        auto* box = new QMessageBox(QMessageBox::Question, QObject::tr("Switch to VR"),
                                    QObject::tr("Switch to VR?"),
                                    QMessageBox::Yes | QMessageBox::No, parent);
        box->setInformativeText(QObject::tr("A: Yes    B: No"));
        box->setDefaultButton(QMessageBox::Yes);
        box->setEscapeButton(QMessageBox::No);
        box->setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(box, &QMessageBox::finished, box, [box](int) {
            const bool yes = box->clickedButton() == box->button(QMessageBox::Yes);
            FrameXr::SetFlatVrPrompt(false);
            LOG_INFO(Frontend, "xr: flat: Switch to VR? {}", yes ? "Yes" : "No");
            // No after a hold begun in a game: back to it, as before the hold (the Flat menu
            // it opened closes: the game goes on, Fullscreen again if it was).
            if (!yes && g_frame_vr_prompt_from_game && !FrameXr::WantsVr() && g_frame_mirror &&
                g_frame_mirror->MenuOpen() && g_frame_xr_set_menu) {
                g_frame_xr_set_menu(false);
            }
            if (yes) {
                QTimer::singleShot(0, qApp, [] { // once the box is gone
                    if (g_frame_xr_switch && !FrameXr::WantsVr()) {
                        g_frame_xr_switch(true);
                    }
                });
            }
        });
        g_frame_vr_prompt_from_game = from_game;
        g_frame_vr_prompt = box;
        box->open();
    }
    FrameXr::SetFlatVrPrompt(true);
    g_frame_vr_prompt->raise();
    g_frame_vr_prompt->activateWindow();
}

// AzaharFrame tabmenu: a per-game VR setting as it is in memory (constructing the game's
// QtConfig to save it reads its file back into the settings; this puts the value back).
template <typename T, bool R>
struct FrameKeepSetting {
    explicit FrameKeepSetting(Settings::SwitchableSetting<T, R>& s)
        : setting{s}, global{s.UsingGlobal()}, value{s.GetValue()} {}
    void Restore() {
        setting.SetGlobal(global);
        if (!global) {
            setting.SetValue(value);
        }
    }
    Settings::SwitchableSetting<T, R>& setting;
    bool global;
    T value;
};
// AzaharFrame reticle: the Controls tab's per-game values (and Kid Icarus: Uprising's reticle
// preset, FrameXr::FindControlsPreset), kept across a read of the game's file like the rest.
struct FrameKeepControls {
    FrameKeepControls()
        : touchpad{Settings::values.vr_touchpad_touch},
          touchpad_side{Settings::values.vr_touchpad_side}, // AzaharVR input
          touchpad_left{Settings::values.vr_touchpad_touch_left},
          pointer_dot{Settings::values.vr_pointer_dot},
          reticle{Settings::values.vr_bottom_screen_reticle},
          edge{Settings::values.vr_reticle_at_edge}, speed{Settings::values.vr_reticle_speed},
          center{Settings::values.vr_reticle_center_until_pressed}, // AzaharFrame fixes7
          stick{Settings::values.vr_reticle_stick_moves},
          edge_cstick{Settings::values.vr_reticle_edge_cstick}, // AzaharFrame kiu
          motion{Settings::values.vr_motion_controls},
          gyro_aim{Settings::values.vr_gyro_aim}, // AzaharFrame kiugyro
          gyro_sensitivity{Settings::values.vr_gyro_sensitivity},
          turn_zone{Settings::values.vr_light_gun_turn_zone},
          turn_speed{Settings::values.vr_light_gun_turn_speed},
          turn_speed_vertical{Settings::values.vr_light_gun_turn_speed_vertical}, // fixa
          recoil{Settings::values.vr_light_gun_recoil},
          weapon{Settings::values.vr_light_gun_weapon}, // AzaharFrame kiuguns
          laser{Settings::values.vr_light_gun_laser},
          flash{Settings::values.vr_light_gun_flash}, // AzaharFrame kiuflash
          projectile{Settings::values.vr_light_gun_projectile},
          projectile_size{Settings::values.vr_light_gun_projectile_size},
          projectile_speed{Settings::values.vr_light_gun_projectile_speed},
          recoil_charged{Settings::values.vr_light_gun_recoil_charged}, // AzaharFrame kiufix
          recoil_rapid{Settings::values.vr_light_gun_recoil_rapid},
          weapon_size{Settings::values.vr_light_gun_weapon_size},
          weapon_scale{Settings::values.vr_light_gun_weapon_scale},
          turn_zone_from{Settings::values.vr_light_gun_turn_zone_from}, // AzaharFrame kiuaim3
          lock{Settings::values.vr_light_gun_lock},
          grip{Settings::values.vr_light_gun_grip},
          weapon_opacity{Settings::values.vr_light_gun_weapon_opacity}, // AzaharFrame kiuopacity
          projectile_opacity{Settings::values.vr_light_gun_projectile_opacity},
          flash_size{Settings::values.vr_light_gun_muzzle_flash_size}, // AzaharFrame kiuweap2
          trigger_layout{Settings::values.vr_kiu_trigger_layout},      // AzaharFrame kiufire
          preset_done{Settings::values.vr_controls_preset_done} {}
    void Restore() {
        touchpad.Restore();
        touchpad_side.Restore(); // AzaharVR input
        touchpad_left.Restore();
        pointer_dot.Restore();
        reticle.Restore();
        edge.Restore();
        speed.Restore();
        center.Restore();
        stick.Restore();
        edge_cstick.Restore();
        motion.Restore();
        gyro_aim.Restore(); // AzaharFrame kiugyro
        gyro_sensitivity.Restore();
        turn_zone.Restore();
        turn_speed.Restore();
        turn_speed_vertical.Restore(); // AzaharFrame fixa
        recoil.Restore();
        weapon.Restore();
        laser.Restore();
        flash.Restore();
        projectile.Restore();
        projectile_size.Restore();
        projectile_speed.Restore();
        recoil_charged.Restore(); // AzaharFrame kiufix
        recoil_rapid.Restore();
        weapon_size.Restore();
        weapon_scale.Restore();
        turn_zone_from.Restore(); // AzaharFrame kiuaim3
        lock.Restore();
        grip.Restore();
        weapon_opacity.Restore(); // AzaharFrame kiuopacity
        projectile_opacity.Restore();
        flash_size.Restore(); // AzaharFrame kiuweap2
        trigger_layout.Restore(); // AzaharFrame kiufire
        preset_done.Restore();
    }
    FrameKeepSetting<u32, true> touchpad;
    FrameKeepSetting<u32, true> touchpad_side; // AzaharVR input
    FrameKeepSetting<u32, true> touchpad_left;
    FrameKeepSetting<u32, true> pointer_dot;
    FrameKeepSetting<u32, true> reticle;
    FrameKeepSetting<u32, true> edge;
    FrameKeepSetting<float, true> speed;
    FrameKeepSetting<bool, false> center;
    FrameKeepSetting<bool, false> stick;
    FrameKeepSetting<bool, false> edge_cstick; // AzaharFrame kiu
    FrameKeepSetting<u32, true> motion;
    FrameKeepSetting<u32, true> gyro_aim; // AzaharFrame kiugyro
    FrameKeepSetting<float, true> gyro_sensitivity;
    FrameKeepSetting<u32, true> turn_zone;
    FrameKeepSetting<float, true> turn_speed;
    FrameKeepSetting<float, true> turn_speed_vertical; // AzaharFrame fixa
    FrameKeepSetting<bool, false> recoil;
    FrameKeepSetting<bool, false> weapon; // AzaharFrame kiuguns
    FrameKeepSetting<bool, false> laser;
    FrameKeepSetting<bool, false> flash; // AzaharFrame kiuflash
    FrameKeepSetting<bool, false> projectile;
    FrameKeepSetting<u32, true> projectile_size;
    FrameKeepSetting<u32, true> projectile_speed;
    FrameKeepSetting<u32, true> recoil_charged; // AzaharFrame kiufix
    FrameKeepSetting<u32, true> recoil_rapid;
    FrameKeepSetting<u32, true> weapon_size;
    FrameKeepSetting<u32, true> weapon_scale;
    FrameKeepSetting<u32, true> turn_zone_from; // AzaharFrame kiuaim3
    FrameKeepSetting<bool, false> lock;
    FrameKeepSetting<u32, true> grip;
    FrameKeepSetting<u32, true> weapon_opacity; // AzaharFrame kiuopacity
    FrameKeepSetting<u32, true> projectile_opacity;
    FrameKeepSetting<u32, true> flash_size; // AzaharFrame kiuweap2
    FrameKeepSetting<u32, true> trigger_layout; // AzaharFrame kiufire
    FrameKeepSetting<u32, false> preset_done;
};
// Fast forward (View, then the Right Trigger): Azahar's turbo speed on or off, with the
// "Fast Forward" label in the headset; off when the game stops, the in-game menu opens or the
// mode switches. GUI thread.
std::function<void(bool on, const char* why)> g_frame_xr_fast_forward;
bool g_frame_xr_fast_forward_on = false;
// AzaharFrame flat3: a stick click in flat, in a game: the window's own screen layout
// (Settings::frame_flat_layout). GUI thread.
std::function<void(FrameXr::FlatScreens what)> g_frame_xr_flat_screens;
// ShowFullscreen made the game's window Fullscreen and HideFullscreen did not undo it yet. Qt can
// lose that state while the window manager keeps it (Fullscreen before the window was mapped).
bool g_frame_fullscreen = false;
// AzaharFrame flat4: the Flat menu left Fullscreen when it opened; it goes back when it closes.
bool g_frame_flat_menu_fullscreen = false;
// AzaharFrame memguard: when the "not preloaded" toast showed (loading toasts wait 5 s). GUI thread
QElapsedTimer g_frame_preload_notice;
// AzaharFrame integ3: the game whose pack was not preloaded; the in-game menu's next open offers
// Optimize for Frame on its pack (FrameMods::NudgeOptimizeActive). 0 none. GUI thread
u64 g_frame_preload_nudge_title = 0;
// The layout a left stick click in flat goes back to from Single Screen.
Settings::LayoutOption g_frame_flat_before_single = Settings::LayoutOption::LargeScreen;

const char* FrameLayoutName(Settings::LayoutOption layout) {
    switch (layout) {
    case Settings::LayoutOption::Default:
        return "Default";
    case Settings::LayoutOption::SingleScreen:
        return "Single Screen";
    case Settings::LayoutOption::LargeScreen:
        return "Large Screen";
    case Settings::LayoutOption::HybridScreen:
        return "Hybrid Screen";
    case Settings::LayoutOption::SideScreen:
        return "Side by Side";
    case Settings::LayoutOption::SeparateWindows:
        return "Separate Windows";
    case Settings::LayoutOption::CustomLayout:
        return "Custom Layout";
    }
    return "?";
}

void LogFlatLayout(const char* why) {
    const auto& flat = Settings::frame_flat_layout;
    LOG_INFO(Frontend, "xr: flat layout: {}{} ({})", FrameLayoutName(flat.layout),
             flat.swap ? ", screens swapped" : "", why);
}

// AzaharFrame layout: the Flat layouts the left stick click held cycles through, in order.
constexpr std::array<Settings::LayoutOption, 3> kFrameFlatCycle{
    Settings::LayoutOption::LargeScreen, Settings::LayoutOption::SideScreen,
    Settings::LayoutOption::Default};

Settings::LayoutOption NextFlatLayout(Settings::LayoutOption layout, bool back) {
    const std::size_t n = kFrameFlatCycle.size();
    for (std::size_t i = 0; i < n; i++) {
        if (kFrameFlatCycle[i] == layout) {
            return kFrameFlatCycle[(i + (back ? n - 1 : 1)) % n];
        }
    }
    return kFrameFlatCycle[0]; // another layout (from the View menu): back to the start
}

// AzaharFrame layout: a short label over the game in Flat, where there is no VR toast. A native
// child of the render window, so it stacks over the Vulkan surface (itself a native window).
void ShowFlatLabel(QWidget* over, const QString& text) {
    static QPointer<QLabel> label;
    static QPointer<QTimer> timer;
    if (!over) {
        return;
    }
    if (!label || label->parentWidget() != over) {
        delete label;
        label = new QLabel(over);
        label->setAttribute(Qt::WA_NativeWindow);
        label->setAttribute(Qt::WA_TransparentForMouseEvents);
        label->setStyleSheet(QStringLiteral(
            "QLabel { background-color: #202124; color: #e8eaed; padding: 10px 20px; "
            "border-radius: 0px; font-size: 22px; }"));
        timer = new QTimer(label);
        timer->setSingleShot(true);
        QObject::connect(timer, &QTimer::timeout, label, &QLabel::hide);
    }
    label->setText(text);
    label->adjustSize();
    label->move((over->width() - label->width()) / 2, over->height() / 12);
    label->show();
    label->raise();
    timer->start(1500);
}

void FrameXrPushGameDirs() {
    std::vector<FrameXr::LibraryDir> dirs;
    const std::string title_root = FileUtil::GetUserPath(FileUtil::UserPath::SDMCDir) +
                                   "Nintendo 3DS/00000000000000000000000000000000/"
                                   "00000000000000000000000000000000/title/";
    for (const auto& d : UISettings::values.game_dirs) {
        if (d.path == QStringLiteral("SYSTEM")) {
            continue;
        }
        if (d.path == QStringLiteral("INSTALLED")) {
            // As the game list: installed games and demos, two levels deep.
            dirs.push_back({title_root + "00040000", false, 2});
            dirs.push_back({title_root + "00040002", false, 2});
            continue;
        }
        dirs.push_back({d.path.toStdString(), d.deep_scan});
    }
    FrameXr::SetLibraryDirs(dirs);
}

// AzaharFrame vrvis: the controls profile in use, for the controls help panel in VR.
void FrameXrPushControls() {
    if (!FrameXr::IsStarted()) {
        return;
    }
    const auto& profile = Settings::values.current_input_profile;
    FrameXr::SetControlBindings(
        std::vector<std::string>(profile.buttons.begin(), profile.buttons.end()),
        std::vector<std::string>(profile.analogs.begin(), profile.analogs.end()), profile.name);
    // AzaharFrame pads: the Frame controls the profile binds to each 3DS button, which the other
    // gamepads press in VR.
    InputCommon::FrameXr::SetProfileRoutes(
        InputCommon::FrameXr::RoutesOf(profile.buttons, profile.analogs));
}

Frontend::WindowSystemType FrameXrWindowSystemType() {
    const QString platform = QGuiApplication::platformName();
    if (platform == QStringLiteral("xcb")) {
        return Frontend::WindowSystemType::X11;
    }
    if (platform == QStringLiteral("wayland") || platform == QStringLiteral("wayland-egl")) {
        return Frontend::WindowSystemType::Wayland;
    }
#ifdef _WIN32 // AzaharVR: the shared Vulkan instance needs the window's surface extensions: SteamVR
              // adds them itself, other runtimes (Virtual Desktop's) don't, and the game's window
              // crashed at boot (issue #4)
    if (platform == QStringLiteral("windows")) {
        return Frontend::WindowSystemType::Windows;
    }
#endif
    return Frontend::WindowSystemType::Headless;
}
} // namespace
#endif

constexpr int default_mouse_timeout = 2500;

// AzaharVR appnames: this app's name on message boxes, and in (translated) texts that say Azahar.
static QString FrameAppName() {
    return QString::fromUtf8(Common::FrameApp::Get().short_name);
}
static QString FrameNamed(const QString& text) {
    return QString::fromStdString(Common::FrameApp::Named(text.toStdString()));
}

/**
 * "Callouts" are one-time instructional messages shown to the user. In the config settings, there
 * is a bitfield "callout_flags" options, used to track if a message has already been shown to the
 * user. This is 32-bits - if we have more than 32 callouts, we should retire and recycle old ones.
 */

const int GMainWindow::max_recent_files_item;

// There is a bug in the QT implementation on MSYS2 builds
// that cause corners to appear when the app is switched to
// fullscreen. The following code aims to fix that issue
// until it is addressed upstream. It works by manually
// disabling corners through the DWM API.
// TODO(PabloMK7): Remove once the upstream bug is solved.
#if defined(_WIN32) && !defined(_MSC_VER)
#define NEEDS_ROUND_CORNERS_FIX
#endif

#ifdef NEEDS_ROUND_CORNERS_FIX
#include <dwmapi.h>
class WindowCornerManager {
public:
    static WindowCornerManager& instance() {
        static WindowCornerManager inst;
        return inst;
    }

    void blockRoundedCorners(QWidget* widget, bool block) {
        HWND hwnd = reinterpret_cast<HWND>(widget->winId());
        DWORD pref;

        if (block) {
            pref = DWMWCP_DEFAULT;
            if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref,
                                                sizeof(pref)))) {
                original_prefs[hwnd] = pref;
            } else {
                original_prefs[hwnd] = DWMWCP_DEFAULT;
            }

            pref = DWMWCP_DONOTROUND;
            DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref));
        } else {
            auto it = original_prefs.find(hwnd);
            if (it == original_prefs.end())
                return;

            pref = it->second;

            DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref));

            original_prefs.erase(it);
        }
    }

private:
    WindowCornerManager() = default;
    ~WindowCornerManager() = default;

    std::unordered_map<HWND, DWORD> original_prefs;
};
#endif

static QString PrettyProductName() {
#ifdef _WIN32
    // After Windows 10 Version 2004, Microsoft decided to switch to a different notation: 20H2
    // With that notation change they changed the registry key used to denote the current version
    QSettings windows_registry(
        QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion"),
        QSettings::NativeFormat);
    const QString release_id = windows_registry.value(QStringLiteral("ReleaseId")).toString();
    if (release_id == QStringLiteral("2009")) {
        const u32 current_build = windows_registry.value(QStringLiteral("CurrentBuild")).toUInt();
        const QString display_version =
            windows_registry.value(QStringLiteral("DisplayVersion")).toString();
        const u32 ubr = windows_registry.value(QStringLiteral("UBR")).toUInt();
        const u32 version = current_build >= 22000 ? 11 : 10;
        return QStringLiteral("Windows %1 Version %2 (Build %3.%4)")
            .arg(QString::number(version), display_version, QString::number(current_build),
                 QString::number(ubr));
    }
#endif
    return QSysInfo::prettyProductName();
}

void GMainWindow::ShowCommandOutput(std::string title, std::string message) {
#ifdef _WIN32
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);

    BOOL isSTDOutputHandled = h != nullptr && h != INVALID_HANDLE_VALUE;

    if (isSTDOutputHandled) {
        std::cout << message << std::endl;
    } else {
        boost::replace_all(message, " ", "\u00a0"); // Non-breaking space
        boost::replace_all(message, "-", "\u2011"); // Non-breaking hyphen
        QMessageBox::information(this, QString::fromStdString(title),
                                 QString::fromStdString(message));
    }

#else
    std::cout << message << std::endl;
#endif
}

GMainWindow::GMainWindow(Core::System& system_)
    : ui{std::make_unique<Ui::MainWindow>()}, system{system_}, movie{system.Movie()},
      user_data_migrator{this}, config{std::make_unique<QtConfig>()}, emu_thread{nullptr} {
    Common::Log::Initialize();
    Common::Log::Start();
#ifdef ENABLE_FRAME_XR // AzaharFrame crashreport: what the last run left, then this run's marker
    FrameCrashDialog::Detect();
#endif

    Debugger::ToggleConsole();

    QStringList args = QApplication::arguments();
    QString game_path;
    std::optional<bool> fullscreen_override;
    for (int i = 1; i < args.size(); ++i) {
        // Preserves drag/drop functionality
        if (args.size() == 2 && !args[1].startsWith(QChar::fromLatin1('-'))) {
            game_path = args[1];
            break;
        }

        // Dump video
        if (args[i] == QStringLiteral("--dump-video") || args[i] == QStringLiteral("-d")) {
            if (i >= args.size() - 1 || args[i + 1].startsWith(QChar::fromLatin1('-'))) {
                continue;
            }
            video_dumping_path = args[++i];
            video_dumping_on_start = true;
            continue;
        }

        // Launch game in fullscreen mode
        if (args[i] == QStringLiteral("--fullscreen") || args[i] == QStringLiteral("-f")) {
            fullscreen_override = true;
            continue;
        }

        // Enable GDB stub
        if (args[i] == QStringLiteral("--gdbport") || args[i] == QStringLiteral("-g")) {
            if (i >= args.size() - 1 || args[i + 1].startsWith(QChar::fromLatin1('-'))) {
                continue;
            }
            gdbport_from_arg = strtoul(args[++i].toLatin1(), NULL, 0);
            continue;
        }

        if (args[i] == QStringLiteral("--help") || args[i] == QStringLiteral("-h")) {
            ShowCommandOutput("Help", fmt::format(Common::help_string, args[0].toStdString()));
            exit(0);
        }

        if (args[i] == QStringLiteral("--install") || args[i] == QStringLiteral("-i")) {
            if (i >= args.size() - 1 || args[i + 1].startsWith(QChar::fromLatin1('-'))) {
                continue;
            }
            Service::AM::InstallStatus result = Service::AM::InstallCIA(args[++i].toStdString());
            if (result != Service::AM::InstallStatus::Success) {
                std::string failure_reason;

                if (result == Service::AM::InstallStatus::ErrorFailedToOpenFile)
                    failure_reason = "Unable to open file.";

                if (result == Service::AM::InstallStatus::ErrorFileNotFound)
                    failure_reason = "File not found.";

                if (result == Service::AM::InstallStatus::ErrorAborted)
                    failure_reason = "Install was aborted.";

                if (result == Service::AM::InstallStatus::ErrorInvalid)
                    failure_reason = "CIA is invalid.";

                if (result == Service::AM::InstallStatus::ErrorEncrypted)
                    failure_reason = "CIA is encrypted.";

                std::string failure_string = "Failed to install CIA: " + failure_reason;
                ShowCommandOutput("Failure", failure_string);
                exit((int)result +
                     2); // 2 is added here to avoid stepping on the toes of
                         // exit codes 1 and 2 which have pre-established conventional meanings
            }
            ShowCommandOutput("Success", "Installed CIA successfully.");
            exit(0);
        }

        if (args[i] == QStringLiteral("--movie-play") || args[i] == QStringLiteral("-p")) {
            if (i >= args.size() - 1 || args[i + 1].startsWith(QChar::fromLatin1('-'))) {
                continue;
            }
            movie_playback_path = args[++i];
            movie_playback_on_start = true;
            continue;
        }

        if (args[i] == QStringLiteral("--movie-record") || args[i] == QStringLiteral("-r")) {
            if (i >= args.size() - 1 || args[i + 1].startsWith(QChar::fromLatin1('-'))) {
                continue;
            }
            movie_record_path = args[++i];
            movie_record_on_start = true;
            continue;
        }

        if (args[i] == QStringLiteral("--movie-record-author") || args[i] == QStringLiteral("-a")) {
            if (i >= args.size() - 1 || args[i + 1].startsWith(QChar::fromLatin1('-'))) {
                continue;
            }
            movie_record_author = args[++i];
            continue;
        }

        if (args[i] == QStringLiteral("--multiplayer") || args[i] == QStringLiteral("-m")) {
            std::cout << "Warning: The --multiplayer option is not yet implemented for the Qt "
                         "frontend; Ignoring."
                      << std::endl;
            if (i < args.size() - 1 && !args[i + 1].startsWith(QChar::fromLatin1('-'))) {
                i++;
            }
            continue;
        }

        if (args[i] == QStringLiteral("--version") || args[i] == QStringLiteral("-v")) {
            const std::string version_string = std::string(Common::FrameApp::Get().name) + " " + Common::g_build_fullname; // AzaharVR
            ShowCommandOutput("Version", version_string);
            exit(0);
        }

        // Launch game in windowed mode
        if (args[i] == QStringLiteral("--windowed") || args[i] == QStringLiteral("-w")) {
            fullscreen_override = false;
            continue;
        }

#ifdef ENABLE_FRAME_XR // AzaharFrame
        if (args[i] == QStringLiteral("--vr")) {
            g_frame_xr_requested = true;
            continue;
        }
        if (args[i] == QStringLiteral("--flat")) {
            g_frame_xr_requested = true;
            g_frame_xr_start_flat = true;
            continue;
        }
#endif

        // Launch game at path
        if (i == args.size() - 1 && !args[i].startsWith(QChar::fromLatin1('-'))) {
            game_path = args[i];
            continue;
        }
    }

#if defined(__unix__) && !defined(__ANDROID__)
    SetGamemodeEnabled(Settings::values.enable_gamemode.GetValue());
#endif

    // register types to use in slots and signals
    qRegisterMetaType<std::size_t>("std::size_t");
    qRegisterMetaType<Service::AM::InstallStatus>("Service::AM::InstallStatus");

    // Register CameraFactory
    Camera::RegisterFactory("image", std::make_unique<Camera::StillImageCameraFactory>());
#ifdef ENABLE_QT_CAMERA
    qt_cameras = std::make_shared<Camera::QtMultimediaCameraHandlerFactory>();
    Camera::RegisterFactory("qt", std::make_unique<Camera::QtMultimediaCameraFactory>(qt_cameras));
#endif

    system.RegisterInfoLEDColorChanged([this]() { emit InfoLEDColorChanged(); });

    LoadTranslation();

    if (Settings::values.pica_debugging) {
        Pica::g_debug_context = Pica::DebugContext::Construct();
    } else {
        Pica::g_debug_context.reset();
    }
    setAcceptDrops(true);
    ui->setupUi(this);
    statusBar()->hide();

    default_theme_paths = QIcon::themeSearchPaths();
    UpdateUITheme();

#ifdef ENABLE_DISCORD_RPC
    SetDiscordEnabled(UISettings::values.enable_discord_presence.GetValue());
    discord_rpc->Update(false);
#endif

    play_time_manager = std::make_unique<PlayTime::PlayTimeManager>();

    Network::Init();

    movie.SetPlaybackCompletionCallback([this] {
        QMetaObject::invokeMethod(this, "OnMoviePlaybackCompleted", Qt::BlockingQueuedConnection);
    });

    InitializeWidgets();
    InitializeDebugWidgets();
    InitializeRecentFileMenuActions();
    InitializeSaveStateMenuActions();
    FrameAutosaveInit(); // AzaharFrame autosave
    InitializeHotkeys();

    SetDefaultUIGeometry();
    RestoreUIState();

    ui->action_Dump_Video->setChecked(video_dumping_on_start);
    if (fullscreen_override) {
        ui->action_Fullscreen->setChecked(*fullscreen_override);
    }
    ui->action_Close_Movie->setEnabled(movie_playback_on_start || movie_record_on_start);

    ConnectAppEvents();
    ConnectMenuEvents();
    ConnectWidgetEvents();

    Common::CpuAffinity::Apply(Settings::values.vr_use_all_cpu_cores.GetValue()); // AzaharVR cpuwide
    if (const auto& cpu_note = Common::CpuAffinity::StartNote(); !cpu_note.empty()) {
        LOG_INFO(Frontend, "{}", cpu_note); // AzaharVR cpuwide
    }
    LOG_INFO(Frontend, "Azahar Version: {} | {}-{}", Common::g_build_fullname, Common::g_scm_branch,
             Common::g_scm_desc);
    std::string build_variant = Common::g_build_variant;
    if (build_variant == "") {
        build_variant = "N/A";
    }
    LOG_INFO(Frontend, "Build Variant: {}", build_variant);
#if CITRA_ARCH(x86_64)
    const auto& caps = Common::GetCPUCaps();
    std::string cpu_string = caps.cpu_string;
    if (caps.avx || caps.avx2 || caps.avx512) {
        cpu_string += " | AVX";
        if (caps.avx512) {
            cpu_string += "512";
        } else if (caps.avx2) {
            cpu_string += '2';
        }
        if (caps.fma) {
            cpu_string += " | FMA";
        }
    }
    LOG_INFO(Frontend, "Host CPU: {}", cpu_string);
#endif
    LOG_INFO(Frontend, "Host OS: {}", PrettyProductName().toStdString());
    const auto& mem_info = Common::GetMemInfo();
    using namespace Common::Literals;
    LOG_INFO(Frontend, "Host RAM: {:.2f} GiB", mem_info.total_physical_memory / f64{1_GiB});
    LOG_INFO(Frontend, "Host Swap: {:.2f} GiB", mem_info.total_swap_memory / f64{1_GiB});
    UpdateWindowTitle();

    QIcon azahar_icon = QIcon(QString::fromStdString(":/icons/default/256x256/azahar.png"));
#ifdef ENABLE_FRAME_XR // AzaharFrame: the Azahar for Frame icon on every window
    azahar_icon = FrameBranding::AppIcon(azahar_icon);
    QApplication::setWindowIcon(azahar_icon);
    setWindowIcon(azahar_icon);
#endif
    render_window->setWindowIcon(azahar_icon);
    secondary_window->setWindowIcon(azahar_icon);

    show();

    // If the theme is updated before show() it doesn't apply properly, so do it again here.
    // We still need the earlier call to make sure that the icons are set up correctly in the
    // game list.
    UpdateUITheme();

#ifdef __APPLE__
    if (AppleUtils::IsRunningFromTerminal()) {
        QMessageBox::warning(
            this, tr("Warning"),
            tr("The `azahar` executable is being run directly rather than via the Azahar.app "
               "bundle.\n\n"
               "When run this way, the app may be missing certain functionality such as camera "
               "emulation.\n\n"
               "It is recommended to instead run Azahar using the `open` command, e.g.:\n"
               "`open ./Azahar.app`"));
    }
#endif

#ifdef ENABLE_QT_UPDATE_CHECKER
    // AzaharVR updatecheck: once per start, off the UI thread, and only when the alert could be
    // shown (no game on the command line); the answer is checked again when it comes.
    if (UISettings::values.check_for_update_on_start && game_path.isEmpty() &&
        Common::FrameApp::Get().HasUpdates()) {
        update_future = QtConcurrent::run([]() -> QString {
            const auto latest_release_tag = UpdateChecker::GetLatestRelease();
            const auto build =
                UpdateChecker::PickBuildVersion(Common::g_build_fullname, Common::g_scm_desc);
            if (latest_release_tag && build &&
                UpdateChecker::IsUpdateAvailable(*build, *latest_release_tag)) {
                return QString::fromStdString(*latest_release_tag);
            }
            return QString{};
        });
        QObject::connect(&update_watcher, &QFutureWatcher<QString>::finished, this,
                         &GMainWindow::OnEmulatorUpdateAvailable);
        update_watcher.setFuture(update_future);
    }
#endif

    mouse_hide_timer.setInterval(default_mouse_timeout);
    connect(&mouse_hide_timer, &QTimer::timeout, this, &GMainWindow::HideMouseCursor);
    connect(ui->menubar, &QMenuBar::hovered, this, &GMainWindow::OnMouseActivity);

#ifdef ENABLE_OPENGL
    gl_renderer = GetOpenGLRenderer();
#endif

#ifdef ENABLE_VULKAN
    physical_devices = GetVulkanPhysicalDevices();
#endif

#ifdef ENABLE_FRAME_XR // AzaharFrame: the XR session starts before any game boots.
#ifdef AZAHARVR_PC // AzaharVR: the controller models from the player's SteamVR, once
    FrameTools::EnsureControllerModels(FrameXr::Vis::ControllerModelDir());
#endif
    // AzaharVR: logged either way, so a log of a run without VR says that none was asked for.
    LOG_INFO(Frontend, "xr: start: {}",
             !g_frame_xr_requested ? "no OpenXR (no --vr)" : g_frame_xr_start_flat ? "flat" : "VR");
    if (Common::FrameProduct::kPc && !g_frame_xr_requested) {
        ChoosePcInputProfile(false);
        system.ApplySettings();
        UpdateFrameVrButton();
    }
    // AzaharFrame qtfit: gamepads on a desktop start go to the 3DS as Configure > Controls >
    // Gamepads maps them (core/frontend/frame_desktop_pads.h); in VR the hub merges them itself.
    Input::FrameDesktopPads::SetSource([](Input::FrameDesktopPads::State& out) {
        auto& hub = FrameXr::Input::Devices::Hub();
        hub.SetFaceButtonsByPosition(Settings::values.vr_face_buttons.GetValue() == 0);
        const FrameXr::Input::ThreeDsPadState three = hub.DesktopPads();
        for (std::size_t b = 0; b < out.buttons.size() && b < three.buttons.size(); b++) {
            out.buttons[b] = three.buttons[b];
        }
        for (std::size_t a = 0; a < out.analogs.size() && a < three.analogs.size(); a++) {
            out.analogs[a] = {three.analogs[a].x, three.analogs[a].y};
        }
        return true;
    });

#ifdef HAVE_SDL2
    {
        // AzaharFrame qtfit: any gamepad moves through the windows when no game takes it
        // (frame_pad_nav.h), on the desktop, in Flat and on VR's window.
        FramePadNav::Hooks nav;
        nav.game_takes_pads = [this] {
            // VR's in-game tab menu (not this window) has the pads, as the game would
            if (emulation_running && g_frame_mirror && g_frame_mirror->MenuOpen() &&
                FrameXr::VrShowing() && !g_frame_mirror->MenuWindow()) {
                return true;
            }
            if (!emulation_running || (g_frame_mirror && g_frame_mirror->MenuOpen())) {
                return false;
            }
            return !emu_thread || emu_thread->IsRunning(); // no emu_thread: a DS/GBA core
        };
        const auto flat = [] { return FrameXr::IsStarted() && !FrameXr::VrShowing(); };
        nav.flat_takes_back = [this, flat] {
            return flat() && emulation_running && g_frame_mirror && g_frame_mirror->MenuOpen();
        };
        nav.flat_takes_list = [flat] {
            return flat() && g_frame_mirror && g_frame_mirror->ListTakesPad();
        };
        nav.flat_takes_all = [flat] {
            return flat() && g_frame_vr_prompt && g_frame_vr_prompt->isVisible();
        };
        nav.back = [](bool main_window) {
            if (!g_frame_mirror || !FrameXr::IsStarted()) {
                return false;
            }
            if (!main_window || g_frame_mirror->MenuOpen()) {
                g_frame_mirror->Back();
            }
            return true;
        };
        (new FramePadNav(this, std::move(nav), this))->Start();
    }
    // Test driver (AzaharFrame qtfit): AZAHARFRAME_TEST_PAD_NAV="DIR:SECONDS" attaches an SDL
    // virtual pad (AZAHARFRAME_TEST_CONFIGURE_PAD's kinds), opens Configure as the Emulation
    // menu does and moves through it with the pad, then the menu bar; logs where the focus is
    // after each step ("xr test: nav ...") and quits.
    if (const QString nav_test = FrameTestEnv("AZAHARFRAME_TEST_PAD_NAV");
        nav_test.lastIndexOf(QLatin1Char(':')) > 0) {
        const int colon = static_cast<int>(nav_test.lastIndexOf(QLatin1Char(':')));
        const QString dir = nav_test.left(colon);
        const int ms = static_cast<int>(nav_test.mid(colon + 1).toDouble() * 1000.0);
        QTimer::singleShot(ms, this, [this, dir] { FramePadNavTest(dir); });
    }
    // Test driver (AzaharFrame online): AZAHARFRAME_TEST_ROOM="host|join:PORT:SECONDS" fills in
    // Multiplayer's own Create Room (host, Unlisted, the first game) or Direct Connect (join,
    // 127.0.0.1) and presses it, logs the room's members each second ("xr test: room ...") and
    // quits after SECONDS.
    if (const QStringList room_test = FrameTestEnv("AZAHARFRAME_TEST_ROOM").split(QLatin1Char(':'));
        room_test.size() == 3) {
        const bool host = room_test[0] == QStringLiteral("host");
        const QString port = room_test[1];
        const int secs = room_test[2].toInt();
        QTimer::singleShot(host ? 4000 : 9000, this, [this, host, port] {
            (host ? ui->action_Start_Room : ui->action_Connect_To_Room)->trigger();
            QTimer::singleShot(1500, this, [host, port] {
                const char* cls = host ? "HostRoomWindow" : "DirectConnectWindow";
                for (QWidget* w : QApplication::topLevelWidgets()) {
                    if (!w->isVisible() || std::strcmp(w->metaObject()->className(), cls) != 0) {
                        continue;
                    }
                    const auto line = [w](const char* name) {
                        return w->findChild<QLineEdit*>(QString::fromLatin1(name));
                    };
                    if (host) {
                        line("room_name")->setText(QStringLiteral("Loopback Test"));
                        line("username")->setText(QStringLiteral("HostTest"));
                        w->findChild<QComboBox*>(QStringLiteral("host_type"))->setCurrentIndex(1);
                        auto* games = w->findChild<QComboBox*>(QStringLiteral("game_list"));
                        if (games->count() > 0) {
                            games->setCurrentIndex(0);
                        }
                        LOG_INFO(Frontend, "xr test: room: host window, {} games, host types {}",
                                 games->count(),
                                 w->findChild<QComboBox*>(QStringLiteral("host_type"))->count());
                    } else {
                        line("ip")->setText(QStringLiteral("127.0.0.1"));
                        line("nickname")->setText(QStringLiteral("JoinTest"));
                    }
                    line("port")->setText(port);
                    line("port")->setModified(true);
                    w->findChild<QPushButton*>(QString::fromLatin1(host ? "host" : "connect"))
                        ->click();
                    LOG_INFO(Frontend, "xr test: room: {} pressed", host ? "Host" : "Connect");
                    return;
                }
                LOG_INFO(Frontend, "xr test: room: no {} window", cls);
            });
        });
        auto* tick = new QTimer(this);
        connect(tick, &QTimer::timeout, this, [] {
            const auto member = Network::GetRoomMember().lock();
            if (!member) {
                return;
            }
            std::string names;
            for (const auto& m : member->GetMemberInformation()) {
                names += (names.empty() ? "" : ", ") + m.nickname;
            }
            LOG_INFO(Frontend, "xr test: room: state {}, members [{}]",
                     static_cast<int>(member->GetState()), names);
        });
        tick->start(1000);
        QTimer::singleShot(secs * 1000, this, [] {
            if (const auto member = Network::GetRoomMember().lock()) {
                member->Leave();
            }
            QCoreApplication::exit(0);
        });
    }
    // Test driver (AzaharFrame qtfit): AZAHARFRAME_TEST_MENU_SWEEP="DIR:SECONDS" goes through
    // every menu bar action (frame_menu_sweep.cpp) and quits.
    if (const QString sweep = FrameTestEnv("AZAHARFRAME_TEST_MENU_SWEEP");
        sweep.lastIndexOf(QLatin1Char(':')) > 0) {
        const int colon = static_cast<int>(sweep.lastIndexOf(QLatin1Char(':')));
        const QString dir = sweep.left(colon);
        const int ms = static_cast<int>(sweep.mid(colon + 1).toDouble() * 1000.0);
        QTimer::singleShot(ms, this, [this, dir] {
            FrameMenuSweep::Run(this, dir);
            // A game's Properties too (any file name: the pages need no game)
            Settings::SetConfiguringGlobal(false);
            {
                ConfigurePerGame d(this, 0, dir + QStringLiteral("/frame-test.3ds"), gl_renderer,
                                   physical_devices, system);
                d.show();
                QCoreApplication::processEvents();
                FrameMenuSweep::CheckPages(&d, QStringLiteral("Properties"));
                d.reject();
            }
            Settings::SetConfiguringGlobal(true);
            QTimer::singleShot(0, this, &QWidget::close);
        });
    }
#endif

    // Test driver (AzaharFrame qtfit): AZAHARFRAME_TEST_CONFIGURE="DIR:SECONDS" opens
    // Configure as the Emulation menu does, shows each page and tab, saves it
    // (configure-<page>-<tab>.png), then the same for a game's Properties
    // (properties-<tab>.png), logs where each window and its buttons are against the
    // screen ("xr test: fit ...", "inside" or "OUTSIDE") and quits.
    if (const QString cfg = FrameTestEnv("AZAHARFRAME_TEST_CONFIGURE");
        cfg.lastIndexOf(QLatin1Char(':')) > 0) {
        const int colon = static_cast<int>(cfg.lastIndexOf(QLatin1Char(':')));
        const QString dir = cfg.left(colon);
        const int ms = static_cast<int>(cfg.mid(colon + 1).toDouble() * 1000.0);
        QTimer::singleShot(ms, this, [this, dir] {
            const auto settle = [] {
                for (int i = 0; i < 5; ++i) {
                    QCoreApplication::processEvents();
                }
            };
            const auto fit = [](QDialog* d, const QString& what) {
                const QRect screen =
                    d->screen() ? d->screen()->availableGeometry() : QRect();
                const QRect win = d->frameGeometry();
                QRect buttons;
                if (auto* box = d->findChild<QDialogButtonBox*>()) {
                    buttons = QRect(box->mapToGlobal(QPoint(0, 0)), box->size());
                }
                const bool inside = screen.contains(win) && screen.contains(buttons);
                LOG_INFO(Frontend,
                         "xr test: fit {}: screen {}x{} at {},{}; window {}x{} at {},{}; "
                         "buttons {}x{} at {},{}; {}",
                         what.toStdString(), screen.width(), screen.height(), screen.x(),
                         screen.y(), win.width(), win.height(), win.x(), win.y(),
                         buttons.width(), buttons.height(), buttons.x(), buttons.y(),
                         inside ? "inside" : "OUTSIDE");
            };
            const auto pages = [&](QDialog* d, const QString& prefix) {
                auto* list = d->findChild<QListWidget*>(QStringLiteral("selectorList"));
                auto* tabs = d->findChild<QTabWidget*>(QStringLiteral("tabWidget"));
                const int rows = list ? list->count() : 1;
                for (int r = 0; r < rows; ++r) {
                    if (list) {
                        list->setCurrentRow(r);
                    }
                    settle();
                    for (int t = 0; tabs && t < tabs->count(); ++t) {
                        if (!tabs->isTabVisible(t)) {
                            continue;
                        }
                        tabs->setCurrentIndex(t);
                        settle();
                        QString name = (list ? list->item(r)->text() + QLatin1Char('-')
                                             : QString()) +
                                       tabs->tabText(t);
                        name = name.toLower().remove(QLatin1Char('&')).replace(
                            QLatin1Char(' '), QLatin1Char('_'));
                        d->grab().save(dir + QLatin1Char('/') + prefix + name +
                                       QStringLiteral(".png"));
                        fit(d, prefix + name);
                    }
                }
            };
            {
                Settings::SetConfiguringGlobal(true);
                ConfigureDialog d(this, hotkey_registry, system, gl_renderer,
                                  physical_devices, true);
                d.show();
                settle();
                pages(&d, QStringLiteral("configure-"));
                // With AZAHARFRAME_TEST_CONFIGURE_RESTORE=1: Clear All, then Restore Defaults,
                // on the Controls page; logs a button's label after each
                if (!FrameTestEnv("AZAHARFRAME_TEST_CONFIGURE_RESTORE").isEmpty()) {
                    const auto click = [&](const char* name) {
                        if (auto* b = d.findChild<QAbstractButton*>(QLatin1String(name))) {
                            b->click();
                            settle();
                        }
                    };
                    const auto label = [&](const char* step) {
                        auto* a = d.findChild<QAbstractButton*>(QStringLiteral("buttonA"));
                        auto* l = d.findChild<QAbstractButton*>(QStringLiteral("buttonL"));
                        LOG_INFO(Frontend, "xr test: restore {}: A {}; L {}", step,
                                 a ? a->text().toStdString() : "?",
                                 l ? l->text().toStdString() : "?");
                    };
                    label("before");
                    click("buttonClearAll");
                    label("after Clear All");
                    click("buttonRestoreDefaults");
                    label("after Restore Defaults");
                    d.grab().save(dir + QStringLiteral("/configure-controls-restored.png"));
                }
#if defined(ENABLE_FRAME_XR) && defined(HAVE_SDL2)
                // With AZAHARFRAME_TEST_CONFIGURE_PAD=1: an SDL virtual pad (an Xbox 360 one) on
                // Controls > VR Gamepads; the 3DS's A is picked and the pad's X pressed. Logs
                // the chips before and after and the mapping file's line for the pad.
                if (!FrameTestEnv("AZAHARFRAME_TEST_CONFIGURE_PAD").isEmpty()) {
                    const auto wait = [](int ms) {
                        QElapsedTimer t;
                        t.start();
                        while (t.elapsed() < ms) {
                            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
                            QThread::msleep(5);
                        }
                    };
                    SDL_LockJoysticks();
                    SDL_VirtualJoystickDesc desc{};
                    desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
                    desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
                    desc.naxes = SDL_CONTROLLER_AXIS_MAX;
                    desc.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
                    // "switch": a Switch Pro Controller, "dinput": a generic DirectInput pad,
                    // else an Xbox 360 one (XInput)
                    const QString kind = FrameTestEnv("AZAHARFRAME_TEST_CONFIGURE_PAD");
                    if (kind == QStringLiteral("switch")) {
                        desc.vendor_id = 0x057e;
                        desc.product_id = 0x2009;
                        desc.name = "AzaharFrame Test Pad (Switch Pro)";
                    } else if (kind == QStringLiteral("dinput")) {
                        desc.vendor_id = 0x0079; // DragonRise, a common generic USB pad
                        desc.product_id = 0x0006;
                        desc.name = "AzaharFrame Test Pad (DInput)";
                    } else {
                        desc.vendor_id = 0x045e;
                        desc.product_id = 0x028e;
                        desc.name = "AzaharFrame Test Pad";
                    }
                    const int index = SDL_JoystickAttachVirtualEx(&desc);
                    SDL_Joystick* js = index >= 0 ? SDL_JoystickOpen(index) : nullptr;
                    SDL_UnlockJoysticks();
                    LOG_INFO(Frontend, "xr test: pad: attached ({})", js ? "yes" : SDL_GetError());
                    wait(1500);
                    auto* list = d.findChild<QListWidget*>(QStringLiteral("selectorList"));
                    auto* tabs = d.findChild<QTabWidget*>(QStringLiteral("tabWidget"));
                    for (int r = 0; list && r < list->count(); ++r) {
                        if (list->item(r)->text() == tr("Controls")) {
                            list->setCurrentRow(r);
                        }
                    }
                    for (int t = 0; tabs && t < tabs->count(); ++t) {
                        if (tabs->widget(t)->findChild<QWidget*>(
                                QStringLiteral("ConfigureFrameGamepads"))) {
                            tabs->setCurrentIndex(t);
                        }
                    }
                    wait(1500);
                    const auto chip = [&](int target) {
                        auto* b = d.findChild<QAbstractButton*>(
                            QStringLiteral("padChip%1").arg(target));
                        return b;
                    };
                    const auto chips = [&](const char* step) {
                        auto* a = chip(0);
                        auto* y = chip(3);
                        auto* combo = tabs ? tabs->currentWidget()->findChild<QComboBox*>() : nullptr;
                        LOG_INFO(Frontend, "xr test: pad {}: device {}; A {}; Y {}", step,
                                 combo ? combo->currentText().toStdString() : "?",
                                 a ? a->text().toStdString() : "?",
                                 y ? y->text().toStdString() : "?");
                    };
                    for (const auto& dev : FrameXr::Input::Devices::List()) {
                        LOG_INFO(Frontend, "xr test: pad: device {} type {} steam {} by label {}",
                                 dev.name, static_cast<int>(dev.type), dev.steam_input,
                                 FrameXr::Input::ReportsByLabel(dev.type, dev.steam_input));
                    }
                    chips("before");
                    if (auto* a = chip(0)) {
                        a->click();
                    }
                    wait(300);
                    chips("listening");
                    d.grab().save(dir + QStringLiteral("/configure-controls-vr_gamepads-listening.png"));
                    SDL_JoystickSetVirtualButton(js, SDL_CONTROLLER_BUTTON_X, 1);
                    wait(300);
                    SDL_JoystickSetVirtualButton(js, SDL_CONTROLLER_BUTTON_X, 0);
                    wait(300);
                    chips("after X");
                    // The 3DS's A as HID builds it from the profile in use: its key, or the pad
                    {
                        namespace Pads = Input::FrameDesktopPads;
                        const auto& profile = Settings::values.current_input_profile;
                        const auto a_device = Pads::WrapButton(
                            Input::CreateDevice<Input::ButtonDevice>(
                                profile.buttons[Settings::NativeButton::A]),
                            Settings::NativeButton::A, Pads::Applies(profile));
                        wait(100);
                        const bool idle = a_device->GetStatus();
                        SDL_JoystickSetVirtualButton(js, SDL_CONTROLLER_BUTTON_X, 1);
                        wait(300);
                        const bool held = a_device->GetStatus();
                        {   // every 3DS face button and the D-pad as the profile's devices
                            // read them now (two at once: the pad reaches the game twice)
                            std::string on;
                            for (int b = Settings::NativeButton::A;
                                 b <= Settings::NativeButton::Right; ++b) {
                                const auto dev = Pads::WrapButton(
                                    Input::CreateDevice<Input::ButtonDevice>(profile.buttons[b]),
                                    b, Pads::Applies(profile));
                                wait(30);
                                if (dev->GetStatus()) {
                                    on += Settings::NativeButton::mapping[b];
                                    on += ' ';
                                }
                            }
                            LOG_INFO(Frontend, "xr test: pad: pad X held: 3DS buttons on: {}",
                                     on.empty() ? std::string("none") : on);
                        }
                        SDL_JoystickSetVirtualButton(js, SDL_CONTROLLER_BUTTON_X, 0);
                        wait(300);
                        LOG_INFO(Frontend,
                                 "xr test: pad: profile {} (gamepads {}): 3DS A idle {}, pad X held "
                                 "{}, after {}",
                                 profile.name, Pads::Applies(profile) ? "on" : "off", idle, held,
                                 a_device->GetStatus());
                    }
                    d.grab().save(dir + QStringLiteral("/configure-controls-vr_gamepads-pad.png"));
                    QFile mappings(QString::fromStdString(
                        FileUtil::GetUserPath(FileUtil::UserPath::UserDir) +
                        "controller-mappings.txt"));
                    if (mappings.open(QIODevice::ReadOnly | QIODevice::Text)) {
                        LOG_INFO(Frontend, "xr test: pad: controller-mappings.txt: {}",
                                 mappings.readAll().simplified().toStdString());
                    } else {
                        LOG_INFO(Frontend, "xr test: pad: no controller-mappings.txt");
                    }
                    SDL_LockJoysticks();
                    for (int i = 0; js && i < SDL_NumJoysticks(); i++) {
                        if (SDL_JoystickGetDeviceInstanceID(i) == SDL_JoystickInstanceID(js)) {
                            SDL_JoystickClose(js);
                            SDL_JoystickDetachVirtual(i);
                            js = nullptr;
                        }
                    }
                    SDL_UnlockJoysticks();
                }
#endif
            }
            {
                ConfigurePerGame d(this, 0, dir + QStringLiteral("/frame-test.3ds"),
                                   gl_renderer, physical_devices, system);
                d.show();
                settle();
                pages(&d, QStringLiteral("properties-"));
            }
            Settings::SetConfiguringGlobal(true);
            LOG_INFO(Frontend, "xr test: Configure pictures saved in {}",
                     dir.toStdString());
            QTimer::singleShot(200, qApp, &QCoreApplication::quit);
        });
    }

    if (g_frame_xr_requested) {
        FrameXr::StartOptions xr_options;
        xr_options.window_type = FrameXrWindowSystemType();
        xr_options.vr = !g_frame_xr_start_flat;
#ifdef __ANDROID__
        xr_options.android_vm = g_quest_android_vm;
        xr_options.android_activity = g_quest_android_activity;
#ifndef ENABLE_OPENGL
        if (Settings::values.graphics_api.GetValue() != Settings::GraphicsAPI::Vulkan) {
            Settings::values.graphics_api.SetValue(Settings::GraphicsAPI::Vulkan);
        }
#endif
#endif
        FrameXr::StartProblem problem = FrameXr::StartProblem::None;
        if (Settings::values.graphics_api.GetValue() != Settings::GraphicsAPI::Vulkan) {
            LOG_ERROR(Frontend, "xr: --vr needs the Vulkan renderer; running flat");
            problem = FrameXr::StartProblem::NotVulkan;
        } else if (!FrameXr::Start(xr_options)) {
            problem = FrameXr::LastStartProblem();
        }
        if (Common::FrameProduct::kPc) { // AzaharVR
            const bool started = FrameXr::IsStarted();
            ChoosePcInputProfile(started);
            if (!started) {
                system.ApplySettings();
                ShowFrameVrProblem(this, problem);
                UpdateFrameVrButton();
            }
        }
        if (FrameXr::IsStarted()) {
            // AzaharFrame flat3: flat lays the window out its own way (Large Screen to start
            // with); VR keeps the configured layout, which places the touch screen.
            Settings::frame_flat_layout.active = !FrameXr::VrShowing();
            // A flat start from the launcher picked its SDL profile; with XR the controllers come
            // through frame_xr in VR and in flat, so the other profile, chosen by name, never
            // edited (a copy when there is none).
            if (Settings::values.current_input_profile.name == kFlatGamepadProfile) {
                const auto& profiles = Settings::values.input_profiles;
                const auto other = std::find_if(profiles.begin(), profiles.end(), [](const auto& p) {
                    return p.name != kFlatGamepadProfile;
                });
                if (other != profiles.end()) {
                    Settings::LoadProfile(static_cast<int>(other - profiles.begin()));
                } else {
                    Settings::CreateProfile("Frame");
                }
                system.ApplySettings();
                LOG_INFO(Frontend, "xr: input profile {} (not {}): the Frame controllers in both modes",
                         Settings::values.current_input_profile.name, kFlatGamepadProfile);
            }
            // The Frame controllers as the input profile (unless already bound).
            if (!InputCommon::FrameXr::ProfileUsesFrameXr(Settings::values.current_input_profile)) {
                InputCommon::FrameXr::ApplyDefaultProfile(Settings::values.current_input_profile);
                system.ApplySettings();
                LOG_INFO(Frontend, "xr: Frame controller bindings applied to the input profile");
            } else if (InputCommon::FrameXr::MigrateGripBindings(
                           Settings::values.current_input_profile)) {
                // Older builds had L and R on the grips; the grips now only grab the screens.
                system.ApplySettings();
                LOG_INFO(Frontend, "xr: L and R moved from the grips to the bumpers");
            }
            // AzaharFrame: a Frame controller as the 3DS gyroscope and accelerometer (Motion
            // Controls), unless the profile has another motion device.
            // AzaharFrame kiu: per game too: the global value or the game's.
            // AzaharFrame kiugyro: Gyro Aim needs it too (it uses the right controller when
            // Motion Controls is Off).
            if ((Settings::values.vr_motion_controls.GetValue(true) != 0 ||
                 Settings::values.vr_motion_controls.GetValue() != 0 ||
                 Settings::values.vr_gyro_aim.GetValue(true) != 0 ||
                 Settings::values.vr_gyro_aim.GetValue() != 0) &&
                InputCommon::FrameXr::UseFrameMotionDevice(
                    Settings::values.current_input_profile)) {
                system.ApplySettings();
                LOG_INFO(Frontend, "xr: the Frame controller is the motion device");
            }
            // Touch needs the bottom screen in the window's layout.
            // No separate windows either: the second window stays hidden in VR.
            if (Settings::values.layout_option.GetValue() == Settings::LayoutOption::SingleScreen ||
                Settings::values.layout_option.GetValue() ==
                    Settings::LayoutOption::SeparateWindows) {
                Settings::values.layout_option.SetValue(Settings::LayoutOption::Default);
            }
            SyncMenuUISettings(); // AzaharFrame flat3: and flat's own layout, when flat
            g_frame_xr_touch_sink = std::make_unique<FrameXrTouchSink>(*render_window);
            InputCommon::FrameXr::SetTouchSink(g_frame_xr_touch_sink.get());
            FrameXr::FrontendHooks hooks;
            hooks.launch_game = [this](const std::string& path) {
                QMetaObject::invokeMethod(
                    this, [this, rom = QString::fromStdString(path)] { BootGame(rom); },
                    Qt::QueuedConnection);
            };
            hooks.stop_game = [this] {
                QMetaObject::invokeMethod(
                    this,
                    [this] {
                        ShutdownGame();
                        FrameCloseWithGame();
                    },
                    Qt::QueuedConnection);
            };
            hooks.toggle_menu = [this] {
                QMetaObject::invokeMethod(
                    this,
                    [this] {
                        if (FrameXr::Input::Devices::Hub().Listening()) {
                            // AzaharFrame qtfit: Edit Controls or the Gamepads page waits for
                            // this press; the menu stays (and the game paused)
                            return;
                        }
                        if (g_frame_mirror && g_frame_xr_set_menu) {
                            // VR: the in-game menu. Flat: the Flat menu (AzaharFrame flat4).
                            g_frame_xr_set_menu(!g_frame_mirror->MenuOpen());
                        } else if (!FrameXr::VrShowing()) {
                            if (g_frame_xr_fast_forward) {
                                g_frame_xr_fast_forward(false, "paused");
                            }
                            OnPauseContinueGame(); // the picker has no window: pause or continue
                        }
                    },
                    Qt::QueuedConnection);
            };
            hooks.menu_back = [this] { // AzaharFrame flat4: B in the Flat menu
                QMetaObject::invokeMethod(
                    this,
                    [] {
                        if (g_frame_mirror && g_frame_mirror->MenuOpen() && !FrameXr::VrShowing()) {
                            g_frame_mirror->Back();
                        }
                    },
                    Qt::QueuedConnection);
            };
            hooks.toggle_vr = [this] {
                QMetaObject::invokeMethod(
                    this,
                    [] {
                        if (g_frame_xr_switch) {
                            g_frame_xr_switch(!FrameXr::WantsVr());
                        }
                    },
                    Qt::QueuedConnection);
            };
            hooks.menu_request = [this](const FrameXr::MenuRequest& r) { // AzaharFrame tabmenu
                QMetaObject::invokeMethod(
                    this,
                    [r] {
                        if (g_frame_xr_menu_request) {
                            g_frame_xr_menu_request(r);
                        }
                    },
                    Qt::QueuedConnection);
            };
            hooks.quick_save = [this] { // AzaharFrame vrqol: View, then the Right Bumper
                QMetaObject::invokeMethod(
                    this,
                    [] {
                        if (g_frame_xr_quick_save) {
                            g_frame_xr_quick_save();
                        }
                    },
                    Qt::QueuedConnection);
            };
            hooks.quick_load = [this] { // AzaharFrame vrqol: View, then the Left Bumper
                QMetaObject::invokeMethod(
                    this,
                    [] {
                        if (g_frame_xr_quick_load) {
                            g_frame_xr_quick_load();
                        }
                    },
                    Qt::QueuedConnection);
            };
            hooks.toggle_fast_forward = [this] { // View, then the Right Trigger
                QMetaObject::invokeMethod(
                    this,
                    [] {
                        if (g_frame_xr_fast_forward) {
                            g_frame_xr_fast_forward(!g_frame_xr_fast_forward_on, "asked for");
                        }
                    },
                    Qt::QueuedConnection);
            };
            hooks.vr_changed = [this](bool vr) {
                QMetaObject::invokeMethod(
                    this,
                    [vr] {
                        if (g_frame_xr_mode_changed) {
                            g_frame_xr_mode_changed(vr);
                        }
                    },
                    Qt::QueuedConnection);
            };
            // AzaharFrame vrvis: the Stats button next to the window in VR.
            hooks.show_stats_changed = [this](bool on) {
                QMetaObject::invokeMethod(
                    this,
                    [this, on] {
                        Settings::values.vr_show_stats.SetValue(on);
                        config->Save();
                    },
                    Qt::QueuedConnection);
            };
            // AzaharFrame vrsize: grip + D-pad set the Immersive Offset or the Screen Curve;
            // saved once the presses stop for half a second.
            hooks.vr_setting_changed = [this] {
                QMetaObject::invokeMethod(
                    this,
                    [this] {
                        static bool queued = false;
                        if (queued) {
                            return;
                        }
                        queued = true;
                        QTimer::singleShot(500, this, [this] {
                            queued = false;
                            config->Save();
                        });
                    },
                    Qt::QueuedConnection);
            };
            // AzaharFrame widerview: grip + D-pad set a per-game VR setting of the game on view
            // (the XR thread has set it): write that game's own config, half a second after the
            // last press. Constructing the config reads its file into the settings, so the
            // value is kept across that.
            hooks.game_setting_changed = [this] {
                QMetaObject::invokeMethod(
                    this,
                    [this] {
                        static bool queued = false;
                        if (queued) {
                            return;
                        }
                        queued = true;
                        QTimer::singleShot(500, this, [this] {
                            queued = false;
                            // Stopped meanwhile: the settings are the global ones again.
                            if (!emulation_running || g_frame_game_config_name.empty()) {
                                return;
                            }
                            // AzaharFrame kiu: Horizontal and Vertical Scale too (both grips
                            // + D-pad).
                            FrameKeepSetting keep_wider{
                                Settings::values.vr_immersive_wider_view_level};
                            // AzaharFrame fovaxis: Render Margin's axes (the gesture steps them
                            // when they have levels of their own).
                            FrameKeepSetting keep_margin_x{
                                Settings::values.vr_immersive_render_margin_x};
                            FrameKeepSetting keep_margin_y{
                                Settings::values.vr_immersive_render_margin_y};
                            FrameKeepSetting keep_scale_x{Settings::values.vr_immersive_scale_x};
                            FrameKeepSetting keep_scale_y{Settings::values.vr_immersive_scale_y};
                            // AzaharFrame fovaxis: the Full modes' 3D Depth (grip + D-pad up
                            // and down with Field of View).
                            FrameKeepSetting keep_depth{Settings::values.vr_immersive_depth};
                            FrameKeepControls keep_controls; // AzaharFrame reticle
                            // AzaharFrame mk7flat: and every key the menu's save keeps (a
                            // preset's mode 3 registers among them, per_game_keys.h).
                            FrameXr::PerGame::KeepMenuKeys keep_menu;
                            QtConfig game_config(g_frame_game_config_name,
                                                 QtConfig::ConfigType::PerGameConfig);
                            keep_menu.Restore();
                            keep_controls.Restore();
                            keep_wider.Restore();
                            keep_margin_x.Restore();
                            keep_margin_y.Restore();
                            keep_scale_x.Restore();
                            keep_scale_y.Restore();
                            keep_depth.Restore();
                            game_config.Save();
                        });
                    },
                    Qt::QueuedConnection);
            };
            hooks.flat_screens = [this](FrameXr::FlatScreens what) { // AzaharFrame flat3
                QMetaObject::invokeMethod(
                    this,
                    [what] {
                        if (g_frame_xr_flat_screens) {
                            g_frame_xr_flat_screens(what);
                        }
                    },
                    Qt::QueuedConnection);
            };
            hooks.flat_vr_prompt = [this](FrameXr::FlatVrPrompt what) { // AzaharFrame flat
                QMetaObject::invokeMethod(
                    this, [this, what] { FrameVrPrompt(this, what); }, Qt::QueuedConnection);
            };
            FrameXr::SetFrontendHooks(std::move(hooks));
            FrameXr::SetFlatInput(FrameMode::ReadGamepad);
#ifdef ENABLE_ALT_CORES
            {
                FrameCores::HostCallbacks cb{};
                cb.on_capabilities = [](const Common::AltCore::Capabilities& c) {
                    FrameXr::SetCoreCapabilities(c);
                };
                cb.on_screen_metrics = [](const Common::AltCore::ScreenMetrics& m) {
                    FrameXr::UpdateCoreScreenMetrics(m);
                };
                cb.on_title_id = [](uint64_t tid) { FrameXr::SetGameTitleId(tid); };
                cb.on_input_sink = [](Common::AltCore::InputSink s) {
                    FrameXr::SetAltInputSink(std::move(s));
                };
                cb.on_rumble = [](float r) { FrameXr::SetRumble(r); };
                cb.on_game_running = [](bool running) { FrameXr::SetGameRunning(running); };
                cb.on_stats = [](const FrameCores::HostStats& st) {
                    FrameXr::EmuStats es;
                    es.game_fps = st.game_fps;
                    es.emulation_speed = st.emulation_speed;
                    es.frame_ms = st.frame_ms;
                    es.frame_peak_ms = st.frame_peak_ms;
                    es.slow_frames = st.slow_frames;
                    FrameXr::SetEmuStats(es);
                };
                FrameCores::AltCoreHost::SetDefaultCallbacks(std::move(cb));
            }
#endif
            // Both bumpers + View + Menu, in VR or flat: the other mode, kept for the next start.
            g_frame_xr_switch = [this](bool vr) {
                const auto apply = [vr] {
                    if (!FrameXr::SetVr(vr)) {
                        LOG_WARNING(Frontend, "xr: cannot switch to {} (no XR any more)",
                                    vr ? "VR" : "flat");
                        UpdateFrameVrButton(); // AzaharFrame flat
                        return;
                    }
                    FrameMode::WriteModeFile(vr);
                };
                if (!vr) {
                    apply();
                    return;
                }
                // AzaharFrame qtfit: dialogs and menus open in Flat close first, as VR's do when
                // it goes to Flat (frame_offscreen.cpp): a window left mapped at its Flat size
                // would stay on gamescope's screen in VR.
                if (QWidget* popup = QApplication::activePopupWidget()) {
                    popup->close();
                }
                for (QWidget* w : QApplication::topLevelWidgets()) {
                    auto* dialog = qobject_cast<QDialog*>(w);
                    if (dialog && w != this && dialog->isVisible() &&
                        dialog != g_frame_vr_prompt.data()) {
                        LOG_INFO(Frontend, "xr: VR: closing {} open in Flat",
                                 dialog->metaObject()->className());
                        dialog->reject();
                    }
                }
                // Flat to VR: the window's frame back from the theater first (Game Mode).
                static bool leaving = false;
                if (leaving) {
                    // AzaharFrame flatfix: the first press goes on (LeaveFlat runs it within 5 s).
                    LOG_INFO(Frontend, "xr: VR asked for again; the switch is under way");
                    return;
                }
                leaving = true;
                FrameMode::LeaveFlat(this, [apply] {
                    leaving = false;
                    apply();
                });
            };
            g_frame_xr_fast_forward = [this](bool on, const char* why) {
                if (on && !AltGameRunning() && (!emulation_running || !system.IsPoweredOn())) {
                    return;
                }
                if (on == g_frame_xr_fast_forward_on) {
                    return;
                }
                g_frame_xr_fast_forward_on = on;
                SetTurboEnabled(on); // Azahar's turbo speed limit (Settings, turbo_limit)
                FrameXr::SetFastForwardShown(on);
                LOG_INFO(Frontend, "xr: fast forward {} ({})", on ? "on" : "off", why);
            };
            // AzaharFrame flat3: the stick clicks in flat change the window's own layout the way
            // Azahar's Swap Screens and Toggle Screen Layout hotkeys change the configured one.
            g_frame_xr_flat_screens = [this](FrameXr::FlatScreens what) {
                auto& flat = Settings::frame_flat_layout;
                if (!flat.active || !emulation_running) {
                    return;
                }
                switch (what) {
                case FrameXr::FlatScreens::Swap:
                    TriggerSwapScreens(); // OnSwapScreens, which swaps flat's screens in flat
                    return;
                case FrameXr::FlatScreens::ToggleOther:
                    if (flat.layout == Settings::LayoutOption::SingleScreen) {
                        flat.layout = g_frame_flat_before_single;
                    } else {
                        g_frame_flat_before_single = flat.layout;
                        flat.layout = Settings::LayoutOption::SingleScreen;
                    }
                    LogFlatLayout("left stick click");
                    break;
                case FrameXr::FlatScreens::Reset:
                    flat.layout = Settings::LayoutOption::LargeScreen;
                    flat.swap = false;
                    g_frame_flat_before_single = Settings::LayoutOption::LargeScreen;
                    LogFlatLayout("right stick click held");
                    ShowFlatLabel(render_window, tr("Large Screen"));
                    break;
                case FrameXr::FlatScreens::CycleLayout:
                case FrameXr::FlatScreens::PreviousLayout: {
                    // AzaharFrame layout: from Single Screen, the next after the one it hides.
                    const Settings::LayoutOption now = flat.layout;
                    const Settings::LayoutOption from =
                        now == Settings::LayoutOption::SingleScreen ? g_frame_flat_before_single
                                                                    : now;
                    flat.layout =
                        NextFlatLayout(from, what == FrameXr::FlatScreens::PreviousLayout);
                    g_frame_flat_before_single = flat.layout;
                    LogFlatLayout(what == FrameXr::FlatScreens::PreviousLayout ? "previous layout"
                                                                                : "next layout");
                    ShowFlatLabel(render_window, tr(FrameLayoutName(flat.layout)));
                    break;
                }
                }
                SyncMenuUISettings();
                system.ApplySettings();
                UpdateSecondaryWindowVisibility();
            };
            // Emulation > Pause, whichever kind of game runs.
            const auto game_paused = [this] {
#ifdef ENABLE_ALT_CORES
                if (AltGameRunning()) {
                    return AltGamePaused();
                }
#endif
                return system.frame_limiter.IsFrameAdvancing();
            };
            g_frame_xr_mode_changed = [this, game_paused](bool vr) {
                LOG_INFO(Frontend, "xr: now {}", vr ? "in VR" : "flat");
                FrameMode::MarkFlatRunning(!vr); // AzaharFrame flat: the crash safety net
                UpdateFrameVrButton(); // AzaharFrame flat
                if (vr && g_frame_vr_prompt) {
                    g_frame_vr_prompt->done(QMessageBox::No); // AzaharFrame flat: VR already
                }
                if (g_frame_xr_fast_forward) {
                    g_frame_xr_fast_forward(false, "the mode switched");
                }
                // A switch leaves the in-game menu or the Flat menu as every other way out of it
                // does (Menu held, B, Emulation > Continue), which continues the game. Kept
                // paused, the other mode would show nothing new of the game (VR's last clear in
                // the window; in VR no picture at all, the screens get none while paused).
                // AzaharFrame flat4: before the layout and size changes below (the Flat menu may
                // have left Fullscreen, and must not go back to it in VR).
                bool paused_without_menu = false;
                if (g_frame_mirror && g_frame_mirror->MenuOpen() && g_frame_xr_set_menu) {
                    if (vr) {
                        g_frame_flat_menu_fullscreen = false;
                    }
                    g_frame_xr_set_menu(false);
                } else if (emulation_running && game_paused()) {
                    if (g_frame_mirror && g_frame_xr_set_menu) {
                        // Paused with no menu open: it stays paused, and the menu of the new
                        // mode opens below, so that something shows and Continue is at hand.
                        paused_without_menu = true;
                    } else if (!vr) {
                        // The picker: one frame, so the window shows the game again (in VR it
                        // only got a clear once a second). It stays paused.
                        system.frame_limiter.AdvanceFrame();
                        LOG_INFO(Frontend, "xr: flat, paused: one frame for the window");
                    }
                }
                // AzaharFrame flat3: Fullscreen (a game started in flat) is for flat only. In VR
                // the window is the in-game menu, with its menu bar, at the VR size.
                const bool was_fullscreen =
                    vr && emulation_running && (WindowFullscreen() || g_frame_fullscreen);
                if (was_fullscreen) {
                    HideFullscreen();
                    LOG_INFO(Frontend, "xr: VR: the window leaves Fullscreen");
                }
                // Flat's own screen layout in flat, the configured one in VR.
                Settings::frame_flat_layout.active = !vr;
                SyncMenuUISettings();
                if (emulation_running && system.IsPoweredOn()) {
                    system.GPU().Renderer().UpdateCurrentFramebufferLayout();
                }
#ifdef ENABLE_ALT_CORES
                OnAltSettingsChanged();
#endif
                if (!vr) {
                    LogFlatLayout("flat");
                }
                if (g_frame_mirror) {
                    g_frame_mirror->SetVrShowing(vr);
                }
                if (vr) {
                    if (g_frame_mirror) {
                        if (was_fullscreen) {
                            // Its geometry from before Fullscreen is flat's: the VR size again,
                            // now and once the window manager has answered.
                            g_frame_mirror->RefitWindow();
                            QTimer::singleShot(1000, this, [] {
                                if (g_frame_mirror && FrameXr::VrShowing()) {
                                    g_frame_mirror->RefitWindow();
                                }
                            });
                        }
                        FrameMode::FadeWindow(this, true); // the panel is the window in VR
                    }
                } else {
                    FrameMode::ReturnToFlat(this);
                    if (emulation_running && ui->action_Fullscreen->isChecked()) {
                        if (paused_without_menu) {
                            g_frame_flat_menu_fullscreen = true; // once the Flat menu closes
                        } else {
                            ShowFullscreen(); // as when a game starts in flat
                        }
                    }
                }
                if (paused_without_menu && g_frame_mirror && g_frame_xr_set_menu) {
                    LOG_INFO(Frontend, "xr: {}, the game paused: its menu opens",
                             vr ? "VR" : "flat");
                    g_frame_xr_set_menu(true);
                    if (vr) {
                        // The screens get no picture while paused: one frame once the session
                        // runs, so the game shows behind the menu.
                        QTimer::singleShot(500, this, [this] {
                            if (FrameXr::VrShowing() && emulation_running &&
                                system.frame_limiter.IsFrameAdvancing()) {
                                system.frame_limiter.AdvanceFrame();
                                LOG_INFO(Frontend, "xr: VR, paused: one frame for the screens");
                            }
                        });
                    }
                }
            };
            // AzaharFrame vrqol: Quick Save and Quick Load from the controllers or the in-game
            // menu. The Emulation menu's own actions do the work; this adds the confirmation: a
            // toast in the headset, else (flat, or the in-game menu is open and shows the status
            // bar) a status bar message.
            const auto notify = [this](FrameXr::Toast kind, const QString& text) {
                if (FrameXr::VrShowing() && !(g_frame_mirror && g_frame_mirror->MenuOpen())) {
                    FrameXr::ShowToast(kind);
                } else if (!message_label_used_for_movie) {
                    // Every widget in Azahar's status bar is permanent, so showMessage() has no
                    // room there: the message label (left, stretched) shows it for 3 s instead.
                    message_label->setText(text);
                    QTimer::singleShot(3000, this, [this, text] {
                        if (!message_label_used_for_movie && message_label->text() == text) {
                            message_label->clear();
                        }
                    });
                }
            };
            g_frame_xr_quick_save = [this, notify] {
                static QElapsedTimer last;
                if (!emulation_running || !FrameStatesOn() ||
                    (last.isValid() && last.elapsed() < 700)) {
                    return;
                }
                last.start();
                UpdateSaveStates();
                if (FrameSaveStateAsk(true, 0)) { // AzaharFrame savestate: About Save States
                    return;
                }
                const auto started = static_cast<u64>(QDateTime::currentSecsSinceEpoch());
                const int failures = frame_save_failures; // AzaharFrame advfix
                ui->action_Quick_Save->trigger();
                // Confirm once the file is there (the emulation thread saves at its next frame).
                auto* timer = new QTimer(this);
                timer->setInterval(150);
                int tries = 0;
                connect(timer, &QTimer::timeout, this,
                        [this, timer, notify, started, tries, failures]() mutable {
                            bool done = false;
                            // AzaharFrame advfix: it failed (Couldn't Save State shows): no Quick
                            // Saved, even if part of the file was written
                            if (frame_save_failures != failures) {
                                timer->deleteLater();
                                return;
                            }
                            if (const auto states = FrameRunningStates()) {
                                for (const auto& state : Core::ListSaveStatesIn(
                                         states->dir, states->id, states->movie)) {
                                    done |= state.slot == 0 && state.time + 1 >= started;
                                }
                            }
                            if (done) {
                                notify(FrameXr::Toast::QuickSaved, tr("Quick Saved"));
                            }
                            if (done || ++tries >= 40) { // a failed save shows Couldn't Save State
                                timer->deleteLater();
                            }
                        });
                timer->start();
            };
            g_frame_xr_quick_load = [this, notify] {
                static QElapsedTimer last;
                if (!emulation_running || !FrameStatesOn() ||
                    (last.isValid() && last.elapsed() < 700)) {
                    return;
                }
                last.start();
                UpdateSaveStates();
                if (!actions_load_state[0]->isEnabled()) {
                    notify(FrameXr::Toast::NoQuickSave, tr("No Quick Save"));
                    return;
                }
                // AzaharFrame savestate: About Save States, or a state from another build: the
                // question (in the in-game menu in VR) loads it, or not, when answered
                if (FrameSaveStateAsk(false, 0)) {
                    return;
                }
#ifdef ENABLE_ALT_CORES
                if (AltGameRunning()) { // told once it is loaded (AltStateLoaded)
                    alt_quick_loaded = [notify] {
                        notify(FrameXr::Toast::QuickLoaded, tr("Quick Loaded"));
                    };
                    ui->action_Quick_Load->trigger();
                    return;
                }
#endif
                ui->action_Quick_Load->trigger();
                notify(FrameXr::Toast::QuickLoaded, tr("Quick Loaded"));
            };

            if (FrameMirror::Wanted()) {
                g_frame_mirror = new FrameMirror(this);
                // Menu held 1 s in a game: pause (Emulation > Pause) and show this window over
                // the game; held again, B with nothing open, or Emulation > Continue: resume.
                // AzaharFrame flat4: in flat the same is the Flat menu: the window leaves
                // Fullscreen (its menu bar shows) at flat's 16:9 size, and goes back to Fullscreen
                // when the menu closes.
                g_frame_xr_set_menu = [this, game_paused](bool open) {
                    if (!g_frame_mirror || g_frame_mirror->MenuOpen() == open) {
                        return;
                    }
                    // Which one is open: the Flat menu (flat) or the in-game menu (VR).
                    static bool flat = false;
                    // AzaharVR: Menu Pauses Game (global): off, the in-game menu leaves the game
                    // running. What this opening did is what its closing undoes.
                    static bool pausing = true;
                    if (open) {
                        flat = !FrameXr::VrShowing();
                        pausing = flat || Settings::values.vr_menu_pauses_game.GetValue();
                    }
                    // AzaharFrame savestate: closed with a notice unanswered: its "no", before the
                    // game resumes (a half-loaded state stops the game here)
                    if (!open && frame_notice_answer) {
                        FrameXr::SetInGameMenuNotice("", "", "", "");
                        frame_notice_opened_menu = false;
                        auto answer = std::exchange(frame_notice_answer, {});
                        answer(0);
                        if (!emulation_running || !g_frame_mirror->MenuOpen()) {
                            return;
                        }
                    }
#ifdef ENABLE_ALT_CORES
                    if (AltGameRunning() && !flat) {
                        if (open && g_frame_xr_fast_forward) {
                            g_frame_xr_fast_forward(false, "the in-game menu opened");
                        }
                        if (open) { // of the moment it opened
                            FrameRequestAutosave(Core::Autosave::Reason::MenuOpen);
                        }
                        if (pausing) {
                            PauseAltGame(open);
                        }
                        if (open) {
                            FramePushMenuInfo();
                            FramePushAltCheats();
                        }
                        g_frame_mirror->SetMenuOpen(open);
                        FrameXr::SetInGameMenu(open);
                        return;
                    }
#endif
                    if (open && (!emulation_running || (!emu_thread && !AltGameRunning()))) {
                        return;
                    }
                    if (open && g_frame_xr_fast_forward) {
                        g_frame_xr_fast_forward(false, flat ? "the Flat menu opened"
                                                            : "the in-game menu opened");
                    }
                    // AzaharFrame autosave: the in-game menu's autosave, of the moment it opened
                    // (asked before the pause; the emulation thread makes it at its next pass)
                    const bool autosave =
                        open && !flat && FrameRequestAutosave(Core::Autosave::Reason::MenuOpen);
                    if (open && pausing && (AltGameRunning() || emu_thread->IsRunning()) &&
                        !game_paused()) {
                        OnPauseGame();
                    }
                    if (autosave && pausing) { // running: its next pass makes it
                        // Paused now: one pass to serialize it, then a frame for its picture.
                        system.frame_limiter.AdvanceFrame();
                        auto* t = new QTimer(this);
                        t->setInterval(50);
                        connect(t, &QTimer::timeout, this, [this, t, tries = 0]() mutable {
                            const int s = frame_autosave_serialized;
                            if (s != 0 || ++tries > 60) {
                                t->deleteLater();
                                if (s == 1 && emulation_running &&
                                    system.frame_limiter.IsFrameAdvancing()) {
                                    system.frame_limiter.AdvanceFrame();
                                }
                            }
                        });
                        t->start();
                    }
                    if (open && !flat) { // AzaharFrame tabmenu: the title and save slots
                        FramePushMenuInfo(); // AzaharFrame savestate: each slot's header
                        u64 title_id{};
                        const bool have_id = system.GetAppLoader().ReadProgramId(title_id) ==
                                             Loader::ResultStatus::Success;
                        static bool g_frame_mods_wired = false;
                        if (!g_frame_mods) { // AzaharFrame texui
                            g_frame_mods = new FrameMods(this);
                            g_frame_mods_wired = false;
                        }
                        if (!g_frame_mods_wired) {
                            g_frame_mods_wired = true;
                            // AzaharFrame catalog3: "<Mod> Downloaded. Restart to Enable.": a toast in the
                            // headset, the status bar in Flat
                            g_frame_mods->SetNotifier([this](const std::string& text) {
                                if (FrameXr::VrShowing()) {
                                    // AzaharFrame ui3: five seconds, a one-shot message
                                    FrameXr::ShowToastText(text, FrameXr::ToastTime::Long);
                                } else if (!message_label_used_for_movie) {
                                    const QString q = QString::fromStdString(text);
                                    message_label->setText(q);
                                    QTimer::singleShot(6000, this, [this, q] {
                                        if (!message_label_used_for_movie && message_label->text() == q) {
                                            message_label->clear();
                                        }
                                    });
                                }
                            });
                            // AzaharFrame catalog3: a mod with textures turns Custom Textures on for the game
                            g_frame_mods->SetTexturesEnabler([this]() {
                                if (CustomTex::CustomTexturesEnabled()) {
                                    return false;
                                }
                                FrameXr::MenuRequest r;
                                r.command = FrameXr::MenuCommand::SetSetting;
                                r.setting = FrameXr::MenuSetting::CustomTextures;
                                r.value = 1;
                                r.per_game = true;
                                FrameMenuRequest(r);
                                return CustomTex::CustomTexturesEnabled();
                            });
                            g_frame_mods->SetShaderSelectedCallback(
                                [this](const std::string& path, bool per_game) {
                                    ApplyCustomShaderSelection(path, per_game);
                                });
                            // AzaharFrame modcat: the game's code, for mods that fit a game build
                            g_frame_mods->SetCodeCrcSource([this]() -> std::optional<u32> {
                                std::vector<u8> code;
                                if (system.GetAppLoader().ReadCode(code) !=
                                        Loader::ResultStatus::Success ||
                                    code.empty()) {
                                    return std::nullopt;
                                }
                                return Mods::Crc32(code.data(), code.size());
                            });
                            // AzaharFrame compat: the game's region and version, for the mods and
                            // packs made for another version of it
                            g_frame_mods->SetGameInfoSource([this]() {
                                return FrameGameInfoOf(system, this->game_path.toStdString());
                            });
                            // AzaharFrame ui3: Optimize for Frame switches packs only between runs
                            g_frame_mods->SetGameRunningSource([this]() { return emulation_running; });
                            g_frame_mods->SetMenuOpenSource([]() {
                                return g_frame_mirror && g_frame_mirror->MenuOpen();
                            });
                        }
                        g_frame_mods->Open(have_id ? title_id : 0, g_frame_runs);
                        // AzaharFrame integ3: the pack too large to preload: Optimize for Frame
                        if (have_id && g_frame_preload_nudge_title == title_id) {
                            g_frame_mods->NudgeOptimizeActive(
                                std::exchange(g_frame_preload_nudge_title, 0));
                        }
                        if (!g_frame_cheats) { // AzaharFrame cheatstab
                            g_frame_cheats = new FrameCheats(
                                system,
                                [] { return g_frame_mirror && g_frame_mirror->MenuOpen(); }, this);
                            // AzaharVR sm3dl: a built-in fix's switch is the game's own setting.
                            g_frame_cheats->SetSaveGameSettings([] {
                                if (g_frame_game_config_name.empty()) {
                                    return;
                                }
                                std::optional<QtConfig> game_config;
                                {
                                    FrameXr::PerGame::KeepMenuKeys keep;
                                    game_config.emplace(g_frame_game_config_name,
                                                        QtConfig::ConfigType::PerGameConfig);
                                }
                                game_config->Save();
                            });
                        }
                        g_frame_cheats->Open(have_id ? title_id : 0, this->game_path.toStdString());
                        if (g_frame_ctgp7) { // AzaharFrame ctgp7
                            g_frame_ctgp7->Open(have_id ? title_id : 0, this->game_path);
                        }
                    }
                    if (open && flat) {
                        g_frame_flat_menu_fullscreen |= WindowFullscreen() || g_frame_fullscreen;
                        if (WindowFullscreen() || g_frame_fullscreen) {
                            HideFullscreen();
                        }
                        // Flat's size again (the geometry from before Fullscreen may be another
                        // mode's), now and once the window manager has answered.
                        g_frame_mirror->RefitWindow();
                        QTimer::singleShot(1000, this, [] {
                            if (g_frame_mirror && g_frame_mirror->MenuOpen() &&
                                !FrameXr::VrShowing()) {
                                g_frame_mirror->RefitWindow();
                            }
                        });
                        // One frame at the new size, so the window shows the paused game under
                        // the menu bar and not the picture of the Fullscreen window stretched.
                        QTimer::singleShot(300, this, [this] {
                            if (g_frame_mirror && g_frame_mirror->MenuOpen() &&
                                !FrameXr::VrShowing() && emulation_running &&
                                system.frame_limiter.IsFrameAdvancing()) {
                                system.frame_limiter.AdvanceFrame();
                            }
                        });
                        activateWindow();
                    }
                    g_frame_mirror->SetMenuOpen(open);
                    FrameXr::SetInGameMenu(open);
                    if (flat) {
                        LOG_INFO(Frontend, "xr: Flat menu {}",
                                 open ? (g_frame_flat_menu_fullscreen
                                             ? "open, game paused, the window left Fullscreen"
                                             : "open, game paused")
                                      : "closed");
                    } else {
                        LOG_INFO(Frontend, "xr: in-game menu {}",
                                 !open ? "closed" : pausing ? "open, game paused" : "open, game running");
                    }
                    if (!open && pausing && emulation_running && game_paused()) {
                        OnResumeGame(false);
                    }
                    if (!open) {
                        const bool fullscreen_again = g_frame_flat_menu_fullscreen;
                        g_frame_flat_menu_fullscreen = false;
                        if (flat && fullscreen_again && emulation_running &&
                            !FrameXr::VrShowing()) {
                            ShowFullscreen();
                            LOG_INFO(Frontend, "xr: Flat menu closed: Fullscreen again");
                        }
                    }
                };
                g_frame_mirror->SetCloseMenuHandler([] {
                    if (g_frame_xr_set_menu) {
                        g_frame_xr_set_menu(false);
                    }
                });
                g_frame_xr_menu_request = [this](const FrameXr::MenuRequest& r) {
                    FrameMenuRequest(r);
                };
                if (FrameXr::VrShowing()) {
                    FrameMode::FadeWindow(this, true);
                } else {
                    g_frame_mirror->SetVrShowing(false);
                }
            }
            if (!FrameXr::VrShowing()) {
                FrameMode::StartFlat(this); // the window to SteamVR's theater (Game Mode)
                FrameMode::MarkFlatRunning(true); // AzaharFrame flat: the crash safety net
            }
            UpdateFrameVrButton(); // AzaharFrame flat
            FrameXrPushGameDirs();
            FrameXrPushControls(); // AzaharFrame vrvis
            // AzaharFrame memwarn: the memory watch (frame_memwarn.h): its toast and pause come
            // to the GUI thread
            frame_memwarn = std::make_unique<FrameMemWarn>(
                [this](FrameXr::MemWatch::Action a, u64 used, u64 max) {
                    QMetaObject::invokeMethod(
                        this,
                        [this, a, used, max] { FrameMemoryEvent(static_cast<int>(a), used, max); },
                        Qt::QueuedConnection);
                });
            // Test driver: AZAHARFRAME_TEST_MEMWARN_ANSWER="textures|resume|stop:SECONDS"
            // answers the memory dialog that many seconds after it shows (and
            // AZAHARFRAME_TEST_MEMWARN_SHOTS=DIR saves the Qt dialog there as it shows, in VR too)
            if (const QString answer = FrameTestEnv("AZAHARFRAME_TEST_MEMWARN_ANSWER");
                !answer.isEmpty()) {
                const auto parts = answer.split(QLatin1Char(':'));
                frame_memwarn_answer_test = parts[0];
                frame_memwarn_answer_test_ms =
                    parts.size() > 1 ? static_cast<int>(parts[1].toDouble() * 1000.0) : 3000;
            }
            // AzaharFrame crashreport: the last run ended badly (memguard's out of memory
            // included): say so once, with Send Report and Save Report
            QTimer::singleShot(1500, this, [this] { FrameCrashDialog::ShowPending(this); });
#ifdef AZAHARVR_QUEST
            // The XR Elite starts without the file access (AzaharVrActivity). Text approved by the owner.
            if (std::getenv("AZAHARVR_NO_FILE_ACCESS")) {
                QTimer::singleShot(2500, this, [this] {
                    auto* box = new QMessageBox(
                        QMessageBox::Information, tr("File Access Is Off"),
                        tr("Allow file access for Azahar VR in the headset's settings, then start it "
                           "again.\n\nUntil then, games and saves are in the app's own folder."),
                        QMessageBox::Ok, this);
                    box->setAttribute(Qt::WA_DeleteOnClose);
                    box->open();
                });
            }
#endif
#ifndef AZAHARFRAME_RELEASE_BUILD
            if (!FrameTestEnv("AZAHARFRAME_TEST_CRASH_SHOTS").isEmpty()) {
                QTimer::singleShot(3000, this, [this] { FrameCrashDialog::TestShots(this); });
            }
            // Test only: Report a Problem opens by itself N s in (AZAHARFRAME_TEST_CRASH_ANSWER
            // answers it)
            if (const int at = FrameTestEnvInt("AZAHARFRAME_TEST_REPORT_PROBLEM");
                at > 0) {
                QTimer::singleShot(at * 1000, this, [] { g_frame_report_problem(); });
            }
            // Test only: a deliberate crash, for the report's way to Sentry
            if (qEnvironmentVariable("AZAHARFRAME_SENTRY_TEST_CRASH") == QStringLiteral("1")) {
                QTimer::singleShot(5000, this, [] {
                    const std::string message =
                        "Sentry test error " +
                        QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toStdString();
                    LOG_CRITICAL(Frontend, "xr test: crashing on purpose: {}", message);
                    Common::Log::Stop();
                    Common::FrameCrash::TestCrash(message);
                });
            }
#endif

            std::signal(SIGTERM, FrameXrOnSignal);
            std::signal(SIGINT, FrameXrOnSignal);
#ifndef _WIN32 // AzaharVR: no SIGHUP on Windows
            std::signal(SIGHUP, FrameXrOnSignal); // AzaharFrame integ3: a hangup quits cleanly too
#endif
            auto* signal_timer = new QTimer(this);
            connect(signal_timer, &QTimer::timeout, this, [this] {
                if (g_frame_xr_terminate) {
                    g_frame_xr_terminate = 0;
                    LOG_INFO(Frontend, "xr: termination signal, stopping");
                    ShutdownGame();
                    close();
                }
            });
            signal_timer->start(100);

            // Test driver: AZAHARFRAME_TEST_VR_TOGGLES="20,35" switches VR / flat at those seconds
            // after start, as the chord does.
            for (const QString& at :
                 FrameTestEnv("AZAHARFRAME_TEST_VR_TOGGLES").split(QLatin1Char(','),
                                                                          Qt::SkipEmptyParts)) {
                const int ms = static_cast<int>(at.toDouble() * 1000.0);
                QTimer::singleShot(ms, this, [ms] {
                    LOG_INFO(Frontend, "xr test: VR / flat switch at {} ms", ms);
                    if (g_frame_xr_switch) {
                        g_frame_xr_switch(!FrameXr::WantsVr());
                    }
                });
            }

            // Test driver (AzaharFrame flat): AZAHARFRAME_TEST_SHOTS="DIR:SECONDS" saves the
            // window (flat-window.png) and its status bar (flat-statusbar.png) at that time after
            // start, then opens "Switch to VR?" as Menu held 3 s does, saves it alone
            // (flat-vr-prompt.png) and over the window (flat-vr-prompt-window.png), and answers No.
            if (const QString shots = FrameTestEnv("AZAHARFRAME_TEST_SHOTS");
                shots.lastIndexOf(QLatin1Char(':')) > 0) {
                const int colon = static_cast<int>(shots.lastIndexOf(QLatin1Char(':')));
                const QString dir = shots.left(colon);
                const int ms = static_cast<int>(shots.mid(colon + 1).toDouble() * 1000.0);
                QTimer::singleShot(ms, this, [this, dir] {
                    grab().save(dir + QStringLiteral("/flat-window.png"));
                    statusBar()->grab().save(dir + QStringLiteral("/flat-statusbar.png"));
                    LOG_INFO(Frontend, "xr test: window and status bar saved in {}",
                             dir.toStdString());
                    FrameVrPrompt(this, FrameXr::FlatVrPrompt::Open);
                    QTimer::singleShot(1000, this, [this, dir] {
                        if (!g_frame_vr_prompt) {
                            LOG_WARNING(Frontend, "xr test: no Switch to VR? to save");
                            return;
                        }
                        const QPixmap box = g_frame_vr_prompt->grab();
                        box.save(dir + QStringLiteral("/flat-vr-prompt.png"));
                        QPixmap all = grab();
                        QPainter painter(&all);
                        painter.drawPixmap(g_frame_vr_prompt->mapToGlobal(QPoint(0, 0)) -
                                               mapToGlobal(QPoint(0, 0)),
                                           box);
                        painter.end();
                        all.save(dir + QStringLiteral("/flat-vr-prompt-window.png"));
                        LOG_INFO(Frontend, "xr test: Switch to VR? saved");
                        FrameVrPrompt(this, FrameXr::FlatVrPrompt::No);
                    });
                });
            }

            // Test driver (AzaharFrame memguard): AZAHARFRAME_TEST_PRELOAD_SHOT="DIR:SECONDS" makes
            // the Flat "Preload Textures?" dialog with the numbers of that moment (the running
            // game's pack), saves it (flat-preload.png), and the VR one as the menu would get it
            // (the Textures dialog, through AskPreload), then closes both.
            if (const QString shot = FrameTestEnv("AZAHARFRAME_TEST_PRELOAD_SHOT");
                shot.lastIndexOf(QLatin1Char(':')) > 0) {
                const int colon = static_cast<int>(shot.lastIndexOf(QLatin1Char(':')));
                const QString dir = shot.left(colon);
                const int ms = static_cast<int>(shot.mid(colon + 1).toDouble() * 1000.0);
                QTimer::singleShot(ms, this, [this, dir] {
                    QDialog* d = FrameMakePreloadDialog(this, FramePreloadConfirmText());
                    d->setAttribute(Qt::WA_DeleteOnClose);
                    d->show();
                    QTimer::singleShot(800, this, [d, dir] {
                        d->grab().save(dir + QStringLiteral("/flat-preload.png"));
                        LOG_INFO(Frontend, "xr test: Preload Textures? saved in {}",
                                 dir.toStdString());
                        d->close();
                    });
                });
            }

            // Test driver: AZAHARFRAME_TEST_RESOLUTIONS="20:1,35:4" sets Internal Resolution
            // (the setting's value) at those seconds after start, as the settings would.
            for (const QString& step :
                 FrameTestEnv("AZAHARFRAME_TEST_RESOLUTIONS").split(QLatin1Char(','),
                                                                           Qt::SkipEmptyParts)) {
                const auto parts = step.split(QLatin1Char(':'));
                if (parts.size() != 2) {
                    continue;
                }
                const int ms = static_cast<int>(parts[0].toDouble() * 1000.0);
                const u32 factor = parts[1].toUInt();
                QTimer::singleShot(ms, this, [ms, factor] {
                    LOG_INFO(Frontend, "xr test: Internal Resolution {} at {} ms", factor, ms);
                    Settings::RunningGraphics().resolution_factor.SetValue(factor);
                });
            }

            // Test driver: AZAHARFRAME_TEST_SHAPES="20:3,35:0" sets Screen Shape (vr_top_aspect)
            // at those seconds after start, as the settings would.
            for (const QString& step :
                 FrameTestEnv("AZAHARFRAME_TEST_SHAPES").split(QLatin1Char(','),
                                                                      Qt::SkipEmptyParts)) {
                const auto parts = step.split(QLatin1Char(':'));
                if (parts.size() != 2) {
                    continue;
                }
                const int ms = static_cast<int>(parts[0].toDouble() * 1000.0);
                const u32 shape = parts[1].toUInt();
                QTimer::singleShot(ms, this, [ms, shape] {
                    LOG_INFO(Frontend, "xr test: Screen Shape {} at {} ms", shape, ms);
                    Settings::values.vr_top_aspect.SetValue(shape);
                });
            }

            // Test driver (AzaharFrame stereo): AZAHARFRAME_TEST_DEPTH="20:10,26:30" sets 3D Depth
            // (factor_3d, this game's value) at those seconds after start, as the menu's slider.
            for (const QString& step :
                 FrameTestEnv("AZAHARFRAME_TEST_DEPTH").split(QLatin1Char(','),
                                                                     Qt::SkipEmptyParts)) {
                const auto parts = step.split(QLatin1Char(':'));
                if (parts.size() != 2) {
                    continue;
                }
                const int ms = static_cast<int>(parts[0].toDouble() * 1000.0);
                const u32 depth = std::min(parts[1].toUInt(), 100u);
                QTimer::singleShot(ms, this, [ms, depth] {
                    LOG_INFO(Frontend, "xr test: 3D Depth {} at {} ms", depth, ms);
                    Settings::values.factor_3d.SetValue(depth);
                });
            }

            // Test driver (Next-gen 3D): AZAHARFRAME_TEST_SYNTHETIC_3D="MODE:20,30[:mono]" sets
            // Synthetic 3D (0 Off, 1 Depth Shift, 2 True 3D), Side by Side Full Width and 3D Depth
            // 100 at start and takes a screenshot (Capture Screenshot) at those seconds. With
            // "mono" the game sees its 3D slider down (it draws one eye), as a one-eye game.
            if (const QStringList parts =
                    FrameTestEnv("AZAHARFRAME_TEST_SYNTHETIC_3D").split(QLatin1Char(':'));
                parts.size() >= 2) {
                if (parts.size() >= 3 && parts[2] == QStringLiteral("mono")) {
                    Settings::frame_flat_mono = true;
                }
                const u32 mode = std::min(parts[0].toUInt(), 2u);
                Settings::values.vr_synthetic_3d.SetValue(mode);
                Settings::values.render_3d.SetValue(Settings::StereoRenderOption::SideBySideFull);
                Settings::values.factor_3d.SetValue(100);
                LOG_INFO(Frontend, "xr test: Synthetic 3D {}, Side by Side Full Width", mode);
                // AZAHARFRAME_TEST_HUD_DEPTH="-50".."50": HUD Depth (vr_hud_depth) too
                if (const QString hud = FrameTestEnv("AZAHARFRAME_TEST_HUD_DEPTH"); !hud.isEmpty()) {
                    Settings::values.vr_hud_depth.SetValue(std::clamp(hud.toInt(), -50, 50));
                    LOG_INFO(Frontend, "xr test: HUD Depth {}", Settings::values.vr_hud_depth.GetValue());
                }
                for (const QString& at : parts[1].split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                    const int ms = static_cast<int>(at.toDouble() * 1000.0);
                    QTimer::singleShot(ms, this, [this, ms] {
                        LOG_INFO(Frontend, "xr test: screenshot at {} ms", ms);
                        OnCaptureScreenshot();
                    });
                }
            }

            // Test driver (AzaharFrame natural): AZAHARFRAME_TEST_NATURAL="20:50,26:100" sets the
            // Full modes' 3D Depth (vr_immersive_depth) and AZAHARFRAME_TEST_WORLD_SCALE="20:45"
            // World Scale (percent) at those seconds after start, as the menu would.
            for (const char* env : {"AZAHARFRAME_TEST_NATURAL", "AZAHARFRAME_TEST_WORLD_SCALE"}) {
                const bool leaning = std::string_view{env}.ends_with("WORLD_SCALE");
                for (const QString& step :
                     FrameTestEnv(env).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                    const auto parts = step.split(QLatin1Char(':'));
                    if (parts.size() != 2) {
                        continue;
                    }
                    const int ms = static_cast<int>(parts[0].toDouble() * 1000.0);
                    const u32 value = leaning ? std::clamp(parts[1].toUInt(), 10u, 400u)
                                              : std::min(parts[1].toUInt(), 100u);
                    QTimer::singleShot(ms, this, [ms, value, leaning] {
                        LOG_INFO(Frontend, "xr test: {} {} at {} ms",
                                 leaning ? "World Scale" : "Immersive 3D Depth", value, ms);
                        if (leaning) {
                            Settings::values.vr_immersive_world_scale.SetValue(
                                static_cast<float>(value));
                        } else {
                            Settings::values.vr_immersive_depth.SetValue(value);
                        }
                    });
                }
            }

            // Test driver (AzaharFrame hangwatch): AZAHARFRAME_TEST_FACTOR_CAPS="0:2,75:3,140:4"
            // caps the drawn factor at that many times from that many seconds after start
            // (VideoCore::DynamicResolution::g_test_factor; 0 lifts the cap). Unlike
            // AZAHARFRAME_TEST_RESOLUTIONS no setting changes, so nothing is saved. The ramp of the
            // headset hang test.
            for (const QString& step : FrameTestEnv("AZAHARFRAME_TEST_FACTOR_CAPS")
                                           .split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const auto parts = step.split(QLatin1Char(':'));
                if (parts.size() != 2) {
                    continue;
                }
                const u32 factor = parts[1].trimmed().toUInt();
                const auto apply = [factor] {
                    LOG_INFO(Frontend, "xr test: resolution cap {}x", factor);
                    VideoCore::DynamicResolution::g_test_factor.store(factor,
                                                                      std::memory_order_relaxed);
                };
                if (parts[0].toDouble() <= 0.0) {
                    apply(); // before the game's first frame
                } else {
                    QTimer::singleShot(static_cast<int>(parts[0].toDouble() * 1000.0), this,
                                       apply);
                }
            }

            // Test driver (AzaharFrame memguard): AZAHARFRAME_TEST_STATES="12:save0,16:load0,..."
            // saves (saveN) or loads (loadN) state slot N (0: the quick save) that many seconds
            // after start, and logs the custom texture uploads so far (they go on after a load
            // when the replacements come back).
            for (const QString& step : FrameTestEnv("AZAHARFRAME_TEST_STATES")
                                           .split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const auto parts = step.split(QLatin1Char(':'));
                if (parts.size() != 2) {
                    continue;
                }
                const QString what = parts[1].trimmed();
                // AzaharFrame hangwatch: "quit" stops the game and closes Azahar (an unattended
                // run's launch ends by itself).
                if (what == QStringLiteral("quit")) {
                    QTimer::singleShot(static_cast<int>(parts[0].toDouble() * 1000.0), this,
                                       [this] {
                                           LOG_INFO(Frontend, "xr test: quit");
                                           ShutdownGame();
                                           QTimer::singleShot(2000, this, &QWidget::close);
                                       });
                    continue;
                }
                // AzaharFrame fovscale: "hold" turns frame advancing on (the game stops at the end
                // of its frame), "step" lets one frame through, "go" turns it off. Held before a
                // load, the game stops at the first frame after it, the same in every run: two
                // runs with other settings show the same game moment (the mock's picture checks).
                if (what == QStringLiteral("hold") || what == QStringLiteral("step") ||
                    what == QStringLiteral("go")) {
                    QTimer::singleShot(static_cast<int>(parts[0].toDouble() * 1000.0), this,
                                       [this, what] {
                                           LOG_INFO(Frontend, "xr test: frame advance {}",
                                                    what.toStdString());
                                           auto& limiter = system.frame_limiter;
                                           if (what == QStringLiteral("step")) {
                                               limiter.AdvanceFrame();
                                           } else {
                                               limiter.SetFrameAdvancing(what ==
                                                                         QStringLiteral("hold"));
                                           }
                                       });
                    continue;
                }
                const bool save = what.startsWith(QStringLiteral("save"));
                // AzaharFrame oot: loadanyN loads slot N with Load Anyway (a state from another
                // build, as the owner's quick save is for a mock of this one), asking nothing.
                const bool any = what.startsWith(QStringLiteral("loadany"));
                const u32 slot = what.mid(any ? 7 : 4).toUInt();
                if ((!save && !what.startsWith(QStringLiteral("load"))) ||
                    slot >= Core::SaveStateSlotCount) {
                    continue;
                }
                if (any) {
                    QTimer::singleShot(static_cast<int>(parts[0].toDouble() * 1000.0), this,
                                       [this, slot] {
                                           LOG_INFO(Frontend, "xr test: state loadany{}", slot);
                                           FrameLoadAnyway(slot);
                                       });
                    continue;
                }
                auto uploads = [] {
                    return Common::StallTelemetry::Get().custom_upload_count.load(
                        std::memory_order_relaxed);
                };
                QTimer::singleShot(
                    static_cast<int>(parts[0].toDouble() * 1000.0), this,
                    [this, save, slot, what, uploads] {
                        LOG_INFO(Frontend, "xr test: state {} ({} custom uploads)",
                                 what.toStdString(), uploads());
                        UpdateSaveStates();
                        (save ? actions_save_state : actions_load_state)[slot]->trigger();
                        QTimer::singleShot(3000, this, [what, uploads] {
                            LOG_INFO(Frontend, "xr test: state {} +3 s ({} custom uploads)",
                                     what.toStdString(), uploads());
                        });
                    });
            }

            // Test driver (AzaharFrame autosave): AZAHARFRAME_TEST_AUTOSAVE="5:on,20:menu,24:close,
            // 40:load:1,50:undo,55:vr:keep:2:game" at those seconds after start: on / off
            // (Emulation > Autosave), every:N / keep:N (the same way), menu / close (the in-game
            // menu), load:N (Autosave N, newest 1), undo (Undo Load), slot:N (Save State N),
            // stop / quit (Emulation > Stop, the window closed), vr:<autosave|every|keep>:
            // <value>:<game|global> (the in-game menu's Settings rows, in that scope; useglobal:
            // the row's Use Global Value, the value ignored).
            for (const QString& step : FrameTestEnv("AZAHARFRAME_TEST_AUTOSAVE")
                                           .split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const auto parts = step.split(QLatin1Char(':'));
                if (parts.size() < 2) {
                    continue;
                }
                const int ms = static_cast<int>(parts[0].toDouble() * 1000.0);
                QTimer::singleShot(ms, this, [this, parts, ms] {
                    const QString what = parts[1];
                    const u32 n = parts.size() > 2 ? parts[2].toUInt() : 0;
                    LOG_INFO(Frontend, "autosave test: {} at {} ms",
                             parts.mid(1).join(QLatin1Char(':')).toStdString(), ms);
                    if (what == QStringLiteral("on") || what == QStringLiteral("off")) {
                        FrameSetAutosaveSetting(0, what == QStringLiteral("on") ? 1 : 0);
                    } else if (what == QStringLiteral("every")) {
                        FrameSetAutosaveSetting(1, n);
                    } else if (what == QStringLiteral("keep")) {
                        FrameSetAutosaveSetting(2, n);
                    } else if (what == QStringLiteral("menu") || what == QStringLiteral("close")) {
                        if (g_frame_xr_set_menu) {
                            g_frame_xr_set_menu(what == QStringLiteral("menu"));
                        }
                    } else if (what == QStringLiteral("load") && n >= 1) {
                        FrameAutosaveList(); // the test's "Autosave N": as listed now
                        FrameLoadAutosave(n <= frame_autosaves.size()
                                              ? Core::Autosave::EntryId(frame_autosaves[n - 1])
                                              : std::string("gone"));
                    } else if (what == QStringLiteral("loadid") && parts.size() > 2) {
                        FrameLoadAutosave(parts.mid(2).join(QLatin1Char(':')).toStdString());
                    } else if (what == QStringLiteral("qtshots")) {
                        // Emulation > Load State, the Emulation menu and Configure > General and
                        // Graphics (global, then this game's) as PNGs in
                        // AZAHARFRAME_TEST_AUTOSAVE_SHOTS.
                        const QString dir = FrameTestEnv("AZAHARFRAME_TEST_AUTOSAVE_SHOTS");
                        UpdateSaveStates();
                        const auto shoot = [](QMenu* menu, QString file) {
                            menu->popup(QPoint(0, 0));
                            QTimer::singleShot(400, menu, [menu, file] {
                                menu->grab().save(file);
                                menu->hide();
                            });
                        };
                        shoot(ui->menu_Load_State, dir + QStringLiteral("/qt-load-state.png"));
                        QTimer::singleShot(900, this, [this, shoot, dir] {
                            shoot(ui->menu_Emulation, dir + QStringLiteral("/qt-emulation.png"));
                        });
                        QTimer::singleShot(1800, this, [this, dir] {
                            for (const bool global : {true, false}) {
                                Settings::SetConfiguringGlobal(global);
                                ConfigureGeneral general;
                                general.resize(general.sizeHint().expandedTo(QSize(560, 0)));
                                general.grab().save(
                                    dir + (global ? QStringLiteral("/qt-configure-general.png")
                                                  : QStringLiteral("/qt-properties-general.png")));
                                // AzaharFrame accxfer: the Graphics tab too
                                ConfigureGraphics graphics(QString{}, physical_devices,
                                                           system.IsPoweredOn());
                                graphics.resize(graphics.sizeHint().expandedTo(QSize(560, 0)));
                                graphics.grab().save(
                                    dir + (global ? QStringLiteral("/qt-configure-graphics.png")
                                                  : QStringLiteral("/qt-properties-graphics.png")));
                                // AzaharFrame xfergpu: Accurate Image Copies' open list, each
                                // choice highlighted with the tooltip it shows
                                auto* box = graphics.findChild<QComboBox*>(
                                    QStringLiteral("image_copy_accuracy_combobox"));
                                if (!box) {
                                    continue;
                                }
                                graphics.show();
                                box->showPopup();
                                QWidget* row = box->parentWidget();
                                QAbstractItemView* list = box->view();
                                for (int i = 0; i < box->count(); i++) {
                                    if (box->itemText(i).isEmpty()) {
                                        continue; // the per-game list's separator
                                    }
                                    list->setCurrentIndex(box->model()->index(i, 0));
                                    QLabel tip(box->itemData(i, Qt::ToolTipRole).toString());
                                    tip.setPalette(QToolTip::palette());
                                    tip.setFont(QToolTip::font());
                                    tip.setStyleSheet(QStringLiteral(
                                        "background: palette(tool-tip-base); color: "
                                        "palette(tool-tip-text); border: 1px solid "
                                        "palette(mid); padding: 4px;"));
                                    tip.adjustSize();
                                    const QPixmap top = row->grab();
                                    const QPixmap open = list->window()->grab();
                                    const QPixmap note = tip.grab();
                                    const int x = box->x();
                                    const int y = list->visualRect(list->currentIndex()).center().y();
                                    QPixmap shot(std::max(top.width(), x + open.width() + 8 +
                                                                           note.width()),
                                                 top.height() + open.height());
                                    shot.fill(graphics.palette().color(QPalette::Window));
                                    QPainter p(&shot);
                                    p.drawPixmap(0, 0, top);
                                    p.drawPixmap(x, top.height(), open);
                                    p.drawPixmap(x + open.width() + 8,
                                                 top.height() + y - note.height() / 2, note);
                                    p.end();
                                    shot.save(dir + QStringLiteral("/qt-image-copies-%1-%2.png")
                                                        .arg(global ? QStringLiteral("global")
                                                                    : QStringLiteral("game"))
                                                        .arg(i));
                                }
                                box->hidePopup();
                                graphics.hide();
                            }
                            for (const bool global : {true, false}) { // AzaharFrame ffaudio
                                Settings::SetConfiguringGlobal(global);
                                ConfigureAudio audio(true);
                                audio.resize(audio.sizeHint().expandedTo(QSize(560, 0)));
                                audio.grab().save(dir + (global ? QStringLiteral("/qt-configure-audio.png")
                                                                : QStringLiteral("/qt-properties-audio.png")));
                            }
                            Settings::SetConfiguringGlobal(true);
                            LOG_INFO(Frontend, "autosave test: Qt pictures saved in {}",
                                     dir.toStdString());
                        });
                    } else if (what == QStringLiteral("quit")) {
                        close(); // the window's close, as a person quits
                    } else if (what == QStringLiteral("stop")) {
                        OnStopGame();
                    } else if (what == QStringLiteral("slot") && n >= 1) {
                        FrameDoSave(n); // a slot's save, held time compared with an autosave's
                    } else if (what == QStringLiteral("undo")) {
                        FrameUndoLoad();
                    } else if (what == QStringLiteral("vr") && parts.size() >= 5 &&
                               g_frame_mirror && g_frame_xr_set_menu) {
                        const bool was_open = g_frame_mirror->MenuOpen();
                        g_frame_xr_set_menu(true);
                        FrameXr::MenuRequest r;
                        r.command = FrameXr::MenuCommand::SetSetting;
                        r.setting = parts[2] == QStringLiteral("autosave")
                                        ? FrameXr::MenuSetting::Autosave
                                    : parts[2] == QStringLiteral("every")
                                        ? FrameXr::MenuSetting::AutosaveEvery
                                        : FrameXr::MenuSetting::AutosaveKeep;
                        r.value = parts[3].toInt();
                        r.per_game = parts[4] == QStringLiteral("game");
                        if (parts[4] == QStringLiteral("useglobal")) { // AzaharFrame useglobal
                            r.command = FrameXr::MenuCommand::UseGlobalValue;
                        }
                        FrameMenuRequest(r);
                        if (!was_open) {
                            g_frame_xr_set_menu(false);
                        }
                    }
                });
            }

            // Test driver (headless runs): AZAHARFRAME_TEST_BOOTS="a.3ds|b.cci" boots
            // each ROM in turn after the first, each for AZAHARFRAME_TEST_SECONDS (15).
            const QString boots = FrameTestEnv("AZAHARFRAME_TEST_BOOTS");
            if (!boots.isEmpty()) {
                const int seconds = FrameTestEnvInt("AZAHARFRAME_TEST_SECONDS");
                const int period_ms = (seconds > 0 ? seconds : 15) * 1000;
                int at_ms = game_path.isEmpty() ? 1000 : period_ms;
                for (const QString& rom : boots.split(QLatin1Char('|'), Qt::SkipEmptyParts)) {
                    QTimer::singleShot(at_ms, this, [this] {
                        LOG_INFO(Frontend, "xr test: stopping the game");
                        ShutdownGame();
                    });
                    QTimer::singleShot(at_ms + 2000, this, [this, rom] {
                        LOG_INFO(Frontend, "xr test: booting {}", rom.toStdString());
                        BootGame(rom);
                    });
                    at_ms += 2000 + period_ms;
                }
            }
        }
    }
#endif

    if (!game_path.isEmpty()) {
        BootGame(game_path);
    }
}

GMainWindow::~GMainWindow() {
#ifdef ENABLE_QT_UPDATE_CHECKER
    UpdateChecker::RequestStop(); // AzaharVR updatecheck
#endif
#ifdef ENABLE_FRAME_XR // AzaharVR: builds with ENABLE_FRAME_XR off
    frame_memwarn.reset(); // AzaharFrame memwarn: its thread posts to this window
#endif
    // Will get automatically deleted otherwise
    if (!render_window->parent()) {
        delete render_window;
    }
    filter->hotkey_registry = nullptr;

    Pica::g_debug_context.reset();
    Network::Shutdown();
}

void GMainWindow::InitializeWidgets() {
    render_window = new GRenderWindow(this, emu_thread.get(), system, false);
    secondary_window = new GRenderWindow(this, emu_thread.get(), system, true);
    render_window->hide();
    secondary_window->hide();
    secondary_window->setParent(nullptr);

#ifndef ENABLE_FFMPEG
    ui->action_Dump_Video->setVisible(false);
#endif
    game_list = new GameList(*play_time_manager, this);
    ui->horizontalLayout->addWidget(game_list);

    game_list_placeholder = new GameListPlaceholder(this);
    ui->horizontalLayout->addWidget(game_list_placeholder);
    game_list_placeholder->setVisible(false);

    loading_screen = new LoadingScreen(this);
    loading_screen->hide();
    ui->horizontalLayout->addWidget(loading_screen);
    connect(loading_screen, &LoadingScreen::Hidden, this, [&] {
        loading_screen->Clear();
        if (emulation_running) {
            render_window->show();
            render_window->setFocus();
            render_window->activateWindow();
        }
    });

    InputCommon::Init();
    multiplayer_state = new MultiplayerState(system, this, game_list->GetModel(),
                                             ui->action_Leave_Room, ui->action_Show_Room);
    multiplayer_state->setVisible(false);

    UpdateBootHomeMenuState();

    // Create status bar
    message_label = new QLabel();
    // Configured separately for left alignment
    message_label->setFrameStyle(QFrame::NoFrame);
    message_label->setContentsMargins(4, 0, 4, 0);
    message_label->setAlignment(Qt::AlignLeft);
    statusBar()->addPermanentWidget(message_label, 1);

    progress_bar = new QProgressBar();
    progress_bar->hide();
    statusBar()->addPermanentWidget(progress_bar);

    loading_shaders_label = new QLabel();

    artic_traffic_label = new QLabel();
    artic_traffic_label->setToolTip(
        tr("Current Artic traffic speed. Higher values indicate bigger transfer loads."));

    emu_speed_label = new QLabel();
    emu_speed_label->setToolTip(tr("Current emulation speed. Values higher or lower than 100% "
                                   "indicate emulation is running faster or slower than a 3DS."));
    game_fps_label = new QLabel();
    game_fps_label->setToolTip(tr("How many frames per second the app is currently displaying. "
                                  "This will vary from app to app and scene to scene."));
    emu_frametime_label = new QLabel();
    emu_frametime_label->setToolTip(
        tr("Time taken to emulate a 3DS frame, not counting framelimiting or v-sync. For "
           "full-speed emulation this should be at most 16.67 ms."));

    for (auto& label : {loading_shaders_label, artic_traffic_label, emu_speed_label, game_fps_label,
                        emu_frametime_label}) {
        label->setVisible(false);
        label->setFrameStyle(QFrame::NoFrame);
        label->setContentsMargins(4, 0, 4, 0);
        statusBar()->addPermanentWidget(label);
    }

    // Setup Graphics API button
    graphics_api_button = new QPushButton();
    graphics_api_button->setObjectName(QStringLiteral("GraphicsAPIStatusBarButton"));
    graphics_api_button->setFocusPolicy(Qt::NoFocus);
    UpdateAPIIndicator();

    connect(graphics_api_button, &QPushButton::clicked, this, [this] { UpdateAPIIndicator(true); });

    statusBar()->insertPermanentWidget(0, graphics_api_button);

    volume_popup = new QWidget(this);
    volume_popup->setWindowFlags(Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint | Qt::Popup);
    volume_popup->setLayout(new QVBoxLayout());
    volume_popup->setMinimumWidth(200);

    volume_slider = new QSlider(Qt::Horizontal);
    volume_slider->setObjectName(QStringLiteral("volume_slider"));
    volume_slider->setMaximum(100);
    volume_slider->setPageStep(5);
    connect(volume_slider, &QSlider::valueChanged, this, [this](int percentage) {
        Settings::values.audio_muted = false;
        const auto value = static_cast<float>(percentage) / volume_slider->maximum();
        Settings::values.volume.SetValue(value);
        UpdateVolumeUI();
    });
    volume_popup->layout()->addWidget(volume_slider);

    volume_button = new QPushButton();
    volume_button->setObjectName(QStringLiteral("TogglableStatusBarButton"));
    volume_button->setFocusPolicy(Qt::NoFocus);
    volume_button->setCheckable(true);
    UpdateVolumeUI();
    connect(volume_button, &QPushButton::clicked, this, [&] {
        UpdateVolumeUI();
        volume_popup->setVisible(!volume_popup->isVisible());
        QRect rect = volume_button->geometry();
        QPoint bottomLeft = statusBar()->mapToGlobal(rect.topLeft());
        bottomLeft.setY(bottomLeft.y() - volume_popup->geometry().height());
        volume_popup->setGeometry(QRect(bottomLeft, QSize(rect.width(), rect.height())));
    });
    statusBar()->insertPermanentWidget(1, volume_button);

#ifdef ENABLE_FRAME_XR // AzaharVR: builds with ENABLE_FRAME_XR off
    // AzaharFrame flat: back to VR from flat, next to the renderer and volume buttons (hidden in
    // VR and without OpenXR). Made like the renderer button (its object name, so the theme's
    // style, and bold coloured text): one press switches, as the chord does (g_frame_xr_switch
    // ignores a second press while the window leaves the theater).
    g_frame_vr_button = new QPushButton(QStringLiteral("VR"));
    g_frame_vr_button->setObjectName(QStringLiteral("GraphicsAPIStatusBarButton"));
    g_frame_vr_button->setFocusPolicy(Qt::NoFocus);
    g_frame_vr_button->setStyleSheet(
        QStringLiteral("QPushButton { font-weight: bold; color: #1a9fff; }"));
    g_frame_vr_button->setVisible(false);
    connect(g_frame_vr_button, &QPushButton::clicked, this, [this] {
        if (!FrameXr::IsStarted()) { // AzaharVR: PC
            RestartInVr(this, emulation_running ? game_path : QString{});
            return;
        }
        LOG_INFO(Frontend, "xr: flat: the status bar's VR button");
        if (g_frame_xr_switch) {
            g_frame_xr_switch(true);
        }
    });
    statusBar()->insertPermanentWidget(2, g_frame_vr_button);
    // AzaharFrame polish: "FLAT" in VR, made as the VR button and next to it (one of the two
    // shows at a time, so either sits right of Volume). The same switch as the in-game menu's
    // Switch to Flat (FrameMenuRequest, MenuCommand::SwitchToFlat).
    g_frame_flat_button = new QPushButton(QStringLiteral("FLAT"));  // AzaharFrame integ3: capitals, as VULKAN and VOLUME
    g_frame_flat_button->setObjectName(QStringLiteral("GraphicsAPIStatusBarButton"));
    g_frame_flat_button->setFocusPolicy(Qt::NoFocus);
    g_frame_flat_button->setStyleSheet(g_frame_vr_button->styleSheet());
    g_frame_flat_button->setVisible(false);
    connect(g_frame_flat_button, &QPushButton::clicked, this, [] {
        LOG_INFO(Frontend, "xr: the status bar's FLAT button");
        if (g_frame_xr_switch) {
            g_frame_xr_switch(false);
        }
    });
    statusBar()->insertPermanentWidget(3, g_frame_flat_button);
    g_frame_sbs_button = new QPushButton(QStringLiteral("2D"));
    g_frame_sbs_button->setObjectName(QStringLiteral("GraphicsAPIStatusBarButton"));
    g_frame_sbs_button->setFocusPolicy(Qt::NoFocus);
    g_frame_sbs_button->setToolTip(
        tr("Stereoscopic 3D: 2D, Side by Side or Side by Side Full Width"));
    connect(g_frame_sbs_button, &QPushButton::clicked, this, [this] {
        const auto current = Settings::values.render_3d.GetValue();
        Settings::StereoRenderOption next = Settings::StereoRenderOption::Off;
        if (current == Settings::StereoRenderOption::Off) {
            next = Settings::StereoRenderOption::SideBySide;
        } else if (current == Settings::StereoRenderOption::SideBySide) {
            next = Settings::StereoRenderOption::SideBySideFull;
        }
        Settings::values.render_3d.SetValue(next);
        if (next != Settings::StereoRenderOption::Off &&
            Settings::values.factor_3d.GetValue() == 0) {
            Settings::values.factor_3d.SetValue(50);
        }
#ifdef ENABLE_ALT_CORES
        // DS, GBA and Game Boy games: their 3D is Layer Depth's; Off has none to show, so SBS
        // turns it on, as the in-game menu sets it: the game's own value where it has one.
        if (next != Settings::StereoRenderOption::Off && AltGameRunning() &&
            alt_core_host->GetCapabilities().layer_depth &&
            Settings::RunningGraphics().layer_depth.GetValue() == 0) {
            auto& layer_depth = Settings::RunningGraphics().layer_depth;
            layer_depth.SetValue(3);
            ApplyAltSettings();
            if (!layer_depth.UsingGlobal() && !g_frame_game_config_name.empty()) {
                std::optional<QtConfig> game_config;
                {
                    FrameXr::PerGame::KeepMenuKeys keep;
                    game_config.emplace(g_frame_game_config_name,
                                        QtConfig::ConfigType::PerGameConfig);
                }
                game_config->Save();
            }
        }
#endif
        system.ApplySettings();
        if (render_window) {
            render_window->UpdateCurrentFramebufferLayout(render_window->width(),
                                                          render_window->height());
        }
        config->Save();
        UpdateFrameSbsButton();
    });
    statusBar()->insertPermanentWidget(4, g_frame_sbs_button);
    UpdateFrameSbsButton();
#endif

    statusBar()->addPermanentWidget(multiplayer_state->GetStatusText());
    statusBar()->addPermanentWidget(multiplayer_state->GetStatusIcon());

    QFrame* sep = new QFrame(this);
    sep->setFrameShape(QFrame::VLine);
    sep->setFrameShadow(QFrame::Sunken);
    sep->setFixedHeight(16);
    statusBar()->addPermanentWidget(sep);

    notification_led = new LedWidget();
    notification_led->setToolTip(tr("Emulated notification LED"));
    statusBar()->addPermanentWidget(notification_led);
    connect(this, &GMainWindow::InfoLEDColorChanged, this, [this] {
        auto led_color = system.GetInfoLEDColor();
        notification_led->setColor(QColor(led_color.r(), led_color.g(), led_color.b()));
    });

    statusBar()->setVisible(true);

    // Removes an ugly inner border from the status bar widgets under Linux
    setStyleSheet(QStringLiteral("QStatusBar::item{border: none;}"));

    QActionGroup* actionGroup_ScreenLayouts = new QActionGroup(this);
    actionGroup_ScreenLayouts->addAction(ui->action_Screen_Layout_Default);
    actionGroup_ScreenLayouts->addAction(ui->action_Screen_Layout_Single_Screen);
    actionGroup_ScreenLayouts->addAction(ui->action_Screen_Layout_Large_Screen);
    actionGroup_ScreenLayouts->addAction(ui->action_Screen_Layout_Side_by_Side);
    actionGroup_ScreenLayouts->addAction(ui->action_Screen_Layout_Separate_Windows);
    actionGroup_ScreenLayouts->addAction(ui->action_Screen_Layout_Hybrid_Screen);
    actionGroup_ScreenLayouts->addAction(ui->action_Screen_Layout_Custom_Layout);

    QActionGroup* actionGroup_SmallPositions = new QActionGroup(this);
    actionGroup_SmallPositions->addAction(ui->action_Small_Screen_TopRight);
    actionGroup_SmallPositions->addAction(ui->action_Small_Screen_MiddleRight);
    actionGroup_SmallPositions->addAction(ui->action_Small_Screen_BottomRight);
    actionGroup_SmallPositions->addAction(ui->action_Small_Screen_TopLeft);
    actionGroup_SmallPositions->addAction(ui->action_Small_Screen_MiddleLeft);
    actionGroup_SmallPositions->addAction(ui->action_Small_Screen_BottomLeft);
    actionGroup_SmallPositions->addAction(ui->action_Small_Screen_Above);
    actionGroup_SmallPositions->addAction(ui->action_Small_Screen_Below);
}

void GMainWindow::InitializeDebugWidgets() {
    if (Pica::g_debug_context) {
        connect(ui->action_Create_Pica_Surface_Viewer, &QAction::triggered, this,
                &GMainWindow::OnCreateGraphicsSurfaceViewer);
    } else {
        ui->action_Create_Pica_Surface_Viewer->setEnabled(false);
    }

    QMenu* debug_menu = ui->menu_View_Debugging;

#if MICROPROFILE_ENABLED
    microProfileDialog = new MicroProfileDialog(this);
    microProfileDialog->hide();
    debug_menu->addAction(microProfileDialog->toggleViewAction());
#endif

    registersWidget = new RegistersWidget(system, this);
    addDockWidget(Qt::RightDockWidgetArea, registersWidget);
    registersWidget->hide();
    if (registersWidget->windowTitle().isEmpty()) {
        // AzaharFrame qtfit: its .ui has no title, so its View > Debugging entry had no name
        registersWidget->setWindowTitle(tr("ARM Registers"));
    }
    debug_menu->addAction(registersWidget->toggleViewAction());
    connect(this, &GMainWindow::EmulationStarting, registersWidget,
            &RegistersWidget::OnEmulationStarting);
    connect(this, &GMainWindow::EmulationStopping, registersWidget,
            &RegistersWidget::OnEmulationStopping);

    if (Pica::g_debug_context) {
        graphicsWidget = new GPUCommandStreamWidget(system, this);
        addDockWidget(Qt::RightDockWidgetArea, graphicsWidget);
        graphicsWidget->hide();
        debug_menu->addAction(graphicsWidget->toggleViewAction());

        graphicsCommandsWidget = new GPUCommandListWidget(system, this);
        addDockWidget(Qt::RightDockWidgetArea, graphicsCommandsWidget);
        graphicsCommandsWidget->hide();
        debug_menu->addAction(graphicsCommandsWidget->toggleViewAction());

        graphicsBreakpointsWidget = new GraphicsBreakPointsWidget(Pica::g_debug_context, this);
        addDockWidget(Qt::RightDockWidgetArea, graphicsBreakpointsWidget);
        graphicsBreakpointsWidget->hide();
        debug_menu->addAction(graphicsBreakpointsWidget->toggleViewAction());

        graphicsVertexShaderWidget =
            new GraphicsVertexShaderWidget(system, Pica::g_debug_context, this);
        addDockWidget(Qt::RightDockWidgetArea, graphicsVertexShaderWidget);
        graphicsVertexShaderWidget->hide();
        debug_menu->addAction(graphicsVertexShaderWidget->toggleViewAction());

        graphicsTracingWidget = new GraphicsTracingWidget(system, Pica::g_debug_context, this);
        addDockWidget(Qt::RightDockWidgetArea, graphicsTracingWidget);
        graphicsTracingWidget->hide();
        debug_menu->addAction(graphicsTracingWidget->toggleViewAction());
        connect(this, &GMainWindow::EmulationStarting, graphicsTracingWidget,
                &GraphicsTracingWidget::OnEmulationStarting);
        connect(this, &GMainWindow::EmulationStopping, graphicsTracingWidget,
                &GraphicsTracingWidget::OnEmulationStopping);
    }

    waitTreeWidget = new WaitTreeWidget(system, this);
    addDockWidget(Qt::LeftDockWidgetArea, waitTreeWidget);
    waitTreeWidget->hide();
    debug_menu->addAction(waitTreeWidget->toggleViewAction());
    connect(this, &GMainWindow::EmulationStarting, waitTreeWidget,
            &WaitTreeWidget::OnEmulationStarting);
    connect(this, &GMainWindow::EmulationStopping, waitTreeWidget,
            &WaitTreeWidget::OnEmulationStopping);

    lleServiceModulesWidget = new LLEServiceModulesWidget(this);
    addDockWidget(Qt::RightDockWidgetArea, lleServiceModulesWidget);
    lleServiceModulesWidget->hide();
    debug_menu->addAction(lleServiceModulesWidget->toggleViewAction());
    connect(this, &GMainWindow::EmulationStarting,
            [this] { lleServiceModulesWidget->setDisabled(true); });
    connect(this, &GMainWindow::EmulationStopping, waitTreeWidget,
            [this] { lleServiceModulesWidget->setDisabled(false); });

    ipcRecorderWidget = new IPCRecorderWidget(system, this);
    addDockWidget(Qt::RightDockWidgetArea, ipcRecorderWidget);
    ipcRecorderWidget->hide();
    debug_menu->addAction(ipcRecorderWidget->toggleViewAction());
    connect(this, &GMainWindow::EmulationStarting, ipcRecorderWidget,
            &IPCRecorderWidget::OnEmulationStarting);
}

void GMainWindow::InitializeRecentFileMenuActions() {
    for (int i = 0; i < max_recent_files_item; ++i) {
        actions_recent_files[i] = new QAction(this);
        actions_recent_files[i]->setVisible(false);
        connect(actions_recent_files[i], &QAction::triggered, this, &GMainWindow::OnMenuRecentFile);

        ui->menu_recent_files->addAction(actions_recent_files[i]);
    }
    ui->menu_recent_files->addSeparator();
    QAction* action_clear_recent_files = new QAction(this);
    action_clear_recent_files->setText(tr("Clear Recent Files"));
    connect(action_clear_recent_files, &QAction::triggered, this, [this] {
        UISettings::values.recent_files.clear();
        UpdateRecentFiles();
    });
    ui->menu_recent_files->addAction(action_clear_recent_files);

    UpdateRecentFiles();
}

void GMainWindow::InitializeSaveStateMenuActions() {
    for (u32 i = 0; i < Core::SaveStateSlotCount; ++i) {
        actions_load_state[i] = new QAction(this);
        actions_load_state[i]->setData(i);
        connect(actions_load_state[i], &QAction::triggered, this, &GMainWindow::OnLoadState);
        if (i > 0)
            ui->menu_Load_State->addAction(actions_load_state[i]);
        actions_save_state[i] = new QAction(this);
        actions_save_state[i]->setData(i);
        connect(actions_save_state[i], &QAction::triggered, this, &GMainWindow::OnSaveState);
        if (i > 0)
            ui->menu_Save_State->addAction(actions_save_state[i]);
    }

    connect(ui->action_Load_from_Newest_Slot, &QAction::triggered, this, [this] {
        UpdateSaveStates();
        if (newest_slot != 0) {
            actions_load_state[newest_slot]->trigger();
        }
    });
    connect(ui->action_Save_to_Oldest_Slot, &QAction::triggered, this, [this] {
        UpdateSaveStates();
        actions_save_state[oldest_slot]->trigger();
    });

    // Quick save / load uses slot
    connect(ui->action_Quick_Save, &QAction::triggered, this, [this] {
        UpdateSaveStates();
        actions_save_state[0]->trigger();
    });
    connect(ui->action_Quick_Load, &QAction::triggered, this, [this] {
        UpdateSaveStates();
        actions_load_state[0]->trigger();
    });

    connect(ui->menu_Load_State->menuAction(), &QAction::hovered, this,
            &GMainWindow::UpdateSaveStates);
    connect(ui->menu_Save_State->menuAction(), &QAction::hovered, this,
            &GMainWindow::UpdateSaveStates);

    UpdateSaveStates();
}

void GMainWindow::InitializeHotkeys() {
    hotkey_registry.LoadHotkeys();
    hotkey_registry.buttonMonitor.start(16);
    LOG_DEBUG(Frontend, "Initializing hotkeys");
    const QString main_window = QStringLiteral("Main Window");
    const QString fullscreen = QStringLiteral("Fullscreen");

    // QAction Hotkeys
    const auto link_action_shortcut = [&](QAction* action, const QString& action_name,
                                          const bool primary_only = false,
                                          const bool auto_repeat = false) {
        static const QString main_window = QStringLiteral("Main Window");
        auto context = hotkey_registry.GetShortcutContext(main_window, action_name);
        auto shortcut = hotkey_registry.GetKeySequence(main_window, action_name);
        action->setShortcut(shortcut);
        action->setShortcutContext(context);
        action->setAutoRepeat(auto_repeat);
        this->addAction(action);
        // handle the shortcuts that are different per-screen
        if (context == Qt::WidgetShortcut) {
            render_window->addAction(action);
            if (!primary_only) {
                secondary_window->addAction(action);
            }
        }
        hotkey_registry.SetAction(main_window, action_name, action);
    };

    link_action_shortcut(ui->action_Load_File, QStringLiteral("Load File"));
    link_action_shortcut(ui->action_Load_Amiibo, QStringLiteral("Load Amiibo"));
    link_action_shortcut(ui->action_Remove_Amiibo, QStringLiteral("Remove Amiibo"));
    link_action_shortcut(ui->action_Exit, QStringLiteral("Exit Azahar"));
    link_action_shortcut(ui->action_Restart, QStringLiteral("Restart Emulation"));
    link_action_shortcut(ui->action_Pause, QStringLiteral("Continue/Pause Emulation"));
    link_action_shortcut(ui->action_Stop, QStringLiteral("Stop Emulation"));
    link_action_shortcut(ui->action_Configure, QStringLiteral("Configure"));
    link_action_shortcut(ui->action_Configure_Current_Game,
                         QStringLiteral("Configure Current Application"));
    link_action_shortcut(ui->action_Show_Filter_Bar, QStringLiteral("Toggle Filter Bar"));
    link_action_shortcut(ui->action_Show_Status_Bar, QStringLiteral("Toggle Status Bar"));
    link_action_shortcut(ui->action_Fullscreen, fullscreen);
    link_action_shortcut(ui->action_Capture_Screenshot, QStringLiteral("Capture Screenshot"));
    link_action_shortcut(ui->action_Debug_Pause, QStringLiteral("Debug Pause"));
    link_action_shortcut(ui->action_Debug_Resume, QStringLiteral("Debug Resume"));
    link_action_shortcut(ui->action_Debug_Step, QStringLiteral("Debug Step"), false, true);
    link_action_shortcut(ui->action_Debug_Unschedule_All, QStringLiteral("Debug Unschedule All"));
    link_action_shortcut(ui->action_Debug_Schedule_All, QStringLiteral("Debug Schedule All"));
    link_action_shortcut(ui->action_Screen_Layout_Swap_Screens, QStringLiteral("Swap Screens"));
    link_action_shortcut(ui->action_Screen_Layout_Upright_Screens,
                         QStringLiteral("Rotate Screens Upright"));
    link_action_shortcut(ui->action_Advance_Frame, QStringLiteral("Advance Frame"));
    link_action_shortcut(ui->action_Load_from_Newest_Slot,
                         QStringLiteral("Load from Newest Non-Quicksave Slot"));
    link_action_shortcut(ui->action_Save_to_Oldest_Slot,
                         QStringLiteral("Save to Oldest Non-Quicksave Slot"));
    link_action_shortcut(ui->action_Quick_Save, QStringLiteral("Quick Save"));
    link_action_shortcut(ui->action_Quick_Load, QStringLiteral("Quick Load"));
    link_action_shortcut(ui->action_View_Lobby, QStringLiteral("Multiplayer Browse Public Rooms"));
    link_action_shortcut(ui->action_Start_Room, QStringLiteral("Multiplayer Create Room"));
    link_action_shortcut(ui->action_Connect_To_Room,
                         QStringLiteral("Multiplayer Direct Connect to Room"));
    link_action_shortcut(ui->action_Show_Room, QStringLiteral("Multiplayer Show Current Room"));
    link_action_shortcut(ui->action_Leave_Room, QStringLiteral("Multiplayer Leave Room"));

    // QShortcut Hotkeys
    const auto connect_shortcut = [&](const QString& action_name, const auto& function) {
        const auto* hotkey = hotkey_registry.GetHotkey(main_window, action_name, this);
        connect(hotkey, &QShortcut::activated, this, function);
    };

    connect_shortcut(QStringLiteral("Toggle Screen Layout"), &GMainWindow::ToggleScreenLayout);
    connect_shortcut(QStringLiteral("Exit Fullscreen"), [&] {
        if (emulation_running) {
            if (secondary_window->isActiveWindow()) {
                secondary_window->showNormal();
            } else {
                ui->action_Fullscreen->setChecked(false);
                ToggleFullscreen();
            }
        }
    });

    connect_shortcut(QStringLiteral("Toggle Per-Application Speed"), [&] {
        if (!hotkey_registry
                 .GetKeySequence(QStringLiteral("Main Window"), QStringLiteral("Toggle Turbo Mode"))
                 .isEmpty()) {
            return;
        }
        Settings::values.frame_limit.SetGlobal(!Settings::values.frame_limit.UsingGlobal());
        UpdateStatusBar();
    });
    connect_shortcut(QStringLiteral("Toggle Texture Dumping"),
                     [&] { Settings::values.dump_textures = !Settings::values.dump_textures; });
    connect_shortcut(QStringLiteral("Toggle Custom Textures"),
                     [&] { Settings::values.custom_textures = !Settings::values.custom_textures; });

    connect_shortcut(QStringLiteral("Toggle Turbo Mode"),
                     [&] { GMainWindow::SetTurboEnabled(!GMainWindow::IsTurboEnabled()); });

    connect_shortcut(QStringLiteral("Enable Turbo"), [&] { GMainWindow::SetTurboEnabled(true); });

    connect_shortcut(QStringLiteral("Disable Turbo"), [&] { GMainWindow::SetTurboEnabled(false); });

    connect_shortcut(QStringLiteral("Increase Speed Limit"), [&] { AdjustSpeedLimit(true); });
    connect_shortcut(QStringLiteral("Decrease Speed Limit"), [&] { AdjustSpeedLimit(false); });

    connect_shortcut(QStringLiteral("Audio Mute/Unmute"), &GMainWindow::OnMute);
    connect_shortcut(QStringLiteral("Audio Volume Down"), &GMainWindow::OnDecreaseVolume);
    connect_shortcut(QStringLiteral("Audio Volume Up"), &GMainWindow::OnIncreaseVolume);

    // We use "static" here in order to avoid capturing by lambda due to a MSVC bug, which makes the
    // variable hold a garbage value after this function exits
    static constexpr u16 FACTOR_3D_STEP = 5;
    connect_shortcut(QStringLiteral("Decrease 3D Factor"), [this] {
#ifdef ENABLE_FRAME_XR
        if (FrameStepImmersiveDepth(-static_cast<int>(FACTOR_3D_STEP))) {
            return; // AzaharFrame natural: the Full modes' own 3D Depth
        }
#endif
        const auto factor_3d = Settings::values.factor_3d.GetValue();
        if (factor_3d > 0) {
            if (factor_3d % FACTOR_3D_STEP != 0) {
                Settings::values.factor_3d = factor_3d - (factor_3d % FACTOR_3D_STEP);
            } else {
                Settings::values.factor_3d = factor_3d - FACTOR_3D_STEP;
            }
            UpdateStatusBar();
        }
    });
    connect_shortcut(QStringLiteral("Increase 3D Factor"), [this] {
#ifdef ENABLE_FRAME_XR
        if (FrameStepImmersiveDepth(FACTOR_3D_STEP)) {
            return; // AzaharFrame natural: the Full modes' own 3D Depth
        }
#endif
        const auto factor_3d = Settings::values.factor_3d.GetValue();
        if (factor_3d < 255) {
            if (factor_3d % FACTOR_3D_STEP != 0) {
                Settings::values.factor_3d =
                    factor_3d + FACTOR_3D_STEP - (factor_3d % FACTOR_3D_STEP);
            } else {
                Settings::values.factor_3d = factor_3d + FACTOR_3D_STEP;
            }
            UpdateStatusBar();
        }
    });

    // handle the Turbo Hold hotkey (use the same pattern for others!)
    const QString turbo_hold = QStringLiteral("Turbo Mode (Hold)");
    const QKeySequence turbo_seq = hotkey_registry.GetKeySequence(main_window, turbo_hold);
    auto turbo_callback = [this](bool held) {
        if (held && !emulation_running) {
            return;
        }
        SetTurboEnabled(held);
    };
    hotkey_registry.SetHoldCallback(main_window, turbo_hold, turbo_callback);
}

void GMainWindow::SetDefaultUIGeometry() {
    // geometry: 55% of the window contents are in the upper screen half, 45% in the lower half
    const QRect screenRect = screen()->geometry();

    const int w = screenRect.width() * 2 / 3;
    const int h = screenRect.height() / 2;
    const int x = (screenRect.x() + screenRect.width()) / 2 - w / 2;
    const int y = (screenRect.y() + screenRect.height()) / 2 - h * 55 / 100;

    setGeometry(x, y, w, h);
}

void GMainWindow::RestoreUIState() {
    restoreGeometry(UISettings::values.geometry);
    restoreState(UISettings::values.state);
    render_window->restoreGeometry(UISettings::values.renderwindow_geometry);
    secondary_window->restoreGeometry(UISettings::values.secondarywindow_geometry);
#if MICROPROFILE_ENABLED
    microProfileDialog->restoreGeometry(UISettings::values.microprofile_geometry);
    microProfileDialog->setVisible(UISettings::values.microprofile_visible.GetValue());
#endif

    game_list->LoadInterfaceLayout();

    ui->action_Single_Window_Mode->setChecked(UISettings::values.single_window_mode.GetValue());
    ToggleWindowMode();

    ui->action_Fullscreen->setChecked(UISettings::values.fullscreen.GetValue());
    SyncMenuUISettings();

    ui->action_Display_Dock_Widget_Headers->setChecked(
        UISettings::values.display_titlebar.GetValue());
    OnDisplayTitleBars(ui->action_Display_Dock_Widget_Headers->isChecked());

    ui->action_Show_Filter_Bar->setChecked(UISettings::values.show_filter_bar.GetValue());
    game_list->SetFilterVisible(ui->action_Show_Filter_Bar->isChecked());

    ui->action_Show_Status_Bar->setChecked(UISettings::values.show_status_bar.GetValue());
    statusBar()->setVisible(ui->action_Show_Status_Bar->isChecked());
}

void GMainWindow::OnAppFocusStateChanged(Qt::ApplicationState state) {
    if (state != Qt::ApplicationHidden && state != Qt::ApplicationInactive &&
        state != Qt::ApplicationActive) {
        LOG_DEBUG(Frontend, "ApplicationState unusual flag: {} ", state);
    }
    if (!emulation_running) {
        return;
    }
    if (UISettings::values.pause_when_in_background) {
        const bool running = [this] {
#ifdef ENABLE_ALT_CORES
            if (AltGameRunning()) {
                return !alt_core_host->IsPaused();
            }
#endif
            return emu_thread->IsRunning();
        }();
        if (running && (state & (Qt::ApplicationHidden | Qt::ApplicationInactive))) {
            auto_paused = true;
            OnPauseGame();
        } else if (!running && auto_paused && state == Qt::ApplicationActive) {
            auto_paused = false;
            OnResumeGame(false);
        }
    }
    if (UISettings::values.mute_when_in_background) {
        if (!Settings::values.audio_muted &&
            (state & (Qt::ApplicationHidden | Qt::ApplicationInactive))) {
            Settings::values.audio_muted = true;
            auto_muted = true;
        } else if (auto_muted && state == Qt::ApplicationActive) {
            Settings::values.audio_muted = false;
            auto_muted = false;
        }
        UpdateVolumeUI();
    }
}

// helper method to check if a keyevent matches a key sequence.
bool matchesKeyEvent(const QKeyEvent* event, const QKeySequence& seq) {
    if (seq.isEmpty())
        return false;

    int seqKey = seq[0];
    int eventKey = (event->key() | event->modifiers());
    return eventKey == seqKey;
}

// Returns true if releasing the key in `event` should count as releasing `seq`,
// i.e. the event is the sequence's main key or one of the sequence's modifiers.
static bool releaseBreaksSequence(const QKeyEvent* event, const QKeySequence& seq) {
    if (seq.isEmpty())
        return false;

    const int main_key = seq[0].key();
    const Qt::KeyboardModifiers mods = seq[0].keyboardModifiers();

    switch (event->key()) {
    case Qt::Key_Control:
        return mods.testFlag(Qt::ControlModifier);
    case Qt::Key_Shift:
        return mods.testFlag(Qt::ShiftModifier);
    case Qt::Key_Alt:
        return mods.testFlag(Qt::AltModifier);
    case Qt::Key_Meta:
        return mods.testFlag(Qt::MetaModifier);
    default:
        return event->key() == main_key;
    }
}

bool GApplicationEventFilter::eventFilter(QObject* object, QEvent* event) {
    if (event->type() == QEvent::FileOpen) {
        emit FileOpen(static_cast<QFileOpenEvent*>(event));
        return true;
    }

    if (hotkey_registry != nullptr &&
        (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {

        QKeyEvent* key = static_cast<QKeyEvent*>(event);
        for (auto const hk : hotkey_registry->hold_hotkeys) {
            auto& seq = hk->keyseq;
            if (seq.isEmpty() || !hk->hold_callback)
                continue;
            if (matchesKeyEvent(key, seq)) {
                if (hotkeys_currently_held.insert(hk).second) {
                    hk->hold_callback(true);
                }
                return true;
            }
        }
    } else if (event->type() == QEvent::KeyRelease) {
        QKeyEvent* key = static_cast<QKeyEvent*>(event);
        if (key->isAutoRepeat()) {
            return false;
        }
        const auto pressed = hotkeys_currently_held;
        bool handled = false;
        for (auto hk : pressed) {
            auto& seq = hk->keyseq;
            if (releaseBreaksSequence(key, seq)) {
                hotkeys_currently_held.erase(hk);
                if (hk->hold_callback)
                    hk->hold_callback(false);
                handled = true;
            }
        }
        return handled;
    }
    return false;
}

void GMainWindow::ConnectAppEvents() {
    filter->hotkey_registry = &hotkey_registry;
    QGuiApplication::instance()->installEventFilter(filter);

    connect(filter, &GApplicationEventFilter::FileOpen, this, &GMainWindow::OnFileOpen);
}

void GMainWindow::ConnectWidgetEvents() {
    connect(game_list, &GameList::GameChosen, this, &GMainWindow::OnGameListLoadFile);
    connect(game_list, &GameList::OpenDirectory, this, &GMainWindow::OnGameListOpenDirectory);
    connect(game_list, &GameList::OpenFolderRequested, this, &GMainWindow::OnGameListOpenFolder);
    connect(game_list, &GameList::RemovePlayTimeRequested, this,
            &GMainWindow::OnGameListRemovePlayTimeData);
    connect(game_list, &GameList::CreateShortcut, this, &GMainWindow::OnGameListCreateShortcut);
    connect(game_list, &GameList::DumpRomFSRequested, this, &GMainWindow::OnGameListDumpRomFS);
    connect(game_list, &GameList::AddDirectory, this, &GMainWindow::OnGameListAddDirectory);
    connect(game_list_placeholder, &GameListPlaceholder::AddDirectory, this,
            &GMainWindow::OnGameListAddDirectory);
    connect(game_list, &GameList::ShowList, this, &GMainWindow::OnGameListShowList);
    connect(game_list, &GameList::PopulatingCompleted, this,
            [this] { multiplayer_state->UpdateGameList(game_list->GetModel()); });
#ifdef ENABLE_FRAME_XR // AzaharFrame: the VR picker follows folder removals and scan changes
    connect(game_list, &GameList::GameDirsChanged, this, [] {
        if (FrameXr::IsStarted()) {
            FrameXrPushGameDirs();
        }
    });
    // AzaharVR dqxi: where the player's games are, for the mods built from them; the Mods tab's lists
    // follow the Homebrew menu's installs
    FrameGameSource::Register();
    FrameDqxi::SetModsRefresher([] {
        if (g_frame_mods) {
            g_frame_mods->RefreshMods();
        }
    });
    // AzaharFrame emerald: the Homebrew menu, before Help; updates checked as the list loads.
    g_frame_homebrew = new FrameHomebrew(this, ui->menubar, ui->menu_Help, [this] {
        game_list->PopulateAsync(UISettings::values.game_dirs);
        if (FrameXr::IsStarted()) {
            FrameXrPushGameDirs();
        }
    });
    // AzaharFrame ctgp7: the Mods tab's CTGP-7 segment
    {
        FrameCtgp7::Hooks h;
        h.boot = [this](const QString& path) { BootGame(path); };
        h.stop = [this] { ShutdownGame(); };
        h.close_menu = [] {
            if (g_frame_xr_set_menu) {
                g_frame_xr_set_menu(false);
            }
        };
        h.running = [this] { return emulation_running && emu_thread && emu_thread->IsRunning(); };
        h.press_a = [this](bool down) {
            if (!system.IsPoweredOn()) {
                return;
            }
            if (const auto hid = Service::HID::GetModule(system)) {
                Service::HID::Module::InputOverride input;
                input.buttons = down ? 1u : 0u; // the pad state's bit 0: A
                hid->SetInputOverride(input);
            }
        };
        h.notify = [this](const std::string& text) {
            if (FrameXr::VrShowing()) {
                FrameXr::ShowToastText(text, FrameXr::ToastTime::Long);
            } else if (!message_label_used_for_movie) {
                const QString q = QString::fromStdString(text);
                message_label->setText(q);
                QTimer::singleShot(6000, this, [this, q] {
                    if (!message_label_used_for_movie && message_label->text() == q) {
                        message_label->clear();
                    }
                });
            }
        };
        h.refresh_list = [this] {
            game_list->PopulateAsync(UISettings::values.game_dirs);
            if (FrameXr::IsStarted()) {
                FrameXrPushGameDirs();
            }
        };
        h.window = [this]() -> QWidget* {
            if (g_frame_mirror) {
                g_frame_mirror->SetMenuWindow(true);
            }
            return this;
        };
        h.quit = [this] { QTimer::singleShot(0, this, &QWidget::close); };
        h.refresh_mods = [] { // AzaharFrame ctgp7b
            if (g_frame_mods) {
                g_frame_mods->RefreshMods();
            }
        };
        g_frame_ctgp7 = new FrameCtgp7(std::move(h), this);
    }
    connect(game_list, &GameList::PopulatingCompleted, this, [this] {
        FrameGameSource::SetList(game_list->GetModel()); // AzaharVR dqxi
        if (g_frame_homebrew) {
            g_frame_homebrew->CheckForUpdates();
        }
    });
#ifdef ENABLE_ALT_CORES // AzaharVR: the Games tab
    FrameMakeGamesTab();
#endif
    {
        // AzaharFrame texparts: Customize Texture Pack for the running game, under Configure
        // Current Game (the game list menu has it for any game); applies at the next start.
        auto* customize = new QAction(tr("Customize Texture Pack..."), this);
        ui->menu_Emulation->addAction(customize);
        connect(ui->menu_Emulation, &QMenu::aboutToShow, this, [this, customize] {
            customize->setEnabled(emulation_running && game_title_id != 0 &&
                                  FrameTexturePack::HasAnyPack(game_title_id)); // texlayers
        });
        connect(customize, &QAction::triggered, this, [this] {
            if (emulation_running && game_title_id != 0) {
                FrameTexturePartsDialog::Open(this, game_title_id, true);
            }
        });
    }
#endif
#ifdef ENABLE_DEVELOPER_OPTIONS
    connect(game_list, &GameList::StartingLaunchStressTest, this,
            &GMainWindow::StartLaunchStressTest);
#endif

    connect(game_list, &GameList::OpenPerGameGeneralRequested, this,
            &GMainWindow::OnGameListOpenPerGameProperties);

    connect(this, &GMainWindow::EmulationStarting, render_window,
            &GRenderWindow::OnEmulationStarting);
    connect(this, &GMainWindow::EmulationStopping, render_window,
            &GRenderWindow::OnEmulationStopping);
    connect(this, &GMainWindow::EmulationStarting, secondary_window,
            &GRenderWindow::OnEmulationStarting);
    connect(this, &GMainWindow::EmulationStopping, secondary_window,
            &GRenderWindow::OnEmulationStopping);

    connect(&status_bar_update_timer, &QTimer::timeout, this, &GMainWindow::UpdateStatusBar);

    connect(this, &GMainWindow::UpdateProgress, this, &GMainWindow::OnUpdateProgress);
    connect(this, &GMainWindow::CIAInstallReport, this, &GMainWindow::OnCIAInstallReport);
    connect(this, &GMainWindow::CIAInstallFinished, this, &GMainWindow::OnCIAInstallFinished);
    connect(this, &GMainWindow::CompressFinished, this, &GMainWindow::OnCompressFinished);
    connect(this, &GMainWindow::BundleFinished, this, &GMainWindow::OnBundleFinished);
    connect(this, &GMainWindow::UpdateThemedIcons, multiplayer_state,
            &MultiplayerState::UpdateThemedIcons);
}

void GMainWindow::ConnectMenuEvents() {
    const auto connect_menu = [&](QAction* action, const auto& event_fn,
                                  QAction::MenuRole role = QAction::NoRole) {
        action->setMenuRole(role);
        connect(action, &QAction::triggered, this, event_fn);
        // Add actions to this window so that hiding menus in fullscreen won't disable them
        addAction(action);
        // Add actions to the render window so that they work outside of single window mode
        render_window->addAction(action);
    };

    // File
    connect_menu(ui->action_Load_File, &GMainWindow::OnMenuLoadFile);
    connect_menu(ui->action_Install_CIA, &GMainWindow::OnMenuInstallCIA);
    connect_menu(ui->action_Connect_Artic, &GMainWindow::OnMenuConnectArticBase);
    connect_menu(ui->action_Setup_System_Files, &GMainWindow::OnMenuSetUpSystemFiles);
    for (u32 region = 0; region < Core::NUM_SYSTEM_TITLE_REGIONS; region++) {
        connect_menu(ui->menu_Boot_Home_Menu->actions().at(region),
                     [this, region] { OnMenuBootHomeMenu(region); });
    }
    connect_menu(ui->action_Exit, &QMainWindow::close, QAction::QuitRole);
    connect_menu(ui->action_Load_Amiibo, &GMainWindow::OnLoadAmiibo);
    connect_menu(ui->action_Remove_Amiibo, &GMainWindow::OnRemoveAmiibo);
    connect_menu(ui->action_Open_Citra_Folder, &GMainWindow::OnOpenCitraFolder);
    connect_menu(ui->action_Open_NAND_Folder, &GMainWindow::OnOpenNANDFolder);
    connect_menu(ui->action_Open_SDMC_Folder, &GMainWindow::OnOpenSDMCFolder);

    // Emulation
    connect_menu(ui->action_Pause, &GMainWindow::OnPauseContinueGame);
    connect_menu(ui->action_Stop, &GMainWindow::OnStopGame);
    connect_menu(ui->action_Restart, [this] { BootGame(QString(game_path)); });
    connect_menu(ui->action_Report_Compatibility, []() {
        QDesktopServices::openUrl(QUrl(QStringLiteral(
            "https://github.com/azahar-emu/compatibility-list/blob/master/CONTRIBUTING.md")));
    });
    connect_menu(ui->action_Configure, &GMainWindow::OnConfigure, QAction::PreferencesRole);
    connect_menu(ui->action_Configure_Current_Game, &GMainWindow::OnConfigurePerGame);

    // View
    connect_menu(ui->action_Single_Window_Mode, &GMainWindow::ToggleWindowMode);
    connect_menu(ui->action_Display_Dock_Widget_Headers, &GMainWindow::OnDisplayTitleBars);
    connect_menu(ui->action_Show_Filter_Bar, &GMainWindow::OnToggleFilterBar);
    connect(ui->action_Show_Status_Bar, &QAction::triggered, statusBar(), &QStatusBar::setVisible);

    // Multiplayer
    connect(ui->action_View_Lobby, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnViewLobby);
    connect(ui->action_Start_Room, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnCreateRoom);
    connect(ui->action_Leave_Room, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnCloseRoom);
    connect(ui->action_Connect_To_Room, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnDirectConnectToRoom);
    connect(ui->action_Show_Room, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnOpenNetworkRoom);

    connect_menu(ui->action_Fullscreen, &GMainWindow::ToggleFullscreen);
    connect_menu(ui->action_Screen_Layout_Default, &GMainWindow::ChangeScreenLayout);
    connect_menu(ui->action_Screen_Layout_Single_Screen, &GMainWindow::ChangeScreenLayout);
    connect_menu(ui->action_Screen_Layout_Large_Screen, &GMainWindow::ChangeScreenLayout);
    connect_menu(ui->action_Screen_Layout_Hybrid_Screen, &GMainWindow::ChangeScreenLayout);
    connect_menu(ui->action_Screen_Layout_Side_by_Side, &GMainWindow::ChangeScreenLayout);
    connect_menu(ui->action_Screen_Layout_Separate_Windows, &GMainWindow::ChangeScreenLayout);
    connect_menu(ui->action_Screen_Layout_Custom_Layout, &GMainWindow::ChangeScreenLayout);
    connect_menu(ui->action_Screen_Layout_Swap_Screens, &GMainWindow::OnSwapScreens);
    connect_menu(ui->action_Screen_Layout_Upright_Screens, &GMainWindow::OnRotateScreens);
    connect_menu(ui->action_Small_Screen_TopRight, &GMainWindow::ChangeSmallScreenPosition);
    connect_menu(ui->action_Small_Screen_MiddleRight, &GMainWindow::ChangeSmallScreenPosition);
    connect_menu(ui->action_Small_Screen_BottomRight, &GMainWindow::ChangeSmallScreenPosition);
    connect_menu(ui->action_Small_Screen_TopLeft, &GMainWindow::ChangeSmallScreenPosition);
    connect_menu(ui->action_Small_Screen_MiddleLeft, &GMainWindow::ChangeSmallScreenPosition);
    connect_menu(ui->action_Small_Screen_BottomLeft, &GMainWindow::ChangeSmallScreenPosition);
    connect_menu(ui->action_Small_Screen_Above, &GMainWindow::ChangeSmallScreenPosition);
    connect_menu(ui->action_Small_Screen_Below, &GMainWindow::ChangeSmallScreenPosition);

    // Movie
    connect_menu(ui->action_Record_Movie, &GMainWindow::OnRecordMovie);
    connect_menu(ui->action_Play_Movie, &GMainWindow::OnPlayMovie);
    connect_menu(ui->action_Close_Movie, &GMainWindow::OnCloseMovie);
    connect_menu(ui->action_Save_Movie, &GMainWindow::OnSaveMovie);
    connect_menu(ui->action_Movie_Read_Only_Mode,
                 [this](bool checked) { movie.SetReadOnly(checked); });
    connect_menu(ui->action_Advance_Frame, [this] {
        if (emulation_running && system.frame_limiter.IsFrameAdvancing()) {
            system.frame_limiter.AdvanceFrame();
        }
    });
    connect_menu(ui->action_Capture_Screenshot, &GMainWindow::OnCaptureScreenshot);
#ifdef ENABLE_FFMPEG
    connect_menu(ui->action_Dump_Video, &GMainWindow::OnDumpVideo);
#endif

    // Tools debug
    connect_menu(ui->action_Debug_Pause, [this] {
        if (emu_thread) {
            emu_thread->SetRunning(false);
        }
    });
    connect_menu(ui->action_Debug_Resume, [this] {
        if (emu_thread) {
            emu_thread->SetRunning(true);
        }
    });
    connect_menu(ui->action_Debug_Step, [this] {
        if (emu_thread) {
            emu_thread->ExecStep();
        }
    });
    connect_menu(ui->action_Debug_Unschedule_All,
                 [this] { system.DebugUnscheduleAllThreadsFromFrontend(true); });
    connect_menu(ui->action_Debug_Schedule_All,
                 [this] { system.DebugUnscheduleAllThreadsFromFrontend(false); });

    // Tools
    connect_menu(ui->action_Compress_ROM_File, &GMainWindow::OnCompressFile);
    connect_menu(ui->action_Decompress_ROM_File, &GMainWindow::OnDecompressFile);
    connect_menu(ui->action_Create_ROM_Bundle, &GMainWindow::OnCreateBundle);
    connect_menu(ui->action_Extract_ROM_Bundle, &GMainWindow::OnExtractBundle);

    // Help
    connect_menu(ui->action_Open_Log_Folder, [this]() {
        QString path = QString::fromStdString(FileUtil::GetUserPath(FileUtil::UserPath::LogDir));
        FrameOpenFolder::Open(this, path, tr("Log")); // AzaharFrame qtfiles
    });
    connect_menu(ui->action_FAQ, []() {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://azahar-emu.org/pages/faq/")));
    });
    connect_menu(ui->action_About, &GMainWindow::OnMenuAboutCitra, QAction::AboutRole);
    // AzaharFrame qtfit: the build's own name (main.ui says Azahar for Frame; the PC build is
    // Azahar VR)
    ui->action_About->setText(tr("About %1").arg(QString::fromUtf8(Common::FrameApp::Get().name)));
#ifdef ENABLE_FRAME_XR
    // AzaharFrame crashreport: Report a Problem... over About (the VR menu's About Azahar for
    // Frame is FrameCrashDialog::ShowAbout). The screenshot is the game's top and bottom screens (Tools > Capture Screenshot's
    // way, at 1x): a paused game runs for that one frame, as there.
    g_frame_report_problem = [this] {
        FrameCrashDialog::ProblemContext context;
        if (AltGameRunning()) {
#ifdef ENABLE_ALT_CORES
            context.title_id = alt_core_host->GetRomInfo().title_id;
#endif
            context.title = game_title.toStdString();
        } else if (emulation_running) {
            system.GetAppLoader().ReadProgramId(context.title_id);
            context.title = game_title.toStdString();
            context.screenshot = [this](std::function<void(QByteArray)> done) {
                if (!emu_thread || !emulation_running) {
                    done({});
                    return;
                }
                const auto layout = Layout::FrameLayoutFromResolutionScale(1);
                auto image = std::make_shared<QImage>(QSize(layout.width, layout.height),
                                                      QImage::Format_RGB32);
                auto finished = std::make_shared<std::atomic<bool>>(false);
                const bool was_running = emu_thread->IsRunning();
                QPointer<GMainWindow> self = this;
                auto finish = [self, done, finished, was_running](const QByteArray& png) {
                    if (finished->exchange(true)) {
                        return;
                    }
                    if (self && !was_running && self->emu_thread && self->emulation_running) {
                        self->emu_thread->SetRunning(false);
                    }
                    done(png);
                };
                system.GPU().Renderer().RequestScreenshot(
                    image->bits(),
                    [image, finish](bool invert_y) {
                        QByteArray png;
                        QBuffer buffer(&png);
                        buffer.open(QIODevice::WriteOnly);
                        GetMirroredImage(*image, false, invert_y).save(&buffer, "PNG");
                        QMetaObject::invokeMethod(qApp, [finish, png] { finish(png); });
                    },
                    layout);
                if (!was_running) {
                    emu_thread->SetRunning(true);
                }
                QTimer::singleShot(3000, this, [finish] { finish({}); });
            };
        }
        FrameCrashDialog::ShowReportProblem(this, context);
    };
    auto* report_problem = new QAction(tr("Report a Problem..."), this);
    ui->menu_Help->insertAction(ui->action_About, report_problem);
    connect(report_problem, &QAction::triggered, this, [] { g_frame_report_problem(); });
#endif
}

void GMainWindow::UpdateMenuState() {
    bool is_paused =
        !emu_thread || !emu_thread->IsRunning() || system.frame_limiter.IsFrameAdvancing();
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) {
        is_paused = AltGamePaused();
    }
#endif

    const std::array running_actions{
        ui->action_Stop,
        ui->action_Restart,
        ui->action_Configure_Current_Game,
        ui->action_Report_Compatibility,
        ui->action_Load_Amiibo,
        ui->action_Remove_Amiibo,
        ui->action_Pause,
        ui->action_Advance_Frame,
    };

    for (QAction* action : running_actions) {
        action->setEnabled(emulation_running);
    }

    ui->action_Capture_Screenshot->setEnabled(emulation_running);
    ui->action_Advance_Frame->setEnabled(emulation_running && is_paused);
    if (AltGameRunning()) { // the 3DS's
        for (QAction* action : {ui->action_Report_Compatibility, ui->action_Load_Amiibo,
                                ui->action_Remove_Amiibo, ui->action_Advance_Frame}) {
            action->setEnabled(false);
        }
    }

    if (emulation_running && is_paused) {
        ui->action_Pause->setText(tr("Continue"));
    } else {
        ui->action_Pause->setText(tr("Pause"));
    }
}

void GMainWindow::OnDisplayTitleBars(bool show) {
    QList<QDockWidget*> widgets = findChildren<QDockWidget*>();

    if (show) {
        for (QDockWidget* widget : widgets) {
            QWidget* old = widget->titleBarWidget();
            widget->setTitleBarWidget(nullptr);
            if (old) {
                delete old;
            }
        }
    } else {
        for (QDockWidget* widget : widgets) {
            QWidget* old = widget->titleBarWidget();
            widget->setTitleBarWidget(new QWidget());
            if (old) {
                delete old;
            }
        }
    }
}

#if defined(HAVE_SDL2) && defined(__unix__) && !defined(__APPLE__) && !defined(__ANDROID__)
static std::optional<QDBusObjectPath> HoldWakeLockLinux(u32 window_id = 0) {
    if (!QDBusConnection::sessionBus().isConnected()) {
        return {};
    }
    // reference: https://flatpak.github.io/xdg-desktop-portal/#gdbus-org.freedesktop.portal.Inhibit
    QDBusInterface xdp(QStringLiteral("org.freedesktop.portal.Desktop"),
                       QStringLiteral("/org/freedesktop/portal/desktop"),
                       QStringLiteral("org.freedesktop.portal.Inhibit"));
    if (!xdp.isValid()) {
        LOG_WARNING(Frontend, "Couldn't connect to XDP D-Bus endpoint");
        return {};
    }
    QVariantMap options = {};
    //: TRANSLATORS: This string is shown to the user to explain why Citra needs to prevent the
    //: computer from sleeping
    options.insert(QString::fromLatin1("reason"),
                   FrameNamed(QCoreApplication::translate("GMainWindow", "Azahar is running an application")));
    // 0x4: Suspend lock; 0x8: Idle lock
    QDBusReply<QDBusObjectPath> reply =
        xdp.call(QString::fromLatin1("Inhibit"),
                 QString::fromLatin1("x11:") + QString::number(window_id, 16), 12U, options);

    if (reply.isValid()) {
        return reply.value();
    }
    LOG_WARNING(Frontend, "Couldn't read Inhibit reply from XDP: {}",
                reply.error().message().toStdString());
    return {};
}

static void ReleaseWakeLockLinux(const QDBusObjectPath& lock) {
    if (!QDBusConnection::sessionBus().isConnected()) {
        return;
    }
    QDBusInterface unlocker(QString::fromLatin1("org.freedesktop.portal.Desktop"), lock.path(),
                            QString::fromLatin1("org.freedesktop.portal.Request"));
    unlocker.call(QString::fromLatin1("Close"));
}
#endif // __unix__

void GMainWindow::PreventOSSleep() {
#ifdef _WIN32
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
#elif defined(HAVE_SDL2)
    SDL_DisableScreenSaver();
#if defined(__unix__) && !defined(__APPLE__)
    auto reply = HoldWakeLockLinux(winId());
    if (reply) {
        wake_lock = std::move(reply.value());
    }
#endif // defined(__unix__) && !defined(__APPLE__)
#endif // _WIN32
}

void GMainWindow::AllowOSSleep() {
#ifdef _WIN32
    SetThreadExecutionState(ES_CONTINUOUS);
#elif defined(HAVE_SDL2)
    SDL_EnableScreenSaver();
#if defined(__unix__) && !defined(__APPLE__)
    if (!wake_lock.path().isEmpty()) {
        ReleaseWakeLockLinux(wake_lock);
    }
#endif // defined(__unix__) && !defined(__APPLE__)
#endif // _WIN32
}

bool GMainWindow::LoadROM(const QString& filename) {
    // Shutdown previous session if the emu thread is still active...
    if (emu_thread) {
        ShutdownGame();
    }

    if (!render_window->InitRenderTarget() || !secondary_window->InitRenderTarget()) {
        LOG_CRITICAL(Frontend, "Failed to initialize render targets!");
        return false;
    }

#ifdef ENABLE_FRAME_XR // AzaharVR: builds with ENABLE_FRAME_XR off
    // AzaharFrame catalog3: mods downloaded or removed while a game ran go in or out now, before the
    // loader reads the game's folders
    Mods::Default().SetRunningTitle(0);
    Mods::Default().ApplyPending();
    if (g_frame_mods) { // AzaharFrame ui3: a texture pack switch Optimize for Frame asked for
        g_frame_mods->ApplyPendingPack();
    }
#endif

    const auto scope = render_window->Acquire();

    if (!UISettings::values.inserted_cartridge.GetValue().empty()) {
        system.InsertCartridge(UISettings::values.inserted_cartridge.GetValue());
    }

    const Core::System::ResultStatus result{
        system.Load(*render_window, filename.toStdString(), secondary_window)};

    if (result != Core::System::ResultStatus::Success) {
        QString invalid_format = tr("Invalid application format");
        QString invalid_format_description =
            tr("The application file format not supported.<br>Please make sure you are using one "
               "of the compatible file formats:<ul><li>Cartridge images: "
               "<b>.cci/.zcci/.bcci/.3ds</b></li><li>Installable archives: "
               "<b>.cia/.zcia/.bcia</b></li><li>Homebrew titles: <b>.3dsx/.z3dsx</b></li><li>NCCH "
               "containers: <b>.cxi/.zcxi/.bcxi/.app</b></li><li>ELF files: "
               "<b>.elf/.axf</b></li></ul>");

        switch (result) {
        case Core::System::ResultStatus::ErrorGetLoader:
            LOG_CRITICAL(Frontend, "Failed to obtain loader for {}", filename.toStdString());
            QMessageBox::critical(this, invalid_format, invalid_format_description);
            break;

        case Core::System::ResultStatus::ErrorSystemMode:
            LOG_CRITICAL(Frontend, "Failed to load application!");
            QMessageBox::critical(this, invalid_format, invalid_format_description);
            break;

        case Core::System::ResultStatus::ErrorLoader_ErrorEncrypted: {
            QMessageBox::critical(this, tr("Encrypted application"),
                                  tr("Encrypted applications are not supported.<br/>"
                                     "<a "
                                     "href='https://azahar-emu.org/blog/game-loading-changes/'>"
                                     "Please check our blog for more info.</a>"));
            break;
        }
        case Core::System::ResultStatus::ErrorLoader_ErrorInvalidFormat:
            QMessageBox::critical(this, invalid_format, invalid_format_description);
            break;

        case Core::System::ResultStatus::ErrorLoader_ErrorGbaTitle:
            QMessageBox::critical(this, tr("Unsupported application"),
                                  FrameNamed(tr("GBA Virtual Console is not supported by Azahar.")));
            break;

        case Core::System::ResultStatus::ErrorArticDisconnected:
            QMessageBox::critical(
                this, tr("Artic Server"),
                tr(fmt::format(
                       "An error has occurred whilst communicating with the Artic Server.\n{}",
                       system.GetStatusDetails())
                       .c_str()));
            break;
        case Core::System::ResultStatus::ErrorN3DSApplication:
            QMessageBox::critical(this, tr("Invalid system mode"),
                                  tr("New 3DS exclusive applications cannot be loaded without "
                                     "enabling the New 3DS mode."));
            break;
        case Core::System::ResultStatus::ErrorLoader:
            QMessageBox::critical(this, tr("Generic load error"),
                                  tr("A generic load error occurred while loading the "
                                     "application.<br/>Please check the log for more details."));
            break;
        case Core::System::ResultStatus::ErrorLoader_ErrorPatches:
            QMessageBox::critical(this, tr("Error applying patches"),
                                  tr("A generic error occurred while applying a patch to the "
                                     "application.<br/>Please check the log for more details."));
            break;
        case Core::System::ResultStatus::ErrorLoader_ErrorPatchesInvalidTitle:
            QMessageBox::critical(
                this, tr("Error applying patches"),
                tr("Failed to apply a patch because it is designed for a different "
                   "application.<br/>Please make sure you are using the patches for "
                   "the right application, region and version."));
            break;
        default:
            QMessageBox::critical(
                this, tr("Error while loading application"),
                tr("An unknown error occurred.<br/>Please see the log for more details."));
            break;
        }
        return false;
    }

    std::string title;
    system.GetAppLoader().ReadTitle(title, true);
    game_title = QString::fromStdString(title);
    UpdateWindowTitle();

    u64 title_id;
    system.GetAppLoader().ReadProgramId(title_id);

    game_path = filename;
    game_title_id = title_id;
#ifdef ENABLE_FRAME_XR // AzaharVR: builds with ENABLE_FRAME_XR off
    Mods::Default().SetRunningTitle(title_id); // AzaharFrame catalog3: its folders are not touched now
#endif

    return true;
}

bool GMainWindow::AltGameRunning() const {
#ifdef ENABLE_ALT_CORES
    return alt_core_host && alt_core_host->IsRunning();
#else
    return false;
#endif
}

#ifdef ENABLE_ALT_CORES
bool GMainWindow::BootAltGame(const QString& filename) {
    if (emu_thread) {
        ShutdownGame();
    }
    if (alt_core_host && alt_core_host->IsRunning()) {
        ShutdownAltGame();
    }
    const std::string path = filename.toStdString();
    const auto info_opt = FrameCores::ProbeRom(path);
    if (!info_opt) {
        LOG_CRITICAL(Frontend, "Failed to obtain loader for {}", path);
        AltStartFailed(tr("Unable to Load ROM"),
                       tr("Could not read ROM header from:\n%1").arg(filename));
        return false;
    }
    const FrameCores::RomInfo& info = *info_opt;
    const std::string name = FrameCores::DisplayTitle(info, path); // AzaharVR: not the header's
    // this console's own Internal Resolution, Texture Filter and Layer Depth from here on
    Settings::SetActiveConsole(
        Common::AltCore::GroupOf(FrameCores::DetectCoreKind(path)));

    StoreRecentFile(filename);
    const std::string config_file_name = fmt::format("{:016X}", info.title_id);
    LOG_INFO(Frontend, "Loading per application config file for alt title {}", config_file_name);
    QtConfig per_game_config(config_file_name, QtConfig::ConfigType::PerGameConfig);
    // AzaharVR ds-follow3d: Primary Screen starts as 3D Screen in the games that want it, where
    // the game has no value of its own and the global one is still the default (as the 3DS's
    // presets: FrameXr::ApplyPresetSettings).
    if (auto& primary = Settings::values.ds_primary_screen;
        Common::DsThreeD::StartsOnThreeDScreen(info.game_code) && primary.UsingGlobal() &&
        primary.GetValue() == primary.GetDefault()) {
        primary.SetGlobal(false);
        primary.SetValue(1);
        LOG_INFO(Frontend, "{}: Primary Screen preset 3D Screen", info.game_code);
    }
    Settings::LogSettings();
#ifdef ENABLE_FRAME_XR
    g_frame_game_config_name = config_file_name;
#endif

    if (!alt_core_host) {
        alt_core_host = std::make_unique<FrameCores::AltCoreHost>();
    }
    const std::string data_dir = FileUtil::GetUserPath(FileUtil::UserPath::UserDir);
    FrameCores::CoreBootOptions options;
    const u32 console = Settings::values.ds_console_mode.GetValue();
    options.force_nds = console == Common::AltCore::DsConsoleDS;
    options.force_dsi = console == Common::AltCore::DsConsoleDSi;
    options.second_screen = Settings::values.gba_second_screen.GetValue();
    options.layer_depth = Settings::RunningGraphics().layer_depth.GetValue();
    options.depth_on = Settings::RunningGraphics().depth_on.GetValue();
    options.depth_by_slot = Settings::RunningGraphics().depth_by_slot.GetValue();
    options.ds_3d_depth = Settings::RunningGraphics().ds_3d_depth.GetValue();
    Common::LayerDepth::Get().inverted = Settings::RunningGraphics().invert_depth.GetValue();
    Common::LayerDepth::Get().edge_mode = static_cast<Common::LayerDepth::EdgeMode>(
        Settings::RunningGraphics().depth_edges.GetValue());
    Common::LayerDepth::Get().dominant_eye = static_cast<Common::LayerDepth::DominantEye>(
        Settings::RunningGraphics().dominant_eye.GetValue());
    Common::Diorama::Get().style = static_cast<Common::Diorama::StereoStyle>(
        Settings::RunningGraphics().stereo_style.GetValue());
    Common::Diorama::Get().volume = static_cast<Common::Diorama::VolumeMode>(
        Settings::RunningGraphics().diorama_volume.GetValue());
    Common::Diorama::Get().shadow_mode = Settings::RunningGraphics().diorama_shadows.GetValue();
    Common::Diorama::Get().auto_depth = static_cast<Common::Diorama::AutoDepthMode>(
        Settings::RunningGraphics().diorama_auto_depth.GetValue());
    Common::Diorama::Get().debug_tint = static_cast<Common::Diorama::DebugTint>(
        Settings::RunningGraphics().stereo_debug_tint.GetValue());
    Common::Diorama::Get().depth_level = Settings::RunningGraphics().layer_depth.GetValue();
    if (!AltWindowOpen(info) ||
        !alt_core_host->Boot(path, data_dir, /*headless_for_test=*/false, options)) {
        LOG_CRITICAL(Frontend, "Failed to load application!");
        AltWindowClose();
        AltStartFailed(tr("Unable to Start Game"),
                       tr("Failed to start %1.").arg(QString::fromStdString(name)));
#ifdef ENABLE_FRAME_XR
        g_frame_game_config_name.clear();
#endif
        Settings::RestoreGlobalState(false);
        Settings::SetActiveConsole(Settings::ConsoleGroup::N3DS);
        return false;
    }

    game_path = filename;
    game_title = QString::fromStdString(name);
    emulation_running = true;
    ApplyAltSettings();
    FrameAutosaveBoot();
#ifdef ENABLE_FRAME_XR
    Common::FrameCrash::NoteGame(info.title_id, name, Core::CrashReport::SettingsSummary(),
                                 FrameXr::IsStarted() && FrameXr::VrShowing());
    if (g_frame_mirror) {
        g_frame_mirror->SetGameRunning(true);
    }
    FramePushMenuInfo();
    FramePushAltCheats();
#endif
    UpdateWindowTitle();
    PreventOSSleep();
    play_time_manager->SetProgramId(info.title_id);
    play_time_manager->Start();
    game_list->SetAltGameRunning(true);
    AltWindowShow();
    LOG_INFO(Frontend, "Alt core booted: {} ({:016X})", info.title, info.title_id);
    return true;
}

void GMainWindow::ShutdownAltGame() {
    if (!alt_core_host || !alt_core_host->IsRunning()) {
        return;
    }
    FrameAutosaveBeforeQuit(); // asked for; Stop below lets the emulation thread make it
    FrameAutosaveStop();
    alt_quick_loaded = {};
#ifdef ENABLE_FRAME_XR
    Common::FrameCrash::NoteGame(0, "", "", FrameXr::IsStarted() && FrameXr::VrShowing());
    if (g_frame_xr_fast_forward) {
        g_frame_xr_fast_forward(false, "the game stopped");
    }
    if (g_frame_mirror && g_frame_mirror->MenuOpen()) {
        g_frame_mirror->SetMenuOpen(false);
        FrameXr::SetInGameMenu(false);
    }
    g_frame_game_config_name.clear();
#endif
    const u64 alt_title_id = alt_core_host->GetRomInfo().title_id;
    SetTurboEnabled(false); // turned on by its hotkey: not into the next game
    play_time_manager->Stop();
    AllowOSSleep();
    if (ui->action_Fullscreen->isChecked()) {
        HideFullscreen();
    }
    alt_core_host->Stop();
    game_list->AltGameStopped(alt_title_id);
    emulation_running = false;
#if defined(ENABLE_FRAME_XR) && defined(ENABLE_ALT_CORES)
    if (g_frame_games) { // AzaharVR
        g_frame_games->GameStopped();
    }
#endif
    game_path.clear();
    game_title.clear();
#ifdef ENABLE_FRAME_XR
    g_frame_flat_menu_fullscreen = false;
    if (g_frame_mirror) {
        g_frame_mirror->SetGameRunning(false);
    }
#endif
    AltWindowClose();
    Settings::RestoreGlobalState(false);
    Settings::SetActiveConsole(Settings::ConsoleGroup::N3DS);
    UpdateWindowTitle();
    LOG_INFO(Frontend, "Alt core stopped");
}

void GMainWindow::FramePushAltCheats() {
#ifdef ENABLE_FRAME_XR
    if (!alt_core_host || !alt_core_host->IsRunning()) {
        return;
    }
    FrameXr::Menu::CheatsModel model;
    for (const auto& c : alt_core_host->ListCheats()) {
        FrameXr::Menu::CheatItem item;
        item.name = c.name;
        item.enabled = c.enabled;
        item.source = FrameXr::Menu::CheatSource::User;
        item.category = c.category;
        model.cheats.push_back(std::move(item));
    }
    FrameAltCheats::Fill(alt_core_host->GetRomInfo().title_id, model); // lane/cheats-dl
    FrameXr::SetInGameMenuCheats(model);
    FrameAltMods::Publish(*alt_core_host);
#endif
}

// The running game's values of the settings its core keeps itself (Console Mode: BootAltGame).
void GMainWindow::ApplyAltSettings() {
    if (!AltGameRunning()) {
        return;
    }
    const auto& v = Settings::values;
    const auto caps = alt_core_host->GetCapabilities();
    if (caps.has_touch && Common::AltCore::IsDs(caps.kind)) {
        alt_core_host->SetTouchEnabled(v.ds_touch_enabled.GetValue());
    }
    if (caps.has_screen_rotation) {
        const int degrees = Common::AltCore::RotationDegrees(v.ds_screen_rotation.GetValue());
        if (caps.screens.rotation_deg != degrees) {
            alt_core_host->SetScreenRotation(degrees);
        }
    }
    if (caps.has_solar_sensor) {
        alt_core_host->SetSolarLevel(static_cast<int>(v.gba_solar_level.GetValue()));
    }
    if (caps.kind == Common::AltCore::CoreKind::GB) {
        alt_core_host->SetGbPalette(v.gb_palette.GetValue());
    }
    {
        const u32 cc = Settings::RunningGraphics().color_correction.GetValue();
        uint32_t diorama_cc = 0;
        if (cc > 0) {
            if (Common::AltCore::IsDs(caps.kind)) {
                diorama_cc = cc == 2 ? 4u : 3u;
            } else if (caps.kind == Common::AltCore::CoreKind::GB) {
                diorama_cc = 2u;
            } else {
                diorama_cc = 1u;
            }
        }
        Common::Diorama::Get().color_correction.store(diorama_cc, std::memory_order_relaxed);
        const auto g = Settings::RunningGraphics();
        const u32 cur_sh = g.shader.GetValue();
        Common::Diorama::Get().shader_id.store(
            g.diorama_shader.GetValue() && cur_sh != 7u ? cur_sh : 0u, std::memory_order_relaxed);
        Common::Diorama::Get().shader_strength.store(
            static_cast<float>(g.shader_strength.GetValue()) / 100.0f, std::memory_order_relaxed);
        Common::Diorama::Get().split_all_bg.store(v.gba_map_layer_split.GetValue(),
                                                  std::memory_order_relaxed);
        auto& layers = Common::LayerDepth::Get(); // Custom Layer Depth
        layers.offsets[0] = v.gba_layer_offset_bg0.GetValue();
        layers.offsets[1] = v.gba_layer_offset_bg1.GetValue();
        layers.offsets[2] = v.gba_layer_offset_bg2.GetValue();
        layers.offsets[3] = v.gba_layer_offset_bg3.GetValue();
        layers.offsets[4] = v.gba_layer_offset_sprites.GetValue();
        layers.custom = v.gba_custom_layers.GetValue();
    }
    if (caps.can_edit_game) {
        alt_core_host->SetEditing(v.gba_allow_editing.GetValue());
    }
    using Option = Common::AltCore::DriverOption;
    alt_core_host->SetDriverOption(Option::RotatePages, v.gba_rotate_pages.GetValue() ? 1 : 0);
    alt_core_host->SetDriverOption(Option::MapRefresh, v.gba_map_refresh.GetValue());
    if (caps.layer_depth) {
        Common::LayerDepth::Get().inverted = Settings::RunningGraphics().invert_depth.GetValue();
        Common::LayerDepth::Get().edge_mode = static_cast<Common::LayerDepth::EdgeMode>(
            Settings::RunningGraphics().depth_edges.GetValue());
        Common::LayerDepth::Get().dominant_eye = static_cast<Common::LayerDepth::DominantEye>(
            Settings::RunningGraphics().dominant_eye.GetValue());
        Common::Diorama::Get().style = static_cast<Common::Diorama::StereoStyle>(
            Settings::RunningGraphics().stereo_style.GetValue());
        Common::Diorama::Get().volume = static_cast<Common::Diorama::VolumeMode>(
            Settings::RunningGraphics().diorama_volume.GetValue());
        Common::Diorama::Get().shadow_mode =
            Settings::RunningGraphics().diorama_shadows.GetValue();
        Common::Diorama::Get().auto_depth = static_cast<Common::Diorama::AutoDepthMode>(
            Settings::RunningGraphics().diorama_auto_depth.GetValue());
        Common::Diorama::Get().debug_tint = static_cast<Common::Diorama::DebugTint>(
            Settings::RunningGraphics().stereo_debug_tint.GetValue());
        Common::Diorama::Get().depth_level = Settings::RunningGraphics().layer_depth.GetValue();
        alt_core_host->SetDepthOn(Settings::RunningGraphics().depth_on.GetValue(),
                                  Settings::RunningGraphics().depth_by_slot.GetValue());
        alt_core_host->SetDs3dDepth(Settings::RunningGraphics().ds_3d_depth.GetValue());
        alt_core_host->SetLayerDepth(Settings::RunningGraphics().layer_depth.GetValue());
    }
}
#endif

void GMainWindow::BootGame(const QString& filename) {
    if (emu_thread) {
        ShutdownGame();
    }
    Settings::SetActiveConsole(Settings::ConsoleGroup::N3DS); // a 3DS game's own settings
#ifdef ENABLE_ALT_CORES
    if (alt_core_host && alt_core_host->IsRunning()) {
        ShutdownAltGame();
    }
    if (FrameCores::DetectCoreKind(filename.toStdString()) != Common::AltCore::CoreKind::N3DS) {
        BootAltGame(filename);
        return;
    }
#endif

    const bool is_artic = filename.startsWith(QString::fromStdString("articbase:/")) ||
                          filename.startsWith(QString::fromStdString("articinio:/")) ||
                          filename.startsWith(QString::fromStdString("articinin:/"));

    if (!is_artic && filename.endsWith(QStringLiteral(".cia"))) {
        const auto answer = QMessageBox::question(
            this, tr("CIA must be installed before usage"),
            tr("Before using this CIA, you must install it. Do you want to install it now?"),
            QMessageBox::Yes | QMessageBox::No);

        if (answer == QMessageBox::Yes)
            InstallCIA(QStringList(filename));

        return;
    }

    show_artic_label = is_artic;

    LOG_INFO(Frontend, "Azahar starting...");
    if (!is_artic) {
        StoreRecentFile(filename); // Put the filename on top of the list
    }

    if (movie_record_on_start) {
        movie.PrepareForRecording();
    }
    if (movie_playback_on_start) {
        movie.PrepareForPlayback(movie_playback_path.toStdString());
    }

    const std::string path = filename.toStdString();
    auto loader = Loader::GetLoader(path);

    u64 title_id{0};
    Loader::ResultStatus res =
        loader ? loader->ReadProgramId(title_id) : Loader::ResultStatus::Error;

    if (Loader::ResultStatus::Success == res) {
        // Load per game settings
        const std::string name{is_artic ? "" : FileUtil::GetFilename(filename.toStdString())};
        const std::string config_file_name =
            title_id == 0 ? name : fmt::format("{:016X}", title_id);
        LOG_INFO(Frontend, "Loading per application config file for title {}", config_file_name);
        QtConfig per_game_config(config_file_name, QtConfig::ConfigType::PerGameConfig);
#ifdef ENABLE_FRAME_XR
        g_frame_game_config_name = config_file_name; // AzaharFrame widerview
        g_frame_runs++;                              // AzaharFrame texui
        g_frame_preload_nudge_title = 0; // AzaharFrame integ3: this run's own preload decides
#endif
#ifdef ENABLE_FRAME_XR // AzaharFrame kiumode: the last run's first person state goes, before the
        // presets read the registers (kiu_first_person.h; no setting is written).
        FrameXr::Kiu::Hooks::OnGameSettings(title_id);
#endif
#ifdef ENABLE_FRAME_XR // AzaharFrame vrqol: known immersive setups, unless the player chose
        if (const FrameXr::ImmersivePreset* preset = FrameXr::FindImmersivePreset(title_id)) {
            FrameXr::ApplyPresetSettings(*preset); // AzaharFrame presets
        }
#endif
#ifdef ENABLE_FRAME_XR // AzaharFrame reticle: Controls presets (controls_presets.h)
        // AzaharFrame kiu: starting values only: never over the game's own value, a global one
        // the player set, or a value the preset gave the game before (ApplyControlsPreset).
        if (const FrameXr::ControlsPreset* cp = FrameXr::FindControlsPreset(title_id)) {
            // AzaharVR 1.4.0: Angel's Aim's settings back to the new defaults, once a game.
            if (cp == &FrameXr::kKidIcarusUprisingControls) {
                FrameXr::ResetAngelsAimToDefaults(*cp);
            }
            // AzaharFrame kiuedge: C-Stick at Edge only with a C-Stick mod installed for the game.
            // Angel's Aim aims with the controller without the mod, and is laid out for it.
            FrameXr::ApplyControlsPreset(
                *cp, FrameXr::Kiu::FirstPerson::DirectAimFromStart(
                         FrameXr::CStickModInstalled(title_id), title_id,
                         Settings::values.vr_immersive_mode.GetValue()));
        }
#endif
    }

#ifdef ENABLE_FRAME_XR // AzaharFrame kiu132: a C-Stick mod and Angel's Aim (kiu_first_person.h)
    // With the game's own values and the presets read: a run that starts in Angel's Aim (the
    // European game, Immersive Mode 4, in VR) leaves a turned-on C-Stick mod's files out of the
    // loader (FileSys::ModSkip), with the mod library left as it is; any other run loads it.
    FileSys::ModSkip::Clear();
    FileSys::CodeManifest::TakeNotice(); // AzaharVR timing: none from a boot before
    FrameXr::Kiu::FirstPerson::SetCStickMod(false, false);
    bool frame_cstick_left_out = false;
    if (Loader::ResultStatus::Success == res && FrameXr::Kiu::IsKidIcarus(title_id)) {
        const std::vector<std::string> cstick_files =
            FrameXr::CStickModFiles(Mods::Default().ListLoaded(title_id));
        const bool in_vr =
            FrameXr::IsStarted() && !Settings::frame_flat_mono.load(std::memory_order_relaxed);
        const u32 mode = Settings::values.vr_immersive_mode.GetValue();
        const bool leave_out = FrameXr::Kiu::FirstPerson::LeaveOutCStickModFor(
            !cstick_files.empty(), mode, title_id, in_vr);
        if (leave_out) {
            FileSys::ModSkip::Set(fmt::format("{}mods/{:016X}/",
                                              FileUtil::GetUserPath(FileUtil::UserPath::LoadDir),
                                              title_id),
                                  cstick_files);
            LOG_INFO(Frontend,
                     "xr: Angel's Aim: the C-Stick mod is left out of this run ({} files, e.g. "
                     "{}; Immersive Mode {}, in VR; the mod library is unchanged)",
                     cstick_files.size(), cstick_files.front(), mode);
        } else if (!cstick_files.empty()) {
            LOG_INFO(Frontend, "xr: Angel's Aim: the C-Stick mod loads ({} files; Immersive Mode "
                               "{}, {})",
                     cstick_files.size(), mode, in_vr ? "in VR" : "not in VR");
        }
        FrameXr::Kiu::FirstPerson::SetCStickMod(!cstick_files.empty() && !leave_out, leave_out);
        frame_cstick_left_out = leave_out;
    }
#endif

#ifdef ENABLE_FRAME_XR // AzaharFrame: the immersive screen's placement is saved per title id.
    FrameXr::SetGameTitleId(Loader::ResultStatus::Success == res ? title_id : 0);
    // AzaharFrame fixes7: Screen Shape: Automatic starts at the shape the game's turned-on mods
    // are made for (their catalog "aspect"), until the game camera is measured.
    // AzaharFrame kiu132: not from a widescreen C-Stick mod left out of this run (the game draws
    // its own shape then).
    FrameXr::AutoShape::SetHint(Loader::ResultStatus::Success == res && !frame_cstick_left_out
                                    ? Mods::EnabledModsAspectHint(title_id).value_or(0.0f)
                                    : 0.0f);
    FrameGameSource::SetRunning(Loader::ResultStatus::Success == res ? title_id : 0,
                                filename.toStdString()); // AzaharVR dqxi
    FrameHomebrew::ApplyBootSettings(filename); // AzaharFrame emerald: e.g. HLE audio
    if (g_frame_ctgp7) { // AzaharFrame ctgp7: the launcher's plugin loader; the installer's run
        g_frame_ctgp7->GameBooted(Loader::ResultStatus::Success == res ? title_id : 0, filename);
    }
#endif

#ifdef ENABLE_FRAME_XR // AzaharFrame: in VR the 3D slider is always on (stereo top screen).
    // AzaharFrame depth3d: a game's own 3D Depth (the in-game menu, Per-Game) is kept, 0 too.
    if (FrameXr::IsStarted() && Settings::values.factor_3d.UsingGlobal() &&
        Settings::values.factor_3d.GetValue() == 0) {
        LOG_INFO(Frontend, "xr: 3D slider was 0, set to 50 for VR");
        Settings::values.factor_3d.SetValue(50);
    }
#endif

    // Artic Server cannot accept a client multiple times, so multiple loaders are not
    // possible. Instead register the app loader early and do not create it again on system load.
    if (loader && !loader->SupportsMultipleInstancesForSameFile()) {
        system.RegisterAppLoaderEarly(loader);
    }

    // Override GDB settings if emulator was launched with
    // GDB port option.
    if (gdbport_from_arg != -1) {
        system.SetGDBPortOverride(gdbport_from_arg);
        system.SetDebugNextProcessFlag();
    }

    system.ApplySettings();

    Settings::LogSettings();

    // Save configurations
    UpdateUISettings();
    game_list->SaveInterfaceLayout();
    config->Save();

#ifdef ENABLE_FRAME_XR // AzaharFrame compat: a run that closed unexpectedly: its new mods go off
    const u64 frame_guard_title = Loader::ResultStatus::Success == res ? title_id : 0;
    FrameCrashGuard::Get().SetHooks(
        {[this] { return emulation_running && emu_thread && emu_thread->IsRunning(); },
         [] { return FrameXr::IsStarted() && FrameXr::VrShowing(); },
         [] {
             if (g_frame_xr_set_menu) {
                 g_frame_xr_set_menu(true);
             }
         },
         [this]() -> QWidget* { return this; }});
    FrameCrashGuard::Get().BeforeBoot(frame_guard_title);
#endif

    if (!LoadROM(filename)) {
        render_window->ReleaseRenderTarget();
        secondary_window->ReleaseRenderTarget();
        return;
    }
#ifdef ENABLE_FRAME_XR // AzaharFrame kiuguns: Kid Icarus: Uprising's weapons for the hand
    // (core/frame_weapon_models.h): the game's own RomFS as the game reads it (LayeredFS mods
    // too), handed to a thread of its own; nothing here waits for it.
    if (Loader::ResultStatus::Success == res && !is_artic && FrameXr::Kiu::IsKidIcarus(title_id)) {
        FrameXr::Kiu::Hooks::OnGameBoot(); // AzaharFrame kiuhook: sets the VBlank hook (once); Angel's Aim and the test switches use it
        std::shared_ptr<FileSys::RomFSReader> romfs;
        if (system.GetAppLoader().ReadRomFS(romfs) == Loader::ResultStatus::Success && romfs) {
            // Made now when Weapon in Hand is on, else the first time it is turned on.
            FrameWeapons::OnGameBoot(title_id, std::move(romfs),
                                     Settings::values.vr_light_gun_weapon.GetValue(),
                                     Settings::values.custom_textures.GetValue());
        }
    }
    if (Loader::ResultStatus::Success == res && !is_artic) {
        std::shared_ptr<FileSys::RomFSReader> pd_romfs;
        if (FrameXr::Input::PokeDaisy3ds::IsSupportedTitle(title_id)) {
            system.GetAppLoader().ReadRomFS(pd_romfs);
        }
        FrameXr::PokeDaisy3ds::OnGameBoot(title_id, std::move(pd_romfs));
    }
    // AzaharVR sm3dl: Super Mario 3D Land's built-in fixes (frame_xr/sm3dl_hooks.h): the VBlank
    // hook (once), the code read again for this run.
    FrameXr::Sm3dl::OnGameBoot(Loader::ResultStatus::Success == res && !is_artic ? title_id : 0);
    // AzaharVR dq8: Dragon Quest VIII's (frame_xr/dq8_hooks.h), the same way.
    FrameXr::Dq8::OnGameBoot(Loader::ResultStatus::Success == res && !is_artic ? title_id : 0);
#endif

    // Set everything up
    if (movie_record_on_start) {
        movie.StartRecording(movie_record_path.toStdString(), movie_record_author.toStdString());
        movie_record_on_start = false;
        movie_record_path.clear();
        movie_record_author.clear();
    }
    if (movie_playback_on_start) {
        movie.StartPlayback(movie_playback_path.toStdString());
        movie_playback_on_start = false;
        movie_playback_path.clear();
    }

    ui->action_Advance_Frame->setEnabled(false);

#ifdef ENABLE_FFMPEG
    if (video_dumping_on_start) {
        StartVideoDumping(video_dumping_path);
        video_dumping_on_start = false;
        video_dumping_path.clear();
    }
#endif()

    // Register debug widgets
    if (graphicsWidget && graphicsWidget->isVisible()) {
        graphicsWidget->Register();
    }

    // Create and start the emulation thread
    emu_thread = std::make_unique<EmuThread>(system, *render_window);
    emit EmulationStarting(emu_thread.get());
    emu_thread->start();
#ifdef ENABLE_FRAME_XR // AzaharFrame compat: the new mods are watched until a clean run
    FrameCrashGuard::Get().Started(frame_guard_title);
    { // AzaharFrame crashreport: the game and its settings, for a report if this run ends badly
        u64 crash_title = 0;
        system.GetAppLoader().ReadProgramId(crash_title);
        Common::FrameCrash::NoteGame(crash_title, game_title.toStdString(),
                                     Core::CrashReport::SettingsSummary(),
                                     FrameXr::IsStarted() && FrameXr::VrShowing());
    }
    if (frame_guard_title != 0) { // AzaharFrame savestate: Restore Save Data, once
        FrameOfferSaveRescue(frame_guard_title);
    }
#endif

    connect(render_window, &GRenderWindow::Closed, this, &GMainWindow::OnStopGame);
    connect(render_window, &GRenderWindow::MouseActivity, this, &GMainWindow::OnMouseActivity);
    connect(secondary_window, &GRenderWindow::Closed, this, &GMainWindow::OnStopGame);
    connect(secondary_window, &GRenderWindow::MouseActivity, this, &GMainWindow::OnMouseActivity);

    // BlockingQueuedConnection is important here, it makes sure we've finished refreshing our views
    // before the CPU continues
    connect(emu_thread.get(), &EmuThread::DebugModeEntered, registersWidget,
            &RegistersWidget::OnDebugModeEntered, Qt::BlockingQueuedConnection);
    connect(emu_thread.get(), &EmuThread::DebugModeEntered, waitTreeWidget,
            &WaitTreeWidget::OnDebugModeEntered, Qt::BlockingQueuedConnection);
    connect(emu_thread.get(), &EmuThread::DebugModeLeft, registersWidget,
            &RegistersWidget::OnDebugModeLeft, Qt::BlockingQueuedConnection);
    connect(emu_thread.get(), &EmuThread::DebugModeLeft, waitTreeWidget,
            &WaitTreeWidget::OnDebugModeLeft, Qt::BlockingQueuedConnection);

    connect(emu_thread.get(), &EmuThread::LoadProgress, loading_screen,
            &LoadingScreen::OnLoadProgress, Qt::QueuedConnection);
    connect(emu_thread.get(), &EmuThread::SwitchDiskResources, this,
            &GMainWindow::OnSwitchDiskResources, Qt::QueuedConnection);
    connect(emu_thread.get(), &EmuThread::HideLoadingScreen, loading_screen,
            &LoadingScreen::OnLoadComplete);
    // AzaharFrame memguard: a texture pack too large to preload (or memory low part way) loads as
    // needed; say so, in the headset as a toast, else on the status bar for 5 s
    connect(
        emu_thread.get(), &EmuThread::PreloadSkipped, this,
        [this](bool stopped) {
            // Both load as needed (preload_budget.h).
            const QString text =
                QString::fromUtf8(stopped ? VideoCore::PreloadBudget::kStoppedToast
                                          : VideoCore::PreloadBudget::kTooLargeToast);
            LOG_WARNING(Frontend, "custom textures: told the player \"{}\"", text.toStdString());
#ifdef ENABLE_FRAME_XR
            // AzaharFrame integ3: the in-game menu then offers Optimize for Frame on the pack
            u64 title_id{};
            if (system.GetAppLoader().ReadProgramId(title_id) == Loader::ResultStatus::Success) {
                g_frame_preload_nudge_title = title_id;
            }
            if (FrameXr::VrShowing()) {
                // A one-shot message (ui3: five seconds), with no loading toast over it meanwhile
                g_frame_preload_notice.start();
                FrameXr::ShowToastText(text.toStdString(), FrameXr::ToastTime::Long);
                return;
            }
#endif
            if (!message_label_used_for_movie) {
                message_label->setText(text);
                QTimer::singleShot(5000, this, [this, text] {
                    if (!message_label_used_for_movie && message_label->text() == text) {
                        message_label->clear();
                    }
                });
            }
        },
        Qt::QueuedConnection);
#ifdef ENABLE_FRAME_XR
    // AzaharFrame stall: in VR the loading screen cannot be seen (the window is see-through), so
    // its line shows there: the shader steps ("Loading Vertex Shader 12 / 40", "Preparing Shaders
    // 3 / 9") in the shader badge (AzaharFrame shaderbadge), the textures' preloading as a toast.
    connect(emu_thread.get(), &EmuThread::LoadProgress, this,
            [this](VideoCore::LoadCallbackStage stage, std::size_t value, std::size_t total,
                   const std::string& object) { FrameLoadToast(stage, value, total, object); },
            Qt::QueuedConnection);
    StartFrameShaderNotice();
#endif
    // AzaharVR timing: a mod left out because it is for another build of the game
    // (core/file_sys/code_manifest.h): a toast in the headset, else the status bar. A moment later,
    // so the loading messages don't cover it.
    if (const std::string left_out = FileSys::CodeManifest::TakeNotice(); !left_out.empty()) {
        QTimer::singleShot(4000, this, [this, left_out] {
            LOG_WARNING(Frontend, "mods: told the player \"{}\"", left_out);
#ifdef ENABLE_FRAME_XR
            if (FrameXr::VrShowing()) {
                FrameXr::ShowToastText(left_out, FrameXr::ToastTime::Long);
                return;
            }
#endif
            if (!message_label_used_for_movie) {
                const QString text = QString::fromStdString(left_out);
                message_label->setText(text);
                QTimer::singleShot(6000, this, [this, text] {
                    if (!message_label_used_for_movie && message_label->text() == text) {
                        message_label->clear();
                    }
                });
            }
        });
    }

    // Update the GUI
    registersWidget->OnDebugModeEntered();
    if (ui->action_Single_Window_Mode->isChecked()) {
        game_list->hide();
        game_list_placeholder->hide();
    }
    status_bar_update_timer.start(1000);

    if (UISettings::values.hide_mouse) {
        mouse_hide_timer.start();
        setMouseTracking(true);
    }

    loading_screen->Prepare(system.GetAppLoader());
    loading_screen->show();

    emulation_running = true;
    FrameAutosaveBoot(); // AzaharFrame autosave
#ifdef ENABLE_FRAME_XR // AzaharFrame: hides the picker / home panel (and the in-game menu)
    FrameXr::SetInGameMenu(false);
    FrameXr::SetGameRunning(true);
    FrameXrPushControls(); // AzaharFrame vrvis
    if (g_frame_mirror) {
        g_frame_mirror->SetGameRunning(true);
    }
#endif
    if (ui->action_Fullscreen->isChecked()) {
        ShowFullscreen();
    }

    OnResumeGame(true);
}

void GMainWindow::ShutdownGame() {
#ifdef ENABLE_ALT_CORES
    if (alt_core_host && alt_core_host->IsRunning()) {
        ShutdownAltGame();
        return;
    }
#endif
    if (!emulation_running || frame_autosave_quitting) {
        return;
    }
    // AzaharFrame autosave: a clean stop's autosave (not after a core error), then its timer stops
    FrameAutosaveBeforeQuit();
    FrameAutosaveStop();
#ifdef ENABLE_FRAME_XR // AzaharFrame compat: a normal stop is a clean run (not after an error)
    FrameCrashGuard::Get().Stopped();
    Common::FrameCrash::NoteGame(0, "", "", FrameXr::IsStarted() && FrameXr::VrShowing()); // crashreport
#endif
    // AzaharFrame savestate: Load Anyway's session ended cleanly: no Restore Save Data next time
    if (!frame_rescue_root.empty() && !frame_rescue_keep) {
        Core::SaveBackup::Disarm(frame_rescue_root);
    }
    frame_rescue_root.clear();
    frame_rescue_keep = false;

    if (ui->action_Fullscreen->isChecked()) {
        HideFullscreen();
    }

#ifdef ENABLE_FFMPEG
    auto video_dumper = system.GetVideoDumper();
    if (video_dumper && video_dumper->IsDumping()) {
        game_shutdown_delayed = true;
        OnStopVideoDumping();
        return;
    }
#endif

    AllowOSSleep();

#ifdef ENABLE_DISCORD_RPC
    discord_rpc->Pause();
#endif

    emu_thread->RequestStop();
#ifdef ENABLE_FRAME_XR
    FrameWeapons::OnGameStop(); // AzaharFrame kiuguns: a run stops between two weapons
    FrameXr::PokeDaisy3ds::OnGameStop();
#endif
#ifdef ENABLE_FRAME_XR // AzaharFrame kbd: the emulation thread may wait for the VR keyboard
    FrameXr::CancelGameKeyboard();
#endif

    // Release emu threads from any breakpoints
    // This belongs after RequestStop() and before wait() because if emulation stops on a GPU
    // breakpoint after (or before) RequestStop() is called, the emulation would never be able
    // to continue out to the main loop and terminate. Thus wait() would hang forever.
    // TODO(bunnei): This function is not thread safe, but it's being used as if it were
    if (Pica::g_debug_context) {
        Pica::g_debug_context->ClearBreakpoints();
    }

    // Unregister debug widgets
    if (graphicsWidget && graphicsWidget->isVisible()) {
        graphicsWidget->Unregister();
    }

    // Frame advancing must be cancelled in order to release the emu thread from waiting
    system.frame_limiter.SetFrameAdvancing(false);

    emit EmulationStopping();

    // Wait for emulation thread to complete and delete it
    emu_thread->wait();
    emu_thread = nullptr;

    system.EjectCartridge();

    OnCloseMovie();

#ifdef ENABLE_DISCORD_RPC
    discord_rpc->Update(false);
#endif
#if defined(__unix__) && !defined(__ANDROID__)
    Common::Linux::StopGamemode();
#endif

    // The emulation is stopped, so closing the window or not does not matter anymore
    disconnect(render_window, &GRenderWindow::Closed, this, &GMainWindow::OnStopGame);
    disconnect(secondary_window, &GRenderWindow::Closed, this, &GMainWindow::OnStopGame);

    render_window->hide();
    secondary_window->hide();
    loading_screen->hide();
    loading_screen->Clear();

    if (game_list->IsEmpty()) {
        game_list_placeholder->show();
    } else {
        game_list->show();
    }
    game_list->SetFilterFocus();

    setMouseTracking(false);

    // Disable status bar updates
    status_bar_update_timer.stop();
    message_label_used_for_movie = false;
    show_artic_label = false;
    loading_shaders_label->setVisible(false);
    artic_traffic_label->setVisible(false);
    emu_speed_label->setVisible(false);
    game_fps_label->setVisible(false);
    emu_frametime_label->setVisible(false);
    notification_led->setColor(QColor(0, 0, 0));

    UpdateSaveStates();

    emulation_running = false;
#if defined(ENABLE_FRAME_XR) && defined(ENABLE_ALT_CORES)
    if (g_frame_games) { // AzaharVR
        g_frame_games->GameStopped();
    }
#endif
#ifdef ENABLE_FRAME_XR // AzaharFrame: back to the picker or home panel (folders may have changed)
    if (FrameXr::IsStarted()) {
        if (g_frame_xr_fast_forward) {
            g_frame_xr_fast_forward(false, "the game stopped");
        }
        FrameXr::SetInGameMenu(false);
        FrameXr::SetGameRunning(false);
        g_frame_flat_menu_fullscreen = false; // AzaharFrame flat4
        FrameXrPushGameDirs();
    }
    if (g_frame_mirror) {
        g_frame_mirror->SetGameRunning(false);
    }
#endif

    game_title.clear();
    UpdateWindowTitle();

    // AzaharFrame ctgp7b: the list's rows again when a folder changed while the game ran, or when
    // the game's own file is gone: a title the game installed again has a new .app (CTGP-7's
    // launcher, its first run), and the row would start nothing. OnStopGame scans anyway; a game
    // that stops by itself and Close Game in VR come here only.
    game_list->RefreshIfPending(!game_path.isEmpty() && !QFileInfo::exists(game_path));
    game_path.clear();
    game_title_id = 0;
#ifdef ENABLE_FRAME_XR // AzaharVR: builds with ENABLE_FRAME_XR off
    // AzaharFrame catalog3: the game is not running: what waited goes in or out
    Mods::Default().SetRunningTitle(0);
    Mods::Default().ApplyPending();
    if (g_frame_mods) { // AzaharFrame ui3
        g_frame_mods->ApplyPendingPack();
    }
#endif

    // Update the GUI
    UpdateMenuState();

    // When closing the game, destroy the GLWindow to clear the context after the game is closed
    render_window->ReleaseRenderTarget();
    secondary_window->ReleaseRenderTarget();

    // AzaharFrame memwarn: the dialog goes with the game; custom textures turned off by it come
    // back for the next one (before the per-application overrides go: it may be the game's value)
    frame_memwarn_asking = false; // first: closing the dialog answers nothing now
    frame_memwarn_resume = false;
    if (QDialog* d = std::exchange(frame_memwarn_dialog, nullptr)) {
        d->close();
    }
    FrameMemoryRestoreTextures();

    // AzaharFrame: drop the per-application overrides here too, not only in OnStopGame, so the
    // VR picker, the global settings window and the final config->Save() in closeEvent never see
    // them (the VR and window-close paths call ShutdownGame() directly).
    Settings::RestoreGlobalState(false);
#ifdef ENABLE_FRAME_XR
    Ctgp7::RunOverride::End(); // AzaharFrame ctgp7: the player's plugin loader setting again
    if (g_frame_ctgp7) {
        g_frame_ctgp7->GameStopped();
    }
#endif
}

#ifdef ENABLE_DEVELOPER_OPTIONS
void GMainWindow::StartLaunchStressTest(const QString& game_path) {
    QThreadPool::globalInstance()->start([this, game_path] {
        do {
            ui->action_Stop->trigger();
            emit game_list->GameChosen(game_path);
            QThread::sleep(2);
        } while (emulation_running);
    });
}
#endif

void GMainWindow::StoreRecentFile(const QString& filename) {
    UISettings::values.recent_files.prepend(filename);
    UISettings::values.recent_files.removeDuplicates();
    while (UISettings::values.recent_files.size() > max_recent_files_item) {
        UISettings::values.recent_files.removeLast();
    }

    UpdateRecentFiles();
}

// AzaharVR: a GBA or Game Boy game by its name (FrameCores::NameOfFile), as the game list has it;
// others by the file's name, as before.
QString GMainWindow::RecentFileName(const QString& path) {
#ifdef ENABLE_ALT_CORES
    const auto kind = FrameCores::DetectCoreKind(path.toStdString());
    if (kind == Common::AltCore::CoreKind::GBA || kind == Common::AltCore::CoreKind::GB) {
        const std::string name = FrameCores::NameOfFile(path.toStdString());
        if (!name.empty()) {
            return QString::fromStdString(name);
        }
    }
#endif
    return QFileInfo(path).fileName();
}

void GMainWindow::UpdateRecentFiles() {
    const int num_recent_files =
        std::min(static_cast<int>(UISettings::values.recent_files.size()), max_recent_files_item);

    for (int i = 0; i < num_recent_files; i++) {
        const QString text = QStringLiteral("&%1. %2").arg(i + 1).arg(
            RecentFileName(UISettings::values.recent_files[i]));
        actions_recent_files[i]->setText(text);
        actions_recent_files[i]->setData(UISettings::values.recent_files[i]);
        actions_recent_files[i]->setToolTip(UISettings::values.recent_files[i]);
        actions_recent_files[i]->setVisible(true);
    }

    for (int j = num_recent_files; j < max_recent_files_item; ++j) {
        actions_recent_files[j]->setVisible(false);
    }

    // Enable the recent files menu if the list isn't empty
    ui->menu_recent_files->setEnabled(num_recent_files != 0);
}

void GMainWindow::UpdateSaveStates() {
    FrameAutosaveList(); // AzaharFrame autosave: the Load State menu's autosaves too
    FrameUpdateAutosaveActions();
    if (!FrameStatesOn()) {
        ui->menu_Load_State->setEnabled(false);
        ui->menu_Save_State->setEnabled(false);
        return;
    }

    ui->menu_Load_State->setEnabled(true);
    ui->menu_Save_State->setEnabled(true);
    ui->action_Load_from_Newest_Slot->setEnabled(false);

    oldest_slot = newest_slot = 1;
    oldest_slot_time = std::numeric_limits<u64>::max();
    newest_slot_time = 0;

    const auto states = FrameRunningStates();
    if (!states) {
        return;
    }
    auto savestates = Core::ListSaveStatesIn(states->dir, states->id, states->movie);
    for (u32 i = 0; i < Core::SaveStateSlotCount; ++i) {
        actions_load_state[i]->setEnabled(false);
        // AzaharFrame savestate: set again each time from the file's header (a slot saved over
        // is this build's at once)
        for (QAction* a : {actions_load_state[i], actions_save_state[i], ui->action_Quick_Load,
                           ui->action_Quick_Save}) {
            QFont font = a->font();
            font.setItalic(false);
            a->setFont(font);
        }
        if (i == 0) {
            actions_load_state[i]->setText(tr("Quick Load"));
            actions_save_state[i]->setText(tr("Quick Save"));
        } else {
            actions_load_state[i]->setText(tr("Slot %1").arg(i));
            actions_save_state[i]->setText(tr("Slot %1").arg(i));
        }
    }
    for (const auto& savestate : savestates) {
        if (savestate.slot >= Core::SaveStateSlotCount) {
            continue;
        }
        actions_load_state[savestate.slot]->setEnabled(true);
        // AzaharFrame savestate: a state from another build: "From 1.1.1" in place of its date,
        // in italics (dimmed); it still loads, after Load Anyway's question
        const bool other = savestate.status != Core::SaveStateInfo::ValidationStatus::OK;
        const QString when =
            other ? QString::fromStdString(Core::SaveStateFromText(
                        Core::FrameVersionOf(savestate.build_name, savestate.build_version)))
                  : QDateTime::fromSecsSinceEpoch(savestate.time)
                        .toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"));
        if (other) {
            // AzaharFrame fix121: a std::array by value. The two initializer_lists of a ?: died
            // at the end of the range-for's init, before the loop read them: 1.2.0 crashed in
            // QAction::font() at the boot of any game with a save state from another build.
            const std::array<QAction*, 2> pair =
                savestate.slot == 0
                    ? std::array<QAction*, 2>{ui->action_Quick_Load, ui->action_Quick_Save}
                    : std::array<QAction*, 2>{actions_load_state[savestate.slot],
                                              actions_save_state[savestate.slot]};
            for (QAction* a : pair) {
                QFont font = a->font();
                font.setItalic(true);
                a->setFont(font);
            }
        }
        if (savestate.slot == 0) {
            const auto text = when.trimmed();
            ui->action_Quick_Save->setText(tr("Quick Save - %1").arg(text).trimmed());
            ui->action_Quick_Load->setText(tr("Quick Load - %1").arg(text).trimmed());
            continue;
        }
        const auto text = tr("Slot %1 - %2").arg(savestate.slot).arg(when).trimmed();

        actions_load_state[savestate.slot]->setText(text);
        actions_save_state[savestate.slot]->setText(text);

        ui->action_Load_from_Newest_Slot->setEnabled(true);
        if (savestate.time > newest_slot_time) {
            newest_slot = savestate.slot;
            newest_slot_time = savestate.time;
        }
        if (savestate.time < oldest_slot_time) {
            oldest_slot = savestate.slot;
            oldest_slot_time = savestate.time;
        }
    }
    // Value as 1 because quicksave slot is not used for this calculation
    for (u32 i = 1; i < Core::SaveStateSlotCount; ++i) {
        if (!actions_load_state[i]->isEnabled()) {
            // Prefer empty slot
            oldest_slot = i;
            oldest_slot_time = 0;
            break;
        }
    }
}

void GMainWindow::OnGameListLoadFile(QString game_path) {
    if (ConfirmChangeGame()) {
        BootGame(game_path);
    }
}

void GMainWindow::OnGameListOpenFolder(u64 data_id, GameListOpenTarget target) {
    std::string path;
    std::string open_target;

    switch (target) {
    case GameListOpenTarget::SAVE_DATA: {
        open_target = "Save Data";
        std::string sdmc_dir = FileUtil::GetUserPath(FileUtil::UserPath::SDMCDir);
        path = FileSys::ArchiveSource_SDSaveData::GetSaveDataPathFor(sdmc_dir, data_id);
        break;
    }
    case GameListOpenTarget::EXT_DATA: {
        open_target = "Extra Data";
        std::string sdmc_dir = FileUtil::GetUserPath(FileUtil::UserPath::SDMCDir);
        path = FileSys::GetExtDataPathFromId(sdmc_dir, data_id);
        break;
    }
    case GameListOpenTarget::APPLICATION: {
        open_target = "Application";
        auto media_type = Service::AM::GetTitleMediaType(data_id);
        path = Service::AM::GetTitlePath(media_type, data_id) + "content/";
        break;
    }
    case GameListOpenTarget::UPDATE_DATA: {
        open_target = "Update Data";
        path = Service::AM::GetTitlePath(Service::FS::MediaType::SDMC, data_id + 0xe00000000) +
               "content/";
        break;
    }
    case GameListOpenTarget::TEXTURE_DUMP: {
        open_target = "Dumped Textures";
        path = fmt::format("{}textures/{:016X}/",
                           FileUtil::GetUserPath(FileUtil::UserPath::DumpDir), data_id);
        break;
    }
    case GameListOpenTarget::TEXTURE_LOAD: {
        open_target = "Custom Textures";
        path = fmt::format("{}textures/{:016X}/",
                           FileUtil::GetUserPath(FileUtil::UserPath::LoadDir), data_id);
        break;
    }
    case GameListOpenTarget::MODS: {
        open_target = "Mods";
        path = fmt::format("{}mods/{:016X}/", FileUtil::GetUserPath(FileUtil::UserPath::LoadDir),
                           data_id);
        break;
    }
    case GameListOpenTarget::DLC_DATA: {
        open_target = "DLC Data";
        path = fmt::format("{}Nintendo 3DS/00000000000000000000000000000000/"
                           "00000000000000000000000000000000/title/0004008c/{:08x}/content/",
                           FileUtil::GetUserPath(FileUtil::UserPath::SDMCDir), data_id);
        break;
    }
    case GameListOpenTarget::SHADER_CACHE: {
        open_target = "Shader Cache";
        path = FileUtil::GetUserPath(FileUtil::UserPath::ShaderDir);
        break;
    }
    default:
        LOG_ERROR(Frontend, "Unexpected target {}", static_cast<int>(target));
        return;
    }

    QString qpath = QString::fromStdString(path);

    QDir dir(qpath);
    if (!dir.exists()) {
        QMessageBox::critical(
            this, tr("Error Opening %1 Folder").arg(QString::fromStdString(open_target)),
            tr("Folder does not exist!"));
        return;
    }

    LOG_INFO(Frontend, "Opening {} path for data_id={:016x}", open_target, data_id);

    // AzaharFrame qtfiles: Qt's file dialog in VR and Game Mode, else the file manager.
    FrameOpenFolder::Open(this, qpath, QString::fromStdString(open_target));
}

void GMainWindow::OnGameListRemovePlayTimeData(u64 program_id) {
    if (QMessageBox::question(this, tr("Remove Play Time Data"), tr("Reset play time?"),
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No) != QMessageBox::Yes) {
        return;
    }

    play_time_manager->ResetProgramPlayTime(program_id);
    game_list->PopulateAsync(UISettings::values.game_dirs);
}

bool GMainWindow::CreateShortcutLink(const std::filesystem::path& shortcut_path,
                                     const std::string& comment,
                                     const std::filesystem::path& icon_path,
                                     const std::string& command, const std::string& arguments,
                                     const std::string& categories, const std::string& keywords,
                                     const std::string& name, const bool& skip_tryexec) try {
#if defined(__linux__) || defined(__FreeBSD__) // Linux and FreeBSD
    std::filesystem::path shortcut_path_full = shortcut_path / PathFromUTF8(name + ".desktop");
    std::ofstream shortcut_stream(shortcut_path_full, std::ios::binary | std::ios::trunc);
    if (!shortcut_stream.is_open()) {
        LOG_ERROR(Frontend, "Failed to create shortcut");
        return false;
    }
    // TODO: Migrate fmt::print to std::print in futures STD C++ 23.
    fmt::print(shortcut_stream, "[Desktop Entry]\n");
    fmt::print(shortcut_stream, "Type=Application\n");
    fmt::print(shortcut_stream, "Version=1.0\n");
    fmt::print(shortcut_stream, "Name={}\n", name);
    if (!comment.empty()) {
        fmt::print(shortcut_stream, "Comment={}\n", comment);
    }
    if (std::filesystem::is_regular_file(icon_path)) {
        fmt::print(shortcut_stream, "Icon={}\n", PathToUTF8(icon_path));
    }
    if (!skip_tryexec) {
        fmt::print(shortcut_stream, "TryExec={}\n", command);
    }
    fmt::print(shortcut_stream, "Exec={} {}\n", command, arguments);
    if (!categories.empty()) {
        fmt::print(shortcut_stream, "Categories={}\n", categories);
    }
    if (!keywords.empty()) {
        fmt::print(shortcut_stream, "Keywords={}\n", keywords);
    }
    return true;
#elif defined(_WIN32) // Windows
    HRESULT hr = CoInitialize(nullptr);
    if (FAILED(hr)) {
        LOG_ERROR(Frontend, "CoInitialize failed");
        return false;
    }
    SCOPE_EXIT({ CoUninitialize(); });
    IShellLinkW* ps1 = nullptr;
    IPersistFile* persist_file = nullptr;
    SCOPE_EXIT({
        if (persist_file != nullptr) {
            persist_file->Release();
        }
        if (ps1 != nullptr) {
            ps1->Release();
        }
    });
    HRESULT hres = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                    reinterpret_cast<void**>(&ps1));
    if (FAILED(hres)) {
        LOG_ERROR(Frontend, "Failed to create IShellLinkW instance");
        return false;
    }
    hres = ps1->SetPath(Common::UTF8ToUTF16W(command).data());
    if (FAILED(hres)) {
        LOG_ERROR(Frontend, "Failed to set path");
        return false;
    }
    if (!arguments.empty()) {
        hres = ps1->SetArguments(Common::UTF8ToUTF16W(arguments).data());
        if (FAILED(hres)) {
            LOG_ERROR(Frontend, "Failed to set arguments");
            return false;
        }
    }
    if (!comment.empty()) {
        hres = ps1->SetDescription(Common::UTF8ToUTF16W(comment).data());
        if (FAILED(hres)) {
            LOG_ERROR(Frontend, "Failed to set description");
            return false;
        }
    }
    if (std::filesystem::is_regular_file(icon_path)) {
        hres = ps1->SetIconLocation(icon_path.c_str(), 0);
        if (FAILED(hres)) {
            LOG_ERROR(Frontend, "Failed to set icon location");
            return false;
        }
    }
    hres = ps1->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&persist_file));
    if (FAILED(hres)) {
        LOG_ERROR(Frontend, "Failed to get IPersistFile interface");
        return false;
    }
    hres = persist_file->Save(
        std::filesystem::path{shortcut_path / (Common::UTF8ToUTF16W(name) + L".lnk")}.c_str(),
        TRUE);
    if (FAILED(hres)) {
        LOG_ERROR(Frontend, "Failed to save shortcut");
        return false;
    }
    return true;
#else                 // Unsupported platform
    return false;
#endif
} catch (const std::exception& e) {
    LOG_ERROR(Frontend, "Failed to create shortcut: {}", e.what());
    return false;
}

// Messages in pre-defined message boxes for less code spaghetti
bool GMainWindow::CreateShortcutMessagesGUI(QWidget* parent, int message,
                                            const QString& game_title) {
    int result = 0;
    QMessageBox::StandardButtons buttons;
    switch (message) {
    case GMainWindow::CREATE_SHORTCUT_MSGBOX_FULLSCREEN_PROMPT:
        buttons = QMessageBox::Yes | QMessageBox::No;
        result = QMessageBox::information(
            parent, tr("Create Shortcut"),
            tr("Do you want to launch the application in fullscreen?"), buttons);
        return result == QMessageBox::Yes;
    case GMainWindow::CREATE_SHORTCUT_MSGBOX_SUCCESS:
        QMessageBox::information(parent, tr("Create Shortcut"),
                                 tr("Successfully created a shortcut to %1").arg(game_title));
        return false;
    case GMainWindow::CREATE_SHORTCUT_MSGBOX_APPIMAGE_VOLATILE_WARNING:
        buttons = QMessageBox::StandardButton::Ok | QMessageBox::StandardButton::Cancel;
        result =
            QMessageBox::warning(this, tr("Create Shortcut"),
                                 tr("This will create a shortcut to the current AppImage. This may "
                                    "not work well if you update. Continue?"),
                                 buttons);
        return result == QMessageBox::Ok;
    default:
        buttons = QMessageBox::Ok;
        QMessageBox::critical(parent, tr("Create Shortcut"),
                              tr("Failed to create a shortcut to %1").arg(game_title), buttons);
        return false;
    }
}

bool GMainWindow::MakeShortcutIcoPath(const u64 program_id, const std::string_view game_file_name,
                                      std::filesystem::path& out_icon_path) {
    // Get path to Citra icons directory & icon extension
    std::string ico_extension = "png";
#if defined(_WIN32)
    out_icon_path = PathFromUTF8(FileUtil::GetUserPath(FileUtil::UserPath::IconsDir));
    ico_extension = "ico";
#elif defined(__linux__) || defined(__FreeBSD__)
    out_icon_path =
        PathFromUTF8(FileUtil::GetUserDirectory("XDG_DATA_HOME") + "/icons/hicolor/256x256/");
#endif
    // Create icons directory if it doesn't exist
    if (!FileUtil::CreateFullPath(PathToUTF8(out_icon_path))) {
        QMessageBox::critical(
            this, tr("Create Icon"),
            tr("Cannot create icon file. Path \"%1\" does not exist and cannot be created.")
                .arg(QString::fromStdString(PathToUTF8(out_icon_path))),
            QMessageBox::StandardButton::Ok);
        out_icon_path.clear();
        return false;
    }

    // Create icon file path
    out_icon_path /=
        PathFromUTF8(program_id == 0 ? fmt::format("citra-{}.{}", game_file_name, ico_extension)
                                     : fmt::format("citra-{:016X}.{}", program_id, ico_extension));
    return true;
}

void GMainWindow::OnGameListCreateShortcut(u64 program_id, const std::string& game_path,
                                           GameListShortcutTarget target) {
    std::string citra_command{};
    bool skip_tryexec = false;
    const char* env_flatpak_id = getenv("FLATPAK_ID");
    if (env_flatpak_id) {
        citra_command = fmt::format("flatpak run {}", env_flatpak_id);
        skip_tryexec = true;
    } else {
        // Get path to Citra executable
        const QStringList args = QApplication::arguments();
        citra_command = args[0].toStdString();
        // If relative path, make it an absolute path
        if (citra_command.c_str()[0] == '.') {
            citra_command = FileUtil::GetCurrentDir().value_or("") + DIR_SEP + citra_command;
        }
    }

    // Shortcut path
    std::filesystem::path shortcut_path{};
    if (target == GameListShortcutTarget::Desktop) {
        shortcut_path = PathFromUTF8(
            QStandardPaths::writableLocation(QStandardPaths::DesktopLocation).toStdString());
    } else if (target == GameListShortcutTarget::Applications) {
        shortcut_path = PathFromUTF8(GetApplicationsDirectory());
    }

    // Icon path and title
    if (!std::filesystem::exists(shortcut_path)) {
        CreateShortcutMessagesGUI(this, CREATE_SHORTCUT_MSGBOX_ERROR, {});
        LOG_ERROR(Frontend, "Invalid shortcut target");
        return;
    }

    // Get title from game file
    const auto loader = Loader::GetLoader(game_path);
    std::string game_title = fmt::format("{:016X}", program_id);
    if (loader->ReadTitle(game_title, false) != Loader::ResultStatus::Success) {
        game_title = fmt::format("{:016x}", program_id);
    }

    // Delete illegal characters from title
    const std::string illegal_chars = "<>:\"/\\|?*.";
    for (auto it = game_title.rbegin(); it != game_title.rend(); ++it) {
        if (illegal_chars.find(*it) != std::string::npos) {
            game_title.erase(it.base() - 1);
        }
    }

    // Get icon from game file
    std::vector<u8> icon_image_file;
    if (loader->ReadIcon(icon_image_file, false) != Loader::ResultStatus::Success) {
        LOG_WARNING(Frontend, "Could not read icon from {:s}", game_path);
    }

    const QPixmap pixmap = GetQPixmapFromSMDH(icon_image_file);
    const QImage icon_data = pixmap.toImage();
    std::filesystem::path out_icon_path;
    if (MakeShortcutIcoPath(program_id, game_title, out_icon_path)) {
        if (!SaveIconToFile(out_icon_path, icon_data)) {
            LOG_ERROR(Frontend, "Could not write icon to file");
        }
    }

    const auto qt_game_title = QString::fromStdString(game_title);
#if defined(__linux__)
    // Special case for AppImages
    // Warn once if we are making a shortcut to a volatile AppImage
    const std::string appimage_ending =
        std::string(Common::g_scm_rev).substr(0, 9).append(".AppImage");
    if (citra_command.ends_with(appimage_ending) && !UISettings::values.shortcut_already_warned) {
        if (CreateShortcutMessagesGUI(this, CREATE_SHORTCUT_MSGBOX_APPIMAGE_VOLATILE_WARNING,
                                      qt_game_title)) {
            return;
        }
        UISettings::values.shortcut_already_warned = true;
    }
#endif // __linux__
    // Create shortcut
    std::string arguments = fmt::format("\"{:s}\"", game_path);
    if (CreateShortcutMessagesGUI(this, CREATE_SHORTCUT_MSGBOX_FULLSCREEN_PROMPT, qt_game_title)) {
        arguments = "-f " + arguments;
    }
    const std::string comment = fmt::format("Start {:s} with the Azahar Emulator", game_title);
    const std::string categories = "Game;Emulator;Qt;";
    const std::string keywords = "3ds;Nintendo;";

    if (CreateShortcutLink(shortcut_path, comment, out_icon_path, citra_command, arguments,
                           categories, keywords, game_title, skip_tryexec)) {
        CreateShortcutMessagesGUI(this, CREATE_SHORTCUT_MSGBOX_SUCCESS, qt_game_title);
        return;
    }
    CreateShortcutMessagesGUI(this, CREATE_SHORTCUT_MSGBOX_ERROR, qt_game_title);
}

void GMainWindow::OnGameListDumpRomFS(QString game_path, u64 program_id) {
    auto* dialog = new QProgressDialog(tr("Dumping..."), tr("Cancel"), 0, 0, this);
    dialog->setWindowModality(Qt::WindowModal);
    dialog->setWindowFlags(dialog->windowFlags() &
                           ~(Qt::WindowCloseButtonHint | Qt::WindowContextHelpButtonHint));
    dialog->setCancelButton(nullptr);
    dialog->setMinimumDuration(0);
    dialog->setValue(0);

    const auto base_path = fmt::format(
        "{}romfs/{:016X}", FileUtil::GetUserPath(FileUtil::UserPath::DumpDir), program_id);
    const auto update_path =
        fmt::format("{}romfs/{:016X}", FileUtil::GetUserPath(FileUtil::UserPath::DumpDir),
                    program_id | 0x0004000e00000000);
    using FutureWatcher = QFutureWatcher<std::pair<Loader::ResultStatus, Loader::ResultStatus>>;
    auto* future_watcher = new FutureWatcher(this);
    connect(future_watcher, &FutureWatcher::finished, this,
            [this, dialog, base_path, update_path, future_watcher] {
                dialog->hide();
                const auto& [base, update] = future_watcher->result();
                if (base != Loader::ResultStatus::Success) {
                    QMessageBox::critical(
                        this, FrameAppName(),
                        tr("Could not dump base RomFS.\nRefer to the log for details."));
                    return;
                }
                // AzaharFrame qtfiles: one dialog in VR and Game Mode (Up shows the update's too).
                FrameOpenFolder::Open(this, QString::fromStdString(base_path), tr("RomFS"));
                if (update == Loader::ResultStatus::Success && !FrameOpenFolder::UseDialog()) {
                    FrameOpenFolder::Open(this, QString::fromStdString(update_path), tr("RomFS"));
                }
            });

    auto future = QtConcurrent::run([game_path, base_path, update_path] {
        std::unique_ptr<Loader::AppLoader> loader = Loader::GetLoader(game_path.toStdString());
        return std::make_pair(loader->DumpRomFS(base_path), loader->DumpUpdateRomFS(update_path));
    });
    future_watcher->setFuture(future);
}

void GMainWindow::OnGameListOpenDirectory(const QString& directory) {
    QString path;
    if (directory == QStringLiteral("INSTALLED")) {
        path = QString::fromStdString(FileUtil::GetUserPath(FileUtil::UserPath::SDMCDir) +
                                      "Nintendo "
                                      "3DS/00000000000000000000000000000000/"
                                      "00000000000000000000000000000000/title/00040000");
    } else if (directory == QStringLiteral("SYSTEM")) {
        path = QString::fromStdString(FileUtil::GetUserPath(FileUtil::UserPath::NANDDir) +
                                      "00000000000000000000000000000000/title/00040010");
    } else {
        path = directory;
    }
    if (!QFileInfo::exists(path)) {
        QMessageBox::critical(this, tr("Error Opening %1").arg(path), tr("Folder does not exist!"));
        return;
    }
    // AzaharFrame qtfiles
    const QString label = directory == QStringLiteral("INSTALLED") ? tr("Installed Titles")
                          : directory == QStringLiteral("SYSTEM")  ? tr("System Titles")
                                                                   : QFileInfo(path).fileName();
    FrameOpenFolder::Open(this, path, label);
}

void GMainWindow::OnGameListAddDirectory() {
    AddGameDirectory(QFileDialog::getExistingDirectory(this, tr("Select Directory")));
}

void GMainWindow::AddGameDirectory(const QString& dir_path) {
    if (dir_path.isEmpty())
        return;
    UISettings::GameDir game_dir{dir_path, false, true};
    if (!UISettings::values.game_dirs.contains(game_dir)) {
        UISettings::values.game_dirs.append(game_dir);
        game_list->PopulateAsync(UISettings::values.game_dirs);
#ifdef ENABLE_FRAME_XR // AzaharFrame: the picker in VR lists the new folder at once
        if (FrameXr::IsStarted()) {
            FrameXrPushGameDirs();
        }
#endif
    } else {
        LOG_WARNING(Frontend, "Selected directory is already in the application list");
    }
}

void GMainWindow::OnGameListShowList(bool show) {
    if (emulation_running && ui->action_Single_Window_Mode->isChecked())
        return;
    game_list->setVisible(show);
    game_list_placeholder->setVisible(!show);
};

void GMainWindow::OnGameListOpenPerGameProperties(const QString& file) {
#ifdef ENABLE_ALT_CORES
    // a DS, GBA or Game Boy game has no 3DS loader: its key comes from the header
    if (FrameCores::DetectCoreKind(file.toStdString()) != Common::AltCore::CoreKind::N3DS) {
        if (const auto info = FrameCores::ProbeRom(file.toStdString())) {
            OpenPerGameConfiguration(info->title_id, file);
        } else {
            QMessageBox::information(this, tr("Properties"),
                                     tr("The application properties could not be loaded."));
        }
        return;
    }
#endif
    const auto loader = Loader::GetLoader(file.toStdString());

    u64 title_id{};
    if (!loader || loader->ReadProgramId(title_id) != Loader::ResultStatus::Success) {
        QMessageBox::information(this, tr("Properties"),
                                 tr("The application properties could not be loaded."));
        return;
    }

    OpenPerGameConfiguration(title_id, file);
}

void GMainWindow::OnMenuLoadFile() {
    const QString extensions = QStringLiteral("*.").append(
        GameList::supported_file_extensions.join(QStringLiteral(" *.")));
    const QString file_filter = tr("3DS Executable") + QStringLiteral(" (%1)").arg(extensions) +
                                QStringLiteral(";;") + tr("All Files") + QStringLiteral(" (*.*)");
    const QString filename = QFileDialog::getOpenFileName(
        this, tr("Load File"), UISettings::values.roms_path, file_filter);

    if (filename.isEmpty()) {
        return;
    }

    UISettings::values.roms_path = QFileInfo(filename).path();
    BootGame(filename);
}

void GMainWindow::OnMenuSetUpSystemFiles() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Set Up System Files"));

    QVBoxLayout layout(&dialog);

    QLabel label_description(
        tr("<p>Azahar needs console unique data and firmware files from a real console to be "
           "able to use some of its features.<br>Such files and data can be set up with the <a "
           "href=https://github.com/azahar-emu/ArticSetupTool>Azahar "
           "Artic Setup Tool</a><br>Notes:<ul><li><b>This operation will install console unique "
           "data to Azahar, do not share your user or nand folders<br>after performing the setup "
           "process!</b></li><li>While doing the setup process, Azahar will link to the console "
           "running the setup tool. You can unlink the<br>console later from the System tab in the "
           "emulator configuration menu.</li><li>Do not go online with both Azahar and your 3DS "
           "console at the same time after setting up system files,<br>as it could cause "
           "issues.</li><li>Old 3DS setup is needed for the New 3DS setup to work (doing both "
           "setup modes is recommended).</li><li>Both setup modes will work regardless of the "
           "model of the console running the setup tool.</li></ul><hr></p>"),
        &dialog);
    label_description.setOpenExternalLinks(true);
    layout.addWidget(&label_description);

    QHBoxLayout layout_h(&dialog);
    layout.addLayout(&layout_h);

    QLabel label_enter(tr("Enter Azahar Artic Setup Tool address:"), &dialog);

    layout_h.addWidget(&label_enter);

    QLineEdit textInput(UISettings::values.last_artic_base_addr, &dialog);
    layout_h.addWidget(&textInput);

    QLabel label_select(QStringLiteral("<br>") + tr("Choose setup mode:"), &dialog);
    layout.addWidget(&label_select);

    std::pair<bool, bool> install_state = Core::AreSystemTitlesInstalled();

    QRadioButton radio1(&dialog);
    QRadioButton radio2(&dialog);
    QString new3dsSetupString = tr("New 3DS setup");
    QString old3dsSetupString = tr("Old 3DS setup");
    QString availableIcon = QStringLiteral("(\u2139\uFE0F) ");
    QString unavailableIcon = QStringLiteral("(\u26A0) ");
    QString installedIcon = QStringLiteral("(\u2705) ");
    if (!install_state.first) {
        radio1.setChecked(true);

        radio1.setText(availableIcon + old3dsSetupString);
        radio1.setToolTip(tr("Setup is possible."));

        radio2.setText(unavailableIcon + new3dsSetupString);
        radio2.setToolTip(tr("Old 3DS setup is required first."));
        radio2.setEnabled(false);
    } else {
        radio1.setText(installedIcon + old3dsSetupString);
        radio1.setToolTip(tr("Setup completed."));

        if (!install_state.second) {
            radio2.setChecked(true);

            radio2.setText(availableIcon + new3dsSetupString);
            radio2.setToolTip(tr("Setup is possible."));
        } else {
            radio1.setChecked(true);

            radio2.setText(installedIcon + new3dsSetupString);
            radio2.setToolTip(tr("Setup completed."));
        }
    }
    layout.addWidget(&radio1);
    layout.addWidget(&radio2);

    QDialogButtonBox buttonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(&buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout.addWidget(&buttonBox);

    int res = dialog.exec();
    if (res == QDialog::Accepted) {
        bool is_o3ds = radio1.isChecked();
        if ((is_o3ds && install_state.first) || (!is_o3ds && install_state.second)) {
            QMessageBox::StandardButton answer =
                QMessageBox::question(this, tr("Set Up System Files"),
                                      tr("The system files for the selected mode are already set "
                                         "up.\nReinstall the files anyway?"),
                                      QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (answer != QMessageBox::Yes) {
                return;
            }
        }
        Core::UninstallSystemFiles(is_o3ds ? Core::SystemTitleSet::Old3ds
                                           : Core::SystemTitleSet::New3ds);
        QString addr = textInput.text();
        UISettings::values.last_artic_base_addr = addr;
        BootGame(QString::fromStdString(is_o3ds ? "articinio://" : "articinin://").append(addr));
    }
}

void GMainWindow::OnMenuInstallCIA() {
    QStringList filepaths = QFileDialog::getOpenFileNames(
        this, tr("Load Files"), UISettings::values.roms_path,
        tr("3DS Installation File") + QStringLiteral(" (*.cia *.bcia *.zcia);;") + tr("All Files") +
            QStringLiteral(" (*.*)"));

    if (filepaths.isEmpty()) {
        return;
    }

    UISettings::values.roms_path = QFileInfo(filepaths[0]).path();
    InstallCIA(filepaths);
}

void GMainWindow::OnMenuConnectArticBase() {
    bool ok = false;
    auto res = QInputDialog::getText(this, tr("Connect to Artic Base"),
                                     tr("Enter Artic Base server address:"), QLineEdit::Normal,
                                     UISettings::values.last_artic_base_addr, &ok);
    if (ok) {
        UISettings::values.last_artic_base_addr = res;
        BootGame(QString::fromStdString("articbase://").append(res));
    }
}

void GMainWindow::OnMenuBootHomeMenu(u32 region) {
    BootGame(QString::fromStdString(Core::GetHomeMenuNcchPath(region)));
}

void GMainWindow::InstallCIA(QStringList filepaths) {
    ui->action_Install_CIA->setEnabled(false);
    game_list->SetDirectoryWatcherEnabled(false);

    emit UpdateProgress(0, 0);

    (void)QtConcurrent::run([this, filepaths] {
        Service::AM::InstallStatus status;
        const auto cia_progress = [&](std::size_t written, std::size_t total) {
            emit UpdateProgress(written, total);
        };
        for (const auto& current_path : filepaths) {
            status = Service::AM::InstallCIA(current_path.toStdString(), cia_progress);
            emit CIAInstallReport(status, current_path);
        }
        emit CIAInstallFinished();
    });
}

void GMainWindow::OnUpdateProgress(std::size_t written, std::size_t total) {
    if (written == 0 and total == 0) {
        progress_bar->show();
        progress_bar->setValue(0);
        progress_bar->setMaximum(INT_MAX);
    }
    progress_bar->setValue(
        static_cast<int>(INT_MAX * (static_cast<double>(written) / static_cast<double>(total))));
}

void GMainWindow::OnCIAInstallReport(Service::AM::InstallStatus status, QString filepath) {
    QString filename = QFileInfo(filepath).fileName();
    switch (status) {
    case Service::AM::InstallStatus::Success:
        this->statusBar()->showMessage(tr("%1 has been installed successfully.").arg(filename));
        break;
    case Service::AM::InstallStatus::ErrorFailedToOpenFile:
        QMessageBox::critical(this, tr("Unable to open File"),
                              tr("Could not open %1").arg(filename));
        break;
    case Service::AM::InstallStatus::ErrorAborted:
        QMessageBox::critical(
            this, tr("Installation aborted"),
            tr("The installation of %1 was aborted. Please see the log for more details")
                .arg(filename));
        break;
    case Service::AM::InstallStatus::ErrorInvalid:
        QMessageBox::critical(this, tr("Invalid File"), tr("%1 is not a valid CIA").arg(filename));
        break;
    case Service::AM::InstallStatus::ErrorEncrypted:
        QMessageBox::critical(this, tr("CIA Encrypted"),
                              tr("Your CIA file is encrypted.<br/>"
                                 "<a "
                                 "href='https://azahar-emu.org/blog/game-loading-changes/'>"
                                 "Please check our blog for more info.</a>"));
        break;
    case Service::AM::InstallStatus::ErrorFileNotFound:
        QMessageBox::critical(this, tr("Unable to find File"),
                              tr("Could not find %1").arg(filename));
        break;
    case Service::AM::InstallStatus::ErrorCannotCheckBundle:
        break;
    }
}

void GMainWindow::OnCompressFinished(bool is_compress, bool success) {
    progress_bar->hide();
    progress_bar->setValue(0);

    if (!success) {
        if (is_compress) {
            QMessageBox::critical(this, tr("Z3DS Compression"),
                                  tr("Failed to compress some files, check log for details."));
        } else {
            QMessageBox::critical(this, tr("Z3DS Compression"),
                                  tr("Failed to decompress some files, check log for details."));
        }
    } else {
        if (is_compress) {
            QMessageBox::information(this, tr("Z3DS Compression"),
                                     tr("All files have been compressed successfully."));
        } else {
            QMessageBox::information(this, tr("Z3DS Compression"),
                                     tr("All files have been decompressed successfully."));
        }
    }
}

void GMainWindow::OnBundleFinished(bool is_bundle, bool success) {
    progress_bar->hide();
    progress_bar->setValue(0);

    if (!success) {
        if (is_bundle) {
            QMessageBox::critical(this, tr("Bundle File"),
                                  tr("Failed to create the bundle, check log for details."));
        } else {
            QMessageBox::critical(this, tr("Bundle File"),
                                  tr("Failed to extract the bundle, check log for details."));
        }
    } else {
        if (is_bundle) {
            QMessageBox::information(this, tr("Bundle File"),
                                     tr("Bundle has been created successfully."));
        } else {
            QMessageBox::information(this, tr("Bundle File"),
                                     tr("Bundle has been extracted successfully."));
        }
    }
}

void GMainWindow::OnCIAInstallFinished() {
    progress_bar->hide();
    progress_bar->setValue(0);
    game_list->SetDirectoryWatcherEnabled(true);
    ui->action_Install_CIA->setEnabled(true);
    game_list->PopulateAsync(UISettings::values.game_dirs);
}

void GMainWindow::UninstallTitles(
    const std::vector<std::tuple<Service::FS::MediaType, u64, QString>>& titles) {
    if (titles.empty()) {
        return;
    }

    // Select the first title in the list as representative.
    const auto first_name = std::get<QString>(titles[0]);

    QProgressDialog progress(tr("Uninstalling '%1'...").arg(first_name), tr("Cancel"), 0,
                             static_cast<int>(titles.size()), this);
    progress.setWindowModality(Qt::WindowModal);

    QFutureWatcher<void> future_watcher;
    QObject::connect(&future_watcher, &QFutureWatcher<void>::finished, &progress,
                     &QProgressDialog::reset);
    QObject::connect(&progress, &QProgressDialog::canceled, &future_watcher,
                     &QFutureWatcher<void>::cancel);
    QObject::connect(&future_watcher, &QFutureWatcher<void>::progressValueChanged, &progress,
                     &QProgressDialog::setValue);

    auto failed = false;
    QString failed_name;

    const auto uninstall_title = [&future_watcher, &failed, &failed_name](const auto& title) {
        const auto name = std::get<QString>(title);
        const auto media_type = std::get<Service::FS::MediaType>(title);
        const auto program_id = std::get<u64>(title);

        const auto result = Service::AM::UninstallProgram(media_type, program_id);
        if (result.IsError()) {
            LOG_ERROR(Frontend, "Failed to uninstall '{}': 0x{:08X}", name.toStdString(),
                      result.raw);
            failed = true;
            failed_name = name;
            future_watcher.cancel();
        }
    };

    future_watcher.setFuture(QtConcurrent::map(titles, uninstall_title));
    progress.exec();
    future_watcher.waitForFinished();

    if (failed) {
        QMessageBox::critical(this, FrameAppName(),
                              tr("Failed to uninstall '%1'.").arg(failed_name));
    } else if (!future_watcher.isCanceled()) {
        QMessageBox::information(this, FrameAppName(),
                                 tr("Successfully uninstalled '%1'.").arg(first_name));
        emit InstalledTitlesChanged();
    }
}

void GMainWindow::OnMenuRecentFile() {
    QAction* action = qobject_cast<QAction*>(sender());
    ASSERT(action);

    const QString filename = action->data().toString();
    if (QFileInfo::exists(filename)) {
        BootGame(filename);
    } else {
        // Display an error message and remove the file from the list.
        QMessageBox::information(this, tr("File not found"),
                                 tr("File \"%1\" not found").arg(filename));

        UISettings::values.recent_files.removeOne(filename);
        UpdateRecentFiles();
    }
}

void GMainWindow::OnResumeGame(bool first_start) {
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) {
        PauseAltGame(false);
#ifdef ENABLE_FRAME_XR // as below
        if (g_frame_mirror && g_frame_mirror->MenuOpen() && g_frame_xr_set_menu) {
            g_frame_xr_set_menu(false);
        }
#endif
        return;
    }
#endif
#ifdef ENABLE_QT_CAMERA
    qt_cameras->ResumeCameras();
#endif

    PreventOSSleep();

    emu_thread->SetRunning(true);
    system.frame_limiter.SetFrameAdvancing(false);
    graphics_api_button->setEnabled(false);
    qRegisterMetaType<Core::System::ResultStatus>("Core::System::ResultStatus");
    qRegisterMetaType<std::string>("std::string");
    connect(emu_thread.get(), &EmuThread::ErrorThrown, this, &GMainWindow::OnCoreError);

    UpdateMenuState();

    play_time_manager->SetProgramId(game_title_id);
    play_time_manager->Start();

    if (first_start) {
#ifdef ENABLE_DISCORD_RPC
        discord_rpc->Update(true);
#endif
    }

#if defined(__unix__) && !defined(__ANDROID__)
    Common::Linux::StartGamemode();
#endif

    UpdateSaveStates();
    UpdateStatusButtons();
#ifdef ENABLE_FRAME_XR // AzaharFrame: Emulation > Continue closes the in-game menu
    if (g_frame_mirror && g_frame_mirror->MenuOpen() && g_frame_xr_set_menu) {
        g_frame_xr_set_menu(false);
    }
#endif
}

void GMainWindow::OnRestartGame() {
    bool running = system.IsPoweredOn();
#ifdef ENABLE_ALT_CORES
    // Started again, as a 3DS game is: a reset of the console alone would keep the second screen
    // and console mode the game was started with.
    running = running || (alt_core_host && alt_core_host->IsRunning());
#endif
    if (!running) {
        return;
    }
    // Make a copy since BootGame edits game_path
    BootGame(QString(game_path));
}

void GMainWindow::OnPauseGame() {
#ifdef ENABLE_ALT_CORES
    if (alt_core_host && alt_core_host->IsRunning()) {
        PauseAltGame(true);
        return;
    }
#endif
    system.frame_limiter.SetFrameAdvancing(true);
#ifdef ENABLE_QT_CAMERA
    qt_cameras->PauseCameras();
#endif

    play_time_manager->Stop();

    UpdateMenuState();
    AllowOSSleep();

#if defined(__unix__) && !defined(__ANDROID__)
    Common::Linux::StopGamemode();
#endif
}

void GMainWindow::OnPauseContinueGame() {
#ifdef ENABLE_ALT_CORES
    if (alt_core_host && alt_core_host->IsRunning()) {
        if (AltGamePaused()) {
            OnResumeGame(false); // closes the in-game menu too
        } else {
            OnPauseGame();
        }
        return;
    }
#endif
    if (emulation_running) {
        if (emu_thread->IsRunning() && !system.frame_limiter.IsFrameAdvancing()) {
            OnPauseGame();
        } else {
            OnResumeGame(false);
        }
    }
}

void GMainWindow::OnStopGame() {
    SetTurboEnabled(false);

    play_time_manager->Stop();
    // Update game list to show new play time
    game_list->PopulateAsync(UISettings::values.game_dirs);

    ShutdownGame();
    graphics_api_button->setEnabled(true);
    Settings::RestoreGlobalState(false);
    UpdateStatusButtons();
    FrameCloseWithGame();
}

// AzaharVR appnames: an app of one game goes with it (Close Game, Stop, the game's own end). Not
// from ShutdownGame: Restart and a new game stop the old one through it too.
void GMainWindow::FrameCloseWithGame() {
    if (Common::FrameApp::Get().close_with_game && !emulation_running) {
        LOG_INFO(Frontend, "the game was closed: closing the app with it");
        QTimer::singleShot(0, this, &QWidget::close);
    }
}

void GMainWindow::OnLoadComplete() {
    loading_screen->OnLoadComplete();
    UpdateSecondaryWindowVisibility();
}

void GMainWindow::ToggleFullscreen() {
    if (!emulation_running) {
        return;
    }
    if (secondary_window->isVisible() && secondary_window->isActiveWindow()) {
        // undo the action and fullscreen secondary manually
        ui->action_Fullscreen->toggle();
        ToggleSecondaryFullscreen();
    } else {
        if (ui->action_Fullscreen->isChecked()) {
            ShowFullscreen();
        } else {
            HideFullscreen();
        }
    }
}

void GMainWindow::ToggleSecondaryFullscreen() {
    if (!emulation_running) {
        return;
    }
    if (secondary_window->isFullScreen()) {
#ifdef NEEDS_ROUND_CORNERS_FIX
        WindowCornerManager::instance().blockRoundedCorners(secondary_window, false);
#endif
        secondary_window->restoreGeometry(UISettings::values.secondarywindow_geometry);
        secondary_window->showNormal();
    } else {
#ifdef NEEDS_ROUND_CORNERS_FIX
        WindowCornerManager::instance().blockRoundedCorners(secondary_window, true);
#endif
        UISettings::values.secondarywindow_geometry = secondary_window->saveGeometry();
        LOG_INFO(Frontend, "Attempting to fullscreen secondary window");
        secondary_window->showFullScreen();
    }
}

bool GMainWindow::WindowFullscreen() const {
    return ui->action_Single_Window_Mode->isChecked() ? isFullScreen()
                                                      : render_window->isFullScreen();
}

#ifdef ENABLE_FRAME_XR
// AzaharFrame natural: in VR in the Full modes, the Increase/Decrease 3D Factor shortcuts step
// the Full modes' own 3D Depth (vr_immersive_depth) by `step` percent, as the in-game menu's 3D
// Depth row would: this game's own value when it has one (also when its own 3DS 3D Depth of 0
// keeps it flat, NaturalDepthPercent), else the global one; saved, with a toast. Normal and Wide
// keep the 3DS 3D Depth (factor_3d). False when not in a Full mode in VR.
bool GMainWindow::FrameStepImmersiveDepth(int step) {
    auto& v = Settings::values;
    if (!emulation_running || !FrameXr::IsStarted() || v.vr_immersive_mode.GetValue() < 2 ||
        step == 0) {
        return false;
    }
    const int now = static_cast<int>(FrameXr::Immersive::Layout::NaturalDepthPercent(
        !v.vr_immersive_depth.UsingGlobal(), v.vr_immersive_depth.GetValue(),
        !v.factor_3d.UsingGlobal(), v.factor_3d.GetValue()));
    // To the next multiple of the step, as the 3DS shortcuts do.
    const int off = now % std::abs(step);
    const int next = std::clamp(off != 0 && step < 0 ? now - off
                                : off != 0           ? now + std::abs(step) - off
                                                     : now + step,
                                0, 100);
    FrameXr::MenuRequest r;
    r.command = FrameXr::MenuCommand::SetSetting;
    r.setting = FrameXr::MenuSetting::Depth3d;
    r.value = next;
    r.per_game = !g_frame_game_config_name.empty() &&
                 (!v.vr_immersive_depth.UsingGlobal() ||
                  (!v.factor_3d.UsingGlobal() && v.factor_3d.GetValue() == 0));
    r.text = kFrameDepthShortcut;
    FrameMenuRequest(r);
    FrameXr::ShowToastText(FrameXr::Immersive::Names::DepthToast(static_cast<unsigned>(next)));
    return true;
}

void GMainWindow::ApplyCustomShaderSelection(const std::string& path, bool per_game) {
    auto g = Settings::RunningGraphics();
    if (per_game && !g_frame_game_config_name.empty()) {
        g.custom_shader.SetGlobal(false);
        g.custom_shader.SetValue(path);
        g.shader.SetGlobal(false);
        g.shader.SetValue(7u);
        std::optional<QtConfig> game_config;
        {
            FrameXr::PerGame::KeepMenuKeys keep;
            game_config.emplace(g_frame_game_config_name, QtConfig::ConfigType::PerGameConfig);
        }
        game_config->Save();
    } else {
        const bool keep_custom_local = !g.custom_shader.UsingGlobal();
        const bool keep_shader_local = !g.shader.UsingGlobal();
        g.custom_shader.SetGlobal(true);
        g.custom_shader.SetValue(path);
        g.shader.SetGlobal(true);
        g.shader.SetValue(7u);
        config->Save();
        if (keep_custom_local) {
            g.custom_shader.SetGlobal(false);
        }
        if (keep_shader_local) {
            g.shader.SetGlobal(false);
        }
    }
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) {
        ApplyAltSettings();
    }
#endif
}

// AzaharFrame tabmenu: what the in-game menu's buttons and settings do. The XR thread has set a
// setting already (the menu shows it at once); here it is set again and saved.
void GMainWindow::FrameMenuRequest(const FrameXr::MenuRequest& r) {
    using C = FrameXr::MenuCommand;
    using S = FrameXr::MenuSetting;
    // AzaharFrame fovonce: Match Game Camera's Set Once value comes while the game plays.
    // AzaharFrame natural: and World Scale set by the grips or the migration, while it plays.
    // AzaharFrame natural: and the Full modes' 3D Depth stepped by the 3D Factor shortcuts.
    // AzaharFrame kiu131: and Angel's Aim's Bottom Screen moved by a grip (In View).
    const bool measured_fov =
        r.command == C::SetSetting &&
        (r.setting == S::MeasuredGameFov || r.setting == S::WorldScaleSaved ||
         r.setting == S::KiuBottomX || r.setting == S::KiuBottomY ||
         r.setting == S::KiuBottomSize || // AzaharFrame kiu140: sized by a grip's stick
         r.setting == S::SecondaryScreenSize || // the same, and the reset held in play
         r.setting == S::KiuOverShoulder || // AzaharFrame kiucam: the camera by the right stick
         (r.setting == S::Depth3d && r.text == kFrameDepthShortcut));
    if (!emulation_running ||
        (!measured_fov && (!g_frame_mirror || !g_frame_mirror->MenuOpen()))) {
        return;
    }
    const auto close_menu = [] {
        if (g_frame_xr_set_menu) {
            g_frame_xr_set_menu(false);
        }
    };
    switch (r.command) {
    case C::Continue:
        close_menu();
        return;
    case C::QuickSave:
        close_menu();
        if (g_frame_xr_quick_save) {
            g_frame_xr_quick_save();
        }
        return;
    case C::QuickLoad:
        close_menu();
        if (g_frame_xr_quick_load) {
            g_frame_xr_quick_load();
        }
        return;
    case C::SaveSlot:
    case C::LoadSlot: {
        if (r.value < 1 || r.value >= static_cast<int>(Core::SaveStateSlotCount)) {
            return;
        }
        UpdateSaveStates();
        const bool save = r.command == C::SaveSlot;
        QAction* action = (save ? actions_save_state : actions_load_state)[r.value];
        if (!action->isEnabled()) {
            return;
        }
        LOG_INFO(Frontend, "xr: in-game menu: {} slot {}", save ? "save to" : "load from",
                 r.value);
        // AzaharFrame savestate: About Save States, or "This Save State Is From an Older
        // Version": a dialog in the menu, which stays open until it is answered
        if (FrameSaveStateAsk(save, static_cast<u32>(r.value))) {
            return;
        }
        close_menu(); // saved or loaded at the emulation thread's next frame
        action->trigger();
        return;
    }
    case C::NoticeAnswer: // AzaharFrame savestate
        FrameNoticeAnswer(r.value);
        return;
    case C::LoadAutosave: { // AzaharFrame autosave: Load State's card
        // AzaharFrame advfix: the autosave the card showed (r.text, its file and time), found
        // again in the list now; one gone or replaced since gets the clean notice
        FrameAutosaveList();
        const int i = Core::Autosave::FindEntry(frame_autosaves, r.text);
        LOG_INFO(Frontend, "xr: in-game menu: load autosave {} ({}, now {})", r.value + 1, r.text,
                 i + 1);
        // About Save States or Load Anyway's question: a dialog in the menu, which stays open
        if (i >= 0 && !UISettings::values.save_state_warning &&
            !frame_autosaves[static_cast<std::size_t>(i)].other) {
            close_menu();
        }
        FrameLoadAutosave(r.text);
        return;
    }
    case C::UndoLoad:
        close_menu();
        FrameUndoLoad();
        return;
    case C::Screenshot:
        close_menu(); // the next frame of the game, not of the paused one
        OnCaptureScreenshot();
        return;
    case C::Restart:
        close_menu();
        OnRestartGame();
        return;
    case C::CloseGame:
        LOG_INFO(Frontend, "xr: in-game menu: Close Game");
        if (AltGameRunning()) { // the list's play time too
            OnStopGame();
            return;
        }
        ShutdownGame();
        FrameCloseWithGame();
        return;
    case C::SwitchToFlat:
        if (g_frame_xr_switch) {
            g_frame_xr_switch(false);
        }
        return;
    case C::ShowWindow:
        g_frame_mirror->SetMenuWindow(true);
        return;
    case C::ReportProblem: // AzaharFrame crashreport: its dialog in the window
        g_frame_mirror->SetMenuWindow(true);
        QTimer::singleShot(0, this, [] {
            if (g_frame_report_problem) {
                g_frame_report_problem();
            }
        });
        return;
    case C::AngelsAimReport: // AzaharFrame kiumenus: Send Report's dialog in the window
        g_frame_mirror->SetMenuWindow(true);
        QTimer::singleShot(0, this, [this] {
            if (g_frame_mods) {
                FrameCrashDialog::ShowAngelsAimReport(
                    this, g_frame_mods->AngelsAimInfo(game_title.toStdString()));
            }
        });
        return;
    case C::About:
        g_frame_mirror->SetMenuWindow(true);
        QTimer::singleShot(0, this, [this] { FrameCrashDialog::ShowAbout(this); });
        return;
    case C::MoreSettings:
        g_frame_mirror->SetMenuWindow(true);
        QTimer::singleShot(0, this, [this] {
            if (emulation_running && g_frame_mirror && g_frame_mirror->MenuOpen()) {
                OnConfigure();
            }
        });
        return;
    case C::Cheats: // AzaharFrame menu: Emulation > Configure Current Game..., Cheats tab
        if (AltGameRunning()) {
            return; // that window is for 3DS games
        }
        g_frame_mirror->SetMenuWindow(true);
        QTimer::singleShot(0, this, [this] {
            if (emulation_running && g_frame_mirror && g_frame_mirror->MenuOpen()) {
                u64 title_id{};
                system.GetAppLoader().ReadProgramId(title_id);
                OpenPerGameConfiguration(title_id, game_path, true);
            }
        });
        return;
    case C::EditControls: // AzaharFrame remap: the menu does it all
        return;
    case C::HomebrewInstall: // AzaharFrame emerald: the Mods tab's Homebrew segment; dialogs in the window
    case C::HomebrewUpdate:
        g_frame_mirror->SetMenuWindow(true);
        QTimer::singleShot(0, this, [r] {
            if (g_frame_homebrew) {
                g_frame_homebrew->Run(QString::fromStdString(r.text),
                                      r.command == FrameXr::MenuCommand::HomebrewUpdate);
            }
        });
        return;
    case C::AddGameFolder: // AzaharVR: the Games tab
#ifdef ENABLE_ALT_CORES
        g_frame_mirror->SetMenuWindow(true);
        QTimer::singleShot(0, this, [this] {
            // Qt's own dialog: Azahar's window shows it in VR, the system's is out of sight
            AddGameDirectory(QFileDialog::getExistingDirectory(
                this, tr("Select Directory"), QDir::homePath(),
                QFileDialog::ShowDirsOnly | QFileDialog::DontUseNativeDialog));
            if (g_frame_mirror) {
                g_frame_mirror->SetMenuWindow(false); // back to the menu
            }
        });
#endif
        return;
    case C::DownloadThumbnails: // AzaharVR: covers
    case C::CoversRomM:
    case C::CoversGridKey:
    case C::GameCovers:
    case C::GameCover:
#ifdef ENABLE_ALT_CORES
        QTimer::singleShot(0, this, [this, r] { FrameCoverCommand(r); });
#endif
        return;
    case C::PlayGame: // AzaharVR: the Games tab
    case C::FavouriteGame:
#ifdef ENABLE_ALT_CORES
        QTimer::singleShot(0, this, [r] {
            if (g_frame_games && r.command == C::PlayGame) {
                g_frame_games->Play(QString::fromStdString(r.text));
            } else if (g_frame_games) {
                g_frame_games->ToggleFavourite(r.text);
            }
        });
#endif
        return;
    case C::HomebrewCheck: // AzaharFrame ui3: Check for Updates; the result as a toast
        QTimer::singleShot(0, this, [r] {
            if (g_frame_homebrew) {
                g_frame_homebrew->CheckNow(QString::fromStdString(r.text), true);
            }
        });
        return;
    case C::HomebrewUninstall: // AzaharFrame emhb: Uninstall and its dialog, in the menu
        QTimer::singleShot(0, this, [r] {
            if (g_frame_homebrew) {
                g_frame_homebrew->VrUninstall(QString::fromStdString(r.text), r.value);
            }
        });
        return;
    case C::HomebrewPlay: {
        const QString path = g_frame_homebrew
                                 ? g_frame_homebrew->GamePath(QString::fromStdString(r.text))
                                 : QString{};
        if (path.isEmpty()) {
            return;
        }
        LOG_INFO(Frontend, "xr: in-game menu: Homebrew: Play {}", r.text);
        close_menu();
        QTimer::singleShot(0, this, [this, path] { BootGame(path); });
        return;
    }
    case C::Ctgp7Install: // AzaharFrame ctgp7: the Mods tab's CTGP-7 segment (frame_ctgp7.cpp)
    case C::Ctgp7Launch:
    case C::Ctgp7Cancel:
    case C::Ctgp7Dialog:
    case C::Ctgp7Uninstall:
        if (g_frame_ctgp7) {
            g_frame_ctgp7->Command(r);
        }
        return;
    case C::ToggleCheat: // AzaharFrame cheatstab: the Mods tab's Cheats segment (frame_cheats.cpp)
    case C::DownloadCheats:
    case C::AddCheat: // AzaharFrame ui2
#ifdef ENABLE_ALT_CORES
        if (alt_core_host && alt_core_host->IsRunning()) {
            if (r.command == C::ToggleCheat && r.value >= 0) {
                alt_core_host->HandleMenuCommand(FrameCores::AltMenuCommand::ToggleCheat, r.value);
                FramePushAltCheats();
            } else if (r.command == C::AddCheat && !r.text.empty()) {
                alt_core_host->HandleMenuCommand(FrameCores::AltMenuCommand::AddCheat, 0, r.text);
                FramePushAltCheats();
            } else if (r.command == C::AddCheat) { // no text: the keyboard asks (lane/cheats-dl)
                FrameAltCheats::Add(
                    *alt_core_host,
                    [this]() -> FrameCores::AltCoreHost* {
                        return AltGameRunning() ? alt_core_host.get() : nullptr;
                    },
                    [this] { FramePushAltCheats(); });
            } else if (r.command == C::DownloadCheats) { // lane/cheats-dl
                FrameAltCheats::Start(
                    *alt_core_host,
                    [this]() -> FrameCores::AltCoreHost* {
                        return AltGameRunning() ? alt_core_host.get() : nullptr;
                    },
                    [this] { FramePushAltCheats(); });
            }
            return;
        }
#endif
        if (g_frame_cheats) {
            g_frame_cheats->Command(r);
        }
        return;
    case C::DsMicBlow:
#ifdef ENABLE_ALT_CORES
        if (alt_core_host && alt_core_host->IsRunning()) {
            alt_core_host->BlowMic();
            FrameXr::ShowToastText("Microphone Blow");
        }
#endif
        return;
    case C::DsLidToggle:
#ifdef ENABLE_ALT_CORES
        if (alt_core_host && alt_core_host->IsRunning()) {
            const bool closed = r.value != 0; // the menu has flipped it
            alt_core_host->SetLidClosed(closed);
            FrameXr::ShowToastText(closed ? "Lid Closed" : "Lid Opened");
        }
#endif
        return;
    case C::DriverOption:
#ifdef ENABLE_ALT_CORES
        if (alt_core_host && alt_core_host->IsRunning()) {
            alt_core_host->SetDriverOption(r.option, static_cast<u32>(r.value));
        }
#endif
        return;
    case C::ImportSave:
#ifdef ENABLE_ALT_CORES
        if (alt_core_host && alt_core_host->IsRunning()) {
            g_frame_mirror->SetMenuWindow(true);
            QTimer::singleShot(0, this, [this] {
                // Qt's own dialog: Azahar's window shows it in VR, the system's is out of sight
                const QString path = QFileDialog::getOpenFileName(
                    this, tr("Import Battery Save"), QDir::homePath(),
                    tr("Save Files (*.sav *.dsv *.srm);;All Files (*)"), nullptr,
                    QFileDialog::DontUseNativeDialog);
                if (!path.isEmpty() && alt_core_host && alt_core_host->IsRunning()) {
                    alt_core_host->ImportSave(path.toStdString()); // AltStateLoaded tells
                }
            });
        }
#endif
        return;
    case C::SelectTexturePack: // AzaharFrame texui: the Mods tab (frame_mods.cpp)
    case C::LoadModCatalog:
    case C::InstallMod:
    case C::SetModActive:
    case C::RemoveMod:
    case C::ModsDialog:
    case C::OpenUrl:
    case C::TexturesShown:
    case C::LoadPackDownloads:
    case C::DownloadPack:
    case C::CancelPackDownload:
    case C::CancelModInstall: // AzaharFrame integ3
    case C::DeletePack:
    case C::TexturesDialog:
    case C::AskPreload: // AzaharFrame memguard
    case C::TurnBackOn: // AzaharFrame compat
    // AzaharFrame ui2: Install from Zip's commands were never passed on (they fell through to the
    // setting below, as Hide Bottom Screen).
    case C::InstallFromZip:
    case C::ZipBrowse:
    case C::ZipPick:
    case C::ZipChoose:
    case C::ZipDialog:
    case C::ZipClose:
    case C::OpenTextureParts: // AzaharFrame texparts: a pack's Customize page
    case C::TexturePart:
    case C::MoveTexturePart:
    case C::TexturePartsAll:
    case C::TextureLayer: // AzaharFrame texlayers: Enabled Textures
    case C::MoveTextureLayer:
    case C::OptimizePack: // AzaharFrame ui3
    case C::OptimizeStop:
    case C::UseOriginalPack:
    case C::RemoveOriginalPack:
#ifdef ENABLE_ALT_CORES
        if (AltGameRunning()) {
            const bool shader_zip = // AzaharVR: and Import Lossless.dll's
                (r.command == C::InstallFromZip &&
                 (r.value == static_cast<int>(FrameXr::Menu::ZipTarget::Shaders) ||
                  r.value == static_cast<int>(FrameXr::Menu::ZipTarget::LosslessDll))) ||
                ((r.command == C::ZipBrowse || r.command == C::ZipPick ||
                  r.command == C::ZipClose || r.command == C::ZipDialog) &&
                 g_frame_mods && g_frame_mods->IsShaderZipOpen());
            if (!shader_zip) {
                FrameAltMods::Command(r, *alt_core_host, [this]() -> FrameCores::AltCoreHost* {
                    return AltGameRunning() ? alt_core_host.get() : nullptr;
                });
                return;
            }
        }
#endif
        if (!g_frame_mods && r.command == C::InstallFromZip &&
            (r.value == static_cast<int>(FrameXr::Menu::ZipTarget::Shaders) ||
             r.value == static_cast<int>(FrameXr::Menu::ZipTarget::LosslessDll))) {
            g_frame_mods = new FrameMods(this);
            g_frame_mods->SetShaderSelectedCallback(
                [this](const std::string& path, bool per_game) {
                    ApplyCustomShaderSelection(path, per_game);
                });
        }
        if (g_frame_mods) {
            g_frame_mods->Command(r);
        }
        return;
    case C::SetButtons: { // AzaharFrame remap: Edit Controls changed the profile's 3DS buttons
        auto& profile = Settings::values.current_input_profile;
        for (std::size_t i = 0; i < profile.buttons.size() && i < r.buttons.size(); i++) {
            profile.buttons[i] = r.buttons[i];
        }
        for (std::size_t i = 0; i < profile.analogs.size() && i < r.analogs.size(); i++) {
            profile.analogs[i] = r.analogs[i]; // AzaharFrame padsui: the sticks
        }
        Settings::SaveProfile(Settings::values.current_input_profile_index);
        // AzaharFrame menuux: the game's input devices read the profile again; not
        // ApplySettings, whose new audio sink was the "blip" (and a stutter) on every edit.
        system.ReloadInputDevices();
        config->Save();
        FrameXrPushControls();
        return;
    }
    case C::SetSetting:
    case C::UseGlobalValue: // AzaharFrame useglobal
        break;
    default:
        return; // AzaharFrame ui2: only SetSetting goes on to the settings
    }

    // ---- A setting ----
    auto& v = Settings::values;
    bool per_game_setting = false;
    constexpr int kScaleMax = FrameXr::Immersive::Layout::kMaxScalePercent; // AzaharFrame fov100
    // AzaharFrame useglobal: Use Global Value: the game's own value goes (the menu did it in the
    // settings already); its file is saved below, where WriteGlobalSetting takes the key out.
    const bool use_global = r.command == C::UseGlobalValue;
    const auto set = [&r, &per_game_setting, use_global](auto& setting, auto value) {
        if (use_global) {
            setting.SetGlobal(true);
            per_game_setting = true;
            return;
        }
        if (r.per_game) {
            setting.SetGlobal(false);
            per_game_setting = true;
        } else if (!setting.UsingGlobal()) {
            return; // the game has its own value (the menu does not offer this)
        }
        setting.SetValue(value);
    };
    const u32 u = static_cast<u32>(std::max(r.value, 0));
    switch (r.setting) {
    case S::HideBottomScreen:
        set(Settings::RunningGraphics().hide_bottom_screen, r.value != 0);
        break;
    case S::ScreenShape:
        set(v.vr_top_aspect, u);
        break;
    case S::ScreenCurve:
        set(Settings::RunningGraphics().screen_curve, u);
        break;
    case S::ScreenLayout: // AzaharFrame layout
        set(Settings::RunningGraphics().screen_layout, u);
        break;
    case S::ImmersiveOffsetReset:
        set(v.vr_immersive_offset_x, 0.0f);
        set(v.vr_immersive_offset_y, 0.0f);
        break;
    case S::ShowStats:
        set(v.vr_show_stats, r.value != 0);
        break;
    case S::StatsPosition: // AzaharFrame statspos
        set(v.vr_stats_position, u);
        break;
    case S::Background:
        set(v.vr_background, u);
        break;
    case S::MenuPausesGame: // AzaharVR
        set(v.vr_menu_pauses_game, r.value != 0);
        break;
    case S::MenuSounds:
        set(v.vr_menu_sounds, r.value != 0);
        break;
    case S::UseAllCpuCores: // AzaharVR cpuwide
        set(v.vr_use_all_cpu_cores, r.value != 0);
        Common::CpuAffinity::Apply(v.vr_use_all_cpu_cores.GetValue());
        break;
    case S::KeyColor: // AzaharVR passthrough
        set(v.vr_chroma_key_color, u);
        break;
    case S::SeeThroughSky: // AzaharVR passthrough
        set(v.vr_see_through_sky, r.value != 0);
        break;
    case S::FaceButtons:
        set(v.vr_face_buttons, u);
        break;
    case S::ShareButtons: // AzaharVR: Edit Controls, global
        set(v.vr_share_buttons, std::min<u32>(u, 1));
        break;
    case S::PcFaceButtons: // AzaharVR: per game
        set(v.vr_pc_face_buttons, std::min<u32>(u, 2));
        break;
    case S::ControllerType: // AzaharVR pchelp
        set(v.vr_controller_type, std::min<u32>(u, 4));
        break;
    case S::MotionControls:
        set(v.vr_motion_controls, u);
        break;
    case S::ShowControllers:
        set(v.vr_show_controllers, r.value != 0);
        break;
    case S::ControllersInFront: // AzaharFrame ctrlfront
        set(v.vr_controllers_in_front, u);
        break;
    case S::WindowScale:
        set(v.vr_window_scale, u);
        g_frame_mirror->RefitWindow();
        break;
    case S::ImmersiveMode:
        set(v.vr_immersive_mode, u);
        break;
    case S::WiderView:
        set(v.vr_immersive_wider_view_level, u);
        break;
    case S::MarginX: // AzaharFrame fovaxis: Render Margin per axis (frame_xr/render_margin.h)
    case S::MarginY: {
        namespace M = FrameXr::Immersive::Margin;
        const M::Axis axis = r.setting == S::MarginX ? M::Axis::Horizontal : M::Axis::Vertical;
        if (use_global) {
            M::UseGlobal(axis);
            per_game_setting = true;
        } else if (r.per_game) {
            M::Set(axis, std::min<u32>(u, 4), true);
            per_game_setting = true;
        } else {
            M::Set(axis, std::min<u32>(u, 4), false);
        }
        break;
    }
    case S::GameFov:
        set(v.vr_immersive_game_fov, static_cast<s32>(r.value));
        break;
    case S::MatchCamera: // AzaharFrame depth, fovonce: Off, Set Once, Always
        set(v.vr_immersive_match_camera_mode, std::min<u32>(u, 2));
        // Set Once chosen (again): the game on view measures its camera anew (the menu has
        // cleared it in the settings too). Its own file says so; a global choice is saved first.
        if (!use_global && u == static_cast<u32>(Settings::MatchGameCamera::SetOnce) &&
            !g_frame_game_config_name.empty()) {
            if (!r.per_game) {
                config->Save();
            }
            v.vr_immersive_fov_measured.SetGlobal(true);
            per_game_setting = true;
        }
        break;
    case S::MeasuredGameFov: // AzaharFrame fovonce: the game's own value, and measured
        set(v.vr_immersive_game_fov, static_cast<s32>(std::clamp(r.value, 30, 110)));
        set(v.vr_immersive_fov_measured, true);
        LOG_INFO(Frontend, "xr: Detect Game FOV Once: Immersive Game FOV {} saved for {}",
                 r.value, g_frame_game_config_name);
        break;
    case S::ScaleX: // AzaharFrame kiu: signed percent (AzaharFrame fov100: -100 to +100)
        set(v.vr_immersive_scale_x, static_cast<s32>(std::clamp(r.value, -kScaleMax, kScaleMax)));
        break;
    case S::ScaleY:
        set(v.vr_immersive_scale_y, static_cast<s32>(std::clamp(r.value, -kScaleMax, kScaleMax)));
        break;
    case S::HudSpacingX: // AzaharFrame hudmove: HUD Spacing, percent
        set(v.vr_immersive_hud_spacing_x, static_cast<s32>(VideoCore::HudSpacing::ClampSpacing(r.value)));
        break;
    case S::HudSpacingY:
        set(v.vr_immersive_hud_spacing_y,
            static_cast<s32>(VideoCore::HudSpacing::ClampSpacing(r.value)));
        break;
    case S::ScaleMode: // AzaharFrame fovscale: Stretch, Field of View
        set(v.vr_immersive_scale_mode, r.value == 0 ? 0u : 1u);
        break;
    case S::RefreshRate: // AzaharVR: 0 Off, 1 Auto, or fixed Hz
        set(v.vr_refresh_rate, static_cast<u32>(std::clamp(r.value, 0, 144)));
        break;
    case S::FoveatedRendering: // AzaharVR foveation: 0 Off, 1 Low, 2 Medium, 3 High
        set(v.vr_foveated_rendering, static_cast<u32>(std::clamp(r.value, 0, 3)));
        break;
    case S::FoveationInnerRadius:
        set(v.vr_foveation_inner_radius, static_cast<u32>(std::clamp(r.value, 10, 80)));
        break;
    case S::FoveationMiddleRadius:
        set(v.vr_foveation_middle_radius, static_cast<u32>(std::clamp(r.value, 20, 100)));
        break;
    case S::FoveationMiddleRate:
        set(v.vr_foveation_middle_rate, static_cast<u32>(std::clamp(r.value, 0, 4)));
        break;
    case S::FoveationOuterRate:
        set(v.vr_foveation_outer_rate, static_cast<u32>(std::clamp(r.value, 0, 4)));
        break;
    case S::WorldScale: // AzaharFrame natural: World Scale, hundredths of a percent
        set(v.vr_immersive_world_scale, std::clamp(static_cast<float>(r.value) / 100.0f, 10.0f,
                                                   400.0f));
        break;
    case S::FollowScreen: // AzaharFrame natural
        set(v.vr_immersive_follow_screen, r.value != 0);
        break;
    case S::MotionClarityImmersive: // AzaharFrame projdef, fixa: Immersive's Motion Clarity
        set(v.vr_motion_clarity_immersive, r.value != 0);
        break;
    case S::MotionClarityNormal: // AzaharFrame fixa: Graphics' Motion Clarity
        set(v.vr_motion_clarity_normal, r.value != 0);
        break;
    case S::MatchBottom: // AzaharFrame fixa: Match Bottom Screen Brightness
        set(v.vr_motion_clarity_match_bottom, r.value != 0);
        break;
    case S::ScreensInProjection: // AzaharFrame projdef: `value` 1 = the projection layer
        set(v.vr_screens_in_projection, r.value != 0);
        break;
    case S::WorldScaleSaved: { // AzaharFrame natural: the game's own file, while it plays
        if (r.value > 0) {
            v.vr_immersive_world_scale.SetGlobal(false);
            v.vr_immersive_world_scale.SetValue(
                std::clamp(static_cast<float>(r.value) / 100.0f, 10.0f, 400.0f));
            v.vr_immersive_world_set.SetGlobal(false);
            v.vr_immersive_world_set.SetValue(true);
        }
        const auto k_at = r.text.find("k=");
        if (k_at != std::string::npos) {
            const float k = std::strtof(r.text.c_str() + k_at + 2, nullptr);
            if (k > 0.0f && std::isfinite(k)) {
                v.vr_immersive_eye_per_far.SetGlobal(false);
                v.vr_immersive_eye_per_far.SetValue(k);
            }
        }
        LOG_INFO(Frontend, "xr: World Scale {} {}saved for {}",
                 r.value > 0 ? fmt::format("{:.2f} %", r.value / 100.0) : std::string("unchanged"),
                 r.text.empty() ? "" : "(" + r.text + ") ", g_frame_game_config_name);
        per_game_setting = true;
        break;
    }
    case S::Depth3d: { // AzaharFrame depth3d; natural: the Full modes' own 3D Depth in them
        if (v.vr_immersive_mode.GetValue() >= 2) {
            set(v.vr_immersive_depth, std::min<u32>(u, 100));
        } else {
            set(v.factor_3d, std::min<u32>(u, 100));
        }
        break;
    }
    case S::MoveScreens: // AzaharFrame menu
        set(v.vr_move_screens, std::min<u32>(u, 2));
        break;
    case S::FreeScreenPosition:
        set(v.vr_free_screen_position, r.value != 0);
        break;
    case S::LockToHead:
        set(v.vr_lock_to_head, r.value != 0);
        break;
    case S::LockToHeadSmoothing:
        set(v.vr_lock_to_head_smoothing, std::clamp(u, 0u, 100u));
        break;
    case S::SecondaryScreenSize:
        set(v.vr_secondary_screen_scale, std::clamp(u, 25u, 1000u));
        break;
    case S::TouchpadTouch: // AzaharFrame menu
        set(v.vr_touchpad_touch, std::min<u32>(u, 2));
        break;
    case S::TouchpadSide: // AzaharVR input
        set(v.vr_touchpad_side, std::min<u32>(u, 2));
        break;
    case S::TouchpadTouchLeft:
        set(v.vr_touchpad_touch_left, std::clamp<u32>(u, 1, 2));
        break;
    case S::PointerDot:
        set(v.vr_pointer_dot, std::min<u32>(u, 2));
        break;
    case S::InternalResolution: // AzaharFrame menuux: the renderer reads it every frame
        set(Settings::RunningGraphics().resolution_factor, std::clamp<u32>(u, 1, 18));
        break;
    case S::DynamicResolution:
        set(v.vr_dynamic_resolution, r.value != 0);
        break;
    case S::BfiHelperMarks: // AzaharFrame bfidr: what Black Frame Insertion turned on
        set(v.vr_bfi_set_dynamic_resolution, (r.value & 1) != 0);
        set(v.vr_bfi_set_panel, (r.value & 2) != 0);
        break;
    case S::TextureFilter:
        set(Settings::RunningGraphics().texture_filter,
            static_cast<Settings::TextureFilter>(std::min<u32>(u, 5)));
        break;
    case S::AsyncShaders: // from the next start
        set(v.async_shader_compilation, r.value != 0);
        break;
    case S::AccurateImageCopies: // AzaharFrame accxfer, xfergpu: from the next image copy
        set(v.image_copy_accuracy, static_cast<Settings::ImageCopyAccuracy>(std::min<u32>(u, 2)));
        break;
    case S::EvenFramePacing: // AzaharVR timing: read each time
        set(v.pace_render_ahead, r.value != 0);
        break;
    case S::New3dsClock: // AzaharVR timing: read each time
        set(v.new_3ds_clock, r.value != 0);
        break;
    case S::FastForwardAudio: // AzaharFrame ffaudio: the audio thread reads it each block
        set(v.fast_forward_audio, Settings::FastForwardAudioFromIndex(u));
        break;
    case S::FastForwardSpeed:
        set(v.turbo_limit, static_cast<double>(std::clamp<u32>(u, 100, 1000)));
        break;
    case S::BottomScreenReticle: // AzaharFrame mouse
        set(v.vr_bottom_screen_reticle, std::min<u32>(u, 4)); // 3 Headset, 4 Eye Gaze
        break;
    case S::ReticleAtEdge: // AzaharFrame mouse
        set(v.vr_reticle_at_edge, std::min<u32>(u, 1));
        break;
    case S::ReticleSpeed: // AzaharFrame reticle: tenths of 1x
        set(v.vr_reticle_speed, static_cast<float>(std::clamp<u32>(u, 5, 40)) / 10.0f);
        break;
    case S::ReticleCenter: // AzaharFrame fixes7
        set(v.vr_reticle_center_until_pressed, r.value != 0);
        break;
    case S::ReticleStick:
        set(v.vr_reticle_stick_moves, r.value != 0);
        break;
    case S::ReticleEdgeCStick: // AzaharFrame kiu
        set(v.vr_reticle_edge_cstick, r.value != 0);
        break;
    case S::GyroAim: // AzaharFrame kiugyro
        set(v.vr_gyro_aim, std::min<u32>(u, 2));
        break;
    case S::GyroSensitivity: // tenths of 1x
        set(v.vr_gyro_sensitivity, static_cast<float>(std::clamp<u32>(u, 2, 40)) / 10.0f);
        break;
    case S::TurnZone: // percent
        set(v.vr_light_gun_turn_zone, std::min<u32>(u, 30));
        break;
    case S::TurnSpeed: // tenths of 1x (AzaharFrame fixa: Horizontal Turn Speed)
        set(v.vr_light_gun_turn_speed, static_cast<float>(std::clamp<u32>(u, 2, 40)) / 10.0f);
        break;
    case S::TurnSpeedVertical: // AzaharFrame fixa: tenths of 1x
        set(v.vr_light_gun_turn_speed_vertical,
            static_cast<float>(std::clamp<u32>(u, 2, 40)) / 10.0f);
        break;
    case S::Recoil:
        set(v.vr_light_gun_recoil, r.value != 0);
        break;
    case S::WeaponInHand: // AzaharFrame kiuguns
        set(v.vr_light_gun_weapon, r.value != 0);
        FrameWeapons::Request(); // the models are made the first time they are wanted
        break;
    case S::LaserSight: // AzaharFrame kiuguns
        set(v.vr_light_gun_laser, r.value != 0);
        break;
    case S::MuzzleFlash: // AzaharFrame kiuflash
        set(v.vr_light_gun_flash, r.value != 0);
        break;
    case S::Projectiles: // AzaharFrame kiuflash
        set(v.vr_light_gun_projectile, r.value != 0);
        break;
    case S::ProjectileSize:
        set(v.vr_light_gun_projectile_size, std::clamp<u32>(u, 50, 200));
        break;
    case S::ProjectileSpeed:
        set(v.vr_light_gun_projectile_speed, std::clamp<u32>(u, 50, 200));
        break;
    case S::RecoilCharged: // AzaharFrame kiufix: percent
        set(v.vr_light_gun_recoil_charged, std::min<u32>(u, 100));
        break;
    case S::RecoilRapid:
        set(v.vr_light_gun_recoil_rapid, std::min<u32>(u, 100));
        break;
    case S::WeaponSize:
        set(v.vr_light_gun_weapon_size, std::min<u32>(u, 1));
        break;
    case S::WeaponScale:
        set(v.vr_light_gun_weapon_scale, std::clamp<u32>(u, 50, 150));
        break;
    case S::TurnZoneFrom: // AzaharFrame kiuaim3: 0 Screen Edge, 1 Aim Box
        set(v.vr_light_gun_turn_zone_from, std::min<u32>(u, 1));
        break;
    case S::KeepOnScreen:
        set(v.vr_light_gun_lock, r.value != 0);
        break;
    case S::GripFreesAim: // 0 Hold, 1 Toggle
        set(v.vr_light_gun_grip, std::min<u32>(u, 1));
        break;
    case S::WeaponOpacity: // AzaharFrame kiuopacity: percent
        set(v.vr_light_gun_weapon_opacity, std::clamp<u32>(u, 20, 100));
        break;
    case S::ProjectileOpacity:
        set(v.vr_light_gun_projectile_opacity, std::clamp<u32>(u, 20, 100));
        break;
    case S::MuzzleFlashSize: // AzaharFrame kiuweap2: percent
        set(v.vr_light_gun_muzzle_flash_size, std::clamp<u32>(u, 50, 300));
        break;
    case S::TriggerLayout: // AzaharFrame kiufire: 0 Original, 1 Fire and Power
        set(v.vr_kiu_trigger_layout, std::min<u32>(u, 1));
        break;
    case S::KiuBottomScreen: // AzaharFrame kiu131: the two settings it replaced cleared, at
        // both scopes; the global file saved here, the game's below when it had its own.
        set(v.vr_kiu_bottom_screen, std::min<u32>(u, 2));
        if (FrameXr::Kiu::FirstPerson::ClearOldBottomKeys()) {
            per_game_setting = true;
        }
        config->Save();
        break;
    case S::WristScreenSize: // AzaharVR
        set(v.vr_wrist_screen_size, std::clamp<u32>(u, 50, 200));
        break;
    case S::WristScreenOpacity: // AzaharVR
        set(v.vr_wrist_screen_opacity, std::clamp<u32>(u, 20, 100));
        break;
    case S::WristScreenAngle: // AzaharVR
        set(v.vr_wrist_screen_angle, std::clamp<u32>(u, 0, 360));
        break;
    case S::WristScreenAlong: // AzaharVR
        set(v.vr_wrist_screen_arm, std::clamp(r.value, -12, 12));
        break;
    case S::KiuBottomSize:
        set(v.vr_kiu_bottom_size, std::clamp<u32>(u, 50, 200));
        break;
    case S::KiuBottomOpacity:
        set(v.vr_kiu_bottom_opacity, std::clamp<u32>(u, 20, 100));
        break;
    case S::KiuBottomX: // tenths of a degree
        set(v.vr_kiu_bottom_x, std::clamp(static_cast<float>(r.value) / 10.0f, -60.0f, 60.0f));
        break;
    case S::KiuBottomY:
        set(v.vr_kiu_bottom_y, std::clamp(static_cast<float>(r.value) / 10.0f, -60.0f, 60.0f));
        break;
    case S::KiuWristAngle: // AzaharFrame kiu140
        set(v.vr_kiu_wrist_angle, std::clamp<u32>(u, 0, 360));
        break;
    case S::KiuWristAlong: // AzaharFrame kiu140
        set(v.vr_kiu_wrist_along, std::clamp(r.value, -12, 25));
        break;
    case S::KiuCutscenes: // AzaharFrame kiu140
        set(v.vr_kiu_cutscenes, std::clamp<u32>(u, 0, 1));
        break;
    case S::KiuHud: // AzaharFrame kiu140
        set(v.vr_kiu_hud, std::clamp<u32>(u, 0, 1));
        break;
    case S::KiuHudSize: // AzaharFrame kiu140
        set(v.vr_kiu_hud_size, std::clamp<u32>(u, 40, 200));
        break;
    case S::KiuHudOpacity: // AzaharFrame kiuhs3a
        set(v.vr_kiu_hud_opacity, std::clamp<u32>(u, 20, 100));
        break;
    case S::KiuArm: // AzaharFrame kiu140
        set(v.vr_kiu_arm, std::clamp<u32>(u, 0, 1));
        break;
    case S::KiuHudLinked: // AzaharFrame kiu140
        set(v.vr_kiu_hud_linked, std::clamp<u32>(u, 0, 1));
        break;
    case S::KiuHudAcross: // AzaharFrame kiu140
        set(v.vr_kiu_hud_across, std::clamp(r.value, -40, 40));
        break;
    case S::KiuHudHeight: // AzaharFrame kiu140
        set(v.vr_kiu_hud_height, std::clamp(r.value, -40, 40));
        break;
    case S::KiuBarAcross: // AzaharFrame kiu140
        set(v.vr_kiu_bar_across, std::clamp(r.value, -40, 40));
        break;
    case S::KiuBarHeight: // AzaharFrame kiu140
        set(v.vr_kiu_bar_height, std::clamp(r.value, -40, 40));
        break;
    case S::KiuScoreAcross: // AzaharFrame kiu140
        set(v.vr_kiu_score_across, std::clamp(r.value, -40, 40));
        break;
    case S::KiuScoreHeight: // AzaharFrame kiu140
        set(v.vr_kiu_score_height, std::clamp(r.value, -40, 40));
        break;
    case S::KiuSubtitleHeight: // AzaharFrame kiu140
        set(v.vr_kiu_subtitle_height, std::clamp(r.value, -40, 40));
        break;
    case S::KiuSubtitleSize: // AzaharFrame kiu140
        set(v.vr_kiu_subtitle_size, std::clamp<u32>(u, 50, 250));
        break;
    case S::KiuPowerMenu: // AzaharFrame kiuaim
        set(v.vr_kiu_power_menu, std::min<u32>(u, 4));
        break;
    case S::KiuPowerMenuAcross:
        set(v.vr_kiu_power_menu_across, std::clamp(r.value, -40, 40));
        break;
    case S::KiuPowerMenuHeight:
        set(v.vr_kiu_power_menu_height, std::clamp(r.value, -40, 40));
        break;
    case S::KiuPowerMenuOpacity:
        set(v.vr_kiu_power_menu_opacity, std::clamp<u32>(u, 20, 100));
        break;
    case S::KiuStickClick: // AzaharFrame kiucam
        set(v.vr_kiu_stick_click, std::min<u32>(u, 1));
        break;
    case S::KiuDodge:
        set(v.vr_kiu_dodge, std::min<u32>(u, 2));
        break;
    case S::Kiu60Fps: // AzaharFrame kiu60
        set(v.vr_kiu_60fps, r.value != 0);
        break;
    case S::Pd3dsCamera:
        set(v.vr_pd3ds_camera, r.value != 0);
        break;
    case S::Pd3dsZoom:
        set(v.vr_pd3ds_zoom, std::min<u32>(u, 2));
        break;
    case S::PokeHudUpscaling:
        set(v.vr_pokedaisy_hud_upscaling, std::min<u32>(u, 3));
        break;
    case S::Pd3dsCompanion:
        set(v.vr_pd3ds_companion, r.value != 0);
        break;
    case S::Pd3dsCompanionLocation:
        set(v.vr_pd3ds_companion_location, std::min<u32>(u, 1));
        break;
    case S::PdCompanionFlat:
        set(v.pd_companion_flat, r.value != 0);
        break;
    case S::KiuHideOffHand: // AzaharFrame kiuhands
        set(v.vr_kiu_hide_off_hand, r.value != 0);
        break;
    case S::KiuTalkPortraits: // AzaharFrame kiuaim
        set(v.vr_kiu_talk_portraits, r.value != 0);
        break;
    case S::KiuBottomHudHearts: // AzaharFrame kiuhud2
        set(v.vr_kiu_bottom_hud_hearts, r.value != 0);
        break;
    case S::KiuBottomHudItems:
        set(v.vr_kiu_bottom_hud_items, r.value != 0);
        break;
    case S::KiuBottomHudPopup:
        set(v.vr_kiu_bottom_hud_popup, r.value != 0);
        break;
    case S::KiuTalkPortraitsOpacity:
        set(v.vr_kiu_talk_portraits_opacity, std::clamp<u32>(u, 20, 100));
        break;
    case S::KiuPortraitsBoth:
        set(v.vr_kiu_portraits_both, r.value != 0);
        break;
    case S::KiuPortraitsLinked:
        set(v.vr_kiu_portraits_linked, r.value != 0);
        break;
    case S::KiuPortraitsAcross:
        set(v.vr_kiu_portraits_across, std::clamp(r.value, -40, 40));
        break;
    case S::KiuPortraitsHeight:
        set(v.vr_kiu_portraits_height, std::clamp(r.value, -40, 40));
        break;
    case S::KiuReticleSize:
        set(v.vr_kiu_reticle_size, std::clamp<u32>(u, 30, 150));
        break;
    case S::KiuMarkerSize: // AzaharVR
        set(v.vr_kiu_marker_size, std::clamp<u32>(u, 15, 100));
        break;
    case S::WristSide: // global
        set(v.vr_wrist_side, std::min<u32>(u, 1));
        break;
    case S::KiuOverShoulder: // AzaharFrame kiu133: Camera, both keys
        set(v.vr_kiu_over_shoulder, FrameXr::Kiu::FirstPerson::ViewOverShoulder(r.value));
        set(v.vr_kiu_game_camera, FrameXr::Kiu::FirstPerson::ViewGameCamera(r.value));
        break;
    case S::KiuPitOpacity: // AzaharFrame kiu133
        set(v.vr_kiu_pit_opacity, std::clamp<u32>(u, 20, 100));
        break;
    case S::KiuSnapTurn: // degrees: 30, 45, 60 or 90; anything else Smooth (0)
        set(v.vr_kiu_snap_turn, u == 30 || u == 45 || u == 60 || u == 90 ? u : 0u);
        break;
    case S::AngelsAimIntroShown: // AzaharFrame kiuweap2: a plain global key
        v.vr_angels_aim_intro_shown.SetValue(r.value != 0);
        break;
    case S::CustomTextures: // AzaharFrame texui: from the next start
        set(v.custom_textures, r.value != 0);
        if (g_frame_mods) {
            g_frame_mods->TextureSettingChanged();
        }
        break;
    case S::PreloadTextures:
        set(v.preload_textures, r.value != 0);
        if (g_frame_mods) {
            g_frame_mods->TextureSettingChanged();
        }
        break;
    // AzaharFrame autosave: the game's own values in Per-Game (its file), else the global ones
    case S::Autosave:
        set(v.autosave_enabled, r.value != 0);
        // AzaharFrame advfix: in Per-Game scope the switch is for this game only: say so
        if (r.per_game) {
            const std::string toast =
                Core::Autosave::ScopeToast(r.value != 0, game_title.toStdString());
            LOG_INFO(Frontend, "autosave: toast \"{}\"", toast);
            FrameXr::ShowToastText(toast, FrameXr::ToastTime::Long);
        }
        break;
    case S::AutosaveEvery:
        set(v.autosave_every, Core::Autosave::ClampEvery(u));
        break;
    case S::AutosaveKeep:
        set(v.autosave_keep, Core::Autosave::ClampKeep(u));
        break;
    case S::DsConsoleMode: // AzaharVR: DS and GBA games; from the next start (BootAltGame)
        set(v.ds_console_mode, std::min<u32>(u, 2));
        break;
    case S::DsTouchEnabled:
        set(v.ds_touch_enabled, r.value != 0);
        break;
    case S::DsScreenRotation:
        set(v.ds_screen_rotation, std::min<u32>(u, 2));
        break;
    case S::DsPrimaryScreen: // AzaharVR ds-follow3d: the XR thread reads it every frame
        set(v.ds_primary_screen, std::min<u32>(u, 1));
        break;
    case S::GbaSolarLevel:
        set(v.gba_solar_level, std::min<u32>(u, 10));
        break;
    case S::ScreenGap:
        set(Settings::RunningGraphics().screen_gap, std::min<u32>(u, 20));
        break;
    case S::SecondScreen: // from the next start (BootAltGame)
        set(v.gba_second_screen, std::min<u32>(u, 2));
        break;
    case S::AllowGameEditing:
        if (r.value != 0 && !use_global && UISettings::values.game_editing_warning) {
            // Asked once, for the game's own switch or the global one; Cancel leaves it off
            FrameAsk(QString::fromUtf8(Common::AltCore::kGameEditingTitle),
                     QString::fromUtf8(Common::AltCore::kGameEditingBody),
                     QString::fromUtf8(Common::AltCore::kGameEditingConfirm),
                     QString::fromUtf8(Common::AltCore::kGameEditingCancel),
                     [this, r](bool yes) {
                         if (!yes) {
                             return;
                         }
                         UISettings::values.game_editing_warning = false;
                         config->Save();
                         FrameMenuRequest(r);
                     });
            return;
        }
        set(v.gba_allow_editing, r.value != 0);
        break;
    case S::RotatePages:
        set(v.gba_rotate_pages, r.value != 0);
        break;
    case S::MapRefresh:
        set(v.gba_map_refresh, std::min<u32>(u, 3));
        break;
    case S::LayerDepth:
        set(Settings::RunningGraphics().layer_depth, std::min<u32>(u, Common::LayerDepth::kMaxLevel));
        break;
    case S::Ds3dDepth:
        set(Settings::RunningGraphics().ds_3d_depth, std::min<u32>(u, 100u));
        break;
    case S::InvertDepth:
        set(Settings::RunningGraphics().invert_depth, r.value != 0);
        break;
    case S::DepthEdges:
        set(Settings::RunningGraphics().depth_edges, std::min<u32>(u, 3u));
        break;
    case S::DepthOn:
        set(Settings::RunningGraphics().depth_on, std::min<u32>(u, 2));
        break;
    case S::DepthFollows:
        set(Settings::RunningGraphics().depth_by_slot, r.value != 0);
        break;
    case S::StereoStyle:
        set(Settings::RunningGraphics().stereo_style, std::min<u32>(u, 1u));
        break;
    case S::DominantEye:
        set(Settings::RunningGraphics().dominant_eye, std::min<u32>(u, 2u));
        break;
    case S::DioramaVolume:
        set(Settings::RunningGraphics().diorama_volume, std::min<u32>(u, 3u));
        break;
    case S::DioramaShadows:
        set(Settings::RunningGraphics().diorama_shadows, std::min<u32>(u, 2u));
        break;
    case S::DioramaAutoDepth:
        set(Settings::RunningGraphics().diorama_auto_depth, std::min<u32>(u, 1u)); // Off, By Role
        break;
    case S::HudDepth:
        set(Settings::RunningGraphics().hud_depth,
            static_cast<s32>(VideoCore::HudSpacing::ClampHudDepth(r.value)));
        break;
    case S::Convergence:
        set(Settings::RunningGraphics().convergence,
            static_cast<s32>(VideoCore::HudSpacing::ClampConvergence(r.value)));
        break;
    case S::StereoDebugTint:
        set(Settings::RunningGraphics().stereo_debug_tint, std::min<u32>(u, 3u));
        break;
    case S::Synthetic3d:
        set(v.vr_synthetic_3d, std::min<u32>(u, 2u));
        break;
    case S::CameraZoom:
        set(v.vr_camera_zoom, std::clamp(u, 100u, 160u));
        break;
    case S::CameraPullback:
        set(v.vr_immersive_pullback, static_cast<s32>(std::clamp(r.value, -100, 300)));
        break;
    case S::Shader: {
        auto g = Settings::RunningGraphics();
        set(g.shader, std::min<u32>(u, 8u));
        if (use_global) {
            g.custom_shader.SetGlobal(true);
        }
        break;
    }
    case S::ShaderStrength:
        set(Settings::RunningGraphics().shader_strength, std::min<u32>(u, 100u));
        break;
    case S::CrtCurvature:
        set(Settings::RunningGraphics().crt_curvature, std::min<u32>(u, 100u));
        break;
    case S::ShaderSecondary:
        set(Settings::RunningGraphics().shader_secondary, r.value != 0);
        break;
    case S::SuperResolution:
        set(Settings::RunningGraphics().super_resolution, std::min<u32>(u, 3u));
        break;
    case S::SuperResolutionSharpness:
        set(Settings::RunningGraphics().super_resolution_sharpness, std::min<u32>(u, 100u));
        break;
    case S::MetaSuperResolution:
        set(v.vr_meta_super_resolution, std::min<u32>(u, 2u));
        break;
    case S::FrameGen:
        set(v.vr_frame_gen, std::min<u32>(u, 5u));
        break;
    case S::FrameGenFlow:
        set(v.vr_frame_gen_flow, std::clamp(u, 25u, 100u));
        break;
    case S::EyeTrackedConvergence:
        set(v.vr_eye_tracked_convergence, r.value != 0);
        break;
    case S::HoloWindow:
        set(v.vr_holo_window, r.value != 0);
        break;
    case S::EyeConvergenceSpeed:
        set(v.vr_eye_convergence_speed, std::clamp(u, 5u, 100u));
        break;
    case S::GazeDimSecondary:
        set(v.vr_gaze_dim_secondary, r.value != 0);
        break;
    case S::GazeDimAmount:
        set(v.vr_gaze_dim_amount, std::clamp(u, 0u, 100u));
        break;
    case S::DioramaShader:
        set(Settings::RunningGraphics().diorama_shader, r.value != 0);
        break;
    case S::ColorCorrection:
        set(Settings::RunningGraphics().color_correction, std::min<u32>(u, 2u));
        break;
    case S::GbPalette:
        set(v.gb_palette, std::min<u32>(u, 9u));
        break;
    case S::GbaMapSplit:
        set(v.gba_map_layer_split, r.value != 0);
        break;
    case S::CustomLayers:
        set(v.gba_custom_layers, r.value != 0);
        break;
    case S::LayerBackground1:
        set(v.gba_layer_offset_bg0, static_cast<s32>(std::clamp(r.value, -100, 100)));
        break;
    case S::LayerBackground2:
        set(v.gba_layer_offset_bg1, static_cast<s32>(std::clamp(r.value, -100, 100)));
        break;
    case S::LayerBackground3:
        set(v.gba_layer_offset_bg2, static_cast<s32>(std::clamp(r.value, -100, 100)));
        break;
    case S::LayerBackground4:
        set(v.gba_layer_offset_bg3, static_cast<s32>(std::clamp(r.value, -100, 100)));
        break;
    case S::LayerSprites:
        set(v.gba_layer_offset_sprites, static_cast<s32>(std::clamp(r.value, -100, 100)));
        break;
    }
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) {
        if (r.setting == S::FastForwardSpeed || r.setting == S::FastForwardAudio) {
            ReloadTurbo(); // the core has its own copies
        } else {
            ApplyAltSettings();
        }
    }
#endif
    if (r.setting == S::AutosaveKeep) { // AzaharFrame autosave: lowered: this game's oldest go
        FrameAutosaveKeepChanged();
    } else if (r.setting == S::Autosave) {
        FrameUpdateAutosaveActions();
    }
    if (!per_game_setting) {
        config->Save(); // the global file gets the global values only (WriteGlobalSetting)
        return;
    }
    if (g_frame_game_config_name.empty()) {
        return;
    }
    // The game's own file: reading it (QtConfig's constructor) puts its saved values back into
    // the settings, so the values the menu writes are kept across that. AzaharFrame fixa: one
    // list (frame_xr/per_game_keys.h), put back when `keep` goes out of scope; two keeps made
    // here one by one were never put back (Primary Screen as Panel, In Immersive Modes).
    std::optional<QtConfig> game_config;
    {
        FrameXr::PerGame::KeepMenuKeys keep;
        game_config.emplace(g_frame_game_config_name, QtConfig::ConfigType::PerGameConfig);
    }
    game_config->Save();
    LOG_INFO(Frontend, "xr: in-game menu: saved {}", g_frame_game_config_name);
}
#endif

void GMainWindow::ShowFullscreen() {
#ifdef ENABLE_FRAME_XR
    // AzaharFrame flat3: not in VR, where the window is the in-game menu (it needs its menu bar
    // and the VR size). The setting stays; flat goes Fullscreen again.
    if (FrameXr::VrShowing()) {
        return;
    }
    g_frame_fullscreen = FrameXr::IsStarted();
#endif
    if (ui->action_Single_Window_Mode->isChecked()) {
        UISettings::values.geometry = saveGeometry();
        ui->menubar->hide();
        statusBar()->hide();
#ifdef NEEDS_ROUND_CORNERS_FIX
        WindowCornerManager::instance().blockRoundedCorners(this, true);
#endif
        showFullScreen();
    } else {
        UISettings::values.renderwindow_geometry = render_window->saveGeometry();
#ifdef NEEDS_ROUND_CORNERS_FIX
        WindowCornerManager::instance().blockRoundedCorners(render_window, true);
#endif
        render_window->showFullScreen();
    }
}

void GMainWindow::HideFullscreen() {
#ifdef ENABLE_FRAME_XR
    // AzaharFrame flat3: only a window that is Fullscreen (VR never is): the geometry saved
    // before Fullscreen would undo the VR size.
    if (FrameXr::IsStarted()) {
        if (!WindowFullscreen() && !g_frame_fullscreen) {
            return;
        }
        if (!WindowFullscreen()) {
            // Qt lost the state the window manager kept: Fullscreen again first, so that the
            // window manager is told to leave it.
            QWidget* const window = ui->action_Single_Window_Mode->isChecked()
                                        ? static_cast<QWidget*>(this)
                                        : render_window;
            window->setWindowState(window->windowState() | Qt::WindowFullScreen);
            LOG_INFO(Frontend, "xr: Fullscreen again first, to leave it");
        }
        g_frame_fullscreen = false;
    }
#endif
    if (ui->action_Single_Window_Mode->isChecked()) {
        statusBar()->setVisible(ui->action_Show_Status_Bar->isChecked());
        ui->menubar->show();
#ifdef NEEDS_ROUND_CORNERS_FIX
        WindowCornerManager::instance().blockRoundedCorners(this, false);
#endif
        showNormal();
        restoreGeometry(UISettings::values.geometry);
    } else {
#ifdef NEEDS_ROUND_CORNERS_FIX
        WindowCornerManager::instance().blockRoundedCorners(render_window, false);
#endif
        render_window->showNormal();
        render_window->restoreGeometry(UISettings::values.renderwindow_geometry);
    }
}

void GMainWindow::ToggleWindowMode() {
    if (ui->action_Single_Window_Mode->isChecked()) {
        // Render in the main window...
        UISettings::values.renderwindow_geometry = render_window->saveGeometry();
        ui->horizontalLayout->addWidget(render_window);
        render_window->setFocusPolicy(Qt::StrongFocus);
        if (emulation_running) {
            render_window->setVisible(true);
            render_window->setFocus();
            game_list->hide();
        }

    } else {
        // Render in a separate window...
        ui->horizontalLayout->removeWidget(render_window);
        render_window->setParent(nullptr);
        if (emulation_running) {
            render_window->setVisible(true);
            render_window->restoreGeometry(UISettings::values.renderwindow_geometry);
            game_list->show();
        }
    }
}

void GMainWindow::UpdateSecondaryWindowVisibility() {
    if (!emulation_running) {
        return;
    }
    const auto alt_screens = Layout::GetAltScreens(); // a game with one screen has one window
    if (Settings::values.layout_option.GetValue() == Settings::LayoutOption::SeparateWindows &&
        (!alt_screens || alt_screens->HasBottom())) {
        secondary_window->restoreGeometry(UISettings::values.secondarywindow_geometry);
        secondary_window->show();
    } else {
        UISettings::values.secondarywindow_geometry = secondary_window->saveGeometry();
        secondary_window->hide();
    }
    // make sure focus is on primary window whenever this changes
    if (UISettings::values.single_window_mode.GetValue()) {
        QApplication::setActiveWindow(this);
    } else {
        QApplication::setActiveWindow(render_window);
    }
}

void GMainWindow::ChangeScreenLayout() {
    Settings::LayoutOption new_layout = Settings::LayoutOption::Default;
    if (ui->action_Screen_Layout_Default->isChecked()) {
        new_layout = Settings::LayoutOption::Default;
    } else if (ui->action_Screen_Layout_Single_Screen->isChecked()) {
        new_layout = Settings::LayoutOption::SingleScreen;
    } else if (ui->action_Screen_Layout_Large_Screen->isChecked()) {
        new_layout = Settings::LayoutOption::LargeScreen;
        ui->menu_Small_Screen_Position->setEnabled(true);
    } else if (ui->action_Screen_Layout_Hybrid_Screen->isChecked()) {
        new_layout = Settings::LayoutOption::HybridScreen;
    } else if (ui->action_Screen_Layout_Side_by_Side->isChecked()) {
        new_layout = Settings::LayoutOption::SideScreen;
    } else if (ui->action_Screen_Layout_Separate_Windows->isChecked()) {
        new_layout = Settings::LayoutOption::SeparateWindows;
    } else if (ui->action_Screen_Layout_Custom_Layout->isChecked()) {
        new_layout = Settings::LayoutOption::CustomLayout;
    }

#ifdef ENABLE_FRAME_XR
    // AzaharFrame flat3: in flat the menu sets flat's own layout; the configured one stays for
    // VR. Separate Windows has no second window with XR: the layout stays.
    auto& flat = Settings::frame_flat_layout;
    if (flat.active) {
        if (new_layout != Settings::LayoutOption::SeparateWindows) {
            flat.layout = new_layout;
            if (new_layout != Settings::LayoutOption::SingleScreen) {
                g_frame_flat_before_single = new_layout;
            }
        }
        LogFlatLayout("View menu");
        SyncMenuUISettings();
        system.ApplySettings();
        return;
    }
#endif
    Settings::values.layout_option = new_layout;
    SyncMenuUISettings();
    system.ApplySettings();
    UpdateSecondaryWindowVisibility();
}

void GMainWindow::ChangeSmallScreenPosition() {
    Settings::SmallScreenPosition new_position = Settings::SmallScreenPosition::BottomRight;

    if (ui->action_Small_Screen_TopRight->isChecked()) {
        new_position = Settings::SmallScreenPosition::TopRight;
    } else if (ui->action_Small_Screen_MiddleRight->isChecked()) {
        new_position = Settings::SmallScreenPosition::MiddleRight;
    } else if (ui->action_Small_Screen_BottomRight->isChecked()) {
        new_position = Settings::SmallScreenPosition::BottomRight;
    } else if (ui->action_Small_Screen_TopLeft->isChecked()) {
        new_position = Settings::SmallScreenPosition::TopLeft;
    } else if (ui->action_Small_Screen_MiddleLeft->isChecked()) {
        new_position = Settings::SmallScreenPosition::MiddleLeft;
    } else if (ui->action_Small_Screen_BottomLeft->isChecked()) {
        new_position = Settings::SmallScreenPosition::BottomLeft;
    } else if (ui->action_Small_Screen_Above->isChecked()) {
        new_position = Settings::SmallScreenPosition::AboveLarge;
    } else if (ui->action_Small_Screen_Below->isChecked()) {
        new_position = Settings::SmallScreenPosition::BelowLarge;
    }

    Settings::values.small_screen_position = new_position;
    SyncMenuUISettings();
    system.ApplySettings();
    UpdateSecondaryWindowVisibility();
}

bool GMainWindow::IsTurboEnabled() {
    return turbo_mode_active;
}

void GMainWindow::SetTurboEnabled(bool state) {
    turbo_mode_active = state;
    GMainWindow::ReloadTurbo();
}

void GMainWindow::ReloadTurbo() {
    if (IsTurboEnabled()) {
        Settings::temporary_frame_limit = Settings::values.turbo_limit.GetValue();
        Settings::is_temporary_frame_limit = true;
    } else {
        Settings::is_temporary_frame_limit = false;
    }
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) {
        alt_core_host->SetFastForward(IsTurboEnabled(), Settings::values.turbo_limit.GetValue());
    }
#endif

    UpdateStatusBar();
}

// TODO: This should probably take in something more descriptive than a bool. -OS
void GMainWindow::AdjustSpeedLimit(bool increase) {
    const int SPEED_LIMIT_STEP = 5;
    auto active_limit =
        IsTurboEnabled() ? &Settings::values.turbo_limit : &Settings::values.frame_limit;
    const auto active_limit_value = active_limit->GetValue();

    if (increase) {
        if (active_limit_value < 995) {
            active_limit->SetValue(active_limit_value + SPEED_LIMIT_STEP);
        }
    } else {
        if (active_limit_value > SPEED_LIMIT_STEP) {
            active_limit->SetValue(active_limit_value - SPEED_LIMIT_STEP);
        }
    }

    if (IsTurboEnabled()) {
        ReloadTurbo();
    }

    UpdateStatusBar();
}

void GMainWindow::ToggleScreenLayout() {
    const Settings::LayoutOption new_layout = []() {
        // AzaharFrame flat3: in flat, from flat's own layout.
        const Settings::LayoutOption current_layout = Settings::WindowLayoutOption();
        std::vector<Settings::LayoutOption> layouts_to_cycle =
            Settings::values.layouts_to_cycle.GetValue();
        const auto current_pos =
            distance(layouts_to_cycle.begin(),
                     std::find(layouts_to_cycle.begin(), layouts_to_cycle.end(), current_layout));
        // if the layouts_to_cycle setting has somehow been
        // cleared out, add just default back in
        if (layouts_to_cycle.size() == 0) {
            layouts_to_cycle.push_back(Settings::LayoutOption::Default);
        }
        if (current_pos >= layouts_to_cycle.size() - 1) {
            // either this layout wasn't found or it was last so move to the beginning
            return layouts_to_cycle[0];
        } else {
            return layouts_to_cycle[current_pos + 1];
        }
    }();

#ifdef ENABLE_FRAME_XR
    auto& flat = Settings::frame_flat_layout; // AzaharFrame flat3: as ChangeScreenLayout
    if (flat.active) {
        if (new_layout != Settings::LayoutOption::SeparateWindows) {
            flat.layout = new_layout;
            if (new_layout != Settings::LayoutOption::SingleScreen) {
                g_frame_flat_before_single = new_layout;
            }
        }
        LogFlatLayout("Toggle Screen Layout");
        SyncMenuUISettings();
        system.ApplySettings();
        return;
    }
#endif
    Settings::values.layout_option = new_layout;
    SyncMenuUISettings();
    system.ApplySettings();
    UpdateSecondaryWindowVisibility();
}

void GMainWindow::OnSwapScreens() {
#ifdef ENABLE_FRAME_XR
    if (Settings::frame_flat_layout.active) { // AzaharFrame flat3: flat's own, as above
        Settings::frame_flat_layout.swap = ui->action_Screen_Layout_Swap_Screens->isChecked();
        LogFlatLayout("Swap Screens");
        system.ApplySettings();
        return;
    }
#endif
    Settings::values.swap_screen = ui->action_Screen_Layout_Swap_Screens->isChecked();
    system.ApplySettings();
}

void GMainWindow::OnRotateScreens() {
    Settings::values.upright_screen = ui->action_Screen_Layout_Upright_Screens->isChecked();
    system.ApplySettings();
}

void GMainWindow::TriggerSwapScreens() {
    ui->action_Screen_Layout_Swap_Screens->trigger();
}

void GMainWindow::TriggerRotateScreens() {
    ui->action_Screen_Layout_Upright_Screens->trigger();
}

void GMainWindow::OnSaveState() {
    if (!FrameStatesOn()) {
        return;
    }

    QAction* action = qobject_cast<QAction*>(sender());
    ASSERT(action);

    // AzaharFrame savestate: About Save States the first time
    const u32 slot = action->data().toUInt();
    if (!FrameSaveStateAsk(true, slot)) {
        FrameDoSave(slot);
    }
}

void GMainWindow::OnLoadState() {
    if (!FrameStatesOn()) {
        return;
    }

    QAction* action = qobject_cast<QAction*>(sender());
    ASSERT(action);

    // AzaharFrame savestate: About Save States the first time (in place of Azahar's warning),
    // and Load Anyway for a state from another build
    const u32 slot = action->data().toUInt();
    if (!FrameSaveStateAsk(false, slot)) {
        FrameDoLoad(slot);
    }
}

// ---- AzaharFrame savestate ----

bool GMainWindow::FrameStatesOn() const {
    return AltGameRunning() || system.IsPoweredOn();
}

std::optional<GMainWindow::FrameStates> GMainWindow::FrameRunningStates() const {
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) {
        return FrameStates{alt_core_host->GetRomInfo().title_id, 0, alt_core_host->StatesDir()};
    }
#endif
    u64 title_id{};
    if (!system.IsPoweredOn() ||
        system.GetAppLoader().ReadProgramId(title_id) != Loader::ResultStatus::Success) {
        return std::nullopt;
    }
    return FrameStates{title_id, movie.GetCurrentMovieID(),
                       FileUtil::GetUserPath(FileUtil::UserPath::StatesDir)};
}

bool GMainWindow::FrameSaveStateAsk(bool save, u32 slot) {
    if (UISettings::values.save_state_warning) {
        FrameAsk(QString::fromUtf8(Core::kSaveStatesAboutTitle),
                 QString::fromStdString(Core::SaveStatesAboutBody()),
                 QString::fromUtf8(Core::kSaveStatesAboutButton), {}, [this, save, slot](bool yes) {
                     if (!yes) {
                         return; // closed without Got It: shown again next time
                     }
                     UISettings::values.save_state_warning = false;
                     config->Save();
                     if (!FrameStatesOn() || FrameSaveStateAsk(save, slot)) {
                         return;
                     }
                     if (save) {
                         FrameDoSave(slot);
                     } else {
                         FrameDoLoad(slot);
                     }
                 });
        return true;
    }
    if (save) {
        return false;
    }
    const auto states = FrameRunningStates();
    if (!states) {
        return false;
    }
    // Read from the file's header now (a slot saved over is this build's at once)
    const auto info =
        Core::GetSaveStateInfoIn(states->dir, states->id, states->movie, slot);
    if (info.slot != slot || info.status == Core::SaveStateInfo::ValidationStatus::OK) {
        return false;
    }
    FrameAskLoadAnyway(slot, Core::FrameVersionOf(info.build_name, info.build_version));
    return true;
}

void GMainWindow::FrameDoSave(u32 slot) {
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) {
        alt_core_host->SaveSlot(static_cast<int>(slot));
        newest_slot = slot;
        FrameRefreshSlotsAfterSave(slot);
        return;
    }
#endif
    system.SendSignal(Core::System::Signal::Save, slot);
    system.frame_limiter.AdvanceFrame();
    newest_slot = slot;
    FrameRefreshSlotsAfterSave(slot);
}

void GMainWindow::FrameDoLoad(u32 slot) {
    frame_last_load_slot = slot;
    frame_last_load_autosave.clear(); // AzaharFrame autosave
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) { // AltStateLoaded offers Undo Load
        alt_core_host->LoadSlot(static_cast<int>(slot));
        return;
    }
#endif
    if (!system.SendSignal(Core::System::Signal::Load, slot)) {
        return;
    }
    system.frame_limiter.AdvanceFrame();
    FrameUndoOffered(slot); // AzaharFrame advfix
}

// AzaharFrame advfix: a slot's or an autosave's load saves the moment before to Undo Load's file
// first (the core does, kUndoLoadSlot; the latest load wins): Undo Load in Load State (Qt) and the
// VR menu's snackbar ("Slot 3 Loaded: 10:22"). `slot` < 0: an autosave (its time is
// frame_loaded_autosave_time).
void GMainWindow::FrameUndoOffered(int slot) {
    u64 loaded_time = frame_loaded_autosave_time;
    if (const auto states = FrameRunningStates(); slot >= 0 && states) {
        loaded_time = Core::GetSaveStateInfoIn(states->dir, states->id, states->movie,
                                               static_cast<u32>(slot))
                          .time;
    }
    frame_undo_available = true;
    frame_undo_time = static_cast<u64>(QDateTime::currentSecsSinceEpoch());
    frame_undo_text = Core::Autosave::UndoText(slot, loaded_time);
    FrameUpdateAutosaveActions();
    FramePushAutosaves();
}

// The slot lists (the Load State menu, the in-game menu's grid) again once the state is written:
// the slot then shows this build's state, not dimmed, whatever was there before.
void GMainWindow::FrameRefreshSlotsAfterSave(u32 slot) {
    const auto started = static_cast<u64>(QDateTime::currentSecsSinceEpoch());
    auto* timer = new QTimer(this);
    timer->setInterval(150);
    connect(timer, &QTimer::timeout, this, [this, timer, slot, started, tries = 0]() mutable {
        bool done = !FrameStatesOn();
        if (const auto states = FrameRunningStates()) {
            const auto info =
                Core::GetSaveStateInfoIn(states->dir, states->id, states->movie, slot);
            done = info.slot == slot && info.time + 1 >= started;
        }
        if (done || ++tries >= 40) {
            timer->deleteLater();
            UpdateSaveStates();
            FramePushMenuInfo();
        }
    });
    timer->start();
}

void GMainWindow::FramePushMenuInfo() {
#ifdef ENABLE_FRAME_XR
    if (!FrameStatesOn()) {
        return;
    }
    std::vector<FrameXr::MenuSaveSlot> menu_slots; // "slots" is Qt's
    const auto states = FrameRunningStates();
    if (states) {
        // Each slot's header, read again every time: nothing is kept between refreshes
        for (const auto& state :
             Core::ListSaveStatesIn(states->dir, states->id, states->movie)) {
            const bool other = state.status != Core::SaveStateInfo::ValidationStatus::OK;
            menu_slots.push_back(
                {static_cast<int>(state.slot),
                 other ? Core::SaveStateFromText(
                             Core::FrameVersionOf(state.build_name, state.build_version))
                       : QDateTime::fromSecsSinceEpoch(static_cast<qint64>(state.time))
                             .toString(QStringLiteral("yyyy-MM-dd hh:mm"))
                             .toStdString(),
                 other});
        }
    }
    FrameXr::SetInGameMenuInfo(game_title.toStdString(), menu_slots,
                               states && states->id != 0 && !g_frame_game_config_name.empty());
#ifdef ENABLE_ALT_CORES
    if (g_frame_games) { // AzaharVR: the Games tab
        g_frame_games->Publish();
    }
#endif
#endif
}

#ifdef ENABLE_ALT_CORES
// AzaharVR: the Games tab and what it needs of the window (frame_games.h).
void GMainWindow::FrameMakeGamesTab() {
    FrameGames::Hooks h;
    h.rows = [this] { return game_list->TabRows(); };
    h.played = [this](std::uint64_t key) { return play_time_manager->GetPlayTime(key); };
    h.toggle_favourite = [this](std::uint64_t key) { game_list->ToggleFavorite(key); };
    h.running_path = [this] { return emulation_running ? game_path : QString{}; };
    h.running_title = [this] { return game_title; };
    h.can_save = [this] {
        const auto states = FrameRunningStates();
        return states && states->id != 0;
    };
    h.autosaves = [this, h] { return h.can_save() && Settings::values.autosave_enabled.GetValue(); };
    h.save = [this] { // as g_frame_xr_quick_save, without its toast: the game closes
        UpdateSaveStates();
        if (!FrameSaveStateAsk(true, 0)) {
            ui->action_Quick_Save->trigger();
        }
    };
    h.saved = [this](quint64 since) {
        const auto states = FrameRunningStates();
        if (!states) {
            return false;
        }
        const auto info = Core::GetSaveStateInfoIn(states->dir, states->id, states->movie, 0);
        return info.slot == 0 && info.time + 1 >= since;
    };
    h.save_failures = [this] { return frame_save_failures; };
    h.asking = [this] { return static_cast<bool>(frame_notice_answer); };
    h.ask = [this](const QString& title, const QString& body, const QString& confirm,
                   const QString& cancel, const QString& extra, std::function<void(int)> answer) {
        // As FrameAsk, with a third button; only the open in-game menu asks
        if (frame_notice_answer) {
            std::exchange(frame_notice_answer, {})(0);
        }
        frame_notice_answer = [answer = std::move(answer)](int choice) {
            if (answer) {
                answer(choice);
            }
        };
        FrameXr::SetInGameMenuNotice(title.toStdString(), body.toStdString(), confirm.toStdString(),
                                     cancel.toStdString(), extra.toStdString());
    };
    h.close_menu = [] {
        if (g_frame_xr_set_menu) {
            g_frame_xr_set_menu(false);
        }
    };
    h.boot = [this](const QString& path) { BootGame(path); };
    h.covers_on = [] { return UISettings::values.download_covers.GetValue(); };
    h.covers_dir = FileUtil::GetUserPath(FileUtil::UserPath::UserDir) + "covers/";
    h.confirm = [this](const QString& title, const QString& body, const QString& confirm,
                       const QString& cancel, std::function<void(bool)> answer) {
        FrameAsk(title, body, confirm, cancel, std::move(answer));
    };
    h.online = [] { return Core::Covers::NetworkUp(); };
    h.toast = [this](const QString& text) {
        FrameXr::ShowToastText(text.toStdString(), FrameXr::ToastTime::Long);
        statusBar()->showMessage(text, 5000);
    };
    FrameCoverLogins::MenuHooks m;
    m.open = [] { return g_frame_mirror && g_frame_mirror->MenuOpen(); };
    m.ask = [this](const FrameCoverLogins::MenuHooks::Dialog& d, std::function<void(int)> answer) {
        if (frame_notice_answer) {
            std::exchange(frame_notice_answer, {})(0);
        }
        frame_notice_answer = [this, answer = std::move(answer)](int choice) {
            frame_notice_stays = true;
            answer(choice);
        };
        FrameXr::SetInGameMenuNotice(d.title.toStdString(), d.body.toStdString(),
                                     d.confirm.toStdString(), d.cancel.toStdString(),
                                     d.extra.toStdString(), d.rows);
    };
    m.close = [this] {
        frame_notice_answer = {};
        FrameXr::SetInGameMenuNotice("", "", "", "");
    };
    m.toast = h.toast;
    auto* const logins = new FrameCoverLogins(
        FileUtil::GetUserPath(FileUtil::UserPath::UserDir) + "online/", std::move(m));
    h.cover_logins = &logins->Store();
    g_frame_games = new FrameGames(std::move(h), this);
    logins->setParent(g_frame_games); // it goes after the covers' thread
    const auto push = [logins] {
        FrameXr::SetInGameMenuCoverLogins(logins->RomM(), logins->GridKey());
        if (g_frame_games) {
            g_frame_games->CoverLoginsChanged();
        }
    };
    push();
    connect(logins, &FrameCoverLogins::Changed, g_frame_games, push);
    connect(game_list, &GameList::PopulatingCompleted, g_frame_games,
            [] { g_frame_games->Listed(); });
}
#endif

#if defined(ENABLE_FRAME_XR) && defined(ENABLE_ALT_CORES)
// AzaharVR: covers, from the in-game menu (GameCoverAction in frame_xr.h)
void GMainWindow::FrameCoverCommand(const FrameXr::MenuRequest& r) {
    if (!g_frame_games) {
        return;
    }
    using FrameXr::GameCoverAction;
    using Core::Covers::Art;
    switch (r.command) {
    case FrameXr::MenuCommand::DownloadThumbnails: {
        std::vector<std::string> paths;
        const auto lines = QString::fromStdString(r.text).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString& path : lines) {
            paths.push_back(path.toStdString());
        }
        g_frame_games->DownloadThumbnails(paths);
        return;
    }
    case FrameXr::MenuCommand::CoversRomM:
        FrameCoverLogins::Instance()->PressRomM(nullptr);
        return;
    case FrameXr::MenuCommand::CoversGridKey:
        FrameCoverLogins::Instance()->PressGridKey(nullptr);
        return;
    case FrameXr::MenuCommand::GameCovers:
        UISettings::values.download_covers = r.value != 0;
        config->Save();
        g_frame_games->CoverSettingChanged();
        g_frame_games->Publish();
        return;
    default:
        break;
    }
    switch (static_cast<GameCoverAction>(r.value)) {
    case GameCoverAction::Box:
        return g_frame_games->ChooseCover(r.text, Art::Box);
    case GameCoverAction::Title:
        return g_frame_games->ChooseCover(r.text, Art::Title);
    case GameCoverAction::Snap:
        return g_frame_games->ChooseCover(r.text, Art::Snap);
    case GameCoverAction::None:
        return g_frame_games->NoCover(r.text);
    case GameCoverAction::Reset:
        return g_frame_games->ResetCover(r.text);
    case GameCoverAction::Own:
        break;
    }
    // As Add Folder: Qt's own dialog, in Azahar's window, shown in VR
    g_frame_mirror->SetMenuWindow(true);
    QTimer::singleShot(0, this, [this, path = r.text] {
        const QString file = QFileDialog::getOpenFileName(
            this, QString::fromUtf8(Common::CoverText::kOwnPick), QDir::homePath(),
            QStringLiteral("PNG, JPEG (*.png *.jpg *.jpeg)"), nullptr,
            QFileDialog::DontUseNativeDialog);
        if (g_frame_games) {
            g_frame_games->UseOwnImage(path, file);
        }
        if (g_frame_mirror) {
            g_frame_mirror->SetMenuWindow(false); // back to the menu
        }
    });
}
#endif

void GMainWindow::FrameAskLoadAnyway(u32 slot, const std::string& version) {
    const std::string full = Common::g_build_fullname;
    const std::string ours = Core::FrameVersionOf(full, std::string(Core::kFrameBuildTag) + full);
    FrameAsk(QString::fromStdString(Core::SaveStateMismatchTitle(version, ours)),
             QString::fromStdString(Core::SaveStateMismatchBody(version)),
             QString::fromUtf8(Core::kLoadAnywayButton), tr("Cancel"), [this, slot](bool yes) {
                 if (yes && FrameStatesOn()) {
                     FrameLoadAnyway(slot);
                 }
             });
}

// Load Anyway: the game's save data is copied first (the newest 3 kept), and a marker offers it
// back at the next start unless the session ends cleanly; the core saves the moment before to Undo
// Load's file (AzaharFrame advfix: kUndoLoadSlot, as every load), then loads the state without the
// build check.
void GMainWindow::FrameLoadAnyway(u32 slot) {
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) { // the host copies the battery save first
        frame_last_load_slot = slot;
        frame_last_load_autosave.clear();
        alt_core_host->LoadSlot(static_cast<int>(slot), true);
        return;
    }
#endif
    u64 title_id{};
    if (system.GetAppLoader().ReadProgramId(title_id) != Loader::ResultStatus::Success) {
        return;
    }
    // AzaharFrame autosave: the backup shared with an autosave's Load Anyway
    if (!FrameBackupSaveDataForLoadAnyway(title_id, fmt::format("slot {}", slot))) {
        return;
    }
    frame_last_load_slot = slot;
    frame_last_load_autosave.clear();
    frame_load_anyway_pending = true;
    QTimer::singleShot(3000, this, [this] { frame_load_anyway_pending = false; });
    if (!system.SendSignal(Core::System::Signal::LoadAnyway, slot)) {
        return;
    }
    system.frame_limiter.AdvanceFrame();
    FrameUndoOffered(static_cast<int>(slot)); // AzaharFrame advfix
}

// A question in the in-game menu (VR; it opens the menu if it is closed), else a message box.
// `answer` gets true for `confirm`, false for `cancel` or the menu closed unanswered.
void GMainWindow::FrameAsk(const QString& title, const QString& body, const QString& confirm,
                           const QString& cancel, std::function<void(bool)> answer) {
#ifdef ENABLE_FRAME_XR
    if (FrameXr::VrShowing() && g_frame_mirror && g_frame_xr_set_menu && emulation_running) {
        if (frame_notice_answer) {
            std::exchange(frame_notice_answer, {})(0);
        }
        frame_notice_answer = [answer = std::move(answer)](int choice) {
            if (answer) {
                answer(choice == 1);
            }
        };
        frame_notice_opened_menu = frame_notice_opened_menu || !g_frame_mirror->MenuOpen();
        FrameXr::SetInGameMenuNotice(title.toStdString(), body.toStdString(), confirm.toStdString(),
                                     cancel.toStdString());
        g_frame_xr_set_menu(true);
        return;
    }
#endif
    QMessageBox box(this);
    box.setIcon(QMessageBox::NoIcon);
    box.setWindowTitle(title);
    box.setTextFormat(Qt::RichText);
    box.setText(QStringLiteral("<b>%1</b>").arg(title.toHtmlEscaped()));
    box.setInformativeText(body.toHtmlEscaped());
    QPushButton* yes = box.addButton(confirm, QMessageBox::AcceptRole);
    QPushButton* no = cancel.isEmpty() ? nullptr : box.addButton(cancel, QMessageBox::RejectRole);
    box.setDefaultButton(no ? no : yes); // Load Anyway is never the default
    box.exec();
    if (answer) {
        answer(box.clickedButton() == yes);
    }
}

// AzaharFrame memwarn: Level 1's toast and Level 2's pause and dialog (frame_xr/mem_watch.h).
void GMainWindow::FrameMemoryEvent(int action, u64 used, u64 max) {
    namespace MW = FrameXr::MemWatch;
    if (!emulation_running || (!AltGameRunning() && (!emu_thread || !system.IsPoweredOn()))) {
        return; // only a game is paused or saved; the watch's log has the numbers
    }
    if (static_cast<MW::Action>(action) == MW::Action::Warn) {
        if (frame_memwarn_asking) {
            return;
        }
        const std::string text = MW::WarnText(used, max);
        LOG_INFO(Frontend, "memwarn: shown: {}", text);
#ifdef ENABLE_FRAME_XR
        if (FrameXr::VrShowing() && !(g_frame_mirror && g_frame_mirror->MenuOpen())) {
            FrameXr::ShowToastText(text, FrameXr::ToastTime::Long);
            return;
        }
#endif
        // Flat has no toast: the status bar's message label, as Quick Saved, for 5 s
        if (!message_label_used_for_movie) {
            const QString q = QString::fromStdString(text);
            message_label->setText(q);
            QTimer::singleShot(5000, this, [this, q] {
                if (!message_label_used_for_movie && message_label->text() == q) {
                    message_label->clear();
                }
            });
            if (const QString shots = FrameTestEnv("AZAHARFRAME_TEST_MEMWARN_SHOTS");
                !shots.isEmpty()) {
                QTimer::singleShot(300, this, [this, shots] {
                    statusBar()->grab().save(shots + QStringLiteral("/qt-status-bar-warning.png"));
                });
            }
        }
        return;
    }
    if (frame_memwarn_asking) {
        return;
    }
    frame_memwarn_asking = true;
    // No Save State in this dialog: a save state needs its serialized system more while it is
    // written (about 300 MB for a big game), so at this level it could cross the limit and get
    // Azahar closed in the middle of it. The autosaves wait for the same reason
    // (FrameMemWarn::Critical in FrameAutosaveGates). Saving in the game costs nothing.
    // AzaharFrame savemem: Turn Off Custom Textures, and the advice, only when they hold enough to
    // matter (MW::TexturesMatter); with a few MB of them, or none loaded, it would not help.
    const u64 texture_bytes = !AltGameRunning() && Settings::values.custom_textures.GetValue()
                                  ? system.CustomTexManager().HeldBytesHint()
                                  : 0;
    const bool textures = MW::TexturesMatter(texture_bytes, max);
    frame_memwarn_textures = textures;
    LOG_INFO(Frontend, "memwarn: custom textures hold {} MiB{}", texture_bytes >> 20,
             textures ? "" : ": not worth turning off");
    const MW::PauseText t = MW::MakePauseText(used, max, textures);
    LOG_WARNING(Frontend, "memwarn: paused: {}: {}", t.title, t.body);
    const QString shots = FrameTestEnv("AZAHARFRAME_TEST_MEMWARN_SHOTS");
    const auto test_answer = [this] {
        if (frame_memwarn_answer_test.isEmpty()) {
            return;
        }
        QTimer::singleShot(frame_memwarn_answer_test_ms, this, [this] {
            if (!frame_memwarn_asking) {
                return;
            }
            const QString a = frame_memwarn_answer_test;
            LOG_INFO(Frontend, "memwarn test: answered {}", a.toStdString());
            const int code = a == QStringLiteral("textures") ? kMemoryTextures
                             : a == QStringLiteral("stop")   ? kMemoryStop
                                                             : kMemoryResume;
            if (frame_memwarn_dialog) {
                frame_memwarn_dialog->done(code);
#ifdef ENABLE_FRAME_XR
            } else if (frame_notice_answer) {
                // as the in-game menu's buttons: confirm 1, cancel 0, extra 2
                const bool tex = frame_memwarn_textures; // AzaharFrame savemem: as offered
                FrameNoticeAnswer(code == kMemoryStop       ? 2
                                  : code == kMemoryTextures ? (tex ? 1 : 0)
                                                            : (tex ? 0 : 1));
#endif
            }
        });
    };
#ifdef ENABLE_FRAME_XR
    if (FrameXr::VrShowing() && g_frame_mirror && g_frame_xr_set_menu) {
        // The in-game menu's dialog (as FrameAsk): opening the menu pauses the game. Its buttons:
        // confirm, cancel, then the extra one first: Turn Off Custom Textures, Resume, Stop Game;
        // with custom textures off Resume, Stop Game. The menu closed unanswered resumes.
        if (frame_notice_answer) {
            std::exchange(frame_notice_answer, {})(0);
        }
        frame_notice_answer = [this, textures](int choice) {
            FrameMemoryAnswer(choice == 2               ? kMemoryStop
                              : choice == 1 && textures ? kMemoryTextures
                                                        : kMemoryResume);
        };
        frame_notice_opened_menu = frame_notice_opened_menu || !g_frame_mirror->MenuOpen();
        FrameXr::SetInGameMenuNotice(t.title, t.body, textures ? t.textures : t.resume,
                                     textures ? t.resume : std::string{}, t.stop);
        g_frame_xr_set_menu(true);
        if (!shots.isEmpty()) { // the Qt one too, for the record (not shown in VR)
            QDialog* d = FrameMakeMemoryDialog(this, t);
            d->ensurePolished();
            d->adjustSize();
            d->grab().save(shots + QStringLiteral("/qt-memory-dialog-vr-run.png"));
            d->deleteLater();
        }
        test_answer();
        return;
    }
#endif
#ifdef ENABLE_FRAME_XR // AzaharVR: builds with ENABLE_FRAME_XR off
    const bool running = [this] {
#ifdef ENABLE_ALT_CORES
        if (AltGameRunning()) {
            return !AltGamePaused();
        }
#endif
        return emu_thread->IsRunning() && !system.frame_limiter.IsFrameAdvancing();
    }();
    if (running) {
        OnPauseGame();
        frame_memwarn_resume = true;
    }
    QDialog* d = FrameMakeMemoryDialog(this, t);
    d->setAttribute(Qt::WA_DeleteOnClose);
    frame_memwarn_dialog = d;
    connect(d, &QDialog::finished, this, [this, d](int code) {
        if (frame_memwarn_dialog == d) {
            frame_memwarn_dialog = nullptr;
        }
        if (frame_memwarn_asking) {
            FrameMemoryAnswer(code);
        }
    });
    d->open();
    if (!shots.isEmpty()) {
        QTimer::singleShot(500, this, [this, shots] {
            if (frame_memwarn_dialog) {
                frame_memwarn_dialog->grab().save(shots + QStringLiteral("/qt-memory-dialog.png"));
            }
        });
    }
#endif
    test_answer();
}

void GMainWindow::FrameMemoryAnswer(int choice) {
    if (!frame_memwarn_asking) {
        return;
    }
    frame_memwarn_asking = false;
    const bool resume = std::exchange(frame_memwarn_resume, false);
    if (choice == kMemoryStop) {
        LOG_INFO(Frontend, "memwarn: Stop Game");
        OnStopGame();
        return;
    }
    if (choice == kMemoryTextures) {
        FrameMemoryTexturesOff();
    } else {
        LOG_INFO(Frontend, "memwarn: Resume");
    }
    // In VR the menu closes after the answer and the game goes on; in Qt the dialog paused it
    if (resume && emulation_running &&
        (AltGameRunning() ||
         (emu_thread &&
          (!emu_thread->IsRunning() || system.frame_limiter.IsFrameAdvancing())))) {
        OnResumeGame(false);
        LOG_INFO(Frontend, "memwarn: the game goes on");
    }
}

// Off for this game only: the setting's value now (the game's own when it has one), never the
// config files (QtConfig::SaveUtilityValues writes it as on), back on when the game stops. The
// renderer sees it at its next frame: its surfaces go and CustomTexManager::Unload frees the
// pixel data (RasterizerCache::TickFrame).
void GMainWindow::FrameMemoryTexturesOff() {
    auto& ct = Settings::values.custom_textures;
    if (!ct.GetValue()) {
        return;
    }
    Settings::values.custom_textures_off_for_memory = ct.UsingGlobal() ? 1 : 2;
    ct.SetValue(false);
#ifdef ENABLE_FRAME_XR // AzaharVR: builds with ENABLE_FRAME_XR off
    const u64 before = frame_memwarn ? frame_memwarn->ReadNow().Used() : 0;
    LOG_INFO(Frontend, "memwarn: Turn Off Custom Textures ({} MiB in use)", before >> 20);
    // What it freed, for the log: the renderer's surfaces go after a few frames
    if (frame_memwarn) {
        for (const int s : {2, 6}) {
            QTimer::singleShot(s * 1000, this, [this, before, s] {
                if (frame_memwarn) {
                    const auto now = frame_memwarn->ReadNow();
                    LOG_INFO(Frontend,
                             "memwarn: {} s after Turn Off Custom Textures: {} MiB in use "
                             "(was {} MiB; RAM {} MiB, page cache {} MiB, swap {} MiB)",
                             s, now.Used() >> 20, before >> 20, now.current >> 20, now.cache >> 20,
                             now.swap >> 20);
                }
            });
        }
    }
#endif
}

void GMainWindow::FrameMemoryRestoreTextures() {
    const int off = std::exchange(Settings::values.custom_textures_off_for_memory, 0);
    auto& ct = Settings::values.custom_textures;
    // Only on the layer it was turned off in (the game's own value goes with the game anyway)
    if (off != 0 && (off == 1) == ct.UsingGlobal() && !ct.GetValue()) {
        ct.SetValue(true);
        LOG_INFO(Frontend, "memwarn: custom textures back on for the next game");
    }
}

void GMainWindow::FrameNoticeAnswer(int choice) {
#ifdef ENABLE_FRAME_XR
    FrameXr::SetInGameMenuNotice("", "", "", "");
    auto answer = std::exchange(frame_notice_answer, {});
    const bool opened = std::exchange(frame_notice_opened_menu, false);
    const bool yes = choice != 0;
    frame_notice_stays = false;
    if (answer) {
        answer(choice);
    }
    if (frame_notice_answer) { // the answer asked again (About, then Load Anyway)
        frame_notice_opened_menu = frame_notice_opened_menu || opened;
        return;
    }
    // The answer went on (saved, loaded, stopped the game): the menu closes; Cancel goes back to
    // the menu, unless the question opened it
    if ((yes || opened) && !frame_notice_stays && emulation_running && g_frame_xr_set_menu) {
        g_frame_xr_set_menu(false);
    }
#endif
}

// Reading the state failed partway: the emulated system may be half-restored, so it does not run
// again (the emulation thread stopped at the error); the game stops when this is answered. Nothing
// ran between the backup and the load, so the save data is as it was and the marker goes.
void GMainWindow::FrameSaveStateHalfLoaded() {
    frame_load_anyway_pending = false;
    if (!frame_rescue_root.empty()) {
        Core::SaveBackup::Disarm(frame_rescue_root);
        frame_rescue_root.clear();
    }
    FrameAsk(QString::fromUtf8(Core::kSaveStateNotLoaded),
             tr("The game had to stop. Its save data wasn't changed."), tr("OK"), {},
             [this](bool) {
                 if (emulation_running) {
                     ShutdownGame();
                     FrameCloseWithGame();
                 }
             });
}

// A Load Anyway whose session did not end cleanly (a crash, a fatal error): once, a few seconds
// into the game's next start, Restore Save Data puts back the copy from before it.
void GMainWindow::FrameOfferSaveRescue(u64 title_id) {
    const std::string root =
        Core::SaveBackup::Root(FileUtil::GetUserPath(FileUtil::UserPath::UserDir), title_id);
    if (!Core::SaveBackup::Armed(root)) {
        return;
    }
    QTimer::singleShot(4000, this, [this, root] {
        if (!emulation_running || root == frame_rescue_root || !Core::SaveBackup::Armed(root)) {
            return;
        }
        // AzaharFrame advfix: the question names the backup's time; Restore keeps the save data
        // it replaces (newer progress is never lost)
        const auto armed = Core::SaveBackup::Armed(root);
        const std::string when =
            armed ? Core::SaveBackup::TimeText(armed->backup, QDateTime::currentSecsSinceEpoch())
                  : std::string{};
        FrameAsk(QString::fromStdString(Core::SaveBackup::RestoreQuestion(when)),
                 QString::fromUtf8(Core::SaveBackup::kRestoreBody),
                 QString::fromUtf8(Core::SaveBackup::kRestoreButton),
                 QString::fromUtf8(Core::SaveBackup::kKeepCurrentButton), [this, root](bool yes) {
                     const auto pending = Core::SaveBackup::Armed(root);
                     Core::SaveBackup::Disarm(root); // asked once
                     if (!yes || !pending) {
                         return;
                     }
                     const QString path = game_path;
                     ShutdownGame();
                     std::string kept;
                     const bool restored = Core::SaveBackup::Restore(
                         pending->backup, pending->parts, root,
                         Core::SaveBackup::Stamp(QDateTime::currentSecsSinceEpoch()), &kept);
                     LOG_INFO(Frontend,
                              "savestate: save data {} from {}; the save data it replaced "
                              "kept in {}",
                              restored ? "restored" : "NOT restored", pending->backup,
                              kept.empty() ? std::string("(none)") : kept);
                     BootGame(path);
                     if (!restored) {
                         QTimer::singleShot(3000, this, [this] {
                             FrameAsk(tr("Save Data Not Restored"),
                                      tr("The backup is still in the save-backups folder."),
                                      tr("OK"), {}, {});
                         });
                     }
                 });
    });
}

void GMainWindow::FramePadNavTest(const QString& dir) {
#if defined(ENABLE_FRAME_XR) && defined(HAVE_SDL2)
    const auto wait = [](int ms) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(5);
        }
    };
    SDL_LockJoysticks();
    SDL_VirtualJoystickDesc desc{};
    desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
    desc.naxes = SDL_CONTROLLER_AXIS_MAX;
    desc.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
    const QString kind = FrameTestEnv("AZAHARFRAME_TEST_CONFIGURE_PAD");
    if (kind == QStringLiteral("switch")) {
        desc.vendor_id = 0x057e;
        desc.product_id = 0x2009;
        desc.name = "AzaharFrame Test Pad (Switch Pro)";
    } else if (kind == QStringLiteral("dinput")) {
        desc.vendor_id = 0x0079;
        desc.product_id = 0x0006;
        desc.name = "AzaharFrame Test Pad (DInput)";
    } else {
        desc.vendor_id = 0x045e;
        desc.product_id = 0x028e;
        desc.name = "AzaharFrame Test Pad";
    }
    const int index = SDL_JoystickAttachVirtualEx(&desc);
    SDL_Joystick* js = index >= 0 ? SDL_JoystickOpen(index) : nullptr;
    SDL_UnlockJoysticks();
    LOG_INFO(Frontend, "xr test: nav: pad attached ({})", js ? "yes" : SDL_GetError());
    if (!js) {
        QTimer::singleShot(0, this, &QWidget::close);
        return;
    }
    const auto press = [&](SDL_GameControllerButton b) {
        SDL_JoystickSetVirtualButton(js, b, 1);
        wait(80);
        SDL_JoystickSetVirtualButton(js, b, 0);
        wait(200);
    };
    const auto axis = [&](SDL_GameControllerAxis a, Sint16 v, int ms) {
        SDL_JoystickSetVirtualAxis(js, a, v);
        wait(ms);
        SDL_JoystickSetVirtualAxis(js, a, 0);
        wait(200);
    };
    const auto where = [&](const QString& step) {
        // the focus in the window the pad works in (in VR that is not Qt's active window)
        QWidget* f = QApplication::activePopupWidget()   ? QApplication::focusWidget()
                     : QApplication::activeModalWidget() ? QApplication::activeModalWidget()->focusWidget()
                                                         : QApplication::focusWidget();
        QString what = QStringLiteral("none");
        if (f) {
            what = QString::fromLatin1(f->metaObject()->className());
            if (!f->objectName().isEmpty()) {
                what += QLatin1Char(' ') + f->objectName();
            }
            if (auto* b = qobject_cast<QAbstractButton*>(f)) {
                what += QStringLiteral(" \"") + b->text() + QLatin1Char('"');
                if (b->isCheckable()) {
                    what += b->isChecked() ? QStringLiteral(" on") : QStringLiteral(" off");
                }
            } else if (auto* c = qobject_cast<QComboBox*>(f)) {
                what += QStringLiteral(" \"") + c->currentText() + QLatin1Char('"');
            } else if (auto* l = qobject_cast<QAbstractItemView*>(f); l && l->currentIndex().isValid()) {
                what += QStringLiteral(" \"") + l->currentIndex().data().toString() +
                        QLatin1Char('"');
            }
        }
        QString page;
        if (QWidget* m = QApplication::activeModalWidget()) {
            auto* list = m->findChild<QListWidget*>(QStringLiteral("selectorList"));
            auto* tabs = m->findChild<QTabWidget*>(QStringLiteral("tabWidget"));
            if (list && list->currentItem()) {
                page = list->currentItem()->text();
            }
            if (tabs) {
                page += QStringLiteral(" > ") + tabs->tabText(tabs->currentIndex());
            }
        }
        QWidget* popup = QApplication::activePopupWidget();
        QString bar;
        if (menuBar()->activeAction()) {
            bar = menuBar()->activeAction()->text();
        }
        QString ring = QStringLiteral("hidden");
        for (QWidget* w : QApplication::topLevelWidgets()) {
            if (auto* r = w->findChild<QWidget*>(QStringLiteral("framePadFocusRing"));
                r && r->isVisible() && r->window() == w) {
                const bool around = f && r->geometry().contains(
                                             QRect(f->mapTo(w, QPoint(0, 0)), f->size())
                                                 .intersected(r->geometry())
                                                 .center());
                ring = around ? QStringLiteral("around it")
                              : QStringLiteral("elsewhere (in %1 at %2,%3 %4x%5)")
                                    .arg(QString::fromLatin1(w->metaObject()->className()))
                                    .arg(r->x())
                                    .arg(r->y())
                                    .arg(r->width())
                                    .arg(r->height());
            }
        }
        QWidget* active_window = QApplication::activeWindow();
        what += QStringLiteral(" (active %1)")
                    .arg(active_window ? QString::fromLatin1(active_window->metaObject()->className())
                                       : QStringLiteral("none"));
        LOG_INFO(Frontend, "xr test: nav {}: focus {}; page {}; popup {}; menu bar {}; ring {}",
                 step.toStdString(), what.toStdString(), page.toStdString(),
                 popup ? popup->metaObject()->className() : "none", bar.toStdString(),
                 ring.toStdString());
    };
    wait(1500);
    Settings::SetConfiguringGlobal(true);
    {
        ConfigureDialog d(this, hotkey_registry, system, gl_renderer, physical_devices, true);
        d.setWindowModality(Qt::ApplicationModal);
        d.show();
        d.activateWindow();
        wait(800);
        where(QStringLiteral("open"));
        for (int i = 0; i < 4; i++) {
            press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
            where(QStringLiteral("down %1").arg(i + 1));
        }
        press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        where(QStringLiteral("right"));
        d.grab().save(dir + QStringLiteral("/nav-focus.png"));
        press(SDL_CONTROLLER_BUTTON_A);
        where(QStringLiteral("A"));
        if (QApplication::activePopupWidget()) {
            press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
            where(QStringLiteral("down in the popup"));
            press(SDL_CONTROLLER_BUTTON_B);
            where(QStringLiteral("B closes the popup"));
        }
        for (int i = 0; i < 3; i++) {
            press(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
            where(QStringLiteral("RB %1").arg(i + 1));
        }
        press(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
        where(QStringLiteral("LB"));
        for (int i = 0; i < 12; i++) {
            press(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
            where(QStringLiteral("RB more %1").arg(i + 1));
        }
        // Binding with the pad alone: back to Controls > Gamepads, a chip, A held a moment
        // (as a thumb holds it) and let go, then the pad's X. The chip must say X (not A), and
        // X must not also open a menu. Then the same on the Input page's A binding.
        const auto hold = [&](SDL_GameControllerButton b, int ms) {
            SDL_JoystickSetVirtualButton(js, b, 1);
            wait(ms);
            SDL_JoystickSetVirtualButton(js, b, 0);
            wait(400);
        };
        press(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
        press(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
        where(QStringLiteral("back to the Gamepads page"));
        if (auto* chip = d.findChild<QAbstractButton*>(QStringLiteral("padChip0"))) {
            chip->setFocus(Qt::TabFocusReason);
            const QString before = chip->text();
            hold(SDL_CONTROLLER_BUTTON_A, 250);
            const QString listening = chip->text();
            hold(SDL_CONTROLLER_BUTTON_X, 150);
            wait(800);
            LOG_INFO(Frontend,
                     "xr test: nav pad binding: chip \"{}\", listening \"{}\", after X \"{}\"; "
                     "popup {}",
                     before.toStdString(), listening.toStdString(), chip->text().toStdString(),
                     QApplication::activePopupWidget() ? "OPEN" : "none");
        }
        press(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
        if (auto* bind = d.findChild<QAbstractButton*>(QStringLiteral("buttonA"))) {
            bind->setFocus(Qt::TabFocusReason);
            const QString before = bind->text();
            hold(SDL_CONTROLLER_BUTTON_A, 250);
            const QString listening = bind->text();
            hold(SDL_CONTROLLER_BUTTON_X, 150);
            wait(800);
            LOG_INFO(Frontend,
                     "xr test: nav input binding: A \"{}\", listening \"{}\", after X \"{}\"; "
                     "popup {}",
                     before.toStdString(), listening.toStdString(), bind->text().toStdString(),
                     QApplication::activePopupWidget() ? "OPEN" : "none");
        }
        for (int i = 0; i < 3; i++) {
            press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        }
        where(QStringLiteral("down 3 in the page"));
        const auto scroll = [&]() -> QString {
            for (auto* area : d.findChildren<QAbstractScrollArea*>()) {
                if (area->isVisible() && area->verticalScrollBar()->maximum() > 0) {
                    return QString::fromLatin1(area->metaObject()->className()) +
                           QStringLiteral(" %1/%2")
                        .arg(area->verticalScrollBar()->value())
                        .arg(area->verticalScrollBar()->maximum());
                }
            }
            return QStringLiteral("no scroll");
        };
        LOG_INFO(Frontend, "xr test: nav scroll before: {}", scroll().toStdString());
        axis(SDL_CONTROLLER_AXIS_RIGHTY, 30000, 400);
        LOG_INFO(Frontend, "xr test: nav scroll after the right stick down: {}",
                 scroll().toStdString());
        axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT, 32767, 100);
        LOG_INFO(Frontend, "xr test: nav scroll after LT: {}", scroll().toStdString());
        d.grab().save(dir + QStringLiteral("/nav-configure.png"));
        press(SDL_CONTROLLER_BUTTON_B);
        LOG_INFO(Frontend, "xr test: nav B: Configure {}", d.isVisible() ? "still open" : "closed");
    }
    Settings::SetConfiguringGlobal(false);
    activateWindow();
    wait(500);
    press(SDL_CONTROLLER_BUTTON_BACK);
    where(QStringLiteral("View tapped"));
    press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    where(QStringLiteral("down in the menu"));
    press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    where(QStringLiteral("right: the next menu"));
    grab().save(dir + QStringLiteral("/nav-menu.png"));
    press(SDL_CONTROLLER_BUTTON_B);
    where(QStringLiteral("B"));
    {
        // The pad's keyboard: A on a text field, "1", right, "2", down 3 and right 6 to ".", OK
        QDialog t(this);
        t.setWindowTitle(QStringLiteral("Keyboard Test"));
        auto* field = new QLineEdit(&t);
        (new QVBoxLayout(&t))->addWidget(field);
        t.setWindowModality(Qt::ApplicationModal);
        t.show();
        t.activateWindow();
        field->setFocus(Qt::TabFocusReason);
        wait(600);
        press(SDL_CONTROLLER_BUTTON_A);
        wait(300);
        QWidget* kb = QApplication::activeModalWidget();
        LOG_INFO(Frontend, "xr test: nav keyboard: {}",
                 kb ? kb->objectName().toStdString() : "none");
        press(SDL_CONTROLLER_BUTTON_A);
        press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        press(SDL_CONTROLLER_BUTTON_A);
        for (int i = 0; i < 3; i++) {
            press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        }
        for (int i = 0; i < 6; i++) {
            press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        }
        press(SDL_CONTROLLER_BUTTON_A);
        if (kb && kb->objectName() == QStringLiteral("FramePadKeyboard")) {
            kb->grab().save(dir + QStringLiteral("/nav-keyboard.png"));
            if (auto* box = kb->findChild<QDialogButtonBox*>()) {
                box->button(QDialogButtonBox::Ok)->setFocus(Qt::TabFocusReason);
            }
            press(SDL_CONTROLLER_BUTTON_A);
        }
        wait(300);
        LOG_INFO(Frontend, "xr test: nav keyboard typed: \"{}\"", field->text().toStdString());
        t.reject();
    }
    // With AZAHARFRAME_TEST_PAD_NAV_SWITCH=1 (Flat or VR): Configure open, then the other mode
    if (!FrameTestEnv("AZAHARFRAME_TEST_PAD_NAV_SWITCH").isEmpty() && FrameXr::IsStarted() &&
        g_frame_xr_switch) {
        Settings::SetConfiguringGlobal(true);
        ConfigureDialog d(this, hotkey_registry, system, gl_renderer, physical_devices, true);
        d.setWindowModality(Qt::ApplicationModal);
        d.show();
        d.activateWindow();
        wait(800);
        press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        where(QStringLiteral("before the switch"));
        const bool to_vr = !FrameXr::VrShowing();
        g_frame_xr_switch(to_vr);
        wait(9000);
        LOG_INFO(Frontend, "xr test: nav switch to {}: now {}, Configure {}",
                 to_vr ? "VR" : "Flat", FrameXr::VrShowing() ? "VR" : "Flat",
                 d.isVisible() ? "still open" : "closed");
        press(SDL_CONTROLLER_BUTTON_BACK);
        where(QStringLiteral("View tapped after the switch"));
        press(SDL_CONTROLLER_BUTTON_B);
        where(QStringLiteral("B after the switch"));
        Settings::SetConfiguringGlobal(false);
    }
    SDL_JoystickClose(js);
    QTimer::singleShot(0, this, &QWidget::close);
#else
    (void)dir;
#endif
}

void GMainWindow::OnConfigure() {
    game_list->SetDirectoryWatcherEnabled(false);
    Settings::SetConfiguringGlobal(true);
    ConfigureDialog configureDialog(this, hotkey_registry, system, gl_renderer, physical_devices,
                                    !multiplayer_state->IsHostingPublicRoom());
    connect(&configureDialog, &ConfigureDialog::LanguageChanged, this,
            &GMainWindow::OnLanguageChanged);
    auto old_theme = UISettings::values.theme;
    const int old_input_profile_index = Settings::values.current_input_profile_index;
    const auto old_input_profiles = Settings::values.input_profiles;
    const auto old_touch_from_button_maps = Settings::values.touch_from_button_maps;
#ifdef ENABLE_DISCORD_RPC
    const bool old_discord_presence = UISettings::values.enable_discord_presence.GetValue();
#endif
#if defined(__unix__) && !defined(__ANDROID__)
    const bool old_gamemode = Settings::values.enable_gamemode.GetValue();
#endif
    auto result = configureDialog.exec();
    game_list->SetDirectoryWatcherEnabled(true);
    if (result == QDialog::Accepted) {
        configureDialog.ApplyConfiguration();
        InitializeHotkeys();
        if (UISettings::values.theme != old_theme) {
            UpdateUITheme();
        }
#ifdef ENABLE_DISCORD_RPC
        if (UISettings::values.enable_discord_presence.GetValue() != old_discord_presence) {
            SetDiscordEnabled(UISettings::values.enable_discord_presence.GetValue());
            discord_rpc->Update(system.IsPoweredOn());
        }
#endif
#if defined(__unix__) && !defined(__ANDROID__)
        if (Settings::values.enable_gamemode.GetValue() != old_gamemode) {
            SetGamemodeEnabled(Settings::values.enable_gamemode.GetValue());
        }
#endif
        if (!multiplayer_state->IsHostingPublicRoom())
            multiplayer_state->UpdateCredentials();
        emit UpdateThemedIcons();
        SyncMenuUISettings();
        game_list->RefreshGameDirectory();
        config->Save();
        FrameAutosaveKeepChanged(); // AzaharFrame autosave: Keep lowered: the oldest go
#if defined(ENABLE_FRAME_XR) && defined(ENABLE_ALT_CORES)
        if (g_frame_games) { // AzaharVR: Download Game Covers
            g_frame_games->CoverSettingChanged();
        }
#endif
#ifdef ENABLE_FRAME_XR
        FrameXrPushControls(); // AzaharFrame vrvis
#endif
        if (UISettings::values.hide_mouse && emulation_running) {
            setMouseTracking(true);
            mouse_hide_timer.start();
        } else {
            setMouseTracking(false);
        }
        ReloadTurbo();
        UpdateSecondaryWindowVisibility();
        UpdateBootHomeMenuState();
        UpdateStatusButtons();
    } else {
        Settings::values.input_profiles = old_input_profiles;
        Settings::values.touch_from_button_maps = old_touch_from_button_maps;
        Settings::LoadProfile(old_input_profile_index);
    }
}

void GMainWindow::OnLoadAmiibo() {
    if (!emu_thread || !emu_thread->IsRunning()) [[unlikely]] {
        return;
    }

    Service::SM::ServiceManager& sm = system.ServiceManager();
    auto nfc = sm.GetService<Service::NFC::Module::Interface>("nfc:u");
    if (nfc == nullptr) {
        return;
    }

    std::scoped_lock lock{system.Kernel().GetHLELock()};
    if (nfc->IsTagActive()) {
        QMessageBox::warning(this, tr("Error opening amiibo data file"),
                             tr("A tag is already in use."));
        return;
    }

    if (!nfc->IsSearchingForAmiibos()) {
        QMessageBox::warning(this, tr("Error opening amiibo data file"),
                             tr("Application is not looking for amiibos."));
        return;
    }

    const QString extensions{QStringLiteral("*.bin")};
    const QString file_filter = tr("Amiibo File") + QStringLiteral(" (%1);;").arg(extensions) +
                                tr("All Files") + QStringLiteral(" (*.*)");
    const QString filename = QFileDialog::getOpenFileName(this, tr("Load Amiibo"), {}, file_filter);

    if (filename.isEmpty()) {
        return;
    }

    LoadAmiibo(filename);
}

void GMainWindow::LoadAmiibo(const QString& filename) {
    if (AltGameRunning()) {
        return;
    }
    Service::SM::ServiceManager& sm = system.ServiceManager();
    auto nfc = sm.GetService<Service::NFC::Module::Interface>("nfc:u");
    if (!nfc) [[unlikely]] {
        return;
    }

    std::scoped_lock lock{system.Kernel().GetHLELock()};
    if (!nfc->LoadAmiibo(filename.toStdString())) {
        QMessageBox::warning(this, tr("Error opening amiibo data file"),
                             tr("Unable to open amiibo file \"%1\" for reading.").arg(filename));
        return;
    }

    ui->action_Remove_Amiibo->setEnabled(true);
}

void GMainWindow::OnRemoveAmiibo() {
    Service::SM::ServiceManager& sm = system.ServiceManager();
    auto nfc = sm.GetService<Service::NFC::Module::Interface>("nfc:u");
    if (!nfc) [[unlikely]] {
        return;
    }

    std::scoped_lock lock{system.Kernel().GetHLELock()};
    nfc->RemoveAmiibo();
    ui->action_Remove_Amiibo->setEnabled(false);
}

void GMainWindow::OnOpenCitraFolder() {
    FrameOpenFolder::Open( // AzaharFrame qtfiles
        this, QString::fromStdString(FileUtil::GetUserPath(FileUtil::UserPath::UserDir)),
        tr("User"));
}

void GMainWindow::OnOpenNANDFolder() {
    FrameOpenFolder::Open( // AzaharFrame qtfiles
        this, QString::fromStdString(FileUtil::GetUserPath(FileUtil::UserPath::NANDDir)),
        tr("NAND"));
}

void GMainWindow::OnOpenSDMCFolder() {
    FrameOpenFolder::Open( // AzaharFrame qtfiles
        this, QString::fromStdString(FileUtil::GetUserPath(FileUtil::UserPath::SDMCDir)),
        tr("SDMC"));
}

void GMainWindow::OnToggleFilterBar() {
    game_list->SetFilterVisible(ui->action_Show_Filter_Bar->isChecked());
    if (ui->action_Show_Filter_Bar->isChecked()) {
        game_list->SetFilterFocus();
    } else {
        game_list->ClearFilter();
    }
}

void GMainWindow::OnCreateGraphicsSurfaceViewer() {
    auto graphicsSurfaceViewerWidget =
        new GraphicsSurfaceWidget(system, Pica::g_debug_context, this);
    addDockWidget(Qt::RightDockWidgetArea, graphicsSurfaceViewerWidget);
    // TODO: Maybe graphicsSurfaceViewerWidget->setFloating(true);
    graphicsSurfaceViewerWidget->show();
}

void GMainWindow::OnRecordMovie() {
    MovieRecordDialog dialog(this, system);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    movie_record_on_start = true;
    movie_record_path = dialog.GetPath();
    movie_record_author = dialog.GetAuthor();

    if (emulation_running) { // Restart game
        BootGame(QString(game_path));
    }
    ui->action_Close_Movie->setEnabled(true);
    ui->action_Save_Movie->setEnabled(true);
}

void GMainWindow::OnPlayMovie() {
    MoviePlayDialog dialog(this, game_list, system);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    movie_playback_on_start = true;
    movie_playback_path = dialog.GetMoviePath();
    BootGame(dialog.GetGamePath());

    ui->action_Close_Movie->setEnabled(true);
    ui->action_Save_Movie->setEnabled(false);
}

void GMainWindow::OnCloseMovie() {
    if (movie_record_on_start) {
        QMessageBox::information(this, tr("Record Movie"), tr("Movie recording cancelled."));
        movie_record_on_start = false;
        movie_record_path.clear();
        movie_record_author.clear();
    } else {
        const bool was_running = emu_thread && emu_thread->IsRunning();
        if (was_running) {
            OnPauseGame();
        }

        const bool was_recording = movie.GetPlayMode() == Core::Movie::PlayMode::Recording;
        movie.Shutdown();
        if (was_recording) {
            QMessageBox::information(this, tr("Movie Saved"),
                                     tr("The movie is successfully saved."));
        }

        if (was_running) {
            OnResumeGame(false);
        }
    }

    ui->action_Close_Movie->setEnabled(false);
    ui->action_Save_Movie->setEnabled(false);
}

void GMainWindow::OnSaveMovie() {
    const bool was_running = emu_thread && emu_thread->IsRunning();
    if (was_running) {
        OnPauseGame();
    }

    if (movie.GetPlayMode() == Core::Movie::PlayMode::Recording) {
        movie.SaveMovie();
        QMessageBox::information(this, tr("Movie Saved"), tr("The movie is successfully saved."));
    } else {
        LOG_ERROR(Frontend, "Tried to save movie while movie is not being recorded");
    }

    if (was_running) {
        OnResumeGame(false);
    }
}

void GMainWindow::OnCaptureScreenshot() {
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) {
        AltCaptureScreenshot();
        return;
    }
#endif
    if (!emu_thread) [[unlikely]] {
        return;
    }

    const bool was_running = emu_thread->IsRunning();

    if (was_running || (QMessageBox::question(this, tr("Application will unpause"),
                                              tr("The application will be unpaused, and the next "
                                                 "frame will be captured. Is this okay?"),
                                              QMessageBox::Yes | QMessageBox::No,
                                              QMessageBox::No) == QMessageBox::Yes)) {
        if (was_running) {
            OnPauseGame();
        }
        std::string path = UISettings::values.screenshot_path.GetValue();
        if (path.empty()) { // AzaharVR: none set ("/" before, the standalone headsets' default)
            path = FileUtil::GetUserPath(FileUtil::UserPath::UserDir) + "screenshots";
        }
        if (!FileUtil::IsDirectory(path)) {
            if (!FileUtil::CreateFullPath(path + "/")) { // the last folder needs its slash
                QMessageBox::information(
                    this, tr("Invalid Screenshot Directory"),
                    tr("Cannot create specified screenshot directory. Screenshot "
                       "path is set back to its default value."));
                path = FileUtil::GetUserPath(FileUtil::UserPath::UserDir);
                path.append("screenshots/");
                UISettings::values.screenshot_path = path;
            };
        }

        static QRegularExpression expr(QStringLiteral("[\\/:?\"<>|]"));
        const std::string filename = game_title.remove(expr).toStdString();
        const std::string timestamp = QDateTime::currentDateTime()
                                          .toString(QStringLiteral("dd.MM.yy_hh.mm.ss.z"))
                                          .toStdString();
        path.append(fmt::format("/{}_{}.png", filename, timestamp));
        auto* const screenshot_window =
            secondary_window->HasFocus() ? secondary_window : render_window;
        screenshot_window->CaptureScreenshot(
            UISettings::values.screenshot_resolution_factor.GetValue(),
            QString::fromStdString(path));
        OnResumeGame(false);
    }
}

#ifdef ENABLE_FFMPEG
void GMainWindow::OnDumpVideo() {
    if (ui->action_Dump_Video->isChecked()) {
        OnStartVideoDumping();
    } else {
        OnStopVideoDumping();
    }
}
#endif

void GMainWindow::OnCompressFile() {
    // NOTE: Encrypted files SHOULD NEVER be compressed, otherwise the resulting
    // compressed file will have very poor compression ratios, due to the high
    // entropy caused by encryption. This may cause confusion to the user as they
    // will see the files do not compress well and blame the emulator.
    //
    // This is enforced using the loaders as they already return an error on encryption.

    QStringList filepaths = QFileDialog::getOpenFileNames(
        this, tr("Load 3DS ROM Files"), UISettings::values.roms_path,
        tr("3DS ROM Files") + QStringLiteral(" (*.cci *.cia *.cxi *.3dsx *.3ds);;") +
            tr("All Files") + QStringLiteral(" (*.*)"));

    QString out_path;

    if (filepaths.isEmpty()) {
        return;
    }

    bool single_file = filepaths.size() == 1;
    if (single_file) {
        // If it's a single file, ask the user for the output file.
        auto compress_info = Loader::GetLoaderFileInfo(filepaths[0].toStdString());
        if (!compress_info.is_valid || !compress_info.is_compress_supported) {
            LOG_ERROR(Frontend,
                      "Error compressing file {}, the selected file is not a compatible 3DS ROM "
                      "format or is encrypted or bundled.",
                      filepaths[0].toStdString());
            emit CompressFinished(true, false);
            return;
        }
        if (compress_info.is_compressed) {
            LOG_ERROR(Frontend,
                      "Error compressing file {}, the selected file is already compressed.",
                      filepaths[0].toStdString());
            emit CompressFinished(true, false);
            return;
        }

        QFileInfo fileinfo(filepaths[0]);
        QString final_path = fileinfo.path() + QStringLiteral(DIR_SEP) +
                             fileinfo.completeBaseName() + QStringLiteral(".") +
                             QString::fromStdString(compress_info.recommended_compressed_extension);

        QString out_filter =
            tr("3DS Compressed ROM File") + QStringLiteral(" (*.%1)").arg(QString::fromStdString(
                                                compress_info.recommended_compressed_extension));
        out_path = QFileDialog::getSaveFileName(this, tr("Save 3DS Compressed ROM File"),
                                                final_path, out_filter);
        if (out_path.isEmpty()) {
            return;
        }
    } else {
        // Otherwise, ask the user the directory to output the files.
        out_path = QFileDialog::getExistingDirectory(
            this, tr("Select Output 3DS Compressed ROM Folder"), UISettings::values.roms_path,
            QFileDialog::ShowDirsOnly);
        if (out_path.isEmpty()) {
            return;
        }
    }

    (void)QtConcurrent::run([this, filepaths, out_path] {
        bool single_file = filepaths.size() == 1;
        QString out_filepath;
        bool total_success = true;

        for (const QString& filepath : filepaths) {

            std::string in_path = filepath.toStdString();

            // Identify file type
            auto compress_info = Loader::GetLoaderFileInfo(filepath.toStdString());
            if (!compress_info.is_valid || !compress_info.is_compress_supported) {
                LOG_ERROR(
                    Frontend,
                    "Error decompressing file {}, the selected file is not a compatible 3DS ROM "
                    "format or is encrypted or bundled.",
                    in_path);
                total_success = false;
                continue;
            }
            if (compress_info.is_compressed) {
                LOG_ERROR(Frontend,
                          "Error compressing file {}, the selected file is already compressed.",
                          in_path);
                total_success = false;
                continue;
            }

            if (single_file) {
                out_filepath = out_path;
            } else {
                QFileInfo fileinfo(filepath);
                out_filepath =
                    out_path + QStringLiteral(DIR_SEP) + fileinfo.completeBaseName() +
                    QStringLiteral(".") +
                    QString::fromStdString(compress_info.recommended_compressed_extension);
            }

            std::string out_path = out_filepath.toStdString();

            emit UpdateProgress(0, 0);

            const auto progress = [&](std::size_t written, std::size_t total) {
                emit UpdateProgress(written, total);
            };
            bool success =
                FileUtil::CompressZ3DSFile(in_path, out_path, compress_info.underlying_magic,
                                           compress_info.default_compress_frame_size, progress,
                                           compress_info.default_metadata);
            if (!success) {
                total_success = false;
                FileUtil::Delete(out_path);
            }
        }

        emit CompressFinished(true, total_success);
    });
}

void GMainWindow::OnDecompressFile() {

    QStringList filepaths = QFileDialog::getOpenFileNames(
        this, tr("Load 3DS Compressed ROM Files"), UISettings::values.roms_path,
        tr("3DS Compressed ROM Files") + QStringLiteral(" (*.z3dsx *.zcci *.zcia *.zcxi)") +
            QStringLiteral(";;") + tr("All Files") + QStringLiteral(" (*.*)"));

    QString out_path;

    if (filepaths.isEmpty()) {
        return;
    }

    bool single_file = filepaths.size() == 1;
    if (single_file) {
        // If it's a single file, ask the user for the output file.
        auto compress_info = Loader::GetLoaderFileInfo(filepaths[0].toStdString());
        if (!compress_info.is_valid || !compress_info.is_compress_supported) {
            LOG_ERROR(Frontend,
                      "Error decompressing file {}, the selected file is not a compatible 3DS ROM "
                      "format.",
                      filepaths[0].toStdString());
            emit CompressFinished(false, false);
            return;
        }
        if (!compress_info.is_compressed) {
            LOG_ERROR(Frontend,
                      "Error decompressing file {}, the selected file is already decompressed",
                      filepaths[0].toStdString());
            emit CompressFinished(false, false);
            return;
        }

        QFileInfo fileinfo(filepaths[0]);
        QString final_path = fileinfo.path() + QStringLiteral(DIR_SEP) +
                             fileinfo.completeBaseName() + QStringLiteral(".") +
                             QString::fromStdString(compress_info.recommended_plain_extension);

        QString out_filter = tr("3DS ROM File") +
                             QStringLiteral(" (*.%1)").arg(
                                 QString::fromStdString(compress_info.recommended_plain_extension));
        out_path =
            QFileDialog::getSaveFileName(this, tr("Save 3DS ROM File"), final_path, out_filter);
        if (out_path.isEmpty()) {
            return;
        }
    } else {
        // Otherwise, ask the user the directory to output the files.
        out_path = QFileDialog::getExistingDirectory(this, tr("Select Output 3DS ROM Folder"),
                                                     UISettings::values.roms_path,
                                                     QFileDialog::ShowDirsOnly);
        if (out_path.isEmpty()) {
            return;
        }
    }

    (void)QtConcurrent::run([this, filepaths, out_path] {
        bool single_file = filepaths.size() == 1;
        QString out_filepath;
        bool total_success = true;

        for (const QString& filepath : filepaths) {

            std::string in_path = filepath.toStdString();

            // Identify file type
            auto compress_info = Loader::GetLoaderFileInfo(filepath.toStdString());
            if (!compress_info.is_valid || !compress_info.is_compress_supported) {
                LOG_ERROR(
                    Frontend,
                    "Error decompressing file {}, the selected file is not a compatible 3DS ROM "
                    "format.",
                    in_path);
                total_success = false;
                continue;
            }
            if (!compress_info.is_compressed) {
                LOG_ERROR(Frontend,
                          "Error decompressing file {}, the selected file is already decompressed.",
                          in_path);
                total_success = false;
                continue;
            }

            if (single_file) {
                out_filepath = out_path;
            } else {
                QFileInfo fileinfo(filepath);
                out_filepath = out_path + QStringLiteral(DIR_SEP) + fileinfo.completeBaseName() +
                               QStringLiteral(".") +
                               QString::fromStdString(compress_info.recommended_plain_extension);
            }

            std::string out_path = out_filepath.toStdString();

            emit UpdateProgress(0, 0);

            const auto progress = [&](std::size_t written, std::size_t total) {
                emit UpdateProgress(written, total);
            };

            // TODO(PabloMK7): What should we do with the metadata?
            bool success = FileUtil::DeCompressZ3DSFile(in_path, out_path, progress);
            if (!success) {
                total_success = false;
                FileUtil::Delete(out_path);
            }
        }

        emit CompressFinished(false, total_success);
    });
}

void GMainWindow::OnCreateBundle() {
    QString filepath = QFileDialog::getOpenFileName(
        this, tr("Load Main 3DS ROM File"), UISettings::values.roms_path,
        tr("3DS ROM Files") + QStringLiteral(" (*.cci *.cia *.cxi *.zcci *.zcia *.zcxi *.3ds);;") +
            tr("All Files") + QStringLiteral(" (*.*)"));

    if (filepath.isEmpty()) {
        return;
    }

    std::string in_path = filepath.toStdString();

    auto file_info = Loader::GetLoaderFileInfo(filepath.toStdString());
    if (!file_info.is_valid || !file_info.is_bundle_supported) {
        LOG_ERROR(Frontend,
                  "Error bundling file {}, the selected file is not a compatible 3DS ROM "
                  "format.",
                  in_path);
        emit BundleFinished(true, false);
        return;
    }
    if (file_info.is_bundled) {
        LOG_ERROR(Frontend, "Error bundling file {}, the selected file is already bundled.",
                  in_path);
        emit BundleFinished(true, false);
        return;
    }

    QFileInfo fileinfo(filepath);
    QString final_path = fileinfo.path() + QStringLiteral(DIR_SEP) + fileinfo.completeBaseName() +
                         QStringLiteral(".") +
                         QString::fromStdString(file_info.recommended_bundle_extension);

    QString out_filter = tr("3DS Bundle ROM File") +
                         QStringLiteral(" (*.%1)").arg(
                             QString::fromStdString(file_info.recommended_bundle_extension));

    QString out_path = QFileDialog::getSaveFileName(this, tr("Select Output 3DS Bundled ROM File"),
                                                    final_path, out_filter);
    if (out_path.isEmpty()) {
        return;
    }

    QStringList depends =
        QFileDialog::getOpenFileNames(this, tr("Load CIA File Dependencies"), QString(),
                                      tr("3DS CIA Files") + QStringLiteral(" (*.cia *.zcia);;") +
                                          tr("All Files") + QStringLiteral(" (*.*)"));

    if (depends.isEmpty()) {
        return;
    }

    std::vector<std::string> depends_vector;

    for (const QString& dep : depends) {

        std::string dep_path = dep.toStdString();

        // Identify file type
        auto dep_file_info = Loader::GetLoaderFileInfo(dep_path);
        if (!dep_file_info.is_valid || !dep_file_info.is_bundle_supported ||
            dep_file_info.is_bundled ||
            dep_file_info.underlying_magic != std::array<u8, 4>({'C', 'I', 'A', '\0'})) {
            LOG_ERROR(Frontend,
                      "Error processing dependency file {}, the selected file is not a compatible "
                      "CIA file.",
                      dep_path);
            emit BundleFinished(true, false);
            return;
        }

        depends_vector.push_back(dep_path);
    }

    emit UpdateProgress(0, 0);

    (void)QtConcurrent::run([this, out_path, in_path, depends_vector] {
        const auto progress = [&](std::size_t written, std::size_t total) {
            emit UpdateProgress(written, total);
        };

        [[maybe_unused]] auto result =
            Loader::CreateBundleFile(out_path.toStdString(), in_path, depends_vector, progress);
        emit BundleFinished(true, result == Loader::ResultStatus::Success);
    });
}

void GMainWindow::OnExtractBundle() {
    QString filepath = QFileDialog::getOpenFileName(
        this, tr("Select 3DS Bundle File"), UISettings::values.roms_path,
        tr("3DS Bundle Files") + QStringLiteral(" (*.bcci *.bcia *.bcxi);;") + tr("All Files") +
            QStringLiteral(" (*.*)"));

    if (filepath.isEmpty()) {
        return;
    }

    auto file_info = Loader::GetLoaderFileInfo(filepath.toStdString());
    if (!file_info.is_valid || !file_info.is_bundle_supported) {
        LOG_ERROR(Frontend,
                  "Error extracting file {}, the selected file is not a compatible 3DS ROM "
                  "format.",
                  filepath.toStdString());
        emit BundleFinished(false, false);
        return;
    }
    if (!file_info.is_bundled) {
        LOG_ERROR(Frontend, "Error extracting file {}, the selected file is not bundled.",
                  filepath.toStdString());
        emit BundleFinished(false, false);
        return;
    }

    QString outputFolder = QFileDialog::getExistingDirectory(this, tr("Select output folder"));
    if (outputFolder.isEmpty()) {
        return;
    }

    emit UpdateProgress(0, 0);

    (void)QtConcurrent::run([this, outputFolder, filepath] {
        const auto progress = [&](std::size_t written, std::size_t total) {
            emit UpdateProgress(written, total);
        };

        emit BundleFinished(false,
                            FileUtil::TarArchive::ExtractTarFile(outputFolder.toStdString(),
                                                                 filepath.toStdString(), progress));
    });
}

#ifdef ENABLE_FFMPEG
void GMainWindow::OnStartVideoDumping() {
    if (AltGameRunning()) { // the 3DS renderer makes the video
        ui->action_Dump_Video->setChecked(false);
        return;
    }
    if (Settings::values.graphics_api.GetValue() == Settings::GraphicsAPI::Vulkan) {
        QMessageBox::critical(
            this, FrameAppName(),
            tr("Video dumping is not yet supported when using the Vulkan renderer.")
#ifdef __APPLE__
                + QStringLiteral("\n") +
                tr("Because of this, using video dumping on macOS is not currently possible.")
#endif
        );
        ui->action_Dump_Video->setChecked(false);
        return;
    }

    if (Settings::values.graphics_api.GetValue() == Settings::GraphicsAPI::Software) {
        QMessageBox::critical(
            this, FrameAppName(),
            tr("Video dumping is not yet supported when using the Software renderer."));
        ui->action_Dump_Video->setChecked(false);
        return;
    }

    DumpingDialog dialog(this, system);
    if (dialog.exec() != QDialog::DialogCode::Accepted) {
        ui->action_Dump_Video->setChecked(false);
        return;
    }
    const auto path = dialog.GetFilePath();
    if (emulation_running) {
        StartVideoDumping(path);
    } else {
        video_dumping_on_start = true;
        video_dumping_path = path;
    }
}

void GMainWindow::StartVideoDumping(const QString& path) {
    auto& renderer = system.GPU().Renderer();
    const auto layout{Layout::FrameLayoutFromResolutionScale(renderer.GetResolutionScaleFactor())};

    auto dumper = std::make_shared<VideoDumper::FFmpegBackend>(renderer);
    if (dumper->StartDumping(path.toStdString(), layout)) {
        system.RegisterVideoDumper(dumper);
    } else {
        QMessageBox::critical(
            this, FrameAppName(),
            tr("Could not start video dumping.<br>Please ensure that the video encoder is "
               "configured correctly.<br>Refer to the log for details."));
        ui->action_Dump_Video->setChecked(false);
    }
}

void GMainWindow::OnStopVideoDumping() {
    ui->action_Dump_Video->setChecked(false);

    if (video_dumping_on_start) {
        video_dumping_on_start = false;
        video_dumping_path.clear();
    } else {
        auto dumper = system.GetVideoDumper();
        if (!dumper || !dumper->IsDumping()) {
            return;
        }

        game_paused_for_dumping = emu_thread->IsRunning();
        OnPauseGame();

        auto future = QtConcurrent::run([dumper] { dumper->StopDumping(); });
        auto* future_watcher = new QFutureWatcher<void>(this);
        connect(future_watcher, &QFutureWatcher<void>::finished, this, [this] {
            if (game_shutdown_delayed) {
                game_shutdown_delayed = false;
                ShutdownGame();
                FrameCloseWithGame();
            } else if (game_paused_for_dumping) {
                game_paused_for_dumping = false;
                OnResumeGame(false);
            }
        });
        future_watcher->setFuture(future);
    }
}
#endif

void GMainWindow::UpdateStatusBar() {
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) {
        UpdateAltStatusBar();
        return;
    }
#endif
    if (!emu_thread) [[unlikely]] {
        status_bar_update_timer.stop();
        return;
    }

    // Update movie status
    const u64 current = movie.GetCurrentInputIndex();
    const u64 total = movie.GetTotalInputCount();
    const auto play_mode = movie.GetPlayMode();
    if (play_mode == Core::Movie::PlayMode::Recording) {
        message_label->setText(tr("Recording %1").arg(current));
        message_label_used_for_movie = true;
        ui->action_Save_Movie->setEnabled(true);
    } else if (play_mode == Core::Movie::PlayMode::Playing) {
        message_label->setText(tr("Playing %1 / %2").arg(current).arg(total));
        message_label_used_for_movie = true;
        ui->action_Save_Movie->setEnabled(false);
    } else if (play_mode == Core::Movie::PlayMode::MovieFinished) {
        message_label->setText(tr("Movie Finished"));
        message_label_used_for_movie = true;
        ui->action_Save_Movie->setEnabled(false);
    } else if (message_label_used_for_movie) { // Clear the label if movie was just closed
        message_label->setText(QString{});
        message_label_used_for_movie = false;
        ui->action_Save_Movie->setEnabled(false);
    }

    auto results = system.GetAndResetPerfStats();
#ifdef ENABLE_FRAME_XR // AzaharFrame vrvis: the same numbers for the stats panel in VR
    if (FrameXr::IsStarted()) {
        FrameXr::EmuStats xr_stats;
        xr_stats.game_fps = results.game_fps;
        xr_stats.emulation_speed = results.emulation_speed;
        xr_stats.frame_ms = results.time_vblank_interval * 1000.0;
        xr_stats.frame_peak_ms = results.frametime_peak * 1000.0;
        xr_stats.slow_frames = results.slow_frames;
        FrameXr::SetEmuStats(xr_stats);
    }
#endif

    if (show_artic_label) {
        const bool do_mb = results.artic_transmitted >= (1000.0 * 1000.0);
        const double value = do_mb ? (results.artic_transmitted / (1000.0 * 1000.0))
                                   : (results.artic_transmitted / 1000.0);
        static const std::array<std::pair<Core::PerfStats::PerfArticEventBits, QString>, 5>
            perf_events = {
                std::make_pair(Core::PerfStats::PerfArticEventBits::ARTIC_SHARED_EXT_DATA,
                               tr("(Accessing SharedExtData)")),
                std::make_pair(Core::PerfStats::PerfArticEventBits::ARTIC_SYSTEM_SAVE_DATA,
                               tr("(Accessing SystemSaveData)")),
                std::make_pair(Core::PerfStats::PerfArticEventBits::ARTIC_BOSS_EXT_DATA,
                               tr("(Accessing BossExtData)")),
                std::make_pair(Core::PerfStats::PerfArticEventBits::ARTIC_EXT_DATA,
                               tr("(Accessing ExtData)")),
                std::make_pair(Core::PerfStats::PerfArticEventBits::ARTIC_SAVE_DATA,
                               tr("(Accessing SaveData)")),
            };

        const QString unit = do_mb ? QStringLiteral("MB/s") : QStringLiteral("KB/s");
        QString event{};
        for (auto p : perf_events) {
            if (results.artic_events.Get(p.first)) {
                event = QString::fromStdString(" ") + p.second;
                break;
            }
        }

        static const std::array label_color = {QStringLiteral(""), QStringLiteral("#eed202"),
                                               QStringLiteral("#ff3333")};

        int style_index;

        if (value > 200.0) {
            style_index = 2;
        } else if (value > 125.0) {
            style_index = 1;
        } else {
            style_index = 0;
        }

        QString style_sheet;
        if (!label_color[style_index].isEmpty()) {
            style_sheet = QStringLiteral("QLabel { color: %0; }").arg(label_color[style_index]);
        }

        artic_traffic_label->setText(
            tr("Artic Traffic: %1 %2%3").arg(value, 0, 'f', 0).arg(unit).arg(event));
        artic_traffic_label->setStyleSheet(style_sheet);
    }

    if (Settings::GetFrameLimit() == 0) {
        emu_speed_label->setText(tr("Speed: %1%").arg(results.emulation_speed * 100.0, 0, 'f', 0));
    } else {
        emu_speed_label->setText(tr("Speed: %1% / %2%")
                                     .arg(results.emulation_speed * 100.0, 0, 'f', 0)
                                     .arg(Settings::GetFrameLimit()));
    }
    game_fps_label->setText(tr("App: %1 FPS").arg(results.game_fps, 0, 'f', 0));
    if (UISettings::values.show_advanced_frametime_info) {
        emu_frametime_label->setText(
            tr("Frame: %1 ms (GPU: [CMD: %2 ms, SWP: %3 ms], IPC: %4 ms, SVC: %5 ms, Rem: %6 ms)")
                .arg(results.time_vblank_interval * 1000.0, 2, 'f', 2)
                .arg(results.time_gpu * 1000.0, 2, 'f', 2)
                .arg(results.time_swap * 1000.0, 2, 'f', 2)
                .arg(results.time_hle_ipc * 1000.0, 2, 'f', 2)
                .arg(results.time_hle_svc * 1000.0, 2, 'f', 2)
                .arg(results.time_remaining * 1000.0, 2, 'f', 2));
    } else {
        emu_frametime_label->setText(
            tr("Frame: %1 ms").arg(results.time_vblank_interval * 1000.0, 2, 'f', 2));
    }

    if (show_artic_label) {
        artic_traffic_label->setVisible(true);
    }
    emu_speed_label->setVisible(true);
    game_fps_label->setVisible(true);
    emu_frametime_label->setVisible(true);
}

void GMainWindow::UpdateBootHomeMenuState() {
    const auto current_region = Settings::values.region_value.GetValue();
    for (u32 region = 0; region < Core::NUM_SYSTEM_TITLE_REGIONS; region++) {
        const auto path = Core::GetHomeMenuNcchPath(region);
        ui->menu_Boot_Home_Menu->actions().at(region)->setEnabled(
            (current_region == Settings::REGION_VALUE_AUTO_SELECT ||
             current_region == static_cast<int>(region)) &&
            !path.empty() && FileUtil::Exists(path));
    }
}

void GMainWindow::HideMouseCursor() {
    if ((!emu_thread && !AltGameRunning()) || !UISettings::values.hide_mouse.GetValue()) {
        mouse_hide_timer.stop();
        ShowMouseCursor();
        return;
    }
    render_window->setCursor(QCursor(Qt::BlankCursor));
    secondary_window->setCursor(QCursor(Qt::BlankCursor));
    if (UISettings::values.single_window_mode.GetValue()) {
        setCursor(QCursor(Qt::BlankCursor));
    }
}

void GMainWindow::ShowMouseCursor() {
    unsetCursor();
    render_window->unsetCursor();
    secondary_window->unsetCursor();
    if ((emu_thread || AltGameRunning()) && UISettings::values.hide_mouse) {
        mouse_hide_timer.start();
    }
}

void GMainWindow::OnMute() {
    Settings::values.audio_muted = !Settings::values.audio_muted;
    UpdateVolumeUI();
}

void GMainWindow::OnDecreaseVolume() {
    Settings::values.audio_muted = false;
    const auto current_volume =
        static_cast<s32>(Settings::values.volume.GetValue() * volume_slider->maximum());
    int step = 5;
    if (current_volume <= 30) {
        step = 2;
    }
    if (current_volume <= 6) {
        step = 1;
    }
    const auto value =
        static_cast<float>(std::max(current_volume - step, 0)) / volume_slider->maximum();
    Settings::values.volume.SetValue(value);
    UpdateVolumeUI();
}

void GMainWindow::OnIncreaseVolume() {
    Settings::values.audio_muted = false;
    const auto current_volume =
        static_cast<s32>(Settings::values.volume.GetValue() * volume_slider->maximum());
    int step = 5;
    if (current_volume < 30) {
        step = 2;
    }
    if (current_volume < 6) {
        step = 1;
    }
    const auto value = static_cast<float>(current_volume + step) / volume_slider->maximum();
    Settings::values.volume.SetValue(value);
    UpdateVolumeUI();
}

void GMainWindow::UpdateVolumeUI() {
    const auto volume_value =
        static_cast<int>(Settings::values.volume.GetValue() * volume_slider->maximum());
    volume_slider->setValue(volume_value);
    if (Settings::values.audio_muted) {
        volume_button->setChecked(false);
        volume_button->setText(tr("VOLUME: MUTE"));
    } else {
        volume_button->setChecked(true);
        volume_button->setText(tr("VOLUME: %1%", "Volume percentage (e.g. 50%)").arg(volume_value));
    }
}

void GMainWindow::UpdateAPIIndicator(bool update) {
    static std::array graphics_apis = {QStringLiteral("SOFTWARE"), QStringLiteral("OPENGL"),
                                       QStringLiteral("VULKAN")};

    static std::array graphics_api_colors = {QStringLiteral("#3ae400"), QStringLiteral("#00ccdd"),
                                             QStringLiteral("#91242a")};

    u32 api_index = static_cast<u32>(Settings::values.graphics_api.GetValue());
    if (update) {
        api_index = (api_index + 1) % graphics_apis.size();
        // Skip past any disabled renderers.
#ifndef ENABLE_SOFTWARE_RENDERER
        if (api_index == static_cast<u32>(Settings::GraphicsAPI::Software)) {
            api_index = (api_index + 1) % graphics_apis.size();
        }
#endif
#ifndef ENABLE_OPENGL
        if (api_index == static_cast<u32>(Settings::GraphicsAPI::OpenGL)) {
            api_index = (api_index + 1) % graphics_apis.size();
        }
#endif
#ifndef ENABLE_VULKAN
        if (api_index == static_cast<u32>(Settings::GraphicsAPI::Vulkan)) {
            api_index = (api_index + 1) % graphics_apis.size();
        }
#else
        if (physical_devices.empty()) {
            if (api_index == static_cast<u32>(Settings::GraphicsAPI::Vulkan)) {
                api_index = (api_index + 1) % graphics_apis.size();
            }
        }
#endif
        Settings::values.graphics_api = static_cast<Settings::GraphicsAPI>(api_index);
    }

    const QString style_sheet = QStringLiteral("QPushButton { font-weight: bold; color: %0; }")
                                    .arg(graphics_api_colors[api_index]);

    graphics_api_button->setText(graphics_apis[api_index]);
    graphics_api_button->setStyleSheet(style_sheet);
}

void GMainWindow::UpdateStatusButtons() {
    UpdateAPIIndicator();
    UpdateVolumeUI();
#ifdef ENABLE_FRAME_XR
    UpdateFrameSbsButton();
#endif
}

void GMainWindow::OnMouseActivity() {
    ShowMouseCursor();
}

void GMainWindow::mouseMoveEvent([[maybe_unused]] QMouseEvent* event) {
    OnMouseActivity();
}

void GMainWindow::mousePressEvent([[maybe_unused]] QMouseEvent* event) {
    OnMouseActivity();
}

void GMainWindow::mouseReleaseEvent([[maybe_unused]] QMouseEvent* event) {
    OnMouseActivity();
}

void GMainWindow::showEvent(QShowEvent* event) {
    // AzaharVR: a window restored from minimized gets one too (spontaneous), and each one scans
    // the folders again; logged, to see how often that happens around a PC VR freeze
    LOG_INFO(Frontend, "main window shown ({}): the game list is scanned again",
             event->spontaneous() ? "by the system" : "by Azahar");
    game_list->LoadCompatibilityList();
    game_list->PopulateAsync(UISettings::values.game_dirs);
}

bool GMainWindow::ShowExceptionDialog(Core::System::ResultStatus result,
                                      const std::string& details) {
    QDialog dialog(this);
    dialog.setWindowTitle(result == Core::System::ResultStatus::ErrorCoreExceptionRaised
                              ? tr("An exception occurred")
                              : tr("An invalid memory access occurred"));

    dialog.setMinimumSize(600, 500);

    auto* layout = new QVBoxLayout(&dialog);

    auto* label = new QLabel(
        result == Core::System::ResultStatus::ErrorCoreExceptionRaised
            ? tr("An exception occurred while executing the emulated application.")
            : tr("An invalid memory access occurred while executing the emulated application."));

    layout->addWidget(label);

    auto* textEdit = new QPlainTextEdit();
    textEdit->setPlainText(QString::fromStdString(details));
    textEdit->setReadOnly(true);
    QFont monoFont(QStringLiteral("Monospace"));
    monoFont.setStyleHint(QFont::TypeWriter);
    monoFont.setPointSize(10);
    textEdit->setFont(monoFont);
    textEdit->setLineWrapMode(QPlainTextEdit::NoWrap);
    layout->addWidget(textEdit);

    auto* buttonLayout = new QHBoxLayout();

    auto* ignoreButton = new QPushButton(tr("Ignore for this Session"));

    QObject::connect(ignoreButton, &QPushButton::clicked,
                     []() { Core::SetIgnoreExceptionsForSession(true); });

    buttonLayout->addWidget(ignoreButton);
    buttonLayout->addStretch();

    auto* continueButton = new QPushButton(tr("Continue"));
    QObject::connect(continueButton, &QPushButton::clicked, &dialog, &QDialog::reject);
    buttonLayout->addWidget(continueButton);

    auto* stopButton = new QPushButton(tr("Stop Emulation"));
    QObject::connect(stopButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    buttonLayout->addWidget(stopButton);

    layout->addLayout(buttonLayout);

    return dialog.exec() == QDialog::Accepted;
}

void GMainWindow::OnCoreError(Core::System::ResultStatus result, std::string details) {
    QString status_message;
    // AzaharFrame integ3: a save state that could not be saved or loaded (the game goes on, below)
    // is not a core error: the run can still end cleanly, and its quit still autosaves
    const bool state_kept_running = result == Core::System::ResultStatus::ErrorSavestate ||
                                    result == Core::System::ResultStatus::ErrorSavestateBuildMismatch;
#ifdef ENABLE_FRAME_XR // AzaharFrame compat: the stop that follows is not a clean run
    if (!state_kept_running) {
        FrameCrashGuard::Get().CoreError();
    }
    // AzaharFrame crashreport: if this run then ends badly, the report says the game failed
    if (result == Core::System::ResultStatus::ErrorCoreExceptionRaised) {
        Common::FrameCrash::NoteCause(Common::FrameCrash::Cause::ArmException, details);
    } else if (result == Core::System::ResultStatus::ErrorUnknown) {
        Common::FrameCrash::NoteCause(Common::FrameCrash::Cause::CoreFatal, details);
    }
#endif
    // AzaharFrame autosave: the stop that follows is no clean one
    if (!state_kept_running) {
        frame_autosave_quit_blocked = true;
    }

    // Handle exception dialogs separately
    if (result == Core::System::ResultStatus::ErrorCoreExceptionRaised) {
        if (ShowExceptionDialog(result, details)) {
            if (emu_thread) {
                ShutdownGame();
                FrameCloseWithGame();
                return;
            }
        }

        if (emu_thread) {
            emu_thread->SetRunning(true);
            message_label->setText(status_message);
            message_label_used_for_movie = false;
        }
        return;
    }

    // AzaharFrame savestate: after an error the Load Anyway marker stays for the next start
    // (savestate errors leave the game's save data as it was)
    using RS = Core::System::ResultStatus;
    if (result != RS::ErrorSavestate && result != RS::ErrorSavestateBuildMismatch &&
        result != RS::ErrorSavestateHalfLoaded && result != RS::ShutdownRequested) {
        frame_rescue_keep = true;
    }
    if (result == RS::ErrorSavestateHalfLoaded) {
        FrameSaveStateHalfLoaded();
        return;
    }
    if (result == RS::ErrorSavestateBuildMismatch) { // the slot changed after it was tapped
        if (emu_thread) {
            emu_thread->SetRunning(true);
        }
        // AzaharFrame advfix: not loaded (Load Anyway offers Undo Load again)
        frame_undo_available = false;
        FrameUpdateAutosaveActions();
        FramePushAutosaves();
        if (!frame_last_load_autosave.empty()) { // AzaharFrame autosave
            frame_undo_available = false;
            FrameAskLoadAutosaveAnyway(frame_last_load_autosave, details);
            return;
        }
        FrameAskLoadAnyway(frame_last_load_slot, details);
        return;
    }
    // AzaharFrame advfix: any load that failed before anything was restored (Load Anyway, a slot
    // or an autosave from this build cut short, Undo Load) gets the same notice, through FrameAsk:
    // in VR the in-game menu, where upstream's message box below would not be seen while the game
    // runs with the menu closed. A failed save keeps upstream's message.
    // AzaharFrame savemem: only a load's error is Load Anyway's (a save's error in between must
    // not disarm its save data backup)
    const bool anyway_failed = result == RS::ErrorSavestate && system.SavestateErrorOnLoad() &&
                               std::exchange(frame_load_anyway_pending, false);
    if (result == RS::ErrorSavestate && (anyway_failed || system.SavestateErrorOnLoad())) {
        if (anyway_failed && !frame_rescue_root.empty()) { // not loaded: the save data is as it was
            Core::SaveBackup::Disarm(frame_rescue_root);
            frame_rescue_root.clear();
        }
        LOG_WARNING(Frontend, "savestate: load failed: {}", details);
        frame_undo_available = false; // nothing was loaded: nothing to undo
        FrameUpdateAutosaveActions();
        FramePushAutosaves();
        if (emu_thread) {
            emu_thread->SetRunning(true);
        }
        FrameAsk(QString::fromUtf8(Core::kSaveStateNotLoaded),
                 QString::fromUtf8(Core::kSaveStateNotLoadedBody), tr("OK"), {}, {});
        return;
    }
    // AzaharFrame advfix: a save that failed (a slot, Quick Save): the same notice path, with the
    // reason when known; the game goes on
    if (result == RS::ErrorSavestate) {
        LOG_WARNING(Frontend, "savestate: save failed: {}", details);
        frame_save_failures++;
        if (emu_thread) {
            emu_thread->SetRunning(true);
        }
        FrameAsk(QString::fromUtf8(Core::kSaveFailedTitle),
                 QString::fromStdString(Core::SaveFailedBody(system.SavestateSaveFailure())),
                 tr("OK"), {}, {});
        return;
    }

    QString title, message;
    QMessageBox::Icon error_severity_icon;
    bool can_continue = true;
    if (result == Core::System::ResultStatus::ErrorSystemFiles) {
        const QString common_message =
            tr("%1 is missing. Please <a "
               "href='https://github.com/azahar-emu/azahar/wiki/Dumping-System-Files'>dump your "
               "system archives</a>.<br/>Continuing emulation may result in crashes and bugs.");

        if (!details.empty()) {
            message = common_message.arg(QString::fromStdString(details));
        } else {
            message = common_message.arg(tr("A system archive"));
        }

        title = tr("System Archive Not Found");
        status_message = tr("System Archive Missing");
        error_severity_icon = QMessageBox::Icon::Critical;
    } else if (result == Core::System::ResultStatus::ErrorSavestate) {
        title = tr("Save/load Error");
        message = tr("The savestate could not be created or restored.<br/><br/>%1")
                      .arg(QString::fromStdString(details).toHtmlEscaped());
        error_severity_icon = QMessageBox::Icon::Warning;
    } else if (result == Core::System::ResultStatus::ErrorArticDisconnected) {
        title = tr("Artic Server");
        message =
            tr(fmt::format("A communication error has occurred. The game will quit.\n{}", details)
                   .c_str());
        error_severity_icon = QMessageBox::Icon::Critical;
        can_continue = false;
    } else if (result == Core::System::ResultStatus::ErrorShaderCacheCrash) {
        title = tr("Shader Cache Crash");
        message =
            FrameNamed(tr("Azahar closed unexpectedly the last time it built the Vulkan shader cache of the "
               "current title. The graphics driver may have crashed on one of the cached shaders, "
               "and continuing may crash it again.<br/><br/>To reset the shader cache, "
               "right-click the application in the game list and select "
               "<b>Disk Shader Cache &gt; Delete Vulkan Shader Cache</b>."));
        status_message = tr("Shader cache crash");
        error_severity_icon = QMessageBox::Icon::Critical;
    } else {
        title = tr("Fatal Error");
        message = tr("A fatal error occurred. "
                     "Check the log for details."
                     "<br/>Continuing emulation may result in crashes and bugs.");
        status_message = tr("Fatal Error encountered");
        error_severity_icon = QMessageBox::Icon::Critical;
    }

    QMessageBox message_box;
    message_box.setWindowTitle(title);
    message_box.setText(message);
    message_box.setIcon(error_severity_icon);
    if (error_severity_icon == QMessageBox::Icon::Critical) {
        if (can_continue) {
            message_box.addButton(tr("Continue"), QMessageBox::RejectRole);
        }
        QPushButton* abort_button =
            message_box.addButton(tr("Quit Application"), QMessageBox::AcceptRole);
        if (result != Core::System::ResultStatus::ShutdownRequested)
            message_box.exec();

        if (!can_continue || result == Core::System::ResultStatus::ShutdownRequested ||
            message_box.clickedButton() == abort_button) {
            if (emu_thread) {
                ShutdownGame();
                FrameCloseWithGame();
                return;
            }
        }
    } else {
        // This block should run when the error isn't too big of a deal
        // e.g. when a save state can't be saved or loaded
        message_box.addButton(tr("OK"), QMessageBox::RejectRole);
        message_box.exec();
    }

    // Only show the message if the game is still running.
    if (emu_thread) {
        emu_thread->SetRunning(true);
        message_label->setText(status_message);
        message_label_used_for_movie = false;
    }
}

void GMainWindow::OnMenuAboutCitra() {
    AboutDialog about{this};
    about.exec();
}

bool GMainWindow::ConfirmClose() {
#ifdef AZAHARVR_QUEST
    return true; // the headset closed the app: no window to ask in (the process would wait forever)
#endif
    if ((!emu_thread && !AltGameRunning()) || !UISettings::values.confirm_before_closing) {
        return true;
    }

    QMessageBox::StandardButton answer =
        QMessageBox::question(this, FrameAppName(), tr("Would you like to exit now?"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    return answer != QMessageBox::No;
}

void GMainWindow::closeEvent(QCloseEvent* event) {
#ifdef ENABLE_QT_UPDATE_CHECKER
    UpdateChecker::RequestStop(); // AzaharVR updatecheck: quitting never waits for the lookup
#endif
    if (!ConfirmClose()) {
        event->ignore();
        return;
    }

    UpdateUISettings();
    game_list->SaveInterfaceLayout();
    hotkey_registry.SaveHotkeys();

    // Shutdown session if the emu thread is active... (a DS or GBA game has none)
    if (emu_thread || AltGameRunning()) {
        ShutdownGame();
    }
    // AzaharFrame autosave: the last autosave's write finishes before the window goes
    system.AutosaveWriter().WaitIdle();
    system.AutosaveWriter().SetOnDone({});
    system.SetAutosaveCallback({});
#ifdef ENABLE_ALT_CORES
    alt_core_host.reset(); // its writer's last state too
#endif

    // Save settings in case they were changed from outside the configuration menu.
    config->Save();

    render_window->close();
    secondary_window->close();
    multiplayer_state->Close();
    InputCommon::Shutdown();
    QWidget::closeEvent(event);
}

static bool IsSingleFileDropEvent(const QMimeData* mime) {
    return mime->hasUrls() && mime->urls().length() == 1;
}

static const std::array<std::string, 13> AcceptedExtensions = {
    "3ds", "3dsx", "app", "axf",  "bcci", "bcxi", "bin",
    "cci", "cxi",  "elf", "zcci", "zcxi", "z3dsx"};

static bool IsCorrectFileExtension(const QMimeData* mime) {
    const QString& filename = mime->urls().at(0).toLocalFile();
    return std::find(AcceptedExtensions.begin(), AcceptedExtensions.end(),
                     QFileInfo(filename).suffix().toStdString()) != AcceptedExtensions.end();
}

static bool IsAcceptableDropEvent(QDropEvent* event) {
    return IsSingleFileDropEvent(event->mimeData()) && IsCorrectFileExtension(event->mimeData());
}

void GMainWindow::AcceptDropEvent(QDropEvent* event) {
    if (IsAcceptableDropEvent(event)) {
        event->setDropAction(Qt::DropAction::LinkAction);
        event->accept();
    }
}

bool GMainWindow::DropAction(QDropEvent* event) {
    if (!IsAcceptableDropEvent(event)) {
        return false;
    }

    const QMimeData* mime_data = event->mimeData();
    const QString& filename = mime_data->urls().at(0).toLocalFile();

    if (emulation_running && QFileInfo(filename).suffix() == QStringLiteral("bin")) {
        // Amiibo
        LoadAmiibo(filename);
    } else {
        // Game
        if (ConfirmChangeGame()) {
            BootGame(filename);
        }
    }
    return true;
}

void GMainWindow::OnFileOpen(const QFileOpenEvent* event) {
    BootGame(event->file());
}

void GMainWindow::dropEvent(QDropEvent* event) {
    DropAction(event);
}

void GMainWindow::dragEnterEvent(QDragEnterEvent* event) {
    AcceptDropEvent(event);
}

void GMainWindow::dragMoveEvent(QDragMoveEvent* event) {
    AcceptDropEvent(event);
}

bool GMainWindow::ConfirmChangeGame() {
    if (!emu_thread && !AltGameRunning()) [[unlikely]] {
        return true;
    }

    auto answer = QMessageBox::question(
        this, FrameAppName(),
        tr("The application is still running. Would you like to stop emulation?"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    return answer != QMessageBox::No;
}

void GMainWindow::filterBarSetChecked(bool state) {
    ui->action_Show_Filter_Bar->setChecked(state);
    emit(OnToggleFilterBar());
}

inline bool isDarkMode() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    // Use colorScheme for Qt 6.5 and later
    const auto scheme = QGuiApplication::styleHints()->colorScheme();
    return scheme == Qt::ColorScheme::Dark;
#else
    // Fallback for Qt 6.4: Check the window palette
    QPalette palette = QGuiApplication::palette();
    return palette.color(QPalette::Window).lightness() < 128; // Rough check for dark mode
#endif
}

void GMainWindow::UpdateUITheme() {
    const QString icons_base_path = QStringLiteral(":/icons/");
    const QString default_system_theme = QStringLiteral("default");
    const QString light_icon_system_theme = QStringLiteral("default_with_light_icons");
    const QString colorful_icon_system_theme = QStringLiteral("colorful");

    QString default_theme;
    if (!isDarkMode()) {
        default_theme = default_system_theme;
    } else {
        default_theme = light_icon_system_theme;
    }

    const QString default_theme_path = icons_base_path + default_theme;

    const QString& current_theme = UISettings::values.theme;
    const bool is_default_theme = (current_theme == default_system_theme);
    QStringList theme_paths(default_theme_paths);

    if (is_default_theme || current_theme.isEmpty()) {
        const QString theme_uri(QStringLiteral(":default/style.qss"));
        QFile f(theme_uri);
        if (f.open(QFile::ReadOnly | QFile::Text)) {
            QTextStream ts(&f);
            qApp->setStyleSheet(ts.readAll());
            setStyleSheet(ts.readAll());
        } else {
            LOG_ERROR(Frontend,
                      "Unable to open default stylesheet, falling back to empty stylesheet");
            qApp->setStyleSheet({});
            setStyleSheet({});
        }
        theme_paths.append(default_theme_path);
        QIcon::setThemeName(default_theme);
    } else {
        const QString theme_uri(QLatin1Char{':'} + current_theme + QStringLiteral("/style.qss"));
        QFile f(theme_uri);
        if (f.open(QFile::ReadOnly | QFile::Text)) {
            QTextStream ts(&f);
            qApp->setStyleSheet(ts.readAll());
            setStyleSheet(ts.readAll());
        } else {
            LOG_ERROR(Frontend, "Unable to set style, stylesheet file not found");
        }

        const QString current_theme_path = icons_base_path + current_theme;
        theme_paths.append({default_theme_path, current_theme_path});
        QIcon::setThemeName(current_theme);
    }

#ifdef _WIN32
    if (current_theme == default_system_theme || current_theme == light_icon_system_theme ||
        current_theme == colorful_icon_system_theme) {
        SetCustomWindowsScrollbar();
    }
#endif

    QIcon::setThemeSearchPaths(theme_paths);
}

void GMainWindow::LoadTranslation() {
    bool loaded = false;

    const QString lang_en = QStringLiteral("en");
    const QString languages_dir = QStringLiteral(":/languages/");

    // Workaround for incorrect Qt system language detection
    // TODO: Allow the "<System>" option to actually be selected rather than overriding the
    //       selected language option? Current behaviour is better than the issue it fixes,
    //       but not ideal.
    if (UISettings::values.language.isEmpty()) {
        QStringList languages;
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
        languages = QLocale::system().uiLanguages(QLocale::TagSeparator::Underscore);
#else
        languages = QLocale::system().uiLanguages();
        for (auto& lang : languages)
            lang.replace(u'-', u'_');
#endif
        for (const auto& lang : languages) {
            // If the first language found is English, no need to install any translation
            if (lang == lang_en) {
                UISettings::values.language = lang_en;
                return;
            }
            loaded = citraTranslator.load(lang, languages_dir);
            if (loaded) {
                UISettings::values.language = lang;
                break;
            }
        }
    }

    // If the selected language is English, no need to install any translation
    if (UISettings::values.language == lang_en) {
        return;
    }

    const QString qtbase_prefix = QStringLiteral("qtbase_");
    if (UISettings::values.language.isEmpty() && !loaded) {
        // Use the system's default locale
        qtTranslator.load(qtbase_prefix + QLocale::system().name(), {}, {},
                          QStringLiteral(":/languages/"));
        loaded = citraTranslator.load(QLocale::system(), {}, {}, QStringLiteral(":/languages/"));
    } else {
        // Otherwise load from the specified file
        qtTranslator.load(qtbase_prefix + UISettings::values.language,
                          QStringLiteral(":/languages/"));
        loaded = citraTranslator.load(UISettings::values.language, QStringLiteral(":/languages/"));
    }

    if (loaded) {
        qApp->installTranslator(&qtTranslator);
        qApp->installTranslator(&citraTranslator);
    } else {
        UISettings::values.language = lang_en;
    }
}

void GMainWindow::OnLanguageChanged(const QString& locale) {
    if (UISettings::values.language != QStringLiteral("en")) {
        qApp->removeTranslator(&qtTranslator);
        qApp->removeTranslator(&citraTranslator);
    }

    UISettings::values.language = locale;
    LoadTranslation();
    ui->retranslateUi(this);
    RetranslateStatusBar();
    UpdateWindowTitle();
}

void GMainWindow::OnConfigurePerGame() {
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) {
        OpenPerGameConfiguration(alt_core_host->GetRomInfo().title_id, game_path);
        return;
    }
#endif
    u64 title_id{};
    system.GetAppLoader().ReadProgramId(title_id);
    OpenPerGameConfiguration(title_id, game_path);
}

void GMainWindow::OpenPerGameConfiguration(u64 title_id, const QString& file_name,
                                           bool show_cheats) {
    Settings::SetConfiguringGlobal(false);
    ConfigurePerGame dialog(this, title_id, file_name, gl_renderer, physical_devices, system);
    if (show_cheats) {
        dialog.ShowCheatsTab(); // AzaharFrame menu
    }
    const auto result = dialog.exec();

    if (result != QDialog::Accepted) {
        Settings::RestoreGlobalState(system.IsPoweredOn() || AltGameRunning());
        return;
    } else if (result == QDialog::Accepted) {
        dialog.ApplyConfiguration();
    }

    // Do not cause the global config to write local settings into the config file
    const bool is_powered_on = system.IsPoweredOn() || AltGameRunning();
    Settings::RestoreGlobalState(is_powered_on);

    if (!is_powered_on) {
        config->Save();
    }
    FrameAutosaveKeepChanged(); // AzaharFrame autosave: this game's Keep lowered

    UpdateStatusButtons();
}

void GMainWindow::OnMoviePlaybackCompleted() {
    OnPauseGame();
    QMessageBox::information(this, tr("Playback Completed"), tr("Movie playback completed."));
}

#ifdef ENABLE_QT_UPDATE_CHECKER
void GMainWindow::OnEmulatorUpdateAvailable() {
    QString version_string = update_future.result();
    if (version_string.isEmpty())
        return;

    // AzaharVR updatecheck: not over a game, a game starting or a window that is not on screen;
    // the alert is dropped (no retry this run).
    const bool covered = !isVisible() || isMinimized() || emulation_running ||
                         !game_path.isEmpty() || (game_list && !game_list->isVisible());
    if (covered) {
        return;
    }
    const auto current =
        UpdateChecker::PickBuildVersion(Common::g_build_fullname, Common::g_scm_desc);

    const auto prompt_box =
        UpdatePrompt::Make(this, version_string, QString::fromStdString(current.value_or(std::string{})),
                           QString::fromUtf8(Common::FrameApp::Get().name));
    QMessageBox& update_prompt = *prompt_box;
#ifdef __ANDROID__
    // The standalone headsets install it from here. Not the XR Elite: Android asks on a 2D page,
    // which it draws flat on the view, with no working controls.
    if (UpdateChecker::kApkFlavor == "xr-elite") {
        // No Open GitHub either: a browser is a 2D page too. Text approved by the owner.
        update_prompt.removeButton(update_prompt.button(QMessageBox::Yes));
        update_prompt.button(QMessageBox::Ignore)->setText(tr("OK"));
        update_prompt.setText(update_prompt.text() +
                              tr("\nCopy the APK to the headset's Downloads folder, then open it in "
                                 "Settings > Storage > File browser."));
        update_prompt.exec();
        return;
    }
    update_prompt.button(QMessageBox::Yes)->setText(tr("Update"));
    update_prompt.exec();
    if (update_prompt.button(QMessageBox::Yes) == update_prompt.clickedButton()) {
        const QuestUpdate::Result result = QuestUpdate::Run(
            this, g_quest_android_vm, g_quest_android_activity,
            UpdateChecker::ApkUrl(version_string.toStdString(), UpdateChecker::kApkFlavor));
        if (result == QuestUpdate::Result::NotDownloaded) {
            FrameXr::ShowToastText("Update Not Downloaded", FrameXr::ToastTime::Long);
        } else if (result == QuestUpdate::Result::NotInstalled) {
            FrameXr::ShowToastText("Update Not Installed", FrameXr::ToastTime::Long);
        }
    }
    return;
#else
    const bool can_self_update = DesktopUpdate::CanAutoUpdate();
    QPushButton* github_button = nullptr;
    if (can_self_update) {
        update_prompt.button(QMessageBox::Yes)->setText(tr("Update"));
        github_button = update_prompt.addButton(tr("Open GitHub"), QMessageBox::ActionRole);
    }
    update_prompt.exec();
    if (can_self_update && update_prompt.button(QMessageBox::Yes) == update_prompt.clickedButton()) {
        const DesktopUpdate::Result result =
            DesktopUpdate::Run(this, version_string.toStdString());
        if (result == DesktopUpdate::Result::Installing) {
            close();
            QCoreApplication::quit();
            return;
        }
        const auto show_error = [this](const char* vr_msg, const QString& desktop_msg) {
#ifdef ENABLE_FRAME_XR
            if (FrameXr::VrShowing()) {
                FrameXr::ShowToastText(vr_msg, FrameXr::ToastTime::Long);
                return;
            }
#else
            (void)vr_msg;
#endif
            QMessageBox::warning(this, tr("Update Failed"), desktop_msg);
        };
        if (result == DesktopUpdate::Result::NotDownloaded) {
            show_error("Update Not Downloaded",
                       tr("Could not download or verify the update package."));
        } else if (result == DesktopUpdate::Result::NotInstalled) {
            show_error("Update Not Installed",
                       tr("Could not extract or apply the update package."));
        }
        return;
    }
    const bool open_github =
        can_self_update ? (github_button && update_prompt.clickedButton() == github_button)
                        : (update_prompt.button(QMessageBox::Yes) == update_prompt.clickedButton());
    if (open_github) {
        // Only this project's release page (it was built from a tag that parsed); opened as the
        // Mods tab's links are, in Steam's browser on the Frame (frame_open_link.h).
        const std::string page = UpdateChecker::ReleasePageUrl(version_string.toStdString());
        if (UpdateChecker::IsReleasePageUrl(page) &&
            OpenLink::Open(QString::fromStdString(page)) == OpenLink::Result::LowMemory) {
#ifdef ENABLE_FRAME_XR
            FrameXr::ShowToastText("Link Not Opened: Low Memory", FrameXr::ToastTime::Long);
#endif
        }
    }
#endif
}
#endif

#ifdef ENABLE_FRAME_XR
namespace {
// AzaharFrame shaderbadge: when "Preparing Shaders n / m" shows (frame_xr/shader_notice.h). GUI
// thread: the loading screen's steps (FrameLoadToast) and the poll (StartFrameShaderNotice).
FrameXr::ShaderNotice& FrameShaderNotice() {
    static FrameXr::ShaderNotice notice;
    return notice;
}

std::int64_t FrameSteadyUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
} // namespace

// AzaharFrame stall: in VR the loading screen cannot be seen, so its line shows there.
// AzaharFrame shaderbadge: the disk shader cache's steps ("Preparing Shaders 3 / 9", "Loading
// Vertex Shader 12 / 40") in the shader badge, which StartFrameShaderNotice's poll shows; the
// custom textures' preloading ("Preloading Textures 5 / 80") stays a toast, a few times a second
// at most.
void GMainWindow::FrameLoadToast(VideoCore::LoadCallbackStage stage, std::size_t value,
                                 std::size_t total, const std::string& object) {
    static QElapsedTimer since;
    static QString shown;
    if (stage == VideoCore::LoadCallbackStage::Complete) {
        if (!shown.isEmpty()) {
            FrameXr::HideToastText(shown.toStdString());
            shown.clear();
        }
        FrameShaderNotice().LoadDone(FrameSteadyUs());
        return;
    }
    if (!FrameXr::VrShowing() || stage == VideoCore::LoadCallbackStage::Prepare) {
        return;
    }
    const QString text = loading_screen->GetStageTranslation(stage, value, total, object);
    if (stage != VideoCore::LoadCallbackStage::Preload) {
        if (!text.isEmpty()) {
            FrameShaderNotice().Loading(FrameSteadyUs(), text.toStdString(), value, total);
        }
        return;
    }
    // AzaharFrame memguard: the "not preloaded" notice stays on view for its 5 s (ui3's long toast)
    if (g_frame_preload_notice.isValid() && g_frame_preload_notice.elapsed() < 5000) {
        return;
    }
    if (text.isEmpty() || (since.isValid() && since.elapsed() < 250 && value + 1 < total)) {
        return;
    }
    since.restart();
    shown = text;
    FrameXr::ShowToastText(text.toStdString());
}

// AzaharFrame stall: while the game stands for shaders and pipelines built as it runs (a first
// run, or the first after the shader cache was made again), "Preparing Shaders n / m".
// AzaharFrame shaderbadge: in VR the badge in the main screen's corner (FrameXr::SetShaderBadge),
// in flat the status bar's shader line; frame_xr/shader_notice.h says when (no flicker: a minimum
// time on view, short gaps bridged). Polled ten times a second.
void GMainWindow::StartFrameShaderNotice() {
    static QTimer* timer = nullptr;
    if (timer) {
        return;
    }
    timer = new QTimer(this);
    timer->setInterval(100);
    enum class Shown { None, Vr, Flat };
    connect(timer, &QTimer::timeout, this,
            [this, shown = Shown::None, last = FrameXr::ShaderNotice::State{},
             flat_text = QString{}]() mutable {
                const auto& t = Common::StallTelemetry::Get();
                const bool running = emulation_running && emu_thread && emu_thread->IsRunning();
                const FrameXr::ShaderNotice::State& state = FrameShaderNotice().Update(
                    FrameSteadyUs(), t.shader_builds_queued.load(std::memory_order_relaxed),
                    t.shader_builds_done.load(std::memory_order_relaxed),
                    t.emu_frame_end_steady_us.load(std::memory_order_relaxed), running);
                const Shown want = !state.visible         ? Shown::None
                                   : FrameXr::VrShowing() ? Shown::Vr
                                                          : Shown::Flat;
                if (state == last && want == shown) {
                    return;
                }
                if (state.visible != last.visible) {
                    if (state.visible) {
                        LOG_INFO(Frontend, "xr: shaders: the game stands while they are built ({})",
                                 state.text);
                    } else {
                        LOG_INFO(Frontend, "xr: shaders: the game goes on ({})", last.text);
                    }
                }
                last = state;
                // Taken back where it showed when it moves between VR and flat, or goes (the
                // status bar's line only if ours: the disk cache's loading uses it too).
                if (shown == Shown::Vr && want != Shown::Vr) {
                    FrameXr::SetShaderBadge("", 0.0f);
                } else if (shown == Shown::Flat && want != Shown::Flat &&
                           loading_shaders_label->text() == flat_text) {
                    loading_shaders_label->setVisible(false);
                }
                shown = want;
                if (want == Shown::Vr) {
                    FrameXr::SetShaderBadge(state.text, state.progress);
                } else if (want == Shown::Flat) {
                    flat_text = QString::fromStdString(state.text);
                    loading_shaders_label->setText(flat_text);
                    loading_shaders_label->setVisible(true);
                }
            });
    timer->start();
}
#endif

void GMainWindow::OnSwitchDiskResources(VideoCore::LoadCallbackStage stage, std::size_t value,
                                        std::size_t total, const std::string& object) {
    if (stage == VideoCore::LoadCallbackStage::Prepare) {
        loading_shaders_label->setText(QString());
        loading_shaders_label->setVisible(true);
    } else if (stage == VideoCore::LoadCallbackStage::Complete) {
        loading_shaders_label->setVisible(false);
    } else {
        loading_shaders_label->setText(
            loading_screen->GetStageTranslation(stage, value, total, object));
    }
}

void GMainWindow::UpdateWindowTitle() {
    const QString full_name = QString::fromUtf8(Common::g_build_fullname);

    if (game_title.isEmpty()) {
        setWindowTitle(QString::fromLatin1(Common::FrameApp::Get().name) + QStringLiteral(" %1").arg(full_name));
    } else {
        setWindowTitle(QString::fromLatin1(Common::FrameApp::Get().name) + QStringLiteral(" %1 | %2").arg(full_name, game_title));
        render_window->setWindowTitle(
            QString::fromLatin1(Common::FrameApp::Get().name) + QStringLiteral(" %1 | %2 | %3").arg(full_name, game_title, tr("Primary Window")));
        secondary_window->setWindowTitle(QString::fromLatin1(Common::FrameApp::Get().name) + QStringLiteral(" %1 | %2 | %3")
                                             .arg(full_name, game_title, tr("Secondary Window")));
    }
}

void GMainWindow::UpdateUISettings() {
    if (!ui->action_Fullscreen->isChecked()) {
        UISettings::values.geometry = saveGeometry();
        UISettings::values.renderwindow_geometry = render_window->saveGeometry();
    }
    if (!secondary_window->isFullScreen()) {
        UISettings::values.secondarywindow_geometry = secondary_window->saveGeometry();
    }
    UISettings::values.state = saveState();
#if MICROPROFILE_ENABLED
    UISettings::values.microprofile_geometry = microProfileDialog->saveGeometry();
    UISettings::values.microprofile_visible = microProfileDialog->isVisible();
#endif
    UISettings::values.single_window_mode = ui->action_Single_Window_Mode->isChecked();
    UISettings::values.fullscreen = ui->action_Fullscreen->isChecked();
    UISettings::values.display_titlebar = ui->action_Display_Dock_Widget_Headers->isChecked();
    UISettings::values.show_filter_bar = ui->action_Show_Filter_Bar->isChecked();
    UISettings::values.show_status_bar = ui->action_Show_Status_Bar->isChecked();
    UISettings::values.first_start = false;
}

void GMainWindow::SyncMenuUISettings() {
    // AzaharFrame flat3: the layout the window uses (flat's own in flat, common/frame_flat.h).
    ui->action_Screen_Layout_Default->setChecked(Settings::WindowLayoutOption() ==
                                                 Settings::LayoutOption::Default);
    ui->action_Screen_Layout_Single_Screen->setChecked(Settings::WindowLayoutOption() ==
                                                       Settings::LayoutOption::SingleScreen);
    ui->action_Screen_Layout_Large_Screen->setChecked(Settings::WindowLayoutOption() ==
                                                      Settings::LayoutOption::LargeScreen);
    ui->action_Screen_Layout_Hybrid_Screen->setChecked(Settings::WindowLayoutOption() ==
                                                       Settings::LayoutOption::HybridScreen);
    ui->action_Screen_Layout_Side_by_Side->setChecked(Settings::WindowLayoutOption() ==
                                                      Settings::LayoutOption::SideScreen);
    ui->action_Screen_Layout_Separate_Windows->setChecked(Settings::WindowLayoutOption() ==
                                                          Settings::LayoutOption::SeparateWindows);
    ui->action_Screen_Layout_Custom_Layout->setChecked(Settings::WindowLayoutOption() ==
                                                       Settings::LayoutOption::CustomLayout);
    ui->action_Screen_Layout_Swap_Screens->setChecked(Settings::WindowSwapScreen());
    ui->action_Screen_Layout_Upright_Screens->setChecked(
        Settings::values.upright_screen.GetValue());

    ui->menu_Small_Screen_Position->setEnabled(Settings::WindowLayoutOption() ==
                                               Settings::LayoutOption::LargeScreen);

    ui->action_Small_Screen_TopRight->setChecked(
        Settings::values.small_screen_position.GetValue() ==
        Settings::SmallScreenPosition::TopRight);
    ui->action_Small_Screen_MiddleRight->setChecked(
        Settings::values.small_screen_position.GetValue() ==
        Settings::SmallScreenPosition::MiddleRight);
    ui->action_Small_Screen_BottomRight->setChecked(
        Settings::values.small_screen_position.GetValue() ==
        Settings::SmallScreenPosition::BottomRight);
    ui->action_Small_Screen_TopLeft->setChecked(Settings::values.small_screen_position.GetValue() ==
                                                Settings::SmallScreenPosition::TopLeft);
    ui->action_Small_Screen_MiddleLeft->setChecked(
        Settings::values.small_screen_position.GetValue() ==
        Settings::SmallScreenPosition::MiddleLeft);
    ui->action_Small_Screen_BottomLeft->setChecked(
        Settings::values.small_screen_position.GetValue() ==
        Settings::SmallScreenPosition::BottomLeft);
    ui->action_Small_Screen_Above->setChecked(Settings::values.small_screen_position.GetValue() ==
                                              Settings::SmallScreenPosition::AboveLarge);
    ui->action_Small_Screen_Below->setChecked(Settings::values.small_screen_position.GetValue() ==
                                              Settings::SmallScreenPosition::BelowLarge);
}

void GMainWindow::RetranslateStatusBar() {
    if (emu_thread || AltGameRunning())
        UpdateStatusBar();

    emu_speed_label->setToolTip(tr("Current emulation speed. Values higher or lower than 100% "
                                   "indicate emulation is running faster or slower than a 3DS."));
    game_fps_label->setToolTip(tr("How many frames per second the app is currently displaying. "
                                  "This will vary from app to app and scene to scene."));
    emu_frametime_label->setToolTip(
        tr("Time taken to emulate a 3DS frame, not counting framelimiting or v-sync. For "
           "full-speed emulation this should be at most 16.67 ms."));

    multiplayer_state->retranslateUi();
}

#ifdef ENABLE_DISCORD_RPC
void GMainWindow::SetDiscordEnabled([[maybe_unused]] bool state) {
    if (state) {
        discord_rpc = std::make_unique<DiscordRPC::DiscordImpl>(system);
    } else {
        discord_rpc = std::make_unique<DiscordRPC::NullImpl>();
    }
}
#endif

#if defined(__unix__) && !defined(__ANDROID__)
void GMainWindow::SetGamemodeEnabled(bool state) {
    if (emulation_running) {
        Common::Linux::SetGamemodeState(state);
    }
}
#endif

#ifdef main
#undef main
#endif

static Qt::HighDpiScaleFactorRoundingPolicy GetHighDpiRoundingPolicy() {
#ifdef _WIN32
    // For Windows, we want to avoid scaling artifacts on fractional scaling ratios.
    // This is done by setting the optimal scaling policy for the primary screen.

    // Create a temporary QApplication.
    int temp_argc = 0;
    char** temp_argv = nullptr;
    QApplication temp{temp_argc, temp_argv};

    // Get the current screen geometry.
    const QScreen* primary_screen = QGuiApplication::primaryScreen();
    if (!primary_screen) {
        return Qt::HighDpiScaleFactorRoundingPolicy::PassThrough;
    }

    const QRect screen_rect = primary_screen->geometry();
    const qreal real_ratio = primary_screen->devicePixelRatio();
    const qreal real_width = std::trunc(screen_rect.width() * real_ratio);
    const qreal real_height = std::trunc(screen_rect.height() * real_ratio);

    // Recommended minimum width and height for proper window fit.
    // Any screen with a lower resolution than this will still have a scale of 1.
    constexpr qreal minimum_width = 1350.0;
    constexpr qreal minimum_height = 900.0;

    const qreal width_ratio = std::max(1.0, real_width / minimum_width);
    const qreal height_ratio = std::max(1.0, real_height / minimum_height);

    // Get the lower of the 2 ratios and truncate, this is the maximum integer scale.
    const qreal max_ratio = std::trunc(std::min(width_ratio, height_ratio));

    if (max_ratio > real_ratio) {
        return Qt::HighDpiScaleFactorRoundingPolicy::Round;
    } else {
        return Qt::HighDpiScaleFactorRoundingPolicy::Floor;
    }
#else
    // Other OSes should be better than Windows at fractional scaling.
    return Qt::HighDpiScaleFactorRoundingPolicy::PassThrough;
#endif
}

#ifdef _WIN32
void GMainWindow::SetCustomWindowsScrollbar() {
    constexpr auto customScrollbarStyleTemplate = (R"(
        QScrollBar:vertical {{
            background: palette(window);
            width: 16px;
            margin: 0px;
            border-left: 1px solid palette({0});
        }}
        QScrollBar::handle:vertical {{
            background: palette({1});
            border: none;
            border-radius: 4px;
            margin: 3px;
        }}
        QScrollBar::handle:vertical:hover {{
            background: palette({0});
        }}
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {{
            border: none;
            height: 0px;
        }}
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {{
            background: none;
        }}
    )");

    const auto darkCustomScrollbarStyle =
        QString::fromUtf8(std::format(customScrollbarStyleTemplate, "midlight", "light"));
    const auto lightCustomScrollbarStyle =
        QString::fromUtf8(std::format(customScrollbarStyleTemplate, "dark", "mid"));

    const bool isDarkMode = (QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);

    if (isDarkMode) {
        setStyleSheet(darkCustomScrollbarStyle);
    } else {
        setStyleSheet(lightCustomScrollbarStyle);
    }
}
#endif

#ifdef __ANDROID__
void SetQuestAndroidContext(void* vm, void* activity) {
    g_quest_android_vm = vm;
    g_quest_android_activity = activity;
}
#endif

int LaunchQtFrontend(int argc, char* argv[]) {
#ifdef ENABLE_FRAME_XR
    // AzaharFrame fdm: Valve's FDM injection layer off before anything loads Vulkan or OpenXR
    // (frame_xr/session.cpp says why and logs it); AZAHARFRAME_FDM=1 leaves it on.
    if (const char* fdm = std::getenv("AZAHARFRAME_FDM"); fdm && std::strcmp(fdm, "1") == 0) {
#ifdef _WIN32 // AzaharVR: the CRT's _putenv_s (an empty value removes the variable)
        _putenv_s("DISABLE_VULKAN_FDM_INJECTION_LAYER", "");
    } else if (!std::getenv("DISABLE_VULKAN_FDM_INJECTION_LAYER")) {
        _putenv_s("DISABLE_VULKAN_FDM_INJECTION_LAYER", "1");
    }
#else
        unsetenv("DISABLE_VULKAN_FDM_INJECTION_LAYER");
    } else if (!std::getenv("DISABLE_VULKAN_FDM_INJECTION_LAYER")) {
        setenv("DISABLE_VULKAN_FDM_INJECTION_LAYER", "1", 1);
    }
#endif
#endif
#ifdef __APPLE__
    // Ensure that the linker doesn't optimize qt_swizzle.mm out of existence.
    QtSwizzle::Dummy();
#endif

#if MICROPROFILE_ENABLED
    MicroProfileOnThreadCreate("Frontend");
    SCOPE_EXIT({ MicroProfileShutdown(); });
#endif

    // Init settings params
    const auto& identity = Common::FrameApp::Get(); // AzaharVR appnames
    QCoreApplication::setOrganizationName(QString::fromUtf8(identity.qt_organization));
    QCoreApplication::setOrganizationDomain(QString::fromUtf8(identity.qt_domain));
    QCoreApplication::setApplicationName(QString::fromUtf8(identity.qt_application));
#ifdef ENABLE_FRAME_XR // AzaharFrame: the name the desktop and SteamVR know this app by
    QGuiApplication::setDesktopFileName(QString::fromUtf8(identity.id));
#else
    QGuiApplication::setDesktopFileName(QStringLiteral("org.azahar_emu.Azahar"));
#endif

    auto rounding_policy = GetHighDpiRoundingPolicy();
    QApplication::setHighDpiScaleFactorRoundingPolicy(rounding_policy);

#ifdef _WIN32 // AzaharVR: the menus at 150% when Windows itself scales nothing (100%, 96 DPI),
              // unless QT_SCALE_FACTOR is set
    if (qEnvironmentVariableIsEmpty("QT_SCALE_FACTOR")) {
        DWORD dpi = 0;
        DWORD size = sizeof(dpi);
        const bool read = RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop\\WindowMetrics",
                                       L"AppliedDPI", RRF_RT_REG_DWORD, nullptr, &dpi,
                                       &size) == ERROR_SUCCESS;
        if (!read || dpi <= 96) {
            qputenv("QT_SCALE_FACTOR", "1.5");
        }
    }
#endif

#ifdef __APPLE__
    auto bundle_dir = FileUtil::GetBundleDirectory();
    if (bundle_dir) {
        FileUtil::SetCurrentDir(bundle_dir.value() + "..");
    }
#endif

#ifdef ENABLE_OPENGL
    QCoreApplication::setAttribute(Qt::AA_DontCheckOpenGLContextThreadAffinity);
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
#endif

    QApplication app(argc, argv);

#ifdef AZAHARVR_PC // AzaharVR: Qt looks as on the Frame, whose launcher leaves Qt its own theme:
                   // the Fusion style and "Sans Serif" 9 pt, which there is Noto Sans (the files
                   // in the art folder are the Frame's own)
    QApplication::setStyle(QStringLiteral("Fusion"));
#ifdef ENABLE_FRAME_XR // AzaharVR: builds with ENABLE_FRAME_XR off
    for (const char* name : {"NotoSans-Regular.ttf", "NotoSans-Bold.ttf"}) {
        if (const std::string path = frame_xr::picker::FindArtFile(name); !path.empty()) {
            QFontDatabase::addApplicationFont(QString::fromStdString(path));
        }
    }
    if (QFontDatabase::families().contains(QStringLiteral("Noto Sans"))) {
        QApplication::setFont(QFont(QStringLiteral("Noto Sans"), 9));
    }
#endif
#endif

    // Required when using .qrc resources from within a static library.
    // See https://doc.qt.io/qt-5/resources.html#using-resources-in-a-library
    Q_INIT_RESOURCE(compatibility_list);
    Q_INIT_RESOURCE(theme_colorful);
    Q_INIT_RESOURCE(theme_colorful_dark);
    Q_INIT_RESOURCE(theme_colorful_midnight_blue);
    Q_INIT_RESOURCE(theme_default);
    Q_INIT_RESOURCE(theme_qdarkstyle);
    Q_INIT_RESOURCE(theme_qdarkstyle_midnight_blue);
#ifdef ENABLE_QT_TRANSLATION
    Q_INIT_RESOURCE(languages);
#endif

    // Qt changes the locale and causes issues in float conversion using std::to_string() when
    // generating shaders
    setlocale(LC_ALL, "C");

    auto& system{Core::System::GetInstance()};

    // Register Qt image interface
    system.RegisterImageInterface(std::make_shared<QtImageInterface>());

#ifdef ENABLE_FRAME_XR
    const RestartOnExit restart_on_exit; // AzaharVR
#endif
    GMainWindow main_window(system);

    // Register frontend applets
    Frontend::RegisterDefaultApplets(system);

    system.RegisterMiiSelector(std::make_shared<QtMiiSelector>(main_window));
    system.RegisterSoftwareKeyboard(std::make_shared<QtKeyboard>(main_window));

#ifdef __APPLE__
    // Register microphone permission check.
    system.RegisterMicPermissionCheck(&AppleAuthorization::CheckAuthorizationForMicrophone);
#endif

    main_window.show();

    QObject::connect(&app, &QGuiApplication::applicationStateChanged, &main_window,
                     &GMainWindow::OnAppFocusStateChanged);

    // Process any pending events before executing the app (prevents freeze-on–boot on macOS)
    app.processEvents();

#if defined(ENABLE_FRAME_XR) && defined(__linux__)
    FrameInstallDisplayLossExit(); // AzaharFrame integ3
#endif
    int result = app.exec();
#ifdef ENABLE_FRAME_XR // AzaharFrame: no renderer exists any more.
    FrameMode::MarkFlatRunning(false); // AzaharFrame flat: a clean quit (the crash safety net)
    InputCommon::FrameXr::SetTouchSink(nullptr);
    g_frame_xr_touch_sink.reset();
    FrameXr::Shutdown();
    Common::FrameCrash::CleanExit(); // AzaharFrame crashreport: a clean quit
#endif
    return result;
}

// ---- AzaharFrame autosave ----
// Save states of their own (core/autosave.h): every few minutes of play, when the in-game menu
// opens (VR) and when the game is closed cleanly, at most one a minute. Settings::values.autosave_*
// are the running game's values (its own Per-Game ones, else the global ones).

void GMainWindow::FrameAutosaveInit() {
    // Test runs only: AZAHARFRAME_TEST_AUTOSAVE_SECONDS=N makes a "minute" N seconds (Every, the
    // throttle and the first minute's grace).
    if (const int s = FrameTestEnvInt("AZAHARFRAME_TEST_AUTOSAVE_SECONDS"); s > 0) {
        frame_autosave_unit_ms = static_cast<s64>(s) * 1000;
        frame_autosave.SetTimes(frame_autosave_unit_ms, frame_autosave_unit_ms);
        LOG_INFO(Frontend, "autosave: test run: a minute is {} s", s);
    }
    frame_autosave_timer.setInterval(1000);
    connect(&frame_autosave_timer, &QTimer::timeout, this, &GMainWindow::FrameAutosaveTick);
    system.SetAutosaveCallback(
        [this](bool ok, Core::Autosave::Reason, const std::string&, s64 held_ms) {
            frame_autosave_serialized = ok ? 1 : -1; // the emulation thread
            if (!ok && held_ms < 0) { // AzaharFrame advfix: not serialized (not merely busy)
                QMetaObject::invokeMethod(
                    this, [this] { FrameAutosaveFailed(Core::Autosave::Failure::Serialize); },
                    Qt::QueuedConnection);
            }
        });
    system.AutosaveWriter().SetOnDone([this](const Core::Autosave::Writer::Done& done) {
        QMetaObject::invokeMethod(
            this, [this, done] { FrameAutosaveWritten(done); }, Qt::QueuedConnection);
    });

    // Emulation > Autosave, under Save State (owner decision)
    action_autosave = new QAction(tr("Autosave"), this);
    action_autosave->setCheckable(true);
    action_autosave->setChecked(Settings::values.autosave_enabled.GetValue());
    const QList<QAction*> actions = ui->menu_Emulation->actions();
    const int at = static_cast<int>(actions.indexOf(ui->menu_Save_State->menuAction()));
    if (at >= 0 && at + 1 < actions.size()) {
        ui->menu_Emulation->insertAction(actions[at + 1], action_autosave);
    } else {
        ui->menu_Emulation->addAction(action_autosave);
    }
    connect(action_autosave, &QAction::triggered, this,
            [this](bool on) { FrameSetAutosaveSetting(0, on ? 1 : 0); });
    connect(ui->menu_Emulation, &QMenu::aboutToShow, this,
            [this] { action_autosave->setChecked(Settings::values.autosave_enabled.GetValue()); });

    // Load State: after the slots, one separator, the autosaves as the slots are written
    // ("Autosave 1 - 2026-11-12 10:14:05", newest first), then Undo Load.
    frame_autosave_separator = ui->menu_Load_State->addSeparator();
    for (std::size_t i = 0; i < actions_load_autosave.size(); i++) {
        QAction* a = new QAction(this);
        // AzaharFrame advfix: the entry the action showed (its data, set with its text)
        connect(a, &QAction::triggered, this,
                [this, a] { FrameLoadAutosave(a->data().toString().toStdString()); });
        ui->menu_Load_State->addAction(a);
        actions_load_autosave[i] = a;
    }
    action_undo_load = new QAction(tr("Undo Load"), this);
    connect(action_undo_load, &QAction::triggered, this, &GMainWindow::FrameUndoLoad);
    ui->menu_Load_State->addAction(action_undo_load);
    FrameUpdateAutosaveActions();
}

s64 GMainWindow::FrameAutosaveNowMs() const {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

void GMainWindow::FrameAutosaveBoot() {
    frame_autosave.Boot(FrameAutosaveNowMs());
    frame_undo_available = false;
    frame_last_load_autosave.clear();
    frame_autosave_quit_blocked = false;
    frame_autosave_timer.start();
    FrameAutosaveList();
    FrameUpdateAutosaveActions();
    FramePushAutosaves();
}

void GMainWindow::FrameAutosaveStop() {
    frame_autosave.Stop();
    frame_autosave_timer.stop();
    // Undo Load is for the session: its file goes with it.
    u64 title_id{};
    if (system.IsPoweredOn() &&
        system.GetAppLoader().ReadProgramId(title_id) == Loader::ResultStatus::Success) {
        const std::string undo =
            Core::StatePathIn(FileUtil::GetUserPath(FileUtil::UserPath::StatesDir), title_id,
                              movie.GetCurrentMovieID(), Core::Autosave::kUndoLoadSlot);
        if (FileUtil::Exists(undo)) {
            FileUtil::Delete(undo);
        }
    }
    frame_undo_available = false;
    frame_autosaves.clear();
#ifdef ENABLE_FRAME_XR
    FrameXr::SetInGameMenuAutosaves({}, "");
#endif
}

Core::Autosave::Gates GMainWindow::FrameAutosaveGates() const {
    Core::Autosave::Gates g;
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) { // no shaders to wait for
        g.game = emulation_running;
        g.paused = AltGamePaused() || alt_core_host->IsHeld();
        g.playing = !g.paused;
        g.frames_recent = alt_core_host->FramesRecent();
        g.loading_state = alt_core_host->StatesBusy();
#ifdef ENABLE_FRAME_XR
        g.memory_low = FrameMemWarn::Critical();
#endif
        return g;
    }
#endif
    g.game = emulation_running && emu_thread && system.IsPoweredOn();
    if (!g.game) {
        return g;
    }
    g.playing = emu_thread->IsRunning() && !system.frame_limiter.IsFrameAdvancing();
    g.paused = !g.playing;
    const auto& t = Common::StallTelemetry::Get();
    const s64 now_us = std::chrono::duration_cast<std::chrono::microseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    const s64 last = t.emu_frame_end_steady_us.load(std::memory_order_relaxed);
    g.frames_recent = last > 0 && now_us - last < 1'000'000;
    g.loading_state = system.StateOperationPending() || frame_load_anyway_pending;
    const bool backlog = t.shader_builds_queued.load(std::memory_order_relaxed) >
                         t.shader_builds_done.load(std::memory_order_relaxed);
    // The game stands for its shaders (or the disk cache loads at the start)
    g.shaders_busy =
        loading_shaders_label->isVisible() || (backlog && (last <= 0 || now_us - last > 500'000));
    // AzaharFrame memwarn: at the pause level a save state's extra ~300 MB could cross the limit
#ifdef ENABLE_FRAME_XR // AzaharVR: builds with ENABLE_FRAME_XR off
    g.memory_low = FrameMemWarn::Critical();
#endif
    return g;
}

void GMainWindow::FrameAutosaveTick() {
    if (!emulation_running) {
        return;
    }
    const Core::Autosave::Gates g = FrameAutosaveGates();
    frame_autosave.Tick(FrameAutosaveNowMs(), g.playing && g.frames_recent);
    // AzaharFrame advfix: after kOfferPlayMinutes of play with no error since a Load Anyway, the
    // state is taken as fine and Restore Save Data is no longer offered after a later crash (the
    // backup stays in save-backups). A test run's short minute counts here too.
    if (!frame_rescue_root.empty() && !frame_rescue_keep && g.playing && g.frames_recent) {
        frame_rescue_clean_ms += 1000;
        if (frame_rescue_clean_ms >= Core::SaveBackup::kOfferPlayMinutes * frame_autosave_unit_ms) {
            Core::SaveBackup::Disarm(frame_rescue_root);
            frame_rescue_root.clear();
            LOG_INFO(Frontend,
                     "savestate: {} minutes played since Load Anyway with no error: "
                     "Restore Save Data no longer offered",
                     Core::SaveBackup::kOfferPlayMinutes);
        }
    }
    if (!Settings::values.autosave_enabled.GetValue()) {
        return;
    }
    const s64 every =
        static_cast<s64>(Core::Autosave::ClampEvery(Settings::values.autosave_every.GetValue())) *
        frame_autosave_unit_ms;
    if (frame_autosave.Due(every)) {
        FrameRequestAutosave(Core::Autosave::Reason::Timer);
    }
}

bool GMainWindow::FrameRequestAutosave(Core::Autosave::Reason reason) {
    using Core::Autosave::Reason;
    if (!Settings::values.autosave_enabled.GetValue()) {
        return false;
    }
    const char* name = Core::Autosave::ReasonName(reason);
    std::string why;
    if (reason == Reason::Quit && frame_autosave_quit_blocked) {
        why = "the game stopped after an error";
    } else {
        why = frame_autosave.Blocked(reason, FrameAutosaveNowMs(), FrameAutosaveGates());
    }
    u64 title_id{};
    if (why.empty() && !AltGameRunning() &&
        (system.GetAppLoader().ReadProgramId(title_id) != Loader::ResultStatus::Success ||
         !system.GetAppLoader().SupportsSaveStates())) {
        why = "this game has no save states";
    }
    if (!why.empty()) {
        // The timer asks every second while it is due: each reason once in the log.
        static std::string last;
        const std::string line = fmt::format("{}: not now: {}", name, why);
        if (reason != Reason::Timer || line != last) {
            LOG_INFO(Frontend, "autosave: {}", line);
        }
        last = line;
        return false;
    }
    frame_autosave_serialized = 0;
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) { // paused or not: the emulation thread's next pass makes it
        if (!alt_core_host->MakeAutosave(reason, Settings::values.autosave_keep.GetValue())) {
            return false;
        }
        frame_autosave.Fired(FrameAutosaveNowMs());
        LOG_INFO(Frontend, "autosave: {}: asked for", name);
        return true;
    }
#endif
    if (!system.RequestAutosave(reason)) {
        LOG_INFO(Frontend, "autosave: {}: not now: another request is in flight", name);
        return false;
    }
    frame_autosave.Fired(FrameAutosaveNowMs());
    LOG_INFO(Frontend, "autosave: {}: asked for", name);
    if (system.frame_limiter.IsFrameAdvancing()) {
        system.frame_limiter.AdvanceFrame(); // paused: the emulation thread's next pass
    }
    return true;
}

// A clean stop (Close Game, Emulation > Stop, the window closed, SIGTERM): an autosave first. The
// emulation thread serializes it before the game goes away; the writer finishes on its own.
void GMainWindow::FrameAutosaveBeforeQuit() {
    if (frame_autosave_quitting || !FrameRequestAutosave(Core::Autosave::Reason::Quit)) {
        return;
    }
    if (AltGameRunning()) { // AltCoreHost::Stop lets the emulation thread make it
        return;
    }
    frame_autosave_quitting = true;
    QElapsedTimer waited;
    waited.start();
    const auto step = [this] {
        if (system.frame_limiter.IsFrameAdvancing()) {
            system.frame_limiter.AdvanceFrame();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    };
    while (frame_autosave_serialized == 0 && waited.elapsed() < 5000) {
        step();
    }
    if (frame_autosave_serialized == 1) {
        // The top screen's picture is taken at the next frame or two.
        const qint64 serialized_at = waited.elapsed();
        while (waited.elapsed() < serialized_at + 150) {
            step();
        }
    }
    LOG_INFO(Frontend, "autosave: quit: {} after {} ms; the game stops",
             frame_autosave_serialized == 1 ? "serialized" : "not made", waited.elapsed());
    frame_autosave_quitting = false;
}

void GMainWindow::FrameAutosaveList() {
    frame_autosaves.clear();
    const auto states = FrameRunningStates();
    if (!states) {
        return;
    }
    // AzaharFrame advfix: the menu-open autosave and the newest Keep of the rest (Keep was just
    // lowered: the extra ones are going)
    frame_autosaves = Core::Autosave::Shown(
        Core::Autosave::List(Core::Autosave::Dir(states->dir), states->id, states->movie),
        Settings::values.autosave_keep.GetValue());
}

void GMainWindow::FrameUpdateAutosaveActions() {
    if (!action_undo_load) {
        return;
    }
    const std::size_t keep = Core::Autosave::ClampKeep(Settings::values.autosave_keep.GetValue());
    // AzaharFrame advfix: Keep's rows, and one more for the menu-open autosave when there is one
    const bool on = FrameStatesOn();
    const std::size_t rows = std::max(keep, on ? frame_autosaves.size() : 0);
    for (std::size_t i = 0; i < actions_load_autosave.size(); i++) {
        QAction* a = actions_load_autosave[i];
        a->setVisible(i < rows);
        const std::string label = tr("Autosave %1").arg(i + 1).toStdString();
        QFont font = a->font();
        font.setItalic(false);
        if (on && i < frame_autosaves.size()) {
            const auto& e = frame_autosaves[i];
            // From another build: "From 1.1.1" in italics, as a slot
            const std::string when = e.other ? Core::SaveStateFromText(e.version)
                                             : Core::Autosave::LocalDateTimeSeconds(e.time);
            a->setText(QString::fromStdString(Core::Autosave::MenuEntry(label, when)));
            a->setData(QString::fromStdString(Core::Autosave::EntryId(e))); // AzaharFrame advfix
            a->setEnabled(true);
            font.setItalic(e.other);
        } else {
            a->setText(QString::fromStdString(label));
            a->setData(QString{});
            a->setEnabled(false);
        }
        a->setFont(font);
    }
    const bool undo = on && frame_undo_available;
    action_undo_load->setEnabled(undo);
    action_undo_load->setText(QString::fromStdString(Core::Autosave::MenuEntry(
        tr("Undo Load").toStdString(),
        undo ? Core::Autosave::LocalDateTimeSeconds(frame_undo_time) : std::string{})));
    if (action_autosave) {
        action_autosave->setChecked(Settings::values.autosave_enabled.GetValue());
    }
}

void GMainWindow::FramePushAutosaves() {
#ifdef ENABLE_FRAME_XR
    if (!FrameStatesOn()) {
        return;
    }
    const u64 now = static_cast<u64>(QDateTime::currentSecsSinceEpoch());
    std::vector<FrameXr::Menu::AutosaveCard> cards;
    for (const auto& e : frame_autosaves) {
        FrameXr::Menu::AutosaveCard c;
        c.ago = Core::Autosave::AgoLocal(e.time, now);
        c.other = e.other;
        c.time =
            e.other ? Core::SaveStateFromText(e.version) : Core::Autosave::LocalDateTime(e.time);
        c.clock = e.other ? c.time : Core::Autosave::LocalTime(e.time);
        c.id = Core::Autosave::EntryId(e); // AzaharFrame advfix
        if (!e.thumb.empty()) {
            QImage img(QString::fromStdString(e.thumb));
            if (!img.isNull()) {
                // 5:3: a 3DS picture's shape; another keeps its own, centred on black
                img = img.scaled(200, 120,
                                 AltGameRunning() ? Qt::KeepAspectRatio : Qt::IgnoreAspectRatio,
                                 Qt::SmoothTransformation);
                if (AltGameRunning()) {
                    img = img.convertToFormat(QImage::Format_RGB32)
                              .copy((img.width() - 200) / 2, (img.height() - 120) / 2, 200, 120);
                }
                img = img.convertToFormat(QImage::Format_RGBA8888);
                auto pic = std::make_shared<FrameXr::Menu::AutosavePicture>();
                pic->w = img.width();
                pic->h = img.height();
                pic->rgba.resize(static_cast<std::size_t>(pic->w) * pic->h * 4);
                for (int y = 0; y < pic->h; y++) {
                    std::memcpy(pic->rgba.data() + static_cast<std::size_t>(y) * pic->w * 4,
                                img.constScanLine(y), static_cast<std::size_t>(pic->w) * 4);
                }
                c.picture = std::move(pic);
            }
        }
        cards.push_back(std::move(c));
    }
    const std::string undo = frame_undo_available ? frame_undo_text : std::string{};
    FrameXr::SetInGameMenuAutosaves(cards, undo);
#endif
}

// AzaharFrame savemem: a slot's save the writer could not write: Couldn't Save State with the
// reason, as when the save failed on the emulation thread (OnCoreError). With the game stopped,
// in VR, a toast: the notice lives in the in-game menu, and a message box on the window behind
// VR would not be seen.
void GMainWindow::FrameSlotSaveFailed(Core::SaveFailure failure, const std::string& path) {
    LOG_WARNING(Frontend, "savestate: save failed: {} not written ({})", path,
                static_cast<int>(failure));
    frame_save_failures++; // the Quick Save confirmation stops waiting for the file
#ifdef ENABLE_FRAME_XR
    if (FrameXr::VrShowing() && !emulation_running) {
        FrameXr::ShowToastText(Core::kSaveFailedTitle, FrameXr::ToastTime::Long);
        return;
    }
#endif
    FrameAsk(QString::fromUtf8(Core::kSaveFailedTitle),
             QString::fromStdString(Core::SaveFailedBody(failure)), tr("OK"), {}, {});
}

// AzaharFrame advfix: "Couldn't Autosave" (with the reason when known), at most once every
// kFailureToastGapMs: a toast in VR, the status bar in Flat. The details are in the log.
void GMainWindow::FrameAutosaveFailed(Core::Autosave::Failure failure) {
    LOG_WARNING(Frontend, "autosave: failed: {}", Core::Autosave::FailureName(failure));
    const std::string text = frame_autosave_failures.Show(failure, FrameAutosaveNowMs());
    if (text.empty() || !emulation_running) {
        return;
    }
    LOG_INFO(Frontend, "autosave: toast \"{}\"", text);
#ifdef ENABLE_FRAME_XR
    if (FrameXr::VrShowing()) {
        FrameXr::ShowToastText(text, FrameXr::ToastTime::Long);
        return;
    }
#endif
    if (!message_label_used_for_movie) {
        const QString q = QString::fromStdString(text);
        message_label->setText(q);
        QTimer::singleShot(6000, this, [this, q] {
            if (!message_label_used_for_movie && message_label->text() == q) {
                message_label->clear();
            }
        });
    }
}

void GMainWindow::FrameAutosaveWritten(const Core::Autosave::Writer::Done& done) {
    // AzaharFrame savemem: a slot's save (Quick Save too) is written here, after the game went on:
    // a failure is told from here, as soon as it is known, whether the game runs, is paused (the
    // in-game menu) or has stopped since. Never through the core's RunLoop, where it was taken
    // for a failed Load Anyway and could hold up Stop Game.
    if (done.slot_save) {
        if (const auto failure = Core::Autosave::SlotSaveFailure(done)) {
            FrameSlotSaveFailed(*failure, done.path);
        }
        return;
    }
    if (!done.autosave || !emulation_running) {
        return;
    }
    if (!done.ok) { // AzaharFrame advfix
        FrameAutosaveFailed(done.failure);
    }
    FrameAutosaveList();
    FrameUpdateAutosaveActions();
    FramePushAutosaves();
    // Its picture comes a frame or two later
    QTimer::singleShot(1500, this, [this] {
        if (emulation_running) {
            FrameAutosaveList();
            FramePushAutosaves();
        }
    });
    if (!done.ok || done.reason != Core::Autosave::Reason::Timer) {
        return; // the menu's and the quit's say nothing (owner decision)
    }
#ifdef ENABLE_FRAME_XR
    if (FrameXr::VrShowing() && !(g_frame_mirror && g_frame_mirror->MenuOpen())) {
        FrameXr::ShowAutosaved(); // over the top screen's corner, else the toast
        return;
    }
#endif
    if (!message_label_used_for_movie) { // as Quick Saved: 3 s in the status bar
        const QString text = tr("Autosaved");
        message_label->setText(text);
        QTimer::singleShot(3000, this, [this, text] {
            if (!message_label_used_for_movie && message_label->text() == text) {
                message_label->clear();
            }
        });
    }
}

void GMainWindow::FrameLoadAutosave(const std::string& id) {
    if (!FrameStatesOn()) {
        return;
    }
    // AzaharFrame advfix: the autosave the list showed, by its file and time, never the one now
    // in its place; gone or replaced since: the clean notice, nothing loaded
    FrameAutosaveList();
    const int index = Core::Autosave::FindEntry(frame_autosaves, id);
    if (index < 0) {
        LOG_WARNING(Frontend, "autosave: {} is gone or changed since it was shown: not loaded", id);
        FrameAsk(QString::fromUtf8(Core::kSaveStateNotLoaded),
                 QString::fromUtf8(Core::kSaveStateNotLoadedBody), tr("OK"), {}, {});
        return;
    }
    const Core::Autosave::Entry e = frame_autosaves[static_cast<std::size_t>(index)];
    if (UISettings::values.save_state_warning) { // About Save States the first time, as a slot
        FrameAsk(QString::fromUtf8(Core::kSaveStatesAboutTitle),
                 QString::fromStdString(Core::SaveStatesAboutBody()),
                 QString::fromUtf8(Core::kSaveStatesAboutButton), {}, [this, id](bool yes) {
                     if (!yes) {
                         return;
                     }
                     UISettings::values.save_state_warning = false;
                     config->Save();
                     FrameLoadAutosave(id);
                 });
        return;
    }
    if (e.other) {
        FrameAskLoadAutosaveAnyway(e.path, e.version, e.time);
        return;
    }
    frame_loaded_autosave_time = e.time;
    FrameDoLoadAutosave(e.path, false, e.time);
}

void GMainWindow::FrameAskLoadAutosaveAnyway(const std::string& path, const std::string& version,
                                             u64 time) {
    const std::string full = Common::g_build_fullname;
    const std::string ours = Core::FrameVersionOf(full, std::string(Core::kFrameBuildTag) + full);
    FrameAsk(QString::fromStdString(Core::SaveStateMismatchTitle(version, ours)),
             QString::fromStdString(Core::SaveStateMismatchBody(version)),
             QString::fromUtf8(Core::kLoadAnywayButton), tr("Cancel"),
             [this, path, time](bool yes) {
                 if (const auto states = FrameRunningStates(); yes && states) {
                     frame_loaded_autosave_time = Core::GetSaveStateInfoAt(path, states->id).time;
                     FrameDoLoadAutosave(path, true, time);
                 }
             });
}

// Loads `path`; the core first saves the moment before to its own file (Undo Load). Load Anyway
// (another build) backs up the game's save data first, as for a slot.
void GMainWindow::FrameDoLoadAutosave(const std::string& path, bool anyway, u64 time) {
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) { // AltStateLoaded offers Undo Load
        LOG_INFO(Frontend, "autosave: load {}{}", path, anyway ? " (Load Anyway)" : "");
        frame_last_load_autosave = path;
        alt_core_host->LoadAutosave(path, time, anyway);
        return;
    }
#endif
    u64 title_id{};
    if (system.GetAppLoader().ReadProgramId(title_id) != Loader::ResultStatus::Success) {
        return;
    }
    if (anyway) {
        if (!FrameBackupSaveDataForLoadAnyway(title_id, "an autosave")) {
            return;
        }
        frame_load_anyway_pending = true;
        QTimer::singleShot(3000, this, [this] { frame_load_anyway_pending = false; });
    }
    LOG_INFO(Frontend, "autosave: load {}{}", path, anyway ? " (Load Anyway)" : "");
    frame_last_load_autosave = path;
    if (!system.RequestLoadAutosave(path, anyway, time)) {
        return;
    }
    system.frame_limiter.AdvanceFrame();
    FrameUndoOffered(-1); // AzaharFrame advfix
}

void GMainWindow::FrameUndoLoad() {
    if (!FrameStatesOn() || !frame_undo_available) {
        return;
    }
    LOG_INFO(Frontend, "autosave: Undo Load (back to {})",
             Core::Autosave::LocalDateTimeSeconds(frame_undo_time));
    frame_undo_available = false;
    frame_last_load_autosave.clear();
    frame_last_load_slot = Core::Autosave::kUndoLoadSlot;
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) {
        alt_core_host->UndoLoad();
        FrameUpdateAutosaveActions();
        FramePushAutosaves();
        return;
    }
#endif
    system.SendSignal(Core::System::Signal::Load, Core::Autosave::kUndoLoadSlot);
    system.frame_limiter.AdvanceFrame();
    FrameUpdateAutosaveActions();
    FramePushAutosaves();
}

// Emulation > Autosave (0), and the tests' Every (1) and Keep (2): written where the running
// game's value comes from (its own file when it has its own value, else the global one).
void GMainWindow::FrameSetAutosaveSetting(int which, u32 value) {
    auto& v = Settings::values;
    bool own = false;
    switch (which) {
    case 0:
        own = !v.autosave_enabled.UsingGlobal();
        v.autosave_enabled.SetValue(value != 0);
        break;
    case 1:
        own = !v.autosave_every.UsingGlobal();
        v.autosave_every.SetValue(Core::Autosave::ClampEvery(value));
        break;
    default:
        own = !v.autosave_keep.UsingGlobal();
        v.autosave_keep.SetValue(Core::Autosave::ClampKeep(value));
        break;
    }
    LOG_INFO(Frontend, "autosave: {} = {} ({})",
             which == 0   ? "Autosave"
             : which == 1 ? "Every"
                          : "Keep",
             value, own ? "this game" : "global");
#ifdef ENABLE_FRAME_XR
    if (own && FrameStatesOn() && !g_frame_game_config_name.empty()) {
        FrameKeepSetting keep_on{v.autosave_enabled};
        FrameKeepSetting keep_every{v.autosave_every};
        FrameKeepSetting keep_keep{v.autosave_keep};
        FrameKeepControls keep_controls; // AzaharFrame reticle
        // AzaharFrame mk7flat: and every key the menu's save keeps (a preset's mode 3
        // registers among them, per_game_keys.h).
        FrameXr::PerGame::KeepMenuKeys keep_menu;
        QtConfig game_config(g_frame_game_config_name, QtConfig::ConfigType::PerGameConfig);
        keep_menu.Restore();
        keep_controls.Restore();
        keep_on.Restore();
        keep_every.Restore();
        keep_keep.Restore();
        game_config.Save();
    } else {
        config->Save();
    }
#else
    config->Save();
#endif
    if (which == 2) {
        FrameAutosaveKeepChanged();
    }
    FrameUpdateAutosaveActions();
}

// Keep lowered: the running game's oldest go at once (other games' at their next autosave).
void GMainWindow::FrameAutosaveKeepChanged() {
    const auto states = FrameRunningStates();
    if (!states) {
        return;
    }
#ifdef ENABLE_ALT_CORES
    if (AltGameRunning()) { // the emulation thread removes them; the list shows Keep's at once
        alt_core_host->PruneAutosaves(Settings::values.autosave_keep.GetValue());
        FrameAutosaveList();
        FrameUpdateAutosaveActions();
        FramePushAutosaves();
        return;
    }
#endif
    // After any write in flight (it prunes too)
    system.AutosaveWriter().WaitIdle();
    const std::size_t gone =
        Core::Autosave::Prune(Core::Autosave::Dir(states->dir), states->id, states->movie,
                              Settings::values.autosave_keep.GetValue());
    if (gone > 0) {
        LOG_INFO(Frontend, "autosave: Keep {}: {} older ones removed",
                 Settings::values.autosave_keep.GetValue(), gone);
    }
    FrameAutosaveList();
    FrameUpdateAutosaveActions();
    FramePushAutosaves();
}

// AzaharFrame advfix: the running game's folders a backup holds: its save data and, when it has an
// extdata ID, its extra data (the SD card's extdata folder for that ID), where Azahar keeps them.
std::vector<Core::SaveBackup::Part> GMainWindow::FrameSaveParts(u64 title_id) {
    const std::string sdmc = FileUtil::GetUserPath(FileUtil::UserPath::SDMCDir);
    std::vector<Core::SaveBackup::Part> parts{
        {Core::SaveBackup::kSavePart,
         FileSys::ArchiveSource_SDSaveData::GetSaveDataPathFor(sdmc, title_id)}};
    u64 extdata_id{};
    if (system.IsPoweredOn() &&
        system.GetAppLoader().ReadExtdataId(extdata_id) == Loader::ResultStatus::Success &&
        extdata_id != 0) {
        parts.push_back(
            {Core::SaveBackup::kExtdataPart, FileSys::GetExtDataPathFromId(sdmc, extdata_id)});
    }
    return parts;
}

bool GMainWindow::FrameBackupSaveDataForLoadAnyway(u64 title_id, const std::string& what) {
    const auto parts = FrameSaveParts(title_id);
    const std::string root =
        Core::SaveBackup::Root(FileUtil::GetUserPath(FileUtil::UserPath::UserDir), title_id);
    if (std::none_of(parts.begin(), parts.end(),
                     [](const auto& p) { return FileUtil::IsDirectory(p.dir); })) {
        return true; // nothing to back up
    }
    const std::string backup = Core::SaveBackup::Backup(
        parts, root, Core::SaveBackup::Stamp(QDateTime::currentSecsSinceEpoch()));
    if (backup.empty()) {
        LOG_ERROR(Frontend, "savestate: save data not backed up, so not loaded");
        FrameAsk(tr("Save Data Not Backed Up"),
                 tr("This game's save data couldn't be backed up, so the save state wasn't "
                    "loaded."),
                 tr("OK"), {}, {});
        return false;
    }
    Core::SaveBackup::Arm(root, backup, parts);
    frame_rescue_root = root;
    frame_rescue_keep = false;
    frame_rescue_clean_ms = 0; // AzaharFrame advfix
    LOG_INFO(Frontend, "savestate: Load Anyway, {}, save data backed up to {}", what, backup);
    return true;
}
