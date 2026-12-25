// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// The Graphics section's pages: More 3D Settings, Picture and Performance (frame_xr/menu/
// core_rows.h RowBehind, tab_menu.h DrawnRowIds).

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include <catch2/catch_test_macros.hpp>
#include "frame_xr/menu/core_rows.h"
#include "frame_xr/menu/tab_menu.h"
#include "frame_xr/ui/ui_canvas.h"

using namespace FrameXr::Menu;

namespace {

constexpr std::array kPages{Page::Tabs, Page::More3d, Page::Picture, Page::Performance};
constexpr std::array kLinks{Id::More3dSettings, Id::PictureSettings, Id::PerformanceSettings};

struct Drawn {
    Kit kit{1.0f};
    frame_xr::ui::Canvas canvas;
    TabMenu menu;
    std::vector<DrawnText> texts;
    void Draw(const MenuModel& m, const MenuView& v) {
        canvas.Init(static_cast<int>(kPanelW), static_cast<int>(kPanelH));
        kit.Begin(canvas);
        texts.clear();
        kit.RecordText(&texts);
        menu.Draw(kit, m, v);
        kit.RecordText(nullptr);
    }
    bool Drew(const std::string& s) const {
        return std::any_of(texts.begin(), texts.end(), [&](const auto& t) { return t.text == s; });
    }
    bool Has(Id id) const {
        const auto& hits = menu.Hits();
        return std::any_of(hits.begin(), hits.end(), [&](const auto& h) { return h.t.id == id; });
    }
};

struct PagesOff {
    PagesOff() {
        SetGraphicsRowsBehindPages(false);
    }
    ~PagesOff() {
        SetGraphicsRowsBehindPages(true);
    }
};

MenuView Graphics(Page page = Page::Tabs) {
    MenuView v;
    v.tab = Tab::Settings;
    v.section = SettingsSection::Graphics;
    v.page = page;
    return v;
}

/// Each console as its core says it, and no game.
std::vector<std::pair<std::string, MenuModel>> Consoles() {
    std::vector<std::pair<std::string, MenuModel>> out;
    CoreCaps ds = CoreCaps::ForNDS(), gba = CoreCaps::ForGBA(), gb = CoreCaps::ForGB();
    ds.layer_depth = ds.depth_per_screen = gba.layer_depth = gb.layer_depth = true;
    for (const auto& [name, core] :
         {std::pair{"3DS", CoreCaps::ForN3DS()}, std::pair{"DS", ds}, std::pair{"GBA", gba},
          std::pair{"GB", gb}, std::pair{"no game", CoreCaps::ForN3DS()}}) {
        MenuModel m;
        m.game_title = std::string(name) == "no game" ? "" : "Game";
        m.core = core;
        out.push_back({name, m});
    }
    return out;
}

/// The consoles with the rows that come and go: the shader's drop-downs, Frame Generation, the
/// layers (with a 3DS game: its 3D's), everything else that drops rows down with the layers.
std::vector<std::pair<std::string, MenuModel>> Models() {
    std::vector<std::pair<std::string, MenuModel>> out;
    for (const auto& [name, base] : Consoles()) {
        for (const int shader : {0, 1, 7, 8}) {
            for (const int frame_gen : {0, 1}) {
                for (const int layers : {0, 1, 2}) { // off, Stereo Screen, Diorama
                    MenuModel m = base;
                    m.shader = shader;
                    m.frame_gen = frame_gen;
                    // (the setting is every console's: one can be on while a 3DS game runs)
                    m.layer_depth = layers > 0 ? 2 : 0;
                    m.stereo_style = layers == 2 ? 1 : 0;
                    m.synthetic_3d = layers;
                    m.super_resolution = layers > 0 ? 1 : 0;
                    m.foveated_rendering = layers;
                    m.gaze_available = m.eye_tracked_convergence = layers > 0;
                    m.has_meta_super_resolution = layers > 0;
                    m.motion_clarity_normal = layers > 0;
                    m.refresh_rates = layers > 0 ? 7 : 0;
                    out.push_back({name + ", shader " + std::to_string(shader) + ", frame gen " +
                                       std::to_string(frame_gen) + ", layers " +
                                       std::to_string(layers),
                                   m});
                }
            }
        }
    }
    return out;
}

std::vector<Id> Rows(const MenuModel& m) {
    return RowIds(Tab::Settings, m, SettingsSection::Graphics);
}

} // namespace

