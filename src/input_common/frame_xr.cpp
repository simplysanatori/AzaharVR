// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <cmath>
#include <cstring>
#include <atomic>
#include <mutex>
#include <optional>
#include "common/frame_product.h"                 // AzaharFrame qtfit
#include "common/settings.h"                      // AzaharFrame qtfit
#include "frame_xr/input/controller_choice.h"     // AzaharFrame qtfit
#include "frame_xr/input/default_bindings.h"
#include "frame_xr/input/stick_route.h"
#include "input_common/frame_xr.h"

// AzaharFrame
namespace InputCommon::FrameXr {

namespace {

using ::FrameXr::Input::AnalogControl;
using ::FrameXr::Input::Control;
using ::FrameXr::Input::ControlState;
using ::FrameXr::Input::kNumAnalogControls;
using ::FrameXr::Input::kNumControls;

std::uint64_t PackStick(float x, float y) {
    std::uint32_t xb = 0;
    std::uint32_t yb = 0;
    std::memcpy(&xb, &x, sizeof(xb));
    std::memcpy(&yb, &y, sizeof(yb));
    return (static_cast<std::uint64_t>(yb) << 32) | xb;
}

std::tuple<float, float> UnpackStick(std::uint64_t packed) {
    const std::uint32_t xb = static_cast<std::uint32_t>(packed & 0xFFFFFFFFu);
    const std::uint32_t yb = static_cast<std::uint32_t>(packed >> 32);
    float x = 0.0f;
    float y = 0.0f;
    std::memcpy(&x, &xb, sizeof(x));
    std::memcpy(&y, &yb, sizeof(y));
    return {x, y};
}

class FrameXrButton final : public Input::ButtonDevice {
public:
    explicit FrameXrButton(Control control_) : control(control_) {}

    bool GetStatus() const override {
        return GetPad().GetButton(control);
    }

private:
    Control control;
};

class FrameXrAnalog final : public Input::AnalogDevice {
public:
    // AzaharFrame padsui: `route` swaps or turns the axes round (Edit Controls' two pushes).
    FrameXrAnalog(AnalogControl control_, ::FrameXr::Input::StickRoute route_)
        : control(control_), route(route_) {}

