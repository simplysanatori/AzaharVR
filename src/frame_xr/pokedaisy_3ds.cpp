// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://pokedaisy.com

#include "frame_xr/pokedaisy_3ds.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <cstdlib>
#include <mutex>
#include <thread>

#include "common/frame_emu_poll.h"
#include "common/frame_test_switches.h"
#include "common/logging/log.h"
#include "common/pokedaisy_companion.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/file_sys/romfs_reader.h"
#include "core/hle/kernel/process.h"
#include "core/memory.h"
#include "frame_xr/input/pokedaisy_3ds.h"
#include "frame_xr/input/pokedaisy_3ds_romfs.h"
#include "frame_xr/menu/pokedaisy_companion.h"

namespace FrameXr::PokeDaisy3ds {

namespace {

namespace PD = Input::PokeDaisy3ds;

constexpr const char* kSwitchCamera = "AZAHARFRAME_PD3DS_CAMERA";
constexpr const char* kSwitchZoom = "AZAHARFRAME_PD3DS_ZOOM";
constexpr int64_t kStaleStickNs = 200'000'000;

int64_t NowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

bool SwitchCameraOn() {
    if (const auto v = Common::FrameTestSwitches::Value(kSwitchCamera)) {
        return *v == "1";
    }
    return Settings::values.vr_pd3ds_camera.GetValue();
}

float SwitchZoomFactor() {
    if (const auto v = Common::FrameTestSwitches::Value(kSwitchZoom); v && !v->empty()) {
        char* end = nullptr;
        const float parsed = std::strtof(v->c_str(), &end);
        if (end != v->c_str() && parsed >= 1.0f && parsed <= 2.0f) {
            return parsed;
        }
    }
    const u32 idx = Settings::values.vr_pd3ds_zoom.GetValue();
    return idx < PD::FieldCamera::kZoomSteps.size() ? PD::FieldCamera::kZoomSteps[idx] : 1.0f;
}

bool SwitchCompanionOn() {
    return Common::PokeDaisyCompanion::CompanionOn();
}

class GuestMemory final : public PD::Reader, public PD::Writer {
public:
    GuestMemory(Memory::MemorySystem& memory, const Kernel::Process& process)
        : memory_(memory), process_(process) {}

    bool ReadBytes(uint32_t addr, uint8_t* out, std::size_t len) const override {
        for (std::size_t i = 0; i < len; ++i) {
            const VAddr va = static_cast<VAddr>(addr) + static_cast<VAddr>(i);
            if (!memory_.IsValidVirtualAddress(process_, va)) {
                return false;
            }
            out[i] = memory_.Read8(va);
        }
        return true;
    }

