// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Which rows of the in-game menu each console has (frame_xr/menu/core_rows.h).

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <vector>
#include <catch2/catch_test_macros.hpp>
#include "common/layer_depth.h"
#include "frame_xr/input/screen_rig.h"
#include "frame_xr/menu/core_rows.h"
#include "frame_xr/menu/tab_menu.h"
#include "frame_xr/ui/ui_canvas.h"

using namespace FrameXr::Menu;

namespace {

const std::set<Id> kOthersOnly{
    Id::CoreHeader,      Id::GbaSolarLevel,    Id::DsConsoleMode, Id::DsTouchEnabled,
    Id::DsMicBlow,       Id::DsLidToggle,      Id::ImportSave,    Id::DsScreenRotation,
    Id::SecondScreen,    Id::AllowGameEditing, Id::GbaDsHeader,   Id::PokeDaisyHeader,
    Id::PokeHudUpscaling,
    Id::RotatePages,     Id::TurnPage,         Id::MapRefresh,    Id::AutoRun,
    Id::RunIndoors,      Id::WildEncounters,   Id::ReusableTms,   Id::InstantText,
    Id::TradeEvolutions, Id::PokeHud,          Id::PokeDarkMode,  Id::BattleInfo,
    Id::BattleHints,     Id::OneTapMoves,      Id::BattleStyle,   Id::QuickMenuStyle,
    Id::LayerDepth,      Id::Ds3dDepth,        Id::InvertDepth,   Id::DepthEdges,
    Id::DepthOn,         Id::DepthFollows,     Id::StereoStyle,   Id::DominantEye,
    Id::DioramaVolume,   Id::DioramaAutoDepth, Id::DioramaShadows,
    // GB, GBA and DS: the Diorama's debug view, its shader, colour correction, the DS's screens
    Id::DsPrimaryScreen, Id::StereoDebugTint,  Id::DioramaShader, Id::ColorCorrection,
    Id::GbPalette,       Id::GbaMapSplit,
    Id::CustomLayers,    Id::LayerBackground1, Id::LayerBackground2,
    Id::LayerBackground3, Id::LayerBackground4, Id::LayerSprites,
    // PokeDaisy's Companion in the window, DS games only so far
    Id::PdCompanionFlat};

/// Every console's.
const std::set<Id> kCommon{
    Id::CoreHeader,       Id::ImportSave,         Id::ScreenCurve,   Id::Background,
    Id::SeeThroughSky, // AzaharVR passthrough: Graphics (3DS; else under Layer Depth)
    Id::MenuPausesGame, // AzaharVR
    Id::MenuSounds,
    Id::WindowScale,      Id::FaceButtons,        Id::ShowControllers,
    Id::ControllersInFront, Id::FastForwardSpeed, Id::FastForwardAudio,
    Id::MoreSettings,     Id::SwitchToFlat,       Id::HelpHeader,    Id::ReportProblem,
    Id::AboutApp,         Id::ExperimentalHeader, Id::GamesHeader,
    Id::DownloadGameCovers, Id::DownloadThumbnails, Id::MoveScreensMode,
    Id::CoversRomM,       Id::CoversGridKey,
    Id::PrimaryScreenSize, Id::FreeScreenPosition, Id::LockToHead, Id::LockToHeadSmoothing,
    Id::ControllerType, // AzaharVR pchelp
    Id::PcFaceButtons,
    // Shaders & Super Resolution / Frame Generation / Optimize: every console
    Id::Shader, Id::BrowseShader, Id::ShaderStrength, Id::CrtCurvature, Id::ShaderSecondary,
    Id::SuperResolution, Id::SuperResolutionSharpness, Id::MetaSuperResolution, Id::FrameGen,
    Id::FrameGenFlow, Id::ImportLosslessDll, Id::OptimizePreset};

std::set<Id> With(std::set<Id> ids, const std::set<Id>& more) {
    ids.insert(more.begin(), more.end());
    return ids;
}

const std::set<Id> kTwoScreens{Id::HideBottomScreen, Id::GazeDimSecondary, Id::GazeDimAmount,
                               Id::ScreenLayout,
                               Id::MoveScreens, Id::SwapScreens, Id::ScreenGap,
                               Id::SecondaryScreenSize,
                               // AzaharVR: Screen Layout: Wrist
                               Id::WristScreenSize, Id::WristScreenOpacity,
                               Id::WristScreenAngle, Id::WristScreenAlong};
/// GBA and Game Boy games: their pictures are drawn at a chosen scale.
const std::set<Id> kPicture{Id::InternalResolution, Id::TextureFilter};
/// Each console's own colour rows (with the Diorama's shader switch)
const std::set<Id> kGbColour{Id::ColorCorrection, Id::DioramaShader, Id::GbPalette};
const std::set<Id> kGbaColour{Id::ColorCorrection,  Id::DioramaShader,    Id::GbaMapSplit,
                              Id::CustomLayers,     Id::LayerBackground1, Id::LayerBackground2,
                              Id::LayerBackground3, Id::LayerBackground4, Id::LayerSprites};
const std::set<Id> kDsColour{Id::ColorCorrection, Id::DioramaShader, Id::DsPrimaryScreen};
const std::set<Id> kSaves{Id::SavesHeader, Id::Autosave, Id::AutosaveEvery, Id::AutosaveKeep,
                          Id::AutosaveCard};

std::set<Id> Expected(const std::set<Id>& own) {
    std::set<Id> ids = With(kCommon, own);
    return kAltAutosave ? With(ids, kSaves) : ids;
}

std::set<Id> Table(const CoreCaps& core) {
    std::set<Id> ids;
    for (int i = 0; i < kIdCount; i++) {
        if (RowApplies(static_cast<Id>(i), core)) {
            ids.insert(static_cast<Id>(i));
        }
    }
    return ids;
}

const std::set<Id> kTouch{Id::TouchpadTouch, Id::TouchpadSide, Id::TouchpadTouchLeft, Id::PointerDot,
                          Id::BottomScreenReticle, Id::ReticleSpeed,
                          Id::ReticleAtEdge, Id::ReticleCenter, Id::ReticleStick,
                          Id::ReticleEdgeCStick};
const std::set<Id> kDs =
    With(With(With(kTwoScreens, kTouch), kDsColour),
         {Id::DsConsoleMode, Id::DsTouchEnabled, Id::DsMicBlow, Id::DsLidToggle,
          Id::DsScreenRotation,
          // PokeDaisy's Companion: the 3DS games' rows, and Show in Flat
          Id::Pd3dsCompanion, Id::Pd3dsCompanionLocation, Id::PdCompanionFlat});

std::vector<CoreCaps> OtherConsoles() {
    return {CoreCaps::ForGBA(), CoreCaps::ForGB(), CoreCaps::ForNDS(), CoreCaps::ForNDS(true)};
}

MenuModel Game(const CoreCaps& core) {
    MenuModel m;
    m.game_title = "Game";
    m.core = core;
    return m;
}

constexpr std::array kGraphicsPages{Page::More3d, Page::Picture, Page::Performance};

/// The Ids drawn as targets on a view, scrolled from top to end (the Graphics section: on its
/// pages too).
std::set<Id> Drawn(const MenuModel& m, MenuView v) {
    std::set<Id> ids;
    if (v.section == SettingsSection::Graphics && v.page == Page::Tabs) {
        for (const Page page : kGraphicsPages) {
            if (!DrawnRowIds(m, page).empty()) {
                MenuView on_page = v;
                on_page.page = page;
                ids.merge(Drawn(m, on_page));
            }
        }
    }
    Kit kit{1.0f};
    frame_xr::ui::Canvas canvas;
    TabMenu menu;
    for (float scroll = 0.0f; scroll <= 3000.0f; scroll += kRowH) {
        ShownScroll(v, false) = scroll;
        canvas.Init(static_cast<int>(kPanelW), static_cast<int>(kPanelH));
        kit.Begin(canvas);
        menu.Draw(kit, m, v);
        for (const auto& h : menu.Hits()) {
            ids.insert(h.t.id);
        }
    }
    return ids;
}

/// Whether a view has a place to press for the row (a greyed one has only its label's).
bool Pressable(const MenuModel& m, MenuView v, Id id) {
    if (v.section == SettingsSection::Graphics) {
        v.page = PageOf(RowBehind(id, m.core));
    }
    Kit kit{1.0f};
    frame_xr::ui::Canvas canvas;
    TabMenu menu;
    for (float scroll = 0.0f; scroll <= 3000.0f; scroll += kRowH) {
        ShownScroll(v, false) = scroll;
        canvas.Init(static_cast<int>(kPanelW), static_cast<int>(kPanelH));
        kit.Begin(canvas);
        menu.Draw(kit, m, v);
        for (const auto& h : menu.Hits()) {
            if (h.t.id == id && h.t.index != kLabelIndex) {
                return true;
            }
        }
    }
    return false;
}

MenuView SettingsView(SettingsSection section) {
    MenuView v;
    v.tab = Tab::Settings;
    v.section = section;
    return v;
}

} // namespace

