// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// The pass follows Moonlight XR Native's xr/xr_model.c (renderControllerModels, modelRecord;
// GPLv3, same author), as a Vulkan pass of its own.

#include <mutex>
#include <memory>
#include <atomic>
#include <algorithm>
#include <filesystem>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <map>
#include <stdexcept>
#include <string>

#include "common/file_util.h"
#include "common/frame_product.h"
#include "common/frame_test_switches.h" // AzaharFrame kiuguns
#include "common/logging/log.h"
#include "common/settings.h" // AzaharFrame kiufix: Weapon Size
#include "common/stall_telemetry.h" // AzaharFrame projdef
#include "frame_xr/input/gyro_aim.h" // AzaharFrame kiuinteg: AZAHARFRAME_ANGELS_AIM_RAY
#include "frame_xr/retired_swapchains.h" // AzaharFrame projdef
#include "frame_xr/session.h"
#include "common/dynamic_depth_router.h"
#include "frame_xr/vis/controller_models.h"
#include "common/settings.h"
#include "frame_xr/vis/diorama_draw.h"
#include "frame_xr/vis/diorama_renderer.h"
#include "frame_xr/vis/frame_gen.h"
#include "video_core/vr_see_through.h"
#include "frame_xr/vis/hand_import.h"
#include "frame_xr/vis/pit_arm.h"
#include "frame_xr/vis/pit_hand_shader.h" // AzaharFrame kiu140
#include "frame_xr/vis/see_through.h" // AzaharFrame kiuopacity
#include "frame_xr/vis/model_shaders.h"
#include "frame_xr/vis/proj_path.h"
#include "frame_xr/vis/proj_screen.h" // AzaharFrame projscreen
#include "frame_xr/vis/weapon_fit.h" // AzaharFrame kiuguns
#include "frame_xr/kiu_first_person.h" // AzaharFrame kiu130: Third Person
#include "core/frame_weapon_models.h" // AzaharFrame kiuguns
#include "core/frame_controller_models.h" // AzaharVR pcdiag: SteamVrRoots
#include "frame_xr/input/default_bindings.h" // AzaharVR pcdiag
#include "frame_xr/vis/controller_diagram.h" // AzaharVR pcdiag
#include "frame_xr/xr_loader.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"

namespace FrameXr::Vis {

namespace {

using Mat = std::array<float, 16>; // column major

constexpr float kNear = 0.05f;
constexpr float kFar = 20.0f;
// 1.2.0 RC2 (the owner: the controllers looked less sharp in the Off and Wide modes): the
// models' own pass at the eye buffer's recommended size, as the projection pass in the Full
// modes always was. It was half that, at most 1000 high (AZAHARFRAME_MODEL_EYE_PX still caps it).
constexpr uint32_t kMaxEyeHeight = 2048;
constexpr float kEyeScale = 1.0f;
// AzaharFrame ctrl2: after a refresh without room for both canvases' quads, one canvas for this
// many refreshes (about 2 s), so a panel that comes and goes does not switch it every refresh.
constexpr uint32_t kPairShortRefreshes = 240;

Mat Multiply(const Mat& a, const Mat& b) {
    Mat m{};
    for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 4; r++) {
            float v = 0.0f;
            for (int k = 0; k < 4; k++) {
                v += a[k * 4 + r] * b[c * 4 + k];
            }
            m[c * 4 + r] = v;
        }
    }
    return m;
}

Mat FromPose(const XrQuaternionf& q, const XrVector3f& p) {
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    Mat m{};
    m[0] = 1 - 2 * (y * y + z * z);
    m[1] = 2 * (x * y + z * w);
    m[2] = 2 * (x * z - y * w);
    m[4] = 2 * (x * y - z * w);
    m[5] = 1 - 2 * (x * x + z * z);
    m[6] = 2 * (y * z + x * w);
    m[8] = 2 * (x * z + y * w);
    m[9] = 2 * (y * z - x * w);
    m[10] = 1 - 2 * (x * x + y * y);
    m[12] = p.x;
    m[13] = p.y;
    m[14] = p.z;
    m[15] = 1.0f;
    return m;
}

// The inverse of a rigid transform.
Mat InverseRigid(const Mat& m) {
    Mat r{};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            r[j * 4 + i] = m[i * 4 + j];
        }
    }
    for (int i = 0; i < 3; i++) {
        r[12 + i] = -(r[i] * m[12] + r[4 + i] * m[13] + r[8 + i] * m[14]);
    }
    r[15] = 1.0f;
    return r;
}

