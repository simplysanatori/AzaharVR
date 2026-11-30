// Copyright Azahar for Frame contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharFrame texdl: see download.h.

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <system_error>
#include <httplib.h>
#include "common/atomic_file.h"
#include "common/folder_link.h" // AzaharVR: junctions on Windows
#include "common/quest_ca_bundle.h"
#ifdef _WIN32 // AzaharVR
#include "common/windows_ca_bundle.h"
#endif
#include "common/request_path.h"
#include <json.hpp>
#include <cryptopp/sha.h>
#include <fmt/format.h>
#include "common/file_util.h"
#include "common/logging/log.h"
#include "core/cheats/online.h"
#include "core/custom_tex/delete.h"
#include "core/custom_tex/download.h"
#include "core/custom_tex/layers.h" // AzaharFrame texlayers
#include "core/custom_tex/packs.h"
#include "core/custom_tex/parts.h" // AzaharFrame texparts
#include "core/custom_tex/update.h"
#include "core/mods/archive.h"
#include "core/mods/catalog.h"
#include "core/mods/catalog_schema.h" // AzaharFrame harden
#include "core/mods/aspect.h" // AzaharFrame fixes7
#include "core/mods/multipart.h" // AzaharFrame catalog3

namespace CustomTex::Download {

namespace fs = std::filesystem;

namespace {

constexpr const char* kMarker = ".azaharframe-download.json";

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

bool IdOk(std::string_view id) {
    if (id.empty() || id.size() > 64 || id.front() == '.') {
        return false;
    }
    return std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
    });
}

bool NameCharsOk(std::string_view s, std::string_view extra) {
    return !s.empty() && s.size() <= 100 &&
           std::all_of(s.begin(), s.end(), [&](char c) {
               return std::isalnum(static_cast<unsigned char>(c)) || extra.find(c) != std::string_view::npos;
           });
}

bool RepoOk(std::string_view repo) {
    const auto slash = repo.find('/');
    return slash != std::string_view::npos && slash > 0 && repo.find('/', slash + 1) == std::string_view::npos &&
           NameCharsOk(repo.substr(0, slash), "-_.") && NameCharsOk(repo.substr(slash + 1), "-_.");
}

bool HostNameOk(std::string_view h) {
    return NameCharsOk(h, "-.") && h.find('.') != std::string_view::npos && h.front() != '.' &&
           h.front() != '-' && std::none_of(h.begin(), h.end(), [](char c) { return std::isupper(c); });
}

std::optional<u64> ParseTitleId(const std::string& s) {
    if (s.size() != 16 || !std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isxdigit(c); })) {
        return std::nullopt;
    }
    return std::stoull(s, nullptr, 16);
}

