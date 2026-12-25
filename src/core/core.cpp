// Copyright 2014-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#ifdef __GLIBC__
#include <malloc.h> // AzaharFrame memguard
#endif
#include <utility>
#include <boost/serialization/array.hpp>
#include "audio_core/dsp_interface.h"
#include "audio_core/hle/hle.h"
#include "audio_core/lle/lle.h"
#include "common/arch.h"
#include "common/logging/log.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "common/tar_file.h"
#include "core/arm/arm_interface.h"
#include "core/arm/exclusive_monitor.h"
#include "core/hle/service/am/am.h"
#include "core/hle/service/cam/cam.h"
#include "core/hle/service/hid/hid.h"
#include "core/hle/service/ir/ir_user.h"
#if CITRA_ARCH(x86_64) || CITRA_ARCH(arm64)
#include "core/arm/dynarmic/arm_dynarmic.h"
#endif
#include "core/arm/dyncom/arm_dyncom.h"
#ifdef HAVE_FASTINTERP
#include "core/arm/fastinterp/fastinterp.h"
#endif
#include "core/autosave.h" // AzaharFrame autosave
#include "common/transient_memory.h" // AzaharFrame savemem
#include "core/cheats/cheats.h"
#include "core/core.h"
#include "core/core_timing.h"
#include "core/dumping/backend.h"
#include "core/file_sys/ncch_container.h"
#include "core/frontend/framebuffer_layout.h" // AzaharFrame autosave
#include "core/frontend/image_interface.h"
#ifdef ENABLE_GDBSTUB
#include "core/gdbstub/gdbstub.h"
#endif
#include "core/global.h"
#include "core/hle/kernel/ipc_debugger/recorder.h"
#include "core/hle/kernel/kernel.h"
#include "core/hle/kernel/process.h"
#include "core/hle/kernel/thread.h"
#include "core/hle/service/apt/applet_manager.h"
#include "core/hle/service/apt/apt.h"
#include "core/hle/service/cam/cam.h"
#include "core/hle/service/fs/archive.h"
#include "core/hle/service/gsp/gsp.h"
#include "core/hle/service/gsp/gsp_gpu.h"
#include "core/hle/service/ir/ir_rst.h"
#include "core/hle/service/mic/mic_u.h"
#include "core/hle/service/plgldr/plgldr.h"
#include "core/hle/service/service.h"
#include "core/hle/service/sm/sm.h"
#include "core/hw/aes/key.h"
#include "core/loader/loader.h"
#include "core/movie.h"
#include "core/savestate.h"
#ifdef ENABLE_SCRIPTING
#include "core/rpc/server.h"
#endif
#include "network/network.h"
#include "video_core/custom_textures/custom_tex_manager.h"
#include "video_core/custom_textures/preload_budget.h" // AzaharFrame memguard
#include "video_core/gpu.h"
#include "video_core/renderer_base.h"

