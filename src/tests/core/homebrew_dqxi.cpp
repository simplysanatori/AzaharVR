// Copyright AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharVR dqxi: the Dragon Quest XI (English) package without a network or a game: the release's
// answer, the versions, the catalog entry, what is installed, the game folders, the progress and the
// state file.

#include <catch2/catch_test_macros.hpp>
#include "core/homebrew/dqxi.h"
#include "core/homebrew/packages.h"
#include "core/homebrew/update_check.h"
#include "core/mods/layerpatches.h"

using namespace Homebrew::Dqxi;
using Homebrew::CheckResult;

namespace {

// cut from GitHub's answer for v1
std::string Release(const char* tag, const char* asset, const char* prerelease = "false") {
    return std::string(R"({"tag_name":")") + tag + R"(","draft":false,"prerelease":)" + prerelease +
           R"(,"assets":[
  {"name":"dqxi-en-v1.dqxipatch","size":4813285,"browser_download_url":"https://github.com/a"},
  {"name":")" + asset + R"(","size":4681419,"browser_download_url":"https://github.com/b"}]})";
}

} // namespace

TEST_CASE("Dragon Quest XI: the registry and the catalog entry", "[homebrew][homebrew_dqxi]") {
    const auto* p = Homebrew::FindPackage(kPackageId);
    REQUIRE(p != nullptr);
    CHECK(p->title == "Dragon Quest XI (English)");
    CHECK(p->author == "World Tree Translation");

    const Mods::Catalog built_in = Mods::DefaultCatalog();
    const Mods::CatalogEntry* e = built_in.Find(kModId);
    REQUIRE(e != nullptr);
    CHECK(e->ServesTitle(kTitleId));
    CHECK(e->requires_pack == Mods::LayerPatches::kRequires);
    CHECK(e->source.type == Mods::Source::Type::GithubRelease);
    CHECK(e->source.tag == "latest");
    CHECK(e->source.asset_pattern == kAssetPattern);
    CHECK(std::string(kLatestUrl) ==
          "https://api.github.com/repos/" + e->source.repo + "/releases/latest");
    // the finished files' places
    CHECK(Mods::MapPath("code.bps", e->rules, kTitleId) == "code.bps");
    CHECK(Mods::MapPath("romfs/a/b.bin", e->rules, kTitleId) == "romfs/a/b.bin");
    CHECK(Mods::MapPath("README.md", e->rules, kTitleId).empty());
    CHECK(Mods::MapPath("banner.bin.bps", e->rules, kTitleId).empty());
}

TEST_CASE("Dragon Quest XI: a live mod list without the entry", "[homebrew][homebrew_dqxi]") {
    const auto live = Mods::ParseCatalog(R"({"schema":1,"mods":[
 {"id":"other","name":"Other","title":"T","title_ids":["0004000000033500"],
  "source":{"type":"github_release","repo":"a/b","tag":"latest","asset_pattern":"*.zip"},
  "install":{"rules":[]}}]})");
    REQUIRE(live.has_value());
    Mods::Library library("/nonexistent/", *live);
    REQUIRE(library.GetCatalog().Find(kModId) == nullptr);
    CHECK(EnsureEntry(library));
    const Mods::Catalog now = library.GetCatalog();
    CHECK(now.mods.size() == 2); // that entry only
    REQUIRE(now.Find(kModId) != nullptr);
    CHECK_FALSE(EnsureEntry(library));

    // the live list's own entry stays as it is
    Mods::Catalog newer = Mods::DefaultCatalog();
    for (auto& m : newer.mods) {
        if (m.id == kModId) {
            m.version = "v9";
        }
    }
    CHECK_FALSE(AddMissingEntry(newer, Mods::DefaultCatalog()));
    CHECK(newer.Find(kModId)->version == "v9");
}

TEST_CASE("Dragon Quest XI: a live mod list without it still offers it", "[homebrew][homebrew_dqxi]") {
    const std::string body = R"({"schema":1,"mods":[{"id":"other","name":"Other",)"
                             R"("title_ids":["0004000000033500"],"author":"T",)"
                             R"("source":{"type":"github_release","repo":"t/o","tag":"latest",)"
                             R"("asset_pattern":"*.zip"},"install":{"rules":[{"from":"romfs/","to":"romfs/"}]}}]})";
    Mods::Library library("/nonexistent/", Mods::DefaultCatalog(),
                          [&](const std::string&, const std::string&, std::size_t) {
                              Mods::HttpReply r;
                              r.status = 200;
                              r.body = body;
                              return r;
                          });
    REQUIRE(library.RefreshCatalogOnce());
    const Mods::Catalog now = library.GetCatalog();
    CHECK(now.mods.size() == 2);
    CHECK(now.Find("other") != nullptr);
    CHECK(now.Find(kModId) != nullptr);
}

