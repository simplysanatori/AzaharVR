// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <array>
#include <cmath>
#include <map>
#include <utility>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "frame_xr/immersive_layout.h"
#include "frame_xr/kiu_first_person.h"
#include "frame_xr/kiu_ui.h"
#include "video_core/kiu_hud.h"

using namespace FrameXr::Kiu;

namespace {
/// The game's memory as the hooks read it: a word not set is not mapped.
struct Memory {
    std::map<uint32_t, uint32_t> words;
    bool Read32(uint32_t addr, uint32_t& value) const {
        const auto it = words.find(addr);
        if (it == words.end()) {
            return false;
        }
        value = it->second;
        return true;
    }
};
constexpr uint32_t kCtx = 0x14155330;
/// A battle in play: the HUD shown, nothing said, not paused.
Memory Battle() {
    Memory m;
    m.words = {{Ui::kBattleUi + Ui::kContext, kCtx}, {kCtx + Ui::kWide, 400},
               {kCtx + Ui::kHigh, 240},              {kCtx + Ui::kPage, 0},
               {kCtx + Ui::kPause, 0},               {kCtx + Ui::kMessage, 0},
               {kCtx + Ui::kMessage + 4, 0},         {kCtx + Ui::kFlags, 1},
               {kCtx + Ui::kVertexBase, 0x24155000}, {kCtx + Ui::kIndexOffset, 0x12C00},
               {kCtx + Ui::kBuffer, 0x14155000}};
    return m;
}
} // namespace

TEST_CASE("Kid Icarus UI: the code that names the fields", "[frame_xr][kiu1s]") {
    Memory eur, usa;
    for (const auto& c : Ui::kCodeEur) {
        eur.words[c.addr] = c.word;
    }
    for (const auto& c : Ui::kCodeUsaRev1) {
        usa.words[c.addr] = c.word;
    }
    CHECK(Ui::CodeMatches(eur, false));
    CHECK(Ui::CodeMatches(usa, true));
    CHECK_FALSE(Ui::CodeMatches(eur, true));
    CHECK_FALSE(Ui::CodeMatches(usa, false));
    eur.words[Ui::kCodeEur[7].addr] = 0x10101;
    CHECK_FALSE(Ui::CodeMatches(eur, false));
    for (std::size_t i = 0; i < Ui::kCodeEur.size(); ++i) {
        CHECK(Ui::kCodeEur[i].word == Ui::kCodeUsaRev1[i].word); // the same instructions
        CHECK(Ui::kCodeEur[i].addr != Ui::kCodeUsaRev1[i].addr);
    }
}