namespace Core {

namespace {
// AzaharFrame memguard: this process's resident memory, as /proc/self/status gives it, in MB:
// "RSS 900 MB (heap 600, files 200, shared 100)"; empty when unknown
std::string RssText() {
    std::ifstream status{"/proc/self/status"};
    std::string line;
    std::uint64_t rss = 0, anon = 0, file = 0, shmem = 0;
    while (std::getline(status, line)) {
        std::uint64_t* field = line.starts_with("VmRSS:")      ? &rss
                               : line.starts_with("RssAnon:")  ? &anon
                               : line.starts_with("RssFile:")  ? &file
                               : line.starts_with("RssShmem:") ? &shmem
                                                               : nullptr;
        if (field) {
            *field = std::strtoull(line.c_str() + line.find(':') + 1, nullptr, 10) / 1024;
        }
    }
    if (rss == 0) {
        return "RSS unknown";
    }
    return fmt::format("RSS {} MB (heap {}, files {}, shared {})", rss, anon, file, shmem);
}

// AzaharFrame memguard: GPU memory this process holds, in MB, from the DRM driver's per-client
// numbers in /proc/self/fdinfo (msm on the Frame); -1 when the driver gives none
std::int64_t GpuMb() {
    std::error_code ec;
    std::set<std::string> clients;
    std::int64_t total = -1;
    for (const auto& entry : std::filesystem::directory_iterator{"/proc/self/fdinfo", ec}) {
        std::ifstream info{entry.path()};
        std::string line, client;
        std::int64_t bytes = -1;
        while (std::getline(info, line)) {
            if (line.starts_with("drm-client-id:")) {
                client = line.substr(14);
            } else if (line.starts_with("drm-total-memory:")) {
                char* end = nullptr;
                bytes = std::strtoll(line.c_str() + 17, &end, 10);
                const std::string_view unit{end};
                bytes *= unit.find("GiB") != std::string_view::npos   ? (1LL << 30)
                         : unit.find("MiB") != std::string_view::npos ? (1LL << 20)
                         : unit.find("KiB") != std::string_view::npos ? (1LL << 10)
                                                                      : 1;
            }
        }
        if (bytes >= 0 && !client.empty() && clients.insert(client).second) {
            total = std::max<std::int64_t>(total, 0) + bytes;
        }
    }
    return total < 0 ? -1 : total / (1LL << 20);
}
} // Anonymous namespace

/*static*/ System System::s_instance;

template <>
Core::System& Global() {
    return System::GetInstance();
}

template <>
Kernel::KernelSystem& Global() {
    return System::GetInstance().Kernel();
}

template <>
Core::Timing& Global() {
    return System::GetInstance().CoreTiming();
}

System::System() : movie{*this}, cheat_engine{*this} {
    // Process pending work instead of just sleeping while waiting for the next frame
    frame_limiter.SetWaitCallback([this](std::chrono::steady_clock::time_point deadline) {
        ProcessPendingWorkUntil(deadline);
    });
}

System::~System() = default;

/**
 * Executes the thread currently scheduled on the given core. Runs a full slice when tight_loop is
 * set, a single instruction otherwise, or a single instruction if a debugger asked to step it.
 */
static void ExecuteCore(ARM_Interface& core, Kernel::Thread* thread, bool tight_loop) {
#ifdef ENABLE_GDBSTUB
    if (thread->gdb_single_step) [[unlikely]] {
        // Keep a reference to the thread in case it just exits.
        const auto thread_ref = Kernel::SharedFrom(thread);
        core.Step();
        GDBStub::OnSingleStepComplete(thread);
        return;
    }
#endif
    if (tight_loop) {
        core.Run();
    } else {
        core.Step();
    }
}

System::ResultStatus System::RunLoop(bool tight_loop) {
    status = ResultStatus::Success;

    if (!IsPoweredOn()) {
        return ResultStatus::ErrorNotInitialized;
    }

#ifdef ENABLE_GDBSTUB
    if (GDBStub::IsServerEnabled()) {
        // The break flag is only set if GDB is connected,
        // we can do clearing here safely. If it is ever
        // used outside, move the clearing outside the if.
        for (auto& cpu_core : cpu_cores) {
            cpu_core->ClearBreakFlag();
        }
    }
#endif

    ProcessPendingWork();

    Signal signal{Signal::None};
    u32 param{};
    std::string autosave_path; // AzaharFrame autosave: LoadAutosave's
    u64 autosave_time = 0;     // AzaharFrame advfix: and the time its list showed
    {
        std::scoped_lock lock{signal_mutex};
        if (current_signal != Signal::None) {
            signal = current_signal;
            param = signal_param;
            current_signal = Signal::None;
            autosave_path = std::exchange(autosave_load_path, {});
            autosave_time = std::exchange(autosave_load_time, 0); // AzaharFrame advfix
        }
    }
    switch (signal) {
    case Signal::Reset: {
        if (app_loader && app_loader->DoingInitialSetup()) {
            // Treat reset as shutdown if we are doing the initial setup
            return ResultStatus::ShutdownRequested;
        }
        Reset();
        return ResultStatus::Success;
    }
    case Signal::Shutdown:
        return ResultStatus::ShutdownRequested;
    case Signal::Load:
    case Signal::LoadAnyway: { // AzaharFrame savestate
        savestate_error_on_load = true; // AzaharFrame advfix
        if (save_state_request_status != SaveStateStatus::NONE) {
            LOG_ERROR(Core, "A pending save state operation has not finished yet");
            status_details = "A pending save state operation has not finished yet";
            return ResultStatus::ErrorSavestate;
        }
        u64 title_id{};
        if (app_loader) {
            app_loader->ReadProgramId(title_id);
        }
        if (autosave_writer) {
            autosave_writer->WaitIdle(); // AzaharFrame savemem: a save to this slot still writing
        }
        auto info = GetSaveStateInfo(title_id, movie.GetCurrentMovieID(), param);
        if (info.slot == std::numeric_limits<u32>::max()) {
            // Should not happen
            status_details = "Failed to load savestate";
            return ResultStatus::ErrorSavestate;
        }
        // AzaharFrame savestate: any other build (its revision is what LoadState checks), named by
        // the version that made it ("" not one of ours), unless Load Anyway
        if (info.status != Core::SaveStateInfo::ValidationStatus::OK &&
            signal != Signal::LoadAnyway) {
            status_details = FrameVersionOf(info.build_name, info.build_version);
            return ResultStatus::ErrorSavestateBuildMismatch;
        }
        save_state_allow_mismatch = signal == Signal::LoadAnyway;
        save_state_slot = param;
        autosave_loading_path.clear();
        save_state_request_time = std::chrono::steady_clock::now();
        save_state_request_status = SaveStateStatus::LOADING;
        break;
    }
    // AzaharFrame autosave: an autosave's file; the moment before goes to kUndoLoadSlot
    case Signal::LoadAutosave:
    case Signal::LoadAutosaveAnyway: {
        savestate_error_on_load = true; // AzaharFrame advfix
        if (save_state_request_status != SaveStateStatus::NONE) {
            status_details = "A pending save state operation has not finished yet";
            return ResultStatus::ErrorSavestate;
        }
        if (autosave_writer) {
            autosave_writer->WaitIdle(); // the newest may still be on its way to the disk
        }
        const auto info = GetSaveStateInfoAt(autosave_path, title_id);
        if (info.slot != 0 || !Autosave::SameState(autosave_path, title_id, autosave_time)) {
            // AzaharFrame advfix: gone, or another state in its file since the list showed it
            LOG_WARNING(Core, "autosave: {} is gone or changed since it was shown", autosave_path);
            status_details = kSaveStateNotLoaded;
            return ResultStatus::ErrorSavestate;
        }
        if (info.status != Core::SaveStateInfo::ValidationStatus::OK &&
            signal != Signal::LoadAutosaveAnyway) {
            status_details = FrameVersionOf(info.build_name, info.build_version);
            return ResultStatus::ErrorSavestateBuildMismatch;
        }
        save_state_allow_mismatch = signal == Signal::LoadAutosaveAnyway;
        autosave_loading_path = autosave_path;
        autosave_loading_time = autosave_time;
        save_state_request_time = std::chrono::steady_clock::now();
        save_state_request_status = SaveStateStatus::LOADING;
        break;
    }
    case Signal::Autosave:
        if (!autosave_pending) {
            autosave_pending = true;
            autosave_reason = param;
            autosave_request_time = std::chrono::steady_clock::now();
        }
        break;
    case Signal::Save: {
        savestate_error_on_load = false; // AzaharFrame advfix
        savestate_save_failure = static_cast<u8>(SaveFailure::Unknown);
        if (save_state_request_status != SaveStateStatus::NONE) {
            LOG_ERROR(Core, "A pending save state operation has not finished yet");
            status_details = "A pending save state operation has not finished yet";
            return ResultStatus::ErrorSavestate;
        }
        save_state_slot = param;
        save_state_request_time = std::chrono::steady_clock::now();
        save_state_request_status = SaveStateStatus::SAVING;
        break;
    }
    default:
        break;
    }

    if (save_state_request_status == SaveStateStatus::LOADING && kernel.get() &&
        !kernel->AreAsyncOperationsPending()) {
        const u32 slot = save_state_slot;
        save_state_request_status = SaveStateStatus::NONE;
        savestate_error_on_load = true; // AzaharFrame advfix
        const bool anyway = std::exchange(save_state_allow_mismatch, false);
        if (autosave_writer) {
            autosave_writer->WaitIdle(); // AzaharFrame autosave: an undo file still being written
        }
        if (const std::string path = std::exchange(autosave_loading_path, {}); !path.empty()) {
            // AzaharFrame advfix: still the state the list showed (after the writer's last write)
            if (!Autosave::SameState(path, title_id, std::exchange(autosave_loading_time, 0))) {
                LOG_WARNING(Core, "autosave: {} changed since it was shown", path);
                status_details = kSaveStateNotLoaded;
                return ResultStatus::ErrorSavestate;
            }
            // AzaharFrame autosave: the moment before to its own file (Undo Load), then the
            // autosave
            LOG_INFO(Core, "Begin load of autosave {}{}", path,
                     anyway ? " (from another build)" : "");
            try {
                System::SaveState(Autosave::kUndoLoadSlot);
            } catch (const std::exception& e) {
                LOG_ERROR(Core, "Error saving the moment before: {}", e.what());
                status_details = kSaveStateNotLoaded;
                return ResultStatus::ErrorSavestate;
            }
            try {
                System::LoadStateAt(path, anyway);
                LOG_INFO(Core, "Load completed");
            } catch (const SaveStateHalfLoaded& e) {
                LOG_ERROR(Core, "Error loading: the system may be half-restored");
                status_details = e.what();
                return ResultStatus::ErrorSavestateHalfLoaded;
            } catch (const std::exception& e) {
                LOG_ERROR(Core, "Error loading: {}", e.what());
                status_details = e.what();
                return ResultStatus::ErrorSavestate;
            }
            frame_limiter.WaitOnce();
            return ResultStatus::Success;
        }
        LOG_INFO(Core, "Begin load of slot {}{}", slot, anyway ? " (from another build)" : "");
        // AzaharFrame advfix: every slot's load first saves the moment before to Undo Load's file
        // (kUndoLoadSlot, the one undo spot: the latest load wins), as an autosave's load does;
        // not when that file is the one being loaded (Undo Load itself)
        if (slot != Autosave::kUndoLoadSlot) {
            try {
                System::SaveState(Autosave::kUndoLoadSlot);
            } catch (const std::exception& e) {
                LOG_ERROR(Core, "Error saving the moment before: {}", e.what());
                status_details = kSaveStateNotLoaded;
                return ResultStatus::ErrorSavestate;
            }
        }
        try {
            System::LoadState(slot, anyway);
            LOG_INFO(Core, "Load completed");
        } catch (const SaveStateHalfLoaded& e) { // AzaharFrame savestate: the game must stop
            LOG_ERROR(Core, "Error loading: the system may be half-restored");
            status_details = e.what();
            return ResultStatus::ErrorSavestateHalfLoaded;
        } catch (const std::exception& e) {
            LOG_ERROR(Core, "Error loading: {}", e.what());
            status_details = e.what();
            return ResultStatus::ErrorSavestate;
        }
        frame_limiter.WaitOnce();
        return ResultStatus::Success;
    } else if (save_state_request_status == SaveStateStatus::SAVING && kernel.get() &&
               !kernel->AreAsyncOperationsPending()) {
        save_state_request_status = SaveStateStatus::NONE;
        savestate_error_on_load = false; // AzaharFrame advfix
        const u32 slot = save_state_slot;
        LOG_INFO(Core, "Begin save to slot {}", slot);
        try {
            const auto t0 = std::chrono::steady_clock::now();
            // AzaharFrame savemem: serialized here, compressed and written by the writer
            // (SaveStateInBackground): the game's picture stands still for the serialization
            // alone, no longer for the compression and the write too
            SaveStateInBackground(slot);
            LOG_INFO(Core,
                     "Save to slot {}: the emulation thread was held for {} ms; the writer "
                     "compresses and writes it",
                     slot,
                     std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now() - t0)
                         .count());
        } catch (const SaveStateWriteFailed& e) { // AzaharFrame advfix: why, for the notice
            LOG_ERROR(Core, "Error saving: {}", e.what());
            savestate_save_failure = static_cast<u8>(e.failure);
            status_details = e.what();
            return ResultStatus::ErrorSavestate;
        } catch (const std::exception& e) {
            LOG_ERROR(Core, "Error saving: {}", e.what());
            savestate_save_failure = static_cast<u8>(SaveFailure::Unknown);
            status_details = e.what();
            return ResultStatus::ErrorSavestate;
        }
        frame_limiter.WaitOnce();
        return ResultStatus::Success;
    } else if (autosave_pending && save_state_request_status == SaveStateStatus::NONE &&
               kernel.get() && !kernel->AreAsyncOperationsPending()) {
        autosave_pending = false; // AzaharFrame autosave
        MakeAutosave();
        frame_limiter.WaitOnce();
        return ResultStatus::Success;
    } else if (autosave_pending && (std::chrono::steady_clock::now() - autosave_request_time) >
                                       std::chrono::seconds(5)) {
        autosave_pending = false;
        LOG_WARNING(Core, "autosave: not made: the system was busy for 5 s");
        if (autosave_callback) {
            autosave_callback(false, static_cast<Autosave::Reason>(autosave_reason), {}, 0);
        }
    } else if (save_state_request_status != SaveStateStatus::NONE &&
               (std::chrono::steady_clock::now() - save_state_request_time) >
                   std::chrono::seconds(5)) {
        savestate_error_on_load = save_state_request_status == SaveStateStatus::LOADING; // advfix
        save_state_request_status = SaveStateStatus::NONE;
        LOG_ERROR(Core, "Cannot perform save state operation due to pending async operations");
        status_details = "Cannot perform save state operation due to pending async operations";
        return ResultStatus::ErrorSavestate;
    }

