// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame projdef: the top screen's path (frame_xr/vis/proj_path.h): the projection layer in
// the Full modes with Motion Clarity off, the quads otherwise, the test switch over both, and no
// change for a pause or a Quick Load.

#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <string>
#include <utility>
#include "common/settings.h"
#include "frame_xr/vis/frame_gen_logic.h"
#include "frame_xr/vis/proj_path.h"

namespace {

using FrameXr::Vis::PathChoice;
using FrameXr::Vis::PathInputs;
using FrameXr::Vis::PathWhy;
constexpr int64_t kSecond = 1'000'000'000;

PathInputs Game(bool full, bool clarity, int64_t t) {
    PathInputs in;
    in.game_on_view = true;
    in.full_mode = full;
    in.clarity = clarity;
    in.now_ns = t;
    return in;
}

PathInputs NoGame(int64_t t) {
    PathInputs in;
    in.now_ns = t;
    return in;
}

} // namespace

TEST_CASE("Projection path: the Full modes without Motion Clarity", "[frame_xr][projdef]") {
    PathChoice p;
    CHECK_FALSE(p.Next(NoGame(0))); // home: quads
    CHECK(p.Why() == PathWhy::Start);
    CHECK_FALSE(p.TakeChanged());
    CHECK(p.Next(Game(true, false, 1)));
    CHECK(p.Why() == PathWhy::Full);
    CHECK(p.TakeChanged());
    CHECK_FALSE(p.TakeChanged());
    // Motion Clarity in the Full modes: the quads, flashed.
    CHECK_FALSE(p.Next(Game(true, true, 2)));
    CHECK(p.Why() == PathWhy::Clarity);
    CHECK(p.TakeChanged());
    // The normal and the wide view: the quads, whatever Motion Clarity says.
    CHECK_FALSE(p.Next(Game(false, false, 3)));
    CHECK(p.Why() == PathWhy::NotFull);
    CHECK_FALSE(p.Next(Game(false, true, 4)));
}

TEST_CASE("Projection path: no game on view holds the choice a while", "[frame_xr][projdef]") {
    PathChoice p;
    CHECK(p.Next(Game(true, false, 0)));
    p.TakeChanged();
    // A Quick Load or a boot: the screens off for 2 s, then back. No change, no new pass.
    for (int64_t t = 1; t <= 2; t++) {
        CHECK(p.Next(NoGame(t * kSecond)));
        CHECK(p.Why() == PathWhy::Held);
    }
    CHECK(p.Next(Game(true, false, 3 * kSecond)));
    CHECK_FALSE(p.TakeChanged());
    // The game closed: the quads after the hold.
    CHECK(p.Next(NoGame(10 * kSecond)));
    CHECK(p.Next(NoGame(10 * kSecond + FrameXr::Vis::kNoGameHoldNs - 1)));
    CHECK_FALSE(p.Next(NoGame(10 * kSecond + FrameXr::Vis::kNoGameHoldNs)));
    CHECK(p.Why() == PathWhy::NoGame);
    CHECK(p.TakeChanged());
    // The quads with no game stay the quads.
    CHECK_FALSE(p.Next(NoGame(60 * kSecond)));
    CHECK_FALSE(p.TakeChanged());
}

TEST_CASE("Projection path: the test switch overrides it both ways", "[frame_xr][projdef]") {
    using FrameXr::Vis::ProjForcedFrom;
    CHECK(ProjForcedFrom(std::string{"1"}) == std::optional<bool>{true});
    CHECK(ProjForcedFrom(std::string{"0"}) == std::optional<bool>{false});
    CHECK_FALSE(ProjForcedFrom(std::nullopt).has_value());
    CHECK_FALSE(ProjForcedFrom(std::string{""}).has_value());
    CHECK_FALSE(ProjForcedFrom(std::string{"on"}).has_value());

    PathChoice p;
    PathInputs in = Game(true, false, 0);
    in.forced = false; // =0: the quads in a Full mode
    CHECK_FALSE(p.Next(in));
    CHECK(p.Why() == PathWhy::Forced);
    in = Game(false, true, 1);
    in.forced = true; // =1: the projection layer anywhere, Motion Clarity or not
    CHECK(p.Next(in));
    in = NoGame(2);
    in.forced = true;
    CHECK(p.Next(in)); // home too, as the test builds did
    // The switch lifted with no game on view: the quads at once (no hold for a forced choice).
    CHECK_FALSE(p.Next(NoGame(3)));
    CHECK(p.Why() == PathWhy::NoGame);
    // Lifted in a game: the settings' choice.
    CHECK(p.Next(Game(true, false, 4)));
    CHECK(p.Why() == PathWhy::Full);
}

