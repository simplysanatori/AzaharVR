// Copyright Azahar for Frame contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharFrame texdl: downloading 3DS texture packs from where their authors host them. No Qt.
// Nothing is rehosted. A curated catalog (catalog/textures.json in the maintainer's repo, with a copy
// compiled in) says which pack serves which title and where its author keeps it:
//   github_release  a release asset of the author's repository
//   https           a direct https link (the catalog entry may name extra exact hosts for redirects)
//   gdrive          a Google Drive file id
//   gdrive_folder   a public Google Drive folder and a file name pattern in it (listed with the folder's
//                   embedded view, no API key; subfolders searched, capped)
// An entry may list `alternates` (more sources for the same file, e.g. a mirror) tried when the first
// fails with a quota, not-found or not-shared error.
// Hosts: github.com and GitHub's asset hosts, drive.google.com, drive.usercontent.google.com, plus
// the exact hosts a catalog entry names. https only, no wildcards. Contacted only on a click.
//
// API for the VR menu's Textures segment ("Download Packs"). Everything runs on one worker thread
// owned by the Downloader; every query below is safe from any thread, none blocks long.
//
//   Downloader dl;                                    // once per session; loads the compiled-in catalog
//   dl.RefreshCatalogAsync();                         // optional, one GET; the list updates when done
//   dl.ListForTitle(title_id)   -> vector<PackInfo>   // available packs: name, author, size, state
//   dl.Start(pack_id, title_id) -> bool               // false when busy / unknown / not for this title
//   dl.GetState()               -> State              // phase, text, bytes_done / bytes_total, error
//   dl.Cancel()                                       // stops soon; the partial download is kept
//   dl.DiscardPartial(pack_id)                        // frees the kept partial download
//   dl.Delete(title_id, folder) -> Result             // removes a downloaded pack's folder
//
// Phases: Idle, Resolving, Downloading, Verifying, Extracting, Done, Failed, Cancelled. State::text
// is a short label for the line under the progress bar ("Downloading", "Checking", "Unpacking"); State::error is
// set in Failed ("Google Drive: too many downloads of this file today, try again later"). After Done the
// pack shows up in CustomTex::ListPacks (it is installed into <load>/texture-packs/<TITLEID>/<folder>/,
// the managed library; Azahar still reads load/textures/<TITLEID>, which the player's pack choice
// points at). A game restart applies it (CustomTex::kReloadSupported).
//
// Downloads go to <load>/texture-downloads/<id>.part and resume with a Range request when the host
// allows it; the free disk space is checked first; the archive is deleted after unpacking.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <chrono>
#include <thread>
#include <vector>
#include "common/common_types.h"
#include "core/custom_tex/parts.h" // AzaharFrame texparts
#include "core/mods/compat.h" // AzaharFrame compat
#include "core/mods/transfer.h" // AzaharFrame fixes7

namespace CustomTex::Download {

struct Source {
    enum class Type { GithubRelease, Https, Gdrive, GdriveFolder, Gamebanana };
    Type type = Type::GithubRelease;
    std::string repo;          // "owner/name"
    std::string tag = "latest";
    std::string asset_pattern; // '*' = any text
    std::string url;           // Https
    std::string file_id;       // Gdrive
    std::string folder_id;     // GdriveFolder: a public folder, listed without an API key
    u64 gb_mod = 0;            // Gamebanana (AzaharFrame modcat2): gamebanana.com/mods/<id>; its newest
                               // clean file matching file_pattern, found through the public API
    std::string file_pattern;  // GdriveFolder, Gamebanana: file name to pick ('*' = any text), searched in subfolders too
    std::vector<std::string> hosts; // extra exact hosts (bare names) the download may be redirected to
};

enum class Layout {
    Single,   // one pack: the folder that holds the textures (wrapper folders are dropped)
    Variants, // AzaharFrame texparts: one pack too; its folders are the parts Customize shows
};

struct Entry {
    std::string id;
    std::string name;
    std::string title;
    std::vector<u64> title_ids;
    std::string author;
    std::string author_url;
    Source source;
    std::vector<Source> alternates; // tried in order when `source` fails (quota, gone, not shared)
    std::vector<Source> parts;      // AzaharFrame catalog3: "parts", downloaded in order, joined, unpacked as one
    u64 downloads = 0;              // AzaharFrame catalog3: the source's lifetime download count, 0 unknown
    u64 size = 0;       // bytes, 0 unknown (an estimate; the real size comes from the host)
    std::string sha256; // lower-case hex, "" unknown
    std::string format; // "auto", "zip", "7z", "rar"
    Layout layout = Layout::Single;
    std::string folder; // the pack folder's base name
    std::string licence;
    std::string notes;
    std::string updated;   // AzaharFrame zipinstall: "YYYY-MM-DD", the pack's last update ("" unknown);
                           // catalog3: the catalog's own value may be "YYYY-MM"
    std::string live_updated; // the source's own date, when it gave one at the download ("" none)
    bool verified = false; // AzaharFrame zipinstall: known to work (AzaharFrame fixd: the Verified chip, listed first)
    bool recommended = false; // AzaharFrame fixes7: "recommended": listed first (after verified), with
                              // the Recommended chip instead of Verified; only the owner sets it
    std::string aspect;    // AzaharFrame fixes7: "aspect": the picture shape the pack is made for
                           // ("16:9"), "" not given
    Parts::Hints customize; // AzaharFrame texparts: "customize", written into the pack at install
    std::string layer_on;   // AzaharFrame texlayers: the catalog id of the pack this one goes on top of