// AzaharFrame kiuguns: the inverse of an affine transform (a weapon's has a scale, maybe a mirror).
Mat InverseAffine(const Mat& m) {
    const double a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6],
                 i = m[10];
    const double det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (std::fabs(det) < 1e-12) {
        return InverseRigid(m);
    }
    // Row major inverse of the 3x3 [a b c; d e f; g h i].
    const double inv[9] = {(e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det,
                           (f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det,
                           (d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det};
    Mat r{};
    for (int row = 0; row < 3; row++) {
        double t = 0.0;
        for (int col = 0; col < 3; col++) {
            r[col * 4 + row] = static_cast<float>(inv[row * 3 + col]);
            t -= inv[row * 3 + col] * m[12 + col];
        }
        r[12 + row] = static_cast<float>(t);
    }
    r[15] = 1.0f;
    return r;
}

// AzaharFrame projscreen: the screens may be further than kFar (World Scale up to 400 %: 12 m).
constexpr float kFarScreens = 100.0f;

// OpenGL style (y up, z -1..1); the vertex shader turns it into Vulkan's clip space.
Mat Projection(const XrFovf& fov, float far_z = kFar) {
    const float kFar = far_z;
    const float l = std::tan(fov.angleLeft), r = std::tan(fov.angleRight);
    const float u = std::tan(fov.angleUp), d = std::tan(fov.angleDown);
    Mat m{};
    m[0] = 2.0f / (r - l);
    m[5] = 2.0f / (u - d);
    m[8] = (r + l) / (r - l);
    m[9] = (u + d) / (u - d);
    m[10] = -(kFar + kNear) / (kFar - kNear);
    m[11] = -1.0f;
    m[14] = -(2.0f * kFar * kNear) / (kFar - kNear);
    return m;
}

// A direction (w = 0) or point (w = 1) through m.
std::array<float, 4> Apply(const Mat& m, float x, float y, float z, float w) {
    return {m[0] * x + m[4] * y + m[8] * z + m[12] * w, m[1] * x + m[5] * y + m[9] * z + m[13] * w,
            m[2] * x + m[6] * y + m[10] * z + m[14] * w, w};
}

XrPosef ToXr(const Input::Posef& p) {
    return {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
            {p.position.x, p.position.y, p.position.z}};
}

Input::Posef FromXr(const XrPosef& p) { // AzaharFrame ctrlfront
    return {{p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w},
            {p.position.x, p.position.y, p.position.z}};
}

// AzaharFrame ctrlfront: how often the pass's GPU time is logged while the models show.
constexpr int64_t kGpuLogNs = 10'000'000'000;

struct PushConstants {
    Mat mvp;
    std::array<float, 4> eye;
    std::array<float, 4> key;
    std::array<float, 4> up;
    std::array<float, 4> params;
};
static_assert(sizeof(PushConstants) == 128);

// AzaharFrame projscreen: the screen's push constants (proj_screen.h kScreenVert).
struct ScreenPushConstants {
    Mat mvp;
    std::array<float, 4> shape;
    std::array<float, 4> rect;
    std::array<float, 4> tex;
    std::array<float, 4> extra;
};
static_assert(sizeof(ScreenPushConstants) == 128);

} // namespace

std::string ControllerModelDir() {
    if (const char* env = std::getenv("AZAHARFRAME_MODELS"); env && *env) {
        std::string dir = env;
        return dir.back() == '/' ? dir : dir + "/";
    }
    return FileUtil::GetUserPath(FileUtil::UserPath::UserDir) + "frame-models/";
}

bool ReadControllerModels(std::array<ModelFile, 2>& files, std::string& error) {
    const std::string dir = ControllerModelDir();
    const char* names[2] = {"frame_controller_left.model", "frame_controller_right.model"};
    for (int h = 0; h < 2; h++) {
        std::string why;
        if (!LoadModelFile(dir + names[h], files[h], why)) {
            error = dir + names[h] + ": " + why;
            return false;
        }
    }
    return true;
}

// AzaharVR pcdiag: controller_diagram.h. A PC controller's models from the player's SteamVR,
// converted into the cache once (not on the Frame build: only the Frame's controllers there).
bool ReadSchemeModels(ControllerScheme scheme, std::array<ModelFile, 2>& files,
                      std::string& error) {
    if (scheme == ControllerScheme::Frame) {
        return ReadControllerModels(files, error);
    }
#ifdef AZAHARVR_PC
    return ReadSchemeModelsFrom(scheme, FrameControllerModels::SteamVrRoots(),
                                FileUtil::GetUserPath(FileUtil::UserPath::CacheDir) +
                                    "controller-models",
                                files, error);
#elif defined(AZAHARVR_QUEST)
    const SchemeModelFolders& folders = SchemeModels(scheme);
    const char* names[2] = {folders.left, folders.right};
    std::vector<std::string> dirs;
    dirs.push_back(FileUtil::GetUserPath(FileUtil::UserPath::UserDir) + "controller-models/");
    dirs.push_back(FileUtil::GetUserPath(FileUtil::UserPath::CacheDir) + "controller-models/");
    if (const char* art = std::getenv("AZAHARFRAME_ART"); art && *art) {
        dirs.push_back(std::string(art) + "/controller-models/");
    }
    for (int h = 0; h < 2; h++) {
        const std::string filename = std::string(names[h]) + ".model";
        std::string found;
        for (const std::string& dir : dirs) {
            const std::string candidate = dir + filename;
            if (FileUtil::Exists(candidate)) {
                found = candidate;
                break;
            }
        }
        if (found.empty()) {
            error = filename + ": not found in controller-models";
            return false;
        }
        std::string why;
        if (!LoadModelFile(found, files[h], why)) {
            error = found + ": " + why;
            return false;
        }
    }
    return true;
#else
    error = "only the Steam Frame's controllers are drawn on the Frame";
    return false;
#endif
}

// AzaharFrame kiu140: the hand file the player has (pit_model.h): read once a run by the loader's
// thread, again after an import. Absent: Pit's Arm is not drawn and nothing is logged.
struct PitModelSource {
    std::mutex m;
    std::shared_ptr<const PitModel> model;
    std::atomic<uint32_t> generation{0};
};
PitModelSource& PitSource() {
    static PitModelSource source;
    return source;
}

void ReadPitModel() {
    auto model = std::make_shared<PitModel>();
    std::string error;
    const std::string path = FileUtil::GetUserPath(FileUtil::UserPath::UserDir) + kPitModelFile;
    bool ok = LoadPitModel(path, *model, error);
    const bool own = ok;
    if (!ok) {
        if (!error.empty()) {
            LOG_ERROR(Frontend, "xr: Pit's arm: {} was refused: {}", path, error);
        }
        ok = BuiltInPitModel(*model, error); // the drawn arm
        if (!ok) {
            LOG_ERROR(Frontend, "xr: Pit's arm: the built-in arm was refused: {}", error);
        }
    }
    if (ok) {
        const uint32_t seams = PitModelSmoothSeams(*model);
        LOG_INFO(Frontend, "xr: Pit's arm: {}, {} + {} triangles, textures {}x{}, {} seam vertices smoothed",
                 own ? "the player's hand file" : "the built-in arm", model->body_index_count / 3,
                 model->plate_index_count / 3, model->texture_width, model->texture_height, seams);
    }
    auto& source = PitSource();
    const std::lock_guard lock{source.m};
    if (ok) {
        source.model = std::move(model);
    } else {
        source.model.reset();
    }
    source.generation.fetch_add(1, std::memory_order_release);
}

struct ControllerModels::Files {
    std::array<ModelFile, 2> hand;
    std::vector<uint32_t> vert_spv_linear, frag_spv_linear, vert_spv, frag_spv;
    std::vector<uint32_t> occluder_vert_spv; ///< AzaharFrame ctrlfront (empty: no occluders)
    /// AzaharFrame ctrlfront: each hand's model inside a sphere (aim space centre, radius).
    std::array<ModelSphere, 2> sphere{};
    std::vector<uint32_t> screen_vert_spv, screen_frag_spv; ///< AzaharFrame projscreen
    std::vector<uint32_t> pit_frag_spv, pit_frag_spv_linear; ///< AzaharFrame kiu140
};

struct ControllerModels::Gpu {
    // 0 nothing, 1 uploading, 2 live, 3 failed (this session)
    int state = 0;
    QueueLock* queue_lock = nullptr;
    vk::Device device;
    vk::Queue queue;
    vk::CommandPool pool;
    vk::CommandBuffer cmd, upload_cmd;
    vk::Fence fence, upload_fence;
    std::vector<std::pair<vk::Buffer, vk::DeviceMemory>> buffers; // everything allocated
    std::vector<std::pair<vk::Image, vk::DeviceMemory>> owned_images;
    std::vector<vk::ImageView> views;
    vk::Buffer staging;
    vk::DeviceMemory staging_memory;

    struct HandGpu {
        vk::Buffer vertices, indices;
        vk::ImageView colour, surface;
        vk::DescriptorSet set;
    };
    std::array<HandGpu, 2> hands;
    vk::Sampler sampler;
    vk::DescriptorSetLayout set_layout;
    vk::DescriptorPool descriptor_pool;
    vk::PipelineLayout pipeline_layout;
    vk::RenderPass render_pass;
    vk::Pipeline pipeline;
    vk::Pipeline pipeline_add; ///< AzaharFrame kiuguns: glows: added, no depth written
    vk::Pipeline pipeline_occluder; ///< AzaharFrame ctrlfront: depth only (null: none)
    /// AzaharFrame kiuopacity (see_through.h): a see-through part's depth stage (no colour) and
    /// its colour stage (premultiplied over, depth LEQUAL, no depth written).
    vk::Pipeline pipeline_depth, pipeline_fade;
    /// AzaharFrame kiuopacity: a see-through part's added light, its coverage held (MAX).
    vk::Pipeline pipeline_add_held;
    /// AzaharFrame kiu140: Pit's arm: its own colours (pit_hand_shader.h), solid, and fading.
    vk::Pipeline pipeline_pit, pipeline_pit_fade, pipeline_pit_depth;
    vk::Pipeline Of(Pipe p) const {
        switch (p) {
        case Pipe::Added:
            return pipeline_add;
        case Pipe::AddedHeld:
            return pipeline_add_held;
        case Pipe::DepthOnly:
            return pipeline_depth;
        case Pipe::Blended:
            return pipeline_fade;
        case Pipe::Opaque:
            break;
        }
        return pipeline;
    }
    vk::SampleCountFlagBits samples = vk::SampleCountFlagBits::e1;
    vk::ImageView msaa_view, depth_view;
    std::vector<vk::ImageView> swap_views;
    std::vector<vk::Framebuffer> framebuffers;

    XrSwapchain swapchain = XR_NULL_HANDLE;
    std::vector<VkImage> swap_images;
    uint32_t eye_w = 0, eye_h = 0;
    bool acquired = false;
    uint32_t index = 0;
    bool in_flight = false;
    bool has_image = false;
    ViewPose drawn_views;  ///< the views of the image in flight
    ViewPose shown_views;  ///< the views of the image released last
    bool shown_fresh = false; ///< released since the models last went away
    // AzaharFrame ctrlfront: the eye quads' distance for the image in flight and the one shown
    // (model_plane.h ModelPlaneDistance), and the occluders the one in flight was drawn with.
    float drawn_plane = kModelPlaneDefault;
    float shown_plane = kModelPlaneDefault;
    std::size_t drawn_occluders = 0;
    // AzaharFrame ctrlglitch: the eye quads' world-locked canvases (model_plane.h), the last few
    // by number; the canvas the image in flight and the one released last were drawn for (0:
    // drawn for the eyes' own views); the move between canvases; this refresh's step.
    struct Canvas {
        uint32_t id = 0;
        std::array<EyePlane, 2> eye{};
    };
    std::array<Canvas, 4> canvases{};
    uint32_t next_canvas = 1;
    uint32_t drawn_canvas = 0;
    uint32_t shown_canvas = 0;
    CanvasHandover handover;
    CanvasFrame step;
    bool canvas_on = false; ///< this refresh's quads are on a canvas (AZAHARFRAME_XR_CANVAS)
    uint32_t canvas_moves = 0, canvas_projection = 0; ///< for the log
    // AzaharFrame ctrl2: the second canvas's swapchain (model_plane.h CanvasDouble), made the
    // first time two canvases are wanted, with a blank image released into it so its quads can
    // go out from then on. Side 0 is the swapchain above. The side the image in flight and the
    // one released last went into; the canvas each side's last image was drawn for, and whether
    // it was since the models last went away; the single handover's side; the two-canvas step.
    struct Second {
        XrSwapchain swapchain = XR_NULL_HANDLE;
        std::vector<VkImage> images;
        std::vector<vk::ImageView> views;
        std::vector<vk::Framebuffer> framebuffers;
        bool acquired = false;
        uint32_t index = 0;
        bool ready = false;  ///< an image released into it
        bool failed = false; ///< could not be made: one canvas only
    } second;
    int drawn_side = 0, shown_side = 0;
    bool drawn_blank = false; ///< the image in flight is the second's blank first one
    std::array<uint32_t, 2> side_canvas{};
    std::array<bool, 2> side_fresh{};
    int single_side = 0;
    bool double_on = false; ///< this refresh's quads are the two canvases' (CanvasDouble)
    CanvasDouble pair;
    CanvasPairFrame pair_step;
    uint32_t pair_short = 0; ///< refreshes left with one canvas: four quads had no room
    uint32_t canvas_switches = 0; ///< for the log
    XrSwapchain SwapchainOf(int side) const {
        return side == 1 ? second.swapchain : swapchain;
    }
    std::array<uint32_t, 2> Released() const {
        return {side_fresh[0] ? side_canvas[0] : 0u, side_fresh[1] ? side_canvas[1] : 0u};
    }
    const Canvas* FindCanvas(uint32_t id) const {
        for (const Canvas& c : canvases) {
            if (id != 0 && c.id == id) {
                return &c;
            }
        }
        return nullptr;
    }
    // AzaharFrame ctrlfront: the pass's GPU time: two timestamps around it (null pool: the queue
    // has none), summed for the log.
    vk::QueryPool queries;
    double timestamp_ns = 1.0;
    uint64_t timestamp_mask = ~0ull;
    double gpu_sum_ms = 0.0, gpu_max_ms = 0.0;
    uint32_t gpu_images = 0;
    uint64_t occluder_sum = 0;
    int64_t gpu_log_ns = 0;

    XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    std::array<XrCompositionLayerProjectionView, 2> layer_views{
        {{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}, {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}}};

    vk::PhysicalDevice physical;

    // ---- AzaharFrame projscreen: the top screen drawn first (screens mode) ----
    bool screens = false; ///< made for screens mode (full size, no MSAA by default)
    float scale = 1.0f;
    vk::DescriptorSetLayout screen_set_layout;
    vk::DescriptorPool screen_pool;
    std::array<vk::DescriptorSet, 2> screen_sets{};
    vk::PipelineLayout screen_layout;
    vk::Pipeline screen_pipeline;
    vk::Sampler screen_sampler;
    DioramaRenderer diorama;
    FrameGen frame_gen;
    Common::Diorama::OwnedStack diorama_stack{};
    Common::Diorama::DynamicDepthRouter diorama_router{};
    SayOnChange<std::pair<DioramaDraw, bool>> diorama_said; ///< and without its backdrop
    vk::Format screen_format = vk::Format::eUndefined;
    std::vector<vk::ImageView> screen_views; ///< made for the draw in flight; destroyed after it
    /// The pass's GPU time each second (ctrlfront's timestamps): screens mode, or
    /// AZAHARFRAME_XR_MODELS_GPU_TIME=1 for the default pass.
    bool time_log = false;
    bool drawn_screen = false, shown_screen = false;
    /// AzaharVR: and has the key colour behind everything (ProjScreens::key).
    bool drawn_keyed = false, shown_keyed = false;
    uint64_t drawn_serial = 0, shown_serial = 0;
    // Per second, for the log line.
    std::chrono::steady_clock::time_point stats_since{};
    uint32_t stat_draws = 0, stat_screen_draws = 0, stat_busy = 0, stat_layers = 0, stat_gpu_n = 0;
    double stat_gpu_sum = 0.0, stat_gpu_max = 0.0;
    uint32_t gap_held = 0; ///< projb: refreshes the last image was kept over a swapchain change
    uint32_t stat_gap = 0;

    void DestroyScreenViews() {
        for (auto v : screen_views) {
            device.destroyImageView(v);
        }
        screen_views.clear();
    }

    uint32_t Memory(uint32_t bits, vk::MemoryPropertyFlags want, vk::MemoryPropertyFlags fallback) {
        const auto props = physical.getMemoryProperties();
        for (const auto flags : {want, fallback}) {
            for (uint32_t i = 0; i < props.memoryTypeCount; i++) {
                if ((bits & (1u << i)) && (props.memoryTypes[i].propertyFlags & flags) == flags) {
                    return i;
                }
            }
        }
        throw std::runtime_error("no memory type");
    }

    vk::Buffer Buffer(vk::DeviceSize size, vk::BufferUsageFlags usage, vk::MemoryPropertyFlags mem,
                      vk::DeviceMemory* memory_out = nullptr) {
        const vk::Buffer b = device.createBuffer(
            {.size = size, .usage = usage, .sharingMode = vk::SharingMode::eExclusive});
        const auto req = device.getBufferMemoryRequirements(b);
        const vk::DeviceMemory m = device.allocateMemory(
            {.allocationSize = req.size, .memoryTypeIndex = Memory(req.memoryTypeBits, mem, mem)});
        device.bindBufferMemory(b, m, 0);
        if (memory_out) {
            *memory_out = m;
        } else {
            buffers.emplace_back(b, m);
        }
        return b;
    }

    vk::Image Image(const vk::ImageCreateInfo& info, bool lazy,
                    std::vector<std::pair<vk::Image, vk::DeviceMemory>>* list = nullptr) {
        const vk::Image image = device.createImage(info);
        const auto req = device.getImageMemoryRequirements(image);
        const auto local = vk::MemoryPropertyFlagBits::eDeviceLocal;
        const uint32_t type =
            lazy ? Memory(req.memoryTypeBits, local | vk::MemoryPropertyFlagBits::eLazilyAllocated,
                          local)
                 : Memory(req.memoryTypeBits, local, {});
        const vk::DeviceMemory m =
            device.allocateMemory({.allocationSize = req.size, .memoryTypeIndex = type});
        device.bindImageMemory(image, m, 0);
        (list ? *list : owned_images).emplace_back(image, m);
        return image;
    }

    vk::ImageView View(vk::Image image, vk::Format format, vk::ImageAspectFlags aspect,
                       uint32_t levels, std::vector<vk::ImageView>* list = nullptr) {
        const vk::ImageView v = device.createImageView({
            .image = image,
            .viewType = vk::ImageViewType::e2D,
            .format = format,
            .subresourceRange = {aspect, 0, levels, 0, 1},
        });
        (list ? *list : views).push_back(v);
        return v;
    }

    /// A texture from `pixels` (RGBA8) put in the staging buffer at `offset`: its mip chain made
    /// by blits where the format allows, ready to sample when `u` has run.
    vk::ImageView UploadImage(vk::CommandBuffer u, vk::DeviceSize offset, uint32_t width,
                              uint32_t height, vk::Format tf,
                              std::vector<std::pair<vk::Image, vk::DeviceMemory>>* images,
                              std::vector<vk::ImageView>* view_list) {
        const vk::FormatFeatureFlags blit = vk::FormatFeatureFlagBits::eBlitSrc |
                                            vk::FormatFeatureFlagBits::eBlitDst |
                                            vk::FormatFeatureFlagBits::eSampledImageFilterLinear;
        uint32_t levels = 1;
        if ((physical.getFormatProperties(tf).optimalTilingFeatures & blit) == blit) {
            levels = static_cast<uint32_t>(
                         std::floor(std::log2(static_cast<float>(std::max(width, height))))) +
                     1;
        }
        const vk::Image image = Image(
            {.imageType = vk::ImageType::e2D,
             .format = tf,
             .extent = {width, height, 1},
             .mipLevels = levels,
             .arrayLayers = 1,
             .samples = vk::SampleCountFlagBits::e1,
             .tiling = vk::ImageTiling::eOptimal,
             .usage = vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst |
                      vk::ImageUsageFlagBits::eTransferSrc},
            false, images);
        const auto barrier = [&](uint32_t level, uint32_t n, vk::ImageLayout from,
                                 vk::ImageLayout to, vk::AccessFlags src, vk::AccessFlags dst,
                                 vk::PipelineStageFlags src_stage,
                                 vk::PipelineStageFlags dst_stage) {
            const vk::ImageMemoryBarrier b{
                .srcAccessMask = src,
                .dstAccessMask = dst,
                .oldLayout = from,
                .newLayout = to,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = image,
                .subresourceRange = {vk::ImageAspectFlagBits::eColor, level, n, 0, 1},
            };
            u.pipelineBarrier(src_stage, dst_stage, {}, {}, {}, b);
        };
        const auto transfer = vk::PipelineStageFlagBits::eTransfer;
        barrier(0, levels, vk::ImageLayout::eUndefined, vk::ImageLayout::eTransferDstOptimal, {},
                vk::AccessFlagBits::eTransferWrite, vk::PipelineStageFlagBits::eTopOfPipe,
                transfer);
        u.copyBufferToImage(staging_for_upload, image, vk::ImageLayout::eTransferDstOptimal,
                            vk::BufferImageCopy{offset, 0, 0,
                                                {vk::ImageAspectFlagBits::eColor, 0, 0, 1},
                                                {0, 0, 0}, {width, height, 1}});
        int32_t w = static_cast<int32_t>(width), hgt = static_cast<int32_t>(height);
        for (uint32_t level = 1; level < levels; level++) {
            barrier(level - 1, 1, vk::ImageLayout::eTransferDstOptimal,
                    vk::ImageLayout::eTransferSrcOptimal, vk::AccessFlagBits::eTransferWrite,
                    vk::AccessFlagBits::eTransferRead, transfer, transfer);
            const int32_t nw = std::max(1, w / 2), nh = std::max(1, hgt / 2);
            const vk::ImageBlit region{
                .srcSubresource = {vk::ImageAspectFlagBits::eColor, level - 1, 0, 1},
                .srcOffsets = {{vk::Offset3D{0, 0, 0}, vk::Offset3D{w, hgt, 1}}},
                .dstSubresource = {vk::ImageAspectFlagBits::eColor, level, 0, 1},
                .dstOffsets = {{vk::Offset3D{0, 0, 0}, vk::Offset3D{nw, nh, 1}}},
            };
            u.blitImage(image, vk::ImageLayout::eTransferSrcOptimal, image,
                        vk::ImageLayout::eTransferDstOptimal, region, vk::Filter::eLinear);
            w = nw;
            hgt = nh;
        }
        const auto shader = vk::PipelineStageFlagBits::eFragmentShader;
        if (levels > 1) {
            barrier(0, levels - 1, vk::ImageLayout::eTransferSrcOptimal,
                    vk::ImageLayout::eShaderReadOnlyOptimal, vk::AccessFlagBits::eTransferRead,
                    vk::AccessFlagBits::eShaderRead, transfer, shader);
        }
        barrier(levels - 1, 1, vk::ImageLayout::eTransferDstOptimal,
                vk::ImageLayout::eShaderReadOnlyOptimal, vk::AccessFlagBits::eTransferWrite,
                vk::AccessFlagBits::eShaderRead, transfer, shader);
        return View(image, tf, vk::ImageAspectFlagBits::eColor, levels, view_list);
    }
    vk::Buffer staging_for_upload; ///< UploadImage's source

    // ---- AzaharFrame kiuguns: the weapon in hand ----
    struct WeaponPart {
        vk::Buffer vertices, indices;
        vk::DescriptorSet set;
        std::vector<ModelComponent> components;
        bool glow = false;
        /// AzaharFrame kiuflash: a muzzle flash's cards (components), and each card's extent.
        bool flash = false;
        std::vector<FlashCardExtent> card_size;
        /// AzaharFrame kiuflash: a projectile's bullet (a mesh, BulletValue; or, with `flash`
        /// too, its sprite cards).
        bool bullet = false;
        FrameWeapons::UvMotion uv; ///< AzaharFrame kiumodels: how its texture moves
        bool arm = false; ///< AzaharFrame kiuarm: Pit's arm (core kArmFile), drawn on its own
        /// AzaharFrame kiu140w: how see-through it is (see_through.h), with its own vertices and
        /// descriptors (its image in the surface's place); none: solid, or a glow.
        std::optional<SeeFileKind> see;
        PartKind see_kind = PartKind::Lit;
        bool see_unlit = false, see_slides = false;
        float see_reference = 0.0f;
        vk::Buffer see_vertices;
        vk::DescriptorSet see_set;
    };
    struct Weapon {
        int id = -1;
        uint32_t generation = 0;
        FrameWeapons::Weapon info;
        std::vector<WeaponPart> parts;
        std::vector<std::pair<vk::Buffer, vk::DeviceMemory>> buffers;
        std::vector<std::pair<vk::Image, vk::DeviceMemory>> images;
        std::vector<vk::ImageView> views;
        std::vector<vk::DescriptorSet> sets;
        uint32_t triangles = 0;
        uint64_t gpu_bytes = 0; ///< buffers and images (the mip chains' too)
        uint64_t flash_bytes = 0; ///< AzaharFrame kiuflash: of them, the flash cards'
        uint64_t bullet_bytes = 0; ///< AzaharFrame kiuflash: the bullets'
        float flash_push = 0.0f;  ///< AzaharFrame kiuflash: FlashPush, the class's own fit
        float flash_push_fist = 0.0f; ///< AzaharFrame kiuinteg: FlashPush from the fist's front
        float barrel_push = 0.0f; ///< AzaharFrame fixc: BarrelPush, a cannon's (the class's fit)
        int pack_textures = 0;
        /// AzaharFrame kiuarm: Pit's arm, read with the weapon while a switch wants it: its part
        /// (-1: none), what the manifest says of it, and whether it was looked for once made.
        int arm_part = -1;
        FrameWeapons::ArmInfo arm;
        bool arm_looked = false;
    };
    std::unique_ptr<Weapon> weapon_live, weapon_uploading;
    std::vector<std::unique_ptr<Weapon>> weapon_retired;
    vk::DescriptorPool weapon_pool;
    vk::CommandBuffer weapon_cmd;
    vk::Fence weapon_fence;
    vk::Buffer weapon_staging;
    vk::DeviceMemory weapon_staging_memory;
    std::map<uint32_t, vk::Sampler> weapon_samplers; ///< by wrap modes (u | v << 4)
    int weapon_failed_id = -1;
    uint32_t weapon_failed_generation = 0;
    std::string weapon_fit_logged;
    std::string weapon_draw_logged; ///< AzaharFrame kiuweapon

    // ---- AzaharFrame kiu140: Pit's hand (pit_hand.h) ----
    struct Pit {
        int state = 0; ///< 0 not made, 1 made, 2 failed
        vk::Buffer indices;
        std::array<vk::Buffer, 2> vertices;  ///< each hand's own
        std::array<float*, 2> map{};         ///< (written when that hand's pose changes)
        uint32_t body_indices = 0, all_indices = 0;
        bool see_through = false; ///< its surface image fades somewhere (the elbow's end)
        vk::DescriptorPool pool;
        vk::DescriptorSet set;
        vk::Sampler sampler;
        std::array<PitHandPose, 2> skinned;
        std::array<PitTracked, 2> skinned_fingers;
        std::array<int, 2> skinned_way{}; ///< what the vertices were made by (pit_way, the gap)
        std::array<PitVec3, 2> elbow{};
        std::array<bool, 2> skinned_once{};
    } pit;
    std::vector<vk::DescriptorPool> old_pit_pools;
    std::vector<vk::Sampler> old_pit_samplers;

    void FreeWeapon(Weapon& w) {
        if (!w.sets.empty()) {
            device.freeDescriptorSets(weapon_pool, w.sets);
        }
        for (auto v : w.views) {
            device.destroyImageView(v);
        }
        for (auto& [image, memory] : w.images) {
            device.destroyImage(image);
            device.freeMemory(memory);
        }
        for (auto& [buffer, memory] : w.buffers) {
            device.destroyBuffer(buffer);
            device.freeMemory(memory);
        }
        w = {};
    }
};

struct ControllerModels::WeaponLoad { // AzaharFrame kiuguns
    int id = -1;
    uint32_t generation = 0;
    bool ok = false;
    std::string error;
    FrameWeapons::Weapon info;
    std::vector<ModelFile> files;
    std::size_t part_files = 0; ///< AzaharFrame kiuflash: the parts' (the flash cards' after)
    std::vector<std::optional<SeeFile>> see; ///< AzaharFrame kiu140w: the parts', as `files`
    std::size_t flash_end = 0;  ///< AzaharFrame kiuflash: then the bullets' files, to the end
    float flash_push = 0.0f;    ///< AzaharFrame kiuflash: FlashPush (metres, the class's fit)
    float flash_push_fist = 0.0f; ///< AzaharFrame kiuinteg: from the fist's front (AimSource::Fist)
    float barrel_push = 0.0f; ///< AzaharFrame fixc: BarrelPush along a cannon's barrel (metres)
    int pack_textures = 0; ///< colour images taken from the texture pack
    /// AzaharFrame kiuarm: Pit's arm's file (the last of `files`; SIZE_MAX for none).
    std::size_t arm_file = SIZE_MAX;
    FrameWeapons::ArmInfo arm;
    bool arm_looked = false;
};

ControllerModels::ControllerModels() = default;

ControllerModels::~ControllerModels() {
    DestroyXr();
    if (loader.joinable()) {
        loader.join();
    }
    if (weapon_loader.joinable()) { // AzaharFrame kiuguns
        weapon_loader.join();
    }
}

// AzaharFrame projscreen: in screens mode the image is always the projection layer (the top
// screen is in it; as eye quads it would be an overlay again), whatever the in-front choice.
bool ControllerModels::AsEyeQuads() const {
    return ModelsAsQuads(over_) && !(gpu && gpu->screens);
}

const XrCompositionLayerBaseHeader* ControllerModels::Layer() const {
    // AzaharFrame ctrlglitch: with the quads, too, while their canvas moves (model_plane.h).
    // test3d: projscreen's AsEyeQuads first: in screens mode always the projection layer.
    // 1.2.0 RC2 (the owner: the models doubled on head turns and dipped behind the screens): the
    // projection layer during a canvas move is SteamVR's main layer, under every screen, and it
    // can show with the quads not yet shrunk, a second image. Now the models are simply hidden
    // for the move's few refreshes. Live test switch AZAHARFRAME_XR_CANVAS_FALLBACK=1: the
    // projection layer during the move, as before. AzaharFrame ctrl2: with two canvases a move
    // hides nothing (model_plane.h CanvasDouble); FALLBACK=1 goes back to one canvas.
    const bool fallback =
        Common::FrameTestSwitches::Value("AZAHARFRAME_XR_CANVAS_FALLBACK").value_or("0") == "1";
    const bool wanted =
        !AsEyeQuads() || (fallback && gpu && gpu->canvas_on && gpu->step.projection);
    return layer_ready && wanted
               ? reinterpret_cast<const XrCompositionLayerBaseHeader*>(&gpu->layer)
               : nullptr;
}

// AzaharFrame ctrlfront: the image released last as each eye's quad: the eye's view at the
// distance it was drawn for, so it shows just as the projection layer would (model_plane.h).
bool ControllerModels::EyeQuads(EyeQuadSet& out) const {
    out.count = 0;
    out.keep = 0;
    if (!layer_ready || !AsEyeQuads()) {
        return false;
    }
    const Gpu& g = *gpu;
    // AzaharFrame ctrlglitch: the canvas's place in the room, which changes only through the
    // handover (model_plane.h), shrunk to nothing in place while it is not shown.
    const auto canvas_quads = [&](int side, const EyePlane* planes, bool shown) {
        for (std::size_t e = 0; e < 2; e++) {
            const EyePlane& plane = planes[e];
            const float k = shown ? 1.0f : kCanvasShrink;
            Quad& q = out.quad[out.count++];
            q.swapchain = g.SwapchainOf(side);
            q.image_rect = {{static_cast<int32_t>(g.eye_w * e), 0},
                            {static_cast<int32_t>(g.eye_w), static_cast<int32_t>(g.eye_h)}};
            q.pose = ToXr(plane.pose);
            q.size = {plane.width_m * k, plane.height_m * k};
            q.eye = e == 0 ? XR_EYE_VISIBILITY_LEFT : XR_EYE_VISIBILITY_RIGHT;
            q.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        }
    };
    // AzaharFrame ctrl2: the two canvases' pairs, side 0's first, every refresh (so they keep
    // their overlays); a side with no canvas yet goes out shrunk at the other's place.
    if (g.canvas_on && g.double_on) {
        const CanvasPairFrame& p = g.pair_step;
        std::array<const Gpu::Canvas*, 2> c{g.FindCanvas(p.canvas[0]), g.FindCanvas(p.canvas[1])};
        if (!c[0] && !c[1]) {
            return false;
        }
        for (int s = 0; s < 2; s++) {
            const Gpu::Canvas* own = c[static_cast<std::size_t>(s)];
            canvas_quads(s, (own ? own : c[static_cast<std::size_t>(1 - s)])->eye.data(),
                         own && p.shown[static_cast<std::size_t>(s)]);
        }
        out.keep = p.front == 1 ? 2 : 0;
        return true;
    }
    if (g.canvas_on) {
        const Gpu::Canvas* canvas = g.FindCanvas(g.step.canvas);
        if (!canvas) {
            return false;
        }
        canvas_quads(g.single_side, canvas->eye.data(), g.step.quads_shown);
        return true;
    }
    out.count = 2;
    for (int e = 0; e < 2; e++) {
        const XrFovf& fov = g.shown_views.fov[e];
        const EyePlane plane =
            PlaneForEye(FromXr(g.shown_views.eye[e]), fov.angleLeft, fov.angleRight, fov.angleUp,
                        fov.angleDown, g.shown_plane);
        Quad& q = out.quad[static_cast<std::size_t>(e)];
        q.swapchain = g.SwapchainOf(g.shown_side);
        q.image_rect = g.layer_views[static_cast<std::size_t>(e)].subImage.imageRect;
        q.pose = ToXr(plane.pose);
        q.size = {plane.width_m, plane.height_m};
        q.eye = e == 0 ? XR_EYE_VISIBILITY_LEFT : XR_EYE_VISIBILITY_RIGHT;
        q.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    }
    return true;
}

void ControllerModels::DestroyXr() {
    layer_ready = false;
    if (!gpu) {
        return;
    }
    Gpu& g = *gpu;
    if (g.device) {
        if (g.in_flight) {
            static_cast<void>(g.device.waitForFences(g.fence, true, 1'000'000'000));
            XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
            const XrSwapchain sc = g.SwapchainOf(g.drawn_side); // AzaharFrame ctrl2
            g.queue_lock->With([&] { return Xr().xrReleaseSwapchainImage(sc, &ri); });
            // AzaharFrame kiu140: the release may have sent work of the runtime's own.
            try {
                g.queue_lock->With([&] {
                    g.queue.waitIdle();
                    return 0;
                });
            } catch (const std::exception& e) {
                LOG_ERROR(Frontend, "xr: waiting for the GPU before the models go: {}", e.what());
            }
        }
        if (g.state == 1) {
            static_cast<void>(g.device.waitForFences(g.upload_fence, true, 1'000'000'000));
        }
        // AzaharFrame kiuguns: the weapon in hand (an upload under way finishes first).
        if (g.weapon_uploading) {
            static_cast<void>(g.device.waitForFences(g.weapon_fence, true, 1'000'000'000));
        }
        for (auto* w : {g.weapon_live.get(), g.weapon_uploading.get()}) {
            if (w) {
                g.FreeWeapon(*w);
            }
        }
        for (auto& w : g.weapon_retired) {
            g.FreeWeapon(*w);
        }
        if (g.weapon_staging) {
            g.device.destroyBuffer(g.weapon_staging);
            g.device.freeMemory(g.weapon_staging_memory);
        }
        for (auto& [key, sampler] : g.weapon_samplers) {
            g.device.destroySampler(sampler);
        }
        // AzaharFrame kiu140: Pit's hand (its buffers and images are the owned ones)
        if (g.pit.sampler) {
            g.device.destroySampler(g.pit.sampler);
        }
        if (g.pit.pool) {
            g.device.destroyDescriptorPool(g.pit.pool);
        }
        for (const vk::Sampler s : g.old_pit_samplers) {
            g.device.destroySampler(s);
        }
        for (const vk::DescriptorPool p : g.old_pit_pools) {
            g.device.destroyDescriptorPool(p);
        }
        if (g.weapon_pool) {
            g.device.destroyDescriptorPool(g.weapon_pool);
        }
        if (g.weapon_fence) {
            g.device.destroyFence(g.weapon_fence);
        }
        // AzaharFrame projscreen
        g.frame_gen.Destroy();
        g.diorama.Destroy();
        g.DestroyScreenViews();
        if (g.screen_pipeline) {
            g.device.destroyPipeline(g.screen_pipeline);
        }
        if (g.screen_layout) {
            g.device.destroyPipelineLayout(g.screen_layout);
        }
        if (g.screen_pool) {
            g.device.destroyDescriptorPool(g.screen_pool);
        }
        if (g.screen_set_layout) {
            g.device.destroyDescriptorSetLayout(g.screen_set_layout);
        }
        if (g.screen_sampler) {
            g.device.destroySampler(g.screen_sampler);
        }
        for (auto fb : g.framebuffers) {
            g.device.destroyFramebuffer(fb);
        }
        for (auto v : g.swap_views) {
            g.device.destroyImageView(v);
        }
        for (auto fb : g.second.framebuffers) { // AzaharFrame ctrl2
            g.device.destroyFramebuffer(fb);
        }
        for (auto v : g.second.views) {
            g.device.destroyImageView(v);
        }
        for (auto v : g.views) {
            g.device.destroyImageView(v);
        }
        for (auto& [image, memory] : g.owned_images) {
            g.device.destroyImage(image);
            g.device.freeMemory(memory);
        }
        for (auto& [buffer, memory] : g.buffers) {
            g.device.destroyBuffer(buffer);
            g.device.freeMemory(memory);
        }
        if (g.staging) {
            g.device.destroyBuffer(g.staging);
            g.device.freeMemory(g.staging_memory);
        }
        if (g.pipeline) {
            g.device.destroyPipeline(g.pipeline);
        }
        if (g.pipeline_add) {
            g.device.destroyPipeline(g.pipeline_add);
        }
        if (g.pipeline_occluder) { // AzaharFrame ctrlfront
            g.device.destroyPipeline(g.pipeline_occluder);
        }
        if (g.queries) {
            g.device.destroyQueryPool(g.queries);
        }
        for (const vk::Pipeline p : {g.pipeline_depth, g.pipeline_fade, g.pipeline_add_held,
                                     g.pipeline_pit, g.pipeline_pit_fade, g.pipeline_pit_depth}) { // kiuopacity, kiu140
            if (p) {
                g.device.destroyPipeline(p);
            }
        }
        if (g.pipeline_layout) {
            g.device.destroyPipelineLayout(g.pipeline_layout);
        }
        if (g.render_pass) {
            g.device.destroyRenderPass(g.render_pass);
        }
        if (g.descriptor_pool) {
            g.device.destroyDescriptorPool(g.descriptor_pool);
        }
        if (g.set_layout) {
            g.device.destroyDescriptorSetLayout(g.set_layout);
        }
        if (g.sampler) {
            g.device.destroySampler(g.sampler);
        }
        if (g.fence) {
            g.device.destroyFence(g.fence);
        }
        if (g.upload_fence) {
            g.device.destroyFence(g.upload_fence);
        }
        if (g.pool) {
            g.device.destroyCommandPool(g.pool);
        }
    }
    if (g.swapchain != XR_NULL_HANDLE) {
        const auto destroy = [&] { return Xr().xrDestroySwapchain(g.swapchain); };
        g.queue_lock ? g.queue_lock->With(destroy) : destroy();
        // AzaharFrame projdef: its eye quads' slots go before the next frame's list
        // (retired_swapchains.h): a live switch to the projection layer sent the dead handle.
        RetiredSwapchains::Note(reinterpret_cast<uint64_t>(g.swapchain));
    }
    if (g.second.swapchain != XR_NULL_HANDLE) { // AzaharFrame ctrl2: the same for the second
        const auto destroy = [&] { return Xr().xrDestroySwapchain(g.second.swapchain); };
        g.queue_lock ? g.queue_lock->With(destroy) : destroy();
        RetiredSwapchains::Note(reinterpret_cast<uint64_t>(g.second.swapchain));
    }
    gpu.reset();
}

namespace {

// Reads both hands (the loader thread).
bool ReadFiles(std::array<ModelFile, 2>& files) {
    std::string error;
    if (!ReadControllerModels(files, error)) {
#ifdef AZAHARVR_QUEST
        // No Frame controllers here and none drawn: an empty model each, so the pass can still
        // draw the weapon in hand.
        for (ModelFile& f : files) {
            f = {};
            f.version = 1;
            f.flags = kModelFlagAimSpace | kModelFlagFlatSurface;
            f.vertices.assign(3 * kModelVertexFloats, 0.0f);
            f.indices = {0, 1, 2};
            f.tex_width = f.tex_height = 1;
            f.colour.assign(4, 0);
            f.surface.assign(4, 0);
        }
        LOG_INFO(Frontend, "xr: controller models: none ({}); the weapon in hand only", error);
        return true;
#endif
        LOG_WARNING(Frontend, "xr: controller models: {} (only the beams are drawn; "
                              "azahar --frame-controller-models makes them)",
                    error);
        return false;
    }
    return true;
}

} // namespace

void ControllerModels::NoteLayerGap(int64_t now_ns) { // AzaharFrame fixc
    LayerGapState s;
    s.wanted = gap_wanted;
    s.lost = gap_lost;
    s.rebuilt = gap_rebuilt;
    s.failed = load_state == 3 || (gpu && gpu->state == 3);
    s.ready = load_state == 2 && gpu && gpu->state == 2;
    s.screens = gpu ? gpu->screens : screens_mode;
    s.screens_layer = layer_ready; // FrameScreens's (Frame gives none in screens mode)
    s.as_quads = AsEyeQuads();
    if (gpu) {
        const Gpu& g = *gpu;
        s.has_image = g.has_image;
        s.fresh = g.shown_fresh;
        s.canvas_on = g.canvas_on;
        s.canvas_found = g.FindCanvas(g.step.canvas) != nullptr;
        s.quads_shown = g.step.quads_shown;
        s.projection = g.step.projection;
    }
    s.quads_dropped = gap_quads_dropped;
    s.layer_dropped = gap_layer_dropped;
    gap_quads_dropped = gap_layer_dropped = false;
    if (const auto why = LayerGapFor(s)) {
        gap_log.Gap(*why);
    } else if (s.wanted) {
        gap_rebuilt = false;
    }
    if (const auto line = gap_log.Take(now_ns)) {
        LOG_INFO(Frontend, "{}", *line);
    }
}

void ControllerModels::NoteHands(const std::array<Hand, 2>& hands, int64_t now_ns) {
    gap_wanted = hands[0].shown || hands[1].shown;
    gap_lost = false;
    for (std::size_t h = 0; h < hands.size(); h++) {
        if (hands[h].shown) {
            gap_shown_ns[h] = now_ns;
        } else if (!gap_wanted && !hands[h].tracked && gap_shown_ns[h] >= 0 &&
                   now_ns - gap_shown_ns[h] <= kLayerGapLostNs) {
            gap_lost = true;
        }
    }
}

void ControllerModels::Frame(Runtime& rt, const ViewPose& views, const std::array<Hand, 2>& hands,
                             ControllersInFront choice, const std::vector<Occluder>& occluders) {
    // AzaharFrame fixc: the refresh before, as it went out, before anything here changes it.
    {
        const int64_t now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count();
        NoteLayerGap(now_ns);
        NoteHands(hands, now_ns);
    }
    layer_ready = false;
    over_ = choice; // AzaharFrame ctrlfront
    muzzle_hand = -1; // AzaharFrame kiuguns: FitWeapon sets it again
    // AzaharFrame projscreen: in screens mode the pass is wanted for the screen too.
    const bool any = hands[0].shown || hands[1].shown || screens_mode;
    if (gpu && (gpu->screens != screens_mode || (screens_mode && gpu->scale != screens_scale))) {
        LOG_INFO(Frontend, "xr: projection screens {} (scale {:.2f}): the models' pass is made again",
                 screens_mode ? "on" : "off", screens_scale);
        DestroyXr();
        gap_rebuilt = true; // AzaharFrame fixc
    }

    // AzaharFrame fixc: the game's shots seen while Projectiles is on (the 5 s summary), here
    // before anything can return early.
    {
        bool on = false;
        for (const Hand& hand : hands) {
            if (!hand.shots.on) {
                continue;
            }
            if (on) {
                break; // one hand's shots (the aiming hand's)
            }
            on = true;
            if (shot_log_on && hand.shots.shots != shot_log_shots) {
                shot_log.Seen(hand.shots.shots - shot_log_shots);
            }
            shot_log_shots = hand.shots.shots;
        }
        shot_log_on = on;
    }

    // ---- The files, once a run, on a thread ----
    if (load_state == 0) {
        if (!any) {
            return; // nothing wanted yet: read nothing
        }
        files = std::make_unique<Files>();
        load_state = 1;
        loader = std::thread([this] {
            Files& f = *files;
            if (!ReadFiles(f.hand)) {
                load_state = 3;
                return;
            }
            const std::string vert = std::string{"#version 450\n"} + Shaders::kModelVert;
            const std::string frag_lin =
                std::string{"#version 450\n#define OUT_LINEAR true\n"} + Shaders::kModelFrag;
            const std::string frag_srgb =
                std::string{"#version 450\n#define OUT_LINEAR false\n"} + Shaders::kModelFrag;
            f.vert_spv = Vulkan::CompileGLSL(vert, vk::ShaderStageFlagBits::eVertex);
            f.frag_spv_linear = Vulkan::CompileGLSL(frag_lin, vk::ShaderStageFlagBits::eFragment);
            f.frag_spv = Vulkan::CompileGLSL(frag_srgb, vk::ShaderStageFlagBits::eFragment);
            if (f.vert_spv.empty() || f.frag_spv.empty() || f.frag_spv_linear.empty()) {
                LOG_ERROR(Frontend, "xr: controller models: the shaders did not compile");
                load_state = 3;
                return;
            }
            // AzaharFrame kiu140: Pit's arm (the hand file's shader; without it, no arm).
            ReadPitModel();
            f.pit_frag_spv_linear = Vulkan::CompileGLSL(
                std::string{"#version 450\n#define OUT_LINEAR true\n"} + Shaders::kPitHandFrag,
                vk::ShaderStageFlagBits::eFragment);
            f.pit_frag_spv = Vulkan::CompileGLSL(
                std::string{"#version 450\n#define OUT_LINEAR false\n"} + Shaders::kPitHandFrag,
                vk::ShaderStageFlagBits::eFragment);
            if (f.pit_frag_spv.empty() || f.pit_frag_spv_linear.empty()) {
                LOG_ERROR(Frontend, "xr: Pit's arm: the shader did not compile");
            }
            // AzaharFrame ctrlfront: without it the models go over every screen and panel.
            f.occluder_vert_spv = Vulkan::CompileGLSL(
                std::string{"#version 450\n"} + Shaders::kOccluderVert,
                vk::ShaderStageFlagBits::eVertex);
            if (f.occluder_vert_spv.empty()) {
                LOG_WARNING(Frontend, "xr: controller models: the occluder shader did not compile; "
                                      "the controllers go over every screen");
            }
            for (std::size_t h = 0; h < 2; h++) { // AzaharFrame ctrlfront
                f.sphere[h] = ModelBoundingSphere(f.hand[h].vertices, kModelVertexFloats,
                                                  kMovingPartsMargin);
            }
            // AzaharFrame projscreen: the screen's shaders (used in screens mode only).
            f.screen_vert_spv = Vulkan::CompileGLSL(
                std::string{"#version 450\n"} + Shaders::kScreenVert, vk::ShaderStageFlagBits::eVertex);
            f.screen_frag_spv = Vulkan::CompileGLSL(std::string{"#version 450\n"} +
                                                        Shaders::kScreenFrag,
                                                    vk::ShaderStageFlagBits::eFragment);
            if (f.screen_vert_spv.empty() || f.screen_frag_spv.empty()) {
                LOG_ERROR(Frontend, "xr: projection screens: the shaders did not compile");
            }
            LOG_INFO(Frontend, "xr: controller models read ({} and {} triangles, textures {}x{})",
                     f.hand[0].indices.size() / 3, f.hand[1].indices.size() / 3,
                     f.hand[0].tex_width, f.hand[0].tex_height);
            load_state = 2;
        });
        return;
    }
    if (load_state != 2) {
        return;
    }
    if (loader.joinable()) {
        loader.join();
    }
    TakePit(); // AzaharFrame kiu140
    // ---- The GPU side, once a session ----
    if (!gpu) {
        if (!any) {
            return;
        }
        gpu = std::make_unique<Gpu>();
        try {
            Setup(rt);
        } catch (const std::exception& e) {
            LOG_ERROR(Frontend, "xr: controller models: setting up the pass failed: {}", e.what());
            gpu->state = 3;
        }
    }
    Gpu& g = *gpu;
    if (g.state == 3) {
        return;
    }
    auto& xr = Xr();
    if (g.state == 1) {
        if (g.device.getFenceStatus(g.upload_fence) != vk::Result::eSuccess) {
            return;
        }
        g.device.destroyBuffer(g.staging);
        g.device.freeMemory(g.staging_memory);
        g.staging = nullptr;
        g.staging_memory = nullptr;
        g.state = 2;
        LOG_INFO(Frontend, "xr: controller models on the GPU");
    }

    // ---- Release the image drawn on an earlier frame once the GPU is done with it ----
    TryRelease();
    // AzaharFrame kiuguns: the weapon in hand; a weapon swapped out is freed once no image
    // drawn with it is in flight.
    if (!g.in_flight && !g.weapon_retired.empty()) {
        for (auto& w : g.weapon_retired) {
            g.FreeWeapon(*w);
        }
        g.weapon_retired.clear();
    }
    {
        int weapon = -1;
        for (const Hand& hand : hands) {
            if (hand.shown && hand.weapon >= 0) {
                weapon = hand.weapon;
            }
        }
        UpdateWeapon(weapon);
        FitWeapon(views, hands);
        FitArms(views, hands); // AzaharFrame kiuarm
        // AzaharFrame kiuflash: a new shot flies from the muzzle (as fitted now) to its target.
        const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now().time_since_epoch())
                                .count();
        bool on = false;
        for (int h = 0; h < 2; h++) {
            const Hand& hand = hands[static_cast<std::size_t>(h)];
            const ShotSignal& sig = hand.shots;
            if (!sig.on) {
                continue;
            }
            on = true;
            if (!shots_was_on) {
                shots_seen = sig.shots; // what came before is not fired
            }
            if (sig.shots != shots_seen) {
                const uint32_t new_shots = sig.shots - shots_seen;
                shots_seen = sig.shots;
                // AzaharFrame fixc: why a shot is not fired, for the 5 s summary.
                const ShotSkip skip = !sig.target_valid ? ShotSkip::NoTarget
                                      : !muzzle         ? ShotSkip::NoMuzzle
                                      : muzzle_hand != h ? ShotSkip::OtherHand
                                      : !g.weapon_live || g.weapon_live->id != hand.weapon
                                          ? ShotSkip::NotLoaded
                                          : ShotSkip::Count;
                if (skip != ShotSkip::Count) {
                    shot_log.Skipped(skip, new_shots);
                } else {
                    const XrPosef aim = ToXr(hand.aim);
                    const Mat aim_m = FromPose(aim.orientation, aim.position);
                    const float push = (muzzle_fist ? g.weapon_live->flash_push_fist
                                                    : g.weapon_live->flash_push) *
                                       weapon_scale /
                                       std::max(FitClassScale(g.weapon_live->info.cls), 1e-6f);
                    // AzaharFrame fixc: a cannon's from its mouth (ShotOriginFor).
                    const ShotOrigin o =
                        ShotOriginFor(*muzzle, push, muzzle_barrel ? axis : std::nullopt);
                    const auto from = Apply(aim_m, o.from[0], o.from[1], o.from[2], 1.0f);
                    const int64_t flight = projectiles.Fire({from[0], from[1], from[2]},
                                                            sig.target, sig.charged, now,
                                                            sig.speed, sig.size);
                    const float dx = sig.target[0] - from[0], dy = sig.target[1] - from[1],
                                dz = sig.target[2] - from[2];
                    shot_log.Fired(flight, std::sqrt(dx * dx + dy * dy + dz * dz),
                                   (sig.charged ? kChargedSizeM : kRapidSizeM) *
                                       std::clamp(sig.size, 0.25f, 4.0f));
                    shot_log.SetOpacity(sig.opacity);
                    if (new_shots > 1) {
                        shot_log.Skipped(ShotSkip::SameFrame, new_shots - 1);
                    }
                }
            }
        }
        if (!on) {
            projectiles.Clear();
        }
        shots_was_on = on;
        shot_draws = projectiles.Current(now);
        if (const auto line = shot_log.Take(now)) { // AzaharFrame fixc
            LOG_INFO(Frontend, "{}", *line);
        }
    }
    if (!any) {
        g.shown_fresh = false; // when they come back, a new image first
        g.side_fresh = {};     // AzaharFrame ctrl2: for each canvas
        g.handover.Absent();   // AzaharFrame ctrlglitch: no quads go out
        g.pair.Absent();       // AzaharFrame ctrl2
        g.canvas_on = false;
        return;
    }
    if (screens_mode) {
        // AzaharFrame projscreen: drawn by FrameScreens, once the screens are placed.
        // test3d: no eye quads in screens mode, so no canvas (ctrlglitch) and none going out.
        g.canvas_on = false;
        g.handover.Absent();
        g.pair.Absent(); // AzaharFrame ctrl2
        pending_views = views;
        pending_hands = hands;
        return;
    }
    // AzaharFrame ctrlglitch: the quads' canvas (model_plane.h): moved when it no longer serves
    // the view, through the handover; then this refresh's step. AZAHARFRAME_XR_CANVAS=0 (live)
    // puts the quads at each image's eye views again, as before, for an A/B.
    const bool canvas_wanted =
        ModelsAsQuads(choice) &&
        Common::FrameTestSwitches::Value("AZAHARFRAME_XR_CANVAS").value_or("1") != "0";
    const bool canvas_was_on = g.canvas_on;
    g.canvas_on = canvas_wanted;
    // AzaharFrame ctrl2: two canvases (model_plane.h CanvasDouble), so a move no longer hides the
    // models; one, through the single handover as before, with the live test switch
    // AZAHARFRAME_XR_CANVAS_DOUBLE=0 (an A/B), with AZAHARFRAME_XR_CANVAS_FALLBACK=1 (the
    // projection layer during the single handover's moves), when the second swapchain could not
    // be made, and for a while after four quads had no room among the runtime's layers. A change
    // takes over the pair on view, so it shows no gap; to two canvases only between moves.
    if (pair_no_room) {
        pair_no_room = false;
        g.pair_short = kPairShortRefreshes;
    }
    const bool double_wanted =
        g.canvas_on &&
        Common::FrameTestSwitches::Value("AZAHARFRAME_XR_CANVAS_FALLBACK").value_or("0") != "1" &&
        Common::FrameTestSwitches::Value("AZAHARFRAME_XR_CANVAS_DOUBLE").value_or("1") != "0" &&
        !g.second.failed && g.pair_short == 0;
    if (g.pair_short > 0) {
        g.pair_short--;
    }
    if (double_wanted && g.second.swapchain == XR_NULL_HANDLE) {
        MakeSecond(rt);
    }
    if (!g.canvas_on) {
        // The quads at the eye views (the A/B) are on view elsewhere; Off has none.
        if (ModelsAsQuads(choice)) {
            g.handover.Elsewhere();
            g.pair.Reset(); // ctrl2: back through the single handover, then two again
            g.double_on = false;
        } else {
            g.handover.Absent();
            g.pair.Absent();
        }
    } else {
        if (!double_wanted && g.double_on) {
            const int front = g.pair.Front();
            if (front >= 0) {
                g.single_side = front;
                g.handover.Adopt(g.pair.FrontCanvas(), g.pair.FrontShown());
            } else {
                g.handover.Reset();
            }
            g.double_on = false;
        } else if (double_wanted && !g.double_on && g.second.ready && canvas_was_on &&
                   !g.handover.Busy() && !g.step.projection) {
            g.pair.Adopt(g.single_side, g.handover.Canvas(), g.handover.Shown());
            g.double_on = true;
        }
        const uint32_t newest = g.double_on ? g.pair.Canvas() : g.handover.Canvas();
        const bool busy = g.double_on ? g.pair.Busy() : g.handover.Busy();
        // Back from the A/B: a new canvas, through the handover.
        bool serves = newest != 0 && canvas_was_on;
        const Gpu::Canvas* current = g.FindCanvas(newest);
        const std::array<ModelSphere, 2> spheres = Spheres(hands);
        const std::size_t n = SphereCount(hands);
        for (int e = 0; e < 2 && serves; e++) {
            const XrFovf& fov = views.fov[e];
            const Input::Posef eye = FromXr(views.eye[e]);
            const auto models = ModelsViewBounds(eye, fov.angleLeft, fov.angleRight, fov.angleUp,
                                                 fov.angleDown, spheres.data(), n, kNear);
            serves = current && CanvasServes(current->eye[static_cast<std::size_t>(e)], eye,
                                              fov.angleLeft, fov.angleRight, fov.angleUp,
                                              fov.angleDown, models);
        }
        if (views.valid && !busy && (newest == 0 || !serves)) {
            std::array<std::optional<Input::Vec3f>, 2> at{};
            for (std::size_t h = 0; h < hands.size(); h++) {
                if (hands[h].shown) {
                    at[h] = hands[h].aim.position;
                }
            }
            const float distance = ModelPlaneDistance(FromXr(views.head), at);
            Gpu::Canvas& c = g.canvases[g.next_canvas % g.canvases.size()];
            c.id = g.next_canvas++;
            // 1.2.0 RC2 (the owner: the models flickered on every head turn; the log had up to
            // 22 moves in 10 s): a larger canvas, 10 degrees round the view (was 4), so a head
            // turn moves it far less often; a little less sharp. Live test switch
            // AZAHARFRAME_XR_CANVAS_MARGIN_DEG (1 to 30) to tune it in the headset.
            // AzaharFrame ctrl2 (the owner: the weapons soft at 10 degrees): 3 degrees with two
            // canvases, whose moves do not show; 10 still with the single handover.
            float margin_deg = g.double_on ? 3.0f : 10.0f;
            if (const auto v = Common::FrameTestSwitches::Value("AZAHARFRAME_XR_CANVAS_MARGIN_DEG")) {
                char* end = nullptr;
                const float f = std::strtof(v->c_str(), &end);
                if (end != v->c_str() && f >= 1.0f && f <= 30.0f) {
                    margin_deg = f;
                }
            }
            const float margin = margin_deg * 3.14159265f / 180.0f;
            for (std::size_t e = 0; e < 2; e++) {
                const XrFovf& fov = views.fov[e];
                c.eye[e] = PlaceCanvas(FromXr(views.eye[e]), fov.angleLeft, fov.angleRight,
                                       fov.angleUp, fov.angleDown, distance, margin);
            }
            g.double_on ? g.pair.Request(c.id) : g.handover.Request(c.id);
            g.canvas_moves++;
        }
        if (g.double_on) {
            // ctrl2: the pair's step, and what the gap count and Layer read of it (the quads on
            // view at full size; never the projection layer).
            const int front_before = g.pair.Front();
            g.pair_step = g.pair.Step(g.Released());
            g.step = {};
            g.step.canvas = g.pair_step.front >= 0
                                ? g.pair_step.canvas[static_cast<std::size_t>(g.pair_step.front)]
                                : 0;
            g.step.quads_shown = g.pair_step.shown[0] || g.pair_step.shown[1];
            if (front_before >= 0 && g.pair_step.front != front_before) {
                g.canvas_switches++;
            }
        } else {
            const std::size_t ss = static_cast<std::size_t>(g.single_side);
            g.step = g.handover.Step(g.has_image && g.shown_fresh,
                                     g.side_fresh[ss] ? g.side_canvas[ss] : 0);
            if (g.step.projection) {
                g.canvas_projection++;
            }
        }
    }

    // AzaharFrame ctrlglitch: the views the next image is drawn with: onto the quads' canvas,
    // seen from where the eyes are now (CanvasView); the eyes' own views without one (Off). With
    // a canvas the eye is not in front of, none is drawn (the canvas is about to move).
    // AzaharFrame ctrl2: with two canvases, onto the canvas of the side the pair's step names.
    std::optional<ViewPose> draw_views;
    uint32_t draw_canvas = 0;
    int draw_side = g.single_side;
    uint32_t target = g.step.canvas;
    if (g.canvas_on && g.double_on) {
        draw_side = g.pair_step.draw;
        target = draw_side >= 0 ? g.pair_step.canvas[static_cast<std::size_t>(draw_side)] : 0;
    }
    if (!g.canvas_on) {
        draw_views = views;
    } else if (const Gpu::Canvas* c = g.FindCanvas(target); c && views.valid) {
        std::array<std::optional<CanvasEye>, 2> ce{};
        for (std::size_t e = 0; e < 2; e++) {
            const XrVector3f& p = views.eye[e].position;
            ce[e] = CanvasView(c->eye[e], {p.x, p.y, p.z});
        }
        if (ce[0] && ce[1]) {
            draw_views = views;
            for (std::size_t e = 0; e < 2; e++) {
                draw_views->eye[e] = ToXr(ce[e]->pose);
                draw_views->fov[e] = {ce[e]->angle_left, ce[e]->angle_right, ce[e]->angle_up,
                                      ce[e]->angle_down};
            }
            draw_canvas = c->id;
        }
    }

    // AzaharFrame ctrl2: the second swapchain's first image, blank, so its quads can go out.
    if (!g.in_flight && g.second.swapchain != XR_NULL_HANDLE && !g.second.ready) {
        DrawBlankSecond();
    }

    // ---- Draw the next one ----
    if (!g.in_flight && views.valid && draw_views) {
        // AzaharFrame ctrl2: into the swapchain of the side it is drawn for.
        const XrSwapchain sc = g.SwapchainOf(draw_side);
        bool& acquired = draw_side == 1 ? g.second.acquired : g.acquired;
        uint32_t& index = draw_side == 1 ? g.second.index : g.index;
        if (!acquired) {
            XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
            if (XR_SUCCEEDED(g.queue_lock->With(
                    [&] { return xr.xrAcquireSwapchainImage(sc, &ai, &index); }))) {
                acquired = true;
            }
        }
        XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wi.timeout = 0;
        if (acquired && xr.xrWaitSwapchainImage(sc, &wi) == XR_SUCCESS) {
            acquired = false;
            g.drawn_side = draw_side;
            // AzaharFrame ctrlfront: the screens' and panels' depth while the image goes out as
            // the eye quads (and with the shader); the eye quads at the nearer controller's depth.
            static const std::vector<Occluder> kNone;
            const std::vector<Occluder>& occ =
                ModelsAsQuads(choice) && g.pipeline_occluder ? occluders : kNone;
            std::array<std::optional<Input::Vec3f>, 2> at{};
            for (std::size_t h = 0; h < hands.size(); h++) {
                if (hands[h].shown) {
                    at[h] = hands[h].aim.position;
                }
            }
            g.drawn_plane = ModelPlaneDistance(FromXr(views.head), at);
            g.drawn_occluders = occ.size();
            g.drawn_canvas = draw_canvas; // AzaharFrame ctrlglitch
            Record(*draw_views, hands, occ);
            const vk::SubmitInfo submit{.commandBufferCount = 1, .pCommandBuffers = &g.cmd};
            g.queue_lock->With([&] {
                g.queue.submit(submit, g.fence);
                return 0;
            });
            g.in_flight = true;
            g.drawn_views = *draw_views; // AzaharFrame ctrlglitch: the views it was drawn with
        }
    }

    // AzaharFrame projscreen: AZAHARFRAME_XR_MODELS_GPU_TIME=1, the models' pass alone, timed.
    if (g.time_log) {
        const auto now = std::chrono::steady_clock::now();
        if (g.stats_since == std::chrono::steady_clock::time_point{}) {
            g.stats_since = now;
        }
        if (std::chrono::duration<double>(now - g.stats_since).count() >= 1.0) {
            LOG_INFO(Frontend, "xr: controller models: GPU {:.2f} ms a draw (max {:.2f}, {} timed; "
                               "{}x{} per eye, {}x MSAA)",
                     g.stat_gpu_n ? g.stat_gpu_sum / g.stat_gpu_n : 0.0, g.stat_gpu_max,
                     g.stat_gpu_n, g.eye_w, g.eye_h, static_cast<int>(g.samples));
            g.stats_since = now;
            g.stat_gpu_n = 0;
            g.stat_gpu_sum = g.stat_gpu_max = 0.0;
        }
    }

    // ---- The layer: the image released last, at the eyes it was drawn for ----
    if (g.has_image && g.shown_fresh) {
        for (int e = 0; e < 2; e++) {
            auto& v = g.layer_views[static_cast<std::size_t>(e)];
            v.pose = g.shown_views.eye[e];
            v.fov = g.shown_views.fov[e];
            v.subImage.swapchain = g.SwapchainOf(g.shown_side); // AzaharFrame ctrl2
            v.subImage.imageRect = {{static_cast<int32_t>(g.eye_w * e), 0},
                                    {static_cast<int32_t>(g.eye_w), static_cast<int32_t>(g.eye_h)}};
            v.subImage.imageArrayIndex = 0;
        }
        g.layer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        g.layer.space = rt.local_space;
        g.layer.viewCount = 2;
        g.layer.views = g.layer_views.data();
        layer_ready = true;
    }
}

void ControllerModels::TryRelease() {
    Gpu& g = *gpu;
    if (!g.in_flight || g.device.getFenceStatus(g.fence) != vk::Result::eSuccess) {
        return;
    }
    g.device.resetFences(g.fence);
    XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    const XrSwapchain sc = g.SwapchainOf(g.drawn_side); // AzaharFrame ctrl2
    const XrResult r = g.queue_lock->With([&] { return Xr().xrReleaseSwapchainImage(sc, &ri); });
    g.in_flight = false;
    const bool blank = g.drawn_blank;
    g.drawn_blank = false;
    if (XR_SUCCEEDED(r) && blank) {
        g.second.ready = true; // AzaharFrame ctrl2: its quads can go out from now on
    } else if (XR_SUCCEEDED(r)) {
        // AzaharFrame ctrl2: the side it went into and the canvas it was drawn for there.
        const std::size_t side = static_cast<std::size_t>(g.drawn_side);
        g.shown_side = g.drawn_side;
        g.side_canvas[side] = g.drawn_canvas;
        g.side_fresh[side] = true;
        g.has_image = true;
        g.shown_views = g.drawn_views;
        g.shown_fresh = true;
        g.shown_plane = g.drawn_plane; // AzaharFrame ctrlfront
        g.shown_canvas = g.drawn_canvas; // AzaharFrame ctrlglitch
        g.shown_screen = g.drawn_screen; // AzaharFrame projscreen
        g.shown_keyed = g.drawn_keyed;
        g.shown_serial = g.drawn_serial;
    }
    // AzaharFrame projscreen: the views made for the draw that is done; ctrlfront: its GPU time
    // (no wait: the fence has signalled).
    g.DestroyScreenViews();
    if (blank) {
        return; // no timestamps in it
    }
    NoteGpuTime(std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now().time_since_epoch())
                    .count());
}

// AzaharFrame ctrl2: the second canvas's swapchain, as Setup makes the first (the same size and
// format, its own image views and framebuffers on the same MSAA and depth targets: one image is
// drawn at a time). Failing, it stays one canvas for the session.
void ControllerModels::MakeSecond(Runtime& rt) {
    Gpu& g = *gpu;
    Gpu::Second& sc = g.second;
    auto& xr = Xr();
    XrSwapchainCreateInfo sci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    sci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
    sci.format = rt.swapchain_format;
    sci.sampleCount = 1;
    sci.width = g.eye_w * 2;
    sci.height = g.eye_h;
    sci.faceCount = 1;
    sci.arraySize = 1;
    sci.mipCount = 1;
    const XrResult r =
        g.queue_lock->With([&] { return xr.xrCreateSwapchain(rt.session, &sci, &sc.swapchain); });
    if (XR_FAILED(r)) {
        sc.swapchain = XR_NULL_HANDLE;
        sc.failed = true;
        LOG_WARNING(Frontend, "xr: controller models: no second canvas ({}): one canvas, hidden "
                              "while it moves",
                    ResultName(r));
        return;
    }
    uint32_t count = 0;
    xr.xrEnumerateSwapchainImages(sc.swapchain, 0, &count, nullptr);
    std::vector<XrSwapchainImageVulkan2KHR> list(count, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR});
    xr.xrEnumerateSwapchainImages(sc.swapchain, count, &count,
                                  reinterpret_cast<XrSwapchainImageBaseHeader*>(list.data()));
    const vk::Format format = static_cast<vk::Format>(rt.swapchain_format);
    const bool msaa = g.samples != vk::SampleCountFlagBits::e1;
    for (uint32_t i = 0; i < count; i++) {
        sc.images.push_back(list[i].image);
        const vk::ImageView v = g.device.createImageView({
            .image = vk::Image{list[i].image},
            .viewType = vk::ImageViewType::e2D,
            .format = format,
            .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
        });
        sc.views.push_back(v);
        const std::vector<vk::ImageView> fb_views =
            msaa ? std::vector<vk::ImageView>{g.msaa_view, g.depth_view, v}
                 : std::vector<vk::ImageView>{v, g.depth_view};
        sc.framebuffers.push_back(g.device.createFramebuffer({
            .renderPass = g.render_pass,
            .attachmentCount = static_cast<uint32_t>(fb_views.size()),
            .pAttachments = fb_views.data(),
            .width = g.eye_w * 2,
            .height = g.eye_h,
            .layers = 1,
        }));
    }
    LOG_INFO(Frontend, "xr: controller models: a second canvas, {} images of {}x{} ({} MB)", count,
             g.eye_w * 2, g.eye_h,
             (static_cast<uint64_t>(count) * g.eye_w * 2 * g.eye_h * 4) >> 20);
}

// AzaharFrame ctrl2: the second swapchain's first image, cleared to nothing (the pass with no
// draws), released like any other; a quad of a swapchain with no image released is invalid.
void ControllerModels::DrawBlankSecond() {
    Gpu& g = *gpu;
    Gpu::Second& sc = g.second;
    auto& xr = Xr();
    if (!sc.acquired) {
        XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        if (XR_SUCCEEDED(g.queue_lock->With(
                [&] { return xr.xrAcquireSwapchainImage(sc.swapchain, &ai, &sc.index); }))) {
            sc.acquired = true;
        }
    }
    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = 0;
    if (!sc.acquired || xr.xrWaitSwapchainImage(sc.swapchain, &wi) != XR_SUCCESS) {
        return;
    }
    sc.acquired = false;
    vk::CommandBuffer& c = g.cmd;
    c.reset();
    c.begin({.flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    std::array<vk::ClearValue, 3> clears{};
    clears[1].depthStencil = vk::ClearDepthStencilValue{1.0f, 0};
    c.beginRenderPass({.renderPass = g.render_pass,
                       .framebuffer = sc.framebuffers[sc.index],
                       .renderArea = {{0, 0}, {g.eye_w * 2, g.eye_h}},
                       .clearValueCount = static_cast<uint32_t>(clears.size()),
                       .pClearValues = clears.data()},
                      vk::SubpassContents::eInline);
    c.endRenderPass();
    c.end();
    const vk::SubmitInfo submit{.commandBufferCount = 1, .pCommandBuffers = &c};
    g.queue_lock->With([&] {
        g.queue.submit(submit, g.fence);
        return 0;
    });
    g.in_flight = true;
    g.drawn_side = 1;
    g.drawn_blank = true;
}

void ControllerModels::SetScreensMode(bool on, float scale, bool diorama, bool frame_gen) {
    screens_mode = PassDrawsScreens(on, diorama, Common::FrameProduct::kQuest, frame_gen);
    screens_scale = scale;
}

ProjLayer ControllerModels::FrameScreens(Runtime& rt, const ProjScreens& screens) {
    ProjLayer out;
    layer_ready = false;
    if (!screens_mode || !gpu || gpu->state != 2 || !gpu->screens || !gpu->screen_pipeline) {
        return out;
    }
    Gpu& g = *gpu;
    auto& xr = Xr();
    TryRelease(); // the image drawn on the last refresh is usually done by now
    const auto now = std::chrono::steady_clock::now();
    if (g.stats_since == std::chrono::steady_clock::time_point{}) {
        g.stats_since = now;
    }
    const bool hands = pending_hands[0].shown || pending_hands[1].shown;
    // projb: the top screen's swapchain was made again and has no picture yet: the last image
    // with the screen stays (at its own views, so it stays put in the room) for a few refreshes,
    // rather than an image without the screen.
    const bool hold = screens.gap && !screens.Any() && g.has_image && g.shown_fresh &&
                      g.shown_screen && g.gap_held < kGapHoldRefreshes;
    if (hold) {
        g.gap_held++;
        g.stat_gap++;
    } else if (!screens.gap) {
        g.gap_held = 0;
    }
    if (!hold && !hands && !screens.Any()) {
        g.shown_fresh = false;
    } else {
        // ---- Draw this refresh's image: the screen, then the models ----
        if (hold) {
            // nothing new drawn: the layer below shows the last image again
        } else if (g.in_flight) {
            g.stat_busy++; // the layer shows the last image again, at its own views
            // AzaharFrame frameblack: for Dynamic Resolution (the GPU busy).
            Common::StallTelemetry::Get().xr_pass_repeats.fetch_add(1, std::memory_order_relaxed);
        } else if (pending_views.valid && pending_views.views_valid) {
            if (!g.acquired) {
                XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
                if (XR_SUCCEEDED(g.queue_lock->With(
                        [&] { return xr.xrAcquireSwapchainImage(g.swapchain, &ai, &g.index); }))) {
                    g.acquired = true;
                }
            }
            XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
            wi.timeout = 0;
            if (g.acquired && xr.xrWaitSwapchainImage(g.swapchain, &wi) == XR_SUCCESS) {
                g.acquired = false;
                // No occluders: the top screen's own depth is in the image, and every quad
                // (the bottom screen, panels) goes over the projection layer anyway.
                static const std::vector<Occluder> kNoOccluders;
                g.drawn_occluders = 0;
                g.drawn_side = 0; // AzaharFrame ctrl2: one swapchain in screens mode
                Record(pending_views, pending_hands, kNoOccluders, &screens);
                const vk::SubmitInfo submit{.commandBufferCount = 1, .pCommandBuffers = &g.cmd};
                g.queue_lock->With([&] {
                    g.queue.submit(submit, g.fence);
                    return 0;
                });
                g.in_flight = true;
                g.drawn_views = pending_views;
                g.drawn_screen = screens.Any();
                g.drawn_keyed = screens.key.has_value();
                g.drawn_serial = screens.eye[0].shown ? screens.eye[0].serial : screens.eye[1].serial;
                g.stat_draws++;
                g.stat_screen_draws += g.drawn_screen ? 1 : 0;
                Common::StallTelemetry::Get().xr_pass_draws.fetch_add(
                    1, std::memory_order_relaxed); // AzaharFrame frameblack
            }
        }
        // ---- The layer: the image released last, at the eyes it was drawn for ----
        if (g.has_image && g.shown_fresh) {
            for (int e = 0; e < 2; e++) {
                auto& v = g.layer_views[static_cast<std::size_t>(e)];
                v.pose = g.shown_views.eye[e];
                v.fov = g.shown_views.fov[e];
                v.subImage.swapchain = g.swapchain;
                v.subImage.imageRect = {{static_cast<int32_t>(g.eye_w * e), 0},
                                        {static_cast<int32_t>(g.eye_w), static_cast<int32_t>(g.eye_h)}};
                v.subImage.imageArrayIndex = 0;
            }
            g.layer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
            g.layer.space = rt.local_space;
            g.layer.viewCount = 2;
            g.layer.views = g.layer_views.data();
            layer_ready = true;
            out.layer = Layer();
            out.has_screen = g.shown_screen;
            out.keyed = g.shown_keyed;
            g.stat_layers += out.has_screen ? 1 : 0;
        }
    }
    const double since = std::chrono::duration<double>(now - g.stats_since).count();
    if (since >= 1.0) {
        LOG_INFO(Frontend,
                 "xr: projection screens: {:.1f}s {} draws ({} with the top screen), {} refreshes "
                 "showed the last image again (GPU busy), {} kept it over a new swapchain, {} "
                 "layers with the screen; GPU {:.2f} ms "
                 "a draw (max {:.2f}, {} timed; screen and models, {}x{} per eye, {}x MSAA, scale "
                 "{:.2f})",
                 since, g.stat_draws, g.stat_screen_draws, g.stat_busy, g.stat_gap, g.stat_layers,
                 g.stat_gpu_n ? g.stat_gpu_sum / g.stat_gpu_n : 0.0, g.stat_gpu_max, g.stat_gpu_n,
                 g.eye_w, g.eye_h, static_cast<int>(g.samples), g.scale);
        g.stats_since = now;
        g.stat_draws = g.stat_screen_draws = g.stat_busy = g.stat_layers = g.stat_gpu_n = 0;
        g.stat_gap = 0;
        g.stat_gpu_sum = g.stat_gpu_max = 0.0;
    }
    return out;
}

void ControllerModels::Setup(Runtime& rt) {
    Gpu& g = *gpu;
    Files& f = *files;
    auto& xr = Xr();
    g.queue_lock = &rt.queue_lock;
    g.device = vk::Device{rt.vulkan->Device()};
    g.physical = vk::PhysicalDevice{rt.vulkan->PhysicalDevice()};
    g.queue = g.device.getQueue(rt.vulkan->QueueFamily(), 0);
    const vk::Format format = static_cast<vk::Format>(rt.swapchain_format);
    const bool srgb = rt.swapchain_format == VK_FORMAT_R8G8B8A8_SRGB ||
                      rt.swapchain_format == VK_FORMAT_B8G8R8A8_SRGB;

    // The swapchain: both eyes side by side, at the recommended size (at most kMaxEyeHeight high).
    uint32_t count = 0;
    xr.xrEnumerateViewConfigurationViews(rt.instance, rt.system,
                                         XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &count,
                                         nullptr);
    std::vector<XrViewConfigurationView> config(count, {XR_TYPE_VIEW_CONFIGURATION_VIEW});
    xr.xrEnumerateViewConfigurationViews(rt.instance, rt.system,
                                         XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, count, &count,
                                         config.data());
    uint32_t rec_w = count ? config[0].recommendedImageRectWidth : 2000;
    uint32_t rec_h = count ? config[0].recommendedImageRectHeight : 2000;
    uint32_t max_h = kMaxEyeHeight;
    if (const char* env = std::getenv("AZAHARFRAME_MODEL_EYE_PX"); env && std::atoi(env) >= 200) {
        max_h = static_cast<uint32_t>(std::atoi(env));
    }
    g.eye_h = std::min(max_h, std::max(200u, static_cast<uint32_t>(rec_h * kEyeScale)));
    g.eye_w = std::max(200u, static_cast<uint32_t>(
                                 static_cast<float>(g.eye_h) * rec_w / std::max(1u, rec_h)));
    // AzaharFrame projscreen: the screen needs the eye buffer's full size (times the scale); then
    // the pass is over 1000 pixels high, so Valve's foveation layer may lower the edges.
    g.screens = screens_mode;
    g.scale = screens_scale;
    if (g.screens) {
        g.eye_w = std::max(200u, static_cast<uint32_t>(static_cast<float>(rec_w) * g.scale));
        g.eye_h = std::max(200u, static_cast<uint32_t>(static_cast<float>(rec_h) * g.scale));
    }
    XrSwapchainCreateInfo sci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    sci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
    sci.format = rt.swapchain_format;
    sci.sampleCount = 1;
    sci.width = g.eye_w * 2;
    sci.height = g.eye_h;
    sci.faceCount = 1;
    sci.arraySize = 1;
    sci.mipCount = 1;
    XrResult r =
        g.queue_lock->With([&] { return xr.xrCreateSwapchain(rt.session, &sci, &g.swapchain); });
    // AzaharVR: the Diorama on a standalone headset: half the size rather than a flat picture, where
    // the runtime has no image this wide (the XR Elite's names a 1600x1600 limit).
    if (XR_FAILED(r) && Common::FrameProduct::kQuest && g.screens) {
        LOG_WARNING(Frontend, "xr: the screens' pass at {}x{}: xrCreateSwapchain: {}; at half of it",
                    sci.width, sci.height, ResultName(r));
        g.eye_w = std::max(200u, g.eye_w / 2);
        g.eye_h = std::max(200u, g.eye_h / 2);
        sci.width = g.eye_w * 2;
        sci.height = g.eye_h;
        r = g.queue_lock->With(
            [&] { return xr.xrCreateSwapchain(rt.session, &sci, &g.swapchain); });
    }
    if (XR_FAILED(r)) {
        g.swapchain = XR_NULL_HANDLE;
        throw std::runtime_error(std::string{"xrCreateSwapchain: "} + ResultName(r));
    }
    xr.xrEnumerateSwapchainImages(g.swapchain, 0, &count, nullptr);
    std::vector<XrSwapchainImageVulkan2KHR> list(count, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR});
    xr.xrEnumerateSwapchainImages(g.swapchain, count, &count,
                                  reinterpret_cast<XrSwapchainImageBaseHeader*>(list.data()));
    for (const auto& image : list) {
        g.swap_images.push_back(image.image);
    }

    // MSAA where colour and depth both have 4 samples; a depth format that can be attached.
    const auto limits = g.physical.getProperties().limits;
    // AzaharFrame projscreen: no MSAA at full size (the screen has no edges inside it; the models
    // are drawn at twice the size), unless AZAHARFRAME_XR_PROJ_MSAA=4.
    const char* proj_msaa = std::getenv("AZAHARFRAME_XR_PROJ_MSAA");
    const bool want_msaa = !g.screens || (proj_msaa && std::atoi(proj_msaa) == 4);
    if (want_msaa && (limits.framebufferColorSampleCounts & vk::SampleCountFlagBits::e4) &&
        (limits.framebufferDepthSampleCounts & vk::SampleCountFlagBits::e4)) {
        g.samples = vk::SampleCountFlagBits::e4;
    }
    vk::Format depth = vk::Format::eD32Sfloat;
    if (!(g.physical.getFormatProperties(depth).optimalTilingFeatures &
          vk::FormatFeatureFlagBits::eDepthStencilAttachment)) {
        depth = vk::Format::eD16Unorm;
    }
    const bool msaa = g.samples != vk::SampleCountFlagBits::e1;

    // The render pass: clear to nothing, draw, resolve (MSAA) into the swapchain image.
    std::vector<vk::AttachmentDescription> atts;
    atts.push_back({.format = format,
                    .samples = g.samples,
                    .loadOp = vk::AttachmentLoadOp::eClear,
                    .storeOp = msaa ? vk::AttachmentStoreOp::eDontCare : vk::AttachmentStoreOp::eStore,
                    .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
                    .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
                    .initialLayout = vk::ImageLayout::eUndefined,
                    .finalLayout = vk::ImageLayout::eColorAttachmentOptimal});
    atts.push_back({.format = depth,
                    .samples = g.samples,
                    .loadOp = vk::AttachmentLoadOp::eClear,
                    .storeOp = vk::AttachmentStoreOp::eDontCare,
                    .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
                    .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
                    .initialLayout = vk::ImageLayout::eUndefined,
                    .finalLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal});
    if (msaa) {
        atts.push_back({.format = format,
                        .samples = vk::SampleCountFlagBits::e1,
                        .loadOp = vk::AttachmentLoadOp::eDontCare,
                        .storeOp = vk::AttachmentStoreOp::eStore,
                        .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
                        .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
                        .initialLayout = vk::ImageLayout::eUndefined,
                        .finalLayout = vk::ImageLayout::eColorAttachmentOptimal});
    }
    const vk::AttachmentReference colour_ref{0, vk::ImageLayout::eColorAttachmentOptimal};
    const vk::AttachmentReference depth_ref{1, vk::ImageLayout::eDepthStencilAttachmentOptimal};
    const vk::AttachmentReference resolve_ref{2, vk::ImageLayout::eColorAttachmentOptimal};
    const vk::SubpassDescription subpass{
        .pipelineBindPoint = vk::PipelineBindPoint::eGraphics,
        .colorAttachmentCount = 1,
        .pColorAttachments = &colour_ref,
        .pResolveAttachments = msaa ? &resolve_ref : nullptr,
        .pDepthStencilAttachment = &depth_ref,
    };
    const vk::PipelineStageFlags stages = vk::PipelineStageFlagBits::eColorAttachmentOutput |
                                          vk::PipelineStageFlagBits::eEarlyFragmentTests |
                                          vk::PipelineStageFlagBits::eLateFragmentTests;
    const vk::SubpassDependency dependency{
        .srcSubpass = VK_SUBPASS_EXTERNAL,
        .dstSubpass = 0,
        .srcStageMask = stages,
        .dstStageMask = stages,
        .srcAccessMask = {},
        .dstAccessMask = vk::AccessFlagBits::eColorAttachmentWrite |
                         vk::AccessFlagBits::eDepthStencilAttachmentWrite,
    };
    g.render_pass = g.device.createRenderPass({
        .attachmentCount = static_cast<uint32_t>(atts.size()),
        .pAttachments = atts.data(),
        .subpassCount = 1,
        .pSubpasses = &subpass,
        .dependencyCount = 1,
        .pDependencies = &dependency,
    });

    // The targets the pass draws into besides the swapchain image.
    const vk::Extent3D extent{g.eye_w * 2, g.eye_h, 1};
    const vk::ImageUsageFlags transient = vk::ImageUsageFlagBits::eTransientAttachment;
    const vk::Image depth_image = g.Image(
        {.imageType = vk::ImageType::e2D,
         .format = depth,
         .extent = extent,
         .mipLevels = 1,
         .arrayLayers = 1,
         .samples = g.samples,
         .tiling = vk::ImageTiling::eOptimal,
         .usage = vk::ImageUsageFlagBits::eDepthStencilAttachment | transient},
        true);
    g.depth_view = g.View(depth_image, depth, vk::ImageAspectFlagBits::eDepth, 1);
    if (msaa) {
        const vk::Image msaa_image = g.Image(
            {.imageType = vk::ImageType::e2D,
             .format = format,
             .extent = extent,
             .mipLevels = 1,
             .arrayLayers = 1,
             .samples = g.samples,
             .tiling = vk::ImageTiling::eOptimal,
             .usage = vk::ImageUsageFlagBits::eColorAttachment | transient},
            true);
        g.msaa_view = g.View(msaa_image, format, vk::ImageAspectFlagBits::eColor, 1);
    }
    for (const VkImage image : g.swap_images) {
        const vk::ImageView v = g.device.createImageView({
            .image = vk::Image{image},
            .viewType = vk::ImageViewType::e2D,
            .format = format,
            .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
        });
        g.swap_views.push_back(v);
        std::vector<vk::ImageView> fb_views;
        if (msaa) {
            fb_views = {g.msaa_view, g.depth_view, v};
        } else {
            fb_views = {v, g.depth_view};
        }
        g.framebuffers.push_back(g.device.createFramebuffer({
            .renderPass = g.render_pass,
            .attachmentCount = static_cast<uint32_t>(fb_views.size()),
            .pAttachments = fb_views.data(),
            .width = extent.width,
            .height = extent.height,
            .layers = 1,
        }));
    }

    // Descriptors: the two textures of a hand.
    const std::array<vk::DescriptorSetLayoutBinding, 2> bindings{{
        {0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment},
        {1, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment},
    }};
    g.set_layout = g.device.createDescriptorSetLayout(
        {.bindingCount = static_cast<uint32_t>(bindings.size()), .pBindings = bindings.data()});
    const vk::DescriptorPoolSize pool_size{vk::DescriptorType::eCombinedImageSampler, 4};
    g.descriptor_pool =
        g.device.createDescriptorPool({.maxSets = 2, .poolSizeCount = 1, .pPoolSizes = &pool_size});
    const vk::PushConstantRange push{
        vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0,
        sizeof(PushConstants)};
    g.pipeline_layout = g.device.createPipelineLayout({.setLayoutCount = 1,
                                                       .pSetLayouts = &g.set_layout,
                                                       .pushConstantRangeCount = 1,
                                                       .pPushConstantRanges = &push});

    // The pipeline.
    const vk::ShaderModule vert = Vulkan::CompileSPV(f.vert_spv, g.device);
    const vk::ShaderModule frag =
        Vulkan::CompileSPV(srgb ? f.frag_spv_linear : f.frag_spv, g.device);
    if (!vert || !frag) {
        throw std::runtime_error("shader modules");
    }
    std::array<vk::PipelineShaderStageCreateInfo, 2> shader_stages{{
        {.stage = vk::ShaderStageFlagBits::eVertex, .module = vert, .pName = "main"},
        {.stage = vk::ShaderStageFlagBits::eFragment, .module = frag, .pName = "main"},
    }};
    const vk::VertexInputBindingDescription vb{0, kModelVertexFloats * 4,
                                               vk::VertexInputRate::eVertex};
    const std::array<vk::VertexInputAttributeDescription, 4> va{{
        {0, 0, vk::Format::eR32G32B32Sfloat, 0},
        {1, 0, vk::Format::eR32G32B32Sfloat, 12},
        {2, 0, vk::Format::eR32G32B32A32Sfloat, 24},
        {3, 0, vk::Format::eR32G32Sfloat, 40},
    }};
    const vk::PipelineVertexInputStateCreateInfo vertex_input{
        .vertexBindingDescriptionCount = 1,
        .pVertexBindingDescriptions = &vb,
        .vertexAttributeDescriptionCount = static_cast<uint32_t>(va.size()),
        .pVertexAttributeDescriptions = va.data(),
    };
    const vk::PipelineInputAssemblyStateCreateInfo assembly{
        .topology = vk::PrimitiveTopology::eTriangleList};
    const vk::PipelineViewportStateCreateInfo viewport{.viewportCount = 1, .scissorCount = 1};
    const vk::PipelineRasterizationStateCreateInfo raster{
        .polygonMode = vk::PolygonMode::eFill,
        .cullMode = vk::CullModeFlagBits::eNone,
        .frontFace = vk::FrontFace::eCounterClockwise,
        .lineWidth = 1.0f,
    };
    const vk::PipelineMultisampleStateCreateInfo multisample{.rasterizationSamples = g.samples};
    const vk::PipelineDepthStencilStateCreateInfo depth_state{
        .depthTestEnable = true,
        .depthWriteEnable = true,
        .depthCompareOp = vk::CompareOp::eLessOrEqual,
    };
    const vk::PipelineColorBlendAttachmentState blend_att{
        .blendEnable = false,
        .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                          vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA,
    };
    const vk::PipelineColorBlendStateCreateInfo blend{.attachmentCount = 1,
                                                      .pAttachments = &blend_att};
    const std::array<vk::DynamicState, 2> dynamic_states{vk::DynamicState::eViewport,
                                                         vk::DynamicState::eScissor};
    const vk::PipelineDynamicStateCreateInfo dynamic{
        .dynamicStateCount = static_cast<uint32_t>(dynamic_states.size()),
        .pDynamicStates = dynamic_states.data()};
    const auto made = g.device.createGraphicsPipeline({}, {
                                                              .stageCount = 2,
                                                              .pStages = shader_stages.data(),
                                                              .pVertexInputState = &vertex_input,
                                                              .pInputAssemblyState = &assembly,
                                                              .pViewportState = &viewport,
                                                              .pRasterizationState = &raster,
                                                              .pMultisampleState = &multisample,
                                                              .pDepthStencilState = &depth_state,
                                                              .pColorBlendState = &blend,
                                                              .pDynamicState = &dynamic,
                                                              .layout = g.pipeline_layout,
                                                              .renderPass = g.render_pass,
                                                              .subpass = 0,
                                                          });
    // AzaharFrame kiuguns: the same with the colour added and no depth written (weapon glows).
    const vk::PipelineColorBlendAttachmentState add_att{
        .blendEnable = true,
        .srcColorBlendFactor = vk::BlendFactor::eOne,
        .dstColorBlendFactor = vk::BlendFactor::eOne,
        .colorBlendOp = vk::BlendOp::eAdd,
        // AzaharFrame kiufix: the glow's coverage (the shader's alpha) adds up too, so the layer
        // holds it as premultiplied light the compositor keeps; with alpha 0 everywhere a
        // runtime may drop the pixels as clear, and the palm's flames did not show.
        .srcAlphaBlendFactor = vk::BlendFactor::eOne,
        .dstAlphaBlendFactor = vk::BlendFactor::eOne,
        .alphaBlendOp = vk::BlendOp::eAdd,
        .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                          vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA,
    };
    const vk::PipelineColorBlendStateCreateInfo add_blend{.attachmentCount = 1,
                                                          .pAttachments = &add_att};
    const vk::PipelineDepthStencilStateCreateInfo add_depth{
        .depthTestEnable = true,
        .depthWriteEnable = false,
        .depthCompareOp = vk::CompareOp::eLessOrEqual,
    };
    const auto made_add = g.device.createGraphicsPipeline({}, {
                                                                  .stageCount = 2,
                                                                  .pStages = shader_stages.data(),
                                                                  .pVertexInputState = &vertex_input,
                                                                  .pInputAssemblyState = &assembly,
                                                                  .pViewportState = &viewport,
                                                                  .pRasterizationState = &raster,
                                                                  .pMultisampleState = &multisample,
                                                                  .pDepthStencilState = &add_depth,
                                                                  .pColorBlendState = &add_blend,
                                                                  .pDynamicState = &dynamic,
                                                                  .layout = g.pipeline_layout,
                                                                  .renderPass = g.render_pass,
                                                                  .subpass = 0,
                                                              });
    // AzaharFrame kiuopacity (see_through.h): a see-through part's two stages: its depth (no
    // colour written), then its colour over what is there, premultiplied (the layer's image is),
    // only where it is the nearest surface (LEQUAL, nothing written to depth).
    const vk::PipelineColorBlendAttachmentState depth_only_att{
        .blendEnable = false,
        .colorWriteMask = {},
    };
    const vk::PipelineColorBlendStateCreateInfo depth_only_blend{.attachmentCount = 1,
                                                                 .pAttachments = &depth_only_att};
    const vk::PipelineColorBlendAttachmentState fade_att{
        .blendEnable = true,
        .srcColorBlendFactor = vk::BlendFactor::eOne,
        .dstColorBlendFactor = vk::BlendFactor::eOneMinusSrcAlpha,
        .colorBlendOp = vk::BlendOp::eAdd,
        .srcAlphaBlendFactor = vk::BlendFactor::eOne,
        .dstAlphaBlendFactor = vk::BlendFactor::eOneMinusSrcAlpha,
        .alphaBlendOp = vk::BlendOp::eAdd,
        .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                          vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA,
    };
    const vk::PipelineColorBlendStateCreateInfo fade_blend{.attachmentCount = 1,
                                                           .pAttachments = &fade_att};
    const auto variant = [&](const vk::PipelineDepthStencilStateCreateInfo* ds,
                             const vk::PipelineColorBlendStateCreateInfo* cb) {
        return g.device.createGraphicsPipeline({}, {
                                                       .stageCount = 2,
                                                       .pStages = shader_stages.data(),
                                                       .pVertexInputState = &vertex_input,
                                                       .pInputAssemblyState = &assembly,
                                                       .pViewportState = &viewport,
                                                       .pRasterizationState = &raster,
                                                       .pMultisampleState = &multisample,
                                                       .pDepthStencilState = ds,
                                                       .pColorBlendState = cb,
                                                       .pDynamicState = &dynamic,
                                                       .layout = g.pipeline_layout,
                                                       .renderPass = g.render_pass,
                                                       .subpass = 0,
                                                   });
    };
    // Depth as the opaque pipeline's (written, LEQUAL); the colour stage tests it, as the glows.
    const auto made_depth = variant(&depth_state, &depth_only_blend);
    const auto made_fade = variant(&add_depth, &fade_blend);
    // A see-through part's added light: the colour added as the glows', the coverage held at the
    // most of what is there and its own (MAX: blend factors are ignored), so overlapping cards
    // never cover more than the opacity (see_through.h).
    vk::PipelineColorBlendAttachmentState add_held_att = add_att;
    add_held_att.alphaBlendOp = vk::BlendOp::eMax;
    const vk::PipelineColorBlendStateCreateInfo add_held_blend{.attachmentCount = 1,
                                                               .pAttachments = &add_held_att};
    const auto made_add_held = variant(&add_depth, &add_held_blend);
    // AzaharFrame kiu140: Pit's arm, as the solid pipeline with its own fragment shader; fading
    // (an arm's fade below 1) premultiplied over what is behind. None: no arm.
    {
        const vk::ShaderModule pit_frag = Vulkan::CompileSPV(
            srgb ? f.pit_frag_spv_linear : f.pit_frag_spv, g.device);
        if (pit_frag) {
            shader_stages[1].module = pit_frag;
            const auto made_pit = variant(&depth_state, &blend);
            const auto made_pit_fade = variant(&depth_state, &fade_blend);
            const auto made_pit_depth = variant(&depth_state, &depth_only_blend);
            g.device.destroyShaderModule(pit_frag);
            if (made_pit.result == vk::Result::eSuccess) {
                g.pipeline_pit = made_pit.value;
            }
            if (made_pit_fade.result == vk::Result::eSuccess) {
                g.pipeline_pit_fade = made_pit_fade.value;
            }
            if (made_pit_depth.result == vk::Result::eSuccess) {
                g.pipeline_pit_depth = made_pit_depth.value;
            }
        }
        shader_stages[1].module = frag;
    }
    g.device.destroyShaderModule(vert);
    g.device.destroyShaderModule(frag);
    if (made.result != vk::Result::eSuccess || made_add.result != vk::Result::eSuccess ||
        made_depth.result != vk::Result::eSuccess || made_fade.result != vk::Result::eSuccess ||
        made_add_held.result != vk::Result::eSuccess) {
        throw std::runtime_error("pipeline");
    }
    g.pipeline = made.value;
    g.pipeline_add = made_add.value;
    g.pipeline_depth = made_depth.value;
    g.pipeline_fade = made_fade.value;
    g.pipeline_add_held = made_add_held.value;

    // AzaharFrame ctrlfront: the screens and panels into the depth buffer, before the models
    // (unless Off): a strip of triangles made in the vertex shader, no vertex buffer, no
    // fragment shader, no colour written.
    // AZAHARFRAME_CTRL_OCCLUDERS=0 (a test switch, read here once a session): no occluders, the
    // controllers over every screen, for A/B timing of the pass.
    const char* occ_env = std::getenv("AZAHARFRAME_CTRL_OCCLUDERS");
    if (occ_env && occ_env[0] == '0') {
        LOG_INFO(Frontend, "xr: controller models: occluders off (AZAHARFRAME_CTRL_OCCLUDERS=0)");
    } else if (!f.occluder_vert_spv.empty()) {
        const vk::ShaderModule occ_vert = Vulkan::CompileSPV(f.occluder_vert_spv, g.device);
        if (occ_vert) {
            const vk::PipelineShaderStageCreateInfo occ_stage{
                .stage = vk::ShaderStageFlagBits::eVertex, .module = occ_vert, .pName = "main"};
            const vk::PipelineVertexInputStateCreateInfo no_input{};
            const vk::PipelineInputAssemblyStateCreateInfo strip{
                .topology = vk::PrimitiveTopology::eTriangleStrip};
            const vk::PipelineColorBlendAttachmentState no_colour{.blendEnable = false,
                                                                  .colorWriteMask = {}};
            const vk::PipelineColorBlendStateCreateInfo occ_blend{.attachmentCount = 1,
                                                                  .pAttachments = &no_colour};
            const auto made_occ = g.device.createGraphicsPipeline(
                {}, {
                        .stageCount = 1,
                        .pStages = &occ_stage,
                        .pVertexInputState = &no_input,
                        .pInputAssemblyState = &strip,
                        .pViewportState = &viewport,
                        .pRasterizationState = &raster,
                        .pMultisampleState = &multisample,
                        .pDepthStencilState = &depth_state,
                        .pColorBlendState = &occ_blend,
                        .pDynamicState = &dynamic,
                        .layout = g.pipeline_layout,
                        .renderPass = g.render_pass,
                        .subpass = 0,
                    });
            g.device.destroyShaderModule(occ_vert);
            if (made_occ.result == vk::Result::eSuccess) {
                g.pipeline_occluder = made_occ.value;
            }
        }
        if (!g.pipeline_occluder) {
            LOG_WARNING(Frontend, "xr: controller models: no occluder pipeline; the controllers "
                                  "go over every screen");
        }
    }
    // AzaharFrame ctrlfront: two timestamps a picture, where the queue has them.
    {
        const auto families = g.physical.getQueueFamilyProperties();
        const uint32_t family = rt.vulkan->QueueFamily();
        const uint32_t bits = family < families.size() ? families[family].timestampValidBits : 0;
        if (bits > 0) {
            g.queries = g.device.createQueryPool(
                {.queryType = vk::QueryType::eTimestamp, .queryCount = 2});
            g.timestamp_ns = g.physical.getProperties().limits.timestampPeriod;
            g.timestamp_mask = bits >= 64 ? ~0ull : ((1ull << bits) - 1);
        }
    }
    // AzaharFrame projscreen: the screen's pipeline (its quad made in the vertex shader), drawn
    // first with depth so the models are tested against it.
    if (g.screens && !f.screen_vert_spv.empty() && !f.screen_frag_spv.empty()) {
        g.screen_format = static_cast<vk::Format>(rt.swapchain_format);
        const vk::DescriptorSetLayoutBinding sb{0, vk::DescriptorType::eCombinedImageSampler, 1,
                                                vk::ShaderStageFlagBits::eFragment};
        g.screen_set_layout =
            g.device.createDescriptorSetLayout({.bindingCount = 1, .pBindings = &sb});
        const vk::DescriptorPoolSize sp{vk::DescriptorType::eCombinedImageSampler, 2};
        g.screen_pool =
            g.device.createDescriptorPool({.maxSets = 2, .poolSizeCount = 1, .pPoolSizes = &sp});
        const std::array<vk::DescriptorSetLayout, 2> sl{g.screen_set_layout, g.screen_set_layout};
        const auto ss = g.device.allocateDescriptorSets(
            {.descriptorPool = g.screen_pool, .descriptorSetCount = 2, .pSetLayouts = sl.data()});
        g.screen_sets = {ss[0], ss[1]};
        const vk::PushConstantRange spush{
            vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0,
            sizeof(ScreenPushConstants)};
        g.screen_layout = g.device.createPipelineLayout({.setLayoutCount = 1,
                                                         .pSetLayouts = &g.screen_set_layout,
                                                         .pushConstantRangeCount = 1,
                                                         .pPushConstantRanges = &spush});
        const vk::ShaderModule sv = Vulkan::CompileSPV(f.screen_vert_spv, g.device);
        const vk::ShaderModule sf = Vulkan::CompileSPV(f.screen_frag_spv, g.device);
        if (!sv || !sf) {
            throw std::runtime_error("screen shader modules");
        }
        const std::array<vk::PipelineShaderStageCreateInfo, 2> sstages{{
            {.stage = vk::ShaderStageFlagBits::eVertex, .module = sv, .pName = "main"},
            {.stage = vk::ShaderStageFlagBits::eFragment, .module = sf, .pName = "main"},
        }};
        const vk::PipelineVertexInputStateCreateInfo no_input{};
        const auto made_screen =
            g.device.createGraphicsPipeline({}, {
                                                    .stageCount = 2,
                                                    .pStages = sstages.data(),
                                                    .pVertexInputState = &no_input,
                                                    .pInputAssemblyState = &assembly,
                                                    .pViewportState = &viewport,
                                                    .pRasterizationState = &raster,
                                                    .pMultisampleState = &multisample,
                                                    .pDepthStencilState = &depth_state,
                                                    .pColorBlendState = &blend,
                                                    .pDynamicState = &dynamic,
                                                    .layout = g.screen_layout,
                                                    .renderPass = g.render_pass,
                                                    .subpass = 0,
                                                });
        g.device.destroyShaderModule(sv);
        g.device.destroyShaderModule(sf);
        if (made_screen.result != vk::Result::eSuccess) {
            throw std::runtime_error("screen pipeline");
        }
        g.screen_pipeline = made_screen.value;
        // The picture has one mip level (SteamVR allocates level 0 only): the fragment shader
        // takes up to 4 x 4 bilinear taps over each pixel's footprint instead.
        g.screen_sampler = g.device.createSampler({
            .magFilter = vk::Filter::eLinear,
            .minFilter = vk::Filter::eLinear,
            .mipmapMode = vk::SamplerMipmapMode::eNearest,
            .addressModeU = vk::SamplerAddressMode::eClampToEdge,
            .addressModeV = vk::SamplerAddressMode::eClampToEdge,
            .addressModeW = vk::SamplerAddressMode::eClampToEdge,
            .maxLod = 0.0f,
        });
        // False: logged there, and Record draws the normal screen.
        g.diorama.Init(g.device, g.physical, g.render_pass, g.samples);
        g.frame_gen.Init(g.physical, g.device, g.queue, rt.vulkan->QueueFamily(), g.queue_lock);
    }
    // AzaharFrame projscreen: AZAHARFRAME_XR_MODELS_GPU_TIME=1 logs the default pass's GPU time
    // every second (ctrlfront's timestamps above); screens mode always does, in its own line.
    const char* time_env = std::getenv("AZAHARFRAME_XR_MODELS_GPU_TIME");
    g.time_log = g.queries && (g.screens || (time_env && time_env[0] == '1'));

    g.sampler = g.device.createSampler({
        .magFilter = vk::Filter::eLinear,
        .minFilter = vk::Filter::eLinear,
        .mipmapMode = vk::SamplerMipmapMode::eLinear,
        .addressModeU = vk::SamplerAddressMode::eClampToEdge,
        .addressModeV = vk::SamplerAddressMode::eClampToEdge,
        .addressModeW = vk::SamplerAddressMode::eClampToEdge,
        .maxLod = VK_LOD_CLAMP_NONE,
    });

    // Commands and fences.
    g.pool = g.device.createCommandPool({
        .flags = vk::CommandPoolCreateFlagBits::eResetCommandBuffer,
        .queueFamilyIndex = rt.vulkan->QueueFamily(),
    });
    const auto cmds = g.device.allocateCommandBuffers(
        {.commandPool = g.pool, .level = vk::CommandBufferLevel::ePrimary, .commandBufferCount = 2});
    g.cmd = cmds[0];
    g.upload_cmd = cmds[1];
    g.fence = g.device.createFence({});
    g.upload_fence = g.device.createFence({});
    // AzaharFrame kiuguns: the weapon in hand: its own sets (freed one weapon at a time), command
    // buffer and fence.
    // AzaharFrame kiu140w: a see-through part has a set of its own.
    const vk::DescriptorPoolSize weapon_size{vk::DescriptorType::eCombinedImageSampler, 128};
    g.weapon_pool = g.device.createDescriptorPool(
        {.flags = vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet,
         .maxSets = 64,
         .poolSizeCount = 1,
         .pPoolSizes = &weapon_size});
    g.weapon_cmd = g.device.allocateCommandBuffers(
        {.commandPool = g.pool, .level = vk::CommandBufferLevel::ePrimary, .commandBufferCount = 1})[0];
    g.weapon_fence = g.device.createFence({});

    // ---- The meshes and textures: one staging buffer, one submit, a fence polled later ----
    vk::DeviceSize total = 0;
    for (const auto& m : f.hand) {
        total += m.vertices.size() * 4 + m.indices.size() * 4 + m.colour.size() + m.surface.size();
    }
    g.staging = g.Buffer(total, vk::BufferUsageFlagBits::eTransferSrc,
                         vk::MemoryPropertyFlagBits::eHostVisible |
                             vk::MemoryPropertyFlagBits::eHostCoherent,
                         &g.staging_memory);
    auto* map = static_cast<uint8_t*>(g.device.mapMemory(g.staging_memory, 0, total));
    vk::DeviceSize at = 0;
    const auto put = [&](const void* data, std::size_t size) {
        std::memcpy(map + at, data, size);
        const vk::DeviceSize offset = at;
        at += size;
        return offset;
    };
    vk::CommandBuffer& u = g.upload_cmd;
    u.begin({.flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    g.staging_for_upload = g.staging;
    std::vector<vk::DescriptorSetLayout> layouts(2, g.set_layout);
    const auto sets = g.device.allocateDescriptorSets(
        {.descriptorPool = g.descriptor_pool, .descriptorSetCount = 2, .pSetLayouts = layouts.data()});
    for (int h = 0; h < 2; h++) {
        const ModelFile& m = f.hand[static_cast<std::size_t>(h)];
        Gpu::HandGpu& hg = g.hands[static_cast<std::size_t>(h)];
        const auto local = vk::MemoryPropertyFlagBits::eDeviceLocal;
        hg.vertices = g.Buffer(m.vertices.size() * 4,
                               vk::BufferUsageFlagBits::eVertexBuffer |
                                   vk::BufferUsageFlagBits::eTransferDst,
                               local);
        hg.indices = g.Buffer(m.indices.size() * 4,
                              vk::BufferUsageFlagBits::eIndexBuffer |
                                  vk::BufferUsageFlagBits::eTransferDst,
                              local);
        const auto voff = put(m.vertices.data(), m.vertices.size() * 4);
        const auto ioff = put(m.indices.data(), m.indices.size() * 4);
        u.copyBuffer(g.staging, hg.vertices, vk::BufferCopy{voff, 0, m.vertices.size() * 4});
        u.copyBuffer(g.staging, hg.indices, vk::BufferCopy{ioff, 0, m.indices.size() * 4});

        for (int t = 0; t < 2; t++) {
            const vk::Format tf = t == 0 ? vk::Format::eR8G8B8A8Srgb : vk::Format::eR8G8B8A8Unorm;
            const auto& pixels = t == 0 ? m.colour : m.surface;
            const auto toff = put(pixels.data(), pixels.size());
            (t == 0 ? hg.colour : hg.surface) =
                g.UploadImage(u, toff, m.tex_width, m.tex_height, tf, nullptr, nullptr);
        }
        hg.set = sets[static_cast<std::size_t>(h)];
        const std::array<vk::DescriptorImageInfo, 2> infos{{
            {g.sampler, hg.colour, vk::ImageLayout::eShaderReadOnlyOptimal},
            {g.sampler, hg.surface, vk::ImageLayout::eShaderReadOnlyOptimal},
        }};
        const std::array<vk::WriteDescriptorSet, 2> writes{{
            {.dstSet = hg.set,
             .dstBinding = 0,
             .descriptorCount = 1,
             .descriptorType = vk::DescriptorType::eCombinedImageSampler,
             .pImageInfo = &infos[0]},
            {.dstSet = hg.set,
             .dstBinding = 1,
             .descriptorCount = 1,
             .descriptorType = vk::DescriptorType::eCombinedImageSampler,
             .pImageInfo = &infos[1]},
        }};
        g.device.updateDescriptorSets(writes, {});
    }
    const vk::MemoryBarrier to_draws{
        .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
        .dstAccessMask = vk::AccessFlagBits::eVertexAttributeRead | vk::AccessFlagBits::eIndexRead,
    };
    u.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eVertexInput,
                      {}, to_draws, {}, {});
    u.end();
    g.device.unmapMemory(g.staging_memory);
    const vk::SubmitInfo submit{.commandBufferCount = 1, .pCommandBuffers = &u};
    g.queue_lock->With([&] {
        g.queue.submit(submit, g.upload_fence);
        return 0;
    });
    g.state = 1;
    LOG_INFO(Frontend,
             "xr: controller models: {}x{} per eye, {}x MSAA, {} MB uploading; one swapchain{}",
             g.eye_w, g.eye_h, static_cast<int>(g.samples), total >> 20,
             g.screens ? fmt::format(" (projection screens: the top screen drawn into it, scale "
                                     "{:.2f}, recommended {}x{}{}{})",
                                     g.scale, rec_w, rec_h,
                                     g.screen_pipeline ? "" : ", NO screen pipeline",
                                     g.time_log ? ", GPU timed" : "")
                       : std::string{});
}

namespace {

// AzaharFrame kiu140w: AZAHARFRAME_KIU_WEAPON_SEE_THROUGH=0 (live): a weapon's see-through parts
// drawn solid (as before them).
bool SeeThroughPartsOn() {
    return Common::FrameTestSwitches::Value("AZAHARFRAME_KIU_WEAPON_SEE_THROUGH").value_or("1") !=
           "0";
}

template <typename WeaponT>
bool HasSeeParts(const WeaponT& w, bool glow) {
    return std::any_of(w.parts.begin(), w.parts.end(),
                       [&](const auto& p) { return p.see && (glow || !p.glow); });
}

/// What a see-through file's part is drawn as (see_through.h).
PartKind SeePartKind(const SeeFile& see) {
    switch (see.kind) {
    case SeeFileKind::Add:
        return PartKind::Added;
    case SeeFileKind::Blend:
        return see.depth_write && !see.unlit ? PartKind::Blend : PartKind::BlendClear;
    default:
        return PartKind::Lit;
    }
}

// AzaharFrame kiu140w: one see-through part in a stage, `pc` as for a solid one (its light, matrix
// and fade): cut under the game's alpha test, its solid texels or (ClearStage) the rest; blended
// with no depth: its back faces, then its front ones.
template <typename GpuT, typename PartT>
void DrawSeePart(vk::CommandBuffer& c, GpuT& g, const PartT& part, PushConstants pc,
                 const char* side, DrawStage stage, PartKind kind, float w_flags, double now_s) {
    const bool clear = ClearStage(stage);
    const bool blend = kind == PartKind::Blend || kind == PartKind::BlendClear;
    float flags = static_cast<float>(static_cast<int>(w_flags) & 3) + kSeeFlag; // mirror, forearm
    pc.params[0] = blend && !clear ? std::max(part.see_reference, kSolidAlpha) : part.see_reference;
    if (part.see_unlit) {
        flags += 4.0f;
        // Only as the game moves it (no flicker, no sway).
        if (part.uv.source == FrameWeapons::UvSource::Game &&
            (kind == PartKind::Added || part.see_slides)) {
            const GlowMotion m = AnimateGlow(-1, static_cast<int>(part.uv.source), part.uv.frames,
                                             part.uv.du, part.uv.dv, std::fmod(now_s, 3600.0),
                                             FrameWeapons::kGameFps);
            pc.key = {m.u, m.v, 1.0f, 0.0f};
            pc.up = {};
            flags += 8.0f + (part.see_slides ? kSeeSlidesFlag : 0.0f);
        }
    }
    if (clear) {
        flags += kSeeBlendFlag;
    }
    const bool both = stage == DrawStage::ClearColour && kind == PartKind::BlendClear;
    bool bound = false;
    for (const float face : {both ? kSeeBackFlag : 0.0f, kSeeFrontFlag}) {
        if (face == kSeeFrontFlag && !both) {
            break;
        }
        pc.params[3] = StageFlags(stage, flags + face);
        for (const ModelComponent& comp : part.components) {
            if (comp.name != side || comp.index_count == 0) {
                continue;
            }
            if (!bound) {
                c.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, g.pipeline_layout, 0,
                                     part.see_set, {});
                c.bindVertexBuffers(0, part.see_vertices, vk::DeviceSize{0});
                c.bindIndexBuffer(part.indices, 0, vk::IndexType::eUint32);
                bound = true;
            }
            c.pushConstants(g.pipeline_layout,
                            vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
                            0, sizeof(pc), &pc);
            c.drawIndexed(comp.index_count, 1, comp.first_index, 0, 0);
        }
    }
}

// AzaharFrame kiuguns: a weapon's parts at the aim pose times each fit (weapon_fit.h).
// AzaharFrame kiuopacity: in the stages of its Weapon Opacity (see_through.h): at 1 one stage,
// the draws as before; under it the lit parts' depth, then their colour, then the glows.
template <typename GpuT, typename WeaponT, typename HandT>
void RecordWeapon(vk::CommandBuffer& c, GpuT& g, const WeaponT& w, const Mat& view_proj,
                  const XrVector3f& eye_pos, const Mat& head, const HandT& hand, bool left,
                  const std::vector<FitPart>& fits, float clip_x, const FitMat* forearm_turn) {
    const float opacity = std::clamp(hand.weapon_opacity, 0.0f, 1.0f);
    (void)left;
    const XrPosef aim = ToXr(hand.aim);
    const Mat aim_m = FromPose(aim.orientation, aim.position);
    // The glow and effect parts (WpnEfe ...) are cards the game blends and animates; drawn plain
    // they float about, so only with AZAHARFRAME_KIU_WEAPON_GLOW=1 (live).
    // AzaharFrame kiu140w: then with the game's own blend and alpha (but a palm's flames).
    // A palm's flames are its look: kept (in place: FitMotion; moving: AnimateGlow).
    const bool glow =
        w.info.cls == FrameWeapons::kPalm ||
        Common::FrameTestSwitches::Value("AZAHARFRAME_KIU_WEAPON_GLOW").value_or("0") == "1";
    const double now_s =
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    // AzaharFrame kiumodels: AZAHARFRAME_KIU_GLOW_MOTION=0 (live): the glows still (as before).
    const bool glow_motion =
        Common::FrameTestSwitches::Value("AZAHARFRAME_KIU_GLOW_MOTION").value_or("1") != "0";
    // AzaharFrame kiu140w: the weapon's own see-through parts (see_through.h).
    const bool see_on = SeeThroughPartsOn();
    const bool see_parts = see_on && HasSeeParts(w, glow);
    for (const DrawStage stage : StagesFor(opacity, see_parts)) {
    for (const FitPart& fit : fits) {
      for (const bool glow_pass : {false, true}) {
        if (glow_pass && !glow) {
            continue;
        }
        Mat fit_m{};
        std::copy(fit.transform.begin(), fit.transform.end(), fit_m.begin());
        // The orbitars' and detached parts' float (weapon_fit.h FitMotion), across the ray.
        const auto motion = FitMotion(w.info.cls, fit.side, glow_pass, std::fmod(now_s, 3600.0));
        for (int k = 0; k < 3; k++) {
            fit_m[static_cast<std::size_t>(12 + k)] += motion[static_cast<std::size_t>(k)];
        }
        // A palm in elbow mode: the hand (cut at the wrist), then the forearm turned toward the
        // elbow (from the wrist up to the cut); else one draw.
        for (int pass = 0; pass < (forearm_turn ? 2 : 1); pass++) {
        Mat model = Multiply(aim_m, fit_m);
        // AzaharFrame kiufix: a palm's flames run the length of Pit's forearm, past the wrist
        // mode's cut: they are drawn whole (the player's own forearm is there), so they show.
        float cut = glow_pass && w.info.cls == FrameWeapons::kPalm && !forearm_turn ? 0.0f : clip_x;
        float w_flags = fit.mirrored ? 1.0f : 0.0f;
        if (glow_pass) {
            w_flags += 4.0f; // added, unlit
        }
        if (forearm_turn && pass == 0) {
            cut = 1e-5f; // the hand: nothing past the wrist
        } else if (forearm_turn) {
            Mat turn{};
            std::copy(forearm_turn->begin(), forearm_turn->end(), turn.begin());
            model = Multiply(turn, model);
            w_flags += 2.0f; // the forearm: nothing before the wrist
        }
        const Mat to_model = InverseAffine(model);
        PushConstants pc{};
        const auto eye = Apply(to_model, eye_pos.x, eye_pos.y, eye_pos.z, 1.0f);
        pc.eye = {eye[0], eye[1], eye[2], cut};
        const auto back = Apply(head, 0.0f, 0.0f, 1.0f, 0.0f);
        const auto key = Apply(to_model, back[0] * 0.6f, 1.0f + back[1] * 0.6f, back[2] * 0.6f, 0.0f);
        pc.key = {key[0], key[1], key[2], 0.0f};
        const auto up = Apply(to_model, 0.0f, 1.0f, 0.0f, 0.0f);
        pc.up = {up[0], up[1], up[2], 0.0f};
        pc.params = {0.0f, 1.0f, StageFade(stage, std::clamp(hand.fade, 0.0f, 1.0f), opacity),
                     StageFlags(stage, w_flags)};
        pc.mvp = Multiply(view_proj, model);
        const char* side = fit.side == FitSide::Right  ? "R"
                           : fit.side == FitSide::Left ? "L"
                                                       : "C";
        for (const auto& part : w.parts) {
            if (part.glow != glow_pass || part.flash || part.bullet || part.arm) {
                continue;
            }
            const bool see = see_on && part.see.has_value();
            const PartKind kind = see ? part.see_kind : glow_pass ? PartKind::Added : PartKind::Lit;
            if (!DrawnIn(stage, kind) || (see && part.see_unlit && kind != PartKind::Added &&
                                          !ClearStage(stage))) {
                continue;
            }
            c.bindPipeline(vk::PipelineBindPoint::eGraphics,
                           g.Of(PipeFor(stage, kind == PartKind::Added)));
            if (see) {
                DrawSeePart(c, g, part, pc, side, stage, kind, w_flags, now_s);
                continue;
            }
            // AzaharFrame kiumodels: a glow moves (its texture slides, it flickers, a palm's
            // flames sway): its motion in key and up, which a glow's light does not use.
            if (glow_pass && glow_motion) {
                const GlowMotion m = AnimateGlow(w.info.cls, static_cast<int>(part.uv.source),
                                                 part.uv.frames, part.uv.du, part.uv.dv,
                                                 std::fmod(now_s, 3600.0), FrameWeapons::kGameFps);
                pc.key = {m.u, m.v, m.gain, m.sway};
                pc.up = {m.phase_a, m.phase_b, m.wave, 0.0f};
                pc.params[3] = w_flags + 8.0f;
            }
            bool bound = false;
            for (const ModelComponent& comp : part.components) {
                if (comp.name != side || comp.index_count == 0) {
                    continue;
                }
                if (!bound) {
                    c.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, g.pipeline_layout, 0,
                                         part.set, {});
                    c.bindVertexBuffers(0, part.vertices, vk::DeviceSize{0});
                    c.bindIndexBuffer(part.indices, 0, vk::IndexType::eUint32);
                    c.pushConstants(g.pipeline_layout,
                                    vk::ShaderStageFlagBits::eVertex |
                                        vk::ShaderStageFlagBits::eFragment,
                                    0, sizeof(pc), &pc);
                    bound = true;
                }
                c.drawIndexed(comp.index_count, 1, comp.first_index, 0, 0);
            }
        }
        }
      }
    }
    }
    c.bindPipeline(vk::PipelineBindPoint::eGraphics, g.pipeline); // for what is drawn next
}

// AzaharFrame kiuarm: Pit's arm at the aim pose times its fit (weapon_fit.h FitOffArm,
// FitHoldingArm), lit and solid: the hand, then the forearm (turned about the wrist when asked).
template <typename GpuT, typename PartT, typename HandT>
void RecordArm(vk::CommandBuffer& c, GpuT& g, const PartT& part, const Mat& view_proj,
               const XrVector3f& eye_pos, const Mat& head, const HandT& hand, const FitPart& fit,
               const FitMat* forearm_turn) {
    const XrPosef aim = ToXr(hand.aim);
    Mat fit_m{};
    std::copy(fit.transform.begin(), fit.transform.end(), fit_m.begin());
    const Mat base = Multiply(FromPose(aim.orientation, aim.position), fit_m);
    c.bindPipeline(vk::PipelineBindPoint::eGraphics, g.pipeline);
    c.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, g.pipeline_layout, 0, part.set, {});
    c.bindVertexBuffers(0, part.vertices, vk::DeviceSize{0});
    c.bindIndexBuffer(part.indices, 0, vk::IndexType::eUint32);
    for (const ModelComponent& comp : part.components) {
        if (comp.index_count == 0) {
            continue;
        }
        Mat model = base;
        if (forearm_turn && comp.name == "forearm") {
            Mat turn{};
            std::copy(forearm_turn->begin(), forearm_turn->end(), turn.begin());
            model = Multiply(turn, base);
        }
        const Mat to_model = InverseAffine(model);
        PushConstants pc{};
        const auto eye = Apply(to_model, eye_pos.x, eye_pos.y, eye_pos.z, 1.0f);
        pc.eye = {eye[0], eye[1], eye[2], 0.0f}; // no cut
        const auto back = Apply(head, 0.0f, 0.0f, 1.0f, 0.0f);
        const auto key = Apply(to_model, back[0] * 0.6f, 1.0f + back[1] * 0.6f, back[2] * 0.6f, 0.0f);
        pc.key = {key[0], key[1], key[2], 0.0f};
        const auto up = Apply(to_model, 0.0f, 1.0f, 0.0f, 0.0f);
        pc.up = {up[0], up[1], up[2], 0.0f};
        pc.params = {0.0f, 1.0f, std::clamp(hand.fade, 0.0f, 1.0f), fit.mirrored ? 1.0f : 0.0f};
        pc.mvp = Multiply(view_proj, model);
        c.pushConstants(g.pipeline_layout,
                        vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0,
                        sizeof(pc), &pc);
        c.drawIndexed(comp.index_count, 1, comp.first_index, 0, 0);
    }
}

// AzaharFrame kiu140: Pit's arm on hand `h` (0 left, 1 right): lit and solid, at `model` (LOCAL).
template <typename GpuT>
void RecordPit(vk::CommandBuffer& c, GpuT& g, const Mat& model, const Mat& view_proj,
               const XrVector3f& eye_pos, const Mat& head, float fade, bool mirrored, int h) {
    const Mat to_model = InverseAffine(model);
    PushConstants pc{};
    const auto eye = Apply(to_model, eye_pos.x, eye_pos.y, eye_pos.z, 1.0f);
    pc.eye = {eye[0], eye[1], eye[2], 0.0f}; // no cut
    const auto back = Apply(head, 0.0f, 0.0f, 1.0f, 0.0f);
    const auto key = Apply(to_model, back[0] * 0.6f, 1.0f + back[1] * 0.6f, back[2] * 0.6f, 0.0f);
    pc.key = {key[0], key[1], key[2], 0.0f};
    const auto up = Apply(to_model, 0.0f, 1.0f, 0.0f, 0.0f);
    pc.up = {up[0], up[1], up[2], 0.0f};
    pc.params = {0.0f, 1.0f, std::clamp(fade, 0.0f, 1.0f), mirrored ? 1.0f : 0.0f};
    pc.mvp = Multiply(view_proj, model);
    const bool faded = (fade < 0.999f || g.pit.see_through) && g.pipeline_pit_fade;
    c.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, g.pipeline_layout, 0, g.pit.set, {});
    c.bindVertexBuffers(0, g.pit.vertices[static_cast<std::size_t>(h)], vk::DeviceSize{0});
    c.bindIndexBuffer(g.pit.indices, 0, vk::IndexType::eUint32);
    c.pushConstants(g.pipeline_layout,
                    vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0,
                    sizeof(pc), &pc);
    // The plate (the last indices) is on the left arm alone.
    const uint32_t count = mirrored ? g.pit.body_indices : g.pit.all_indices;
    if (faded && g.pipeline_pit_depth) { // only its nearest surface, or its inside shows through
        c.bindPipeline(vk::PipelineBindPoint::eGraphics, g.pipeline_pit_depth);
        c.drawIndexed(count, 1, 0, 0, 0);
    }
    c.bindPipeline(vk::PipelineBindPoint::eGraphics, faded ? g.pipeline_pit_fade : g.pipeline_pit);
    c.drawIndexed(count, 1, 0, 0, 0);
}

// AzaharFrame kiuflash: the muzzle flash's cards of its kind (muzzle_flash.h), added to what is
// behind (the glow pipeline), every card placed from the centre eye so both eyes see one card.
template <typename GpuT, typename WeaponT>
void RecordFlash(vk::CommandBuffer& c, GpuT& g, const WeaponT& w, const Mat& view_proj,
                 const XrPosef& head_pose, const Input::Posef& hand_aim, float fade,
                 const std::array<float, 3>& muzzle, float fit_scale, const FlashFrame& flash,
                 float tune_size, Pipe pipe_kind = Pipe::Added,
                 const std::array<float, 3>& way = {0.0f, 0.0f, -1.0f}) {
    const XrPosef aim = ToXr(hand_aim);
    const Mat aim_m = FromPose(aim.orientation, aim.position);
    const auto o = Apply(aim_m, muzzle[0], muzzle[1], muzzle[2], 1.0f);
    // AzaharFrame fixc: `way`, aim space: -z, or a cannon's barrel.
    const auto f = Apply(aim_m, way[0], way[1], way[2], 0.0f);
    const Mat head = FromPose(head_pose.orientation, head_pose.position);
    const auto up = Apply(head, 0.0f, 1.0f, 0.0f, 0.0f);
    const std::array<float, 3> origin{o[0], o[1], o[2]}, forward{f[0], f[1], f[2]},
        eye{head_pose.position.x, head_pose.position.y, head_pose.position.z},
        head_up{up[0], up[1], up[2]};
    const char* kind = flash.charged ? "charged" : "rapid";
    const float strength = FlashIntensity(flash.age) * std::clamp(fade, 0.0f, 1.0f);
    if (!(strength > 0.0f)) {
        return;
    }
    // AzaharFrame kiuweap2: Muzzle Flash Size and the charged shot's larger flash.
    tune_size *= std::max(flash.size, 0.0f) * FlashKindScale(flash.charged);
    bool pipeline = false;
    uint32_t n = 0;
    // AzaharFrame kiuweap2: the flare, on the kind's first face card (the shader draws it: mode
    // 3), in the brightest of the kind's colours.
    const FlashFlare flare = FlashFlareAt(flash.age, flash.charged);
    bool flare_drawn = !(flare.strength > 0.0f);
    std::array<float, 3> flare_colour{};
    for (const auto& part : w.parts) {
        if (!part.flash || part.bullet) {
            continue;
        }
        for (const ModelComponent& comp : part.components) {
            if (comp.name == kind && comp.index_count > 0) {
                const float* v = comp.motion.data();
                const std::array<float, 3> col{v[FrameWeapons::kFlashRed],
                                               v[FrameWeapons::kFlashGreen],
                                               v[FrameWeapons::kFlashBlue]};
                if (col[0] + col[1] + col[2] > flare_colour[0] + flare_colour[1] + flare_colour[2]) {
                    flare_colour = col;
                }
            }
        }
    }
    if (flare_colour[0] + flare_colour[1] + flare_colour[2] < 0.15f) {
        flare_colour = {1.0f, 0.9f, 0.7f}; // a card that shows its texture's own colours: warm
    }
    for (const auto& part : w.parts) {
        if (!part.flash || part.bullet) {
            continue;
        }
        bool bound = false;
        for (std::size_t k = 0; k < part.components.size(); k++) {
            const ModelComponent& comp = part.components[k];
            if (comp.name != kind || comp.index_count == 0) {
                continue;
            }
            if (!pipeline) {
                c.bindPipeline(vk::PipelineBindPoint::eGraphics, g.Of(pipe_kind));
                pipeline = true;
            }
            if (!bound) {
                c.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, g.pipeline_layout, 0,
                                     part.set, {});
                c.bindVertexBuffers(0, part.vertices, vk::DeviceSize{0});
                c.bindIndexBuffer(part.indices, 0, vk::IndexType::eUint32);
                bound = true;
            }
            const float* v = comp.motion.data();
            const bool fan = comp.path == "fan";
            const FlashCardExtent size =
                k < part.card_size.size() ? part.card_size[k] : FlashCardExtent{};
            if (!flare_drawn && !fan && size.Units() > 0.0f) {
                // AzaharFrame kiuweap2: the flare: round (its half sides alike), a fifth of its
                // width ahead of the muzzle, under the cards (all added light).
                flare_drawn = true;
                const float units = size.Units();
                const float flare_m = flare.metres * tune_size / units;
                const auto card = FlashCardTransform(false, origin, forward, eye, head_up, flare_m,
                                                     0.2f * units, 0.0f);
                Mat model{};
                std::copy(card.begin(), card.end(), model.begin());
                PushConstants pc{};
                pc.mvp = Multiply(view_proj, model);
                pc.key = {FlashLinear(flare_colour[0]), FlashLinear(flare_colour[1]),
                          FlashLinear(flare_colour[2]), flare.core};
                const float half = units / 2.0f;
                pc.up = {3.0f, half, half, size.middle};
                pc.params = {0.0f, 1.0f, flare.strength * std::clamp(fade, 0.0f, 1.0f), 20.0f};
                c.pushConstants(g.pipeline_layout,
                                vk::ShaderStageFlagBits::eVertex |
                                    vk::ShaderStageFlagBits::eFragment,
                                0, sizeof(pc), &pc);
                c.drawIndexed(comp.index_count, 1, comp.first_index, 0, 0);
            }
            const float metres = FlashCardMetres(fan, size.Units(), fit_scale, tune_size) *
                                 FlashBurst(flash.age, v[FrameWeapons::kFlashGrow]);
            const auto card = FlashCardTransform(fan, origin, forward, eye, head_up, metres,
                                                 v[FrameWeapons::kFlashOffset],
                                                 FlashSpin(flash.shot * 7u + n++));
            Mat model{};
            std::copy(card.begin(), card.end(), model.begin());
            PushConstants pc{};
            pc.mvp = Multiply(view_proj, model);
            pc.key = {FlashLinear(v[FrameWeapons::kFlashRed]),
                      FlashLinear(v[FrameWeapons::kFlashGreen]),
                      FlashLinear(v[FrameWeapons::kFlashBlue]), v[FrameWeapons::kFlashCore]};
            pc.up = {v[FrameWeapons::kFlashMode], size.half_width, size.half_length, size.middle};
            // A glow (+4) and a flash card (+16: +8 is kiumodels' moving glow); x: a fan.
            pc.params = {fan ? 1.0f : 0.0f, 1.0f, strength, 20.0f};
            c.pushConstants(g.pipeline_layout,
                            vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
                            0, sizeof(pc), &pc);
            c.drawIndexed(comp.index_count, 1, comp.first_index, 0, 0);
        }
    }
    if (pipeline) {
        c.bindPipeline(vk::PipelineBindPoint::eGraphics, g.pipeline);
    }
}

// AzaharFrame kiuflash: the projectiles in flight (projectile.h), each its kind's bullet: a mesh
// (added light, or solid and lit) turned along the way it flies, or its sprites turned to the
// centre eye.
// AzaharFrame kiuopacity: in the stages of Projectile Opacity (`opacity`, see_through.h), as
// the weapon's.
template <typename GpuT, typename WeaponT>
void RecordShots(vk::CommandBuffer& c, GpuT& g, const WeaponT& w, const Mat& view_proj,
                 const XrPosef& head_pose, float fade, float opacity,
                 const std::vector<ShotDraw>& shots) {
    const Mat head = FromPose(head_pose.orientation, head_pose.position);
    const auto up = Apply(head, 0.0f, 1.0f, 0.0f, 0.0f);
    const std::array<float, 3> eye{head_pose.position.x, head_pose.position.y,
                                   head_pose.position.z},
        head_up{up[0], up[1], up[2]};
    const auto back = Apply(head, 0.0f, 0.0f, 1.0f, 0.0f);
    opacity = std::clamp(opacity, 0.0f, 1.0f);
    for (const DrawStage stage : StagesFor(opacity)) {
    for (const ShotDraw& d : shots) {
        const char* kind = d.charged ? "charged" : "rapid";
        const float strength = std::clamp(d.strength * fade, 0.0f, 1.0f);
        if (!(strength > 0.0f) || !(d.size > 0.0f)) {
            continue;
        }
        const auto shot_m = ShotTransform(d);
        for (const auto& part : w.parts) {
            if (!part.bullet) {
                continue;
            }
            bool bound = false;
            for (std::size_t k = 0; k < part.components.size(); k++) {
                const ModelComponent& comp = part.components[k];
                if (comp.name != kind || comp.index_count == 0) {
                    continue;
                }
                const float* v = comp.motion.data();
                Mat model{};
                PushConstants pc{};
                bool added = true;
                if (part.flash) { // sprites: face cards at the shot, as a flash's
                    const FlashCardExtent size =
                        k < part.card_size.size() ? part.card_size[k] : FlashCardExtent{};
                    const float metres = d.size / std::max(size.Units(), 1e-4f);
                    const auto card = FlashCardTransform(false, d.at, d.forward, eye, head_up,
                                                         metres, 0.0f, d.spin);
                    std::copy(card.begin(), card.end(), model.begin());
                    pc.key = {FlashLinear(v[FrameWeapons::kFlashRed]),
                              FlashLinear(v[FrameWeapons::kFlashGreen]),
                              FlashLinear(v[FrameWeapons::kFlashBlue]), v[FrameWeapons::kFlashCore]};
                    pc.up = {v[FrameWeapons::kFlashMode], size.half_width, size.half_length,
                             size.middle};
                    pc.params = {0.0f, 1.0f, strength, 20.0f};
                } else {
                    std::copy(shot_m.begin(), shot_m.end(), model.begin());
                    added = v[FrameWeapons::kBulletAdded] > 0.5f;
                    if (added) { // light, times the vertex colour (x 2) or not (x 3): a bullet
                        pc.key = {FlashLinear(v[FrameWeapons::kBulletRed]),
                                  FlashLinear(v[FrameWeapons::kBulletGreen]),
                                  FlashLinear(v[FrameWeapons::kBulletBlue]), 0.0f};
                        pc.up = {v[FrameWeapons::kBulletMode], 1.0f, 1.0f, 0.0f};
                        pc.params = {v[FrameWeapons::kBulletVertexColour] > 0.5f ? 2.0f : 3.0f,
                                     1.0f, strength, 20.0f};
                    } else { // solid and lit, as the weapon
                        const Mat to_model = InverseAffine(model);
                        const auto e = Apply(to_model, eye[0], eye[1], eye[2], 1.0f);
                        pc.eye = {e[0], e[1], e[2], 0.0f};
                        const auto key = Apply(to_model, back[0] * 0.6f, 1.0f + back[1] * 0.6f,
                                               back[2] * 0.6f, 0.0f);
                        pc.key = {key[0], key[1], key[2], 0.0f};
                        const auto mu = Apply(to_model, 0.0f, 1.0f, 0.0f, 0.0f);
                        pc.up = {mu[0], mu[1], mu[2], 0.0f};
                        pc.params = {0.0f, 1.0f, strength, 0.0f};
                    }
                }
                if (!DrawnIn(stage, added)) {
                    continue;
                }
                pc.params[2] = StageFade(stage, pc.params[2], opacity);
                pc.params[3] = StageFlags(stage, pc.params[3]);
                pc.mvp = Multiply(view_proj, model);
                c.bindPipeline(vk::PipelineBindPoint::eGraphics, g.Of(PipeFor(stage, added)));
                if (!bound) {
                    c.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, g.pipeline_layout, 0,
                                         part.set, {});
                    c.bindVertexBuffers(0, part.vertices, vk::DeviceSize{0});
                    c.bindIndexBuffer(part.indices, 0, vk::IndexType::eUint32);
                    bound = true;
                }
                c.pushConstants(g.pipeline_layout,
                                vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
                                0, sizeof(pc), &pc);
                c.drawIndexed(comp.index_count, 1, comp.first_index, 0, 0);
            }
        }
    }
    }
    c.bindPipeline(vk::PipelineBindPoint::eGraphics, g.pipeline);
}

} // namespace

