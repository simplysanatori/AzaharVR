// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <string>
#include <tuple>
#include <vector>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "common/logging/backend.h"
#include "common/frame_product.h"
#include "common/param_package.h"
#include "common/settings.h"
#include "frame_xr/input/controller_choice.h"
#include "core/frontend/input.h"
#include "frame_xr/input/default_bindings.h"
#include "input_common/frame_xr.h"

// AzaharFrame
using Catch::Approx;
namespace Fx = InputCommon::FrameXr;
using FrameXr::Input::AnalogControl;
using FrameXr::Input::Control;
using FrameXr::Input::ControlState;

namespace {

struct EngineScope {
    EngineScope() {
        Common::Log::DisableLoggingInTests();
        Fx::Register();
    }
    ~EngineScope() {
        Fx::Unregister();
    }
};

class RecordingSink final : public Fx::TouchSink {
public:
    void TouchPressed(float x, float y) override {
        log.push_back("press " + std::to_string(static_cast<int>(x)) + "," +
                      std::to_string(static_cast<int>(y)));
    }
    void TouchMoved(float x, float y) override {
        log.push_back("move " + std::to_string(static_cast<int>(x)) + "," +
                      std::to_string(static_cast<int>(y)));
    }
    void TouchReleased() override {
        log.push_back("release");
    }
    std::vector<std::string> log;
};

} // namespace

