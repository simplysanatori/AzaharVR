// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#include "core/frame_online_http.h"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>
#include <httplib.h>

#include "common/request_path.h"
#include "core/cheats/online.h"
#include "core/mods/transfer.h"

namespace Core::Online {

namespace {

using Clock = std::chrono::steady_clock;
using OnlineLibrary::TransportFailure;

constexpr const char* kProxyHost = "127.0.0.1";
constexpr std::chrono::seconds kConnectTimeout{10};
constexpr std::chrono::seconds kStallTimeout{15}; ///< a read that gets nothing at all
constexpr std::chrono::seconds kProxyAskAgain{30};
/// For the requests that name no limit of their own.
constexpr std::uint64_t kMaxBytes = 16 * 1024 * 1024;

struct Url {
    bool https = false;
    std::string host; ///< no brackets
    int port = 0;
    std::string path;
};

std::optional<Url> ParseUrl(const std::string& text) {
    Url url;
    url.https = text.starts_with("https://");
    if (!url.https && !text.starts_with("http://")) {
        return std::nullopt;
    }
    const std::size_t begin = text.find("://") + 3;
    const std::size_t end = std::min(text.find_first_of("/?#", begin), text.size());
    const std::string authority = text.substr(begin, end - begin);
    if (authority.empty() || authority.find('@') != std::string::npos) {
        return std::nullopt;
    }
    url.host = HostOf(authority);
    url.port = url.https ? 443 : 80;
    const std::size_t colon = authority.rfind(':');
    const std::size_t bracket = authority.rfind(']');
    if (colon != std::string::npos && (bracket == std::string::npos || colon > bracket)) {
        const std::string port = authority.substr(colon + 1);
        if (port.empty() || port.size() > 5 ||
            port.find_first_not_of("0123456789") != std::string::npos) {
            return std::nullopt;
        }
        url.port = std::stoi(port);
    }
    if (url.host.empty() || url.port < 1 || url.port > 65535) {
        return std::nullopt;
    }
    url.path = text.substr(end, text.find('#', end) - end);
    if (!url.path.starts_with('/')) {
        url.path.insert(0, 1, '/');
    }
    return url;
}

/// https through the proxy: httplib makes the TLS connection over the socket this gives it, so the
/// certificate is checked for the server's own name.
class ProxiedClient final : public httplib::SSLClient {
public:
    ProxiedClient(const std::string& host, int port, std::uint16_t proxy_port_)
        : SSLClient(host, port), proxy_port{proxy_port_} {}

private:
    bool create_and_connect_socket(Socket& socket, httplib::Error& error) override {
        // With its own proxy set httplib connects there; without one it asks nothing of it (that
        // would be an HTTP proxy's CONNECT).
        proxy_host_ = kProxyHost;
        proxy_port_ = proxy_port;
        const bool connected = is_valid() && ClientImpl::create_and_connect_socket(socket, error);
        proxy_host_.clear();
        proxy_port_ = -1;
        if (!connected) {
            return false;
        }
        const auto end = Clock::now() + kConnectTimeout;
        const auto wait = [&](bool write) {
            const auto left =
                std::chrono::duration_cast<std::chrono::microseconds>(end - Clock::now());
            if (left.count() <= 0) {
                return false;
            }
            const auto s = static_cast<time_t>(left.count() / 1000000);
            const auto us = static_cast<time_t>(left.count() % 1000000);
            return (write ? httplib::detail::select_write(socket.sock, s, us)
                          : httplib::detail::select_read(socket.sock, s, us)) > 0;
        };
        const auto send = [&](const char* data, std::size_t size) {
            while (size > 0) {
                const auto n = wait(true) ? httplib::detail::send_socket(socket.sock, data, size,
                                                                         CPPHTTPLIB_SEND_FLAGS)
                                          : -1;
                if (n <= 0) {
                    return false;
                }
                data += n;
                size -= static_cast<std::size_t>(n);
            }
            return true;
        };
        const auto receive = [&](char* data, std::size_t size) {
            while (size > 0) {
                const auto n = wait(false) ? httplib::detail::read_socket(socket.sock, data, size,
                                                                          CPPHTTPLIB_RECV_FLAGS)
                                           : -1;
                if (n <= 0) {
                    return false;
                }
                data += n;
                size -= static_cast<std::size_t>(n);
            }
            return true;
        };
        if (Socks5Connect(send, receive, host_, static_cast<std::uint16_t>(port_))) {
            return true;
        }
        shutdown_socket(socket);
        close_socket(socket);
        error = httplib::Error::Connection;
        return false;
    }