    // All cores should have executed the same amount of ticks. If this is not the case an event was
    // scheduled with a cycles_into_future smaller then the current downcount.
    // So we have to get those cores to the same global time first
    u64 global_ticks = timing->GetGlobalTicks();
    s64 max_delay = 0;
    ARM_Interface* current_core_to_execute = nullptr;
    for (auto& cpu_core : cpu_cores) {
        if (cpu_core->GetTimer().GetTicks() < global_ticks) {
            s64 delay = global_ticks - cpu_core->GetTimer().GetTicks();
            running_core = cpu_core.get();
            kernel->SetRunningCPU(running_core);
            cpu_core->GetTimer().Advance();
            cpu_core->PrepareReschedule();
            kernel->GetThreadManager(cpu_core->GetID()).Reschedule();
            cpu_core->GetTimer().SetNextSlice(delay);
            if (max_delay < delay) {
                max_delay = delay;
                current_core_to_execute = cpu_core.get();
            }
        }
    }

    // jit sometimes overshoot by a few ticks which might lead to a minimal desync in the cores.
    // This small difference shouldn't make it necessary to sync the cores and would only cost
    // performance. Thus we don't sync delays below min_delay
    static constexpr s64 min_delay = 100;
    if (max_delay > min_delay) {
        LOG_TRACE(Core_ARM11, "Core {} running (delayed) for {} ticks",
                  current_core_to_execute->GetID(),
                  current_core_to_execute->GetTimer().GetDowncount());
        if (running_core != current_core_to_execute) {
            running_core = current_core_to_execute;
            kernel->SetRunningCPU(running_core);
        }
        Kernel::Thread* thread = kernel->GetCurrentThreadManager().GetCurrentThread();
        if (thread == nullptr) {
            LOG_TRACE(Core_ARM11, "Core {} idling", current_core_to_execute->GetID());
            current_core_to_execute->GetTimer().Idle();
            PrepareReschedule();
        } else {
            ExecuteCore(*current_core_to_execute, thread, tight_loop);
        }
        Reschedule();
    } else {
        // Now all cores are at the same global time. So we will run them one after the other
        // with a max slice that is the minimum of all max slices of all cores
        // TODO: Make special check for idle since we can easily revert the time of idle cores
        s64 max_slice = Timing::MAX_SLICE_LENGTH;
        for (const auto& cpu_core : cpu_cores) {
            running_core = cpu_core.get();
            kernel->SetRunningCPU(running_core);
            cpu_core->GetTimer().Advance();
            cpu_core->PrepareReschedule();
            kernel->GetThreadManager(cpu_core->GetID()).Reschedule();
            max_slice = std::min(max_slice, cpu_core->GetTimer().GetMaxSliceLength());
        }
        for (auto& cpu_core : cpu_cores) {
            cpu_core->GetTimer().SetNextSlice(max_slice);
            auto start_ticks = cpu_core->GetTimer().GetTicks();
            LOG_TRACE(Core_ARM11, "Core {} running for {} ticks", cpu_core->GetID(),
                      cpu_core->GetTimer().GetDowncount());
            running_core = cpu_core.get();
            kernel->SetRunningCPU(running_core);
            // If we don't have a currently active thread then don't execute instructions,
            // instead advance to the next event and try to yield to the next thread
            Kernel::Thread* thread = kernel->GetCurrentThreadManager().GetCurrentThread();
            if (thread == nullptr) {
                LOG_TRACE(Core_ARM11, "Core {} idling", cpu_core->GetID());
                cpu_core->GetTimer().Idle();
                PrepareReschedule();
            } else {
                // In the rare case the break flag is set (due to exception thrown)
                // there is probably no need to adjust the timer accordingly.
                ExecuteCore(*cpu_core, thread, tight_loop);
            }
            max_slice = cpu_core->GetTimer().GetTicks() - start_ticks;
            Reschedule();
        }
    }

