// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_xr/sm3dl_fixes.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <numbers>

#include <fmt/format.h>

namespace FrameXr::Sm3dl {

namespace {

constexpr uint32_t kAnyBranch = 0;

// The patterns: the game's instructions round each spot, as in the USA build. A 0 in `branch`
// positions is any B/BL (its offset moves with the code).
Pattern MakePattern(std::initializer_list<uint32_t> words) {
    Pattern p;
    for (const uint32_t w : words) {
        p.words.push_back(w);
        p.branch.push_back(w == kAnyBranch);
    }
    return p;
}

// getFovy: the camera's projection angle in degrees (radians times 57.29578, the last word).
const Pattern& GetFovyPattern() {
    static const Pattern p =
        MakePattern({0xe92d4010, kAnyBranch, kAnyBranch, 0xe5900020, 0xeddf0a03, 0xe5900004,
                     0xed900a27, 0xee200a20, 0xe8bd8010, 0x42652ee0});
    return p;
}
// The cull pass's function, from its start; its sixth word is the BL to getFovy, its 15th the
// BL to the frustum builder (r1: the camera, s0-s3: fovy, aspect and two distances).
const Pattern& CullPattern() {
    static const Pattern p =
        MakePattern({0xe92d4070, 0xe1a04000, 0xed2d8b02, kAnyBranch, 0xe1a05000, kAnyBranch,
                     0xeeb08a40, kAnyBranch, 0xeef00a40, 0xeeb00a48, 0xe5940000, 0xeddf1a0c,
                     0xed9f1a0c, 0xe1a01005, kAnyBranch});
    return p;
}
constexpr uint32_t kCullCallIndex = 5;
constexpr uint32_t kFrustumCallIndex = 14;
constexpr uint32_t kFarLoadIndex = 11; ///< vldr s3, [pc, #48]: the far distance
// The frustum builder: the camera's inverse (its rotation transposed), then the planes.
const Pattern& FrustumPattern() {
    static const Pattern p =
        MakePattern({0xe92d4030, 0xe1a05000, 0xe1a04001, 0xed2d8b04, 0xeeb08b40, 0xeeb09b41,
                     0xe24dd034, 0xe1a0000d, kAnyBranch, 0xed9d0a00, 0xedd40a03});
    return p;
}
// Hide a pane by name (actor, name): finds the pane, then clears its visible bit and its
// children's (the second BL, kClearBody).
const Pattern& HidePattern() {
    static const Pattern p =
        MakePattern({0xe52de004, 0xe59f3020, 0xe24dd00c, 0xe1a02001, 0xe1a0100d, 0xe58d2004,
                     0xe58d3000, kAnyBranch, kAnyBranch, 0xe28dd00c, 0xe49df004});
    return p;
}
constexpr uint32_t kHideClearIndex = 8;
constexpr std::array<uint32_t, 5> kClearBody{0xe92d4030, 0xe2805010, 0xe5d010b7, 0xe20110fe,
                                             0xe5c010b7};

constexpr char kCinemaName[] = "CinemaFrame"; ///< the layout's name, in r2 of its constructor

// The USA build's spots (HomeLayout).
constexpr uint32_t kHomeGetFovy = 0x2684b0;
constexpr uint32_t kHomeCull = 0x1c5970;
constexpr uint32_t kHomeFrustum = 0x24ddf8;
constexpr uint32_t kHomeFrustumCall = 0x1c5994;
constexpr uint32_t kHomeHide = 0x273450;
constexpr std::array<uint32_t, 4> kHomeCinema{0x123af0, 0x17d044, 0x1b980c, 0x31b134};

uint32_t FloatBits(float f) {
    return std::bit_cast<uint32_t>(f);
}

bool MatchAt(const Code& code, uint32_t addr, const Pattern& p) {
    for (std::size_t i = 0; i < p.words.size(); i++) {
        const uint32_t w = code.Word(addr + static_cast<uint32_t>(i) * 4);
        if (p.branch[i] ? !IsBranch(w) : w != p.words[i]) {
            return false;
        }
    }
    return true;
}

std::string Hex(uint32_t v) {
    return fmt::format("{:#x}", v);
}

} // namespace

bool IsTitle(uint64_t title) {
    switch (title) {
    case 0x0004000000053F00ULL: // EUR
    case 0x0004000000054000ULL: // USA
    case 0x0004000000054100ULL: // JPN
    case 0x0004000000089D00ULL: // KOR
    case 0x0004000000089E00ULL: // CHN
        return true;
    default:
        return false;
    }
}

uint32_t EncodeBl(uint32_t from, uint32_t to) {
    const int32_t off = static_cast<int32_t>(to - (from + 8)) >> 2;
    return 0xEB000000u | (static_cast<uint32_t>(off) & 0x00FFFFFFu);
}

bool IsBranch(uint32_t w) {
    return (w & 0xFE000000u) == 0xEA000000u; // B or BL, condition always
}

bool IsBl(uint32_t w) {
    return (w & 0xFF000000u) == 0xEB000000u;
}

uint32_t BranchTarget(uint32_t at, uint32_t w) {
    int32_t off = static_cast<int32_t>(w << 8) >> 8; // sign-extended 24 bits
    return at + 8 + static_cast<uint32_t>(off * 4);
}

uint32_t ArmImmediate(uint32_t imm12) {
    const uint32_t value = imm12 & 0xFFu;
    const uint32_t rot = ((imm12 >> 8) & 0xFu) * 2;
    return rot == 0 ? value : (value >> rot) | (value << (32 - rot));
}

bool Code::Has(uint32_t addr, uint32_t size) const {
    return addr >= base && addr - base <= bytes.size() && bytes.size() - (addr - base) >= size;
}

uint32_t Code::Word(uint32_t addr) const {
    if ((addr & 3) != 0 || !Has(addr)) {
        return 0;
    }
    uint32_t w;
    std::memcpy(&w, bytes.data() + (addr - base), 4);
    return w;
}

std::vector<uint32_t> FindAll(const Code& code, const Pattern& p) {
    std::vector<uint32_t> hits;
    if (p.words.empty() || code.bytes.size() < p.words.size() * 4) {
        return hits;
    }
    const uint32_t last = code.base + static_cast<uint32_t>(code.bytes.size() - p.words.size() * 4);
    // The first whole word of the pattern, to skip quickly.
    std::size_t anchor = 0;
    while (anchor < p.words.size() && p.branch[anchor]) {
        anchor++;
    }
    for (uint32_t a = code.base; a <= last; a += 4) {
        if (anchor < p.words.size() &&
            code.Word(a + static_cast<uint32_t>(anchor) * 4) != p.words[anchor]) {
            continue;
        }
        if (MatchAt(code, a, p)) {
            hits.push_back(a);
        }
    }
    return hits;
}

std::array<uint32_t, kCullStubWords> CullStub(uint32_t at, uint32_t get_fovy, float k) {
    // push {r4,lr}; bl getFovy; vldr s1,[pc,#4]; vmul.f32 s0,s0,s1; pop {r4,pc}; .float k
    return {0xe92d4010, EncodeBl(at + 4, get_fovy), 0xeddf0a01, 0xee200a20, 0xe8bd8010,
            FloatBits(k)};
}

std::array<uint32_t, kHeadStubWords> HeadStub(uint32_t at, uint32_t frustum) {
    // push {r4,lr}; sub sp,sp,#48; vpush {s0-s3}; adr r12,block; vldmia r1,{s4-s15} (V);
    // add r2,sp,#16; mov r3,#3
    // 1: vldmia r12!,{s0-s2} (R's row i); for each column j of V:
    //    s3 = s0*V[0][j] + s1*V[1][j] + s2*V[2][j] (vmul, vmla x2); vstmia r2!,{s3};
    //    subs r3,r3,#1; bne 1b
    // vpop {s0-s3}; mov r1,sp; bl frustum; add sp,sp,#48; pop {r4,pc}; block: 9 floats
    return {0xe92d4010, 0xe24dd030, 0xed2d0a04, 0xe28fc068, 0xec912a0c, 0xe28d2010, 0xe3a03003,
            0xecbc0a03, 0xee601a02, 0xee401a84, 0xee411a06, 0xece21a01, 0xee601a22, 0xee401aa4,
            0xee411a26, 0xece21a01, 0xee601a03, 0xee401a85, 0xee411a07, 0xece21a01, 0xee601a23,
            0xee401aa5, 0xee411a27, 0xece21a01, 0xe2533001, 0x1affffec, 0xecbd0a04, 0xe1a0100d,
            EncodeBl(at + 28 * 4, frustum), 0xe28dd030, 0xe8bd8010};
}

static_assert(kHeadStubWords * 4 == kHeadBlockOffset, "the block right after the stub");
static_assert(kHeadBlockOffset + kHeadBlockWords * 4 <= kHeadBytes, "the block in its room");

std::array<float, 12> TurnedView(const std::array<float, 12>& v, const Turn& r) {
    std::array<float, 12> out{};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 4; j++) {
            // As the stub: a product, then two multiply-adds, in this order.
            float x = r[i * 3 + 0] * v[0 * 4 + j];
            x = x + r[i * 3 + 1] * v[1 * 4 + j];
            x = x + r[i * 3 + 2] * v[2 * 4 + j];
            out[i * 4 + j] = x;
        }
    }
    return out;
}

