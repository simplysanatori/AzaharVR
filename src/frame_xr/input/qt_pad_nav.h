// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

// AzaharFrame qtfit: a gamepad moving through Azahar's windows (citra_qt/frame_pad_nav.h does
// the moving). This is the timing: one pad's SDL state in, the steps due now out. The D-pad and
// the left stick are directions, repeating while held; A goes in (when let go), B goes back, X
// opens the focused item's menu, the bumpers change tabs, the triggers page, View tapped opens the
// menu bar. Buttons are read by their labels (a Switch pad's A is its A wherever SDL puts it).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>
#include "frame_xr/input/gamepads.h"
#include "input_common/main.h"

namespace FrameXr::Input {

enum class NavAction : uint8_t {
    Up,
    Down,
    Left,
    Right,
    Accept,
    Back,
    Options,
    PrevTab,
    NextTab,
    PageUp,
    PageDown,
    MenuBar,
};
inline constexpr std::size_t kNumNavActions = 12;

const char* NavActionName(NavAction a);

struct PadNavTiming {
    /// A direction held: one step at once, the second after this, then every repeat_ns.
    int64_t repeat_delay_ns = 400'000'000;
    int64_t repeat_ns = 110'000'000;
    float stick_on = 0.6f;  ///< the left stick is a direction past this
    float stick_off = 0.4f; ///< and lets go below this
    float trigger_on = 0.6f;
    int64_t view_tap_ns = 500'000'000; ///< View let go this soon is a tap (held, it is Flat's)
    float scroll_deadzone = 0.25f;
};

class PadNav {
public:
    explicit PadNav(PadNavTiming timing = {}) : timing_(timing) {}

    /// One read of the pad. `swap_labels`: SDL's A/B and X/Y are by position on a pad labelled
    /// the Nintendo way (its A is SDL's B). Returns the steps due now.
    std::vector<NavAction> Update(const InputCommon::SDLPadState& s, bool swap_labels,
                                  int64_t now_ns);

    /// What is held now is no press until let go (the windows just took the pad over).
    void Swallow() {
        swallow_ = true;
    }

