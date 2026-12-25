// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR sm3dl: Super Mario 3D Land's built-in fixes, the pure part (frame_xr/sm3dl_fixes.h),
// over made-up code with the same instructions round each spot (no game code here).

#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <cstdint>
#include <cstring>
#include <vector>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "frame_xr/sm3dl_fixes.h"

namespace S = FrameXr::Sm3dl;

namespace {

constexpr uint32_t kBase = 0x100000;
constexpr uint32_t kSize = 0x4000; // the code segment: four pages

/// Made-up code: each spot's instructions at its own place, `shift` bytes later.
struct Image {
    std::vector<uint32_t> w;
    uint32_t shift = 0;
    uint32_t fovy = 0, cull = 0, frustum = 0, frustum_call = 0, far_word = 0, hide = 0, decoy = 0, clear = 0,
             ctor_a = 0, ctor_b = 0;
    std::vector<uint32_t> sites;

    explicit Image(uint32_t shift_ = 0, bool with_name = true) : w(kSize / 4, 0), shift(shift_) {
        const auto at = [&](uint32_t off) { return kBase + shift + off; };
        fovy = at(0x100);
        Put(fovy, {0xe92d4010, 0xeb000010, 0xeb000010, 0xe5900020, 0xeddf0a03, 0xe5900004,
                   0xed900a27, 0xee200a20, 0xe8bd8010, 0x42652ee0});
        frustum = at(0xC00);
        Put(frustum, {0xe92d4030, 0xe1a05000, 0xe1a04001, 0xed2d8b04, 0xeeb08b40, 0xeeb09b41,
                      0xe24dd034, 0xe1a0000d, 0xeb000040, 0xed9d0a00, 0xedd40a03});
        const uint32_t fn = at(0x200);
        Put(fn, {0xe92d4070, 0xe1a04000, 0xed2d8b02, 0xeb000020, 0xe1a05000,
                 S::EncodeBl(fn + 20, fovy), 0xeeb08a40, 0xeb000030, 0xeef00a40, 0xeeb00a48,
                 0xe5940000, 0xeddf1a0c, 0xed9f1a0c, 0xe1a01005, S::EncodeBl(fn + 56, frustum)});
        cull = fn + 20;
        frustum_call = fn + 56;
        far_word = fn + 100; // what the vldr s3 loads: 2000, then the near distance, 300
        Put(far_word, {0x44fa0000, 0x43960000});
        clear = at(0x300);
        Put(clear, {0xe92d4030, 0xe2805010, 0xe5d010b7, 0xe20110fe, 0xe5c010b7});
        const uint32_t other = at(0x380); // show-pane's body (sets the bit): not ours
        Put(other, {0xe92d4030, 0xe2805010, 0xe5d020b7, 0xe20220fe, 0xe3822001});
        hide = at(0x400);
        Helper(hide, clear);
        decoy = at(0x480);
        Helper(decoy, other);
        ctor_a = at(0x600);
        ctor_b = at(0x700);
        Put(ctor_a, {0xe92d41f0});
        Put(ctor_b, {0xe92d41f0});
        // Three constructor calls with the layout's name in r2, one with another name.
        Site(at(0x800), ctor_a, with_name ? "CinemaFrame" : "CinemaFrameX", true);
        Site(at(0x900), ctor_a, with_name ? "CinemaFrame" : "CinemaFrameX", true);
        Site(at(0xA00), ctor_b, with_name ? "CinemaFrame" : "CinemaFrameX", true);
        Site(at(0xB00), ctor_b, "CounterLayout", false);
    }
    void Put(uint32_t addr, std::initializer_list<uint32_t> words) {
        uint32_t a = addr;
        for (const uint32_t x : words) {
            w[(a - kBase) / 4] = x;
            a += 4;
        }
    }
    void Helper(uint32_t addr, uint32_t second) {
        Put(addr, {0xe52de004, 0xe59f3020, 0xe24dd00c, 0xe1a02001, 0xe1a0100d, 0xe58d2004,
                   0xe58d3000, S::EncodeBl(addr + 28, kBase + 0x50), S::EncodeBl(addr + 32, second),
                   0xe28dd00c, 0xe49df004});
    }
    // add r2, pc, #0x40; add r1, pc, #0x48; str r10, [sp]; bl ctor; the name 0x48 after the add.
    void Site(uint32_t addr, uint32_t ctor, const char* name, bool record) {
        Put(addr, {0xe28f2040, 0xe28f1048, 0xe58da000, S::EncodeBl(addr + 12, ctor)});
        const uint32_t str = addr + 8 + 0x40;
        std::memcpy(reinterpret_cast<uint8_t*>(w.data()) + (str - kBase), name,
                    std::strlen(name) + 1);
        if (record) {
            sites.push_back(addr + 12);
        }
    }
    S::Code Code() const {
        return {kBase, {reinterpret_cast<const uint8_t*>(w.data()), w.size() * 4}};
    }
    S::Spots Locate() const {
        return S::Locate(Code(), kBase + kSize);
    }
    uint32_t Word(uint32_t addr) const {
        return w[(addr - kBase) / 4];
    }
    std::vector<uint32_t> Now(const std::vector<S::Write>& words) const {
        std::vector<uint32_t> now;
        for (const auto& x : words) {
            now.push_back(Word(x.addr));
        }
        return now;
    }
    void Apply(const S::Step& step) {
        for (const auto& [addr, value] : step.writes) {
            w[(addr - kBase) / 4] = value;
        }
    }
};

} // namespace

