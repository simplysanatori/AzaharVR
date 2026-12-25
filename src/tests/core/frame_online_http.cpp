// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// The HTTP function for the player's own servers (core/frame_online_http.h), against servers of
// this machine: no network. A Tailscale server is a TLS server here behind a SOCKS5 proxy here.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>
#include <thread>
#include <vector>
#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <catch2/catch_test_macros.hpp>
#include <httplib.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509v3.h>

#include "core/frame_online_http.h"
#include "core/mods/transfer.h"

using namespace Core::Online;
using OnlineLibrary::HttpRequest;
using OnlineLibrary::TransportFailure;

TEST_CASE("Online HTTP: whose address it is", "[covers][http]") {
    CHECK(HostOf("https://RomM.Example:8443/a?b") == "romm.example");
    CHECK(HostOf("romm.example/x") == "romm.example");
    CHECK(HostOf("http://[::1]:8080/") == "::1");
    CHECK(IsLoopback("http://localhost:8080"));
    CHECK(IsLoopback("127.0.0.1:8080/romm"));
    CHECK(IsLoopback("http://[::1]"));
    CHECK_FALSE(IsLoopback("http://localhost.example"));
    CHECK_FALSE(IsLoopback("http://localhost@romm.example"));
    CHECK_FALSE(IsLoopback("10.0.0.2"));
    CHECK(IsTailnetAddress("https://pc.tail1234.TS.net/romm"));
    CHECK(IsTailnetAddress("100.64.0.1:8080"));
    CHECK(IsTailnetAddress("100.127.255.254"));
    CHECK_FALSE(IsTailnetAddress("100.63.0.1"));
    CHECK_FALSE(IsTailnetAddress("100.128.0.1"));
    CHECK_FALSE(IsTailnetAddress("100.64.0.1.example"));
    CHECK_FALSE(IsTailnetAddress("https://ts.net.example/pc.ts.net"));
}

namespace {

/// Socks5Connect against `answers`: what it sent, and whether it was let through.
std::pair<std::string, bool> Socks(std::string answers, const std::string& host, std::uint16_t port,
                                   std::string* left = nullptr) {
    std::string sent;
    const bool ok = Socks5Connect(
        [&](const char* data, std::size_t size) {
            sent.append(data, size);
            return true;
        },
        [&](char* data, std::size_t size) {
            if (answers.size() < size) {
                return false;
            }
            answers.copy(data, size);
            answers.erase(0, size);
            return true;
        },
        host, port);
    if (left != nullptr) {
        *left = answers;
    }
    return {sent, ok};
}

template <std::size_t N>
std::string Bytes(const char (&text)[N]) {
    return std::string(text, N - 1);
}

} // namespace

TEST_CASE("Online HTTP: SOCKS5's bytes", "[covers][http]") {
    const std::string hello = Bytes("\x05\x01\x00");
    std::string left;
    // A name goes as a name (the proxy looks it up); the reply's own address is read to its end
    auto [sent, ok] = Socks(Bytes("\x05\x00\x05\x00\x00\x01\x7F\x00\x00\x01\x04\x1F") + "TLS",
                            "pc.ts.net", 443, &left);
    CHECK(ok);
    CHECK(sent == hello + Bytes("\x05\x01\x00\x03\x09") + "pc.ts.net" + Bytes("\x01\xBB"));
    CHECK(left == "TLS");
    std::tie(sent, ok) = Socks(Bytes("\x05\x00\x05\x00\x00\x03\x02"
                                     "ab\x04\x1F"),
                               "100.64.0.1", 8443, &left);
    CHECK(ok);
    CHECK(sent == hello + Bytes("\x05\x01\x00\x01\x64\x40\x00\x01\x20\xFB"));
    CHECK(left.empty());
    CHECK(Socks(Bytes("\x05\x00\x05\x00\x00\x04") + std::string(18, 'x'), "a", 1).second);
    CHECK_FALSE(Socks(Bytes("\x05\xFF"), "a", 1).second); // it wants a sign-in
    CHECK_FALSE(Socks("HTTP/1.1 400", "a", 1).second);    // no SOCKS5 there
    CHECK_FALSE(Socks(Bytes("\x05\x00\x05\x04\x00\x01") + std::string(6, 'x'), "a", 1).second);
    CHECK_FALSE(Socks(Bytes("\x05\x00\x05\x00\x00\x01\x7F"), "a", 1).second); // cut short
    CHECK_FALSE(Socks(Bytes("\x05\x00\x05\x00\x00\x09\x7F"), "a", 1).second);
    CHECK_FALSE(Socks({}, "a", 1).second);
    CHECK(Socks({}, std::string(256, 'a'), 1).first.empty());
}