TEST_CASE("Graphics pages: every row once, on the list or on a page", "[frame_xr][tabmenu][pages]") {
    Drawn d;
    for (const auto& [name, m] : Models()) {
        INFO(name);
        std::vector<Id> want = Rows(m);
        std::erase(want, Id::ExperimentalHeader);
        std::vector<Id> found;
        for (const Page page : kPages) {
            const std::vector<Id> ids = DrawnRowIds(m, page);
            for (const Id id : ids) {
                if (PageOf(id) == Page::Tabs) {
                    found.push_back(id);
                } else {
                    CHECK(page == Page::Tabs); // the links are the list's only
                }
            }
            // As drawn, from top to end
            if (ids.empty()) {
                continue;
            }
            std::set<Id> targets;
            MenuView v = Graphics(page);
            do {
                d.Draw(m, v);
                for (const auto& h : d.menu.Hits()) {
                    targets.insert(h.t.id);
                }
                ShownScroll(v, false) += kRowH;
            } while (ShownScroll(v, false) <= d.menu.MaxScroll());
            for (const Id id : ids) {
                INFO("row " << LabelFor(id));
                CHECK(targets.contains(id));
            }
            CHECK(targets.contains(Id::SlotsBack) == (page != Page::Tabs));
            CHECK(targets.contains(Id::SettingsSection) == (page == Page::Tabs));
        }
        std::sort(want.begin(), want.end());
        std::sort(found.begin(), found.end());
        CHECK(found == want);
        // The links end the list, each while its page has a row
        std::vector<Id> links;
        for (const Id id : kLinks) {
            if (!DrawnRowIds(m, PageOf(id)).empty()) {
                links.push_back(id);
            }
        }
        const std::vector<Id> list = DrawnRowIds(m, Page::Tabs);
        REQUIRE(list.size() > links.size());
        CHECK(std::vector<Id>(list.end() - static_cast<std::ptrdiff_t>(links.size()), list.end()) ==
              links);
    }
}

