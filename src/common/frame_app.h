// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <string>

#include "common/frame_product.h"

/// AzaharVR appnames: which app this program is, at run time. The same libraries make more than
/// one app: Azahar VR changes nothing here, another one calls Set() first thing in its main, before
/// the test switches are read and before any thread starts. What a build is (PC, Quest, the
/// controller schemes) stays in frame_product.h. The defaults are Azahar VR's own texts, place by
/// place, so its names differ between fields.
namespace Common::FrameApp {

struct Identity {
    /// Window titles, --version, About, the OpenXR application and its action set.
    const char* name = FrameProduct::kName;
    /// The dock icon, the crash report's and the About window's title, the save state texts.
    const char* long_name = "Azahar for Frame";
    /// In sentences ("Azahar Closed Unexpectedly"), message box titles, the volume mixer.
    const char* short_name = "Azahar";
    /// The desktop file, icons and launcher script (ID.sh, ID.vrmanifest), the cover icons' cache
    /// folder, a report's release ("ID@1.2.0") and file name.
    const char* id = "azaharframe";
    /// The program's file name, as /proc/PID/comm has it (at most 15 characters).
    const char* process = "azahar";
    const char* desktop_comment =
        "Azahar 3DS emulator in VR, native on the Steam Frame, through its Steam entry";
    const char* qt_organization = "Azahar Developers";
    const char* qt_domain = "azahar_emu.org";
    const char* qt_application = "Azahar";
    /// Under the config folder: test-switches.txt.
    const char* switch_folder = FrameProduct::kSwitchFolder;
    /// Under ~/.local/share: the launcher's files, when it set no AZAHARFRAME_HOME.
    const char* data_folder = "AzaharFrame";
    /// Under Documents: Save Report.
    const char* reports_folder = "AzaharFrame Reports";
    /// The About window's GitHub row ("": no row).
    const char* project_url = "https://github.com/simplysanatori/AzaharFrame";
    /// The GitHub repository updates come from ("": no update check and no update from the app).
    const char* update_repo = "simplysanatori/AzaharVR";
    /// Send Report may send ("false": nothing leaves the PC; the report is still written).
    bool send_reports = true;
    /// Close Game closes the app too (an app of one game has nothing to go back to).
    bool close_with_game = false;

    bool HasUpdates() const {
        return *update_repo != '\0';
    }
};

namespace Detail {
inline Identity& Current() {
    static Identity identity;
    return identity;
}
} // namespace Detail

inline const Identity& Get() {
    return Detail::Current();
}

/// Once, at the start of main: nothing guards it.
inline void Set(const Identity& identity) {
    Detail::Current() = identity;
}

/// `text` (possibly translated) with this app's name where Azahar's is.
inline std::string Named(std::string text) {
    const std::string from = "Azahar";
    const std::string to = Get().short_name;
    if (to != from) {
        for (std::size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) {
            text.replace(at, from.size(), to);
        }
    }
    return text;
}

} // namespace Common::FrameApp
