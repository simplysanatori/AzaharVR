// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <array>
#include <cstdint>
#include "frame_xr/input/geometry.h"
#include "frame_xr/input/mapper.h"
#include "frame_xr/input/reticle.h" // AzaharFrame kiu: ReticleEdgeBand
#include "frame_xr/input/types.h"

// AzaharFrame touchpad
// Touchpad Touch: a gamepad touchpad (or the mouse a touchpad is mapped to) touches the 3DS
// bottom screen, with the pad mapped absolutely onto it, and a dot on the screen where the touch
// is. Pure logic, no OpenXR, Qt or SDL: the bridge feeds it the samples and the touch events the
// controller beam made, and sends what it returns to the touch sink.
//
// Sources: the beam (the mapper's events), the pad and the mouse. The last source to become
// active owns the touch; a release by the owner ends the touch, and nothing takes over from a
// source that stayed down (it must let go and engage again). A hidden bottom screen has no pad
// or mouse touch.
namespace FrameXr::Input {

/// Settings::values.vr_touchpad_touch.
enum class TouchpadMode : int { Off = 0, Touch = 1, Click = 2 };

constexpr TouchpadMode TouchpadModeFrom(uint32_t value) {
    return value == 1 ? TouchpadMode::Touch : value == 2 ? TouchpadMode::Click : TouchpadMode::Off;
}

/// AzaharVR input: Settings::values.vr_pointer_dot, when a touchpad's and the mouse's dot shows.
/// While Touching: a finger on the pad (in Click mode it only aims), the mouse for kMouseIdleNs
/// after it moved (it has no touch to go by). Always: it stays where it last was.
enum class PointerDot : int { Off = 0, WhileTouching = 1, Always = 2 };

constexpr PointerDot PointerDotFrom(uint32_t value) {
    return value == 0 ? PointerDot::Off : value == 2 ? PointerDot::Always : PointerDot::WhileTouching;
}

/// A gamepad touchpad. x and y are 0..1 from the top left (SDL's).
struct PadSample {
    bool present = false; ///< a controller with a touchpad is connected
    bool contact = false; ///< a finger is on the pad
    bool click = false;   ///< the pad is pressed
    float x = 0.0f;
    float y = 0.0f;
};

/// The pointer over the (invisible) render window. x and y are 0..1 over the window.
struct MouseSample {
    bool inside = false;
    bool down = false; ///< left button
    float x = 0.0f;
    float y = 0.0f;
};

/// AzaharFrame padsui: the mouse in Mouse Mode: Bottom Screen: relative, a cursor of its own.
struct CursorSample {
    bool on = false;   ///< a mouse in Bottom Screen mode, a game running, the menu closed
    Vec2f motion;      ///< counts this frame, right and down
    float gain = 0.3f; ///< 3DS pixels per count
    bool down = false; ///< the touch input held
    bool recentre = true;
    /// AzaharFrame fixes7: Aim Only While Pressed (reticle.h ReticleModes): the cursor waits at
    /// the middle, its motion ignored, until the touch input is held; it touches there, drags
    /// from there, and goes back to the middle when let go.
    bool center_until_pressed = false;
    bool trackball = false; ///< Mouse Mode: Trackball: `down` is the click (TrackballStroke)
};

/// Mouse Mode: Trackball: what the ball and its click are to the touch screen. Rolling touches at
/// the middle and drags; it lets go once the ball has been still for kStillNs. While the click is
/// held the ball moves a cursor that doesn't touch, and letting go taps where it is.
class TrackballStroke {
public:
    /// The ball reports nothing between two counts of a slow roll: that is not a stop.
    static constexpr int64_t kStillNs = 120'000'000;
    /// As long as a game needs to see a tap.
    static constexpr int64_t kTapNs = 80'000'000;
    /// Lifted after a tap before the ball may stroke again, else one touch slides off what it hit.
    static constexpr int64_t kTapGapNs = 50'000'000;
    /// 3DS pixels from the middle: a stroke stays on a ball drawn there (The Wizard of Oz: 70 below
    /// the middle) and off the buttons around it.
    static constexpr float kReachPx = 64.0f;
    /// 3DS pixels a second: a hard spin still makes strokes of several game frames; faster ones
    /// look like taps to a game.
    static constexpr float kMaxSpeed = 600.0f;