TEST_CASE("sm3dl: BL encoding both ways", "[frame_xr][sm3dl]") {
    const uint32_t fwd = S::EncodeBl(0x1c5970, 0x2684b0);
    CHECK(fwd == 0xeb028ace); // the USA build's own call
    CHECK(S::IsBl(fwd));
    CHECK(S::BranchTarget(0x1c5970, fwd) == 0x2684b0);
    const uint32_t back = S::EncodeBl(0x3a1784, 0x2684b0);
    CHECK(back == 0xebfb1b49);
    CHECK(S::BranchTarget(0x3a1784, back) == 0x2684b0);
    CHECK(S::IsBranch(0xea000001));
    CHECK_FALSE(S::IsBl(0xea000001));
    CHECK_FALSE(S::IsBranch(0x0b000001)); // conditional: not a pattern's branch
    CHECK(S::ArmImmediate(0x0408) == 0x08000000u);
    CHECK(S::ArmImmediate(0x0040) == 0x40u);
}

TEST_CASE("sm3dl: every spot found", "[frame_xr][sm3dl]") {
    const Image img;
    const S::Spots s = img.Locate();
    REQUIRE(s.CullOk());
    REQUIRE(s.BarsOk());
    CHECK(s.get_fovy == img.fovy);
    CHECK(s.cull.at == img.cull);
    CHECK(s.frustum == img.frustum);
    CHECK(s.frustum_call.at == img.frustum_call);
    CHECK(s.far_word == img.far_word);
    CHECK(s.HeadStub() == s.cave - S::kHeadBytes);
    CHECK(s.hide_pane == img.hide); // not the decoy, whose second call sets the bit
    CHECK(s.cave == kBase + kSize - S::kCaveBytes);
    REQUIRE(s.cinema.size() == 3); // not the other layout's
    for (std::size_t i = 0; i < 3; i++) {
        CHECK(s.cinema[i].at == img.sites[i]);
    }
    CHECK(s.ctors[0] == img.ctor_a);
    CHECK(s.ctors[1] == img.ctor_b);
    CHECK_FALSE(S::HomeLayout(s, S::Fix::WiderCulling)); // made-up addresses
}