    bool ServesTitle(u64 title_id) const;
};

struct Catalog {
    int schema = 1;
    std::vector<Entry> packs;
    const Entry* Find(std::string_view id) const;
};

/// Parses catalog/textures.json; entries that break the rules (bad id, title ID, repo, url, Drive id)
/// are dropped with a note in `warnings`. nullopt when the text is not a catalog.
std::optional<Catalog> ParseCatalog(std::string_view json, std::string* error = nullptr,
                                    std::vector<std::string>* warnings = nullptr);
/// The list read last, kept in the load folder's texture-packs for the next run. `built_in`: the
/// compiled-in copy. Kept returns it only when the same compiled-in copy kept it (one that comes
/// with a newer version of the app wins), and it is whole and valid as a list just read must be.
void KeepList(const std::string& load_dir, const std::string& list, const std::string& built_in);
std::optional<Catalog> KeptList(const std::string& load_dir, const std::string& built_in);

/// The list's one request a run: for the player's Download Packs (`player`; again after one that
/// failed), or when the Textures segment shows for a game with a pack of the list (`pack_here`).
enum class ListFetch : u8 { None, Running, Read, Failed };
constexpr bool ShouldFetchList(ListFetch state, bool player, bool pack_here) {
    return state == ListFetch::None ? player || pack_here : state == ListFetch::Failed && player;
}

const char* DefaultCatalogJson();
Catalog DefaultCatalog();
/// AzaharFrame fixes7: the catalog a Downloader was last given (the fetched one), else the default.
Catalog LatestCatalog();

constexpr const char* kOwnerRepo = "simplysanatori/3ds-game-fixes";
constexpr const char* kCatalogPath = "catalog/textures.json";
constexpr std::size_t kMaxCatalogBytes = 8u * 1024 * 1024; // AzaharFrame harden: the live catalog fetch (about 70 KB today)

// ---------------------------------------------------------------------------------------------
// Pure parts (tested without a network)

/// "https://host" is allowed: GitHub's hosts, the two Google Drive hosts, or one of `extra` (bare names).
bool HostAllowed(const std::string& host_with_scheme, const std::vector<std::string>& extra = {});
bool SplitUrl(const std::string& url, std::string& host_with_scheme, std::string& path);

bool DriveIdOk(std::string_view id);
/// https://drive.usercontent.google.com/download?id=ID&export=download&confirm=t
std::string DriveUrl(std::string_view file_id);

struct DrivePage {
    enum class Kind { Unknown, Confirm, Quota, NoAccess, NotFound };
    Kind kind = Kind::Unknown;
    std::string url;   // Confirm: the https address of the real download
    std::string error; // Quota, NoAccess, NotFound, Unknown: a short message for the player
};
/// Reads the HTML page Drive answers with instead of a file: the "can't scan for viruses" form (the
/// form action and its hidden fields become the new address), a quota message, or a sign-in wall.
DrivePage ParseDrivePage(std::string_view html);

struct DriveItem {
    std::string id;
    std::string name;
    bool is_folder = false;
    std::string modified; // the listing's "last modified" text ("Sep 4", "3/10/25", "3:14 PM")
};
/// The entries of Drive's embedded folder view (https://drive.google.com/embeddedfolderview?id=ID):
/// id, name and whether it is a subfolder. Empty for a page with no entries.
std::vector<DriveItem> ParseDriveFolder(std::string_view html);
/// A lister for one folder id; nullopt when it cannot be read.
using DriveLister = std::function<std::optional<std::vector<DriveItem>>(const std::string& folder_id)>;
/// Finds the file whose name matches `pattern` in the folder or its subfolders (breadth first, names
/// sorted, at most `max_depth` levels and `max_listings` folder reads). `error` says why not.
std::optional<DriveItem> PickDriveFile(const DriveLister& list, const std::string& folder_id,
                                       const std::string& pattern, std::string* error, int max_depth = 3,
                                       int max_listings = 40);

struct PackFolder {
    std::string dir;  // folder inside the archive ("" = its top)
    std::string name; // variant label, "" for a single pack
};
/// Where the textures are in an archive, from its file paths ('/' separated, files only): the
/// folders that hold tex1_*.png|dds|ktx. Single: the folder of a pack.json that covers every texture
/// folder, else the lowest common parent of them. Variants: the same (AzaharFrame texparts: one
/// pack, its folders the parts). Empty when there are no textures.
std::vector<PackFolder> FindPackFolders(const std::vector<std::string>& files, Layout layout);

/// Bytes to have free before a download of `archive_size` bytes (archive plus its unpacked copy plus
/// room to spare).
u64 RequiredSpace(u64 archive_size, u64 already_downloaded = 0);
/// "" when `required` fits in `available`, else "Not enough free space: 3.2 GB needed, 1.1 GB free".
std::string FreeSpaceError(u64 required, u64 available);
/// Free bytes of the file system holding `dir` (nullopt on error).
std::optional<u64> FreeSpace(const std::string& dir);

// AzaharFrame zipinstall: when a pack was last updated (Download Packs shows "Updated Sep 2026").
/// "YYYY-MM-DD" from "YYYY-MM-DD" or an ISO 8601 time ("2025-02-28T12:34:56Z", GitHub's
/// published_at); nullopt for anything else or an impossible date.
std::optional<std::string> ParseIsoDate(std::string_view text);
/// "YYYY-MM-DD" from Drive's folder listing: "Sep 4" (this year), "3/10/25" or "3/10/2025" (month
/// first), a time of day ("3:14 PM": today). `today` is "YYYY-MM-DD".
std::optional<std::string> ParseDriveDate(std::string_view text, const std::string& today);
/// "Updated Sep 2026" for "2026-09-04" (AzaharFrame compat: or "2026-09"); "" when the date is not one.
std::string UpdatedText(const std::string& iso_date);
/// Today's date, local time, "YYYY-MM-DD".
std::string TodayIso();

/// "gb" style text for sizes: "78 MB", "1.8 GB".
std::string SizeText(u64 bytes);

std::string SanitizeFolderName(std::string_view name);

// ---------------------------------------------------------------------------------------------

struct PackInfo {
    std::string id;
    std::string name;
    std::string author;
    std::string author_url;
    std::string licence;
    std::string notes;
    u64 size = 0;
    std::string size_text;          // "1.8 GB", "" unknown
    bool installed = false;         // a folder from this entry is in the library
    bool update = false;            // the catalog has a newer version of it (update.h)
    bool staged = false;            // an update is here and waits for the next start (update.h)
    std::vector<std::string> folders; // installed folders (names) for Delete
    bool partial = false;           // a kept partial download exists
    std::string updated;            // AzaharFrame zipinstall: "YYYY-MM-DD": the installed copy's
                                    // source date when it was downloaded, else the catalog's
    bool verified = false;          // AzaharFrame zipinstall: the catalog's "verified" (fixd: the chip)
    bool recommended = false;       // AzaharFrame fixes7: the catalog's "recommended" (listed first)
    u64 partial_bytes = 0;          // AzaharFrame fixes7: the kept partial download's size (Resume)
    u64 downloads = 0;              // AzaharFrame catalog3: lifetime downloads (Entry::downloads), 0 unknown
    bool unscanned = false;         // AzaharFrame catalog3: a GameBanana file of it has no scan result yet (known
                                    // after Start was refused for it, or went ahead with allow_unscanned)
    Mods::Compat::Verdict compat;   // AzaharFrame compat: made for another region or release
};

/// AzaharFrame fixd: Download Packs' order (ListForTitle): the packs for the game's own version
/// first, then the verified ones, then the recommended ones, then the most downloaded (unknown
/// counts last), then by name.
bool ListedBefore(const PackInfo& a, const PackInfo& b);

/// AzaharFrame fixes7: State::text while the file is being found and the host has not started
/// sending it (the folder read, Drive's confirm page): no percent yet.
constexpr const char* kPreparing = "Preparing";

struct State {
    enum class Phase { Idle, Resolving, Downloading, Verifying, Extracting, Done, Failed, Cancelled };
    Phase phase = Phase::Idle;
    std::string pack_id;
    std::string text;
    u64 bytes_done = 0;
    u64 bytes_total = 0; // 0 unknown
    int unpack_percent = -1; // Extracting: -1 unknown
    std::string error;   // Failed only
    bool unscanned = false; // AzaharFrame catalog3: the file met was not scanned by GameBanana yet
    std::vector<std::string> installed; // Done: the folder names
    bool update = false; // Done: an update of the installed[0] folder, which waits beside it (update.h)
    bool Busy() const {
        return phase == Phase::Resolving || phase == Phase::Downloading || phase == Phase::Verifying ||
               phase == Phase::Extracting;
    }
};

struct Result {
    bool ok = false;
    std::string error;
};

// AzaharFrame fixes7: one GET into the part file (exposed for the Cancel tests).
struct Step {
    int status = 0; // 0: no reply
    std::string location;
    std::string error;
    std::string html;        // a body that is not the file (capped): Drive's pages, an error page
    bool is_file = false;    // body was written to the part file
    bool cancelled = false;
    u64 start = 0;           // first byte of the file this reply began at (resume point or 0)
    std::optional<u64> total; // whole file size when the host said
    std::string retry_after; // AzaharFrame fixes7: the Retry-After header ("" none)
};

struct StepIo {
    std::string part_path;
    u64 resume_from = 0;
    const std::atomic_bool* cancel = nullptr;
    std::atomic<u64>* done = nullptr;
    std::atomic<u64>* total = nullptr;
    std::function<std::string(u64 total, u64 resume)> check_space; // "" = fine
    Mods::Transfer::Stopper* stopper = nullptr; // AzaharFrame fixes7: Cancel shuts the socket down
    std::atomic_bool* receiving = nullptr;      // AzaharFrame fixes7: set when the file's bytes start
};

/// `host` is "https://name" (tests: "http://127.0.0.1:port"). Returns soon after `io.stopper` is
/// stopped, in any state (lookup, connect, handshake, a stalled read).
Step GetStep(const std::string& host, const std::string& path, const StepIo& io);

class Downloader {
public:
    /// `load_dir` empty = FileUtil's LoadDir.
    explicit Downloader(std::string load_dir = {}, Catalog catalog = DefaultCatalog());
    ~Downloader();
    Downloader(const Downloader&) = delete;
    Downloader& operator=(const Downloader&) = delete;

