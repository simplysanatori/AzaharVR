// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <vector>

#include "frame_xr/gaze_dimmer.h"
#include "frame_xr/input/reticle.h"
#include "frame_xr/refresh_rate.h"
#include "frame_xr/ui_sound.h"
#include "frame_xr/vis/frame_gen_logic.h"
#include "frame_xr/vis/proj_path.h"
#include "frame_xr/vis/thermal_stats.h"
#include "video_core/renderer_vulkan/vk_foveation.h"
#include "video_core/vr_depth_shift.h"
#include "video_core/vr_gaze.h"

TEST_CASE("Eye-tracked auto-convergence gaze UV and probe rect", "[frame_xr][steam_frame]") {
    namespace G = VideoCore::Gaze;
    G::g_valid.store(false);
    G::PublishTopUv(false, 0.5f, 0.5f);

    float u = 0.0f, v = 0.0f;
    CHECK_FALSE(G::TopScreenPoint(u, v));
    CHECK(u == Catch::Approx(0.5f));
    CHECK(v == Catch::Approx(0.5f));

    G::PublishTopUv(true, 0.25f, 0.75f);
    CHECK(G::TopScreenPoint(u, v));
    CHECK(u == Catch::Approx(0.25f));
    CHECK(v == Catch::Approx(0.75f));

    // Probe rectangle centred near left/bottom edge stays clamped inside [0, 240] x [0, 400]
    float rx0 = 0, ry0 = 0, rx1 = 0, ry1 = 0;
    G::ProbeRectFor(0.02f, 0.98f, 0.0f, 0.0f, 240.0f, 400.0f, 0.15f, rx0, ry0, rx1, ry1);
    CHECK(rx0 == Catch::Approx(0.0f));
    CHECK(rx1 == Catch::Approx(240.0f * 0.30f));
    CHECK(ry0 == Catch::Approx(400.0f * 0.70f));
    CHECK(ry1 == Catch::Approx(400.0f));

    // Gaze tangents smooth and round-trip cleanly
    G::Publish(true, 0.2f, -0.1f, G::Source::Ext);
    float tx = 0.0f, ty = 0.0f;
    CHECK(G::Tangents(tx, ty));
    CHECK(tx == Catch::Approx(0.2f));
    CHECK(ty == Catch::Approx(-0.1f));

    // Clean up global atomics
    G::Publish(false, 0.0f, 0.0f, G::Source::None);
    G::PublishTopUv(false, 0.5f, 0.5f);
}

TEST_CASE("Zero-stall fragment density map offset quantization", "[frame_xr][steam_frame]") {
    namespace F = VideoCore::Foveation;

    // Centre gaze -> zero offset
    const auto center = F::ComputeDensityOffset(0.5f, 0.5f, 960, 1600, 8, 8);
    CHECK(center.x == 0);
    CHECK(center.y == 0);

    // Gaze to the right/down -> positive offset, quantized to 8px granularity
    const auto right_down = F::ComputeDensityOffset(0.75f, 0.625f, 960, 1600, 8, 8);
    CHECK(right_down.x == 240);
    CHECK(right_down.y == 200);
    CHECK(right_down.x % 8 == 0);
    CHECK(right_down.y % 8 == 0);

    // Arbitrary gaze quantized cleanly to 16px granularity and clamped to [0, 1]
    const auto clamped = F::ComputeDensityOffset(-0.5f, 1.8f, 960, 1600, 16, 16);
    CHECK(clamped.x == -480);
    CHECK(clamped.y == 800);
    CHECK(clamped.x % 16 == 0);
    CHECK(clamped.y % 16 == 0);
}

