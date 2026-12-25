// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR sidepanel: where the PokeDaisy Companion's Side Panel floats and how large it is, with
// no OpenXR calls (unit tested in src/tests/frame_xr/side_panel_place.cpp).
//
// By default it is beside the Primary Screen. A grip closed with its beam on the panel moves it
// about the eyes and that hand's stick sizes it (vis/panel_hold.h, the hold of Bottom Screen:
// Persistent: a grip that only closes moves nothing). The place is kept relative to the Primary
// Screen, not to the room: the room's origin changes with every session and recentre, and the
// Primary Screen is what a grip, a recentre or another Screen Layout moves, so the panel stays
// beside the picture it belongs to, as its default place does.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <sstream>
#include <string>

#include "frame_xr/input/geometry.h"
#include "frame_xr/vis/panel_hold.h"

namespace FrameXr::SidePanel {

/// A place of the player's own, relative to the Primary Screen.
struct Place {
    /// x right and y up in heights of the Primary Screen (a larger one keeps the panel clear of
    /// it), z toward you in metres (an immersive screen several metres tall must not put it behind
    /// you). The turn is relative to the screen's.
    Input::Posef offset;
    float percent = 100.0f; ///< of the default size
};

/// The default height for a Primary Screen this tall: legible beside it, whatever its size.
inline float DefaultHeight(float primary_height) {
    return std::clamp(primary_height * 0.65f, 0.28f, 1.10f);
}

/// Right of the Primary Screen, turned 15 degrees in toward you.
inline Input::Posef DefaultPose(const Input::Posef& primary, float primary_width, float width) {
    constexpr float kGapM = 0.05f;
    constexpr float kInwardRad = -15.0f * 0.01745329f;
    const Input::Quatf yaw{0.0f, std::sin(kInwardRad * 0.5f), 0.0f, std::cos(kInwardRad * 0.5f)};
    const float dx = 0.5f * primary_width + kGapM + 0.5f * width * std::cos(kInwardRad);
    const float dz = 0.5f * width * std::sin(-kInwardRad);
    return {Input::Multiply(primary.orientation, yaw), Input::Transform(primary, {dx, 0.0f, dz})};
}

/// The panel (4:3) for this Primary Screen, at `place` or beside it.
inline Input::PanelQuad QuadFor(const Input::Posef& primary, float primary_width,
                                float primary_height, const std::optional<Place>& place) {
    const float h = DefaultHeight(primary_height) * (place ? place->percent * 0.01f : 1.0f);
    const float w = h * (4.0f / 3.0f);
    if (!place) {
        return {DefaultPose(primary, primary_width, w), w, h, true, 0.0f};
    }
    const Input::Vec3f& o = place->offset.position;
    return {{Input::Normalized(
                 Input::Multiply(primary.orientation, place->offset.orientation)),
             Input::Transform(primary, {o.x * primary_height, o.y * primary_height, o.z})},
            w,
            h,
            true,
            0.0f};
}

/// The place of a panel at `pose` (as the Primary Screen's pose, in the same space).
inline Place PlaceOf(const Input::Posef& pose, const Input::Posef& primary, float primary_height,
                     float percent) {
    const Input::Posef inverse = Input::Inverse(primary);
    const float h = std::max(primary_height, 0.01f);
    Input::Vec3f p = Input::Transform(inverse, pose.position);
    p.x /= h;
    p.y /= h;
    return {{Input::Normalized(Input::Multiply(inverse.orientation, pose.orientation)), p}, percent};
}

/// A grip holding the panel. The eyes are where they were when the grip closed: looking round or
/// leaning while it is held moves nothing.
class Grab {
public:
    void Begin(const Input::Posef& panel, float percent, const Input::Vec3f& eye,
               const Input::Ray& ray) {
        eye_ = eye;
        start_ = panel;
        const Input::Vec3f to = panel.position - eye;
        distance_ = std::max(Input::Length(to), 0.05f);
        yaw_ = Vis::YawOf(to);
        pitch_ = Vis::PitchOf(Input::Normalized(to));
        hold_.Begin({panel.orientation, to}, FromEye(ray), distance_, percent);
    }

