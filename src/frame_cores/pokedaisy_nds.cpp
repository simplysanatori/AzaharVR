// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://pokedaisy.com

#include "frame_cores/pokedaisy_nds.h"

#ifdef HAVE_POKEDAISY_DS

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <exception>
#include <mutex>
#include <thread>
#include <utility>

#include "common/logging/log.h"
#include "common/pokedaisy_companion.h"

#include "companion.h"
#include "companion_ui.h"
#include "data_gen.h"
#include "map_art.h"
#include "pk_nds_field.h"
extern "C" {
#include "pd_canvas.h"
#include "pd_sha1.h"
#include "pd_ui.h"
}

namespace FrameCores {

static_assert(PokeDaisyNds::kCanvasWidth == PD_UI_WIDTH &&
              PokeDaisyNds::kCanvasHeight == PD_UI_HEIGHT);
static_assert(Common::PokeDaisyCompanion::kWidth == 2 * PD_UI_WIDTH &&
              Common::PokeDaisyCompanion::kHeight == 2 * PD_UI_HEIGHT);

namespace {

/// The companion reads the game every 12 frames, as PokeDaisy's own DS hosts do.
constexpr int kReadEvery = 12;

constexpr uint32_t CanvasToRgba(uint32_t px) { // 0xRRGGBB to bytes R, G, B, A
    return 0xFF000000u | ((px & 0xFFu) << 16) | (px & 0xFF00u) | ((px >> 16) & 0xFFu);
}

/// Carts whose header says one of the games the companion reads (its language ports too): only
/// those are hashed. The SHA-1 then decides, as in PokeDaisy.
bool MaybeCompanionCart(const std::vector<uint8_t>& rom) {
    if (rom.size() < 0x200) {
        return false;
    }
    if (pk_nds_field_game_rom(rom.data(), static_cast<uint32_t>(rom.size()))) {
        return true;
    }
    static constexpr std::array<const char*, 7> kCodes{"CPU", "IPK", "IPG", "IRB",
                                                       "IRA", "IRE", "IRD"};
    return std::any_of(kCodes.begin(), kCodes.end(), [&](const char* code) {
        return std::memcmp(rom.data() + 0x0C, code, 3) == 0;
    });
}

// The field read's memory: main RAM, read only. One game runs at a time, on one thread.
thread_local const uint8_t* t_ram = nullptr;
thread_local std::size_t t_ram_size = 0;
std::atomic<uint64_t> g_refused_writes{0};

uint32_t ReadRam32(uint32_t addr) {
    if ((addr & 0xFF000000u) != 0x02000000u || !t_ram || t_ram_size == 0) {
        return 0;
    }
    const std::size_t mask = t_ram_size - 1;
    uint32_t v = 0;
    for (uint32_t i = 0; i < 4; i++) {
        v |= static_cast<uint32_t>(t_ram[(addr + i) & mask]) << (8 * i);
    }
    return v;
}

void RefuseWrite32(uint32_t /*addr*/, uint32_t /*value*/) {
    g_refused_writes.fetch_add(1, std::memory_order_relaxed);
}

// The instance that is the shared companion's Source now.
std::mutex g_active_mutex;
PokeDaisyNds* g_active = nullptr;

template <typename R, typename F>
R WithActive(R none, F&& f) {
    std::lock_guard lock(g_active_mutex);
    return g_active ? f(*g_active) : none;
}

const Common::PokeDaisyCompanion::Source kSource{
    Common::PokeDaisyCompanion::System::Nds,
    [] { return WithActive(false, [](PokeDaisyNds& c) { return c.Supported(); }); },
    [] { return WithActive(false, [](PokeDaisyNds& c) { return c.GameWantsTouch(); }); },
    [] { return WithActive(uint64_t{0}, [](PokeDaisyNds& c) { return c.Generation(); }); },
    [](uint32_t* rgba) {
        return WithActive(false, [rgba](PokeDaisyNds& c) { return c.Render(rgba); });
    },
    [](float u, float v) {
        return WithActive(false, [u, v](PokeDaisyNds& c) { return c.Tap(u, v); });
    },
};

} // namespace

struct PokeDaisyNds::State {
    std::string settings_dir;
    std::thread worker;
    std::atomic<bool> cancel{false};
    std::atomic<bool> ready{false};
    std::atomic<bool> wants_touch{false};
    std::atomic<uint64_t> generation{1};

    // Set once by the worker before `ready`, then read only.
    DsGame game = DsGame::Unsupported;
    const PkNdsFieldGame* field = nullptr;