Turn TurnFromInverseView(const std::array<float, 16>& inv) {
    return {inv[0], inv[4], inv[8], inv[1], inv[5], inv[9], inv[2], inv[6], inv[10]};
}

std::array<uint32_t, kCinemaStubWords> CinemaStub(uint32_t at, uint32_t ctor_a, uint32_t ctor_b,
                                                  uint32_t hide_pane) {
    // a (+0x00): push {r4,lr}; ldr r4,=ctor_a; b common
    // b (+0x0c): push {r4,lr}; ldr r4,=ctor_b
    // common: push {r5,r6}; ldr r5,[sp,#16]; sub sp,sp,#8; str r5,[sp] (the call's stack
    //         argument, passed on); blx r4; add sp,sp,#8; mov r4,r0;
    //         adr r1,top; bl hide; mov r0,r4; adr r1,bottom; bl hide; mov r0,r4;
    //         pop {r5,r6}; pop {r4,pc}
    //         .word ctor_a, ctor_b; "PicTopFrame"; "PicBottomFrame"
    return {0xe92d4010, 0xe59f4044, 0xea000001, 0xe92d4010, 0xe59f403c, 0xe92d0060,
            0xe59d5010, 0xe24dd008, 0xe58d5000, 0xe12fff34, 0xe28dd008, 0xe1a04000,
            0xe28f1020, EncodeBl(at + 13 * 4, hide_pane), 0xe1a00004, 0xe28f1020,
            EncodeBl(at + 16 * 4, hide_pane), 0xe1a00004, 0xe8bd0060, 0xe8bd8010,
            ctor_a, ctor_b, 0x54636950, 0x7246706f, 0x00656d61, 0x42636950,
            0x6f74746f, 0x6172466d, 0x0000656d};
}

