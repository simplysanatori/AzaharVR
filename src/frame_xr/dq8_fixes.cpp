// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_xr/dq8_fixes.h"

#include <bit>
#include <cstring>

#include <fmt/format.h>

namespace FrameXr::Dq8 {

namespace {

using Sm3dl::BranchTarget;
using Sm3dl::EncodeBl;
using Sm3dl::FindAll;
using Sm3dl::IsBl;
using Sm3dl::Pattern;

constexpr uint32_t kAnyBranch = 0;

Pattern MakePattern(std::initializer_list<uint32_t> words) {
    Pattern p;
    for (const uint32_t w : words) {
        p.words.push_back(w);
        p.branch.push_back(w == kAnyBranch);
    }
    return p;
}

// The end of the scene update: if (scene->cull_camera) tail-call the frustum builder with
// (scene + 8, cull_camera); its seventh word is the "b".
const Pattern& CallPattern() {
    static const Pattern p = MakePattern({0xe5950004, 0xe5901054, 0xe3510000, 0x0a000002,
                                          0xe8bd4070, 0xe2800008, kAnyBranch, 0xe8bd8070});
    return p;
}
// The frustum builder's entry ("ldr r0, [r0, #4]", then the builder): the view's inverse, the
// near and far, the eight corners and the six planes.
const Pattern& BuilderPattern() {
    static const Pattern p = MakePattern(
        {0xe5900004, 0xe1a00000, 0xe92d47f0, 0xe1a04001, 0xe1a06000, 0xe2811f52, 0xed2d8b02,
         0xe24dd0a0, 0xe28d0060, kAnyBranch, 0xe28650e8, 0xe2847f6a, 0xe1a00004, kAnyBranch,
         0xeeb08a40, 0xe1a00004, kAnyBranch});
    return p;
}

// Europe 1.0's spots (HomeLayout).
constexpr uint32_t kHomeCall = 0x10e5c4;
constexpr uint32_t kHomeBuilder = 0x1241dc;
constexpr uint32_t kHomeCave = 0x53bf00;

uint32_t FloatBits(float f) {
    return std::bit_cast<uint32_t>(f);
}

std::string Hex(uint32_t v) {
    return fmt::format("{:#x}", v);
}

} // namespace

bool IsTitle(uint64_t title) {
    return title == kEurTitle || title == kUsaTitle;
}

uint32_t EncodeB(uint32_t from, uint32_t to) {
    const int32_t off = static_cast<int32_t>(to - (from + 8)) >> 2;
    return 0xEA000000u | (static_cast<uint32_t>(off) & 0x00FFFFFFu);
}

bool IsB(uint32_t w) {
    return (w & 0xFF000000u) == 0xEA000000u;
}

std::array<uint32_t, kStubWords> CullStub(uint32_t at, uint32_t builder) {
    // push {r4-r6,lr}; sub sp,sp,#0x268 (the camera's copy, +0x148 to +0x264);
    // mov r4,r0; mov r5,r1; adr r12,block; vldr s8,[r12,#36] (a); vldr s9,[r12,#40] (b);
    // add r2,r5,#0x1a8; add r3,sp,#0x1a8; vldmia r2!,{s0-s7}; s0-s3 *= a; s4-s7 *= b;
    // vstmia r3!,{s0-s7}; vldmia r2,{s0-s7}; vstmia r3,{s0-s7} (rows 2, 3 as they are);
    // ldr r2,[r5,#0x260]; str r2,[sp,#0x260] (the near and far's owner);
    // add r1,r5,#0x148; vldmia r1,{s4-s15} (V); add r2,sp,#0x148; mov r3,#3
    // 1: vldmia r12!,{s0-s2} (R's row i); for each column j of V:
    //    s3 = s0*V[0][j] + s1*V[1][j] + s2*V[2][j] (vmul, vmla x2); vstmia r2!,{s3};
    //    subs r3,r3,#1; bne 1b
    // mov r0,r4; mov r1,sp; bl builder; add sp,sp,#0x268; pop {r4-r6,pc}; block: 11 floats
    return {0xe92d4070, 0xe24ddf9a, 0xe1a04000, 0xe1a05001, 0xe28fc0b4, 0xed9c4a09, 0xeddc4a0a,
            0xe2852f6a, 0xe28d3f6a, 0xecb20a08, 0xee200a04, 0xee600a84, 0xee211a04, 0xee611a84,
            0xee222a24, 0xee622aa4, 0xee233a24, 0xee633aa4, 0xeca30a08, 0xec920a08, 0xec830a08,
            0xe5952260, 0xe58d2260, 0xe2851f52, 0xec912a0c, 0xe28d2f52, 0xe3a03003, 0xecbc0a03,
            0xee601a02, 0xee401a84, 0xee411a06, 0xece21a01, 0xee601a22, 0xee401aa4, 0xee411a26,
            0xece21a01, 0xee601a03, 0xee401a85, 0xee411a07, 0xece21a01, 0xee601a23, 0xee401aa5,
            0xee411a27, 0xece21a01, 0xe2533001, 0x1affffec, 0xe1a00004, 0xe1a0100d,
            EncodeBl(at + kStubCallIndex * 4, builder), 0xe28ddf9a, 0xe8bd8070};
}

static_assert(kStubWords * 4 == kBlockOffset, "the block right after the stub");
static_assert(kBlockOffset + kBlockWords * 4 <= kCaveBytes, "the block in its room");

std::array<float, kBlockWords> Block(const CullTurn::View& v) {
    std::array<float, kBlockWords> b{};
    for (std::size_t i = 0; i < 9; i++) {
        b[i] = v.turn[i];
    }
    b[9] = 1.0f / (v.factor_y > 1.0f ? v.factor_y : 1.0f);
    b[10] = 1.0f / (v.factor_x > 1.0f ? v.factor_x : 1.0f);
    return b;
}

CullCamera StubCamera(const std::array<float, 12>& view, const std::array<float, 16>& projection,
                      const std::array<float, kBlockWords>& block) {
    CullCamera c;
    CullTurn::Turn r{};
    for (std::size_t i = 0; i < 9; i++) {
        r[i] = block[i];
    }
    c.view = CullTurn::TurnedView(view, r);
    c.projection = projection;
    for (std::size_t j = 0; j < 4; j++) {
        c.projection[j] = projection[j] * block[9];
        c.projection[4 + j] = projection[4 + j] * block[10];
    }
    return c;
}

Spots Locate(const Code& code, uint32_t segment_end) {
    Spots s;
    const uint32_t cave = segment_end - kCaveBytes;
    const uint32_t room = kCaveBytes + kCaveSlack;
    if (segment_end < room || !code.Has(segment_end - room, room)) {
        s.why = "no room for the stub";
        return s;
    }
    for (uint32_t a = segment_end - room; a < cave; a += 4) {
        if (code.Word(a) != 0) {
            s.why = "no room for the stub (" + Hex(a) + " is not zero)";
            return s;
        }
    }
    const auto builders = FindAll(code, BuilderPattern());
    const auto calls = FindAll(code, CallPattern());
    if (builders.size() != 1) {
        s.why = fmt::format("the frustum builder found {} times", builders.size());
        return s;
    }
    if (calls.size() != 1) {
        s.why = fmt::format("the scene's call to it found {} times", calls.size());
        return s;
    }
    const uint32_t at = calls[0] + static_cast<uint32_t>(kCallIndex) * 4;
    const uint32_t w = code.Word(at);
    const uint32_t t = BranchTarget(at, w);
    if (!IsB(w) || (t != builders[0] && t != cave)) {
        s.why = "the scene doesn't go to the frustum builder at " + Hex(at);
        return s;
    }
    s.cave = cave;
    s.call = at;
    s.builder = builders[0];
    return s;
}

bool HomeLayout(const Spots& s) {
    return s.Ok() && s.call == kHomeCall && s.builder == kHomeBuilder && s.cave == kHomeCave;
}

std::vector<Write> Words(const Spots& s, const std::array<float, kBlockWords>& block) {
    std::vector<Write> out;
    if (!s.Ok()) {
        return out;
    }
    const auto stub = CullStub(s.cave, s.builder);
    for (std::size_t i = 0; i < stub.size(); i++) {
        out.push_back({s.cave + static_cast<uint32_t>(i) * 4, 0, stub[i], false});
    }
    for (std::size_t i = 0; i < kBlockWords; i++) {
        out.push_back({s.cave + kBlockOffset + static_cast<uint32_t>(i) * 4, 0,
                       FloatBits(block[i]), true});
    }
    out.push_back({s.call, EncodeB(s.call, s.builder), EncodeB(s.call, s.cave), false});
    return out;
}

bool InBlock(const Spots& s, uint32_t addr) {
    return s.Ok() && addr >= s.cave + kBlockOffset &&
           addr < s.cave + kBlockOffset + static_cast<uint32_t>(kBlockWords) * 4;
}

std::string VersionNote(uint64_t title) {
    if (title == kUsaTitle) {
        return "for EUR, this game is USA";
    }
    return "for EUR, this copy is different"; // the Europe title with other code
}

std::vector<Menu::CheatItem> CheatItems(uint64_t title, Availability a, bool enabled) {
    std::vector<Menu::CheatItem> items;
    if (!IsTitle(title) || a == Availability::Unknown) {
        return items;
    }
    Menu::CheatItem c;
    c.name = kText.name;
    c.source = Menu::CheatSource::BuiltIn;
    c.tooltip = kText.tooltip;
    c.recommended = kText.recommended;
    switch (a) {
    case Availability::Home:
        c.enabled = enabled;
        break;
    case Availability::Other:
        c.enabled = enabled;
        c.version_note = VersionNote(title);
        break;
    case Availability::NotFound:
    case Availability::Unknown:
        c.version_note = VersionNote(title);
        c.unavailable = true;
        c.tooltip = Sm3dl::kNotFoundTip;
        break;
    }
    items.push_back(std::move(c));
    return items;
}

} // namespace FrameXr::Dq8