TEST_CASE("Dragon Quest XI: the latest release", "[homebrew][homebrew_dqxi]") {
    const auto v1 = ParseLatest(Release("v1", "dqxi-en-v1.zip"));
    REQUIRE(v1.has_value());
    CHECK(v1->tag == "v1");
    CHECK(v1->package);
    const auto none = ParseLatest(Release("v2", "dqxi-fr-v2.zip"));
    REQUIRE(none.has_value());
    CHECK_FALSE(none->package);
    CHECK_FALSE(ParseLatest(Release("v2", "dqxi-en-v2.zip", "true"))->package);
    CHECK_FALSE(ParseLatest(R"({"message":"API rate limit exceeded"})").has_value());
    CHECK_FALSE(ParseLatest("<html>").has_value());

    // v1 -> v1.1 -> v2 -> v10, and never back
    CHECK(Homebrew::ResultOf("v1.1", "v1") == CheckResult::UpdateAvailable);
    CHECK(Homebrew::ResultOf("v2", "v1.1") == CheckResult::UpdateAvailable);
    CHECK(Homebrew::ResultOf("v2", "v1") == CheckResult::UpdateAvailable);
    CHECK(Homebrew::ResultOf("v10", "v2") == CheckResult::UpdateAvailable);
    CHECK(Homebrew::ResultOf("v1", "v1") == CheckResult::NoUpdate);
    CHECK(Homebrew::ResultOf("v1.0", "v1") == CheckResult::NoUpdate);
    CHECK(Homebrew::ResultOf("v1", "v1.1") == CheckResult::NoUpdate);
    CHECK(Homebrew::ResultOf("v1.1", "v2") == CheckResult::NoUpdate);
}

TEST_CASE("Dragon Quest XI: installed is what the mod library says", "[homebrew][homebrew_dqxi]") {
    CHECK(FindInstalled({}) == Installed{});
    Mods::ModInfo other;
    other.id = "other";
    other.managed = true;
    Mods::ModInfo m;
    m.id = kModId;
    m.version = "v1";
    CHECK(FindInstalled({other, m}) == Installed{}); // a loose folder of that name is not it
    m.managed = true;
    CHECK(FindInstalled({other, m}) == Installed{true, true, "v1"});
    m.pending = "activate"; // downloaded for the running game
    CHECK(FindInstalled({m}) == Installed{true, true, "v1"});
    m.pending.clear();
    m.state = Mods::ModState::Inactive; // turned off in the Mods tab
    CHECK(FindInstalled({m}) == Installed{true, false, "v1"});
    m.pending = "remove"; // goes when the game stops
    CHECK(FindInstalled({m}) == Installed{});
}

TEST_CASE("Dragon Quest XI: whether the game list shows the game", "[homebrew][homebrew_dqxi]") {
    const std::string file = "/games/3DS/DQ/game.zcci";
    CHECK(InGameFolders(file, {{"/games/3DS/DQ", false}}));
    CHECK(InGameFolders(file, {{"/games/3DS/DQ/", false}}));
    CHECK(InGameFolders(file, {{"/other", true}, {"/games", true}}));
    CHECK(InGameFolders(file, {{"/games/3DS/", true}}));
    CHECK_FALSE(InGameFolders(file, {{"/games/3DS", false}})); // its subfolders aren't scanned
    CHECK_FALSE(InGameFolders(file, {{"/games/3D", true}}));
    CHECK_FALSE(InGameFolders(file, {{"/games/3DS/DQ/more", true}}));
    CHECK_FALSE(InGameFolders(file, {{"", true}}));
    CHECK_FALSE(InGameFolders(file, {}));
}

TEST_CASE("Dragon Quest XI: progress only goes up", "[homebrew][homebrew_dqxi]") {
    using Phase = Mods::State::Phase;
    Mods::State s;
    CHECK(ProgressOf(s, 0).permille == 0);
    CHECK(ProgressOf(s, 0).text == "Preparing");
    int last = 0;
    const auto up = [&](Phase phase, u64 done, u64 total) {
        s.phase = phase;
        s.done = done;
        s.total = total;
        const auto p = ProgressOf(s, last);
        CHECK(p.permille >= last);
        CHECK(p.permille < 1000);
        last = p.permille;
        return p.text;
    };
    CHECK(up(Phase::Resolving, 0, 0) == "Preparing");
    CHECK(up(Phase::Downloading, 0, 0) == "Downloading");
    CHECK(up(Phase::Downloading, 2000000, 4681419) == "Downloading");
    CHECK(up(Phase::Downloading, 4681419, 4681419) == "Downloading");
    CHECK(up(Phase::Extracting, 0, 0) == "Unpacking");
    CHECK(up(Phase::Installing, 0, 0) == "Building"); // the game is opened
    CHECK(up(Phase::Installing, 1, 2) == "Building");
    CHECK(last > 500);
    CHECK(up(Phase::Installing, 0, 0) == "Installing"); // the files are copied
    CHECK(last == 950);

    // turned on again from the library: nothing is built
    last = 0;
    CHECK(up(Phase::Installing, 0, 0) == "Installing");
}

TEST_CASE("Dragon Quest XI: the state file", "[homebrew][homebrew_dqxi]") {
    State s;
    s.game = "/games/ドラゴン.zcci";
    s.latest_tag = "v1.1";
    s.last_check = 1'800'000'000;
    const State r = ParseState(SerializeState(s));
    CHECK(r.game == s.game);
    CHECK(r.latest_tag == s.latest_tag);
    CHECK(r.last_check == s.last_check);
    CHECK(ParseState("").last_check == 0);
    CHECK(ParseState("{\"game\": 3, \"last_check\": \"x\"}").game.empty());
}