TEST_CASE("sm3dl: shifted code: found, calls re-encoded", "[frame_xr][sm3dl]") {
    const Image a, b(0x40);
    const S::Spots sa = a.Locate(), sb = b.Locate();
    REQUIRE(sb.CullOk());
    REQUIRE(sb.BarsOk());
    CHECK(sb.cull.at == sa.cull.at + 0x40);
    const auto wa = S::Words(sa, S::Fix::WiderCulling, 1.3f);
    const auto wb = S::Words(sb, S::Fix::WiderCulling, 1.3f);
    const std::size_t calls = S::kCullStubWords + S::kHeadStubWords + S::kHeadBlockWords;
    REQUIRE(wb.size() == calls + 3);
    // The stubs sit at the same end; their calls out and the redirected calls move.
    CHECK(wb[0].addr == wa[0].addr);
    CHECK(wb[1].patched != wa[1].patched);
    CHECK(S::BranchTarget(wb[1].addr, wb[1].patched) == sb.get_fovy);
    CHECK(wb[calls].original == b.Word(sb.cull.at));
    CHECK(S::BranchTarget(sb.cull.at, wb[calls].patched) == sb.cave);
    // The head stub: its call to the frustum builder, its block right after it.
    const std::size_t head = S::kCullStubWords;
    CHECK(wb[head].addr == sb.HeadStub());
    CHECK(S::BranchTarget(wb[head + 28].addr, wb[head + 28].patched) == sb.frustum);
    CHECK(wb[head + 3].patched == 0xe28fc068); // adr r12, block
    CHECK(3 * 4 + 8 + 0x68 == S::kHeadBlockOffset);
    CHECK(wb[head + S::kHeadStubWords].addr == sb.HeadStub() + S::kHeadBlockOffset);
    CHECK(wb[head + S::kHeadStubWords].data);
    CHECK(wb[calls + 1].original == b.Word(sb.frustum_call.at));
    CHECK(S::BranchTarget(sb.frustum_call.at, wb[calls + 1].patched) == sb.HeadStub());
    // The far distance.
    CHECK(wb.back().addr == b.far_word);
    CHECK(wb.back().original == b.Word(b.far_word));
    CHECK(wb.back().patched == std::bit_cast<uint32_t>(10000.0f));
    const auto bars = S::Words(sb, S::Fix::NoCutsceneBars);
    REQUIRE(bars.size() == S::kCinemaStubWords + 3);
    const uint32_t stub = sb.cave + S::kCinemaStubOffset;
    CHECK(S::BranchTarget(stub + 13 * 4, bars[13].patched) == sb.hide_pane);
    CHECK(bars[20].patched == sb.ctors[0]);
    CHECK(bars[21].patched == sb.ctors[1]);
    CHECK(S::BranchTarget(bars[29].addr, bars[29].patched) == stub);        // ctor a's entry
    CHECK(S::BranchTarget(bars[31].addr, bars[31].patched) == stub + 0x0c); // ctor b's
}

TEST_CASE("sm3dl: one word different, or absent: that fix only is left out", "[frame_xr][sm3dl]") {
    Image img;
    img.w[(img.cull - 12 - kBase) / 4] = 0xe1a04001; // mov r4, r1: not the cull pass
    S::Spots s = img.Locate();
    CHECK_FALSE(s.CullOk());
    CHECK(s.why_cull == "the cull pass found 0 times");
    CHECK(s.BarsOk());
    CHECK(S::Words(s, S::Fix::WiderCulling).empty());

    Image no_frustum;
    no_frustum.w[(no_frustum.frustum + 8 - kBase) / 4] = 0xe1a04000; // not the frustum builder
    s = no_frustum.Locate();
    CHECK_FALSE(s.CullOk());
    CHECK(s.why_cull == "the frustum builder found 0 times");
    CHECK(s.cull.at == 0);
    CHECK(s.BarsOk());

    Image near_sighted; // another far distance: left alone, the rest of the fix stays
    near_sighted.w[(near_sighted.far_word - kBase) / 4] = 0x447a0000; // 1000
    s = near_sighted.Locate();
    CHECK(s.CullOk());
    CHECK(s.far_word == 0);
    for (const auto& x : S::Words(s, S::Fix::WiderCulling, 1.3f)) {
        CHECK(x.addr != near_sighted.far_word);
    }

    const Image unnamed(0, false);
    s = unnamed.Locate();
    CHECK(s.CullOk());
    CHECK_FALSE(s.BarsOk());
    CHECK(s.why_bars == "no CinemaFrame calls");

    Image full;
    full.w[(kBase + kSize - S::kCaveBytes - S::kHeadBytes - 8 - kBase) / 4] = 1; // in the slack
    s = full.Locate();
    CHECK_FALSE(s.CullOk());
    CHECK_FALSE(s.BarsOk());
}