Spots Locate(const Code& code, uint32_t segment_end) {
    Spots s;
    // The room for the stubs: the end of the code segment, zero (or our stubs) with zeros before.
    // The head-turn stub goes just before the cave; the zeros checked are before that.
    const uint32_t cave = segment_end - kCaveBytes;
    const uint32_t room = kCaveBytes + kHeadBytes + kCaveSlack;
    if (segment_end < room || !code.Has(segment_end - room, room)) {
        s.why_cull = s.why_bars = "no room for the stubs";
    } else {
        for (uint32_t a = segment_end - room; a < cave - kHeadBytes; a += 4) {
            if (code.Word(a) != 0) {
                s.why_cull = s.why_bars = "no room for the stubs (" + Hex(a) + " is not zero)";
                break;
            }
        }
        if (s.why_cull.empty()) {
            s.cave = cave;
        }
    }
    const uint32_t cull_stub = cave + kCullStubOffset, cinema_stub = cave + kCinemaStubOffset;
    const auto in_cave = [&](uint32_t t) { return s.cave != 0 && t >= cave && t < segment_end; };
    const uint32_t head_stub = cave - kHeadBytes;

    // getFovy and the cull pass's call to it (ours to the stub, after a save state).
    if (s.CullOk()) {
        const auto fovy = FindAll(code, GetFovyPattern());
        const auto cull = FindAll(code, CullPattern());
        if (fovy.size() != 1) {
            s.why_cull = fmt::format("getFovy found {} times", fovy.size());
        } else if (cull.size() != 1) {
            s.why_cull = fmt::format("the cull pass found {} times", cull.size());
        } else {
            s.get_fovy = fovy[0];
            const uint32_t at = cull[0] + kCullCallIndex * 4;
            const uint32_t w = code.Word(at);
            const uint32_t t = BranchTarget(at, w);
            if (!IsBl(w) || (t != s.get_fovy && t != cull_stub)) {
                s.why_cull = "the cull pass doesn't call getFovy at " + Hex(at);
            } else {
                s.cull = {at, s.get_fovy};
            }
        }
    }
    // The frustum builder and the cull pass's call to it (ours to the head stub, after a save
    // state).
    if (s.CullOk()) {
        const auto frustum = FindAll(code, FrustumPattern());
        const uint32_t at = s.cull.at - kCullCallIndex * 4 + kFrustumCallIndex * 4;
        const uint32_t w = code.Word(at);
        const uint32_t t = BranchTarget(at, w);
        if (frustum.size() != 1) {
            s.why_cull = fmt::format("the frustum builder found {} times", frustum.size());
        } else if (!IsBl(w) || (t != frustum[0] && t != head_stub)) {
            s.why_cull = "the cull pass doesn't call the frustum builder at " + Hex(at);
        } else {
            s.frustum = frustum[0];
            s.frustum_call = {at, s.frustum};
            const uint32_t load = s.cull.at - kCullCallIndex * 4 + kFarLoadIndex * 4;
            const uint32_t far_at = load + 8 + (code.Word(load) & 0xFFu) * 4;
            const uint32_t now = code.Word(far_at);
            if (now == FloatBits(kGameFar) || now == FloatBits(kOurFar)) {
                s.far_word = far_at;
            }
        }
        if (!s.CullOk()) {
            s.cull = {};
        }
    }

    // Hide pane by name: the helper whose second call is the clear-visible function.
    if (s.BarsOk()) {
        std::vector<uint32_t> hides;
        for (const uint32_t a : FindAll(code, HidePattern())) {
            const uint32_t clear = BranchTarget(a + kHideClearIndex * 4,
                                                code.Word(a + kHideClearIndex * 4));
            bool body = true;
            for (std::size_t i = 0; i < kClearBody.size(); i++) {
                body = body && code.Word(clear + static_cast<uint32_t>(i) * 4) == kClearBody[i];
            }
            if (body) {
                hides.push_back(a);
            }
        }
        if (hides.size() != 1) {
            s.why_bars = fmt::format("hide-pane found {} times", hides.size());
        } else {
            s.hide_pane = hides[0];
        }
    }

    // Every BL whose name (r2, set by "add r2, pc, #n" up to four words before) is
    // "CinemaFrame": the letterbox layout's constructor calls.
    if (s.BarsOk()) {
        const std::size_t name_len = sizeof(kCinemaName); // with its 0
        std::vector<uint32_t> ctors;
        for (uint32_t at = code.base + 16; code.Has(at); at += 4) {
            const uint32_t w = code.Word(at);
            if (!IsBl(w)) {
                continue;
            }
            for (uint32_t back = 1; back <= 4; back++) {
                const uint32_t prev = code.Word(at - back * 4);
                if ((prev & 0xFFFFF000u) != 0xE28F2000u) { // add r2, pc, #imm
                    continue;
                }
                const uint32_t str = at - back * 4 + 8 + ArmImmediate(prev & 0xFFFu);
                if (code.Has(str, static_cast<uint32_t>(name_len)) &&
                    std::memcmp(code.bytes.data() + (str - code.base), kCinemaName, name_len) ==
                        0) {
                    uint32_t ctor = BranchTarget(at, w);
                    if (in_cave(ctor)) { // ours: the stub's entry says which constructor
                        const uint32_t entry = ctor - cinema_stub;
                        ctor = entry == 0x00   ? code.Word(cinema_stub + 20 * 4)
                               : entry == 0x0c ? code.Word(cinema_stub + 21 * 4)
                                               : 0;
                    }
                    if (ctor == 0 || !code.Has(ctor)) {
                        s.why_bars = "a CinemaFrame call at " + Hex(at) + " goes nowhere known";
                        break;
                    }
                    s.cinema.push_back({at, ctor});
                    if (std::find(ctors.begin(), ctors.end(), ctor) == ctors.end()) {
                        ctors.push_back(ctor);
                    }
                }
                break; // the nearest add r2 decides
            }
            if (!s.BarsOk()) {
                break;
            }
        }
        if (s.BarsOk() && s.cinema.empty()) {
            s.why_bars = "no CinemaFrame calls";
        } else if (s.BarsOk() && ctors.size() > 2) {
            s.why_bars = fmt::format("CinemaFrame made by {} constructors", ctors.size());
        } else if (s.BarsOk()) {
            s.ctors = {ctors[0], ctors.size() > 1 ? ctors[1] : ctors[0]};
        }
    }
    if (!s.BarsOk()) {
        s.cinema.clear();
        s.ctors = {};
    }
    return s;
}

