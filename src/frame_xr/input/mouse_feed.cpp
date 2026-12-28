// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <cmath>
#include <cstddef>
#include <mutex>
#include "frame_xr/input/mouse_feed.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <future>
#include <thread>
#include <utility>
#include <vector>
#endif

namespace FrameXr::Input::MouseFeed {

namespace {

struct State {
    std::mutex mutex;
    MouseRaw raw;
    std::string name;
    // What is less than a whole count or notch, kept for the next event.
    float rest_x = 0.0f;
    float rest_y = 0.0f;
    float rest_wheel = 0.0f;
};

State& Get() {
    static State state;
    return state;
}

int64_t Whole(float& rest, float add) {
    rest += add;
    const float whole = std::trunc(rest);
    rest -= whole;
    return static_cast<int64_t>(whole);
}

#ifdef _WIN32

/// A thread with a window of its own that gets Raw Input. Only while one of Azahar's windows is
/// in front: a click meant for another program is not a touch.
class Reader {
public:
    void Start() {
        std::scoped_lock lock{mutex_};
        if (started_) {
            return;
        }
        started_ = true;
        std::promise<DWORD> ready;
        auto id = ready.get_future();
        thread_ = std::thread([ready = std::move(ready)]() mutable { Run(ready); });
        thread_id_ = id.get();
    }

    void Stop() {
        std::scoped_lock lock{mutex_};
        if (thread_.joinable()) {
            PostThreadMessageW(thread_id_, WM_QUIT, 0, 0);
            thread_.join();
        }
        started_ = false;
    }

    ~Reader() {
        Stop();
    }

private:
    static constexpr UINT_PTR kTimer = 1;

    static LRESULT CALLBACK Proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
        switch (message) {
        case WM_INPUT:
            Take(reinterpret_cast<HRAWINPUT>(lparam));
            break; // DefWindowProc cleans up
        case WM_INPUT_DEVICE_CHANGE:
            Look();
            return 0;
        case WM_TIMER:
            if (!InFront()) {
                Buttons(0); // let go while another window has the mouse
            }
            return 0;
        default:
            break;
        }
        return DefWindowProcW(window, message, wparam, lparam);
    }

    static bool InFront() {
        DWORD process = 0;
        const HWND front = GetForegroundWindow();
        if (front) {
            GetWindowThreadProcessId(front, &process);
        }
        return process == GetCurrentProcessId();
    }

    static void Take(HRAWINPUT handle) {
        RAWINPUT input;
        UINT size = sizeof(input);
        if (GetRawInputData(handle, RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER)) ==
                static_cast<UINT>(-1) ||
            input.header.dwType != RIM_TYPEMOUSE || !InFront()) {
            return;
        }
        const RAWMOUSE& m = input.data.mouse;
        // An absolute one is a tablet or a remote desktop's: no counts to go by.
        if ((m.usFlags & MOUSE_MOVE_ABSOLUTE) == 0 && (m.lLastX != 0 || m.lLastY != 0)) {
            Move(static_cast<float>(m.lLastX), static_cast<float>(m.lLastY));
        }
        const USHORT flags = m.usButtonFlags;
        if (flags & RI_MOUSE_WHEEL) {
            Wheel(static_cast<float>(static_cast<SHORT>(m.usButtonData)) /
                  static_cast<float>(WHEEL_DELTA));
        }
        static constexpr USHORT kDown[]{RI_MOUSE_LEFT_BUTTON_DOWN, RI_MOUSE_RIGHT_BUTTON_DOWN,
                                        RI_MOUSE_MIDDLE_BUTTON_DOWN, RI_MOUSE_BUTTON_4_DOWN,
                                        RI_MOUSE_BUTTON_5_DOWN};
        static constexpr USHORT kUp[]{RI_MOUSE_LEFT_BUTTON_UP, RI_MOUSE_RIGHT_BUTTON_UP,
                                      RI_MOUSE_MIDDLE_BUTTON_UP, RI_MOUSE_BUTTON_4_UP,
                                      RI_MOUSE_BUTTON_5_UP};
        State& s = Get();
        std::scoped_lock lock{s.mutex};
        for (std::size_t b = 0; b < s.raw.buttons.size(); b++) {
            if (flags & kDown[b]) {
                s.raw.buttons[b] = true;
            }
            if (flags & kUp[b]) {
                s.raw.buttons[b] = false;
            }
        }
    }