TEST_CASE("Core rows: a 3DS game has every row but the other consoles'", "[frame_xr][tabmenu]") {
    for (int i = 0; i < kIdCount; i++) {
        INFO("id " << i);
        const Id id = static_cast<Id>(i);
        CHECK(RowApplies(id, CoreCaps::ForN3DS()) == !kOthersOnly.contains(id));
    }
    const MenuModel m = Game(CoreCaps::ForN3DS());
    for (const SettingsSection section : kSectionOrder) {
        CHECK(SectionShown(section, m) == (section != SettingsSection::Console));
    }
    for (int i = 0; i < static_cast<int>(Tab::Count); i++) {
        CHECK(TabApplies(static_cast<Tab>(i), m.core));
    }
    CHECK(MenuModel{}.core == CoreCaps::ForN3DS());
}

TEST_CASE("The rail: its order, whatever the tabs' values", "[frame_xr][tabmenu]") {
    MenuModel m = Game(CoreCaps::ForN3DS());
    CHECK(RailTabs(m) == std::vector<Tab>{Tab::Main, Tab::Position, Tab::Controls, Tab::Mods,
                                          Tab::Homebrew, Tab::Stats, Tab::Settings});
    // As drawn: each tab's target keeps its own value
    Kit kit{1.0f};
    frame_xr::ui::Canvas canvas;
    TabMenu menu;
    canvas.Init(static_cast<int>(kPanelW), static_cast<int>(kPanelH));
    kit.Begin(canvas);
    menu.Draw(kit, m, MenuView{});
    std::vector<Tab> drawn;
    float y = -1.0f;
    for (const auto& h : menu.Hits()) {
        if (h.t.id == Id::TabButton) {
            CHECK(h.r.y0 > y);
            y = h.r.y0;
            drawn.push_back(static_cast<Tab>(h.t.index));
        }
    }
    CHECK(drawn == RailTabs(m));
    CHECK(static_cast<int>(Tab::Main) == 0);
    CHECK(static_cast<int>(Tab::Stats) == 2);
    CHECK(static_cast<int>(Tab::Settings) == 6);
    m.core = CoreCaps::ForNDS();
    std::vector<Tab> ds{Tab::Main, Tab::Position, Tab::Controls};
    if (m.core.has_alt_cheats) {
        ds.push_back(Tab::Mods);
    }
    ds.insert(ds.end(), {Tab::Stats, Tab::Settings});
    CHECK(RailTabs(m) == ds);
}

TEST_CASE("The Mods tab: a DS game's, with a mod and without", "[frame_xr][tabmenu]") {
    Kit kit{1.0f};
    frame_xr::ui::Canvas canvas;
    TabMenu menu;
    canvas.Init(static_cast<int>(kPanelW), static_cast<int>(kPanelH));
    const auto drawn = [&](const MenuModel& m, ModsSegment segment, ModsPage page, Id id) {
        MenuView view;
        view.tab = Tab::Mods;
        view.mods_segment = segment;
        view.mods_page = page;
        kit.Begin(canvas);
        menu.Draw(kit, m, view);
        std::vector<int> out;
        for (const auto& h : menu.Hits()) {
            if (h.t.id == id) {
                out.push_back(h.t.index);
            }
        }
        return out;
    };
    const std::vector<int> cheats_mods{static_cast<int>(ModsSegment::Cheats),
                                       static_cast<int>(ModsSegment::Mods)};
    MenuModel m = Game(CoreCaps::ForNDS());
    m.mods.angels_aim.shown = true; // of the 3DS game before
    m.mods.ctgp7.shown = true;
    m.mods.mods.catalog = CatalogState::Ready;
    for (const ModsSegment segment : {ModsSegment::Cheats, ModsSegment::Mods, ModsSegment::Textures,
                                      ModsSegment::Ctgp7, ModsSegment::AngelsAim}) {
        m.core.has_mods = false;
        CHECK(drawn(m, segment, ModsPage::Loaded, Id::ModsSegment).empty());
        CHECK(drawn(m, segment, ModsPage::Loaded, Id::InstallMods).empty());
        m.core.has_mods = true;
        CHECK(drawn(m, segment, ModsPage::Loaded, Id::ModsSegment) == cheats_mods);
        CHECK(drawn(m, segment, ModsPage::Loaded, Id::InstallMods).size() ==
              (segment == ModsSegment::Mods ? 1 : 0));
        CHECK(drawn(m, segment, ModsPage::Install, Id::InstallFromZip).empty());
    }
    CHECK(drawn(m, ModsSegment::Mods, ModsPage::Install, Id::ModsBack).size() == 1);
    const MenuModel n3ds = Game(CoreCaps::ForN3DS());
    CHECK(drawn(n3ds, ModsSegment::Mods, ModsPage::Loaded, Id::ModsSegment).size() == 3);
    CHECK(drawn(n3ds, ModsSegment::Mods, ModsPage::Install, Id::InstallFromZip).size() == 1);
}

TEST_CASE("The Position tab's rows", "[frame_xr][tabmenu]") {
    CHECK(RowIds(Tab::Position, Game(CoreCaps::ForN3DS())) ==
          std::vector<Id>{Id::ScreenLayout, Id::ScreenGap, Id::PrimaryScreenSize,
                          Id::SecondaryScreenSize, Id::HideBottomScreen, Id::FreeScreenPosition, Id::LockToHead,
                          Id::MoveScreens, Id::ScreenShape, Id::ScreenCurve, Id::ImmersiveOffset});
    CHECK(RowIds(Tab::Position, Game(CoreCaps::ForNDS())) ==
          std::vector<Id>{Id::ScreenLayout, Id::DsScreenRotation, Id::ScreenGap,
                          Id::PrimaryScreenSize, Id::SecondaryScreenSize, Id::HideBottomScreen,
                          Id::FreeScreenPosition, Id::LockToHead, Id::MoveScreens, Id::ScreenCurve});
    CHECK(RowIds(Tab::Position, Game(CoreCaps::ForGB())) ==
          std::vector<Id>{Id::PrimaryScreenSize, Id::FreeScreenPosition, Id::LockToHead, Id::ScreenCurve});
    // AzaharVR: Screen Layout: Wrist has the wrist's rows in Screen Gap's place.
    MenuModel wrist = Game(CoreCaps::ForN3DS());
    wrist.screen_layout = 2;
    CHECK(RowIds(Tab::Position, wrist) ==
          std::vector<Id>{Id::ScreenLayout, Id::WristScreenSize, Id::WristScreenOpacity,
                          Id::WristScreenAngle, Id::WristScreenAlong, Id::PrimaryScreenSize,
                          Id::HideBottomScreen, Id::FreeScreenPosition, Id::LockToHead, Id::MoveScreens,
                          Id::ScreenShape, Id::ScreenCurve, Id::ImmersiveOffset});
}

// AzaharVR: Move Screens is a PC controller's, never the Frame's.
TEST_CASE("The Position tab: Move Screens only with a PC controller", "[frame_xr][tabmenu][pcgrab]") {
    MenuModel m = Game(CoreCaps::ForN3DS());
    const auto has = [](const std::vector<Id>& ids) {
        return std::find(ids.begin(), ids.end(), Id::MoveScreensMode) != ids.end();
    };
    CHECK_FALSE(has(RowIds(Tab::Position, m)));
    m.pc_scheme = true;
    const std::vector<Id> ids = RowIds(Tab::Position, m);
    REQUIRE(!ids.empty());
    CHECK(ids.front() == Id::MoveScreensMode);
    m = Game(CoreCaps::ForNDS());
    m.pc_scheme = true;
    CHECK(has(RowIds(Tab::Position, m)));
}

