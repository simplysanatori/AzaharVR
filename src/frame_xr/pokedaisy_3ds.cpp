// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://github.com/lidor30/pokedaisy

#include "frame_xr/pokedaisy_3ds.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <thread>

#include "common/frame_emu_poll.h"
#include "common/frame_test_switches.h"
#include "common/logging/log.h"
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
constexpr const char* kSwitchCompanion = "AZAHARFRAME_PD3DS_COMPANION";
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
    if (const auto v = Common::FrameTestSwitches::Value(kSwitchCompanion)) {
        return *v == "1";
    }
    return Settings::values.vr_pd3ds_companion.GetValue();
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
PD::CartDatabase g_db;
uint8_t g_db_requested_lang = 0;
bool g_db_loading = false;
PD::CompanionSample g_sample;
PD::BattleSnapshot g_battle;
Menu::CompanionViewState g_view;
Menu::PokeDaisyCompanion* g_last_renderer = nullptr;
std::atomic<uint64_t> g_comp_gen{0};
std::atomic<bool> g_supported{false};
std::atomic<float> g_circle_pad_turn_deg{0.0f};
std::atomic<bool> g_auto_yielded{false};
std::atomic<bool> g_user_yielded{false};

void MaybeStartRomFsLoadLocked(uint8_t language) {
    if (!g_romfs || g_db_loading) {
        return;
    }
    const uint8_t lang = (language >= 1 && language <= 8) ? language : 2;
    if (g_db.loaded && g_db.language == lang) {
        return;
    }
    if (g_db_requested_lang == lang) {
        return;
    }
    g_db_loading = true;
    g_db_requested_lang = lang;
    const uint64_t title = g_title_id;
    const uint64_t serial = g_run_serial;
    auto romfs = g_romfs;

    std::thread([romfs = std::move(romfs), title, serial, lang]() {
        PD::RomFsView view;
        PD::CartDatabase db;
        const bool opened = view.Open(
            [&romfs](uint64_t off, std::size_t len, uint8_t* out) {
                return romfs->ReadFile(static_cast<std::size_t>(off), len, out);
            },
            romfs->GetSize());
        if (opened) {
            db = PD::LoadCartDatabase(view, PD::LayoutForTitle(title), lang);
            LOG_INFO(Frontend, "pokedaisy3ds: loaded cart RomFS database (title={:016X}, lang={}, "
                               "species={}, moves={}, items={}, zones={})",
                     title, lang, db.species_names.size(), db.moves.size(), db.item_names.size(),
                     db.zone_to_place.size());
        } else {
            LOG_WARNING(Frontend, "pokedaisy3ds: could not open RomFS for title {:016X}", title);
        }
        std::lock_guard lock(g_mutex);
        if (g_run_serial == serial) {
            g_db = std::move(db);
            g_db_loading = false;
            g_comp_gen.fetch_add(1, std::memory_order_release);
        }
    }).detach();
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

    std::lock_guard lock(g_mutex);
    if (!g_config) {
        return;
    }

    const bool cam_on = SwitchCameraOn();
    const float zoom = SwitchZoomFactor();
    const bool any_cam = cam_on || zoom > 1.0f;
    const bool comp_on = SwitchCompanionOn();

    if (!any_cam && !g_camera.HasWritten() && !comp_on) {
        g_circle_pad_turn_deg.store(0.0f, std::memory_order_release);
        return;
    }

    GuestMemory mem(system.Memory(), *process);
    const int64_t now = NowNs();
    const float dt = (g_last_vblank_ns == 0)
                         ? (1.0f / 60.0f)
                         : static_cast<float>(now - g_last_vblank_ns) / 1e9f;
    g_last_vblank_ns = now;

    // Re-check CRO module chain every 6 VBlanks (~10 Hz, matching PokeDaisy's 100 ms scene thread).
    if (g_scene_div++ % 6 == 0) {
        const auto mods = PD::ReadModuleNames(g_config->static_module, mem);
        const PD::Scene next_scene = PD::ClassifyScene(*g_config, mods, mem);
        if (next_scene != PD::Scene::Unknown) {
            const bool left_field = (g_scene == PD::Scene::Field && next_scene != PD::Scene::Field);
            g_scene = next_scene;
            if (left_field) {
                g_user_yielded.store(false, std::memory_order_release);
            }
        }
        g_field_active = (g_scene == PD::Scene::Field || g_scene == PD::Scene::Menu);
        const bool auto_yield =
            (g_scene == PD::Scene::Menu || g_scene == PD::Scene::Battle ||
             g_scene == PD::Scene::Screen);
        g_auto_yielded.store(auto_yield, std::memory_order_release);
    }

    // 1. Field camera & zoom
    if (any_cam || g_camera.HasWritten()) {
        const bool fresh_stick =
            cam_on && (g_stick_ns != 0) && ((now - g_stick_ns) < kStaleStickNs);
        PD::CameraInput in;
        in.enabled = any_cam;
        in.field_active = g_field_active;
        in.stick_x = fresh_stick ? g_stick_x : 0.0f;
        in.stick_y = fresh_stick ? g_stick_y : 0.0f;
        in.target_zoom = zoom;
        in.reset_angles = !cam_on;

        g_camera.Step(*g_config, mem, mem, in, dt);
        g_circle_pad_turn_deg.store(g_camera.CirclePadTurnDeg(), std::memory_order_release);
    } else {
        g_circle_pad_turn_deg.store(0.0f, std::memory_order_release);
    }

    // 2. Companion RAM sampling (~2 Hz for party/bag/zone, ~6 Hz for live battle state)
    if (comp_on) {
        const int tick = g_sample_div++;
        if (tick % 30 == 0) {
            if (auto sample = PD::ReadSample(*g_config, mem)) {
                const uint8_t lang = sample->language;
                g_sample = std::move(*sample);
                MaybeStartRomFsLoadLocked(lang);
                g_comp_gen.fetch_add(1, std::memory_order_release);
            } else {
                MaybeStartRomFsLoadLocked(2);
            }
        }
        if (tick % 10 == 0) {
            if (g_scene == PD::Scene::Battle) {
                const bool was_active = g_battle.active;
                g_battle = PD::ReadBattleSnapshot(*g_config, mem);
                if (g_battle.active && !was_active && !CompanionOnSecondaryScreen()) {
                    g_view.tab = Menu::CompanionTab::Battle;
                }
                g_comp_gen.fetch_add(1, std::memory_order_release);
            } else if (g_battle.active) {
                g_battle = {};
                if (g_view.tab == Menu::CompanionTab::Battle) {
                    g_view.tab = Menu::CompanionTab::Party;
                }
                g_comp_gen.fetch_add(1, std::memory_order_release);
            }
        }
    }
}

} // namespace

