// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame texui: the Qt side of the in-game menu's Mods and Textures segments. It reads the
// running game's mods (core/mods/library.h) and texture packs (core/custom_tex/packs.h) into the
// segments' models (frame_xr/menu/mods_segments.h), publishes them to the menu
// (FrameXr::SetInGameMenuModsList, SetInGameMenuTextures), and does what the segments ask. Disk and
// network work runs on threads of its own; this object lives on the GUI thread.
//
// Nothing is replaced without a question: an install that conflicts with a mod asks "Replaces
// <name>" (Replace installs with replace = true, which keeps the other mod in the library); one
// that conflicts with your own files says to remove them first. Removing your own files asks too.
// Every change applies from the next start of the game (the snackbar's Restart).
//
// Download Packs (core/custom_tex/download.h): one Downloader for the session; a download over
// 1 GB asks "Download 2.1 GB?" first. Delete on a pack (core/custom_tex/delete.h) asks too. Finished packs
// show up in the pack list.
//
// Install from Zip (core/mods/zip_install.h; AzaharFrame zipinstall): in VR the menu's own file
// browser (the system's file chooser portal opens its window on Steam's display, outside the game's
// VR layers, so it cannot be seen or used in the headset), in Flat Qt's file dialog (a window of the
// app, which gamescope shows in the theater). The archive is unpacked and installed off the GUI
// thread; the page shows the progress, asks before anything is replaced, and a toast says when it is
// done.

#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <QObject>

#include "common/common_types.h"
#include "core/custom_tex/delete.h"
#include "core/custom_tex/layers.h" // AzaharFrame texlayers
#include "core/custom_tex/packs.h"
#include "core/custom_tex/parts.h" // AzaharFrame texparts
#include "core/mods/compat.h" // AzaharFrame compat
#include "core/frame_angels_report.h" // AzaharFrame kiumenus
#include "frame_xr/menu/mods_segments.h"

namespace Mods {
struct AvailableMod; // AzaharFrame stall
}
namespace Mods::Zip {
struct Job;
}
namespace CustomTex::Download {
class Downloader;
struct PackInfo;
enum class ListFetch : u8;
} // namespace CustomTex::Download
namespace FrameXr {
struct MenuRequest;
}
namespace CustomTex::Convert {
class Converter;
}
class QTimer;

class FrameMods : public QObject {
public:
    FrameMods(QObject* parent);
    ~FrameMods() override;

    /// AzaharFrame modcat: how to read the CRC32 of the running game's .code (GUI thread), for mods
    /// made for one build of a game (Project Restoration); nullopt when it cannot be read.
    void SetCodeCrcSource(std::function<std::optional<u32>()> source);
    /// AzaharFrame catalog3: turns Custom Textures on for the running game (GUI thread); true when it
    /// was off and now is on. Called after a mod with a textures part installs.
    void SetTexturesEnabler(std::function<bool()> enabler);
    /// AzaharFrame catalog3: where short messages go (a toast in VR, the status bar in Flat).
    void SetNotifier(std::function<void(const std::string&)> notifier);
    /// Custom Vulkan .slang / .slangp shader selected from the VR shader browser.
    void SetShaderSelectedCallback(std::function<void(const std::string&, bool)> cb);
    /// The Graphics section's browser is open (Custom Shader, or AzaharVR's Import Lossless.dll):
    /// the app's own, never an alternative core's.
    bool IsShaderZipOpen() const {
        return zip.open && (zip.target == FrameXr::Menu::ZipTarget::Shaders ||
                            zip.target == FrameXr::Menu::ZipTarget::LosslessDll);
    }
    /// AzaharFrame compat: the running game's region and version (GUI thread; the CRC is added
    /// from the source above), for the entries made for another version of it.
    void SetGameInfoSource(std::function<Mods::Compat::Game()> source);