// Dim Amount (vr_gaze_dim_amount): 70 % is the brightness it always dimmed to; others dim to
// theirs in the same time.
TEST_CASE("GazeDimmer: Dim Amount sets how dim it gets", "[frame_xr][steam_frame]") {
    using FrameXr::GazeDimmer;
    CHECK(GazeDimmer::DimBrightnessFor(70) == Catch::Approx(GazeDimmer::kDimBrightness));
    CHECK(GazeDimmer::DimBrightnessFor(10) == Catch::Approx(0.90f));
    CHECK(GazeDimmer::DimBrightnessFor(90) == Catch::Approx(0.10f));
    CHECK(GazeDimmer::DimBrightnessFor(0) == Catch::Approx(1.0f));    // no dim
    CHECK(GazeDimmer::DimBrightnessFor(100) == Catch::Approx(0.0f));  // black
    CHECK(GazeDimmer::DimBrightnessFor(150) == Catch::Approx(0.0f));  // clamped
    for (const unsigned amount : {10u, 40u, 90u}) {
        GazeDimmer dimmer;
        const float dim = GazeDimmer::DimBrightnessFor(amount);
        for (int i = 0; i < 9; ++i) { // the 0.45 s hold, then the 0.35 s fade
            dimmer.Update(true, false, true, false, 0.10f, dim);
        }
        CHECK(dimmer.brightness() == Catch::Approx(dim));
        dimmer.Update(true, true, true, false, 0.10f, dim); // a glance: bright in 0.10 s
        CHECK(dimmer.brightness() == Catch::Approx(1.0f));
    }
}

TEST_CASE("GazeDimmer dims away, holds through blinks, wakes fast, and fail-safes",
          "[frame_xr][steam_frame]") {
    FrameXr::GazeDimmer dimmer;
    CHECK(dimmer.brightness() == Catch::Approx(1.0f));

    // Margin check
    CHECK(FrameXr::GazeDimmer::WithinLookMargin(true, 0.5f, 0.5f));
    CHECK(FrameXr::GazeDimmer::WithinLookMargin(true, -0.15f, 1.15f));
    CHECK_FALSE(FrameXr::GazeDimmer::WithinLookMargin(true, -0.30f, 0.5f));
    CHECK_FALSE(FrameXr::GazeDimmer::WithinLookMargin(false, 0.5f, 0.5f));

    // Look away from secondary screen: stays bright during 0.45s grace hold
    for (int i = 0; i < 4; ++i) {
        dimmer.Update(true, false, true, false, 0.10f);
    }
    CHECK(dimmer.brightness() == Catch::Approx(1.0f));

    // After grace hold + 0.40s dim ramp, reaches kDimBrightness (0.30)
    for (int i = 0; i < 6; ++i) {
        dimmer.Update(true, false, true, false, 0.10f);
    }
    CHECK(dimmer.brightness() == Catch::Approx(FrameXr::GazeDimmer::kDimBrightness));

    // Short blink (0.25s invalid gaze) while dimmed holds steady (does not flash bright)
    dimmer.Update(true, false, false, false, 0.25f);
    CHECK(dimmer.brightness() == Catch::Approx(FrameXr::GazeDimmer::kDimBrightness));

    // Prolonged lost tracking (>0.65s) fail-safes back to full brightness
    for (int i = 0; i < 8; ++i) {
        dimmer.Update(true, false, false, false, 0.10f);
    }
    CHECK(dimmer.brightness() == Catch::Approx(1.0f));

    // Dim down again, then glance at secondary screen -> wakes to 1.0 in ~0.10s
    for (int i = 0; i < 10; ++i) {
        dimmer.Update(true, false, true, false, 0.10f);
    }
    CHECK(dimmer.brightness() == Catch::Approx(FrameXr::GazeDimmer::kDimBrightness));
    dimmer.Update(true, true, true, false, 0.11f);
    CHECK(dimmer.brightness() == Catch::Approx(1.0f));

    // Force-bright (menu open / screens swapped) always returns to 1.0
    for (int i = 0; i < 10; ++i) {
        dimmer.Update(true, false, true, false, 0.10f);
    }
    dimmer.Update(true, false, true, true, 0.15f);
    CHECK(dimmer.brightness() == Catch::Approx(1.0f));
}