TEST_CASE("Graphics pages: the lists of a 3DS, a DS and a GBA game",
          "[frame_xr][tabmenu][pages]") {
    auto consoles = Consoles();
    MenuModel& n3ds = consoles[0].second;
    MenuModel& ds = consoles[1].second;
    MenuModel& gba = consoles[2].second;
    CHECK(DrawnRowIds(n3ds, Page::Tabs) ==
          std::vector<Id>{Id::InternalResolution, Id::Shader, Id::Synthetic3d, Id::Depth3d,
                          Id::More3dSettings, Id::PictureSettings, Id::PerformanceSettings});
    CHECK(DrawnRowIds(n3ds, Page::More3d) ==
          std::vector<Id>{Id::HudDepth, Id::Convergence, Id::CameraZoom, Id::SeeThroughSky});
    CHECK(DrawnRowIds(n3ds, Page::Picture) ==
          std::vector<Id>{Id::TextureFilter, Id::SuperResolution});
    CHECK(DrawnRowIds(n3ds, Page::Performance) ==
          std::vector<Id>{Id::DynamicResolution, Id::OptimizePreset, Id::FrameGen,
                          Id::FoveatedRendering, Id::AsyncShaders, Id::AccurateImageCopies,
                          Id::EvenFramePacing, Id::New3dsClock, Id::MotionClarityNormal});
    // It shows without scrolling
    Drawn d;
    d.Draw(n3ds, Graphics());
    CHECK(d.menu.MaxScroll() == 0.0f);

    // The layers off: nothing is behind More 3D Settings, and it isn't there
    ds.layer_depth = gba.layer_depth = 0;
    CHECK(DrawnRowIds(ds, Page::More3d).empty());
    CHECK(DrawnRowIds(ds, Page::Tabs) ==
          std::vector<Id>{Id::Shader, Id::LayerDepth, Id::PictureSettings,
                          Id::PerformanceSettings});
    ds.layer_depth = gba.layer_depth = 2;
    ds.stereo_style = 0;
    CHECK(DrawnRowIds(ds, Page::Tabs) ==
          std::vector<Id>{Id::Shader, Id::LayerDepth, Id::StereoStyle, Id::More3dSettings,
                          Id::PictureSettings, Id::PerformanceSettings});
    CHECK(DrawnRowIds(ds, Page::More3d) ==
          std::vector<Id>{Id::Ds3dDepth, Id::Convergence, Id::HudDepth, Id::DepthOn,
                          Id::DepthFollows, Id::DominantEye, Id::InvertDepth, Id::DepthEdges,
                          Id::SeeThroughSky});
    gba.stereo_style = 1;
    CHECK(DrawnRowIds(gba, Page::Tabs) ==
          std::vector<Id>{Id::InternalResolution, Id::Shader, Id::LayerDepth, Id::StereoStyle,
                          Id::More3dSettings, Id::PictureSettings, Id::PerformanceSettings});
    CHECK(DrawnRowIds(gba, Page::More3d) ==
          std::vector<Id>{Id::DioramaVolume, Id::DioramaShadows, Id::DioramaAutoDepth,
                          Id::GbaMapSplit, Id::InvertDepth, Id::SeeThroughSky,
                          Id::StereoDebugTint, Id::CustomLayers});
    // Custom Layer Depth: a slider for each layer under it while it is on, in either 3D Style
    gba.custom_layers = true;
    gba.layer_offsets = {0, 0, 0, 0, 25};
    for (const int style : {0, 1}) {
        gba.stereo_style = style;
        const auto rows = DrawnRowIds(gba, Page::More3d);
        const auto at = std::find(rows.begin(), rows.end(), Id::CustomLayers);
        CHECK(std::vector<Id>(at, rows.end()) ==
              std::vector<Id>{Id::CustomLayers, Id::LayerBackground1, Id::LayerBackground2,
                              Id::LayerBackground3, Id::LayerBackground4, Id::LayerSprites});
    }
    gba.layers_shown = 0b10110; // a game that draws two backgrounds and sprites
    const auto rows = DrawnRowIds(gba, Page::More3d);
    const auto at = std::find(rows.begin(), rows.end(), Id::CustomLayers);
    CHECK(std::vector<Id>(at, rows.end()) ==
          std::vector<Id>{Id::CustomLayers, Id::LayerBackground2, Id::LayerBackground3,
                          Id::LayerSprites});
    gba.layer_offsets = {0, -100, 0, 0, 25};
    MenuView end = Graphics(Page::More3d);
    end.page_scroll[static_cast<std::size_t>(Page::More3d)] = 10000.0f; // its last rows
    Drawn last;
    last.Draw(gba, end);
    CHECK(last.Drew("-100%"));
    CHECK(last.Drew("+25%"));
    CHECK(last.Drew("Background 3"));
    CHECK_FALSE(last.Drew("Background 1"));
    for (const Id id : kLinks) {
        CHECK(SectionOf(id) == SettingsSection::Graphics);
        CHECK(RowOf(PageOf(id)) == id);
        CHECK(ExplainFor(id).empty());
        CHECK_FALSE(PerGameSetting(id));
    }
}

TEST_CASE("Graphics pages: a page's per-game values", "[frame_xr][tabmenu][pages]") {
    MenuModel m = Consoles()[0].second;
    m.scope = 1;
    for (const Id id : {Id::HudDepth, Id::CameraZoom, Id::TextureFilter, Id::Depth3d}) {
        m.game_value[static_cast<std::size_t>(id)] = true;
    }
    // What the tooltip counts and Use Global Values for All clears
    const auto own = [&](Page page) {
        return GameValueRows(m, Tab::Settings, SettingsSection::Graphics, ModsSegment::Mods, page);
    };
    CHECK(own(Page::Tabs) ==
          std::vector<Id>{Id::TextureFilter, Id::Depth3d, Id::HudDepth, Id::CameraZoom});
    CHECK(own(Page::More3d) == std::vector<Id>{Id::HudDepth, Id::CameraZoom});
    CHECK(own(Page::Picture) == std::vector<Id>{Id::TextureFilter});
    CHECK(own(Page::Performance).empty());
    Drawn d;
    d.Draw(m, Graphics());
    CHECK(d.Drew("More 3D Settings"));
    CHECK(d.Drew("2 Per-Game Values Set"));
    CHECK(d.Drew("1 Per-Game Value Set"));
    // ⋮ on a page: only while the page has one
    const auto can_clear = [&](Page page) {
        d.Draw(m, Graphics(page));
        const auto& hits = d.menu.Hits();
        return std::any_of(hits.begin(), hits.end(),
                           [](const auto& h) { return h.t == Target{Id::ScopeMore}; });
    };
    CHECK(can_clear(Page::More3d));
    CHECK(can_clear(Page::Picture));
    CHECK_FALSE(can_clear(Page::Performance));
}

