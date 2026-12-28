// Copyright 2014-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <string>
#include <unordered_map>
#include <vector>
#include "audio_core/input_details.h"
#include "audio_core/sink_details.h"
#include "common/common_types.h"
#include "common/frame_product.h" // AzaharVR: 60 FPS's default
#include "common/console_group.h"
#include "common/setting_keys.h"
#include "common/string_util.h"
#include "core/hle/service/cam/cam_params.h"

namespace Settings {

bool IsRuntimeSettingUpdateAllowed(const std::string& label);

class RuntimeSettingsGuard {
public:
    explicit RuntimeSettingsGuard(const std::vector<std::string>& non_runtime_editable_keys);
    ~RuntimeSettingsGuard();

    RuntimeSettingsGuard(const RuntimeSettingsGuard&) = delete;
    RuntimeSettingsGuard& operator=(const RuntimeSettingsGuard&) = delete;

private:
    const std::vector<std::string>* previous_keys;
};

enum class GraphicsAPI {
    Software = 0,
    OpenGL = 1,
    Vulkan = 2,
};

enum class InitClock : u32 {
    SystemTime = 0,
    FixedTime = 1,
};

enum class InitTicks : u32 {
    Random = 0,
    Fixed = 1,
};

enum class BatteryLevelSource : u32 {
    System = 0,
    Fixed = 1,
};

/** Defines the layout option for desktop and mobile landscape */
enum class LayoutOption : u32 { // Shouldn't these have set numbers to prevent last two from
                                // shifting? -OS
    Default,
    SingleScreen,
    LargeScreen,
    SideScreen,
#if !defined(ANDROID) || defined(AZAHARVR_QUEST)
    SeparateWindows,
#endif
    HybridScreen,
    CustomLayout,
};

enum class InputMappingType : u8 { AllControllers, Guid, GuidPort };

/** Defines the layout option for mobile portrait */
enum class PortraitLayoutOption : u32 {
    // formerly mobile portrait
    PortraitTopFullWidth,
    PortraitCustomLayout,
    PortraitOriginal
};

enum class SecondaryDisplayLayout : u32 {
    None,
    TopScreenOnly,
    BottomScreenOnly,
    SideBySide,
    OppositeScreenOnly,
    Original,
    Hybrid,
    LargeScreen
};
/** Defines where the small screen will appear relative to the large screen
 * when in Large Screen mode
 */
enum class SmallScreenPosition : u32 {
    TopRight,
    MiddleRight,
    BottomRight,
    TopLeft,
    MiddleLeft,
    BottomLeft,
    AboveLarge,
    BelowLarge
};

enum class StereoRenderOption : u32 {
    Off = 0,
    SideBySide = 1,
    SideBySideFull = 2,
    Anaglyph = 3,
    Interlaced = 4,
    ReverseInterlaced = 5,
    CardboardVR = 6
};

// Which eye to render when 3d is off. 800px wide mode could be added here in the future, when
// implemented
enum class MonoRenderOption : u32 {
    LeftEye = 0,
    RightEye = 1,
};

// on android, which displays to render stereo mode to
enum class StereoWhichDisplay : u32 {
    None = 0, // equivalent to StereoRenderOption = Off
    Both = 1,
    PrimaryOnly = 2,
    SecondaryOnly = 3
};

enum class AudioEmulation : u32 {
    HLE = 0,
    LLE = 1,
    LLEMultithreaded = 2,
};

/// AzaharFrame ffaudio: how the sound plays while fast forwarding (a frame limit above 100%).
enum class FastForwardAudio : u32 {
    SpedUp = 0,      ///< as the game makes it: faster and higher pitched
    NormalPitch = 1, ///< time stretched: the pitch stays, the tempo follows the game speed
    Muted = 2,
    NormalSpeed = 3, ///< real speed and pitch: short stretches played as they are, skipping ahead
};

/// AzaharFrame ffspeed: the order the menus list the choices in (Sped Up | Normal Pitch |
/// Normal Speed | Muted). The stored values stay as they were so older configs keep their choice.
inline constexpr FastForwardAudio kFastForwardAudioOrder[] = {
    FastForwardAudio::SpedUp, FastForwardAudio::NormalPitch, FastForwardAudio::NormalSpeed,
    FastForwardAudio::Muted};

constexpr u32 FastForwardAudioIndex(FastForwardAudio mode) {
    for (u32 i = 0; i < 4; i++) {
        if (kFastForwardAudioOrder[i] == mode) {
            return i;
        }
    }
    return 1; // an unknown value shows as Normal Pitch
}

constexpr FastForwardAudio FastForwardAudioFromIndex(u32 index) {
    return kFastForwardAudioOrder[index < 4 ? index : 1];
}

enum class AntiAliasingMethod : u32 {
    None = 0,
    MSAAx2 = 1,
    MSAAx4 = 2,
    MSAAx8 = 3,
    MSAAx16 = 4,
};

static inline u8 GetAntiAliasingSampleCount(AntiAliasingMethod antialiasing_method) {
    switch (antialiasing_method) {
    case AntiAliasingMethod::MSAAx2:
        return 2;
    case AntiAliasingMethod::MSAAx4:
        return 4;
    case AntiAliasingMethod::MSAAx8:
        return 8;
    case AntiAliasingMethod::MSAAx16:
        return 16;
    default:
        return 1;
    }
}

enum class TextureFilter : u32 {
    NoFilter = 0,
    Anime4K = 1,
    Bicubic = 2,
    ScaleForce = 3,
    xBRZ = 4,
    MMPX = 5,
};

/// AzaharFrame xfergpu: Accurate Image Copies (image_copy_accuracy). Off: every display
/// transfer and texture copy is a blit between the rasterizer cache's surfaces, as upstream.
/// Automatic: only what a game needs is fixed: memory a surface of another stride holds is
/// copied between the strides on the GPU (Fire Emblem's glow), and an overlapping transfer the
/// GPU path can't do goes to software. On: every display transfer and texture copy takes the
/// software path (in guest memory, as the 3DS does).
enum class ImageCopyAccuracy : u32 {
    Off = 0,
    Automatic = 1,
    On = 2,
};
/// AzaharFrame fovonce: Match Game Camera (vr_immersive_match_camera_mode).
enum class MatchGameCamera : u32 {
    Off = 0,
    SetOnce = 1,
    Always = 2,
};

/// AzaharFrame xfergpu: "Off", "Automatic", "On" (the log and the crash report)
std::string_view GetImageCopyAccuracyName(ImageCopyAccuracy accuracy);

enum class TextureSampling : u32 {
    GameControlled = 0,
    NearestNeighbor = 1,
    Linear = 2,
};

enum class AspectRatio : u32 {
    Default = 0,
    R16_9 = 1,
    R4_3 = 2,
    R21_9 = 3,
    R16_10 = 4,
    Stretch = 5,
};

namespace NativeButton {

enum Values {
    A,
    B,
    X,
    Y,
    Up,
    Down,
    Left,
    Right,
    L,
    R,
    Start,
    Select,
    Debug,
    Gpio14,

    ZL,
    ZR,

    Home,
    Power,

    // AzaharVR: not on a 3DS: DS games' Microphone Blow.
    MicBlow,
    // AzaharVR: PokeDaisy's quick menu (GBA and Game Boy games).
    QuickMenu,
    // AzaharVR: Turn Secondary Screen Page (GBA games).
    TurnPage,

    NumButtons,
};

constexpr int BUTTON_HID_BEGIN = A;
constexpr int BUTTON_IR_BEGIN = ZL;
constexpr int BUTTON_NS_BEGIN = Power;

constexpr int BUTTON_HID_END = BUTTON_IR_BEGIN;
constexpr int BUTTON_IR_END = BUTTON_NS_BEGIN;
constexpr int BUTTON_NS_END = MicBlow;

constexpr int NUM_BUTTONS_HID = BUTTON_HID_END - BUTTON_HID_BEGIN;
constexpr int NUM_BUTTONS_IR = BUTTON_IR_END - BUTTON_IR_BEGIN;
constexpr int NUM_BUTTONS_NS = BUTTON_NS_END - BUTTON_NS_BEGIN;

static const std::array<const char*, NumButtons> mapping = {{
    "button_a",
    "button_b",
    "button_x",
    "button_y",
    "button_up",
    "button_down",
    "button_left",
    "button_right",
    "button_l",
    "button_r",
    "button_start",
    "button_select",
    "button_debug",
    "button_gpio14",
    "button_zl",
    "button_zr",
    "button_home",
    "button_power",
    "button_mic_blow",
    "button_quick_menu",
    "button_turn_page",
}};

} // namespace NativeButton

namespace NativeAnalog {
enum Values {
    CirclePad,
    CStick,
    NumAnalogs,
};

constexpr std::array<const char*, NumAnalogs> mapping = {{
    "circle_pad",
    "c_stick",
}};
} // namespace NativeAnalog

/** The Setting class is a simple resource manager. It defines a label and default value alongside
 * the actual value of the setting for simpler and less-error prone use with frontend
 * configurations. Specifying a default value and label is required. A minimum and maximum range can
 * be specified for sanitization.
 */
template <typename Type, bool ranged = false>
class Setting {
protected:
    Setting() = default;

    /**
     * Only sets the setting to the given initializer, leaving the other members to their default
     * initializers.
     *
     * @param global_val Initial value of the setting
     */
    explicit Setting(const Type& val) : value{val} {}

public:
    /**
     * Sets a default value, label, and setting value.
     *
     * @param default_val Intial value of the setting, and default value of the setting
     * @param name Label for the setting
     */
    explicit Setting(const Type& default_val, const std::string_view& name)
        requires(!ranged)
        : value{default_val}, default_value{default_val}, label{name} {}
    virtual ~Setting() = default;

    /**
     * Sets a default value, minimum value, maximum value, and label.
     *
     * @param default_val Intial value of the setting, and default value of the setting
     * @param min_val Sets the minimum allowed value of the setting
     * @param max_val Sets the maximum allowed value of the setting
     * @param name Label for the setting
     */
    explicit Setting(const Type& default_val, const Type& min_val, const Type& max_val,
                     const std::string_view& name)
        requires(ranged)
        : value{default_val}, default_value{default_val}, maximum{max_val}, minimum{min_val},
          label{std::string(name)} {}

    /**
     *  Returns a reference to the setting's value.
     *
     * @returns A reference to the setting
     */
    [[nodiscard]] virtual const Type& GetValue() const {
        return value;
    }

    /**
     * Sets the setting to the given value.
     *
     * @param val The desired value
     */
    virtual void SetValue(const Type& val) {
        if (!IsRuntimeSettingUpdateAllowed(label)) {
            return;
        }
        Type temp{ranged ? std::clamp(val, minimum, maximum) : val};
        std::swap(value, temp);
    }

    /**
     * Returns the value that this setting was created with.
     *
     * @returns A reference to the default value
     */
    [[nodiscard]] const Type& GetDefault() const {
        return default_value;
    }

    /**
     * Returns the label this setting was created with.
     *
     * @returns A reference to the label
     */
    [[nodiscard]] const std::string& GetLabel() const {
        return label;
    }

    /**
     * Assigns a value to the setting.
     *
     * @param val The desired setting value
     *
     * @returns A reference to the setting
     */
    virtual const Type& operator=(const Type& val) {
        SetValue(val);
        return value;
    }

    /**
     * Returns a reference to the setting.
     *
     * @returns A reference to the setting
     */
    explicit virtual operator const Type&() const {
        return value;
    }

protected:
    Type value{};               ///< The setting
    const Type default_value{}; ///< The default value
    const Type maximum{};       ///< Maximum allowed value of the setting
    const Type minimum{};       ///< Minimum allowed value of the setting
    const std::string label{};  ///< The setting's label
};

/**
 * The SwitchableSetting class is a slightly more complex version of the Setting class. This adds a
 * custom setting to switch to when a guest application specifically requires it. The effect is that
 * other components of the emulator can access the setting's intended value without any need for the
 * component to ask whether the custom or global setting is needed at the moment.
 *
 * By default, the global setting is used.
 */
template <typename Type, bool ranged = false>
class SwitchableSetting : virtual public Setting<Type, ranged> {
public:
    /**
     * Sets a default value, label, and setting value.
     *
     * @param default_val Intial value of the setting, and default value of the setting
     * @param name Label for the setting
     */
    explicit SwitchableSetting(const Type& default_val, const std::string_view& name)
        requires(!ranged)
        : Setting<Type>{default_val, name} {}
    virtual ~SwitchableSetting() = default;

    /**
     * Sets a default value, minimum value, maximum value, and label.
     *
     * @param default_val Intial value of the setting, and default value of the setting
     * @param min_val Sets the minimum allowed value of the setting
     * @param max_val Sets the maximum allowed value of the setting
     * @param name Label for the setting
     */
    explicit SwitchableSetting(const Type& default_val, const Type& min_val, const Type& max_val,
                               const std::string_view& name)
        requires(ranged)
        : Setting<Type, true>{default_val, min_val, max_val, name} {}

    /**
     * Tells this setting to represent either the global or custom setting when other member
     * functions are used.
     *
     * @param to_global Whether to use the global or custom setting.
     */
    void SetGlobal(bool to_global) {
        use_global = to_global;
    }

    /**
     * Returns whether this setting is using the global setting or not.
     *
     * @returns The global state
     */
    [[nodiscard]] bool UsingGlobal() const {
        return use_global;
    }

    /**
     * Returns either the global or custom setting depending on the values of this setting's global
     * state or if the global value was specifically requested.
     *
     * @param need_global Request global value regardless of setting's state; defaults to false
     *
     * @returns The required value of the setting
     */
    [[nodiscard]] virtual const Type& GetValue() const override {
        if (use_global) {
            return this->value;
        }
        return custom;
    }
    [[nodiscard]] virtual const Type& GetValue(bool need_global) const {
        if (use_global || need_global) {
            return this->value;
        }
        return custom;
    }

