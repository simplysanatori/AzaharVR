// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Internal: the state behind frame_xr.h. session.cpp makes and destroys the
// instance, session, spaces and the screen swapchains (VideoCore::XrScreenSink);
// app.cpp runs the frame loop thread and the public extension points.
//
// VR <-> flat: the Vulkan device lives for the whole run; the session (with its spaces,
// swapchains and the UI's actions and overlay chains) is made by CreateSession and ended by
// DestroySession, both on the XR thread once it runs. AzaharFrame flat2: the XrInstance goes with
// its session and VR again makes a new one (RenewInstance; instance_policy.h says why). `chains_mutex` keeps the renderer's
// swapchain calls out while DestroySession destroys the swapchains, and `generation` tells
// the renderer to drop what it made of their images.

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <thread>
#include <vector>

#include "common/frame_log_gate.h" // AzaharFrame bfidr
#include "common/frame_product.h"
#include "frame_xr/frame_xr.h"
#include "frame_xr/hud.h" // AzaharFrame vrqol
#include "frame_xr/power_layers.h" // AzaharFrame kiupowers
#include "frame_xr/pokedaisy_layer.h" // Optional PokeDaisy 3DS companion
#include "frame_xr/input/head_follow.h"
#include "frame_xr/instance_policy.h" // AzaharFrame flat2
#include "frame_xr/local_origin.h" // AzaharVR pcfloor
#include "frame_xr/pacing.h" // AzaharFrame pacing
#include "frame_xr/perf_line.h" // AzaharFrame bfidr
#include "frame_xr/refresh_rate.h"
#include "frame_xr/screens_state.h"
#include "frame_xr/vulkan_bridge.h"

namespace FrameXr {

constexpr std::size_t kScreens = static_cast<std::size_t>(VideoCore::XrScreen::Count);

/// Guards the renderer's VkQueue for the OpenXR calls that may use it.
/// How long each call waited for the lock is kept for the caller's thread (LastWaitUs) and,
/// on the XR thread (MarkXrThread), as a per-second maximum for its summary line.
class QueueLock {
public:
    void Set(std::mutex* mutex) {
        std::scoped_lock lock{registry};
        queue = mutex;
    }
    template <typename F>
    auto With(F&& f) {
        const auto asked = std::chrono::steady_clock::now();
        std::scoped_lock lock{registry};
        if (queue) {
            std::scoped_lock queue_lock{*queue};
            NoteWait(asked);
            return f();
        }
        NoteWait(asked);
        return f();
    }
    /// The wait of this thread's last With call, in microseconds.
    static uint64_t LastWaitUs() {
        return last_wait_us;
    }
    /// The frame loop's thread: its waits count for TakeMaxWaitUs.
    static void MarkXrThread() {
        xr_thread = true;
    }
    uint64_t TakeMaxWaitUs() {
        return max_wait_us.exchange(0, std::memory_order_relaxed);
    }

private:
    void NoteWait(std::chrono::steady_clock::time_point asked) {
        last_wait_us = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - asked)
                .count());
        if (!xr_thread) {
            return;
        }
        uint64_t prev = max_wait_us.load(std::memory_order_relaxed);
        while (last_wait_us > prev &&
               !max_wait_us.compare_exchange_weak(prev, last_wait_us, std::memory_order_relaxed)) {
        }
    }

    std::mutex registry;
    std::mutex* queue = nullptr;
    std::atomic<uint64_t> max_wait_us{0};
    static inline thread_local uint64_t last_wait_us = 0;
    static inline thread_local bool xr_thread = false;
};

