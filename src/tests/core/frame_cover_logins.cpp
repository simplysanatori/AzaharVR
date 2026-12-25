// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// The logins for covers (core/frame_cover_logins.h): their files, and signing in to a fake RomM.

#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include <catch2/catch_test_macros.hpp>

#include "core/frame_cover_logins.h"

using namespace Core::Covers;
using OnlineLibrary::ErrorCode;
using OnlineLibrary::HttpRequest;
using OnlineLibrary::HttpResponse;
namespace fs = std::filesystem;

namespace {

const std::string kToken = "rmm_test_token_0123";
const std::string kKey = "0123456789abcdef0123456789abcdef";

struct Folder {
    fs::path dir =
        fs::temp_directory_path() / ("azaharvr-logins-test-" + std::to_string(std::time(nullptr)) +
                                     "-" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
    ~Folder() {
        fs::remove_all(dir);
    }
    std::string Path() const {
        return (dir / "online").string() + "/";
    }
    std::string Read(const char* name) const {
        std::ifstream in(Path() + name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }
    void Write(const char* name, const std::string& text) const {
        fs::create_directories(Path());
        std::ofstream(Path() + name, std::ios::binary) << text;
    }
};

#ifndef _WIN32
unsigned Mode(const std::string& path) {
    return static_cast<unsigned>(fs::status(path).permissions()) & 0777;
}
#endif

} // namespace

TEST_CASE("Cover logins: the files", "[covers][logins]") {
    Folder folder;
    std::string device;
    {
        Logins logins(folder.Path());
        CHECK(logins.RomMState() == LoginState::None);
        CHECK(logins.GridState() == LoginState::None);
        CHECK_FALSE(fs::exists(folder.Path())); // looking writes nothing
        device = logins.RomM().device;
        CHECK(device.starts_with("azaharvr-"));
        CHECK(device.size() == 9 + 32);

        int changes = 0;
        logins.OnChange([&changes] { changes++; });
        REQUIRE(logins.SetRomM("https://romm.example", kToken));
        REQUIRE(logins.SetGridKey(kKey));
        CHECK(changes == 2);
        CHECK(logins.RomMState() == LoginState::Saved);
        CHECK(logins.GridState() == LoginState::Saved);
        // As Boto VR writes them
        const bool romm =
            folder.Read("RomM.key") == "https://romm.example\n" + kToken + "\n" + device + "\n";
        const bool grid = folder.Read("SteamGridDB.key") == kKey;
        CHECK(romm);
        CHECK(grid);
#ifndef _WIN32
        CHECK(Mode(folder.Path()) == 0700);
        CHECK(Mode(folder.Path() + "RomM.key") == 0600);
        CHECK(Mode(folder.Path() + "SteamGridDB.key") == 0600);
        fs::permissions(folder.Path() + "RomM.key", fs::perms(0644));
        REQUIRE(logins.SetRomM("https://romm.example", kToken)); // written over
        CHECK(Mode(folder.Path() + "RomM.key") == 0600);
#endif
        CHECK_FALSE(fs::exists(folder.Path() + "RomM.key.part"));
    }
    Logins again(folder.Path()); // the next start
    const bool same = again.RomM() == RomMLogin{"https://romm.example", kToken, device} &&
                      again.GridKey() == kKey;
    CHECK(same);
    CHECK(again.RomMState() == LoginState::Saved); // nobody has taken it yet in this run

    REQUIRE(again.SetRomM("https://romm.example", {})); // signed out
    CHECK(again.RomMState() == LoginState::NoToken);
    REQUIRE(again.SetRomM({}, kToken)); // removed: no token without a server
    CHECK(again.RomMState() == LoginState::None);
    CHECK(folder.Read("RomM.key") == "\n\n" + device + "\n"); // the same device the next time
    REQUIRE(again.SetGridKey({}));
    CHECK_FALSE(fs::exists(folder.Path() + "SteamGridDB.key"));
    CHECK(Logins(folder.Path()).RomM().device == device);
}

TEST_CASE("Cover logins: a copied file", "[covers][logins]") {
    Folder folder;
    folder.Write("RomM.key", "http://localhost:8080\r\n" + kToken + "\r\nbotovr-1\r\n");
    folder.Write("SteamGridDB.key", " " + kKey + "\n");
    {
        Logins logins(folder.Path());
        const bool same = logins.RomM() == RomMLogin{"http://localhost:8080", kToken, "botovr-1"} &&
                          logins.GridKey() == kKey;
        CHECK(same);
#ifndef _WIN32
        CHECK(Mode(folder.Path()) == 0700); // the player's own from now on
        CHECK(Mode(folder.Path() + "RomM.key") == 0600);
        CHECK(Mode(folder.Path() + "SteamGridDB.key") == 0600);
#endif
    }
    folder.Write("RomM.key", "http://romm.example\n" + kToken + "\nx\n"); // plain http
    folder.Write("SteamGridDB.key", "short");
    Logins logins(folder.Path());
    CHECK(logins.RomMState() == LoginState::None);
    CHECK(logins.GridState() == LoginState::None);
    folder.Write("SteamGridDB.key", std::string(5000, 'a'));
    CHECK(Logins(folder.Path()).GridState() == LoginState::None);
}

TEST_CASE("Cover logins: not written", "[covers][logins]") {
    Folder folder;
    fs::create_directories(folder.dir);
    std::ofstream(folder.dir / "online") << "a file where the folder goes";
    Logins logins(folder.Path());
    int changes = 0;
    logins.OnChange([&changes] { changes++; });
    CHECK_FALSE(logins.SetGridKey(kKey));
    CHECK_FALSE(logins.SetRomM("https://romm.example", kToken));
    CHECK(logins.GridState() == LoginState::None);
    CHECK(logins.RomMState() == LoginState::None);
    CHECK(changes == 0);
}

TEST_CASE("Cover logins: what a server said", "[covers][logins]") {
    Folder folder;
    Logins logins(folder.Path());
    logins.AnswerRomM(logins.RomMSerial(), true); // there is none
    CHECK(logins.RomMState() == LoginState::None);
    REQUIRE(logins.SetRomM("https://romm.example", kToken));
    const auto first = logins.RomMSerial();
    logins.AnswerRomM(first, true);
    CHECK(logins.RomMState() == LoginState::Accepted);
    REQUIRE(logins.SetRomM("https://romm.example", kToken + "4"));
    logins.AnswerRomM(first, false); // of the token before
    CHECK(logins.RomMState() == LoginState::Saved);
    logins.AnswerRomM(logins.RomMSerial(), false);
    CHECK(logins.RomMState() == LoginState::Refused);
    CHECK_FALSE(Usable(logins.RomMState()));
    const bool kept = Logins(folder.Path()).RomM().token == kToken + "4"; // the file stays
    CHECK(kept);
}

TEST_CASE("Cover logins: the server's address", "[covers][logins]") {
    CHECK(CheckServer(" RomM.example/ ").value() == "https://romm.example");
    CHECK(CheckServer("http://localhost:8080").value() == "http://localhost:8080");
    CHECK(CheckServer("http://romm.example").error().code == ErrorCode::Insecure);
    CHECK(CheckServer("http://100.64.0.1:8080").error().code == ErrorCode::Insecure);
    CHECK(CheckServer("").error().code == ErrorCode::InvalidInput);
    CHECK(CheckServer("a b").error().code == ErrorCode::InvalidInput);
    CHECK(ServerName("https://romm.example/romm") == "romm.example/romm");
    CHECK(CheckGridKey(kKey));
    CHECK_FALSE(CheckGridKey("abc"));
    CHECK_FALSE(CheckGridKey({}));
}

namespace {

/// A RomM server's sign-in: `polls` are its answers to the questions about the code, in order.
struct FakeRomM {
    std::vector<HttpResponse> polls;
    int check = 200;
    std::vector<HttpRequest> asked;
    std::vector<int> waits;
    int cancel_at = -1; ///< the wait that is cancelled
    std::string address, code;