TEST_CASE("FrameXr engine: default profile devices follow the pad", "[frame_xr]") {
    EngineScope scope;
    const Fx::DefaultProfile profile = Fx::GetDefaultProfile();

    SECTION("every default-bound 3DS button has a frame_xr param") {
        using namespace Settings::NativeButton;
        for (const Values button : {A, B, X, Y, Up, Down, Left, Right, L, R, Start, Select, ZL,
                                    ZR}) {
            const Common::ParamPackage param{profile.buttons[button]};
            REQUIRE(param.Get("engine", "") == "frame_xr");
            REQUIRE(param.Has("button"));
        }
        // Home, Debug, Gpio14 and Power stay empty.
        REQUIRE(profile.buttons[Home].empty());
        REQUIRE(profile.buttons[Debug].empty());
        REQUIRE(profile.buttons[Gpio14].empty());
        REQUIRE(profile.buttons[Power].empty());
    }
    SECTION("a bound button follows its control") {
        const auto start = Input::CreateDevice<Input::ButtonDevice>(
            profile.buttons[Settings::NativeButton::Start]);
        REQUIRE_FALSE(start->GetStatus());
        ControlState state;
        state.Set(Control::Menu, true);
        Fx::GetPad().SetControls(state);
        REQUIRE(start->GetStatus());
        Fx::GetPad().ReleaseAll();
        REQUIRE_FALSE(start->GetStatus());
    }
    SECTION("the circle pad and C-stick follow the sticks") {
        const auto circle = Input::CreateDevice<Input::AnalogDevice>(
            profile.analogs[Settings::NativeAnalog::CirclePad]);
        const auto c_stick = Input::CreateDevice<Input::AnalogDevice>(
            profile.analogs[Settings::NativeAnalog::CStick]);
        ControlState state;
        state.SetStick(AnalogControl::StickL, {0.5f, -0.25f});
        state.SetStick(AnalogControl::StickR, {-1.0f, 1.0f});
        Fx::GetPad().SetControls(state);
        const auto [cx, cy] = circle->GetStatus();
        const auto [sx, sy] = c_stick->GetStatus();
        REQUIRE(cx == Approx(0.5f));
        REQUIRE(cy == Approx(-0.25f));
        REQUIRE(sx == Approx(-1.0f));
        REQUIRE(sy == Approx(1.0f));
        Fx::GetPad().ReleaseAll();
    }
    SECTION("a bad param reads as released") {
        const auto device = Input::CreateDevice<Input::ButtonDevice>("engine:frame_xr,button:99");
        REQUIRE_FALSE(device->GetStatus());
    }
    SECTION("L and R are the bumpers; the grips are unbound") {
        using namespace Settings::NativeButton;
        REQUIRE(Common::ParamPackage{profile.buttons[L]}.Get("button", -1) ==
                static_cast<int>(Control::BumperL));
        REQUIRE(Common::ParamPackage{profile.buttons[R]}.Get("button", -1) ==
                static_cast<int>(Control::BumperR));
        for (const std::string& button : profile.buttons) {
            const int index = Common::ParamPackage{button}.Get("button", -1);
            REQUIRE(index != static_cast<int>(Control::GripL));
            REQUIRE(index != static_cast<int>(Control::GripR));
        }
    }
    SECTION("MigrateGripBindings moves an older profile's L and R to the bumpers") {
        using namespace Settings::NativeButton;
        Settings::InputProfile input;
        input.buttons[L] = "button:8,engine:frame_xr";
        input.buttons[R] = "button:9,engine:frame_xr";
        input.buttons[ZL] = "button:10,engine:frame_xr";
        REQUIRE(Fx::MigrateGripBindings(input));
        REQUIRE(Common::ParamPackage{input.buttons[L]}.Get("button", -1) ==
                static_cast<int>(Control::BumperL));
        REQUIRE(Common::ParamPackage{input.buttons[R]}.Get("button", -1) ==
                static_cast<int>(Control::BumperR));
        REQUIRE(input.buttons[ZL] == "button:10,engine:frame_xr");
        // Nothing left to move, and a keyboard L stays alone.
        REQUIRE_FALSE(Fx::MigrateGripBindings(input));
        Settings::InputProfile keyboard;
        keyboard.buttons[L] = "code:81,engine:keyboard";
        REQUIRE_FALSE(Fx::MigrateGripBindings(keyboard));
        REQUIRE(keyboard.buttons[L] == "code:81,engine:keyboard");
    }
    SECTION("ApplyDefaultProfile fills only buttons and analogs") {
        Settings::InputProfile input;
        input.name = "mine";
        input.motion_device = "motion";
        Fx::ApplyDefaultProfile(input);
        REQUIRE(input.name == "mine");
        REQUIRE(input.motion_device == "motion");
        REQUIRE(Fx::ProfileUsesFrameXr(input));
        REQUIRE_FALSE(Fx::ProfileUsesFrameXr(Settings::InputProfile{}));
    }
    SECTION("Restore Defaults: a VR profile gets the VR defaults, a keyboard one is left alone") {
        Settings::InputProfile vr;
        Fx::ApplyDefaultProfile(vr);
        Settings::InputProfile defaults = vr;
        Settings::InputProfile keyboard;
        keyboard.buttons[Settings::NativeButton::L] = "code:81,engine:keyboard";

        // Keys mapped over some VR bindings in the dialog, saved profile still VR
        Settings::InputProfile shown = vr;
        shown.buttons[Settings::NativeButton::L] = "code:81,engine:keyboard";
        REQUIRE(Fx::RestoreVrDefaults(shown, vr, false));
        REQUIRE(shown.buttons == defaults.buttons);
        REQUIRE(shown.analogs == defaults.analogs);

        // Every VR binding cleared in the dialog, saved profile still VR
        Settings::InputProfile cleared;
        REQUIRE(Fx::RestoreVrDefaults(cleared, vr, false));
        REQUIRE(Fx::ProfileUsesFrameXr(cleared));

        // Clear All saves at once, so both are empty: only VR running tells it is the VR profile
        Settings::InputProfile empty_shown;
        const Settings::InputProfile empty_saved{};
        REQUIRE(Fx::RestoreVrDefaults(empty_shown, empty_saved, true));
        REQUIRE(empty_shown.buttons == defaults.buttons);
        Settings::InputProfile flat_shown;
        REQUIRE_FALSE(Fx::RestoreVrDefaults(flat_shown, empty_saved, false));

        // A keyboard profile: Azahar's own Restore Defaults
        Settings::InputProfile kb = keyboard;
        REQUIRE_FALSE(Fx::RestoreVrDefaults(kb, keyboard, false));
        REQUIRE(kb.buttons == keyboard.buttons);
    }
}

