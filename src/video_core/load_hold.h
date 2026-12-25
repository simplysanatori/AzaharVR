// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include "common/common_types.h"

/// AzaharVR: a save state brings the console's memory, not the host's images. Until the game has
/// drawn again the top screen would show what that memory holds where its pictures are: the
/// screen's own low resolution, the 2D at the game's place, in Kid Icarus: Uprising half an eye of
/// other data. The first pictures drawn after it lack what the app does to them (its game hooks go
/// in at the first VBlank, the view they ask for a VBlank later). So the top screen is black after
/// a load until what each eye shows was copied out from kFrom VBlanks on, kMost at most (a game
/// that stands still, or draws its screen itself). AZAHARFRAME_LOAD_HOLD=0 (read at each load):
/// shown at once, as before.
namespace VideoCore {

class LoadHold {
public:
    static constexpr u32 kFrom = 3;
    static constexpr u32 kMost = 30; ///< half a second

    /// A state was loaded.
    void Loaded(bool hold) {
        *this = {};
        waiting = hold;
    }
    /// A VBlank begins.
    void VBlank() {
        if (waiting && ++vblanks > kMost) {
            waiting = false;
        }
    }
    /// The GPU copied `size` bytes to `out`.
    void Copied(PAddr out, u32 size) {
        if (!waiting || vblanks < kFrom || size == 0) {
            return;
        }
        for (const Copy& c : copies) {
            if (c.out == out && c.size >= size) {
                return;
            }
        }
        copies[next++ % copies.size()] = {out, size};
    }
    /// Whether the top screen still waits, its eyes shown from `left` and `right` (the same, or 0:
    /// one picture for both).
    bool Holds(PAddr left, PAddr right) {
        if (waiting && Drawn(left) && (right == 0 || Drawn(right))) {
            waiting = false;
        }
        return waiting;
    }
    bool Waiting() const {
        return waiting;
    }
    u32 VBlanks() const {
        return vblanks;
    }

private:
    struct Copy {
        PAddr out = 0;
        u32 size = 0;
    };
    bool Drawn(PAddr at) const {
        for (const Copy& c : copies) {
            if (at >= c.out && at - c.out < c.size) {
                return true;
            }
        }
        return false;
    }

    std::array<Copy, 8> copies{};
    std::size_t next = 0;
    u32 vblanks = 0;
    bool waiting = false;
};

/// The emulation thread's.
inline LoadHold g_load_hold;

} // namespace VideoCore