    return status;
}

void System::ProcessPendingWork() {
    // Processes work that needs to run on the emulation thread. This function is called from
    // two places, the RunLoop slice and during the frame limiter wait period.
    // To wake up the frame limiter so that it processes more work, other threads must call
    // NotifyPendingWork.

#ifdef ENABLE_GDBSTUB
    if (GDBStub::IsServerEnabled()) {
        GDBStub::HandlePackets(*this);
    }
#endif

#ifdef ENABLE_SCRIPTING
    if (rpc_server) {
        rpc_server->ProcessCoreRequests();
    }
#endif
}

void System::ProcessPendingWorkUntil(std::chrono::steady_clock::time_point deadline) {
    do {
        ProcessPendingWork();
    } while (pending_work_event.WaitUntil(deadline));
}

void System::NotifyPendingWork() {
    pending_work_event.Set();
}

// AzaharFrame autosave
bool System::RequestAutosave(Autosave::Reason reason) {
    return SendSignal(Signal::Autosave, static_cast<u32>(reason));
}

bool System::RequestLoadAutosave(const std::string& path, bool anyway, u64 time) {
    std::scoped_lock lock{signal_mutex};
    if (current_signal != Signal::None) {
        LOG_ERROR(Core, "Unable to load an autosave as {} is ongoing", current_signal);
        return false;
    }
    current_signal = anyway ? Signal::LoadAutosaveAnyway : Signal::LoadAutosave;
    signal_param = 0;
    autosave_load_path = path;
    autosave_load_time = time; // AzaharFrame advfix
    return true;
}

Autosave::Writer& System::AutosaveWriter() {
    if (!autosave_writer) {
        autosave_writer = std::make_unique<Autosave::Writer>();
    }
    return *autosave_writer;
}

// AzaharFrame savemem
void System::SaveStateInBackground(u32 slot) {
    Autosave::Writer& writer = AutosaveWriter();
    // One serialized state in memory at a time: a save, or an autosave, still being written is
    // finished first (seldom: a quick save is written in about a second)
    const auto w0 = std::chrono::steady_clock::now();
    writer.WaitIdle();
    const auto waited = std::chrono::steady_clock::now() - w0;
    if (waited > std::chrono::milliseconds(20)) {
        LOG_INFO(Core, "Save to slot {}: waited {} ms for the last state's write", slot,
                 std::chrono::duration_cast<std::chrono::milliseconds>(waited).count());
    }
    if (app_loader && !app_loader->SupportsSaveStates()) {
        throw std::runtime_error("Savestates are not supported by the current application "
                                 "loader (Artic Base).");
    }
    const auto t0 = std::chrono::steady_clock::now();
    auto hold = std::make_shared<Common::TransientMemory::Hold>();
    std::string raw = SerializeState(hold.get());
    const u64 now_s = static_cast<u64>(std::chrono::duration_cast<std::chrono::seconds>(
                                           std::chrono::system_clock::now().time_since_epoch())
                                           .count());
    Autosave::Writer::Job job;
    job.path = SaveStatePath(slot);
    job.header = CurrentStateHeader(title_id, now_s);
    job.hold = std::move(hold);
    job.raw = std::move(raw);
    job.autosave = false;
    job.slot_save = true;
    job.slot = slot;
    job.program_id = title_id;
    job.movie_id = movie.GetCurrentMovieID();
    job.serialize_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - t0)
                           .count();
    writer.Submit(std::move(job));
}

// The emulation thread's part: serialize, hand the rest to the writer, ask for the picture.
void System::MakeAutosave() {
    const auto reason = static_cast<Autosave::Reason>(autosave_reason);
    // AzaharFrame savemem: one serialized state in memory at a time (a quick save still writing)
    if (autosave_writer) {
        autosave_writer->WaitIdle();
    }
    const auto t0 = std::chrono::steady_clock::now();
    std::string raw;
    auto hold = std::make_shared<Common::TransientMemory::Hold>(); // AzaharFrame savemem
    try {
        raw = SerializeState(hold.get());
    } catch (const std::exception& e) {
        LOG_ERROR(Core, "autosave: not made: {}", e.what());
        if (autosave_callback) {
            autosave_callback(false, reason, {}, -1); // AzaharFrame advfix: -1 not serialized
        }
        return;
    }
    const s64 held_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0)
            .count();
    const u64 now_s = static_cast<u64>(std::chrono::duration_cast<std::chrono::seconds>(
                                           std::chrono::system_clock::now().time_since_epoch())
                                           .count());
    const u64 movie_id = movie.GetCurrentMovieID();
    Autosave::Writer::Job job;
    job.dir = Autosave::Dir(FileUtil::GetUserPath(FileUtil::UserPath::StatesDir));
    // AzaharFrame advfix: the menu-open autosave has a file of its own, replaced each time
    job.path = reason == Autosave::Reason::MenuOpen
                   ? Autosave::MenuPathFor(job.dir, title_id, movie_id)
                   : Autosave::PathFor(job.dir, title_id, movie_id, static_cast<s64>(now_s));
    job.header = CurrentStateHeader(title_id, now_s);
    job.hold = std::move(hold); // AzaharFrame savemem
    job.raw = std::move(raw);
    job.reason = reason;
    job.program_id = title_id;
    job.movie_id = movie_id;
    job.keep = Autosave::ClampKeep(Settings::values.autosave_keep.GetValue());
    job.serialize_ms = held_ms;
    const std::string path = job.path;
    LOG_INFO(Core, "autosave: {}: the emulation thread was held for {} ms",
             Autosave::ReasonName(reason), held_ms);
    Autosave::Writer& writer = AutosaveWriter();
    writer.Submit(std::move(job));
    // The top screen's picture, 400x240, at the next frame (BGRA rows; the writer makes the PNG).
    if (gpu) {
        auto pixels = std::make_shared<std::vector<u8>>(400 * 240 * 4);
        const std::string thumb = Autosave::ThumbPathFor(path);
        gpu->Renderer().RequestScreenshot(
            pixels->data(),
            [&writer, pixels, thumb](bool invert_y) {
                if (invert_y) {
                    for (u32 y = 0; y < 120; y++) {
                        std::swap_ranges(pixels->begin() + y * 1600,
                                         pixels->begin() + (y + 1) * 1600,
                                         pixels->begin() + (239 - y) * 1600);
                    }
                }
                writer.SubmitThumb(thumb, std::move(*pixels), 400, 240);
            },
            Layout::SingleFrameLayout(400, 240, false, false));
    }
    if (autosave_callback) {
        autosave_callback(true, reason, path, held_ms);
    }
}

