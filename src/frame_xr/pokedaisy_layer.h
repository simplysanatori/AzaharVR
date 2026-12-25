// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://pokedaisy.com
//
// Lazily-allocated VR overlay quad for the PokeDaisy Companion (common/pokedaisy_companion.h),
// the 3DS and the DS games' alike. Uses one Vis::AsyncOverlay swapchain only while the Companion
// is on in a supported Pokémon game (zero swapchain cost for every other game). Supports both a
// floating Side Panel beside the Primary Screen (default) and Secondary Screen replacement.

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "frame_xr/frame_xr.h"
#include "frame_xr/input/geometry.h"
#include "frame_xr/side_panel_place.h"
#include "frame_xr/vis/async_overlay.h"
#include "frame_xr/xr_includes.h"

namespace FrameXr {

class Runtime;

class PokeDaisyLayer {
public:
    ~PokeDaisyLayer() {
        Destroy();
    }

    /// XR thread, before the session ends.
    void Destroy();

    struct In {
        bool playing = false;
        bool bottom_shown = false;
        XrPosef bottom_pose{{0, 0, 0, 1}, {0, 0, 0}};
        XrExtent2Df bottom_size{0.0f, 0.0f};
        bool top_valid = false;
        XrPosef top_pose{{0, 0, 0, 1}, {0, 0, 0}};
        XrExtent2Df top_size{0.0f, 0.0f};
    };

    struct Out {
        bool replace_secondary = false; ///< true: draw `quad` in place of the Secondary Screen
        bool show_side_panel = false;   ///< true: submit `quad` as a UI layer beside Primary Screen
        Quad quad{};
    };

    /// XR thread, once per frame.
    Out Update(Runtime& rt, const In& in);

    /// Active Side Panel quad in LOCAL space (visible == false when inactive or on Secondary).
    Input::PanelQuad SidePanelQuad() const {
        return last_side_panel_;
    }

    /// AzaharVR sidepanel: the player's own place for the Side Panel, or none (beside the Primary
    /// Screen), from the next Update. VrUi keeps it, per game (side-panel.txt).
    void SetSidePanelPlace(const std::optional<SidePanel::Place>& place) {
        place_ = place;
    }
    /// The place that is `pose` (LOCAL) with the Primary Screen where the last Update had it.
    SidePanel::Place SidePanelPlaceAt(const Input::Posef& pose, float percent) const {
        return SidePanel::PlaceOf(pose, primary_, primary_height_, percent);
    }

    /// Ray-hit + trigger rising-edge click handling for the Side Panel; swallows trigger on hits.
    void HandleSidePanelInput(Input::InputFrame& in, bool have_input);

private:
    Vis::AsyncOverlay chain_;
    std::vector<uint32_t> pixels_; ///< the picture to upload (Common::PokeDaisyCompanion::Render)
    bool create_failed_ = false;
    uint64_t rendered_gen_ = UINT64_MAX;
    bool last_secondary_mode_ = false;
    Input::PanelQuad last_side_panel_{};
    std::array<bool, 2> side_trigger_down_{false, false};
    std::optional<SidePanel::Place> place_;
    Input::Posef primary_{};      ///< the Primary Screen of the last Side Panel
    float primary_height_ = 1.0f;
};

} // namespace FrameXr
