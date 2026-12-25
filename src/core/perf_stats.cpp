// Copyright 2017-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#include <algorithm>
#include <chrono>
#include <iterator>
#include <mutex>
#include <numeric>
#include <sstream>
#include <thread>
#include <fmt/chrono.h>
#include <fmt/format.h>
#include "common/file_util.h"
#include "common/logging/log.h"
#include "common/settings.h"
#include "common/stall_telemetry.h"
#include "core/core_timing.h"
#include "core/perf_stats.h"
#include "video_core/gpu.h"

using namespace std::chrono_literals;
using DoubleSecs = std::chrono::duration<double, std::chrono::seconds::period>;
using std::chrono::duration_cast;
using std::chrono::microseconds;

constexpr double FRAME_LENGTH = 1.0 / SCREEN_REFRESH_RATE;
// Purposefully ignore the first five frames, as there's a significant amount of overhead in
// booting that we shouldn't account for
constexpr std::size_t IgnoreFrames = 5;

namespace Core {

bool PerfStats::game_frames_updated = true;

PerfStats::PerfStats(u64 title_id) : title_id(title_id) {}

PerfStats::~PerfStats() {
    if (!Settings::values.record_frame_times || title_id == 0) {
        return;
    }

    const std::time_t t = std::time(nullptr);
    std::ostringstream stream;
    std::copy(perf_history.begin() + IgnoreFrames, perf_history.begin() + current_index,
              std::ostream_iterator<double>(stream, "\n"));
    const std::string& path = FileUtil::GetUserPath(FileUtil::UserPath::LogDir);
    // %F Date format expanded is "%Y-%m-%d"
    const std::string filename =
        fmt::format("{}/{:%F-%H-%M}_{:016X}.csv", path, *std::localtime(&t), title_id);
    FileUtil::IOFile file(filename, "w");
    file.WriteString(stream.str());
}

void PerfStats::BeginSVCProcessing() {
    start_svc_time = Clock::now();
}

void PerfStats::EndSVCProcessing() {
    accumulated_svc_time += (Clock::now() - start_svc_time);
}

void PerfStats::BeginIPCProcessing() {
    start_ipc_time = Clock::now();
}

void PerfStats::EndIPCProcessing() {
    accumulated_ipc_time += (Clock::now() - start_ipc_time);
}

void PerfStats::BeginGPUProcessing() {
    start_gpu_time = Clock::now();
}

void PerfStats::EndGPUProcessing() {
    accumulated_gpu_time += (Clock::now() - start_gpu_time);
}

void PerfStats::StartSwap() {
    start_swap_time = Clock::now();
}

void PerfStats::EndSwap() {
    accumulated_swap_time += (Clock::now() - start_swap_time);
}

void PerfStats::BeginSystemFrame() {
    std::scoped_lock lock{object_mutex};

    frame_begin = Clock::now();
    frame_begin_svc_time = accumulated_svc_time;
    frame_begin_ipc_time = accumulated_ipc_time;
    frame_begin_gpu_time = accumulated_gpu_time;
    frame_begin_swap_time = accumulated_swap_time;
    frame_begin_shader_compiles =
        Common::StallTelemetry::Get().shader_compile_count.load(std::memory_order_relaxed);
    frame_begin_custom_upload_us =
        Common::StallTelemetry::Get().custom_upload_us.load(std::memory_order_relaxed);
    frame_begin_staging_wait_us =
        Common::StallTelemetry::Get().staging_wait_us.load(std::memory_order_relaxed);
    frame_begin_surface_gc_us =
        Common::StallTelemetry::Get().surface_gc_us.load(std::memory_order_relaxed);
    frame_begin_shader_builds = // AzaharFrame stall
        Common::StallTelemetry::Get().shader_builds_queued.load(std::memory_order_relaxed);
}

void PerfStats::EndSystemFrame() {
    std::scoped_lock lock{object_mutex};

    auto frame_end = Clock::now();
    const auto frame_time = frame_end - frame_begin;
    Common::StallTelemetry::Get().emu_frame_end_steady_us.store( // AzaharFrame stall
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count(),
        std::memory_order_relaxed);
    if (current_index < perf_history.size()) {
        perf_history[current_index++] =
            std::chrono::duration<double, std::milli>(frame_time).count();
    }
    accumulated_frametime += frame_time;
    last_system_frame_time = frame_time;
    system_frames += 1;

    // TODO: Track previous frame times in a less stupid way. -OS
    previous_previous_frame_length = previous_frame_length;

    previous_frame_length = frame_end - previous_frame_end;
    previous_frame_end = frame_end;

    UpdateStallTracking(frame_end, frame_time);
}

void PerfStats::UpdateStallTracking(Clock::time_point frame_end, Clock::duration frame_time) {
    // Budgets are relative to the guest vblank interval. "Slow" frames are a
    // sustained-performance signal; "stall" frames are the one-off hitches the
    // user perceives as a visible artifact, so those get logged with a
    // breakdown of where the frame spent its time.
    constexpr auto kFrameBudget =
        duration_cast<Clock::duration>(std::chrono::duration<double>(FRAME_LENGTH));
    constexpr auto kSlowThreshold = kFrameBudget + kFrameBudget / 4; // 125% (~21 ms)
    constexpr auto kStallThreshold = 3 * kFrameBudget;               // ~50 ms
    constexpr auto kStallLogInterval = 500ms;

    interval_peak_frametime = std::max(interval_peak_frametime, frame_time);

    auto& telemetry = Common::StallTelemetry::Get();
    Common::UpdateMax(telemetry.emu_worst_frame_time_us,
                      static_cast<u64>(duration_cast<microseconds>(frame_time).count()));

    if (frame_time <= kSlowThreshold) {
        return;
    }
    interval_slow_frames++;
    telemetry.emu_slow_frame_count.fetch_add(1, std::memory_order_relaxed);

    if (frame_time <= kStallThreshold) {
        return;
    }
    interval_stall_frames++;
    telemetry.emu_stall_frame_count.fetch_add(1, std::memory_order_relaxed);

    if (frame_end - last_stall_log < kStallLogInterval) {
        return;
    }
    last_stall_log = frame_end;

    // Follow the same nesting convention as GetAndResetStats: the SVC timer
    // contains IPC, which contains GPU.
    const auto ToMs = [](Clock::duration d) {
        return std::chrono::duration<double, std::milli>(d).count();
    };
    const double svc_ms = ToMs((accumulated_svc_time - frame_begin_svc_time) -
                               (accumulated_ipc_time - frame_begin_ipc_time));
    const double ipc_ms = ToMs((accumulated_ipc_time - frame_begin_ipc_time) -
                               (accumulated_gpu_time - frame_begin_gpu_time));
    const double gpu_ms = ToMs(accumulated_gpu_time - frame_begin_gpu_time);
    const double swap_ms = ToMs(accumulated_swap_time - frame_begin_swap_time);
    const double frame_ms = ToMs(frame_time);
    const double other_ms = frame_ms - svc_ms - ipc_ms - gpu_ms - swap_ms;
    const u32 compiles_this_frame =
        telemetry.shader_compile_count.load(std::memory_order_relaxed) -
        frame_begin_shader_compiles;

    // AzaharFrame: custom texture uploads (after the swap, so part of "other") and waits for
    // a full stream buffer (wherever they happened)
    const double tex_ms =
        (telemetry.custom_upload_us.load(std::memory_order_relaxed) - frame_begin_custom_upload_us) /
        1000.0;
    const double stream_wait_ms =
        (telemetry.staging_wait_us.load(std::memory_order_relaxed) - frame_begin_staging_wait_us) /
        1000.0;
    const double gc_ms =
        (telemetry.surface_gc_us.load(std::memory_order_relaxed) - frame_begin_surface_gc_us) /
        1000.0;
    LOG_WARNING(Core,
                "[STALL] Emu frame took {:.1f} ms (budget {:.1f} ms): svc={:.1f} ipc={:.1f} "
                "gpu={:.1f} swap={:.1f} other={:.1f} ms (custom textures {:.1f}, surface frees "
                "{:.1f}, stream buffer waits {:.1f}); {} draw-time shader compile(s) this frame, {} "
                "shader and pipeline build(s) queued (Vulkan)",
                frame_ms, ToMs(kFrameBudget), svc_ms, ipc_ms, gpu_ms, swap_ms, other_ms, tex_ms,
                gc_ms, stream_wait_ms, compiles_this_frame,
                telemetry.shader_builds_queued.load(std::memory_order_relaxed) -
                    frame_begin_shader_builds);
}

void PerfStats::EndGameFrame() {
    std::scoped_lock lock{object_mutex};

    game_frames += 1;
    total_game_frames += 1;
    PerfStats::game_frames_updated = true;
}

double PerfStats::GetMeanFrametime() const {
    std::scoped_lock lock{object_mutex};

    if (current_index <= IgnoreFrames) {
        return 0;
    }

    const double sum = std::accumulate(perf_history.begin() + IgnoreFrames,
                                       perf_history.begin() + current_index, 0.0);
    return sum / static_cast<double>(current_index - IgnoreFrames);
}

PerfStats::Clock::duration PerfStats::GetLastSystemFrameTime() const {
    std::scoped_lock lock{object_mutex};
    return last_system_frame_time;
}

u64 PerfStats::GetGameFrameCount() const {
    std::scoped_lock lock{object_mutex};
    return total_game_frames;
}

PerfStats::Results PerfStats::GetAndResetStats(microseconds current_system_time_us) {
    std::scoped_lock lock{object_mutex};

    const auto now = Clock::now();
    // Walltime elapsed since stats were reset
    const auto interval = duration_cast<DoubleSecs>(now - reset_point).count();

    const auto system_us_per_second = (current_system_time_us - reset_point_system_us) / interval;

    last_stats.system_fps = static_cast<double>(system_frames) / interval;
    last_stats.game_fps = static_cast<double>(game_frames) / interval;
    last_stats.time_vblank_interval =
        system_frames ? (duration_cast<DoubleSecs>(accumulated_frametime).count() /
                         static_cast<double>(system_frames))
                      : 0;
    last_stats.time_hle_svc =
        system_frames
            ? (duration_cast<DoubleSecs>(accumulated_svc_time - accumulated_ipc_time).count() /
               static_cast<double>(system_frames))
            : 0;
    last_stats.time_hle_ipc =
        system_frames
            ? (duration_cast<DoubleSecs>(accumulated_ipc_time - accumulated_gpu_time).count() /
               static_cast<double>(system_frames))
            : 0;
    last_stats.time_gpu = system_frames ? (duration_cast<DoubleSecs>(accumulated_gpu_time).count() /
                                           static_cast<double>(system_frames))
                                        : 0;
    last_stats.time_swap = system_frames
                               ? (duration_cast<DoubleSecs>(accumulated_swap_time).count() /
                                  static_cast<double>(system_frames))
                               : 0;

    last_stats.time_remaining =
        system_frames ? (duration_cast<DoubleSecs>((accumulated_frametime - accumulated_svc_time) -
                                                   accumulated_swap_time)
                             .count() /
                         static_cast<double>(system_frames))
                      : 0;
    last_stats.emulation_speed = system_us_per_second.count() / 1'000'000.0;
    last_stats.artic_transmitted = static_cast<double>(artic_transmitted) / interval;
    last_stats.artic_events.raw = artic_events.raw | prev_artic_event.raw;
    last_stats.frametime_peak = duration_cast<DoubleSecs>(interval_peak_frametime).count();
    last_stats.slow_frames = interval_slow_frames;
    last_stats.stall_frames = interval_stall_frames;

    // Reset counters
    reset_point = now;
    reset_point_system_us = current_system_time_us;
    accumulated_frametime = Clock::duration::zero();
    system_frames = 0;
    // AzaharFrame: a frame in progress keeps its own start values relative to the new zero, so
    // the breakdown of a stall that spans this reset (the status bar's, once a second) stays right
    // instead of going negative and leaving everything in "other"
    frame_begin_svc_time -= accumulated_svc_time;
    frame_begin_ipc_time -= accumulated_ipc_time;
    frame_begin_gpu_time -= accumulated_gpu_time;
    frame_begin_swap_time -= accumulated_swap_time;
    accumulated_svc_time = Clock::duration::zero();
    accumulated_ipc_time = Clock::duration::zero();
    accumulated_gpu_time = Clock::duration::zero();
    accumulated_swap_time = Clock::duration::zero();
    game_frames = 0;
    artic_transmitted = 0;
    prev_artic_event.raw &= artic_events.raw;
    interval_peak_frametime = Clock::duration::zero();
    interval_slow_frames = 0;
    interval_stall_frames = 0;

    return last_stats;
}

PerfStats::Results PerfStats::GetLastStats() {
    std::scoped_lock lock{object_mutex};

    return last_stats;
}

double PerfStats::GetLastFrameTimeScale() const {
    std::scoped_lock lock{object_mutex};

    return duration_cast<DoubleSecs>(previous_frame_length).count() / FRAME_LENGTH;
}

double PerfStats::GetStableFrameTimeScale() const {
    std::scoped_lock lock{object_mutex};

    const double stable_previous_frame_length =
        (duration_cast<DoubleSecs>(previous_frame_length).count() +
         duration_cast<DoubleSecs>(previous_previous_frame_length).count()) /
        2;
    return stable_previous_frame_length / FRAME_LENGTH;
}

void FrameLimiter::WaitForFrameAdvance() {
    if (wait_callback) {
        // Let the callback wait in short steps, checking for the frame advance in between
        constexpr auto check_interval = std::chrono::milliseconds(2);
        while (!frame_advance_event.IsSet()) {
            wait_callback(std::chrono::steady_clock::now() + check_interval);
        }
    }
    frame_advance_event.Wait();
    frame_advance_event.Reset();
}

void FrameLimiter::SetWaitCallback(WaitCallback callback) {
    wait_callback = std::move(callback);
}

void FrameLimiter::WaitOnce() {
    if (frame_advancing_enabled) {
        // Frame advancing is enabled: wait on event instead of doing framelimiting
        WaitForFrameAdvance();
    }
}

void FrameLimiter::DoFrameLimiting(microseconds current_system_time_us) {
    // AzaharFrame pacing: in VR at 120 Hz the game runs at exactly 60 pictures a second, each
    // ready at a set place between two of the headset's latches (common/xr_pacer.h).
    auto& pace_shared = Common::XrPacer::Get();
    const Common::XrPacer::LimiterLock::Step pace = pace_lock.Frame(
        pace_shared, frame_advancing_enabled, Settings::GetFrameLimit(),
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());

    const int64_t xr_wait_us = // AzaharVR timing: since the last call
        pace_shared.emu_wait_us.exchange(0, std::memory_order_relaxed);

    if (frame_advancing_enabled) {
        // Frame advancing is enabled: wait on event instead of doing framelimiting
        last_interval_emulated = last_interval_work = microseconds::zero(); // AzaharVR timing
        WaitForFrameAdvance();
        return;
    }

    auto now = Clock::now();
    // AzaharVR timing
    last_interval_emulated = current_system_time_us - previous_system_time_us;
    last_interval_work = std::max(duration_cast<microseconds>(now - previous_walltime) -
                                      microseconds{xr_wait_us},
                                  microseconds::zero());
    double sleep_scale = Settings::GetFrameLimit() / 100.0 * pace.speed;

    if (Settings::GetFrameLimit() == 0) {
        return;
    }

    // Max lag caused by slow frames. Shouldn't be more than the length of a frame at the current
    // speed percent or it will clamp too much and prevent this from properly limiting to that
    // percent. High values means it'll take longer after a slow frame to recover and start limiting
    const microseconds max_lag_time_us = duration_cast<microseconds>(
        std::chrono::duration<double, std::chrono::microseconds::period>(25ms / sleep_scale));
    frame_limiting_delta_err += duration_cast<microseconds>(
        std::chrono::duration<double, std::chrono::microseconds::period>(
            (current_system_time_us - previous_system_time_us) / sleep_scale));
    frame_limiting_delta_err -= duration_cast<microseconds>(now - previous_walltime);
    frame_limiting_delta_err += microseconds{pace.correction_us}; // AzaharFrame pacing
    frame_limiting_delta_err =
        std::clamp(frame_limiting_delta_err, -max_lag_time_us, max_lag_time_us);

    pace_lock.NoteSleep(pace_shared, frame_limiting_delta_err > microseconds::zero());
    if (frame_limiting_delta_err > microseconds::zero()) {
        if (wait_callback) {
            wait_callback(std::chrono::steady_clock::now() + frame_limiting_delta_err);
        } else {
            std::this_thread::sleep_for(frame_limiting_delta_err);
        }
        auto now_after_sleep = Clock::now();
        frame_limiting_delta_err -= duration_cast<microseconds>(now_after_sleep - now);
        now = now_after_sleep;
    }

    previous_system_time_us = current_system_time_us;
    previous_walltime = now;
    pace_lock.NoteWake(pace_shared, std::chrono::duration_cast<std::chrono::nanoseconds>(
                                        std::chrono::steady_clock::now().time_since_epoch())
                                        .count()); // AzaharFrame pacing
}

bool FrameLimiter::IsFrameAdvancing() const {
    return frame_advancing_enabled;
}

void FrameLimiter::SetFrameAdvancing(bool value) {
    const bool was_enabled = frame_advancing_enabled.exchange(value);
    if (was_enabled && !value) {
        // Set the event to let emulation continue
        frame_advance_event.Set();
    }
}

void FrameLimiter::AdvanceFrame() {
    frame_advance_event.Set();
}

} // namespace Core