    struct Out {
        bool down = false;   ///< touching
        bool center = false; ///< waits at the middle and starts there; else at `aim`
        bool aiming = false; ///< the cursor is shown, nothing touches
        Vec2f motion;        ///< 3DS pixels for the stroke
        Vec2f aim;           ///< 3DS pixels
    };
    Out Update(const Vec2f& motion, float gain, bool click, int64_t now);
    void Reset();

private:
    Vec2f aim_{kBottomScreenWidthPx * 0.5f, kBottomScreenHeightPx * 0.5f};
    int64_t last_ns_ = 0;
    int64_t moved_ns_ = 0;
    int64_t tap_until_ = 0;
    bool rolling_ = false;
    bool click_ = false;
    bool stale_ = true; ///< the click was held when it began: no tap
};

/// AzaharFrame mouse: Bottom Screen Reticle (reticle.h): a controller's absolute point.
struct ReticleSample {
    bool on = false;   ///< live: a game running, the menu closed, the controller tracked
    Vec2f point;       ///< 0..1 from the top left
    bool down = false; ///< its trigger
    /// AzaharFrame kiu: C-Stick at Edge's band (off: zero). AzaharFrame kiu2: while the held
    /// point is in it, TouchpadTouch hands the touch to the C-Stick (ReticleEdgeHandoff): the
    /// touch lifts and TouchpadResult::edge_stick pushes.
    ReticleEdgeBand edge_band;
};

/// Pad: the only touchpad or the right one of two. PadLeft (AzaharVR input): the left one of two.
enum class TouchSource : int { None = 0, Beam, Pad, Mouse, Cursor, Reticle, PadLeft };

struct TouchpadFrame {
    TouchpadMode mode = TouchpadMode::Off;
    PadSample pad;
    /// AzaharVR input: the left one of two pads, with its own mode. The last pad touched owns the
    /// touch until it lets go, as between any two sources.
    TouchpadMode left_mode = TouchpadMode::Off;
    PadSample left_pad;
    PointerDot dot = PointerDot::WhileTouching; ///< not the reticle's
    MouseSample mouse;
    CursorSample cursor; ///< AzaharFrame padsui
    /// AzaharFrame mouse: touches whether the bottom screen is shown or not (the game is aimed,
    /// not the panel); its dot shows only on a shown one.
    ReticleSample reticle;
    bool pad_recentre = false; ///< AzaharFrame padsui: the pad's Recentre at Edge
    bool bottom_visible = false;
    int64_t time_ns = 0;
    /// The mapper's touch events of this frame (the controller beam).
    const TouchEvent* beam = nullptr;
    int beam_count = 0;
};

struct TouchpadCursor {
    bool visible = false;
    TouchSource source = TouchSource::None;
    float px = 0.0f; ///< 3DS pixels
    float py = 0.0f;
    float u = 0.0f; ///< 0..1 from the left / top edge of the screen
    float v = 0.0f;
    bool pressed = false;
};

struct TouchpadResult {
    std::array<TouchEvent, 8> events{};
    int event_count = 0;
    /// The dot of the pad or the mouse; never shown while the beam owns the touch (the beam has
    /// its own dot).
    TouchpadCursor cursor;
    /// AzaharFrame kiu2: C-Stick at Edge's push for the C-Stick this frame (zero when none) and
    /// whether its hand-over changed state (ReticleEdgeHandoff).
    Vec2f edge_stick;
    bool edge_changed = false;
};

class TouchpadTouch {
public:
    /// The mouse dot hovers this long after the pointer last moved.
    static constexpr int64_t kMouseIdleNs = 2'000'000'000;
    /// A touch only moves when it changed by at least this many 3DS pixels (as the mapper's).
    static constexpr float kMoveEpsilonPx = 0.25f;
    /// AzaharFrame padsui: Recentre at Edge: a drag that runs into an edge lifts for this long
    /// (so the game sees the lift) and touches again at the middle.
    static constexpr int64_t kRecentreGapNs = 50'000'000;
    /// A touchpad's point this near an edge (a fraction of the screen) is at it.
    static constexpr float kPadEdge = 0.02f;

    TouchpadResult Update(const TouchpadFrame& frame);

    /// Forgets everything. Returns true when a touch was in progress: the caller sends the
    /// release. A source already down afterwards must let go before it can touch.
    bool Reset();