TEST_CASE("FrameXr engine: texts and pollers for the Controls dialog", "[frame_xr]") {
    EngineScope scope;
    const Common::ParamPackage menu{{"engine", "frame_xr"},
                                    {"button", std::to_string(static_cast<int>(Control::Menu))}};
    // AzaharFrame qtfit: named after the controllers (ButtonToText's own test below)
    const std::string menu_text = Fx::ButtonToText(menu);
    REQUIRE(menu_text.ends_with(" Menu"));
    REQUIRE(InputCommon::ButtonToText(menu) == menu_text);
    REQUIRE(Fx::ButtonToText(Common::ParamPackage{}) == "[not set]");

    std::vector<std::unique_ptr<InputCommon::Polling::DevicePoller>> pollers;
    Fx::AppendPollers(pollers, InputCommon::Polling::DeviceType::Button);
    REQUIRE(pollers.size() == 1);
    Fx::AppendPollers(pollers, InputCommon::Polling::DeviceType::Touchpad);
    REQUIRE(pollers.size() == 1);

    pollers[0]->Start();
    REQUIRE(pollers[0]->GetNextInput().Get("engine", "").empty()); // empty Serialize() is a placeholder
    ControlState state;
    state.Set(Control::B, true);
    Fx::GetPad().SetControls(state);
    const Common::ParamPackage got = pollers[0]->GetNextInput();
    REQUIRE(got.Get("engine", "") == "frame_xr");
    REQUIRE(got.Get("button", -1) == static_cast<int>(Control::B));
    // Held is not a new press.
    REQUIRE(pollers[0]->GetNextInput().Get("engine", "").empty()); // empty Serialize() is a placeholder
    pollers[0]->Stop();
    Fx::GetPad().ReleaseAll();
}

TEST_CASE("FrameXr engine: touch sink", "[frame_xr]") {
    RecordingSink sink;
    Fx::SendTouchPressed(1.0f, 2.0f); // no sink: ignored
    Fx::SetTouchSink(&sink);
    Fx::SendTouchPressed(10.0f, 20.0f);
    Fx::SendTouchMoved(30.0f, 40.0f);
    Fx::SendTouchReleased();
    Fx::SetTouchSink(nullptr);
    Fx::SendTouchPressed(5.0f, 5.0f);
    REQUIRE(sink.log == std::vector<std::string>{"press 10,20", "move 30,40", "release"});
}

TEST_CASE("FrameXr engine: motion device", "[frame_xr]") {
    EngineScope scope;

    SECTION("nobody feeding it reads as a 3DS lying flat and still") {
        Fx::GetMotion().Reset();
        const auto device = Input::CreateDevice<Input::MotionDevice>("engine:frame_xr");
        REQUIRE(device != nullptr);
        const auto [accel, gyro] = device->GetStatus();
        REQUIRE(accel.x == 0.0f);
        REQUIRE(accel.y == Approx(-1.0f));
        REQUIRE(accel.z == 0.0f);
        REQUIRE(gyro.x == 0.0f);
        REQUIRE(gyro.y == 0.0f);
        REQUIRE(gyro.z == 0.0f);
    }
    SECTION("the device follows what the XR thread writes, and Unregister resets it") {
        const auto device = Input::CreateDevice<Input::MotionDevice>("engine:frame_xr");
        Fx::GetMotion().Set(Common::Vec3f{0.0f, 0.0f, -1.0f}, Common::Vec3f{1.0f, 2.0f, 3.0f});
        auto [accel, gyro] = device->GetStatus();
        REQUIRE(accel.z == Approx(-1.0f));
        REQUIRE(gyro.y == Approx(2.0f));
        Fx::Unregister();
        std::tie(accel, gyro) = Fx::GetMotion().Get();
        REQUIRE(accel.y == Approx(-1.0f));
        REQUIRE(gyro.z == 0.0f);
        Fx::Register(); // EngineScope unregisters again
    }
    SECTION("UseFrameMotionDevice replaces the default, not the user's own choice") {
        Settings::InputProfile input;
        input.motion_device = "engine:motion_emu,update_period:100,sensitivity:0.01,tilt_clamp:90.0";
        REQUIRE(Fx::UseFrameMotionDevice(input));
        REQUIRE(Common::ParamPackage{input.motion_device}.Get("engine", "") == "frame_xr");
        REQUIRE_FALSE(Fx::UseFrameMotionDevice(input)); // already ours

        Settings::InputProfile empty;
        REQUIRE(Fx::UseFrameMotionDevice(empty));

        Settings::InputProfile udp;
        udp.motion_device = "engine:cemuhookudp,port:0";
        REQUIRE_FALSE(Fx::UseFrameMotionDevice(udp));
        REQUIRE(udp.motion_device == "engine:cemuhookudp,port:0");
    }
}

