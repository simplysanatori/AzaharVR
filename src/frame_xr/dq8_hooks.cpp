// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_xr/dq8_hooks.h"

#include <algorithm>
#include <atomic>
#include <memory>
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

namespace FrameXr::Dq8 {

namespace {

std::atomic<uint32_t> g_boot{0}; ///< OnGameBoot's count: a new run reads the code again
std::atomic<uint64_t> g_title{0};
std::atomic<uint8_t> g_avail{0};
std::atomic<bool> g_on{false};

/// Emulation thread only.
struct State {
    const Kernel::Process* process = nullptr;
    uint64_t title = 0;
    uint32_t boot = 0;
    Spots spots;
    Availability avail = Availability::Unknown;
    bool on = false;
    std::string refused; ///< logged once
    CullTurn::Hold hold;
};

State& TheState() {
    static State s;
    return s;
}

void Publish(const State& s) {
    g_title.store(s.process ? s.title : 0, std::memory_order_relaxed);
    g_avail.store(static_cast<uint8_t>(s.process ? s.avail : Availability::Unknown),
                  std::memory_order_relaxed);
    g_on.store(s.process && s.on, std::memory_order_relaxed);
}

/// The fix's setting (per game: 0 automatic, 1 on, 2 off); the test switch AZAHARFRAME_DQ8_FIXES
/// ("ch=1": Culling Follows Head on) stands in for it, live (a run without the menu).
uint32_t Setting() {
    if (const auto text = Common::FrameTestSwitches::Value("AZAHARFRAME_DQ8_FIXES")) {
        const std::size_t at = text->find("ch=");
        if (at != std::string::npos && at + 3 < text->size() && (*text)[at + 3] >= '0' &&
            (*text)[at + 3] <= '2') {
            return static_cast<uint32_t>((*text)[at + 3] - '0');
        }
    }
    return Settings::values.vr_dq8_culling_follows_head.GetValue();
}

std::string Where(const Spots& s) {
    return fmt::format("call {:#x}, builder {:#x}, stub {:#x}", s.call, s.builder, s.cave);
}

void ReadCode(State& s, const Kernel::Process& process, Memory::MemorySystem& memory) {
    const auto& seg = process.codeset->CodeSegment();
    std::vector<uint8_t> bytes(seg.size);
    memory.ReadBlock(process, seg.addr, bytes.data(), bytes.size());
    s.spots = Dq8::Locate(Code{seg.addr, bytes}, seg.addr + static_cast<uint32_t>(seg.size));
    s.avail = !s.spots.Ok()                                     ? Availability::NotFound
              : s.title == kHomeTitle && HomeLayout(s.spots) ? Availability::Home
                                                                : Availability::Other;
    if (s.spots.Ok()) {
        LOG_INFO(Frontend, "dq8: {} found ({}): {}", kText.name,
                 s.avail == Availability::Home ? "the build it was made with" : "another build",
                 Where(s.spots));
    } else {
        LOG_INFO(Frontend, "dq8: {} not found: {}", kText.name, s.spots.why);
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
    const CullTurn::View view = s.hold.Step(CullTurn::Latest());
    const bool want = Wanted(Setting(), s.avail) && CullTurn::Needed(view);
    const std::vector<Write> words = Words(s.spots, Block(view));
    if (words.empty()) {
        Publish(s);
        return;
    }
    std::vector<uint32_t> now(words.size());
    for (std::size_t w = 0; w < words.size(); w++) {
        now[w] = memory.Read32(*process, words[w].addr);
    }
    const Step step = Decide(words, now, want);
    if (step.kind == Step::Kind::Refuse) {
        if (s.refused != step.why) {
            s.refused = step.why;
            LOG_WARNING(Frontend, "dq8: {} left out: {}", kText.name, step.why);
        }
        s.on = false;
        Publish(s);
        return;
    }
    if (step.kind == Step::Kind::Write) {
        // Off: the call back first, then the stub cleared (all at this VBlank, the game stopped).
        std::vector<std::pair<uint32_t, uint32_t>> writes = step.writes;
        if (!want) {
            std::reverse(writes.begin(), writes.end());
        }
        std::size_t code = 0;
        for (const auto& [addr, value] : writes) {
            memory.Write32(*process, addr, value);
            if (!InBlock(s.spots, addr)) {
                system.InvalidateCacheRangeAllContexts(addr, sizeof(uint32_t));
                code++;
            }
        }
        if (code > 0 && want) {
            LOG_INFO(Frontend,
                     "dq8: {} on{}: {} words (margin {:.2f} across, {:.2f} up and down, {}): {}",
                     kText.name, s.on ? " again (the game's words were back)" : "", code,
                     view.factor_x, view.factor_y,
                     view.turning ? "turns with the head" : "not turning", Where(s.spots));
        } else if (code > 0) {
            LOG_INFO(Frontend, "dq8: {} off: the game's {} words back", kText.name, code);
        }
    }
    s.on = want;
    s.refused.clear();
    Publish(s);
}

} // namespace

void OnGameBoot(uint64_t title_id) {
    g_boot.fetch_add(1, std::memory_order_relaxed);
    if (!IsTitle(title_id)) {
        return;
    }
    static std::atomic<bool> installed{false};
    if (!installed.exchange(true)) {
        Common::FrameEmuPoll::SetDq8Fix(Hook);
    }
}

Availability AvailabilityNow() {
    return static_cast<Availability>(g_avail.load(std::memory_order_relaxed));
}

bool IsOn() {
    return g_on.load(std::memory_order_relaxed);
}

uint64_t RunningTitle() {
    return g_title.load(std::memory_order_relaxed);
}

} // namespace FrameXr::Dq8