    TouchSource owner() const {
        return owner_;
    }
    bool touching() const {
        return touching_;
    }
    /// AzaharFrame kiu2: C-Stick at Edge's hand-over (reticle.h ReticleEdgeHandoff).
    ReticleEdgeHandoff::State edge_state() const {
        return edge_.state();
    }

    /// AzaharFrame padsui: what a cursor source gives the shared cursor pipeline (CursorStep): a
    /// touchpad its finger's point (absolute), the mouse its counts (relative).
    struct CursorInput {
        bool live = false;     ///< the source counts at all now
        bool absolute = false; ///< `point` (0..1) is where it is; else `delta` moves it
        bool has_point = false;
        Vec2f point;
        Vec2f delta;           ///< 3DS pixels this frame (counts times the speed's gain)
        bool down = false;     ///< touching (click = touch, held = drag)
        bool recentre = false; ///< Recentre at Edge
        /// AzaharFrame fixes7: relative only: not touching, at the middle and still; the frame
        /// it touches, at the middle (that frame's motion is not taken).
        bool center_idle = false;
        /// Relative only: the cursor is put here (3DS pixels), `delta` not taken.
        bool at_point = false;
        Vec2f point_px;
        /// Relative only: this far from the middle (3DS pixels) is an edge too (0: the screen's).
        float reach = 0.0f;
    };

private:
    ReticleEdgeHandoff edge_; ///< AzaharFrame kiu2
    struct Source {
        bool engaged_prev = false;
        bool stale = true; ///< down when the arbiter (re)started: needs a release first
        float px = 0.0f;
        float py = 0.0f;
    };
    /// AzaharFrame padsui: one cursor of the shared pipeline: its point, clamped to the screen,
    /// and Recentre at Edge's state.
    struct CursorTrack {
        Source src;
        bool started = false;
        Vec2f offset;          ///< absolute: added to the point after a recentre
        bool gap = false;      ///< lifted by Recentre at Edge, touching again at gap_until
        int64_t gap_until = 0;
        bool at_edge = false;  ///< absolute: was at an edge last frame
        int64_t move_ns = 0;   ///< last moved
    };
    /// The pipeline: moves the cursor, clamps it, touches with `down` (and drags while held),
    /// and with Recentre at Edge lifts a drag that runs into an edge and touches again at the
    /// middle after kRecentreGapNs.
    void CursorStep(TouchpadResult& out, CursorTrack& t, const CursorInput& in, TouchSource who,
                    int64_t now);
    void Emit(TouchpadResult& out, TouchEventType type, float px, float py);
    void Take(TouchpadResult& out, TouchSource who, float px, float py);
    void Drop(TouchpadResult& out, TouchSource who);
    void Follow(TouchpadResult& out, TouchSource who, float px, float py);
    bool Engage(Source& s, bool engaged);
    /// AzaharVR input: one touchpad through the pipeline.
    void PadStep(TouchpadResult& out, CursorTrack& t, const PadSample& pad, TouchpadMode mode,
                 bool on, bool recentre, TouchSource who, int64_t now);

    TouchSource owner_ = TouchSource::None;
    bool touching_ = false; ///< the sink has been told of a touch
    float sent_px_ = 0.0f;
    float sent_py_ = 0.0f;
    // AzaharFrame padsui: the touchpad's and the mouse's cursors, one pipeline.
    CursorTrack pad_;
    CursorTrack pad_left_; ///< AzaharVR input
    /// AzaharVR input: the pad a finger came to last, whether each has one, and the source the dot
    /// was at last (Pointer Dot: Always).
    TouchSource recent_pad_ = TouchSource::Pad;
    bool pad_contact_ = false;
    bool left_contact_ = false;
    TouchSource last_dot_ = TouchSource::None;
    CursorTrack cursor_;
    TrackballStroke trackball_;
    CursorTrack reticle_; ///< AzaharFrame mouse
    Source mouse_;
    bool mouse_seen_ = false;
    float mouse_last_x_ = 0.0f;
    float mouse_last_y_ = 0.0f;
    int64_t mouse_move_ns_ = 0;
};

/// Where the dot goes for a point (u, v) on the screen: on the quad, bent as the quad is, a hair
/// out of it; `eye` sets its size as the beam's dot grows with distance.
struct DotPose {
    Vec3f position;
    Quatf orientation;
    float size_m = 0.01f;
};
DotPose DotOnQuad(const PanelQuad& quad, float u, float v, const Vec3f& eye);

} // namespace FrameXr::Input
