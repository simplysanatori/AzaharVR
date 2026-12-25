// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// OnlineLibrary's HTTP (externals/online-library, its README is the contract), on httplib: for the
// player's own RomM server and SteamGridDB. Nothing of a request is ever logged: its headers carry
// the player's token or key, and the server's address is the player's own.
//
// https only, with certificate checks; plain http for this machine alone. No redirect is followed.
// A server of a Tailscale network is reached through Tailscale's SOCKS5 proxy where the server
// answers through it: Tailscale has no network device of its own on the Steam Frame.

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>

#include "OnlineLibrary/Common.h"

namespace Mods::Transfer {
class Stopper;
}

namespace Core::Online {

/// The host of an address, with or without what is around it, in lower case; an IPv6 one without
/// its brackets.
std::string HostOf(std::string_view address);
/// This machine: plain http is for it alone.
bool IsLoopback(std::string_view address);
/// A name or address of a Tailscale network ("pc.tail1234.ts.net", 100.64.0.0/10).
bool IsTailnetAddress(std::string_view address);

/// SOCKS5's CONNECT (RFC 1928, no sign-in) over a connection to the proxy: `send` and `receive`
/// take all the bytes or fail. A name goes to the proxy as it is: the proxy looks it up.
bool Socks5Connect(const std::function<bool(const char* data, std::size_t size)>& send,
                   const std::function<bool(char* data, std::size_t size)>& receive,
                   const std::string& host, std::uint16_t port);

struct HttpSetup {
    Mods::Transfer::Stopper* stopper =
        nullptr;                               ///< ends a request at once; it outlives the function
    std::uint16_t proxy_port = 1055;           ///< Tailscale's --socks5-server, on 127.0.0.1
    std::string ca_file;                       ///< "": the system's certificates
    std::chrono::milliseconds deadline{30000}; ///< of a whole request
    std::map<std::string, std::string> hosts;  ///< addresses by name, not looked up (tests)
};
/// The function for OnlineLibrary's clients. It blocks. Replies come back in memory only: a request
/// for a file (HttpRequest::output_path) fails.
OnlineLibrary::HttpFn MakeHttp(HttpSetup setup);

} // namespace Core::Online
