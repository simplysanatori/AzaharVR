// Copyright 2023-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <utility>

#include "common/unique_function.h"

namespace Common {

/// Something made on another thread, and whether it is there yet.
///
/// AzaharVR: with SetWork, what makes it is kept here and runs once, on the first thread that
/// calls RunWork: a worker when its turn in the queue comes, or a thread that needs it now
/// (FinishNow), which then has no queue to wait for.
struct AsyncHandle {
public:
    AsyncHandle(bool is_done_ = false) : is_done{is_done_} {}

    [[nodiscard]] bool IsDone() noexcept {
        return is_done.load(std::memory_order::acquire);
    }

    void WaitDone() noexcept {
        std::unique_lock lock{mutex};
        condvar.wait(lock, [this] { return is_done.load(std::memory_order::relaxed); });
    }

    void MarkDone(bool done = true) noexcept {
        std::scoped_lock lock{mutex};
        is_done = done;
        condvar.notify_all();
    }

    /// Once, before anything can call RunWork. `work_` ends in MarkDone.
    void SetWork(UniqueFunction<void> work_) {
        work = std::move(work_);
        work_state.store(WorkState::Ready, std::memory_order::release);
    }

    /// Runs the work unless a thread has begun it, or there is none. True when it ran here.
    bool RunWork() {
        WorkState ready = WorkState::Ready;
        if (!work_state.compare_exchange_strong(ready, WorkState::Taken,
                                                std::memory_order::acq_rel)) {
            return false;
        }
        const UniqueFunction<void> mine = std::move(work);
        mine();
        return true;
    }

    /// Done when this returns: made here if no thread has begun it, else waited for.
    void FinishNow() {
        if (!IsDone()) {
            RunWork();
            WaitDone();
        }
    }

private:
    enum class WorkState { None, Ready, Taken };

    std::condition_variable condvar;
    std::mutex mutex;
    std::atomic_bool is_done{false};
    std::atomic<WorkState> work_state{WorkState::None};
    UniqueFunction<void> work;
};

} // namespace Common