bool System::SendSignal(System::Signal signal, u32 param) {
    std::scoped_lock lock{signal_mutex};
    if (current_signal != signal && current_signal != Signal::None) {
        LOG_ERROR(Core, "Unable to {} as {} is ongoing", signal, current_signal);
        return false;
    }
    current_signal = signal;
    signal_param = param;
    return true;
}

System::ResultStatus System::SingleStep() {
    return RunLoop(false);
}

System::ResultStatus System::Load(Frontend::EmuWindow& emu_window, const std::string& filepath,
                                  Frontend::EmuWindow* secondary_window) {
    Settings::ResetTemporaryFrameLimit();
    FileUtil::SetCurrentRomPath(filepath);
    if (early_app_loader) {
        app_loader = std::move(early_app_loader);
    } else {
        app_loader = Loader::GetLoader(filepath);
    }
    if (!app_loader) {
        LOG_CRITICAL(Core, "Failed to obtain loader for {}", filepath);
        return ResultStatus::ErrorGetLoader;
    }

    u64_le program_id = 0;
    app_loader->ReadProgramId(program_id);
    // AzaharFrame savemem: a slot's .tmp left by a save killed during its write (none is being
    // written now: the writer is idle)
    if (autosave_writer) {
        autosave_writer->WaitIdle();
    }
    RemoveStaleStateTemps(FileUtil::GetUserPath(FileUtil::UserPath::StatesDir), program_id);
    if (restore_plugin_context.has_value() && restore_plugin_context->is_enabled &&
        restore_plugin_context->use_user_load_parameters) {
        if (restore_plugin_context->user_load_parameters.low_title_Id ==
                static_cast<u32_le>(program_id) &&
            restore_plugin_context->user_load_parameters.plugin_memory_strategy ==
                Service::PLGLDR::PLG_LDR::PluginMemoryStrategy::PLG_STRATEGY_MODE3) {
            app_loader->SetKernelMemoryModeOverride(Kernel::MemoryMode::Dev2);
        }
    }

    Kernel::MemoryMode app_mem_mode;
    Kernel::MemoryMode system_mem_mode;
    bool used_default_mem_mode = false;
    Kernel::New3dsHwCapabilities app_n3ds_hw_capabilities;

    if (m_mem_mode) {
        // Use memory mode set by the FIRM launch parameters
        system_mem_mode = static_cast<Kernel::MemoryMode>(m_mem_mode.value());
        m_mem_mode = {};
    } else {
        // Use default memory mode based on the n3ds setting
        system_mem_mode = Settings::values.is_new_3ds.GetValue() ? Kernel::MemoryMode::NewProd
                                                                 : Kernel::MemoryMode::Prod;
        used_default_mem_mode = true;
    }

    {
        auto memory_mode = app_loader->LoadKernelMemoryMode();
        if (memory_mode.second != Loader::ResultStatus::Success) {
            LOG_CRITICAL(Core, "Failed to determine system mode (Error {})!",
                         static_cast<int>(memory_mode.second));

            switch (memory_mode.second) {
            case Loader::ResultStatus::ErrorEncrypted:
                return ResultStatus::ErrorLoader_ErrorEncrypted;
            case Loader::ResultStatus::ErrorInvalidFormat:
                return ResultStatus::ErrorLoader_ErrorInvalidFormat;
            case Loader::ResultStatus::ErrorGbaTitle:
                return ResultStatus::ErrorLoader_ErrorGbaTitle;
            case Loader::ResultStatus::ErrorArtic:
                return ResultStatus::ErrorArticDisconnected;
            default:
                return ResultStatus::ErrorSystemMode;
            }
        }

        ASSERT(memory_mode.first);
        app_mem_mode = memory_mode.first.value();
    }

    auto n3ds_hw_caps = app_loader->LoadNew3dsHwCapabilities();
    ASSERT(n3ds_hw_caps.first);
    app_n3ds_hw_capabilities = n3ds_hw_caps.first.value();

    if (!Settings::values.is_new_3ds.GetValue() && app_loader->IsN3DSExclusive()) {
        return ResultStatus::ErrorN3DSApplication;
    }

    // If the default mem mode has been used, we do not come from a FIRM launch. On real HW
    // however, the home menu is in charge or setting the proper memory mode when launching
    // applications by doing a FIRM launch. Since we launch the application without going
    // through the home menu, we need to emulate the FIRM launch having happened and set the
    // proper memory mode.
    if (used_default_mem_mode) {

        // If we are on the Old 3DS prod mode and the application memory mode does not match, we
        // need to adjust it. We do not need adjustment if we are on the New 3DS prod mode, as that
        // one overrides all the Old 3DS memory modes.
        if (system_mem_mode == Kernel::MemoryMode::Prod && app_mem_mode != system_mem_mode) {
            system_mem_mode = app_mem_mode;
        }

        // If we are on the New 3DS prod mode, and the application needs the New 3DS extended
        // memory mode (only CTRAging is known to do this), adjust the memory mode.
        else if (system_mem_mode == Kernel::MemoryMode::NewProd &&
                 app_n3ds_hw_capabilities.memory_mode == Kernel::New3dsMemoryMode::NewDev1) {
            system_mem_mode = Kernel::MemoryMode::NewDev1;
        }
    }

    u32 num_cores = 2;
    if (Settings::values.is_new_3ds) {
        num_cores = 4;
    }
    ResultStatus init_result{Init(emu_window, secondary_window, system_mem_mode, num_cores)};
    if (init_result != ResultStatus::Success) {
        LOG_CRITICAL(Core, "Failed to initialize system (Error {})!",
                     static_cast<u32>(init_result));
        System::Shutdown();
        return init_result;
    }

    kernel->UpdateCPUAndMemoryState(program_id, app_mem_mode, app_n3ds_hw_capabilities);

    // Restore any parameters that should be carried through a reset.
    if (auto apt = Service::APT::GetModule(*this)) {
        if (restore_deliver_arg.has_value()) {
            apt->GetAppletManager()->SetDeliverArg(restore_deliver_arg);
            restore_deliver_arg.reset();
        }
        if (restore_sys_menu_arg.has_value()) {
            apt->GetAppletManager()->SetSysMenuArg(restore_sys_menu_arg.value());
            restore_sys_menu_arg.reset();
        }
        apt->SetWirelessRebootInfoBuffer(restore_wireless_reboot_info);
    }

    if (restore_plugin_context.has_value()) {
        if (auto plg_ldr = Service::PLGLDR::GetService(*this)) {
            plg_ldr->SetPluginLoaderContext(restore_plugin_context.value());
        }
        restore_plugin_context.reset();
    }

    if (restore_ipc_recorder) {
        kernel->RestoreIPCRecorder(std::move(restore_ipc_recorder));
    }

    LoadAMTitles();

    std::shared_ptr<Kernel::Process> process;
    const Loader::ResultStatus load_result{app_loader->Load(process)};
    if (Loader::ResultStatus::Success != load_result) {
        LOG_CRITICAL(Core, "Failed to load ROM (Error {})!", load_result);
        System::Shutdown();

        switch (load_result) {
        case Loader::ResultStatus::ErrorEncrypted:
            return ResultStatus::ErrorLoader_ErrorEncrypted;
        case Loader::ResultStatus::ErrorInvalidFormat:
            return ResultStatus::ErrorLoader_ErrorInvalidFormat;
        case Loader::ResultStatus::ErrorGbaTitle:
            return ResultStatus::ErrorLoader_ErrorGbaTitle;
        case Loader::ResultStatus::ErrorPatches:
            return ResultStatus::ErrorLoader_ErrorPatches;
        case Loader::ResultStatus::ErrorPatchesInvalidTitle:
            return ResultStatus::ErrorLoader_ErrorPatchesInvalidTitle;
        case Loader::ResultStatus::ErrorArtic:
            return ResultStatus::ErrorArticDisconnected;
        default:
            return ResultStatus::ErrorLoader;
        }
    }
    kernel->SetCurrentProcess(process);
    title_id = 0;
    if (app_loader->ReadProgramId(title_id) != Loader::ResultStatus::Success) {
        LOG_ERROR(Core, "Failed to find title id for ROM (Error {})",
                  static_cast<u32>(load_result));
    }

    cheat_engine.LoadCheatFile(title_id);
    cheat_engine.Connect(process->process_id);

    perf_stats = std::make_unique<PerfStats>(title_id);

    if (Settings::values.dump_textures) {
        custom_tex_manager->PrepareDumping(title_id);
    }
    if (Settings::values.custom_textures) {
        custom_tex_manager->FindCustomTextures();
    }

    status = ResultStatus::Success;
    m_emu_window = &emu_window;
    m_secondary_window = secondary_window;
    m_filepath = filepath;

    // Reset counters and set time origin to current frame
    [[maybe_unused]] const PerfStats::Results result = GetAndResetPerfStats();
    perf_stats->BeginSystemFrame();
    return status;
}

