// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// The RomM Server and SteamGridDB Key rows (citra_qt/frame_cover_logins.h) as the in-game menu
// drives them, with a RomM server of this machine: no network.

#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <QApplication>
#include <QElapsedTimer>
#include <QPushButton>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>
#include <httplib.h>

#include "citra_qt/frame_cover_logins.h"

namespace {

namespace Text = Common::CoverText;
using Text::Login;

const std::string kToken = "rmm_test_token_0123";

QApplication& App() {
    static int argc = 1;
    static char name[] = "frame_qt_config_tests";
    static char* argv[] = {name, nullptr};
    static QApplication* app = qobject_cast<QApplication*>(QApplication::instance());
    if (app == nullptr) {
        app = new QApplication(argc, argv);
    }
    return *app;
}

/// The events until `done`, 15 s at most.
bool Until(const std::function<bool()>& done) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 15000) {
        App().processEvents(QEventLoop::AllEvents, 20);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return done();
}

struct FakeRomM {
    httplib::Server server;
    std::string url;
    std::atomic_bool approved{false}, hang{false}, over{false};
    std::atomic_int polls{0};
    std::thread thread;

    FakeRomM() {
        server.Post("/api/auth/device/init", [this](const httplib::Request&, httplib::Response& r) {
            while (hang && !over) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            r.status = 201;
            r.set_content(R"({"device_code":"secret","user_code":"ABCD-EFGH",)"
                          R"("verification_path_complete":"/pair?code=ABCD-EFGH",)"
                          R"("expires_in":60,"interval":1})",
                          "application/json");
        });
        server.Post(
            "/api/auth/device/token", [this](const httplib::Request&, httplib::Response& r) {
                polls++;
                if (approved) {
                    r.set_content("{\"id\":1,\"access_token\":\"" + kToken +
                                      "\",\"device_id\":\"d\",\"scopes\":[],\"expires_at\":null}",
                                  "application/json");
                } else {
                    r.status = 400;
                    r.set_content(R"({"detail":"authorization_pending"})", "application/json");
                }
            });
        server.Get("/api/platforms", [](const httplib::Request& q, httplib::Response& r) {
            r.status = q.get_header_value("Authorization") == "Bearer " + kToken ? 200 : 401;
            r.set_content("[]", "application/json");
        });
        const int port = server.bind_to_any_port("127.0.0.1");
        REQUIRE(port > 0);
        url = "http://127.0.0.1:" + std::to_string(port);
        thread = std::thread([this] { server.listen_after_bind(); });
        server.wait_until_ready();
    }
    ~FakeRomM() {
        over = true;
        server.stop();
        thread.join();
    }
};

/// The in-game menu, as GMainWindow stands for it.
struct FakeMenu {
    bool open = true;
    FrameCoverLogins::MenuHooks::Dialog dialog;
    std::function<void(int)> answer;
    QStringList toasts;

    FrameCoverLogins::MenuHooks Hooks() {
        return {[this] { return open; },
                [this](const FrameCoverLogins::MenuHooks::Dialog& d, std::function<void(int)> a) {
                    dialog = d;
                    answer = std::move(a);
                },
                [this] { answer = {}; }, [this](const QString& text) { toasts << text; }};
    }
    void Press(int choice) {
        REQUIRE(answer);
        std::exchange(answer, {})(choice);
    }
};

} // namespace

