// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

// What the player reads about covers (core/frame_covers.h), in Azahar's window and in the VR menu.

#pragma once

#include <cstddef>
#include <string>

namespace Common::CoverText {

// Approved by the owner
inline constexpr const char* kSetting = "Download Game Covers"; ///< automatic, off by default
inline constexpr const char* kDownload = "Download Thumbnails";
inline constexpr const char* kAnother = "Choose Another Cover";
inline constexpr const char* kNone = "No Cover";
inline constexpr const char* kOwn = "Use My Own Image";
inline constexpr const char* kReset = "Reset Cover";

/// The sites a download asks.
struct Sites {
    bool romm = false, libretro = false, steamgriddb = false;
    bool Any() const {
        return romm || libretro || steamgriddb;
    }
    void Add(const Sites& more) {
        romm |= more.romm;
        libretro |= more.libretro;
        steamgriddb |= more.steamgriddb;
    }
    bool operator==(const Sites&) const = default;
};
/// "RomM, libretro-thumbnails on GitHub and SteamGridDB"
inline std::string SiteNames(const Sites& sites) {
    std::string out;
    int left = int{sites.romm} + int{sites.libretro} + int{sites.steamgriddb};
    const auto add = [&](bool there, const char* name) {
        if (there) {
            left--;
            out += std::string(out.empty() ? "" : left == 0 ? " and " : ", ") + name;
        }
    };
    add(sites.romm, "RomM");
    add(sites.libretro, "libretro-thumbnails on GitHub");
    add(sites.steamgriddb, "SteamGridDB");
    return out;
}

// Proposals
inline constexpr const char* kAskTitle = "Download Thumbnails?";
inline constexpr const char* kAskYes = "Download";
inline constexpr const char* kAskNo = "Not Now";
/// `found`: after a directory was added, else of the games shown.
inline std::string AskBody(std::size_t games, bool found, const Sites& sites) {
    const std::string what =
        games == 1 ? (found ? "The cover for the game found" : "The cover for 1 game")
                   : "Covers for the " + std::to_string(games) + " games" + (found ? " found" : "");
    return what + " can be downloaded from " + SiteNames(sites) + ".";
}
/// `romm`, `steamgriddb`: there is a login.
inline std::string SettingTip(bool romm, bool steamgriddb) {
    return "Covers of the games in your list for the VR menu's Games tab, downloaded from " +
           SiteNames({romm, true, steamgriddb}) + ".";
}
inline constexpr const char* kDownloadTip = "Downloads covers for the games the Games tab shows.";
inline constexpr const char* kBoxArt = "Box Art"; ///< Choose Another Cover's items
inline constexpr const char* kTitleScreen = "Title Screen";
inline constexpr const char* kScreenshot = "Screenshot";
inline constexpr const char* kNothingToAsk = "No Covers to Download"; ///< toasts
inline constexpr const char* kNoneFound = "No Covers Found";
/// `sites`: the ones that failed.
inline std::string Unreachable(const Sites& sites) {
    return sites.libretro ? "Could Not Reach GitHub"
           : sites.romm   ? "Could Not Reach RomM"
                          : "Could Not Reach SteamGridDB";
}
inline constexpr const char* kOwnTooLarge = "Image Too Large";
inline constexpr const char* kOwnNotImage = "Not a PNG or JPEG Image";
inline constexpr const char* kOwnPick = "Select Image";
inline std::string Downloaded(int covers) {
    return covers == 1 ? "1 Cover Downloaded" : std::to_string(covers) + " Covers Downloaded";
}

// The logins for covers: all drafts
enum class Login {
    None,
    NoToken,  ///< a server, not signed in
    Saved,    ///< not used yet in this run
    Accepted, ///< the server took it
    Refused,  ///< the server did not
    Waiting,  ///< signing in
};
/// Whether the site is asked with it.
constexpr bool Usable(Login login) {
    return login == Login::Saved || login == Login::Accepted;
}
inline constexpr const char* kRomM = "RomM Server";
inline constexpr const char* kGridKey = "SteamGridDB Key";
inline constexpr const char* kRomMTip = "Finds covers on your own RomM server.";
inline constexpr const char* kGridKeyTip =
    "Finds covers on SteamGridDB with your own key, from its API page.";
inline constexpr const char* RomMValue(Login login) {
    return login == Login::None       ? "Add"
           : login == Login::Saved    ? "Added"
           : login == Login::Accepted ? "Signed In"
           : login == Login::Refused  ? "Sign In Again"
           : login == Login::Waiting  ? "Signing In"
                                      : "Sign In";
}
inline constexpr const char* GridKeyValue(Login login) {
    return login == Login::None      ? "Add"
           : login == Login::Refused ? "Not Accepted"
                                     : "Added";
}
inline constexpr const char* kRomMAddress = "RomM Server Address"; ///< the keyboard's
inline constexpr const char* kSignInTitle = "Sign In to RomM";
inline constexpr const char* kSignInBody = "Enter the code at this address on any device.";
inline constexpr const char* kCode = "Code";
inline constexpr const char* kSignIn = "Sign In";
inline constexpr const char* kSignInAgain = "Sign In Again";
inline constexpr const char* kRemove = "Remove";
inline constexpr const char* kCancel = "Cancel";
inline constexpr const char* kSave = "Save";
inline constexpr const char* kRemoveKeyTitle = "Remove the SteamGridDB Key?";
inline constexpr const char* kNotAnAddress = "Not a Server Address";
inline constexpr const char* kNeedsHttps = "The Server Needs an https Address";
inline constexpr const char* kNotAKey = "Not a SteamGridDB Key";
inline constexpr const char* kSignedIn = "Signed In to RomM"; ///< toasts
inline constexpr const char* kRomMRefused = "Sign In to RomM Again";
inline constexpr const char* kSignInRefused = "RomM Sign-In Refused";
inline constexpr const char* kCodeRanOut = "The Code Ran Out";
inline constexpr const char* kKeySaved = "SteamGridDB Key Saved";
inline constexpr const char* kKeyNotSaved = "SteamGridDB Key Not Saved";
inline constexpr const char* kKeyNotAccepted = "SteamGridDB Key Not Accepted";
inline constexpr const char* kLoginNotSaved = "RomM Sign-In Not Saved";
inline constexpr const char* kNoAnswer = "The Server Does Not Answer";
inline constexpr const char* kNotAllowed = "The Server Does Not Allow This";
inline constexpr const char* kNotFound = "Not Found on the Server";
inline constexpr const char* kTooMany = "Too Many Requests: Try Again Later";
inline constexpr const char* kBadAnswer = "The Server's Answer Could Not Be Used";

} // namespace Common::CoverText