namespace {

/// A server of this machine while the test runs.
template <typename Server>
struct Running {
    Server server;
    int port = 0;
    std::thread thread;
    template <typename... Args>
    explicit Running(Args&&... args) : server(std::forward<Args>(args)...) {}
    void Start() {
        port = server.bind_to_any_port("127.0.0.1");
        REQUIRE(port > 0);
        thread = std::thread([this] { server.listen_after_bind(); });
        server.wait_until_ready();
    }
    ~Running() {
        server.stop();
        if (thread.joinable()) {
            thread.join();
        }
    }
};

HttpRequest Ask(std::string url) {
    HttpRequest request;
    request.url = std::move(url);
    return request;
}

} // namespace

TEST_CASE("Online HTTP: OnlineLibrary's contract", "[covers][http]") {
    Running<httplib::Server> here;
    std::atomic_int elsewhere{0};
    std::string auth, type, body, target;
    here.server.Get("/a", [&](const httplib::Request& q, httplib::Response& r) {
        auth = q.get_header_value("Authorization");
        target = q.target;
        r.set_header("X-Test", "yes");
        r.set_content("hello", "text/plain");
    });
    here.server.Post("/p", [&](const httplib::Request& q, httplib::Response& r) {
        type = q.get_header_value("Content-Type");
        body = q.body;
        r.status = 400;
        r.set_content("{}", "application/json");
    });
    here.server.Get("/moved", [](const httplib::Request&, httplib::Response& r) {
        r.set_redirect("/elsewhere");
    });
    here.server.Get("/elsewhere",
                    [&](const httplib::Request&, httplib::Response&) { elsewhere++; });
    here.server.Get("/slow", [](const httplib::Request&, httplib::Response& r) {
        r.set_chunked_content_provider("text/plain", [](std::size_t, httplib::DataSink& sink) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            return sink.write("x", 1);
        });
    });
    here.Start();
    const std::string base = "http://127.0.0.1:" + std::to_string(here.port);
    const auto http = MakeHttp({.deadline = std::chrono::milliseconds(500)});

    HttpRequest request = Ask(base + "/a?ts=2020-01-02 03:04:05");
    request.headers = {{"Authorization", "Bearer x"}};
    auto reply = http(request);
    CHECK(reply.failure == TransportFailure::None);
    CHECK(reply.status == 200);
    CHECK(reply.body == "hello");
    CHECK(OnlineLibrary::FindHeader(reply.headers, "x-test") == "yes");
    CHECK(auth == "Bearer x");
    CHECK(target == "/a?ts=2020-01-02%2003:04:05"); // a RomM cover's address has a space

    request = Ask(base + "/a");
    request.max_bytes = 5;
    CHECK(http(request).status == 200);
    request.max_bytes = 4;
    CHECK(http(request).failure == TransportFailure::TooLarge);
    request.max_bytes = 0;
    request.progress = [](std::uint64_t, std::uint64_t) { return false; };
    CHECK(http(request).failure == TransportFailure::Cancelled);

    request = Ask(base + "/p");
    request.method = OnlineLibrary::Method::Post;
    request.headers = {{"Content-Type", "application/json"}};
    request.body = "{\"a\":1}";
    reply = http(request);
    CHECK(reply.status == 400); // any status comes back, with its body
    CHECK(reply.body == "{}");
    CHECK(type == "application/json");
    CHECK(body == request.body);

    reply = http(Ask(base + "/moved")); // the library's to follow
    CHECK(reply.status == 302);
    CHECK(OnlineLibrary::FindHeader(reply.headers, "Location") == "/elsewhere");
    CHECK(elsewhere == 0);

    const auto start = std::chrono::steady_clock::now();
    CHECK(http(Ask(base + "/slow")).failure == TransportFailure::NoConnection); // never ends
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));

    request = Ask(base + "/a"); // no downloads to a file
    request.output_path = "x";
    CHECK(http(request).failure == TransportFailure::Other);
    // Plain http leaves this machine for nobody; an address that is none
    for (const char* url : {"http://romm.example/", "http://100.64.0.1/", "ftp://127.0.0.1/", "",
                            "http://a@127.0.0.1/", "http://127.0.0.1:99999/", "http:///x"}) {
        CHECK(http(Ask(url)).failure == TransportFailure::Other);
    }
}