TEST_CASE("Auto Refresh-Rate Matching supports 72-144 Hz, Off, Auto, and 3s hysteresis",
          "[frame_xr][steam_frame]") {
    namespace RR = FrameXr::RefreshRate;
    const unsigned frame_mask = RR::Mask(std::vector<float>{72.0f, 90.0f, 120.0f, 144.0f});
    CHECK(frame_mask == 15u);
    CHECK(RR::Shown(frame_mask));
    CHECK(RR::HzOf(frame_mask, 0) == RR::kOffSetting);
    CHECK(RR::HzOf(frame_mask, 1) == RR::kAutoSetting);
    CHECK(RR::HzOf(frame_mask, 2) == 72);
    CHECK(RR::HzOf(frame_mask, 5) == 144);
    CHECK(RR::IndexOf(frame_mask, 0) == 0);
    CHECK(RR::IndexOf(frame_mask, 1) == 1);
    CHECK(RR::IndexOf(frame_mask, 144) == 5);

    // Pure target selection: 60 FPS -> 120 Hz (exact 2:1), 30 FPS -> 90 Hz (exact 3:1), BFI -> 120
    CHECK(RR::AutoTargetHz(frame_mask, 60.0f, false) == 120);
    CHECK(RR::AutoTargetHz(frame_mask, 30.0f, false) == 90);
    CHECK(RR::AutoTargetHz(frame_mask, 30.0f, true) == 120);
    const unsigned hz_72_120 = RR::Mask(std::vector<float>{72.0f, 120.0f});
    CHECK(RR::AutoTargetHz(hz_72_120, 30.0f, false) == 120);

    // Stateful hysteresis: starts at 30 FPS (90 Hz), ignores 1s blip, switches to 120 Hz after 3s
    RR::AutoSelector sel;
    std::uint64_t swaps = 0;
    // Run 1.2s at 30 FPS
    for (int i = 0; i < 12; ++i) {
        swaps += 3;
        sel.Update(frame_mask, swaps, true, false, 0.1);
    }
    CHECK(sel.Update(frame_mask, swaps, true, false, 0.05) == 90);

    // 1.5s at 60 FPS -> not switched yet (hysteresis is 3.0s)
    for (int i = 0; i < 15; ++i) {
        swaps += 6;
        sel.Update(frame_mask, swaps, true, false, 0.1);
    }
    CHECK(sel.Update(frame_mask, swaps, true, false, 0.05) == 90);

    // Another 3.0s at 60 FPS -> switches cleanly to 120 Hz
    for (int i = 0; i < 30; ++i) {
        swaps += 6;
        sel.Update(frame_mask, swaps, true, false, 0.1);
    }
    CHECK(sel.Update(frame_mask, swaps, true, false, 0.05) == 120);
}

TEST_CASE("EyeGaze reticle mode maps cleanly and takes no controller hand",
          "[frame_xr][steam_frame]") {
    using namespace FrameXr::Input;
    CHECK(ReticleHandFrom(4) == ReticleHand::EyeGaze);
    CHECK(ReticleHandIndex(ReticleHand::EyeGaze) == -1);
    InputFrame in;
    in.hand[0].active = true;
    in.hand[1].active = true;
    CHECK(ReticleDrivingHand(ReticleHand::EyeGaze, true, in) == -1);
}

TEST_CASE("EyeConvergenceEase scales smoothly from slow glide to snappy",
          "[frame_xr][steam_frame]") {
    namespace DS = VideoCore::DepthShift;
    const float slow = DS::EyeConvergenceEase(5);
    const float def = DS::EyeConvergenceEase(25);
    const float fast = DS::EyeConvergenceEase(100);
    CHECK(slow < def);
    CHECK(def < fast);
    CHECK(slow == Catch::Approx(0.0106f).margin(0.002f));
    CHECK(def == Catch::Approx(0.025f).margin(0.002f));
    CHECK(fast == Catch::Approx(0.25f).margin(0.002f));

    DS::ConvergenceEase ease;
    CHECK(ease.Add(0.5f, true, def) == Catch::Approx(0.5f));
    // Gentle step toward 1.0f at 25% speed (moves only ~2.5% per frame, not 15%)
    const float next = ease.Add(1.0f, true, def);
    CHECK(next > 0.505f);
    CHECK(next < 0.53f);
}

