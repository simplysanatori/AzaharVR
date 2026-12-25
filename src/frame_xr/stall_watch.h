// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR stallwatch: the frame loop stuck in one phase for 2 s or more, logged with what the
// other threads did last, on Windows, where the watchdog (watchdog.h) is compiled out. Always on
// there; elsewhere only with AZAHARFRAME_XR_STALL_WATCH=1. A tester's PC VR runs ended with one
// slow xrWaitFrame line and nothing after it: the next second's lines were still in the log's
// buffer when the process went. The report is an error line (the log flushes it at once) and
// from the first report until 5 s after the loop moves again every line is flushed as written.
// Off, Beat and Idle are one relaxed load; on, a store or two; a thread polls every 250 ms.

#pragma once

#include <cstdint>

namespace FrameXr::StallWatch {

/// What one poll found (Tracker::Check).
struct Verdict {
    enum class Kind {
        None,
        Stuck,  ///< in one phase for kFirstUs, or for twice as long as when last reported
        Moving, ///< a phase reported stuck has ended (or the loop left its frames)
    };
    Kind kind = Kind::None;
    int64_t stuck_us = 0;     ///< Stuck: in the phase so far; Moving: how long it was stuck
    int64_t overslept_us = 0; ///< the poll came this much late (the whole process stood still)
};

/// The decision, without clocks or threads.
class Tracker {
public:
    static constexpr int64_t kFirstUs = 2'000'000;     ///< no frame loop phase lasts this long
    static constexpr int kMaxPerStall = 6;             ///< 2, 4, 8, 16, 32 and 64 s, then quiet
    static constexpr int64_t kOversleepUs = 1'000'000; ///< over the poll interval

    /// `beat_us`: when the frame loop entered its current phase, 0 when it is not in a frame.
    /// `poll_us`: the interval the caller meant to sleep since the last call.
    Verdict Check(int64_t now_us, int64_t beat_us, int64_t poll_us) {
        Verdict v;
        if (last_check_us != 0 && now_us - last_check_us > poll_us + kOversleepUs) {
            v.overslept_us = now_us - last_check_us - poll_us;
        }
        last_check_us = now_us;
        if (stuck_beat_us != 0 && beat_us != stuck_beat_us) {
            v.kind = Verdict::Kind::Moving;
            v.stuck_us = (beat_us != 0 ? beat_us : now_us) - stuck_beat_us;
            stuck_beat_us = 0;
            reports = 0;
            return v;
        }
        if (beat_us == 0 || now_us < beat_us) {
            return v;
        }
        const int64_t stuck = now_us - beat_us;
        if (stuck < kFirstUs) {
            return v;
        }
        if (stuck_beat_us == 0) {
            stuck_beat_us = beat_us;
            next_report_us = kFirstUs;
        }
        if (stuck < next_report_us || reports >= kMaxPerStall) {
            return v;
        }
        reports++;
        while (next_report_us <= stuck) {
            next_report_us *= 2;
        }
        v.kind = Verdict::Kind::Stuck;
        v.stuck_us = stuck;
        return v;
    }

    /// The phase reported stuck has not ended.
    bool Stuck() const {
        return stuck_beat_us != 0;
    }

private:
    int64_t last_check_us = 0;
    int64_t stuck_beat_us = 0; ///< the beat a Stuck was given for, 0: none
    int64_t next_report_us = kFirstUs;
    int reports = 0;
};

/// When VR starts (Watchdog::Start): on Windows, or with AZAHARFRAME_XR_STALL_WATCH=1.
void Start();
void Stop();
/// The frame loop's thread enters `phase` (a string literal); Watchdog::Beat passes it on.
void Beat(const char* phase);
/// Not in a frame (Watchdog::Idle).
void Idle();
/// The session's state (a string literal), as OnState sees it.
void NoteState(const char* state);
/// The Qt thread is alive (a 16 ms timer of its own).
void QtTick();

} // namespace FrameXr::StallWatch
