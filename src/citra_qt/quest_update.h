// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR updatecheck: an update installed from inside the app, on the standalone headsets
// (android/java/org/azaharvr/quest/UpdateInstaller.java).

#pragma once

#include <string>

class QWidget;

namespace QuestUpdate {

enum class Result { Cancelled, Installing, NotDownloaded, NotInstalled };

/// GUI thread: downloads the APK at `url` behind a progress box and opens the system's install
/// page. `vm` and `activity` are the JavaVM* and the activity's jobject.
Result Run(QWidget* parent, void* vm, void* activity, const std::string& url);

} // namespace QuestUpdate
