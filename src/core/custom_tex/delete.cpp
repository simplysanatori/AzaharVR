// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
//
// See delete.h.

#include "core/custom_tex/delete.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <set>
#include <system_error>
#include <thread>
#include <utility>
#include "common/folder_link.h"
#include "common/logging/log.h"
#include "core/custom_tex/convert.h"
#include "core/custom_tex/download.h"
#include "core/custom_tex/layers.h"
#include "core/custom_tex/optimize.h"
#include "core/custom_tex/update.h"
#include "core/mods/multipart.h"

namespace fs = std::filesystem;

namespace CustomTex::Deletion {

namespace {

/// As Pack::id.
fs::path Canon(const fs::path& p) {
    std::error_code ec;
    const fs::path c = fs::weakly_canonical(p, ec);
    return fs::path((ec ? p : c).generic_string());
}

/// `inner` is `outer` or inside it (both canonical).
bool Within(const fs::path& inner, const fs::path& outer) {
    auto i = inner.begin(), o = outer.begin();
    for (; o != outer.end(); ++i, ++o) {
        if (i == inner.end() || *i != *o) {
            return false;
        }
    }
    return true;
}

/// Also when the paths differ: a file system that ignores case, a bind mount.
bool SameFolder(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return a == b || fs::equivalent(a, b, ec);
}

fs::path SharedRoot(const Paths& paths, u64 title_id) {
    return fs::path(paths.load_dir) / "texture-packs" / TitleFolder(title_id);
}

/// SharedRoot too but on a standalone headset (Common::FS::PackRoot).
fs::path LibraryRoot(const Paths& paths, u64 title_id) {
    return Common::FS::PackRoot(paths.load_dir) / "texture-packs" / TitleFolder(title_id);
}

/// The folders packs are in elsewhere.
std::vector<std::string> OutsideRoots(const Paths& paths) {
    std::vector<std::string> roots = ExtraRootFolders(paths);
    roots.insert(roots.end(), paths.link_roots.begin(), paths.link_roots.end());
    return roots;
}

/// <user>/load/textures, or .../load/textures-4k: an Azahar's layout.
bool AzaharLayout(const fs::path& root) {
    const auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    };
    return lower(root.filename().generic_string()).rfind("textures", 0) == 0 &&
           lower(root.parent_path().filename().generic_string()) == "load";
}

/// The folders that are never a pack, nor inside one.
std::vector<fs::path> Roots(const Paths& paths, u64 title_id) {
    const fs::path load = paths.load_dir;
    const fs::path own = Common::FS::PackRoot(load);
    std::vector<fs::path> roots{Canon(load),
                                Canon(load / "textures"),
                                Canon(load / "texture-packs"),
                                Canon(own),
                                Canon(own / "texture-packs"),
                                Canon(SharedRoot(paths, title_id)),
                                Canon(LibraryRoot(paths, title_id))};
    for (const std::string& root : OutsideRoots(paths)) {
        roots.push_back(Canon(root));
    }
    if (!paths.home.empty()) {
        roots.push_back(Canon(paths.home));
    }
    return roots;
}

/// The titles with a folder in <load>/textures or <load>/texture-packs.
std::set<u64> Titles(const Paths& paths) {
    std::set<u64> out;
    const fs::path load = paths.load_dir;
    for (const fs::path& sub : {load / "textures", load / "texture-packs",
                                Common::FS::PackRoot(load) / "texture-packs"}) {
        std::error_code ec;
        for (fs::directory_iterator it(sub, ec), end; !ec && it != end;
             it.increment(ec)) {
            const std::string name = it->path().filename().generic_string();
            u64 title = 0;
            const auto r = std::from_chars(name.data(), name.data() + name.size(), title, 16);
            if (name.size() == 16 && r.ec == std::errc{} && r.ptr == name.data() + name.size()) {
                out.insert(title);
            }
        }
    }
    return out;
}

/// The title's entries that are the pack or inside it.
std::set<std::string> Uses(const Paths& paths, u64 title_id, const std::string& id) {
    std::set<std::string> out;
    for (const Layers::Entry& e : Layers::Current(paths, title_id).entries) {
        if (Within(Canon(e.pack), id)) {
            out.insert(e.pack);
        }
    }
    return out;
}

constexpr const char* kAway = ".deleted-";

/// A name beside it that no list shows and no other deleted pack has.
fs::path Away(const fs::path& path) {
    std::error_code ec;
    for (int n = 0;; n++) {
        const fs::path away =
            path.parent_path() / (kAway + std::to_string(n) + "-" + path.filename().string());
        if (!fs::exists(fs::symlink_status(away, ec))) {
            return away;
        }
    }
}

void InBackground(const fs::path& folder) {
    std::thread([folder] {
        Mods::Multipart::LowerThisThreadPriority(); // never against the game
        std::error_code ec;
        fs::remove_all(folder, ec); // links inside are removed, never followed
        if (ec) {
            LOG_WARNING(Render, "texture packs: {} not removed: {}", folder.generic_string(),
                        ec.message());
        } else {
            LOG_INFO(Render, "texture packs: {} removed", folder.generic_string());
        }
    }).detach();
}

/// "" when it is gone.
std::string Remove(const fs::path& path, bool link) {
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(path, ec);
    if (link) {
        if (!Common::FS::IsLink(st)) {
            return "Not a link any more";
        }
        fs::remove(path, ec); // the link only
    } else {
        if (Common::FS::IsLink(st) || !fs::is_directory(st) || Canon(path) != path) {
            return "Not a folder any more";
        }
        if (!Common::FS::TextureLinks().empty()) { // AzaharVR: see FinishDeletes
            const fs::path away = Away(path);
            fs::rename(path, away, ec);
            if (!ec) {
                InBackground(away);
                return {};
            }
            ec.clear();
        }
        fs::remove_all(path, ec); // links inside are removed, never followed
    }
    if (ec) {
        return "Cannot remove the folder: " + ec.message();
    }
    return fs::exists(fs::symlink_status(path, ec)) ? "Cannot remove the folder" : "";
}

/// A file can be made and removed in the folder.
bool Writable(const fs::path& folder) {
    const fs::path probe = folder / ".azaharvr-probe";
    std::error_code ec;
    if (fs::exists(fs::symlink_status(probe, ec))) {
        return false;
    }
    const bool made = static_cast<bool>(std::ofstream(probe));
    return made && fs::remove(probe, ec);
}

} // namespace