struct ScreenChain {
    XrSwapchain handle = XR_NULL_HANDLE;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<VkImage> images;
    uint32_t index = 0;      ///< the image last acquired
    bool acquired = false;   ///< an image is acquired and not yet waited for
    bool waited = false;     ///< an image is waited for and not yet released
    bool has_image = false;  ///< released at least once since made (may be shown)
    /// AzaharFrame doubling: the game frame (Runtime::release_serial) of the image released last.
    uint64_t frame_serial = 0;
    /// AzaharVR: FrameEnds' count when the image shown last was released (frame_ends.h).
    uint64_t released_at = 0;
    /// AzaharFrame frameblack: releases in a row with no xrEndFrame between them, up to the last.
    uint32_t unsent_run = 0;
    /// AzaharFrame projscreen: the index of the image released last (`index` moves on as soon as
    /// the renderer acquires the next one); under screens_mutex.
    uint32_t shown_index = 0;
    /// Of the image released last, XrContentPose's of this screen: what its picture is cut for,
    /// and whether it is one for each eye (the bottom screen's; the top one's is top_stereo).
    float layer_shift = 0.0f;
    bool both_eyes = false;
    void NoteContent(const VideoCore::XrContentPose& content, bool bottom) {
        layer_shift = bottom ? content.bottom_shift : content.layer_shift;
        both_eyes = bottom && content.bottom_stereo;
    }
};

/// Where one display frame's time went (milliseconds), from one xrWaitFrame return to the next.
struct LoopPhases {
    double period_ms = 0;
    double begin_lock_ms = 0, begin_ms = 0; ///< xrBeginFrame: waiting for the queue lock, the call
    double frame_ms = 0;                    ///< views, callbacks, controls, panels
    /// AzaharVR xreblue: frame_ms split (the XR Elite's 35-75 ms stalls): xrLocateViews and
    /// xrLocateSpace, the frame callbacks (Immersive::OnFrame), and VrUi::Frame's input
    /// (xrSyncActions, hands, gaze), screen/menu frame and visuals (models' pass, beams).
    double views_ms = 0, callbacks_ms = 0, ui_input_ms = 0, ui_screens_ms = 0, ui_visuals_ms = 0;
    double screens_lock_ms = 0, layers_ms = 0;
    double end_lock_ms = 0, end_ms = 0;     ///< xrEndFrame: waiting for the queue lock, the call
    double poll_ms = 0, wait_ms = 0;        ///< xrPollEvent and the session, xrWaitFrame
};

struct Stats {
    std::atomic<uint32_t> display_frames{0};
    std::atomic<uint32_t> releases[kScreens]{};
    std::atomic<uint32_t> late[kScreens]{}; ///< frames drawn aside (spilled), not waited for
    std::atomic<uint32_t> spill_shown{0};    ///< spilled frames copied in and released
    std::atomic<uint32_t> spill_replaced{0}; ///< spilled frames dropped for a newer one
    std::atomic<uint32_t> emu_waits{0};      ///< the emu thread waited for the XR side
    std::atomic<uint32_t> emu_wait_us_max{0};
    std::atomic<uint32_t> unfinished[kScreens]{};
    std::atomic<uint32_t> skipped_acquires{0};
    std::atomic<uint32_t> end_frame_errors{0};
    /// AzaharFrame frameblack (frame_ends.h): releases with no xrEndFrame since the one before,
    /// per screen; acquires that waited for an xrEndFrame, and those whose wait ran out.
    std::atomic<uint32_t> unsent_releases[kScreens]{};
    std::atomic<uint32_t> end_waits{0};
    std::atomic<uint32_t> end_wait_timeouts{0};
    /// AzaharFrame doubling: frames ended with the two eyes' top images from different game
    /// frames (separate swapchains only; never with set releases or a packed top screen).
    std::atomic<uint32_t> eyes_mixed{0};
    // Emulated frames: time between the renderer's XR frames (emu thread).
    std::atomic<uint32_t> emu_frames{0};
    std::atomic<uint64_t> emu_frame_us_sum{0};
    std::atomic<uint32_t> emu_frame_us_max{0};
    // The desktop window drawn and presented (once a second in VR; every game frame in flat).
    std::atomic<uint32_t> window_presents{0};
    std::atomic<uint64_t> window_us_sum{0};
    std::atomic<uint32_t> window_us_max{0};
};

class VrUi;

class Runtime final : public VideoCore::XrScreenSink {
public:
    Runtime();
    ~Runtime() override;