namespace {

/// AzaharFrame kiuweap2: a weapon's fit inputs, with the game's hold in the pose asked for.
::FrameXr::Vis::FitWeapon FitInputs(const FrameWeapons::Weapon& info, HoldPick pose) {
    ::FrameXr::Vis::FitWeapon fw{info.cls, info.muzzle, info.muzzle_valid, std::nullopt};
    if (info.hold.valid) {
        const FrameWeapons::HoldPose& hp = pose == HoldPick::Shot ? info.hold.shot : info.hold.idle;
        FitHold h;
        h.to_hand = hp.to_hand;
        h.fist = hp.fist;
        h.left = info.hold.hand == "LHandN";
        fw.hold = h;
    }
    return fw;
}

} // namespace

void ControllerModels::FitWeapon(const ViewPose& views, const std::array<Hand, 2>& hands) { // AzaharFrame kiuguns
    // The weapon's fit, with the class's live tune (test switches), and its muzzle.
    weapon_fits.clear();
    muzzle_hand = -1;
    muzzle.reset();
    axis.reset();
    muzzle_fist = false;
    muzzle_barrel = false;
    weapon_clip = 0.0f;
    palm_elbow = false;
    if (!gpu) {
        return;
    }
    Gpu& g = *gpu;
    for (int h = 0; h < 2; h++) {
        const Hand& hand = hands[static_cast<std::size_t>(h)];
        if (hand.shown && hand.weapon >= 0 && g.weapon_live && g.weapon_live->id == hand.weapon) {
            const FrameWeapons::Weapon& info = g.weapon_live->info;
            const std::string name = FitSwitchName(info.cls);
            const auto value = Common::FrameTestSwitches::Value(name);
            FitOverride tune = ParseFitOverride(value);
            // AzaharFrame kiufix: Weapon Size and Weapon Scale (per game): a factor on the fit's
            // scale, about the grip (the grip stays in the palm, the muzzle on the ray).
            const WeaponSize size_mode = static_cast<WeaponSize>(
                std::min<u32>(Settings::values.vr_light_gun_weapon_size.GetValue(), 1));
            const int size_pct =
                static_cast<int>(Settings::values.vr_light_gun_weapon_scale.GetValue());
            const float size_factor =
                WeaponSizeFactor(info.cls, info.bounds_min, info.bounds_max,
                                 FitClassScale(info.cls) * tune.scale, size_mode, size_pct);
            tune.scale *= size_factor;
            std::vector<FitSide> sides;
            for (const auto& part : g.weapon_live->parts) {
                if (part.arm) {
                    continue; // AzaharFrame kiuarm: drawn on its own
                }
                for (const auto& comp : part.components) {
                    const FitSide side = comp.name == "R"   ? FitSide::Right
                                         : comp.name == "L" ? FitSide::Left
                                                            : FitSide::Centre;
                    if (std::find(sides.begin(), sides.end(), side) == sides.end()) {
                        sides.push_back(side);
                    }
                }
            }
            const bool left = h == Input::HandIndex(Input::Hand::Left);
            const auto fw = FitInputs( // AzaharFrame kiuweap2: the game's hold
                info, HoldPickFor(info.cls, Common::FrameTestSwitches::Value(kHoldSwitch)));
            weapon_fits = FitWeaponToHand(fw, left, sides, tune);
            weapon_scale = FitClassScale(info.cls) * tune.scale; // AzaharFrame kiuflash
            muzzle_hand = h;
            // AzaharFrame kiuinteg: where the ray and the shots start, and along what, by class
            // (weapon_fit.h AimSourceFor); AZAHARFRAME_ANGELS_AIM_RAY=hand: the muzzle and the
            // controller's direction for every class.
            const FitAimStart aim_start =
                FitAim(fw, left, sides, tune,
                       Input::AimRayFromSwitch(Common::FrameTestSwitches::Value(
                           Input::kAimRaySwitch)) == Input::AimRayFrom::Hand);
            muzzle = aim_start.start;
            axis = aim_start.axis;
            muzzle_fist = aim_start.fist;
            // AzaharFrame fixc: a cannon's start is its mouth, out along the barrel (the push at
            // the class's scale, scaled as the fit is).
            muzzle_barrel = aim_start.barrel && muzzle && axis;
            if (muzzle_barrel) {
                muzzle = BarrelMouth(*muzzle, *axis,
                                     g.weapon_live->barrel_push * weapon_scale /
                                         std::max(FitClassScale(info.cls), 1e-6f));
            }

            const auto forearm = Common::FrameTestSwitches::Value(kPalmForearmSwitch);
            const PalmMode mode =
                PalmModeFrom(Common::FrameTestSwitches::Value(kPalmModeSwitch));
            weapon_clip = FitClipX(info.cls, tune, forearm, mode);
            palm_elbow = info.cls == FrameWeapons::kPalm && mode == PalmMode::Elbow &&
                         weapon_fits.size() == 1 && views.valid;
            if (palm_elbow) {
                // The wrist where the fit puts it, the forearm turned from where it points to
                // the estimated elbow (smoothed), about the wrist.
                const XrPosef aim = ToXr(hand.aim);
                Mat fit_m{};
                std::copy(weapon_fits[0].transform.begin(), weapon_fits[0].transform.end(),
                          fit_m.begin());
                const Mat world = Multiply(FromPose(aim.orientation, aim.position), fit_m);
                const auto wrist = Apply(world, 0.0f, 0.0f, 0.0f, 1.0f);
                const auto along = Apply(world, 1.0f, 0.0f, 0.0f, 0.0f);
                const Mat head = FromPose(views.head.orientation, views.head.position);
                const auto fwd = Apply(head, 0.0f, 0.0f, -1.0f, 0.0f);
                const std::array<float, 3> w3{wrist[0], wrist[1], wrist[2]};
                const auto elbow = EstimateElbow(
                    {views.head.position.x, views.head.position.y, views.head.position.z},
                    {fwd[0], fwd[1], fwd[2]}, left, w3);
                const std::array<float, 3> target{elbow[0] - w3[0], elbow[1] - w3[1],
                                                  elbow[2] - w3[2]};
                const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                        std::chrono::steady_clock::now().time_since_epoch())
                                        .count();
                const float dt = palm_time_ns ? static_cast<float>(now - palm_time_ns) * 1e-9f : -1.0f;
                palm_time_ns = now;
                palm_dir = SmoothDirection(palm_dir, target, dt);
                palm_turn = RotationBetween(w3, {along[0], along[1], along[2]}, palm_dir);
            } else {
                palm_time_ns = 0;
                palm_dir = {};
            }
            const std::string logged =
                fmt::format("{} {} {} {} {} {} {:.3f}", info.id, left ? "left" : "right", name,
                            value.value_or("default"), forearm.value_or("default"),
                            palm_elbow ? "elbow" : "wrist", size_factor);
            if (logged != g.weapon_fit_logged) {
                g.weapon_fit_logged = logged;
                LOG_INFO(Frontend,
                         "xr: weapon in hand: {} (a {}) in the {} hand, fit {} (scale {:.3f} m "
                         "per unit; Weapon Size {}, {} %: x{:.2f}){}",
                         info.id, FrameWeapons::ClassName(info.cls), left ? "left" : "right",
                         value ? name + "=" + *value : std::string{"default"},
                         FitClassScale(info.cls) * tune.scale,
                         size_mode == WeaponSize::Hand ? "Hand Size" : "Game Size", size_pct,
                         size_factor,
                         weapon_clip > 0.0f
                             ? fmt::format(", forearm cut {:.0f} cm from the wrist{}",
                                           weapon_clip * FitClassScale(info.cls) * tune.scale * 100.0f,
                                           palm_elbow ? ", turned toward the elbow" : "")
                             : std::string{});
            }
        }
    }
    // AzaharFrame kiuweapon: what of the weapon goes into each eye's image, logged when it
    // changes: the hands that draw it and, per fit, its side and the parts drawn with it
    // (RecordWeapon's rule), and whether AZAHARFRAME_KIU_WEAPON_DRAW=0 leaves the model out. One
    // hand and one fit (two for a pair's halves) is one weapon: a log that shows more is this
    // app drawing it twice (the doubling reported with Weapon Scale:
    // docs/handoff/kiu-weapon-doubling.md).
    if (g.weapon_live) {
        int hands_drawing = 0;
        for (const Hand& hand : hands) {
            if (hand.shown && hand.weapon >= 0 && g.weapon_live->id == hand.weapon) {
                hands_drawing++;
            }
        }
        const bool glow =
            g.weapon_live->info.cls == FrameWeapons::kPalm ||
            Common::FrameTestSwitches::Value("AZAHARFRAME_KIU_WEAPON_GLOW").value_or("0") == "1";
        std::string fits_text;
        for (const FitPart& fit : weapon_fits) {
            const char* side = fit.side == FitSide::Right  ? "R"
                               : fit.side == FitSide::Left ? "L"
                                                           : "C";
            int lit = 0, glows = 0;
            for (const auto& part : g.weapon_live->parts) {
                if (part.flash || part.bullet || part.arm) {
                    continue;
                }
                const bool has = std::any_of(
                    part.components.begin(), part.components.end(),
                    [&](const ModelComponent& comp) {
                        return comp.name == side && comp.index_count > 0;
                    });
                if (has) {
                    (part.glow ? glows : lit)++;
                }
            }
            fits_text += fmt::format("{}{} with {} parts and {} glows{}",
                                     fits_text.empty() ? "" : ", ", side, lit, glows,
                                     glows > 0 && !glow ? " (glows not drawn)" : "");
        }
        const auto draw_text = Common::FrameTestSwitches::Value(kWeaponDrawSwitch);
        // AzaharFrame kiu130; kiu133: the Game's Camera shows Pit too.
        const bool shoulder = Kiu::FirstPerson::OutsideViewOn();
        const bool model = WeaponModelDrawnFor(draw_text, shoulder);
        const std::string key = fmt::format("{} {} {} {}", g.weapon_live->id, hands_drawing,
                                            fits_text, model ? 1 : 0);
        if (hands_drawing > 0 && key != g.weapon_draw_logged) {
            g.weapon_draw_logged = key;
            LOG_INFO(Frontend,
                     "xr: weapon drawn: {} in {} hand{}, {} fit{} ({}){}", g.weapon_live->id,
                     hands_drawing, hands_drawing == 1 ? "" : "s", weapon_fits.size(),
                     weapon_fits.size() == 1 ? "" : "s", fits_text.empty() ? "none" : fits_text,
                     model       ? ""
                     : draw_text ? "; the model left out (AZAHARFRAME_KIU_WEAPON_DRAW=0)"
                                 : "; the model left out (a view from outside Pit: he holds his own)");
        }
    }
}