TEST_CASE("Core rows: the table for each other console", "[frame_xr][tabmenu]") {
    CHECK(Table(CoreCaps::ForGB()) == Expected(With(kPicture, kGbColour)));
    CHECK(Table(CoreCaps::ForGBA()) ==
          Expected(With(With(kPicture, kGbaColour), {Id::GbaSolarLevel})));
    CHECK(Table(CoreCaps::ForNDS()) == Expected(kDs));
    CHECK(Table(CoreCaps::ForNDS(true)) == Expected(kDs));
    // A GBA game without the sensor, and one whose map is on the Secondary Screen
    CoreCaps map = CoreCaps::ForGBA();
    map.has_solar_sensor = false;
    map.screens.has_bottom = true;
    CHECK(Table(map) == Expected(With(With(kPicture, kGbaColour), kTwoScreens)));
    // GBA and Game Boy games with a Secondary Screen to touch: how to touch it, none of the DS's
    for (CoreCaps touch : {CoreCaps::ForGBA(), CoreCaps::ForGB()}) {
        touch.has_solar_sensor = false;
        touch.screens.has_bottom = true;
        touch.has_touch = true;
        const std::set<Id>& colour =
            touch.kind == CoreCaps::ForGB().kind ? kGbColour : kGbaColour;
        CHECK(Table(touch) == Expected(With(With(kPicture, colour), With(kTwoScreens, kTouch))));
        const auto console = Drawn(Game(touch), SettingsView(SettingsSection::Console));
        CHECK(console.contains(Id::ImportSave));
        CHECK(!console.contains(Id::DsTouchEnabled));
        touch.has_save_import = false;
        CHECK(!RowApplies(Id::CoreHeader, touch));
        CHECK(!SectionShown(SettingsSection::Console, Game(touch)));
    }
    // A core that draws at a chosen resolution has the row in its own sizes, and Graphics with it.
    CHECK(ResolutionOptions(CoreCaps::ForN3DS()) == OptionsFor(Id::InternalResolution));
    for (const CoreCaps& ds : {CoreCaps::ForNDS(), CoreCaps::ForNDS(true)}) {
        const auto sizes = ResolutionOptions(ds);
        REQUIRE(sizes.size() == static_cast<std::size_t>(kMaxResolution));
        CHECK(sizes.front() == "1x (256x192)");
        CHECK(sizes.back() == "8x (2048x1536)");
    }
    // GBA 240x160, Game Boy and Game Boy Color 160x144: what the picture is drawn at, times n
    CHECK(ResolutionOptions(CoreCaps::ForGBA()).front() == "1x (240x160)");
    CHECK(ResolutionOptions(CoreCaps::ForGBA()).back() == "8x (1920x1280)");
    CHECK(ResolutionOptions(CoreCaps::ForGB()).front() == "1x (160x144)");
    CHECK(ResolutionOptions(CoreCaps::ForGB()).back() == "8x (1280x1152)");
    CHECK(ExplainFor(Id::InternalResolution, CoreCaps::ForGBA()) == "Higher is sharper.");
    CHECK(ExplainFor(Id::InternalResolution, CoreCaps::ForGB()) == "Higher is sharper.");
    CHECK(ExplainFor(Id::InternalResolution, CoreCaps::ForN3DS()) ==
          ExplainFor(Id::InternalResolution));
    for (CoreCaps own : OtherConsoles()) {
        CHECK(RowApplies(Id::InternalResolution, own) == !Common::AltCore::IsDs(own.kind));
        CHECK(RowApplies(Id::TextureFilter, own) == !Common::AltCore::IsDs(own.kind));
        CHECK(!RowApplies(Id::DynamicResolution, own));
        own.has_internal_resolution = false;
        own.has_texture_filter = false;
        CHECK(!RowApplies(Id::InternalResolution, own));
        CHECK(!RowApplies(Id::TextureFilter, own));
        CHECK(SectionShown(SettingsSection::Graphics, Game(own))); // Shader is every console's
        own.has_internal_resolution = true;
        CHECK(RowApplies(Id::InternalResolution, own));
        CHECK(!RowApplies(Id::DynamicResolution, own));
        CHECK(SectionShown(SettingsSection::Graphics, Game(own)));
        own.has_dynamic_resolution = true;
        CHECK(RowApplies(Id::DynamicResolution, own));
        const auto drawn = Drawn(Game(own), SettingsView(SettingsSection::Graphics));
        CHECK(drawn.contains(Id::InternalResolution));
        CHECK(drawn.contains(Id::DynamicResolution));
        CHECK(!drawn.contains(Id::TextureFilter));
        own.has_texture_filter = true;
        CHECK(Drawn(Game(own), SettingsView(SettingsSection::Graphics))
                  .contains(Id::TextureFilter));
        own.has_internal_resolution = false; // the filter alone keeps Graphics
        CHECK(SectionShown(SettingsSection::Graphics, Game(own)));
    }
    // Black Frame Insertion brings its rows and Graphics back.
    map.has_bfi = true;
    CHECK(RowApplies(Id::MotionClarityNormal, map));
    CHECK(SectionShown(SettingsSection::Graphics, Game(map)));
}

TEST_CASE("Core rows: the menu draws what the table says", "[frame_xr][tabmenu]") {
    for (const CoreCaps& core : OtherConsoles()) {
        INFO("console " << static_cast<int>(core.kind));
        const MenuModel m = Game(core);
        for (const SettingsSection section : {SettingsSection::Console, SettingsSection::General}) {
            for (const Id id : Drawn(m, SettingsView(section))) {
                if (PerGameSetting(id) || kOthersOnly.contains(id)) {
                    INFO("id " << static_cast<int>(id));
                    CHECK(RowApplies(id, core));
                    CHECK(SectionOf(id) == section);
                }
            }
        }
        const auto general = Drawn(m, SettingsView(SettingsSection::General));
        CHECK(general.contains(Id::Background));
        CHECK(!general.contains(Id::FaceButtons)); // on the Controls tab
        CHECK(general.contains(Id::Autosave) == kAltAutosave);
        const auto console = Drawn(m, SettingsView(SettingsSection::Console));
        CHECK(console.contains(Id::ImportSave));
        CHECK(console.contains(Id::DsMicBlow) == core.has_mic_blow);
        CHECK(console.contains(Id::DsConsoleMode) == core.has_dsi_mode);
        CHECK(SectionShown(SettingsSection::Console, m));
        CHECK(SectionShown(SettingsSection::General, m));
        CHECK(SectionShown(SettingsSection::Graphics, m)); // Shader is every console's
        CHECK(!SectionShown(SettingsSection::Immersive, m));
        CHECK(general.contains(Id::SettingsSection));
        {
            // without the chrome every game view has: tab buttons and the scope switch
            auto rows = Drawn(m, SettingsView(SettingsSection::Graphics));
            for (const Id chrome : {Id::TabButton, Id::Scope, Id::ScopeMore, Id::Scrollbar,
                                    Id::SlotsBack}) {
                rows.erase(chrome);
            }
            std::set<Id> want{Id::SettingsSection, Id::OptimizePreset, Id::SuperResolution,
                              Id::FrameGen, Id::Shader, Id::ColorCorrection,
                              Id::PictureSettings, Id::PerformanceSettings};
            if (core.has_internal_resolution) {
                want.insert({Id::InternalResolution, Id::TextureFilter});
            }
            if (core.kind == CoreCaps::ForGB().kind) {
                want.insert(Id::GbPalette);
            }
            CHECK(rows == want);
        }
        // It opens on Console when the console changed to one that has it
        for (const SettingsSection before : kSectionOrder) {
            CHECK(OpeningSection(before, m, true) == SettingsSection::Console);
            CHECK(OpeningSection(before, m, false) ==
                  (SectionShown(before, m) ? before : SettingsSection::General));
        }
        CHECK(!TabApplies(Tab::Homebrew, core));
        CHECK(TabApplies(Tab::Mods, core) == core.has_alt_cheats);
        MenuView position;
        position.tab = Tab::Position;
        const auto placed = Drawn(m, position);
        CHECK(placed.contains(Id::DsScreenRotation) == core.has_screen_rotation);
        CHECK(placed.contains(Id::SwapScreens) == core.screens.has_bottom);
        CHECK(!placed.contains(Id::ScreenShape));
        // Load State has no Autosave card
        MenuModel off = m;
        off.autosave = false;
        MenuView load;
        load.page = Page::LoadSlots;
        CHECK(Drawn(off, load).contains(Id::AutosaveSettings) == kAltAutosave);
        CHECK(Drawn(off, load).contains(Id::SlotsBack));
    }
    // The 3DS keeps its sections and the card.
    const MenuModel ds3 = Game(CoreCaps::ForN3DS());
    CHECK(OpeningSection(SettingsSection::Console, ds3, true) == SettingsSection::General);
    CHECK(OpeningSection(SettingsSection::Graphics, ds3, true) == SettingsSection::Graphics);
    CHECK(Drawn(ds3, SettingsView(SettingsSection::General)).contains(Id::SettingsSection));
    CHECK(Drawn(ds3, SettingsView(SettingsSection::Graphics)).contains(Id::InternalResolution));
    MenuView load;
    load.page = Page::LoadSlots;
    CHECK(Drawn(ds3, load).contains(Id::AutosaveSettings));
}