TEST_CASE("Kid Icarus UI: what the battle UI shows", "[frame_xr][kiu1s]") {
    Memory m = Battle();
    Ui::State s = Ui::Read(m);
    CHECK(s.known);
    CHECK(s.shown);
    CHECK_FALSE(s.page);
    CHECK_FALSE(s.paused);
    CHECK_FALSE(s.talk);
    CHECK(s.context == kCtx);
    CHECK(s.vertex_base == 0x24155000);
    CHECK(s.index_offset == 0x12C00);
    CHECK(s.quads == 400);

    SECTION("a page instead of the HUD: the results' flag, and the other pages' two") {
        m.words[kCtx + Ui::kPage] = 3;
        CHECK(Ui::Read(m).page);
        m.words[kCtx + Ui::kPage] = 2; // its layout bit alone
        CHECK_FALSE(Ui::Read(m).page);
        for (const uint32_t bit : {0x10000u, 0x100u}) {
            m.words[kCtx + Ui::kFlags] = 1 | bit;
            CHECK(Ui::Read(m).page);
        }
        m.words[kCtx + Ui::kFlags] = 0x10100; // the pass draws nothing
        CHECK_FALSE(Ui::Read(m).page);
    }
    SECTION("the pause screen: either of its two bits") {
        for (const uint32_t bit : {1u, 0x800u}) {
            m.words[kCtx + Ui::kPause] = bit;
            CHECK(Ui::Read(m).paused);
        }
        m.words[kCtx + Ui::kPause] = 0x40000000;
        CHECK_FALSE(Ui::Read(m).paused);
    }
    SECTION("the talk and its screen") {
        m.words[kCtx + Ui::kMessage + 4] = 0x14100000;
        m.words[kCtx + Ui::kMessage] = 0x01000101;
        CHECK(Ui::Read(m).talk);
        CHECK(Ui::Read(m).talk_below);
        m.words[kCtx + Ui::kMessage] = 0x00000101;
        CHECK(Ui::Read(m).talk);
        CHECK_FALSE(Ui::Read(m).talk_below);
        m.words[kCtx + Ui::kMessage] = 0x01000001;
        CHECK_FALSE(Ui::Read(m).talk);
    }
    SECTION("the talk's pictures: the portraits, or an illustration") {
        constexpr uint32_t kUi = kCtx + Ui::kBottom, kPortraits = 0x14200000;
        CHECK_FALSE(Ui::Read(m).pictures); // not there
        m.words[kUi] = 0;
        m.words[kUi + Ui::kPortraits] = kPortraits;
        m.words[kUi + Ui::kIllustration] = 0;
        m.words[kUi + Ui::kPieces] = 0;
        m.words[kPortraits] = 0;
        m.words[kPortraits + Ui::kPlaces] = 0;
        CHECK_FALSE(Ui::Read(m).pictures);
        for (const uint32_t place : {1u, 2u, 4u, 8u, 5u}) {
            m.words[kPortraits + Ui::kPlaces] = place;
            CHECK(Ui::Read(m).pictures);
        }
        m.words[kPortraits + Ui::kPlaces] = 0x10; // none of the four
        CHECK_FALSE(Ui::Read(m).pictures);
        m.words[kPortraits + Ui::kPlaces] = 1;
        for (const uint32_t hidden : {0x1000000u, 0x2000000u}) {
            m.words[kPortraits] = hidden;
            CHECK_FALSE(Ui::Read(m).pictures);
        }
        m.words[kUi + Ui::kIllustration] = 0x3F800000; // 1: over the portraits
        CHECK(Ui::Read(m).pictures);
        m.words[kUi] = Ui::kBottomPieces; // only with one of its pieces up
        CHECK_FALSE(Ui::Read(m).pictures);
        m.words[kUi + Ui::kPieces] = 2;
        m.words[kUi + Ui::kPieces + 4 + 36] = 0x10000;
        CHECK(Ui::Read(m).pictures);
        m.words[kUi + Ui::kPieces + 4 + 36] = 0xFFFEFFFF;
        CHECK_FALSE(Ui::Read(m).pictures);
        m.words[kUi] = 0;
        CHECK(Ui::Read(m).pictures);
        m.words[kUi] = Ui::kBottomOther; // the bottom screen has another picture
        CHECK_FALSE(Ui::Read(m).pictures);
        m.words[kUi] = 0;
        m.words[kCtx + Ui::kFlags] = 1 | Ui::kFlagOtherBottom;
        CHECK_FALSE(Ui::Read(m).pictures);
        m.words[kCtx + Ui::kFlags] = 0; // nothing drawn
        CHECK_FALSE(Ui::Read(m).pictures);
        m.words[kCtx + Ui::kFlags] = 1;
        m.words[kUi + Ui::kIllustration] = 0;
        m.words[kPortraits] = 0;
        CHECK(Ui::Read(m).pictures);
        CHECK_FALSE(Ui::Read(m).illustration); // the portraits alone
        for (const uint32_t bad : {0u, 0x14200002u, 0xE0000000u}) {
            m.words[kUi + Ui::kPortraits] = bad;
            CHECK_FALSE(Ui::Read(m).pictures);
        }
    }
    SECTION("no UI, or no sense in it: nothing known") {
        for (const uint32_t bad : {0u, 0x14155332u, 0xE0000000u, 0x00100000u}) {
            m.words[Ui::kBattleUi + Ui::kContext] = bad;
            CHECK(Ui::Read(m) == Ui::State{});
        }
        m.words[Ui::kBattleUi + Ui::kContext] = kCtx;
        m.words[kCtx + Ui::kWide] = 256;
        CHECK(Ui::Read(m) == Ui::State{});
        m.words[kCtx + Ui::kWide] = 320; // between its passes
        CHECK(Ui::Read(m).known);
        m.words.erase(kCtx + Ui::kMessage);
        CHECK(Ui::Read(m) == Ui::State{});
        CHECK(Ui::Read(Memory{}) == Ui::State{});
    }
    SECTION("a menu outside a battle, by its classes") {
        CHECK(s.menu == Ui::kNoMenu);
        m.words[Ui::kMenuHolder] = 0; // a battle's
        CHECK(Ui::Read(m).menu == Ui::kNoMenu);
        m.words[Ui::kMenuHolder] = 0x149A6930;
        m.words[0x149A6930] = Ui::kMenuEur.holder;
        m.words[0x149A693C] = 0x14012688;
        m.words[0x14012688] = Ui::kMenuEur.body;
        m.words[0x14012688 + Ui::kMenuId] = 0x53544133; // stale text after its byte
        CHECK(Ui::Read(m).menu == 51);
        CHECK(Ui::Read(m, Ui::kMenuUsaRev1).menu == Ui::kNoMenu);
        m.words[Ui::kBattleUi + Ui::kContext] = 0; // known without a battle's UI
        CHECK(Ui::Read(m).menu == 51);
        CHECK_FALSE(Ui::Read(m).known);
        for (const uint32_t id : {0u, 3u, 58u}) {
            m.words[0x14012688 + Ui::kMenuId] = id;
            CHECK(Ui::Read(m).menu == static_cast<int>(id));
        }
        for (const uint32_t id : {59u, 255u}) { // not a number of the game's
            m.words[0x14012688 + Ui::kMenuId] = id;
            CHECK(Ui::Read(m).menu == Ui::kNoMenu);
        }
        m.words[0x14012688] = Ui::kMenuEur.holder;
        CHECK(Ui::Read(m).menu == Ui::kNoMenu);
    }
    SECTION("the batch is left alone when its buffers make no sense") {
        m.words[kCtx + Ui::kVertexBase] = 0x14155000; // not physical
        CHECK(Ui::Read(m).known);
        CHECK(Ui::Read(m).quads == 0);
        m = Battle();
        m.words[kCtx + Ui::kIndexOffset] = 0x12C04; // not two whole buffers
        CHECK(Ui::Read(m).quads == 0);
        m.words[kCtx + Ui::kIndexOffset] = 0xC0 * 1025;
        CHECK(Ui::Read(m).quads == 0);
    }
    SECTION("a first buffer not on 16 bytes: the GPU's base is below it, the offsets carry the rest") {
        // The owner's state before Chapter 2's boss (2026-11-25): buffer 1416A7B8, base 2016A7B0.
        m.words[kCtx + Ui::kBuffer] = 0x1416A7B8;
        m.words[kCtx + Ui::kVertexBase] = 0x2016A7B0;
        CHECK(Ui::Read(m).quads == 0); // the offset does not say so
        m.words[kCtx + Ui::kIndexOffset] = 0x12C08;
        const Ui::State s = Ui::Read(m);
        CHECK(s.quads == 400);
        const VideoCore::KiuHud::Batch b{s.vertex_base, s.index_offset, s.quads};
        CHECK(VideoCore::KiuHud::InBatch(b, 0x2016A7B0, 0x12C08, 42));
        CHECK(VideoCore::KiuHud::InBatch(b, 0x2016A7B0, 0x12C5C, 18));
        CHECK_FALSE(VideoCore::KiuHud::InBatch(b, 0x2016A7B0, 0x12C00, 6));
        m.words[kCtx + Ui::kBuffer] = 0x1416A7B0;
        CHECK(Ui::Read(m).quads == 0);
    }
}

