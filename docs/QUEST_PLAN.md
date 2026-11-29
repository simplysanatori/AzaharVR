# Azahar VR for Quest: Standalone Android Plan (Quest 2, Quest 3 & XR Elite)

Standalone Meta Quest 2 and Quest 3 port of Azahar for Frame / Azahar VR, built from this repository as a native Android ARM64 (`arm64-v8a`) OpenXR + Vulkan APK keeping **Qt 6 Android (`QT_QPA_PLATFORM=offscreen` + `FrameMirror`)** so the full desktop/Frame menu and orchestration (`citra_qt`) stays intact. Kept headset-agnostic so **HTC VIVE XR Elite** (`XR_HTC_passthrough` + Focus 3 controllers) works from the same codebase.

- **Based on:** `v1.4.2` (`8a6af50cc`), lane branch `lane/quest` (`~/Games/AzaharVR-quest`).
- **Evidence labels:** **V** = verified in code on `v1.4.2`; **I** = inferred / to verify on Quest 2 hardware via ADB.
- **Test hardware:** Meta Quest 2 (Snapdragon XR2 Gen 1, Adreno 650, 6 GB RAM, Android 14 / API 34) over USB & wireless ADB (`android/quest-adb.sh`), then Quest 3 (XR2 Gen 2, Adreno 740, 8 GB RAM).

---

## Decisions

1. **One repository, gated cleanly (`AZAHARVR_QUEST` / `ANDROID`).** Frame (Linux aarch64) and PC (Linux x86-64 + Windows) must not regress. Nothing Frame- or PC-only is removed; Quest-specific host code lives in `src/citra_qt/quest_android_main.cpp` and `android/`.
2. **Sideloaded APK distribution first** (GitHub Releases / SideQuest):
   - Full `/sdcard/AzaharVR/` user folder via `MANAGE_EXTERNAL_STORAGE` with direct POSIX I/O (ROMs, saves, states, cheats, texture packs, GBA patches accessible directly over USB/ADB).
   - Horizon Store SAF storage rules are out of scope for v0.1.
3. **v0.1 MVP scope:** All four systems playable standalone in VR — **3DS**, **DS/DSi** (including >1× Vulkan + Layer Depth 3D + Widescreen), **GBA** (including `gba-ds` v1.6.5 Two Screens, GBA Widescreen patches, PokeDaisy, Layer Depth 3D), and **GB/GBC** (including PokeDaisy + Layer Depth 3D) — with Games tab picker, full VR in-game menu, mirrored Qt 6 window (`FrameMirror`), Settings, Save States, Virtual Keyboard, Quest Touch / Touch Plus / Focus 3 controls, Audio (AAudio), and Passthrough (`XR_FB_passthrough` + `XR_HTC_passthrough`).
4. **v0.2 follow-ups:** In-process `.zip`/`.7z` Mods & Texture Pack installer, Quest 2/3 controller `.model` meshes (v0.1 starts beams-only), and GitHub Actions APK CI (`.github/workflows/quest.yml`).
5. **Keep Qt 6 Android (`offscreen` QPA + `FrameMirror`).** Qt 6.12.0 Android `arm64-v8a` ships `libplugins_platforms_qoffscreen_arm64-v8a.so` out of the box (V). Running `citra_qt` under `QT_QPA_PLATFORM=offscreen` inside a minimal Android `Activity` preserves `GMainWindow`, `QSettings`, Install CIA, Cheats/Mods/Games/Homebrew orchestration, and `QFileDialog` in VR with zero `QtActivity` lifecycle conflicts. `FrameMirror` caps mirror images to 1440px base / 1920px max on Quest 2 to keep RAM & CPU light.

---

## What Already Works Out of the Box (Verified on `v1.4.2`)