TEST_CASE("Core rows: a section's target keeps its own value", "[frame_xr][tabmenu]") {
    CoreCaps core = CoreCaps::ForNDS();
    core.has_bfi = true; // Console, General and Graphics
    const MenuModel m = Game(core);
    Kit kit{1.0f};
    frame_xr::ui::Canvas canvas;
    TabMenu menu;
    canvas.Init(static_cast<int>(kPanelW), static_cast<int>(kPanelH));
    kit.Begin(canvas);
    menu.Draw(kit, m, SettingsView(SettingsSection::Graphics));
    std::vector<int> sections;
    for (const auto& h : menu.Hits()) {
        if (h.t.id == Id::SettingsSection) {
            sections.push_back(h.t.index);
        }
    }
    CHECK(sections == std::vector<int>{static_cast<int>(SettingsSection::Console), // first
                                       static_cast<int>(SettingsSection::General),
                                       static_cast<int>(SettingsSection::Graphics)});
}

namespace {
std::vector<Id> General(bool saves = kAltAutosave) {
    std::vector<Id> ids{Id::Background, Id::WindowScale, Id::FastForwardSpeed,
                        Id::FastForwardAudio, Id::MenuPausesGame, Id::MenuSounds};
    if (saves) {
        ids.insert(ids.end(),
                   {Id::SavesHeader, Id::Autosave, Id::AutosaveEvery, Id::AutosaveKeep});
    }
    ids.insert(ids.end(), {Id::MoreSettings, Id::HelpHeader, Id::ReportProblem, Id::AboutApp});
    return ids;
}

/// The Controls tab's own rows, by section, each row's Id found as it is drawn.
std::set<Id> ControlsRows(const MenuModel& m, ControlsSection section) {
    MenuView v;
    v.tab = Tab::Controls;
    v.controls_section = section;
    std::set<Id> ids = Drawn(m, v);
    for (const Id id : {Id::TabButton, Id::Scope, Id::ScopeMore, Id::ControlsSection,
                        Id::ControlsPage, Id::EditControls, Id::Scrollbar, Id::None}) {
        ids.erase(id);
    }
    return ids;
}
const std::set<Id> kButtons{Id::FaceButtons, Id::ShowControllers, Id::ControllersInFront};
const std::set<Id> kPointing{Id::TouchpadTouch, Id::PointerDot, Id::BottomScreenReticle, Id::ReticleSpeed,
                             Id::ReticleAtEdge, Id::ReticleCenter,       Id::ReticleStick};
} // namespace

TEST_CASE("Sections: a 3DS game's rows, in order", "[frame_xr][tabmenu]") {
    MenuModel m = Game(CoreCaps::ForN3DS());
    m.immersive_mode = 2;
    m.motion_clarity_immersive = m.motion_clarity_normal = true;
    m.bottom_screen_reticle = 2;
    m.scale_mode = 0;
    CHECK(RowIds(Tab::Settings, m, SettingsSection::Console).empty());
    CHECK(RowIds(Tab::Settings, m, SettingsSection::General) == General(true));
    CHECK(RowIds(Tab::Settings, m, SettingsSection::Graphics) ==
          std::vector<Id>{Id::InternalResolution, Id::DynamicResolution,
                          Id::TextureFilter, Id::OptimizePreset, Id::SuperResolution, Id::FrameGen,
                          Id::FoveatedRendering, Id::Shader, Id::AsyncShaders,
                          Id::AccurateImageCopies, Id::EvenFramePacing, Id::New3dsClock,
                          Id::ExperimentalHeader, Id::Synthetic3d, Id::Depth3d,
                          Id::HudDepth, Id::Convergence, Id::CameraZoom, Id::SeeThroughSky,
                          Id::MotionClarityNormal, Id::MatchBottomNormal});
    const std::vector<Id> immersive{
        Id::ImmersiveMode,  Id::FillView,      Id::WorldScale,         Id::FollowScreen,
        Id::ScaleMode,      Id::ScaleX,        Id::ScaleY,             Id::MarginX,
        Id::MarginY,        Id::CameraPullback, Id::GameFov,           Id::MatchCamera,
        Id::ExperimentalHeader,
        Id::ScreenAsPanel,  Id::HudSpacingX,   Id::HudSpacingY,        Id::MotionClarity,
        Id::MatchBottom};
    CHECK(RowIds(Tab::Settings, m, SettingsSection::Immersive) == immersive);
    // 3D Depth right under 3D Conversion; Window Parallax (HoloWindow) under them while it is
    // Z-Buffer 3D or Geometry 3D
    for (const int conversion : {0, 1, 2}) {
        MenuModel c = m;
        c.synthetic_3d = conversion;
        const auto graphics = RowIds(Tab::Settings, c, SettingsSection::Graphics);
        const auto at = std::find(graphics.begin(), graphics.end(), Id::Synthetic3d);
        REQUIRE(at != graphics.end());
        REQUIRE(std::distance(at, graphics.end()) > 2);
        CHECK(*std::next(at) == Id::Depth3d);
        CHECK((*std::next(at, 2) == Id::HoloWindow) == (conversion != 0));
    }
    CHECK(ControlsRows(m, ControlsSection::Buttons) == kButtons);
    CHECK(ControlsRows(m, ControlsSection::Pointing) == kPointing);
    CHECK(ControlsRows(m, ControlsSection::Motion) ==
          std::set<Id>{Id::MotionControls, Id::GyroAim, Id::GyroSensitivity});
    // Kid Icarus: Uprising: Angel's Aim's own rows are on its page only (angels_aim_page.cpp);
    // in its mode Immersive links to it, right under Immersive Mode.
    m.mods.angels_aim.shown = m.mods.angels_aim.mapped = true;
    m.gyro_aim = 2;
    CHECK(RowIds(Tab::Settings, m, SettingsSection::Immersive) == immersive);
    const std::vector<Id> aiming = ControlsAimingRows(m);
    std::set<Id> motion{aiming.begin(), aiming.end()};
    motion.insert(Id::MotionControls);
    std::set<Id> drawn = ControlsRows(m, ControlsSection::Motion);
    drawn.erase(Id::CalibrateAimReset);
    CHECK(drawn == motion);
    CHECK(motion.contains(Id::LaserSight));
    CHECK(!motion.contains(Id::WeaponInHand));
    CHECK(ControlsRows(m, ControlsSection::Buttons) == kButtons);
    CHECK(ControlsRows(m, ControlsSection::Pointing) == kPointing);
    m.immersive_mode = 4;
    for (const int hud : {0, 1}) { // the game's own, In View
        m.kiu_hud = hud;
        std::vector<Id> angels;
        angels.reserve(immersive.size() + 1);
        angels.push_back(immersive.front());
        angels.push_back(Id::AngelsAimLink);
        angels.insert(angels.end(), immersive.begin() + 1, immersive.end());
        if (hud == 1) { // HUD Spacing has nothing to move
            std::erase(angels, Id::HudSpacingX);
            std::erase(angels, Id::HudSpacingY);
        }
        CHECK(RowIds(Tab::Settings, m, SettingsSection::Immersive) == angels);
    }
}