TEST_CASE("Kid Icarus UI: an answer counts from its second VBlank", "[frame_xr][kiu1s]") {
    Ui::Steady s;
    CHECK_FALSE(s.Update(true));
    CHECK_FALSE(s.Update(false));
    CHECK_FALSE(s.Update(true));
    CHECK(s.Update(true));
    CHECK(s.Update(false));
    CHECK(s.Update(true));
    CHECK(s.Update(false));
    CHECK_FALSE(s.Update(false));
}

TEST_CASE("Kid Icarus UI: which 2D is a page, and the pause panel", "[frame_xr][kiu1s]") {
    using namespace FirstPerson;
    CHECK(WholePage(false, false)); // outside a battle, as before
    CHECK(WholePage(false, true));
    CHECK_FALSE(WholePage(true, false));
    CHECK(WholePage(true, true)); // the results while the battle's camera is still in
    CHECK(PausePanelShown(true, false));
    CHECK_FALSE(PausePanelShown(true, true));
    CHECK_FALSE(PausePanelShown(false, false));
}

TEST_CASE("Kid Icarus UI: the page while the battle's camera is in", "[frame_xr][kiu1s]") {
    using namespace VideoCore::KiuHud;
    const Place p = PagePlaceInBattle(std::tan(63.0f * 0.01745329f), std::tan(56.0f * 0.01745329f));
    CHECK(p.on);
    CHECK(p.page);
    // 45 degrees high and 5:3, seen: its edges in the picture.
    CHECK(std::abs(std::atan(p.half_up * std::tan(56.0f * 0.01745329f)) / 0.01745329f - 22.5f) < 0.01f);
    CHECK(std::abs(p.half_across * std::tan(63.0f * 0.01745329f) /
                       (p.half_up * std::tan(56.0f * 0.01745329f)) -
                   kFrameAspect) < 0.001f);
    CHECK_FALSE(PagePlaceInBattle(0.0f, 1.0f).on);
    // Never larger than the picture.
    CHECK(PagePlaceInBattle(0.2f, 0.2f).half_across == 1.0f);
}

TEST_CASE("Kid Icarus UI: a battle's draws as the desktop logged them", "[frame_xr][kiu1s]") {
    // Chapter 2's climb, 2026-11-24: base and indices, first index of each draw of the top screen.
    const VideoCore::KiuHud::Batch b{0x20151B20, 0x12C00, Ui::QuadsFor(0x12C00)};
    const std::pair<uint32_t, uint32_t> hud[] = {{0x20164720, 12}, {0x20164738, 18}, {0x2016475C, 24},
                                                 {0x2016478C, 6},  {0x20164798, 6},  {0x201647A4, 12}};
    uint32_t next = 0x20164720;
    for (const auto& [at, n] : hud) {
        CHECK(VideoCore::KiuHud::InBatch(b, 0x20151B20, at - 0x20151B20, n));
        CHECK(at == next); // one after the other, 13 quads
        next = at + n * 2;
    }
    CHECK(next == 0x20164720 + 13 * 12);
    // The console's battery, of the dialogs' context, which the guess took for the HUD.
    const VideoCore::KiuHud::Draw battery{true, false, true, true, 0x2188B680, 6, 256, 128, 9};
    CHECK(VideoCore::KiuHud::IsBattery(battery)); // still moved with the score
    CHECK_FALSE(VideoCore::KiuHud::IsBattery({true, false, true, true, 0x218B1300, 6, 256, 256, 13}));
    CHECK_FALSE(VideoCore::KiuHud::InBatch(b, 0x20A15828, 0x20A21828 - 0x20A15828, 6));
}