| Subsystem | Status on Android ARM64 | Evidence |
|---|---|---|
| **3DS Core + ARM64 JIT** | Ready | `externals/dynarmic` + `externals/oaknut` already target `aarch64` (V). |
| **3DS Vulkan Renderer** | Ready | `vk_platform.cpp` supports `WindowSystemType::Headless` and `Android`; `externals/libadrenotools` + `externals/astcenc` (NEON) already wired for Android ARM64 (V). |
| **DS/DSi Core + >1× Hi-Res** | Ready | `melonDS` + `src/frame_cores/ds_gl/ds_gl_vk.cpp` translates melonDS GL calls directly to **Vulkan** — zero desktop OpenGL / EGL dependency (V). |
| **GBA / GB / GBC + gba-ds + PokeDaisy** | Ready | `mGBA`, `gba-ds v1.6.5` (SDL-free `second.c`), and `pokedaisy` are pure C/C++ POSIX; `gbads_cmake/CMakeLists.txt` just needs `OR ANDROID` alongside `Linux` for `gbads_game` (V). |
| **Audio** | Ready | `externals/cubeb` already builds native Android **AAudio** (`cubeb_aaudio.cpp`) (V). |
| **OpenXR Frontend & VR UI** | Ready (needs Android init + Passthrough) | `src/frame_xr/` has zero Qt includes; renders Games picker, in-game Settings/Controls/States/Cheats/Mods menus, virtual keyboard, and toasts in OpenXR (V). |
| **Quest Controllers** | Partially ready | `/interaction_profiles/oculus/touch_controller` + Touch control scheme (`pc_scheme.cpp`) + Quest 3 Touch Plus diagram already exist (V). Needs `/interaction_profiles/meta/touch_controller_plus` added for Quest 3. |
| **Linux-only isolation** | Already shimmed | `Platform::kHasWatchdog`, `kHasEvdev`, `kHasMemoryGuard` in `src/frame_xr/platform.h` already disable Linux desktop/cgroup/evdev hooks when not Linux desktop (V). |
| **TLS / Crypto / Compression** | Ready | Vendored `libressl`, `httplib`, `zstd`, `cryptopp`, `inih`, `fmt`, `boost`, `xxHash`, `lodepng` all build static with zero system deps (V). |

---

## What Must Be Built

### 1. CMake & Android NDK Build (`Phase 0`)
- Add `AZAHARVR_QUEST` option in root `CMakeLists.txt` (default ON when `ANDROID`).
- Allow `ENABLE_FRAME_XR=ON` and `ENABLE_ALT_CORES=ON` on `ANDROID` without requiring `ENABLE_QT`.
- Enable `gbads_game` on `ANDROID` in `externals/gbads_cmake/CMakeLists.txt`.
- Gate Linux-desktop-only sources/macros on Android (`evdev`, `sys/epoll` / `linux/input.h` in `frame_xr/input/{devices,phys_keyboard}.cpp`, `watchdog.cpp`, `mem_watch.h`, `gamemode`, `libusb`, `SDL2` — or use `Platform::kHas* = !kWindows && !kAndroid`).
- Check `src/CMakeLists.txt` compiler flags under Android NDK Clang (`-D_GLIBCXX_ASSERTIONS` is libstdc++-only; Android uses `libc++`, `-fstack-clash-protection` / `_FORTIFY_SOURCE` must match NDK Clang).
- Cross-compile all static libraries (`citra_common`, `citra_core`, `video_core`, `audio_core`, `input_common`, `frame_cores`, `frame_xr`) cleanly with `~/Android/android-ndk-r28c` (`arm64-v8a`, `ANDROID_PLATFORM=android-29` or `android-32`).

