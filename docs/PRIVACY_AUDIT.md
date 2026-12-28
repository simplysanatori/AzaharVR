# Privacy audit

Run on 2026-11-06 over the tracked tree of the release branch and the whole history reachable from `steam-frame` (1,502 commits at `96f929e03`, of which 24 are this fork's own; the rest is Azahar's and CitraVR's, with their authors' public identities). Run it again on the release candidate: the tracked tree, the history that is pushed, and the tarball.

## What is searched

- The owner's names and former account names, and the old commit email. Searched with a list kept outside the repository, so that the list itself does not publish them.
- Network identifiers: IPv4 addresses (`192.168.*`, `10.*`), MAC addresses, PC and client hostnames, Wi-Fi network names, including the Frame's own access point name pattern.
- IDs: UUIDs, Steam user IDs and `userdata/` paths, headset and controller serial numbers, OpenXR system IDs.
- Secrets: GitHub tokens (`ghp_`, `gho_`, `github_pat_`), other API key prefixes (`sk-`, `xox?-`, `AKIA`), PEM private keys and certificates, email addresses.
- Home folder paths: `/home/<name>` in shipped files other than upstream's own, and other users' folders.
- Personal game files and names: the file names and product codes (`CTR-P-XXXX`) of the owner's own dumps.
- 3DS data: game files (`.cci`, `.3ds`, `.cxi`, `.cia`, `.3dsx`, `.app`), console keys (`aes_keys.txt`, `seeddb.bin`, `boot9.bin`, `sysdata/`), NAND and SD card contents, save files and cheats. None may be in the repository, its history or a release.
- Image metadata (PNG text chunks, EXIF) of the art and the cover.
- Commit and tag identities and commit messages.

## What it finds

| Check | Result |
|---|---|
| Owner names, former account names, old emails, Wi-Fi name, local IP ranges, PC login: tracked tree | None. The only hits are upstream's: authors' addresses in four old Citra source headers, `192.168.0.1` as the default router address in the Android netplay code, and the word "Author" in translation files |
| Same patterns: whole history | The one hit below (the ROM file name) |
| IPv4, MAC, email, tokens and keys, Windows PC names, access point names, Steam user IDs, other users' home folders in the files this fork owns | 0 each |
| Tokens, API keys, private keys and certificates in the whole tracked tree outside `externals/` | 0 |
| Tokens and private keys in any commit | 0 |
| 3DS files and keys tracked | 0 |
| Image metadata of `steam-frame/art/*.png`, `docs/images/*` | No text chunks, no EXIF. The SVG sources in `steam-frame/art/source/` carry only Inkscape view settings and the document name `name_logo_embedded.svg` |
| Personal game file names and product codes | One hit: `src/frame_xr/IMMERSIVE.md` named a dump of the owner's by its file name. Removed from the tree in this pass; it is still in the pushed history (note below) |
| Absolute `/home/steamos` paths in shipped files | None. `~` is used throughout. The only `/home/` strings are this document's own check commands and upstream's `tools/*-kotlin-formatting.sh` (`/home/linuxbrew`) |
| Commit identities of this fork's own commits | All `simplysanatori <149214925+simplysanatori@users.noreply.github.com>`, as author and committer. No tags of this fork |
| Commit messages | Every one of this fork's commits ends with a `Co-Authored-By` trailer naming the assistant. Nine messages name internal branches (`Merge lane/...`) or say a commit is unbuilt or WIP: reword or squash them before the repository is made public. They hold no names or addresses |
| The release tarball | Holds only `azahar`, `azaharframe.sh`, `install.sh`, `uninstall.sh`, `VERSION`, `LICENSE.txt`, `THIRD_PARTY_NOTICES.md` and `art/` (eight PNG files). `make-release.sh` packs those by name, so settings, saves, logs and keys cannot end up in it. A test tarball made from a stand-in program was listed to confirm this. The binary string check below runs on the real program at release time |