TEST_CASE("ThermalStats classifies CPU/GPU zones, parses millidegrees, and computes gauges",
          "[frame_xr][steam_frame]") {
    using namespace FrameXr::Vis;
    CHECK(ClassifyThermalZone("cpu-0-0") == ThermalZoneKind::Cpu);
    CHECK(ClassifyThermalZone("x86_pkg_temp") == ThermalZoneKind::Cpu);
    CHECK(ClassifyThermalZone("gpuss-0") == ThermalZoneKind::Gpu);
    CHECK(ClassifyThermalZone("gpu-thermal") == ThermalZoneKind::Gpu);
    CHECK(ClassifyThermalZone("battery") == ThermalZoneKind::Other);

    float c = 0.0f;
    CHECK(ParseThermalMilliC("54300\n", c));
    CHECK(c == Catch::Approx(54.3f));
    CHECK_FALSE(ParseThermalMilliC("-5000\n", c));
    CHECK_FALSE(ParseThermalMilliC("250000\n", c));
    CHECK_FALSE(ParseThermalMilliC("abc\n", c));

    CHECK(GaugeTone(55.0f, 75.0f, 88.0f) == 0);
    CHECK(GaugeTone(78.0f, 75.0f, 88.0f) == 1);
    CHECK(GaugeTone(90.0f, 75.0f, 88.0f) == 2);
    CHECK(GaugeFill(65.0f, 30.0f, 100.0f) == Catch::Approx(0.5f));
    CHECK(GaugeFill(15.0f, 30.0f, 100.0f) == Catch::Approx(0.0f));
    CHECK(GaugeFill(120.0f, 30.0f, 100.0f) == Catch::Approx(1.0f));
}