TEST_CASE("Sections: a DS, a Game Boy Advance and a Game Boy game's rows, in order",
          "[frame_xr][tabmenu]") {
    const MenuModel ds = Game(CoreCaps::ForNDS());
    CHECK(RowIds(Tab::Settings, ds, SettingsSection::Console) ==
          std::vector<Id>{Id::DsMicBlow, Id::DsLidToggle, Id::DsTouchEnabled, Id::DsPrimaryScreen,
                          Id::DsConsoleMode, Id::ImportSave});
    const MenuModel gba = Game(CoreCaps::ForGBA());
    CHECK(RowIds(Tab::Settings, gba, SettingsSection::Console) ==
          std::vector<Id>{Id::GbaSolarLevel, Id::ImportSave});
    const MenuModel gb = Game(CoreCaps::ForGB());
    CHECK(RowIds(Tab::Settings, gb, SettingsSection::Console) == std::vector<Id>{Id::ImportSave});
    for (const MenuModel& m : {ds, gba, gb}) {
        INFO("console " << static_cast<int>(m.core.kind));
        CHECK(RowIds(Tab::Settings, m, SettingsSection::General) == General());
        // Neither section is there for the header's sake alone
        // Shader on every console; GB Palette on Game Boy games
        std::vector<Id> graphics;
        if (m.core.has_internal_resolution) {
            graphics = {Id::InternalResolution, Id::TextureFilter};
        }
        graphics.insert(graphics.end(), {Id::OptimizePreset, Id::SuperResolution, Id::FrameGen});
        graphics.push_back(Id::Shader);
        if (m.core.kind == CoreCaps::ForGB().kind) {
            graphics.push_back(Id::GbPalette);
        }
        graphics.push_back(Id::ColorCorrection);
        CHECK(RowIds(Tab::Settings, m, SettingsSection::Graphics) == graphics);
        CHECK(RowIds(Tab::Settings, m, SettingsSection::Immersive).empty());
        CHECK(ControlsRows(m, ControlsSection::Buttons) == kButtons);
        // A section the console does not have is drawn as Buttons
        CHECK(ControlsRows(m, ControlsSection::Motion) == kButtons);
        CHECK(!ControlsSectionShown(ControlsSection::Motion, m.core));
        CHECK(ControlsSectionShown(ControlsSection::Buttons, m.core));
        CHECK(ControlsSectionShown(ControlsSection::Pointing, m.core) == m.core.has_touch);
    }
    MenuModel reticle = ds;
    reticle.bottom_screen_reticle = 1;
    CHECK(ControlsRows(reticle, ControlsSection::Pointing) == kPointing);
    CHECK(!ControlsSectionShown(ControlsSection::Count, CoreCaps::ForN3DS()));
}

TEST_CASE("Sections: what links to a row goes to it", "[frame_xr][tabmenu]") {
    // Load State's Autosave: Off, Settings: the Saves group's own header, in every console
    for (const CoreCaps& core : {CoreCaps::ForN3DS(), CoreCaps::ForNDS(), CoreCaps::ForGBA(),
                                 CoreCaps::ForGB()}) {
        const MenuModel m = Game(core);
        const auto rows = RowIds(Tab::Settings, m, SettingsSection::General);
        const int before = RowsBefore(Id::SavesHeader, SettingsSection::General, m);
        REQUIRE(before < static_cast<int>(rows.size()));
        CHECK(rows[static_cast<std::size_t>(before)] == Id::SavesHeader);
        CHECK(before == 6); // AzaharVR: Menu Pauses Game and Menu Sounds before it
        Kit kit{1.0f};
        frame_xr::ui::Canvas canvas;
        TabMenu menu;
        canvas.Init(static_cast<int>(kPanelW), static_cast<int>(kPanelH));
        kit.Begin(canvas);
        MenuView v = SettingsView(SettingsSection::General);
        v.scroll[static_cast<std::size_t>(Tab::Settings)] = static_cast<float>(before) * kRowH;
        menu.Draw(kit, m, v);
        std::set<Id> shown;
        for (const auto& h : menu.Hits()) {
            shown.insert(h.t.id);
        }
        CHECK(shown.contains(Id::Autosave));
        CHECK(shown.contains(Id::AutosaveKeep));
    }
    // Angel's Aim's Aiming Settings: the Motion section, Aiming at the top of the list
    MenuModel m = Game(CoreCaps::ForN3DS());
    m.mods.angels_aim.shown = true;
    m.gyro_aim = 2;
    m.recoil = m.weapon_in_hand = true;
    Kit kit{1.0f};
    frame_xr::ui::Canvas canvas;
    TabMenu menu;
    canvas.Init(static_cast<int>(kPanelW), static_cast<int>(kPanelH));
    MenuView v;
    v.tab = Tab::Controls;
    kit.Begin(canvas);
    menu.Draw(kit, m, v);
    CHECK(!menu.Layout().controls); // Buttons: no scroll to take from it
    v.controls_section = ControlsSection::Motion;
    kit.Begin(canvas);
    menu.Draw(kit, m, v);
    REQUIRE(menu.Layout().controls);
    v.scroll[static_cast<std::size_t>(Tab::Controls)] = menu.Layout().aiming_scroll;
    kit.Begin(canvas);
    menu.Draw(kit, m, v);
    bool aiming = false, motion = false;
    for (const auto& h : menu.Hits()) {
        if (h.t.id == Id::GyroAim && h.t.index == kLabelIndex) {
            aiming = h.r.y0 <= menu.Layout().bar.list.y0 + 8.0f;
        }
        motion |= h.t.id == Id::MotionControls;
    }
    CHECK(aiming);
    CHECK(!motion);
}

TEST_CASE("Sections: the scope's count follows the rows", "[frame_xr][tabmenu][scope]") {
    MenuModel m = Game(CoreCaps::ForN3DS());
    for (int i = 0; i < kIdCount; i++) {
        m.game_value[static_cast<std::size_t>(i)] = PerGameSetting(static_cast<Id>(i));
    }
    m.immersive_mode = 2;
    m.motion_clarity_immersive = m.motion_clarity_normal = true;
    m.scale_mode = 0;
    CHECK(GameValueRows(m, Tab::Position) ==
          std::vector<Id>{Id::ScreenLayout, Id::ScreenGap, Id::SecondaryScreenSize,
                          Id::HideBottomScreen, Id::FreeScreenPosition, Id::LockToHead, Id::ScreenShape,
                          Id::ScreenCurve});
    CHECK(GameValueRows(m, Tab::Settings, SettingsSection::General) ==
          std::vector<Id>{Id::Background, Id::FastForwardAudio, Id::Autosave,
                          Id::AutosaveEvery, Id::AutosaveKeep});
    const auto controls = GameValueRows(m, Tab::Controls);
    for (const Id id : {Id::ShowControllers, Id::ControllersInFront, Id::MotionControls,
                        Id::TouchpadTouch, Id::GyroAim}) {
        INFO(LabelFor(id));
        CHECK(std::count(controls.begin(), controls.end(), id) == 1);
    }
    CHECK(std::count(controls.begin(), controls.end(), Id::FaceButtons) == 0); // global
    // DS: the Console section's own, and no row of Motion's
    m.core = CoreCaps::ForNDS();
    for (const Id id : GameValueRows(m, Tab::Controls)) {
        CHECK(id != Id::MotionControls);
        CHECK(id != Id::GyroAim);
    }
    CHECK(GameValueRows(m, Tab::Settings, SettingsSection::Console) ==
          std::vector<Id>{Id::DsTouchEnabled, Id::DsPrimaryScreen, Id::DsConsoleMode});
}

TEST_CASE("Core rows: Use Global Values counts only the console's rows", "[frame_xr][tabmenu]") {
    MenuModel m = Game(CoreCaps::ForNDS());
    for (int i = 0; i < kIdCount; i++) {
        m.game_value[static_cast<std::size_t>(i)] = PerGameSetting(static_cast<Id>(i));
    }
    for (const Tab tab : {Tab::Settings, Tab::Position, Tab::Controls}) {
        for (const Id id : GameValueRows(m, tab)) {
            INFO("id " << static_cast<int>(id));
            CHECK(RowApplies(id, m.core));
        }
    }
    CHECK(GameValueRows(m, Tab::Position) ==
          std::vector<Id>{Id::ScreenLayout, Id::DsScreenRotation, Id::ScreenGap,
                          Id::SecondaryScreenSize, Id::HideBottomScreen,
                          Id::FreeScreenPosition, Id::LockToHead, Id::ScreenCurve});
}