Target Check(const Paths& paths, u64 title_id, const std::vector<Pack>& packs,
             const std::string& id) {
    Target t;
    t.id = id;
    const auto refuse = [&t](const char* why) {
        t.place = Place::None;
        t.error = why;
        return t;
    };
    const auto pack = std::find_if(packs.begin(), packs.end(),
                                   [&](const Pack& p) { return !id.empty() && p.id == id; });
    if (pack == packs.end()) {
        return refuse("Not a listed pack");
    }
    const std::string tid = TitleFolder(title_id);
    const fs::path load = Canon(paths.load_dir);
    // the one of the two the pack is in
    const bool shared = Canon(id).parent_path() == Canon(SharedRoot(paths, title_id));
    const fs::path library = Canon(shared ? SharedRoot(paths, title_id) : LibraryRoot(paths, title_id));
    const fs::path place =
        (shared ? load : Canon(Common::FS::PackRoot(paths.load_dir))) / "texture-packs" / tid;
    std::error_code ec;

    // A link in the library: the link goes
    const fs::path listed = fs::path(pack->path);
    const fs::path name = listed.filename();
    if (name.empty() || name == "." || name == "..") {
        return refuse("Bad folder name");
    }
    if (Common::FS::IsLink(listed, ec)) {
        const fs::path parent = Canon(listed.parent_path());
        if (parent == library && library == place) {
            t.path = (parent / name).generic_string();
            t.link = true;
            t.place = Place::Library;
            return t;
        }
    }

    // Else the real folder the pack is (its id has no links in it)
    const fs::path real = Canon(id);
    const fs::file_status st = fs::symlink_status(real, ec);
    if (real.generic_string() != id || Common::FS::IsLink(st) || !fs::is_directory(st)) {
        return refuse("Not a folder");
    }
    for (const fs::path& root : Roots(paths, title_id)) {
        if (Within(root, real) || SameFolder(root, real)) {
            return refuse("Holds a texture folder");
        }
    }
    for (const Pack& p : packs) {
        if (p.id != id && Within(Canon(p.id), real)) {
            return refuse("Holds another pack");
        }
    }
    if (!pack->managed || Common::FS::IsLink(listed, ec)) {
        // not through the library
    } else if (real.parent_path() == library) {
        // The library itself reached through a link (texture-packs or the title's folder in it):
        // only what the app put there
        if (library != place && !Download::MarkerId(id)) {
            return refuse("The library is a link");
        }
        t.place = Place::Library;
    }
    if (t.place == Place::None && real.parent_path() == load / "textures" &&
        IsTitleFolder(real.filename().string(), tid)) {
        t.place = Place::Load;
    }
    if (t.place == Place::None && IsTitleFolder(real.filename().string(), tid)) {
        for (const std::string& r : OutsideRoots(paths)) {
            const fs::path root = Canon(r);
            if (real.parent_path() != root) {
                continue;
            }
            const fs::path home = Canon(paths.home);
            if (paths.home.empty() || real == home || !Within(real, home)) {
                return refuse("Not in the home folder");
            }
            t.place = Place::Outside;
            t.other_azahar = AzaharLayout(root) && root.parent_path() != load;
            break;
        }
    }
    if (t.place == Place::None) {
        return refuse("Not in the texture folders");
    }
    t.path = id;
    return t;
}