bool HomeLayout(const Spots& s, Fix fix) {
    if (fix == Fix::WiderCulling) {
        return s.CullOk() && s.get_fovy == kHomeGetFovy && s.cull.at == kHomeCull &&
               s.frustum == kHomeFrustum && s.frustum_call.at == kHomeFrustumCall;
    }
    if (!s.BarsOk() || s.hide_pane != kHomeHide || s.cinema.size() != kHomeCinema.size()) {
        return false;
    }
    for (std::size_t i = 0; i < kHomeCinema.size(); i++) {
        if (s.cinema[i].at != kHomeCinema[i]) {
            return false;
        }
    }
    return true;
}

float CullFactor(float margin, float fovy_deg) {
    if (!(margin > 1.0005f) || !(fovy_deg > 1.0f) || !(fovy_deg < 170.0f)) {
        return 1.0f;
    }
    const double half = fovy_deg * 0.5 * std::numbers::pi / 180.0;
    return static_cast<float>(std::atan(margin * std::tan(half)) / half);
}

std::vector<Write> Words(const Spots& s, Fix fix, float k, const Turn& turn) {
    std::vector<Write> out;
    if (fix == Fix::WiderCulling) {
        if (!s.CullOk()) {
            return out;
        }
        const uint32_t at = s.cave + kCullStubOffset;
        const auto stub = CullStub(at, s.get_fovy, k);
        for (std::size_t i = 0; i < stub.size(); i++) {
            out.push_back({at + static_cast<uint32_t>(i) * 4, 0, stub[i], i + 1 == stub.size()});
        }
        const uint32_t head = s.HeadStub();
        const auto head_stub = HeadStub(head, s.frustum);
        for (std::size_t i = 0; i < head_stub.size(); i++) {
            out.push_back({head + static_cast<uint32_t>(i) * 4, 0, head_stub[i], false});
        }
        for (std::size_t i = 0; i < kHeadBlockWords; i++) {
            out.push_back({head + kHeadBlockOffset + static_cast<uint32_t>(i) * 4, 0,
                           FloatBits(turn[i]), true, true});
        }
        out.push_back({s.cull.at, EncodeBl(s.cull.at, s.get_fovy), EncodeBl(s.cull.at, at), false});
        out.push_back({s.frustum_call.at, EncodeBl(s.frustum_call.at, s.frustum),
                       EncodeBl(s.frustum_call.at, head), false});
        if (s.far_word != 0) {
            out.push_back({s.far_word, FloatBits(kGameFar), FloatBits(kOurFar), false});
        }
        return out;
    }
    if (!s.BarsOk()) {
        return out;
    }
    const uint32_t at = s.cave + kCinemaStubOffset;
    const auto stub = CinemaStub(at, s.ctors[0], s.ctors[1], s.hide_pane);
    for (std::size_t i = 0; i < stub.size(); i++) {
        out.push_back({at + static_cast<uint32_t>(i) * 4, 0, stub[i], false});
    }
    for (const CallSite& c : s.cinema) {
        const uint32_t entry = at + (c.function == s.ctors[0] ? 0x00u : 0x0cu);
        out.push_back({c.at, EncodeBl(c.at, c.function), EncodeBl(c.at, entry), false});
    }
    return out;
}