TEST_CASE("Graphics pages: the scroll of the list and of each page",
          "[frame_xr][tabmenu][pages]") {
    MenuModel m = Consoles()[0].second;
    m.foveated_rendering = 1; // a long Performance
    MenuView v = Graphics();
    ShownScroll(v, false) = 72.0f;
    v.page = Page::Performance; // as its row's click does
    CHECK(OnRowsPage(v));
    CHECK(ShownScroll(v, false) == 0.0f);
    ShownScroll(v, false) = 144.0f;
    Drawn d;
    d.Draw(m, v);
    CHECK(d.Drew("Performance"));
    CHECK(d.menu.MaxScroll() >= 144.0f);
    CHECK_FALSE(d.Has(Id::DynamicResolution)); // scrolled past
    CHECK(d.Has(Id::FrameGen));
    v.page = Page::Picture;
    CHECK(ShownScroll(v, false) == 0.0f);
    v.page = Page::Tabs; // back: the list where it was
    CHECK(ShownScroll(v, false) == 72.0f);
    v.page = Page::Performance;
    CHECK(ShownScroll(v, false) == 144.0f);

    // Import Lossless.dll's browser over the page has the tab's scroll, and gives it back
    ZipModel zip;
    zip.target = ZipTarget::LosslessDll;
    BrowserReturn browser;
    browser.Press(v);
    browser.Press(v); // twice before it opens
    browser.Update(zip, v); // it isn't open yet
    CHECK(ShownScroll(v, true) == 0.0f);
    zip.open = true;
    browser.Update(zip, v);
    ShownScroll(v, true) = 500.0f;
    browser.Update(zip, v);
    CHECK(ShownScroll(v, true) == 500.0f);
    zip.open = false;
    browser.Update(zip, v);
    CHECK(v.page == Page::Performance);
    CHECK(ShownScroll(v, false) == 144.0f);
    v.page = Page::Tabs;
    CHECK(ShownScroll(v, false) == 72.0f);
}

TEST_CASE("Graphics pages: a page that can't show is left", "[frame_xr][tabmenu][pages]") {
    MenuModel ds = Consoles()[1].second;
    ds.layer_depth = 2;
    MenuView v = Graphics(Page::More3d);
    RowsPageKeep(ds, v);
    CHECK(v.page == Page::More3d);
    ds.layer_depth = 0; // its rows went
    RowsPageKeep(ds, v);
    CHECK(v.page == Page::Tabs);
    v = Graphics(Page::Picture);
    v.section = SettingsSection::Console;
    RowsPageKeep(ds, v);
    CHECK(v.page == Page::Tabs);
    v = Graphics(Page::Picture);
    v.tab = Tab::Main;
    RowsPageKeep(ds, v);
    CHECK(v.page == Page::Tabs);
    v.page = Page::SaveSlots; // the Main tab's own
    RowsPageKeep(ds, v);
    CHECK(v.page == Page::SaveSlots);
}

TEST_CASE("Graphics pages: off, the section is one list", "[frame_xr][tabmenu][pages]") {
    REQUIRE(GraphicsRowsBehindPages());
    const PagesOff off;
    for (const auto& [name, m] : Models()) {
        INFO(name);
        CHECK(DrawnRowIds(m, Page::Tabs) == Rows(m));
    }
    MenuModel m = Consoles()[0].second;
    m.scope = 1;
    m.game_value[static_cast<std::size_t>(Id::TextureFilter)] = true;
    m.game_value[static_cast<std::size_t>(Id::HudDepth)] = true;
    CHECK(GameValueRows(m, Tab::Settings, SettingsSection::Graphics, ModsSegment::Mods,
                        Page::Picture) == std::vector<Id>{Id::TextureFilter, Id::HudDepth});
    Drawn d;
    d.Draw(m, Graphics());
    CHECK(d.menu.MaxScroll() > 0.0f);
    CHECK_FALSE(d.Has(Id::PictureSettings));
    MenuView v = Graphics();
    v.scroll[static_cast<std::size_t>(Tab::Settings)] = 10000.0f;
    d.Draw(m, v);
    CHECK_FALSE(d.Has(Id::PerformanceSettings));
    v = Graphics(Page::Picture);
    CHECK_FALSE(OnRowsPage(v));
    RowsPageKeep(m, v);
    CHECK(v.page == Page::Tabs);
}