TEST_CASE("Kid Icarus UI: the HUD's draws by the game's own batch", "[frame_xr][kiu1s]") {
    using namespace VideoCore::KiuHud;
    const Batch b{0x24155000, 0x8000, 1024};
    CHECK(InBatch(b, 0x24155000, 0x8000, 6));
    CHECK(InBatch(b, 0x24155000, 0x8000 + 12 * 1023, 6));
    CHECK_FALSE(InBatch(b, 0x24155000, 0x8000 + 12 * 1023, 12)); // past its last quad
    CHECK_FALSE(InBatch(b, 0x24155000, 0x8000 + 6, 6));          // between two quads
    CHECK_FALSE(InBatch(b, 0x24155000, 0x7FF4, 6));
    CHECK_FALSE(InBatch(b, 0x24155000, 0x8000, 4));
    CHECK_FALSE(InBatch(b, 0x24155000, 0x8000, 0));
    CHECK_FALSE(InBatch(b, 0x24156000, 0x8000, 6));
    CHECK_FALSE(InBatch(Batch{}, 0, 0, 6)); // not known

    // A piece of two quads whose own middles fall in two groups goes with its own middle.
    const Place p = PlaceFor({}, std::tan(63.0f * 0.01745329f), std::tan(56.0f * 0.01745329f), 0.0f);
    const auto quad = [](Vertex* v, float a0, float a1) {
        const float up[6] = {0.8f, 0.9f, 0.8f, 0.9f, 0.9f, 0.8f};
        const float at[6] = {a0, a0, a1, a0, a1, a1};
        for (int i = 0; i < 6; ++i) {
            v[i] = {up[i], at[i], 0.2f, 1.0f};
        }
    };
    Vertex whole[12];
    quad(whole, -0.9f, -0.3f);  // the bar's side
    quad(whole + 6, -0.3f, 0.1f); // its end, past where a quad alone counts as the bar's
    MovePiece(whole, 12, p, 1.0f, 1.0f);
    const float a0 = whole[0].y / whole[0].w, joint = whole[2].y / whole[2].w,
                joint2 = whole[6].y / whole[6].w;
    CHECK(joint == joint2); // still joined
    CHECK(a0 < joint);
    Vertex parts[12];
    quad(parts, -0.9f, -0.3f);
    quad(parts + 6, -0.3f, 0.1f);
    Move(parts, 6, p, 1.0f, 1.0f);
    Move(parts + 6, 6, p, 1.0f, 1.0f);
    CHECK(parts[2].y / parts[2].w != parts[6].y / parts[6].w); // quad by quad it came apart
}

TEST_CASE("Kid Icarus UI: a menu counts from its second VBlank, and goes over to the next",
          "[frame_xr][kiu1s]") {
    Ui::SteadyMenu s;
    CHECK(s.Update(3) == Ui::kNoMenu);
    CHECK(s.Update(Ui::kNoMenu) == Ui::kNoMenu);
    CHECK(s.Update(3) == Ui::kNoMenu);
    CHECK(s.Update(3) == 3);
    CHECK(s.Update(1) == 3); // the hub, then the chapters: never none between
    CHECK(s.Update(1) == 1);
    CHECK(s.Update(Ui::kNoMenu) == 1); // a single miss
    CHECK(s.Update(1) == 1);
    CHECK(s.Update(Ui::kNoMenu) == 1);
    CHECK(s.Update(5) == 1); // two different reads are neither
    for (int i = 0; i < 11; ++i) {
        CHECK(s.Update(Ui::kNoMenu) == 1);
    }
    CHECK(s.Update(Ui::kNoMenu) == Ui::kNoMenu); // gone: 12 VBlanks
    CHECK(s.Update(0) == Ui::kNoMenu); // the title is a menu too
    CHECK(s.Update(0) == 0);
}

TEST_CASE("Kid Icarus UI: the game's menus, two screens instead of the view", "[frame_xr][kiu1s]") {
    namespace L = FrameXr::Immersive::Layout;
    L::ScreenState s;
    s.mode = 3;
    s.live = s.view_valid = true;
    CHECK(L::Decide(s).immersive);
    CHECK_FALSE(L::Decide(s).show_bottom);
    s.game_menu = true;
    CHECK_FALSE(L::Decide(s).immersive);
    CHECK(L::Decide(s).show_bottom);
    s.hide_bottom = true; // Hide Bottom Screen: the menus are touched, so shown all the same
    CHECK(L::Decide(s).show_bottom);
    s.hide_bottom = false;
    s.bottom_toggled = true; // the player had it shown already
    CHECK(L::Decide(s).show_bottom);
    s.game_menu = false; // and it is as it was
    CHECK(L::Decide(s).show_bottom);
    CHECK_FALSE(L::Decide(s).immersive);
    s.bottom_toggled = false;
    CHECK(L::Decide(s).immersive);
    // The other modes are left alone.
    s.game_menu = true;
    for (const uint32_t mode : {0u, 1u}) {
        s.mode = mode;
        L::ScreenState without = s;
        without.game_menu = false;
        CHECK(L::Decide(s).immersive == L::Decide(without).immersive);
        CHECK(L::Decide(s).show_bottom == L::Decide(without).show_bottom);
    }
}