    /**
     * Sets the current setting value depending on the global state.
     *
     * @param val The new value
     */
    void SetValue(const Type& val) override {
        if (!IsRuntimeSettingUpdateAllowed(this->label)) {
            return;
        }
        Type temp{ranged ? std::clamp(val, this->minimum, this->maximum) : val};
        if (use_global) {
            std::swap(this->value, temp);
        } else {
            std::swap(custom, temp);
        }
    }

    /**
     * Assigns the current setting value depending on the global state.
     *
     * @param val The new value
     *
     * @returns A reference to the current setting value
     */
    const Type& operator=(const Type& val) override {
        SetValue(val);
        return this->GetValue();
    }

    /**
     * Returns the current setting value depending on the global state.
     *
     * @returns A reference to the current setting value
     */
    virtual explicit operator const Type&() const override {
        if (use_global) {
            return this->value;
        }
        return custom;
    }

protected:
    bool use_global{true}; ///< The setting's global state
    Type custom{};         ///< The custom value of the setting
};

/**
 * AzaharFrame kiumode: a per-game setting that a running game can be given a value for, in memory
 * only. While a value is supplied, GetValue() (no argument: what the emulation reads) returns it;
 * everything that stores or shows the setting reads GetValue(bool), UsingGlobal() and the stored
 * value, which never change, so the supplied value is never saved (the config writer uses
 * GetValue(bool): citra_qt QtConfig::WriteGlobalSetting). Kid Icarus: Uprising's Angel's Aim
 * supplies Full (6DoF)'s two registers this way (frame_xr/kiu_first_person.h).
 *
 * Any thread: the supplied value is a pointer to a value that outlives every reader (a constant).
 */
template <typename Type>
class RunSuppliedSetting final : public SwitchableSetting<Type> {
public:
    explicit RunSuppliedSetting(const Type& default_val, const std::string_view& name)
        : Setting<Type>{default_val, name}, SwitchableSetting<Type>{default_val, name} {}

    using SwitchableSetting<Type>::GetValue;
    [[nodiscard]] const Type& GetValue() const override {
        if (const Type* run = supplied.load(std::memory_order_acquire)) {
            return *run;
        }
        return SwitchableSetting<Type>::GetValue();
    }

    /// Supplies `value` for the running game (nullptr: none; the stored value again).
    void Supply(const Type* value) {
        supplied.store(value, std::memory_order_release);
    }
    [[nodiscard]] const Type* Supplied() const {
        return supplied.load(std::memory_order_acquire);
    }

private:
    std::atomic<const Type*> supplied{nullptr};
};

struct InputProfile {
    std::string name;
    std::array<std::string, NativeButton::NumButtons> buttons;
    std::array<std::string, NativeAnalog::NumAnalogs> analogs;
    std::string motion_device;
    std::string touch_device;
    std::string controller_touch_device;
    bool use_touchpad;
    bool use_touch_from_button;
    int touch_from_button_map_index;
    std::string udp_input_address;
    u16 udp_input_port;
    u8 udp_pad_index;
    InputMappingType maptype = Settings::InputMappingType::GuidPort;
};

struct TouchFromButtonMap {
    std::string name;
    std::vector<std::string> buttons;
};

/// A special region value indicating that citra will automatically select a region
/// value to fit the region lockout info of the game
static constexpr s32 REGION_VALUE_AUTO_SELECT = -1;

/// Internal Resolution a console group starts with (the 3DS's is Values::resolution_factor's 4).
/// The GBA group's 4 shows as what the screen can show, at most (alt_present.h); the DS's follows
/// what its renderer costs.
#ifdef AZAHARVR_QUEST
inline constexpr u32 kDsResolutionDefault = 2;
inline constexpr u32 k3dsResolutionDefault = 2;
/// Subtitle and Character Portraits Height (Angel's Aim), degrees: higher in the standalone
/// headsets' lower view (the owner's Quest).
inline constexpr s32 kKiuSubtitleHeightDefault = -28;
inline constexpr s32 kKiuPortraitsHeightDefault = -10;
#else
inline constexpr u32 kDsResolutionDefault = 4;
inline constexpr u32 k3dsResolutionDefault = 4;
inline constexpr s32 kKiuSubtitleHeightDefault = -40;
inline constexpr s32 kKiuPortraitsHeightDefault = -25;
#endif
inline constexpr u32 kGbaResolutionDefault = 4;
/// Async Shader Compilation: a new effect or object shows a moment later instead of the game
/// standing still until its shader is built (Super Mario 3D Land stood up to 17 s on a load).
inline constexpr bool kAsyncShadersDefault = true;
/// Screen Gap at the layout's own place (frame_xr/input/screen_rig.h kScreenGapDefaultDeg).
inline constexpr u32 kScreenGapDefault = 4;

struct Values {
    // Controls
    InputProfile current_input_profile;       ///< The current input profile
    int current_input_profile_index;          ///< The current input profile index
    std::vector<InputProfile> input_profiles; ///< The list of input profiles
    std::vector<TouchFromButtonMap> touch_from_button_maps;
    Setting<bool> use_artic_base_controller{false, Keys::use_artic_base_controller};

    SwitchableSetting<bool> enable_gamemode{true, Keys::enable_gamemode};

    // Core
    Setting<bool> use_cpu_jit{true, Keys::use_cpu_jit};
    Setting<bool> use_fastinterp{true, Keys::use_fastinterp};
    SwitchableSetting<s32, true> cpu_clock_percentage{100, 5, 400, Keys::cpu_clock_percentage};
    SwitchableSetting<bool> is_new_3ds{true, Keys::is_new_3ds};
    /// AzaharVR timing: a title whose exheader asks for the New 3DS's 804 MHz gets it, less when
    /// the host can't keep up (core/heuristics/clock_governor_policy.h)
    SwitchableSetting<bool> new_3ds_clock{false, "new_3ds_clock"};
    SwitchableSetting<bool> lle_applets{true, Keys::lle_applets};
    SwitchableSetting<bool> deterministic_async_operations{false,
                                                           Keys::deterministic_async_operations};
    SwitchableSetting<bool> enable_required_online_lle_modules{
        false, Keys::enable_required_online_lle_modules};

    // Data Storage
    Setting<bool> use_virtual_sd{true, Keys::use_virtual_sd};
    Setting<bool> use_custom_storage{false, Keys::use_custom_storage};
    Setting<bool> compress_cia_installs{false, Keys::compress_cia_installs};
    Setting<bool> async_fs_operations{true, Keys::async_fs_operations};

    // System
    SwitchableSetting<s32> region_value{REGION_VALUE_AUTO_SELECT, Keys::region_value};
    Setting<InitClock> init_clock{InitClock::SystemTime, Keys::init_clock};
    Setting<u64> init_time{946681277ULL, Keys::init_time};
    Setting<s64> init_time_offset{0, Keys::init_time_offset};
    Setting<InitTicks> init_ticks_type{InitTicks::Random, Keys::init_ticks_type};
    Setting<s64> init_ticks_override{0, Keys::init_ticks_override};
    Setting<BatteryLevelSource> battery_state_source{BatteryLevelSource::System,
                                                     Keys::battery_state_source};
    Setting<bool> battery_charging{true, Keys::battery_charging};
    SwitchableSetting<u8, true> battery_level{0, 0, 4, Keys::battery_level};
    Setting<bool> plugin_loader_enabled{false, Keys::plugin_loader};
    Setting<bool> allow_plugin_loader{true, Keys::allow_plugin_loader};
    Setting<u16> steps_per_hour{0, Keys::steps_per_hour};
    Setting<bool> apply_region_free_patch{true, Keys::apply_region_free_patch};

    // Renderer
    // clang-format off
    SwitchableSetting<GraphicsAPI, true> graphics_api{
#if defined(ANDROID) && defined(ENABLE_VULKAN) // Prefer Vulkan on Android, OpenGL on everything else
        GraphicsAPI::Vulkan,
#elif defined(AZAHARVR_PC) && defined(ENABLE_VULKAN) // AzaharVR: VR needs Vulkan, as on the Frame
        GraphicsAPI::Vulkan,
#elif defined(ENABLE_OPENGL)
        GraphicsAPI::OpenGL,
#elif defined(ENABLE_VULKAN)
        GraphicsAPI::Vulkan,
#elif defined(ENABLE_SOFTWARE_RENDERER)
        GraphicsAPI::Software,
#else
// TODO: Add a null renderer backend for this, perhaps.
#error "At least one renderer must be enabled."
#endif
        GraphicsAPI::Software, GraphicsAPI::Vulkan, Keys::graphics_api};
    // clang-format on
    SwitchableSetting<u32> physical_device{0, Keys::physical_device};
    Setting<bool> use_gles{false, Keys::use_gles};
    Setting<bool> renderer_debug{false, Keys::renderer_debug};
    Setting<bool> pica_debugging{false, Keys::pica_debugging};
    Setting<bool> dump_command_buffers{false, Keys::dump_command_buffers};
    SwitchableSetting<bool> spirv_shader_gen{true, Keys::spirv_shader_gen};
    SwitchableSetting<bool> disable_spirv_optimizer{true, Keys::disable_spirv_optimizer};
    SwitchableSetting<bool> async_shader_compilation{kAsyncShadersDefault,
                                                     Keys::async_shader_compilation};
    SwitchableSetting<bool> async_presentation{true, Keys::async_presentation};
    SwitchableSetting<bool> use_hw_shader{true, Keys::use_hw_shader};
    SwitchableSetting<bool> use_disk_shader_cache{true, Keys::use_disk_shader_cache};
    SwitchableSetting<bool> use_limit_frames_ahead_of_gpu{false,
                                                          Keys::use_limit_frames_ahead_of_gpu};
    SwitchableSetting<bool> use_skip_duplicate_frames{false, Keys::use_skip_duplicate_frames};
    SwitchableSetting<bool> shaders_accurate_mul{true, Keys::shaders_accurate_mul};
    SwitchableSetting<bool> shaders_fast_precision{true, Keys::shaders_fast_precision};
#ifdef ANDROID // TODO: Fuck this -OS
    SwitchableSetting<bool> use_vsync{false, Keys::use_vsync};
#else
    SwitchableSetting<bool> use_vsync{true, Keys::use_vsync};
#endif
    SwitchableSetting<bool> use_display_refresh_rate_detection{
        true, Keys::use_display_refresh_rate_detection};
    Setting<bool> use_shader_jit{true, Keys::use_shader_jit};
    // CitraVR: default 0 (auto) so the VR layer picks the per-HMD scale factor
    // AzaharFrame fixa: 4x by default (Auto followed the desktop window, not the headset).
    // Rollback-safe: the global file marks a value never changed with "\default=true", which each
    // build reads as its own default (older builds: Auto); a game's own value is read as written.
    SwitchableSetting<u32, true> resolution_factor{k3dsResolutionDefault, 0, 18,
                                                   Keys::resolution_factor};
    SwitchableSetting<AntiAliasingMethod> antialiasing{AntiAliasingMethod::None, "antialiasing"};
    SwitchableSetting<bool> use_integer_scaling{false, Keys::use_integer_scaling};
    SwitchableSetting<double, true> frame_limit{100, 0, 1000, Keys::frame_limit};
    SwitchableSetting<double, true> turbo_limit{200, 0, 1000, Keys::turbo_limit};
    SwitchableSetting<TextureFilter> texture_filter{TextureFilter::NoFilter, Keys::texture_filter};
    SwitchableSetting<TextureSampling> texture_sampling{TextureSampling::GameControlled,
                                                        Keys::texture_sampling};
    SwitchableSetting<u16, true> delay_game_render_thread_us{0, 0, 65000,
                                                             Keys::delay_game_render_thread_us};
    SwitchableSetting<bool> simulate_3ds_gpu_timings{false, Keys::simulate_3ds_gpu_timings};
    /// AzaharVR timing: a game that finishes more top screen pictures than there are VBlanks
    /// waits for the VBlank (video_core/heuristics/pacing_policy.h)
    SwitchableSetting<bool> pace_render_ahead{true, "pace_render_ahead"};

    SwitchableSetting<LayoutOption> layout_option{LayoutOption::Default, Keys::layout_option};
    SwitchableSetting<bool> swap_screen{false, Keys::swap_screen};
    SwitchableSetting<bool> upright_screen{false, Keys::upright_screen};
    SwitchableSetting<SecondaryDisplayLayout> secondary_display_layout{
        SecondaryDisplayLayout::OppositeScreenOnly, Keys::secondary_display_layout};
    SwitchableSetting<std::vector<LayoutOption>> layouts_to_cycle{
        {LayoutOption::Default, LayoutOption::SingleScreen, LayoutOption::LargeScreen,
         LayoutOption::SideScreen,
#if !defined(ANDROID) || defined(AZAHARVR_QUEST)
         LayoutOption::SeparateWindows,
#endif
         LayoutOption::HybridScreen, LayoutOption::CustomLayout},
        Keys::layouts_to_cycle};
    SwitchableSetting<float, true> large_screen_proportion{4.f, 1.f, 16.f,
                                                           Keys::large_screen_proportion};
    SwitchableSetting<int> screen_gap{0, Keys::screen_gap};
    SwitchableSetting<SmallScreenPosition> small_screen_position{SmallScreenPosition::BottomRight,
                                                                 Keys::small_screen_position};
    Setting<u16> custom_top_x{0, Keys::custom_top_x};
    Setting<u16> custom_top_y{0, Keys::custom_top_y};
    Setting<u16> custom_top_width{800, Keys::custom_top_width};
    Setting<u16> custom_top_height{480, Keys::custom_top_height};
    Setting<u16> custom_bottom_x{80, Keys::custom_bottom_x};
    Setting<u16> custom_bottom_y{500, Keys::custom_bottom_y};
    Setting<u16> custom_bottom_width{640, Keys::custom_bottom_width};
    Setting<u16> custom_bottom_height{480, Keys::custom_bottom_height};
    Setting<u16> custom_second_layer_opacity{100, Keys::custom_second_layer_opacity};
    SwitchableSetting<AspectRatio> aspect_ratio{AspectRatio::Default, Keys::aspect_ratio};
    SwitchableSetting<bool> screen_top_stretch{false, Keys::screen_top_stretch};
    Setting<u16> screen_top_leftright_padding{0, Keys::screen_top_leftright_padding};
    Setting<u16> screen_top_topbottom_padding{0, Keys::screen_top_topbottom_padding};
    SwitchableSetting<bool> screen_bottom_stretch{false, Keys::screen_bottom_stretch};
    Setting<u16> screen_bottom_leftright_padding{0, Keys::screen_bottom_leftright_padding};
    Setting<u16> screen_bottom_topbottom_padding{0, Keys::screen_bottom_topbottom_padding};