    // session.cpp
    /// The instance, the system and the Vulkan device (once per run).
    bool CreateInstance(const StartOptions& options);
    StartProblem start_problem = StartProblem::None; ///< AzaharVR: why CreateInstance was false
    /// A session with its spaces and the UI's XR parts. False: none (all undone).
    bool CreateSession();
    /// Ends what CreateSession made; the instance and device stay. XR thread (or no thread).
    void DestroySession();
    /// AzaharFrame flat2: before a session, a new XrInstance when the policy asks for one (none,
    /// or the current one had its session), on the Vulkan device made at start. False: none.
    bool RenewInstance();
    /// AzaharFrame flat2: the XrInstance (no session may be left). The device stays.
    void DestroyXrInstance();
    /// Everything.
    void Destroy();
    bool HasExtension(const char* name) const;
    /// True when the runtime offers passthrough via alpha blend, XR_FB_passthrough, or
    /// XR_HTC_passthrough.
    /// The PC build takes the alpha blend mode where a runtime has both (SteamVR's for the Frame
    /// works that way); the standalone Quest offers the mode but shows the room by its extension.
    bool ExtensionPassthroughAvailable() const {
        return (fb_passthrough_supported || htc_passthrough_supported) &&
               !(Common::FrameProduct::kPc && alpha_blend_supported);
    }
    bool PassthroughSupported() const {
        return alpha_blend_supported || ExtensionPassthroughAvailable() ||
               OpaqueAlphaPassthrough();
    }
    /// AzaharVR pcpt: Background Passthrough by the picture's alpha under the opaque blend mode
    /// (test_switches.h kPassthroughAlphaSwitch; PC only, off unless the switch is set).
    bool OpaqueAlphaPassthrough() const;
    bool HtcPassthroughActive() const {
        return htc_passthrough != XR_NULL_HANDLE;
    }
    /// XR thread: starts/pauses extension passthrough (XR_FB_passthrough / XR_HTC_passthrough)
    /// to match `want`, and returns true when an extension passthrough layer is ready to submit.
    bool SyncExtensionPassthrough(bool want);
    /// AzaharFrame integ9: AZAHARFRAME_XR_REFRESH_RATE (a test switch, live): asks the runtime
    /// for that refresh rate (XR_FB_display_refresh_rate), or, unset, for the one the session
    /// started with. XR thread, with a session.
    void RequestRefreshRate();
    /// AzaharVR: Refresh Rate as it is now (Off / Auto / fixed Hz, per game, live). XR thread.
    void FollowRefreshRate(bool game_live, bool motion_clarity_on, double dt_sec);

    // XrScreenSink (emu thread / renderer release thread)
    bool IsActive() const override;
    VkFormat SwapchainFormat() const override;
    bool EnsureSwapchain(VideoCore::XrScreen screen, uint32_t width, uint32_t height) override;
    uint32_t SwapchainImages(VideoCore::XrScreen screen, VkImage* images,
                             uint32_t capacity) override;
    int32_t Acquire(VideoCore::XrScreen screen) override;
    void Release(VideoCore::XrScreen screen, bool gpu_finished) override;
    void ReleaseFrame(bool gpu_finished, const VideoCore::XrContentPose& content) override;
    void WaitPresentSlot(uint64_t game_swaps) override; // AzaharFrame pacing
    bool PackedTop() const override;
    bool TopStereo() const override;
    void SetTopStereo(bool stereo) override;
    /// AzaharFrame fixa: Match Bottom Screen Brightness's dim for the bottom screen's next pictures
    /// (the shader method; motion_clarity.h DimMethod), set by the frame loop each refresh.
    float ScreenDim(VideoCore::XrScreen screen) const override {
        return screen == VideoCore::XrScreen::Bottom ? shader_dim_bottom.load() : 1.0f;
    }
    std::atomic<float> shader_dim_bottom{1.0f};
    /// AzaharFrame kiu131: Bottom Screen Opacity for the bottom screen's next pictures.
    float ScreenAlpha(VideoCore::XrScreen screen) const override {
        return screen == VideoCore::XrScreen::Bottom ? shader_alpha_bottom.load() : 1.0f;
    }
    std::atomic<float> shader_alpha_bottom{1.0f};
    void SetQueueMutex(std::mutex* mutex) override;
    void SetScreensLive(bool live) override;
    void SetScreensRemade(bool remade) override;
    void NoteLateRelease(VideoCore::XrScreen screen) override;
    void NoteEmuFrame() override;
    void NoteSpillShown() override;
    void NoteSpillReplaced() override;
    void NoteEmuWait(uint32_t us) override;
    uint64_t SwapchainGeneration() const override;
    void NoteWindowPresent(uint32_t cpu_us) override;