TEST_CASE("Core rows: the text", "[frame_xr][tabmenu]") {
    CHECK(OptionsFor(Id::DsConsoleMode) == std::vector<std::string>{"Automatic", "DS", "DSi"});
    const CoreCaps n3ds = CoreCaps::ForN3DS();
    for (int i = 0; i < kIdCount; i++) {
        const Id id = static_cast<Id>(i);
        CHECK(ExplainFor(id, n3ds) == ExplainFor(id));
    }
    for (const CoreCaps& core : OtherConsoles()) {
        for (const Id id : Table(core)) {
            const std::string text = ExplainFor(id, core);
            INFO(text);
            CHECK(text.find("3DS") == std::string::npos);
        }
    }
    for (const Id id : kOthersOnly) {
        CHECK(ExplainFor(id).find("ottom") == std::string::npos);
    }
}

TEST_CASE("DS settings: degrees and consoles", "[frame_xr]") {
    using namespace Common::AltCore;
    CHECK(RotationDegrees(0) == 0);
    CHECK(RotationDegrees(1) == 90);
    CHECK(RotationDegrees(2) == 270);
    CHECK(RotationDegrees(3) == 0);
    CHECK(TouchEnabled(CoreCaps::ForN3DS(), false)); // the DS's switch is not the 3DS's
    CHECK(!TouchEnabled(CoreCaps::ForNDS(), false));
    CHECK(TouchEnabled(CoreCaps::ForNDS(), true));
    CHECK(!TouchEnabled(CoreCaps::ForGBA(), true));
    CoreCaps touch = CoreCaps::ForGBA();
    touch.has_touch = true;
    CHECK(TouchEnabled(touch, false)); // the DS's switch is not a GBA game's
}

// GBA and Game Boy games: Second Screen and Allow Game Editing, by what the game has.
TEST_CASE("Core rows: Second Screen and Allow Game Editing", "[frame_xr][tabmenu]") {
    using Common::AltCore::SecondScreenBit;
    const std::set<Id> both{Id::SecondScreen, Id::AllowGameEditing};
    const auto has = [](const CoreCaps& core, Id id) { return Table(core).contains(id); };
    // The capabilities default to none: no row, whatever the console
    for (const CoreCaps& core : {CoreCaps::ForGBA(), CoreCaps::ForGB(), CoreCaps::ForNDS(),
                                 CoreCaps::ForNDS(true), CoreCaps::ForN3DS()}) {
        CHECK(core.second_screen_choices == 0u);
        CHECK(!core.can_edit_game);
        CHECK(!has(core, Id::SecondScreen));
        CHECK(!has(core, Id::AllowGameEditing));
    }
    const uint32_t kPoke = SecondScreenBit(0), kGbaDs = SecondScreenBit(1), kOff = SecondScreenBit(2);
    for (CoreCaps core : {CoreCaps::ForGBA(), CoreCaps::ForGB()}) {
        // A choice alone is no choice: hidden; two or three show the row
        for (const uint32_t mask : {kPoke, kOff, kPoke | kGbaDs, kPoke | kOff, kGbaDs | kOff,
                                    kPoke | kGbaDs | kOff}) {
            core.second_screen_choices = mask;
            INFO("mask " << mask);
            CHECK(has(core, Id::SecondScreen) == (mask != kPoke && mask != kOff));
            CHECK(has(core, Id::CoreHeader));
        }
        core.second_screen_choices = 0;
        core.can_edit_game = true;
        CHECK(has(core, Id::AllowGameEditing));
        CHECK(!has(core, Id::SecondScreen));
    }
    // Only the Console section's rows follow; a game with neither has just what it had
    CoreCaps gb = CoreCaps::ForGB();
    CHECK(Table(gb) == Expected(With(kPicture, kGbColour)));
    gb.second_screen_choices = kPoke | kOff;
    gb.can_edit_game = true;
    CHECK(Table(gb) == Expected(With(With(kPicture, kGbColour), both)));
    // Another console's capabilities never bring them: the 3DS has neither row
    CoreCaps n3ds = CoreCaps::ForN3DS();
    n3ds.second_screen_choices = kPoke | kOff;
    n3ds.can_edit_game = true;
    CHECK(!has(n3ds, Id::SecondScreen));
    CHECK(!has(n3ds, Id::AllowGameEditing));
    // Drawn in the Console section
    CoreCaps gba = CoreCaps::ForGBA();
    gba.second_screen_choices = kPoke | kGbaDs | kOff;
    gba.can_edit_game = true;
    const auto drawn = Drawn(Game(gba), SettingsView(SettingsSection::Console));
    CHECK(drawn.contains(Id::SecondScreen));
    CHECK(drawn.contains(Id::AllowGameEditing));
    gba.second_screen_choices = kOff;
    gba.can_edit_game = false;
    const auto none = Drawn(Game(gba), SettingsView(SettingsSection::Console));
    CHECK(!none.contains(Id::SecondScreen));
    CHECK(!none.contains(Id::AllowGameEditing));
    // The options: the game's own, in order; the row's index counts them
    CHECK(OptionsFor(Id::SecondScreen) == std::vector<std::string>{"PokeDaisy", "GBA DS", "Off"});
    gba.second_screen_choices = kPoke | kGbaDs | kOff;
    CHECK(SecondScreenOptions(gba) == OptionsFor(Id::SecondScreen));
    gba.second_screen_choices = kPoke | kOff;
    CHECK(SecondScreenOptions(gba) == std::vector<std::string>{"PokeDaisy", "Off"});
    CHECK(SecondScreenValue(gba, 1) == 2);
    CHECK(SecondScreenIndex(gba, 2) == 1);
    CHECK(SecondScreenIndex(gba, 1) == 0); // GBA DS not there: the first it has, as ChooseDriver
    gba.second_screen_choices = kGbaDs | kOff;
    CHECK(SecondScreenIndex(gba, 0) == 0);
    CHECK(SecondScreenValue(gba, 0) == 1);
    CHECK(LabelFor(Id::SecondScreen) == "Second Screen");
    CHECK(LabelFor(Id::AllowGameEditing) == "Allow Game Editing");
    CHECK(PerGameSetting(Id::SecondScreen));
    CHECK(PerGameSetting(Id::AllowGameEditing));
}

// The options of what draws the Secondary Screen: those of the driver that runs.
TEST_CASE("Core rows: the Secondary Screen driver's options", "[frame_xr][tabmenu]") {
    using Common::AltCore::DriverName;
    using Common::AltCore::DriverOption;
    CHECK(OptionOf(Id::RotatePages) == DriverOption::RotatePages);
    CHECK(OptionOf(Id::AutoRun) == DriverOption::AutoRun);
    CHECK(OptionOf(Id::PokeHud) == DriverOption::Hud);
    CHECK(OptionOf(Id::BattleStyle) == DriverOption::BattleGen5);
    CHECK(OptionOf(Id::QuickMenuStyle) == DriverOption::QuickGrid);
    CHECK(!OptionOf(Id::AllowGameEditing));
    CHECK(!OptionOf(Id::Count));

    CoreCaps gba = CoreCaps::ForGBA();
    const std::set<Id> before = Table(gba);
    gba.driver = DriverName::GbaDs; // one with nothing to set
    CHECK(Table(gba) == before);
    gba.driver_options = DriverOptionBit(DriverOption::RotatePages) |
                         DriverOptionBit(DriverOption::TurnPage) |
                         DriverOptionBit(DriverOption::MapRefresh);
    CHECK(Table(gba) ==
          With(before, {Id::GbaDsHeader, Id::RotatePages, Id::TurnPage, Id::MapRefresh}));
    auto drawn = Drawn(Game(gba), SettingsView(SettingsSection::Console));
    CHECK(drawn.contains(Id::RotatePages));
    CHECK(drawn.contains(Id::TurnPage));
    CHECK(drawn.contains(Id::MapRefresh));
    CHECK(!drawn.contains(Id::PokeHud));

    CoreCaps poke = CoreCaps::ForGBA();
    poke.driver = DriverName::PokeDaisy;
    poke.driver_options =
        DriverOptionBit(DriverOption::AutoRun) | DriverOptionBit(DriverOption::Hud);
    CHECK(Table(poke) ==
          With(before, {Id::PokeDaisyHeader, Id::PokeHudUpscaling, Id::AutoRun, Id::PokeHud}));
    // What edits the game: greyed until Allow Game Editing is on
    MenuModel m = Game(poke);
    drawn = Drawn(m, SettingsView(SettingsSection::Console));
    CHECK(drawn.contains(Id::PokeHud));
    CHECK(!Pressable(m, SettingsView(SettingsSection::Console), Id::AutoRun));
    CHECK(Pressable(m, SettingsView(SettingsSection::Console), Id::PokeHud));
    m.gba_allow_editing = true;
    CHECK(Pressable(m, SettingsView(SettingsSection::Console), Id::AutoRun));
    CHECK(!ExplainLock(Lock::EditingOff).empty());

    CoreCaps n3ds = CoreCaps::ForN3DS(); // never a 3DS game's
    n3ds.driver = DriverName::PokeDaisy;
    n3ds.driver_options = ~0u;
    CHECK(Table(n3ds) == Table(CoreCaps::ForN3DS()));

    CHECK(OptionsFor(Id::MapRefresh).size() == std::size(Common::AltCore::kMapRefreshFrames));
    for (int i = 0; i < static_cast<int>(DriverOption::Count); i++) {
        const Id id = static_cast<Id>(static_cast<int>(Id::RotatePages) + i);
        INFO("option " << i);
        CHECK(!LabelFor(id).empty());
        CHECK(!ExplainFor(id).empty());
        CHECK(PerGameSetting(id) == (id == Id::RotatePages || id == Id::MapRefresh));
    }
}

