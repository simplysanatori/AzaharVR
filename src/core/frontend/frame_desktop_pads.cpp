// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include "common/param_package.h"
#include "core/frontend/frame_desktop_pads.h"

namespace Input::FrameDesktopPads {

namespace {

std::atomic<Source> g_source{nullptr};

struct Cache {
    std::mutex mutex;
    State state;
    std::chrono::steady_clock::time_point at{};
    bool valid = false;
};

Cache& TheCache() {
    static Cache cache;
    return cache;
}

class PadButton final : public ButtonDevice {
public:
    PadButton(std::unique_ptr<ButtonDevice> inner, int button)
        : inner(std::move(inner)), button(button) {}
    bool GetStatus() const override {
        if (inner && inner->GetStatus()) {
            return true;
        }
        return Read().buttons[static_cast<std::size_t>(button)];
    }

private:
    std::unique_ptr<ButtonDevice> inner;
    int button;
};

class PadAnalog final : public AnalogDevice {
public:
    PadAnalog(std::unique_ptr<AnalogDevice> inner, int analog)
        : inner(std::move(inner)), analog(analog) {}
    std::tuple<float, float> GetStatus() const override {
        const auto [x, y] = inner ? inner->GetStatus() : std::tuple<float, float>{0.0f, 0.0f};
        const auto [px, py] = Read().analogs[static_cast<std::size_t>(analog)];
        return std::hypot(px, py) > std::hypot(x, y) ? std::tuple<float, float>{px, py}
                                                     : std::tuple<float, float>{x, y};
    }

private:
    std::unique_ptr<AnalogDevice> inner;
    int analog;
};

} // namespace

void SetSource(Source source) {
    g_source.store(source);
    Cache& c = TheCache();
    std::scoped_lock lock{c.mutex};
    c.valid = false;
}

State Read() {
    const Source source = g_source.load();
    if (!source) {
        return {};
    }
    Cache& c = TheCache();
    std::scoped_lock lock{c.mutex};
    const auto now = std::chrono::steady_clock::now();
    if (!c.valid || now - c.at >= std::chrono::milliseconds(2)) {
        State s;
        if (!source(s)) {
            s = {};
        }
        c.state = s;
        c.at = now;
        c.valid = true;
    }
    return c.state;
}

bool Applies(const Settings::InputProfile& profile) {
    const auto controller = [](const std::string& text) {
        const Common::ParamPackage p{text};
        const std::string engine = p.Get("engine", "");
        if (engine == "sdl" || engine == "gcpad" || engine == "frame_xr") {
            return true;
        }
        if (engine == "analog_from_button") { // its directions and modifier are buttons
            for (const char* key : {"up", "down", "left", "right", "modifier"}) {
                const std::string e = Common::ParamPackage{p.Get(key, "")}.Get("engine", "");
                if (e == "sdl" || e == "gcpad" || e == "frame_xr") {
                    return true;
                }
            }
        }
        return false;
    };
    for (const std::string& b : profile.buttons) {
        if (controller(b)) {
            return false;
        }
    }
    for (const std::string& a : profile.analogs) {
        if (controller(a)) {
            return false;
        }
    }
    return true;
}

std::unique_ptr<ButtonDevice> WrapButton(std::unique_ptr<ButtonDevice> inner, int button,
                                         bool applies) {
    if (!applies || button < 0 || button >= Settings::NativeButton::NumButtons) {
        return inner;
    }
    return std::make_unique<PadButton>(std::move(inner), button);
}

std::unique_ptr<AnalogDevice> WrapAnalog(std::unique_ptr<AnalogDevice> inner, int analog,
                                         bool applies) {
    if (!applies || analog < 0 || analog >= Settings::NativeAnalog::NumAnalogs) {
        return inner;
    }
    return std::make_unique<PadAnalog>(std::move(inner), analog);
}

} // namespace Input::FrameDesktopPads