// AzaharFrame kiu140
bool ControllerModels::PitForearm(int h, Input::Vec3f* wrist, Input::Vec3f* elbow,
                                  float* radius) const {
    const ArmDraw& d = arm_draws[static_cast<std::size_t>(h)];
    if (!d.on || !d.pit) {
        return false;
    }
    Mat fit_m{};
    std::copy(d.fit.transform.begin(), d.fit.transform.end(), fit_m.begin());
    const PitVec3 e = pit_model ? pit_model->elbow : PitVec3{};
    const auto w = Apply(fit_m, 0.0f, 0.0f, 0.0f, 1.0f);
    const auto o = Apply(fit_m, e[0], e[1], e[2], 1.0f);
    *wrist = {w[0], w[1], w[2]};
    *elbow = {o[0], o[1], o[2]};
    const float scale = std::sqrt(fit_m[0] * fit_m[0] + fit_m[1] * fit_m[1] + fit_m[2] * fit_m[2]);
    *radius = pit_model ? scale * std::max(pit_model->wrist_radius, pit_model->forearm_radius) : 0.0f;
    return true;
}

// AzaharFrame kiuarm: Pit's arm on the hands this frame (weapon_fit.h): the off hand's while
// AZAHARFRAME_KIU_ARM=1, the weapon hand's while AZAHARFRAME_KIU_ARM_WEAPON=1, both once the
// weapon in hand is drawn with its arm read; the forearm turned toward the estimated elbow unless
// AZAHARFRAME_KIU_ARM_ELBOW=0.
void ControllerModels::FitArms(const ViewPose& views, const std::array<Hand, 2>& hands) {
    std::array<ArmDraw, 2> draws{};
    const Gpu::Weapon* live = gpu ? gpu->weapon_live.get() : nullptr;
    int weapon_hand = -1;
    for (int h = 0; h < 2; h++) {
        const Hand& hand = hands[static_cast<std::size_t>(h)];
        if (hand.shown && hand.weapon >= 0 && live && live->id == hand.weapon) {
            weapon_hand = h;
        }
    }
    const bool have_arm = live && live->arm_part >= 0 && weapon_hand >= 0;
    const bool off_on =
        have_arm && Common::FrameTestSwitches::Value(kArmSwitch).value_or("0") == "1";
    const bool hold_on =
        have_arm && Common::FrameTestSwitches::Value(kArmWeaponSwitch).value_or("0") == "1";
    const auto arm_value = Common::FrameTestSwitches::Value(kArmFitSwitch);
    const FitOverride arm_tune = ParseFitOverride(arm_value);
    const bool elbow = Common::FrameTestSwitches::Value(kArmElbowSwitch).value_or("1") != "0";
    for (int h = 0; h < 2; h++) {
        const Hand& hand = hands[static_cast<std::size_t>(h)];
        const bool left = h == Input::HandIndex(Input::Hand::Left);
        ArmDraw& d = draws[static_cast<std::size_t>(h)];
        if (!hand.shown) {
            continue;
        }
        if (h != weapon_hand && off_on && hand.weapon < 0) {
            d.fit = FitOffArm(live->arm.fist, left, arm_tune);
            d.on = true;
        } else if (h == weapon_hand && hold_on) {
            const FrameWeapons::Weapon& info = live->info;
            const FitOverride weapon_tune = ParseFitOverride(
                Common::FrameTestSwitches::Value(FitSwitchName(info.cls)));
            const auto fw = FitInputs(
                info, HoldPickFor(info.cls, Common::FrameTestSwitches::Value(kHoldSwitch)));
            if (const auto fit = FitHoldingArm(fw, left, weapon_tune, arm_tune)) {
                d.fit = *fit;
                d.on = true;
                d.holds = true;
            }
        }
    }
    // AzaharFrame kiu140: Pit's hand of our own on the hand without the weapon (drawn or not: an
    // idle weapon hand fades).
    for (int h = 0; h < 2; h++) {
        const Hand& hand = hands[static_cast<std::size_t>(h)];
        ArmDraw& d = draws[static_cast<std::size_t>(h)];
        if (!d.on && (hand.shown || hand.hidden) && hand.pit_arm && hand.weapon < 0 && pit_model && gpu &&
            gpu->pipeline_pit && gpu->pit.state != 2) {
            const bool left = h == Input::HandIndex(Input::Hand::Left);
            d.on = d.pit = true;
            d.fit.transform = PitModelControllerFit(*pit_model, left, arm_tune.scale);
            d.fit.mirrored = !left;
        }
    }
    const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::steady_clock::now().time_since_epoch())
                            .count();
    for (int h = 0; h < 2; h++) {
        ArmDraw& d = draws[static_cast<std::size_t>(h)];
        auto& dir = arm_dir[static_cast<std::size_t>(h)];
        auto& time_ns = arm_time_ns[static_cast<std::size_t>(h)];
        // AzaharFrame kiu140: Pit's forearm goes with the controller, on all three axes: where the
        // hand's file has it, straight back from the wrist. No elbow is estimated for it.
        if (!d.on || d.pit || !elbow || !views.valid) {
            dir = {};
            time_ns = 0;
            continue;
        }
        // The wrist (arm space's origin) where the fit puts it, the forearm turned from where it
        // points (toward the elbow, arm space's `elbow`) to the estimated elbow, smoothed.
        const Hand& hand = hands[static_cast<std::size_t>(h)];
        const XrPosef aim = ToXr(hand.aim);
        Mat fit_m{};
        std::copy(d.fit.transform.begin(), d.fit.transform.end(), fit_m.begin());
        const Mat world = Multiply(FromPose(aim.orientation, aim.position), fit_m);
        const auto wrist = Apply(world, 0.0f, 0.0f, 0.0f, 1.0f);
        const std::array<float, 3> e{live->arm.elbow[0], live->arm.elbow[1], live->arm.elbow[2]};
        const auto far = Apply(world, e[0], e[1], e[2], 1.0f);
        const std::array<float, 3> w3{wrist[0], wrist[1], wrist[2]};
        const std::array<float, 3> along{far[0] - w3[0], far[1] - w3[1], far[2] - w3[2]};
        const Mat head = FromPose(views.head.orientation, views.head.position);
        const auto fwd = Apply(head, 0.0f, 0.0f, -1.0f, 0.0f);
        const auto est = EstimateElbow(
            {views.head.position.x, views.head.position.y, views.head.position.z},
            {fwd[0], fwd[1], fwd[2]}, h == Input::HandIndex(Input::Hand::Left), w3);
        const std::array<float, 3> target{est[0] - w3[0], est[1] - w3[1], est[2] - w3[2]};
        const float dt = time_ns ? static_cast<float>(now - time_ns) * 1e-9f : -1.0f;
        time_ns = now;
        dir = SmoothDirection(dir, target, dt);
        d.turn = RotationBetween(w3, along, dir);
        d.turned = true;
    }
    arm_draws = draws;
    const std::string logged =
        fmt::format("{} {} {} {} {}", draws[0].on ? (draws[0].holds ? "holds" : "arm") : "-",
                    draws[1].on ? (draws[1].holds ? "holds" : "arm") : "-",
                    arm_value.value_or("default"), elbow ? "elbow" : "straight",
                    live ? live->id : -1);
    if (logged != arm_logged && (draws[0].on || draws[1].on || !arm_logged.empty())) {
        arm_logged = logged;
        LOG_INFO(Frontend,
                 "xr: Pit's arm: left hand {}, right hand {} (scale {:.3f} m per unit, fit {}, "
                 "forearm {})",
                 draws[0].on ? (draws[0].holds ? "holds the weapon" : "in place of the controller")
                             : "none",
                 draws[1].on ? (draws[1].holds ? "holds the weapon" : "in place of the controller")
                             : "none",
                 kArmScale * arm_tune.scale,
                 arm_value ? std::string{kArmFitSwitch} + "=" + *arm_value : std::string{"default"},
                 draws[0].pit || draws[1].pit ? "with the controller"
                 : elbow                      ? "turned toward the elbow"
                                              : "straight");
    }
}

