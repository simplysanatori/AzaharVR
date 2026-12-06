// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://github.com/lidor30/pokedaisy

#include "frame_xr/pokedaisy_layer.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "frame_xr/input/geometry.h"
#include "frame_xr/pokedaisy_3ds.h"
#include "frame_xr/session.h"

namespace FrameXr {

namespace {

Input::Posef ToInput(const XrPosef& p) {
    return {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
            {p.position.x, p.position.y, p.position.z}};
}

XrPosef ToXr(const Input::Posef& p) {
    return {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
            {p.position.x, p.position.y, p.position.z}};
}

/// Places the Side Panel to the right of the Primary Screen, angled 15 deg inward toward the user.
XrPosef SidePanelPose(const XrPosef& top_pose, const XrExtent2Df& top_size,
                      const XrExtent2Df& panel_size) {
    const Input::Posef top = ToInput(top_pose);
    constexpr float kGapM = 0.05f;
    constexpr float kInwardDeg = -15.0f;
    const float half_rad =
        static_cast<float>(kInwardDeg * (std::numbers::pi / 180.0)) * 0.5f;
    const Input::Quatf yaw{0.0f, std::sin(half_rad), 0.0f, std::cos(half_rad)};

    const float dx = 0.5f * top_size.width + kGapM + 0.5f * panel_size.width * std::cos(half_rad * 2.0f);
    const float dz = 0.5f * panel_size.width * std::sin(std::abs(half_rad * 2.0f));
    const Input::Vec3f pos = Input::Transform(top, {dx, 0.0f, dz});
    const Input::Quatf ori = Input::Multiply(top.orientation, yaw);
    return ToXr({ori, pos});
}

} // namespace

void PokeDaisyLayer::Destroy() {
    PokeDaisy3ds::ClearRenderer(&companion_);
    chain_.Destroy();
    create_failed_ = false;
    rendered_gen_ = UINT64_MAX;
    last_side_panel_ = {};
    side_trigger_down_ = {false, false};
}

void PokeDaisyLayer::HandleSidePanelInput(Input::InputFrame& in, bool have_input) {
    if (!have_input || !last_side_panel_.visible || !PokeDaisy3ds::ShouldShowSidePanel()) {
        side_trigger_down_ = {false, false};
        return;
    }
    for (std::size_t h = 0; h < side_trigger_down_.size(); ++h) {
        auto& hand = in.hand[h];
        const bool pressed = hand.active && hand.trigger >= 0.5f;
        const bool rising = pressed && !side_trigger_down_[h];
        side_trigger_down_[h] = pressed;
        if (!hand.active) {
            continue;
        }
        const Input::QuadHit hit = Input::IntersectQuad(Input::RayFromPose(hand.aim), last_side_panel_);
        if (!hit.in_bounds) {
            continue;
        }
        if (rising) {
            PokeDaisy3ds::OnCompanionTap(hit.u, hit.v);
        }
        if (pressed) {
            hand.trigger = 0.0f;
        }
    }
}

PokeDaisyLayer::Out PokeDaisyLayer::Update(Runtime& rt, const In& in) {
    Out out;
    last_side_panel_ = {};
    if (!in.playing || !PokeDaisy3ds::CompanionEnabled()) {
        if (chain_.Valid()) {
            Destroy();
        }
        return out;
    }

    if (!chain_.Valid() && !create_failed_) {
        create_failed_ = !chain_.Create(rt.session, rt.vulkan->Device(),
                                        rt.vulkan->PhysicalDevice(), rt.vulkan->QueueFamily(),
                                        rt.queue_lock, rt.swapchain_format,
                                        Menu::PokeDaisyCompanion::kWidth,
                                        Menu::PokeDaisyCompanion::kHeight);
    }
    if (!chain_.Valid()) {
        return out;
    }

    chain_.Poll();

    const uint64_t gen = PokeDaisy3ds::CompanionGeneration();
    const bool sec_mode = PokeDaisy3ds::CompanionOnSecondaryScreen();
    if ((gen != rendered_gen_ || sec_mode != last_secondary_mode_) && !chain_.Busy()) {
        if (PokeDaisy3ds::RenderCompanion(companion_)) {
            chain_.Upload(companion_.Pixels());
            rendered_gen_ = gen;
            last_secondary_mode_ = sec_mode;
        }
    }

    if (!chain_.HasImage()) {
        return out;
    }

    const bool replace_sec = PokeDaisy3ds::ShouldReplaceSecondary() && in.bottom_shown &&
                             in.bottom_size.width > 0.0f && in.bottom_size.height > 0.0f;
    const bool side_panel =
        PokeDaisy3ds::ShouldShowSidePanel() && in.top_valid && in.top_size.width > 0.0f;

    if (!replace_sec && !side_panel) {
        return out;
    }

    Quad q{};
    q.swapchain = chain_.Handle();
    q.image_rect = {{0, 0}, {static_cast<int32_t>(chain_.Width()), static_cast<int32_t>(chain_.Height())}};
    q.eye = XR_EYE_VISIBILITY_BOTH;
    q.visible = true;
    q.with_game = true;
    q.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;

    if (replace_sec) {
        q.pose = in.bottom_pose;
        q.size = in.bottom_size;
        out.replace_secondary = true;
        out.quad = q;
    } else if (side_panel) {
        // Always size relative to the Primary Screen (never in.bottom_size, which can be a tiny
        // wrist screen) so the Side Panel stays legible next to the main screen.
        const float h = std::clamp(in.top_size.height * 0.65f, 0.28f, 1.10f);
        q.size = {h * (4.0f / 3.0f), h};
        q.pose = SidePanelPose(in.top_pose, in.top_size, q.size);
        last_side_panel_ = {ToInput(q.pose), q.size.width, q.size.height, true, 0.0f};
        out.show_side_panel = true;
        out.quad = q;
    }
    return out;
}

} // namespace FrameXr