Step Decide(const std::vector<Write>& words, const std::vector<uint32_t>& now, bool on) {
    Step step;
    if (words.size() != now.size()) {
        step.kind = Step::Kind::Refuse;
        step.why = "words not read";
        return step;
    }
    for (std::size_t i = 0; i < words.size(); i++) {
        const Write& w = words[i];
        const uint32_t want = on ? w.patched : w.original;
        if (now[i] == want) {
            continue;
        }
        if (!w.any && now[i] != w.original && now[i] != w.patched) {
            step.kind = Step::Kind::Refuse;
            step.writes.clear();
            step.why = fmt::format("{:#x} holds {:08x}, not {:08x} or {:08x}", w.addr, now[i],
                                   w.original, w.patched);
            return step;
        }
        step.writes.emplace_back(w.addr, want);
    }
    if (!step.writes.empty()) {
        step.kind = Step::Kind::Write;
    }
    return step;
}

bool Wanted(uint32_t setting, Availability a) {
    if (a == Availability::Unknown || a == Availability::NotFound) {
        return false;
    }
    if (setting == 1) {
        return true;
    }
    return setting == 0 && a == Availability::Home;
}

std::string VersionNote(uint64_t title) {
    const char* region = nullptr;
    switch (title) {
    case 0x0004000000053F00ULL:
        region = "EUR";
        break;
    case 0x0004000000054100ULL:
        region = "JPN";
        break;
    case 0x0004000000089D00ULL:
        region = "KOR";
        break;
    case 0x0004000000089E00ULL:
        region = "CHN";
        break;
    default:
        break;
    }
    if (region == nullptr) {
        return "for USA, this copy is different"; // the USA title with other code
    }
    return std::string("for USA, this game is ") + region;
}

