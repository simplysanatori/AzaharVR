// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#ifndef __ANDROID__

#include <atomic>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <optional>
#include <string>
#include <thread>
#include <httplib.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProgressDialog>
#include <QStandardPaths>
#include <QTimer>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "citra_qt/desktop_update.h"
#include "citra_qt/update_checker.h"
#include "citra_qt/update_version.h"
#include "common/logging/log.h"
#include "core/mods/transfer.h"

namespace DesktopUpdate {
namespace {

constexpr int kStateVerifying = 101;
constexpr int kStateExtracting = 102;
constexpr int kStateReady = 200;
constexpr int kStateNotDownloaded = -1;
constexpr int kStateNotInstalled = -2;

constexpr std::uint64_t kMaxArchiveBytes = 512ULL * 1024ULL * 1024ULL;
constexpr std::size_t kMaxSumsBytes = 64ULL * 1024ULL;

bool IsRedirectStatus(int status) {
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

std::string ResolveRedirect(const std::string& current_host, const std::string& location) {
    if (location.starts_with("https://")) {
        return location;
    }
    if (!location.empty() && location.front() == '/') {
        return current_host + location;
    }
    return {};
}

/// Downloads an HTTPS URL following up to 4 redirects, requiring every hop to use HTTPS on a
/// trusted GitHub host with strict TLS certificate verification.
bool DownloadHttps(const std::string& initial_url, Mods::Transfer::Stopper& stopper,
                   const std::function<bool(const char*, std::size_t, std::uint64_t, std::uint64_t)>& on_chunk) {
    const char* ca = UpdateChecker::CaBundlePath();
    if (!ca) {
        LOG_ERROR(Frontend, "Auto-update: no TLS certificate bundle found");
        return false;
    }
    std::string url = initial_url;
    for (int hop = 0; hop < 5; ++hop) {
        if (stopper.Stopped()) {
            return false;
        }
        const auto parts = UpdateChecker::SplitHttpsUrl(url);
        if (!parts || !UpdateChecker::IsTrustedDownloadHost(parts->host)) {
            LOG_ERROR(Frontend, "Auto-update: rejected untrusted download URL");
            return false;
        }
        httplib::Client client(parts->host);
        if (!Mods::Transfer::Prepare(client, parts->host, &stopper).empty()) {
            return false;
        }
        client.set_follow_location(false);
        client.set_ca_cert_path(ca);
        client.enable_server_certificate_verification(true);

        std::string redirect_location;
        int status = 0;
        std::uint64_t total_len = 0;
        std::uint64_t received = 0;
        bool write_ok = true;

        const auto res = client.Get(
            parts->path, httplib::Headers{},
            [&](const httplib::Response& response) {
                status = response.status;
                if (IsRedirectStatus(status)) {
                    redirect_location = response.get_header_value("Location");
                    return true;
                }
                if (status != 200) {
                    return false;
                }
                const std::string cl = response.get_header_value("Content-Length");
                if (!cl.empty()) {
                    try {
                        total_len = std::stoull(cl);
                    } catch (...) {
                        total_len = 0;
                    }
                }
                return true;
            },
            [&](const char* data, std::size_t len) {
                if (IsRedirectStatus(status)) {
                    return true;
                }
                if (stopper.Stopped()) {
                    write_ok = false;
                    return false;
                }
                received += len;
                if (!on_chunk(data, len, received, total_len)) {
                    write_ok = false;
                    return false;
                }
                return true;
            });
        Mods::Transfer::Finish(&stopper);
        if (stopper.Stopped()) {
            return false;
        }
        if (IsRedirectStatus(status) && !redirect_location.empty()) {
            url = ResolveRedirect(parts->host, redirect_location);
            if (url.empty()) {
                return false;
            }
            continue;
        }
        return res && status == 200 && write_ok && received > 0;
    }
    LOG_ERROR(Frontend, "Auto-update: too many redirects");
    return false;
}

std::optional<std::string> FileSha256Hex(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&f)) {
        return std::nullopt;
    }
    return hash.result().toHex().toLower().toStdString();
}

#ifdef _WIN32
std::string BatchEscapeValue(const QString& path) {
    QString native = QDir::toNativeSeparators(path);
    // Strip trailing backslash except for drive roots like "C:\" so robocopy quotes don't escape.
    while (native.size() > 3 && native.endsWith(QLatin1Char('\\'))) {
        native.chop(1);
    }
    std::string utf8 = native.toStdString();
    std::string out;
    out.reserve(utf8.size());
    for (const char c : utf8) {
        if (c == '%') {
            out += "%%";
        } else {
            out.push_back(c);
        }
    }
    return out;
}
#else
std::string ShellSingleQuote(const std::string& s) {
    std::string out = "'";
    for (const char c : s) {
        if (c == '\'') {
            out += "'\\''";
        } else {
            out.push_back(c);
        }
    }
    out.push_back('\'');
    return out;
}
#endif

/// Finds the extracted root directory containing the target executable (`azahar.exe` or `azahar`).
QString FindExtractedRoot(const QString& unpacked_dir, const QString& exe_name) {
    if (QFileInfo::exists(unpacked_dir + QLatin1Char('/') + exe_name)) {
        return unpacked_dir;
    }
    QDir d(unpacked_dir);
    const QStringList subdirs = d.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (subdirs.size() == 1) {
        const QString nested = unpacked_dir + QLatin1Char('/') + subdirs.first();
        if (QFileInfo::exists(nested + QLatin1Char('/') + exe_name)) {
            return nested;
        }
    }
    return {};
}

bool ExtractArchive(const QString& archive_path, const QString& unpacked_dir) {
    QDir().mkpath(unpacked_dir);
#ifdef _WIN32
    // Windows 10 1803+ and Windows 11 ship bsdtar (tar.exe) which extracts .zip natively and fast.
    if (QProcess::execute(QStringLiteral("tar.exe"),
                          {QStringLiteral("-xf"), archive_path, QStringLiteral("-C"),
                           unpacked_dir}) == 0) {
        return true;
    }
    // Fallback to PowerShell Expand-Archive if tar.exe is unavailable.
    auto ps_quote = [](QString s) { return s.replace(QLatin1Char('\''), QStringLiteral("''")); };
    const QString cmd =
        QStringLiteral("Expand-Archive -LiteralPath '%1' -DestinationPath '%2' -Force")
            .arg(ps_quote(QDir::toNativeSeparators(archive_path)),
                 ps_quote(QDir::toNativeSeparators(unpacked_dir)));
    return QProcess::execute(QStringLiteral("powershell.exe"),
                             {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                              QStringLiteral("-Command"), cmd}) == 0;
#else
    return QProcess::execute(QStringLiteral("tar"),
                             {QStringLiteral("-xzf"), archive_path, QStringLiteral("-C"),
                              unpacked_dir}) == 0;
#endif
}

bool SpawnApplyScript(const QString& stage_dir, const QString& extracted_root,
                      const QString& app_dir) {
#ifdef _WIN32
    const QString script_path = stage_dir + QStringLiteral("/apply.cmd");
    const std::string native_app = BatchEscapeValue(app_dir);
    const std::string native_src = BatchEscapeValue(extracted_root);
    const std::string native_stage = BatchEscapeValue(stage_dir);
    const unsigned long pid = static_cast<unsigned long>(GetCurrentProcessId());

    std::string script;
    script.reserve(1024);
    script += "@echo off\r\n";
    script += "chcp 65001 >NUL\r\n";
    script += "setlocal\r\n";
    script += "set \"OLD_PID=" + std::to_string(pid) + "\"\r\n";
    script += "set \"APP_DIR=" + native_app + "\"\r\n";
    script += "set \"SRC_DIR=" + native_src + "\"\r\n";
    script += "set \"STAGE=" + native_stage + "\"\r\n";
    script += "set /a i=0\r\n";
    script += ":waitloop\r\n";
    script += "tasklist /FI \"PID eq %OLD_PID%\" 2>NUL | find /I \"%OLD_PID%\" >NUL\r\n";
    script += "if not errorlevel 1 (\r\n";
    script += "  set /a i+=1\r\n";
    script += "  if %i% LSS 60 (\r\n";
    script += "    ping -n 2 127.0.0.1 >NUL\r\n";
    script += "    goto waitloop\r\n";
    script += "  )\r\n";
    script += ")\r\n";
    script += "robocopy \"%SRC_DIR%\" \"%APP_DIR%\" /E /IS /IT /R:5 /W:1 >NUL\r\n";
    script += "if %ERRORLEVEL% LSS 8 (\r\n";
    script += "  start \"\" \"%APP_DIR%\\azahar.exe\"\r\n";
    script += ")\r\n";
    script += "rmdir /S /Q \"%STAGE%\" >NUL 2>&1\r\n";

    QFile out(script_path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const qint64 written = out.write(script.data(), static_cast<qint64>(script.size()));
    out.close();
    if (written != static_cast<qint64>(script.size())) {
        return false;
    }

    // Launch hidden with CREATE_NO_WINDOW; /S with doubled quotes handles spaces in script_path.
    std::wstring cmdline =
        L"cmd.exe /S /C \"\"" + QDir::toNativeSeparators(script_path).toStdWString() + L"\"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmdline.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
#else
    const QString script_path = stage_dir + QStringLiteral("/apply.sh");
    const long pid = static_cast<long>(getpid());
    const std::string q_app = ShellSingleQuote(app_dir.toStdString());
    const std::string q_src = ShellSingleQuote(extracted_root.toStdString());
    const std::string q_stage = ShellSingleQuote(stage_dir.toStdString());

    std::ofstream out(script_path.toStdString(), std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << "#!/bin/sh\n"
        << "unset LD_LIBRARY_PATH QT_PLUGIN_PATH QML_IMPORT_PATH QML2_IMPORT_PATH\n"
        << "OLD_PID=" << pid << "\n"
        << "APP_DIR=" << q_app << "\n"
        << "SRC_DIR=" << q_src << "\n"
        << "STAGE=" << q_stage << "\n"
        << "i=0\n"
        << "while [ \"$i\" -lt 150 ] && kill -0 \"$OLD_PID\" 2>/dev/null; do\n"
        << "  sleep 0.2\n"
        << "  i=$((i + 1))\n"
        << "done\n";
#if defined(__aarch64__)
    // Steam Frame: wait until any lingering azahar process under APP_DIR exits (so install.sh's
    // running-process guard and azaharframe.sh's marker cleanup never race), then delegate to the
    // release's own install.sh (handles lib/, plugins/, art/, starter shaders, and leaves
    // ~/.local/share/AzaharFrame/user untouched). Skip touching Steam's shortcuts so FrameDrop
    // and existing Steam library entries are never duplicated.
    out << "j=0\n"
        << "while [ \"$j\" -lt 25 ] && pgrep -f \"^$APP_DIR/azahar\" >/dev/null 2>&1; do\n"
        << "  sleep 0.2\n"
        << "  j=$((j + 1))\n"
        << "done\n"
        << "sleep 0.3\n"
        << "rc=1\n"
        << "if [ -f \"$SRC_DIR/install.sh\" ]; then\n"
        << "  AZAHARFRAME_APP=\"$APP_DIR\" AZAHARFRAME_SKIP_STEAM=1 bash \"$SRC_DIR/install.sh\"\n"
        << "  rc=$?\n"
        << "fi\n"
        << "rm -rf \"$STAGE\"\n"
        << "if [ \"$rc\" -eq 0 ]; then\n"
        << "  if [ -x \"$APP_DIR/azaharframe.sh\" ]; then\n"
        << "    nohup \"$APP_DIR/azaharframe.sh\" >/dev/null 2>&1 &\n"
        << "  elif [ -x \"$APP_DIR/azahar\" ]; then\n"
        << "    nohup \"$APP_DIR/azahar\" >/dev/null 2>&1 &\n"
        << "  fi\n"
        << "fi\n";
#else
    // Linux x86_64 PCVR: copy updated portable files over APP_DIR and relaunch.
    out << "cp -a \"$SRC_DIR/.\" \"$APP_DIR/\"\n"
        << "rc=$?\n"
        << "rm -rf \"$STAGE\"\n"
        << "if [ \"$rc\" -eq 0 ] && [ -x \"$APP_DIR/azahar\" ]; then\n"
        << "  nohup \"$APP_DIR/azahar\" >/dev/null 2>&1 &\n"
        << "fi\n";
#endif
    out.close();
    if (!out) {
        return false;
    }
#if defined(__aarch64__)
    // Escape azaharframe-$$.scope (systemd-run --user --scope) so Steam/systemd teardown of the
    // exiting emulator scope cannot terminate apply.sh mid-install.
    const QString systemd_run = QStandardPaths::findExecutable(QStringLiteral("systemd-run"));
    if (!systemd_run.isEmpty()) {
        const QStringList args{
            QStringLiteral("--user"),
            QStringLiteral("--scope"),
            QStringLiteral("--quiet"),
            QStringLiteral("--collect"),
            QStringLiteral("--unit=azaharframe-update-%1").arg(pid),
            QStringLiteral("--"),
            QStringLiteral("/bin/sh"),
            script_path,
        };
        if (QProcess::startDetached(systemd_run, args)) {
            return true;
        }
    }
#endif
    return QProcess::startDetached(QStringLiteral("/bin/sh"), {script_path});
#endif
}

} // namespace

bool CanAutoUpdate() {
    if (UpdateChecker::PlatformAssetName("v1.0.0").empty()) {
        return false;
    }
    const QString app_dir = QCoreApplication::applicationDirPath();
    if (app_dir.isEmpty()) {
        return false;
    }
    // Verify we can write to the install directory (e.g. falls back gracefully if Windows
    // installed into read-only Program Files without elevation).
    const QString probe =
        app_dir + QStringLiteral("/.azahar_update_write_test_%1").arg(QCoreApplication::applicationPid());
    QFile f(probe);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    f.close();
    QFile::remove(probe);
    return true;
}

Result Run(QWidget* parent, const std::string& tag) {
    const std::string filename = UpdateChecker::PlatformAssetName(tag);
    const std::string url = UpdateChecker::AssetUrl(tag, filename);
    const std::string sums_url = UpdateChecker::AssetUrl(tag, "SHA256SUMS");
    if (filename.empty() || url.empty() || !CanAutoUpdate()) {
        return Result::NotDownloaded;
    }

    const QString app_dir = QCoreApplication::applicationDirPath();
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now().time_since_epoch())
                            .count();
#if defined(__linux__) && defined(__aarch64__)
    // Stage on persistent disk rather than /tmp (tmpfs in RAM on SteamOS) to avoid OOM while
    // unpacking the ~350 MB portable Qt bundle alongside a running VR session.
    QString stage_base = qEnvironmentVariable("AZAHARFRAME_HOME");
    if (stage_base.isEmpty()) {
        const QString data_home =
            QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        stage_base = data_home.isEmpty() ? QDir::tempPath()
                                         : (data_home + QStringLiteral("/AzaharFrame"));
    }
    const QString stage_dir =
        stage_base + QStringLiteral("/update-stage-%1-%2")
                         .arg(QCoreApplication::applicationPid())
                         .arg(now_ms);
#else
    const QString stage_dir =
        QDir::tempPath() +
        QStringLiteral("/azahar-update-%1-%2").arg(QCoreApplication::applicationPid()).arg(now_ms);
#endif
    if (!QDir().mkpath(stage_dir)) {
        LOG_ERROR(Frontend, "Auto-update: could not create staging directory");
        return Result::NotDownloaded;
    }
    const QString archive_path = stage_dir + QLatin1Char('/') + QString::fromStdString(filename);
    const QString unpacked_dir = stage_dir + QStringLiteral("/unpacked");

    std::atomic_bool cancel_flag{false};
    Mods::Transfer::Stopper stopper{cancel_flag};
    std::atomic<int> state{0};
    QString extracted_root;

    std::thread worker([&] {
        try {
            // 1) Download the platform archive.
            QFile out_file(archive_path);
            if (!out_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                state.store(kStateNotDownloaded);
                return;
            }
            bool size_ok = true;
            const bool dl_ok = DownloadHttps(
                url, stopper,
                [&](const char* data, std::size_t len, std::uint64_t received,
                    std::uint64_t total) {
                    if (received > kMaxArchiveBytes) {
                        size_ok = false;
                        return false;
                    }
                    if (out_file.write(data, static_cast<qint64>(len)) !=
                        static_cast<qint64>(len)) {
                        return false;
                    }
                    if (total > 0) {
                        const int pct =
                            static_cast<int>(std::min<std::uint64_t>(95, (received * 95) / total));
                        state.store(pct);
                    }
                    return true;
                });
            out_file.close();
            if (stopper.Stopped()) {
                return;
            }
            if (!dl_ok || !size_ok) {
                LOG_ERROR(Frontend, "Auto-update: failed to download {}", filename);
                state.store(kStateNotDownloaded);
                return;
            }

            // 2) Verify SHA-256 against SHA256SUMS (required on Steam Frame; verified when
            // published on PCVR).
            state.store(kStateVerifying);
            bool sha_verified = false;
            if (!sums_url.empty()) {
                std::string sums_body;
                const bool got_sums = DownloadHttps(
                    sums_url, stopper,
                    [&](const char* data, std::size_t len, std::uint64_t received, std::uint64_t) {
                        if (received > kMaxSumsBytes) {
                            return false;
                        }
                        sums_body.append(data, len);
                        return true;
                    });
                if (stopper.Stopped()) {
                    return;
                }
                if (got_sums) {
                    if (const auto expected = UpdateChecker::ParseSha256Sums(sums_body, filename)) {
                        const auto actual = FileSha256Hex(archive_path);
                        if (!actual || *actual != *expected) {
                            LOG_ERROR(Frontend, "Auto-update: SHA-256 mismatch for {}", filename);
                            state.store(kStateNotDownloaded);
                            return;
                        }
                        sha_verified = true;
                        LOG_INFO(Frontend, "Auto-update: SHA-256 verified for {}", filename);
                    }
                }
            }
#if defined(__linux__) && defined(__aarch64__)
            if (!sha_verified) {
                LOG_ERROR(Frontend, "Auto-update: SHA256SUMS missing or lacks entry for {}",
                          filename);
                state.store(kStateNotDownloaded);
                return;
            }
#else
            (void)sha_verified;
#endif

            // 3) Pre-extract and validate the archive before quitting.
            state.store(kStateExtracting);
            if (!ExtractArchive(archive_path, unpacked_dir)) {
                LOG_ERROR(Frontend, "Auto-update: failed to extract {}", filename);
                state.store(kStateNotInstalled);
                return;
            }
#ifdef _WIN32
            const QString exe_name = QStringLiteral("azahar.exe");
#else
            const QString exe_name = QStringLiteral("azahar");
#endif
            extracted_root = FindExtractedRoot(unpacked_dir, exe_name);
            if (extracted_root.isEmpty()) {
                LOG_ERROR(Frontend, "Auto-update: archive {} is missing {}", filename,
                          exe_name.toStdString());
                state.store(kStateNotInstalled);
                return;
            }
#if defined(__linux__) && defined(__aarch64__)
            if (!QFileInfo::exists(extracted_root + QStringLiteral("/install.sh"))) {
                LOG_ERROR(Frontend, "Auto-update: Frame archive {} is missing install.sh",
                          filename);
                state.store(kStateNotInstalled);
                return;
            }
#endif
            state.store(kStateReady);
        } catch (const std::exception& e) {
            LOG_ERROR(Frontend, "Auto-update: unexpected error: {}", e.what());
            state.store(kStateNotDownloaded);
        } catch (...) {
            LOG_ERROR(Frontend, "Auto-update: unknown error");
            state.store(kStateNotDownloaded);
        }
    });

    QProgressDialog box(QCoreApplication::translate("GMainWindow", "Downloading Update"),
                        QCoreApplication::translate("GMainWindow", "Cancel"), 0, 100, parent);
    box.setWindowTitle(QCoreApplication::translate("GMainWindow", "Update Available"));
    box.setWindowModality(Qt::WindowModal);
    box.setMinimumDuration(0);
    box.setAutoClose(false);
    box.setAutoReset(false);
    box.setValue(0);

    Result result = Result::Cancelled;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &box, [&] {
        const int s = state.load();
        if (s >= 0 && s <= 100) {
            box.setValue(s);
            return;
        }
        if (s == kStateVerifying) {
            box.setLabelText(QCoreApplication::translate("GMainWindow", "Verifying Update..."));
            box.setValue(97);
            return;
        }
        if (s == kStateExtracting) {
            box.setLabelText(QCoreApplication::translate("GMainWindow", "Extracting Update..."));
            box.setValue(99);
            return;
        }
        result = s == kStateReady         ? Result::Installing
                 : s == kStateNotDownloaded ? Result::NotDownloaded
                                            : Result::NotInstalled;
        box.accept();
    });
    timer.start(100);
    box.exec();
    timer.stop();

    if (result == Result::Cancelled) {
        stopper.Stop();
    }
    if (worker.joinable()) {
        worker.join();
    }

    if (result != Result::Installing) {
        QDir(stage_dir).removeRecursively();
        return result;
    }

    if (!SpawnApplyScript(stage_dir, extracted_root, app_dir)) {
        LOG_ERROR(Frontend, "Auto-update: failed to launch installer script");
        QDir(stage_dir).removeRecursively();
        return Result::NotInstalled;
    }
    LOG_INFO(Frontend, "Auto-update: staged {} -> {}, quitting to apply update", filename,
             app_dir.toStdString());
    return Result::Installing;
}

} // namespace DesktopUpdate

#endif // !__ANDROID__