// AzaharFrame kiu140: the player's hand file, read again after an import.
void ReloadPitModel() {
    ReadPitModel();
}

// The newest hand file (PitSource), taken on the frame thread; the GPU side is made again.
void ControllerModels::TakePit() {
    const uint32_t generation = PitSource().generation.load(std::memory_order_acquire);
    if (generation == pit_generation) {
        return;
    }
    {
        const std::lock_guard lock{PitSource().m};
        pit_model = PitSource().model;
    }
    pit_generation = generation;
    if (gpu) {
        Gpu::Pit& p = gpu->pit;
        // A frame may still be using them: they go at the end, with the old buffers.
        if (p.pool) {
            gpu->old_pit_pools.push_back(p.pool);
        }
        if (p.sampler) {
            gpu->old_pit_samplers.push_back(p.sampler);
        }
        p = Gpu::Pit{};
        if (!pit_model) {
            p.state = 2;
        }
    }
    pit_posed = {};
    pit_way = {};
    pit_lost_s = {};
    pit_thin.reset();
    pit_width = 100;
}

// Each hand's vertices (host visible, written again when its pose changes: one image is drawn at a
// time, and Record runs once the last one is done), the indices and the two images; the copies go
// into this frame's commands.
void ControllerModels::MakePit() {
    Gpu& g = *gpu;
    Gpu::Pit& p = g.pit;
    p.state = 2;
    if (!pit_model || !g.pipeline_pit) {
        return;
    }
    try {
        const PitModel& m = *pit_model;
        const auto host = vk::MemoryPropertyFlagBits::eHostVisible |
                          vk::MemoryPropertyFlagBits::eHostCoherent;
        const auto make = [&](std::size_t size, vk::BufferUsageFlags usage, vk::Buffer& out) {
            vk::DeviceMemory memory;
            out = g.Buffer(size, usage, host, &memory);
            g.buffers.emplace_back(out, memory);
            return g.device.mapMemory(memory, 0, size);
        };
        const std::size_t floats = std::size_t{m.vertex_count} * kPitVertexFloats;
        for (std::size_t h = 0; h < 2; h++) {
            p.map[h] = static_cast<float*>(
                make(floats * sizeof(float), vk::BufferUsageFlagBits::eVertexBuffer, p.vertices[h]));
        }
        auto* indices = static_cast<uint32_t*>(make(m.indices.size() * sizeof(uint32_t),
                                                    vk::BufferUsageFlagBits::eIndexBuffer, p.indices));
        std::copy(m.indices.begin(), m.indices.end(), indices);
        p.body_indices = m.body_index_count;
        for (std::size_t t = 2; t < m.surface.size() && !p.see_through; t += 4) {
            p.see_through = m.surface[t] < 255;
        }
        p.all_indices = m.body_index_count + m.plate_index_count;

        vk::Buffer staging;
        auto* pixels = static_cast<uint8_t*>(make(m.colour.size() + m.surface.size(),
                                                  vk::BufferUsageFlagBits::eTransferSrc, staging));
        std::copy(m.colour.begin(), m.colour.end(), pixels);
        std::copy(m.surface.begin(), m.surface.end(), pixels + m.colour.size());
        g.staging_for_upload = staging;
        const vk::ImageView colour_view =
            g.UploadImage(g.cmd, 0, m.texture_width, m.texture_height, vk::Format::eR8G8B8A8Srgb,
                          nullptr, nullptr);
        const vk::ImageView surface_view =
            g.UploadImage(g.cmd, m.colour.size(), m.texture_width, m.texture_height,
                          vk::Format::eR8G8B8A8Unorm, nullptr, nullptr);
        p.sampler = g.device.createSampler({
            .magFilter = vk::Filter::eLinear,
            .minFilter = vk::Filter::eLinear,
            .mipmapMode = vk::SamplerMipmapMode::eNearest,
            .addressModeU = vk::SamplerAddressMode::eClampToEdge,
            .addressModeV = vk::SamplerAddressMode::eClampToEdge,
            .addressModeW = vk::SamplerAddressMode::eClampToEdge,
            .maxLod = 0.0f, // no smaller ones: they would mix materials
        });
        const vk::DescriptorPoolSize size{vk::DescriptorType::eCombinedImageSampler, 2};
        p.pool = g.device.createDescriptorPool(
            {.maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &size});
        p.set = g.device.allocateDescriptorSets({.descriptorPool = p.pool,
                                                 .descriptorSetCount = 1,
                                                 .pSetLayouts = &g.set_layout})[0];
        const std::array<vk::DescriptorImageInfo, 2> infos{{
            {p.sampler, colour_view, vk::ImageLayout::eShaderReadOnlyOptimal},
            {p.sampler, surface_view, vk::ImageLayout::eShaderReadOnlyOptimal},
        }};
        std::array<vk::WriteDescriptorSet, 2> writes{};
        for (uint32_t k = 0; k < 2; ++k) {
            writes[k] = {.dstSet = p.set,
                         .dstBinding = k,
                         .descriptorCount = 1,
                         .descriptorType = vk::DescriptorType::eCombinedImageSampler,
                         .pImageInfo = &infos[k]};
        }
        g.device.updateDescriptorSets(writes, {});
        p.state = 1;
    } catch (const std::exception& error) {
        LOG_ERROR(Frontend, "xr: Pit's arm could not be made ({}): the controller shows",
                  error.what());
    }
}