TEST_CASE("Lossless Scaling FrameGen pacer, target FPS, DLL paths, and projection path",
          "[frame_xr][steam_frame]") {
    using namespace FrameXr::Vis;
    CHECK_FALSE(FrameGenEnabled(0));
    CHECK(FrameGenEnabled(1));
    CHECK(FrameGenEnabled(5));
    CHECK(FrameGenFixedMultiplier(1) == 2);
    CHECK(FrameGenFixedMultiplier(2) == 3);
    CHECK(FrameGenTargetFps(3) == 60);
    CHECK(FrameGenTargetFps(4) == 90);
    CHECK(FrameGenTargetFps(5) == 120);
    CHECK(FrameGenFlowScale(10) == Catch::Approx(0.25f));
    CHECK(FrameGenFlowScale(75) == Catch::Approx(0.75f));
    CHECK(FrameGenFlowScale(150) == Catch::Approx(1.0f));

    // Fixed 3x (mode 2) on 30 FPS game (33.33ms) at 90 Hz (11.11ms ticks): slots 0 -> 1 -> 2
    FrameGenPacer p;
    constexpr int64_t k30 = 33'333'333;
    constexpr int64_t k60 = 16'666'667;
    constexpr int64_t k90 = 11'111'111;
    CHECK(p.OnGameFrame(100'000'000, 2) == 2);
    CHECK(p.OnGameFrame(100'000'000 + k30, 2) == 2);
    CHECK(p.PickSlot(100'000'000 + k30, true) == 0);
    CHECK(p.PickSlot(100'000'000 + k30 + k90, true) == 1);
    CHECK(p.PickSlot(100'000'000 + k30 + 2 * k90, true) == 2);
    // Paused / stalled game falls back to real frame (slot cur_ngen)
    CHECK(p.PickSlot(100'000'000 + k30 + 5 * k30, true) == 2);
    // Not warmed up -> real frame
    CHECK(p.PickSlot(100'000'000 + k30, false) == 2);

    // Target 120 FPS (mode 5) on 30 FPS game -> 3 generated frames (4x total!)
    FrameGenPacer p120;
    int64_t t = 1'000'000'000;
    for (int i = 0; i < 6; i++) {
        t += k30;
        p120.OnGameFrame(t, 5);
    }
    CHECK(p120.OnGameFrame(t + k30, 5) == 3);

    // Target 90 FPS (mode 4) on 60 FPS game -> fractional 1.5x (alternating 1 and 0 gens)
    FrameGenPacer p90;
    t = 1'000'000'000;
    for (int i = 0; i < 20; i++) {
        t += k60;
        p90.OnGameFrame(t, 4);
    }
    int sum_gens = 0;
    for (int i = 0; i < 6; i++) {
        t += k60;
        sum_gens += p90.OnGameFrame(t, 4);
    }
    CHECK(sum_gens == 3); // 6 game frames + 3 generated = 9 outputs (exact 1.5x = 90 FPS)

    // Target 60 FPS (mode 3) on 60 FPS game -> automatic bypass (0 gens)
    CHECK(p90.OnGameFrame(t + k60, 3) == 0);

    const auto linux_paths =
        CandidateLosslessDllPaths("/u/user/", "/u/profile", "/override/Lossless.dll", false);
    REQUIRE(linux_paths.size() >= 4);
    CHECK(linux_paths[0] == "/override/Lossless.dll");
    CHECK(linux_paths[1] == "/u/user/lsfg/Lossless.dll");

    const auto android_paths = CandidateLosslessDllPaths("/data/files", "", "", true);
    REQUIRE(android_paths.size() >= 3);
    CHECK(android_paths[0] == "/data/files/lsfg/Lossless.dll");

    // PathChoice routes through projection layer when frame_gen is active (unless clarity BFI)
    PathChoice pc;
    PathInputs pin;
    pin.game_on_view = true;
    pin.full_mode = false;
    pin.frame_gen = true;
    pin.clarity = false;
    CHECK(pc.Next(pin));
    CHECK(pc.Why() == PathWhy::FrameGen);
    pin.clarity = true;
    CHECK_FALSE(pc.Next(pin));

    // Display refresh cap (GameNative PR #2484 style): 60 FPS x2 on 90 Hz yields 60+30 = 90 FPS
    // (1 generated frame every other source frame), never wasting GPU on 120 FPS.
    FrameGenPacer p_cap90;
    t = 1'000'000'000;
    for (int i = 0; i < 20; i++) {
        t += k60;
        p_cap90.OnGameFrame(t, 1, 90.0f);
    }
    int cap90_gens = 0;
    for (int i = 0; i < 6; i++) {
        t += k60;
        cap90_gens += p_cap90.OnGameFrame(t, 1, 90.0f);
    }
    CHECK(cap90_gens == 3);

    // 40 FPS x2 on 60 Hz panel yields 40+20 = 60 FPS (1 generated frame every other source frame)
    constexpr int64_t k40 = 25'000'000;
    FrameGenPacer p_cap60;
    t = 1'000'000'000;
    for (int i = 0; i < 20; i++) {
        t += k40;
        p_cap60.OnGameFrame(t, 1, 60.0f);
    }
    int cap60_gens = 0;
    for (int i = 0; i < 6; i++) {
        t += k40;
        cap60_gens += p_cap60.OnGameFrame(t, 1, 60.0f);
    }
    CHECK(cap60_gens == 3);

    // Target 120 on a 72 Hz headset caps cleanly to 72 FPS (60 -> 72 = 1 gen every 5 source frames)
    FrameGenPacer p_cap72;
    t = 1'000'000'000;
    for (int i = 0; i < 20; i++) {
        t += k60;
        p_cap72.OnGameFrame(t, 5, 72.0f);
    }
    int cap72_gens = 0;
    for (int i = 0; i < 10; i++) {
        t += k60;
        cap72_gens += p_cap72.OnGameFrame(t, 5, 72.0f);
    }
    CHECK(cap72_gens == 2);

    // FrameGenRateCounter tracks unique generated + real frames over 1-second windows (30 -> 90 FPS)
    FrameGenRateCounter rc;
    bool pub = false;
    int64_t rt = 1'000'000'000;
    for (uint64_t f = 1; f <= 31; ++f) {
        pub |= rc.NotePresented(rt, f, 0, true);
        rt += k90;
        pub |= rc.NotePresented(rt, f, 1, true);
        rt += k90;
        pub |= rc.NotePresented(rt, f, 2, false);
        rt += k90;
    }
    REQUIRE(pub);
    CHECK(rc.published.generated_fps >= 58u);
    CHECK(rc.published.generated_fps <= 62u);
    CHECK(rc.published.total_fps >= 88u);
    CHECK(rc.published.total_fps <= 92u);

    // 30-in-60 game paced by unique picture serial (33.33ms intervals) at 120 Hz with Target 60:
    // generates 1 frame per unique picture (+30 -> 60 FPS total) instead of bypassing as 60 FPS.
    FrameGenPacer p30_t60;
    FrameGenRateCounter rc60;
    constexpr int64_t k120 = 8'333'333;
    int64_t t30 = 1'000'000'000;
    bool pub60 = false;
    for (uint64_t pic = 1; pic <= 36; ++pic) {
        const int ngen = p30_t60.OnGameFrame(t30, 3, 120.0f);
        if (pic >= 6) {
            CHECK(ngen == 1);
        }
        for (int r = 0; r < 4; ++r) {
            const int64_t now = t30 + r * k120;
            const int slot = p30_t60.PickSlot(now, pic >= 2 && ngen > 0);
            const bool is_gen = (pic >= 2 && ngen > 0 && slot < ngen);
            pub60 |= rc60.NotePresented(now, pic, is_gen ? slot : ngen, is_gen);
        }
        t30 += k30;
    }
    REQUIRE(pub60);
    CHECK(rc60.published.generated_fps >= 28u);
    CHECK(rc60.published.generated_fps <= 32u);
    CHECK(rc60.published.total_fps >= 58u);
    CHECK(rc60.published.total_fps <= 62u);
}

