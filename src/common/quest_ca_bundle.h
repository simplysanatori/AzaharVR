// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR: the certificates the downloads trust on a standalone headset. Android keeps a folder of
// single certificates and no PEM file, so the APK brings curl's extract of Mozilla's roots, which
// the activity unpacks; SSL_CERT_FILE names it (citra_qt/quest_android_main.cpp).

#pragma once

#ifdef AZAHARVR_QUEST

#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include "common/logging/log.h"

namespace Common {

/// The PEM file's path, or nullptr when it is missing or empty. Looked up once per run (any thread).
inline const char* QuestCaBundle() {
    static const std::string path = [] {
        const char* const named = std::getenv("SSL_CERT_FILE");
        const std::string file = named != nullptr ? named : "";
        std::error_code ec;
        const auto size = file.empty() ? 0 : std::filesystem::file_size(file, ec);
        if (file.empty() || ec || size == 0) {
            LOG_ERROR(Common, "certificates: none at \"{}\"", file);
            return std::string{};
        }
        LOG_INFO(Common, "certificates: {} ({} bytes)", file, size);
        return file;
    }();
    return path.empty() ? nullptr : path.c_str();
}

} // namespace Common

#endif