void OnGameBoot(uint64_t title_id, std::shared_ptr<FileSys::RomFSReader> romfs) {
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
        g_db = {};
        g_db_requested_lang = 0;
        g_db_loading = false;
        g_sample = {};
        g_battle = {};
        g_view = {};
        g_last_renderer = nullptr;
    }
    g_circle_pad_turn_deg.store(0.0f, std::memory_order_release);
    g_auto_yielded.store(false, std::memory_order_release);
    g_user_yielded.store(false, std::memory_order_release);
    g_comp_gen.fetch_add(1, std::memory_order_release);
    g_supported.store(cfg != nullptr, std::memory_order_release);
    Common::FrameEmuPoll::SetPokeDaisy(cfg != nullptr ? &OnVBlank : nullptr);
    Common::FrameEmuPoll::SetBeforeSaveState(cfg != nullptr ? &RestoreForSaveState : nullptr);
}

void OnGameStop() {
    Common::FrameEmuPoll::SetPokeDaisy(nullptr);
    Common::FrameEmuPoll::SetBeforeSaveState(nullptr);
    g_supported.store(false, std::memory_order_release);
    g_circle_pad_turn_deg.store(0.0f, std::memory_order_release);
    g_auto_yielded.store(false, std::memory_order_release);
    g_user_yielded.store(false, std::memory_order_release);
    std::lock_guard lock(g_mutex);
    ++g_run_serial;
    g_config = nullptr;
    g_romfs.reset();
    g_camera.Reset();
    g_db = {};
    g_sample = {};
    g_battle = {};
    g_last_renderer = nullptr;
}

bool SupportedGameRunning() {
    return g_supported.load(std::memory_order_acquire);
}

bool CameraEnabled() {
    return SupportedGameRunning() && SwitchCameraOn();
}

bool CompanionEnabled() {
    return SupportedGameRunning() && SwitchCompanionOn();
}

bool CompanionOnSecondaryScreen() {
    return Settings::values.vr_pd3ds_companion_location.GetValue() == 0;
}

bool ShouldReplaceSecondary() {
    return CompanionEnabled() && CompanionOnSecondaryScreen() &&
           !g_auto_yielded.load(std::memory_order_acquire) &&
           !g_user_yielded.load(std::memory_order_acquire);
}

bool ShouldShowSidePanel() {
    return CompanionEnabled() && !CompanionOnSecondaryScreen();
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

bool OnCompanionTap(float u, float v) {
    std::lock_guard lock(g_mutex);
    if (!g_last_renderer) {
        return false;
    }
    g_view.secondary_mode = CompanionOnSecondaryScreen();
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

uint64_t CompanionGeneration() {
    return g_comp_gen.load(std::memory_order_acquire);
}

bool RenderCompanion(Menu::PokeDaisyCompanion& renderer) {
    if (!CompanionEnabled()) {
        return false;
    }
    std::lock_guard lock(g_mutex);
    g_view.secondary_mode = CompanionOnSecondaryScreen();
    g_last_renderer = &renderer;
    renderer.Draw(g_title_id, g_db, g_sample, g_battle, g_view);
    return true;
}

} // namespace FrameXr::PokeDaisy3ds