TEST_CASE("sm3dl: on, a save state with them on, off", "[frame_xr][sm3dl]") {
    Image img;
    const Image fresh;
    S::Spots s = img.Locate();
    for (const S::Fix fix : {S::Fix::WiderCulling, S::Fix::NoCutsceneBars}) {
        const auto words = S::Words(s, fix, 1.338f);
        const S::Step on = S::Decide(words, img.Now(words), true);
        REQUIRE(on.kind == S::Step::Kind::Write);
        // Every word that changes (the turn's block holds zeros, the identity's off-diagonal).
        std::size_t changes = 0;
        for (const auto& x : words) {
            changes += x.patched != x.original ? 1 : 0;
        }
        CHECK(on.writes.size() == changes);
        img.Apply(on);
        CHECK(S::Decide(words, img.Now(words), true).kind == S::Step::Kind::Nothing);
    }
    // The code read again with our words in (a state saved with them on): the same spots.
    const S::Spots again = img.Locate();
    REQUIRE(again.CullOk());
    REQUIRE(again.BarsOk());
    CHECK(again.cull == s.cull);
    CHECK(again.frustum_call == s.frustum_call);
    CHECK(again.far_word == s.far_word);
    CHECK(again.cinema == s.cinema);
    CHECK(again.ctors == s.ctors);
    // A new margin: k alone.
    auto words = S::Words(s, S::Fix::WiderCulling, 1.2f);
    S::Step step = S::Decide(words, img.Now(words), true);
    REQUIRE(step.writes.size() == 1);
    CHECK(step.writes[0].second == std::bit_cast<uint32_t>(1.2f));
    img.Apply(step);
    // A head turn: the block alone, every word of it data.
    const S::Turn turn{0.8f, 0.0f, 0.6f, 0.0f, 1.0f, 0.0f, -0.6f, 0.0f, 0.8f};
    words = S::Words(s, S::Fix::WiderCulling, 1.2f, turn);
    step = S::Decide(words, img.Now(words), true);
    REQUIRE(step.writes.size() == 4); // the zeros stay
    for (const auto& [addr, value] : step.writes) {
        CHECK(addr >= s.HeadStub() + S::kHeadBlockOffset);
        CHECK(addr < s.HeadStub() + S::kHeadBlockOffset + S::kHeadBlockWords * 4);
    }
    img.Apply(step);
    // Off: the game's words back, every one.
    for (const S::Fix fix : {S::Fix::WiderCulling, S::Fix::NoCutsceneBars}) {
        words = S::Words(s, fix, 1.2f);
        img.Apply(S::Decide(words, img.Now(words), false));
    }
    CHECK(img.w == fresh.w);
}

TEST_CASE("sm3dl: a word neither the game's nor ours: nothing written", "[frame_xr][sm3dl]") {
    Image img;
    const S::Spots s = img.Locate();
    const auto words = S::Words(s, S::Fix::NoCutsceneBars);
    auto now = img.Now(words);
    now[3] = 0x12345678; // something else in the stub's place
    const S::Step step = S::Decide(words, now, true);
    CHECK(step.kind == S::Step::Kind::Refuse);
    CHECK(step.writes.empty());
    CHECK_FALSE(step.why.empty());
}

