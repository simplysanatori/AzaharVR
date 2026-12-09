// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame menuux: background-thread UI navigation sound player (ui_sound.h).
// Plays subtle Decky-style synthesized cues (plus Steam's deck_ui_navigation.wav for Click when
// present) over SDL2 audio on Linux/PC or dynamically loaded Android AAudio on Quest. The OpenXR
// render thread only signals this worker and never blocks on file or audio I/O.

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>
#include <utility>

#include "common/logging/log.h"
#include "common/settings.h"
#include "frame_xr/ui_sound.h"

#ifdef HAVE_SDL2
#include <SDL.h>
#elif defined(__ANDROID__)
#include <aaudio/AAudio.h>
#include <dlfcn.h>
#endif

namespace FrameXr::UiSound {

namespace {

constexpr float kGain = 0.5f;  ///< -6 dB: the file peaks at -16 dBFS, so about -22 here
constexpr int kMaxMs = 150;    ///< its sound is over in about 40 ms; the rest is a quiet tail
constexpr int kFadeMs = 40;
constexpr int kSynthRate = 48000;
constexpr auto kIdle = std::chrono::seconds(10);
constexpr std::size_t kCueCount = static_cast<std::size_t>(Cue::Count);

struct Player {
    std::mutex mutex;
    std::condition_variable cv;
    std::thread thread;
    bool started = false;
    bool quit = false;
    bool has_cue = false;
    Cue pending_cue = Cue::Click;
    bool prepare = false;
};

// Never destroyed: a thread still running at exit must not meet a destroyed std::thread.
Player& P() {
    static Player* p = new Player;
    return *p;
}

std::optional<Clip> LoadSteamClick() {
    const char* home = std::getenv("HOME");
    const char* xdg = std::getenv("XDG_DATA_HOME");
    for (const std::string& path : ClickPaths(home ? home : "", xdg ? xdg : "")) {
        std::ifstream f(path, std::ios::binary);
        if (!f) {
            continue;
        }
        const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(f),
                                         std::istreambuf_iterator<char>()};
        auto clip = DecodeWav(bytes, kGain, kMaxMs, kFadeMs);
        if (clip) {
            LOG_INFO(Frontend, "xr: menu click: Steam's UI sound, {} ms at {} Hz",
                     clip->samples.size() / 2 * 1000 / static_cast<std::size_t>(clip->rate),
                     clip->rate);
            return clip;
        }
        LOG_WARNING(Frontend, "xr: menu click: {} is no 16-bit PCM WAVE file", path);
    }
    return std::nullopt;
}

std::array<Clip, kCueCount> BuildCues(int& out_rate) {
    std::array<Clip, kCueCount> cues{};
    out_rate = kSynthRate;
    if (auto steam = LoadSteamClick(); steam && steam->rate >= 8000) {
        out_rate = steam->rate;
        cues[static_cast<std::size_t>(Cue::Click)] = std::move(*steam);
    } else {
        cues[static_cast<std::size_t>(Cue::Click)] = SynthesizeCue(Cue::Click, out_rate);
    }
    for (std::size_t i = 1; i < kCueCount; ++i) {
        cues[i] = SynthesizeCue(static_cast<Cue>(i), out_rate);
    }
    return cues;
}

#if !defined(HAVE_SDL2) && defined(__ANDROID__)
struct AAudioApi {
    void* lib = nullptr;
    decltype(&AAudio_createStreamBuilder) create_builder = nullptr;
    decltype(&AAudioStreamBuilder_setDirection) set_direction = nullptr;
    decltype(&AAudioStreamBuilder_setSharingMode) set_sharing = nullptr;
    decltype(&AAudioStreamBuilder_setPerformanceMode) set_perf = nullptr;
    decltype(&AAudioStreamBuilder_setFormat) set_format = nullptr;
    decltype(&AAudioStreamBuilder_setChannelCount) set_channels = nullptr;
    decltype(&AAudioStreamBuilder_setSampleRate) set_rate = nullptr;
    decltype(&AAudioStreamBuilder_openStream) open_stream = nullptr;
    decltype(&AAudioStreamBuilder_delete) delete_builder = nullptr;
    decltype(&AAudioStream_requestStart) request_start = nullptr;
    decltype(&AAudioStream_write) write = nullptr;
    decltype(&AAudioStream_close) close = nullptr;
    bool probed = false;
    bool ok = false;

    bool Load() {
        if (probed) {
            return ok;
        }
        probed = true;
        lib = dlopen("libaaudio.so", RTLD_NOW | RTLD_LOCAL);
        if (!lib) {
            return false;
        }
        auto sym = [&](auto& fn, const char* name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(dlsym(lib, name));
            return fn != nullptr;
        };
        ok = sym(create_builder, "AAudio_createStreamBuilder") &&
             sym(set_direction, "AAudioStreamBuilder_setDirection") &&
             sym(set_sharing, "AAudioStreamBuilder_setSharingMode") &&
             sym(set_perf, "AAudioStreamBuilder_setPerformanceMode") &&
             sym(set_format, "AAudioStreamBuilder_setFormat") &&
             sym(set_channels, "AAudioStreamBuilder_setChannelCount") &&
             sym(set_rate, "AAudioStreamBuilder_setSampleRate") &&
             sym(open_stream, "AAudioStreamBuilder_openStream") &&
             sym(delete_builder, "AAudioStreamBuilder_delete") &&
             sym(request_start, "AAudioStream_requestStart") &&
             sym(write, "AAudioStream_write") && sym(close, "AAudioStream_close");
        return ok;
    }