    SwitchableSetting<PortraitLayoutOption> portrait_layout_option{
        PortraitLayoutOption::PortraitTopFullWidth, Keys::portrait_layout_option};
    Setting<u16> custom_portrait_top_x{0, Keys::custom_portrait_top_x};
    Setting<u16> custom_portrait_top_y{0, Keys::custom_portrait_top_y};
    Setting<u16> custom_portrait_top_width{800, Keys::custom_portrait_top_width};
    Setting<u16> custom_portrait_top_height{480, Keys::custom_portrait_top_height};
    Setting<u16> custom_portrait_bottom_x{80, Keys::custom_portrait_bottom_x};
    Setting<u16> custom_portrait_bottom_y{500, Keys::custom_portrait_bottom_y};
    Setting<u16> custom_portrait_bottom_width{640, Keys::custom_portrait_bottom_width};
    Setting<u16> custom_portrait_bottom_height{480, Keys::custom_portrait_bottom_height};

    SwitchableSetting<float> bg_red{0.f, Keys::bg_red};
    SwitchableSetting<float> bg_green{0.f, Keys::bg_green};
    SwitchableSetting<float> bg_blue{0.f, Keys::bg_blue};

    // AzaharVR: off on every platform. Upstream's side by side default on Android is for its own app
    // (a second setting, render_3d_which_display, turns it on there); the Quest app is not that one.
    SwitchableSetting<StereoRenderOption> render_3d{StereoRenderOption::Off, Keys::render_3d};
    // CitraVR: default 50 (upstream 0) so stereo depth is on out of the box
    SwitchableSetting<u32> factor_3d{50, Keys::factor_3d};
    SwitchableSetting<bool> swap_eyes_3d{false, Keys::swap_eyes_3d};

    SwitchableSetting<StereoWhichDisplay> render_3d_which_display{StereoWhichDisplay::None,
                                                                  Keys::render_3d_which_display};
    SwitchableSetting<MonoRenderOption> mono_render_option{MonoRenderOption::LeftEye,
                                                           Keys::mono_render_option};

    Setting<u32> cardboard_screen_size{85, Keys::cardboard_screen_size};
    Setting<s32> cardboard_x_shift{0, Keys::cardboard_x_shift};
    Setting<s32> cardboard_y_shift{0, Keys::cardboard_y_shift};

    SwitchableSetting<bool> filter_mode{true, Keys::filter_mode};
    SwitchableSetting<std::string> pp_shader_name{"None (builtin)", Keys::pp_shader_name};
    SwitchableSetting<std::string> anaglyph_shader_name{"Dubois (builtin)",
                                                        Keys::anaglyph_shader_name};

    SwitchableSetting<bool> dump_textures{false, Keys::dump_textures};
    SwitchableSetting<bool> custom_textures{false, Keys::custom_textures};
    /// AzaharFrame memwarn: the memory dialog's Turn Off Custom Textures turned custom_textures
    /// off for the running game only (citra_qt/frame_memwarn.cpp): 1 its global value, 2 the
    /// game's own; 0 not. The config files keep it on (QtConfig::SaveUtilityValues); it is put
    /// back when the game stops.
    int custom_textures_off_for_memory = 0;
    SwitchableSetting<bool> preload_textures{false, Keys::preload_textures};
    SwitchableSetting<bool> async_custom_loading{true, Keys::async_custom_loading};
    SwitchableSetting<bool> disable_right_eye_render{false, Keys::disable_right_eye_render};
    // AzaharFrame accxfer, xfergpu: Accurate Image Copies (ImageCopyAccuracy). On costs GPU
    // readbacks and the picture comes from memory at 1x. Read at each transfer and validation
    // (rasterizer_cache.h), so it applies at once.
    SwitchableSetting<ImageCopyAccuracy> image_copy_accuracy{ImageCopyAccuracy::Automatic,
                                                             Keys::image_copy_accuracy};

    // Audio
    bool audio_muted;
    SwitchableSetting<AudioEmulation> audio_emulation{AudioEmulation::HLE, Keys::audio_emulation};
    SwitchableSetting<bool> enable_audio_stretching{false, Keys::enable_audio_stretching};
    SwitchableSetting<bool> enable_realtime_audio{false, Keys::enable_realtime_audio};
    SwitchableSetting<FastForwardAudio> fast_forward_audio{FastForwardAudio::NormalPitch,
                                                           Keys::fast_forward_audio}; // ffaudio
    SwitchableSetting<float, true> volume{1.f, 0.f, 1.f, Keys::volume};
    Setting<AudioCore::SinkType> output_type{AudioCore::SinkType::Auto, Keys::output_type};
    Setting<std::string> output_device{"Auto", Keys::output_device};
#ifdef ENABLE_QT
    Setting<bool> bypass_audio_effects{false, Keys::bypass_audio_effects};
#endif
    Setting<AudioCore::InputType> input_type{AudioCore::InputType::Auto, Keys::input_type};
    Setting<std::string> input_device{"Auto", Keys::input_device};
    SwitchableSetting<bool> simulate_headphones_plugged{false, Keys::simulate_headphones_plugged};

    // Camera
    std::array<std::string, Service::CAM::NumCameras> camera_name;
    std::array<std::string, Service::CAM::NumCameras> camera_config;
    std::array<int, Service::CAM::NumCameras> camera_flip;

    // Debugging
    bool record_frame_times;
    std::unordered_map<std::string, bool> lle_modules;
    Setting<bool> delay_start_for_lle_modules{true, Keys::delay_start_for_lle_modules};
    Setting<bool> use_gdbstub{false, Keys::use_gdbstub};
    Setting<u16> gdbstub_port{24689, Keys::gdbstub_port};
    Setting<bool> instant_debug_log{false, Keys::instant_debug_log};
    Setting<bool> enable_rpc_server{false, Keys::enable_rpc_server};
    Setting<bool> toggle_unique_data_console_type{false, Keys::toggle_unique_data_console_type};
    Setting<bool> enable_exception_handler{false, Keys::enable_exception_handler};

    // WebService
    Setting<std::string> web_api_url{"", Keys::web_api_url};
    Setting<std::string> network_token{"", Keys::network_token};

    // Miscellaneous
    Setting<std::string> log_filter{"*:Info", Keys::log_filter};
    Setting<std::string> log_regex_filter{"", Keys::log_regex_filter};

    // Video Dumping
    std::string output_format;
    std::string format_options;

    std::string video_encoder;
    std::string video_encoder_options;
    u64 video_bitrate;

    std::string audio_encoder;
    std::string audio_encoder_options;
    u64 audio_bitrate;