void ControllerModels::SkinPit(const std::array<Hand, 2>& hands) {
    Gpu::Pit& p = gpu->pit;
    // AzaharFrame kiuhands: the fingers' width, a test switch.
    const int width = PitFingerWidth(Common::FrameTestSwitches::Value(kFingersWidthSwitch));
    const bool thin_changed = pit_model && width != pit_width;
    if (thin_changed) {
        pit_width = width;
        pit_thin.reset();
        if (width != 100) {
            pit_thin = std::make_shared<const PitModel>(
                PitModelThinned(*pit_model, static_cast<float>(width) * 0.01f));
        }
    }
    if (!pit_model) {
        return;
    }
    const PitModel& m = pit_thin ? *pit_thin : *pit_model;
    for (std::size_t h = 0; h < 2; h++) {
        if (!arm_draws[h].pit || hands[h].hidden) {
            continue;
        }
        const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now().time_since_epoch())
                                .count();
        const float dt = pit_posed[h] && now > pit_time_ns[h]
                             ? std::min(static_cast<float>(now - pit_time_ns[h]) * 1e-9f, 0.1f)
                             : 0.0f;
        pit_time_ns[h] = now;
        const bool left = h == static_cast<std::size_t>(Input::HandIndex(Input::Hand::Left));
        const PitVec3 elbow = pit_model->elbow;
        const bool gap = Common::FrameTestSwitches::Value(kFingersGapSwitch).value_or("1") != "0";
        // AzaharFrame kiuhands: the tracked fingers on the file's own bones, one joint to one bone.
        PitTracked fingers;
        const bool old_way = Common::FrameTestSwitches::Value(kFingersOldSwitch).value_or("0") == "1";
        const bool tracked = hands[h].pit_tracked && hands[h].pit_placed && !old_way &&
                             PitTrackedFromJoints(hands[h].pit_joints, !left, fingers);
        // Without joints for a moment the last ones stay.
        if (const PitFingersFrom from = PitFingersKeep(tracked, pit_way[h] == 2 && !old_way, dt, pit_lost_s[h]);
            from != PitFingersFrom::None) {
            const int way = gap ? 2 : 3;
            if (from == PitFingersFrom::Joints) {
                pit_fingers[h] = pit_way[h] == 2 ? PitTrackedEase(pit_fingers[h], fingers, dt, kFingersEase)
                                                 : fingers;
            }
            pit_way[h] = 2;
            pit_posed[h] = true;
            if (!p.skinned_once[h] || thin_changed || p.skinned_way[h] != way ||
                PitTrackedDiffers(pit_fingers[h], p.skinned_fingers[h])) {
                PitModelEvaluateTracked(m, pit_fingers[h], &elbow, gap, pit_bones);
                PitModelSkin(m, pit_bones, {p.map[h], std::size_t{m.vertex_count} * kPitVertexFloats});
                p.skinned_fingers[h] = pit_fingers[h];
                p.skinned_way[h] = way;
                p.elbow[h] = elbow;
                p.skinned_once[h] = true;
            }
            continue;
        }
        const bool palm_turn =
            Common::FrameTestSwitches::Value(kFingersPalmSwitch).value_or("0") == "1";
        const PitHandPose target =
            hands[h].pit_tracked
                ? PitHandPoseFromJoints(hands[h].pit_joints, !left, 0.0f, // our palm's own shape
                                        palm_turn)
                : PitHandPoseFromInputs(hands[h].pit, PitHandGrasp::Free);
        pit_pose[h] = pit_way[h] == 1 ? PitHandEase(pit_pose[h], target, dt) : target;
        pit_way[h] = 1;
        pit_posed[h] = true;
        const float moved = std::hypot(elbow[0] - p.elbow[h][0], elbow[1] - p.elbow[h][1],
                                       elbow[2] - p.elbow[h][2]);
        if (!p.skinned_once[h] || thin_changed || p.skinned_way[h] != 1 || moved > 0.001f ||
            PitHandPoseDiffers(pit_pose[h], p.skinned[h])) {
            PitModelSkin(m, PitModelEvaluate(m, &pit_pose[h], &elbow, !hands[h].pit_tracked),
                         {p.map[h], std::size_t{m.vertex_count} * kPitVertexFloats});
            p.skinned[h] = pit_pose[h];
            p.skinned_way[h] = 1;
            p.elbow[h] = elbow;
            p.skinned_once[h] = true;
        }
    }
}