    // Emulation thread only.
    std::vector<uint8_t> ram_copy;
    int frames = 0;

    // The companion: its pages and what they show (`ui_mutex`).
    std::mutex ui_mutex;
    DsCompanionUi ui;
    DsCompanion snapshot;
    DsMapArt map;
    std::vector<std::vector<uint32_t>> icons;
    std::array<uint32_t, PD_UI_WIDTH * PD_UI_HEIGHT> canvas_px{};
    pd_canvas canvas{};

    void Draw() { // ui_mutex held
        ui.draw(&canvas, snapshot, true, map, icons);
    }

    void Ready(DsGame g, bool soul_silver, const PkNdsFieldGame* f, DsMapArt m,
               std::vector<std::vector<uint32_t>> i, DsDexArt dex) {
        {
            std::lock_guard lock(ui_mutex);
            game = g;
            field = f;
            map = std::move(m);
            icons = std::move(i);
            pd_canvas_init(&canvas, PD_UI_WIDTH, PD_UI_HEIGHT, canvas_px.data());
            // No box moves, no host links: the companion's pages only, read only.
            ui.init(settings_dir, 0, true);
            ui.set_game(game, soul_silver);
            ui.dexArt = std::move(dex);
            snapshot = {};
            snapshot.game = game;
        }
        ready.store(true, std::memory_order_release);
        generation.fetch_add(1, std::memory_order_release);
    }
};

PokeDaisyNds::PokeDaisyNds(std::string settings_dir) : state(std::make_unique<State>()) {
    state->settings_dir = std::move(settings_dir);
    std::lock_guard lock(g_active_mutex);
    g_active = this;
}

PokeDaisyNds::~PokeDaisyNds() {
    Common::PokeDaisyCompanion::Clear(&kSource);
    {
        std::lock_guard lock(g_active_mutex);
        if (g_active == this) {
            g_active = nullptr;
        }
    }
    state->cancel.store(true, std::memory_order_release);
    if (state->worker.joinable()) {
        state->worker.join();
    }
}

void PokeDaisyNds::StartCart(std::vector<uint8_t> rom) {
    if (!MaybeCompanionCart(rom)) {
        return;
    }
    State* s = state.get();
    s->worker = std::thread([s, rom = std::move(rom)]() mutable {
        pd_sha1 hash;
        pd_sha1_init(&hash);
        pd_sha1_update(&hash, rom.data(), rom.size());
        char hex[41];
        pd_sha1_hex(&hash, hex);
        // A language port reads as its US game, with its own globals (ds_open_cart).
        const char* cart = ds_open_cart(hex);
        const DsGame game = ds_companion_game(cart);
        if (game == DsGame::Unsupported || s->cancel.load(std::memory_order_acquire)) {
            return;
        }
        const bool soul_silver = std::strcmp(cart, pd_ds_data::soulSilverSha1) == 0;
        const PkNdsFieldGame* field =
            pk_nds_field_game_rom(rom.data(), static_cast<uint32_t>(rom.size()));
        try {
            DsMapArt map = ds_map_art(rom, game);
            auto icons = ds_party_icons(rom, game);
            DsDexArt dex = ds_dex_art(rom, game);
            rom = {}; // no second cart-sized buffer while the game runs
            if (s->cancel.load(std::memory_order_acquire)) {
                return;
            }
            s->Ready(game, soul_silver, field, std::move(map), std::move(icons), std::move(dex));
        } catch (const std::exception& e) {
            LOG_ERROR(Core, "PokeDaisy DS: the cart's art could not be read: {}", e.what());
            return;
        }
        LOG_INFO(Core, "PokeDaisy DS: companion for {} (field read: {})", hex,
                 field ? field->name : "none");
        Common::PokeDaisyCompanion::Set(&kSource);
    });
}

void PokeDaisyNds::StartKnown(int game, const char* field_code, int field_revision) {
    const PkNdsFieldGame* field =
        field_code ? pk_nds_field_game(field_code, field_revision) : nullptr;
    state->Ready(static_cast<DsGame>(game), false, field, {}, {}, {});
    Common::PokeDaisyCompanion::Set(&kSource);
}

void PokeDaisyNds::AfterFrame(const uint8_t* main_ram, std::size_t size) {
    State& s = *state;
    if (!s.ready.load(std::memory_order_acquire) || !main_ram || size == 0) {
        return;
    }
    // The companion covers the touch screen only on the overworld, in a battle or over a field
    // menu that doesn't want it. Anywhere else (the title, the intro, a cart with no field
    // table) the game keeps its touch screen.
    bool touch = true;
    if (s.field) {
        t_ram = main_ram;
        t_ram_size = size;
        const int bits = pk_nds_field_state(s.field, &ReadRam32, &RefuseWrite32, 0);
        t_ram = nullptr;
        t_ram_size = 0;
        constexpr int kField = PK_NDS_FIELD_SCREEN | PK_NDS_FIELD_BATTLE | PK_NDS_FIELD_MENU;
        touch = (bits & PK_NDS_FIELD_TOUCH) != 0 || (bits & kField) == 0;
    }
    if (touch != s.wants_touch.exchange(touch, std::memory_order_acq_rel)) {
        s.generation.fetch_add(1, std::memory_order_release);
    }
    if (s.frames++ % kReadEvery != 0) {
        return;
    }
    // PokeDaisy's readers get a copy: nothing they do can reach the game.
    s.ram_copy.assign(main_ram, main_ram + size);
    DsCompanion next = ds_read_companion(s.ram_copy.data(), s.ram_copy.size(), s.game);
    std::lock_guard lock(s.ui_mutex);
    ds_read_boxes(s.ram_copy.data(), s.ram_copy.size(), s.game, next, &s.ui.dexArt);
    // A read can catch the newer games' save mid decryption: the last whole one stays (as
    // PokeDaisy's Windows core keeps it).
    if (next.valid || s.game == DsGame::Platinum) {
        s.snapshot = std::move(next);
        s.generation.fetch_add(1, std::memory_order_release);
    }
    ds_map_update(s.map, s.snapshot);
}

void PokeDaisyNds::Forget() {
    state->frames = 0;
    pk_nds_field_reset_wild();
}

bool PokeDaisyNds::Supported() const {
    return state->ready.load(std::memory_order_acquire);
}

bool PokeDaisyNds::GameWantsTouch() const {
    return state->wants_touch.load(std::memory_order_acquire);
}

uint64_t PokeDaisyNds::Generation() const {
    return state->generation.load(std::memory_order_acquire);
}

bool PokeDaisyNds::RenderCanvas(uint32_t* rgba) {
    State& s = *state;
    if (!Supported()) {
        return false;
    }
    std::lock_guard lock(s.ui_mutex);
    s.Draw();
    std::transform(s.canvas_px.begin(), s.canvas_px.end(), rgba, CanvasToRgba);
    return true;
}

bool PokeDaisyNds::Render(uint32_t* rgba) {
    State& s = *state;
    if (!Supported()) {
        return false;
    }
    std::lock_guard lock(s.ui_mutex);
    s.Draw();
    const int w = PD_UI_WIDTH;
    for (int y = 0; y < PD_UI_HEIGHT; y++) {
        uint32_t* row = rgba + static_cast<std::size_t>(2 * y) * (2 * w);
        for (int x = 0; x < w; x++) {
            const uint32_t px = CanvasToRgba(s.canvas_px[static_cast<std::size_t>(y * w + x)]);
            row[2 * x] = px;
            row[2 * x + 1] = px;
        }
        std::memcpy(row + 2 * w, row, sizeof(uint32_t) * 2 * w);
    }
    return true;
}

bool PokeDaisyNds::Tap(float u, float v) {
    State& s = *state;
    if (!Supported()) {
        return false;
    }
    const int x = std::clamp(static_cast<int>(u * PD_UI_WIDTH), 0, PD_UI_WIDTH - 1);
    const int y = std::clamp(static_cast<int>(v * PD_UI_HEIGHT), 0, PD_UI_HEIGHT - 1);
    std::lock_guard lock(s.ui_mutex);
    const pd_tab before = s.ui.frame.tab;
    // PokeDaisy acts on a press when the pointer comes up, after a draw saw it down.
    s.ui.touch(x, y, true);
    s.Draw();
    s.ui.touch(x, y, false);
    // Its SETTINGS page is the desktop app's (playback, shaders, editing rows), not ours: the
    // menu's PokeDaisy rows are the settings here, so its gear leads nowhere.
    if (s.ui.frame.tab == PD_TAB_SETTINGS) {
        s.ui.frame.tab = before;
        s.ui.frame.overlay = PD_OVERLAY_NONE;
    }
    s.generation.fetch_add(1, std::memory_order_release);
    return true;
}

uint64_t PokeDaisyNds::RefusedWrites() const {
    return g_refused_writes.load(std::memory_order_relaxed);
}

} // namespace FrameCores

#endif // HAVE_POKEDAISY_DS