    std::tuple<float, float> GetStatus() const override {
        const auto [x, y] = GetPad().GetStick(control);
        if (route.Plain()) {
            return {x, y};
        }
        const auto v = ::FrameXr::Input::ApplyStickRoute({x, y}, route);
        return {v.x, v.y};
    }

private:
    AnalogControl control;
    ::FrameXr::Input::StickRoute route;
};

class FrameXrMotion final : public Input::MotionDevice {
public:
    std::tuple<Common::Vec3<float>, Common::Vec3<float>> GetStatus() const override {
        return GetMotion().Get();
    }
};

class MotionFactory final : public Input::Factory<Input::MotionDevice> {
public:
    std::unique_ptr<Input::MotionDevice> Create(const Common::ParamPackage&) override {
        return std::make_unique<FrameXrMotion>();
    }
};

class ButtonFactory final : public Input::Factory<Input::ButtonDevice> {
public:
    std::unique_ptr<Input::ButtonDevice> Create(const Common::ParamPackage& params) override {
        const int index = params.Get("button", -1);
        if (index < 0 || index >= kNumControls) {
            return std::make_unique<Input::ButtonDevice>(); // reads as released
        }
        return std::make_unique<FrameXrButton>(static_cast<Control>(index));
    }
};

class AnalogFactory final : public Input::Factory<Input::AnalogDevice> {
public:
    std::unique_ptr<Input::AnalogDevice> Create(const Common::ParamPackage& params) override {
        const int index = params.Get("analog", -1);
        if (index < 0 || index >= kNumAnalogControls) {
            return std::make_unique<Input::AnalogDevice>(); // reads as centred
        }
        ::FrameXr::Input::StickRoute route; // AzaharFrame padsui
        route.stick = index;
        route.swap_xy = params.Get("swap_xy", 0) != 0;
        route.invert_x = params.Get("invert_x", 0) != 0;
        route.invert_y = params.Get("invert_y", 0) != 0;
        return std::make_unique<FrameXrAnalog>(static_cast<AnalogControl>(index), route);
    }
};

/// Records the next VR button that goes down.
class ButtonPoller final : public Polling::DevicePoller {
public:
    void Start() override {
        previous = GetPad().Snapshot();
        active = true;
    }
    void Stop() override {
        active = false;
    }
    Common::ParamPackage GetNextInput() override {
        if (!active) {
            return {};
        }
        const ControlState now = GetPad().Snapshot();
        Common::ParamPackage result;
        for (int i = 0; i < kNumControls; ++i) {
            const auto idx = static_cast<std::size_t>(i);
            if (now.buttons[idx] && !previous.buttons[idx]) {
                result = Common::ParamPackage{{"engine", "frame_xr"},
                                              {"button", std::to_string(i)}};
                break;
            }
        }
        previous = now;
        return result;
    }

private:
    ControlState previous;
    bool active = false;
};

/// Records the next VR stick pushed past halfway.
class AnalogPoller final : public Polling::DevicePoller {
public:
    void Start() override {
        active = true;
    }
    void Stop() override {
        active = false;
    }
    Common::ParamPackage GetNextInput() override {
        if (!active) {
            return {};
        }
        for (int i = 0; i < kNumAnalogControls; ++i) {
            const auto [x, y] = GetPad().GetStick(static_cast<AnalogControl>(i));
            if (std::hypot(x, y) > 0.5f) {
                return Common::ParamPackage{{"engine", "frame_xr"},
                                            {"analog", std::to_string(i)}};
            }
        }
        return {};
    }

private:
    bool active = false;
};

std::mutex sink_mutex;
std::mutex mouse_mutex; // AzaharFrame touchpad
MouseState mouse_state;
TouchSink* touch_sink = nullptr;

} // namespace

void PadState::SetControls(const ControlState& controls) {
    for (int i = 0; i < kNumControls; ++i) {
        buttons_[static_cast<std::size_t>(i)].store(controls.buttons[static_cast<std::size_t>(i)],
                                                    std::memory_order_relaxed);
    }
    for (int i = 0; i < kNumAnalogControls; ++i) {
        const auto& stick = controls.sticks[static_cast<std::size_t>(i)];
        sticks_[static_cast<std::size_t>(i)].store(PackStick(stick.x, stick.y),
                                                   std::memory_order_relaxed);
    }
    mic_blow_.store(controls.mic_blow, std::memory_order_relaxed);
    quick_menu_.store(controls.quick_menu, std::memory_order_relaxed);
    turn_page_.store(controls.turn_page, std::memory_order_relaxed);
}

void PadState::ReleaseAll() {
    SetControls(ControlState{});
}

bool PadState::GetButton(Control control) const {
    return buttons_[static_cast<std::size_t>(control)].load(std::memory_order_relaxed);
}

std::tuple<float, float> PadState::GetStick(AnalogControl control) const {
    return UnpackStick(sticks_[static_cast<std::size_t>(control)].load(std::memory_order_relaxed));
}

ControlState PadState::Snapshot() const {
    ControlState state;
    for (int i = 0; i < kNumControls; ++i) {
        state.buttons[static_cast<std::size_t>(i)] = GetButton(static_cast<Control>(i));
    }
    for (int i = 0; i < kNumAnalogControls; ++i) {
        const auto [x, y] = GetStick(static_cast<AnalogControl>(i));
        state.sticks[static_cast<std::size_t>(i)] = {x, y};
    }
    state.mic_blow = mic_blow_.load(std::memory_order_relaxed);
    state.quick_menu = quick_menu_.load(std::memory_order_relaxed);
    state.turn_page = turn_page_.load(std::memory_order_relaxed);
    return state;
}

PadState& GetPad() {
    static PadState pad;
    return pad;
}

void MotionState::Set(const Common::Vec3f& accel, const Common::Vec3f& gyro) {
    std::lock_guard lock{mutex_};
    accel_ = accel;
    gyro_ = gyro;
}

void MotionState::Reset() {
    Set(Common::Vec3f{0.0f, -1.0f, 0.0f}, Common::Vec3f{0.0f, 0.0f, 0.0f});
}

std::tuple<Common::Vec3f, Common::Vec3f> MotionState::Get() const {
    Common::Vec3f accel, gyro;
    std::shared_ptr<const GyroOverride> override_fn;
    {
        std::lock_guard lock{mutex_};
        accel = accel_;
        gyro = gyro_;
        override_fn = override_;
    }
    if (override_fn && *override_fn) {
        Common::Vec3f replaced = gyro;
        if ((*override_fn)(replaced)) { // AzaharFrame kiugyro
            gyro = replaced;
        }
    }
    return {accel, gyro};
}

void MotionState::SetGyroOverride(GyroOverride override_fn) {
    auto next = override_fn ? std::make_shared<const GyroOverride>(std::move(override_fn))
                            : std::shared_ptr<const GyroOverride>{};
    std::lock_guard lock{mutex_};
    override_ = std::move(next);
}

MotionState& GetMotion() {
    static MotionState motion;
    return motion;
}

void Register() {
    Input::RegisterFactory<Input::ButtonDevice>("frame_xr", std::make_shared<ButtonFactory>());
    Input::RegisterFactory<Input::AnalogDevice>("frame_xr", std::make_shared<AnalogFactory>());
    Input::RegisterFactory<Input::MotionDevice>("frame_xr", std::make_shared<MotionFactory>());
}

void Unregister() {
    Input::UnregisterFactory<Input::ButtonDevice>("frame_xr");
    Input::UnregisterFactory<Input::AnalogDevice>("frame_xr");
    Input::UnregisterFactory<Input::MotionDevice>("frame_xr");
    GetPad().ReleaseAll();
    GetMotion().Reset();
}

void SetTouchSink(TouchSink* sink) {
    std::lock_guard lock{sink_mutex};
    touch_sink = sink;
}

void SendTouchPressed(float x, float y) {
    std::lock_guard lock{sink_mutex};
    if (touch_sink) {
        touch_sink->TouchPressed(x, y);
    }
}

void SendTouchMoved(float x, float y) {
    std::lock_guard lock{sink_mutex};
    if (touch_sink) {
        touch_sink->TouchMoved(x, y);
    }
}

void SendTouchReleased() {
    std::lock_guard lock{sink_mutex};
    if (touch_sink) {
        touch_sink->TouchReleased();
    }
}

void SetMouseState(const MouseState& state) {
    std::lock_guard lock{mouse_mutex};
    mouse_state = state;
}

void ClearMouseState() {
    std::lock_guard lock{mouse_mutex};
    mouse_state = {};
}

MouseState GetMouseState() {
    std::lock_guard lock{mouse_mutex};
    return mouse_state;
}

namespace {
std::atomic<bool> vr_mouse_owned{false}; // AzaharFrame padsui
}

void SetVrMouseOwned(bool owned) {
    vr_mouse_owned.store(owned, std::memory_order_relaxed);
}

bool VrMouseOwned() {
    return vr_mouse_owned.load(std::memory_order_relaxed);
}

DefaultProfile GetDefaultProfile() {
    DefaultProfile profile;
    profile.name = "Azahar for Frame VR";
    for (const auto& binding : ::FrameXr::Input::kDefaultButtonBindings) {
        profile.buttons[binding.button] =
            Common::ParamPackage{{"engine", "frame_xr"},
                                 {"button", std::to_string(static_cast<int>(binding.control))}}
                .Serialize();
    }
    for (const auto& binding : ::FrameXr::Input::kDefaultAnalogBindings) {
        profile.analogs[binding.analog] =
            Common::ParamPackage{{"engine", "frame_xr"},
                                 {"analog", std::to_string(static_cast<int>(binding.control))}}
                .Serialize();
    }
    return profile;
}

void ApplyDefaultProfile(Settings::InputProfile& profile) {
    const DefaultProfile defaults = GetDefaultProfile();
    for (std::size_t i = 0; i < profile.buttons.size(); ++i) {
        profile.buttons[i] = defaults.buttons[i];
    }
    for (std::size_t i = 0; i < profile.analogs.size(); ++i) {
        profile.analogs[i] = defaults.analogs[i];
    }
}

bool MigrateGripBindings(Settings::InputProfile& profile) {
    using ::FrameXr::Input::Control;
    bool changed = false;
    const auto move = [&](Settings::NativeButton::Values button, Control from, Control to) {
        std::string& text = profile.buttons[button];
        const Common::ParamPackage param{text};
        if (param.Get("engine", "") == "frame_xr" &&
            param.Get("button", -1) == static_cast<int>(from)) {
            text = Common::ParamPackage{{"engine", "frame_xr"},
                                        {"button", std::to_string(static_cast<int>(to))}}
                       .Serialize();
            changed = true;
        }
    };
    move(Settings::NativeButton::L, Control::GripL, Control::BumperL);
    move(Settings::NativeButton::R, Control::GripR, Control::BumperR);
    return changed;
}

bool UseFrameMotionDevice(Settings::InputProfile& profile) {
    const Common::ParamPackage param{profile.motion_device};
    const std::string engine = param.Get("engine", "motion_emu");
    if (engine != "motion_emu") {
        return false; // the user picked something else (or it is already ours)
    }
    Common::ParamPackage frame_param;
    frame_param.Set("engine", "frame_xr");
    profile.motion_device = frame_param.Serialize();
    return true;
}

bool ProfileUsesFrameXr(const Settings::InputProfile& profile) {
    for (const std::string& button : profile.buttons) {
        if (Common::ParamPackage{button}.Get("engine", "") == "frame_xr") {
            return true;
        }
    }
    return false;
}

bool RestoreVrDefaults(Settings::InputProfile& shown, const Settings::InputProfile& saved,
                       bool vr_running) {
    if (!vr_running && !ProfileUsesFrameXr(shown) && !ProfileUsesFrameXr(saved)) {
        return false;
    }
    ApplyDefaultProfile(shown);
    return true;
}

std::optional<int> FindProfile(const std::vector<Settings::InputProfile>& profiles, bool vr) {
    for (std::size_t i = 0; i < profiles.size(); ++i) {
        if (ProfileUsesFrameXr(profiles[i]) == vr) {
            return static_cast<int>(i);
        }
    }
    return std::nullopt;
}

namespace {
std::mutex routes_mutex; // AzaharFrame pads
std::optional<ProfileRoutes> routes_set;
} // namespace

ProfileRoutes RoutesOf(const std::array<std::string, Settings::NativeButton::NumButtons>& buttons,
                       const std::array<std::string, Settings::NativeAnalog::NumAnalogs>& analogs) {
    ProfileRoutes routes;
    for (std::size_t i = 0; i < buttons.size(); i++) {
        const Common::ParamPackage param{buttons[i]};
        const int c = param.Get("engine", "") == "frame_xr" ? param.Get("button", -1) : -1;
        routes.buttons[i] = static_cast<std::int8_t>(c >= 0 && c < kNumControls ? c : -1);
    }
    for (std::size_t i = 0; i < analogs.size(); i++) {
        const Common::ParamPackage param{analogs[i]};
        const int a = param.Get("engine", "") == "frame_xr" ? param.Get("analog", -1) : -1;
        // AzaharFrame padsui: with the route's axes (stick_route.h).
        ::FrameXr::Input::StickRoute route;
        route.stick = a >= 0 && a < kNumAnalogControls ? a : -1;
        route.swap_xy = param.Get("swap_xy", 0) != 0;
        route.invert_x = param.Get("invert_x", 0) != 0;
        route.invert_y = param.Get("invert_y", 0) != 0;
        routes.analogs[i] = ::FrameXr::Input::EncodeStickRoute(route);
    }
    return routes;
}

void SetProfileRoutes(const ProfileRoutes& routes) {
    std::lock_guard lock{routes_mutex};
    routes_set = routes;
}

ProfileRoutes GetProfileRoutes() {
    {
        std::lock_guard lock{routes_mutex};
        if (routes_set) {
            return *routes_set;
        }
    }
    static const ProfileRoutes defaults = [] {
        const DefaultProfile profile = GetDefaultProfile();
        return RoutesOf(profile.buttons, profile.analogs);
    }();
    return defaults;
}

// AzaharFrame qtfit: Configure > Controls names a VR binding after the button you press: the
// controllers' short name and the physical button, as Edit Controls does in VR. Draft strings.
namespace {

using ::FrameXr::Input::ControllerScheme;

// The controllers the bindings are for: the Frame's on the Frame; on PC and Quest the Controllers
// setting, else the ones VR last saw; nothing before VR has seen any.
std::optional<ControllerScheme> KnownScheme() {
    if (!Common::FrameProduct::kHasControllerSchemes) {
        return ControllerScheme::Frame;
    }
    const u32 type = Settings::values.vr_controller_type.GetValue();
    if (type != 0) {
        return ::FrameXr::Input::ChosenScheme(type, ControllerScheme::Touch, true);
    }
    if (Common::FrameProduct::kQuest ||
        ::FrameXr::Input::g_profile_seen.load(std::memory_order_relaxed)) {
        return ::FrameXr::Input::g_active_scheme.load(std::memory_order_relaxed);
    }
    return std::nullopt;
}

const char* ShortName(std::optional<ControllerScheme> scheme) {
    if (!scheme) {
        return "VR";
    }
    switch (*scheme) {
    case ControllerScheme::Touch:
        return "Quest";
    case ControllerScheme::Index:
        return "Index";
    case ControllerScheme::Focus3:
        return "Vive";
    case ControllerScheme::Frame:
    default:
        return "Frame";
    }
}

// The face button you press for the virtual pad's `c`: Face Buttons by position swaps A and B, X
// and Y (mapper.cpp); Alternate swaps B and Y (pc_scheme.cpp). input_bridge.cpp picks the setting.
Control PhysicalFace(Control c, std::optional<ControllerScheme> scheme) {
    const bool pc = scheme && *scheme != ControllerScheme::Frame;
    const bool pc_unknown = !scheme && Common::FrameProduct::kHasControllerSchemes;
    bool by_position = false;
    bool alternate = false;
    if (pc || pc_unknown) {
        const u32 faces = Settings::values.vr_pc_face_buttons.GetValue();
        by_position = faces == 1;
        alternate = faces == 2;
    } else {
        by_position = Settings::values.vr_face_buttons.GetValue() == 0;
    }
    if (alternate) {
        c = c == Control::B ? Control::Y : c == Control::Y ? Control::B : c;
    }
    if (by_position) {
        switch (c) {
        case Control::A:
            return Control::B;
        case Control::B:
            return Control::A;
        case Control::X:
            return Control::Y;
        case Control::Y:
            return Control::X;
        default:
            break;
        }
    }
    return c;
}

std::string ControlText(Control c, std::optional<ControllerScheme> scheme) {
    c = PhysicalFace(c, scheme);
    // PC controllers (pc_scheme.h, Edit Controls' PcVrName): the grips are L and R, Select the
    // right stick click, Start the Menu role. Before VR has seen the controllers, as most of them.
    const bool pc = scheme ? *scheme != ControllerScheme::Frame
                           : Common::FrameProduct::kHasControllerSchemes;
    if (pc) {
        const bool swapped = // AzaharVR trigswap
            !scheme || ::FrameXr::Input::SchemeTable(*scheme).triggers_are_lr;
        switch (c) {
        case Control::BumperL:
            return swapped ? "Left Trigger" : "Left Grip";
        case Control::BumperR:
            return swapped ? "Right Trigger" : "Right Grip";
        case Control::TriggerL:
            return swapped ? "Left Grip" : "Left Trigger";
        case Control::TriggerR:
            return swapped ? "Right Grip" : "Right Trigger";
        case Control::View:
            return "Right Stick Click";
        case Control::Menu:
            return scheme == ControllerScheme::Index ? "Right Trackpad" : "Menu";
        default:
            break;
        }
    }
    return ::FrameXr::Input::ControlName(c);
}

} // namespace

std::string ButtonToText(const Common::ParamPackage& param) {
    const int index = param.Get("button", -1);
    if (index < 0 || index >= kNumControls) {
        return "[not set]";
    }
    const auto scheme = KnownScheme();
    return std::string(ShortName(scheme)) + " " +
           ControlText(static_cast<Control>(index), scheme);
}

std::string AnalogToText(const Common::ParamPackage& param, const std::string& dir) {
    const int index = param.Get("analog", -1);
    if (index < 0 || index >= kNumAnalogControls) {
        return "[not set]";
    }
    if (dir == "modifier") {
        return "[unused]";
    }
    const std::string name =
        std::string(ShortName(KnownScheme())) + " " +
        ::FrameXr::Input::AnalogControlName(static_cast<AnalogControl>(index));
    if (dir == "left") {
        return name + " Left";
    }
    if (dir == "right") {
        return name + " Right";
    }
    if (dir == "up") {
        return name + " Up";
    }
    if (dir == "down") {
        return name + " Down";
    }
    return {};
}

std::string BindingSource(const Common::ParamPackage& param) {
    const std::string engine = param.Get("engine", "");
    if (engine.empty()) {
        return {};
    }
    if (engine == "frame_xr") {
        const auto scheme = KnownScheme();
        if (!scheme) {
            return "VR Controllers";
        }
        return ::FrameXr::Input::ControllersDeviceName(*scheme,
                                                       Common::FrameProduct::kHasControllerSchemes);
    }
    if (engine == "keyboard") {
        return "Keyboard";
    }
    if (engine == "sdl") {
        return "Gamepad";
    }
    if (engine == "gcpad") {
        return "GameCube Adapter";
    }
    if (engine == "analog_from_button") {
        return {}; // each direction says its own
    }
    return engine;
}

void AppendPollers(std::vector<std::unique_ptr<Polling::DevicePoller>>& pollers,
                   Polling::DeviceType type) {
    switch (type) {
    case Polling::DeviceType::Button:
        pollers.push_back(std::make_unique<ButtonPoller>());
        break;
    case Polling::DeviceType::Analog:
        pollers.push_back(std::make_unique<AnalogPoller>());
        break;
    default:
        break;
    }
}

} // namespace InputCommon::FrameXr
