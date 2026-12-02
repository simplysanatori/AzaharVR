// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include "common/common_types.h"

/// AzaharVR: the sky kept in Angel's Aim's First Person. Kid Icarus: Uprising leaves its sky dome
/// out for about ten frames where an air battle's section changes (Chapter 1: the canyon, the
/// grass before the city), with its own camera too. The flat game never clears its colour, so the
/// last frame's sky stays there; Angel's Aim clears what nothing draws (kiu_clear.h), which was
/// black. With this on, each eye's last sky draw, and the sky's layers after it (LayerCandidate), are
/// kept and drawn first in a picture without one (Candidate, LooksLikeSky, Ages; vk_kiu_sky.h), for
/// up to Ages::kExpirePictures pictures. The
/// clear under it is the sky's colour: the average of a picture just after its sky was drawn
/// (sampled on the GPU now and then, read back once done, never waited for), held while the sky
/// is missing, dropped after Hold::kExpirePictures pictures without one; it shows where the kept sky
/// cannot be drawn (its pipeline not built for this picture) or has expired.
namespace VideoCore::KiuSky {

/// Set by frame_xr/kiu_hooks.cpp: First Person, unless AZAHARFRAME_KIU_KEEP_SKY=0.
inline std::atomic<bool> g_on{false};

/// The switch's value (null: not set) in First Person or not.
inline bool Wanted(bool first_person, const char* text) {
    return first_person && !(text && text[0] == '0' && text[1] == '\0');
}

/// A test aid: AZAHARFRAME_KIU_KEEP_SKY=<RRGGBB> clears to that colour instead (0xFF000000 | RGB
/// as RGBA bytes' order R, G, B), to see where the clear shows at all. 0: not a colour.
inline u32 TestColour(const char* text) {
    if (!text) {
        return 0;
    }
    u32 v = 0;
    for (int i = 0; i < 6; ++i) {
        const char c = text[i];
        const int d = c >= '0' && c <= '9'   ? c - '0'
                      : c >= 'a' && c <= 'f' ? c - 'a' + 10
                      : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                             : -1;
        if (d < 0) {
            return 0;
        }
        v = v * 16 + static_cast<u32>(d);
    }
    return text[6] == '\0' ? 0xFF000000u | v : 0;
}
inline std::atomic<u32> g_test_colour{0};

/// What may be a sky: a draw through the world's camera, textured, opaque, writing depth, with a
/// mesh (Chapter 1's three domes: 1440 indices each, 1846CF80, 1846E480, 18538400 in the European
/// game). Whether it is one is its shape's (Shape, LooksLikeSky).
inline bool Candidate(bool world, u32 indices, bool textured, bool opaque, bool depth_write) {
    return world && indices >= 36 && textured && opaque && depth_write;
}

/// A later draw of a picture that began with its sky that may be one of the sky's layers (Chapter
/// 1's clouds: 1846CF80, 1056 indices, blended over the dome after the scenery, left out with it;
/// reports/105 run Q2): through the world's camera, textured, depth tested, any blend. Whether it
/// is one is its shape's, as the sky's.
inline bool LayerCandidate(bool world, u32 indices, bool textured, bool depth_test) {
    return world && indices >= 36 && indices <= 4096 && textured && depth_test;
}

/// The draws already shaped as layers or not, by mesh (texture, vertices, indices' address), so
/// each is shaped once.
class Seen {
public:
    static constexpr u32 kSize = 128;
    static u64 Key(u32 texture, u32 indices, u32 vertices_at, u32 indices_at) {
        u64 k = (static_cast<u64>(texture) << 32) ^ indices;
        k ^= (static_cast<u64>(vertices_at) << 17) ^ (static_cast<u64>(indices_at) << 3);
        return k | 1; // never 0 (an empty entry)
    }
    /// The verdict noted for `key`: 1 a layer, 0 not, -1 not shaped yet.
    int Find(u64 key) const {
        for (const Entry& e : entries) {
            if (e.key == key) {
                return e.layer ? 1 : 0;
            }
        }
        return -1;
    }
    void Note(u64 key, bool layer) {
        entries[next] = {key, layer};
        next = (next + 1) % kSize;
    }
    void Reset() {
        *this = Seen{};
    }

private:
    struct Entry {
        u64 key = 0;
        bool layer = false;
    };
    std::array<Entry, kSize> entries{};
    u32 next = 0;
};

/// A 4x4 matrix's inverse (rows), false if it has none.
inline bool Invert(const float m[4][4], float out[4][4]) {
    float a[4][8];
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            a[i][j] = m[i][j];
            a[i][j + 4] = i == j ? 1.0f : 0.0f;
        }
    }
    for (int c = 0; c < 4; ++c) {
        int pivot = c;
        for (int r = c + 1; r < 4; ++r) {
            if (std::fabs(a[r][c]) > std::fabs(a[pivot][c])) {
                pivot = r;
            }
        }
        if (std::fabs(a[pivot][c]) < 1e-12f) {
            return false;
        }
        if (pivot != c) {
            for (int j = 0; j < 8; ++j) {
                std::swap(a[c][j], a[pivot][j]);
            }
        }
        const float d = a[c][c];
        for (int j = 0; j < 8; ++j) {
            a[c][j] /= d;
        }
        for (int r = 0; r < 4; ++r) {
            if (r != c && a[r][c] != 0.0f) {
                const float k = a[r][c];
                for (int j = 0; j < 8; ++j) {
                    a[r][j] -= k * a[c][j];
                }
            }
        }
    }
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            out[i][j] = a[i][j + 4];
        }
    }
    return true;
}