void System::PrepareReschedule() {
    running_core->PrepareReschedule();
    curr_core_reschedule_pending = true;
}

PerfStats::Results System::GetAndResetPerfStats() {
    return (perf_stats && timing) ? perf_stats->GetAndResetStats(timing->GetGlobalTimeUs())
                                  : PerfStats::Results{};
}

PerfStats::Results System::GetLastPerfStats() {
    return perf_stats ? perf_stats->GetLastStats() : PerfStats::Results{};
}

double System::GetStableFrameTimeScale() {
    return perf_stats->GetStableFrameTimeScale();
}

void System::Reschedule() {
    if (!curr_core_reschedule_pending) {
        return;
    }

    curr_core_reschedule_pending = false;
    kernel->GetThreadManager(running_core->GetID()).Reschedule();
}

void System::LoadAMTitles() {
    auto am = Service::AM::GetModule(*this);
    if (!am) {
        return;
    }
    // The bundle of the booted application is registered first, so that its titles take
    // precedence over the ones of an inserted cartridge bundle.
    app_loader->LoadBundle();
    const auto& cartridge = GetCartridge();
    // TODO(PabloMK7): This path comparation is a weak check but it shouldn't have any side effects.
    if (!cartridge.empty() && cartridge != app_loader->GetFilePath()) {
        auto tar = FileUtil::TarArchive::OpenTarArchive(cartridge);
        if (tar) {
            tar.reset();
            am->GetBundleCIAHandler()->RegisterBundle(cartridge);
        }
    }
    am->ScanForAllTitles();
}

System::ResultStatus System::Init(Frontend::EmuWindow& emu_window,
                                  Frontend::EmuWindow* secondary_window,
                                  Kernel::MemoryMode memory_mode, u32 num_cores) {
    // Notification for system initialization (either boot or savestate).
    if (on_init_callback) {
        on_init_callback(true);
    }
    SCOPE_EXIT({
        if (on_init_callback) {
            on_init_callback(false);
        }
    });

    LOG_DEBUG(HW_Memory, "initialized OK");

    memory = std::make_unique<Memory::MemorySystem>(*this);

    timing = std::make_unique<Timing>(num_cores, Settings::values.cpu_clock_percentage.GetValue(),
                                      movie.GetOverrideBaseTicks());

    kernel = std::make_unique<Kernel::KernelSystem>(
        *memory, *timing, [this] { PrepareReschedule(); }, memory_mode, num_cores,
        movie.GetOverrideInitTime());

    exclusive_monitor = MakeExclusiveMonitor(*memory, num_cores);
    cpu_cores.reserve(num_cores);
    if (Settings::values.use_cpu_jit) {
#if CITRA_ARCH(x86_64) || CITRA_ARCH(arm64)
        for (u32 i = 0; i < num_cores; ++i) {
            cpu_cores.push_back(std::make_shared<ARM_Dynarmic>(
                *this, *memory, i, timing->GetTimer(i), *exclusive_monitor));
        }
#else
        for (u32 i = 0; i < num_cores; ++i) {
            cpu_cores.push_back(
                std::make_shared<ARM_DynCom>(*this, *memory, USER32MODE, i, timing->GetTimer(i)));
        }
        LOG_WARNING(Core, "CPU JIT requested, but Dynarmic not available");
#endif
#ifdef HAVE_FASTINTERP
    } else if (Settings::values.use_fastinterp) {
        for (u32 i = 0; i < num_cores; ++i) {
            cpu_cores.push_back(std::make_shared<FastInterp::ARM_FastInterp>(*this, *memory, i,
                                                                             timing->GetTimer(i)));
        }
#endif
    } else {
        for (u32 i = 0; i < num_cores; ++i) {
            cpu_cores.push_back(
                std::make_shared<ARM_DynCom>(*this, *memory, USER32MODE, i, timing->GetTimer(i)));
        }
    }
    running_core = cpu_cores[0].get();

    kernel->SetCPUs(cpu_cores);
    kernel->SetRunningCPU(cpu_cores[0].get());

    const auto audio_emulation = Settings::values.audio_emulation.GetValue();
    if (audio_emulation == Settings::AudioEmulation::HLE) {
        dsp_core = std::make_unique<AudioCore::DspHle>(*this);
    } else {
        const bool multithread = audio_emulation == Settings::AudioEmulation::LLEMultithreaded;
        dsp_core = std::make_unique<AudioCore::DspLle>(*this, multithread);
    }

    dsp_core->SetSink(Settings::values.output_type.GetValue(),
                      Settings::values.output_device.GetValue());
    dsp_core->EnableStretching(Settings::values.enable_audio_stretching.GetValue());

    service_manager = std::make_unique<Service::SM::ServiceManager>(*this);
    archive_manager = std::make_unique<Service::FS::ArchiveManager>(*this);

    u64 loading_title_id = 0;
    app_loader->ReadProgramId(loading_title_id);
    HW::AES::InitKeys();
    Service::Init(*this, loading_title_id, lle_modules, !app_loader->DoingInitialSetup());
#ifdef ENABLE_GDBSTUB
    GDBStub::DeferStart();
#endif

    if (!registered_image_interface) {
        registered_image_interface = std::make_shared<Frontend::ImageInterface>();
    }

    custom_tex_manager = std::make_unique<VideoCore::CustomTexManager>(*this);

    auto gsp = service_manager->GetService<Service::GSP::GSP_GPU>("gsp::Gpu");
    gpu = std::make_unique<VideoCore::GPU>(*this, emu_window, secondary_window);
    gpu->SetInterruptHandler([gsp](Service::GSP::InterruptId interrupt_id, u64 wait_delay_ns) {
        gsp->SignalInterrupt(interrupt_id, wait_delay_ns);
    });

    auto plg_ldr = Service::PLGLDR::GetService(*this);
    if (plg_ldr) {
        plg_ldr->SetEnabled(Settings::values.plugin_loader_enabled.GetValue());
        plg_ldr->SetAllowGameChangeState(Settings::values.allow_plugin_loader.GetValue());
    }

    SetInfoLEDColor({});

    LOG_DEBUG(Core, "Initialized OK");

    is_powered_on = true;

#ifdef ENABLE_SCRIPTING
    // Started last and stopped first in Shutdown, so requests never see a partially built system
    if (Settings::values.enable_rpc_server.GetValue()) {
        rpc_server = std::make_unique<RPC::Server>(*this);
    }
#endif

    return ResultStatus::Success;
}