    std::uint16_t proxy_port;
};

/// One MakeHttp's: which way its Tailscale server is reached.
struct State {
    HttpSetup setup;
    std::mutex mutex;
    std::string origin; ///< the server asked about
    bool proxied = false;
    Clock::time_point asked;
};

struct Reply {
    httplib::Result result;
    std::string body;
    bool too_large = false, cancelled = false, late = false;
};

Reply Send(const State& state, const Url& url, bool proxied,
           const OnlineLibrary::HttpRequest& request) {
    Reply reply;
    const HttpSetup& setup = state.setup;
    Mods::Transfer::Stopper* const stopper = setup.stopper;
    std::unique_ptr<httplib::ClientImpl> client;
    if (url.https) {
        const char* const ca =
            setup.ca_file.empty() ? Cheats::Online::CaBundle() : setup.ca_file.c_str();
        if (ca == nullptr) {
            return reply;
        }
        client = proxied ? std::make_unique<ProxiedClient>(url.host, url.port, setup.proxy_port)
                         : std::make_unique<httplib::SSLClient>(url.host, url.port);
        client->set_ca_cert_path(ca);
        client->enable_server_certificate_verification(true);
    } else {
        client = std::make_unique<httplib::ClientImpl>(url.host, url.port);
    }
    client->set_connection_timeout(kConnectTimeout);
    client->set_read_timeout(std::min<std::chrono::milliseconds>(kStallTimeout, setup.deadline));
    client->set_write_timeout(kStallTimeout);
    client->set_follow_location(false);
    client->set_url_encode(false); // common/request_path.h
    const bool known = setup.hosts.contains(url.host);
    if (known) {
        client->set_hostname_addr_map(setup.hosts);
    }
    if (stopper != nullptr) {
        if (!proxied && !known) { // as Mods::Transfer::Prepare: a lookup that can be stopped
            const auto address = Mods::Transfer::ResolveHost(url.host, stopper->Flag());
            if (!address) {
                return reply;
            }
            client->set_hostname_addr_map({{url.host, *address}});
        }
        client->set_socket_options(
            [stopper](socket_t sock) { stopper->Watch(static_cast<int>(sock)); });
    }

    httplib::Request out;
    out.method = request.method == OnlineLibrary::Method::Post ? "POST" : "GET";
    out.path = Common::RequestPath(url.path);
    for (const OnlineLibrary::Header& header : request.headers) {
        out.headers.emplace(header.name, header.value);
    }
    out.body = request.body;
    const std::uint64_t max = request.max_bytes != 0 ? request.max_bytes : kMaxBytes;
    const auto end = Clock::now() + setup.deadline;
    out.response_handler = [](const httplib::Response&) { return true; };
    out.content_receiver = [&](const char* data, std::size_t size, std::uint64_t,
                               std::uint64_t total) {
        reply.too_large = reply.body.size() + size > max;
        reply.late = Clock::now() >= end;
        if (reply.too_large || reply.late) {
            return false;
        }
        reply.body.append(data, size);
        reply.cancelled = request.progress && !request.progress(reply.body.size(), total);
        return !reply.cancelled;
    };
    reply.result = client->send(out);
    Mods::Transfer::Finish(stopper);
    return reply;
}

/// Whether the server is asked through the proxy: it is where it answers through it. Asked once,
/// and again a while after a no.
bool UseProxy(State& state, const Url& url) {
    std::scoped_lock lock{state.mutex};
    const std::string origin = url.host + ':' + std::to_string(url.port);
    const auto now = Clock::now();
    if (state.origin == origin && (state.proxied || now - state.asked < kProxyAskAgain)) {
        return state.proxied;
    }
    OnlineLibrary::HttpRequest hello; // nothing of the player's in it
    Url root = url;
    root.path = "/";
    const Reply reply = Send(state, root, true, hello);
    // Too large a page is an answer too
    state.proxied = static_cast<bool>(reply.result) || reply.too_large;
    state.origin = origin;
    state.asked = Clock::now();
    return state.proxied;
}

OnlineLibrary::HttpResponse Request(State& state, const OnlineLibrary::HttpRequest& request) {
    OnlineLibrary::HttpResponse answer;
    const auto failed = [&answer](TransportFailure failure) {
        answer = {};
        answer.failure = failure;
        return answer;
    };
    const auto url = ParseUrl(request.url);
    if (!url || !request.output_path.empty() || (!url->https && !IsLoopback(url->host))) {
        return failed(TransportFailure::Other);
    }
    const auto stopped = [&state] {
        return state.setup.stopper != nullptr && state.setup.stopper->Stopped();
    };
    if (stopped()) {
        return failed(TransportFailure::Cancelled);
    }
    const bool proxied = url->https && IsTailnetAddress(url->host) && UseProxy(state, *url);
    Reply reply = Send(state, *url, proxied, request);
    if (stopped() || reply.cancelled) {
        return failed(TransportFailure::Cancelled);
    }
    if (reply.too_large) {
        return failed(TransportFailure::TooLarge);
    }
    if (!reply.result) {
        if (proxied) { // the proxy may be gone: asked about again the next time
            std::scoped_lock lock{state.mutex};
            state.origin.clear();
            state.proxied = false;
        }
        return failed(TransportFailure::NoConnection);
    }
    answer.status = reply.result->status;
    for (const auto& [name, value] : reply.result->headers) {
        answer.headers.push_back({name, value});
    }
    answer.body = std::move(reply.body);
    return answer;
}

} // namespace

std::string HostOf(std::string_view address) {
    if (const auto scheme = address.find("://"); scheme != std::string_view::npos) {
        address.remove_prefix(scheme + 3);
    }
    address = address.substr(0, address.find_first_of("/?#"));
    if (const auto user = address.rfind('@'); user != std::string_view::npos) {
        address.remove_prefix(user + 1);
    }
    if (address.starts_with('[')) {
        address = address.substr(1, address.find(']') - 1);
    } else {
        address = address.substr(0, address.find(':'));
    }
    std::string host(address);
    for (char& c : host) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return host;
}

bool IsLoopback(std::string_view address) {
    const std::string host = HostOf(address);
    return host == "localhost" || host == "127.0.0.1" || host == "::1";
}

bool IsTailnetAddress(std::string_view address) {
    const std::string host = HostOf(address);
    if (host.ends_with(".ts.net")) {
        return true;
    }
    unsigned a = 0, b = 0, c = 0, d = 0;
    char end = 0;
    return std::sscanf(host.c_str(), "%3u.%3u.%3u.%3u%c", &a, &b, &c, &d, &end) == 4 && a == 100 &&
           b >= 64 && b <= 127 && c <= 255 && d <= 255;
}

bool Socks5Connect(const std::function<bool(const char* data, std::size_t size)>& send,
                   const std::function<bool(char* data, std::size_t size)>& receive,
                   const std::string& host, std::uint16_t port) {
    if (host.empty() || host.size() > 255) {
        return false;
    }
    // Version 5, one way to sign in: none
    char reply[4] = {};
    if (!send("\x05\x01\x00", 3) || !receive(reply, 2) || reply[0] != 5 || reply[1] != 0) {
        return false;
    }
    // CONNECT to an IPv4 or IPv6 address, or to a name
    std::string request("\x05\x01\x00", 3);
    unsigned char ip[16];
    if (inet_pton(AF_INET, host.c_str(), ip) == 1) {
        request += '\x01';
        request.append(reinterpret_cast<const char*>(ip), 4);
    } else if (inet_pton(AF_INET6, host.c_str(), ip) == 1) {
        request += '\x04';
        request.append(reinterpret_cast<const char*>(ip), 16);
    } else {
        request += '\x03';
        request += static_cast<char>(host.size());
        request += host;
    }
    request += static_cast<char>(port >> 8);
    request += static_cast<char>(port & 0xFF);
    if (!send(request.data(), request.size()) || !receive(reply, 4) || reply[0] != 5 ||
        reply[1] != 0) {
        return false;
    }
    // The address the proxy connected from: not needed, but the server's first bytes are after it
    std::size_t rest = 0;
    if (reply[3] == 1) {
        rest = 4;
    } else if (reply[3] == 4) {
        rest = 16;
    } else if (char size = 0; reply[3] == 3 && receive(&size, 1)) {
        rest = static_cast<unsigned char>(size);
    } else {
        return false;
    }
    char skipped[255 + 2];
    return receive(skipped, rest + 2);
}

OnlineLibrary::HttpFn MakeHttp(HttpSetup setup) {
    auto state = std::make_shared<State>();
    state->setup = std::move(setup);
    return [state](const OnlineLibrary::HttpRequest& request) {
        try {
            return Request(*state, request);
        } catch (const std::exception&) {
            Mods::Transfer::Finish(state->setup.stopper);
            OnlineLibrary::HttpResponse failed;
            failed.failure = TransportFailure::Other;
            return failed;
        }
    };
}

} // namespace Core::Online
