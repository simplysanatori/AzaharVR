// Copyright Azahar for Frame contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharVR updatecheck: the pure parts of the update check. Versions are semver without a
// pre-release part, `X.Y.Z` with an optional leading `v`; a build may also be a `git describe
// --long` of one (`v1.3.0-118-g204b92480`, 118 commits after the tag). Anything else (a dirty tree,
// a pre-release tag, a bare commit id) does not parse, and what does not parse never alerts.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace UpdateChecker {

#ifdef __ANDROID__
/// Which APK this is (android/configure.sh: the XR Elite's is built for Android 10, API 29).
inline constexpr std::string_view kApkFlavor = __ANDROID_API__ < 32 ? "xr-elite" : "quest";
#endif

struct Version {
    std::uint32_t major = 0;
    std::uint32_t minor = 0;
    std::uint32_t patch = 0;
    std::uint32_t ahead = 0; ///< commits after the tag (describe form); 0 for a release
};

/// A release tag: `X.Y.Z` or `vX.Y.Z`, nothing after it.
std::optional<Version> ParseTag(std::string_view tag);

/// A build's version: a release tag, or `git describe --long` of one (`vX.Y.Z-N-g<hex>`). Not
/// `-dirty`, not a pre-release, not a bare commit id.
std::optional<Version> ParseBuild(std::string_view build);

/// The first of `fullname` (the build's tag) and `describe` (git describe) that parses, as it was
/// written; nullopt when neither does.
std::optional<std::string> PickBuildVersion(std::string_view fullname, std::string_view describe);

/// True only when `release_tag` parses, `build` parses, and the tag is higher than the build's base
/// version (a build 118 commits after 1.3.0 is not behind release 1.3.0).
bool IsUpdateAvailable(std::string_view build, std::string_view release_tag);

/// The `tag_name` of a GitHub "latest release" reply, when it is a published (not draft, not
/// pre-release) release with a tag that parses; else nullopt.
std::optional<std::string> TagFromReleaseJson(std::string_view body);

/// The release's page in this project's repository, for a tag that parses.
std::string ReleasePageUrl(std::string_view tag);

/// The APK of a release for a standalone headset (`flavor`: quest or xr-elite), as releases name it:
/// azahar-vr-1.4.3-quest.apk; "" for a tag that does not parse.
std::string ApkName(std::string_view tag, std::string_view flavor);

/// Its address in this project's repository; "" for a tag that does not parse.
std::string ApkUrl(std::string_view tag, std::string_view flavor);

/// Release archive filenames for Steam Frame (Linux ARM64) and PCVR (Windows / Linux x86_64);
/// "" for a tag that does not parse.
std::string FrameArchiveName(std::string_view tag);
std::string WindowsArchiveName(std::string_view tag);
std::string LinuxArchiveName(std::string_view tag);

/// The release archive filename for this compiled platform ("" on platforms without desktop
/// auto-update, e.g. Android).
std::string PlatformAssetName(std::string_view tag);

/// Direct GitHub release download URL for `filename` under `tag`; "" if `tag` does not parse or
/// `filename` contains unsafe characters.
std::string AssetUrl(std::string_view tag, std::string_view filename);

/// Splits an https:// URL into {host_with_scheme, path}; nullopt for non-HTTPS or malformed URLs.
struct HttpsUrlParts {
    std::string host; ///< e.g. "https://github.com"
    std::string path; ///< e.g. "/simplysanatori/AzaharVR/..."
};
std::optional<HttpsUrlParts> SplitHttpsUrl(std::string_view url);

/// True only for GitHub and GitHub release CDN hosts (github.com, *.githubusercontent.com).
bool IsTrustedDownloadHost(std::string_view host_with_scheme);

/// Extracts the 64-character lowercase SHA-256 hex digest for `filename` from a SHA256SUMS file;
/// nullopt if not found or malformed.
std::optional<std::string> ParseSha256Sums(std::string_view body, std::string_view filename);

/// A GitHub release reply has a file of this name.
bool ReleaseHasFile(std::string_view body, std::string_view name);

/// True only for a page ReleasePageUrl makes: https://github.com/simplysanatori/AzaharVR/releases/
/// latest or .../releases/tag/<a tag that parses>, with nothing else in it (no query, fragment,
/// space, quote or other character). Checked before a URL goes to the opener.
bool IsReleasePageUrl(std::string_view url);

} // namespace UpdateChecker