    /// The in-game menu opened on this game (`run` counts the games started, so a restart of the
    /// same game clears the snackbar): read its mods and packs and publish them.
    void Open(u64 title_id, int run);
    /// One of the segments' commands (SelectTexturePack, LoadModCatalog, InstallMod,
    /// SetModActive, RemoveMod, ModsDialog, OpenUrl, LoadPackDownloads, DownloadPack,
    /// CancelPackDownload, DeletePack, TexturesDialog).
    void Command(const FrameXr::MenuRequest& request);
    /// Custom Textures or Preload changed (the Qt side saved it): the snackbar.
    void TextureSettingChanged();
    /// AzaharFrame ctgp7b: the open game's mods read again (CTGP-7's Uninstall removed its mods):
    /// the loaded list, and the catalog's rows once they were listed.
    void RefreshMods();
    /// AzaharFrame ui3: whether a game runs now (GUI thread): a pack switch Optimize for Frame
    /// or Use Original asks for then waits for ApplyPendingPack.
    void SetGameRunningSource(std::function<bool()> source);
    /// The in-game menu is open (the game waits behind it).
    void SetMenuOpenSource(std::function<bool()> source);
    /// AzaharFrame ui3: the switches that waited (the game stopped, or the next one boots, before
    /// its loader reads the folders): each pair's chosen pack takes its place in the game's list
    /// (the Customize choices went with it when it was chosen). GUI thread; quick (a listing and
    /// a symlink).
    void ApplyPendingPack();
    /// AzaharFrame integ3: the game `tid`'s texture pack was too large to preload (memguard): the
    /// next pack list for it offers Optimize for Frame on its active PNG pack (ui3's snackbar),
    /// whatever the pack's size and even if it was asked about before.
    void NudgeOptimizeActive(u64 tid);

private:
    std::function<std::optional<u32>()> code_crc_source; // AzaharFrame modcat
    std::function<bool()> textures_enabler;              // AzaharFrame catalog3
    std::function<void(const std::string&)> notifier;    // AzaharFrame catalog3
    std::function<void(const std::string&, bool)> shader_selected_cb;
    bool lossless_importing = false; ///< AzaharVR: Import Lossless.dll's copy is under way
    bool zip_per_game = false;
    std::map<std::string, u64> mod_sizes; ///< AzaharFrame catalog3: bytes a mod still has to download (0 unknown or here already)
    std::optional<u32> game_crc;
    bool game_crc_read = false;
    std::function<Mods::Compat::Game()> game_info_source; // AzaharFrame compat
    std::optional<Mods::Compat::Game> game_info;           // read once a run
    const Mods::Compat::Game& GameInfo();
    std::set<std::string> anyway; ///< AzaharFrame compat: mods and packs confirmed "Anyway"
    /// AzaharFrame compat: mods and packs whose unscanned GameBanana file the player allowed
    std::set<std::string> unscanned_ok;
    struct Pending {
        enum class Kind { None, Install, Remove, Download, Delete, BigInstall,
                          Unscanned /* AzaharFrame compat */,
                          Preload /* AzaharFrame memguard: the menu applies Turn On */,
                          Optimize /* AzaharFrame ui3: the PNG pack's path */,
                          RemoveOriginal /* AzaharFrame ui3: the optimized copy's path */ };
        Kind kind = Kind::None;
        std::string id;
        std::vector<std::string> packs; ///< Delete: the packs' ids (AzaharFrame texrow: a pair's two)
        bool shared = false;            ///< Delete: the dialog said another game uses it
        bool outside = false;           ///< Delete: the dialog said where the packs are
    };