TEST_CASE("Projection path: every reason has a log text", "[frame_xr][projdef]") {
    for (const PathWhy w : {PathWhy::Start, PathWhy::Forced, PathWhy::Full, PathWhy::Clarity,
                            PathWhy::NotFull, PathWhy::Held, PathWhy::NoGame}) {
        CHECK(std::string{FrameXr::Vis::PathWhyText(w)}.size() > 3);
    }
}

// ---- The setting "Primary Screen as Panel" (vr_screens_in_projection) ----


TEST_CASE("Projection path: the setting, Motion Clarity and the switch, in that order",
          "[frame_xr][projdef]") {
    PathChoice p;
    // The setting's default: the projection layer.
    CHECK(PathInputs{}.in_projection);
    CHECK(p.Next(Game(true, false, 0)));
    // Primary Screen as Panel: the quads in the Full modes.
    PathInputs in = Game(true, false, 1);
    in.in_projection = false;
    CHECK_FALSE(p.Next(in));
    CHECK(p.Why() == PathWhy::Panel);
    // Motion Clarity in the Full modes takes the quads whatever the setting says.
    in = Game(true, true, 2);
    in.in_projection = true;
    CHECK_FALSE(p.Next(in));
    CHECK(p.Why() == PathWhy::Clarity);
    in.in_projection = false;
    CHECK_FALSE(p.Next(in));
    CHECK(p.Why() == PathWhy::Clarity);
    // The normal and the wide view: the quads whatever the setting says.
    in = Game(false, false, 3);
    in.in_projection = true;
    CHECK_FALSE(p.Next(in));
    CHECK(p.Why() == PathWhy::NotFull);
    // The test switch over both: =1 the projection layer with the panel chosen and Motion
    // Clarity on, =0 the quads with the projection layer chosen.
    in = Game(true, true, 4);
    in.in_projection = false;
    in.forced = true;
    CHECK(p.Next(in));
    CHECK(p.Why() == PathWhy::Forced);
    in = Game(true, false, 5);
    in.in_projection = true;
    in.forced = false;
    CHECK_FALSE(p.Next(in));
    // A live change of the setting is a change of path (TakeChanged: the log, a new layer list).
    p.TakeChanged();
    in.forced.reset();
    CHECK(p.Next(in));
    CHECK(p.TakeChanged());
    in.in_projection = false;
    CHECK_FALSE(p.Next(in));
    CHECK(p.TakeChanged());
}

TEST_CASE("Projection path: the setting's key, and a config without it", "[frame_xr][projdef]") {
    auto& s = Settings::values.vr_screens_in_projection;
    CHECK(s.GetDefault()); // the projection layer
    CHECK(s.GetLabel() == "vr_screens_in_projection");
    // A config written by an older build has no such key: QtConfig::ReadBasicSetting then keeps
    // the default, so it reads as the projection layer; older builds never read the key.
    Settings::SwitchableSetting<bool> fresh{true, "vr_screens_in_projection"};
    CHECK(fresh.GetValue());
    CHECK(fresh.GetValue(true));
    PathChoice p;
    PathInputs in = Game(true, false, 0);
    in.in_projection = fresh.GetValue();
    CHECK(p.Next(in));
}

