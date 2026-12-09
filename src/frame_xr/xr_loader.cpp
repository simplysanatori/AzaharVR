// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <cstdio>
#include <cstdlib>
#include <vector>

#include "common/frame_product.h" // AzaharVR pcpt
#include "common/logging/log.h"
#include "frame_xr/platform.h" // AzaharVR: dlopen or LoadLibrary
#include "frame_xr/xr_loader.h"

namespace FrameXr {

namespace {
XrFunctions g_functions;
void* g_loader = nullptr;
XrInstance g_instance = XR_NULL_HANDLE;
} // namespace

XrFunctions& Xr() {
    return g_functions;
}

bool LoadLoader() {
    if (g_loader) {
        return true;
    }
    // AzaharVR: the platform's loaders (platform.h; on Linux SteamVR's, then the system's).
    std::vector<const char*> candidates{std::getenv("AZAHARFRAME_OPENXR_LOADER")};
    for (const char* name : Platform::kOpenXrLoaders) {
        candidates.push_back(name);
    }
    for (const char* path : candidates) {
        if (!path || !*path) {
            continue;
        }
        g_loader = Platform::OpenLibrary(path);
        if (g_loader) {
            LOG_INFO(Frontend, "xr: OpenXR loader {}", path);
            break;
        }
        LOG_INFO(Frontend, "xr: no OpenXR loader at {} ({})", path, Platform::LibraryError());
    }
    if (!g_loader) {
        LOG_ERROR(Frontend, "xr: no OpenXR loader found");
        return false;
    }
    g_functions.xrGetInstanceProcAddr =
        reinterpret_cast<PFN_xrGetInstanceProcAddr>(Platform::LibrarySymbol(g_loader, "xrGetInstanceProcAddr"));
    if (!g_functions.xrGetInstanceProcAddr) {
        LOG_ERROR(Frontend, "xr: the OpenXR loader has no xrGetInstanceProcAddr");
        return false;
    }
#define FRAME_XR_LOAD(name)                                                                        \
    if (XR_FAILED(g_functions.xrGetInstanceProcAddr(                                               \
            XR_NULL_HANDLE, #name, reinterpret_cast<PFN_xrVoidFunction*>(&g_functions.name)))) {   \
        LOG_ERROR(Frontend, "xr: the OpenXR loader has no " #name);                                \
        return false;                                                                              \
    }
    FRAME_XR_GLOBAL_FUNCTIONS(FRAME_XR_LOAD)
#undef FRAME_XR_LOAD
    // Optional pre-instance loader init (required on Android by XR_KHR_loader_init_android).
    if (XR_FAILED(g_functions.xrGetInstanceProcAddr(
            XR_NULL_HANDLE, "xrInitializeLoaderKHR",
            reinterpret_cast<PFN_xrVoidFunction*>(&g_functions.xrInitializeLoaderKHR)))) {
        g_functions.xrInitializeLoaderKHR = nullptr;
    }
    // AzaharVR pcpt: the API layers between us and the runtime, for the log (optional, PC only).
    if constexpr (Common::FrameProduct::kPc) {
        if (XR_FAILED(g_functions.xrGetInstanceProcAddr(
                XR_NULL_HANDLE, "xrEnumerateApiLayerProperties",
                reinterpret_cast<PFN_xrVoidFunction*>(
                    &g_functions.xrEnumerateApiLayerProperties)))) {
            g_functions.xrEnumerateApiLayerProperties = nullptr;
        }
    }
    return true;
}

bool LoadInstanceFunctions(XrInstance instance) {
    g_instance = instance;
    bool ok = true;
#define FRAME_XR_LOAD(name)                                                                        \
    if (XR_FAILED(g_functions.xrGetInstanceProcAddr(                                               \
            instance, #name, reinterpret_cast<PFN_xrVoidFunction*>(&g_functions.name))) ||         \
        !g_functions.name) {                                                                       \
        LOG_ERROR(Frontend, "xr: the runtime has no " #name);                                      \
        g_functions.name = nullptr;                                                                \
        ok = false;                                                                                \
    }
    FRAME_XR_INSTANCE_FUNCTIONS(FRAME_XR_LOAD)
#undef FRAME_XR_LOAD
#define FRAME_XR_LOAD_OPTIONAL(name)                                                               \
    if (XR_FAILED(g_functions.xrGetInstanceProcAddr(                                               \
            instance, #name, reinterpret_cast<PFN_xrVoidFunction*>(&g_functions.name)))) {         \
        g_functions.name = nullptr;                                                                \
    }
    FRAME_XR_EXTENSION_FUNCTIONS(FRAME_XR_LOAD_OPTIONAL)
#undef FRAME_XR_LOAD_OPTIONAL
    return ok;
}

void UnloadInstanceFunctions() {
    g_instance = XR_NULL_HANDLE;
#define FRAME_XR_CLEAR(name) g_functions.name = nullptr;
    FRAME_XR_INSTANCE_FUNCTIONS(FRAME_XR_CLEAR)
    FRAME_XR_EXTENSION_FUNCTIONS(FRAME_XR_CLEAR)
#undef FRAME_XR_CLEAR
}

void ForgetInstance() { // AzaharFrame flat2
    g_instance = XR_NULL_HANDLE;
}

const char* ResultName(XrResult result) {
    thread_local char buffer[XR_MAX_RESULT_STRING_SIZE];
    if (g_instance && g_functions.xrResultToString &&
        XR_SUCCEEDED(g_functions.xrResultToString(g_instance, result, buffer))) {
        return buffer;
    }
    std::snprintf(buffer, sizeof(buffer), "XrResult(%d)", static_cast<int>(result));
    return buffer;
}

} // namespace FrameXr
