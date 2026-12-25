// Copyright Azahar for Frame contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#include "core/steam_pad_model.h"

#if defined(__linux__) && !defined(__ANDROID__)
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>
#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include "common/logging/log.h"
#include "core/frame_controller_models.h"
#endif

namespace SteamPadModel {

namespace {
constexpr const char* kModelOverlay = "controllerutils.body.0";
}

void Hider::Update(bool hide) {
    const std::uint64_t now = overlays.Find(kModelOverlay);
    if (now == 0) {
        hidden = 0;
        return;
    }
    if (!hide) {
        if (hidden == now && overlays.SetAlpha(now, before)) {
            hidden = 0;
        }
        return;
    }
    float alpha = 1.0f;
    if (!overlays.GetAlpha(now, &alpha)) {
        return;
    }
    if (hidden != now) {
        // Already 0: left so by a helper that was killed. Controller Utils' own is 1.
        before = alpha > 0.0f ? alpha : 1.0f;
        hidden = now;
    }
    if (alpha > 0.0f) {
        overlays.SetAlpha(now, 0.0f);
    }
}

#if defined(__linux__) && !defined(__ANDROID__)

namespace {

namespace fs = std::filesystem;

/// AZAHARFRAME_OPENVR_LIB: that library instead of SteamVR's, for a test on a desktop.
const char* TestLibrary() {
    const char* path = std::getenv("AZAHARFRAME_OPENVR_LIB");
    return path != nullptr && *path != '\0' ? path : nullptr;
}

bool ControllerUtilsRuns() {
    if (TestLibrary() != nullptr) {
        return true;
    }
    std::error_code ec;
    for (fs::directory_iterator it("/proc", ec), end; !ec && it != end; it.increment(ec)) {
        const std::string pid = it->path().filename().string();
        if (pid.empty() || pid[0] < '0' || pid[0] > '9') {
            continue;
        }
        std::ifstream f(it->path() / "comm");
        std::string name;
        // The kernel keeps 15 characters of "controller-utils".
        if (std::getline(f, name) && name == "controller-util") {
            return true;
        }
    }
    return false;
}

/// OpenVR's IVROverlay as its table of functions, in openvr.h's order (IVROverlay_028).
class OpenVr final : public Overlays {
public:
    ~OpenVr() override {
        Close();
    }

    bool Open() {
        if (table != nullptr) {
            return true;
        }
        std::vector<std::string> paths;
        if (const char* test = TestLibrary()) {
            paths.emplace_back(test);
        } else {
#ifdef __aarch64__
            constexpr const char* kSub = "/bin/linuxarm64/libopenvr_api.so";
#else
            constexpr const char* kSub = "/bin/linux64/libopenvr_api.so";
#endif
            paths.push_back(std::string("/opt/steamvr") + kSub);
            for (const std::string& root : FrameControllerModels::SteamVrRoots()) {
                paths.push_back(root + kSub);
            }
        }
        for (const std::string& path : paths) {
            library = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
            if (library != nullptr) {
                break;
            }
        }
        if (library == nullptr) {
            return Fail("SteamVR's OpenVR library was not found");
        }
        const auto init = reinterpret_cast<std::uint32_t (*)(int*, int)>(dlsym(library, "VR_InitInternal"));
        const auto get = reinterpret_cast<void* (*)(const char*, int*)>(dlsym(library, "VR_GetGenericInterface"));
        shutdown = reinterpret_cast<void (*)()>(dlsym(library, "VR_ShutdownInternal"));
        if (init == nullptr || get == nullptr || shutdown == nullptr) {
            shutdown = nullptr;
            return Fail("SteamVR's OpenVR library lacks its functions");
        }
        constexpr int kBackground = 3; // VRApplication_Background: never starts SteamVR
        int error = 0;
        init(&error, kBackground);
        if (error != 0) {
            shutdown = nullptr;
            return Fail("SteamVR refused the helper", error);
        }
        table = static_cast<void**>(get("FnTable:IVROverlay_028", &error));
        if (table == nullptr || error != 0) {
            table = nullptr;
            return Fail("SteamVR has no IVROverlay_028", error);
        }
        return true;
    }

    void Close() {
        table = nullptr;
        if (shutdown != nullptr) {
            shutdown();
            shutdown = nullptr;
        }
        if (library != nullptr) {
            dlclose(library);
            library = nullptr;
        }
    }

