// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Next-gen 3D: the sky in True 3D (vr_synthetic_3d = 2). A game may draw its sky as a small dome
// round the camera, first and without the depth test (Dragon Quest XI): its own depth is a few
// steps from the eye, so the right eye's shift by depth put it nearer than everything in front of
// it. Such a draw takes the far plane's shift instead.
//
// Which draws: without the depth test, in a picture whose depth nothing has used yet, when one of
// the last two pictures in that depth buffer had a world drawn with depth (both screens may be
// drawn in turn into the same buffers). A picture starts at the clear after the last one was sent
// to the screen: a depth clear halfway, before a HUD of models, starts none. Flat pieces (w = 1)
// keep their place in the shader (EyeShift), so a HUD drawn first stays.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace VideoCore::SkyDraw {

/// Vertices drawn with depth that make a world (as TrueStereo::KeepDepth's), quads left out.
inline constexpr std::uint32_t kWorldVertices = 12;
inline constexpr std::uint32_t kQuadVertices = 6;

/// AZAHARVR_TRUE3D_SKY=0 turns the rule off.
constexpr bool Wanted(const char* env) {
    return !env || std::string_view{env} != "0";
}

/// What the pictures in each depth buffer had, by its address.
class Pictures {
public:
    /// The picture drawn at `color` goes to the screen (a display transfer).
    void Sent(std::uint32_t color) {
        for (Buffer& b : buffers) {
            b.sent |= b.addr != 0 && b.color == color;
        }
    }

    /// The game cleared [start, end): a new picture in every depth buffer that begins there.
    void Cleared(std::uint32_t start, std::uint32_t end) {
        for (Buffer& b : buffers) {
            if (b.addr != 0 && b.addr >= start && b.addr < end && b.sent) {
                b.before = b.last;
                b.last = b.vertices >= kWorldVertices;
                b.vertices = 0;
                b.sent = false;
            }
        }
    }

    /// A draw into the picture at `color` with depth buffer `addr`. True when it is the sky.
    bool Draw(std::uint32_t color, std::uint32_t addr, bool depth_test, std::uint32_t vertices) {
        if (addr == 0) {
            return false;
        }
        Buffer& b = Find(addr);
        b.color = color;
        if (!depth_test) {
            return b.vertices == 0 && (b.last || b.before);
        }
        // A quad with depth is not a world yet, but the picture has begun
        b.vertices += vertices > kQuadVertices ? vertices : 1;
        return false;
    }

private:
    struct Buffer {
        std::uint32_t addr = 0;
        std::uint32_t vertices = 0;        ///< drawn with depth since the clear
        std::uint32_t color = 0;           ///< the last draw's colour buffer
        bool sent = false;                 ///< shown since the clear
        bool last = false, before = false; ///< the last two pictures had a world
    };

    Buffer& Find(std::uint32_t addr) {
        for (Buffer& b : buffers) {
            if (b.addr == addr) {
                return b;
            }
        }
        Buffer& b = buffers[next];
        next = (next + 1) % buffers.size();
        b = {.addr = addr};
        return b;
    }

    std::array<Buffer, 8> buffers{};
    std::size_t next = 0;
};

} // namespace VideoCore::SkyDraw