std::string HtmlUnescape(std::string s) {
    static const std::pair<const char*, const char*> table[] = {
        {"&amp;", "&"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&#x3D;", "="}};
    for (const auto& [from, to] : table) {
        for (std::size_t p = s.find(from); p != std::string::npos; p = s.find(from, p + 1)) {
            s.replace(p, std::strlen(from), to);
        }
    }
    return s;
}

std::string UrlEncode(std::string_view s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (const unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

// value of attribute `name` inside one tag's text, "" when absent
std::string Attr(std::string_view tag, std::string_view name) {
    const std::string needle = std::string(name) + "=";
    for (std::size_t p = tag.find(needle); p != std::string_view::npos; p = tag.find(needle, p + 1)) {
        if (p > 0 && !std::isspace(static_cast<unsigned char>(tag[p - 1]))) {
            continue;
        }
        const std::size_t q = p + needle.size();
        if (q >= tag.size() || (tag[q] != '"' && tag[q] != '\'')) {
            continue;
        }
        const auto end = tag.find(tag[q], q + 1);
        if (end == std::string_view::npos) {
            return {};
        }
        return HtmlUnescape(std::string(tag.substr(q + 1, end - q - 1)));
    }
    return {};
}

bool Contains(std::string_view hay, std::string_view needle) {
    return hay.find(needle) != std::string_view::npos;
}

bool ContainsNoCase(std::string_view hay, std::string_view needle) {
    return Lower(std::string(hay)).find(Lower(std::string(needle))) != std::string::npos;
}

std::string JoinPath(const std::string& a, const std::string& b) {
    if (a.empty()) {
        return b;
    }
    if (b.empty()) {
        return a;
    }
    return a + "/" + b;
}

std::vector<std::string> SplitPath(const std::string& p) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= p.size()) {
        const auto slash = p.find('/', start);
        const auto part = p.substr(start, slash == std::string::npos ? slash : slash - start);
        if (!part.empty()) {
            out.push_back(part);
        }
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }
    return out;
}

std::string DirOf(const std::string& path) {
    const auto slash = path.rfind('/');
    return slash == std::string::npos ? std::string{} : path.substr(0, slash);
}

std::string BaseOf(const std::string& path) {
    const auto slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool IsTextureFile(const std::string& base) {
    const std::string l = Lower(base);
    if (l.rfind("tex1_", 0) != 0) {
        return false;
    }
    const auto dot = l.rfind('.');
    if (dot == std::string::npos) {
        return false;
    }
    const auto ext = l.substr(dot);
    return ext == ".png" || ext == ".dds" || ext == ".ktx";
}

bool IsAncestorOrSelf(const std::string& ancestor, const std::string& dir) {
    return ancestor.empty() || dir == ancestor || dir.rfind(ancestor + "/", 0) == 0;
}

const char* CaBundle() {
#ifdef _WIN32 // AzaharVR: no such file on Windows (common/windows_ca_bundle.h)
    return Common::WindowsCaBundle();
#elif defined(AZAHARVR_QUEST) // AzaharVR: nor on Android (common/quest_ca_bundle.h)
    return Common::QuestCaBundle();
#else
    static constexpr std::array<const char*, 4> candidates{
        "/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/cert.pem",
        "/etc/ssl/ca-bundle.pem"};
    for (const char* path : candidates) {
        if (FileUtil::Exists(path)) {
            return path;
        }
    }
    return nullptr;
#endif
}

std::string JStr(const nlohmann::json& o, const char* key) {
    return o.contains(key) && o[key].is_string() ? o[key].get<std::string>() : std::string{};
}

// One "source" object; nullopt with the reason in `why`.
std::optional<Source> ParseSource(const nlohmann::json& s, std::string* why) {
    Source src;
    const std::string type = JStr(s, "type");
    if (type == "github_release") {
        src.type = Source::Type::GithubRelease;
        src.repo = JStr(s, "repo");
        src.tag = JStr(s, "tag").empty() ? "latest" : JStr(s, "tag");
        src.asset_pattern = JStr(s, "asset_pattern");
        if (!RepoOk(src.repo) || src.asset_pattern.empty() || src.asset_pattern.find('/') != std::string::npos ||
            (src.tag != "latest" && !NameCharsOk(src.tag, "-_.+"))) {
            *why = "bad github_release source";
            return std::nullopt;
        }
    } else if (type == "https") {
        src.type = Source::Type::Https;
        src.url = JStr(s, "url");
        std::string host, path;
        if (!SplitUrl(src.url, host, path) || path.find("..") != std::string::npos || !HostNameOk(host.substr(8))) {
            *why = "bad https source";
            return std::nullopt;
        }
    } else if (type == "gdrive") {
        src.type = Source::Type::Gdrive;
        src.file_id = JStr(s, "file_id");
        if (!DriveIdOk(src.file_id)) {
            *why = "bad Google Drive file id (use gdrive_folder for a folder)";
            return std::nullopt;
        }
    } else if (type == "gdrive_folder") {
        src.type = Source::Type::GdriveFolder;
        src.folder_id = JStr(s, "folder_id");
        src.file_pattern = JStr(s, "file_pattern");
        if (!DriveIdOk(src.folder_id) || src.file_pattern.empty() || src.file_pattern.size() > 100 ||
            src.file_pattern.find('/') != std::string::npos) {
            *why = "bad gdrive_folder source (folder_id and a file_pattern are needed)";
            return std::nullopt;
        }
    } else if (type == "gamebanana") { // AzaharFrame modcat2
        src.type = Source::Type::Gamebanana;
        if (!s.contains("mod") || !s["mod"].is_number_unsigned() || s["mod"].get<u64>() == 0) {
            *why = "bad gamebanana source (the mod's number is needed)";
            return std::nullopt;
        }
        src.gb_mod = s["mod"].get<u64>();
        src.file_pattern = JStr(s, "file_pattern").empty() ? "*.zip" : JStr(s, "file_pattern");
        if (src.file_pattern.size() > 100 || src.file_pattern.find('/') != std::string::npos) {
            *why = "bad gamebanana source (file_pattern)";
            return std::nullopt;
        }
    } else {
        *why = "unknown source type";
        return std::nullopt;
    }
    if (s.contains("hosts")) {
        if (!s["hosts"].is_array()) {
            *why = "bad hosts (exact names only, no wildcards)";
            return std::nullopt;
        }
        for (const auto& h : s["hosts"]) {
            if (!h.is_string() || !HostNameOk(h.get<std::string>())) {
                *why = "bad hosts (exact names only, no wildcards)";
                return std::nullopt;
            }
            src.hosts.push_back(h.get<std::string>());
        }
    }
    return src;
}

} // namespace

// ---------------------------------------------------------------------------------------------
// Catalog

bool Entry::ServesTitle(u64 title_id) const {
    return std::find(title_ids.begin(), title_ids.end(), title_id) != title_ids.end();
}

const Entry* Catalog::Find(std::string_view id) const {
    for (const auto& p : packs) {
        if (p.id == id) {
            return &p;
        }
    }
    return nullptr;
}

std::string SanitizeFolderName(std::string_view name) {
    std::string out;
    for (const unsigned char c : name) {
        if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
            c == '>' || c == '|') {
            out += '_';
        } else {
            out += static_cast<char>(c);
        }
    }
    while (!out.empty() && (out.front() == ' ' || out.front() == '.')) {
        out.erase(out.begin());
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) {
        out.pop_back();
    }
    if (out.size() > 80) {
        out.resize(80);
    }
    return out.empty() ? "Pack" : out;
}

std::optional<Catalog> ParseCatalog(std::string_view json, std::string* error, std::vector<std::string>* warnings) {
    const auto warn = [&](const std::string& id, const std::string& why) {
        if (warnings != nullptr) {
            warnings->push_back(fmt::format("{}: {}", id.empty() ? "?" : id, why));
        }
    };
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(json);
    } catch (const std::exception& e) {
        if (error != nullptr) {
            *error = e.what();
        }
        return std::nullopt;
    }
    if (!j.is_object() || !j.contains("packs") || !j["packs"].is_array()) {
        if (error != nullptr) {
            *error = "Not a texture catalog";
        }
        return std::nullopt;
    }
    Catalog catalog;
    if (!Mods::ReadSchema(j, catalog.schema, error)) { // AzaharFrame harden
        return std::nullopt;
    }
    std::set<std::string> seen;
    for (const auto& p : j["packs"]) {
        Entry e;
        try {
            const auto str = [&](const nlohmann::json& o, const char* key) {
                return o.contains(key) && o[key].is_string() ? o[key].get<std::string>() : std::string{};
            };
            e.id = str(p, "id");
            if (!IdOk(e.id) || !seen.insert(e.id).second) {
                warn(e.id, "bad or repeated id");
                continue;
            }
            e.name = str(p, "name");
            if (e.name.empty()) {
                warn(e.id, "no name");
                continue;
            }
            e.title = str(p, "title");
            e.author = str(p, "author");
            e.author_url = str(p, "author_url");
            if (!e.author_url.empty() && e.author_url.rfind("https://", 0) != 0) {
                warn(e.id, "author_url is not https");
                continue;
            }
            e.licence = str(p, "licence");
            e.notes = str(p, "notes");
            // AzaharFrame zipinstall: the pack's last update; "verified" (AzaharFrame fixd: the Verified chip)
            if (const std::string updated = str(p, "updated"); !updated.empty()) {
                // AzaharFrame catalog3: "YYYY-MM" as well
                const auto date = ParseIsoDate(updated.size() == 7 ? updated + "-01" : updated);
                if (date && (date->size() == updated.size() || (updated.size() == 7 && date->compare(0, 7, updated) == 0))) {
                    e.updated = updated.size() == 7 ? updated : *date;
                } else {
                    warn(e.id, "bad updated date (ignored)");
                }
            }
            e.verified = p.contains("verified") && p["verified"].is_boolean() && p["verified"].get<bool>();
            // AzaharFrame fixes7: "recommended" is listed first (after "verified"); "aspect" the shape it is made for
            e.recommended =
                p.contains("recommended") && p["recommended"].is_boolean() && p["recommended"].get<bool>();
            if (p.contains("aspect")) {
                e.aspect = p["aspect"].is_string() ? Mods::NormalizeAspect(p["aspect"].get<std::string>()) : "";
                if (e.aspect.empty()) {
                    warn(e.id, "bad aspect (ignored)");
                }
            }
            bool ids_ok = p.contains("title_ids") && p["title_ids"].is_array() && !p["title_ids"].empty();
            if (ids_ok) {
                for (const auto& t : p["title_ids"]) {
                    const auto id = t.is_string() ? ParseTitleId(t.get<std::string>()) : std::nullopt;
                    if (!id) {
                        ids_ok = false;
                        break;
                    }
                    e.title_ids.push_back(*id);
                }
            }
            if (!ids_ok) {
                warn(e.id, "bad title_ids");
                continue;
            }
            e.size = p.value("size", 0ull);
            e.downloads = p.contains("downloads") && p["downloads"].is_number_unsigned()
                              ? p["downloads"].get<u64>()
                              : 0; // AzaharFrame catalog3
            e.sha256 = Lower(str(p, "sha256"));
            if (!e.sha256.empty() &&
                (e.sha256.size() != 64 || !std::all_of(e.sha256.begin(), e.sha256.end(),
                                                       [](unsigned char c) { return std::isxdigit(c); }))) {
                warn(e.id, "bad sha256");
                continue;
            }
            e.format = str(p, "format").empty() ? "auto" : str(p, "format");
            if (e.format != "auto" && e.format != "zip" && e.format != "7z" && e.format != "rar") {
                warn(e.id, "unknown format");
                continue;
            }
            const std::string layout = str(p, "layout").empty() ? "single" : str(p, "layout");
            if (layout != "single" && layout != "variants") {
                warn(e.id, "unknown layout");
                continue;
            }
            e.layout = layout == "variants" ? Layout::Variants : Layout::Single;
            e.folder = SanitizeFolderName(str(p, "folder").empty() ? e.name : str(p, "folder"));
            e.layer_on = str(p, "layer_on"); // AzaharFrame texlayers (core/custom_tex/layers.h)
            if (const auto c = p.find("customize"); c != p.end() && c->is_object()) {
                // AzaharFrame texparts: install hints for Customize (core/custom_tex/parts.h)
                const auto strings = [](const nlohmann::json& a) {
                    std::vector<std::string> out;
                    for (const auto& v : a.is_array() ? a : nlohmann::json::array()) {
                        if (v.is_string()) {
                            out.push_back(v.get<std::string>());
                        }
                    }
                    return out;
                };
                e.customize.choose_one = str(*c, "choose_one");
                e.customize.keep = strings(c->value("keep", nlohmann::json::array()));
                e.customize.off = strings(c->value("off", nlohmann::json::array()));
            }

            const bool parts_only = !p.contains("source") && p.contains("parts") && p["parts"].is_array() &&
                                    !p["parts"].empty() && p["parts"][0].is_object();
            if (!parts_only && (!p.contains("source") || !p["source"].is_object())) {
                warn(e.id, "no source");
                continue;
            }
            std::string why;
            auto primary = ParseSource(parts_only ? p["parts"][0] : p["source"], &why);
            if (!primary) {
                warn(e.id, why);
                continue;
            }
            e.source = std::move(*primary);
            if (p.contains("parts")) { // AzaharFrame catalog3: downloaded in order, joined, unpacked as one
                bool parts_ok = p["parts"].is_array() && !p["parts"].empty() && p["parts"].size() <= 40;
                for (const auto& part : parts_ok ? p["parts"] : nlohmann::json::array()) {
                    auto parsed = part.is_object() ? ParseSource(part, &why) : std::nullopt;
                    if (!parsed) {
                        parts_ok = false;
                        break;
                    }
                    e.parts.push_back(std::move(*parsed));
                }
                if (!parts_ok) {
                    warn(e.id, "bad parts: " + why);
                    continue;
                }
            }
            bool alternates_ok = true;
            if (p.contains("alternates")) {
                alternates_ok = p["alternates"].is_array() && p["alternates"].size() <= 4;
                for (const auto& alt : alternates_ok ? p["alternates"] : nlohmann::json::array()) {
                    auto parsed = alt.is_object() ? ParseSource(alt, &why) : std::nullopt;
                    if (!parsed) {
                        alternates_ok = false;
                        break;
                    }
                    e.alternates.push_back(std::move(*parsed));
                }
            }
            if (!alternates_ok) {
                warn(e.id, "bad alternates: " + why);
                continue;
            }
        } catch (const std::exception&) {
            warn(e.id, "unreadable entry");
            continue;
        }
        catalog.packs.push_back(std::move(e));
    }
    return catalog;
}

Catalog DefaultCatalog() {
    return ParseCatalog(DefaultCatalogJson()).value_or(Catalog{});
}

// ---------------------------------------------------------------------------------------------
// Pure parts

bool SplitUrl(const std::string& url, std::string& host, std::string& path) {
    constexpr std::string_view scheme = "https://";
    if (url.compare(0, scheme.size(), scheme) != 0) {
        return false;
    }
    const auto slash = url.find('/', scheme.size());
    host = url.substr(0, slash);
    path = slash == std::string::npos ? "/" : url.substr(slash);
    return host.size() > scheme.size() && host.find('@') == std::string::npos &&
           host.find(':', scheme.size()) == std::string::npos;
}

bool HostAllowed(const std::string& host, const std::vector<std::string>& extra) {
    static const char* allowed[] = {"https://github.com",
                                    "https://raw.githubusercontent.com", // AzaharFrame catalog3: raw files of a repository
                                    "https://objects.githubusercontent.com",
                                    "https://release-assets.githubusercontent.com",
                                    "https://codeload.github.com",
                                    "https://drive.google.com",
                                    "https://drive.usercontent.google.com"};
    for (const char* a : allowed) {
        if (host == a) {
            return true;
        }
    }
    for (const auto& e : extra) {
        if (host == "https://" + e) {
            return true;
        }
    }
    // AzaharFrame modcat2: GameBanana's download redirect and file hosts (files, filecache<N>)
    if (host == "https://gamebanana.com" || host == "https://files.gamebanana.com") {
        return true;
    }
    constexpr std::string_view cache = "https://filecache";
    constexpr std::string_view tail = ".gamebanana.com";
    if (host.size() > cache.size() + tail.size() && host.compare(0, cache.size(), cache) == 0 &&
        host.compare(host.size() - tail.size(), tail.size(), tail) == 0) {
        const std::string n = host.substr(cache.size(), host.size() - cache.size() - tail.size());
        return n.size() <= 4 && std::all_of(n.begin(), n.end(), [](char c) { return c >= '0' && c <= '9'; });
    }
    return false;
}