VideoCore::GPU& System::GPU() {
    return *gpu;
}

Service::SM::ServiceManager& System::ServiceManager() {
    return *service_manager;
}

const Service::SM::ServiceManager& System::ServiceManager() const {
    return *service_manager;
}

Service::FS::ArchiveManager& System::ArchiveManager() {
    return *archive_manager;
}

const Service::FS::ArchiveManager& System::ArchiveManager() const {
    return *archive_manager;
}

Kernel::KernelSystem& System::Kernel() {
    return *kernel;
}

const Kernel::KernelSystem& System::Kernel() const {
    return *kernel;
}

bool System::KernelRunning() {
    return kernel != nullptr;
}

Timing& System::CoreTiming() {
    return *timing;
}

const Timing& System::CoreTiming() const {
    return *timing;
}

Memory::MemorySystem& System::Memory() {
    return *memory;
}

const Memory::MemorySystem& System::Memory() const {
    return *memory;
}

Cheats::CheatEngine& System::CheatEngine() {
    return cheat_engine;
}

const Cheats::CheatEngine& System::CheatEngine() const {
    return cheat_engine;
}

void System::RegisterVideoDumper(std::shared_ptr<VideoDumper::Backend> dumper) {
    video_dumper = std::move(dumper);
}

VideoCore::CustomTexManager& System::CustomTexManager() {
    return *custom_tex_manager;
}

const VideoCore::CustomTexManager& System::CustomTexManager() const {
    return *custom_tex_manager;
}

Core::Movie& System::Movie() {
    return movie;
}

const Core::Movie& System::Movie() const {
    return movie;
}

void System::RegisterMiiSelector(std::shared_ptr<Frontend::MiiSelector> mii_selector) {
    registered_mii_selector = std::move(mii_selector);
}

void System::RegisterSoftwareKeyboard(std::shared_ptr<Frontend::SoftwareKeyboard> swkbd) {
    registered_swkbd = std::move(swkbd);
}

void System::RegisterImageInterface(std::shared_ptr<Frontend::ImageInterface> image_interface) {
    registered_image_interface = std::move(image_interface);
}

void System::Shutdown(bool is_deserializing) {

#ifdef ENABLE_SCRIPTING
    // Stop the RPC server before anything its requests may touch is torn down
    rpc_server.reset();
#endif

    // Shutdown emulation session
    is_powered_on = false;

    gpu.reset();
    if (!is_deserializing) {
        lle_modules.clear();
#ifdef ENABLE_GDBSTUB
        GDBStub::Shutdown();
#endif
        perf_stats.reset();
        app_loader.reset();
    }
    if (custom_tex_manager) { // AzaharFrame memguard
        LOG_INFO(Core, "custom textures at stop: {} MiB of pixel data in memory",
                 custom_tex_manager->HeldBytes() / (1024 * 1024));
    }
    custom_tex_manager.reset();
    archive_manager.reset();
    service_manager.reset();
    dsp_core.reset();
    kernel.reset();
    cpu_cores.clear();
    exclusive_monitor.reset();
    timing.reset();

    if (video_dumper && video_dumper->IsDumping()) {
        video_dumper->StopDumping();
    }

    if (auto room_member = Network::GetRoomMember().lock()) {
        Network::GameInfo game_info{};
        room_member->SendGameInfo(game_info);
    }

    memory.reset();

    SetInfoLEDColor({});

    LOG_DEBUG(Core, "Shutdown OK");

    // AzaharFrame memguard: give the freed heap (texture data, guest memory) back to the system
    // before the next game, and log what is left so a leak between games shows in the logs
    if (!is_deserializing) {
#ifdef __GLIBC__
        malloc_trim(0);
#endif
        const auto room = VideoCore::PreloadBudget::ReadRoom();
        const std::uint64_t mib = VideoCore::PreloadBudget::kMiB;
        LOG_INFO(Core, "memory after stop: {}, GPU {} MB, group {} MB, available {} MB", RssText(),
                 GpuMb(), room.cgroup_limited ? room.cgroup_used / mib : 0,
                 std::max<std::int64_t>(room.available, 0) / static_cast<std::int64_t>(mib));
    }
}

void System::Reset() {
    // This is NOT a proper reset, but a temporary workaround by shutting down the system and
    // reloading.
    // TODO: Properly implement the reset

    // Save the APT deliver arg and plugin loader context across resets.
    // This is needed as we don't currently support proper app jumping.
    if (auto apt = Service::APT::GetModule(*this)) {
        restore_deliver_arg = apt->GetAppletManager()->ReceiveDeliverArg();
        restore_sys_menu_arg = apt->GetAppletManager()->GetSysMenuArg();
        restore_wireless_reboot_info = apt->GetWirelessRebootInfoBuffer();
    }
    if (auto plg_ldr = Service::PLGLDR::GetService(*this)) {
        restore_plugin_context = plg_ldr->GetPluginLoaderContext();
    }

    restore_ipc_recorder = std::move(kernel->BackupIPCRecorder());

    Shutdown();

    if (!m_chainloadpath.empty()) {
        m_filepath = m_chainloadpath;
        m_chainloadpath.clear();
    }

    // Reload the system with the same setting
    [[maybe_unused]] const System::ResultStatus result =
        Load(*m_emu_window, m_filepath, m_secondary_window);
}