TEST_CASE("frame_xr engine: a profile for VR and one for a normal start", "[frame_xr][pcvr]") {
    namespace Fx = InputCommon::FrameXr;
    Settings::InputProfile keyboard{};
    Settings::InputProfile vr{};
    Fx::ApplyDefaultProfile(vr);
    REQUIRE_FALSE(Fx::FindProfile({}, true));
    REQUIRE_FALSE(Fx::FindProfile({keyboard}, true));
    REQUIRE_FALSE(Fx::FindProfile({vr}, false));
    REQUIRE(Fx::FindProfile({keyboard, vr}, true) == 1);
    REQUIRE(Fx::FindProfile({vr, keyboard, keyboard}, false) == 1);
}

TEST_CASE("FrameXr engine: Controls dialog names the button you press", "[frame_xr]") {
    // AzaharFrame qtfit
    namespace Fx = InputCommon::FrameXr;
    namespace In = ::FrameXr::Input;
    auto& v = Settings::values;
    const u32 type = v.vr_controller_type.GetValue();
    const u32 faces = v.vr_face_buttons.GetValue();
    const u32 pc_faces = v.vr_pc_face_buttons.GetValue();
    const bool seen = In::g_profile_seen.load();
    const auto scheme = In::g_active_scheme.load();
    const auto text = [](Control c) {
        return Fx::ButtonToText(
            Common::ParamPackage{{"engine", "frame_xr"}, {"button", std::to_string(static_cast<int>(c))}});
    };
    const Common::ParamPackage stick{{"engine", "frame_xr"},
                                     {"analog", std::to_string(static_cast<int>(AnalogControl::StickL))}};

    if constexpr (Common::FrameProduct::kHasControllerSchemes) {
        v.vr_controller_type.SetValue(2); // Meta Quest
        v.vr_pc_face_buttons.SetValue(0); // by label
        REQUIRE(text(Control::A) == "Quest A");
        REQUIRE(text(Control::BumperL) == "Quest Left Trigger"); // AzaharVR trigswap
        REQUIRE(text(Control::TriggerL) == "Quest Left Grip");
        REQUIRE(text(Control::View) == "Quest Right Stick Click");
        REQUIRE(text(Control::Menu) == "Quest Menu");
        REQUIRE(Fx::AnalogToText(stick, "up") == "Quest Left Stick Up");
        REQUIRE(Fx::BindingSource(stick) == "Meta Quest Controllers");
        v.vr_pc_face_buttons.SetValue(1); // by position: the 3DS A is the bottom button, A... B
        REQUIRE(text(Control::A) == "Quest B");
        REQUIRE(text(Control::X) == "Quest Y");
        v.vr_pc_face_buttons.SetValue(2); // alternate: B and Y swapped
        REQUIRE(text(Control::A) == "Quest A");
        REQUIRE(text(Control::B) == "Quest Y");
        REQUIRE(text(Control::Y) == "Quest B");

        v.vr_controller_type.SetValue(3); // Valve Index
        v.vr_pc_face_buttons.SetValue(0);
        REQUIRE(text(Control::Menu) == "Index Right Trackpad");

        v.vr_controller_type.SetValue(1); // Steam Frame: its own Face Buttons setting
        v.vr_face_buttons.SetValue(0);
        REQUIRE(text(Control::A) == "Frame B");
        REQUIRE(text(Control::BumperL) == "Frame Left Bumper");
        REQUIRE(text(Control::Menu) == "Frame Menu");
        REQUIRE(Fx::BindingSource(stick) == "Steam Frame Controllers");

        if constexpr (!Common::FrameProduct::kQuest) {
            v.vr_controller_type.SetValue(0); // Automatic, before VR has seen the controllers
            In::g_profile_seen.store(false);
            REQUIRE(text(Control::A) == "VR A");
            REQUIRE(Fx::BindingSource(stick) == "VR Controllers");
            In::g_profile_seen.store(true);
            In::g_active_scheme.store(In::ControllerScheme::Index);
            REQUIRE(text(Control::B) == "Index B");
        }
    } else {
        v.vr_face_buttons.SetValue(0); // by position
        REQUIRE(text(Control::A) == "Frame B");
        v.vr_face_buttons.SetValue(1); // by label
        REQUIRE(text(Control::A) == "Frame A");
        REQUIRE(text(Control::BumperL) == "Frame Left Bumper");
        REQUIRE(Fx::BindingSource(stick) == "Frame Controllers");
    }
    REQUIRE(Fx::BindingSource(Common::ParamPackage{{"engine", "keyboard"}, {"code", "65"}}) ==
            "Keyboard");
    REQUIRE(Fx::BindingSource(Common::ParamPackage{}).empty());

    v.vr_controller_type.SetValue(type);
    v.vr_face_buttons.SetValue(faces);
    v.vr_pc_face_buttons.SetValue(pc_faces);
    In::g_profile_seen.store(seen);
    In::g_active_scheme.store(scheme);
}