    /// Whether there is a mouse.
    static void Look() {
        UINT count = 0;
        GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST));
        std::vector<RAWINPUTDEVICELIST> list(count + 4u);
        count = static_cast<UINT>(list.size());
        const UINT got = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
        bool mouse = false;
        for (UINT i = 0; got != static_cast<UINT>(-1) && i < got; i++) {
            mouse = mouse || list[i].dwType == RIM_TYPEMOUSE;
        }
        Present(mouse, "Mouse");
    }

    static void Run(std::promise<DWORD>& ready) {
        const HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSW wc{};
        wc.lpfnWndProc = &Reader::Proc;
        wc.hInstance = instance;
        wc.lpszClassName = L"AzaharVrMouse";
        RegisterClassW(&wc);
        const HWND window = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                            nullptr, instance, nullptr);
        MSG message;
        PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // makes the queue
        ready.set_value(GetCurrentThreadId());
        if (!window) {
            return;
        }
        RAWINPUTDEVICE device{};
        device.usUsagePage = 0x01; // generic desktop
        device.usUsage = 0x02;     // mouse
        device.dwFlags = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
        device.hwndTarget = window;
        if (RegisterRawInputDevices(&device, 1, sizeof(device))) {
            Look();
            SetTimer(window, kTimer, 250, nullptr);
            while (GetMessageW(&message, nullptr, 0, 0) > 0) {
                DispatchMessageW(&message);
            }
            KillTimer(window, kTimer);
            device.dwFlags = RIDEV_REMOVE;
            device.hwndTarget = nullptr;
            RegisterRawInputDevices(&device, 1, sizeof(device));
        }
        Present(false, {});
        DestroyWindow(window);
        UnregisterClassW(wc.lpszClassName, instance);
    }

    std::mutex mutex_;
    std::thread thread_;
    DWORD thread_id_ = 0;
    bool started_ = false;
};

Reader& TheReader() {
    Get(); // made first, so gone last
    static Reader reader;
    return reader;
}

#endif

} // namespace

MouseRaw Read() {
#ifdef _WIN32
    TheReader().Start();
#endif
    State& s = Get();
    std::scoped_lock lock{s.mutex};
    return s.raw;
}

std::string Name() {
    State& s = Get();
    std::scoped_lock lock{s.mutex};
    return s.name;
}

void Move(float dx, float dy) {
    State& s = Get();
    std::scoped_lock lock{s.mutex};
    s.raw.x += Whole(s.rest_x, dx);
    s.raw.y += Whole(s.rest_y, dy);
}

void Wheel(float notches) {
    State& s = Get();
    std::scoped_lock lock{s.mutex};
    const int64_t whole = Whole(s.rest_wheel, notches);
    if (whole > 0) {
        s.raw.wheel_up += whole;
    } else {
        s.raw.wheel_down -= whole;
    }
}

void Buttons(unsigned buttons) {
    State& s = Get();
    std::scoped_lock lock{s.mutex};
    for (std::size_t b = 0; b < s.raw.buttons.size(); b++) {
        s.raw.buttons[b] = ((buttons >> b) & 1u) != 0;
    }
}

void Present(bool present, const std::string& name) {
    State& s = Get();
    std::scoped_lock lock{s.mutex};
    s.raw.present = present;
    s.name = present ? name : std::string{};
    if (!present) {
        s.raw.buttons = {};
    }
}

void Stop() {
#ifdef _WIN32
    TheReader().Stop();
#endif
}

} // namespace FrameXr::Input::MouseFeed