// AzaharVR: Frame Generation on the Quest and the XR Elite (frame_gen_logic.h FrameGenOffered): a
// stored mode is Off there, so the path and the pass are as without it; its test switch offers it
// (the path, and the models' pass for it). PC and the Frame as before.
TEST_CASE("Projection path: Frame Generation on the standalone headsets",
          "[frame_xr][projdef][framegen]") {
    using namespace FrameXr::Vis;
    CHECK(FrameGenStandaloneFrom(std::string("1")));
    CHECK_FALSE(FrameGenStandaloneFrom(std::string("0")));
    CHECK_FALSE(FrameGenStandaloneFrom(std::string("")));
    CHECK_FALSE(FrameGenStandaloneFrom(std::nullopt));
    CHECK(FrameGenOffered(false, false));
    CHECK(FrameGenOffered(false, true));
    CHECK_FALSE(FrameGenOffered(true, false));
    CHECK(FrameGenOffered(true, true));
    CHECK(FrameGenModeIn(4, true) == 4);
    CHECK(FrameGenModeIn(4, false) == 0);
    CHECK(FrameGenModeIn(0, true) == 0);
    // The pass: PC and the Frame whatever chose the path; standalone for the Diorama or Frame
    // Generation (only chosen there with the switch)
    CHECK(PassDrawsScreens(true, false, false, true));
    CHECK(PassDrawsScreens(true, false, true, true));
    CHECK_FALSE(PassDrawsScreens(true, false, true, false));
    CHECK_FALSE(PassDrawsScreens(false, false, true, true));
    // A DS game (no Full mode) with Target 90 stored, as app.cpp feeds the path and the pass
    const auto run = [](bool standalone, bool test_switch) {
        PathChoice choice;
        PathInputs in = Game(false, false, 0);
        in.frame_gen = FrameGenModeIn(4, FrameGenOffered(standalone, test_switch)) != 0;
        const bool projection = choice.Next(in);
        const bool pass =
            PassDrawsScreens(projection, choice.ChosenFor() == PathWhy::Diorama, standalone,
                             choice.ChosenFor() == PathWhy::FrameGen);
        return std::pair{projection, pass};
    };
    CHECK(run(false, false) == std::pair{true, true}); // PC, the Frame: as before
    CHECK(run(true, false) == std::pair{false, false}); // standalone: the quads, as with it Off
    CHECK(run(true, true) == std::pair{true, true});    // the switch: the pass for it
}

TEST_CASE("Projection path: a 3D picture on a runtime without quads for one eye",
          "[frame_xr][projdef]") {
    using FrameXr::Vis::QuadsIgnoreEye;
    CHECK(QuadsIgnoreEye("PimaxXR (Unofficial) 0.4.9"));
    CHECK(QuadsIgnoreEye("Pimax OpenXR 1.0.0"));
    CHECK(QuadsIgnoreEye("pimax"));
    CHECK_FALSE(QuadsIgnoreEye("SteamVR/OpenXR 2.19.3"));
    CHECK_FALSE(QuadsIgnoreEye("VirtualDesktopXR 1.0.9"));
    CHECK_FALSE(QuadsIgnoreEye("Oculus 1.110.0"));
    CHECK_FALSE(QuadsIgnoreEye("pima"));
    CHECK_FALSE(QuadsIgnoreEye(""));

    PathChoice p;
    PathInputs in = Game(false, false, 1); // the normal view
    in.no_eye_quads = true;
    CHECK(p.Next(in));
    CHECK(p.Why() == PathWhy::NoEyeQuads);
    in.clarity = true; // Motion Clarity needs the quads
    CHECK_FALSE(p.Next(in));
    CHECK(p.Why() == PathWhy::NotFull);
    in.clarity = false;
    in.forced = false; // the test switch still wins
    CHECK_FALSE(p.Next(in));
    CHECK(p.Why() == PathWhy::Forced);
    in.forced.reset();
    in.no_eye_quads = false; // a 2D picture: the quads
    CHECK_FALSE(p.Next(in));
    CHECK(p.Why() == PathWhy::NotFull);
}
