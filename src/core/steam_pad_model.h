// Copyright Azahar for Frame contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharVR padmodel: "Show Controllers" off also hides the Steam Controller that Controller Utils
// draws (a SteamVR overlay of its own; its tracking and buttons go on). That overlay's opacity is
// set once, when Controller Utils starts, so a helper process (this program,
// --frame-hide-pad-model FD) sets it to 0 while the model is not wanted and puts it back. The
// helper is a process of its own for two reasons: OpenVR stays out of the OpenXR program, and the
// model comes back when this program ends in any way (its socket closes).
// SteamVR is asked only while Controller Utils runs. Steam Frame only.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace SteamPadModel {

/// The few overlay calls the helper makes (a test's fake, or OpenVR's).
class Overlays {
public:
    virtual ~Overlays() = default;
    /// 0 when there is no such overlay.
    virtual std::uint64_t Find(const char* key) = 0;
    virtual bool GetAlpha(std::uint64_t overlay, float* alpha) = 0;
    virtual bool SetAlpha(std::uint64_t overlay, float alpha) = 0;
};

/// Keeps the model hidden or as it was. Update again and again: Controller Utils may start later,
/// or again with a new overlay.
class Hider {
public:
    explicit Hider(Overlays& overlays) : overlays(overlays) {}
    void Update(bool hide);

private:
    Overlays& overlays;
    std::uint64_t hidden = 0; ///< the overlay hidden here
    float before = 1.0f;      ///< its opacity before
};

/// The app's side: starts the helper the first time the model is to be hidden.
class Client {
public:
    Client() = default;
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    /// Each frame; costs nothing while `hide` stays the same.
    void Want(bool hide);
    /// The model is back and the helper ends.
    void Stop();

private:
    int socket = -1;
    int pid = -1;
    bool hidden = false;
    bool failed = false; ///< it could not be started, or ended: not tried again this session
};

/// --frame-hide-pad-model FD: reads '1' (hide) and '0' (show) until FD closes.
int RunCli(const std::vector<std::string>& args);

} // namespace SteamPadModel
