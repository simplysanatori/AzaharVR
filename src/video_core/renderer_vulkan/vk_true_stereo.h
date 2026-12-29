// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Next-gen 3D: Synthetic 3D's True 3D (vr_synthetic_3d = 2). A 3DS game that draws one eye gets
// the other drawn too: every draw into a target is drawn again into the target's right eye (a
// buffer of its own, with its own depth), the vertices moved across by their depth
// (glsl_shader_gen.cpp EyeShift). The left eye is the game's own picture, untouched. At the
// transfer the right eye's buffer becomes the right eye's picture (vk_depth_shift.h MakeRight).
//
// Targets: the colour buffer the top screen's transfer reads, and the buffers the game drew that
// a target's draws read (sources: a scene drawn on its own, then laid into the shown buffer).
// A draw that reads a right eye is drawn again with the right eyes bound in place of the left
// ones, and a copy from a buffer with a right eye is made from it too.
//
// Keyed by the guest buffer (address, size, format, scale), not the host image: the cache makes
// the game's buffers again every frame, from guest memory, and the right eye carries over.
//
// The right eye follows the left one: a clear of the left is made on the right too; anything else
// that writes the left (an upload that is not the buffer loaded again, a copy, a draw not drawn
// again) leaves the right stale, and it is copied from the left before its next draw.
//
// Only while the top screen shows one picture (DepthShift::g_top_mono). Cost: the draws of the
// top screen twice, a render pass switch per draw (each eye its own pass), a copy per stale buffer.

#pragma once

#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "common/common_types.h"
#include "common/math_util.h"
#include "video_core/rasterizer_cache/slot_id.h"
#include "video_core/renderer_vulkan/vk_common.h"

namespace VideoCore {
struct FramebufferParams;
struct TextureClear;
} // namespace VideoCore

namespace Vulkan {

class Framebuffer;
class Scheduler;
class Surface;
class TextureRuntime;

/// The emulation thread.
class TrueStereo {
public:
    TrueStereo(TextureRuntime& runtime, Scheduler& scheduler);
    ~TrueStereo();
    TrueStereo(const TrueStereo&) = delete;
    TrueStereo& operator=(const TrueStereo&) = delete;