TEST_CASE("Core rows: Screen Gap", "[frame_xr][tabmenu]") {
    MenuView position;
    position.tab = Tab::Position;
    for (const CoreCaps& core : {CoreCaps::ForN3DS(), CoreCaps::ForNDS(), CoreCaps::ForGBA()}) {
        INFO("console " << static_cast<int>(core.kind));
        MenuModel m = Game(core);
        CHECK(Drawn(m, position).contains(Id::ScreenGap) == core.screens.has_bottom);
        m.second_free = true; // moved on its own: it no longer follows the main one
        CHECK(!Drawn(m, position).contains(Id::ScreenGap));
    }
    CHECK(PerGameSetting(Id::ScreenGap));
    CHECK(LabelFor(Id::ScreenGap) == "Screen Gap");
    CHECK(SliderFor(Id::ScreenGap).min == 0.0f);
    CHECK(SliderFor(Id::ScreenGap).max == 20.0f);
    // The default is the layout's own place
    CHECK(MenuModel{}.screen_gap == FrameXr::Input::ScreenRig::kScreenGapDefaultDeg);
}

TEST_CASE("Core rows: Layer Depth", "[frame_xr][tabmenu]") {
    for (CoreCaps core : {CoreCaps::ForGBA(), CoreCaps::ForGB(), CoreCaps::ForNDS(),
                          CoreCaps::ForNDS(true), CoreCaps::ForN3DS()}) {
        CHECK(!core.layer_depth);
        CHECK(!RowApplies(Id::LayerDepth, core));
        CHECK(!RowApplies(Id::InvertDepth, core));
        core.layer_depth = true;
        CHECK(RowApplies(Id::LayerDepth, core) == !Is3ds(core));
        CHECK(RowApplies(Id::InvertDepth, core) == !Is3ds(core));
    }
    CoreCaps gba = CoreCaps::ForGBA();
    CHECK(!Drawn(Game(gba), SettingsView(SettingsSection::Graphics)).contains(Id::LayerDepth));
    gba.layer_depth = true;
    CHECK(Drawn(Game(gba), SettingsView(SettingsSection::Graphics)).contains(Id::LayerDepth));
    // Under the Experimental subheader; a DS game has a Graphics section for it
    CHECK(SectionOf(Id::LayerDepth) == SettingsSection::Graphics);
    CHECK(SectionOf(Id::InvertDepth) == SettingsSection::Graphics);
    CHECK(RowApplies(Id::ExperimentalHeader, gba)); // (a header is no target)
    CoreCaps ds = CoreCaps::ForNDS();
    ds.layer_depth = true;
    CHECK(SectionShown(SettingsSection::Graphics, Game(ds)));
    CHECK(LabelFor(Id::LayerDepth) == "Layer Separation");
    CHECK(ExplainFor(Id::LayerDepth) == "How far apart the layers are. 0 turns it off.");
    CHECK(PerGameSetting(Id::LayerDepth));
    const SliderRange range = SliderFor(Id::LayerDepth);
    CHECK(range.min == 0.0f);
    CHECK(range.max == static_cast<float>(Common::LayerDepth::kMaxLevel));
    CHECK(range.step == 1.0f);
}

TEST_CASE("Core rows: Invert Depth goes with Layer Depth", "[frame_xr][tabmenu]") {
    CHECK(LabelFor(Id::InvertDepth) == "Invert Depth");
    CHECK(PerGameSetting(Id::InvertDepth));
    CHECK(LabelFor(Id::DepthEdges) == "Edge Fill");
    CHECK(PerGameSetting(Id::DepthEdges));
    CHECK(OptionsFor(Id::DepthEdges) ==
          std::vector<std::string>{"Stretch", "Crop", "Overscan", "Black"});
    CHECK(HasOptionTips(Id::DepthEdges));
    for (int i = 0; i < 4; ++i) {
        CHECK(!ExplainOption(Id::DepthEdges, i).empty());
    }
    CHECK(!ExplainFor(Id::DepthEdges).empty());
    for (CoreCaps core : {CoreCaps::ForGBA(), CoreCaps::ForGB(), CoreCaps::ForNDS()}) {
        const auto pressable = [&core](int level, Id id) { // there only with Layer Depth on
            MenuModel m = Game(core);
            m.layer_depth = level;
            return Pressable(m, SettingsView(SettingsSection::Graphics), id);
        };
        CHECK(!pressable(2, Id::InvertDepth));
        CHECK(!pressable(2, Id::DepthEdges));
        core.layer_depth = true;
        CHECK(!pressable(0, Id::InvertDepth));
        CHECK(pressable(1, Id::InvertDepth));
        CHECK(!pressable(0, Id::DepthEdges));
        CHECK(pressable(1, Id::DepthEdges));
    }
}

TEST_CASE("Core rows: Depth On is the DS's, with Layer Depth", "[frame_xr][tabmenu]") {
    CHECK(LabelFor(Id::Ds3dDepth) == "3D Scene Depth");
    CHECK(LabelFor(Id::DepthOn) == "Depth On");
    CHECK(LabelFor(Id::DepthFollows) == "Depth Follows");
    CHECK(DepthOnOptions(false) ==
          std::vector<std::string>{"Both Screens", "DS Top Screen", "DS Bottom Screen"});
    CHECK(DepthOnOptions(true) ==
          std::vector<std::string>{"Both Screens", "Primary Screen", "Secondary Screen"});
    CHECK(OptionsFor(Id::DepthFollows) ==
          std::vector<std::string>{"DS Screens", "Primary & Secondary"});
    CHECK(PerGameSetting(Id::Ds3dDepth));
    CHECK(PerGameSetting(Id::DepthOn));
    CHECK(PerGameSetting(Id::DepthFollows));
    CHECK(SectionOf(Id::Ds3dDepth) == SettingsSection::Graphics);
    CHECK(SectionOf(Id::DepthOn) == SettingsSection::Graphics);
    CHECK(SectionOf(Id::DepthFollows) == SettingsSection::Graphics);
    for (CoreCaps core : {CoreCaps::ForGBA(), CoreCaps::ForGB(), CoreCaps::ForNDS(),
                          CoreCaps::ForNDS(true), CoreCaps::ForN3DS()}) {
        const bool ds = Common::AltCore::IsDs(core.kind);
        core.layer_depth = !Is3ds(core);
        for (const Id id : {Id::Ds3dDepth, Id::DepthOn, Id::DepthFollows}) {
            core.depth_per_screen = false;
            CHECK(!RowApplies(id, core));
            core.depth_per_screen = ds; // as NdsCore says it
            CHECK(RowApplies(id, core) == ds);
            MenuModel m = Game(core);
            m.layer_depth = 0;
            CHECK(!Pressable(m, SettingsView(SettingsSection::Graphics), id));
            m.layer_depth = 1;
            CHECK(Pressable(m, SettingsView(SettingsSection::Graphics), id) == ds);
        }
    }
}