    /// AzaharFrame compat: with `game`, the packs of the game's other regions and releases too
    /// (Mods::Compat), after the others, each with its verdict.
    std::vector<PackInfo> ListForTitle(u64 title_id, const Mods::Compat::Game* game = nullptr) const;
    /// AzaharFrame catalog3: a GameBanana file whose scan is "unknown" is used only with
    /// `allow_unscanned` (a clean file is preferred); otherwise it fails with "GameBanana Hasn't Scanned
    /// This File Yet" and State::unscanned / PackInfo::unscanned say why. Other non-clean results: refused.
    /// AzaharFrame compat: `other_version` starts a pack made for another region or release of the
    /// game (Download Anyway); it installs for `title_id`.
    /// `update`: an update of the installed pack (update.h): it is unpacked beside it, which stays as
    /// it is until Update::Apply.
    bool Start(const std::string& pack_id, u64 title_id, bool allow_unscanned = false,
               bool other_version = false, bool update = false);
    State GetState() const;
    void Cancel();
    void DiscardPartial(const std::string& pack_id);
    /// Removes <load>/texture-packs/<TITLEID>/<folder> (a folder one of this module's downloads made);
    /// deactivates it first when it is the one the game loads.
    Result Delete(u64 title_id, const std::string& folder);

    void RefreshCatalogAsync();
    /// AzaharFrame harden: what RefreshCatalogAsync does with a reply (a test calls it directly).
    void ApplyFetchedCatalog(int status, const std::string& fetch_error, const std::string& body);
    /// The wait before the one retry of a download answered with a bare 200 and no body (tests shorten it).
    void SetEmptyReplyRetryDelay(std::chrono::milliseconds d) { empty_retry_delay_ = d; }
    void SetCatalog(Catalog catalog);