bool DriveIdOk(std::string_view id) {
    return id.size() >= 10 && id.size() <= 80 &&
           std::all_of(id.begin(), id.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_'; });
}

std::string DriveUrl(std::string_view file_id) {
    return fmt::format("https://drive.usercontent.google.com/download?id={}&export=download&confirm=t", file_id);
}

DrivePage ParseDrivePage(std::string_view html) {
    DrivePage page;
    // 1. The virus-scan form: <form id="download-form" action="https://drive.usercontent.google.com/download">
    const auto form = html.find("<form");
    for (auto f = form; f != std::string_view::npos; f = html.find("<form", f + 1)) {
        const auto tag_end = html.find('>', f);
        if (tag_end == std::string_view::npos) {
            break;
        }
        const std::string action = Attr(html.substr(f, tag_end - f), "action");
        const auto form_end = html.find("</form>", tag_end);
        if (action.empty() || !Contains(action, "/download")) {
            continue;
        }
        std::string query;
        const auto body = html.substr(tag_end, form_end == std::string_view::npos ? std::string_view::npos : form_end - tag_end);
        for (auto i = body.find("<input"); i != std::string_view::npos; i = body.find("<input", i + 1)) {
            const auto ie = body.find('>', i);
            if (ie == std::string_view::npos) {
                break;
            }
            const auto input = body.substr(i, ie - i);
            const std::string name = Attr(input, "name");
            if (name.empty() || (Attr(input, "type") != "hidden" && !Attr(input, "type").empty())) {
                continue;
            }
            query += (query.empty() ? "" : "&") + UrlEncode(name) + "=" + UrlEncode(Attr(input, "value"));
        }
        std::string url = action;
        if (url.front() == '/') {
            url = "https://drive.usercontent.google.com" + url;
        }
        std::string host, path;
        if (!SplitUrl(url, host, path) || !HostAllowed(host) || query.empty() || url.find('?') != std::string::npos) {
            continue;
        }
        page.kind = DrivePage::Kind::Confirm;
        page.url = url + "?" + query;
        return page;
    }
    // 2. Quota, sign-in wall, missing file.
    if (ContainsNoCase(html, "too many users have viewed or downloaded") || ContainsNoCase(html, "download quota") ||
        ContainsNoCase(html, "quota exceeded") || ContainsNoCase(html, "can't view or download this file at this time") ||
        ContainsNoCase(html, "can&#39;t view or download this file at this time")) {
        page.kind = DrivePage::Kind::Quota;
        page.error = "Google Drive: too many downloads of this file today, try again later";
        return page;
    }
    if (ContainsNoCase(html, "you need access") || ContainsNoCase(html, "request access") ||
        ContainsNoCase(html, "accounts.google.com/servicelogin") || ContainsNoCase(html, "sign in to continue")) {
        page.kind = DrivePage::Kind::NoAccess;
        page.error = "Google Drive: the file is not shared publicly";
        return page;
    }
    if (ContainsNoCase(html, "does not exist") || ContainsNoCase(html, "file not found") ||
        ContainsNoCase(html, "was not found")) {
        page.kind = DrivePage::Kind::NotFound;
        page.error = "Google Drive: file not found";
        return page;
    }
    page.error = "Google Drive sent a web page instead of the file";
    return page;
}

std::vector<DriveItem> ParseDriveFolder(std::string_view html) {
    std::vector<DriveItem> out;
    constexpr std::string_view open = "id=\"entry-";
    for (auto p = html.find(open); p != std::string_view::npos;) {
        const auto next = html.find(open, p + open.size());
        const auto chunk = html.substr(p, next == std::string_view::npos ? std::string_view::npos : next - p);
        p = next;
        DriveItem item;
        const auto id_end = chunk.find('"', open.size());
        if (id_end == std::string_view::npos) {
            continue;
        }
        item.id = std::string(chunk.substr(open.size(), id_end - open.size()));
        const auto href = chunk.find("href=\"");
        if (href != std::string_view::npos) {
            const auto end = chunk.find('"', href + 6);
            const auto url = chunk.substr(href + 6, end == std::string_view::npos ? 0 : end - href - 6);
            item.is_folder = Contains(url, "/folders/");
        }
        constexpr std::string_view title = "class=\"flip-entry-title\">";
        const auto t = chunk.find(title);
        if (t == std::string_view::npos) {
            continue;
        }
        const auto t_end = chunk.find("</div>", t);
        item.name = HtmlUnescape(std::string(chunk.substr(t + title.size(), t_end == std::string_view::npos ? 0 : t_end - t - title.size())));
        // AzaharFrame zipinstall: <div class="flip-entry-last-modified"><div>Sep 4</div></div>
        constexpr std::string_view modified = "class=\"flip-entry-last-modified\"><div>";
        if (const auto m = chunk.find(modified); m != std::string_view::npos) {
            const auto m_end = chunk.find("</div>", m + modified.size());
            if (m_end != std::string_view::npos && m_end - m - modified.size() <= 32) {
                item.modified = HtmlUnescape(std::string(chunk.substr(m + modified.size(), m_end - m - modified.size())));
            }
        }
        if (DriveIdOk(item.id) && !item.name.empty()) {
            out.push_back(std::move(item));
        }
    }
    return out;
}

std::optional<DriveItem> PickDriveFile(const DriveLister& list, const std::string& folder_id,
                                       const std::string& pattern, std::string* error, int max_depth,
                                       int max_listings) {
    std::vector<std::pair<std::string, int>> queue{{folder_id, 0}};
    int listings = 0;
    bool root_read = false;
    for (std::size_t i = 0; i < queue.size() && listings < max_listings; ++i) {
        const auto [id, depth] = queue[i];
        ++listings;
        auto items = list(id);
        if (!items) {
            continue;
        }
        root_read = true;
        std::sort(items->begin(), items->end(), [](const DriveItem& a, const DriveItem& b) { return a.name < b.name; });
        for (const auto& item : *items) {
            if (!item.is_folder && Mods::GlobMatch(pattern, item.name)) {
                return item;
            }
        }
        if (depth < max_depth) {
            for (const auto& item : *items) {
                if (item.is_folder) {
                    queue.emplace_back(item.id, depth + 1);
                }
            }
        }
    }
    if (error != nullptr) {
        *error = root_read ? fmt::format("Google Drive: no file named \"{}\" in the folder", pattern)
                           : "Google Drive: the folder could not be read (is it shared publicly?)";
    }
    return std::nullopt;
}

std::vector<PackFolder> FindPackFolders(const std::vector<std::string>& files, Layout layout) {
    std::set<std::string> tex_dirs;
    std::set<std::string> json_dirs;
    for (const auto& f : files) {
        const auto parts = SplitPath(f);
        if (std::any_of(parts.begin(), parts.end(), [](const std::string& p) {
                return p == "__MACOSX" || p.rfind("._", 0) == 0;
            })) {
            continue;
        }
        const std::string base = BaseOf(f);
        if (IsTextureFile(base)) {
            tex_dirs.insert(DirOf(f));
        } else if (Lower(base) == "pack.json") {
            json_dirs.insert(DirOf(f));
        }
    }
    if (tex_dirs.empty()) {
        return {};
    }
    // lowest common parent of the texture folders
    std::vector<std::string> common = SplitPath(*tex_dirs.begin());
    for (const auto& d : tex_dirs) {
        const auto parts = SplitPath(d);
        std::size_t n = 0;
        while (n < common.size() && n < parts.size() && common[n] == parts[n]) {
            ++n;
        }
        common.resize(n);
    }
    std::string lca;
    for (const auto& c : common) {
        lca = JoinPath(lca, c);
    }
    (void)layout; // AzaharFrame texparts: variants install as one pack with parts
    std::string root = lca;
    std::size_t best = std::string::npos;
    for (const auto& d : json_dirs) {
        const bool covers = std::all_of(tex_dirs.begin(), tex_dirs.end(),
                                        [&](const std::string& t) { return IsAncestorOrSelf(d, t); });
        if (covers && (best == std::string::npos || d.size() > best)) {
            best = d.size();
            root = d;
        }
    }
    return {{root, ""}};
}

u64 RequiredSpace(u64 archive_size, u64 already_downloaded) {
    constexpr u64 margin = 256ull * 1024 * 1024;
    const u64 left = archive_size > already_downloaded ? archive_size - already_downloaded : 0;
    return left + archive_size + margin; // the rest of the download, plus the unpacked copy, plus room
}

// AzaharFrame zipinstall: dates

namespace {

constexpr std::array<const char*, 12> kMonths{"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                              "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

bool ValidDate(int y, int m, int d) {
    if (y < 2000 || y > 2099 || m < 1 || m > 12 || d < 1) {
        return false;
    }
    static constexpr std::array<int, 12> days{31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return d <= (m == 2 && !leap ? 28 : days[static_cast<std::size_t>(m - 1)]);
}

std::optional<std::string> MakeDate(int y, int m, int d) {
    if (!ValidDate(y, m, d)) {
        return std::nullopt;
    }
    return fmt::format("{:04}-{:02}-{:02}", y, m, d);
}

/// Digits of `s` from `at` (at most `max`); -1 when there are none.
int Digits(std::string_view s, std::size_t& at, std::size_t max) {
    int v = 0;
    std::size_t n = 0;
    while (at < s.size() && n < max && std::isdigit(static_cast<unsigned char>(s[at]))) {
        v = v * 10 + (s[at] - '0');
        ++at;
        ++n;
    }
    return n == 0 ? -1 : v;
}

} // namespace

std::optional<std::string> ParseIsoDate(std::string_view t) {
    if (t.size() < 10 || t[4] != '-' || t[7] != '-' || (t.size() > 10 && t[10] != 'T' && t[10] != ' ')) {
        return std::nullopt;
    }
    std::size_t at = 0;
    const int y = Digits(t, at, 4);
    if (at != 4) {
        return std::nullopt;
    }
    at = 5;
    const int m = Digits(t, at, 2);
    if (at != 7) {
        return std::nullopt;
    }
    at = 8;
    const int d = Digits(t, at, 2);
    if (at != 10) {
        return std::nullopt;
    }
    return MakeDate(y, m, d);
}

std::optional<std::string> ParseDriveDate(std::string_view raw, const std::string& today) {
    const auto now = ParseIsoDate(today);
    if (!now) {
        return std::nullopt;
    }
    std::string_view t = raw;
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.front()))) {
        t.remove_prefix(1);
    }
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) {
        t.remove_suffix(1);
    }
    if (t.empty()) {
        return std::nullopt;
    }
    const int year = std::stoi(now->substr(0, 4));
    // "Sep 4": this year
    for (std::size_t i = 0; i < kMonths.size(); i++) {
        if (t.size() > 4 && t.compare(0, 3, kMonths[i]) == 0 && t[3] == ' ') {
            std::size_t at = 4;
            const int d = Digits(t, at, 2);
            if (at != t.size()) {
                return std::nullopt;
            }
            return MakeDate(year, static_cast<int>(i) + 1, d);
        }
    }
    // "3/10/25", "3/10/2025": month first
    if (t.find('/') != std::string_view::npos) {
        std::size_t at = 0;
        const int m = Digits(t, at, 2);
        if (m < 0 || at >= t.size() || t[at] != '/') {
            return std::nullopt;
        }
        ++at;
        const int d = Digits(t, at, 2);
        if (d < 0 || at >= t.size() || t[at] != '/') {
            return std::nullopt;
        }
        ++at;
        const std::size_t y0 = at;
        int y = Digits(t, at, 4);
        if (y < 0 || at != t.size() || (at - y0 != 2 && at - y0 != 4)) {
            return std::nullopt;
        }
        if (at - y0 == 2) {
            y += 2000;
        }
        return MakeDate(y, m, d);
    }
    // "3:14 PM": today
    if (t.find(':') != std::string_view::npos) {
        std::size_t at = 0;
        const int h = Digits(t, at, 2);
        if (h >= 0 && at < t.size() && t[at] == ':') {
            return now;
        }
    }
    return std::nullopt;
}