namespace {

// The renderer's mode 3, as video_core/rasterizer_accelerated.cpp has it (MatrixTranspose,
// MatrixMultiply, the view rows times inv_view with its translation zeroed) and immersive.cpp's
// FillInverseView (its rotation part), copied to check the cull camera turns the same way.
void Transpose(float m[16], const float src[16]) {
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            m[i * 4 + j] = src[j * 4 + i];
}
void Multiply(float m[16], const float a[16], const float b[16]) {
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            m[i * 4 + j] = a[j] * b[i * 4] + a[j + 4] * b[i * 4 + 1] + a[j + 8] * b[i * 4 + 2] +
                           a[j + 12] * b[i * 4 + 3];
}
std::array<float, 16> InverseViewOf(float x, float y, float z, float w) {
    const float x2 = x + x, y2 = y + y, z2 = z + z;
    const float xx2 = x * x2, xy2 = x * y2, xz2 = x * z2;
    const float yy2 = y * y2, yz2 = y * z2, zz2 = z * z2;
    const float sx2 = w * x2, sy2 = w * y2, sz2 = w * z2;
    const float r[16] = {1 - (yy2 + zz2), xy2 + sz2,       xz2 - sy2,       0.f,
                         xy2 - sz2,       1 - (xx2 + zz2), yz2 + sx2,       0.f,
                         xz2 + sy2,       yz2 - sx2,       1 - (xx2 + yy2), 0.f,
                         0.f,             0.f,             0.f,             1.f};
    std::array<float, 16> inv{};
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            inv[i * 4 + j] = r[j * 4 + i];
    return inv;
}
/// A view (world to camera, 3x4 row-major) from a camera's axes and position.
std::array<float, 12> ViewOf(const std::array<float, 12>& c) {
    std::array<float, 12> v{};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            v[i * 4 + j] = c[j * 4 + i];
        }
        v[i * 4 + 3] = -(v[i * 4 + 0] * c[3] + v[i * 4 + 1] * c[7] + v[i * 4 + 2] * c[11]);
    }
    return v;
}
/// The renderer's mode 3 on a view: rows times inv_view's rotation.
std::array<float, 12> RendererTurned(const std::array<float, 12>& view,
                                     const std::array<float, 16>& inv_view) {
    float rows[16] = {};
    for (int i = 0; i < 12; i++) {
        rows[i] = view[static_cast<std::size_t>(i)];
    }
    rows[15] = 1.0f;
    float v[16], v2[16], v3[16], out[16];
    Transpose(v, rows);
    std::memcpy(v2, inv_view.data(), sizeof(v2));
    v2[12] = v2[13] = v2[14] = 0.f;
    Multiply(v3, v2, v);
    Transpose(out, v3);
    std::array<float, 12> r{};
    for (int i = 0; i < 12; i++) {
        r[static_cast<std::size_t>(i)] = out[i];
    }
    return r;
}

} // namespace

TEST_CASE("sm3dl: the cull pass's view turns as the renderer turns it", "[frame_xr][sm3dl]") {
    // A camera turned 30 degrees about Y and 10 about X, somewhere in the world.
    const float cy = std::cos(0.5236f), sy = std::sin(0.5236f);
    const float cx = std::cos(0.1745f), sx = std::sin(0.1745f);
    // R = Ry * Rx, row-major, then the position.
    const std::array<float, 12> camera{cy,  sy * sx, sy * cx, 120.0f, //
                                       0.0f, cx,     -sx,     45.0f,  //
                                       -sy, cy * sx, cy * cx, -300.0f};
    // Head turns: yaw 40 left, yaw 35 right with pitch 15 up, and a roll.
    const std::array<std::array<float, 4>, 3> heads{{
        {0.0f, std::sin(0.349f), 0.0f, std::cos(0.349f)},
        {0.1270f, -0.2952f, -0.0396f, 0.9461f},
        {0.0f, 0.0f, std::sin(0.2f), std::cos(0.2f)},
    }};
    for (const auto& h : heads) {
        const float n = std::sqrt(h[0] * h[0] + h[1] * h[1] + h[2] * h[2] + h[3] * h[3]);
        const auto inv = InverseViewOf(h[0] / n, h[1] / n, h[2] / n, h[3] / n);
        const auto rendered = RendererTurned(ViewOf(camera), inv);
        const auto culled = S::TurnedView(ViewOf(camera), S::TurnFromInverseView(inv));
        for (std::size_t i = 0; i < 12; i++) {
            CHECK(culled[i] == Catch::Approx(rendered[i]).margin(1e-3));
        }
    }
    // No turn: the view exactly as it was.
    CHECK(S::TurnedView(ViewOf(camera), S::kNoTurn) == ViewOf(camera));
    CHECK(S::TurnFromInverseView(InverseViewOf(0.0f, 0.0f, 0.0f, 1.0f)) == S::kNoTurn);
}

