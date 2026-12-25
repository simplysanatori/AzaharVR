// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_cores/ds_gl/ds_gl_sprites.h"

#include <array>
#include <string_view>
#include <utility>

namespace DsGl {

namespace {

struct Change {
    std::string_view from;
    std::string_view to;
};

/// All of them, each of which is there once, or none.
template <std::size_t N>
bool Apply(std::string& source, const std::array<Change, N>& changes) {
    std::string changed = source;
    for (const Change& change : changes) {
        const std::size_t at = changed.find(change.from);
        if (at == std::string::npos ||
            changed.find(change.from, at + change.from.size()) != std::string::npos) {
            return false;
        }
        changed.replace(at, change.from.size(), change.to);
    }
    source = std::move(changed);
    return true;
}

// A cell is 64x64 and drawn 1:1, 16 in a row.
constexpr std::array kAtlas{
    Change{"flat in int fSpriteIndex;\nsmooth in vec2 fTexcoord;\n", ""},
    Change{"    oColor = GetSpritePixel(fSpriteIndex, ivec2(fTexcoord));\n",
           R"(    ivec2 at = ivec2(gl_FragCoord.xy);
    oColor = GetSpritePixel(((at.y >> 6) << 4) + (at.x >> 6), at & 63);
)"},
};

// melonDS writes Flip as 0 or 1 (GPU2D_OpenGL.h), so it is read as that: as bools, making numbers of
// them is a choice by bool again, and one blended half and half gives the sprite's centre. The two
// shaders' block has to be the same.
constexpr Change kFlip{"    bvec2 Flip;\n", "    ivec2 Flip;\n"};

constexpr std::array kDrawVertex{
    kFlip,
    Change{"smooth out vec2 fPosition;\nsmooth out vec2 fTexcoord;\n", ""},
    Change{"    vec2 sprsize = vec2(uOAM[vSpriteIndex].BoundSize);\n", ""},
    Change{"    fPosition = vPosition;\n", ""},
    Change{R"(
    if (uOAM[vSpriteIndex].Rotscale == -1)
    {
        vec2 tmp = vec2(vTexcoord) * sprsize;
        fTexcoord = mix(tmp, (sprsize - tmp), uOAM[vSpriteIndex].Flip);
    }
    else
        fTexcoord = (vec2(vTexcoord) * sprsize) - (sprsize / 2);
)",
           ""},
};

// `turned`: 1 for a rotated and scaled sprite (Rotscale 0 to 31), 0 for another (-1).
// A sprite over the bottom edge is drawn at the top too, 256 lines up: Position is of one of them.
constexpr std::array kDraw{
    kFlip,
    Change{"smooth in vec2 fPosition;\nsmooth in vec2 fTexcoord;\n",
           "uniform float dsgl_Scale;\n"},
    Change{"    vec2 coord = fTexcoord;\n",
           R"(    vec2 dsgl_position = gl_FragCoord.xy / dsgl_Scale;
    int rotscale_index = uOAM[fSpriteIndex].Rotscale;
    float turned = float(clamp(rotscale_index + 1, 0, 1));
    vec2 bound = vec2(uOAM[fSpriteIndex].BoundSize);
    vec2 flip = vec2(uOAM[fSpriteIndex].Flip);
    vec2 coord = dsgl_position - vec2(uOAM[fSpriteIndex].Position);
    coord.y = mod(coord.y, 256.0);
    coord += (1.0 - turned) * flip * (bound - 2.0 * coord) - turned * bound * 0.5;
)"},
    Change{"int(fPosition.y)", "int(dsgl_position.y)"},
    Change{R"(        float ymin = 0;
        if (uOAM[fSpriteIndex].Rotscale != -1)
            ymin = -float(uOAM[fSpriteIndex].Size.y) / 2.0;
)",
           "        float ymin = turned * -float(uOAM[fSpriteIndex].Size.y) / 2.0;\n"},
    Change{R"(    if (uOAM[fSpriteIndex].Rotscale != -1)
    {
        // rotscale sprite
        // fTexcoord is based on the sprite center

        vec2 sprsize = vec2(uOAM[fSpriteIndex].Size);
        vec4 rotscale = vec4(uRotscale[uOAM[fSpriteIndex].Rotscale]) / 256;
        mat2 rsmatrix = mat2(rotscale.xy, rotscale.zw);
        coord = (coord * rsmatrix) + (sprsize / 2);
        if (any(lessThan(coord, vec2(0)))) discard;
        if (any(greaterThanEqual(coord, sprsize))) discard;
    }
)",
           R"(    vec2 sprsize = vec2(uOAM[fSpriteIndex].Size);
    vec4 rotscale = mix(vec4(1.0, 0.0, 0.0, 1.0),
                        vec4(uRotscale[clamp(rotscale_index, 0, 31)]) / 256.0, turned);
    coord = vec2(dot(coord, rotscale.xy), dot(coord, rotscale.zw)) + turned * sprsize * 0.5;
    if (any(lessThan(coord, vec2(0)))) discard;
    if (any(greaterThanEqual(coord, sprsize))) discard;
)"},
};

} // namespace

bool PositionSpriteAtlas(std::string& fragment) {
    return Apply(fragment, kAtlas);
}

bool PositionSprites(std::string& vertex, std::string& fragment) {
    std::string changed = fragment;
    if (!Apply(changed, kDraw) || !Apply(vertex, kDrawVertex)) {
        return false;
    }
    fragment = std::move(changed);
    return true;
}

} // namespace DsGl