// AzaharFrame ctrlfront: each shown hand's model inside a sphere (LOCAL), the shown ones first.
std::array<ModelSphere, 2> ControllerModels::Spheres(const std::array<Hand, 2>& hands) const {
    const Files& f = *files;
    std::array<ModelSphere, 2> spheres{};
    std::size_t n = 0;
    for (std::size_t h = 0; h < hands.size(); h++) {
        const Hand& hand = hands[h];
        if (hand.shown) {
            // AzaharFrame kiuarm: an arm reaches back to the elbow, as a weapon's forearm does.
            spheres[n++] = hand.weapon >= 0 || arm_draws[h].on
                               ? ModelSphere{hand.aim.position, kWeaponSphere}
                               : ModelSphere{Input::Transform(hand.aim, f.sphere[h].centre),
                                             f.sphere[h].radius};
        }
    }
    return spheres;
}

std::size_t ControllerModels::SphereCount(const std::array<Hand, 2>& hands) {
    return static_cast<std::size_t>(hands[0].shown) + static_cast<std::size_t>(hands[1].shown);
}

void ControllerModels::Record(const ViewPose& views, const std::array<Hand, 2>& hands,
                              const std::vector<Occluder>& occluders,
                              const ProjScreens* screens) {
    Gpu& g = *gpu;
    const Files& f = *files;
    vk::CommandBuffer& c = g.cmd;
    c.reset();
    c.begin({.flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    // AzaharFrame kiu140: Pit's hand, made the first time it shows.
    {
        bool wanted = false;
        for (std::size_t h = 0; h < 2; h++) {
            wanted = wanted || arm_draws[h].pit;
        }
        if (wanted && g.pit.state == 0) {
            MakePit();
        }
        if (g.pit.state == 1) {
            SkinPit(hands);
        }
    }
    if (g.queries) { // AzaharFrame ctrlfront
        c.resetQueryPool(g.queries, 0, 2);
        c.writeTimestamp(vk::PipelineStageFlagBits::eTopOfPipe, g.queries, 0);
    }
    // AzaharFrame projscreen: the top screen's images, sampled from the swapchain the renderer
    // released them to (never given to the runtime in screens mode): a view and a descriptor set
    // for each eye, and the images moved to SHADER_READ_ONLY for the pass and back after it.
    std::vector<vk::Image> screen_images;
    const bool draw_screens = screens && screens->Any() && g.screen_pipeline;
    const DioramaDraw diorama = DecideDiorama(
        draw_screens && Common::Diorama::Get().IsDioramaActive(), g.diorama.Ready(),
        [&g] { return Common::Diorama::Get().mailbox.Snapshot(g.diorama_stack); },
        [&g, &c] { return g.diorama.Upload(c, g.diorama_stack); });
    const bool draw_diorama = diorama == DioramaDraw::Drawn;
    const bool see_through =
        VideoCore::SeeThrough::CurrentMode() != VideoCore::SeeThrough::Mode::Off;
    if (draw_screens && g.diorama_said.Take({diorama, draw_diorama && see_through})) {
        if (draw_diorama) {
            LOG_INFO(Frontend, "xr: 3D Diorama: drawn, {} layers of {}x{}{}", g.diorama_stack.count,
                     g.diorama_stack.width, g.diorama_stack.height,
                     see_through ? ", without the backdrop (See-Through Sky)" : "");
        } else {
            LOG_INFO(Frontend, "xr: 3D Diorama: the normal screen is drawn ({})",
                     DioramaDrawText(diorama));
        }
    }
    Common::Diorama::Config diorama_cfg =
        draw_diorama ? Common::Diorama::Get().SnapshotConfig(
                           Common::LayerDepth::Get().inverted.load(std::memory_order_relaxed),
                           see_through)
                     : Common::Diorama::Config{};
    if (draw_diorama && diorama_cfg.auto_depth != Common::Diorama::AutoDepthMode::Off) {
        const auto auto_bias = g.diorama_router.Update(g.diorama_stack, diorama_cfg.auto_depth);
        for (std::size_t i = 0; i < Common::Diorama::kMaxLayers; ++i) {
            diorama_cfg.layer_depth_bias[i] =
                std::clamp(diorama_cfg.layer_depth_bias[i] + auto_bias[i], -0.5f, 0.5f);
        }
    } else {
        g.diorama_router.Reset();
    }
    const float diorama_ipd = [&] {
        const float dx = views.eye[1].position.x - views.eye[0].position.x;
        const float dy = views.eye[1].position.y - views.eye[0].position.y;
        const float dz = views.eye[1].position.z - views.eye[0].position.z;
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        return d >= 0.045f && d <= 0.085f ? d : 0.064f;
    }();
    ProjScreens fg_screens;
    if (draw_screens && !draw_diorama) {
        fg_screens = *screens;
        const int64_t fg_now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                      std::chrono::steady_clock::now().time_since_epoch())
                                      .count();
        // AzaharVR: Off where it isn't offered (the Diorama's normal screen on the standalone
        // headsets comes here too).
        g.frame_gen.Process(c, fg_screens, fg_now_ns,
                            FrameGenModeIn(Settings::values.vr_frame_gen.GetValue(),
                                           FrameGenOfferedHere()),
                            Settings::values.vr_frame_gen_flow.GetValue(), display_hz);
        screens = &fg_screens;
    }
    if (draw_screens) {
        g.DestroyScreenViews();
        std::array<vk::ImageView, 2> eye_view{};
        for (int e = 0; e < 2; e++) {
            const ProjScreenEye& se = screens->eye[static_cast<std::size_t>(e)];
            if (!se.shown || se.image == VK_NULL_HANDLE) {
                continue;
            }
            const vk::Image image{se.image};
            const auto seen = std::find(screen_images.begin(), screen_images.end(), image);
            if (seen != screen_images.end()) {
                eye_view[static_cast<std::size_t>(e)] =
                    g.screen_views[static_cast<std::size_t>(seen - screen_images.begin())];
            } else {
                screen_images.push_back(image);
                // AzaharVR: sampled only. Frame Generation's outputs are storage images, and the
                // sRGB view's format has no storage support
                // (VUID-VkImageViewCreateInfo-usage-02275).
                const vk::ImageViewUsageCreateInfo sampled_only{
                    .usage = vk::ImageUsageFlagBits::eSampled};
                g.screen_views.push_back(g.device.createImageView({
                    .pNext = &sampled_only,
                    .image = image,
                    .viewType = vk::ImageViewType::e2D,
                    .format = g.screen_format,
                    .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
                }));
                eye_view[static_cast<std::size_t>(e)] = g.screen_views.back();
            }
            const vk::DescriptorImageInfo info{g.screen_sampler, eye_view[static_cast<std::size_t>(e)],
                                               vk::ImageLayout::eShaderReadOnlyOptimal};
            g.device.updateDescriptorSets(
                vk::WriteDescriptorSet{.dstSet = g.screen_sets[static_cast<std::size_t>(e)],
                                       .dstBinding = 0,
                                       .descriptorCount = 1,
                                       .descriptorType = vk::DescriptorType::eCombinedImageSampler,
                                       .pImageInfo = &info},
                {});
        }
        std::vector<vk::ImageMemoryBarrier> to_read;
        for (const vk::Image image : screen_images) {
            to_read.push_back({
                .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite |
                                 vk::AccessFlagBits::eTransferWrite,
                .dstAccessMask = vk::AccessFlagBits::eShaderRead,
                .oldLayout = vk::ImageLayout::eColorAttachmentOptimal,
                .newLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = image,
                .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
            });
        }
        c.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput |
                              vk::PipelineStageFlagBits::eTransfer,
                          vk::PipelineStageFlagBits::eFragmentShader, {}, {}, {}, to_read);
    }
    const bool marks = draw_screens &&
                       Common::FrameTestSwitches::Value(kProjMarksSwitch).value_or("0") == "1";
    // AzaharFrame projdef: Catmull-Rom unless AZAHARFRAME_XR_PROJ_FILTER=soft (live).
    const float filter =
        ProjFilterCode(ProjFilterFrom(Common::FrameTestSwitches::Value(kProjFilterSwitch)));
    std::array<vk::ClearValue, 3> clears{}; // colour: zero, nothing round the models
    if (screens && screens->key) { // AzaharVR: or the key colour (its channels are 0 or 1)
        const auto& key = *screens->key;
        clears[0].color = vk::ClearColorValue{std::array<float, 4>{key[0], key[1], key[2], 1.0f}};
    }
    clears[1].depthStencil = vk::ClearDepthStencilValue{1.0f, 0};
    c.beginRenderPass({.renderPass = g.render_pass,
                       .framebuffer = g.drawn_side == 1 // AzaharFrame ctrl2
                                          ? g.second.framebuffers[g.second.index]
                                          : g.framebuffers[g.index],
                       .renderArea = {{0, 0}, {g.eye_w * 2, g.eye_h}},
                       .clearValueCount = static_cast<uint32_t>(clears.size()),
                       .pClearValues = clears.data()},
                      vk::SubpassContents::eInline);
    c.bindPipeline(vk::PipelineBindPoint::eGraphics, g.pipeline);
    const Mat head = FromPose(views.head.orientation, views.head.position);
    // AzaharFrame kiuflash: AZAHARFRAME_KIU_FLASH's size factor (live), only while one shows.
    float flash_size = 1.0f;
    for (const Hand& hand : hands) {
        if (hand.flash.shown) {
            flash_size =
                ParseFlashTune(Common::FrameTestSwitches::Value("AZAHARFRAME_KIU_FLASH")).size;
        }
    }
    // AzaharFrame kiuopacity: a see-through weapon after the other hand, which shows through it.
    const auto weapon_drawn = [&](const Hand& hand) {
        return hand.shown && hand.weapon >= 0 && g.weapon_live && g.weapon_live->id == hand.weapon;
    };
    // AzaharFrame kiu140w: or one with see-through parts of its own.
    const auto weapon_clear = [&](const Hand& hand) {
        return weapon_drawn(hand) && (SeeThrough(hand.weapon_opacity) ||
                                      (SeeThroughPartsOn() && HasSeeParts(*g.weapon_live, true)));
    };
    const std::array<int, 2> order = HandOrder(weapon_clear(hands[0]), weapon_clear(hands[1]));
    // AzaharFrame kiuweapon: AZAHARFRAME_KIU_WEAPON_DRAW=0 (live): the weapon's model left out
    // (weapon_fit.h kWeaponDrawSwitch); its flash and shots as before.
    // AzaharFrame kiu130: and while the view is in third person, where the game draws Pit with
    // his own weapon (WeaponModelDrawnFor; run time only, no setting changes). kiu133: and the
    // Game's Camera.
    const bool weapon_model = WeaponModelDrawnFor(
        Common::FrameTestSwitches::Value(kWeaponDrawSwitch), Kiu::FirstPerson::OutsideViewOn());
    for (int e = 0; e < 2; e++) {
        const vk::Viewport vp{static_cast<float>(g.eye_w * e), 0.0f, static_cast<float>(g.eye_w),
                              static_cast<float>(g.eye_h), 0.0f, 1.0f};
        const vk::Rect2D sc{{static_cast<int32_t>(g.eye_w * e), 0}, {g.eye_w, g.eye_h}};
        c.setViewport(0, vp);
        c.setScissor(0, sc);
        const Mat view_proj =
            Multiply(Projection(views.fov[e], g.screens ? kFarScreens : kFar),
                     InverseRigid(FromPose(views.eye[e].orientation, views.eye[e].position)));
        // AzaharFrame ctrlfront: the depth of the screens and panels this eye sees first (a
        // screen the choice leaves out at the nearest depth): a controller's parts behind one are
        // not drawn, and the screen shows there.
        // Only where the models can be in this eye's image (model_plane.h ModelsViewBounds).
        std::optional<std::array<float, 4>> bounds;
        if (!occluders.empty()) {
            const std::array<ModelSphere, 2> spheres = Spheres(hands);
            const XrFovf& fov = views.fov[e];
            bounds = ModelsViewBounds(FromXr(views.eye[e]), fov.angleLeft, fov.angleRight,
                                      fov.angleUp, fov.angleDown, spheres.data(),
                                      SphereCount(hands), kNear);
        }
        bool occluded = false;
        for (const Occluder& o : occluders) {
            if (!bounds || !(o.eyes & (1u << e)) || o.width_m <= 0.0f || o.height_m <= 0.0f) {
                continue;
            }
            if (!occluded) {
                c.bindPipeline(vk::PipelineBindPoint::eGraphics, g.pipeline_occluder);
                const auto px = [](float t, uint32_t size) {
                    return static_cast<int32_t>(std::clamp(t, 0.0f, 1.0f) * static_cast<float>(size));
                };
                const int32_t x0 = px((*bounds)[0], g.eye_w), y0 = px((*bounds)[1], g.eye_h);
                const int32_t x1 = std::min<int32_t>(px((*bounds)[2], g.eye_w) + 1,
                                                     static_cast<int32_t>(g.eye_w));
                const int32_t y1 = std::min<int32_t>(px((*bounds)[3], g.eye_h) + 1,
                                                     static_cast<int32_t>(g.eye_h));
                c.setScissor(0, vk::Rect2D{{static_cast<int32_t>(g.eye_w * e) + x0, y0},
                                           {static_cast<uint32_t>(std::max(x1 - x0, 0)),
                                            static_cast<uint32_t>(std::max(y1 - y0, 0))}});
                occluded = true;
            }
            PushConstants pc{};
            const XrPosef op = ToXr(o.pose);
            pc.mvp = Multiply(view_proj, FromPose(op.orientation, op.position));
            const int segments = OccluderSegments(o);
            pc.params = {o.width_m, o.height_m, o.curve_radius, static_cast<float>(segments)};
            pc.eye = {o.always ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f};
            c.pushConstants(g.pipeline_layout,
                            vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
                            0, sizeof(pc), &pc);
            c.draw(static_cast<uint32_t>(2 * (segments + 1)), 1, 0, 0);
        }
        if (occluded) {
            c.bindPipeline(vk::PipelineBindPoint::eGraphics, g.pipeline);
            c.setScissor(0, sc);
        }
        // AzaharFrame projscreen: this eye's top screen first, where its quad would have been.
        const ProjScreenEye* se = draw_screens ? &screens->eye[static_cast<std::size_t>(e)] : nullptr;
        if (se && se->shown && draw_diorama) {
            const Mat mvp = Multiply(view_proj, FromPose(se->pose.orientation, se->pose.position));
            const float dx = se->pose.position.x - views.head.position.x;
            const float dy = se->pose.position.y - views.head.position.y;
            const float dz = se->pose.position.z - views.head.position.z;
            const float dist = std::max(0.2f, std::sqrt(dx * dx + dy * dy + dz * dz));
            g.diorama.Record(c, mvp, se->size.width, se->size.height, se->curve, dist, diorama_ipd,
                             e, g.diorama_stack, diorama_cfg);
            c.bindPipeline(vk::PipelineBindPoint::eGraphics, g.pipeline);
        } else if (se && se->shown && se->image != VK_NULL_HANDLE && se->image_width &&
                   se->image_height) {
            ScreenPushConstants sp{};
            sp.mvp = Multiply(view_proj, FromPose(se->pose.orientation, se->pose.position));
            const float columns = se->curve > 0.0f ? 32.0f : 1.0f;
            sp.shape = {se->size.width * 0.5f, se->size.height * 0.5f, se->curve, columns};
            const float iw = static_cast<float>(se->image_width);
            const float ih = static_cast<float>(se->image_height);
            sp.rect = {se->rect.offset.x / iw, se->rect.offset.y / ih, se->rect.extent.width / iw,
                       se->rect.extent.height / ih};
            sp.tex = {iw, ih, marks ? 1.0f : 0.0f, 0.0f};
            // projb; projdef: filter; kiuview: the soft edge (first person's top screen)
            sp.extra = {ProjDepthCode(se->depth), filter, se->soft_edge, se->darker};
            c.bindPipeline(vk::PipelineBindPoint::eGraphics, g.screen_pipeline);
            c.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, g.screen_layout, 0,
                                 g.screen_sets[static_cast<std::size_t>(e)], {});
            c.pushConstants(g.screen_layout,
                            vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0,
                            sizeof(sp), &sp);
            c.draw(static_cast<uint32_t>(columns) * 6, 1, 0, 0);
            c.bindPipeline(vk::PipelineBindPoint::eGraphics, g.pipeline);
            if (marks) {
                // The picture's serial in this eye's top left corner (proj_screen.h kProjCodeBits).
                std::vector<vk::ClearRect> ones, zeros;
                for (uint32_t b = 0; b < kProjCodeBits + 2; b++) {
                    const bool one = b < kProjCodeBits ? ((se->serial >> b) & 1) != 0
                                                       : b == kProjCodeBits;
                    const vk::ClearRect rect{
                        {{static_cast<int32_t>(g.eye_w * e + b * kProjCodeCell), 0},
                         {kProjCodeCell, kProjCodeCell}},
                        0,
                        1};
                    (one ? ones : zeros).push_back(rect);
                }
                const vk::ClearAttachment white{vk::ImageAspectFlagBits::eColor, 0,
                                                vk::ClearColorValue{std::array<float, 4>{1, 1, 1, 1}}};
                const vk::ClearAttachment black{vk::ImageAspectFlagBits::eColor, 0,
                                                vk::ClearColorValue{std::array<float, 4>{0, 0, 0, 1}}};
                c.clearAttachments(white, ones);
                c.clearAttachments(black, zeros);
            }
        }
        for (const int h : order) {
            const Hand& hand = hands[static_cast<std::size_t>(h)];
            if (!hand.shown) {
                continue;
            }
            // AzaharFrame kiuarm: Pit's arm: in place of the controller, or under the weapon (a
            // see-through weapon shows it through).
            const ArmDraw& arm = arm_draws[static_cast<std::size_t>(h)];
            // AzaharFrame kiu140: Pit's own hand.
            if (arm.pit && g.pit.state == 1) {
                const XrPosef aim = ToXr(hand.aim);
                Mat fit_m{};
                std::copy(arm.fit.transform.begin(), arm.fit.transform.end(), fit_m.begin());
                RecordPit(c, g, Multiply(FromPose(aim.orientation, aim.position), fit_m),
                          view_proj, views.eye[e].position, head, hand.fade, arm.fit.mirrored, h);
                c.bindPipeline(vk::PipelineBindPoint::eGraphics, g.pipeline);
                continue;
            }
            if (arm.on && !arm.pit && g.weapon_live && g.weapon_live->arm_part >= 0) {
                RecordArm(c, g,
                          g.weapon_live->parts[static_cast<std::size_t>(g.weapon_live->arm_part)],
                          view_proj, views.eye[e].position, head, hand, arm.fit,
                          arm.turned ? &arm.turn : nullptr);
                if (!weapon_drawn(hand)) {
                    continue;
                }
            }
            // AzaharFrame kiuguns: the weapon in hand in place of the controller, once it is on
            // the GPU.
            if (weapon_drawn(hand)) {
                if (weapon_model) { // AzaharFrame kiuweapon
                    RecordWeapon(c, g, *g.weapon_live, view_proj, views.eye[e].position, head,
                                 hand, h == Input::HandIndex(Input::Hand::Left), weapon_fits,
                                 weapon_clip, palm_elbow ? &palm_turn : nullptr);
                }
                // AzaharFrame kiuflash: its muzzle flash after a real shot.
                if (hand.flash.shown && muzzle && muzzle_hand == h) {
                    // AzaharFrame fixc: a cannon's from its mouth along its barrel
                    // (ShotOriginFor); the others as before.
                    const ShotOrigin o = ShotOriginFor(
                        *muzzle,
                        (muzzle_fist ? g.weapon_live->flash_push_fist : g.weapon_live->flash_push) *
                            weapon_scale / std::max(FitClassScale(g.weapon_live->info.cls), 1e-6f),
                        muzzle_barrel ? axis : std::nullopt);
                    // AzaharFrame kiuopacity: its light and coverage times Weapon Opacity.
                    RecordFlash(c, g, *g.weapon_live, view_proj, views.head, hand.aim,
                                hand.fade * std::clamp(hand.weapon_opacity, 0.0f, 1.0f), o.from,
                                weapon_scale, hand.flash, flash_size,
                                FlashPipe(hand.weapon_opacity), o.forward);
                }
                // AzaharFrame kiuflash: its projectiles in flight.
                if (!shot_draws.empty() && hand.shots.on) {
                    RecordShots(c, g, *g.weapon_live, view_proj, views.head, hand.fade,
                                hand.shots.opacity, shot_draws);
                    for (const ShotDraw& d : shot_draws) { // AzaharFrame fixc
                        shot_log.Drawn(d.serial);
                    }
                }
                continue;
            }
            if (!g_frame_controller_models.load(std::memory_order_relaxed)) {
                continue; // AzaharVR: not a Steam Frame controller: no model of it
            }
            const ModelFile& m = f.hand[static_cast<std::size_t>(h)];
            const Gpu::HandGpu& hg = g.hands[static_cast<std::size_t>(h)];
            const XrPosef aim = ToXr(hand.aim);
            const Mat model = FromPose(aim.orientation, aim.position);
            const Mat to_model = InverseRigid(model);
            PushConstants pc{};
            const auto eye = Apply(to_model, views.eye[e].position.x, views.eye[e].position.y,
                                   views.eye[e].position.z, 1.0f);
            pc.eye = {eye[0], eye[1], eye[2], 0.0f}; // AzaharFrame kiuguns: w: no clip
            // The key light from above and behind the head (world), then into model space.
            const auto back = Apply(head, 0.0f, 0.0f, 1.0f, 0.0f);
            const float kx = back[0] * 0.6f, ky = 1.0f + back[1] * 0.6f, kz = back[2] * 0.6f;
            const auto key = Apply(to_model, kx, ky, kz, 0.0f);
            pc.key = {key[0], key[1], key[2], 0.0f};
            const auto up = Apply(to_model, 0.0f, 1.0f, 0.0f, 0.0f);
            pc.up = {up[0], up[1], up[2], 0.0f};
            pc.params = {0.0f, 1.0f, std::clamp(hand.fade, 0.0f, 1.0f), 0.0f};
            c.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, g.pipeline_layout, 0, hg.set, {});
            c.bindVertexBuffers(0, hg.vertices, vk::DeviceSize{0});
            c.bindIndexBuffer(hg.indices, 0, vk::IndexType::eUint32);
            const Mat mvp_model = Multiply(view_proj, model);
            for (const ModelPart& part : PoseModel(m, hand.input)) {
                pc.mvp = Multiply(mvp_model, part.transform);
                c.pushConstants(g.pipeline_layout,
                                vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
                                0, sizeof(pc), &pc);
                c.drawIndexed(part.index_count, 1, part.first_index, 0, 0);
            }
        }
    }
    c.endRenderPass();
    // AzaharFrame projscreen: the top screen's images back to the layout the renderer expects.
    if (!screen_images.empty()) {
        std::vector<vk::ImageMemoryBarrier> back;
        for (const vk::Image image : screen_images) {
            back.push_back({
                .srcAccessMask = {},
                .dstAccessMask = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite,
                .oldLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
                .newLayout = vk::ImageLayout::eColorAttachmentOptimal,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = image,
                .subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
            });
        }
        c.pipelineBarrier(vk::PipelineStageFlagBits::eFragmentShader,
                          vk::PipelineStageFlagBits::eAllCommands, {}, {}, {}, back);
    }
    if (g.queries) { // AzaharFrame ctrlfront
        c.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, g.queries, 1);
    }
    c.end();
}