    // app.cpp
    void StartThread();
    void StopThread();

    XrInstance instance = XR_NULL_HANDLE;
    XrSystemId system = XR_NULL_SYSTEM_ID;
    XrSession session = XR_NULL_HANDLE;
    XrSpace local_space = XR_NULL_HANDLE;
    XrSpace view_space = XR_NULL_HANDLE;
    /// AzaharVR pcfloor: how much higher than the runtime's LOCAL `local_space` is (PC only, else
    /// always 0), and the runtime's STAGE, whose origin is the floor (null: it has none). XR
    /// thread.
    LocalOrigin local_origin;
    XrSpace stage_space = XR_NULL_HANDLE;
    std::vector<XrSpace> retired_local_spaces; ///< the ones a raise replaced (DestroySession)
    std::unique_ptr<VulkanBridge> vulkan;
    std::unique_ptr<VrUi> ui; ///< controllers, picker, pointer (controls.cpp)
    Hud hud;                  ///< passthrough background and toasts (hud.cpp)
    PowerLayers power_layers; ///< AzaharFrame kiupowers
    PokeDaisyLayer pokedaisy_layer; ///< Optional PokeDaisy 3DS companion
    bool alpha_blend_supported = false; ///< the runtime offers XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND
    bool fb_passthrough_supported = false;  ///< XR_FB_passthrough (Meta Quest)
    bool htc_passthrough_supported = false; ///< XR_HTC_passthrough (HTC VIVE XR Elite)
    /// AzaharVR xrept: frames Passthrough has been wanted before XR_HTC_passthrough is made (it
    /// waits for the session to settle; issue #9).
    uint32_t htc_wanted_frames = 0;
    XrPassthroughFB fb_passthrough = XR_NULL_HANDLE;
    XrPassthroughLayerFB fb_passthrough_layer = XR_NULL_HANDLE;
    bool fb_passthrough_running = false;
    uint32_t fb_start_failed_frames = 0; ///< since its start last failed; 0: it has not
    XrPassthroughHTC htc_passthrough = XR_NULL_HANDLE;
    // AzaharVR ptguard (passthrough_guard.h): checked once; when it last started; marker gone
    bool pt_guard_checked = false;
    bool pt_guard_on = false;
    bool pt_guard_proven = false;
    std::chrono::steady_clock::time_point pt_guard_since{};
    std::vector<std::string> enabled_extensions; ///< chosen once, the same for every instance
    StartOptions start_options;                  ///< AzaharFrame flat2: for a new instance
    InstanceSessions instance_sessions;          ///< AzaharFrame flat2 (XR thread once it runs)
    /// AzaharFrame flat2: where the frame loop is, for a stop that it does not answer.
    std::atomic<const char*> loop_phase{"not started"};
    VkFormat swapchain_format = VK_FORMAT_UNDEFINED;

    // Swapchains: screens_mutex guards the handles against recreation while the
    // XR thread submits them (held across xrEndFrame).
    mutable std::mutex screens_mutex;
    std::array<ScreenChain, kScreens> screens;
    ScreensState screens_state;
    /// AzaharFrame flash3: per screen, the swapchain a new one replaced, kept with its last
    /// picture on view until the new one has one (screen_handover.h), and the refreshes it has
    /// been kept; under screens_mutex.
    std::array<ScreenChain, kScreens> old_screens;
    std::array<uint32_t, kScreens> old_kept{};
    /// AzaharFrame flash3: the swapchain a screen's layer shows this refresh (its own, or the old
    /// one while the new one has no picture); under screens_mutex.
    const ScreenChain& LayerChain(std::size_t i) const;
    /// AzaharFrame flash3: once a refresh before the layers (XR thread, under screens_mutex):
    /// drops the old swapchains whose time is over (ScreenHandover::DropOld); `all`: every one.
    void DropOldScreens(bool all);

