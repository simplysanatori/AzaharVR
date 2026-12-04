// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR cpuwide: since the Steam Frame's SteamOS 0.5.11 (build 20261201) every app Steam starts
// inherits CPUAffinity=0-4 from /etc/systemd/user.conf: the two small cores and three of the six
// fast ones, without the prime core. It is only an inherited mask (no cpuset), so the program
// widens it to every online CPU at start, before any thread is made (they inherit it). The test
// switch AZAHARFRAME_CPU_AFFINITY=keep leaves it as it is. Linux only, not Android.

#pragma once

#include <string>

namespace Common::CpuAffinity {

/// In main, before any thread: widen the process's CPU set to every online CPU.
void WidenAtStart();

/// What WidenAtStart did, for the log once logging runs (empty when nothing was done).
const std::string& StartNote();

} // namespace Common::CpuAffinity
