// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// In-app self-updater for Steam Frame (Linux ARM64) and PCVR (Windows / Linux x86_64).
// Downloads the platform release archive over verified HTTPS (strict GitHub host allowlist),
// verifies SHA-256 against the release's SHA256SUMS when present, pre-extracts and validates
// the bundle before quitting, and spawns a detached helper to swap files and relaunch once the
// running process exits. User data (~/.local/share/AzaharFrame/user or Windows user/) is never
// touched.

#pragma once

#include <string>

class QWidget;

namespace DesktopUpdate {

enum class Result {
    Installing,    ///< downloaded, verified, extracted, and detached installer launched (caller quits)
    Cancelled,     ///< the player cancelled the download
    NotDownloaded, ///< network, TLS, or checksum failure
    NotInstalled,  ///< extraction, validation, or launcher failure
};

/// True when this build has a release package for its platform and its install folder is writable.
bool CanAutoUpdate();

/// Shows a modal progress dialog while downloading, verifying, and staging `tag`, then spawns the
/// detached apply-and-relaunch helper. Call on the GUI thread.
Result Run(QWidget* parent, const std::string& tag);

} // namespace DesktopUpdate