    /// The colour surface's picture goes to the top screen: its draws get a right eye.
    void MarkTarget(const Surface& color);
    bool IsTarget(const Surface& color) const;
    /// A buffer the game drew that a target's draw reads (a scene drawn on its own, then laid
    /// into the shown buffer): its draws get a right eye too, and the target's draw reads it.
    void MarkSource(const Surface& color);
    bool IsSource(const Surface& color) const;
    /// The source being drawn now, for the convergence probe (RasterizerVulkan::EyeSceneProbe);
    /// cleared when one of its surfaces goes. Ids: the record outlives its draw, and the cache
    /// moves its surfaces when it grows.
    struct Scene {
        VideoCore::SurfaceId color{};
        VideoCore::SurfaceId depth{};
        Common::Rectangle<u32> rect{};
    };
    Scene& SceneNow() {
        return scene;
    }
    /// The right eye of `left` (a target or its depth), made when there is none, brought up to
    /// date when stale; null when it cannot be made.
    Surface* Right(Surface& left);
    /// The right eye of `left` as it is (stale or not), or null.
    Surface* RightIfAny(const Surface& left) const;
    /// True when `left` has a right eye that is up to date.
    bool Fresh(const Surface& left) const;
    /// The framebuffer of the right eyes of a draw's framebuffer.
    Framebuffer* FramebufferFor(const VideoCore::FramebufferParams& params, Surface* color,
                                Surface* depth);
    /// Something other than a draw drawn again (or a clear) wrote `left`. `load`: the guest
    /// memory loaded into it (an upload).
    void Stale(const Surface& left, bool load = false);
    /// After a copy (or blit, or reinterpretation) from `source` into `dest`: when the source has
    /// a right eye up to date, `again` does the same from it into the right eye of `dest`. When a
    /// partial sub-rect copy from a non-stereo source writes into an already-fresh stereo `dest`
    /// (e.g. power-of-two VRAM padding rows), mirrors `source` into `dest`'s right eye and keeps
    /// `dest` fresh instead of discarding its stereo pixels.
    void Copied(Surface& source, Surface& dest, bool partial, bool dest_was_fresh,
                const std::function<void(Surface& source, Surface& dest)>& again);
    /// After a clear of `left`: the same on its right eye.
    void Cleared(Surface& left, const VideoCore::TextureClear& clear);
    /// Depth Shift's layers: a draw into a target with depth (`with_depth`) or without (a 2D
    /// layer: text, a box). The first without after some with copies the target as it is (the
    /// scene without its layers); what differs from that copy at the transfer is a layer.
    void LayerDraw(Surface& color, bool with_depth);
    /// The copy of the scene without its layers of this frame, or null.
    Surface* SceneWithoutLayers(const Surface& color);
    /// The transfer used it: the next frame takes its own.
    void LayersUsed(const Surface& color);
    /// Preserves a 3D depth buffer before a mid-frame clear or 2D fullscreen depth-overwrite
    /// (e.g. Dragon Quest VIII's overworld HUD/post-process pass) wipes the 3D scene's depth.
    void KeepDepth(Surface& depth, const char* why);
    /// The preserved 3D depth copy for `depth` this frame, or null if none was needed.
    Surface* KeptDepthFor(const Surface& depth);
    /// The preserved 3D depth copy matching a depth buffer address and scaled size (for games like
    /// Dragon Quest VIII that clear/unregister the depth surface before display transfer).
    Surface* KeptDepthForAddr(u32 addr, u32 scaled_width, u32 scaled_height);
    /// The transfer finished with `depth`: the next frame takes a fresh snapshot if needed.
    void DepthUsed(const Surface& depth);
    void DepthUsedForAddr(u32 addr);
    /// HUD Depth: a transfer of [addr, end) (a part of a buffer the game drew) into `eye`'s picture
    /// (0 left, 1 right).
    void NoteEyeTransfer(u32 addr, u32 end, int eye);
    /// The eye of the buffer a draw goes into, from the transfers of it: 0, 1, or -1 not known. A
    /// buffer both eyes are drawn into in turn holds the eye after the one last taken from it.
    int EyeOf(const Surface& color) const;
    /// True 3D is off: its right eyes go (the targets stay).
    void DropEyes();
    /// The surface goes: the cache makes it again from guest memory (an upload of what it held),
    /// so its right eye stays as it is for the next surface of the same buffer.
    void Forget(const Surface& left, VideoCore::SurfaceId id);
    /// True 3D was turned off: every right eye goes.
    void Clear();

private:
    struct Key {
        u32 addr = 0, width = 0, height = 0, res_scale = 0, format = 0;
        bool operator==(const Key&) const = default;
    };
    static Key KeyOf(const Surface& surface);
    struct Entry {
        Key left;
        u32 width = 0, height = 0;
        std::unique_ptr<Surface> right;
        bool stale = true;
        bool reloading = false; ///< forgotten: the next upload is the buffer loaded again
        u64 used = 0;
    };
    struct Before {
        Key key;
        std::unique_ptr<Surface> copy;
        bool depth_drawn = false; ///< a draw with depth since the last copy
        bool taken = false;       ///< copied this frame
    };
    struct Pair {
        vk::Image color, depth;
        std::unique_ptr<Framebuffer> framebuffer;
    };

    Entry* Find(const Surface& left);
    const Entry* Find(const Surface& left) const;
    void Retire(Entry& entry);
    void Collect();

    TextureRuntime& runtime;
    Scheduler& scheduler;
    std::vector<Key> targets;
    std::vector<Key> sources; ///< the targets that are sources (MarkSource)
    Scene scene;
    struct KeptDepth {
        Key key;
        std::unique_ptr<Surface> copy;
        bool taken = false;
    };
    std::vector<Before> befores;
    std::vector<KeptDepth> kept_depths;
    int logged_keep_depth = 0;
    int logged_shown_skip = 0;
    struct EyeRange {
        u32 addr = 0, end = 0;
        int eye = -1;
        bool alternates = false; ///< both eyes drawn in turn into it: its draws are the other's
    };
    std::vector<EyeRange> eye_ranges;
    std::vector<Entry> entries;
    std::vector<Pair> pairs;
    std::vector<std::pair<std::unique_ptr<Surface>, u64>> retired_surfaces;
    std::vector<std::pair<std::unique_ptr<Framebuffer>, u64>> retired_framebuffers;
    u64 uses = 0;
    bool busy = false; ///< a write of a right eye (a clear, a copy) is not a write of a left one
    int logged_right = 0; ///< first few right-eye allocations logged per game boot
};

} // namespace Vulkan
