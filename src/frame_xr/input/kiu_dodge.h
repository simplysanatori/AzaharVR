// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Angel's Aim: a dash (land battles) or a dodge (air battles) on a button, where the game wants a
// flick of the Circle Pad. The game does all of it: the stubs (tools/kiu_hooks/stubs.s dash_stub,
// dodge_stub) only say the flick happened, so the way, the tiredness and the rules are its own.
// The way is the Circle Pad's, as the game has it: by its camera, which in first person is the
// view's.
//
// Pure, unit tested (src/tests/frame_xr/kiu_dodge.cpp); the atomics carry a press from the XR
// thread (InputBridge) to the emulation thread (kiu_hooks.cpp).

#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>

namespace FrameXr::Input::KiuDodge {

/// Settings::values.vr_kiu_dodge.
inline constexpr uint32_t kOff = 0, kStickClick = 1, kB = 2;

/// A stick leaned less than this is at rest for L3: its click keeps its own job then (Hide or Show
/// Secondary Screen, Screen Layout), and the app ignores the click of a stick leaned further
/// (mapper.h reset_click_max_deflection, pc_scheme.h click_max_deflection): that one is free.
inline constexpr float kLeaned = 0.5f;

/// The button, once an XR frame.
class Button {
public:
    struct In {
        uint32_t setting = kOff;
        bool listens = false; ///< Angel's Aim in a battle, no cutscene, pause or menu of the game
        bool stick_click = false;
        bool b = false;        ///< the 3DS's B, after the controls profile
        float x = 0.0f, y = 0.0f; ///< the Circle Pad, right and up
    };
    struct Out {
        bool press = false;
        bool take_b = false; ///< B is the dodge's: the game doesn't get it
    };
    Out Update(const In& in) {
        Out out;
        const bool held = in.setting == kStickClick ? in.stick_click
                          : in.setting == kB        ? in.b
                                                    : false;
        if (held && !held_) {
            const bool leaned = std::hypot(in.x, in.y) > kLeaned;
            out.press = in.listens && (in.setting == kB || leaned);
            taken_ = in.listens && in.setting == kB;
        }
        held_ = held;
        taken_ = taken_ && held; // a B that went down for a dodge stays the dodge's until let go
        out.take_b = taken_;
        return out;
    }

private:
    bool held_ = false, taken_ = false;
};

/// Which way an air dodge goes with no lean: the way he last moved, left if he hasn't.
struct Way {
    float x = -1.0f, y = 0.0f; ///< right and up, a unit vector
    void Update(float lean_x, float lean_y) {
        const float n = std::hypot(lean_x, lean_y);
        if (n > 0.25f && std::isfinite(n)) {
            x = lean_x / n;
            y = lean_y / n;
        }
    }
};

/// The flags for the stubs (their MB_DODGE_FLAGS), once a VBlank: a press is up for two of the
/// game's updates (its pad keeps 15 of them and where it is in them), whatever its rate, so one
/// whole update sees it; the game takes only the first of them.
class Request {
public:
    static constexpr uint32_t kLand = 1, kAir = 2; ///< Stubs::kDodgeLand, kDodgeAir
    static constexpr uint32_t kHistory = 15;
    static constexpr int kUpdates = 2, kMostVBlanks = 12;
    struct In {
        uint32_t presses = 0; ///< how many so far
        bool ok = false;      ///< a battle runs: the player is there, nothing paused
        bool land = false;
        bool fire = false; ///< fire is held: the game has no air dodge then
        uint32_t history = 0; ///< the pad's place in its 15 updates; kHistory or more: not known
    };
    uint32_t Update(const In& in) {
        const bool pressed = started_ && in.presses != seen_;
        seen_ = in.presses;
        started_ = true;
        const bool known = in.history < kHistory;
        if (flags_ != 0) {
            const int updates =
                known ? static_cast<int>((in.history + kHistory - from_) % kHistory) : 0;
            if (!in.ok || !known || updates >= kUpdates || ++vblanks_ >= kMostVBlanks) {
                flags_ = 0;
                resting_ = true;
                from_ = in.history;
            }
            return flags_;
        }
        // The game wants one update without it between two (it takes only a new press).
        if (resting_ && (!known || in.history != from_)) {
            resting_ = false;
        }
        if (pressed && !resting_ && in.ok && known && (in.land || !in.fire)) {
            flags_ = in.land ? kLand : kAir;
            from_ = in.history;
            vblanks_ = 0;
        }
        return flags_;
    }

private:
    uint32_t seen_ = 0, flags_ = 0, from_ = 0;
    int vblanks_ = 0;
    bool started_ = false, resting_ = false;
};

/// XR thread to emulation thread.
struct Shared {
    std::atomic<uint32_t> presses{0};
    std::atomic<float> way_x{-1.0f}, way_y{0.0f};
};
inline Shared g_shared;

} // namespace FrameXr::Input::KiuDodge