    void AllowAnyway(const std::string& id, int value); // AzaharFrame compat
    void RefreshLoaded();
    void RefreshAvailable();
    /// AzaharFrame stall: Install Mods' list from the catalog in hand (no request); with
    /// `network`, the catalog's latest copy and the sources' dates first.
    void ListAvailable(bool network);
    void SetAvailable(const std::vector<Mods::AvailableMod>& list);
    void RefreshPacks();
    /// AzaharFrame texrow: textures.packs from `packs` and the list: a pair is one row (the copy in
    /// use, or in use from the next start), with that copy's format and size.
    void FillPackRows();
    void ComputeSizes();
    void Install(const std::string& id, bool replace, bool confirmed = false);
    void Deactivate(const std::string& id);
    void Remove(const std::string& id);
    void SelectPack(const std::string& id, bool on);
    // AzaharFrame texlayers: Enabled Textures (core/custom_tex/layers.h)
    void BuildLayerRows();
    void LayersChanged(const std::string& pack); ///< saves, the rows and the pack's row again
    void ToggleLayer(int row);
    void MoveLayer(int row, int delta);
    std::shared_ptr<CustomTex::Layers::Game> layers; ///< the game's packs and list, from RefreshPacks
    void PollProgress();
    void PublishMods();
    /// AzaharFrame kiufix: the Angel's Aim segment (Kid Icarus: Uprising only): the mod, the
    /// packs, Report an Issue's page; again after the mods change.
    void RefreshAngelsAim();
public:
    /// AzaharFrame kiumenus: what Angel's Aim's Send Report says of the game and the settings now.
    Core::AngelsReport::Info AngelsAimInfo(const std::string& game_title);

private:
    void PublishTextures();
    // AzaharFrame texparts: a pack's Customize page (core/custom_tex/parts.h)
    void OpenParts(const std::string& pack_id);
    void PartClicked(int row);
    void MovePart(int row, int delta);
    void AllParts(bool on);
    void PartsChanged(); ///< saves the state, the page and the pack row again
    void BuildPartRows();
    struct PartAction {
        enum class Kind { None, Part, Folder, Choose } kind = Kind::None;
        std::size_t group = 0; ///< index into parts_layout.groups
        std::string key;       ///< Part: the part; Choose: the part ("" Off)
    };
    struct PackParts {
        std::size_t count = 0; ///< Layout::PartCount
        std::string on_text;   ///< "6 of 7 Parts"
        bool optimizable = false; ///< AzaharFrame ui3: PNG, or an optimized copy: it has a page
    };
    std::map<std::string, PackParts> pack_parts; ///< by pack id, from RefreshPacks
    std::string parts_path;                      ///< the pack the page is for
    CustomTex::Parts::Layout parts_layout;
    CustomTex::Parts::State parts_state;
    std::vector<PartAction> part_actions; ///< one for each row of textures.parts
    /// The page's previews, by part key.
    std::map<std::string, std::shared_ptr<const std::vector<uint8_t>>> part_previews;
    int parts_serial = 0; ///< the page opened last (a scan of an older one is dropped)
    void LoadPackDownloads();
    /// The list's latest copy, off the GUI thread: the one public file, nothing of the game in the
    /// request. Read only: it never starts a download.
    void FetchPackList(bool player);
    void ListPackDownloads();
    /// A download, or an update (core/custom_tex/update.h) of the installed pack: only the player's
    /// own Download or Update comes here.
    void StartDownload(const std::string& id);
    /// The update in `folder` of the open game's library is here: put in place at once, or when the
    /// running game, which reads the pack, stops ("Restart the Game to Apply").
    void PackUpdated(const std::string& folder);
    /// Puts the waiting updates in place (`title` 0: every title's), and deletes the old versions off
    /// the GUI thread. While no game reads them.
    bool ApplyUpdates(u64 title = 0, const std::string& folder = {});
    void NoteUpdates(); ///< "Update Available: <Pack>" for the packs not yet said
    /// Delete on a pack's row: "Delete <Pack>?" (pack_pending); nothing is deleted before its answer.
    void DeletePackAsk(const std::string& pack_id);
    /// The dialog's Delete (core/custom_tex/delete.h, off the GUI thread).
    void DeletePacks(const Pending& p);
    /// One of the packs is in use by a download, Install from Zip, the converter or a texture load.
    bool PacksBusy(const std::vector<std::string>& ids) const;
    FrameXr::Menu::PackOrigin PackOriginOf(const std::string& pack_id) const;
    void PollDownload();
    void SetOffers(const std::vector<CustomTex::Download::PackInfo>& list);
    FrameXr::Menu::PackOffer* PackOffer(const std::string& id);
    FrameXr::Menu::ModOffer* Offer(const std::string& id);
    // AzaharFrame zipinstall: Install from Zip
    void ZipStart(int target);
    void ZipBrowse(const std::string& folder);
    void ZipPick(const std::string& path);
    void ZipInstall(std::shared_ptr<Mods::Zip::Job> job, u64 tid, bool replace);
    void ZipAnswer(bool yes);
    void ZipDone(bool texture, u64 tid, const std::string& mod_id = {});
    void TurnBackOn(); ///< AzaharFrame compat: the "Turned Off" snackbar's action
    void ZipFail(const std::string& error);
    void ZipHandFound(const std::string& path); ///< AzaharFrame kiu140: the zip RefreshAngelsAim found
    void ZipHand(const std::string& path);   ///< AzaharFrame kiu140: a hand model's zip
    void ZipShader(const std::string& path); ///< Custom Vulkan .slang / .slangp shader picker
    void ZipLosslessDll(const std::string& path); ///< AzaharVR: Import Lossless.dll
    void ZipCheats(const std::string& path); ///< AzaharFrame ui2: a cheat file, or a zip of one
    void ZipCloseJob();
    void PublishZip();

