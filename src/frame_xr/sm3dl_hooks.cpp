// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_xr/sm3dl_hooks.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <fmt/format.h>

#include "common/frame_emu_poll.h"
#include "common/frame_test_switches.h"
#include "common/logging/log.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/hle/kernel/process.h"
#include "core/memory.h"
#include "video_core/scope_mask.h"

namespace FrameXr::Sm3dl {

namespace {

std::atomic<float> g_margin{1.0f};
std::atomic<uint32_t> g_margin_count{0}; ///< PublishDrawFactor's calls
// The head's turn for the cull pass's view (PublishTurn): the rotation, whether mode 3 turns the
// picture, and a count of the calls (a stale one counts as none).
std::mutex g_turn_mutex;
Turn g_turn = kNoTurn;
bool g_turn_on = false;
uint32_t g_turn_count = 0;
std::atomic<uint32_t> g_boot{0}; ///< OnGameBoot's count: a new run reads the code again
std::atomic<uint64_t> g_title{0};
std::array<std::atomic<uint8_t>, kFixCount> g_avail{};
std::array<std::atomic<bool>, kFixCount> g_on{};

/// Emulation thread only.
struct State {
    const Kernel::Process* process = nullptr;
    uint64_t title = 0;
    uint32_t boot = 0;
    Spots spots;
    std::array<Availability, kFixCount> avail{};
    std::array<bool, kFixCount> on{};
    float k = 1.0f; ///< Wider Culling's, as written
    bool turning = false; ///< Wider Culling's head turn followed
    std::array<std::string, kFixCount> refused; ///< logged once
};

State& TheState() {
    static State s;
    return s;
}

void Publish(const State& s) {
    g_title.store(s.process ? s.title : 0, std::memory_order_relaxed);
    for (int i = 0; i < kFixCount; i++) {
        g_avail[static_cast<std::size_t>(i)].store(
            static_cast<uint8_t>(s.process ? s.avail[static_cast<std::size_t>(i)]
                                           : Availability::Unknown),
            std::memory_order_relaxed);
        g_on[static_cast<std::size_t>(i)].store(s.process && s.on[static_cast<std::size_t>(i)],
                                                std::memory_order_relaxed);
    }
}

/// The fix's setting; the test switch AZAHARFRAME_SM3DL_FIXES ("wc=1,nb=2": Wider Culling,
/// No Cutscene Bars; 0 automatic, 1 on, 2 off; "ht=0" below) stands in for it, live (a run
/// without the menu).
uint32_t SettingFor(Fix fix) {
    const char* key = fix == Fix::WiderCulling ? "wc=" : "nb=";
    if (const auto text = Common::FrameTestSwitches::Value("AZAHARFRAME_SM3DL_FIXES")) {
        const std::size_t at = text->find(key);
        if (at != std::string::npos && at + 3 < text->size() && (*text)[at + 3] >= '0' &&
            (*text)[at + 3] <= '2') {
            return static_cast<uint32_t>((*text)[at + 3] - '0');
        }
    }
    return fix == Fix::WiderCulling ? Settings::values.vr_sm3dl_wider_culling.GetValue()
                                    : Settings::values.vr_sm3dl_no_cutscene_bars.GetValue();
}

/// Whether Wider Culling follows the head (test switch AZAHARFRAME_SM3DL_FIXES "ht=0": the
/// margin only, to see what the head turn adds).
bool HeadTurnAllowed() {
    const auto text = Common::FrameTestSwitches::Value("AZAHARFRAME_SM3DL_FIXES");
    return !text || text->find("ht=0") == std::string::npos;
}

/// The margin, 1 once 120 VBlanks (2 s of the game running) went by with none published. In
/// VBlanks, not time, so a pause (the menu open) doesn't drop it; and a margin of 1 counts after
/// 60 VBlanks of it, so a state load (Immersive off for a moment) doesn't take the fix out and put
/// it back. Emulation thread.
float MarginNow() {
    static uint32_t seen = 0;
    static int quiet = 0;
    static int low = 0;
    static float held = 1.0f;
    const uint32_t count = g_margin_count.load(std::memory_order_relaxed);
    quiet = count != seen ? 0 : quiet + 1;
    seen = count;
    const float now = quiet > 120 ? 1.0f : g_margin.load(std::memory_order_relaxed);
    if (now > 1.0f) {
        held = now;
        low = 0;
    } else if (++low > 60) {
        held = 1.0f;
    }
    return held;
}

/// The head's turn to give the cull pass's view now: the identity when the picture doesn't turn
/// (not mode 3, or none published for 120 VBlanks). `on`: whether it turns; going off counts after
/// 60 VBlanks of it, as the margin. Emulation thread.
Turn TurnNow(bool& on) {
    static uint32_t seen = 0;
    static int quiet = 0;
    static int off = 0;
    static bool held = false;
    Turn turn;
    bool now;
    uint32_t count;
    {
        std::scoped_lock lock{g_turn_mutex};
        turn = g_turn;
        now = g_turn_on;
        count = g_turn_count;
    }
    quiet = count != seen ? 0 : quiet + 1;
    seen = count;
    now = now && quiet <= 120;
    if (now) {
        held = true;
        off = 0;
    } else if (++off > 60) {
        held = false;
    }
    on = held;
    return now ? turn : kNoTurn;
}

std::string Where(const Spots& s, Fix fix) {
    if (fix == Fix::WiderCulling) {
        return fmt::format("call {:#x}, getFovy {:#x}, stub {:#x}; frustum call {:#x}, builder "
                           "{:#x}, head stub {:#x}; far distance {}",
                           s.cull.at, s.get_fovy, s.cave + kCullStubOffset, s.frustum_call.at,
                           s.frustum, s.HeadStub(),
                           s.far_word != 0 ? fmt::format("{:#x}", s.far_word) : "left alone");
    }
    std::string calls;
    for (const CallSite& c : s.cinema) {
        calls += fmt::format("{}{:#x}", calls.empty() ? "" : " ", c.at);
    }
    return fmt::format("{} calls ({}), hide-pane {:#x}, stub {:#x}", s.cinema.size(), calls,
                       s.hide_pane, s.cave + kCinemaStubOffset);
}

void ReadCode(State& s, const Kernel::Process& process, Memory::MemorySystem& memory) {
    const auto& seg = process.codeset->CodeSegment();
    std::vector<uint8_t> bytes(seg.size);
    memory.ReadBlock(process, seg.addr, bytes.data(), bytes.size());
    s.spots = Locate(Code{seg.addr, bytes}, seg.addr + static_cast<uint32_t>(seg.size));
    for (int i = 0; i < kFixCount; i++) {
        const Fix fix = static_cast<Fix>(i);
        const bool found = fix == Fix::WiderCulling ? s.spots.CullOk() : s.spots.BarsOk();
        s.avail[static_cast<std::size_t>(i)] =
            !found ? Availability::NotFound
            : s.title == kHomeTitle && HomeLayout(s.spots, fix) ? Availability::Home
                                                                : Availability::Other;
        const char* name = kText[static_cast<std::size_t>(i)].name;
        if (found) {
            LOG_INFO(Frontend, "sm3dl: {} found ({}): {}", name,
                     s.avail[static_cast<std::size_t>(i)] == Availability::Home
                         ? "the build it was made with"
                         : "another build",
                     Where(s.spots, fix));
        } else {
            LOG_INFO(Frontend, "sm3dl: {} not found: {}", name,
                     fix == Fix::WiderCulling ? s.spots.why_cull : s.spots.why_bars);
        }
    }
}

void Hook(int64_t /*ticks*/) {
    State& s = TheState();
    Core::System& system = Core::System::GetInstance();
    std::shared_ptr<Kernel::Process> process;
    if (system.IsPoweredOn()) {
        for (const auto& candidate : system.Kernel().GetProcessList()) {
            if (candidate && candidate->codeset && IsTitle(candidate->codeset->program_id)) {
                process = candidate;
                break;
            }
        }
    }
    if (!process) {
        if (s.process != nullptr) {
            s = State{};
            Publish(s);
        }
        return;
    }
    Memory::MemorySystem& memory = system.Memory();
    const uint64_t title = process->codeset->program_id;
    const uint32_t boot = g_boot.load(std::memory_order_relaxed);
    if (process.get() != s.process || title != s.title || boot != s.boot) {
        s = State{};
        s.process = process.get();
        s.title = title;
        s.boot = boot;
        ReadCode(s, *process, memory);
    }
    for (int i = 0; i < kFixCount; i++) {
        const std::size_t n = static_cast<std::size_t>(i);
        const Fix fix = static_cast<Fix>(i);
        const uint32_t setting = SettingFor(fix);
        bool want = Wanted(setting, s.avail[n]);
        float k = 1.0f, margin = 1.0f;
        bool turning = false;
        Turn turn = kNoTurn;
        if (fix == Fix::WiderCulling) {
            margin = MarginNow();
            k = std::round(CullFactor(margin) * 1000.0f) / 1000.0f; // a margin easing in: steps
            turn = TurnNow(turning);
            if (!HeadTurnAllowed()) {
                turning = false;
                turn = kNoTurn;
            }
            want = want && (k > 1.0f || turning);
        }
        const std::vector<Write> words = Words(s.spots, fix, want ? k : s.k, turn);
        if (words.empty()) {
            continue;
        }
        std::vector<uint32_t> now(words.size());
        for (std::size_t w = 0; w < words.size(); w++) {
            now[w] = memory.Read32(*process, words[w].addr);
        }
        const Step step = Decide(words, now, want);
        if (step.kind == Step::Kind::Refuse) {
            if (s.refused[n] != step.why) {
                s.refused[n] = step.why;
                LOG_WARNING(Frontend, "sm3dl: {} left out: {}", kText[n].name, step.why);
            }
            s.on[n] = false;
            continue;
        }
        if (step.kind == Step::Kind::Write) {
            const uint32_t k_word = s.spots.cave + kCullStubOffset + 5 * 4;
            bool code = false, k_changed = false;
            for (const auto& [addr, value] : step.writes) {
                memory.Write32(*process, addr, value);
                const auto it = std::find_if(words.begin(), words.end(),
                                             [a = addr](const Write& w) { return w.addr == a; });
                if (it == words.end() || !it->data) { // the turn's block is only read as data
                    system.InvalidateCacheRangeAllContexts(addr, sizeof(uint32_t));
                }
                code = code || it == words.end() || !it->any;
                k_changed = k_changed || addr == k_word;
            }
            if (want && s.on[n] && !code) {
                if (k_changed) { // the turn's block changes every VBlank the head moves: no line
                    LOG_INFO(Frontend, "sm3dl: {}: k {:.3f} (margin {:.2f})", kText[n].name, k,
                             margin);
                }
            } else if (want) {
                LOG_INFO(Frontend, "sm3dl: {} on{}{}: {} words: {}", kText[n].name,
                         s.on[n] ? " again (the game's words were back)" : "",
                         fix == Fix::WiderCulling
                             ? fmt::format(" (k {:.3f}, margin {:.2f}, head turn {})", k, margin,
                                           turning ? "followed" : "not in this mode")
                             : std::string{},
                         step.writes.size(), Where(s.spots, fix));
            } else {
                LOG_INFO(Frontend, "sm3dl: {} off: the game's {} words back", kText[n].name,
                         step.writes.size());
            }
        }
        if (want) {
            s.k = fix == Fix::WiderCulling ? k : s.k;
        }
        if (fix == Fix::WiderCulling && want && s.on[n] && turning != s.turning) {
            LOG_INFO(Frontend, "sm3dl: {}: head turn {}", kText[n].name,
                     turning ? "followed (Immersive mode 3)" : "not followed (not mode 3)");
        }
        if (fix == Fix::WiderCulling) {
            s.turning = want && turning;
        }
        s.on[n] = want;
        s.refused[n].clear();
    }
    Publish(s);
}

} // namespace

void OnGameBoot(uint64_t title_id) {
    g_boot.fetch_add(1, std::memory_order_relaxed);
    VideoCore::ScopeMask::g_game.store(IsTitle(title_id), std::memory_order_relaxed);
    if (!IsTitle(title_id)) {
        return;
    }
    static std::atomic<bool> installed{false};
    if (!installed.exchange(true)) {
        Common::FrameEmuPoll::SetGameFix(Hook);
    }
}

void PublishDrawFactor(float margin) {
    g_margin.store(std::isfinite(margin) && margin > 1.0f ? margin : 1.0f,
                   std::memory_order_relaxed);
    g_margin_count.fetch_add(1, std::memory_order_relaxed);
}

void PublishTurn(const std::array<float, 16>* inv_view) {
    std::scoped_lock lock{g_turn_mutex};
    g_turn_on = inv_view != nullptr;
    g_turn = inv_view != nullptr ? TurnFromInverseView(*inv_view) : kNoTurn;
    for (const float v : g_turn) {
        if (!std::isfinite(v)) {
            g_turn = kNoTurn;
            g_turn_on = false;
            break;
        }
    }
    g_turn_count++;
}

Availability AvailabilityOf(Fix fix) {
    return static_cast<Availability>(
        g_avail[static_cast<std::size_t>(fix)].load(std::memory_order_relaxed));
}

bool IsOn(Fix fix) {
    return g_on[static_cast<std::size_t>(fix)].load(std::memory_order_relaxed);
}

uint64_t RunningTitle() {
    return g_title.load(std::memory_order_relaxed);
}

} // namespace FrameXr::Sm3dl
