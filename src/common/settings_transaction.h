// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Live-preview settings transaction helper (inspired by PCSX2 Stereoscopic's SettingsTransaction):
// lets VR sliders preview live changes immediately and either Commit() or Rollback() cleanly.

#pragma once

#include <functional>
#include <vector>

namespace Common {

class SettingsTransaction {
public:
    SettingsTransaction() = default;
    ~SettingsTransaction() {
        Rollback();
    }

    SettingsTransaction(const SettingsTransaction&) = delete;
    SettingsTransaction& operator=(const SettingsTransaction&) = delete;

    /// Captures a snapshot of `target` on first edit and applies `new_value` immediately for live
    /// preview. Calling Set() repeatedly on the same target keeps the original rollback value.
    template <typename T>
    void Preview(T& target, const T& new_value) {
        const void* key = static_cast<const void*>(&target);
        bool tracked = false;
        for (const auto& entry : entries) {
            if (entry.key == key) {
                tracked = true;
                break;
            }
        }
        if (!tracked) {
            T original = target;
            entries.push_back(Entry{key, [&target, original]() { target = original; }});
        }
        target = new_value;
        active = true;
    }

    /// Commits all previewed changes so destruction will not revert them.
    void Commit() {
        entries.clear();
        active = false;
    }

    /// Reverts all previewed values back to their pre-transaction snapshots.
    void Rollback() {
        if (!active) {
            return;
        }
        for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
            it->restore();
        }
        entries.clear();
        active = false;
    }

    bool Active() const {
        return active;
    }

    std::size_t TrackedCount() const {
        return entries.size();
    }

private:
    struct Entry {
        const void* key = nullptr;
        std::function<void()> restore;
    };

    std::vector<Entry> entries;
    bool active = false;
};

} // namespace Common