    /// Each frame held: the panel's pose. It turns with the way to it, so it is seen from the
    /// angle it was, with no turn as it starts to move, and never leans to a side.
    Input::Posef Update(const Input::Ray& ray, const Input::Vec2f& stick, float dt) {
        const Input::Vec3f dir = hold_.Update(FromEye(ray), stick.x, stick.y, dt);
        if (!hold_.moved()) {
            return start_;
        }
        const float yaw = (Vis::YawOf(dir) - yaw_) * 0.5f;
        const float pitch = (Vis::PitchOf(dir) - pitch_) * 0.5f;
        const Input::Quatf round{0.0f, std::sin(yaw), 0.0f, std::cos(yaw)};
        const Input::Quatf tip{std::sin(pitch), 0.0f, 0.0f, std::cos(pitch)};
        return {Input::Normalized(
                    Input::Multiply(Input::Multiply(round, start_.orientation), tip)),
                eye_ + dir * distance_};
    }

    bool Changed() const {
        return hold_.moved() || hold_.sized();
    }
    bool Moved() const {
        return hold_.moved();
    }
    float Percent() const {
        return static_cast<float>(hold_.SizePercent());
    }

private:
    Input::Ray FromEye(const Input::Ray& ray) const {
        return {ray.origin - eye_, ray.direction};
    }

    Vis::PanelHold hold_;
    Input::Posef start_{};
    Input::Vec3f eye_{};
    float yaw_ = 0.0f, pitch_ = 0.0f; ///< the way from the eyes to it at the start
    float distance_ = 1.0f;
};

/// side-panel.txt in the user directory, a line a game:
///   <title id, 16 hex digits> <x> <y> <z> <qx> <qy> <qz> <qw> <size, percent>
/// (Place); '#' starts a comment. A broken line is left out. 3DS and DS games alike.
class PlaceFile {
public:
    void Parse(const std::string& text) {
        places_.clear();
        std::istringstream lines(text);
        std::string line;
        while (std::getline(lines, line)) {
            if (const auto hash = line.find('#'); hash != std::string::npos) {
                line.resize(hash);
            }
            std::istringstream words(line);
            std::string id;
            Place p;
            Input::Vec3f& o = p.offset.position;
            Input::Quatf& q = p.offset.orientation;
            if (!(words >> id >> o.x >> o.y >> o.z >> q.x >> q.y >> q.z >> q.w >> p.percent) ||
                id.size() != 16 ||
                id.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
                continue;
            }
            const float turn = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
            const float far = std::abs(o.x) + std::abs(o.y) + std::abs(o.z);
            // (written so that a NaN fails)
            if (!(turn > 0.25f && turn < 4.0f) || !(far < 40.0f) || !(p.percent > 0.0f)) {
                continue;
            }
            q = Input::Normalized(q);
            p.percent = std::clamp(p.percent, Vis::PanelHold::kMinPercent,
                                   Vis::PanelHold::kMaxPercent);
            places_[std::strtoull(id.c_str(), nullptr, 16)] = p;
        }
    }

    std::string Format() const {
        std::string out = "# Azahar VR: the PokeDaisy Side Panel per game, from the Primary Screen\n"
                          "# title id, x and y in its heights, z in metres, turn x y z w, size %\n";
        for (const auto& [title, p] : places_) {
            char buf[200];
            const Input::Vec3f& o = p.offset.position;
            const Input::Quatf& q = p.offset.orientation;
            std::snprintf(buf, sizeof(buf), "%016llx %.4f %.4f %.4f %.5f %.5f %.5f %.5f %.0f\n",
                          static_cast<unsigned long long>(title), o.x, o.y, o.z, q.x, q.y, q.z, q.w,
                          p.percent);
            out += buf;
        }
        return out;
    }

    std::optional<Place> Get(uint64_t title) const {
        const auto it = places_.find(title);
        return it == places_.end() ? std::nullopt : std::optional<Place>{it->second};
    }
    void Set(uint64_t title, const Place& place) {
        places_[title] = place;
    }
    bool Erase(uint64_t title) {
        return places_.erase(title) != 0;
    }

private:
    std::map<uint64_t, Place> places_;
};

} // namespace FrameXr::SidePanel