TEST_CASE("Stats HUD limiting factor classifier covers GPU, CPU, Thermal, and FPS Cap",
          "[frame_xr][steam_frame]") {
    using namespace FrameXr::Vis;
    {
        BottleneckInput in{};
        in.cpu_pct = 45.0f;
        in.gpu_pct = 96.0f;
        const auto v = ClassifyLimitingFactor(in);
        CHECK(std::string(v.label) == "GPU");
        CHECK(v.tone == 2);
    }
    {
        BottleneckInput in{};
        in.cpu_pct = 50.0f;
        in.gpu_pct = 91.0f;
        in.thermal.have_gpu = true;
        in.thermal.gpu_c = 88.0f;
        const auto v = ClassifyLimitingFactor(in);
        CHECK(std::string(v.label) == "GPU + Thermal");
        CHECK(v.tone == 2);
    }
    {
        BottleneckInput in{};
        in.cpu_pct = 92.0f;
        in.gpu_pct = 40.0f;
        const auto v = ClassifyLimitingFactor(in);
        CHECK(std::string(v.label) == "CPU");
        CHECK(v.tone == 1);
    }
    {
        BottleneckInput in{};
        in.cpu_pct = 60.0f;
        in.gpu_pct = 55.0f;
        in.thermal.have_cpu = true;
        in.thermal.cpu_c = 87.0f;
        const auto v = ClassifyLimitingFactor(in);
        CHECK(std::string(v.label) == "Thermal");
        CHECK(v.tone == 2);
    }
    {
        BottleneckInput in{};
        in.cpu_pct = 35.0f;
        in.gpu_pct = 48.0f;
        in.emulation_speed = 1.0;
        in.game_fps = 60.0;
        const auto v = ClassifyLimitingFactor(in);
        CHECK(std::string(v.label) == "FPS Cap");
        CHECK(v.tone == 0);
    }
}

