// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR appnames: Azahar VR's names word for word as they were, another app's where Azahar VR's
// would be, and what such an app may not do (updates, sending reports).

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>

#include <catch2/catch_test_macros.hpp>
#include <httplib.h>

#include "citra_qt/update_checker.h"
#include "citra_qt/update_version.h"
#include "common/frame_app.h"
#include "common/frame_test_switches.h"
#include "core/frame_crash_report.h"
#include "core/frame_crash_send.h"
#include "core/frame_dock_icon.h"
#include "core/savestate.h"
#include "frame_xr/mem_watch.h"
#include "video_core/custom_textures/preload_budget.h"

namespace App = Common::FrameApp;
namespace CR = Core::CrashReport;

namespace {

constexpr u64 kGiB = 1024ull * 1024 * 1024;

/// Another app for the length of a test.
struct Other {
    Other() {
        App::Identity i;
        i.name = "Other VR";
        i.long_name = "Other VR";
        i.short_name = "Other VR";
        i.id = "other-vr";
        i.process = "other-vr";
        i.desktop_comment = "Another one";
        i.switch_folder = "OtherVR";
        i.project_url = "";
        i.update_repo = "";
        i.send_reports = false;
        App::Set(i);
    }
    ~Other() {
        App::Set({});
    }
};

CR::Report Crashed() {
    CR::LastRun run;
    run.marker = true;
    run.crash = true;
    run.signal = 11;
    return CR::Build(run, false, {});
}

/// The posts a server on this machine gets while both kinds of report are sent to it.
struct Sent {
    int posts = 0;
    CR::SendResult report;
    CR::SendResult feedback;
};
Sent SendBoth() {
    httplib::Server server;
    std::atomic<int> posts{0};
    server.Post(R"(/api/(\d+)/envelope/)", [&](const httplib::Request&, httplib::Response& res) {
        posts++;
        res.set_content(R"({"id":"0123"})", "application/json");
    });
    const int port = server.bind_to_any_port("127.0.0.1");
    std::thread t([&] { server.listen_after_bind(); });
    server.wait_until_ready();
    const std::string dsn = "http://publickey@127.0.0.1:" + std::to_string(port) + "/42";
    const auto dir = std::filesystem::temp_directory_path() /
                     ("app-identity-" +
                      std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Sent sent;
    sent.report = CR::Send(Crashed(), dsn, dir.string());
    CR::Feedback feedback;
    feedback.message = "Angel's Aim";
    feedback.comments = "words";
    sent.feedback = CR::SendFeedback(feedback, dsn, dir.string());
    server.stop();
    t.join();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    sent.posts = posts;
    return sent;
}

} // namespace

TEST_CASE("App identity: Azahar VR's own values", "[frame_xr][appnames]") {
    const App::Identity& i = App::Get();
    CHECK(std::string(i.name) == Common::FrameProduct::kName);
    CHECK(std::string(i.long_name) == "Azahar for Frame");
    CHECK(std::string(i.short_name) == "Azahar");
    CHECK(std::string(i.id) == "azaharframe");
    CHECK(std::string(i.process) == "azahar");
    CHECK(std::string(i.qt_organization) == "Azahar Developers");
    CHECK(std::string(i.qt_domain) == "azahar_emu.org");
    CHECK(std::string(i.qt_application) == "Azahar");
    CHECK(std::string(i.switch_folder) == Common::FrameProduct::kSwitchFolder);
    CHECK(std::string(i.data_folder) == "AzaharFrame");
    CHECK(std::string(i.reports_folder) == "AzaharFrame Reports");
    CHECK(std::string(i.project_url) == "https://github.com/simplysanatori/AzaharFrame");
    CHECK(std::string(i.update_repo) == "simplysanatori/AzaharVR");
    CHECK(i.send_reports);
    CHECK_FALSE(i.close_with_game);
    CHECK(App::Named("Azahar closed. Azahar!") == "Azahar closed. Azahar!");
}

TEST_CASE("App identity: Azahar VR's texts are unchanged", "[frame_xr][appnames]") {
    CHECK(Crashed().headline == "Azahar Closed Unexpectedly");
    CHECK(Crashed().reason == "Azahar Crashed");
    CHECK(CR::ReportText(Crashed()).starts_with("Azahar for Frame Crash Report\n\n"));
    CHECK(CR::ZipName(0).starts_with("azaharframe-report-"));
    CHECK(CR::ReleaseName().starts_with("azaharframe@"));
    CHECK(Core::SaveStatesAboutBody() ==
          "Save states are NOT a replacement for saving in the game. They only load in the version "
          "of Azahar for Frame that made them, so after an update older ones may not load. Save in "
          "the game before you update.");
    const auto pause = FrameXr::MemWatch::MakePauseText(7 * kGiB, 8 * kGiB, true);
    CHECK(pause.title == "Azahar Is Almost Out of Memory");
    CHECK(pause.body.find("The game is paused so Azahar isn't closed and your progress stays "
                          "safe. Turn off") != std::string::npos);
    const auto oom = VideoCore::PreloadBudget::MakeOutOfMemoryText(0);
    CHECK(oom.title == "Azahar Ran Out of Memory");
    CHECK(oom.body.starts_with("Last time, Azahar needed more than the memory it may use, so it "));
    CHECK(FrameDockIcon::DesktopText(1) ==
          "[Desktop Entry]\n"
          "Name=Azahar for Frame\n"
          "Comment=Azahar 3DS emulator in VR, native on the Steam Frame, through its Steam entry\n"
          "Exec=steam steam://rungameid/4328521728\n"
          "Icon=azaharframe\n"
          "StartupWMClass=azaharframe\n"
          "Terminal=false\n"
          "Type=Application\n"
          "Categories=Game;Emulator;\n"
          "NoDisplay=true\n");
    CHECK(FrameDockIcon::ManifestText("/app", 1, "/none").find("/app/azaharframe.sh") !=
          std::string::npos);
    CHECK(Common::FrameTestSwitches::Path().find(Common::FrameProduct::kSwitchFolder) !=
          std::string::npos);
}

TEST_CASE("App identity: another app has its own names", "[frame_xr][appnames]") {
    const Other other;
    for (const std::string& text :
         {Crashed().headline, Crashed().reason, CR::ReportText(Crashed()), CR::ZipName(0),
          CR::ReleaseName(), Core::SaveStatesAboutBody(), Core::SaveStateMismatchBody(""),
          Core::SaveStateMismatchBody("1.2.0"),
          FrameXr::MemWatch::MakePauseText(7 * kGiB, 8 * kGiB, true).title,
          FrameXr::MemWatch::MakePauseText(7 * kGiB, 8 * kGiB, true).body,
          VideoCore::PreloadBudget::MakeOutOfMemoryText(0).title,
          VideoCore::PreloadBudget::MakeOutOfMemoryText(0).body, FrameDockIcon::DesktopText(1),
          FrameDockIcon::ManifestText("/app", 1, "/none"), Common::FrameTestSwitches::Path(),
          App::Named("Azahar closed. Azahar!")}) {
        INFO(text);
        CHECK((text.find("Other") != std::string::npos || text.find("other-vr") != std::string::npos));
        CHECK(text.find("zahar") == std::string::npos);
    }
    CHECK(CR::ReleaseName().starts_with("other-vr@"));
    CHECK(Common::FrameTestSwitches::Path().find("OtherVR") != std::string::npos);
}

TEST_CASE("App identity: an app that sends nothing", "[frame_xr][appnames]") {
    const Sent on = SendBoth();
    if (on.report.error == "Sending Isn't Built In") {
        SKIP("Sentry is not built in");
    }
    CHECK(on.report.ok);
    CHECK(on.feedback.ok);
    CHECK(on.posts >= 2); // the same two calls do arrive for Azahar VR

    const Other other;
    CHECK(CR::BuiltInDsn().empty());
    CHECK_FALSE(CR::CanSend());
    const Sent off = SendBoth();
    CHECK(off.posts == 0);
    CHECK_FALSE(off.report.ok);
    CHECK_FALSE(off.feedback.ok);
    CHECK(off.report.error == "Sending Is Off");
    // the report itself is still written
    CHECK_FALSE(CR::MakeZip(CR::Files(Crashed()), 0).empty());
}

TEST_CASE("App identity: an app without updates", "[frame_xr][appnames][update]") {
    CHECK(UpdateChecker::ReleasePageUrl("v1.4.0") ==
          "https://github.com/simplysanatori/AzaharVR/releases/tag/v1.4.0");
    const std::string page = UpdateChecker::ReleasePageUrl("v1.4.0");
    CHECK(UpdateChecker::IsReleasePageUrl(page));

    const Other other;
    std::atomic_bool flag{false};
    Mods::Transfer::Stopper stopper{flag}; // not stopped: only the identity keeps it from asking
    CHECK(UpdateChecker::GetLatestRelease(stopper) == std::nullopt);
    // DesktopUpdate::CanAutoUpdate and Run stop at an empty name or address
    CHECK(UpdateChecker::PlatformAssetName("v1.4.0").empty());
    CHECK(UpdateChecker::AssetUrl("v1.4.0", "SHA256SUMS").empty());
    CHECK(UpdateChecker::ReleasePageUrl("v1.4.0").empty());
    CHECK_FALSE(UpdateChecker::IsReleasePageUrl(page));
}
