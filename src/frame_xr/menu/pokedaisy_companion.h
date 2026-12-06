// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://github.com/lidor30/pokedaisy
//
// 640x480 (4:3) CPU-rendered 3DS Companion panel (Party + Summary, Bag, Wild, Battle Hints),
// driven by live RAM snapshots + RomFS CartDatabase. Renders into premultiplied RGBA8 via
// FrameXr::Menu::Kit so it uploads directly through Vis::AsyncOverlay onto either the Secondary
// Screen (default) or a Side Panel.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "frame_xr/input/pokedaisy_3ds.h"
#include "frame_xr/input/pokedaisy_3ds_romfs.h"
#include "frame_xr/menu/md3.h"

namespace FrameXr::Menu {

enum class CompanionTab : uint8_t {
    Party = 0,
    Bag = 1,
    Wild = 2,
    Battle = 3,
};

struct CompanionViewState {
    CompanionTab tab = CompanionTab::Party;
    int selected_slot = -1; // >= 0: summary view for party[selected_slot]
    Input::PokeDaisy3ds::PocketKind bag_pocket = Input::PokeDaisy3ds::PocketKind::Items;
    int list_scroll = 0;
    bool secondary_mode = true;      ///< true: Secondary Screen (shows "Game" yield button)
    bool user_yield_requested = false; ///< set when player taps "Game" on Secondary Screen
};

class PokeDaisyCompanion {
public:
    static constexpr int kWidth = 640;
    static constexpr int kHeight = 480;

    PokeDaisyCompanion();

    /// Draws the current companion frame into the internal 640x480 premultiplied RGBA8 canvas.
    void Draw(uint64_t title_id, const Input::PokeDaisy3ds::CartDatabase& db,
              const Input::PokeDaisy3ds::CompanionSample& sample,
              const Input::PokeDaisy3ds::BattleSnapshot& battle, const CompanionViewState& state);

    /// Handles a touch/click at normalized [0,1]x[0,1] coordinates. Returns true if state changed.
    bool OnTap(float u, float v, CompanionViewState& state) const;

    const uint8_t* Pixels() const {
        return reinterpret_cast<const uint8_t*>(canvas_.px.data());
    }
    int Width() const {
        return canvas_.w;
    }
    int Height() const {
        return canvas_.h;
    }

    static uint32_t GameAccentRgb(uint64_t title_id);

private:
    enum class HitKind : uint8_t {
        Tab,
        PartySlot,
        SummaryBack,
        BagPocket,
        ScrollUp,
        ScrollDown,
        YieldToGame,
    };
    struct HitBox {
        Rect r;
        HitKind kind;
        int arg = 0;
    };

    void DrawParty(const Input::PokeDaisy3ds::CartDatabase& db,
                   const Input::PokeDaisy3ds::CompanionSample& sample, const Rect& area,
                   uint32_t accent);
    void DrawSummary(const Input::PokeDaisy3ds::CartDatabase& db,
                     const Input::PokeDaisy3ds::PartyMon& mon, const Rect& area, uint32_t accent);
    void DrawBag(const Input::PokeDaisy3ds::CartDatabase& db,
                 const Input::PokeDaisy3ds::CompanionSample& sample,
                 const CompanionViewState& state, const Rect& area, uint32_t accent);
    void DrawWild(const Input::PokeDaisy3ds::CartDatabase& db,
                  const Input::PokeDaisy3ds::CompanionSample& sample,
                  const CompanionViewState& state, const Rect& area, uint32_t accent);
    void DrawBattle(const Input::PokeDaisy3ds::CartDatabase& db,
                    const Input::PokeDaisy3ds::BattleSnapshot& battle, const Rect& area,
                    uint32_t accent);

    void DrawTypePill(float x, float cy, uint8_t type_id);

    Kit kit_;
    Canvas canvas_;
    std::vector<HitBox> hits_;
    int last_max_scroll_ = 0;
};

} // namespace FrameXr::Menu