/// A draw's shape round the game's eye, from some of its vertices shaded on the CPU: their places
/// in the game camera's view (x right, y up, -z ahead; the eye at 0), out of their clip positions
/// through the inverse of the draw's projection.
struct Shape {
    u32 n = 0;
    float near = 0.0f;   ///< the nearest vertex's distance
    float far = 0.0f;    ///< the farthest's
    float behind = 0.0f; ///< the share behind the eye (z > 0)
    float gap = 360.0f;  ///< the widest turn round the eye (yaw, degrees) with no vertex in it
};

inline Shape ShapeOf(const float projection[4][4], const std::array<float, 4>* clip, u32 count) {
    Shape s;
    float inv[4][4];
    if (count == 0 || !Invert(projection, inv)) {
        return s;
    }
    std::array<float, 64> yaw{};
    u32 behind = 0;
    for (u32 k = 0; k < count && s.n < yaw.size(); ++k) {
        float v[4];
        for (int i = 0; i < 4; ++i) {
            v[i] = inv[i][0] * clip[k][0] + inv[i][1] * clip[k][1] + inv[i][2] * clip[k][2] +
                   inv[i][3] * clip[k][3];
        }
        if (std::fabs(v[3]) < 1e-12f) {
            continue;
        }
        const float x = v[0] / v[3], y = v[1] / v[3], z = v[2] / v[3];
        const float d = std::sqrt(x * x + y * y + z * z);
        if (!std::isfinite(d)) {
            continue;
        }
        s.near = s.n == 0 ? d : std::min(s.near, d);
        s.far = std::max(s.far, d);
        behind += z > 0.0f ? 1 : 0;
        yaw[s.n++] = std::atan2(x, -z) * (180.0f / 3.14159265f);
    }
    if (s.n == 0) {
        return s;
    }
    s.behind = static_cast<float>(behind) / static_cast<float>(s.n);
    std::sort(yaw.begin(), yaw.begin() + s.n);
    float widest = 360.0f - (yaw[s.n - 1] - yaw[0]);
    for (u32 k = 1; k < s.n; ++k) {
        widest = std::max(widest, yaw[k] - yaw[k - 1]);
    }
    s.gap = widest;
    return s;
}

/// Whether a candidate's shape is a sky's: all of it far (at least kFarNear times the projection's
/// near distance away), round the eye (no turn of more than kMostGap degrees without it).
constexpr float kFarNear = 200.0f;
constexpr float kMostGap = 120.0f;
constexpr u32 kSamples = 32; ///< vertices shaded on the CPU to tell
inline bool LooksLikeSky(const Shape& s, float near) {
    return s.n >= 8 && near > 0.0f && s.near >= kFarNear * near && s.gap <= kMostGap;
}

/// The projection's near distance from its rows (clip z = a z + b w, clip w = -z: z_ndc 0 at
/// -b / (a - 1)... any of the forms with w = -z), 0 if not a perspective one.
inline float NearOf(const float p[4][4]) {
    // Where the clip z is 0 (Pica: the near plane at z_ndc 0) on the axis.
    if (p[3][2] == 0.0f || p[2][2] == 0.0f) {
        return 0.0f;
    }
    const float z = -p[2][3] / p[2][2]; // a z + b = 0
    return z < 0.0f ? -z : 0.0f;
}