    /// The right stick, up positive, 0 in its dead zone (scrolls the page).
    float Scroll() const {
        return scroll_;
    }

private:
    PadNavTiming timing_;
    std::array<bool, kNumNavActions> down_{};
    std::array<bool, kNumNavActions> swallowed_{};
    std::array<int64_t, kNumNavActions> next_ns_{};
    int stick_x_ = 0; ///< -1, 0, 1 with hysteresis
    int stick_y_ = 0;
    bool swallow_ = true; ///< the first read: what is held already counts as no press
    int64_t view_down_ns_ = 0;
    bool view_down_ = false;
    bool view_swallowed_ = false;
    float scroll_ = 0.0f;
};

/// Whether a pad's SDL face buttons need swapping to read them by label (see PadNav::Update).
bool PadNavSwapLabels(const InputCommon::SDLPadInfo& info);

inline bool PadNavSwapLabels(const InputCommon::SDLPadInfo& info) {
    const PadType type = PadTypeOf(info);
    return NintendoLabels(type) && !ReportsByLabel(type, info.steam_virtual);
}

inline const char* NavActionName(NavAction a) {
    static constexpr std::array<const char*, kNumNavActions> kNames{
        "Up",      "Down",    "Left",    "Right",  "Accept",   "Back",
        "Options", "PrevTab", "NextTab", "PageUp", "PageDown", "MenuBar"};
    return kNames[static_cast<std::size_t>(a)];
}

inline std::vector<NavAction> PadNav::Update(const InputCommon::SDLPadState& s, bool swap_labels,
                                             int64_t now_ns) {
    // SDL_GameControllerButton and SDL_GameControllerAxis numbers (input_common/main.h)
    constexpr std::size_t kA = 0, kB = 1, kX = 2, kY = 3, kBack = 4, kLB = 9, kRB = 10, kUp = 11,
                          kDown = 12, kLeft = 13, kRight = 14;
    constexpr std::size_t kLX = 0, kLY = 1, kRY = 3, kLT = 4, kRT = 5;
    const auto hyst = [this](int now, float v) {
        if (now > 0 && v < timing_.stick_off) {
            now = 0;
        } else if (now < 0 && v > -timing_.stick_off) {
            now = 0;
        }
        if (v >= timing_.stick_on) {
            now = 1;
        } else if (v <= -timing_.stick_on) {
            now = -1;
        }
        return now;
    };
    stick_x_ = hyst(stick_x_, s.axes[kLX]);
    stick_y_ = hyst(stick_y_, -s.axes[kLY]); // SDL's Y grows downwards
    const float ry = -s.axes[kRY];
    scroll_ = std::abs(ry) < timing_.scroll_deadzone ? 0.0f : ry;

    std::array<bool, kNumNavActions> held{};
    const auto set = [&held](NavAction a, bool v) { held[static_cast<std::size_t>(a)] = v; };
    set(NavAction::Up, s.buttons[kUp] || stick_y_ > 0);
    set(NavAction::Down, s.buttons[kDown] || stick_y_ < 0);
    set(NavAction::Left, s.buttons[kLeft] || stick_x_ < 0);
    set(NavAction::Right, s.buttons[kRight] || stick_x_ > 0);
    set(NavAction::Accept, s.buttons[swap_labels ? kB : kA]);
    set(NavAction::Back, s.buttons[swap_labels ? kA : kB]);
    set(NavAction::Options, s.buttons[swap_labels ? kY : kX]);
    set(NavAction::PrevTab, s.buttons[kLB]);
    set(NavAction::NextTab, s.buttons[kRB]);
    set(NavAction::PageUp, s.axes[kLT] >= timing_.trigger_on);
    set(NavAction::PageDown, s.axes[kRT] >= timing_.trigger_on);

    const bool view = s.buttons[kBack];
    std::vector<NavAction> out;
    if (swallow_) {
        swallow_ = false;
        swallowed_ = held;
        down_ = {}; // an A let go while the windows did not have the pad is no press
        view_swallowed_ = view;
    }
    for (std::size_t i = 0; i < kNumNavActions; i++) {
        if (!held[i]) {
            // A acts when let go: a binding it starts (the Gamepads page, the Controls page's
            // buttons) then listens with nothing held, so the A that picked it is no answer
            if (static_cast<NavAction>(i) == NavAction::Accept && down_[i] && !swallowed_[i]) {
                out.push_back(NavAction::Accept);
            }
            swallowed_[i] = false;
            down_[i] = false;
            continue;
        }
        if (swallowed_[i]) {
            continue;
        }
        const auto a = static_cast<NavAction>(i);
        const bool repeats = a == NavAction::Up || a == NavAction::Down || a == NavAction::Left ||
                             a == NavAction::Right || a == NavAction::PageUp ||
                             a == NavAction::PageDown;
        if (!down_[i]) {
            down_[i] = true;
            next_ns_[i] = now_ns + timing_.repeat_delay_ns;
            if (a != NavAction::Accept) { // A: on its release (below)
                out.push_back(a);
            }
        } else if (repeats && now_ns >= next_ns_[i]) {
            next_ns_[i] = now_ns + timing_.repeat_ns;
            out.push_back(a);
        }
    }
    // Anything else while A is held (B closing the window, say): A's release is no press
    constexpr auto kAccept = static_cast<std::size_t>(NavAction::Accept);
    if (held[kAccept] && down_[kAccept] &&
        std::any_of(out.begin(), out.end(), [](NavAction a) { return a != NavAction::Accept; })) {
        swallowed_[kAccept] = true;
    }
    // View: a tap (let go soon, nothing else pressed meanwhile) opens the menu bar; a hold
    // or a chord is Flat's (stop the game, switch modes).
    if (view && !view_down_) {
        view_down_ = true;
        view_down_ns_ = now_ns;
    } else if (!view && view_down_) {
        view_down_ = false;
        if (!view_swallowed_ && now_ns - view_down_ns_ < timing_.view_tap_ns) {
            out.push_back(NavAction::MenuBar);
        }
        view_swallowed_ = false;
    }
    if (view_down_ && !out.empty()) {
        view_swallowed_ = true; // a chord with View
    }
    if (view_down_ && (s.buttons[kY] || s.buttons[kX] || s.buttons[kA] || s.buttons[kB] ||
                       s.buttons[kLB] || s.buttons[kRB] || s.buttons[6])) {
        view_swallowed_ = true;
    }
    if (!view) {
        view_swallowed_ = false;
    }
    return out;
}

} // namespace FrameXr::Input