// The notice shown the first time Allow Game Editing is turned on.
TEST_CASE("Core rows: the game editing notice", "[frame_xr][tabmenu]") {
    namespace A = Common::AltCore;
    CHECK(std::string(A::kGameEditingTitle) == "PokeDaisy Edits Your Game");
    CHECK(std::string(A::kGameEditingBody) ==
          "Fly, the PC, items and wild encounters edit your game as you play. "
          "This can corrupt your save. Your save is backed up first.");
    CHECK(std::string(A::kGameEditingConfirm) == "Turn On");
    CHECK(std::string(A::kGameEditingCancel) == "Cancel");
}

TEST_CASE("Core rows: Next-gen 3D placement and Dominant Eye option tips", "[frame_xr][tabmenu]") {
    const auto cap_3ds = CoreCaps::ForN3DS();
    auto cap_ds = CoreCaps::ForNDS(false);
    cap_ds.layer_depth = true;
    cap_ds.depth_per_screen = true;
    auto cap_gba = CoreCaps::ForGBA();
    cap_gba.layer_depth = true;

    // 3DS: 3D Conversion, HUD Depth; never the Diorama's rows, its 3D Debug View or Dominant Eye
    CHECK(RowApplies(Id::Synthetic3d, cap_3ds));
    CHECK(RowApplies(Id::HudDepth, cap_3ds));
    CHECK_FALSE(RowApplies(Id::StereoDebugTint, cap_3ds));
    CHECK_FALSE(RowApplies(Id::StereoStyle, cap_3ds));
    CHECK_FALSE(RowApplies(Id::DominantEye, cap_3ds));
    CHECK_FALSE(RowApplies(Id::DioramaVolume, cap_3ds));
    CHECK_FALSE(RowApplies(Id::DioramaAutoDepth, cap_3ds));

    // DS: 3D Style (Diorama), Dominant Eye, Layer Thickness, Auto Depth, HUD Depth, 3D Debug View
    CHECK_FALSE(RowApplies(Id::Synthetic3d, cap_ds));
    CHECK(RowApplies(Id::StereoStyle, cap_ds));
    CHECK(RowApplies(Id::DominantEye, cap_ds));
    CHECK(RowApplies(Id::DioramaVolume, cap_ds));
    CHECK(RowApplies(Id::DioramaAutoDepth, cap_ds));
    CHECK(RowApplies(Id::HudDepth, cap_ds));
    CHECK(RowApplies(Id::StereoDebugTint, cap_ds));

    // GBA: 3D Style (Diorama), Dominant Eye, Layer Thickness, Auto Depth, 3D Debug View; no 3D
    // Conversion or HUD Depth
    CHECK_FALSE(RowApplies(Id::Synthetic3d, cap_gba));
    CHECK_FALSE(RowApplies(Id::HudDepth, cap_gba));
    CHECK(RowApplies(Id::StereoDebugTint, cap_gba));
    CHECK(RowApplies(Id::StereoStyle, cap_gba));
    CHECK(RowApplies(Id::DioramaVolume, cap_gba));
    CHECK(RowApplies(Id::DioramaAutoDepth, cap_gba));
    CHECK(RowApplies(Id::DominantEye, cap_gba));

    // GB/GBC: Stereo Style, Dominant Eye, Layer Thickness, Auto Depth
    CoreCaps cap_gb = CoreCaps::ForGB();
    cap_gb.layer_depth = true;
    CHECK(RowApplies(Id::StereoStyle, cap_gb));
    CHECK(RowApplies(Id::DominantEye, cap_gb));
    CHECK(RowApplies(Id::DioramaVolume, cap_gb));
    CHECK(RowApplies(Id::DioramaAutoDepth, cap_gb));

    // Progressive disclosure under Graphics -> Experimental (GB/GBA/DS all offer Depth Layers)
    MenuModel m = Game(cap_gba);
    m.layer_depth = 2;
    m.stereo_style = 0; // Flat Stereo
    const auto flat_rows = RowIds(Tab::Settings, m, SettingsSection::Graphics);
    CHECK(std::find(flat_rows.begin(), flat_rows.end(), Id::StereoStyle) != flat_rows.end());
    CHECK(std::find(flat_rows.begin(), flat_rows.end(), Id::DominantEye) != flat_rows.end());
    CHECK(std::find(flat_rows.begin(), flat_rows.end(), Id::DepthEdges) != flat_rows.end());
    CHECK(std::find(flat_rows.begin(), flat_rows.end(), Id::DioramaVolume) == flat_rows.end());

    m.stereo_style = 1; // Depth Layers
    const auto diorama_rows = RowIds(Tab::Settings, m, SettingsSection::Graphics);
    CHECK(std::find(diorama_rows.begin(), diorama_rows.end(), Id::DioramaVolume) !=
          diorama_rows.end());
    CHECK(std::find(diorama_rows.begin(), diorama_rows.end(), Id::DioramaAutoDepth) !=
          diorama_rows.end());
    CHECK(std::find(diorama_rows.begin(), diorama_rows.end(), Id::DioramaShadows) !=
          diorama_rows.end());
    CHECK(std::find(flat_rows.begin(), flat_rows.end(), Id::DioramaShadows) == flat_rows.end());
    CHECK(std::find(diorama_rows.begin(), diorama_rows.end(), Id::DominantEye) ==
          diorama_rows.end());
    CHECK(std::find(diorama_rows.begin(), diorama_rows.end(), Id::DepthEdges) ==
          diorama_rows.end());
    // 3D Convergence moves Flat Stereo's two pictures; Depth Layers is drawn in 3D
    CHECK(std::find(flat_rows.begin(), flat_rows.end(), Id::Convergence) != flat_rows.end());
    CHECK(std::find(diorama_rows.begin(), diorama_rows.end(), Id::Convergence) ==
          diorama_rows.end());

    // A DS game above 1x: its hardware renderer gives Depth Layers nothing, so Flat Stereo stays
    const auto style_lock = [](const MenuModel& model) { return StereoStyleLock(model); };
    MenuModel ds = Game(cap_ds);
    ds.layer_depth = 2;
    ds.stereo_style = 0;
    ds.internal_resolution = 3;
    CHECK(style_lock(ds) == Lock::DioramaAt1x);
    CHECK(!ExplainLock(Lock::DioramaAt1x).empty());
    ds.internal_resolution = 1;
    CHECK(style_lock(ds) == Lock::None);
    ds.internal_resolution = 3;
    ds.stereo_style = 1; // chosen before: free, to go back
    CHECK(style_lock(ds) == Lock::None);
    m.stereo_style = 0; // GBA: never
    m.internal_resolution = 4;
    CHECK(style_lock(m) == Lock::None);

    // Dominant Eye defaults to Both Eyes (0), which has a tooltip of its own; Left and Right
    // show the row's (the owner's texts, 2026-12-08)
    CHECK(MenuModel{}.dominant_eye == 0);
    CHECK(OptionsFor(Id::DominantEye) == std::vector<std::string>{"Both Eyes", "Left", "Right"});
    CHECK(HasOptionTips(Id::DominantEye));
    CHECK(ExplainOption(Id::DominantEye, 0) == "Both eyes shift a little.");
    CHECK(ExplainOption(Id::DominantEye, 1).empty());
    CHECK(ExplainOption(Id::DominantEye, 2).empty());
    CHECK(ExplainFor(Id::DominantEye) == "Which eye sees the picture unshifted.");
}

TEST_CASE("Core rows: Texture Filter's choices for GB and GBA", "[frame_xr][tabmenu]") {
    const CoreCaps n3ds{};
    for (const CoreCaps& c : {CoreCaps::ForGBA(), CoreCaps::ForGB()}) {
        CHECK(TextureFilterOptions(c) == std::vector<std::string>{"None", "xBRZ", "MMPX"});
        CHECK(TextureFiltersFor(c) == std::vector<int>{0, 4, 5});
    }
    CHECK(TextureFilterOptions(n3ds) == OptionsFor(Id::TextureFilter));
}