    bool WriteBytes(uint32_t addr, const uint8_t* data, std::size_t len) override {
        for (std::size_t i = 0; i < len; ++i) {
            const VAddr va = static_cast<VAddr>(addr) + static_cast<VAddr>(i);
            if (!memory_.IsValidVirtualAddress(process_, va)) {
                return false;
            }
        }
        for (std::size_t i = 0; i < len; ++i) {
            const VAddr va = static_cast<VAddr>(addr) + static_cast<VAddr>(i);
            memory_.Write8(va, data[i]);
        }
        return true;
    }

private:
    Memory::MemorySystem& memory_;
    const Kernel::Process& process_;
};

std::mutex g_mutex;
uint64_t g_title_id = 0;
uint64_t g_run_serial = 0;
const PD::GameConfig* g_config = nullptr;
std::shared_ptr<FileSys::RomFSReader> g_romfs;
PD::FieldCamera g_camera;
float g_stick_x = 0.0f;
float g_stick_y = 0.0f;
int64_t g_stick_ns = 0;
int64_t g_last_vblank_ns = 0;
int g_scene_div = 0;
int g_sample_div = 0;
PD::Scene g_scene = PD::Scene::Unknown;
bool g_field_active = false;

// Companion live data + RomFS database (protected by g_mutex)
std::shared_ptr<const PD::CartDatabase> g_db = std::make_shared<PD::CartDatabase>();
uint8_t g_db_requested_lang = 0;
bool g_db_loading = false;
std::thread g_load_thread;
std::atomic<bool> g_cancel_load{false};
PD::CompanionSample g_sample;
PD::BattleSnapshot g_battle;
Menu::CompanionViewState g_view;
// The companion's renderer: made at the first draw (the VR layer's thread), kept while the game runs.
std::unique_ptr<Menu::PokeDaisyCompanion> g_renderer;
Menu::PokeDaisyCompanion* g_last_renderer = nullptr;
std::atomic<uint64_t> g_comp_gen{0};
std::atomic<bool> g_supported{false};
std::atomic<float> g_circle_pad_turn_deg{0.0f};
std::atomic<bool> g_auto_yielded{false};
std::atomic<bool> g_user_yielded{false};

void JoinRomFsThread() {
    g_cancel_load.store(true, std::memory_order_release);
    std::thread to_join;
    {
        std::lock_guard lock(g_mutex);
        to_join = std::move(g_load_thread);
    }
    if (to_join.joinable()) {
        to_join.join();
    }
}

void MaybeStartRomFsLoadLocked(uint8_t language, std::thread& old_thread_to_join) {
    if (!g_romfs || g_db_loading) {
        return;
    }
    const uint8_t lang = (language >= 1 && language <= 8) ? language : 2;
    if (g_db && g_db->loaded && g_db->language == lang) {
        return;
    }
    if (g_db_requested_lang == lang) {
        return;
    }
    if (g_load_thread.joinable()) {
        old_thread_to_join = std::move(g_load_thread);
    }
    g_db_loading = true;
    g_db_requested_lang = lang;
    g_cancel_load.store(false, std::memory_order_release);
    const uint64_t title = g_title_id;
    const uint64_t serial = g_run_serial;
    auto romfs = g_romfs;

    g_load_thread = std::thread([romfs = std::move(romfs), title, serial, lang]() {
        PD::RomFsView view;
        auto db = std::make_shared<PD::CartDatabase>();
        if (!g_cancel_load.load(std::memory_order_acquire)) {
            const bool opened = view.Open(
                [&romfs](uint64_t off, std::size_t len, uint8_t* out) {
                    return romfs->ReadFile(static_cast<std::size_t>(off), len, out);
                },
                romfs->GetSize());
            if (opened && !g_cancel_load.load(std::memory_order_acquire)) {
                *db = PD::LoadCartDatabase(view, PD::LayoutForTitle(title), lang);
                LOG_INFO(Frontend,
                         "pokedaisy3ds: loaded cart RomFS database (title={:016X}, lang={}, "
                         "species={}, moves={}, items={}, zones={})",
                         title, lang, db->species_names.size(), db->moves.size(),
                         db->item_names.size(), db->zone_to_place.size());
            } else if (!opened) {
                LOG_WARNING(Frontend, "pokedaisy3ds: could not open RomFS for title {:016X}",
                            title);
            }
        }
        std::lock_guard lock(g_mutex);
        if (g_run_serial == serial && !g_cancel_load.load(std::memory_order_acquire)) {
            g_db = std::move(db);
            g_db_loading = false;
            g_comp_gen.fetch_add(1, std::memory_order_release);
        } else {
            g_db_loading = false;
            if (g_run_serial == serial) {
                g_db_requested_lang = 0; // cancelled (VR ended): the next look at the game asks again
            }
        }
    });
}

void OnVBlank(int64_t /*ticks*/) {
    if (!g_supported.load(std::memory_order_acquire)) {
        return;
    }
    auto& system = Core::System::GetInstance();
    if (!system.IsPoweredOn()) {
        return;
    }
    const auto process = system.Kernel().GetCurrentProcess();
    if (!process) {
        return;
    }

    const bool cam_on = SwitchCameraOn();
    const float zoom = SwitchZoomFactor();
    const bool any_cam = cam_on || zoom > 1.0f;
    const bool comp_on = SwitchCompanionOn();

    const PD::GameConfig* cfg = nullptr;
    uint64_t serial = 0;
    int64_t now = NowNs();
    float dt = 1.0f / 60.0f;
    bool check_scene = false;
    bool sample_party = false;
    bool sample_battle = false;
    PD::Scene scene_now = PD::Scene::Unknown;
    bool field_active_now = false;
    bool run_camera = false;
    float stick_x = 0.0f;
    float stick_y = 0.0f;
    int64_t stick_ns = 0;

    {
        std::lock_guard lock(g_mutex);
        if (!g_config) {
            return;
        }
        if (!any_cam && !g_camera.HasWritten() && !comp_on) {
            g_circle_pad_turn_deg.store(0.0f, std::memory_order_release);
            return;
        }
        cfg = g_config;
        serial = g_run_serial;
        dt = (g_last_vblank_ns == 0) ? (1.0f / 60.0f)
                                     : static_cast<float>(now - g_last_vblank_ns) / 1e9f;
        g_last_vblank_ns = now;
        check_scene = (g_scene_div++ % 6 == 0);
        scene_now = g_scene;
        field_active_now = g_field_active;
        run_camera = any_cam || g_camera.HasWritten();
        stick_x = g_stick_x;
        stick_y = g_stick_y;
        stick_ns = g_stick_ns;
        if (comp_on) {
            const int tick = g_sample_div++;
            sample_party = (tick % 30 == 0);
            sample_battle = (tick % 10 == 0);
        }
    }

    GuestMemory mem(system.Memory(), *process);

    // 1. Re-check CRO module chain every 6 VBlanks (~10 Hz) unlocked.
    if (check_scene) {
        const auto mods = PD::ReadModuleNames(cfg->static_module, mem);
        const PD::Scene next_scene = PD::ClassifyScene(*cfg, mods, mem);
        if (next_scene != PD::Scene::Unknown) {
            const bool left_field = (scene_now == PD::Scene::Field && next_scene != PD::Scene::Field);
            scene_now = next_scene;
            if (left_field) {
                g_user_yielded.store(false, std::memory_order_release);
            }
        }
        field_active_now = (scene_now == PD::Scene::Field || scene_now == PD::Scene::Menu);
        const bool auto_yield =
            (scene_now == PD::Scene::Menu || scene_now == PD::Scene::Battle ||
             scene_now == PD::Scene::Screen);
        g_auto_yielded.store(auto_yield, std::memory_order_release);
        std::lock_guard lock(g_mutex);
        if (g_run_serial == serial) {
            g_scene = scene_now;
            g_field_active = field_active_now;
        }
    }

    // 2. Field camera & zoom
    if (run_camera) {
        const bool fresh_stick =
            cam_on && (stick_ns != 0) && ((now - stick_ns) < kStaleStickNs);
        PD::CameraInput in;
        in.enabled = any_cam;
        in.field_active = field_active_now;
        in.stick_x = fresh_stick ? stick_x : 0.0f;
        in.stick_y = fresh_stick ? stick_y : 0.0f;
        in.target_zoom = zoom;
        in.reset_angles = !cam_on;

        std::lock_guard lock(g_mutex);
        if (g_run_serial == serial && g_config) {
            g_camera.Step(*g_config, mem, mem, in, dt);
            g_circle_pad_turn_deg.store(g_camera.CirclePadTurnDeg(), std::memory_order_release);
        }
    } else {
        g_circle_pad_turn_deg.store(0.0f, std::memory_order_release);
    }

    // 3. Companion RAM sampling (~2 Hz for party/bag/zone, ~6 Hz for live battle state) unlocked.
    if (comp_on) {
        std::thread old_loader;
        if (sample_party) {
            auto sample = PD::ReadSample(*cfg, mem);
            std::lock_guard lock(g_mutex);
            if (g_run_serial == serial) {
                if (sample) {
                    const uint8_t lang = sample->language;
                    g_sample = std::move(*sample);
                    MaybeStartRomFsLoadLocked(lang, old_loader);
                    g_comp_gen.fetch_add(1, std::memory_order_release);
                } else {
                    MaybeStartRomFsLoadLocked(2, old_loader);
                }
            }
        }
        if (old_loader.joinable()) {
            old_loader.join();
        }
        if (sample_battle) {
            if (scene_now == PD::Scene::Battle) {
                PD::BattleSnapshot next_battle = PD::ReadBattleSnapshot(*cfg, mem);
                std::lock_guard lock(g_mutex);
                if (g_run_serial == serial) {
                    const bool was_active = g_battle.active;
                    g_battle = std::move(next_battle);
                    if (g_battle.active && !was_active && !Common::PokeDaisyCompanion::OnSecondaryScreen()) {
                        g_view.tab = Menu::CompanionTab::Battle;
                    }
                    g_comp_gen.fetch_add(1, std::memory_order_release);
                }
            } else {
                std::lock_guard lock(g_mutex);
                if (g_run_serial == serial && g_battle.active) {
                    g_battle = {};
                    if (g_view.tab == Menu::CompanionTab::Battle) {
                        g_view.tab = Menu::CompanionTab::Party;
                    }
                    g_comp_gen.fetch_add(1, std::memory_order_release);
                }
            }
        }
    }
}

} // namespace

namespace {

bool CompanionTap(float u, float v) {
    std::lock_guard lock(g_mutex);
    if (!g_last_renderer) {
        return false;
    }
    g_view.secondary_mode = Common::PokeDaisyCompanion::OnSecondaryScreen();
    g_view.user_yield_requested = false;
    const bool changed = g_last_renderer->OnTap(u, v, g_view);
    if (g_view.user_yield_requested) {
        g_user_yielded.store(true, std::memory_order_release);
    }
    if (changed) {
        g_comp_gen.fetch_add(1, std::memory_order_release);
    }
    return changed;
}

bool CompanionRender(uint32_t* rgba) {
    uint64_t title_id = 0;
    std::shared_ptr<const PD::CartDatabase> db;
    PD::CompanionSample sample;
    PD::BattleSnapshot battle;
    Menu::CompanionViewState view;
    Menu::PokeDaisyCompanion* renderer = nullptr;
    {
        std::lock_guard lock(g_mutex);
        if (!g_renderer) {
            g_renderer = std::make_unique<Menu::PokeDaisyCompanion>();
        }
        renderer = g_renderer.get();
        g_view.secondary_mode = Common::PokeDaisyCompanion::OnSecondaryScreen();
        g_last_renderer = renderer;
        title_id = g_title_id;
        db = g_db;
        sample = g_sample;
        battle = g_battle;
        view = g_view;
    }
    static const PD::CartDatabase kEmptyDb{};
    renderer->Draw(title_id, db ? *db : kEmptyDb, sample, battle, view);
    std::memcpy(rgba, renderer->Pixels(),
                std::size_t{Common::PokeDaisyCompanion::kWidth} *
                    Common::PokeDaisyCompanion::kHeight * 4);
    return true;
}

static_assert(Menu::PokeDaisyCompanion::kWidth == Common::PokeDaisyCompanion::kWidth &&
              Menu::PokeDaisyCompanion::kHeight == Common::PokeDaisyCompanion::kHeight);

const Common::PokeDaisyCompanion::Source kSource{
    Common::PokeDaisyCompanion::System::N3ds,
    [] { return g_supported.load(std::memory_order_acquire); },
    [] {
        return g_auto_yielded.load(std::memory_order_acquire) ||
               g_user_yielded.load(std::memory_order_acquire);
    },
    [] { return g_comp_gen.load(std::memory_order_acquire); },
    &CompanionRender,
    &CompanionTap,
};

} // namespace

void OnGameBoot(uint64_t title_id, std::shared_ptr<FileSys::RomFSReader> romfs) {
    Common::FrameEmuPoll::SetPokeDaisy(nullptr);
    Common::FrameEmuPoll::SetBeforeSaveState(nullptr);
    g_supported.store(false, std::memory_order_release);
    JoinRomFsThread();

    const PD::GameConfig* cfg = PD::ConfigFor(title_id);
    {
        std::lock_guard lock(g_mutex);
        ++g_run_serial;
        g_title_id = title_id;
        g_config = cfg;
        g_romfs = (cfg != nullptr) ? std::move(romfs) : nullptr;
        g_camera.Reset();
        g_stick_x = 0.0f;
        g_stick_y = 0.0f;
        g_stick_ns = 0;
        g_last_vblank_ns = 0;
        g_scene_div = 0;
        g_sample_div = 0;
        g_scene = PD::Scene::Unknown;
        g_field_active = false;
        g_db = std::make_shared<PD::CartDatabase>();
        g_db_requested_lang = 0;
        g_db_loading = false;
        g_sample = {};
        g_battle = {};
        g_view = {};
        g_last_renderer = nullptr;
    }
    g_cancel_load.store(false, std::memory_order_release);
    g_circle_pad_turn_deg.store(0.0f, std::memory_order_release);
    g_auto_yielded.store(false, std::memory_order_release);
    g_user_yielded.store(false, std::memory_order_release);
    g_comp_gen.fetch_add(1, std::memory_order_release);
    g_supported.store(cfg != nullptr, std::memory_order_release);
    Common::FrameEmuPoll::SetPokeDaisy(cfg != nullptr ? &OnVBlank : nullptr);
    Common::FrameEmuPoll::SetBeforeSaveState(cfg != nullptr ? &RestoreForSaveState : nullptr);
    if (cfg != nullptr) {
        Common::PokeDaisyCompanion::Set(&kSource);
    } else {
        Common::PokeDaisyCompanion::Clear(&kSource);
    }
}

void OnGameStop() {
    Common::PokeDaisyCompanion::Clear(&kSource);
    Common::FrameEmuPoll::SetPokeDaisy(nullptr);
    Common::FrameEmuPoll::SetBeforeSaveState(nullptr);
    g_supported.store(false, std::memory_order_release);
    g_circle_pad_turn_deg.store(0.0f, std::memory_order_release);
    g_auto_yielded.store(false, std::memory_order_release);
    g_user_yielded.store(false, std::memory_order_release);
    JoinRomFsThread();
    std::lock_guard lock(g_mutex);
    ++g_run_serial;
    g_config = nullptr;
    g_romfs.reset();
    g_camera.Reset();
    g_db = std::make_shared<PD::CartDatabase>();
    g_db_requested_lang = 0;
    g_db_loading = false;
    g_sample = {};
    g_battle = {};
    g_last_renderer = nullptr;
}

void Shutdown() {
    JoinRomFsThread();
}

bool SupportedGameRunning() {
    return g_supported.load(std::memory_order_acquire);
}

bool CameraEnabled() {
    return SupportedGameRunning() && SwitchCameraOn();
}

void PublishStick(float right_x, float right_y) {
    std::lock_guard lock(g_mutex);
    g_stick_x = right_x;
    g_stick_y = right_y;
    g_stick_ns = NowNs();
}

float CirclePadTurnDeg() {
    return g_circle_pad_turn_deg.load(std::memory_order_acquire);
}

void RestoreForSaveState() {
    if (!g_supported.load(std::memory_order_acquire)) {
        return;
    }
    auto& system = Core::System::GetInstance();
    if (!system.IsPoweredOn()) {
        return;
    }
    const auto process = system.Kernel().GetCurrentProcess();
    if (!process) {
        return;
    }
    std::lock_guard lock(g_mutex);
    if (!g_config || !g_camera.HasWritten()) {
        return;
    }
    GuestMemory mem(system.Memory(), *process);
    g_camera.RestoreVanilla(*g_config, mem, mem);
}

} // namespace FrameXr::PokeDaisy3ds