Note on the history: `steam-frame` is pushed to the private repository up to `004790172`, which includes `e0d831665`, the commit that added the ROM file name to `IMMERSIVE.md` (the name of a retail game's standard dump, with no path or product code). The repository is not public. Before it is made public, rewrite the history of this fork's own commits (24 of them, and nothing of Azahar's or CitraVR's) to drop that name and to reword the nine messages above, and push the rewritten branch; a rewrite limited to commits not reachable from the Azahar tag and CitraVR's master leaves upstream's commit ids alone.

## The outbound connections

The emulator makes no network connection of its own (web service, telemetry and Discord are compiled out) apart from the update check at start (first row below). The other exceptions are the crash report's Send Report button (below), the Cheats window's "Download Cheats" button, the VR menu's Mods tab (Download on the Cheats list, Install Mods, Download Packs) and its Homebrew tab (below), and the covers of its Games tab (below), in `src/core/cheats/online.cpp`, `src/core/frame_covers.*`, `src/core/mods/*`, `src/core/custom_tex/download.*` and `src/core/homebrew/*`. Except for the update check, only when the player clicks them (covers: also while Download Game Covers, off by default, is on), the program makes HTTPS requests to these hosts and no others:

| Host | Request | Why |
|---|---|---|
| `api.github.com` | `GET /repos/simplysanatori/AzaharVR/releases/latest` (`src/citra_qt/update_checker.cpp`; on the standalone headsets too). Once at start, on a thread of its own, when the window opens with no game on the command line (VR and flat alike). No body, cookie or header beyond the HTTP client's own; certificate checked against the system's store; a 5 s connect and a 10 s read; no retry. A failure (offline, rate limit, bad reply) is silent | Whether a newer release than this build is out. Only the tag is read, never a pre-release; the alert shows over the window only when it is on screen and no game runs, and its **Yes** opens the release page in the browser (nothing is downloaded by the program). Nothing about the player, the games or the system is sent (GitHub sees the address, as for any request). Off: **Check for updates** under Settings, General, Updates (`check_for_update_on_start`; on by default) |
| `api.github.com` | `GET /repos/simplysanatori/3ds-game-fixes/git/trees/main?recursive=1` (once per download) | Finds the game's Developer cheat file and code patch in the file list |
| `raw.githubusercontent.com` | `GET /simplysanatori/3ds-game-fixes/main/games/<slug>/cheats/<title id>.txt` and `.../patch/<title id>/code.ips` | The Developer cheats and fix |
| `raw.githubusercontent.com` | `GET /FlagBrew/Sharkive/master/3ds/<title id>.txt` | The Sharkive cheats |
| `raw.githubusercontent.com` | `GET /simplysanatori/ds-gba-game-fixes/<pinned commit>/cheats/libretro-index.tsv` | DS, GBA and Game Boy games, Cheats tab Download only (`src/frame_cores/cheat_db.cpp`): the index of which libretro cheat file is which ROM, the same file for everyone |
| `raw.githubusercontent.com` | `GET /libretro/libretro-database/<pinned commit>/cht/<system folder>/<file name>.cht` | The one cheat file of the open DS, GBA or Game Boy game (CC-BY-SA-4.0, fetched when the button is clicked, never stored as it is: the codes are converted and added, off, to the game's own list). The game's code and the CRC32 of its file are matched on the Frame against the index and never sent; the request names the cheat file, so GitHub can tell which game it is for |
| `raw.githubusercontent.com` | `GET /DS-Homebrew/TWiLightMenu/<pinned commit>/resources/widescreen/<game code>-<header CRC16 or FFFF>.bin` | A DS game's widescreen mod, Mods tab Install only (`src/frame_cores/widescreen.cpp`): the one hack of the open game (GPL-3.0, checked against the size and SHA-256 in the list built into the program, kept in the game's folder; a redirect is refused). The game's code and its header's CRC16 are matched on the device; what the server sees is the file name |
| `api.github.com`, `github.com` | `GET /repos/<owner>/<repo>/releases/latest` (or `/releases/tags/<tag>`), then the release's patch file | A DS game's mod from the mod catalog's `ds_mods` (`src/frame_cores/ds_mods.cpp`): the release is read when the player opens Install Mods with that game running, and the patch is downloaded on Install. It is checked against GitHub's SHA-256 and applied on the device to the player's own game file, which is not changed. The file's SHA-256 is compared on the device and never sent |
| `raw.githubusercontent.com` | `GET /simplysanatori/3ds-game-fixes/main/catalog/mods.json` (once per run, when a fix is installed or the Mods tab refreshes its list) | The mod catalog: which mods exist, for which title IDs, and where each is downloaded from |
| `api.github.com` | `GET /repos/<owner>/<repo>/releases/latest` (or `/releases/tags/<tag>`), `GET /repos/<owner>/<repo>/git/trees/<ref>?recursive=1` | Only when the player installs a mod from the Mods tab: the author's own repository named in the catalog entry |
| `github.com`, `raw.githubusercontent.com`, `objects.githubusercontent.com`, `release-assets.githubusercontent.com`, `codeload.github.com` | `GET` of the release asset or repository file named by the catalog entry (a redirect from `github.com` to GitHub's asset hosts is followed; any other host or plain `http` is refused) | The mod's files, straight from its author's GitHub repository; nothing is re-hosted |
| `api.github.com` | `GET /repos/<owner>/<repo>/releases/...` and `.../commits?path=...&per_page=1` | The date a mod was last updated, shown on its Install Mods row (a release's published date or a file's last commit) |
| `gamebanana.com` | `GET /apiv11/Mod/<id>/ProfilePage` (the public API; no account, no cookie) | A GameBanana mod's name, files and update date |
| `gamebanana.com`, `files.gamebanana.com`, `filecache<N>.gamebanana.com` | `GET /dl/<file id>`, redirected to GameBanana's file hosts (any other host or plain `http` is refused) | The mod's newest file, straight from GameBanana; nothing is re-hosted |
| `g.api.mega.co.nz` | `POST /cs?id=<n>` with MEGA's public-link request (`"a":"g"` for a file, `"a":"f"` to list a shared folder; the link's handle only, never its key) | The temporary download address of a mod its author shares as a public MEGA link. No account, no sign-in |
| `<name>.userstorage.mega.co.nz` | `GET` of the encrypted file at the address MEGA gave, with Range requests (for a zip, only its directory and the entries the mod needs) | The mod's files, decrypted on the Frame with the key in the link (`src/core/mods/mega.*`) |
| `drive.google.com`, `drive.usercontent.google.com` | As for texture packs below: the folder's public page and the file's download address | A mod its author shares as a public Google Drive file or folder |
| any one exact host a catalog entry names (`https` source) | `GET` of the mod's archive | A mod its author hosts on a plain https link. No wildcards, no plain `http` |

Texture packs (VR menu, Textures segment, "Download Packs", `src/core/custom_tex/download.*`). Only when the player taps Download or Update on a pack, never in the background; the catalog list itself is read with one request a run like the one above (`catalog/textures.json`, same host; again only when the player opens Download Packs after one that failed) or from the copy compiled in. That request runs when the player opens Download Packs, or opens the Textures segment for a game with an installed pack of the list, to show Update Available. It is the same public file for everyone and says nothing of the game: no title ID, no pack. It only reads the list and starts no download:

| Host | Request | Why |
|---|---|---|
| `api.github.com` | `GET /repos/<owner>/<repo>/releases/tags/<tag>` (or `latest`) | Finds the release asset of a pack the catalog names |
| `github.com`, `raw.githubusercontent.com`, `objects.githubusercontent.com`, `release-assets.githubusercontent.com`, `codeload.github.com` | `GET` of the release asset or repository file (redirects between these followed; Range request to resume) | The pack archive, straight from its author's repository |
| `gamebanana.com`, `files.gamebanana.com`, `filecache<N>.gamebanana.com` | `GET /apiv11/Mod/<id>/ProfilePage`, then `GET /dl/<file id>` and its redirect | A pack its author shares on GameBanana |
| `drive.google.com` | `GET /embeddedfolderview?id=<folder id>` (the folder's public page; subfolders up to three levels, at most 40 reads) | Finds the file a catalog entry names in a public Google Drive folder. No API key, no sign-in |
| `drive.usercontent.google.com`, `drive.google.com` | `GET /download?id=<file id>&export=download&confirm=t`, and the address Drive's "can't scan for viruses" page names (same two hosts only) | A pack its author shares as a Google Drive file or folder |
| any one exact host a catalog entry names (`https` source, or its `hosts` list) | `GET` of the pack archive | A pack its author hosts on a plain https link. No wildcards, no plain `http`; the catalog is the maintainer's to edit |

Nothing is re-hosted. Redirects go only to the hosts above (`HostAllowed` in `src/core/custom_tex/download.cpp`); anything else is refused. The packs in the compiled-in catalog use GitHub releases, GameBanana and public Google Drive folders. A mod's or pack's "Created by" link is not opened by the program: after "Open GitHub?" (or "Open <site>?") it hands the address to Steam's browser (`steam://openurl/`), or to the desktop's browser without Steam. The requests carry no title ID of the game, no account and no cookie (Google sees the IP address and the file id, as for any shared file). Files are saved to `load/texture-downloads/<pack id>.part`, unpacked (7z and rar need the system's `bsdtar`) and moved into `load/texture-packs/<title id>/<folder>/`; the archive is deleted afterwards. The release check grows to: `git grep -n "drive.google.com\|drive.usercontent.google.com" src` must find `src/core/custom_tex/download.*` only.

The requests carry the open game's 16-digit title ID in the path and the usual HTTP headers (host, `User-Agent: cpp-httplib/<version>`), no account, no cookie and no other identifier; GitHub sees the player's IP address as for any download. The certificate is checked against the system's store (`/etc/ssl/certs/ca-certificates.crt` and the usual alternatives); with none, nothing is sent. Redirects are followed only by the mod downloader and only to the hosts above for that source, over HTTPS (`src/core/mods/library.cpp`, `HostAllowed`); the cheat requests follow none. Nothing is stored except the cheats merged into `cheats/<title id>.txt` (disabled, each with a `*source:` line) and, when a mod is installed, its files in `load/mod-library/<title id>/<mod id>/` (with `manifest.json`) and copied into `load/mods/<title id>/`. Mods are downloaded only when the player installs one; the catalog entry decides the address, never the title ID or any other player data. The release check: `git grep -n "githubusercontent.com\|api.github.com" src` must find only `src/core/cheats/online.cpp`, `src/core/frame_covers.*`, `src/core/cheats/sharkive.*`, `src/frame_cores/cheat_db.*`, `src/core/mods/*`, `src/core/custom_tex/download.*`, `src/core/homebrew/*`, `src/citra_qt/frame_mods.cpp` (the texture pack catalog request), tests in `src/tests/`, a comment in `src/common/request_path.h` and upstream's compiled-out `src/citra_qt/update_checker.cpp`, and `git grep -n "mega.co.nz\|mega.nz" src` must find `src/core/mods/*` and its tests only.

### Homebrew (Homebrew tab)

Pokémon Emerald 3DS is built on the Frame from the player's own ROM (`src/core/homebrew/*`, in the program itself: no Python and no downloaded code runs, except in the one case below that the player approves). The program asks GitHub for the project's latest release when the player taps **Install**, **Update** or **Check for Updates** (at most once in 30 seconds), and once a day when the game list loads, only while the game is installed:

| Host | Request | Why |
|---|---|---|
| `api.github.com` | `GET /repos/ZallaxDev/emerald-3ds/releases/latest` | The latest release's tag and files |
| `github.com`, `objects.githubusercontent.com`, `release-assets.githubusercontent.com` | `GET` of the release's build files (redirects between these only) | Only on **Install** or **Update** |
| `raw.githubusercontent.com`, `cdn.jsdelivr.net` | `GET /<repo>/<commit>/<path>` and `/gh/<repo>@<commit>/<path>` of the optional follower sprites and text corpus named in the release's recipe | Only while the pack is built; each file is pinned by commit, size and SHA-256 (a file that does not match is dropped), cached by its SHA-256, and these two hosts are allowed for that request only |

The release's own files (`SHA256SUMS.txt` is checked first) are data: the program reads the recipe and the programs in it as data and never runs them or any other downloaded code. The Add or Update prompt shows the version and "From ZallaxDev/emerald-3ds on GitHub".

The ROM never leaves the Frame. The requests carry no title ID, account or cookie.

#### The release's own builder (Emerald 3DS fallback)

Only when a newer release's recipe is one the program's own builder cannot follow (`Result::unsupported`: a newer recipe schema, an operation or a program it does not know, 3D scenery it would have to generate with the release's scripts, or data that does not match the release's ABI), the program says so and asks, once per release version for a yes (`user/emerald3ds/fallback-choices.json` keeps only "build"; **Not Now** is not remembered and the next Install or Update asks again). If the player taps **Build With Emerald 3DS's Builder** it runs the Python builder inside the release's `Emerald3DS-WebPayload.zip` (the package the project's Windows and web builders use; the zip was already downloaded and checked against `SHA256SUMS.txt`) as `/usr/bin/python3 -I -B launcher.py` under `/usr/bin/bwrap`, with a fixed command line (no shell, no PATH search) and a 30 minute limit. What runs and what it can reach:

| | |
|---|---|
| Runs | `python3 -I -B` on a launcher script that this program writes itself and that only unpacks the zip into the work folder and imports the release's builder package from there. The release's code is the only downloaded code that ever runs, and only here |
| Sees | `/usr` read only (the interpreter and its libraries), a fresh empty `/home`, `/tmp`, `/run` and `/etc` (`tmpfs`), `/proc` and `/dev` of its own; a cleared environment (`PATH`, `HOME`, `LANG`, two Python switches) |
| Reads | The ROM file, the release's zip and the launcher, each bound read only at its own path under `/in`; the follower files already cached by SHA-256, copied into the work folder first (after a validated run, the new ones whose content matches their SHA-256 name are copied back to the cache) |
| Writes | One folder, the work folder (`user/emerald3ds/work/out`), bound as `/out`. Nothing else of the player's files is visible, readable or writable (a canary file in the home folder is neither: the unit test `[sandbox]` checks it) |
| Network | None (`--unshare-all`), except the two follower hosts above when follower downloads are on: then the network namespace is shared, with the name lookup and certificate files of `/etc` read only. Nothing of the player's is sent either way |
| Ends | With the program (`--die-with-parent`), at **Cancel** (the sandbox is killed at once), or at the time limit |

What it writes is checked by the program before anything is installed: the pack's header, index and payload checksums, its data ABI and the ROM's SHA-1, and the hash of the game's .3dsx against the release's manifest. It is then installed exactly like a pack the program's builder made, and the log says which builder made it. If bubblewrap or Python 3.11 is not there, the prompt says so and no button is offered.

#### Dragon Quest XI (English)

| Host | Request | Why |
| --- | --- | --- |
| `api.github.com` | `GET /repos/World-Tree-Translation/DragonQuestXI3DSTranslation/releases/latest` | The latest release's tag and files |
| `github.com` and its release file hosts | `dqxi-en-*.zip` of that release, when the player installs or updates it | The translation |

The English files are built on the device from the player's own game. Nothing of the player's is sent.

### Covers (Games tab)

No cover is asked for until the player presses Download in "Download Thumbnails?" (which the Download Thumbnails button and Choose Another Cover open, and which shows after a scan of the game list found files that were not in it before, once for these files), or turns Download Game Covers on (off by default). Download asks once, for the games it names, and does not turn the setting on. With the setting on, the games in the list without a cover are asked for one at a time, when the list was read, and not once it is off again; Choose Another Cover then asks without the question. Covers on disk show whatever the setting says (`src/core/frame_covers.*`, `src/citra_qt/frame_games.cpp`).

| Host | Request | Why |
| --- | --- | --- |
| `raw.githubusercontent.com` | `GET /libretro-thumbnails/<system>/master/Named_Boxarts/<file name>.png` (Choose Another Cover: also `Named_Titles`, `Named_Snaps`) | The game's cover |
| `api.github.com` | `GET /repos/libretro-thumbnails/<system>/git/trees/master?recursive=1` (at most once every 14 days per system, only when a cover is not found under the file's own name) | The source's list of names, the same for everyone; a file whose name has no tags or other tags is matched by its title, and only the source's own name is then asked for, never the file's. Kept as `covers/libretro-thumbnails/<system>/names.txt` |

Two more sources are asked only once the player has added them, in **Settings** (`src/core/frame_cover_logins.*`, `src/core/frame_cover_sources.*`):

| Host | Request | Why |
| --- | --- | --- |
| the player's own RomM server (the address they typed; https, or this same machine) | `POST /api/auth/device/init` and `/api/auth/device/token` to sign in (read rights to the account, platforms and games), then `GET /api/platforms`, `/api/roms` and the cover pictures | Finds covers in the player's own library. The sign-in is kept in `online/RomM.key` |
| `www.steamgriddb.com`, and its subdomains for the pictures | `GET /api/v2/search/autocomplete/<game title>` and `/api/v2/grids/game/<id>`, with the player's own key; the picture itself is fetched without the key | Finds covers by title. The key is kept in `online/SteamGridDB.key` |

For GitHub:

**The request shows the host the game's file name** (without its extension; `&*/:` and the like become `_`), so GitHub sees, with the player's IP address, which games are in the list, whether a cover exists or not. Only a name that ends with a tag in round brackets, as every No-Intro name does ("(USA)"), is asked for: other names (most ROM hacks, renamed files) are never sent. Nothing else is sent: no path, title ID, save, account or cookie, only the usual HTTP headers (`User-Agent: cpp-httplib/<version>`). No redirect is followed; HTTPS only, the certificate checked as above; a reply over 2 MB or that is no PNG or JPEG is dropped. After no reply or a limit nothing more is asked for in that run or press.

Kept in the user folder's `covers/`: downloads per source and system (`libretro-thumbnails/`, with `missing.txt`, the names not found and when, asked for again after 30 days), the player's own images (`own/`, a copy of a PNG or JPEG of 8 MB at most that Use My Own Image picked; never sent anywhere), `choices.txt` and `known.txt` (the games the list had, by a hash of their name and their key, so each is asked about once). Whether a network is there is read from the computer's own interfaces; nothing is sent to find out. Nothing is bundled or re-hosted.

### Crash reports (Send Report)

Only when the player taps **Send Report**, on the next start after a run that ended badly or in **Report a Problem** (`src/citra_qt/frame_crash_dialog.cpp`), the program sends that one report to the Sentry project built in at compile time (`AZAHARFRAME_SENTRY_DSN`; a build without one has no Send Report), and to no other host:

| Host | Request | Why |
|---|---|---|
| the DSN's host (`o<id>.ingest.<region>.sentry.io`) | `POST /api/<project>/envelope/` with the header `X-Sentry-Auth` (the DSN's public key) | One crash report |

Sentry (sentry-native 0.17.6, `externals/sentry-native`) is started for that request and closed after it, with send-default-PII off, no session tracking, no client reports, no breadcrumbs and no crash handler of its own (`src/core/frame_crash_send.cpp`); there is no telemetry and nothing in the background. Sending is opt-in per report: there is no setting that sends reports by itself, and **Don't Send** (the default button) keeps nothing. The request holds exactly what "See What's Sent" shows: `report.txt` (the reason, the game's name and title ID, the version, the system's name and version, the GPU and driver, the main settings, what the player typed, and for a crash the signal, the stack as addresses with the names of the modules and their build IDs) and the last 2,000 lines of `azahar_log.txt`, as attachments, and an event with the same reason, game, version, GPU and stack. `Scrubber` (`src/core/frame_crash_report.cpp`) replaces the home folder with `~`, the user name with `<user>` and the host name with `<host>` everywhere in it, the player's note included. Sentry's own additions (the OS context, the user, the server name, the modules of the running process) are removed before it is sent (`BeforeSend`). The program cannot hide the address a request comes from: Sentry sees it as for any request. The event asks Sentry not to attach it (`sdk.settings.infer_ip` is `never`) and carries an empty `user.geo`, so Sentry derives no place from it (without that, it stored a city), and the Sentry project is set not to store IP addresses ("Prevent Storing of IP Addresses"). The log tail can name games and their folders (the home folder is `~`); IPv4, IPv6 and MAC addresses in it become `<ip>` and `<mac>` (`ScrubNetwork`). The certificate is checked against the system's store. **Report a Problem** (Help in Flat; Settings, General, Help in the VR menu) sends the same kind of report without a crash: a `warning` event tagged `report: manual`, titled with the first line of what the player typed, and `screenshot.png` (the game's top and bottom screens, from the renderer's screenshot path at 1x, never the VR view or the camera) only when **Include a Screenshot** is ticked; it is off by default. **Save Report** writes the same files as a zip to `~/Documents/AzaharFrame Reports` and sends nothing. The release check: `git grep -n "sentry_init\|sentry_capture" src` must find `src/core/frame_crash_send.cpp` only, and no DSN may be in the tree (`git grep -nE "https://[0-9a-f]{32}@" -- ':!externals'` finds nothing).

### The Meta Quest and VIVE XR Elite APKs

The APKs make the connections of the tables above that the player asks for (cheats, mods, texture packs, homebrew, covers), with the certificates in the APK (`dist/pcvr/certs/cacert.pem`). Send Report is compiled out (`AZAHARFRAME_SENTRY` is off on Android). The update check is the one of the table above. Only when the player taps **Update**, the app downloads that release's APK (`GET` of `github.com/simplysanatori/AzaharVR/releases/download/<tag>/azahar-vr-<version>-<headset>.apk`; redirects only to `github.com` and `*.githubusercontent.com`, over HTTPS) and opens the system's install page (`UpdateInstaller.java`). Android installs only an APK signed with the key of the one installed. Nothing of the player, the games or the headset is sent. There is no Meta or HTC platform SDK, account or analytics in them.

| Permission | Why |
|---|---|
| `MANAGE_EXTERNAL_STORAGE`, and `READ_`/`WRITE_EXTERNAL_STORAGE` on Android 10 | The `AzaharVR` folder in shared storage: games, saves, settings and the log. The system asks the player. Nothing else is read unless the player adds a folder |
| `INTERNET`, `ACCESS_NETWORK_STATE` | The downloads above |
| `REQUEST_INSTALL_PACKAGES` | **Update**. The system asks the player, for the permission and for each update |
| `RECORD_AUDIO` | A game's microphone. Not asked for by the app on Android 11 and newer, so off there unless the player allows it |
| `OPENXR`, `OPENXR_SYSTEM` | The headset's OpenXR runtime |

## What the emulator writes to logs

Two files are what a user attaches to an issue: `~/.local/share/AzaharFrame/launch.log` and `~/.local/share/AzaharFrame/user/log/azahar_log.txt`.

- `launch.log` holds the date, the Steam app ID of the library entry, the lines of `session.env`, the OpenXR runtime file, SteamVR settings that could not be set, and the exit status. No account name, no network address.
- `azahar_log.txt` holds Azahar's usual start-up lines (version, processor name, system version, memory, graphics device and driver, every setting including audio and camera device names), the full path of each game it loads (these include the Linux user name, for example under `~/Documents`), the picker's launch line (`xr: picker launches <path>`), the OpenXR runtime and the headset's name, and the per-second performance line. A custom storage folder, if set, is logged as a path too. It holds no Steam or GitHub account, no network address and no serial number.

The README's "Reporting a problem" section asks users to check a report before sharing it. The user guide says in full what the logs and a crash report hold, and asks them to read the logs before sharing. There is no log-collection script in the repository.

## Verification

Run these from the repository root. Each must print `0`, except where it says to review. Upstream's vendored sources (`externals/`, `src/` outside `frame_xr`) hold version strings, example addresses and their authors' addresses, so most checks name the folders this fork owns.

```sh
OWN="steam-frame docs README.md AGENTS.md THIRD_PARTY_NOTICES.md src/frame_xr tools/xrmock tools/mockrun.sh src/tests/frame_xr"

# IPv4 addresses other than 127.0.0.1 and 0.0.0.0 in the files this fork owns
git grep -IPn '(?<![\d.])(?:\d{1,3}\.){3}\d{1,3}(?![\d.])' -- $OWN ':!docs/PRIVACY_AUDIT.md' | grep -vE '127\.0\.0\.1|0\.0\.0\.0' | wc -l

# MAC addresses
git grep -IPni '(?<![0-9a-f:])(?:[0-9a-f]{2}:){5}[0-9a-f]{2}(?![0-9a-f:])' -- $OWN | wc -l

# Email addresses other than GitHub no-reply ones
git grep -IPn '[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+\.[A-Za-z]{2,}' -- $OWN | grep -v 'users.noreply.github.com' | wc -l

# Tokens, API keys, private keys and certificates, in the whole tree
git grep -IPn 'ghp_[A-Za-z0-9]{20}|gho_[A-Za-z0-9]{20}|github_pat_[A-Za-z0-9_]{20}|sk-[A-Za-z0-9]{20}|xox[abp]-|AKIA[0-9A-Z]{16}|-----BEGIN [A-Z ]*(PRIVATE KEY|CERTIFICATE)' -- . ':!externals' | wc -l

# Windows PC names, Steam Frame access point names, Steam user IDs, other users' home folders, any /home/steamos path
git grep -IPn 'DESKTOP-[A-Z0-9]{5,}|frame_[0-9a-f]{8}\b|userdata/[0-9]{5,}|/home/[a-z][a-z0-9_-]+/|C:\\\\Users\\\\' -- $OWN ':!docs/PRIVACY_AUDIT.md' | wc -l

# Personal strings (keep the list of names outside the repository: one pattern per line in $LIST)
git grep -IP -f "$LIST" -- . ':!externals' ':!src/android' ':!dist/languages' ':!docs/PRIVACY_AUDIT.md' | wc -l      # review: upstream's own authors' addresses are public

# Product codes and file names of game dumps
git grep -IPn 'CTR-[PN]-[A-Z0-9]{4}|\((USA|Europe|Japan)\)\.(3ds|cci|cia)' -- $OWN ':!docs/PRIVACY_AUDIT.md' | wc -l

# 3DS files and keys tracked anywhere
git ls-files | grep -ciE '\.(cci|3ds|cxi|cia|3dsx)$|aes_keys|seeddb|boot9|sysdata/'

# Secrets and personal strings in the history (commit messages and every diff)
git log refs/heads/steam-frame -p -m | grep -acP 'ghp_[A-Za-z0-9]{20}|github_pat_[A-Za-z0-9_]{20}|gho_[A-Za-z0-9]{20}|-----BEGIN [A-Z ]*PRIVATE KEY'
git log refs/heads/steam-frame -p -m | grep -acP -f "$LIST"

# Commit identities of this fork's own commits (not upstream's): must print 0
git log --format='%ae%n%ce' refs/heads/steam-frame --not citravr/master azahar/master | grep -vc 'users.noreply.github.com'

# Commit messages of this fork's own commits that name internal branches or work states (review)
git log --format='%h %s' refs/heads/steam-frame --not citravr/master azahar/master | grep -iE 'lane/|unbuilt|WIP|untested'

# Image metadata: any text chunk or EXIF in the art
python3 -I -c 'import sys; [print(p, b"tEXt" in d or b"iTXt" in d or b"Exif" in d) for p in sys.argv[1:] for d in [open(p,"rb").read()]]' steam-frame/art/*.png docs/images/*

# The release tarball: only the files listed above, and nothing personal in the binary
tar -tzf steam-frame/release/azaharframe-<version>-linux-arm64.tar.gz
tar -xzOf steam-frame/release/azaharframe-<version>-linux-arm64.tar.gz azahar | strings | grep -cP '/home/(?!steamos\b)[a-z]+/|DESKTOP-|ghp_'
tar -xzOf steam-frame/release/azaharframe-<version>-linux-arm64.tar.gz azahar | strings | grep -c '/home/steamos'
```

The last command shows build paths the compiler left in the binary (assertion text and the like); it is expected to be non-zero for a program built on the Frame. Review what it finds: a path with the build user's name is not a secret, but the release can be built with `-ffile-prefix-map=$HOME=.` to leave it out.

Before publishing new docs, logs or probe output, run these again. Replace anything they find with a placeholder such as `<ip-address>`, `<pc-hostname>`, `<ssid>` or `<serial>`.

The identity check runs on this fork's own commits: Azahar's and CitraVR's history carries their authors' addresses, which is public and stays.