    // VR
    Setting<bool> vr_extra_performance_mode_enabled{false, "vr_extra_performance_mode"};
    // AzaharFrame kiuweap2: the "Angel's Aim Is On" prompt was shown (Aiming turned on from Off
    // in the VR menu): it shows once. A plain new key (global): older builds ignore it.
    Setting<bool> vr_angels_aim_intro_shown{false, "vr_angels_aim_intro_shown"};
    // AzaharFrame imglag: internal (no menu): the XR runtime's image lag in display refreshes, 0
    // or 1. SteamVR shows an image one refresh after the pose sent with it, so 1 (frame_xr/
    // image_lag.h); 0 for a runtime that shows them together. The test switch
    // AZAHARFRAME_XR_IMAGE_LAG wins while it is set. A new key: older versions drop it.
    // AzaharFrame flash: default 0 (was 1): in the owner's first headset A/B of 2026-11-14 lag 0
    // doubled less than lag 1 with the hold (frame_xr/image_lag.h kDefaultLag).
    Setting<u32, true> vr_xr_image_lag{0, 0, 1, "vr_xr_image_lag"};
    // AzaharFrame: switchable, so the Qt window can set them per game (same keys as CitraVR).
    // AzaharFrame kiumode: 0 Off, 1 Wide (3DoF), 2 Full (6DoF): Ocarina of Time, Majora's Mask,
    // 3 Full (6DoF): Other Games, 4 Full (6DoF): Kid Icarus: Uprising / Angel's Aim (that game's
    // first person; drawn as 3: ImmersiveRenderMode). Not ranged: an older build reads a 4 as its own
    // default branch (no head tracking), never a clamp.
    SwitchableSetting<u32> vr_immersive_mode{0, "vr_immersive_mode"};
    // AzaharFrame kiumode: the two registers can be supplied by a running game (Angel's Aim),
    // never saved: RunSuppliedSetting.
    RunSuppliedSetting<int32_t> vr_si_mode_register_offset{-1, "vr_si_mode_register_offset"};
    SwitchableSetting<u32> vr_immersive_positional_game_scaler{
        0, "vr_immersive_positional_game_scaler"};
    RunSuppliedSetting<std::string> vr_immersive_eye_indicator{"", "vr_immersive_eye_indicator"};
    // AzaharFrame natural: in the Full modes, 3D Depth (percent of the natural 3D: 100 puts the
    // farthest scenery at infinity for the screen's size, distance and the IPD; 0 flat), World
    // Scale (percent; 100 Automatic: the screen at 3 m, the world true to the game's own 3D; the
    // screen's distance follows it, and the head moves the camera to match) and Follow Screen
    // Size (the world grows with the screen when it is resized; off: it keeps its size). Hidden,
    // per game: World Scale migrated from 1.2.0 (vr_immersive_world_set) and the game's own 3D
    // last measured (vr_immersive_eye_per_far, game units per picture width of far scenery;
    // 0 none). Where the game's 3D cannot be read, 1.2.0's scale (factor_3d with
    // vr_immersive_positional_game_scaler) is the fallback. frame_xr/immersive_layout.h "natural".
    SwitchableSetting<u32, true> vr_immersive_depth{100, 0, 100, "vr_immersive_depth"};
    SwitchableSetting<float, true> vr_immersive_world_scale{100.0f, 10.0f, 400.0f,
                                                            "vr_immersive_world_scale"};
    SwitchableSetting<bool> vr_immersive_follow_screen{true, "vr_immersive_follow_screen"};
    // AzaharVR passthrough: See-Through Sky (per game): where the top screen draws only its sky,
    // the Background shows (video_core/vr_see_through.h).
    SwitchableSetting<bool> vr_see_through_sky{false, "vr_see_through_sky"};
    // Next-gen 3D (3DS): Synthetic 3D for games that show one eye: 0 Off, 1 Depth Shift (the
    // second eye from the depth buffer), 2 True 3D (the game drawn again for it).
    SwitchableSetting<u32, true> vr_synthetic_3d{0, 0, 2, "vr_synthetic_3d_mode"};
    // Next-gen 3D (3DS): independent HUD Depth (-50..+50) and Stereo Debug Tint (0..3).
    SwitchableSetting<s32, true> vr_hud_depth{0, -50, 50, "vr_hud_depth"};
    // Next-gen 3D: 3D Convergence (-50 nearer .. +50 farther), the whole picture per eye
    SwitchableSetting<s32, true> vr_convergence{0, -100, 100, "vr_convergence"};
    // Eye-tracked auto-convergence: probes 3D / Synthetic True 3D convergence around live eye gaze
    SwitchableSetting<bool> vr_eye_tracked_convergence{false, "vr_eye_tracked_convergence"};
    // AzaharVR holo: Window Parallax: 3D Conversion (Z-Buffer 3D or Geometry 3D) on the floating screen follows the head sideways (a window)
    SwitchableSetting<bool> vr_holo_window{false, "vr_holo_window"};
    // Eye-tracked auto-convergence smoothing speed (5% = slow gentle glide .. 100% = snappy)
    SwitchableSetting<u32, true> vr_eye_convergence_speed{25, 5, 100, "vr_eye_convergence_speed"};
    SwitchableSetting<u32, true> vr_stereo_debug_tint{0, 0, 3, "vr_stereo_debug_tint"};
    // Experimental universal 3DS 3D world zoom-out (100 = Off/1.00x .. 160 = 1.60x), leaves 2D HUD
    // untouched.
    SwitchableSetting<u32, true> vr_camera_zoom{100, 100, 160, "vr_camera_zoom"};
    // AzaharFrame flash: Motion Clarity: each top screen picture of a game at its full rate is
    // shown on one display refresh only, with a black backing on the rest
    // (frame_xr/motion_clarity.h). AzaharFrame fixa: two independent rows, both "Motion
    // Clarity", each read alone, every frame. The key of 1.2.0's development builds,
    // "vr_motion_clarity" (on by default; the RC's master switch), is no longer read or written:
    // it stays in the files as it is, so those builds keep their meaning (it flashes the Full
    // modes while it is on, with this key in the RC). Its per-game values are ignored here.
    // AzaharFrame projdef, fixa: the Immersive section's row, the Full modes (per game and global,
    // off by default). Off, the Full modes' top screen goes through the projection layer
    // (frame_xr/vis/proj_path.h). A new key: older builds ignore it.
    SwitchableSetting<bool> vr_motion_clarity_immersive{false, "vr_motion_clarity_immersive"};
    // AzaharFrame fixa: the Graphics section's row, the Off and Wide modes (per game and global,
    // off by default): only the Primary screen flashes (frame_xr/motion_clarity.h). A new plain
    // key: older builds ignore it.
    SwitchableSetting<bool> vr_motion_clarity_normal{false, "vr_motion_clarity_normal"};
    // AzaharFrame fixa: Match Bottom Screen Brightness (per game and global, off by default; never
    // locked): while either row flashes the top screen, the bottom screen is dimmed to its
    // time-averaged brightness (frame_xr/motion_clarity.h BottomDim). A new plain key: older
    // builds ignore it.
    SwitchableSetting<bool> vr_motion_clarity_match_bottom{false, "vr_motion_clarity_match_bottom"};
    // AzaharFrame projdef: how the Primary screen is drawn in the Full modes (per game and global):
    // true (the default) in the projection layer, false as a panel (a quad layer, the older
    // route; experimental: it may double on fast head turns). The VR menu's "Primary Screen as
    // Panel" is its opposite. Motion Clarity in the Full modes (vr_motion_clarity_immersive)
    // needs the panel and takes it whatever this says
    // (frame_xr/vis/proj_path.h); the normal and the wide view are always panels. Never locked. A
    // new key: older builds ignore it, and a config without it reads the default.
    SwitchableSetting<bool> vr_screens_in_projection{true, "vr_screens_in_projection"};
    // AzaharFrame bfidr: turning the Full modes' Black Frame Insertion on turned these on (Dynamic
    // Resolution, Primary Screen as Panel), at the row's scope: turning it off puts them back
    // unless the player changed them since (frame_xr/bfi_helpers.h). New keys: older builds
    // ignore them.
    SwitchableSetting<bool> vr_bfi_set_dynamic_resolution{false, "vr_bfi_set_dynamic_resolution"};
    SwitchableSetting<bool> vr_bfi_set_panel{false, "vr_bfi_set_panel"};
    SwitchableSetting<bool> vr_immersive_world_set{false, "vr_immersive_world_set"};
    SwitchableSetting<float> vr_immersive_eye_per_far{0.0f, "vr_immersive_eye_per_far"};
    // AzaharFrame: show only the top screen in VR (the bottom one comes back with the bumper
    // chord, see frame_xr/immersive.h). Read when a game starts.
    SwitchableSetting<bool> vr_hide_bottom_screen{false, "vr_hide_bottom_screen"};
    // Gaze-aware secondary screen / PokeDaisy peek: dims secondary screen while eyes are on main
    // screen and brightens automatically on glance down.
    SwitchableSetting<bool> vr_gaze_dim_secondary{false, "vr_gaze_dim_secondary"};
    // How much Gaze-Dim Secondary Screen dims it, 10 to 90 %, step 5 (70: brightness 0.30, the
    // amount it always dimmed by before the slider)
    SwitchableSetting<u32, true> vr_gaze_dim_amount{70, 0, 100, "vr_gaze_dim_amount"};
    // AzaharFrame: the shape of the top screen in VR (0 = 3DS 5:3, 1 = Widescreen 16:9,
    // 2 = Ultrawide 21:9, 3 = 4:3, 4 = 3:2, 5 = 16:10) for games and mods that render widescreen into the 400x240 frame.
    // Read when a game starts (frame_xr/immersive.h). AzaharFrame fixes7: 6 = Automatic, the shape
    // the game camera draws with, measured while the game runs (frame_xr/auto_shape.h).
    // AzaharFrame fixa: Automatic by default. Rollback-safe: the global file marks a value never
    // changed with "\default=true", which each build reads as its own default (1.1.1: 3DS 5:3,
    // 0..5 only), and a value equal to this default is saved that way; only an explicit pick of
    // Automatic is out of 1.1.1's range, as before.
    SwitchableSetting<u32, true> vr_top_aspect{6, 0, 6, "vr_top_aspect"};
    // AzaharFrame: the vertical field of view in degrees the game camera has, for sizing the
    // immersive screen (frame_xr/immersive.h). Read when a game starts.
    SwitchableSetting<s32, true> vr_immersive_game_fov{60, 30, 110, "vr_immersive_game_fov"};
    // Immersive Full (6DoF): camera pullback along Z in cm (-100..+300 cm = -1.00..+3.00 m).
    // Pulls the 6DoF camera back behind the character without shrinking the screen or widening Render Margin.
    SwitchableSetting<s32, true> vr_immersive_pullback{0, -100, 300, "vr_immersive_pullback"};
    // AzaharFrame depth: Match Game Camera. On: the Full modes size the head-locked screen with the
    // game camera's angle and shape, measured from its projection while it runs, instead of
    // Immersive Game FOV and Screen Shape. Off: nothing is measured. Read every frame
    // (frame_xr/immersive.cpp); AZAHARFRAME_IMMERSIVE_MEASURE=0 forces it off.
    // AzaharFrame fovonce: the switch of earlier builds, read only to convert a config that has
    // nothing else (QtConfig::ReadVrValues: on is Always, off is Off); never written.
    SwitchableSetting<bool> vr_immersive_match_camera{true, "vr_immersive_match_camera"};
    // AzaharFrame fovonce: what replaces it (MatchGameCamera): Off, the two settings as they are;
    // Set Once, the game camera is measured for a while once, written into the game's own
    // Immersive Game FOV (vr_immersive_fov_measured), and the settings are used from then on;
    // Always, the earlier "on" (followed, held and eased). Read every frame.
    SwitchableSetting<u32, true> vr_immersive_match_camera_mode{2, 0, 2,
                                                                "vr_immersive_match_camera_mode"};
    // AzaharFrame fovonce: per game only: Set Once has measured this game's camera and written its
    // Immersive Game FOV. Choosing Set Once again clears it (the game measures again).
    SwitchableSetting<bool> vr_immersive_fov_measured{false, "vr_immersive_fov_measured"};
    // AzaharFrame: Full (6DoF) only. Wider View: a bigger immersive screen also widens the game's
    // view (periphery factor 1.0 to 1.4) instead of only enlarging its picture. Off by default:
    // past its own view a game's culling and scenery run out. Read when a game starts.
    SwitchableSetting<bool> vr_immersive_wider_view{false, "vr_immersive_wider_view"};
    // AzaharFrame widerview: what replaces that switch: the periphery factor of the Full modes,
    // 0 = Off (1.0x), 1 to 4 = 1.1x to 1.4x (frame_xr/immersive_layout.h). A config that has only
    // the old switch is converted when read (QtConfig::ReadVrValues). Grip + D-pad up or down on
    // the immersive screen sets it for the game on view. Read every frame. AzaharFrame
    // immersive2: 1.4x by default (the owner's Majora's Mask 3D settings).
    SwitchableSetting<u32, true> vr_immersive_wider_view_level{4, 0, 4,
                                                               "vr_immersive_wider_view_level"};
    // AzaharFrame fovaxis: Render Margin per axis, "Render Margin: Horizontal" and "Render
    // Margin: Vertical": the level of that axis (0 Off to 4 = 1.4x, as above), or -1 = follow
    // vr_immersive_wider_view_level (the default, and what every build before reads: that key
    // keeps its meaning, both axes). Resolved scope first, a game's own value of either key
    // before the global ones (frame_xr/render_margin.h). Read every frame.
    SwitchableSetting<s32, true> vr_immersive_render_margin_x{-1, -1, 4,
                                                              "vr_immersive_render_margin_x"};
    SwitchableSetting<s32, true> vr_immersive_render_margin_y{-1, -1, 4,
                                                              "vr_immersive_render_margin_y"};
    // AzaharFrame kiu: Horizontal Scale and Vertical Scale (Full (6DoF) only): the immersive
    // screen this many percent larger (positive) or smaller (negative) than the picture on that
    // axis, -100 to +100 in 5 % steps (AzaharFrame fov100; -30 to +30 before, and those keep
    // their screen), +40 by default (0 before 1.2.0: a global file that saved the default reads
    // the current one, so old users get +40 too, and an older build reads its own 0), read
    // every frame (frame_xr/immersive_layout.h ScalePercent, ScaleFactor). Both grips + D-pad left or right (up or down) set it for the game on view.
    // They replace Narrow Screen and Narrow Height (vr_immersive_squeeze, _y, percent narrower):
    // a file with only those is converted once when read (FrameConfig::MigratedScale), so Narrow
    // Screen 10 % is -10 here.
    SwitchableSetting<s32, true> vr_immersive_scale_x{40, -100, 100, "vr_immersive_scale_x"};
    SwitchableSetting<s32, true> vr_immersive_scale_y{40, -100, 100, "vr_immersive_scale_y"};
    // AzaharFrame fovscale: how the scales act (Full (6DoF) only, per game, read every frame):
    // 0 = Stretch (the picture stretched on the larger or smaller screen, as every build before),
    // 1 = Field of View (the game draws that much more or less on that axis; the default). The
    // scales keep their meaning (the screen's size), so an older build reading the same file
    // shows the same screen, stretched (frame_xr/immersive_layout.h ScaleSplit). AzaharFrame
    // fovaxis: Field of View crops below the game's own frame (fov100 and before: a squash
    // there) and draws at most 1.6x; Stretch keeps the axes within 1.5 of each other.
    SwitchableSetting<u32, true> vr_immersive_scale_mode{1, 0, 1, "vr_immersive_scale_mode"};
    // AzaharVR foveation: eye-tracked foveated rendering in Immersive Mode (per game and global):
    // 0 = Off, 1 = Low, 2 = Medium, 3 = High (picking a preset sets the four ring controls below).
    // Active only on headsets with eye tracking (Steam Frame) and updates live mid-game.
    // AzaharVR 1.4.1: Low on the Frame (eye tracked) and standalone headsets (fixed), Off on PC.
    SwitchableSetting<u32, true> vr_foveated_rendering{
        Common::FrameProduct::kPc ? 0u : 1u, 0, 3,
                                                       "vr_foveated_rendering"};
    // Their defaults are Medium's rings (Foveation::PresetParams); kept, since saved configurations mark
    // them as default. A Low with those gets Low's own when it is read (QtConfig).
    SwitchableSetting<u32, true> vr_foveation_inner_radius{40, 10, 80, "vr_foveation_inner_radius"};
    SwitchableSetting<u32, true> vr_foveation_middle_radius{70, 20, 100,
                                                            "vr_foveation_middle_radius"};
    // 0 = 1x1, 1 = 1x2, 2 = 2x2, 3 = 2x4, 4 = 4x4
    SwitchableSetting<u32, true> vr_foveation_middle_rate{2, 0, 4, "vr_foveation_middle_rate"};
    SwitchableSetting<u32, true> vr_foveation_outer_rate{4, 0, 4, "vr_foveation_outer_rate"};
    // AzaharVR: display refresh rate in Hz (per game and global): 0 = Off (keep system rate),
    // 1 = Auto (matches game FPS: 120 Hz for 60 FPS / Motion Clarity, 90 or 120 Hz for 30 FPS),
    // or a fixed Hz (72 / 90 / 120 / 144). Defaults to Off on Steam Frame and 90 Hz on Quest.
    SwitchableSetting<u32, true> vr_refresh_rate{
        Common::FrameProduct::kQuest ? 90u : 0u, 0, 144, "vr_refresh_rate"};
    // AzaharFrame hudmove: HUD Spacing (experimental; Full modes only, per game and global, read
    // every frame): the game's flat 2D drawing on the Primary screen (its HUD) at this percent of
    // its own distance from the middle, across (x) and up and down (y), 0 to 150; 100 (the
    // default) is the game's own (video_core/vr_hud_spacing.h). Older builds ignore the keys.
    SwitchableSetting<s32, true> vr_immersive_hud_spacing_x{100, 0, 150,
                                                            "vr_immersive_hud_spacing_x"};
    SwitchableSetting<s32, true> vr_immersive_hud_spacing_y{100, 0, 150,
                                                            "vr_immersive_hud_spacing_y"};
    // AzaharFrame: how the Frame's A, B, X and Y map to the 3DS (global only): 0 = by position
    // (Frame A, at the bottom, is the 3DS B, ...), 1 = by label (A is A). Read every frame
    // (frame_xr/input/mapper.h).
    SwitchableSetting<u32, true> vr_face_buttons{0, 0, 1, "vr_face_buttons"};
    // AzaharVR: Edit Controls' Share Buttons (global only): 0 = a Frame button pressed for a 3DS
    // button swaps with the 3DS button that had it; 1 = it is added to the 3DS button and the
    // others keep it, so one Frame button can drive several (frame_xr/menu/remap.h).
    SwitchableSetting<u32, true> vr_share_buttons{0, 0, 1, "vr_share_buttons"};
    // AzaharVR: the same for Meta Quest, Vive XR Elite / Focus 3 and Valve Index controllers, per
    // game: 0 by label, 1 by position (A, at the bottom, is the 3DS B, ...), 2 alternate (B and Y
    // swapped: Y on the right controller). The Frame's controllers keep vr_face_buttons.
    SwitchableSetting<u32, true> vr_pc_face_buttons{0, 0, 2, "vr_pc_face_buttons"};
    // AzaharVR pchelp: which controllers the VR controls are for (global only, PC builds):
    // 0 = Automatic (the interaction profile SteamVR reports), 1 = Steam Frame, 2 = Meta Quest,
    // 3 = Valve Index, 4 = Vive XR Elite / Focus 3 (frame_xr/input/controller_choice.h).
    SwitchableSetting<u32, true> vr_controller_type{0, 0, 4, "vr_controller_type"};
    // AzaharFrame: which controller drives the 3DS gyroscope and accelerometer: 0 = off,
    // 1 = right controller, 2 = left controller, 3 = headset. Read every frame
    // (frame_xr/input/motion.h). AzaharFrame kiu: per game too (was global only).
    SwitchableSetting<u32, true> vr_motion_controls{1, 0, 3, "vr_motion_controls"};
    // AzaharFrame: what is behind the screens in VR (global only): 0 = Black, 1 = Passthrough (the
    // room, when the runtime offers it), 2 = Chroma Key (AzaharVR passthrough: a solid key
    // colour for Virtual Desktop or OBS). Read every frame (frame_xr/hud.h).
    SwitchableSetting<u32, true> vr_background{0, 0, 2, "vr_background"};
    // AzaharVR cpuwide: use every online CPU core even where the session starts the app on fewer
    // (the Steam Frame: SteamOS keeps apps on 5 of 8). Global only (common/cpu_affinity.h).
    SwitchableSetting<bool> vr_use_all_cpu_cores{true, "vr_use_all_cpu_cores"};
    // AzaharVR: the in-game menu pauses the game (global); off: it plays on under the menu
    SwitchableSetting<bool> vr_menu_pauses_game{true, "vr_menu_pauses_game"};
    // Subtle navigation sound cues in the VR menu (global, toggleable)
    SwitchableSetting<bool> vr_menu_sounds{true, "vr_menu_sounds"};
    // AzaharVR passthrough: Chroma Key's colour (global only): 0 = Green, 1 = Blue, 2 = Magenta
    // (video_core/vr_see_through.h KeyColor).
    SwitchableSetting<u32, true> vr_chroma_key_color{0, 0, 2, "vr_chroma_key_color"};
    // AzaharFrame vrvis (global only): draw the Frame controllers in VR, and the stats panel. Read
    // every frame (frame_xr/vis/visuals.h).
    SwitchableSetting<bool> vr_show_controllers{true, "vr_show_controllers"};
    SwitchableSetting<bool> vr_show_stats{false, "vr_show_stats"};
    // AzaharFrame ctrlfront (global only): "Controllers in Front of Screen", the screens the
    // controllers (and a weapon in hand) may show in front of when nearer to you: 0 = Off (behind
    // every screen and panel, as before), 1 = Primary, 2 = Secondary (the slots, as Detach
    // Screens), 3 = Both. The panels go by depth unless Off. Read every frame
    // (frame_xr/vis/model_plane.h). Older builds ignore the key.
    SwitchableSetting<u32, true> vr_controllers_in_front{3, 0, 3, "vr_controllers_in_front"};
    // AzaharFrame statspos (global only): where the stats panel shows: 0 = In Front (placed ahead
    // of you, then fixed in the room; a grip moves it), 1 = On Wrist (the left controller). Read
    // every frame (frame_xr/vis/stats_place.h).
    SwitchableSetting<u32, true> vr_stats_position{0, 0, 1, "vr_stats_position"};
    // AzaharFrame kiu131: Wrist Side, for every wrist display (Stats On Wrist, Angel's Aim's
    // Bottom Screen on Wrist): 0 Back (like a watch), 1 Inside (the palm side). Global.
    SwitchableSetting<u32, true> vr_wrist_side{0, 0, 1, "vr_wrist_side"};
    // AzaharFrame (global only): how large Azahar's window looks on the VR panel, in percent
    // (100, 150 or 200 in the settings; any value in between works). Read by the home panel
    // (citra_qt/frame_mirror.cpp); flat mode ignores it.
    SwitchableSetting<u32, true> vr_window_scale{150, 100, 200, "vr_window_scale"};
    // AzaharFrame vrsize (global only: it fits the player's lenses, not a game): the immersive
    // screen turned this many degrees right (x) and up (y), in 0.5 degree steps. Grip + D-pad in
    // VR sets it; read every frame (frame_xr/immersive_layout.h).
    SwitchableSetting<float, true> vr_immersive_offset_x{0.f, -10.f, 10.f, "vr_immersive_offset_x"};
    SwitchableSetting<float, true> vr_immersive_offset_y{0.f, -10.f, 10.f, "vr_immersive_offset_y"};
    // AzaharFrame ipd (global only): the headset's IPD in mm as last read from SteamVR (0 = never),
    // the fallback at the next start until it is read again (frame_xr/ipd_smoother.h). Written by
    // the XR thread only when the settled IPD moves more than 0.5 mm.
    SwitchableSetting<float, true> vr_last_ipd_mm{0.f, 0.f, 100.f, "vr_last_ipd_mm"};
    // AzaharFrame curve (global only): the normal (not immersive) screens bent into cylinder
    // layers, as the angle in degrees the main screen's width spans (0 = flat quads). The steps
    // are 15, 30, 45 and 60; grip + D-pad up or down in VR changes it. Read every frame
    // (frame_xr/input/screen_rig.h).
    SwitchableSetting<u32, true> vr_screen_curve{0, 0, 180, "vr_screen_curve"};
    // AzaharFrame layout: where the second (smaller) screen sits in VR, per game too: 0 Stacked (below
    // the main one, tilted back), 1 Side by Side (to its right, facing you). Left stick click held
    // 1 s switches it. Read every frame (frame_xr/input/screen_rig.h SecondFromMain).
    SwitchableSetting<u32, true> vr_screen_layout{0, 0, 2, "vr_screen_layout"};
    // AzaharVR: 2 Wrist's Secondary Screen: its size and opacity in percent, where round the wrist
    // it sits in degrees and how far up the arm in centimetres (as Angel's Aim's own below).
    SwitchableSetting<u32, true> vr_wrist_screen_size{160, 50, 200, "vr_wrist_screen_size"};
    SwitchableSetting<u32, true> vr_wrist_screen_opacity{100, 20, 100, "vr_wrist_screen_opacity"};
    SwitchableSetting<u32, true> vr_wrist_screen_angle{100, 0, 360, "vr_wrist_screen_angle"};
    // Arm Position, -12 to 12 cm: 0 is 12 cm from the wrist toward the hand, above 0 toward the
    // hand, below 0 toward the elbow (frame_xr/vis/wrist_screen.h WristAlongFromArm). Was
    // vr_wrist_screen_along (-12 to 25, above 0 toward the elbow), read once into this
    // (FrameConfig::MigratedArmPosition).
    SwitchableSetting<s32, true> vr_wrist_screen_arm{0, -12, 12, "vr_wrist_screen_arm"};
    // AzaharVR: Screen Gap, per game too: about how many degrees the linked Secondary Screen is
    // from the main one, down or to the right: 4 the layout's own place, more further away about
    // you, 0 in the main one's plane or cylinder, edge to edge. Read every frame
    // (frame_xr/input/screen_rig.h SecondFromMain, PlaceLinked).
    SwitchableSetting<u32, true> vr_screen_gap{kScreenGapDefault, 0, 20, "vr_screen_gap"};
    // AzaharFrame menu: Detach Screens, global: 0 Off (both screens move as one), 1 Secondary (the
    // Secondary Screen moves freely), 2 Both (each screen moves on its own). Normal VR screens only.
    SwitchableSetting<u32, true> vr_move_screens{0, 0, 2, "vr_move_screens"};
    // Free Screen Position (Position tab): Off locks grabbing to the vertical centre track;
    // On lets the Primary Screen (and its linked Secondary Screen) be placed anywhere in 3D space.
    SwitchableSetting<bool> vr_free_screen_position{false, "vr_free_screen_position"};
    // Lock to Head (Position tab): the normal screens go with the head; Smoothing (0..100 %, 0 =
    // stuck to it) is how gently they follow (frame_xr/input/head_follow.h).
    SwitchableSetting<bool> vr_lock_to_head{false, "vr_lock_to_head"};
    SwitchableSetting<u32, true> vr_lock_to_head_smoothing{50, 0, 100,
                                                           "vr_lock_to_head_smoothing"};
    // Secondary Screen Size multiplier (25..1000%, default 100%) when linked in Stacked / Side by Side.
    SwitchableSetting<u32, true> vr_secondary_screen_scale{100, 25, 1000,
                                                           "vr_secondary_screen_scale"};
    // AzaharFrame menu: Touchpad (AzaharFrame reticle: per game too): 1 Tap for Input (a finger on the pad touches), 2 Click
    // for Input (pressing the pad touches, held it drags); 0 Off (config file only). The
    // controller touchpad maps onto the bottom screen. AzaharFrame menuux: Tap by default.
    SwitchableSetting<u32, true> vr_touchpad_touch{1, 0, 2, "vr_touchpad_touch"};
    // AzaharVR input: a controller with two touchpads (Steam Controller, Steam Deck): the one
    // that is the bottom screen: 0 Left, 1 Right, 2 Both. With Both, vr_touchpad_touch is the
    // right pad's and vr_touchpad_touch_left the left one's (1 Tap for Input, 2 Click for Input).
    SwitchableSetting<u32, true> vr_touchpad_side{1, 0, 2, "vr_touchpad_side"};
    SwitchableSetting<u32, true> vr_touchpad_touch_left{1, 1, 2, "vr_touchpad_touch_left"};
    // AzaharVR input: Pointer Dot, a touchpad's and the mouse's dot on the bottom screen: 0 Off,
    // 1 While Touching (a finger on the pad; the mouse for 2 s after it moved), 2 Always.
    SwitchableSetting<u32, true> vr_pointer_dot{1, 0, 2, "vr_pointer_dot"};
    // AzaharFrame menuux: Dynamic Resolution: the internal resolution goes down a step
    // while the headset misses frames and back up when it holds them (frame_xr/dynamic_resolution.h).
    SwitchableSetting<bool> vr_dynamic_resolution{false, "vr_dynamic_resolution"};
    // AzaharFrame mouse: Bottom Screen Reticle: 0 Off, 1 Left Controller, 2 Right Controller,
    // 3 Headset (AzaharFrame input2). That controller (or the head) aims a point on the bottom
    // screen; its trigger (with Headset: either trigger) touches there. AzaharFrame reticle: a
    // global value and, for a game, its own (Per-Game), as the Controls tab's other rows.
    SwitchableSetting<u32, true> vr_bottom_screen_reticle{0, 0, 4, "vr_bottom_screen_reticle"};
    // AzaharFrame mouse: the reticle's At Edge: 0 Follow (the edges drift), 1 Snap to Middle
    // (past an edge it re-zeroes; a held touch lifts and touches again at the middle). Per game
    // too (AzaharFrame reticle).
    SwitchableSetting<u32, true> vr_reticle_at_edge{0, 0, 1, "vr_reticle_at_edge"};
    // AzaharFrame reticle: Reticle Speed, how far the reticle moves for a turn of the head or
    // the controller, times the base mapping (0.5 to 4; frame_xr/input/reticle.h). One value
    // for every aim source; per game too.
    SwitchableSetting<float, true> vr_reticle_speed{2.0f, 0.5f, 4.0f, "vr_reticle_speed"};
    // AzaharFrame fixes7: the reticle's Aim Only While Pressed (it stays in the middle of the
    // bottom screen until the trigger touches) and Right Stick Moves Touch (AzaharFrame kiu:
    // was Stick Moves Reticle; the right stick moves the touch point too, instead of being the
    // C-Stick); frame_xr/input/reticle.h ReticleModes. Per game too.
    SwitchableSetting<bool> vr_reticle_center_until_pressed{false,
                                                            "vr_reticle_center_until_pressed"};
    SwitchableSetting<bool> vr_reticle_stick_moves{false, "vr_reticle_stick_moves"};
    // AzaharFrame kiu: C-Stick at Edge: while the reticle touches near an edge of the bottom
    // screen, the C-Stick is pushed toward that edge too (frame_xr/input/reticle.h
    // ReticleEdgeStick), so a game that turns its camera when the C-Stick aim reaches the edge
    // (Kid Icarus: Uprising with the C-Stick & Gyro mod) turns. Per game too.
    SwitchableSetting<bool> vr_reticle_edge_cstick{false, "vr_reticle_edge_cstick"};
    // AzaharFrame kiugyro: Gyro Aim, per game too: 0 Off, 1 Gyro (the controller's yaw and pitch
    // rates for the C-Stick & Gyro mod of Kid Icarus: Uprising, its grip pauses them), 2 Light
    // Gun (the reticle goes where the controller points on the top screen); frame_xr/input/
    // gyro_aim.h. Gyro Sensitivity scales the gyroscope of Motion Controls in every game. Turn
    // Zone (percent of the screen at each side) and Turn Speed are Light Gun's. New keys only.
    SwitchableSetting<u32, true> vr_gyro_aim{0, 0, 2, "vr_gyro_aim"};
    SwitchableSetting<float, true> vr_gyro_sensitivity{1.0f, 0.2f, 4.0f, "vr_gyro_sensitivity"};
    SwitchableSetting<u32, true> vr_light_gun_turn_zone{10, 0, 30, "vr_light_gun_turn_zone"};
    // AzaharFrame fixa: vr_light_gun_turn_speed is Horizontal Turn Speed (older builds apply it
    // to both axes, as before), vr_light_gun_turn_speed_vertical Vertical Turn Speed (0.4x by
    // default: Kid Icarus: Uprising's aim box leaves far less room above and below than at the
    // sides). A new plain key: older builds ignore it.
    SwitchableSetting<float, true> vr_light_gun_turn_speed{1.0f, 0.2f, 4.0f,
                                                           "vr_light_gun_turn_speed"};
    SwitchableSetting<float, true> vr_light_gun_turn_speed_vertical{
        0.4f, 0.2f, 4.0f, "vr_light_gun_turn_speed_vertical"};
    // AzaharFrame kiugyro: Recoil: a buzz in the aiming controller on each shot while Gyro Aim
    // steers (frame_xr/input/gyro_aim.h Recoil). Per game too. A new key: older builds ignore it.
    SwitchableSetting<bool> vr_light_gun_recoil{true, "vr_light_gun_recoil"};
    // AzaharFrame kiuguns: Weapon in Hand: Kid Icarus: Uprising's equipped weapon drawn in place
    // of the aiming controller while Gyro Aim is on (frame_xr/vis/weapon_fit.h). Per game too. A
    // new key: older builds ignore it.
    SwitchableSetting<bool> vr_light_gun_weapon{true, "vr_light_gun_weapon"};
    // AzaharFrame kiuguns: Laser Sight: with the weapon in hand, Light Gun's red beam and dot over
    // the top screen (off: no beam there, the game's reticle shows the aim). Per game too.
    SwitchableSetting<bool> vr_light_gun_laser{false, "vr_light_gun_laser"};
    // AzaharFrame kiuflash: Muzzle Flash: with the weapon in hand, a short flash at its muzzle on
    // each of the game's own shots (frame_xr/vis/muzzle_flash.h). Per game too. A new key: older
    // builds ignore it (a game's own value is mirrored in vr_controls_preset_done).
    SwitchableSetting<bool> vr_light_gun_flash{true, "vr_light_gun_flash"};
    // AzaharFrame kiuflash: Projectiles: with the weapon in hand, each of the game's own shots
    // flies from its muzzle into the top screen (frame_xr/vis/projectile.h); Projectile Size and
    // Projectile Speed (percent). Per game too. New keys: older builds ignore them; a game's own
    // Projectiles is mirrored in vr_controls_preset_done, the two sliders are not (an older build
    // that saves the game's file sends them back to the global values).
    SwitchableSetting<bool> vr_light_gun_projectile{true, "vr_light_gun_projectile"};
    SwitchableSetting<u32, true> vr_light_gun_projectile_size{100, 50, 200,
                                                              "vr_light_gun_projectile_size"};
    SwitchableSetting<u32, true> vr_light_gun_projectile_speed{100, 50, 200,
                                                               "vr_light_gun_projectile_speed"};
    // AzaharFrame kiufix: Recoil's strength (percent of the full buzz): Charged Shot (a shot
    // after a pause: the charged-shot heuristic) and Rapid Fire (the rest). Weapon Size: 0 Game
    // Size (the fit as the game has it), 1 Hand Size (big weapons down to a hand-held length);
    // Weapon Scale (percent) on top. Per game too. New keys: older builds ignore them; a game's
    // own values are mirrored in vr_controls_preset_done (FrameXr::MirrorAimExtras).
    SwitchableSetting<u32, true> vr_light_gun_recoil_charged{100, 0, 100,
                                                             "vr_light_gun_recoil_charged"};
    SwitchableSetting<u32, true> vr_light_gun_recoil_rapid{50, 0, 100, "vr_light_gun_recoil_rapid"};
    SwitchableSetting<u32, true> vr_light_gun_weapon_size{0, 0, 1, "vr_light_gun_weapon_size"};
    SwitchableSetting<u32, true> vr_light_gun_weapon_scale{100, 50, 150,
                                                           "vr_light_gun_weapon_scale"};
    // AzaharFrame kiuaim3: Direct Aim (frame_xr/input/gyro_aim.h). Turn Zone From: 0 Screen Edge
    // (the outer Turn Zone % of the top screen, as before), 1 Aim Box (from the game's aim box
    // outward). Keep Reticle on Screen: a ray off the top screen keeps the reticle at its edge
    // (turning past the aim box) while the aim is locked. Grip Frees Aim: 0 Hold (free while
    // held), 1 Toggle (a press frees, the next locks). Per game too. New keys: older builds
    // ignore them.
    SwitchableSetting<u32, true> vr_light_gun_turn_zone_from{1, 0, 1,
                                                             "vr_light_gun_turn_zone_from"};
    SwitchableSetting<bool> vr_light_gun_lock{true, "vr_light_gun_lock"};
    SwitchableSetting<u32, true> vr_light_gun_grip{0, 0, 1, "vr_light_gun_grip"};
    // AzaharFrame kiuopacity: Weapon Opacity and Projectile Opacity (percent, 20 to 100): how
    // solid the weapon in hand and the projectiles look; under 100 they are drawn see-through,
    // nearest surface only (frame_xr/vis/see_through.h). Per game too. Plain new keys, no
    // mirror: older builds ignore them, and one that saves a game's file sends them back to the
    // global values.
    SwitchableSetting<u32, true> vr_light_gun_weapon_opacity{100, 20, 100,
                                                             "vr_light_gun_weapon_opacity"};
    SwitchableSetting<u32, true> vr_light_gun_projectile_opacity{100, 20, 100,
                                                                 "vr_light_gun_projectile_opacity"};
    // AzaharFrame kiuweap2: Muzzle Flash Size (percent, 50 to 300): how big the flash at the
    // weapon's tip is (100: kiuweap2's bigger flash). Per game too. A plain new key, no mirror:
    // older builds ignore it.
    SwitchableSetting<u32, true> vr_light_gun_muzzle_flash_size{100, 50, 300,
                                                                "vr_light_gun_muzzle_flash_size"};
    // AzaharFrame kiufire: Trigger Layout (Kid Icarus: Uprising only, per game too): 0 Original
    // (both triggers fire and keep their own buttons, ZL/ZR), 1 Fire and Power (the aiming hand's
    // trigger only fires, the other uses the selected power, the bumpers pick it;
    // input/kiu_trigger_layout.h). A plain new key: older builds ignore it.
    SwitchableSetting<u32, true> vr_kiu_trigger_layout{1, 0, 1, "vr_kiu_trigger_layout"};
    // AzaharFrame kiutoggles: Angel's Aim's first-person options (Kid Icarus: Uprising, Immersive
    // Mode's Angel's Aim; per game too), each once a test switch only. The switch, when set,
    // still wins over the setting (kiu_first_person.h, kiu_turn.h, vis/wrist_screen.h). Off by
    // default, as the switches were. Plain new keys: older builds ignore them.
    // The Secondary Screen on the off hand's wrist (AZAHARFRAME_KIU_WRIST_SCREEN).
    SwitchableSetting<bool> vr_kiu_wrist_screen{false, "vr_kiu_wrist_screen"};
    // The talk panel: the Secondary Screen with the head, below the view (AZAHARFRAME_KIU_FP_TALK).
    SwitchableSetting<bool> vr_kiu_talk_panel{false, "vr_kiu_talk_panel"};
    // Third person: the eye 2.5 m behind and 0.5 m above first person's
    // (AZAHARFRAME_KIU_SHOULDER, which also takes other distances).
    SwitchableSetting<bool> vr_kiu_over_shoulder{false, "vr_kiu_over_shoulder"};
    // Right Stick turning's snap angle in degrees: 30, 45, 60 or 90; 0 (or anything else) smooth
    // (AZAHARFRAME_KIU_SNAP_TURN).
    SwitchableSetting<u32, true> vr_kiu_snap_turn{0, 0, 90, "vr_kiu_snap_turn"};
    // AzaharFrame kiu131: Angel's Aim's Bottom Screen: 0 Off, 1 Persistent (with the view, below
    // it), 2 Wrist. It replaces vr_kiu_wrist_screen and vr_kiu_talk_panel, which are still read
    // while this is 0 and cleared whenever it is chosen (kiu_first_person.h BottomScreenModeFor).
    // AzaharVR: the defaults of the Angel's Aim settings are the owner's Steam Frame ones
    // (2026-11-26); 60 FPS is on by default on PC only.
    SwitchableSetting<u32, true> vr_kiu_bottom_screen{0, 0, 2, "vr_kiu_bottom_screen"};
    // Its size and opacity in percent (Persistent and Wrist alike).
    SwitchableSetting<u32, true> vr_kiu_bottom_size{160, 50, 200, "vr_kiu_bottom_size"};
    SwitchableSetting<u32, true> vr_kiu_bottom_opacity{50, 20, 100, "vr_kiu_bottom_opacity"};
    // AzaharFrame kiu1s: the talk's portraits as a card in Angel's Aim's view, and its opacity in
    // percent.
    SwitchableSetting<bool> vr_kiu_talk_portraits{true, "vr_kiu_talk_portraits"};
    SwitchableSetting<u32, true> vr_kiu_talk_portraits_opacity{50, 20, 100,
                                                               "vr_kiu_talk_portraits_opacity"};
    // AzaharFrame kiuhud2: Bottom Screen HUD, the bottom screen's pieces under the HUD with Bottom
    // Screen Off (frame_xr/kiu_hud2.h OnFor): Hearts and Intensity, Items (the item box, power
    // icon, item held), Treasure Pop-up. Angel's Aim's rows, per game.
    SwitchableSetting<bool> vr_kiu_bottom_hud_hearts{true, "vr_kiu_bottom_hud_hearts"};
    SwitchableSetting<bool> vr_kiu_bottom_hud_items{true, "vr_kiu_bottom_hud_items"};
    SwitchableSetting<bool> vr_kiu_bottom_hud_popup{true, "vr_kiu_bottom_hud_popup"};
    // AzaharFrame kiutalkplace: Portrait Side: off, all the portraits on the off hand's side; on, each
    // on the side the game has it on.
    SwitchableSetting<bool> vr_kiu_portraits_both{true, "vr_kiu_portraits_both"};
    // AzaharFrame kiuaim: the portraits move with the subtitles (Subtitle Height; linked), or
    // degrees to the right and up from their own place.
    SwitchableSetting<bool> vr_kiu_portraits_linked{false, "vr_kiu_portraits_linked"};
    SwitchableSetting<s32, true> vr_kiu_portraits_across{12, -40, 40, "vr_kiu_portraits_across"};
    SwitchableSetting<s32, true> vr_kiu_portraits_height{kKiuPortraitsHeightDefault, -40, 40,
                                                         "vr_kiu_portraits_height"};
    // AzaharFrame kiupowers: the powers (on land) and the special attack's dots (in the air) in
    // Angel's Aim: 0 off, 1 over the off hand, 2 under the health bar, 3 between the bar and the
    // score, 4 under the score; their opacity in percent; with the HUD (2 to 4), degrees to the
    // right and up from that place.
    SwitchableSetting<u32, true> vr_kiu_power_menu{3, 0, 4, "vr_kiu_power_menu"};
    SwitchableSetting<u32, true> vr_kiu_power_menu_opacity{50, 20, 100,
                                                           "vr_kiu_power_menu_opacity"};
    SwitchableSetting<s32, true> vr_kiu_power_menu_across{0, -40, 40, "vr_kiu_power_menu_across"};
    SwitchableSetting<s32, true> vr_kiu_power_menu_height{-5, -40, 40, "vr_kiu_power_menu_height"};
    // AzaharFrame kiu140: HUD in Angel's Aim: 0 where the game puts it, 1 in the view, its size in
    // percent; the health bar and the score side by side as one (linked), where that is (degrees
    // to the right and up from straight ahead), or each with a place of its own.
    SwitchableSetting<u32, true> vr_kiu_hud{1, 0, 1, "vr_kiu_hud"};
    SwitchableSetting<u32, true> vr_kiu_hud_size{100, 40, 200, "vr_kiu_hud_size"};
    /// AzaharFrame kiuhs3a: HUD Opacity, percent: the health bar and the score (In View).
    SwitchableSetting<u32, true> vr_kiu_hud_opacity{100, 20, 100, "vr_kiu_hud_opacity"};
    SwitchableSetting<u32, true> vr_kiu_hud_linked{1, 0, 1, "vr_kiu_hud_linked"};
    SwitchableSetting<s32, true> vr_kiu_hud_across{0, -40, 40, "vr_kiu_hud_across"};
    SwitchableSetting<s32, true> vr_kiu_hud_height{20, -40, 40, "vr_kiu_hud_height"};
    SwitchableSetting<u32, true> vr_kiu_subtitle_size{100, 50, 250, "vr_kiu_subtitle_size"};
    SwitchableSetting<s32, true> vr_kiu_subtitle_height{kKiuSubtitleHeightDefault, -40, 40,
                                                        "vr_kiu_subtitle_height"};
    SwitchableSetting<s32, true> vr_kiu_bar_across{-20, -40, 40, "vr_kiu_bar_across"};
    SwitchableSetting<s32, true> vr_kiu_bar_height{22, -40, 40, "vr_kiu_bar_height"};
    SwitchableSetting<s32, true> vr_kiu_score_across{20, -40, 40, "vr_kiu_score_across"};
    SwitchableSetting<s32, true> vr_kiu_score_height{22, -40, 40, "vr_kiu_score_height"};
    // AzaharFrame kiu140: Pit's Arm on the free hand.
    SwitchableSetting<u32, true> vr_kiu_arm{1, 0, 1, "vr_kiu_arm"};
    // AzaharFrame kiuhands: the hand without the weapon is not drawn in Angel's Aim (Pit's arm, the
    // game's arm or the controller there).
    SwitchableSetting<bool> vr_kiu_hide_off_hand{true, "vr_kiu_hide_off_hand"};
    // AzaharFrame kiu140: Cutscenes in Angel's Aim: 0 in the view, 1 on the Primary Screen.
    SwitchableSetting<u32, true> vr_kiu_cutscenes{0, 0, 1, "vr_kiu_cutscenes"};
    // AzaharFrame kiu140: the Wrist's place: degrees round the wrist, and centimetres up the arm
    // from there (toward the hand below 0). AzaharFrame kiuaim: the degrees count from the back
    // of the wrist (180 the inside), whatever Wrist Side is; they counted from Wrist Side's.
    // vr_kiu_wrist_angle_from is the mark that a file's angle was carried over, once: in the
    // global file 1 (Wrist Side was Back: nothing added) or 2 (Inside: 180 added), which is what
    // a game's file with its own angle gets when it is carried later (its own mark is the file's
    // key, never kept here). citra_qt/configuration/frame_per_game_ini.h.
    SwitchableSetting<u32, true> vr_kiu_wrist_angle{100, 0, 360, "vr_kiu_wrist_angle"};
    Setting<u32> vr_kiu_wrist_angle_from{0, "vr_kiu_wrist_angle_from"};
    SwitchableSetting<s32, true> vr_kiu_wrist_along{0, -12, 25, "vr_kiu_wrist_along"};
    // Persistent's place moved by the grip: degrees right of and below its default place.
    SwitchableSetting<float, true> vr_kiu_bottom_x{4.5f, -60.f, 60.f, "vr_kiu_bottom_x"};
    SwitchableSetting<float, true> vr_kiu_bottom_y{-0.1f, -60.f, 60.f, "vr_kiu_bottom_y"};
    // AzaharFrame kiu131: Reticle Size: the game's own reticle in Angel's Aim's first person, in
    // percent about its middle.
    SwitchableSetting<u32, true> vr_kiu_reticle_size{30, 30, 150, "vr_kiu_reticle_size"};
    /// AzaharVR: Markers: the markers over enemies in first person, percent (15: Off)
    SwitchableSetting<u32, true> vr_kiu_marker_size{30, 15, 100, "vr_kiu_marker_size"};
    /// AzaharFrame kiu133: the View row's third choice, the Game's Camera (Angel's Aim; wins
    /// over vr_kiu_over_shoulder; Kiu::FirstPerson::ViewFor), and Pit Opacity (percent, 20 to
    /// 100) in the views from outside Pit.
    SwitchableSetting<bool> vr_kiu_game_camera{false, "vr_kiu_game_camera"};
    SwitchableSetting<u32, true> vr_kiu_pit_opacity{20, 20, 100, "vr_kiu_pit_opacity"};
    // AzaharFrame kiucam: a tap of the right stick's click in a battle in Angel's Aim: 0 switches
    // the camera, 1 Swap Screens (frame_xr/kiu_camera_tap.h).
    SwitchableSetting<u32, true> vr_kiu_stick_click{0, 0, 1, "vr_kiu_stick_click"};
    // Angel's Aim: the button that dashes and dodges (frame_xr/input/kiu_dodge.h): 0 none, 1 L3
    // while the stick is pushed, 2 B.
    SwitchableSetting<u32, true> vr_kiu_dodge{0, 0, 2, "vr_kiu_dodge"};
    // AzaharFrame kiu60: Kid Icarus: Uprising at 60 pictures a second, read when the game starts
    // (core/file_sys/kiu_60fps.h).
    SwitchableSetting<bool> vr_kiu_60fps{Common::FrameProduct::kPc, "vr_kiu_60fps"};
    // AzaharVR sm3dl: Super Mario 3D Land's built-in fixes (frame_xr/sm3dl_fixes.h), per game:
    // 0 automatic (on in the build they were made with), 1 on, 2 off. The Cheats list's switches.
    SwitchableSetting<u32, true> vr_sm3dl_wider_culling{0, 0, 2, "vr_sm3dl_wider_culling"};
    SwitchableSetting<u32, true> vr_sm3dl_no_cutscene_bars{0, 0, 2, "vr_sm3dl_no_cutscene_bars"};
    // AzaharVR dq8: Dragon Quest VIII's Culling Follows Head (frame_xr/dq8_fixes.h), per game:
    // 0 automatic (on in the build it was made with), 1 on, 2 off.
    SwitchableSetting<u32, true> vr_dq8_culling_follows_head{0, 0, 2,
                                                             "vr_dq8_culling_follows_head"};
    // Optional PokeDaisy 3DS mod (off by default, per-game under Mods > PokeDaisy;
    // frame_xr/pokedaisy_3ds.h): Free Field Camera (right stick yaw/pitch + Gen 6 Circle Pad
    // rotation) and Field Camera Zoom (0: 1x, 1: 1.35x, 2: 1.75x). The Companion's three are
    // the 3DS and DS games' both (common/pokedaisy_companion.h): on (read only, so on by
    // default), Companion Location (0: Secondary Screen, 1: Side Panel, the default) and, out of
    // VR, Show in Flat (over the Secondary Screen; DS games only so far).
    SwitchableSetting<bool> vr_pd3ds_camera{false, "vr_pd3ds_camera"};
    SwitchableSetting<u32, true> vr_pd3ds_zoom{0, 0, 2, "vr_pd3ds_zoom"};
    /// PokeDaisy (GBA/GB): how its HUD is drawn bigger: 0 MMPX, 1 xBRZ, 2 Same as Game, 3 Off
    SwitchableSetting<u32, true> vr_pokedaisy_hud_upscaling{0, 0, 3, "vr_pokedaisy_hud_upscaling"};
    SwitchableSetting<bool> vr_pd3ds_companion{true, "vr_pd3ds_companion"};
    SwitchableSetting<u32, true> vr_pd3ds_companion_location{1, 0, 1,
                                                             "vr_pd3ds_companion_location"};
    SwitchableSetting<bool> pd_companion_flat{false, "pd_companion_flat"};
    // AzaharFrame kiu: in a game's own file only: the Controls preset's values already decided
    // for this game (FrameXr::ControlsPresetField bits). A value the preset gave, or the game
    // already had, is never given again, so a later choice (Use Global Value too) stays.
    SwitchableSetting<u32> vr_controls_preset_done{0, "vr_controls_preset_done"};
    // AzaharFrame mouse: one-time toasts, shown once per install: the reticle's controls when it
    // is first set to a controller, and the mouse's when one is first found.
    SwitchableSetting<bool> vr_hint_reticle_shown{false, "vr_hint_reticle_shown"};
    SwitchableSetting<bool> vr_hint_mouse_shown{false, "vr_hint_mouse_shown"};
    // AzaharFrame autosave (VR and Flat; a global value and a game's own): a save state of its own
    // every few minutes of play, when the VR menu opens and when the game is closed
    // (core/autosave.h). Every is in minutes (1, 2, 5, 10 or 15); Keep is how many the game keeps
    // (1 to 10), the oldest go.
    SwitchableSetting<bool> autosave_enabled{false, "autosave_enabled"};
    SwitchableSetting<u32, true> autosave_every{5, 1, 15, "autosave_every"};
    SwitchableSetting<u32, true> autosave_keep{3, 1, 10, "autosave_keep"};
    // AzaharVR: DS and GBA games (a global value and a game's own). Console Mode is read when the
    // game starts: 0 Automatic, 1 DS, 2 DSi (Common::AltCore::DsConsole).
    SwitchableSetting<u32, true> ds_console_mode{0, 0, 2, "ds_console_mode"};
    SwitchableSetting<bool> ds_touch_enabled{true, "ds_touch_enabled"};
    // 0, 90 or 270 degrees (Common::AltCore::RotationDegrees)
    SwitchableSetting<u32, true> ds_screen_rotation{0, 0, 2, "ds_screen_rotation"};
    // AzaharVR ds-follow3d: which DS screen is in the Primary slot: 0 the top one, 1 the one with
    // the 3D picture, following the game (frame_xr/input/ds_follow.h). Dragon Quest IX starts on 1
    // (Common::DsThreeD::StartsOnThreeDScreen).
    SwitchableSetting<u32, true> ds_primary_screen{0, 0, 1, "ds_primary_screen"};
    // The light a game's solar sensor sees; 6 is the GBA core's own start.
    SwitchableSetting<u32, true> gba_solar_level{6, 0, 10, "gba_solar_level"};
    // GBA and Game Boy games. The Second Screen is read when the game starts: 0 PokeDaisy, 1 GBA DS,
    // 2 Off (FrameCores::SecondScreen). Allow Game Editing off: the game is never written to.
    SwitchableSetting<u32, true> gba_second_screen{0, 0, 2, "gba_second_screen"};
    SwitchableSetting<bool> gba_allow_editing{false, "gba_allow_editing"};
    // GBA DS's, as Common::AltCore::DriverOption
    SwitchableSetting<bool> gba_rotate_pages{false, "gba_rotate_pages"};
    SwitchableSetting<u32, true> gba_map_refresh{1, 0, 3, "gba_map_refresh"};
    // The graphics settings a console group has of its own (Settings::Graphics): the 3DS's are
    // resolution_factor and texture_filter above, which keep their keys and values. The GBA group
    // (GBA, Game Boy, Game Boy Color) has Layer Depth (0 off, 1 to 3: how far back the background
    // layers go in the headset) under the keys it had before there were groups.
    SwitchableSetting<u32, true> ds_resolution_factor{kDsResolutionDefault, 0, 18,
                                                      "ds_resolution_factor"};
    SwitchableSetting<TextureFilter> ds_texture_filter{TextureFilter::NoFilter,
                                                       "ds_texture_filter"};
    SwitchableSetting<u32, true> ds_layer_depth{0, 0, 6, "ds_layer_depth"};
    SwitchableSetting<bool> ds_invert_depth{false, "ds_invert_depth"};
    // How Layer Depth handles uncovered outer screen edges: 0 Stretch, 1 Crop, 2 Overscan, 3 Black
    SwitchableSetting<u32, true> ds_depth_edges{3, 0, 3, "ds_depth_edges"};
    // Which of the DS's screens Layer Depth is for: 0 both, 1 the top one, 2 the bottom one; with
    // ds_depth_by_slot 1 the one in the Primary slot, 2 the one in the Secondary slot
    SwitchableSetting<u32, true> ds_depth_on{0, 0, 2, "ds_depth_on"};
    SwitchableSetting<bool> ds_depth_by_slot{false, "ds_depth_by_slot"};
    // DS 3D scene stereo strength (0 to 100 %, step 5, default 100), inside Layer Depth's room.
    SwitchableSetting<u32, true> ds_3d_depth{100, 0, 100, "ds_3d_depth"};
    // Next-gen 3D (DS): 3D Style, Dominant Eye, Diorama Volume, Auto Depth, HUD Depth, Debug Tint
    SwitchableSetting<u32, true> ds_stereo_style{0, 0, 1, "ds_stereo_style"};
    SwitchableSetting<u32, true> ds_dominant_eye{0, 0, 2, "ds_dominant_eye"};
    SwitchableSetting<u32, true> ds_diorama_volume{3, 0, 3, "ds_diorama_volume"};
    SwitchableSetting<u32, true> ds_diorama_auto_depth{0, 0, 2, "ds_diorama_auto_depth"};
    SwitchableSetting<u32, true> ds_diorama_shadows{0, 0, 2, "ds_diorama_shadows"};
    SwitchableSetting<s32, true> ds_hud_depth{0, -50, 50, "ds_hud_depth"};
    SwitchableSetting<s32, true> ds_convergence{0, -100, 100, "ds_convergence"};
    SwitchableSetting<u32, true> ds_stereo_debug_tint{0, 0, 3, "ds_stereo_debug_tint"};
    // Shaders, GB Palettes, Colour Correction, and GBA Map Layer Split
    SwitchableSetting<u32, true> vr_shader{0, 0, 8, "vr_shader"};
    SwitchableSetting<std::string> vr_custom_shader{"", "vr_custom_shader"};
    SwitchableSetting<u32, true> vr_shader_strength{100, 0, 100, "vr_shader_strength"};
    SwitchableSetting<u32, true> vr_crt_curvature{50, 0, 100, "vr_crt_curvature"};
    SwitchableSetting<bool> vr_shader_secondary{true, "vr_shader_secondary"};
    SwitchableSetting<bool> n3ds_diorama_shader_unused{false, "n3ds_diorama_shader_unused"};
    SwitchableSetting<u32, true> ds_shader{0, 0, 8, "ds_shader"};
    SwitchableSetting<std::string> ds_custom_shader{"", "ds_custom_shader"};
    SwitchableSetting<u32, true> ds_shader_strength{100, 0, 100, "ds_shader_strength"};
    SwitchableSetting<u32, true> ds_crt_curvature{50, 0, 100, "ds_crt_curvature"};
    SwitchableSetting<bool> ds_shader_secondary{true, "ds_shader_secondary"};
    SwitchableSetting<bool> ds_diorama_shader{true, "ds_diorama_shader"};
    SwitchableSetting<u32, true> gba_shader{0, 0, 8, "gba_shader"};
    SwitchableSetting<std::string> gba_custom_shader{"", "gba_custom_shader"};
    SwitchableSetting<u32, true> gba_shader_strength{100, 0, 100, "gba_shader_strength"};
    SwitchableSetting<u32, true> gba_crt_curvature{50, 0, 100, "gba_crt_curvature"};
    SwitchableSetting<bool> gba_shader_secondary{false, "gba_shader_secondary"};
    SwitchableSetting<bool> gba_diorama_shader{true, "gba_diorama_shader"};
    SwitchableSetting<u32, true> ds_color_correction{0, 0, 2, "ds_color_correction"};
    SwitchableSetting<u32, true> gba_color_correction{0, 0, 1, "gba_color_correction"};
    SwitchableSetting<u32, true> n3ds_color_correction_unused{0, 0, 2,
                                                              "n3ds_color_correction_unused"};
    SwitchableSetting<u32, true> gb_palette{0, 0, 9, "gb_palette"};
    SwitchableSetting<bool> gba_map_layer_split{false, "gba_map_layer_split"};
    // Custom Layer Depth (GBA): each layer moved from where the game's priority puts it, in % of
    // the whole depth, + away (Common::LayerDepth::Custom)
    SwitchableSetting<bool> gba_custom_layers{false, "gba_custom_layers"};
    SwitchableSetting<s32, true> gba_layer_offset_bg0{0, -100, 100, "gba_layer_offset_bg0"};
    SwitchableSetting<s32, true> gba_layer_offset_bg1{0, -100, 100, "gba_layer_offset_bg1"};
    SwitchableSetting<s32, true> gba_layer_offset_bg2{0, -100, 100, "gba_layer_offset_bg2"};
    SwitchableSetting<s32, true> gba_layer_offset_bg3{0, -100, 100, "gba_layer_offset_bg3"};
    SwitchableSetting<s32, true> gba_layer_offset_sprites{0, -100, 100,
                                                          "gba_layer_offset_sprites"};
    // Super Resolution: 0 Off, 1 AMD FidelityFX CAS, 2 Qualcomm SGSR 1.0, 3 Qualcomm SGSR 2
    SwitchableSetting<u32, true> vr_super_resolution{0, 0, 3, "vr_super_resolution"};
    SwitchableSetting<u32, true> vr_super_resolution_sharpness{75, 0, 100,
                                                               "vr_super_resolution_sharpness"};
    SwitchableSetting<u32, true> ds_super_resolution{0, 0, 3, "ds_super_resolution"};
    SwitchableSetting<u32, true> ds_super_resolution_sharpness{75, 0, 100,
                                                               "ds_super_resolution_sharpness"};
    SwitchableSetting<u32, true> gba_super_resolution{0, 0, 3, "gba_super_resolution"};
    SwitchableSetting<u32, true> gba_super_resolution_sharpness{75, 0, 100,
                                                                "gba_super_resolution_sharpness"};
    // Meta Quest Super Resolution (XR_FB_composition_layer_settings): 0 Off, 1 Normal, 2 Quality
    SwitchableSetting<u32, true> vr_meta_super_resolution{0, 0, 2, "vr_meta_super_resolution"};
    // Lossless Scaling Frame Generation (LSFG, runtime user Lossless.dll):
    // 0 Off, 1 2x, 2 3x, 3 Target 60 FPS, 4 Target 90 FPS, 5 Target 120 FPS
    SwitchableSetting<u32, true> vr_frame_gen{0, 0, 5, "vr_frame_gen"};
    // LSFG optical-flow scale percentage (50, 75, 100; clamped 25..100)
    SwitchableSetting<u32, true> vr_frame_gen_flow{75, 25, 100, "vr_frame_gen_flow"};
    SwitchableSetting<u32, true> gba_resolution_factor{kGbaResolutionDefault, 0, 18,
                                                       "gba_resolution_factor"};
    SwitchableSetting<TextureFilter> gba_texture_filter{TextureFilter::NoFilter,
                                                        "gba_texture_filter"};
    SwitchableSetting<u32, true> layer_depth{0, 0, 6, "layer_depth"};
    SwitchableSetting<bool> invert_depth{false, "invert_depth"};
    SwitchableSetting<u32, true> depth_edges{3, 0, 3, "depth_edges"};
    // Next-gen 3D (GB/GBC/GBA): 3D Style, Dominant Eye, Diorama Volume, Auto Depth
    SwitchableSetting<u32, true> gba_stereo_style{0, 0, 1, "gba_stereo_style"};
    SwitchableSetting<u32, true> gba_dominant_eye{0, 0, 2, "gba_dominant_eye"};
    SwitchableSetting<u32, true> gba_diorama_volume{3, 0, 3, "gba_diorama_volume"};
    SwitchableSetting<u32, true> gba_diorama_auto_depth{0, 0, 2, "gba_diorama_auto_depth"};
    SwitchableSetting<u32, true> gba_diorama_shadows{0, 0, 2, "gba_diorama_shadows"};
    SwitchableSetting<u32, true> n3ds_diorama_shadows_unused{0, 0, 2,
                                                             "n3ds_diorama_shadows_unused"};
    // Unused placeholders for ConsoleGraphics uniformity
    SwitchableSetting<u32, true> n3ds_stereo_style_unused{0, 0, 1, "n3ds_stereo_style_unused"};
    SwitchableSetting<u32, true> n3ds_dominant_eye_unused{0, 0, 2, "n3ds_dominant_eye_unused"};
    SwitchableSetting<u32, true> n3ds_diorama_volume_unused{0, 0, 3, "n3ds_diorama_volume_unused"};
    SwitchableSetting<u32, true> n3ds_diorama_auto_depth_unused{0, 0, 2,
                                                                "n3ds_diorama_auto_depth_unused"};
    SwitchableSetting<s32, true> gba_hud_depth_unused{0, -50, 50, "gba_hud_depth_unused"};
    SwitchableSetting<s32, true> gba_convergence{0, -100, 100, "gba_convergence"};
    SwitchableSetting<u32, true> gba_stereo_debug_tint_unused{0, 0, 3,
                                                              "gba_stereo_debug_tint_unused"};
    // Position: Screen Layout, Screen Gap, Hide Secondary Screen and Screen Curve (a global value
    // and a game's own), as vr_screen_layout, vr_screen_gap, vr_hide_bottom_screen and
    // vr_screen_curve are the 3DS's.
    SwitchableSetting<bool> ds_vr_hide_bottom_screen{false, "ds_vr_hide_bottom_screen"};
    SwitchableSetting<u32, true> ds_vr_screen_layout{0, 0, 2, "ds_vr_screen_layout"};
    SwitchableSetting<u32, true> ds_vr_screen_gap{kScreenGapDefault, 0, 20, "ds_vr_screen_gap"};
    SwitchableSetting<u32, true> ds_vr_screen_curve{0, 0, 180, "ds_vr_screen_curve"};
    SwitchableSetting<bool> gba_vr_hide_bottom_screen{false, "gba_vr_hide_bottom_screen"};
    SwitchableSetting<u32, true> gba_vr_screen_layout{0, 0, 2, "gba_vr_screen_layout"};
    SwitchableSetting<u32, true> gba_vr_screen_gap{kScreenGapDefault, 0, 20, "gba_vr_screen_gap"};
    SwitchableSetting<u32, true> gba_vr_screen_curve{0, 0, 180, "gba_vr_screen_curve"};
    // The 3DS has no Layer Depth: what Graphics(N3DS) gives for it, never read or saved.
    SwitchableSetting<u32, true> n3ds_layer_depth_unused{0, 0, 6, "n3ds_layer_depth_unused"};
    SwitchableSetting<bool> n3ds_invert_depth_unused{false, "n3ds_invert_depth_unused"};
    SwitchableSetting<u32, true> n3ds_depth_edges_unused{3, 0, 3, "n3ds_depth_edges_unused"};
    // Depth On is the DS's alone: what Graphics gives for the others.
    SwitchableSetting<u32, true> depth_on_unused{0, 0, 2, "depth_on_unused"};
    SwitchableSetting<bool> depth_by_slot_unused{false, "depth_by_slot_unused"};
    SwitchableSetting<u32, true> ds_3d_depth_unused{100, 0, 100, "ds_3d_depth_unused"};
};

extern Values values;

/// One console group's copy of the settings that are not shared between emulators. The code that
/// draws or shows a game reads the running console's through Graphics(ActiveConsole()); moving one
/// more setting to the groups is a member here, one in Values per group, and the lines of
/// ForEachConsoleSetting (config.cpp, per_game_keys.h, RestoreGlobalState).
struct ConsoleGraphics {
    SwitchableSetting<u32, true>& resolution_factor;
    SwitchableSetting<TextureFilter>& texture_filter;
    SwitchableSetting<u32, true>& layer_depth;
    SwitchableSetting<bool>& invert_depth;
    SwitchableSetting<u32, true>& depth_edges;
    SwitchableSetting<u32, true>& depth_on;
    SwitchableSetting<bool>& depth_by_slot;
    SwitchableSetting<u32, true>& ds_3d_depth;
    SwitchableSetting<u32, true>& screen_layout;
    SwitchableSetting<u32, true>& screen_gap;
    SwitchableSetting<bool>& hide_bottom_screen;
    SwitchableSetting<u32, true>& screen_curve;
    SwitchableSetting<u32, true>& stereo_style;
    SwitchableSetting<u32, true>& dominant_eye;
    SwitchableSetting<u32, true>& diorama_volume;
    SwitchableSetting<u32, true>& diorama_auto_depth;
    SwitchableSetting<s32, true>& hud_depth;
    SwitchableSetting<u32, true>& stereo_debug_tint;
    SwitchableSetting<s32, true>& convergence; ///< 3D Convergence
    SwitchableSetting<u32, true>& shader;      ///< 0 Off, 1..6/8 curated presets, 7 Custom (.slang)
    SwitchableSetting<std::string>& custom_shader; ///< absolute path to .slang / .slangp
    SwitchableSetting<u32, true>& shader_strength; ///< 0..100% shader intensity
    SwitchableSetting<u32, true>& crt_curvature;   ///< 0..100% CRT barrel curvature
    SwitchableSetting<bool>& shader_secondary;     ///< Apply shader to secondary screen too
    SwitchableSetting<bool>& diorama_shader;       ///< Apply shader inside Depth Layers
    SwitchableSetting<u32, true>& color_correction; ///< 0 Off, 1 On / DS Lite, 2 DS Phat
    SwitchableSetting<u32, true>& super_resolution; ///< 0 Off, 1 AMD CAS, 2 SGSR 1.0
    SwitchableSetting<u32, true>& super_resolution_sharpness; ///< 0..100% sharpness
    SwitchableSetting<u32, true>& diorama_shadows; ///< 3D Diorama: 0 Off, 1 Soft, 2 Strong
};

ConsoleGraphics Graphics(ConsoleGroup group);

/// The group of the game that is running (N3DS while none, or a 3DS game).
ConsoleGroup ActiveConsole();
void SetActiveConsole(ConsoleGroup group);
inline ConsoleGraphics RunningGraphics() {
    return Graphics(ActiveConsole());
}

/// The Texture Filter a console's games are drawn with: GB/GBA have no Bicubic or ScaleForce
/// (made for 3DS textures, they smear pixel art as if the picture were smaller); None for those.
constexpr TextureFilter ShownTextureFilter(ConsoleGroup group, TextureFilter filter) {
    static_assert(static_cast<unsigned>(TextureFilter::Bicubic) == 2 &&
                  static_cast<unsigned>(TextureFilter::ScaleForce) == 3);
    return LacksTextureFilter(group, static_cast<unsigned>(filter)) ? TextureFilter::NoFilter
                                                                    : filter;
}

/// Calls `f` with every setting of every console group beyond the 3DS's own (not the 3DS's:
/// they are Settings::values.resolution_factor and texture_filter, as before).
template <typename F>
void ForEachConsoleSetting(F&& f) {
    auto& v = values;
    f(v.ds_resolution_factor);
    f(v.ds_texture_filter);
    f(v.ds_layer_depth);
    f(v.ds_invert_depth);
    f(v.ds_depth_edges);
    f(v.ds_depth_on);
    f(v.ds_depth_by_slot);
    f(v.ds_3d_depth);
    f(v.gba_resolution_factor);
    f(v.gba_texture_filter);
    f(v.layer_depth);
    f(v.invert_depth);
    f(v.depth_edges);
    f(v.ds_vr_screen_layout);
    f(v.ds_vr_screen_gap);
    f(v.ds_vr_hide_bottom_screen);
    f(v.gba_vr_screen_layout);
    f(v.gba_vr_screen_gap);
    f(v.gba_vr_hide_bottom_screen);
    f(v.ds_vr_screen_curve);
    f(v.gba_vr_screen_curve);
    f(v.ds_stereo_style);
    f(v.ds_dominant_eye);
    f(v.ds_diorama_volume);
    f(v.ds_diorama_auto_depth);
    f(v.ds_diorama_shadows);
    f(v.ds_hud_depth);
    f(v.ds_stereo_debug_tint);
    f(v.ds_convergence);
    f(v.gba_convergence);
    f(v.gba_stereo_style);
    f(v.gba_dominant_eye);
    f(v.gba_diorama_volume);
    f(v.gba_diorama_auto_depth);
    f(v.gba_diorama_shadows);
    f(v.vr_shader);
    f(v.vr_custom_shader);
    f(v.vr_shader_strength);
    f(v.vr_crt_curvature);
    f(v.vr_shader_secondary);
    f(v.ds_shader);
    f(v.ds_custom_shader);
    f(v.ds_shader_strength);
    f(v.ds_crt_curvature);
    f(v.ds_shader_secondary);
    f(v.ds_diorama_shader);
    f(v.gba_shader);
    f(v.gba_custom_shader);
    f(v.gba_shader_strength);
    f(v.gba_crt_curvature);
    f(v.gba_shader_secondary);
    f(v.gba_diorama_shader);
    f(v.ds_color_correction);
    f(v.gba_color_correction);
    f(v.gb_palette);
    f(v.gba_map_layer_split);
    f(v.gba_custom_layers);
    f(v.gba_layer_offset_bg0);
    f(v.gba_layer_offset_bg1);
    f(v.gba_layer_offset_bg2);
    f(v.gba_layer_offset_bg3);
    f(v.gba_layer_offset_sprites);
    f(v.vr_super_resolution);
    f(v.vr_super_resolution_sharpness);
    f(v.ds_super_resolution);
    f(v.ds_super_resolution_sharpness);
    f(v.gba_super_resolution);
    f(v.gba_super_resolution_sharpness);
    f(v.vr_meta_super_resolution);
    f(v.vr_frame_gen);
    f(v.vr_frame_gen_flow);
}

bool IsConfiguringGlobal();
void SetConfiguringGlobal(bool is_global);

float Volume();

void LogSettings();

// Restore the global state of all applicable settings in the Values struct
void RestoreGlobalState(bool is_powered_on);

/// Gets the graphics API that should be used; not necessarily one set in settings
Settings::GraphicsAPI GetWorkingGraphicsAPI();

// Input profiles
void LoadProfile(int index);
void SaveProfile(int index);
void CreateProfile(std::string name);
void DeleteProfile(int index);
void RenameCurrentProfile(std::string new_name);

extern bool is_temporary_frame_limit;
extern double temporary_frame_limit;
static inline void ResetTemporaryFrameLimit() {
    is_temporary_frame_limit = false;
    temporary_frame_limit = 0;
}
static inline double GetFrameLimit() {
    return is_temporary_frame_limit ? temporary_frame_limit : values.frame_limit.GetValue();
}

/// AzaharFrame kiumode: Immersive Mode's stored values (values.vr_immersive_mode).
inline constexpr u32 kImmersiveModeOtherGames = 3;
inline constexpr u32 kImmersiveModeAngelsAim = 4;
/// AzaharFrame kiumode: the mode a stored Immersive Mode is drawn in: Angel's Aim (4) is drawn as
/// Full (6DoF): Other Games (3) in every game; its first person (Kid Icarus: Uprising only) is
/// frame_xr's (kiu_first_person.h). Every reader that means "which Full mode is drawn" uses this.
constexpr u32 ImmersiveRenderModeOf(u32 stored) {
    return stored == kImmersiveModeAngelsAim ? kImmersiveModeOtherGames : stored;
}
/// The running game's (values.vr_immersive_mode), as drawn. Any thread.
inline u32 ImmersiveRenderMode() {
    return ImmersiveRenderModeOf(values.vr_immersive_mode.GetValue());
}

} // namespace Settings