    std::string LoadDir() const { return load_dir_; }

private:
    void Run(Entry entry, u64 title_id, const std::string& update_folder);
    std::string FetchSource(const Entry& entry, const Source& source, const std::string& part);
    void SetState(State::Phase phase, const std::string& text);
    void Fail(const std::string& error);

    std::string load_dir_;
    mutable std::mutex mutex_;
    Catalog catalog_;
    State state_;
    std::atomic_bool cancel_{false};
    std::atomic_int unpack_percent_{-1};
    Mods::Transfer::Stopper stopper_{cancel_}; // AzaharFrame fixes7: Cancel also shuts the socket down
    std::atomic_bool refresh_cancel_{false};   // the catalog fetch's own (it runs beside a download)
    Mods::Transfer::Stopper refresh_stopper_{refresh_cancel_};
    std::atomic_bool receiving_{false}; // AzaharFrame fixes7: the file's bytes have started
    std::thread worker_;
    std::thread refresher_;
    bool refreshing_ = false;
    bool catalog_too_new_ = false; // AzaharFrame harden (mutex_)
    std::chrono::milliseconds empty_retry_delay_{2000};
    std::atomic<u64> done_{0};
    std::atomic<u64> total_{0};
    std::atomic<bool> allow_unscanned_{false}; // AzaharFrame catalog3
    std::atomic<bool> hit_unscanned_{false};
    std::set<std::string> unscanned_ids_; // mutex_
    std::atomic<u64> parts_base_{0};  // AzaharFrame catalog3: bytes of the parts already fetched
    std::atomic<u64> parts_total_{0}; // and what all the parts add up to (0 = not a multipart run)
    std::string live_updated_; // AzaharFrame zipinstall: the source's date (worker thread only)
};

// Installing a finished archive (exposed for tests).

/// Unpacks `archive_path` (zip, 7z or rar, kind from the file's first bytes), finds the textures and
/// moves each pack folder to <load_dir>/texture-packs/<TITLEID>/<name>, or with `update_folder` (the
/// installed pack's) to Update::StagedPath beside it. `installed` gets the folder
/// names. "" on success, else the error ("No textures found in the download", "Cancelled", ...).
std::string InstallArchive(const std::string& archive_path, const Entry& entry, u64 title_id,
                           const std::string& load_dir, const std::atomic_bool* cancel,
                           std::vector<std::string>* installed, const std::string& tool_override = {},
                           const std::string& update_folder = {},
                           std::atomic_int* percent = nullptr);

// AzaharFrame zipinstall: the steps of InstallArchive that Install from Zip (core/mods/zip_install.h)
// shares.

/// Unpacks `archive_path` (zip, 7z or rar, kind from the file's first bytes) into `work` (emptied first;
/// the caller removes it). `root` gets the folder that holds the files. "" on success, else the error
/// ("The download is not a zip, 7z or rar archive", "Cancelled", ...). Unsafe paths ("..", absolute),
/// links and special files are refused (Mods::ExtractZip, Mods::ExtractFileToDir); so is an unpacked
/// total over `max_total`.
std::string UnpackArchive(const std::string& archive_path, const std::string& work,
                          const std::atomic_bool* cancel, std::string* root,
                          const std::string& tool_override = {},
                          std::uint64_t max_total = 64ull << 30,
                          std::atomic_int* percent = nullptr);
/// Every regular file under `root`: relative, '/' separated, sorted.
std::vector<std::string> ListFiles(const std::string& root);
/// tex1_*.png|dds|ktx, any case.
bool IsTextureFileName(std::string_view base);
/// The id in a pack folder's download marker; nullopt when the folder has none (the player's own).
std::optional<std::string> MarkerId(const std::string& folder);
/// The whole marker: what the pack was downloaded as ("" or 0 what is not known).
struct Marker {
    std::string id;      ///< the catalog id, "zip:<folder>" for Install from Zip
    std::string source;  ///< SourceName, "zip"
    std::string updated; ///< as written: the source's own date, else the catalog's (also "YYYY-MM")
    std::string aspect;
    // Written since updates are looked for (update.h); older markers have none of them
    std::string catalog_updated; ///< the catalog's date at the download
    std::string sha256;          ///< of the file, which was checked
    std::string file_id;         ///< Google Drive's
    u64 size = 0;                ///< the catalog's
    bool operator==(const Marker&) const = default;
};
std::optional<Marker> ReadMarker(const std::string& folder);
bool WriteMarker(const std::string& folder, const Marker& marker);
/// The marker of a download of the entry.
Marker MarkerFor(const Entry& entry);
/// "github", "gdrive", "gdrive_folder", "gamebanana", "https".
std::string SourceName(Source::Type type);
/// Writes the marker (`source`: "github", "gdrive", "https", "zip").
/// `updated`: the source's date of the download ("YYYY-MM-DD", "" unknown), for Download Packs.
/// AzaharFrame fixes7: `aspect` the catalog's "aspect" ("" none), read back by MarkerAspect.
bool WriteMarker(const std::string& folder, const std::string& id, const std::string& source,
                 const std::string& updated = {}, const std::string& aspect = {});
/// AzaharFrame fixes7: the "aspect" a pack folder's marker keeps ("16:9"), "" none.
std::string MarkerAspect(const std::string& folder);

} // namespace CustomTex::Download