TEST_CASE("Online HTTP: stopped", "[covers][http]") {
    std::atomic_bool flag{false};
    Mods::Transfer::Stopper stopper{flag};
    const auto http = MakeHttp({.stopper = &stopper});
    stopper.Stop();
    CHECK(http(Ask("http://127.0.0.1:1/")).failure == TransportFailure::Cancelled);
    stopper.Reset();
    CHECK(http(Ask("http://127.0.0.1:1/")).failure == TransportFailure::NoConnection);
#ifndef _WIN32
    Running<httplib::Server> here;
    std::atomic_bool asked{false}, over{false};
    here.server.Get("/", [&](const httplib::Request&, httplib::Response&) {
        asked = true;
        while (!over) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });
    here.Start();
    std::thread quit([&] {
        while (!asked) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        stopper.Stop();
    });
    const auto start = std::chrono::steady_clock::now();
    CHECK(http(Ask("http://127.0.0.1:" + std::to_string(here.port))).failure ==
          TransportFailure::Cancelled);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
    quit.join();
    over = true;
#endif
}

#ifndef _WIN32
namespace {

/// A certificate for `name`, made for this test and signed by itself.
struct Certificate {
    EVP_PKEY* key = nullptr;
    X509* cert = X509_new();
    std::filesystem::path file; ///< in PEM: the client's only authority
    explicit Certificate(const std::string& name) {
        EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr);
        REQUIRE(EVP_PKEY_keygen_init(ctx) == 1);
        REQUIRE(EVP_PKEY_CTX_set_rsa_keygen_bits(ctx, 2048) == 1);
        REQUIRE(EVP_PKEY_keygen(ctx, &key) == 1);
        EVP_PKEY_CTX_free(ctx);
        X509_set_version(cert, 2);
        ASN1_INTEGER_set(X509_get_serialNumber(cert), 1);
        X509_gmtime_adj(X509_get_notBefore(cert), -3600);
        X509_gmtime_adj(X509_get_notAfter(cert), 3600);
        X509_set_pubkey(cert, key);
        X509_NAME* subject = X509_get_subject_name(cert);
        X509_NAME_add_entry_by_txt(subject, "CN", MBSTRING_ASC,
                                   reinterpret_cast<const unsigned char*>(name.c_str()), -1, -1, 0);
        X509_set_issuer_name(cert, subject);
        std::string alt = "DNS:" + name;
        X509_EXTENSION* ext =
            X509V3_EXT_conf_nid(nullptr, nullptr, NID_subject_alt_name, alt.data());
        REQUIRE(ext != nullptr);
        X509_add_ext(cert, ext, -1);
        X509_EXTENSION_free(ext);
        REQUIRE(X509_sign(cert, key, EVP_sha256()) > 0);
        file = std::filesystem::temp_directory_path() /
               ("azaharvr-http-test-" + std::to_string(::getpid()) + "-" + name + ".pem");
        FILE* out = std::fopen(file.c_str(), "wb");
        REQUIRE(out != nullptr);
        PEM_write_X509(out, cert);
        std::fclose(out);
    }
    ~Certificate() {
        std::filesystem::remove(file);
        X509_free(cert);
        EVP_PKEY_free(key);
    }
};

/// A SOCKS5 proxy: notes the names it is asked for, and leads each to `target` here (0: refuses).
struct Proxy {
    int fd = -1;
    std::uint16_t port = 0;
    int target;
    std::atomic_int asked{0};
    std::string last;
    std::thread thread;
    std::vector<std::thread> pipes;

    static sockaddr_in Here(int port) {
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = htons(static_cast<std::uint16_t>(port));
        return a;
    }
    static bool All(int from, char* data, std::size_t size) {
        return ::recv(from, data, size, MSG_WAITALL) == static_cast<ssize_t>(size);
    }
    static void Pipe(int from, int to) {
        char data[4096];
        for (ssize_t n; (n = ::recv(from, data, sizeof(data), 0)) > 0;) {
            if (::send(to, data, static_cast<std::size_t>(n), MSG_NOSIGNAL) != n) {
                break;
            }
        }
        ::shutdown(to, SHUT_WR);
    }