    // AzaharFrame ui3: Optimize for Frame (frame_mods_optimize.cpp; core/custom_tex/optimize.h)
    void OptimizeAsk(const std::string& pack_id);   ///< the estimate, then the dialog
    void OptimizeStart(const std::string& png);     ///< the dialog's Optimize
    void OptimizeStop();
    void OptimizeDone(int code, bool stopped);
    void UseOriginal(const std::string& pack_id);
    /// AzaharFrame ui3: Remove Original: "Remove the Original Pack?" for the page's pair, then (the
    /// dialog's Remove) the guarded delete off the GUI thread (CustomTex::Optimize::RemoveOriginal).
    void RemoveOriginalAsk(const std::string& pack_id);
    void RemoveOriginalDo(const std::string& optimized);
    /// The folder the game reads its pack from (load/textures/<TID>).
    std::string ActiveLink() const;
    /// A pack's size as the page shows it ("4.7 GB"), "" unknown.
    std::string PackSizeText(const std::string& path) const;
    /// Makes `path` (a pack of the game `tid`) the one used, now or (a game running) when it stops;
    /// `carry_from`: the pair's other pack, whose Customize choices go with it.
    void ChoosePack(u64 tid, const std::string& path, const std::string& carry_from);
    void UpdateOptimizeRow(); ///< the page's row from the pair, the job and the pending switch
    void CheckNudge();        ///< "Optimize <Pack> for Frame?" for a candidate, once a pack
    const CustomTex::Pack* PackByPath(const std::string& path) const;
    std::function<bool()> game_running_source;
    std::function<bool()> menu_open_source;
    /// Textures converted at a time now, by what the game does
    int OptimizeJobs() const;
    /// The conversion running now, on `optimize_thread` (core/custom_tex/convert.h)
    std::shared_ptr<CustomTex::Convert::Converter> optimize_converter;
    std::thread optimize_thread;
    QTimer* optimize_jobs_timer = nullptr; ///< gives optimize_converter OptimizeJobs()
    std::string optimize_png;   ///< the pack converting now (canonical path)
    u64 optimize_title = 0;
    FrameXr::Menu::PackOptimize optimize_progress; ///< its Converting state
    bool optimize_stopping = false;
    std::string optimize_output; ///< its last lines, for the log
    std::string optimize_checking; ///< the pack whose estimate runs
    /// Stopped or Failed, by the PNG pack's canonical path (until it runs again or ends well)
    std::map<std::string, FrameXr::Menu::PackOptimize> optimize_states;
    struct PendingSwitch {
        u64 title = 0;
        std::string path;       ///< the pack to use (canonical)
        std::string carry_from; ///< its pair's other pack
    };
    /// AzaharFrame texrow: one for each pair that switches (a second Optimize no longer drops the
    /// first's switch)
    std::vector<PendingSwitch> pending_switches;
    /// The switch of the game `tid` that `path` (either copy of a pair) is in, nullptr none.
    const PendingSwitch* PendingFor(u64 tid, const std::string& path) const;
    void DropPending(u64 tid, const std::string& path);
    /// Packs that became active (id) or were downloaded ("folder:" + folder name): the nudge's
    /// candidates, checked once their size is known.
    std::set<std::string> nudge_candidates;
    u64 nudge_active_title = 0; ///< AzaharFrame integ3: NudgeOptimizeActive's game, until a list

