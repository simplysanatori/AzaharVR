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

#include "common/frame_emu_poll.h"
#include "common/frame_test_switches.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/hle/kernel/process.h"
#include "core/memory.h"
#include "frame_xr/input/pokedaisy_3ds.h"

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
const PD::GameConfig* g_config = nullptr;
PD::FieldCamera g_camera;
float g_stick_x = 0.0f;
float g_stick_y = 0.0f;
int64_t g_stick_ns = 0;
int64_t g_last_vblank_ns = 0;
int g_scene_div = 0;
bool g_field_active = false;
std::atomic<bool> g_supported{false};
std::atomic<float> g_circle_pad_turn_deg{0.0f};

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
    const bool any_enabled = cam_on || zoom > 1.0f;
    if (!any_enabled && !g_camera.HasWritten()) {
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
        const PD::Scene scene = PD::ClassifyScene(*g_config, mods, mem);
        g_field_active = (scene == PD::Scene::Field || scene == PD::Scene::Menu);
    }

    const bool fresh_stick = cam_on && (g_stick_ns != 0) && ((now - g_stick_ns) < kStaleStickNs);
    PD::CameraInput in;
    in.enabled = any_enabled;
    in.field_active = g_field_active;
    in.stick_x = fresh_stick ? g_stick_x : 0.0f;
    in.stick_y = fresh_stick ? g_stick_y : 0.0f;
    in.target_zoom = zoom;
    in.reset_angles = !cam_on;

    g_camera.Step(*g_config, mem, mem, in, dt);
    g_circle_pad_turn_deg.store(g_camera.CirclePadTurnDeg(), std::memory_order_release);
}

} // namespace

void OnGameBoot(uint64_t title_id) {
    const PD::GameConfig* cfg = PD::ConfigFor(title_id);
    {
        std::lock_guard lock(g_mutex);
        g_config = cfg;
        g_camera.Reset();
        g_stick_x = 0.0f;
        g_stick_y = 0.0f;
        g_stick_ns = 0;
        g_last_vblank_ns = 0;
        g_scene_div = 0;
        g_field_active = false;
    }
    g_circle_pad_turn_deg.store(0.0f, std::memory_order_release);
    g_supported.store(cfg != nullptr, std::memory_order_release);
    Common::FrameEmuPoll::SetPokeDaisy(cfg != nullptr ? &OnVBlank : nullptr);
    Common::FrameEmuPoll::SetBeforeSaveState(cfg != nullptr ? &RestoreForSaveState : nullptr);
}

void OnGameStop() {
    Common::FrameEmuPoll::SetPokeDaisy(nullptr);
    Common::FrameEmuPoll::SetBeforeSaveState(nullptr);
    g_supported.store(false, std::memory_order_release);
    g_circle_pad_turn_deg.store(0.0f, std::memory_order_release);
    std::lock_guard lock(g_mutex);
    g_config = nullptr;
    g_camera.Reset();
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