std::vector<u64> OtherGames(const Paths& paths, u64 title_id, const std::string& id) {
    std::vector<u64> out;
    for (const u64 title : Titles(paths)) {
        if (title != title_id && !Uses(paths, title, id).empty()) {
            out.push_back(title);
        }
    }
    return out;
}

Result Delete(const Paths& paths, u64 title_id, const std::vector<std::string>& ids,
              const Options& options) {
    Result result;
    const auto fail = [&result](std::string why) {
        result.ok = false;
        result.error = std::move(why);
        return result;
    };
    if (ids.empty()) {
        return fail("No pack");
    }

    // Everything is checked before anything changes
    const std::vector<Pack> packs = ListPacks(paths, title_id);
    std::vector<Target> targets;
    for (const std::string& id : ids) {
        const Target t = Check(paths, title_id, packs, id);
        if (!t.Ok()) {
            return fail(t.error);
        }
        if (t.place == Place::Outside && !options.outside) {
            return fail("Outside the texture folders");
        }
        if (t.place == Place::Outside && !t.link &&
            !(Writable(t.path) && Writable(fs::path(t.path).parent_path()))) {
            return fail("Not writable");
        }
        if (Convert::IsRunning(id)) {
            return fail("Being converted");
        }
        if (!t.link && !options.shared && !OtherGames(paths, title_id, id).empty()) {
            return fail("Another game uses it");
        }
        if (std::none_of(targets.begin(), targets.end(),
                         [&](const Target& o) { return o.path == t.path; })) {
            targets.push_back(t);
        }
    }

    // Off first, in the other games too: the link moves to the next pack (layers.h)
    const auto off = [&](u64 title, const std::string& pack) {
        const bool on = Layers::Has(Layers::Current(paths, title), pack);
        CustomTex::Result r = Layers::TurnOff(paths, title, pack);
        result.changed |= !r.backed_up.empty() ||
                          (on && !Layers::Has(Layers::Current(paths, title), pack));
        return r;
    };
    for (const Target& t : targets) {
        if (t.link) {
            continue; // the pack stays for them
        }
        for (const u64 title : OtherGames(paths, title_id, t.id)) {
            for (const std::string& used : Uses(paths, title, t.id)) {
                if (const CustomTex::Result r = off(title, used); !r.ok) {
                    return fail(r.error);
                }
            }
        }
    }
    const fs::path place = Canon(paths.load_dir) / "textures" / TitleFolder(title_id);
    for (Target& t : targets) {
        const CustomTex::Result r = off(title_id, t.id);
        if (!r.ok) {
            return fail(r.error);
        }
        if (!t.link && fs::path(t.path) == place) {
            // A real folder where the game reads was moved into the library
            const fs::path moved = Canon(r.backed_up);
            if (r.backed_up.empty() ||
                moved.parent_path() != Canon(SharedRoot(paths, title_id))) {
                return fail("Still in use");
            }
            t.path = moved.generic_string();
        }
    }

    std::error_code ec;
    for (const Target& t : targets) {
        const bool library = t.place == Place::Library && !t.link;
        const auto source = library ? Optimize::SourceOf(t.path) : std::nullopt;
        const std::string error = Remove(t.path, t.link);
        ForgetSize(t.path);
        ForgetSize(t.id);
        result.changed = true;
        if (!error.empty()) {
            return fail(error);
        }
        if (library) {
            Update::RemoveLeftovers(t.path); // an update of it that waits goes too
            if (source && Canon(*source).parent_path() == fs::path(t.path).parent_path() &&
                !fs::exists(fs::symlink_status(*source, ec))) {
                Update::RemoveLeftovers(Canon(*source).generic_string());
            }
        }
        LOG_INFO(Render, "texture packs: deleted {}{}", t.link ? "the link " : "", t.path);
    }
    result.ok = true;
    return result;
}

void FinishDeletes(const std::string& load_dir) {
    std::error_code ec;
    std::vector<fs::path> titles;
    for (const fs::path& root : {fs::path(load_dir), Common::FS::PackRoot(load_dir)}) {
        ec.clear();
        for (fs::directory_iterator it(root / "texture-packs", ec), end; !ec && it != end;
             it.increment(ec)) {
            titles.push_back(it->path());
        }
    }
    for (const fs::path& title : titles) {
        std::error_code e2;
        if (!fs::is_directory(fs::symlink_status(title, e2))) {
            continue;
        }
        for (fs::directory_iterator it(title, e2), last; !e2 && it != last;
             it.increment(e2)) {
            std::error_code e3;
            if (it->path().filename().string().starts_with(kAway) &&
                fs::is_directory(it->symlink_status(e3))) {
                InBackground(it->path());
            }
        }
    }
}

} // namespace CustomTex::Deletion