    AAudioStream* Open(int rate) {
        if (!Load()) {
            return nullptr;
        }
        AAudioStreamBuilder* b = nullptr;
        if (create_builder(&b) != AAUDIO_OK || !b) {
            return nullptr;
        }
        set_direction(b, AAUDIO_DIRECTION_OUTPUT);
        set_sharing(b, AAUDIO_SHARING_MODE_SHARED);
        set_perf(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        set_format(b, AAUDIO_FORMAT_PCM_I16);
        set_channels(b, 2);
        set_rate(b, rate);
        AAudioStream* stream = nullptr;
        const aaudio_result_t res = open_stream(b, &stream);
        delete_builder(b);
        if (res != AAUDIO_OK || !stream) {
            return nullptr;
        }
        if (request_start(stream) != AAUDIO_OK) {
            close(stream);
            return nullptr;
        }
        return stream;
    }
};
#endif

void Run() {
    Player& p = P();
    bool loaded = false;
    int rate = kSynthRate;
    std::array<Clip, kCueCount> cues{};
#ifdef HAVE_SDL2
    bool audio_init = false;
    bool audio_failed = false;
    SDL_AudioDeviceID device = 0;
#elif defined(__ANDROID__)
    AAudioApi aa;
    AAudioStream* stream = nullptr;
    bool audio_failed = false;
#endif
    auto last = std::chrono::steady_clock::now();
    std::unique_lock lock{p.mutex};
    while (!p.quit) {
#ifdef HAVE_SDL2
        const bool open = device != 0;
#elif defined(__ANDROID__)
        const bool open = stream != nullptr;
#else
        const bool open = false;
#endif
        if (open) {
            p.cv.wait_until(lock, last + kIdle,
                            [&p] { return p.quit || p.has_cue || p.prepare; });
        } else {
            p.cv.wait(lock, [&p] { return p.quit || p.has_cue || p.prepare; });
        }
        if (p.quit) {
            break;
        }
        const bool play = std::exchange(p.has_cue, false);
        const Cue cue = p.pending_cue;
        const bool wanted = play || std::exchange(p.prepare, false);
        lock.unlock();
        if (wanted) {
            last = std::chrono::steady_clock::now();
        }
        if (wanted && !loaded) {
            loaded = true;
            cues = BuildCues(rate);
        }
        const std::size_t idx =
            static_cast<std::size_t>(cue) < kCueCount ? static_cast<std::size_t>(cue) : 0u;
#ifdef HAVE_SDL2
        if (wanted && !audio_failed && device == 0) {
            if (!audio_init) {
                audio_init = SDL_InitSubSystem(SDL_INIT_AUDIO) == 0;
                if (!audio_init) {
                    LOG_WARNING(Frontend, "xr: menu sound: no SDL audio: {}", SDL_GetError());
                    audio_failed = true;
                }
            }
            if (audio_init) {
                SDL_AudioSpec want{};
                want.freq = rate;
                want.format = AUDIO_S16SYS;
                want.channels = 2;
                want.samples = 512;
                device = SDL_OpenAudioDevice(nullptr, 0, &want, nullptr, 0);
                if (device == 0) {
                    LOG_WARNING(Frontend, "xr: menu sound: no audio device: {}", SDL_GetError());
                } else {
                    SDL_PauseAudioDevice(device, 0);
                }
            }
        }
        if (play && device != 0 && !cues[idx].samples.empty()) {
            SDL_ClearQueuedAudio(device);
            SDL_QueueAudio(device, cues[idx].samples.data(),
                           static_cast<Uint32>(cues[idx].samples.size() * sizeof(int16_t)));
        }
        if (!wanted && device != 0 && std::chrono::steady_clock::now() - last >= kIdle) {
            SDL_CloseAudioDevice(device);
            device = 0;
        }
#elif defined(__ANDROID__)
        if (wanted && !audio_failed && !stream) {
            stream = aa.Open(rate);
            if (!stream) {
                LOG_WARNING(Frontend, "xr: menu sound: AAudio stream open failed");
                audio_failed = true;
            }
        }
        if (play && stream && !cues[idx].samples.empty()) {
            const int32_t frames = static_cast<int32_t>(cues[idx].samples.size() / 2);
            aa.write(stream, cues[idx].samples.data(), frames, 50'000'000LL);
        }
        if (!wanted && stream && std::chrono::steady_clock::now() - last >= kIdle) {
            aa.close(stream);
            stream = nullptr;
        }
#else
        (void)play;
        (void)idx;
#endif
        lock.lock();
    }
#ifdef HAVE_SDL2
    if (device != 0) {
        SDL_CloseAudioDevice(device);
    }
    if (audio_init) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
#elif defined(__ANDROID__)
    if (stream) {
        aa.close(stream);
    }
#endif
}

void Signal(bool play, Cue cue) {
    Player& p = P();
    {
        std::scoped_lock lock{p.mutex};
        if (!p.started) {
            p.started = true;
            p.quit = false;
            p.thread = std::thread(Run);
        }
        if (play) {
            p.has_cue = true;
            p.pending_cue = cue;
        } else {
            p.prepare = true;
        }
    }
    p.cv.notify_one();
}

} // namespace

void Prepare() {
    if (!Settings::values.vr_menu_sounds.GetValue()) {
        return;
    }
    Signal(false, Cue::Click);
}

void Play(Cue cue) {
    if (!Settings::values.vr_menu_sounds.GetValue()) {
        return;
    }
    Signal(true, cue);
}

void PlayClick() {
    Play(Cue::Click);
}

void Shutdown() {
    Player& p = P();
    {
        std::scoped_lock lock{p.mutex};
        if (!p.started) {
            return;
        }
        p.quit = true;
    }
    p.cv.notify_one();
    if (p.thread.joinable()) {
        p.thread.join();
    }
    std::scoped_lock lock{p.mutex};
    p.started = false;
}

} // namespace FrameXr::UiSound
