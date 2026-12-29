// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Next-gen 3D: Synthetic 3D's True 3D (vk_true_stereo.h).

#include <algorithm>

#include "common/logging/log.h"
#include "video_core/rasterizer_cache/utils.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_texture_runtime.h"
#include "video_core/renderer_vulkan/vk_true_stereo.h"

namespace Vulkan {

namespace {
constexpr std::size_t kMaxTargets = 32; ///< the colour buffers the top screen shows, their sources
constexpr std::size_t kMaxEntries = 64; ///< right eyes: targets, their depth, copies of them
} // namespace

TrueStereo::TrueStereo(TextureRuntime& runtime_, Scheduler& scheduler_)
    : runtime{runtime_}, scheduler{scheduler_} {}

TrueStereo::~TrueStereo() = default;

TrueStereo::Key TrueStereo::KeyOf(const Surface& surface) {
    return Key{surface.addr, surface.width, surface.height, surface.res_scale,
               static_cast<u32>(surface.pixel_format)};
}

TrueStereo::Entry* TrueStereo::Find(const Surface& left) {
    const Key key = KeyOf(left);
    const auto it = std::find_if(entries.begin(), entries.end(),
                                 [&](const Entry& e) { return e.left == key; });
    return it != entries.end() ? &*it : nullptr;
}

const TrueStereo::Entry* TrueStereo::Find(const Surface& left) const {
    const Key key = KeyOf(left);
    const auto it = std::find_if(entries.begin(), entries.end(),
                                 [&](const Entry& e) { return e.left == key; });
    return it != entries.end() ? &*it : nullptr;
}

void TrueStereo::MarkTarget(const Surface& color) {
    const Key key = KeyOf(color);
    if (std::find(targets.begin(), targets.end(), key) != targets.end()) {
        return;
    }
    if (targets.size() >= kMaxTargets) {
        targets.erase(targets.begin());
    }
    targets.push_back(key);
}

void TrueStereo::MarkSource(const Surface& color) {
    const Key key = KeyOf(color);
    if (std::find(sources.begin(), sources.end(), key) == sources.end()) {
        if (sources.size() >= kMaxTargets) {
            sources.erase(sources.begin());
        }
        sources.push_back(key);
    }
    if (std::find(targets.begin(), targets.end(), key) != targets.end()) {
        return;
    }
    if (targets.size() >= kMaxTargets) {
        targets.erase(targets.begin());
    }
    targets.push_back(key);
}

bool TrueStereo::IsSource(const Surface& color) const {
    return std::find(sources.begin(), sources.end(), KeyOf(color)) != sources.end();
}

bool TrueStereo::IsTarget(const Surface& color) const {
    return std::find(targets.begin(), targets.end(), KeyOf(color)) != targets.end();
}

Surface* TrueStereo::Right(Surface& left) {
    Collect();
    Entry* entry = Find(left);
    const u32 width = left.GetScaledWidth();
    const u32 height = left.GetScaledHeight();
    if (!entry) {
        if (entries.size() >= kMaxEntries) {
            entry = &*std::min_element(entries.begin(), entries.end(),
                                       [](const Entry& a, const Entry& b) { return a.used < b.used; });
            Retire(*entry);
        } else {
            entry = &entries.emplace_back();
        }
        entry->left = KeyOf(left);
    }
    entry->used = ++uses;
    entry->reloading = false;
    if (!entry->right) {
        // The left's guest params (size, format, scale): the same render pass, the same viewport
        entry->right = std::make_unique<Surface>(
            runtime, static_cast<const VideoCore::SurfaceParams&>(left));
        entry->width = width;
        entry->height = height;
        entry->stale = true;
        if (logged_right < 6) {
            logged_right++;
            LOG_INFO(Render_Vulkan, "True 3D: a right eye for a {}x{} {} buffer", width, height,
                     VideoCore::PixelFormatAsString(left.pixel_format));
        }
    }
    if (entry->stale) {
        const VideoCore::TextureCopy copy{
            .src_level = 0,
            .dst_level = 0,
            .src_layer = 0,
            .dst_layer = 0,
            .src_offset = {0, 0},
            .dst_offset = {0, 0},
            .extent = {width, height},
        };
        const bool was_busy = busy;
        busy = true;
        runtime.CopyTextures(left, *entry->right, copy);
        busy = was_busy;
        entry->stale = false;
    }
    return entry->right.get();
}

Surface* TrueStereo::RightIfAny(const Surface& left) const {
    const Entry* entry = Find(left);
    return entry ? entry->right.get() : nullptr;
}

bool TrueStereo::Fresh(const Surface& left) const {
    const Entry* entry = Find(left);
    return entry && entry->right && !entry->stale;
}

Framebuffer* TrueStereo::FramebufferFor(const VideoCore::FramebufferParams& params, Surface* color,
                                        Surface* depth) {
    Collect();
    const vk::Image c = color ? color->Image() : vk::Image{};
    const vk::Image d = depth ? depth->Image() : vk::Image{};
    auto it = std::find_if(pairs.begin(), pairs.end(),
                           [&](const Pair& p) { return p.color == c && p.depth == d; });
    if (it == pairs.end()) {
        if (pairs.size() >= kMaxEntries) {
            retired_framebuffers.emplace_back(std::move(pairs.front().framebuffer),
                                              scheduler.CurrentTick());
            pairs.erase(pairs.begin());
        }
        pairs.push_back({c, d, std::make_unique<Framebuffer>(runtime, params, color, depth)});
        it = std::prev(pairs.end());
    }
    return it->framebuffer.get();
}

void TrueStereo::Stale(const Surface& left, bool load) {
    if (busy) {
        return;
    }
    if (Entry* entry = Find(left)) {
        if (load && entry->reloading) {
            entry->reloading = false; // what it held, back from memory: the right eye still fits
            return;
        }
        entry->reloading = false;
        entry->stale = true;
    }
}

void TrueStereo::Copied(Surface& source, Surface& dest, bool partial, bool dest_was_fresh,
                        const std::function<void(Surface& source, Surface& dest)>& again) {
    if (busy) {
        return;
    }
    if (Fresh(source)) {
        busy = true;
        Surface* right_source = RightIfAny(source);
        Surface* right_dest = Right(dest); // the left's as it is now (if stale), then from right
        if (right_source && right_dest) {
            again(*right_source, *right_dest);
        }
        busy = false;
        return;
    }
    if (partial && dest_was_fresh) {
        if (Surface* right_dest = RightIfAny(dest)) {
            busy = true;
            again(source, *right_dest);
            busy = false;
            return;
        }
    }
    Stale(dest);
}

void TrueStereo::Cleared(Surface& left, const VideoCore::TextureClear& clear) {
    if (busy) {
        return;
    }
    Entry* entry = Find(left);
    if (!entry || !entry->right || clear.texture_level != 0) {
        if (entry && clear.texture_level == 0) {
            entry->stale = true;
        }
        return;
    }
    busy = true;
    runtime.ClearTexture(*entry->right, clear);
    busy = false;
}

void TrueStereo::Retire(Entry& entry) {
    // The framebuffers made with this right eye go with it.
    if (entry.right) {
        const vk::Image image = entry.right->Image();
        for (auto it = pairs.begin(); it != pairs.end();) {
            if (it->color == image || it->depth == image) {
                retired_framebuffers.emplace_back(std::move(it->framebuffer),
                                                  scheduler.CurrentTick());
                it = pairs.erase(it);
            } else {
                ++it;
            }
        }
        retired_surfaces.emplace_back(std::move(entry.right), scheduler.CurrentTick());
    }
    entry.stale = true;
}

void TrueStereo::Forget(const Surface& left, VideoCore::SurfaceId id) {
    if (id == scene.color || id == scene.depth) {
        scene = {};
    }
    if (Entry* entry = Find(left)) {
        entry->reloading = true;
    }
}

void TrueStereo::LayerDraw(Surface& color, bool with_depth) {
    Collect();
    if (!IsTarget(color)) {
        return;
    }
    const Key key = KeyOf(color);
    auto it = std::find_if(befores.begin(), befores.end(),
                           [&](const Before& b) { return b.key == key; });
    if (it == befores.end()) {
        if (befores.size() >= kMaxTargets) {
            retired_surfaces.emplace_back(std::move(befores.front().copy), scheduler.CurrentTick());
            befores.erase(befores.begin());
        }
        befores.push_back({key, nullptr, false, false});
        it = std::prev(befores.end());
    }
    if (with_depth) {
        it->depth_drawn = true;
        // A depth-tested 3D draw after an earlier non-depth pass means that pass was mid-scene
        // (e.g. sky/fog/cel-outline), not a final 2D HUD layer: drop the stale snapshot.
        it->taken = false;
        return;
    }
    if (!it->depth_drawn) {
        return;
    }
    it->depth_drawn = false;
    if (it->copy && (it->copy->GetScaledWidth() != color.GetScaledWidth() ||
                     it->copy->GetScaledHeight() != color.GetScaledHeight())) {
        retired_surfaces.emplace_back(std::move(it->copy), scheduler.CurrentTick());
    }
    if (!it->copy) {
        it->copy = std::make_unique<Surface>(runtime,
                                             static_cast<const VideoCore::SurfaceParams&>(color));
    }
    const VideoCore::TextureCopy copy{
        .src_level = 0,
        .dst_level = 0,
        .src_layer = 0,
        .dst_layer = 0,
        .src_offset = {0, 0},
        .dst_offset = {0, 0},
        .extent = {color.GetScaledWidth(), color.GetScaledHeight()},
    };
    const bool was_busy = busy;
    busy = true; // the copy has the target's key: not a write of the target
    runtime.CopyTextures(color, *it->copy, copy);
    busy = was_busy;
    it->taken = true;
}

Surface* TrueStereo::SceneWithoutLayers(const Surface& color) {
    const Key key = KeyOf(color);
    const auto it = std::find_if(befores.begin(), befores.end(),
                                 [&](const Before& b) { return b.key == key; });
    return it != befores.end() && it->taken ? it->copy.get() : nullptr;
}

void TrueStereo::LayersUsed(const Surface& color) {
    const Key key = KeyOf(color);
    for (Before& b : befores) {
        if (b.key == key) {
            b.taken = false;
            b.depth_drawn = false;
        }
    }
}

void TrueStereo::KeepDepth(Surface& depth, const char* why) {
    Collect();
    if (busy || depth.depth_draws_w + depth.depth_draws_z < 12u) {
        return;
    }
    // Already shown (the last frame's, met at this frame's first clear): keeping it would hand
    // the next transfer a frame-late depth whenever its draw count is as high as the live one's.
    if (depth.depth_shown) {
        if (logged_shown_skip < 2) {
            logged_shown_skip++;
            LOG_INFO(Render_Vulkan, "Synthetic 3D: not keeping {}x{} depth before {}: already shown",
                     depth.GetScaledWidth(), depth.GetScaledHeight(), why);
        }
        return;
    }
    const Key key = KeyOf(depth);
    auto it = std::find_if(kept_depths.begin(), kept_depths.end(),
                           [&](const KeptDepth& k) { return k.key == key; });
    if (it == kept_depths.end()) {
        if (kept_depths.size() >= kMaxTargets) {
            retired_surfaces.emplace_back(std::move(kept_depths.front().copy),
                                          scheduler.CurrentTick());
            kept_depths.erase(kept_depths.begin());
        }
        kept_depths.push_back({key, nullptr, false});
        it = std::prev(kept_depths.end());
    }
    // Keep the richest 3D depth snapshot of the frame (don't overwrite a big 3D world snapshot
    // with a tiny subsequent pass).
    if (it->taken && it->copy &&
        (it->copy->depth_draws_w + it->copy->depth_draws_z) >=
            (depth.depth_draws_w + depth.depth_draws_z)) {
        return;
    }
    if (it->copy && (it->copy->GetScaledWidth() != depth.GetScaledWidth() ||
                     it->copy->GetScaledHeight() != depth.GetScaledHeight())) {
        retired_surfaces.emplace_back(std::move(it->copy), scheduler.CurrentTick());
    }
    if (!it->copy) {
        it->copy = std::make_unique<Surface>(runtime,
                                             static_cast<const VideoCore::SurfaceParams&>(depth));
    }
    const VideoCore::TextureCopy copy{
        .src_level = 0,
        .dst_level = 0,
        .src_layer = 0,
        .dst_layer = 0,
        .src_offset = {0, 0},
        .dst_offset = {0, 0},
        .extent = {depth.GetScaledWidth(), depth.GetScaledHeight()},
    };
    const bool was_busy = busy;
    busy = true;
    runtime.CopyTextures(depth, *it->copy, copy);
    busy = was_busy;
    it->copy->sky_clear_depth = depth.sky_clear_depth;
    it->copy->depth_draws_w = depth.depth_draws_w;
    it->copy->depth_draws_z = depth.depth_draws_z;
    it->taken = true;
    if (logged_keep_depth < 4) {
        logged_keep_depth++;
        LOG_INFO(Render_Vulkan,
                 "Synthetic 3D: preserved {}x{} 3D depth buffer before {} (W-verts {}, Z-verts {})",
                 depth.GetScaledWidth(), depth.GetScaledHeight(), why, depth.depth_draws_w,
                 depth.depth_draws_z);
    }
}

Surface* TrueStereo::KeptDepthFor(const Surface& depth) {
    const Key key = KeyOf(depth);
    const auto it = std::find_if(kept_depths.begin(), kept_depths.end(),
                                 [&](const KeptDepth& k) { return k.key == key; });
    return it != kept_depths.end() && it->taken ? it->copy.get() : nullptr;
}

Surface* TrueStereo::KeptDepthForAddr(u32 addr, u32 scaled_width, u32 scaled_height) {
    if (addr == 0) {
        return nullptr;
    }
    const auto it = std::find_if(kept_depths.begin(), kept_depths.end(), [&](const KeptDepth& k) {
        return k.taken && k.copy && k.key.addr == addr &&
               k.copy->GetScaledWidth() == scaled_width &&
               k.copy->GetScaledHeight() == scaled_height;
    });
    return it != kept_depths.end() ? it->copy.get() : nullptr;
}

void TrueStereo::DepthUsed(const Surface& depth) {
    const Key key = KeyOf(depth);
    for (KeptDepth& k : kept_depths) {
        if (k.key == key) {
            k.taken = false;
        }
    }
}

void TrueStereo::DepthUsedForAddr(u32 addr) {
    if (addr == 0) {
        return;
    }
    for (KeptDepth& k : kept_depths) {
        if (k.key.addr == addr) {
            k.taken = false;
        }
    }
}

void TrueStereo::NoteEyeTransfer(u32 addr, u32 end, int eye) {
    if (eye < 0) {
        return;
    }
    for (EyeRange& r : eye_ranges) {
        if (r.addr == addr && r.end == end) {
            r.alternates |= r.eye != eye;
            r.eye = eye;
            return;
        }
    }
    if (eye_ranges.size() >= kMaxTargets) {
        eye_ranges.erase(eye_ranges.begin());
    }
    eye_ranges.push_back({addr, end, eye});
}

int TrueStereo::EyeOf(const Surface& color) const {
    for (const EyeRange& r : eye_ranges) {
        if (color.addr <= r.addr && r.end <= color.end) {
            return r.alternates ? 1 - r.eye : r.eye;
        }
    }
    return -1;
}

void TrueStereo::DropEyes() {
    Collect();
    if (entries.empty()) {
        return;
    }
    for (Entry& entry : entries) {
        Retire(entry);
    }
    entries.clear();
    sources.clear();
    scene = {};
}

void TrueStereo::Clear() {
    Collect();
    if (entries.empty() && targets.empty() && befores.empty() && kept_depths.empty() &&
        sources.empty()) {
        return;
    }
    for (Entry& entry : entries) {
        Retire(entry);
    }
    entries.clear();
    targets.clear();
    sources.clear();
    scene = {};
    for (Before& b : befores) {
        retired_surfaces.emplace_back(std::move(b.copy), scheduler.CurrentTick());
    }
    befores.clear();
    for (KeptDepth& k : kept_depths) {
        retired_surfaces.emplace_back(std::move(k.copy), scheduler.CurrentTick());
    }
    kept_depths.clear();
}

void TrueStereo::Collect() {
    std::erase_if(retired_framebuffers, [&](const auto& r) { return scheduler.IsFree(r.second); });
    std::erase_if(retired_surfaces, [&](const auto& r) { return scheduler.IsFree(r.second); });
}

} // namespace Vulkan
