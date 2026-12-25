// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://pokedaisy.com

#include "frame_xr/pokedaisy_layer.h"

#include <algorithm>

#include "frame_xr/input/geometry.h"
#include "common/pokedaisy_companion.h"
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

} // namespace

namespace PD = Common::PokeDaisyCompanion;

void PokeDaisyLayer::Destroy() {
    chain_.Destroy();
    pixels_ = {};
    create_failed_ = false;
    rendered_gen_ = UINT64_MAX;
    last_side_panel_ = {};
    side_trigger_down_ = {false, false};
}

void PokeDaisyLayer::HandleSidePanelInput(Input::InputFrame& in, bool have_input) {
    if (!have_input || !last_side_panel_.visible || !PD::ShouldShowSidePanel()) {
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
            PD::Tap(hit.u, hit.v);
        }
        if (pressed) {
            hand.trigger = 0.0f;
        }
    }
}

PokeDaisyLayer::Out PokeDaisyLayer::Update(Runtime& rt, const In& in) {
    Out out;
    last_side_panel_ = {};
    PD::NoteXrFrame(); // the game is in VR: no companion over the window's Secondary Screen
    if (!in.playing || !PD::CompanionEnabled()) {
        if (chain_.Valid()) {
            Destroy();
        }
        return out;
    }

    if (!chain_.Valid() && !create_failed_) {
        create_failed_ = !chain_.Create(rt.session, rt.vulkan->Device(),
                                        rt.vulkan->PhysicalDevice(), rt.vulkan->QueueFamily(),
                                        rt.queue_lock, rt.swapchain_format,
                                        PD::kWidth, PD::kHeight);
    }
    if (!chain_.Valid()) {
        return out;
    }

    chain_.Poll();

    const uint64_t gen = PD::Generation();
    const bool sec_mode = PD::OnSecondaryScreen();
    if ((gen != rendered_gen_ || sec_mode != last_secondary_mode_) && !chain_.Busy()) {
        pixels_.resize(std::size_t{PD::kWidth} * PD::kHeight);
        if (PD::Render(pixels_.data())) {
            chain_.Upload(reinterpret_cast<const uint8_t*>(pixels_.data()));
            rendered_gen_ = gen;
            last_secondary_mode_ = sec_mode;
        }
    }

    if (!chain_.HasImage()) {
        return out;
    }

    const bool replace_sec = PD::ShouldReplaceSecondary() && in.bottom_shown &&
                             in.bottom_size.width > 0.0f && in.bottom_size.height > 0.0f;
    const bool side_panel =
        PD::ShouldShowSidePanel() && in.top_valid && in.top_size.width > 0.0f;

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
        // wrist screen) so the Side Panel stays legible next to the main screen. At the player's
        // own place for this game, else beside the Primary Screen (side_panel_place.h).
        primary_ = ToInput(in.top_pose);
        primary_height_ = in.top_size.height;
        last_side_panel_ = SidePanel::QuadFor(primary_, in.top_size.width, in.top_size.height,
                                              place_);
        q.size = {last_side_panel_.width_m, last_side_panel_.height_m};
        q.pose = ToXr(last_side_panel_.pose);
        out.show_side_panel = true;
        out.quad = q;
    }
    return out;
}

} // namespace FrameXr
