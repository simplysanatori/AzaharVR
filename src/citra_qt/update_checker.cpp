// Copyright 2025-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharVR updatecheck: one HTTPS GET to GitHub's API for this project's latest release. Nothing
// else is sent (no game, user or system information; the headers are the HTTP client's own).

#include <array>
#include <atomic>
#include <optional>
#include <string>
#include <httplib.h>
#include "citra_qt/update_checker.h"
#include "citra_qt/update_version.h"
#include "common/file_util.h"
#include "common/frame_app.h"
#include "common/logging/log.h"
#include "common/quest_ca_bundle.h"
#ifdef _WIN32
#include "common/windows_ca_bundle.h"
#endif

namespace {

// The static LibreSSL has no CA store of its own; the same lookup as the other downloads.
const char* CaBundle() {
#ifdef _WIN32
    return Common::WindowsCaBundle();
#elif defined(AZAHARVR_QUEST) // AzaharVR: nor on Android (common/quest_ca_bundle.h)
    return Common::QuestCaBundle();
#else
    static constexpr std::array<const char*, 4> candidates{
        "/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt",
        "/etc/ssl/cert.pem", "/etc/ssl/ca-bundle.pem"};
    for (const char* path : candidates) {
        if (FileUtil::Exists(path)) {
            return path;
        }
    }
    return nullptr;
#endif
}

} // namespace

namespace {
// Never destroyed: the check's thread may still be running while the process shuts down, and must
// not find the flag or the stopper gone.
std::atomic_bool& StopFlag() {
    static auto* flag = new std::atomic_bool{false};
    return *flag;
}
Mods::Transfer::Stopper& GlobalStopper() {
    static auto* stopper = new Mods::Transfer::Stopper{StopFlag()};
    return *stopper;
}
} // namespace

const char* UpdateChecker::CaBundlePath() {
    return CaBundle();
}

void UpdateChecker::RequestStop() {
    GlobalStopper().Stop();
}

std::optional<std::string> UpdateChecker::GetLatestRelease() {
    return GetLatestRelease(GlobalStopper());
}

std::optional<std::string> UpdateChecker::GetLatestRelease(Mods::Transfer::Stopper& stopper) {
    constexpr const char* host = "https://api.github.com";
    const std::string path =
        std::string("/repos/") + Common::FrameApp::Get().update_repo + "/releases/latest";
    constexpr std::size_t max_body = 1024 * 1024;

    if (!Common::FrameApp::Get().HasUpdates()) {
        LOG_INFO(Frontend, "Update check: off, this app has no releases to look at");
        return std::nullopt;
    }
    if (stopper.Stopped()) {
        return std::nullopt;
    }
    const char* ca = CaBundle();
    if (ca == nullptr) {
        LOG_INFO(Frontend, "Update check: no certificate store found");
        return std::nullopt;
    }
    try {
        httplib::Client client(host);
        // The host's lookup runs on a thread of its own and the socket is watched, so a stop ends
        // either at once (the same as the other downloads).
        if (!Mods::Transfer::Prepare(client, host, &stopper).empty()) {
            LOG_INFO(Frontend, "Update check: no connection");
            return std::nullopt;
        }
        client.set_connection_timeout(5);
        client.set_read_timeout(10);
        client.set_write_timeout(10);
        client.set_follow_location(false);
        client.set_ca_cert_path(ca);
        client.enable_server_certificate_verification(true);

        bool too_large = false;
        std::string body;
        const auto res = client.Get(
            path, httplib::Headers{}, [](const httplib::Response&) { return true; },
            [&](const char* data, std::size_t len) {
                if (body.size() + len > max_body) {
                    too_large = true;
                    return false;
                }
                body.append(data, len);
                return true;
            });
        Mods::Transfer::Finish(&stopper);
        if (too_large || !res) {
            LOG_INFO(Frontend, "Update check: no answer");
            return std::nullopt;
        }
        if (res->status != 200) {
            LOG_INFO(Frontend, "Update check: status {}", res->status);
            return std::nullopt;
        }
        auto tag = TagFromReleaseJson(body);
#ifdef AZAHARVR_QUEST
        // Only a release with this headset's APK is an update here.
        if (tag && !ReleaseHasFile(body, ApkName(*tag, kApkFlavor))) {
            LOG_INFO(Frontend, "Update check: {} has no APK for this headset", *tag);
            return std::nullopt;
        }
#else
        if (tag) {
            const std::string asset = PlatformAssetName(*tag);
            if (!asset.empty() && !ReleaseHasFile(body, asset)) {
                LOG_INFO(Frontend, "Update check: {} has no package {} yet", *tag, asset);
                return std::nullopt;
            }
        }
#endif
        return tag;
    } catch (...) {
        return std::nullopt;
    }
}