std::string UpdatedText(const std::string& iso_in) {
    std::string iso = iso_in;
    if (iso.size() == 7) { // AzaharFrame catalog3: "YYYY-MM"
        iso += "-01";
    }
    const auto d = ParseIsoDate(iso);
    if (!d) {
        return {};
    }
    const int m = std::stoi(d->substr(5, 2));
    return fmt::format("Updated {} {}", kMonths[static_cast<std::size_t>(m - 1)], d->substr(0, 4));
}

std::string TodayIso() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#if defined(_WIN32) // AzaharVR
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    return fmt::format("{:04}-{:02}-{:02}", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
}

std::string SizeText(u64 bytes) {
    if (bytes == 0) {
        return {};
    }
    constexpr double mb = 1024.0 * 1024.0;
    if (bytes < 1024ull * 1024 * 1024) {
        return fmt::format("{} MB", std::max<u64>(1, static_cast<u64>(bytes / mb + 0.5)));
    }
    return fmt::format("{:.1f} GB", static_cast<double>(bytes) / (1024.0 * mb));
}

std::string FreeSpaceError(u64 required, u64 available) {
    if (required <= available) {
        return {};
    }
    return fmt::format("Not enough free space: {} needed, {} free", SizeText(required),
                       available == 0 ? "0 MB" : SizeText(available));
}

std::optional<u64> FreeSpace(const std::string& dir) {
    std::error_code ec;
    fs::path p = dir;
    while (!p.empty() && !fs::exists(p, ec)) {
        p = p.parent_path();
    }
    if (p.empty()) {
        return std::nullopt;
    }
    const auto info = fs::space(p, ec);
    if (ec) {
        return std::nullopt;
    }
    return static_cast<u64>(info.available);
}

// ---------------------------------------------------------------------------------------------
// Installing a finished archive

