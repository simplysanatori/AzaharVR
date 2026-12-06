// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// What the cores need of downloaded cheats (cheat_db.h), kept apart from it: cheat_db.h reaches
// core/cheats/online.h, whose namespace Cheats collides with gba-ds's `Cheats` type in gba_core.cpp.

#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

#include "frame_cores/core_backend.h"

namespace FrameCores::CheatDb {

inline constexpr std::size_t kMaxStoredCheats = 4000; // a game's list, own and downloaded

/// Puts the entries `incoming` into `list` after its own, off, leaving out one with the same name
/// and code, up to kMaxStoredCheats. Backfills missing categories on matching existing cheats.
/// Returns how many new cheats were added; sets `*updated` if any existing entry was categorized.
inline int MergeImported(std::vector<CheatEntry>& list, const std::vector<CheatEntry>& incoming,
                         bool* updated = nullptr) {
    int added = 0;
    for (const auto& in : incoming) {
        auto it = std::find_if(list.begin(), list.end(), [&](const CheatEntry& e) {
            return e.name == in.name && e.code == in.code;
        });
        if (it != list.end()) {
            if (it->category.empty() && !in.category.empty()) {
                it->category = in.category;
                if (updated) {
                    *updated = true;
                }
            }
            continue;
        }
        if (list.size() >= kMaxStoredCheats) {
            break;
        }
        list.push_back(CheatEntry{in.name, in.code, false, in.category});
        ++added;
    }
    return added;
}

} // namespace FrameCores::CheatDb