TEST_CASE("FrameXr engine: Share Buttons, one Frame button fires two 3DS buttons", "[frame_xr]") {
    EngineScope scope;
    // The Frame's B drives the 3DS's A (by position) and, shared, D-pad down (a drift trick).
    std::array<std::string, Settings::NativeButton::NumButtons> buttons;
    const auto bind = [&buttons](int ds_button, Control control) {
        Common::ParamPackage p;
        p.Set("engine", "frame_xr");
        p.Set("button", static_cast<int>(control));
        buttons[static_cast<std::size_t>(ds_button)] = p.Serialize();
    };
    bind(Settings::NativeButton::A, Control::B);
    bind(Settings::NativeButton::Down, Control::B);
    bind(Settings::NativeButton::B, Control::A);

    // The profile as saved and read again keeps both on the one control.
    const Fx::ProfileRoutes routes = Fx::RoutesOf(buttons, {});
    REQUIRE(routes.buttons[Settings::NativeButton::A] == static_cast<int>(Control::B));
    REQUIRE(routes.buttons[Settings::NativeButton::Down] == static_cast<int>(Control::B));

    const auto a = Input::CreateDevice<Input::ButtonDevice>(buttons[Settings::NativeButton::A]);
    const auto down = Input::CreateDevice<Input::ButtonDevice>(buttons[Settings::NativeButton::Down]);
    const auto b = Input::CreateDevice<Input::ButtonDevice>(buttons[Settings::NativeButton::B]);
    REQUIRE_FALSE(a->GetStatus());
    REQUIRE_FALSE(down->GetStatus());
    ControlState state;
    state.Set(Control::B, true);
    Fx::GetPad().SetControls(state);
    REQUIRE(a->GetStatus()); // one press, both controls
    REQUIRE(down->GetStatus());
    REQUIRE_FALSE(b->GetStatus()); // the Frame's A is not pressed
    Fx::GetPad().ReleaseAll();
    REQUIRE_FALSE(a->GetStatus());
    REQUIRE_FALSE(down->GetStatus());
}