namespace {

std::string PacksRoot(const std::string& load_dir, u64 title_id) {
    return (Common::FS::PackRoot(load_dir) / "texture-packs" / CustomTex::TitleFolder(title_id)).string();
}

bool HasMarker(const fs::path& folder, std::string* id = nullptr) {
    std::ifstream in(folder / kMarker);
    if (!in) {
        return false;
    }
    try {
        const auto j = nlohmann::json::parse(in);
        if (id != nullptr) {
            *id = j.value("id", "");
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

/// AzaharFrame zipinstall: the "updated" date in a pack folder's marker ("" none).
std::string MarkerUpdated(const fs::path& folder) {
    std::ifstream in(folder / kMarker);
    if (!in) {
        return {};
    }
    try {
        const auto j = nlohmann::json::parse(in);
        return ParseIsoDate(j.value("updated", "")).value_or("");
    } catch (const std::exception&) {
        return {};
    }
}

} // namespace

std::string MarkerAspect(const std::string& folder) { // AzaharFrame fixes7
    std::ifstream in(fs::path(folder) / kMarker);
    if (!in) {
        return {};
    }
    try {
        const auto j = nlohmann::json::parse(in);
        const auto it = j.find("aspect");
        return it != j.end() && it->is_string() ? Mods::NormalizeAspect(it->get<std::string>()) : std::string{};
    } catch (const std::exception&) {
        return {};
    }
}

std::string UnpackArchive(const std::string& archive_path, const std::string& work_dir,
                          const std::atomic_bool* cancel, std::string* root_out,
                          const std::string& tool_override, std::uint64_t max_total,
                          std::atomic_int* percent) {
    std::string head(16, '\0');
    {
        std::ifstream in(archive_path, std::ios::binary);
        if (!in) {
            return "Cannot read the downloaded file";
        }
        in.read(head.data(), static_cast<std::streamsize>(head.size()));
        head.resize(static_cast<std::size_t>(in.gcount()));
    }
    const auto kind = Mods::DetectArchive(head);
    if (kind == Mods::ArchiveKind::Unknown) {
        return "The download is not a zip, 7z or rar archive";
    }
    const fs::path work = work_dir;
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work, ec);
    if (ec) {
        return "Cannot make a work folder";
    }

    std::string error;
    const std::string tool = tool_override.empty() ? Mods::FindBsdtar() : tool_override;
    const auto archive_size = fs::file_size(archive_path, ec);
    if (kind == Mods::ArchiveKind::Zip && tool.empty() && !ec && archive_size <= 256ull * 1024 * 1024) {
        // No bsdtar: the built-in reader takes a small zip.
        std::ifstream in(archive_path, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto r = Mods::ExtractZip(
            bytes, static_cast<std::size_t>(std::min<std::uint64_t>(max_total, 256ull * 1024 * 1024)));
        if (!r.error.empty()) {
            return r.error;
        }
        for (const auto& f : r.files) {
            const fs::path dst = work / f.path;
            fs::create_directories(dst.parent_path(), ec);
            std::ofstream out(dst, std::ios::binary | std::ios::trunc);
            out.write(f.data.data(), static_cast<std::streamsize>(f.data.size()));
            if (!out) {
                return "Not enough free space to unpack";
            }
        }
    } else {
        error = Mods::ExtractFileToDir(archive_path, kind, (work / "out").string(), max_total, 7200, cancel,
                                       tool_override, percent);
        if (!error.empty()) {
            return error;
        }
    }
    if (root_out != nullptr) {
        *root_out = (fs::exists(work / "out") ? work / "out" : work).string();
    }
    return {};
}

std::vector<std::string> ListFiles(const std::string& root) {
    std::vector<std::string> files;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) && !it->is_symlink(ec)) {
            files.push_back(it->path().lexically_relative(root).generic_string());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

bool IsTextureFileName(std::string_view base) {
    return IsTextureFile(std::string(base));
}

std::optional<std::string> MarkerId(const std::string& folder) {
    std::string id;
    if (!HasMarker(folder, &id)) {
        return std::nullopt;
    }
    return id;
}

bool WriteMarker(const std::string& folder, const std::string& id, const std::string& source,
                 const std::string& updated, const std::string& aspect) {
    return WriteMarker(folder, Marker{id, source, updated, aspect});
}

bool WriteMarker(const std::string& folder, const Marker& marker) {
    nlohmann::json m;
    m["id"] = marker.id;
    m["source"] = marker.source;
    const auto add = [&m](const char* key, const std::string& value) {
        if (!value.empty()) {
            m[key] = value;
        }
    };
    add("updated", marker.updated);
    add("aspect", marker.aspect); // AzaharFrame fixes7
    add("catalog_updated", marker.catalog_updated);
    add("sha256", marker.sha256);
    add("file_id", marker.file_id);
    if (marker.size > 0) {
        m["size"] = marker.size;
    }
    return Common::WriteFileAtomic((fs::path(folder) / kMarker).string(), m.dump()); // AzaharFrame harden
}

std::optional<Marker> ReadMarker(const std::string& folder) {
    std::ifstream in(fs::path(folder) / kMarker);
    if (!in) {
        return std::nullopt;
    }
    const auto j = nlohmann::json::parse(in, nullptr, false);
    if (!j.is_object()) {
        return std::nullopt;
    }
    const auto get = [&j](const char* key) {
        const auto it = j.find(key);
        return it != j.end() && it->is_string() ? it->get<std::string>() : std::string{};
    };
    Marker m;
    m.id = get("id");
    m.source = get("source");
    m.updated = get("updated");
    m.aspect = get("aspect");
    m.catalog_updated = get("catalog_updated");
    m.sha256 = Lower(get("sha256"));
    m.file_id = get("file_id");
    if (const auto it = j.find("size"); it != j.end() && it->is_number_unsigned()) {
        m.size = it->get<u64>();
    }
    return m;
}

std::string SourceName(Source::Type type) {
    switch (type) {
    case Source::Type::GithubRelease:
        return "github";
    case Source::Type::Gdrive:
        return "gdrive";
    case Source::Type::GdriveFolder:
        return "gdrive_folder";
    case Source::Type::Gamebanana:
        return "gamebanana";
    default:
        return "https";
    }
}

Marker MarkerFor(const Entry& entry) {
    Marker m;
    m.id = entry.id;
    m.source = SourceName(entry.source.type);
    m.updated = entry.live_updated.empty() ? entry.updated : entry.live_updated;
    m.aspect = entry.aspect;
    m.catalog_updated = entry.updated;
    m.sha256 = entry.sha256;
    m.file_id = entry.source.file_id;
    m.size = entry.size;
    return m;
}

std::string InstallArchive(const std::string& archive_path, const Entry& entry, u64 title_id,
                           const std::string& load_dir, const std::atomic_bool* cancel,
                           std::vector<std::string>* installed, const std::string& tool_override,
                           const std::string& update_folder, std::atomic_int* percent) {
    // AzaharFrame zipinstall: the unpack step is UnpackArchive (Install from Zip shares it).
    const fs::path work = Common::FS::PackRoot(load_dir) / "texture-downloads" / (entry.id + ".x");
    struct Cleanup {
        fs::path p;
        ~Cleanup() {
            std::error_code e;
            fs::remove_all(p, e);
        }
    } cleanup{work};
    std::string unpacked;
    if (std::string error = UnpackArchive(archive_path, work.string(), cancel, &unpacked, tool_override,
                                          64ull << 30, percent);
        !error.empty()) {
        return error;
    }
    const fs::path out_root = unpacked;
    std::error_code ec;
    const std::vector<std::string> files = ListFiles(unpacked);
    const auto folders = FindPackFolders(files, entry.layout);
    if (folders.empty()) {
        return "No textures found in the download";
    }
    const fs::path root = PacksRoot(load_dir, title_id);
    fs::create_directories(root, ec);
    if (ec) {
        return "Cannot make the pack library folder";
    }
    const bool staged = !update_folder.empty();
    if (staged && folders.size() != 1) {
        return "The download is more than one pack";
    }
    std::vector<std::string> made;
    for (const auto& pf : folders) {
        const std::string base = pf.name.empty() ? entry.folder : entry.folder + " - " + pf.name;
        const std::string name = SanitizeFolderName(base);
        fs::path dst = root / name;
        std::string other_id;
        if (staged) {
            // Beside the old one; what an update that did not finish left there goes
            dst = Update::StagedPath((root / update_folder).string());
            fs::remove_all(dst, ec);
            if (cancel != nullptr && cancel->load()) {
                return "Cancelled";
            }
        } else if (fs::exists(dst, ec)) {
            if (HasMarker(dst, &other_id) && other_id == entry.id) {
                fs::remove_all(dst, ec); // downloaded again: replace our own copy
            } else {
                for (int n = 2; fs::exists(dst, ec) && n < 100; ++n) {
                    dst = root / fmt::format("{} ({})", name, n);
                }
            }
        }
        const fs::path src = pf.dir.empty() ? out_root : out_root / pf.dir;
        if (staged) {
            // An archive's dates can be older than an optimized copy of the version before, which
            // then looks up to date to the converter
            for (const std::string& f : ListFiles(src.string())) {
                fs::last_write_time(src / f, fs::file_time_type::clock::now(), ec);
            }
        }
        fs::rename(src, dst, ec);
        if (ec) {
            return "Cannot move the pack into the library";
        }
        if (!fs::exists(dst / "pack.json", ec)) {
            nlohmann::json pj;
            pj["name"] = pf.name.empty() ? entry.name : entry.name + " - " + pf.name;
            pj["author"] = entry.author;
            Common::WriteFileAtomic((dst / "pack.json").string(), pj.dump(2)); // AzaharFrame harden
        }
        if (!entry.customize.Empty()) {
            Parts::WriteHints(dst.string(), entry.customize); // AzaharFrame texparts
        }
        // Last: a folder with its marker is complete (update.h)
        if (!WriteMarker(dst.string(), MarkerFor(entry)) && staged) {
            return "Cannot move the pack into the library";
        }
        made.push_back(staged ? update_folder : dst.filename().string());
        if (pf.dir.empty()) {
            break; // the whole extraction folder moved
        }
    }
    if (installed != nullptr) {
        *installed = made;
    }
    return {};
}

// ---------------------------------------------------------------------------------------------
// Transfer

// AzaharFrame fixes7: Step, StepIo and GetStep are in download.h (the Cancel tests call GetStep)

Step GetStep(const std::string& host, const std::string& path, const StepIo& io) {
    Step step;
    const char* ca = CaBundle();
    if (ca == nullptr) {
        step.error = "No certificate store found";
        return step;
    }
    FILE* file = nullptr;
    try {
        httplib::Client client(host);
        client.set_write_timeout(30);
        client.set_follow_location(false);
        client.set_ca_cert_path(ca);
        client.enable_server_certificate_verification(true);
        client.set_url_encode(false); // AzaharFrame emerald: common/request_path.h
        // AzaharFrame fixes7: a 10 s connect, a 30 s stall, the lookup and the socket stopped by Cancel
        if (const std::string why = Mods::Transfer::Prepare(client, host, io.stopper); !why.empty()) {
            if (why == "Cancelled") {
                step.cancelled = true;
            } else {
                step.error = why;
            }
            return step;
        }
        httplib::Headers headers{{"Accept-Encoding", "identity"}};
        if (io.resume_from > 0) {
            headers.emplace("Range", fmt::format("bytes={}-", io.resume_from));
        }
        bool refused = false;
        const auto res = client.Get(
            Common::RequestPath(path), headers,
            [&](const httplib::Response& r) {
                step.status = r.status;
                step.location = r.get_header_value("Location");
                step.retry_after = r.get_header_value("Retry-After"); // AzaharFrame fixes7
                const std::string type = Lower(r.get_header_value("Content-Type"));
                const bool html = type.rfind("text/html", 0) == 0;
                if ((r.status == 200 || r.status == 206) && !html) {
                    u64 start = 0;
                    std::optional<u64> total;
                    if (r.status == 206) {
                        // Content-Range: bytes a-b/total
                        unsigned long long a = 0, b = 0, t = 0;
                        const std::string cr = r.get_header_value("Content-Range");
                        if (std::sscanf(cr.c_str(), "bytes %llu-%llu/%llu", &a, &b, &t) >= 2) {
                            start = a;
                            if (std::sscanf(cr.c_str(), "bytes %llu-%llu/%llu", &a, &b, &t) == 3) {
                                total = t;
                            }
                        } else {
                            start = io.resume_from;
                        }
                        if (start != io.resume_from) {
                            step.error = "The host answered a different range";
                            return false;
                        }
                    } else if (const auto cl = r.get_header_value("Content-Length"); !cl.empty()) {
                        total = std::strtoull(cl.c_str(), nullptr, 10);
                    }
                    step.start = start;
                    step.total = total;
                    if (total) {
                        io.total->store(*total);
                        if (io.check_space) {
                            const auto problem = io.check_space(*total, start);
                            if (!problem.empty()) {
                                step.error = problem;
                                refused = true;
                                return false;
                            }
                        }
                    }
                    file = std::fopen(io.part_path.c_str(), start > 0 ? "ab" : "wb");
                    if (file == nullptr) {
                        step.error = "Cannot write the download file";
                        return false;
                    }
                    step.is_file = true;
                    io.done->store(start);
                    if (io.receiving != nullptr) {
                        io.receiving->store(true); // AzaharFrame fixes7: Preparing ends, the percent shows
                    }
                }
                return true;
            },
            [&](const char* data, std::size_t len) {
                if (io.cancel != nullptr && io.cancel->load()) {
                    step.cancelled = true;
                    return false;
                }
                if (step.is_file) {
                    if (std::fwrite(data, 1, len, file) != len) {
                        step.error = "Not enough free space (or the disk is read-only)";
                        return false;
                    }
                    io.done->fetch_add(len);
                } else if (step.html.size() < 512 * 1024) {
                    step.html.append(data, std::min<std::size_t>(len, 512 * 1024 - step.html.size()));
                }
                return true;
            });
        Mods::Transfer::Finish(io.stopper);
        if (file != nullptr) {
            std::fclose(file);
            file = nullptr;
        }
        if (!res && io.cancel != nullptr && io.cancel->load()) {
            step.cancelled = true; // AzaharFrame fixes7: the socket was shut down by Cancel
        }
        if (!res && step.error.empty() && !step.cancelled) {
            step.error = httplib::to_string(res.error());
        } else if (!res && refused) {
            // step.error already set
        }
    } catch (const std::exception& e) {
        Mods::Transfer::Finish(io.stopper);
        if (file != nullptr) {
            std::fclose(file);
        }
        step.error = e.what();
    }
    return step;
}

namespace {

std::string HexSha256(const std::string& path, const std::atomic_bool* cancel, bool* cancelled) {
    std::ifstream in(path, std::ios::binary);
    CryptoPP::SHA256 hash;
    std::vector<char> buf(1 << 20);
    while (in) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const auto n = in.gcount();
        if (n > 0) {
            hash.Update(reinterpret_cast<const CryptoPP::byte*>(buf.data()), static_cast<std::size_t>(n));
        }
        if (cancel != nullptr && cancel->load()) {
            *cancelled = true;
            return {};
        }
    }
    CryptoPP::byte digest[CryptoPP::SHA256::DIGESTSIZE];
    hash.Final(digest);
    static const char* hex = "0123456789abcdef";
    std::string out;
    for (const auto b : digest) {
        out += hex[b >> 4];
        out += hex[b & 15];
    }
    return out;
}

} // namespace

namespace {

std::string TextSha256(const std::string& text) {
    CryptoPP::SHA256 hash;
    hash.Update(reinterpret_cast<const CryptoPP::byte*>(text.data()), text.size());
    CryptoPP::byte digest[CryptoPP::SHA256::DIGESTSIZE];
    hash.Final(digest);
    std::string out;
    for (const auto b : digest) {
        out += fmt::format("{:02x}", b);
    }
    return out;
}

fs::path KeptPath(const std::string& load_dir) {
    return Common::FS::PackRoot(load_dir) / "texture-packs" / ".azaharvr-list.json";
}

} // namespace

void KeepList(const std::string& load_dir, const std::string& list, const std::string& built_in) {
    std::error_code ec;
    fs::create_directories(KeptPath(load_dir).parent_path(), ec);
    nlohmann::json j;
    j["built_in"] = TextSha256(built_in);
    j["sha256"] = TextSha256(list);
    j["list"] = list;
    Common::WriteFileAtomic(KeptPath(load_dir).string(),
                            j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
}

std::optional<Catalog> KeptList(const std::string& load_dir, const std::string& built_in) {
    std::error_code ec;
    const auto size = fs::file_size(KeptPath(load_dir), ec);
    if (ec || size > 2 * kMaxCatalogBytes) {
        return std::nullopt;
    }
    std::ifstream in(KeptPath(load_dir), std::ios::binary);
    const auto j = nlohmann::json::parse(in, nullptr, false);
    const auto get = [&j](const char* key) {
        const auto it = j.is_object() ? j.find(key) : j.end();
        return j.is_object() && it != j.end() && it->is_string() ? it->get<std::string>()
                                                                : std::string{};
    };
    const std::string list = get("list");
    if (list.empty() || get("built_in") != TextSha256(built_in) || get("sha256") != TextSha256(list)) {
        return std::nullopt;
    }
    auto catalog = ParseCatalog(list);
    return catalog && !catalog->packs.empty() ? std::move(catalog) : std::nullopt;
}

// ---------------------------------------------------------------------------------------------
// Downloader

Downloader::Downloader(std::string load_dir, Catalog catalog) : load_dir_(std::move(load_dir)), catalog_(std::move(catalog)) {
    if (load_dir_.empty()) {
        load_dir_ = FileUtil::GetUserPath(FileUtil::UserPath::LoadDir);
    }
}

Downloader::~Downloader() {
    // AzaharFrame fixes7: quitting mid-download: the socket is shut down, so this joins at once;
    // the part file stays for Resume
    stopper_.Stop();
    refresh_stopper_.Stop();
    if (worker_.joinable()) {
        worker_.join();
    }
    if (refresher_.joinable()) {
        refresher_.join();
    }
}

namespace {
std::mutex g_latest_mutex; // AzaharFrame fixes7: LatestCatalog
std::optional<Catalog> g_latest;
} // namespace

Catalog LatestCatalog() {
    std::lock_guard lock{g_latest_mutex};
    return g_latest ? *g_latest : DefaultCatalog();
}

void Downloader::SetCatalog(Catalog catalog) {
    {
        std::lock_guard lock{g_latest_mutex};
        g_latest = catalog;
    }
    std::lock_guard lock{mutex_};
    catalog_ = std::move(catalog);
}

void Downloader::RefreshCatalogAsync() {
    std::lock_guard lock{mutex_};
    if (refreshing_ || catalog_too_new_) { // AzaharFrame harden: a newer format is not asked for again
        return;
    }
    refreshing_ = true;
    if (refresher_.joinable()) {
        refresher_.join();
    }
    refresher_ = std::thread([this] {
        // AzaharFrame harden: 8 MB (textures.json is about 70 KB); past it the fetch fails, it is not cut
        const auto r = Cheats::Online::HttpsGetRaw(
            "https://raw.githubusercontent.com", fmt::format("/{}/main/{}", kOwnerRepo, kCatalogPath), kMaxCatalogBytes,
            &refresh_stopper_);
        ApplyFetchedCatalog(r.status, r.error, r.body);
        std::lock_guard lock{mutex_};
        refreshing_ = false;
    });
}

// AzaharFrame harden: what a catalog fetch did. Every failure keeps the current list (the compiled-in copy or
// the last good fetch) and says so in the log; a catalog from a newer format puts the compiled-in copy back,
// and it is not asked for again this run.
void Downloader::ApplyFetchedCatalog(int status, const std::string& fetch_error, const std::string& body) {
    if (status != 200 || !fetch_error.empty()) {
        LOG_WARNING(Frontend, "Textures: catalog kept as it was: {}",
                    !fetch_error.empty() ? fetch_error : fmt::format("Server returned {}", status));
        return;
    }
    std::string error;
    auto parsed = ParseCatalog(body, &error);
    if (!parsed && Mods::SchemaTooNew(error)) {
        LOG_WARNING(Frontend, "Textures: {}; using the list built into this version", error);
        std::lock_guard lock{mutex_};
        catalog_ = DefaultCatalog();
        catalog_too_new_ = true;
        return;
    }
    if (parsed && !parsed->packs.empty()) {
        SetCatalog(std::move(*parsed));
    } else {
        LOG_WARNING(Frontend, "Textures: catalog kept as it was: {}", error.empty() ? "no packs in it" : error);
    }
}

std::vector<PackInfo> Downloader::ListForTitle(u64 title_id, const Mods::Compat::Game* game) const {
    std::vector<Entry> entries;
    std::vector<Mods::Compat::Verdict> verdicts; // AzaharFrame compat
    {
        std::lock_guard lock{mutex_};
        Mods::Compat::Families families;
        for (const auto& e : catalog_.packs) {
            families.Add(e.title, e.title_ids);
        }
        for (const auto& e : catalog_.packs) {
            if (game) {
                auto v = Mods::Compat::Judge({e.title_ids, {}, {}}, *game, families);
                if (v.shown) {
                    entries.push_back(e);
                    verdicts.push_back(std::move(v));
                }
            } else if (e.ServesTitle(title_id)) {
                entries.push_back(e);
                verdicts.emplace_back();
            }
        }
    }
    std::vector<PackInfo> out;
    std::error_code ec;
    for (std::size_t n = 0; n < entries.size(); n++) {
        const Entry& e = entries[n];
        PackInfo info;
        info.compat = verdicts[n];
        info.id = e.id;
        info.name = e.name;
        info.author = e.author;
        info.author_url = e.author_url;
        info.licence = e.licence;
        info.notes = e.notes;
        info.size = e.size;
        info.size_text = SizeText(e.size);
        info.partial = fs::exists(Common::FS::PackRoot(load_dir_) / "texture-downloads" / (e.id + ".part"), ec);
        if (info.partial) { // AzaharFrame fixes7: Resume says how much is there
            const auto size = fs::file_size(Common::FS::PackRoot(load_dir_) / "texture-downloads" / (e.id + ".part"), ec);
            info.partial_bytes = ec ? 0 : static_cast<u64>(size);
            info.partial = info.partial_bytes > 0;
        }
        info.verified = e.verified;
        info.recommended = e.recommended;
        info.updated = e.updated;
        info.downloads = e.downloads; // AzaharFrame catalog3
        {
            std::lock_guard lock{mutex_};
            info.unscanned = unscanned_ids_.count(e.id) != 0;
        }
        std::string installed_date; // AzaharFrame zipinstall: the date the source had at download
        std::vector<Marker> markers;
        for (fs::directory_iterator it(PacksRoot(load_dir_, title_id), ec), end; !ec && it != end; it.increment(ec)) {
            std::string id;
            const std::string name = it->path().filename().string();
            if (name.starts_with('.')) {
                // not a pack: an update that waits is one of them (update.h)
                const auto m = Update::IsStagedName(name) ? ReadMarker(it->path().string()) : std::nullopt;
                if (m && m->id == e.id) {
                    info.staged = true;
                    markers.push_back(*m);
                }
                continue;
            }
            if (it->is_directory(ec) && HasMarker(it->path(), &id) && id == e.id) {
                info.installed = true;
                info.folders.push_back(name);
                const std::string date = MarkerUpdated(it->path());
                installed_date = std::max(installed_date, date);
                if (const auto m = ReadMarker(it->path().string())) {
                    markers.push_back(*m);
                }
            }
        }
        if (info.installed && Update::NewerThanAll(markers, e)) {
            Paths paths;
            paths.load_dir = load_dir_;
            info.update = !Update::TargetFolder(paths, title_id, e.id).empty();
        }
        if (!installed_date.empty() && !info.update) {
            info.updated = installed_date;
        }
        std::sort(info.folders.begin(), info.folders.end());
        out.push_back(std::move(info));
    }
    std::stable_sort(out.begin(), out.end(), ListedBefore); // AzaharFrame fixd
    return out;
}

// AzaharFrame compat: the packs for the game's own version first, then the most downloaded
// (unknown counts last), then by name. AzaharFrame fixd: the verified ones right after the version
// fit (Henriko's Drive packs have no count and sank to the bottom), then fixes7's recommended ones.
bool ListedBefore(const PackInfo& a, const PackInfo& b) {
    if (a.compat.Fits() != b.compat.Fits()) {
        return a.compat.Fits();
    }
    if (a.verified != b.verified) { // AzaharFrame fixd
        return a.verified;
    }
    if (a.recommended != b.recommended) { // AzaharFrame fixes7: the recommended ones first
        return a.recommended;
    }
    if ((a.downloads > 0) != (b.downloads > 0)) { // 0: unknown
        return a.downloads > 0;
    }
    if (a.downloads != b.downloads) {
        return a.downloads > b.downloads;
    }
    return a.name < b.name;
}

State Downloader::GetState() const {
    std::lock_guard lock{mutex_};
    State s = state_;
    s.unscanned = hit_unscanned_.load();
    if (s.Busy()) {
        s.unpack_percent = s.phase == State::Phase::Extracting ? unpack_percent_.load() : -1;
        s.bytes_done = parts_base_.load() + done_.load();
        s.bytes_total = parts_total_.load() != 0 ? parts_total_.load() : total_.load();
        // AzaharFrame fixes7: until the file's bytes start (the folder read, Drive's confirm page,
        // the host's reply) it says Preparing: no percent that sits at 0
        if (s.phase == State::Phase::Downloading && !receiving_.load()) {
            s.phase = State::Phase::Resolving;
            s.text = kPreparing;
        }
    }
    return s;
}

void Downloader::SetState(State::Phase phase, const std::string& text) {
    std::lock_guard lock{mutex_};
    state_.phase = phase;
    state_.text = text;
}

void Downloader::Fail(const std::string& error) {
    std::lock_guard lock{mutex_};
    if (cancel_.load() || error == "Cancelled") {
        state_.phase = State::Phase::Cancelled;
        state_.text = "Cancelled";
        state_.error.clear();
    } else {
        state_.phase = State::Phase::Failed;
        state_.text = "Failed";
        state_.error = error;
    }
}

void Downloader::Cancel() {
    stopper_.Stop(); // AzaharFrame fixes7: also ends a lookup, connect or stalled read at once
}

void Downloader::DiscardPartial(const std::string& pack_id) {
    if (!IdOk(pack_id) || GetState().Busy()) {
        return;
    }
    std::error_code ec;
    fs::remove(Common::FS::PackRoot(load_dir_) / "texture-downloads" / (pack_id + ".part"), ec);
    fs::remove(Common::FS::PackRoot(load_dir_) / "texture-downloads" / (pack_id + ".part.version"), ec);
}

bool Downloader::Start(const std::string& pack_id, u64 title_id, bool allow_unscanned,
                       bool other_version, bool update) {
    Entry entry;
    std::string update_folder;
    if (update) {
        Paths paths;
        paths.load_dir = load_dir_;
        update_folder = Update::TargetFolder(paths, title_id, pack_id);
        if (update_folder.empty()) {
            return false; // nothing here that may be replaced
        }
    }
    {
        std::lock_guard lock{mutex_};
        if (state_.Busy()) {
            return false;
        }
        const Entry* e = catalog_.Find(pack_id);
        if (e == nullptr || !(e->ServesTitle(title_id) || other_version)) {
            return false;
        }
        entry = *e;
        if (update) {
            const auto installed = ReadMarker((fs::path(PacksRoot(load_dir_, title_id)) / update_folder).string());
            if (installed && !Update::Newer(*installed, entry)) {
                return false;
            }
        }
        state_ = State{};
        state_.phase = State::Phase::Resolving;
        state_.pack_id = pack_id;
        state_.text = kPreparing;
        state_.bytes_total = entry.size;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    stopper_.Reset();
    receiving_ = false;
    allow_unscanned_ = allow_unscanned;
    hit_unscanned_ = false;
    done_ = 0;
    total_ = entry.size;
    worker_ = std::thread([this, entry = std::move(entry), title_id, update_folder] {
        Run(entry, title_id, update_folder);
    });
    return true;
}


namespace {

bool IsDriveHost(const std::string& host) {
    return host == "https://drive.google.com" || host == "https://drive.usercontent.google.com";
}

} // namespace

namespace {

// Errors another source of the same file might get around.
bool Retryable(const std::string& error) {
    for (const char* needle : {"too many downloads", "not shared", "not found", "(404)", "web page", "no matching file",
                               "no file named", "could not be read", "refused the download", "not found"}) {
        if (error.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::optional<std::vector<DriveItem>> ListDriveFolder(const std::string& folder_id, Mods::Transfer::Stopper* stop) {
    const auto r = Cheats::Online::HttpsGetRaw("https://drive.google.com", "/embeddedfolderview?id=" + folder_id,
                                               2 * 1024 * 1024, stop);
    if (r.status != 200 || !r.error.empty()) {
        return std::nullopt;
    }
    return ParseDriveFolder(r.body);
}

} // namespace

// One source: where the file is, the free space check, the transfer into `part`. "" on success.
std::string Downloader::FetchSource(const Entry& entry, const Source& source, const std::string& part) {
    std::error_code ec;
    std::vector<std::string> extra = source.hosts;
    std::string url;
    u64 expected = entry.size;

    switch (source.type) {
    case Source::Type::GithubRelease: {
        const std::string api_path = fmt::format("/repos/{}/releases/{}", source.repo,
                                                 source.tag == "latest" ? "latest" : "tags/" + source.tag);
        SetState(State::Phase::Resolving, kPreparing);
        const auto r = Cheats::Online::HttpsGetRaw("https://api.github.com", api_path, 4 * 1024 * 1024, &stopper_);
        if (cancel_) {
            return "Cancelled";
        }
        if (!r.error.empty() || r.status == 0) {
            return r.error.empty() ? "No reply from GitHub" : r.error;
        }
        if (r.status != 200) {
            return r.status == 404 ? "Release not found" : fmt::format("Server returned {}", r.status);
        }
        try {
            const auto j = nlohmann::json::parse(r.body);
            if (j.contains("published_at") && j["published_at"].is_string()) { // AzaharFrame zipinstall
                live_updated_ = ParseIsoDate(j["published_at"].get<std::string>()).value_or("");
            }
            for (const auto& a : j.at("assets")) {
                if (Mods::GlobMatch(source.asset_pattern, a.value("name", ""))) {
                    url = a.value("browser_download_url", "");
                    expected = a.value("size", expected);
                    break;
                }
            }
        } catch (const std::exception&) {
            return "Release information not readable";
        }
        if (url.empty()) {
            return "The release has no matching file";
        }
        break;
    }
    case Source::Type::Https: {
        url = source.url;
        std::string host, path;
        if (SplitUrl(url, host, path)) {
            extra.push_back(host.substr(8));
        }
        break;
    }
    case Source::Type::Gamebanana: { // AzaharFrame modcat2: the newest clean file of the mod
        SetState(State::Phase::Resolving, kPreparing);
        const auto r = Cheats::Online::HttpsGetRaw(
            "https://gamebanana.com", fmt::format("/apiv11/Mod/{}/ProfilePage", source.gb_mod), 4 * 1024 * 1024,
            &stopper_);
        if (cancel_) {
            return "Cancelled";
        }
        if (!r.error.empty() || r.status == 0) {
            return r.error.empty() ? "No reply from GameBanana" : r.error;
        }
        if (r.status != 200) {
            return r.status == 404 ? "Mod not found" : fmt::format("Server returned {}", r.status);
        }
        bool unscanned = false;
        try {
            const auto j = nlohmann::json::parse(r.body);
            if (j.value("_bIsTrashed", false) || j.value("_bIsWithheld", false) ||
                j.value("_bIsPrivate", false)) {
                return "Mod not found";
            }
            const long long updated = j.value("_tsDateUpdated", j.value("_tsDateAdded", 0LL));
            if (updated > 0) {
                const std::time_t tt = static_cast<std::time_t>(updated);
                std::tm tm{};
#if defined(_WIN32) // AzaharVR
                gmtime_s(&tm, &tt);
#else
                gmtime_r(&tt, &tm);
#endif
                live_updated_ = fmt::format("{:04}-{:02}-{:02}", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
            }
            long long newest = -1, newest_unknown = -1;
            std::string unk_url;
            u64 unk_size = expected;
            for (const auto& f : j.at("_aFiles")) {
                const std::string av = f.value("_sAvResult", "");
                if (f.value("_bIsArchived", false) || !Mods::GlobMatch(source.file_pattern, f.value("_sFile", ""))) {
                    continue;
                }
                const long long added = f.value("_tsDateAdded", 0LL);
                if (av == "unknown") { // AzaharFrame catalog3: only when the player allowed it
                    if (added > newest_unknown) {
                        newest_unknown = added;
                        unk_url = f.value("_sDownloadUrl", "");
                        unk_size = f.value("_nFilesize", expected);
                    }
                    continue;
                }
                if (av != "clean") {
                    continue;
                }
                if (added > newest) {
                    newest = added;
                    url = f.value("_sDownloadUrl", "");
                    expected = f.value("_nFilesize", expected);
                }
            }
            if (url.empty() && !unk_url.empty()) { // a clean file is always preferred
                hit_unscanned_ = true;
                {
                    std::lock_guard lock{mutex_};
                    unscanned_ids_.insert(entry.id);
                }
                if (allow_unscanned_) {
                    url = unk_url;
                    expected = unk_size;
                } else {
                    unscanned = true;
                }
            }
        } catch (const std::exception&) {
            return "Mod information not readable";
        }
        if (url.empty()) {
            return unscanned ? "GameBanana Hasn't Scanned This File Yet" : "The mod has no matching file";
        }
        break;
    }
    case Source::Type::Gdrive:
        url = DriveUrl(source.file_id);
        break;
    case Source::Type::GdriveFolder: {
        SetState(State::Phase::Resolving, kPreparing);
        std::string error;
        const DriveLister lister = [this](const std::string& id) { return ListDriveFolder(id, &stopper_); };
        const auto item = PickDriveFile(lister, source.folder_id, source.file_pattern, &error);
        if (cancel_) {
            return "Cancelled";
        }
        if (!item) {
            return error;
        }
        live_updated_ = ParseDriveDate(item->modified, TodayIso()).value_or(""); // zipinstall
        url = DriveUrl(item->id);
        break;
    }
    }

    const u64 existing = fs::exists(part, ec) ? static_cast<u64>(fs::file_size(part, ec)) : 0;
    const bool in_parts = !entry.parts.empty();
    const auto check_space = [this, in_parts](u64 total, u64 resume) {
        const auto free = FreeSpace(load_dir_);
        if (in_parts) { // AzaharFrame catalog3: "Not Enough Space: Needs 4.6 GB Free"
            return free ? Mods::Multipart::SpaceError(total > resume ? total - resume : 0, total, *free)
                        : std::string{};
        }
        return free ? FreeSpaceError(RequiredSpace(total, resume), *free) : std::string{};
    };
    if (expected > 0) {
        if (const auto problem = check_space(expected, existing); !problem.empty()) {
            return problem;
        }
    }
    if (parts_base_ == 0) {
        receiving_ = false; // AzaharFrame fixes7: Preparing until the file's bytes start
    }
    SetState(State::Phase::Downloading, "Downloading");
    total_ = expected;
    done_ = existing;
    u64 resume = existing;
    bool retried_range = false;
    bool retried_empty = false; // AzaharFrame harden
    int confirms = 0;
    for (int hop = 0; hop < 12; ++hop) {
        std::string host, path;
        if (!SplitUrl(url, host, path) || !HostAllowed(host, extra)) {
            return "Download refused: not an allowed host";
        }
        StepIo io{part, resume, &cancel_, &done_, &total_, check_space, &stopper_, &receiving_};
        const Step step = GetStep(host, path, io);
        if (step.cancelled || cancel_) {
            return "Cancelled";
        }
        // AzaharFrame fixes7: a site that limits downloads says so (and nothing retries against it)
        if (const auto limit = Mods::Transfer::DetectLimit(step.is_file ? 200 : step.status, step.html,
                                                           step.retry_after, std::time(nullptr));
            !step.is_file && limit.limited) {
            LOG_WARNING(Frontend, "Textures: GET {}{} answered {} (Retry-After \"{}\"): rate limited", host, path,
                        step.status, step.retry_after);
            return Mods::Transfer::LimitText(Mods::Transfer::SiteName(host), limit.retry_after_s);
        }
        if (step.is_file) {
            if (!step.error.empty()) {
                return step.error;
            }
            const u64 size = static_cast<u64>(fs::file_size(part, ec));
            if (step.total && size != *step.total) {
                return "The download was cut short, start it again to resume";
            }
            return {};
        }
        if (step.status >= 300 && step.status < 400 && !step.location.empty()) {
            url = step.location.front() == '/' ? host + step.location : step.location;
            continue;
        }
        if (step.status == 416 && resume > 0 && !retried_range) {
            fs::remove(part, ec);
            resume = 0;
            done_ = 0;
            retried_range = true;
            continue;
        }
        if (IsDriveHost(host) && !step.html.empty()) {
            const DrivePage page = ParseDrivePage(step.html);
            if (page.kind == DrivePage::Kind::Confirm && confirms < 2) {
                ++confirms;
                url = page.url;
                continue;
            }
            return page.error.empty() ? "Google Drive did not give the file" : page.error;
        }
        if (step.status == 0) {
            return step.error.empty() ? "No connection" : step.error;
        }
        if (step.status == 404) {
            return "Download not found (404)";
        }
        if (step.status == 200 && !step.html.empty()) {
            return "The link leads to a web page, not a file";
        }
        if (step.status == 200 && !retried_empty) {
            // AzaharFrame harden: a bare 200 with no body (seen on a GameBanana file host): ask once more after
            // a short wait, then report it as before
            retried_empty = true;
            LOG_WARNING(Frontend, "Textures: GET {}{} answered 200 with no body; retrying once", host, path);
            if (!Mods::Transfer::SleepUnlessStopped(empty_retry_delay_, &cancel_)) {
                return "Cancelled";
            }
            continue;
        }
        return fmt::format("The host refused the download ({})", step.status);
    }
    return "Too many redirects";
}

void Downloader::Run(Entry entry, u64 title_id, const std::string& update_folder) {
    Mods::Multipart::LowerThisThreadPriority(); // AzaharFrame catalog3: nice 19, idle I/O; bsdtar inherits
    std::error_code ec;
    live_updated_.clear();
    const fs::path dl_dir = Common::FS::PackRoot(load_dir_) / "texture-downloads";
    fs::create_directories(dl_dir, ec);
    if (ec) {
        return Fail("Cannot make the download folder");
    }
    const std::string part = (dl_dir / (entry.id + ".part")).string();
    if (!update_folder.empty()) {
        // A kept partial file of the version before is not continued with the new one's bytes
        const std::string key = fmt::format("{} {} {} {}", entry.updated, entry.sha256,
                                            entry.source.file_id, entry.size);
        const fs::path key_file = dl_dir / (entry.id + ".part.version");
        std::string before;
        if (std::ifstream in(key_file); in) {
            std::getline(in, before);
        }
        if (before != key) {
            fs::remove(part, ec);
            Common::WriteFileAtomic(key_file.string(), key);
        }
    }

    // 1. The file, from the first source that gives it.
    std::string error;
    parts_base_ = 0;
    parts_total_ = 0;
    if (!entry.parts.empty()) {
        // AzaharFrame catalog3: several downloads, in order, joined and unpacked as one archive. The
        // catalog's size (all the parts) gives the space check up front; each part is tried twice.
        if (entry.size > 0) {
            if (const auto free = FreeSpace(load_dir_)) {
                if (const auto problem = Mods::Multipart::SpaceError(entry.size, entry.size, *free); !problem.empty()) {
                    return Fail(problem);
                }
            }
        }
        parts_total_ = entry.size;
        std::vector<std::string> files;
        u64 fetched = 0;
        for (std::size_t i = 0; i < entry.parts.size(); ++i) {
            const std::string file = (dl_dir / fmt::format("{}.part{:03}", entry.id, i + 1)).string();
            for (int attempt = 0; attempt < 2; ++attempt) {
                error = FetchSource(entry, entry.parts[i], file);
                if (error.empty() || cancel_ || error == "Cancelled" || error.rfind("Not Enough Space", 0) == 0 ||
                    Mods::Transfer::IsLimitError(error)) { // AzaharFrame fixes7: never again against a limit
                    break;
                }
                LOG_WARNING(Frontend, "Textures: {} part {} failed ({}){}", entry.id, i + 1, error,
                            attempt == 0 ? ", retrying" : "");
                fs::remove(file, ec);
            }
            if (!error.empty()) {
                if (error != "Cancelled" && !cancel_) {
                    for (const auto& f : files) {
                        fs::remove(f, ec);
                    }
                    fs::remove(file, ec);
                }
                return Fail(error);
            }
            files.push_back(file);
            fetched += static_cast<u64>(fs::file_size(file, ec));
            parts_base_ = fetched;
            done_ = 0;
            if (parts_total_ == 0 || parts_total_ < fetched) {
                parts_total_ = 0; // unknown: the line shows this part's own total
            }
        }
        SetState(State::Phase::Extracting, "Unpacking");
        if (const auto problem = Mods::Multipart::JoinParts(files, part, &cancel_); !problem.empty()) {
            for (const auto& f : files) {
                fs::remove(f, ec);
            }
            return Fail(problem);
        }
        for (const auto& f : files) {
            fs::remove(f, ec);
        }
        parts_base_ = 0;
        parts_total_ = 0;
    } else {
        std::vector<Source> sources{entry.source};
        sources.insert(sources.end(), entry.alternates.begin(), entry.alternates.end());
        for (std::size_t i = 0; i < sources.size(); ++i) {
            error = FetchSource(entry, sources[i], part);
            if (error.empty() || cancel_ || !Retryable(error)) {
                break;
            }
            if (i + 1 < sources.size()) {
                LOG_WARNING(Frontend, "Textures: {} failed ({}), trying the next source", entry.id, error);
                fs::remove(part, ec); // a partial file belongs to the source that wrote it
            }
        }
    }
    if (!error.empty()) {
        return Fail(error);
    }

    // 2. Checksum, unpack.
    if (!entry.sha256.empty()) {
        SetState(State::Phase::Verifying, "Checking");
        bool cancelled = false;
        const std::string sum = HexSha256(part, &cancel_, &cancelled);
        if (cancelled) {
            return Fail("Cancelled");
        }
        if (sum != entry.sha256) {
            fs::remove(part, ec);
            return Fail("The download does not match the catalog checksum");
        }
    }
    unpack_percent_ = -1;
    SetState(State::Phase::Extracting, "Unpacking");
    entry.live_updated = live_updated_; // AzaharFrame zipinstall: the source's own date, in the marker
    std::vector<std::string> installed;
    error = InstallArchive(part, entry, title_id, load_dir_, &cancel_, &installed, {}, update_folder,
                           &unpack_percent_);
    if (!error.empty()) {
        if (error != "Cancelled") {
            fs::remove(part, ec);
        }
        return Fail(error);
    }
    fs::remove(part, ec);
    fs::remove(part + ".version", ec);
    std::lock_guard lock{mutex_};
    state_.phase = State::Phase::Done;
    state_.text = "Installed";
    state_.installed = installed;
    state_.update = !update_folder.empty();
}

Result Downloader::Delete(u64 title_id, const std::string& folder) {
    Result result;
    if (folder.empty() || folder.find('/') != std::string::npos || folder.find('\\') != std::string::npos ||
        folder == "." || folder == "..") {
        result.error = "Bad folder name";
        return result;
    }
    if (GetState().Busy()) {
        result.error = "A download is running";
        return result;
    }
    const fs::path dir = fs::path(PacksRoot(load_dir_, title_id)) / folder;
    std::error_code ec;
    if (!fs::is_directory(dir, ec) || Common::FS::IsLink(dir, ec) || !HasMarker(dir)) {
        result.error = "Not a downloaded pack";
        return result;
    }
    Paths paths;
    paths.load_dir = load_dir_;
    const std::string id = fs::weakly_canonical(dir, ec).generic_string();
    const Deletion::Result r = Deletion::Delete(paths, title_id, {id}, {.shared = true});
    result.ok = r.ok;
    result.error = r.error;
    return result;
}

} // namespace CustomTex::Download
