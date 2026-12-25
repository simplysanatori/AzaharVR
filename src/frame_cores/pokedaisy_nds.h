// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://pokedaisy.com
//
// PokeDaisy's DS companion over a DS game NdsCore runs: PokeDaisy's desktop DS companion
// (externals/pokedaisy_cmake's pokedaisy_nds) fed from the game's main RAM, read only. While a
// cart it knows runs, it is the shared PokeDaisy Companion's Source (common/pokedaisy_companion.h):
// the VR layer, the taps and the menu are the 3DS companion's.
//
// It never writes the game's memory: the companion reads a copy of main RAM, and the field read
// gets a write function that refuses and counts (RefusedWrites). The game-editing features
// (PokeDaisy's pk_nds_call, its box moves, Wild Encounters) are not wired.

#pragma once

#ifdef HAVE_POKEDAISY_DS

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace FrameCores {

class PokeDaisyNds {
public:
    /// The canvas PokeDaisy draws (PD_UI_WIDTH x PD_UI_HEIGHT).
    static constexpr int kCanvasWidth = 320;
    static constexpr int kCanvasHeight = 240;

    /// `settings_dir`: where PokeDaisy's companion keeps its settings file (a pokedaisy-ds
    /// folder in it); empty: none.
    explicit PokeDaisyNds(std::string settings_dir);
    ~PokeDaisyNds();

    PokeDaisyNds(const PokeDaisyNds&) = delete;
    PokeDaisyNds& operator=(const PokeDaisyNds&) = delete;

    /// At Load (DS mode only): the cart file's bytes. A cart PokeDaisy's companion doesn't know
    /// by its header is dropped at once; else it is hashed (SHA-1, as PokeDaisy tells carts apart)
    /// and its art read on a thread of its own, and the companion comes once that's done.
    void StartCart(std::vector<uint8_t> rom);
    /// Tests: as StartCart found `game` (companion.h's DsGame) with no art. `field_code`: the
    /// header's game code for the field read, or null for none.
    void StartKnown(int game, const char* field_code = nullptr, int field_revision = 0);

    /// Emulation thread, after each frame: reads `main_ram` (never writes it).
    void AfterFrame(const uint8_t* main_ram, std::size_t size);
    /// After a reset or a state load: the next frame reads again.
    void Forget();

    /// A cart the companion knows, its art read.
    bool Supported() const;
    /// The game wants its touch screen now (the field read's PK_NDS_FIELD_TOUCH).
    bool GameWantsTouch() const;
    uint64_t Generation() const;
    /// Common::PokeDaisyCompanion::kWidth x kHeight RGBA pixels (the canvas at twice its size).
    bool Render(uint32_t* rgba);
    /// kCanvasWidth x kCanvasHeight RGBA pixels.
    bool RenderCanvas(uint32_t* rgba);
    /// A press at [0,1] x [0,1] of the picture: PokeDaisy's pointer down and up there.
    bool Tap(float u, float v);

    /// Writes to the game's memory the field read asked for and was refused (tests: always 0
    /// asked while the companion is read only).
    uint64_t RefusedWrites() const;

private:
    struct State;
    std::unique_ptr<State> state;
};

} // namespace FrameCores

#endif // HAVE_POKEDAISY_DS
