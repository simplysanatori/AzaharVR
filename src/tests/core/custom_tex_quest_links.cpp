// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// The standalone headsets' texture packs: the link to the pack on in the app's own storage, deleted
// packs out of sight at once.

#ifndef _WIN32
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <thread>
#include <catch2/catch_test_macros.hpp>
#include "common/folder_link.h"
#include "core/custom_tex/delete.h"
#include "core/custom_tex/layers.h"
#include "core/custom_tex/packs.h"

namespace fs = std::filesystem;
using namespace CustomTex;

namespace {
constexpr u64 kTitle = 0x0004000000030200;

struct Place {
    fs::path root = fs::temp_directory_path() / "azahar-quest-links";
    Paths paths;
    Place() {
        fs::remove_all(root);
        paths.load_dir = (root / "load").string();
        setenv("AZAHARVR_TEXTURE_LINKS", (root / "own").string().c_str(), 1);
        for (const char* pack : {"A", "B"}) {
            const fs::path dir = Pack(pack) / "stage";
            fs::create_directories(dir);
            std::ofstream(dir / "tex1_8x8_0123456789ABCDEF_13.png") << pack;
        }
        fs::create_directories(Shared());
    }
    ~Place() {
        unsetenv("AZAHARVR_TEXTURE_LINKS");
        unsetenv("AZAHARVR_PACK_DIR");
        fs::remove_all(root);
    }
    fs::path Pack(const std::string& name) const {
        return root / "load/texture-packs/0004000000030200" / name;
    }
    fs::path Shared() const {
        return root / "load/textures/0004000000030200";
    }
    fs::path Link() const {
        return root / "own/0004000000030200";
    }
};
} // namespace

TEST_CASE("Quest texture links: a pack goes on, over to another and off", "[custom_tex]") {
    Place place;
    for (const char* name : {"A", "B"}) {
        const std::string id = fs::canonical(place.Pack(name)).string();
        REQUIRE(Layers::TurnOn(place.paths, kTitle, id).ok);
        CHECK(fs::is_symlink(place.Link()));
        CHECK_FALSE(fs::is_symlink(place.Shared()));
        CHECK(fs::canonical(LoadFolder(place.paths, kTitle)) == fs::canonical(Layers::Current(place.paths, kTitle).entries.at(0).pack));
    }
    for (const char* name : {"A", "B"}) {
        REQUIRE(Layers::TurnOff(place.paths, kTitle, fs::canonical(place.Pack(name)).string()).ok);
    }
    CHECK_FALSE(fs::exists(fs::symlink_status(place.Link())));
    CHECK(LoadFolder(place.paths, kTitle) == place.Shared().string());
}

TEST_CASE("Quest texture links: a real folder of textures is read and kept", "[custom_tex]") {
    Place place;
    std::ofstream(place.Shared() / "tex1_8x8_1123456789ABCDEF_13.png") << "own";
    CHECK(ActivePack(place.paths, kTitle).has_value());
    const std::string id = fs::canonical(place.Pack("A")).string();
    const Result r = Layers::TurnOn(place.paths, kTitle, id);
    REQUIRE(r.ok);
    CHECK(ListPacks(place.paths, kTitle).size() == 3); // moved into the library
}

TEST_CASE("Quest texture links: a deleted pack is out of sight at once", "[custom_tex]") {
    Place place;
    const std::string id = fs::canonical(place.Pack("A")).string();
    REQUIRE(Layers::TurnOn(place.paths, kTitle, id).ok);
    const auto out = Deletion::Delete(place.paths, kTitle, {id});
    REQUIRE(out.ok);
    CHECK(ListPacks(place.paths, kTitle).size() == 1);
    CHECK_FALSE(fs::exists(place.Pack("A")));
    CHECK_FALSE(fs::exists(fs::symlink_status(place.Link())));
    // what an earlier run left goes too
    fs::create_directories(place.Pack(".deleted-0-old") / "x");
    Deletion::FinishDeletes(place.paths.load_dir);
    const auto gone = [&] {
        for (const auto& e : fs::directory_iterator(place.Pack("B").parent_path())) {
            if (e.path().filename().string().starts_with(".deleted-")) {
                return false;
            }
        }
        return true;
    };
    for (int i = 0; i < 200 && !gone(); i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    CHECK(gone());
}

TEST_CASE("Quest pack folder: packs of both libraries are listed, turned on and deleted", "[custom_tex]") {
    Place place;
    const fs::path own = place.root / "app" / "texture-packs/0004000000030200/C";
    setenv("AZAHARVR_PACK_DIR", (place.root / "app").string().c_str(), 1);
    fs::create_directories(own / "stage");
    std::ofstream(own / "stage/tex1_8x8_2123456789ABCDEF_13.png") << "C";
    REQUIRE(ListPacks(place.paths, kTitle).size() == 3);
    for (const fs::path& pack : {own, place.Pack("A")}) {
        const std::string id = fs::canonical(pack).string();
        REQUIRE(Layers::TurnOn(place.paths, kTitle, id).ok);
        CHECK(Layers::Has(Layers::Current(place.paths, kTitle), id));
        const auto out = Deletion::Delete(place.paths, kTitle, {id});
        CHECK(out.error == "");
        REQUIRE(out.ok);
        CHECK_FALSE(fs::exists(pack));
        CHECK_FALSE(Layers::Has(Layers::Current(place.paths, kTitle), id));
    }
    CHECK(ListPacks(place.paths, kTitle).size() == 1);
    // a real folder of textures moves beside the player's own packs
    fs::create_directories(place.Shared());
    std::ofstream(place.Shared() / "tex1_8x8_1123456789ABCDEF_13.png") << "own";
    Pack b;
    b.path = fs::canonical(place.Pack("B")).string();
    const Result r = Activate(place.paths, kTitle, b);
    REQUIRE(r.ok);
    CHECK(fs::path(r.backed_up).parent_path() == place.Pack("B").parent_path());
}
#endif
