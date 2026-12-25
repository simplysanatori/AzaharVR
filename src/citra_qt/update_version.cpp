// Copyright Azahar for Frame contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#include <tuple>
#include <json.hpp>
#include "citra_qt/update_version.h"
#include "common/frame_app.h"

namespace UpdateChecker {

namespace {

// A decimal number of up to 9 digits with no leading zero (except "0" itself); advances `s`.
std::optional<std::uint32_t> Number(std::string_view& s) {
    std::size_t n = 0;
    while (n < s.size() && s[n] >= '0' && s[n] <= '9') {
        ++n;
    }
    if (n == 0 || n > 9 || (n > 1 && s[0] == '0')) {
        return std::nullopt;
    }
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < n; ++i) {
        value = value * 10 + static_cast<std::uint32_t>(s[i] - '0');
    }
    s.remove_prefix(n);
    return value;
}

bool Eat(std::string_view& s, char c) {
    if (s.empty() || s.front() != c) {
        return false;
    }
    s.remove_prefix(1);
    return true;
}

// `[v]X.Y.Z`; `s` is left at what follows.
std::optional<Version> Core(std::string_view& s) {
    Version v;
    Eat(s, 'v');
    const auto major = Number(s);
    if (!major || !Eat(s, '.')) {
        return std::nullopt;
    }
    const auto minor = Number(s);
    if (!minor || !Eat(s, '.')) {
        return std::nullopt;
    }
    const auto patch = Number(s);
    if (!patch) {
        return std::nullopt;
    }
    v.major = *major;
    v.minor = *minor;
    v.patch = *patch;
    return v;
}

} // namespace

std::optional<Version> ParseTag(std::string_view tag) {
    auto v = Core(tag);
    if (!v || !tag.empty()) {
        return std::nullopt;
    }
    return v;
}

std::optional<Version> ParseBuild(std::string_view build) {
    auto v = Core(build);
    if (!v) {
        return std::nullopt;
    }
    if (build.empty()) {
        return v;
    }
    // -N-g<hex>
    if (!Eat(build, '-')) {
        return std::nullopt;
    }
    const auto ahead = Number(build);
    if (!ahead || !Eat(build, '-') || !Eat(build, 'g') || build.empty()) {
        return std::nullopt;
    }
    for (const char c : build) {
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!hex) {
            return std::nullopt; // "-dirty" and anything else
        }
    }
    v->ahead = *ahead;
    return v;
}

std::optional<std::string> PickBuildVersion(std::string_view fullname, std::string_view describe) {
    if (ParseBuild(fullname)) {
        return std::string(fullname);
    }
    if (ParseBuild(describe)) {
        return std::string(describe);
    }
    return std::nullopt;
}

bool IsUpdateAvailable(std::string_view build, std::string_view release_tag) {
    const auto current = ParseBuild(build);
    const auto latest = ParseTag(release_tag);
    if (!current || !latest) {
        return false;
    }
    return std::tie(latest->major, latest->minor, latest->patch) >
           std::tie(current->major, current->minor, current->patch);
}

std::optional<std::string> TagFromReleaseJson(std::string_view body) {
    try {
        const auto json = nlohmann::json::parse(body.begin(), body.end());
        if (!json.is_object()) {
            return std::nullopt;
        }
        for (const char* flag : {"draft", "prerelease"}) {
            if (json.contains(flag) && !(json[flag].is_boolean() && !json[flag].get<bool>())) {
                return std::nullopt;
            }
        }
        if (!json.contains("tag_name") || !json["tag_name"].is_string()) {
            return std::nullopt;
        }
        std::string tag = json["tag_name"].get<std::string>();
        if (!ParseTag(tag)) {
            return std::nullopt;
        }
        return tag;
    } catch (...) {
        return std::nullopt;
    }
}

namespace {
/// "https://github.com/OWNER/REPO/releases/" ("" for an app without updates).
std::string ReleasesUrl() {
    const auto& app = Common::FrameApp::Get();
    return app.HasUpdates() ? std::string("https://github.com/") + app.update_repo + "/releases/"
                            : std::string{};
}
} // namespace

std::string ReleasePageUrl(std::string_view tag) {
    const std::string base = ReleasesUrl();
    if (base.empty()) {
        return {};
    }
    // The tag parsed, so it holds only digits, dots and a leading "v".
    if (!ParseTag(tag)) {
        return base + "latest";
    }
    return base + "tag/" + std::string(tag);
}

std::string ApkName(std::string_view tag, std::string_view flavor) {
    if (!ParseTag(tag)) {
        return {};
    }
    if (tag.front() == 'v') {
        tag.remove_prefix(1);
    }
    return "azahar-vr-" + std::string(tag) + "-" + std::string(flavor) + ".apk";
}

std::string ApkUrl(std::string_view tag, std::string_view flavor) {
    const std::string name = ApkName(tag, flavor);
    return name.empty() ? name : AssetUrl(tag, name);
}

namespace {
std::string_view BareVersion(std::string_view tag) {
    if (!ParseTag(tag)) {
        return {};
    }
    if (tag.front() == 'v') {
        tag.remove_prefix(1);
    }
    return tag;
}

bool SafeAssetFilename(std::string_view name) {
    if (name.empty() || name.size() > 160 || name == "." || name == ".." ||
        name.find("..") != std::string_view::npos) {
        return false;
    }
    for (const char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
        if (!ok) {
            return false;
        }
    }
    return true;
}
} // namespace

std::string FrameArchiveName(std::string_view tag) {
    const auto v = BareVersion(tag);
    return v.empty() ? std::string{} : "azaharframe-" + std::string(v) + "-linux-arm64.tar.gz";
}