TEST_CASE("Synthesized VR menu cues", "[frame_xr][steam_frame]") {
    using namespace FrameXr;
    // All 6 synthesized UI cues produce non-empty, bounded stereo 16-bit PCM with silent tail
    for (uint8_t i = 0; i < static_cast<uint8_t>(UiSound::Cue::Count); ++i) {
        const UiSound::Clip c = UiSound::SynthesizeCue(static_cast<UiSound::Cue>(i), 48000);
        CHECK(c.rate == 48000);
        REQUIRE(c.samples.size() >= 1000u);
        CHECK((c.samples.size() % 2) == 0u);
        CHECK(std::abs(c.samples[c.samples.size() - 1]) <= 16);
    }
}

TEST_CASE("Window Parallax: a move shifts, a lasting place does not", "[steam_frame][holo]") {
    using VideoCore::DepthShift::HoloFollow;
    HoloFollow h;
    const float half_ipd = 0.032f;
    // Sitting 10 cm off centre: no shift at the start, none later
    CHECK(h.Step(0.10f, half_ipd) == 0.0f);
    float v = 0.0f;
    for (int i = 0; i < 1200; i++) {
        v = h.Step(0.10f, half_ipd);
    }
    CHECK(std::abs(v) < 0.01f);
    // A quick 2 cm lean to the right: positive, under one eye's shift
    for (int i = 0; i < 10; i++) {
        v = h.Step(0.12f, half_ipd);
    }
    CHECK(v > 0.4f);
    CHECK(v <= 1.0f);
    // A big lean is clamped to one eye's shift
    for (int i = 0; i < 20; i++) {
        v = h.Step(0.40f, half_ipd);
    }
    CHECK(v == Catch::Approx(1.0f).margin(0.01f));
    // and back to the rest over time
    for (int i = 0; i < 3000; i++) {
        v = h.Step(0.40f, half_ipd);
    }
    CHECK(std::abs(v) < 0.05f);
    h.Reset();
    CHECK(h.Step(-0.3f, half_ipd) == 0.0f);
}

// AzaharVR: Import Lossless.dll: only Lossless Scaling's DLL is copied, to the first place Frame
// Generation looks; afterwards it looks again at once.
TEST_CASE("Import Lossless.dll: checked, copied where Frame Generation looks first",
          "[frame_xr][steam_frame][lsfg]") {
    using namespace FrameXr::Vis;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "azaharvr-lsfg-import-test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    const std::string user = (dir / "user").string();
    CHECK(ImportedLosslessDllPath(user) == CandidateLosslessDllPaths(user, "", "", false)[0]);
    CHECK(ImportedLosslessDllPath(user + "/") == ImportedLosslessDllPath(user));
    // No file, and a file that is not a DLL: nothing copied
    CHECK(ImportLosslessDll((dir / "missing.dll").string(), user) == LosslessImport::NotRead);
    {
        std::ofstream f(dir / "Lossless.dll", std::ios::binary);
        f << "not a PE image";
    }
    CHECK(ImportLosslessDll((dir / "Lossless.dll").string(), user) == LosslessImport::NotLossless);
    CHECK(!fs::exists(ImportedLosslessDllPath(user)));
    CHECK(std::string(LosslessImportToast(LosslessImport::NotLossless)) ==
          "Not Lossless Scaling's Lossless.dll");
    // A failed run's state looks again
    SetFrameGenState(FrameGenState::MissingDll);
    g_frame_gen_recheck.store(false);
    RequestFrameGenRecheck();
    CHECK(GetFrameGenState() == FrameGenState::Off);
    CHECK(g_frame_gen_recheck.exchange(false));
    SetFrameGenState(FrameGenState::Active);
    RequestFrameGenRecheck();
    CHECK(GetFrameGenState() == FrameGenState::Active); // a running one keeps running
    g_frame_gen_recheck.store(false);
    SetFrameGenState(FrameGenState::Off);
    fs::remove_all(dir, ec);
}