TEST_CASE("Kid Icarus UI: the portraits' state and whose the layer is", "[frame_xr][kiu1s]") {
    using namespace FirstPerson;
    using enum PortraitState;
    CHECK(PortraitsFor(false, true, true, false) == Off);
    CHECK(PortraitsFor(true, false, true, false) == Off); // no battle
    CHECK(PortraitsFor(true, true, false, false) == Ready);
    CHECK(PortraitsFor(true, true, true, false) == Up);
    CHECK(PortraitsFor(true, true, true, true) == Ready); // the pause screen is over them
    CHECK(PortraitsHere(Up, false, false, false));
    CHECK(PortraitsHere(Ready, false, false, false)); // its layer, shrunk
    CHECK_FALSE(PortraitsHere(Off, false, false, false));
    CHECK_FALSE(PortraitsHere(Up, true, false, false)); // the Secondary Screen in the view
    CHECK_FALSE(PortraitsHere(Up, false, true, false)); // the pause panel
    CHECK_FALSE(PortraitsHere(Up, false, false, true)); // on the wrist
}

TEST_CASE("Kid Icarus UI: the portraits' part of the Secondary Screen's image", "[frame_xr][kiu1s]") {
    using namespace FirstPerson;
    CHECK(Cut{}.Whole());
    CHECK_FALSE(kPortraitCut.Whole());
    const CutRect r = CutIn(kPortraitCut, 1280, 960);
    CHECK(r.x == 0);
    CHECK(r.y == 168);
    CHECK(r.width == 1280);
    CHECK(r.height == 792); // to its last row
    for (const int k : {1, 2, 3, 5, 10}) { // every Internal Resolution: inside, to the edge
        const CutRect a = CutIn(kPortraitCut, 320 * k, 240 * k);
        CHECK(a.y == 42 * k);
        CHECK(a.y + a.height == 240 * k);
        const CutRect b = CutIn({37, 11, 101, 53}, 320 * k + 1, 240 * k - 1); // not a whole step
        CHECK(b.x >= 0);
        CHECK(b.x + b.width <= 320 * k + 1);
        CHECK(b.y + b.height <= 240 * k - 1);
    }
    // Its place: clear of the middle (15 degrees across, 12 up and down), inside 40 to the side.
    const float half_up =
        0.5f * kPortraitWidthDeg * static_cast<float>(kPortraitCut.height) / kPortraitCut.width;
    CHECK(kPortraitSideDeg - 0.5f * kPortraitWidthDeg >= 15.0f);
    CHECK(kPortraitSideDeg + 0.5f * kPortraitWidthDeg <= 40.0f);
    CHECK(kPortraitDownDeg + half_up < 13.0f); // above the words
    CHECK(kPortraitDownDeg > 0.0f);
    // Subtitle Height moves the two as one: the same distance apart at every height.
    CHECK(PortraitDown(kPortraitWordsDeg) == kPortraitDownDeg);
    for (float words : {-40.0f, -18.0f, 0.0f, 40.0f}) {
        CHECK(-words - PortraitDown(words) == -kPortraitWordsDeg - kPortraitDownDeg);
    }
    CHECK(PortraitPlace(false, 40.0f).y > 0.0f);
    // Separate: from its usual place, to the right and up.
    CHECK(PortraitPlace(false, kPortraitWordsDeg, 10.0f, 0.0f).x > PortraitPlace(false).x);
    CHECK(PortraitPlace(false, kPortraitWordsDeg, 0.0f, 10.0f).y > PortraitPlace(false).y);
    CHECK(PortraitPlace(false, -40.0f).y < PortraitPlace(false).y);
}