TEST_CASE("sm3dl: k from the margin", "[frame_xr][sm3dl]") {
    CHECK(S::CullFactor(1.0f) == 1.0f);
    CHECK(S::CullFactor(0.8f) == 1.0f);
    CHECK(S::CullFactor(1.4f) == Catch::Approx(1.3382).margin(0.0005));
    CHECK(S::CullFactor(1.2f) == Catch::Approx(1.1747).margin(0.0005));
    // A narrower camera needs more of its angle for the same margin.
    CHECK(S::CullFactor(1.4f, 30.0f) > S::CullFactor(1.4f, 45.0f));
}

TEST_CASE("sm3dl: on by default in the home build only", "[frame_xr][sm3dl]") {
    using A = S::Availability;
    CHECK(S::Wanted(0, A::Home));
    CHECK_FALSE(S::Wanted(0, A::Other));
    CHECK(S::Wanted(1, A::Other));
    CHECK_FALSE(S::Wanted(2, A::Home));
    CHECK_FALSE(S::Wanted(1, A::NotFound));
    CHECK_FALSE(S::Wanted(1, A::Unknown));
}

TEST_CASE("sm3dl: the Cheats list's two entries", "[frame_xr][sm3dl]") {
    using A = S::Availability;
    using FrameXr::Menu::CheatSource;
    CHECK(S::CheatItems(0x0004000000030200ULL, {A::Home, A::Home}, {true, true}).empty());
    CHECK(S::CheatItems(S::kHomeTitle, {A::Unknown, A::Unknown}, {false, false}).empty());

    auto items = S::CheatItems(S::kHomeTitle, {A::Home, A::Home}, {true, false});
    REQUIRE(items.size() == 2);
    CHECK(items[0].name == "Wider Culling");
    CHECK(items[0].tooltip == "Draws what the game leaves out at the sides of a wider view.");
    CHECK(items[1].name == "No Cutscene Bars");
    CHECK(items[1].tooltip == "Hides the black bars in cutscenes.");
    CHECK(items[0].source == CheatSource::BuiltIn);
    CHECK(items[0].enabled);
    CHECK_FALSE(items[1].enabled);
    CHECK(items[0].version_note.empty());
    CHECK_FALSE(items[0].recommended); // not until they ship

    items = S::CheatItems(0x0004000000053F00ULL, {A::Other, A::NotFound}, {false, false});
    CHECK(items[0].version_note == "for USA, this game is EUR");
    CHECK_FALSE(items[0].unavailable);
    CHECK(items[1].unavailable);
    CHECK(items[1].tooltip == S::kNotFoundTip);
    CHECK(S::VersionNote(S::kHomeTitle) == "for USA, this copy is different");
}

// A copy's code read from a file outside the tree (never committed): AZAHARVR_SM3DL_CODE=the
// decompressed code.bin, AZAHARVR_SM3DL_SEGMENT_END=its code segment's end (0x3a2000 for USA).
// Skipped without them.
TEST_CASE("sm3dl: a copy's own code, when given", "[frame_xr][sm3dl]") {
    const char* path = std::getenv("AZAHARVR_SM3DL_CODE");
    const char* end_text = std::getenv("AZAHARVR_SM3DL_SEGMENT_END");
    if (path == nullptr || end_text == nullptr) {
        SUCCEED("no copy given");
        return;
    }
    std::ifstream file(path, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
    const uint32_t end = static_cast<uint32_t>(std::strtoul(end_text, nullptr, 0));
    REQUIRE(end > kBase);
    REQUIRE(bytes.size() >= end - kBase);
    bytes.resize(end - kBase);
    const S::Spots s = S::Locate({kBase, bytes}, end);
    INFO("cull: " << s.why_cull << " bars: " << s.why_bars);
    CHECK(s.CullOk());
    CHECK(s.BarsOk());
    const bool home = S::HomeLayout(s, S::Fix::WiderCulling) && S::HomeLayout(s, S::Fix::NoCutsceneBars);
    WARN("home layout: " << (home ? "yes" : "no") << ", cinema calls " << s.cinema.size());
}