std::vector<Menu::CheatItem> CheatItems(uint64_t title, const std::array<Availability, 2>& a,
                                        const std::array<bool, 2>& enabled) {
    std::vector<Menu::CheatItem> items;
    if (!IsTitle(title) || (a[0] == Availability::Unknown && a[1] == Availability::Unknown)) {
        return items;
    }
    for (int i = 0; i < kFixCount; i++) {
        Menu::CheatItem c;
        c.name = kText[static_cast<std::size_t>(i)].name;
        c.source = Menu::CheatSource::BuiltIn;
        c.tooltip = kText[static_cast<std::size_t>(i)].tooltip;
        c.recommended = kText[static_cast<std::size_t>(i)].recommended;
        switch (a[static_cast<std::size_t>(i)]) {
        case Availability::Home:
            c.enabled = enabled[static_cast<std::size_t>(i)];
            break;
        case Availability::Other:
            c.enabled = enabled[static_cast<std::size_t>(i)];
            c.version_note = VersionNote(title);
            break;
        case Availability::NotFound:
        case Availability::Unknown:
            c.version_note = VersionNote(title);
            c.unavailable = true;
            c.tooltip = kNotFoundTip;
            break;
        }
        items.push_back(std::move(c));
    }
    return items;
}

} // namespace FrameXr::Sm3dl
