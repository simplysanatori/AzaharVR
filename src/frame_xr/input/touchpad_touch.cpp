// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <algorithm>
#include <cmath>
#include "frame_xr/input/touchpad_touch.h"

// AzaharFrame touchpad
namespace FrameXr::Input {

namespace {

float Clamp01(float v) {
    return std::clamp(v, 0.0f, 1.0f);
}

// Stay inside the last pixel: 320.0 itself is off the screen.
float ToPx(float unit, float size) {
    return std::clamp(unit * size, 0.0f, std::nextafter(size, 0.0f));
}

} // namespace

void TouchpadTouch::Emit(TouchpadResult& out, TouchEventType type, float px, float py) {
    if (out.event_count < static_cast<int>(out.events.size())) {
        out.events[static_cast<std::size_t>(out.event_count++)] = {type, px, py};
    }
}

void TouchpadTouch::Take(TouchpadResult& out, TouchSource who, float px, float py) {
    // The last source to become active wins; a touch in progress just moves to its point.
    Emit(out, touching_ ? TouchEventType::Moved : TouchEventType::Pressed, px, py);
    touching_ = true;
    owner_ = who;
    sent_px_ = px;
    sent_py_ = py;
}

void TouchpadTouch::Drop(TouchpadResult& out, TouchSource who) {
    if (owner_ == who && touching_) {
        Emit(out, TouchEventType::Released, 0.0f, 0.0f);
        touching_ = false;
    }
    if (owner_ == who) {
        owner_ = TouchSource::None;
    }
}

void TouchpadTouch::Follow(TouchpadResult& out, TouchSource who, float px, float py) {
    if (owner_ != who) {
        return;
    }
    if (std::abs(px - sent_px_) >= kMoveEpsilonPx || std::abs(py - sent_py_) >= kMoveEpsilonPx) {
        Emit(out, TouchEventType::Moved, px, py);
        sent_px_ = px;
        sent_py_ = py;
    }
}

// True when the source engages with an edge it may use: a source that was down at the start
// waits for a release first.
bool TouchpadTouch::Engage(Source& s, bool engaged) {
    if (!engaged) {
        s.stale = false;
    }
    const bool edge = engaged && !s.engaged_prev && !s.stale;
    s.engaged_prev = engaged;
    return edge;
}

TrackballStroke::Out TrackballStroke::Update(const Vec2f& motion, float gain, bool click,
                                             int64_t now) {
    Out out;
    const bool moved = motion.x != 0.0f || motion.y != 0.0f;
    const float dt = std::clamp(static_cast<float>(now - last_ns_) * 1e-9f, 0.0f, 0.05f);
    last_ns_ = now;
    if (!click) {
        if (click_ && !stale_) {
            tap_until_ = now + kTapNs;
        }
        stale_ = false;
    }
    click_ = click;
    if (click && !stale_) {
        // Aiming: a stroke or a tap in progress ends.
        rolling_ = false;
        tap_until_ = 0;
        aim_.x = std::clamp(aim_.x + motion.x * gain, 0.0f, kBottomScreenWidthPx - 1.0f);
        aim_.y = std::clamp(aim_.y + motion.y * gain, 0.0f, kBottomScreenHeightPx - 1.0f);
        out.aiming = true;
        out.aim = aim_;
        return out;
    }
    if (now < tap_until_) {
        out.down = true;
        out.aim = aim_;
        return out;
    }
    if (tap_until_ != 0 && now < tap_until_ + kTapGapNs) {
        out.aim = aim_;
        return out;
    }
    if (moved) {
        moved_ns_ = now;
        rolling_ = true;
    } else if (rolling_ && now - moved_ns_ >= kStillNs) {
        rolling_ = false;
    }
    out.center = true;
    out.down = rolling_;
    out.motion = {motion.x * gain, motion.y * gain};
    const float len = std::hypot(out.motion.x, out.motion.y);
    if (const float most = kMaxSpeed * dt; len > most) {
        out.motion.x *= most / len;
        out.motion.y *= most / len;
    }
    return out;
}

void TrackballStroke::Reset() {
    *this = TrackballStroke{};
}

// AzaharFrame padsui: the shared cursor pipeline.
void TouchpadTouch::CursorStep(TouchpadResult& out, CursorTrack& t, const CursorInput& in,
                               TouchSource who, int64_t now) {
    const float max_x = std::nextafter(kBottomScreenWidthPx, 0.0f);
    const float max_y = std::nextafter(kBottomScreenHeightPx, 0.0f);
    if (!t.started) {
        t.src.px = kBottomScreenWidthPx * 0.5f;
        t.src.py = kBottomScreenHeightPx * 0.5f;
        t.started = true;
    }
    const bool engaged = in.live && in.down;
    if (!engaged) {
        t.offset = {};
        t.gap = false;
    }
    // AzaharFrame fixes7: Aim Only While Pressed: still at the middle until it touches.
    const bool hold_centre = in.center_idle && (!engaged || !t.src.engaged_prev);
    if (hold_centre) {
        t.src.px = kBottomScreenWidthPx * 0.5f;
        t.src.py = kBottomScreenHeightPx * 0.5f;
    }
    // Where it is, and whether it ran into an edge this frame.
    bool hit_edge = false;
    bool at_edge = false;
    if (in.absolute) {
        if (in.has_point) {
            const float ux = in.point.x + t.offset.x, uy = in.point.y + t.offset.y;
            const float nx = ToPx(Clamp01(ux), kBottomScreenWidthPx);
            const float ny = ToPx(Clamp01(uy), kBottomScreenHeightPx);
            if (nx != t.src.px || ny != t.src.py) {
                t.move_ns = now;
            }
            t.src.px = nx;
            t.src.py = ny;
            at_edge = ux <= kPadEdge || ux >= 1.0f - kPadEdge || uy <= kPadEdge ||
                      uy >= 1.0f - kPadEdge;
            hit_edge = at_edge && !t.at_edge;
        }
    } else if (in.live && in.at_point) {
        t.src.px = in.point_px.x;
        t.src.py = in.point_px.y;
        t.move_ns = now;
    } else if (in.live && in.reach > 0.0f && t.gap) {
        // Lifted between two strokes: the next one begins at the middle.
        t.move_ns = now;
    } else if (in.live && !hold_centre && (in.delta.x != 0.0f || in.delta.y != 0.0f)) {
        float nx = t.src.px + in.delta.x;
        float ny = t.src.py + in.delta.y;
        hit_edge = nx < 0.0f || nx > max_x || ny < 0.0f || ny > max_y;
        if (in.reach > 0.0f) {
            // Goes up to the limit first, so that a fast roll of one frame is a stroke as well.
            const Vec2f mid{kBottomScreenWidthPx * 0.5f, kBottomScreenHeightPx * 0.5f};
            const float far = std::hypot(nx - mid.x, ny - mid.y);
            hit_edge = false;
            if (far > in.reach) {
                hit_edge = std::hypot(t.src.px - mid.x, t.src.py - mid.y) > in.reach - 1.0f;
                nx = mid.x + (nx - mid.x) * in.reach / far;
                ny = mid.y + (ny - mid.y) * in.reach / far;
            }
        }
        t.src.px = std::clamp(nx, 0.0f, max_x);
        t.src.py = std::clamp(ny, 0.0f, max_y);
        t.move_ns = now;
    }
    const bool edge = Engage(t.src, engaged);
    if (!engaged) {
        Drop(out, who);
    } else if (t.gap) {
        if (now >= t.gap_until) {
            t.gap = false;
            Take(out, who, t.src.px, t.src.py);
        }
    } else if (edge) {
        Take(out, who, t.src.px, t.src.py);
    } else if (in.recentre && hit_edge && owner_ == who && touching_) {
        // Recentre at Edge: lift, and touch again at the middle; an absolute source goes on
        // from there by its motion (an offset) until it lets go.
        Drop(out, who);
        if (in.absolute) {
            t.offset = {0.5f - in.point.x, 0.5f - in.point.y};
        }
        t.src.px = kBottomScreenWidthPx * 0.5f;
        t.src.py = kBottomScreenHeightPx * 0.5f;
        t.gap = true;
        t.gap_until = now + kRecentreGapNs;
    } else {
        Follow(out, who, t.src.px, t.src.py);
    }
    t.at_edge = engaged && at_edge && !t.gap;
}

void TouchpadTouch::PadStep(TouchpadResult& out, CursorTrack& t, const PadSample& pad,
                            TouchpadMode mode, bool on, bool recentre, TouchSource who,
                            int64_t now) {
    CursorInput in;
    in.live = on && pad.present && mode != TouchpadMode::Off;
    in.absolute = true;
    // AzaharFrame menuux: Click for Input: a click held keeps its touch and drags with the
    // finger; should the pad stop reporting the finger while the click is still down, the
    // touch stays where it was (a pad may report the lifted finger at 0, 0).
    const bool click_mode = mode == TouchpadMode::Click;
    const bool held = click_mode && pad.click && owner_ == who && touching_;
    in.has_point = pad.present && (pad.contact || (pad.click && !held));
    in.point = {pad.x, pad.y};
    in.down = click_mode ? pad.click && (in.has_point || held) : pad.contact;
    in.recentre = recentre;
    CursorStep(out, t, in, who, now);
}

TouchpadResult TouchpadTouch::Update(const TouchpadFrame& frame) {
    TouchpadResult out;

    // The beam, in order, as the mapper made them.
    for (int i = 0; i < frame.beam_count; ++i) {
        const TouchEvent& e = frame.beam[i];
        switch (e.type) {
        case TouchEventType::Pressed:
            Take(out, TouchSource::Beam, e.x, e.y);
            break;
        case TouchEventType::Moved:
            if (owner_ == TouchSource::Beam) {
                Emit(out, TouchEventType::Moved, e.x, e.y);
                sent_px_ = e.x;
                sent_py_ = e.y;
            }
            break;
        case TouchEventType::Released:
            Drop(out, TouchSource::Beam);
            break;
        }
    }

    const bool on = frame.mode != TouchpadMode::Off && frame.bottom_visible;
    // AzaharFrame padsui. A ball is rolled, not pointed: a hidden screen has it too.
    const bool cursor_on = frame.cursor.on && (frame.bottom_visible || frame.cursor.trackball);

    // The pads. Touch: finger contact is the touch. Click: the click is, contact only aims.
    // AzaharFrame padsui: a pad and the mouse's cursor share one pipeline (CursorStep): the pad
    // gives its point, the mouse its counts.
    PadStep(out, pad_, frame.pad, frame.mode, on, frame.pad_recentre, TouchSource::Pad,
            frame.time_ns);
    PadStep(out, pad_left_, frame.left_pad, frame.left_mode, on, frame.pad_recentre,
            TouchSource::PadLeft, frame.time_ns);

    // AzaharFrame padsui: the mouse in Bottom Screen mode: its counts, scaled by Cursor Speed.
    bool cursor_hover = false;
    {
        const CursorSample& c = frame.cursor;
        CursorInput in;
        in.live = cursor_on;
        in.delta = {c.motion.x * c.gain, c.motion.y * c.gain};
        in.down = c.down;
        in.recentre = c.recentre;
        in.center_idle = c.center_until_pressed; // AzaharFrame fixes7
        if (cursor_on && c.trackball) {
            const TrackballStroke::Out ball =
                trackball_.Update(c.motion, c.gain, c.down, frame.time_ns);
            in.delta = ball.motion;
            in.down = ball.down;
            in.recentre = ball.center;
            in.center_idle = ball.center;
            in.at_point = !ball.center;
            in.point_px = ball.aim;
            in.reach = ball.center ? TrackballStroke::kReachPx : 0.0f;
        } else {
            trackball_.Reset();
        }
        CursorStep(out, cursor_, in, TouchSource::Cursor, frame.time_ns);
        cursor_hover =
            cursor_on && (frame.time_ns - cursor_.move_ns < kMouseIdleNs || (in.live && in.down));
    }

    // AzaharFrame mouse: Bottom Screen Reticle: an absolute point, the same pipeline; no Recentre
    // at Edge (its edges drift instead, reticle.h).
    bool reticle_hover = false;
    {
        const ReticleSample& rs = frame.reticle;
        // AzaharFrame kiu2: C-Stick at Edge: in the edge band the held touch is handed to the
        // C-Stick (ReticleEdgeHandoff); not while another source holds the touch.
        bool reticle_touch = true;
        const bool other = touching_ && owner_ != TouchSource::Reticle;
        if (rs.on && !other) {
            const ReticleEdgeHandoff::Out h =
                edge_.Update(rs.point, rs.down, rs.edge_band, frame.time_ns);
            reticle_touch = h.touch;
            out.edge_stick = h.stick;
            out.edge_changed = h.changed;
        } else if (edge_.state() != ReticleEdgeHandoff::State::Touch) {
            edge_.Reset();
            out.edge_changed = true;
        }
        CursorInput in;
        in.live = rs.on;
        in.absolute = true;
        in.has_point = rs.on;
        in.point = rs.point;
        in.down = rs.down && reticle_touch;
        CursorStep(out, reticle_, in, TouchSource::Reticle, frame.time_ns);
        reticle_hover = rs.on && (frame.time_ns - reticle_.move_ns < kMouseIdleNs || rs.down);
    }

    // The mouse: the left button touches in both modes (a hover is not a contact).
    bool mouse_hover = false;
    {
        const MouseSample& m = frame.mouse;
        const bool inside = on && m.inside;
        const bool engaged = inside && m.down;
        if (m.inside) {
            mouse_.px = ToPx(Clamp01(m.x), kBottomScreenWidthPx);
            mouse_.py = ToPx(Clamp01(m.y), kBottomScreenHeightPx);
            if (!mouse_seen_) {
                // First seen (the game just started, or the menu closed): not a move.
                mouse_move_ns_ = frame.time_ns - kMouseIdleNs;
            } else if (m.x != mouse_last_x_ || m.y != mouse_last_y_) {
                mouse_move_ns_ = frame.time_ns;
            }
            mouse_last_x_ = m.x;
            mouse_last_y_ = m.y;
            mouse_seen_ = true;
        }
        mouse_hover = inside && frame.time_ns - mouse_move_ns_ < kMouseIdleNs;
        if (Engage(mouse_, engaged)) {
            Take(out, TouchSource::Mouse, mouse_.px, mouse_.py);
        } else if (engaged) {
            Follow(out, TouchSource::Mouse, mouse_.px, mouse_.py);
        }
        if (!engaged) {
            Drop(out, TouchSource::Mouse);
        }
    }

    // The dot: where the touch is, or where it would be (pad contact in Click mode, the pointer).
    TouchpadCursor& c = out.cursor;
    const bool reticle_shown = frame.bottom_visible && frame.reticle.on; // AzaharFrame mouse
    // Not on a hidden screen (the trackball still touches there)
    if (frame.bottom_visible && (on || cursor_on || reticle_shown) &&
        owner_ != TouchSource::Beam) {
        const bool pad_hover = frame.pad.present && (frame.pad.contact || frame.pad.click);
        // AzaharVR input: two pads: the one touched last.
        const bool left_hover =
            frame.left_pad.present && (frame.left_pad.contact || frame.left_pad.click);
        if (pad_hover && !pad_contact_) {
            recent_pad_ = TouchSource::Pad;
        }
        if (left_hover && !left_contact_) {
            recent_pad_ = TouchSource::PadLeft;
        }
        pad_contact_ = pad_hover;
        left_contact_ = left_hover;
        TouchSource src = TouchSource::None;
        if (owner_ != TouchSource::None) {
            src = owner_;
        } else if (reticle_shown && reticle_hover) {
            src = TouchSource::Reticle; // AzaharFrame mouse
        } else if (pad_hover && left_hover) {
            src = recent_pad_;
        } else if (pad_hover) {
            src = TouchSource::Pad;
        } else if (left_hover) {
            src = TouchSource::PadLeft;
        } else if (cursor_hover) {
            src = TouchSource::Cursor;
        } else if (mouse_hover) {
            src = TouchSource::Mouse;
        }
        // AzaharVR input: Pointer Dot. Always: with nothing moving or touching, where it last was,
        // while that source is still there; a mouse that has not moved yet, where it is. A pad has
        // no point before its first touch. The reticle keeps its own rule.
        if (src == TouchSource::None && frame.dot == PointerDot::Always) {
            const bool mouse_here = on && frame.mouse.inside;
            const bool last_here =
                (last_dot_ == TouchSource::Pad && on && frame.pad.present) ||
                (last_dot_ == TouchSource::PadLeft && on && frame.left_pad.present) ||
                (last_dot_ == TouchSource::Cursor && cursor_on) ||
                (last_dot_ == TouchSource::Mouse && mouse_here);
            src = last_here      ? last_dot_
                  : cursor_on    ? TouchSource::Cursor
                  : mouse_here   ? TouchSource::Mouse
                                 : TouchSource::None;
        }
        if (src != TouchSource::None && src != TouchSource::Reticle) {
            last_dot_ = src;
            if (frame.dot == PointerDot::Off) {
                src = TouchSource::None;
            }
        }
        if (src != TouchSource::None) {
            const Source& s = src == TouchSource::Pad       ? pad_.src
                              : src == TouchSource::PadLeft ? pad_left_.src
                              : src == TouchSource::Mouse   ? mouse_
                              : src == TouchSource::Reticle ? reticle_.src
                                                            : cursor_.src;
            c.visible = true;
            c.source = src;
            c.px = s.px;
            c.py = s.py;
            c.u = s.px / kBottomScreenWidthPx;
            c.v = s.py / kBottomScreenHeightPx;
            c.pressed = owner_ == src;
        }
    }
    return out;
}

bool TouchpadTouch::Reset() {
    const bool was = touching_;
    owner_ = TouchSource::None;
    touching_ = false;
    pad_ = CursorTrack{};
    pad_left_ = CursorTrack{};
    recent_pad_ = TouchSource::Pad;
    pad_contact_ = left_contact_ = false;
    last_dot_ = TouchSource::None;
    mouse_ = Source{};
    mouse_seen_ = false;
    cursor_ = CursorTrack{};
    trackball_.Reset();
    reticle_ = CursorTrack{};
    edge_.Reset(); // AzaharFrame kiu2
    return was;
}

DotPose DotOnQuad(const PanelQuad& quad, float u, float v, const Vec3f& eye) {
    DotPose dot;
    float lx = (u - 0.5f) * quad.width_m;
    float lz = 0.0f;
    Quatf turn;
    if (quad.curve_radius > 0.0f) {
        // The quad bent about the line x = 0, z = R (geometry.cpp, IntersectQuad).
        const float r = quad.curve_radius;
        const float angle = lx / r;
        lx = r * std::sin(angle);
        lz = r * (1.0f - std::cos(angle));
        turn = {0.0f, std::sin(-angle * 0.5f), 0.0f, std::cos(-angle * 0.5f)};
    }
    const Vec3f local{lx, (0.5f - v) * quad.height_m, lz};
    dot.position = Transform(quad.pose, local);
    dot.orientation = Normalized(Multiply(quad.pose.orientation, turn));
    dot.size_m = 0.01f + 0.003f * Length(dot.position - eye);
    return dot;
}

} // namespace FrameXr::Input