TEST_CASE("Cover logins: signing in from the menu", "[covers][logins]") {
    App();
    QTemporaryDir dir;
    FakeRomM server;
    FakeMenu menu;
    FrameCoverLogins logins(dir.path().toStdString() + "/online/", menu.Hooks());
    CHECK(FrameCoverLogins::Instance() == &logins);
    CHECK(logins.RomM() == Login::None);
    REQUIRE(logins.Store().SetRomM(server.url, {}));
    CHECK(logins.RomM() == Login::NoToken);

    logins.PressRomM(nullptr);
    CHECK(menu.dialog.confirm == QString::fromUtf8(Text::kSignIn));
    CHECK(menu.dialog.extra == QString::fromUtf8(Text::kRemove));
    menu.Press(0); // Cancel
    CHECK(logins.RomM() == Login::NoToken);

    logins.PressRomM(nullptr);
    menu.Press(1);
    CHECK(logins.RomM() == Login::Waiting);
    REQUIRE(Until([&] { return static_cast<bool>(menu.answer); }));
    CHECK(menu.dialog.title == QString::fromUtf8(Text::kSignInTitle));
    CHECK(menu.dialog.body.endsWith(QString::fromStdString(server.url + "/pair")));
    REQUIRE(menu.dialog.rows.size() == 1);
    CHECK(menu.dialog.rows[0] == std::pair<std::string, std::string>("Code", "ABCD-EFGH"));

    SECTION("allowed") {
        server.approved = true;
        REQUIRE(Until([&] { return logins.RomM() != Login::Waiting; }));
        CHECK(logins.RomM() == Login::Accepted);
        CHECK_FALSE(menu.answer); // the dialog went
        CHECK(menu.toasts == QStringList{QString::fromUtf8(Text::kSignedIn)});
        const bool token = logins.Store().RomM().token == kToken;
        CHECK(token);

        logins.PressRomM(nullptr); // Remove
        menu.Press(2);
        CHECK(logins.RomM() == Login::None);
    }
    SECTION("cancelled") {
        menu.Press(1); // the dialog's one button
        CHECK(logins.RomM() == Login::NoToken);
        const int polls = server.polls;
        Until([timer = [] {
            QElapsedTimer t;
            t.start();
            return t;
        }()] { return timer.elapsed() > 1500; });
        CHECK(server.polls == polls);
        CHECK(menu.toasts.isEmpty());
        CHECK_FALSE(menu.answer);
    }
}

TEST_CASE("Cover logins: no code yet", "[covers][logins]") {
    App();
    QTemporaryDir dir;
    FakeRomM server;
    FakeMenu menu;
    FrameCoverLogins logins(dir.path().toStdString() + "/online/", menu.Hooks());
    REQUIRE(logins.Store().SetRomM(server.url, {}));
    const auto start = [&] {
        logins.PressRomM(nullptr);
        menu.Press(1);
        CHECK(logins.RomM() == Login::Waiting);
    };
    SECTION("the row again cancels") {
        server.hang = true;
        start();
        logins.PressRomM(nullptr);
        CHECK(logins.RomM() == Login::NoToken);
        CHECK_FALSE(menu.answer);
    }
    SECTION("the menu was closed meanwhile") {
        start();
        menu.open = false;
        REQUIRE(Until([&] { return logins.RomM() != Login::Waiting; }));
        CHECK(logins.RomM() == Login::NoToken);
        CHECK_FALSE(menu.answer);
    }
    SECTION("nothing there") {
        server.server.stop();
        start();
        REQUIRE(Until([&] { return logins.RomM() != Login::Waiting; }));
        CHECK(menu.toasts == QStringList{QString::fromUtf8(Text::kNoAnswer)});
    }
}

TEST_CASE("Cover logins: the key and the window's rows", "[covers][logins]") {
    App();
    QTemporaryDir dir;
    CHECK(MakeCoverLoginRows(nullptr) == nullptr); // before the main window made it
    FakeMenu menu;
    FrameCoverLogins logins(dir.path().toStdString() + "/online/", menu.Hooks());
    const std::unique_ptr<QWidget> rows(MakeCoverLoginRows(nullptr));
    REQUIRE(rows);
    const auto buttons = rows->findChildren<QPushButton*>();
    REQUIRE(buttons.size() == 2);
    CHECK(buttons[0]->text() == QStringLiteral("Add"));
    CHECK(buttons[1]->text() == QStringLiteral("Add"));
    REQUIRE(logins.Store().SetGridKey(std::string(32, 'a')));
    REQUIRE(Until([&] { return buttons[1]->text() == QStringLiteral("Added"); }));
    logins.Store().AnswerGrid(logins.Store().GridSerial(), false);
    REQUIRE(Until([&] { return buttons[1]->text() == QStringLiteral("Not Accepted"); }));

    logins.PressGridKey(nullptr);
    CHECK(menu.dialog.title == QString::fromUtf8(Text::kRemoveKeyTitle));
    menu.Press(0);
    CHECK(logins.GridKey() == Login::Refused);
    logins.PressGridKey(nullptr);
    menu.Press(1);
    CHECK(logins.GridKey() == Login::None);
}
