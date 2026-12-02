// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR ptguard: see passthrough_guard.h.

#include "frame_xr/passthrough_guard.h"

#include "common/atomic_file.h"
#include "common/file_util.h"

namespace FrameXr::PassthroughGuard {

std::string MarkerPath(const std::string& dir) {
    return dir + "passthrough-starting";
}

bool TakeLastRunCrashed(const std::string& dir) {
    const std::string path = MarkerPath(dir);
    if (!FileUtil::Exists(path)) {
        return false;
    }
    FileUtil::Delete(path);
    return true;
}

void Started(const std::string& dir) {
    Common::WriteFileAtomic(MarkerPath(dir), "passthrough started\n");
}

void Proven(const std::string& dir) {
    const std::string path = MarkerPath(dir);
    if (FileUtil::Exists(path)) {
        FileUtil::Delete(path);
    }
}

} // namespace FrameXr::PassthroughGuard