    // AzaharFrame doubling (all three read once, at construction; see DOUBLING in IMMERSIVE.md).
    /// AZAHARFRAME_XR_SET_RELEASE (default 1): ReleaseFrame releases every screen under
    /// screens_mutex, so an xrEndFrame sees all of one game frame or all of the one before.
    bool set_release = true;
    /// AZAHARFRAME_XR_PACKED (default 1): both top screen images in the TopLeft swapchain.
    bool packed_top = true;
    /// True for stereoscopic primary screen (3DS); false for monoscopic cores (GBA/GB/DS).
    std::atomic<bool> top_stereo{true};
    /// Game frames released (ReleaseFrame), the serial of the newest (the handoff thread's).
    uint64_t release_serial = 0;
    /// AzaharFrame flash: the game picture of the next release (ShownPicture::picture), from
    /// WaitPresentSlot's swap count; 0 when it was not called (the handoff thread's).
    uint64_t release_picture = 0;
    /// The head pose of the picture released last (ShownContentPose); guarded by content_mutex,
    /// written under screens_mutex too with set releases.
    mutable std::mutex content_mutex;
    VideoCore::XrContentPose shown_content{};
    /// AzaharFrame heldquad: the last pictures released, with their release serial (the
    /// chains' frame_serial), newest at shown_next - 1; guarded by content_mutex
    /// (ShownPictures, PictureOnView).
    std::array<ShownPicture, kShownPictures> shown_pictures{};
    std::size_t shown_next = 0;
    /// AzaharFrame imglag: the release serial the last xrEndFrame carried in its top screen
    /// layer, 0: none (written by the XR thread after each xrEndFrame; image_lag.h).
    std::atomic<uint64_t> sent_serial{0};
    /// projb: the projection pass has sampled a screen's swapchain images this session (the XR
    /// thread sets it, DestroySession clears it): EnsureSwapchain lets the queue go idle before it
    /// destroys a swapchain, so a pass still on the GPU never reads freed images.
    std::atomic<bool> proj_screens_used{false};
    /// AzaharFrame imglag: the fallbacks and silent mispairs, counted for the per-second line
    /// (ImageLagCounts): frames that left nothing sent, by reason (XR thread writes); refreshes the
    /// loop missed; xrEndFrames that may carry an image ahead of its serial (set releases off).
    std::array<std::atomic<uint32_t>, ImageLag::kNoneSentKinds> none_sent{};
    std::atomic<uint32_t> missed_refreshes{0};
    std::atomic<uint32_t> serial_trailing{0};
    /// AzaharFrame imglag: ReleaseFrame calls in progress outside screens_mutex (set releases off).
    std::atomic<uint32_t> releasing{0};
    XrTime last_display_time = 0; ///< AzaharFrame imglag: the last xrWaitFrame's (XR thread)
    /// AzaharFrame imglag: no xrEndFrame for this frame: nothing of it in the pipeline (XR thread).
    void NoEndFrame() {
        sent_serial = 0;
        none_sent[static_cast<std::size_t>(ImageLag::NoneSent::NoEndFrame)]++;
    }
    /// AzaharFrame imglag: the runtime's image lag in effect, 0 or 1 refresh (ImageLag::InEffect
    /// of the setting vr_xr_image_lag and the live switch AZAHARFRAME_XR_IMAGE_LAG).
    std::atomic<uint32_t> image_lag{ImageLag::kDefaultLag};
    std::string runtime_name; ///< AzaharFrame imglag: "SteamVR/OpenXR 2.19.3", for the log
    /// AzaharVR: the runtime shows a quad for one eye to both (vis/proj_path.h QuadsIgnoreEye).
    bool quads_ignore_eye = false;
    /// AzaharVR: InteractionProfileChanged events so far; the controls look the profile up anew
    /// when it moves (XR thread).
    std::atomic<uint32_t> profile_changes{0};
    /// AzaharFrame imglag: the image lag from the setting and the switch, logged when it changes
    /// (with the runtime's name and version, as the lag is the runtime's).
    void UpdateImageLag(const char* why);
    /// AzaharFrame pacing: the parity gate and the release phase (pacing.h).
    Pacing pacing;