void ControllerModels::NoteGpuTime(int64_t now_ns) { // AzaharFrame ctrlfront
    Gpu& g = *gpu;
    if (!g.queries) {
        return;
    }
    std::array<uint64_t, 2> t{};
    // The image's fence has signalled, so both are written; never waits.
    if (g.device.getQueryPoolResults(g.queries, 0, 2, sizeof(t), t.data(), sizeof(uint64_t),
                                     vk::QueryResultFlagBits::e64) == vk::Result::eSuccess) {
        const uint64_t ticks = ((t[1] & g.timestamp_mask) - (t[0] & g.timestamp_mask)) &
                               g.timestamp_mask;
        const double ms = static_cast<double>(ticks) * g.timestamp_ns / 1e6;
        if (ms >= 0.0 && ms < 1000.0) {
            g.gpu_sum_ms += ms;
            g.gpu_max_ms = std::max(g.gpu_max_ms, ms);
            g.gpu_images++;
            g.occluder_sum += g.drawn_occluders;
            g.stat_gpu_sum += ms; // AzaharFrame projscreen: the per-second line
            // AzaharFrame projdef: the XR thread's GPU busy line (both paths)
            auto& telemetry = Common::StallTelemetry::Get();
            telemetry.xr_pass_gpu_ns.fetch_add(static_cast<uint64_t>(ms * 1e6),
                                               std::memory_order_relaxed);
            telemetry.xr_pass_gpu_n.fetch_add(1, std::memory_order_relaxed);
            g.stat_gpu_max = std::max(g.stat_gpu_max, ms);
            g.stat_gpu_n++;
        }
    }
    if (g.gpu_log_ns == 0) {
        g.gpu_log_ns = now_ns;
    }
    if (now_ns - g.gpu_log_ns >= kGpuLogNs && g.gpu_images > 0) {
        LOG_INFO(Frontend,
                 "xr: controller models: GPU {:.3f} ms a picture on average, {:.3f} at most, {} "
                 "pictures in {:.0f} s, {:.1f} occluders a picture, {}{}",
                 g.gpu_sum_ms / g.gpu_images, g.gpu_max_ms, g.gpu_images,
                 static_cast<double>(now_ns - g.gpu_log_ns) / 1e9,
                 static_cast<double>(g.occluder_sum) / g.gpu_images,
                 g.screens ? "projection screens (a projection layer with the top screen)"
                 : over_ == ControllersInFront::Off          ? "Off (a projection layer)"
                 : over_ == ControllersInFront::Primary      ? "Primary (eye quads)"
                 : over_ == ControllersInFront::Secondary    ? "Secondary (eye quads)"
                                                             : "Both (eye quads)",
                 // AzaharFrame ctrlglitch
                 !ModelsAsQuads(over_) ? std::string{}
                 : g.canvas_on && g.double_on // AzaharFrame ctrl2
                     ? fmt::format("; on two world-locked canvases, moved {} times ({} handed "
                                   "over)",
                                   g.canvas_moves, g.canvas_switches)
                 : g.canvas_on
                     ? fmt::format("; on a world-locked canvas, moved {} times, {} refreshes "
                                   "also as the projection layer",
                                   g.canvas_moves, g.canvas_projection)
                     : std::string{"; at each image's eye views (AZAHARFRAME_XR_CANVAS=0)"});
        g.canvas_moves = g.canvas_projection = g.canvas_switches = 0;
        g.gpu_sum_ms = g.gpu_max_ms = 0.0;
        g.gpu_images = 0;
        g.occluder_sum = 0;
        g.gpu_log_ns = now_ns;
    }
}

// ---- AzaharFrame kiuguns: the weapon in hand ----

void ControllerModels::UpdateWeapon(int id) {
    Gpu& g = *gpu;
    // An upload done: it goes live; the one before is freed once no image uses it.
    if (g.weapon_uploading && g.device.getFenceStatus(g.weapon_fence) == vk::Result::eSuccess) {
        g.device.resetFences(g.weapon_fence);
        g.device.destroyBuffer(g.weapon_staging);
        g.device.freeMemory(g.weapon_staging_memory);
        g.weapon_staging = nullptr;
        g.weapon_staging_memory = nullptr;
        if (g.weapon_live) {
            g.weapon_retired.push_back(std::move(g.weapon_live));
        }
        g.weapon_live = std::move(g.weapon_uploading);
        LOG_INFO(Frontend,
                 "xr: weapon in hand: {} (a {}), {} parts, {} triangles, {} KB on the GPU{}",
                 g.weapon_live->id, FrameWeapons::ClassName(g.weapon_live->info.cls),
                 g.weapon_live->parts.size(), g.weapon_live->triangles,
                 g.weapon_live->gpu_bytes >> 10,
                 g.weapon_live->pack_textures ? " (textures from the texture pack)" : "");
        // AzaharFrame kiuflash: its flashes (in those numbers).
        const FrameWeapons::FlashInfo& fl = g.weapon_live->info.flash;
        std::size_t cards = 0;
        for (const auto& part : g.weapon_live->parts) {
            cards += part.flash && !part.bullet ? part.components.size() : 0;
        }
        // AzaharFrame fixc: a cannon's: from its mouth, along its barrel.
        LOG_INFO(Frontend,
                 "xr: muzzle flash: {} cards ({} KB on the GPU), {:.0f} cm out of the muzzle{}: "
                 "rapid {}, charged {}{}",
                 cards, g.weapon_live->flash_bytes >> 10,
                 (g.weapon_live->info.cls == FrameWeapons::kCannon ? g.weapon_live->barrel_push
                                                                   : g.weapon_live->flash_push) *
                     100.0f,
                 g.weapon_live->info.cls == FrameWeapons::kCannon ? " along the barrel (the mouth)"
                                                                  : "",
                 fl.rapid.empty() ? "none" : fl.rapid, fl.charged.empty() ? "none" : fl.charged,
                 fl.source >= 0 && fl.source != g.weapon_live->id
                     ? fmt::format(" (weapon {}'s, neutral)", fl.source)
                     : std::string{});
        const FrameWeapons::BulletInfo& bl = g.weapon_live->info.bullets;
        LOG_INFO(Frontend, "xr: projectiles: {} KB on the GPU: rapid {}{}, charged {}{}",
                 g.weapon_live->bullet_bytes >> 10, bl.rapid.empty() ? "none" : bl.rapid,
                 bl.rapid_cards ? " (sprites)" : "", bl.charged.empty() ? "none" : bl.charged,
                 bl.charged_cards ? " (sprites)" : "");
    }
    // A read done: to the GPU (or noted as failed, not tried again until the files change).
    if (weapon_load_state == 2) {
        if (weapon_loader.joinable()) {
            weapon_loader.join();
        }
        WeaponLoad& l = *weapon_load;
        bool ok = l.ok;
        if (ok && !g.weapon_uploading) {
            try {
                UploadWeapon();
            } catch (const std::exception& e) {
                l.error = std::string{"the upload failed: "} + e.what();
                ok = false;
            }
        }
        if (!ok) {
            g.weapon_failed_id = l.id;
            g.weapon_failed_generation = l.generation;
            LOG_WARNING(Frontend, "xr: weapon in hand: {}: {} (the controller is drawn)", l.id,
                        l.error);
        }
        weapon_load.reset();
        weapon_load_state = 0;
    }
    // AzaharFrame kiuarm: Pit's arm while a switch wants it: asked for (made once a boot), and
    // read with the weapon; a weapon read before the arm was made is read again once it is.
    const bool want_arm =
        id >= 0 &&
        (Common::FrameTestSwitches::Value(kArmSwitch).value_or("0") == "1" ||
         Common::FrameTestSwitches::Value(kArmWeaponSwitch).value_or("0") == "1");
    FrameWeapons::State arm_state = FrameWeapons::State::None;
    if (want_arm) {
        FrameWeapons::RequestArm();
        arm_state = FrameWeapons::ArmState();
    }
    const bool arm_made =
        arm_state == FrameWeapons::State::Ready || arm_state == FrameWeapons::State::Failed;
    const bool arm_reread = want_arm && arm_state == FrameWeapons::State::Ready && g.weapon_live &&
                            g.weapon_live->id == id && !g.weapon_live->arm_looked;
    // A read to start: a weapon wanted that is not the one there, once its files are made (only
    // the weapons asked for are: core/frame_weapon_models.h Request(id)).
    if (id < 0 || weapon_load_state != 0 || g.weapon_uploading ||
        (g.weapon_live && g.weapon_live->id == id && !arm_reread) || id == g.weapon_failed_id) {
        return;
    }
    const FrameWeapons::State made = FrameWeapons::WeaponState(id);
    if (made == FrameWeapons::State::None || made == FrameWeapons::State::Working) {
        FrameWeapons::Request(id);
        return;
    }
    if (made == FrameWeapons::State::Failed) {
        g.weapon_failed_id = id;
        LOG_WARNING(Frontend, "xr: weapon in hand: {}: its model could not be made (the "
                              "controller is drawn)",
                    id);
        return;
    }
    const uint32_t generation = FrameWeapons::Generation();
    if (weapon_loader.joinable()) {
        weapon_loader.join();
    }
    weapon_load = std::make_unique<WeaponLoad>();
    weapon_load->id = id;
    weapon_load->generation = generation;
    weapon_load_state = 1;
    const std::string dir = FrameWeapons::WeaponDir(FrameWeapons::CurrentTitle());
    weapon_loader = std::thread([this, dir, want_arm, arm_made] {
        WeaponLoad& l = *weapon_load;
        FrameWeapons::Manifest manifest;
        std::string error;
        if (!FrameWeapons::ReadManifest(dir + "weapons.txt", manifest, error)) {
            l.error = error;
        } else if (const FrameWeapons::Weapon* w = manifest.Find(l.id)) {
            l.info = *w;
            for (const FrameWeapons::Part& part : w->parts) {
                ModelFile file;
                std::string why;
                if (!LoadModelFile(dir + part.file, file, why, kModelFlagWeaponSpace)) {
                    l.error = part.file + ": " + why;
                    break;
                }
                // A texture pack's replacement, read from the pack itself (never copied).
                if (!part.replaced.empty() && (file.flags & kModelFlagFlatSurface)) {
                    std::vector<u8> rgba;
                    u32 w = 0, h = 0;
                    std::string not_read; // AzaharFrame fixc
                    if (FrameWeapons::LoadPackTexture(part.replaced, part.replaced_flip, rgba, w, h,
                                                      false, &not_read)) {
                        file.colour = std::move(rgba);
                        file.tex_width = w;
                        file.tex_height = h;
                        l.pack_textures++;
                    } else {
                        LOG_INFO(Frontend, "xr: weapon in hand: {}: {}; the game's texture is used",
                                 std::filesystem::path(part.replaced).filename().string(),
                                 not_read);
                    }
                }
                // AzaharFrame kiu140w: how see-through it is (one that cannot be read: solid).
                std::optional<SeeFile> see;
                if (!part.see_file.empty()) {
                    see.emplace();
                    if (!LoadSeeFile(dir + part.see_file,
                                     file.vertices.size() / kModelVertexFloats, *see, why)) {
                        LOG_WARNING(Frontend, "xr: weapon in hand: {}: {} (drawn solid)",
                                    part.see_file, why);
                        see.reset();
                    }
                }
                l.see.push_back(std::move(see));
                l.files.push_back(std::move(file));
            }
            l.part_files = l.files.size();
            // AzaharFrame kiuflash: where the flash starts: past what of the weapon is on the
            // ray in front of its muzzle (a cannon's barrel), with the class's own fit (the right
            // hand's: the left is its mirror).
            if (!w->flash.parts.empty() && l.error.empty()) {
                std::vector<FitSide> sides;
                for (const ModelFile& f : l.files) {
                    for (const ModelComponent& comp : f.components) {
                        const FitSide side = comp.name == "R"   ? FitSide::Right
                                             : comp.name == "L" ? FitSide::Left
                                                                : FitSide::Centre;
                        if (std::find(sides.begin(), sides.end(), side) == sides.end()) {
                            sides.push_back(side);
                        }
                    }
                }
                const ::FrameXr::Vis::FitWeapon fw = FitInputs(
                    *w, HoldPickFor(w->cls, Common::FrameTestSwitches::Value(kHoldSwitch)));
                const auto fits = FitWeaponToHand(fw, false, sides);
                const auto at = FitMuzzle(fw, false, sides);
                // AzaharFrame kiuinteg: and from the fist's front, for a class whose shots start
                // there (AimSource::Fist).
                const FitAimStart fist = FitAim(fw, false, sides);
                for (std::size_t i = 0; at && !fits.empty() && i < l.files.size(); i++) {
                    if (i < w->parts.size() && !w->parts[i].glow) {
                        l.flash_push =
                            std::max(l.flash_push, FlashPush(l.files[i].vertices,
                                                             fits[0].transform, *at));
                        if (fist.fist && fist.start) {
                            l.flash_push_fist = std::max(
                                l.flash_push_fist,
                                FlashPush(l.files[i].vertices, fits[0].transform, *fist.start));
                        }
                        // AzaharFrame fixc: a cannon's mouth, out along its barrel.
                        if (fist.barrel && fist.start && fist.axis) {
                            l.barrel_push = std::max(
                                l.barrel_push, BarrelPush(l.files[i].vertices, fits[0].transform,
                                                          *fist.start, *fist.axis));
                        }
                    }
                }
            }
            // AzaharFrame kiuflash: the flash cards (a file that cannot be read: no flash).
            for (const FrameWeapons::FlashPart& part : w->flash.parts) {
                if (!l.error.empty()) {
                    break;
                }
                ModelFile file;
                std::string why;
                if (!LoadModelFile(dir + part.file, file, why, kModelFlagWeaponSpace) ||
                    !(file.flags & kModelFlagFlash)) {
                    LOG_WARNING(Frontend, "xr: muzzle flash: {}: {}", part.file,
                                why.empty() ? "not a flash" : why);
                    continue;
                }
                if (!part.replaced.empty()) {
                    std::vector<u8> rgba;
                    u32 w = 0, h = 0;
                    std::string not_read; // AzaharFrame fixc
                    if (FrameWeapons::LoadPackTexture(part.replaced, part.replaced_flip, rgba, w,
                                                      h, true, &not_read)) {
                        FlashTextureFit(rgba, w, h); // a card needs no more
                        file.colour = std::move(rgba);
                        file.tex_width = w;
                        file.tex_height = h;
                        l.pack_textures++;
                    } else {
                        LOG_INFO(Frontend, "xr: muzzle flash: {}: {}; the game's texture is used",
                                 std::filesystem::path(part.replaced).filename().string(),
                                 not_read);
                    }
                }
                l.files.push_back(std::move(file));
            }
            l.flash_end = l.files.size();
            // AzaharFrame kiuflash: the bullets (one that cannot be read: left out).
            for (const FrameWeapons::FlashPart& part : w->bullets.parts) {
                if (!l.error.empty()) {
                    break;
                }
                ModelFile file;
                std::string why;
                if (!LoadModelFile(dir + part.file, file, why, kModelFlagWeaponSpace) ||
                    !(file.flags & (kModelFlagFlash | kModelFlagBullet))) {
                    LOG_WARNING(Frontend, "xr: projectiles: {}: {}", part.file,
                                why.empty() ? "not a bullet" : why);
                    continue;
                }
                if (!part.replaced.empty()) {
                    std::vector<u8> rgba;
                    u32 w = 0, h = 0;
                    std::string not_read; // AzaharFrame fixc
                    if (FrameWeapons::LoadPackTexture(part.replaced, part.replaced_flip, rgba, w,
                                                      h, true, &not_read)) {
                        FlashTextureFit(rgba, w, h);
                        file.colour = std::move(rgba);
                        file.tex_width = w;
                        file.tex_height = h;
                        l.pack_textures++;
                    } else {
                        LOG_INFO(Frontend, "xr: projectiles: {}: {}; the game's texture is used",
                                 std::filesystem::path(part.replaced).filename().string(),
                                 not_read);
                    }
                }
                l.files.push_back(std::move(file));
            }
            // AzaharFrame kiuarm: Pit's arm, while a switch wants it (one that cannot be read:
            // the controller is drawn).
            if (want_arm && l.error.empty()) {
                l.arm_looked = arm_made;
                if (manifest.arm.known && !manifest.arm.file.empty()) {
                    ModelFile file;
                    std::string why;
                    if (LoadModelFile(dir + manifest.arm.file, file, why, kModelFlagWeaponSpace) &&
                        file.components.size() == 2) {
                        l.arm = manifest.arm;
                        l.arm_file = l.files.size();
                        l.files.push_back(std::move(file));
                    } else {
                        LOG_WARNING(Frontend, "xr: Pit's arm: {}: {} (the controller is drawn)",
                                    manifest.arm.file, why.empty() ? "not an arm" : why);
                    }
                }
            }
            l.ok = l.error.empty() && l.part_files > 0;
        } else {
            l.error = "not among the weapons made";
        }
        weapon_load_state = 2;
    });
}

void ControllerModels::UploadWeapon() {
    Gpu& g = *gpu;
    WeaponLoad& l = *weapon_load;
    auto w = std::make_unique<Gpu::Weapon>();
    w->id = l.id;
    w->generation = l.generation;
    w->info = l.info;
    w->pack_textures = l.pack_textures;
    w->flash_push = l.flash_push; // AzaharFrame kiuflash
    w->flash_push_fist = l.flash_push_fist; // AzaharFrame kiuinteg
    w->barrel_push = l.barrel_push;         // AzaharFrame fixc
    w->arm = l.arm;                         // AzaharFrame kiuarm
    w->arm_looked = l.arm_looked;
    vk::DeviceSize total = 0;
    for (const ModelFile& m : l.files) {
        total += m.vertices.size() * 4 + m.indices.size() * 4 + m.colour.size() + m.surface.size();
    }
    for (std::size_t i = 0; i < l.see.size() && i < l.files.size(); i++) { // AzaharFrame kiu140w
        if (l.see[i]) {
            total += l.files[i].vertices.size() * 4 + l.see[i]->image.size();
        }
    }
    g.weapon_staging = g.Buffer(total, vk::BufferUsageFlagBits::eTransferSrc,
                                vk::MemoryPropertyFlagBits::eHostVisible |
                                    vk::MemoryPropertyFlagBits::eHostCoherent,
                                &g.weapon_staging_memory);
    auto* map = static_cast<uint8_t*>(g.device.mapMemory(g.weapon_staging_memory, 0, total));
    vk::DeviceSize at = 0;
    const auto put = [&](const void* data, std::size_t size) {
        std::memcpy(map + at, data, size);
        const vk::DeviceSize offset = at;
        at += size;
        return offset;
    };
    vk::CommandBuffer& u = g.weapon_cmd;
    try {
    u.reset();
    u.begin({.flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    g.staging_for_upload = g.weapon_staging;
    const auto local = vk::MemoryPropertyFlagBits::eDeviceLocal;
    for (std::size_t i = 0; i < l.files.size(); i++) {
        const ModelFile& m = l.files[i];
        Gpu::WeaponPart part;
        vk::DeviceMemory memory;
        part.vertices = g.Buffer(m.vertices.size() * 4,
                                 vk::BufferUsageFlagBits::eVertexBuffer |
                                     vk::BufferUsageFlagBits::eTransferDst,
                                 local, &memory);
        w->buffers.emplace_back(part.vertices, memory);
        part.indices = g.Buffer(m.indices.size() * 4,
                                vk::BufferUsageFlagBits::eIndexBuffer |
                                    vk::BufferUsageFlagBits::eTransferDst,
                                local, &memory);
        w->buffers.emplace_back(part.indices, memory);
        const auto voff = put(m.vertices.data(), m.vertices.size() * 4);
        const auto ioff = put(m.indices.data(), m.indices.size() * 4);
        u.copyBuffer(g.weapon_staging, part.vertices, vk::BufferCopy{voff, 0, m.vertices.size() * 4});
        u.copyBuffer(g.weapon_staging, part.indices, vk::BufferCopy{ioff, 0, m.indices.size() * 4});
        const vk::ImageView colour =
            g.UploadImage(u, put(m.colour.data(), m.colour.size()), m.tex_width, m.tex_height,
                          vk::Format::eR8G8B8A8Srgb, &w->images, &w->views);
        const vk::ImageView surface =
            g.UploadImage(u, put(m.surface.data(), m.surface.size()), m.SurfaceWidth(),
                          m.SurfaceHeight(), vk::Format::eR8G8B8A8Unorm, &w->images, &w->views);
        // The texture's own wrap modes (77 of the 108 weapons repeat their UVs).
        const auto sampler_for = [&g](uint32_t wrap_u, uint32_t wrap_v) {
        vk::Sampler& sampler = g.weapon_samplers[wrap_u | wrap_v << 4];
        if (!sampler) {
            const auto mode = [](uint32_t pica) {
                switch (pica) {
                case 2:
                    return vk::SamplerAddressMode::eRepeat;
                case 3:
                    return vk::SamplerAddressMode::eMirroredRepeat;
                default:
                    return vk::SamplerAddressMode::eClampToEdge;
                }
            };
            sampler = g.device.createSampler({
                .magFilter = vk::Filter::eLinear,
                .minFilter = vk::Filter::eLinear,
                .mipmapMode = vk::SamplerMipmapMode::eLinear,
                .addressModeU = mode(wrap_u),
                .addressModeV = mode(wrap_v),
                .addressModeW = vk::SamplerAddressMode::eClampToEdge,
                .maxLod = VK_LOD_CLAMP_NONE,
            });
        }
        return sampler;
        };
        const vk::Sampler sampler = sampler_for(ModelWrapU(m.flags), ModelWrapV(m.flags));
        const auto set_of = [&](vk::Sampler second_sampler, vk::ImageView second) {
            const vk::DescriptorSet set = g.device.allocateDescriptorSets(
                {.descriptorPool = g.weapon_pool, .descriptorSetCount = 1, .pSetLayouts = &g.set_layout})[0];
            w->sets.push_back(set);
            const std::array<vk::DescriptorImageInfo, 2> infos{{
                {sampler, colour, vk::ImageLayout::eShaderReadOnlyOptimal},
                {second_sampler, second, vk::ImageLayout::eShaderReadOnlyOptimal},
            }};
            const std::array<vk::WriteDescriptorSet, 2> writes{{
                {.dstSet = set,
                 .dstBinding = 0,
                 .descriptorCount = 1,
                 .descriptorType = vk::DescriptorType::eCombinedImageSampler,
                 .pImageInfo = &infos[0]},
                {.dstSet = set,
                 .dstBinding = 1,
                 .descriptorCount = 1,
                 .descriptorType = vk::DescriptorType::eCombinedImageSampler,
                 .pImageInfo = &infos[1]},
            }};
            g.device.updateDescriptorSets(writes, {});
            return set;
        };
        part.set = set_of(sampler, surface);
        // AzaharFrame kiu140w: its see-through draw's vertices and image.
        if (i < l.see.size() && l.see[i]) {
            const SeeFile& see = *l.see[i];
            const std::vector<float> verts = SeeVertices(m.vertices, see);
            part.see_vertices = g.Buffer(verts.size() * 4,
                                         vk::BufferUsageFlagBits::eVertexBuffer |
                                             vk::BufferUsageFlagBits::eTransferDst,
                                         local, &memory);
            w->buffers.emplace_back(part.see_vertices, memory);
            u.copyBuffer(g.weapon_staging, part.see_vertices,
                         vk::BufferCopy{put(verts.data(), verts.size() * 4), 0, verts.size() * 4});
            const vk::ImageView image =
                g.UploadImage(u, put(see.image.data(), see.image.size()), see.width, see.height,
                              vk::Format::eR8G8B8A8Unorm, &w->images, &w->views);
            part.see_set = set_of(sampler_for(see.wrap_u, see.wrap_v), image);
            part.see = see.kind;
            part.see_kind = SeePartKind(see);
            part.see_unlit = see.unlit;
            part.see_slides = see.slides;
            part.see_reference = see.reference;
            w->gpu_bytes += verts.size() * 4 + see.image.size() * 4 / 3;
        }
        part.components = m.components;
        part.glow = i < l.part_files && i < l.info.parts.size() && l.info.parts[i].glow;
        if (i < l.part_files && i < l.info.parts.size()) { // AzaharFrame kiumodels
            part.uv = l.info.parts[i].uv;
        }
        const uint64_t bytes = m.vertices.size() * 4 + m.indices.size() * 4 +
                               (m.colour.size() + m.surface.size()) * 4 / 3; // with the mips
        if (i == l.arm_file) { // AzaharFrame kiuarm: Pit's arm
            part.arm = true;
            w->arm_part = static_cast<int>(i);
        } else if (i >= l.part_files) { // AzaharFrame kiuflash: a flash's cards, or a bullet
            part.flash = (m.flags & kModelFlagFlash) != 0;
            part.bullet = i >= l.flash_end;
            for (const ModelComponent& comp : m.components) {
                part.card_size.push_back(
                    FlashCardSize(m.vertices, m.indices, comp.first_index, comp.index_count));
            }
            (part.bullet ? w->bullet_bytes : w->flash_bytes) += bytes;
        }
        w->triangles += static_cast<uint32_t>(m.indices.size() / 3);
        w->gpu_bytes += bytes;
        w->parts.push_back(std::move(part));
    }
    const vk::MemoryBarrier to_draws{
        .srcAccessMask = vk::AccessFlagBits::eTransferWrite,
        .dstAccessMask = vk::AccessFlagBits::eVertexAttributeRead | vk::AccessFlagBits::eIndexRead,
    };
    u.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eVertexInput,
                      {}, to_draws, {}, {});
    u.end();
    g.device.unmapMemory(g.weapon_staging_memory);
    map = nullptr;
    const vk::SubmitInfo submit{.commandBufferCount = 1, .pCommandBuffers = &u};
    g.queue_lock->With([&] {
        g.queue.submit(submit, g.weapon_fence);
        return 0;
    });
    } catch (...) {
        // Nothing was submitted: what was made goes.
        g.FreeWeapon(*w);
        if (map) {
            g.device.unmapMemory(g.weapon_staging_memory);
        }
        g.device.destroyBuffer(g.weapon_staging);
        g.device.freeMemory(g.weapon_staging_memory);
        g.weapon_staging = nullptr;
        g.weapon_staging_memory = nullptr;
        throw;
    }
    g.weapon_uploading = std::move(w);
}

} // namespace FrameXr::Vis
