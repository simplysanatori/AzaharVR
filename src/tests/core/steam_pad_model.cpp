// Copyright Azahar for Frame contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#include <map>
#include <string>
#include <catch2/catch_test_macros.hpp>
#include "core/steam_pad_model.h"

namespace {
struct Fake final : SteamPadModel::Overlays {
    std::uint64_t model = 0; ///< Controller Utils' overlay, 0 while it does not run
    std::map<std::uint64_t, float> alpha;
    int sets = 0;
    std::uint64_t Find(const char* key) override {
        return std::string(key) == "controllerutils.body.0" ? model : 0;
    }
    bool GetAlpha(std::uint64_t overlay, float* out) override {
        *out = alpha.at(overlay);
        return true;
    }
    bool SetAlpha(std::uint64_t overlay, float value) override {
        alpha.at(overlay) = value;
        sets++;
        return true;
    }
};
} // namespace

TEST_CASE("The Steam Controller's model is hidden and put back", "[core][padmodel]") {
    Fake vr;
    SteamPadModel::Hider hider(vr);

    SECTION("no Controller Utils: nothing is set") {
        hider.Update(true);
        hider.Update(false);
        REQUIRE(vr.sets == 0);
    }
    SECTION("hidden once, back to the opacity it had") {
        vr.model = 7;
        vr.alpha[7] = 0.8f;
        hider.Update(true);
        hider.Update(true);
        REQUIRE(vr.alpha[7] == 0.0f);
        REQUIRE(vr.sets == 1);
        hider.Update(false);
        REQUIRE(vr.alpha[7] == 0.8f);
        hider.Update(false);
        REQUIRE(vr.sets == 2);
    }
    SECTION("never hidden here: left alone") {
        vr.model = 7;
        vr.alpha[7] = 0.8f;
        hider.Update(false);
        REQUIRE(vr.sets == 0);
    }
    SECTION("Controller Utils starts later, and again with another overlay") {
        hider.Update(true);
        vr.model = 7;
        vr.alpha[7] = 1.0f;
        hider.Update(true);
        REQUIRE(vr.alpha[7] == 0.0f);
        vr.model = 0;
        hider.Update(true);
        vr.model = 9;
        vr.alpha[9] = 1.0f;
        hider.Update(true);
        REQUIRE(vr.alpha[9] == 0.0f);
        hider.Update(false);
        REQUIRE(vr.alpha[9] == 1.0f);
    }
    SECTION("left at 0 by a helper that was killed: back to 1") {
        vr.model = 7;
        vr.alpha[7] = 0.0f;
        hider.Update(true);
        hider.Update(false);
        REQUIRE(vr.alpha[7] == 1.0f);
    }
}