    QueueLock queue_lock;
    std::chrono::steady_clock::time_point last_emu_frame{}; // emu thread only
    Stats stats;
    /// AzaharFrame menuux: the runtime's display period at the last xrWaitFrame (XR thread).
    XrDuration display_period_ns = 0;
    /// AzaharFrame bfidr: this second's facts for Dynamic Resolution's Black Frame Insertion rules
    /// (XR thread): refreshes it flashed the top screen on in a Full mode, refreshes it lit a late
    /// picture again on, the longest xrEndFrame call, and the most the top screen can show
    /// (DynamicResolution::ScreenFactor; 0: not known).
    struct BfiSecond {
        uint32_t flashing = 0, late_lit = 0;
        double end_max_ms = 0.0;
        double screen_sum = 0.0; ///< ScreenCoverage over the second's frames
        uint32_t screen_n = 0;
        uint32_t asked = 0; ///< frames the setting asked for it in a Full mode (RateGate on)
    } bfi_second;
    /// AzaharFrame bfidr: the runtime's recommended eye image (0: not asked yet).
    uint32_t eye_px_w = 0, eye_px_h = 0;
    /// AzaharFrame bfidr: the "xr: perf" line's seconds and when it is written (XR thread).
    PerfLine::Window perf_window;
    Common::FrameLog::ChangeGate perf_gate;
    float start_refresh_hz = 0.0f;  ///< AzaharFrame integ9: current target refresh rate
    float native_refresh_hz = 0.0f; ///< Startup refresh rate (restored when Refresh Rate = Off)
    int chosen_hz = 0;              ///< AzaharVR: Refresh Rate, as asked for last
    RefreshRate::AutoSelector auto_refresh;

    // Session state (XR thread writes, others read).
    std::atomic<XrSessionState> state{XR_SESSION_STATE_UNKNOWN};
    std::atomic<bool> running{false}; ///< between xrBeginSession and xrEndSession
    std::atomic<bool> lost{false};    ///< the instance is lost (the frame loop goes on flat)
    std::atomic<bool> session_ended{false}; ///< EXITING / LOSS_PENDING: DestroySession next
    std::atomic<bool> detaching{false};     ///< the session is being ended: no new XR images

    // VR <-> flat.
    std::atomic<bool> want_vr{true};
    std::atomic<bool> has_session{false}; ///< `session` is valid (read from other threads)
    std::atomic<bool> loop_alive{false};
    bool loop_abandoned = false; ///< AzaharFrame flat2: StopThread gave up on a stuck loop
    std::atomic<uint64_t> generation{1};
    std::shared_mutex chains_mutex; ///< shared: renderer swapchain calls; unique: DestroySession

    // Extension points (app.cpp).
    std::mutex callbacks_mutex;
    int next_id = 1;
    std::map<int, FrameCallback> frame_callbacks;
    std::map<int, StateCallback> state_callbacks;
    std::mutex quads_mutex;
    std::map<int, Quad> quads;
    std::mutex pose_mutex;
    ViewPose view_pose;
    std::mutex placement_mutex;
    ScreenPlacement placement;
    Input::HeadFollow head_follow; ///< Lock to Head; the frame loop's own (LocateViews)

private:
    /// AzaharFrame frameblack: counts a release against FrameEnds (frame_ends.h).
    void NoteRelease(ScreenChain& chain, std::size_t i);
    /// The XrInstance and its system; `renew`: the extensions chosen the first time.
    bool CreateXrInstance(bool renew);
    void FrameLoop();
    void FlatStep(double& log_seconds);
    void LogFlatSummary(double seconds);
    bool PollEvents();
    void OnState(XrSessionState new_state);
    void LevelLocalSpace(XrTime time); // AzaharVR pcfloor
    void LocateViews(XrTime time);
    void LogSummary(double seconds, double wait_avg_ms, double wait_max_ms,
                    const LoopPhases& worst);
    void NoteLoopPeriod(const LoopPhases& phases, LoopPhases& worst, XrDuration period_ns);
    /// AzaharFrame bfidr: the threads' CPU read off the frame loop; with a window, the perf line.
    static void PerfRead(std::optional<PerfLine::Window> window);

    std::thread thread;
    std::atomic<bool> stop{false};
};

Runtime* GetRuntime();

/// Internal seams for InputBridge / VrUi (implemented in app.cpp).
bool HasAltInputSink();
void DeliverAltInput(const Common::AltCore::InputState& state);
float GetRumbleStrength();

} // namespace FrameXr