// AzaharFrame kiuhs3a: the portraits in the words' plane: their angle and depth, each eye's.
TEST_CASE("Kid Icarus UI: the portraits where the words are", "[frame_xr][kiuhs3a]") {
    using namespace FirstPerson;
    namespace L = FrameXr::Immersive::Layout;
    using FrameXr::Input::Vec3f;
    namespace In = FrameXr::Input;
    constexpr float kDeg = 3.14159265f / 180.0f;
    constexpr float kHalfIpd = 0.0339f;
    L::HeadLocked s;
    s.tan_half_y = std::tan(56.0f * kDeg);
    s.aspect = std::tan(63.0f * kDeg) / s.tan_half_y;
    s.pitch_rad = -5.1f * kDeg;
    s.distance = 4.57f;
    const float tan_x = s.tan_half_y * s.aspect, tan_y = s.tan_half_y;
    const auto cross = [](const Vec3f& a, const Vec3f& b) {
        return Vec3f{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    };
    const auto angle = [&](const Vec3f& a, const Vec3f& b) { // degrees; exact near 0
        return std::atan2(In::Length(cross(a, b)), In::Dot(a, b)) / kDeg;
    };
    struct Seen {
        Vec3f ray[2]; // from each eye
        float vergence = 0.0f, plane = 0.0f; // along the screen's facing; 0 m: as far as can be
        float elevation = 0.0f, azimuth = 0.0f, high = 0.0f;
    };
    // A point of the screen (its coordinates) and a half height there, as the eyes see it.
    const auto seen = [&](float u, float v, float half_v, float quad_half) {
        Seen out;
        for (int eye = 0; eye < 2; eye++) {
            const In::Posef screen = L::FullQuadInView(s, 3, eye, kHalfIpd, quad_half);
            const Vec3f e{L::EyeX(eye, kHalfIpd), 0.0f, 0.0f};
            const auto at = [&](float up) {
                return In::Transform(screen, {u * 0.5f * s.width(), up * 0.5f * s.height(), 0.0f}) -
                       e;
            };
            out.ray[eye] = In::Normalized(at(v));
            out.high = angle(at(v - half_v), at(v + half_v));
        }
        out.vergence = angle(out.ray[0], out.ray[1]);
        // Where the two meet: how far, along the screen's facing.
        const float per = out.ray[0].x / -out.ray[0].z - out.ray[1].x / -out.ray[1].z;
        if (per > 1e-5f) {
            const float ahead = 2.0f * kHalfIpd / per;
            const float k = ahead / -out.ray[0].z;
            const Vec3f at{L::EyeX(0, kHalfIpd) + out.ray[0].x * k, out.ray[0].y * k, -ahead};
            const In::Quatf facing = L::FullQuadInView(s, 3, 0, kHalfIpd, quad_half).orientation;
            out.plane = In::Dot(at, In::Rotate(facing, {0.0f, 0.0f, -1.0f}));
        }
        const Vec3f mid = In::Normalized(out.ray[0] + out.ray[1]);
        out.elevation = std::asin(mid.y) / kDeg;
        out.azimuth = std::atan2(mid.x, -mid.z) / kDeg;
        return out;
    };
    const auto words = [&](float height_deg, float quad_half) {
        VideoCore::KiuHud::Wanted w;
        w.subtitle_height = height_deg;
        const VideoCore::KiuHud::Place hud =
            VideoCore::KiuHud::PlaceFor(w, tan_x, tan_y, s.pitch_rad);
        return seen(0.0f, hud.subtitle_up, hud.subtitle_half_up, quad_half);
    };
    const auto portraits = [&](const PanelInView& p, float quad_half) {
        const InPlane at = ToPlane(p, s.pitch_rad, tan_x, tan_y);
        return seen(at.u, at.v, at.half_v, quad_half);
    };
    for (const bool right : {false, true}) {
        for (const float height : {-40.0f, -18.0f, 0.0f, 22.0f}) {
            INFO("right " << right << ", Subtitle Height " << height);
            const PanelInView linked = PortraitPlace(right, height);
            // The direction they had, to a hundredth of a degree.
            const Seen p = portraits(linked, kHalfIpd), w = words(height, kHalfIpd);
            const float up = std::asin(linked.y / 0.8f) / kDeg;
            CHECK(p.elevation == Catch::Approx(up).margin(0.01));
            CHECK(p.azimuth == Catch::Approx(right ? 25.0f : -25.0f).margin(0.01));
            const float facing = 2.0f * std::atan(0.5f * linked.height / 0.8f) / kDeg;
            // (as foreshortened up and down as the words at that height)
            CHECK(p.high == Catch::Approx(facing * std::cos(up * kDeg - s.pitch_rad)).margin(0.4));
            // As far as the words: the eyes' lines parallel (before: 4.86 degrees).
            CHECK(p.vergence < 0.005f);
            CHECK(w.vergence < 0.005f);
            CHECK(w.elevation == Catch::Approx(height).margin(0.01));
        }
        // Separate: the sliders' degrees.
        for (const float across : {-20.0f, 0.0f, 20.0f}) {
            for (const float up : {-20.0f, 0.0f, 20.0f}) {
                const PanelInView own = PortraitPlace(right, kPortraitWordsDeg, across, up);
                const Seen p = portraits(own, kHalfIpd);
                CHECK(p.elevation == Catch::Approx(-kPortraitDownDeg + up).margin(0.01));
                CHECK(p.azimuth == Catch::Approx((right ? 25.0f : -25.0f) + across).margin(0.01));
                CHECK(p.vergence < 0.005f);
            }
        }
        // Screens moved in (the game's 3D depth, Mode3Natural): the two go nearer as one.
        for (const float quad_half : {0.030f, 0.020f, 0.010f}) {
            const Seen p = portraits(PortraitPlace(right), quad_half);
            const Seen w = words(kPortraitWordsDeg, quad_half);
            INFO("the screens " << quad_half << " m from the middle");
            const float plane = s.distance * kHalfIpd / (kHalfIpd - quad_half);
            CHECK(w.plane == Catch::Approx(plane).epsilon(0.005));
            CHECK(p.plane == Catch::Approx(plane).epsilon(0.005));
            CHECK(p.vergence > 0.05f);
        }
    }
    // As before: 0.8 m, 4.86 degrees between the eyes' lines.
    const PanelInView old = PortraitPlace(false);
    const Vec3f at{old.x, old.y, old.z};
    const float was = angle(at - Vec3f{-kHalfIpd, 0, 0}, at - Vec3f{kHalfIpd, 0, 0});
    CHECK(was > 4.2f);
    CHECK(was < 4.9f);
    // Far aside (Separate): held, finite.
    const InPlane far_aside =
        ToPlane(PortraitPlace(true, kPortraitWordsDeg, 60.0f, 40.0f), s.pitch_rad, tan_x, tan_y);
    CHECK(std::isfinite(far_aside.u));
    CHECK(std::hypot(far_aside.u * tan_x, far_aside.v * tan_y) ==
          Catch::Approx(std::tan(kInPlaneMostDeg * kDeg)).margin(0.01));
}

TEST_CASE("Kid Icarus UI: the menu panel's two screens", "[frame_xr][kiu1s]") {
    using namespace FirstPerson;
    CHECK(MenuPlaceFor(0).width_deg == kMenuPlace.width_deg);
    CHECK(MenuPlaceFor(51).width_deg == kMenuPlace.width_deg);
    CHECK(MenuPlaceFor(Ui::kMenuCauldron).width_deg == kMenuPlaceCauldron.width_deg);
    CHECK(kMenuPlace.width_deg > kMenuPlace.top_width_deg); // the Secondary Screen the large one
    for (const MenuPlace& p : {kMenuPlace, kMenuPlaceCauldron}) {
        // Their edges, in degrees (each faces the eye): apart, and in an easy view.
        const auto half = [](float width_deg, float aspect) {
            return std::atan(std::tan(0.5f * width_deg * 0.01745329f) / aspect) / 0.01745329f;
        };
        const float bottom_top = -p.down_deg + half(p.width_deg, 4.0f / 3.0f);
        const float top_bottom = p.up_deg - half(p.top_width_deg, 5.0f / 3.0f);
        CHECK(top_bottom > bottom_top);
        CHECK(top_bottom - bottom_top < 4.0f);
        CHECK(p.up_deg + half(p.top_width_deg, 5.0f / 3.0f) < 30.0f);
        CHECK(p.down_deg + half(p.width_deg, 4.0f / 3.0f) < 30.0f);
        // Clear of each other by a degree, the letters of both to read (0.7 degrees and more).
        CHECK(MenuGapDeg(p) == Catch::Approx(top_bottom - bottom_top).margin(0.01));
        CHECK(MenuGapDeg(p) >= 1.0f);
        CHECK(LetterDeg(p.width_deg, 320.0f) >= 0.9f);
        CHECK(LetterDeg(p.top_width_deg, 400.0f) >= 0.7f);
        // The one pointed at: its middle below the eyes, its top edge not above them by much.
        CHECK(bottom_top < 4.0f);
    }
}
TEST_CASE("Kid Icarus UI: a panel left where the head was is upright", "[frame_xr][kiu1s]") {
    using namespace FirstPerson;
    const auto mul = [](std::array<float, 4> a, std::array<float, 4> b) {
        return std::array<float, 4>{a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
                                    a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                                    a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
                                    a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
    };
    const auto about = [](int axis, float deg) {
        std::array<float, 4> q{0, 0, 0, std::cos(0.5f * deg * 0.01745329f)};
        q[static_cast<std::size_t>(axis)] = std::sin(0.5f * deg * 0.01745329f);
        return q;
    };
    const auto same = [](std::array<float, 4> a, std::array<float, 4> b) {
        const float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
        return std::abs(std::abs(dot) - 1.0f) < 1e-4f;
    };
    const auto no_roll = [](std::array<float, 4> q) { return NoRoll(q[0], q[1], q[2], q[3]); };
    CHECK(same(no_roll({0, 0, 0, 1}), {0, 0, 0, 1}));
    // Turned 40 left, looking 20 down, the head tilted 25: the tilt goes, the rest stays.
    const auto level = mul(about(1, 40.0f), about(0, -20.0f));
    CHECK(same(no_roll(mul(level, about(2, 25.0f))), level));
    CHECK(same(no_roll(level), level));
    // Looking at the floor: no further down than kPanelPitchDeg.
    CHECK(same(no_roll(mul(about(1, -70.0f), about(0, -85.0f))),
               mul(about(1, -70.0f), about(0, -kPanelPitchDeg))));
}
TEST_CASE("Kid Icarus UI: the panels' layer is kept while the view is on", "[frame_xr][kiu1s]") {
    using namespace FirstPerson;
    using enum PortraitState;
    CHECK(LayerFor(Off, false) == Off);
    CHECK(LayerFor(Off, true) == Ready); // outside a battle too: the view before and after a menu
    CHECK(LayerFor(Up, true) == Up);
    CHECK(LayerFor(Ready, false) == Ready);
    // Paused, the panel has the layer; the wrist screen, while it is up, has it instead.
    CHECK_FALSE(PortraitsHere(Ready, false, true, false));
    CHECK(PausePanelShown(true, false));
    CHECK_FALSE(PausePanelShown(true, true));
}

TEST_CASE("Kid Icarus UI: no weapon in the hand in the game's menus", "[frame_xr][kiu1s]") {
    using namespace FirstPerson;
    CHECK(WeaponHiddenFor(3, false));             // the goddess's room
    CHECK(WeaponHiddenFor(Ui::kMenuCauldron, false));
    CHECK(WeaponHiddenFor(0, false));             // the title
    CHECK(WeaponHiddenFor(51, false));            // the page after a fall
    CHECK_FALSE(WeaponHiddenFor(Ui::kNoMenu, true));  // a battle, the Practice Range's shooting
    CHECK_FALSE(WeaponHiddenFor(Ui::kNoMenu, false)); // the dark before a battle, a pause
    CHECK_FALSE(WeaponHiddenFor(3, true));        // the battle's camera in: back at once
    // Through the hub's rooms the game is one VBlank without a menu: hidden all the while; into a
    // battle it is back 12 VBlanks after the menu, before the battle's camera.
    Ui::SteadyMenu m;
    m.Update(3);
    CHECK(WeaponHiddenFor(m.Update(3), false));
    CHECK(WeaponHiddenFor(m.Update(Ui::kNoMenu), false));
    CHECK(WeaponHiddenFor(m.Update(1), false));
    CHECK(WeaponHiddenFor(m.Update(1), false));
    for (int i = 0; i < 11; ++i) {
        CHECK(WeaponHiddenFor(m.Update(Ui::kNoMenu), false));
    }
    CHECK_FALSE(WeaponHiddenFor(m.Update(Ui::kNoMenu), false));
}

TEST_CASE("Kid Icarus menus: the flat ones on the normal screens, the goddess's room in the view",
          "[frame_xr][kiu140]") {
    namespace FP = FrameXr::Kiu::FirstPerson;
    using FP::MenuScreens;
    CHECK(FP::MenuScreensFor(nullptr) == MenuScreens::Flat);
    CHECK(FP::MenuScreensFor("") == MenuScreens::Flat);
    CHECK(FP::MenuScreensFor("0") == MenuScreens::None);
    CHECK(FP::MenuScreensFor("1") == MenuScreens::All);
    for (const int menu : {0, 2, 4, FrameXr::Kiu::Ui::kMenuCauldron, 51}) {
        CHECK(FP::MenuOnScreens(MenuScreens::Flat, menu) == menu);
        CHECK(FP::MenuOnScreens(MenuScreens::None, menu) == FrameXr::Kiu::Ui::kNoMenu);
    }
    CHECK(FP::MenuOnScreens(MenuScreens::Flat, FrameXr::Kiu::Ui::kMenuHub) ==
          FrameXr::Kiu::Ui::kNoMenu);
    CHECK(FP::MenuOnScreens(MenuScreens::All, FrameXr::Kiu::Ui::kMenuHub) == 3);
    CHECK(FP::MenuOnScreens(MenuScreens::Flat, FrameXr::Kiu::Ui::kNoMenu) < 0);
}

TEST_CASE("Kid Icarus UI: the portraits' setting, its switch, and the words that go with it",
          "[frame_xr][kiu1s]") {
    using namespace FirstPerson;
    CHECK_FALSE(PortraitsWantedFor(nullptr, false));
    CHECK(PortraitsWantedFor(nullptr, true));
    CHECK(PortraitsWantedFor("1", false));  // the switch, when set, wins
    CHECK_FALSE(PortraitsWantedFor("0", true));
    // The words go on the Primary Screen, not beside a Secondary Screen in the view.
    CHECK(TalkTopFor(nullptr, false)); // Off and Wrist, with the portraits or without
    CHECK_FALSE(TalkTopFor(nullptr, true)); // Persistent: in the view already
    CHECK(TalkTopFor("1", true));
    CHECK_FALSE(TalkTopFor("0", false));
    // No card asked for and no panel switch: no layer.
    CHECK(LayerFor(PortraitsFor(false, true, true, false), false) == PortraitState::Off);
    CHECK(BottomAlphaFor(50) == 0.5f);
    CHECK(BottomAlphaFor(5) == 0.2f);
}

TEST_CASE("Kid Icarus UI: Midstage Loading by the game's own flag", "[frame_xr][kiutip]") {
    constexpr uint32_t kObject = 0x14A132B8, kDialog = kObject + Ui::kDialogsContext;
    Memory m;
    CHECK_FALSE(Ui::MidstageLoading(m));
    m.words = {{Ui::kDialogs, kObject},
               {kDialog + Ui::kWide, 400},
               {kDialog + Ui::kHigh, 240},
               {kDialog + Ui::kDialogsFlags, 3}}; // eleven states, title to results: 1 or 3
    CHECK_FALSE(Ui::MidstageLoading(m));
    m.words[kDialog + Ui::kDialogsFlags] = Ui::kDialogsLoading | 3;
    CHECK(Ui::MidstageLoading(m));
    m.words[kDialog + Ui::kWide] = 320; // the bottom screen's pass
    CHECK(Ui::MidstageLoading(m));
    m.words[kDialog + Ui::kDialogsFlags] = Ui::kDialogsLoading; // not drawn
    CHECK_FALSE(Ui::MidstageLoading(m));
    m.words[kDialog + Ui::kDialogsFlags] = 0xFFFFFFFF;
    m.words[kDialog + Ui::kWide] = 0; // no context there
    CHECK_FALSE(Ui::MidstageLoading(m));
    m.words[Ui::kDialogs] = 0x00CEEA1C;
    CHECK_FALSE(Ui::MidstageLoading(m));
}