    std::uint64_t Find(const char* key) override {
        std::uint64_t handle = 0;
        std::string name(key);
        const auto call = reinterpret_cast<int (*)(char*, std::uint64_t*)>(table[0]);
        return call(name.data(), &handle) == 0 ? handle : 0;
    }
    bool GetAlpha(std::uint64_t overlay, float* alpha) override {
        return reinterpret_cast<int (*)(std::uint64_t, float*)>(table[17])(overlay, alpha) == 0;
    }
    bool SetAlpha(std::uint64_t overlay, float alpha) override {
        const int error = reinterpret_cast<int (*)(std::uint64_t, float)>(table[16])(overlay, alpha);
        if (error == 0 || !refused) { // a refusal is asked again every second: said once
            std::fprintf(stderr, "xr: Steam Controller model: opacity %.2f%s\n", alpha,
                         error == 0 ? "" : " refused");
        }
        refused = error != 0;
        return error == 0;
    }

private:
    bool Fail(const char* what, int error = 0) {
        std::fprintf(stderr, "xr: Steam Controller model: %s (%d)\n", what, error);
        Close();
        return false;
    }

    bool refused = false;
    void* library = nullptr;
    void (*shutdown)() = nullptr;
    void** table = nullptr;
};

} // namespace

Client::~Client() {
    Stop();
}

void Client::Want(bool hide) {
#ifdef AZAHARVR_PC // Controller Utils is the Steam Frame's
    if (TestLibrary() == nullptr) {
        return;
    }
#endif
    if (hide == hidden || failed) {
        return;
    }
    if (socket < 0) {
        int pair[2];
        if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) != 0) {
            failed = true;
            return;
        }
        // The child's end is its fd 3, whatever it is here (dup2 also clears close-on-exec; equal
        // numbers are cleared by the file action too).
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_adddup2(&actions, pair[1], 3);
        char program[] = "azahar", mode[] = "--frame-hide-pad-model", fd[] = "3";
        char* argv[] = {program, mode, fd, nullptr};
        pid_t child = -1;
        const int error = posix_spawn(&child, "/proc/self/exe", &actions, nullptr, argv, environ);
        posix_spawn_file_actions_destroy(&actions);
        close(pair[1]);
        if (error != 0) {
            close(pair[0]);
            failed = true;
            LOG_WARNING(Frontend, "xr: Steam Controller model: the helper did not start: {}",
                        std::strerror(error));
            return;
        }
        socket = pair[0];
        pid = child;
        LOG_INFO(Frontend, "xr: Steam Controller model: helper {} started", pid);
    }
    const char what = hide ? '1' : '0';
    if (send(socket, &what, 1, MSG_NOSIGNAL | MSG_DONTWAIT) != 1) {
        LOG_WARNING(Frontend, "xr: Steam Controller model: the helper is gone");
        Stop();
        failed = true;
        return;
    }
    hidden = hide;
}

void Client::Stop() {
    if (socket >= 0) {
        close(socket);
        socket = -1;
    }
    if (pid > 0) { // it puts the model back first: not waited for here
        std::thread([child = pid] {
            int status = 0;
            while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
            }
        }).detach();
        pid = -1;
    }
    hidden = false;
    failed = false;
}

int RunCli(const std::vector<std::string>& args) {
    const int fd = args.size() == 1 ? std::atoi(args[0].c_str()) : -1;
    if (fd < 3 || fcntl(fd, F_SETFD, FD_CLOEXEC) != 0) {
        std::fprintf(stderr, "usage: --frame-hide-pad-model FD (started by Azahar VR)\n");
        return 2;
    }
    OpenVr vr;
    Hider hider(vr);
    bool hide = false, open = false;
    int tries = 0;
    for (;;) {
        // Hiding: once a second for a Controller Utils that starts later. Else only a message.
        pollfd p{fd, POLLIN, 0};
        const int ready = poll(&p, 1, hide ? 1000 : -1);
        if (ready < 0 && errno != EINTR) {
            break;
        }
        if (ready > 0) {
            char what[16];
            const ssize_t n = read(fd, what, sizeof(what));
            if (n == 0 || (n < 0 && errno != EINTR)) {
                break; // Azahar VR closed it, or ended
            }
            if (n > 0) {
                hide = what[n - 1] == '1';
            }
        }
        if (!open && hide && tries < 5 && ControllerUtilsRuns()) {
            open = vr.Open();
            tries += open ? 0 : 1;
        }
        if (open) {
            hider.Update(hide);
        }
    }
    if (open) {
        hider.Update(false);
    }
    return 0;
}

#else

Client::~Client() = default;
void Client::Want(bool) {}
void Client::Stop() {}
int RunCli(const std::vector<std::string>&) {
    return 2;
}

#endif

} // namespace SteamPadModel