    explicit Proxy(int target_) : target{target_} {
        fd = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a = Here(0);
        REQUIRE(::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0);
        REQUIRE(::listen(fd, 8) == 0);
        socklen_t size = sizeof(a);
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &size);
        port = ntohs(a.sin_port);
        thread = std::thread([this] {
            for (int c; (c = ::accept(fd, nullptr, nullptr)) >= 0;) {
                pipes.emplace_back([this, c] { Serve(c); });
            }
        });
    }
    void Serve(int c) {
        char head[5];
        std::string name(255, '\0');
        char tail[2];
        if (All(c, head, 3) && ::send(c, "\x05\x00", 2, MSG_NOSIGNAL) == 2 && All(c, head, 5) &&
            head[3] == 3 && All(c, name.data(), static_cast<unsigned char>(head[4])) &&
            All(c, tail, 2)) {
            last = name.substr(0, static_cast<unsigned char>(head[4]));
            asked++;
            const int to = ::socket(AF_INET, SOCK_STREAM, 0);
            const sockaddr_in a = Here(target);
            if (target != 0 &&
                ::connect(to, reinterpret_cast<const sockaddr*>(&a), sizeof(a)) == 0) {
                ::send(c, "\x05\x00\x00\x01\x00\x00\x00\x00\x00\x00", 10, MSG_NOSIGNAL);
                std::thread back([&] { Pipe(to, c); });
                Pipe(c, to);
                back.join();
            } else {
                ::send(c, "\x05\x04\x00\x01\x00\x00\x00\x00\x00\x00", 10, MSG_NOSIGNAL);
            }
            ::close(to);
        }
        ::close(c);
    }
    ~Proxy() {
        ::shutdown(fd, SHUT_RDWR);
        thread.join();
        ::close(fd);
        for (std::thread& pipe : pipes) {
            pipe.join();
        }
    }
};

} // namespace

TEST_CASE("Online HTTP: a Tailscale server through the proxy", "[covers][http]") {
    const std::string name = "pc.tail1234.ts.net";
    Certificate cert(name);
    Running<httplib::SSLServer> server(cert.cert, cert.key);
    std::atomic_int hits{0};
    std::string host, root_auth = "none";
    server.server.Get("/", [&](const httplib::Request& q, httplib::Response&) {
        root_auth = q.get_header_value("Authorization");
    });
    server.server.Get("/api", [&](const httplib::Request& q, httplib::Response& r) {
        hits++;
        host = q.get_header_value("Host");
        r.set_content("games", "text/plain");
    });
    server.Start();
    Proxy proxy(server.port);

    // Directly the names lead here too, where nothing with this certificate listens: no lookups
    const std::map<std::string, std::string> hosts{{name, "127.0.0.1"},
                                                   {"other.tail1234.ts.net", "127.0.0.1"}};
    const auto http =
        MakeHttp({.proxy_port = proxy.port, .ca_file = cert.file.string(), .hosts = hosts});
    HttpRequest request = Ask("https://" + name + "/api");
    request.headers = {{"Authorization", "Bearer x"}};
    const auto reply = http(request);
    CHECK(reply.status == 200);
    CHECK(reply.body == "games");
    CHECK(host == name);
    CHECK(root_auth.empty());  // the first question carries nothing of the player's
    CHECK(proxy.last == name); // looked up by the proxy
    CHECK(proxy.asked == 2);
    CHECK(http(request).status == 200);
    CHECK(proxy.asked == 3); // asked about once

    // The certificate must be the server's own name's, through the proxy too
    CHECK(http(Ask("https://other.tail1234.ts.net/api")).failure == TransportFailure::NoConnection);
    CHECK(hits == 2);
    // And one an authority of ours signed
    const auto strict = MakeHttp({.proxy_port = proxy.port, .hosts = hosts});
    CHECK(strict(request).failure == TransportFailure::NoConnection);
    CHECK(hits == 2);
}

TEST_CASE("Online HTTP: directly where the proxy leads nowhere", "[covers][http]") {
    const std::string name = "pc.tail1234.ts.net";
    Certificate cert(name);
    Running<httplib::SSLServer> server(cert.cert, cert.key);
    server.server.Get("/api", [](const httplib::Request&, httplib::Response& r) {
        r.set_content("games", "text/plain");
    });
    server.Start();
    const std::string url = "https://" + name + ":" + std::to_string(server.port) + "/api";
    Proxy proxy(0);
    const auto http = MakeHttp(
        {.proxy_port = proxy.port, .ca_file = cert.file.string(), .hosts = {{name, "127.0.0.1"}}});
    CHECK(http(Ask(url)).body == "games");
    CHECK(proxy.asked == 1);
    CHECK(http(Ask(url)).body == "games");
    CHECK(proxy.asked == 1); // not asked again so soon
    // And with no proxy at all
    const auto none =
        MakeHttp({.proxy_port = 1, .ca_file = cert.file.string(), .hosts = {{name, "127.0.0.1"}}});
    CHECK(none(Ask(url)).body == "games");
}
#endif // _WIN32
