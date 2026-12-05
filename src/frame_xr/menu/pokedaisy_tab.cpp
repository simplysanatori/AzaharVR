// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://github.com/lidor30/pokedaisy

#include "frame_xr/menu/pokedaisy_tab.h"
#include "frame_xr/menu/tab_menu.h"

#include <vector>

namespace FrameXr::Menu {

void TabMenu::DrawPokeDaisy(Kit& kit, const MenuModel& model, const MenuView& view,
                            const Rect& area) {
    constexpr float kPad = 24.0f;
    constexpr float kHeadH = 56.0f;
    const Rect c{area.x0 + kPad, area.y0, area.x1 - kPad, area.y1 - kPad};
    const Rect shown{area.x0, area.y0, area.x1, area.y1 - 8.0f};

    kit.TextMid(c.x0, c.y0 + 20.0f, Type::Title, Tok::kOnSurface, kPokeDaisySegment);
    DrawScope(kit, model, view, c, area, &shown);

    std::vector<Id> ids{Id::Pd3dsCamera, Id::Pd3dsZoom, Id::Pd3dsCompanion};
    if (model.pd3ds_companion != 0) { // drops down under it
        ids.push_back(Id::Pd3dsCompanionLocation);
    }
    const float y0 = c.y0 + kHeadH;
    const Rect list{area.x0, y0, area.x1, shown.y1};
    layout.max_scroll = 0.0f;
    layout.scroll_step = 48.0f;

    Rect open_anchor{};
    int open_selected = 0;
    kit.Clip(list);
    DrawAimRows(kit, model, view, ids, c, list, y0, open_anchor, open_selected);
    kit.ClearClip();

    DrawOpenMenu(kit, model, view, area, open_anchor, open_selected);
    DrawScopeMenu(kit, model, view, area);
}

} // namespace FrameXr::Menu