std::string WindowsArchiveName(std::string_view tag) {
    const auto v = BareVersion(tag);
    return v.empty() ? std::string{} : "azahar-vr-" + std::string(v) + "-windows-x86_64.zip";
}

std::string LinuxArchiveName(std::string_view tag) {
    const auto v = BareVersion(tag);
    return v.empty() ? std::string{} : "azahar-vr-" + std::string(v) + "-linux-x86_64.tar.gz";
}

std::string PlatformAssetName(std::string_view tag) {
    if (!Common::FrameApp::Get().HasUpdates()) {
        return {}; // no update from the app either (DesktopUpdate::CanAutoUpdate)
    }
#if defined(_WIN32)
    return WindowsArchiveName(tag);
#elif defined(__linux__) && defined(__aarch64__) && !defined(__ANDROID__)
    return FrameArchiveName(tag);
#elif defined(__linux__) && defined(__x86_64__) && !defined(__ANDROID__)
    return LinuxArchiveName(tag);
#else
    (void)tag;
    return {};
#endif
}

std::string AssetUrl(std::string_view tag, std::string_view filename) {
    const std::string base = ReleasesUrl();
    if (base.empty() || !ParseTag(tag) || !SafeAssetFilename(filename)) {
        return {};
    }
    return base + "download/" + std::string(tag) + "/" + std::string(filename);
}

std::optional<HttpsUrlParts> SplitHttpsUrl(std::string_view url) {
    constexpr std::string_view kScheme = "https://";
    if (!url.starts_with(kScheme)) {
        return std::nullopt;
    }
    for (const unsigned char ch : url) {
        if (ch <= 0x20 || ch >= 0x7F) {
            return std::nullopt;
        }
    }
    const std::string_view rest = url.substr(kScheme.size());
    const std::size_t slash = rest.find('/');
    const std::string_view authority = slash == std::string_view::npos ? rest : rest.substr(0, slash);
    if (authority.empty() || authority.find('@') != std::string_view::npos ||
        authority.find(':') != std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view path = slash == std::string_view::npos ? std::string_view{"/"}
                                                                  : rest.substr(slash);
    return HttpsUrlParts{std::string(kScheme) + std::string(authority), std::string(path)};
}

bool IsTrustedDownloadHost(std::string_view host_with_scheme) {
    constexpr std::string_view kScheme = "https://";
    if (!host_with_scheme.starts_with(kScheme)) {
        return false;
    }
    const std::string_view host = host_with_scheme.substr(kScheme.size());
    if (host.empty() || host.front() == '.' || host.back() == '.') {
        return false;
    }
    for (const char c : host) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '.' || c == '-';
        if (!ok) {
            return false;
        }
    }
    std::string lower(host);
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    if (lower == "github.com") {
        return true;
    }
    constexpr std::string_view kSuffix = ".githubusercontent.com";
    return lower.size() > kSuffix.size() &&
           std::string_view(lower).ends_with(kSuffix);
}

std::optional<std::string> ParseSha256Sums(std::string_view body, std::string_view filename) {
    if (!SafeAssetFilename(filename)) {
        return std::nullopt;
    }
    std::size_t pos = 0;
    while (pos < body.size()) {
        const std::size_t nl = body.find('\n', pos);
        std::string_view line =
            nl == std::string_view::npos ? body.substr(pos) : body.substr(pos, nl - pos);
        pos = nl == std::string_view::npos ? body.size() : nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.remove_suffix(1);
        }
        if (line.size() < 66) {
            continue;
        }
        std::string hex;
        hex.reserve(64);
        bool hex_ok = true;
        for (std::size_t i = 0; i < 64; ++i) {
            const char c = line[i];
            if (c >= '0' && c <= '9') {
                hex.push_back(c);
            } else if (c >= 'a' && c <= 'f') {
                hex.push_back(c);
            } else if (c >= 'A' && c <= 'F') {
                hex.push_back(static_cast<char>(c - 'A' + 'a'));
            } else {
                hex_ok = false;
                break;
            }
        }
        if (!hex_ok || (line[64] != ' ' && line[64] != '\t')) {
            continue;
        }
        std::string_view name = line.substr(65);
        while (!name.empty() && (name.front() == ' ' || name.front() == '\t')) {
            name.remove_prefix(1);
        }
        if (!name.empty() && name.front() == '*') {
            name.remove_prefix(1);
        }
        if (name.starts_with("./")) {
            name.remove_prefix(2);
        }
        if (name == filename) {
            return hex;
        }
    }
    return std::nullopt;
}

bool ReleaseHasFile(std::string_view body, std::string_view name) {
    const auto reply = nlohmann::json::parse(body, nullptr, false);
    if (name.empty() || !reply.is_object() || !reply.contains("assets") ||
        !reply["assets"].is_array()) {
        return false;
    }
    for (const auto& file : reply["assets"]) {
        if (file.is_object() && file.contains("name") && file["name"].is_string() &&
            file["name"].get_ref<const std::string&>() == name) {
            return true;
        }
    }
    return false;
}

bool IsReleasePageUrl(std::string_view url) {
    const std::string base = ReleasesUrl();
    if (base.empty() || url.substr(0, base.size()) != base) {
        return false;
    }
    url.remove_prefix(base.size());
    if (url == "latest") {
        return true;
    }
    constexpr std::string_view tag_part = "tag/";
    return url.substr(0, tag_part.size()) == tag_part &&
           ParseTag(url.substr(tag_part.size())).has_value();
}

} // namespace UpdateChecker