/// At a picture's first draw through the world's camera: keep it if it is the sky, else draw the
/// one kept for this eye first if it is fresh.
enum class Step { None, Keep, Replay };
inline Step Decide(bool sky, bool kept_fresh) {
    return sky ? Step::Keep : kept_fresh ? Step::Replay : Step::None;
}

/// The kept sky's age, per eye (the colour buffer its pictures go into), in that eye's pictures.
class Ages {
public:
    static constexpr u32 kSlots = 4;
    static constexpr u32 kExpirePictures = 60; ///< about 2 s of one eye's pictures at 30 FPS

    /// A picture going into `colour` begins with a draw of the world: its slot (an unused one or
    /// the stalest taken over, its sky dropped).
    u32 Begin(u32 colour) {
        u32 slot = kSlots;
        for (u32 i = 0; i < kSlots; ++i) {
            if (used[i] && colours[i] == colour) {
                slot = i;
                break;
            }
        }
        if (slot == kSlots) {
            slot = 0;
            for (u32 i = 0; i < kSlots; ++i) {
                if (!used[i]) {
                    slot = i;
                    break;
                }
                if (last[i] < last[slot]) {
                    slot = i;
                }
            }
            used[slot] = true;
            colours[slot] = colour;
            kept[slot] = false;
            since[slot] = 0;
        } else if (since[slot] < UINT32_MAX) {
            ++since[slot];
        }
        last[slot] = ++serial;
        return slot;
    }
    /// The slot's picture began with the sky: kept.
    void Kept(u32 slot) {
        kept[slot] = true;
        since[slot] = 0;
    }
    /// A sky kept, not older than kExpirePictures of the eye's pictures.
    bool Fresh(u32 slot) const {
        return kept[slot] && since[slot] <= kExpirePictures;
    }
    u32 Since(u32 slot) const {
        return since[slot];
    }
    bool AnyKept() const {
        for (u32 i = 0; i < kSlots; ++i) {
            if (kept[i]) {
                return true;
            }
        }
        return false;
    }
    void Reset() {
        *this = Ages{};
    }

private:
    std::array<u32, kSlots> colours{};
    std::array<u32, kSlots> since{};
    std::array<u32, kSlots> last{};
    std::array<bool, kSlots> used{};
    std::array<bool, kSlots> kept{};
    u32 serial = 0;
};

/// The kept draw's camera made this picture's: the rows from first to first + count - 1 (the
/// projection and the view, as patched for this eye's pose) taken from the draw now.
inline void SpliceRows(float (*kept)[4], const float (*now)[4], int first, int count) {
    for (int r = first; r < first + count; ++r) {
        for (int c = 0; c < 4; ++c) {
            kept[r][c] = now[r][c];
        }
    }
}

/// The colour held for the clear. One for both eyes; the render thread's only.
class Hold {
public:
    static constexpr u32 kExpirePictures = 120; ///< about 2 s of both eyes' pictures at 30 FPS
    static constexpr s64 kSampleNs = 250'000'000;

    /// A picture is cleared: the colour (RGBA, 0 to 1), black while none is held.
    std::array<float, 4> ClearColour() {
        if (since_sky < kExpirePictures) {
            ++since_sky;
        } else {
            held = false;
        }
        return held ? colour : std::array<float, 4>{};
    }
    /// A sky draw went into the picture.
    void SkyDrawn() {
        since_sky = 0;
    }
    /// Whether to sample now (at most every kSampleNs); taken if so.
    bool SampleDue(s64 now_ns) {
        if (sampled_ns != 0 && now_ns - sampled_ns < kSampleNs && now_ns >= sampled_ns) {
            return false;
        }
        sampled_ns = now_ns;
        return true;
    }
    /// A sample read back (RGBA8).
    void Sampled(const std::array<u8, 4>& rgba) {
        for (std::size_t i = 0; i < 4; ++i) {
            colour[i] = static_cast<float>(rgba[i]) / 255.0f;
        }
        held = since_sky < kExpirePictures;
    }
    bool Held() const {
        return held;
    }
    void Reset() {
        *this = Hold{};
    }

private:
    std::array<float, 4> colour{};
    bool held = false;
    u32 since_sky = kExpirePictures;
    s64 sampled_ns = 0;
};

} // namespace VideoCore::KiuSky