void System::ApplySettings() {
    CallSettingsCallback();
#ifdef ENABLE_GDBSTUB
    if (override_gdb_port != -1) {
        GDBStub::SetServerPort(override_gdb_port);
        GDBStub::ToggleServer(true);
    } else {
        GDBStub::SetServerPort(Settings::values.gdbstub_port.GetValue());
        GDBStub::ToggleServer(Settings::values.use_gdbstub.GetValue());
    }
#endif

    if (gpu) {
#ifndef ANDROID
        gpu->Renderer().UpdateCurrentFramebufferLayout();
#endif
        auto& settings = gpu->Renderer().Settings();
        settings.bg_color_update_requested = true;
        settings.shader_update_requested = true;
    }

    if (IsPoweredOn()) {
        CoreTiming().UpdateClockSpeed(Settings::values.cpu_clock_percentage.GetValue());
        dsp_core->SetSink(Settings::values.output_type.GetValue(),
                          Settings::values.output_device.GetValue());
        dsp_core->EnableStretching(Settings::values.enable_audio_stretching.GetValue());

        auto hid = Service::HID::GetModule(*this);
        if (hid) {
            hid->ReloadInputDevices();
        }

        auto apt = Service::APT::GetModule(*this);
        if (apt) {
            apt->GetAppletManager()->ReloadInputDevices();
        }

        auto ir_user = service_manager->GetService<Service::IR::IR_USER>("ir:USER");
        if (ir_user)
            ir_user->ReloadInputDevices();
        auto ir_rst = service_manager->GetService<Service::IR::IR_RST>("ir:rst");
        if (ir_rst)
            ir_rst->ReloadInputDevices();

        auto cam = Service::CAM::GetModule(*this);
        if (cam) {
            cam->ReloadCameraDevices();
        }

        Service::MIC::ReloadMic(*this);
    }

    auto plg_ldr = Service::PLGLDR::GetService(*this);
    if (plg_ldr) {
        plg_ldr->SetEnabled(Settings::values.plugin_loader_enabled.GetValue());
        plg_ldr->SetAllowGameChangeState(Settings::values.allow_plugin_loader.GetValue());
    }
}

// AzaharFrame menuux
void System::ReloadInputDevices() {
    CallSettingsCallback();
    if (!IsPoweredOn()) {
        return;
    }
    if (auto hid = Service::HID::GetModule(*this)) {
        hid->ReloadInputDevices();
    }
    if (auto apt = Service::APT::GetModule(*this)) {
        apt->GetAppletManager()->ReloadInputDevices();
    }
    if (auto ir_user = service_manager->GetService<Service::IR::IR_USER>("ir:USER")) {
        ir_user->ReloadInputDevices();
    }
    if (auto ir_rst = service_manager->GetService<Service::IR::IR_RST>("ir:rst")) {
        ir_rst->ReloadInputDevices();
    }
}

void System::RegisterAppLoaderEarly(std::unique_ptr<Loader::AppLoader>& loader) {
    early_app_loader = std::move(loader);
}

void System::InsertCartridge(const std::string& path) {
    FileSys::NCCHContainer cartridge_container(path);
    if (cartridge_container.LoadHeader() == Loader::ResultStatus::Success &&
        cartridge_container.IsNCSD()) {
        inserted_cartridge = path;
    }
}

void System::EjectCartridge() {
    inserted_cartridge.clear();
}

bool System::IsInitialSetup() {
    return app_loader && app_loader->DoingInitialSetup();
}

void System::DebugUnscheduleAllThreadsFromFrontend(bool unschedule) {
    if (!is_powered_on)
        return;

    for (auto proc : kernel->GetProcessList()) {
        if (unschedule) {
            proc->SetUnscheduleMode(Kernel::UnscheduleMode::FRONTEND);
        } else {
            proc->ClearUnscheduleMode(Kernel::UnscheduleMode::FRONTEND);
        }
    }
}

template <class Archive>
void System::serialize(Archive& ar, const unsigned int file_version) {

    if (Archive::is_loading::value) {
        save_state_status = SaveStateStatus::LOADING;
    } else {
        save_state_status = SaveStateStatus::SAVING;
    }

    u32 num_cores;
    if (Archive::is_saving::value) {
        num_cores = this->GetNumCores();
    }
    ar & num_cores;

    ar & lle_modules;
    Kernel::MemoryMode mem_mode{};
    if (!Archive::is_loading::value) {
        mem_mode = kernel->GetMemoryMode();
    }
    ar & mem_mode;

    if (Archive::is_loading::value) {
        // When loading, we want to make sure any lingering state gets cleared out before we begin.
        // Shutdown, but persist a few things between loads...
        Shutdown(true);

        [[maybe_unused]] const System::ResultStatus result =
            Init(*m_emu_window, m_secondary_window, mem_mode, num_cores);
    }

    // Flush on save, don't flush on load
    const bool should_flush = !Archive::is_loading::value;
    gpu->ClearAll(should_flush);
    if (Archive::is_saving::value) {
        gpu->FinishHeldTransfer(); // AzaharVR timing: before anything that would have to record it
    }
    ar&* timing.get();
    for (u32 i = 0; i < num_cores; i++) {
        ar&* cpu_cores[i].get();
    }
    ar&* service_manager.get();
    ar&* archive_manager.get();
    // AzaharFrame romfsload: the state keeps where the RomFS sat in the ROM file it was made
    // with; the running ROM may hold the game elsewhere (FileSys::UseRunningRomFS)
    if (Archive::is_loading::value && app_loader) {
        archive_manager->UseRunningRomFS(*app_loader);
    }

    // NOTE: DSP doesn't like being destroyed and recreated. So instead we do an inline
    // serialization; this means that the DSP Settings need to match for loading to work.
    auto dsp_hle = dynamic_cast<AudioCore::DspHle*>(dsp_core.get());
    if (dsp_hle) {
        ar&* dsp_hle;
    } else {
        throw std::runtime_error("LLE audio not supported for save states");
    }

    ar&* memory.get();
    ar&* kernel.get();
    ar&* gpu.get();
    ar & movie;

    // This needs to be set from somewhere - might as well be here!
    if (Archive::is_loading::value) {
        u32 cheats_pid;
        ar & cheats_pid;
        timing->UnlockEventQueue();
        cheat_engine.Connect(cheats_pid);

        if (Settings::values.custom_textures) {
            custom_tex_manager->FindCustomTextures();
        }

        // The title lists and bundles of AM are not saved, they come from the host files.
        LoadAMTitles();

        // Re-register gpu callback, because gsp service changed after service_manager got
        // serialized
        auto gsp = service_manager->GetService<Service::GSP::GSP_GPU>("gsp::Gpu");
        gpu->SetInterruptHandler([gsp](Service::GSP::InterruptId interrupt_id, u64 wait_delay_ns) {
            gsp->SignalInterrupt(interrupt_id, wait_delay_ns);
        });

        // Apply per program settings and switch the shader cache to the title running when the
        // savestate was created.
        // TODO(PabloMK7): Find better way to obtain the program ID.
        const u32 thread_id = gsp->GetActiveClientThreadId();
        if (thread_id != std::numeric_limits<u32>::max()) {
            const auto thread = kernel->GetThreadByID(thread_id);
            if (thread) {
                const std::shared_ptr<Kernel::Process> process = thread->owner_process.lock();
                if (process) {
                    gpu->ApplyPerProgramSettings(process->codeset->program_id);
                    gpu->Renderer().Rasterizer()->SwitchDiskResources(process->codeset->program_id);
                }
            }
        }
    } else {
        u32 cheats_pid = cheat_engine.GetConnectedPID();
        ar & cheats_pid;
    }

    save_state_status = SaveStateStatus::NONE;
}

SERIALIZE_IMPL(System)

} // namespace Core