    u64 title_id = 0;
    int run = -1;
    FrameXr::Menu::ModsListModel mods;
    std::string angels_aim_report_url; ///< AzaharFrame kiufix: the one OpenUrl may open
    std::string angels_aim_hand_zip; ///< AzaharFrame kiu140: a hand model's zip in Downloads
    FrameXr::Menu::TexturesModel textures;
    std::vector<CustomTex::Pack> packs; ///< as listed, for Activate
    std::string installing;             ///< the mod an install runs for
    std::string failed;                 ///< the mod whose last install failed
    std::string failed_reason;          ///< AzaharFrame modfix: why, in a few words (Mods::ShortFailure)
    Pending pending;                    ///< what the dialog's Replace / Remove does
    Pending pack_pending;               ///< what the Textures dialog's Download / Delete does
    std::shared_ptr<CustomTex::Download::Downloader> downloader; ///< one for the session
    /// The texture list's one request a run (CustomTex::Download::ListFetch)
    CustomTex::Download::ListFetch pack_list{};
    bool pack_of_list = false; ///< the game has an installed pack of the list (SetOffers)
    u64 mods_network_title = ~0ULL;     ///< AzaharFrame stall: the title the mod list's requests ran for
    bool mods_network_running = false;  ///< AzaharFrame stall: they run now
    /// The packs (by id) with Delete, from RefreshPacks
    std::map<std::string, CustomTex::Deletion::Target> deletable;
    std::set<std::string> deleting;     ///< the packs (ids) being deleted now
    /// AzaharFrame fixd: folder names of installed packs whose catalog entry is verified (the chip)
    std::set<std::string> verified_folders;
    std::set<std::string> recommended_folders; ///< the installed packs' Recommended chip
    std::set<std::string> update_folders;      ///< the installed packs' Update Available chip
    std::map<std::string, std::string> updates; ///< catalog ids with an update, and their names
    std::set<std::string> updates_noted;       ///< the ones the snackbar named this run
    std::map<std::string, u64> offer_sizes; ///< the offers' sizes in bytes (0 unknown)
    std::string pack_failed, pack_error; ///< the pack whose last download failed, and why
    u64 download_title = 0;             ///< the title the running download is for
    QTimer* download_poll = nullptr;
    bool sizing = false;
    QTimer* progress = nullptr;
    // AzaharFrame zipinstall
    enum class ZipQuestion { None, ReplaceSame, ReplaceOther, Blocked };
    FrameXr::Menu::ZipModel zip;
    std::shared_ptr<Mods::Zip::Job> zip_job; ///< unpacked, waiting for a choice or an answer
    std::vector<u64> zip_choices;            ///< the games ZipModel::choices names
    u64 zip_title = 0;                       ///< the title the install is for
    ZipQuestion zip_question = ZipQuestion::None;
    std::string zip_mod_id;                  ///< ReplaceOther, Blocked: the mod in the library
    std::string zip_folder;                  ///< the folder browsed last (this session)
};