### 2. Android OpenXR & Horizon OS Layer (`Phase 1`)
- **OpenXR loader:** Bundle Meta OpenXR Mobile SDK `libopenxr_loader.so` (`arm64-v8a`) in the APK (`Platform::kOpenXrLoaders` → `"libopenxr_loader.so"`).
- **Android loader & instance init** (`src/frame_xr/xr_loader.cpp`, `session.cpp`):
  - Call `xrInitializeLoaderKHR` with `XrLoaderInitInfoAndroidKHR{applicationVM, applicationContext}` before `xrEnumerateInstanceExtensionProperties` / `xrCreateInstance`.
  - Enable `XR_KHR_android_create_instance` and chain `XrInstanceCreateInfoAndroidKHR` into `XrInstanceCreateInfo.next`.
  - Pass `WindowSystemType::Headless` to `VulkanBridge::Bootstrap` (OpenXR renders directly to swapchains; no Android `ANativeWindow` Vulkan surface needed).
- **Lifecycle:** Handle Android `APP_CMD_PAUSE` / `APP_CMD_RESUME` / `APP_CMD_DESTROY` cleanly alongside OpenXR session state transitions (`IDLE` → `READY` → `SYNCHRONIZED` → `VISIBLE` → `FOCUSED` → `STOPPING`), pausing emulation while the Quest sleeps or opens the Horizon OS universal menu.
- **Controller profiles:** Add `/interaction_profiles/meta/touch_controller_plus` alongside `/interaction_profiles/oculus/touch_controller` in `src/frame_xr/input/actions.cpp` and `pc_scheme.cpp`.

### 3. Native Android Host (`src/frame_android/` + `android/` Gradle project, `Phase 1–2`)
Replaces `citra_qt` on Quest with a thin, Qt-free C++ host:
- **`android/` Gradle shell:** Minimal `GameActivity` / `NativeActivity` APK with Quest manifest metadata (`com.oculus.intent.category.VR`, `com.oculus.supportedDevices="quest2|quest3"`, `com.oculus.feature.PASSTHROUGH`, `MANAGE_EXTERNAL_STORAGE`, `RECORD_AUDIO`, `INTERNET`).
- **Config persistence (`src/frame_android/config_ini.{h,cpp}`):** Lightweight INI reader/writer over `externals/inih` reading/writing `qt-config.ini` and `custom/<title_id>.ini` (including `Settings::ForEachConsoleSetting`) without `QSettings`.
- **Host event loop (`src/frame_android/quest_host.{h,cpp}`):**
  - Owns `Core::System` (3DS) and `FrameCores::AltCoreHost` (DS/GBA/GB).
  - Wires `FrameXr::FrontendHooks` (`launch_game`, `stop_game`, `toggle_menu`, `quick_save`, `quick_load`, `toggle_fast_forward`, `menu_request`, `vr_setting_changed`, `game_setting_changed`).
  - Scans ROM folders via Qt-free `FrameXr::Picker::Library` (`library_loader.cpp`) + `FrameCores::ProbeRom` + `FrameCores::BadgesOf` and feeds the VR Games tab directly.
  - Feeds `AltCoreHost` and `Core::System` input from `InputCommon::FrameXr`.
- **Data directory:** `/sdcard/AzaharVR/` (with `roms/`, `sdmc/`, `nand/`, `states/`, `cheats/`, `load/`, `games/`, `log/azahar_log.txt`).

### 4. Quest Passthrough, Foveation & Quest 2 / 3 Tuning (`Phase 3`)
- **Passthrough (`XR_FB_passthrough`):**
  - Request `XR_FB_passthrough` when offered; create `XrPassthroughFB` + `XrPassthroughLayerFB` (`XR_PASSTHROUGH_LAYER_PURPOSE_RECONSTRUCTION_FB`).
  - When `Background == Passthrough`, prepend `XrCompositionLayerPassthroughFB` as layer 0 and submit screen/projection layers with `XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT` so existing **Background = Passthrough** and **See-Through Sky** work natively on Quest 3 (color) and Quest 2 (grayscale).
- **Fixed Foveated Rendering (`XR_FB_foveation` + `XR_FB_foveation_vulkan`):**
  - Apply foveation profiles to the stereo projection swapchains (big GPU savings on Adreno 650/740 without eye tracking).