    static HttpResponse Reply(int status, std::string body) {
        HttpResponse r;
        r.status = status;
        r.body = std::move(body);
        return r;
    }
    static HttpResponse Detail(const char* detail) {
        return Reply(400, std::string("{\"detail\":\"") + detail + "\"}");
    }
    static HttpResponse Approved() {
        return Reply(200, "{\"id\":1,\"access_token\":\"" + kToken +
                              "\",\"device_id\":\"d\",\"scopes\":[\"roms.read\"],"
                              "\"expires_at\":null}");
    }
    SignInIo Io() {
        return {[this](const HttpRequest& request) {
                    asked.push_back(request);
                    if (request.url.ends_with("/api/auth/device/init")) {
                        return Reply(201, R"({"device_code":"secret","user_code":"ABCD-EFGH",)"
                                          R"("verification_path_complete":"/pair?code=ABCD-EFGH",)"
                                          R"("expires_in":60,"interval":5})");
                    }
                    if (request.url.ends_with("/api/platforms")) {
                        return Reply(check, "[]");
                    }
                    const HttpResponse r =
                        polls.empty() ? Detail("authorization_pending") : polls.front();
                    if (!polls.empty()) {
                        polls.erase(polls.begin());
                    }
                    return r;
                },
                [this](std::chrono::seconds s) {
                    waits.push_back(static_cast<int>(s.count()));
                    return static_cast<int>(waits.size()) - 1 != cancel_at;
                },
                [this](const std::string& a, const std::string& c) {
                    address = a;
                    code = c;
                }};
    }
    SignInResult Run() {
        return SignInToRomM("https://romm.example", "azaharvr-1", Io());
    }
};

} // namespace

TEST_CASE("Cover logins: signing in to RomM", "[covers][logins]") {
    FakeRomM server;
    SECTION("allowed after a while") {
        HttpResponse lost;
        lost.failure = OnlineLibrary::TransportFailure::NoConnection;
        server.polls = {FakeRomM::Detail("authorization_pending"), FakeRomM::Detail("slow_down"),
                        lost, FakeRomM::Approved()};
        const auto result = server.Run();
        CHECK(result.end == SignInEnd::SignedIn);
        const bool token = result.token == kToken;
        CHECK(token);
        CHECK(server.address == "https://romm.example/pair"); // the code is told apart from it
        CHECK(server.code == "ABCD-EFGH");
        CHECK(server.waits == std::vector<int>{5, 5, 10, 10});
        // Only these scopes, and the token was tried before it counts
        const std::string& init = server.asked.front().body;
        CHECK(init.find(R"("requested_scopes":["me.read","platforms.read","roms.read"])") !=
              std::string::npos);
        CHECK(init.find("Azahar VR") != std::string::npos);
        CHECK(server.asked.back().url == "https://romm.example/api/platforms");
    }
    SECTION("the server does not take its own token") {
        server.polls = {FakeRomM::Approved()};
        server.check = 403;
        const auto result = server.Run();
        CHECK(result.end == SignInEnd::Failed);
        CHECK(result.error == ErrorCode::Forbidden);
        CHECK(result.token.empty());
    }
    SECTION("refused") {
        server.polls = {FakeRomM::Detail("access_denied")};
        CHECK(server.Run().end == SignInEnd::Denied);
    }
    SECTION("the code ran out") {
        server.polls = {FakeRomM::Detail("expired_token")};
        CHECK(server.Run().end == SignInEnd::Expired);
    }
    SECTION("nobody answers it") {
        CHECK(server.Run().end == SignInEnd::Expired);
        CHECK(server.waits.size() == 12); // 60 s, every 5
    }
    SECTION("cancelled") {
        server.cancel_at = 1;
        CHECK(server.Run().end == SignInEnd::Cancelled);
        CHECK(server.asked.size() == 2); // nothing after it
    }
    SECTION("no RomM there") {
        const SignInIo io{[](const HttpRequest&) { return FakeRomM::Reply(404, "x"); },
                          [](std::chrono::seconds) { return true; },
                          [](const std::string&, const std::string&) { FAIL("no code to show"); }};
        const auto result = SignInToRomM("https://romm.example", "azaharvr-1", io);
        CHECK(result.end == SignInEnd::Failed);
        CHECK(result.error == ErrorCode::NotFound);
    }
}