- **Refresh rate (`XR_FB_display_refresh_rate`):**
  - Quest 3 default 90 Hz or 120 Hz (120 Hz enables even 60 fps pacing); Quest 2 default 72 Hz or 90 Hz (BFI / Motion Clarity hidden unless running at 120 Hz).
- **Quest 2 vs Quest 3 device profiles** (detected via `sys.systemName` / Android `ro.product.device` — `hollywood` = Quest 2, `eureka` = Quest 3, `panther` = Quest 3S):
  - **Quest 2 (Adreno 650, 6 GB total / ~3.5 GB app ceiling):**
    - Default 3DS Internal Resolution `1×` (max recommended `2×`), DS `2×`, GBA `3×`.
    - `Preload Custom Textures` off by default; strict texture/staging cache limits to avoid Horizon OS LMK kills.
    - Enable `Async Shaders` + disk shader cache by default.
    - Audit Qualcomm Adreno 650 Vulkan extensions (`VK_EXT_extended_dynamic_state`, `VK_EXT_vertex_input_dynamic_state`, `VK_EXT_custom_border_color`, `VK_EXT_robustness2`, `VK_KHR_fragment_shading_rate`) and validate with Khronos Vulkan validation layers on device!
  - **Quest 3 / 3S (Adreno 740, 8 GB):**
    - Default 3DS Internal Resolution `2×`–`3×`, DS `3×`–`4×`, GBA `4×`, native ASTC texture packs supported.

### 5. v0.2 Follow-Ups (Post-MVP)
- Extract Qt-free Mods/Cheats orchestration from `src/citra_qt/frame_{mods,alt_mods,cheats,alt_cheats}.cpp` into shared `src/frame_host/`.
- Replace `bsdtar`/`7z` subprocesses in `src/core/mods/archive.cpp` with in-process `minizip` + `lzma` (or `libarchive`) on Android.
- Bundle `cacert.pem` in APK assets for online cheats/mods downloads.
- Bundle lightweight Quest 2 / Quest 3 controller `.model` meshes.
- Add `.github/workflows/quest.yml` CI job building `azahar-vr-quest-arm64.apk`.

---

## Host Prerequisites (for Building & Deploying to Quest 2 via ADB)

- **Already installed:** Android NDK r28c (`~/Android/android-ndk-r28c`), `cmake`, `ninja`, `java`.
- **Needed for Phase 1 APK packaging & ADB deploy (not needed for Phase 0 NDK library compile):**
  - `android-tools` (`adb`)
  - Android SDK `cmdline-tools`, `platforms;android-32`, `build-tools;34.0.0` (under `~/Android/Sdk`)
  - OpenJDK 17 or 21 for Gradle (host currently has JDK 27)
  - Meta OpenXR Mobile SDK `libopenxr_loader.so` (`arm64-v8a`)

---

## Build Status (`lane/quest`)

| Phase | Goal | Status |
|---|---|---|
| **Phase 0** | Android NDK r28c `arm64-v8a` CMake configure & static library cross-compile (`core`, `video_core`, `audio_core`, `frame_cores`, `frame_xr`) | **Done** (`aarch64-none-linux-android32`, 2,260 targets compiled cleanly with NDK r28c) |
| **Phase 1** | Minimal `GameActivity` APK + `xrInitializeLoaderKHR` + VR Games picker + boot GBA/DS/3DS on Quest 2 over ADB | Next |
| **Phase 2** | Native INI config, full `FrontendHooks`, AAudio, Touch/Touch Plus controls, sleep/resume lifecycle | Pending |
| **Phase 3** | `XR_FB_passthrough`, `XR_FB_foveation`, Quest 2/3 default profiles & Adreno 650 validation pass | Pending |
| **Phase 4 (v0.2)** | In-process zip extraction, Mods/Cheats tabs, controller models, GitHub Actions APK CI | Pending |
