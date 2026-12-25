// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR dq8: Dragon Quest VIII's Culling Follows Head, the pure part (frame_xr/dq8_fixes.h,
// frame_xr/cull_turn.h), over made-up code with the same instructions round each spot (no game
// code here), and against the renderer's own math for the turn and the margins.

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <vector>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "frame_xr/dq8_fixes.h"

namespace D = FrameXr::Dq8;
namespace T = FrameXr::CullTurn;

namespace {

constexpr uint32_t kBase = 0x100000;
constexpr uint32_t kSize = 0x4000; // the code segment: four pages

struct Image {
    std::vector<uint32_t> w;
    uint32_t call = 0, builder = 0;

    explicit Image(uint32_t shift = 0) : w(kSize / 4, 0x0) {
        builder = kBase + 0x400 + shift;
        Put(builder, {0xe5900004, 0xe1a00000, 0xe92d47f0, 0xe1a04001, 0xe1a06000, 0xe2811f52,
                      0xed2d8b02, 0xe24dd0a0, 0xe28d0060, 0xeb000100, 0xe28650e8, 0xe2847f6a,
                      0xe1a00004, 0xeb000200, 0xeeb08a40, 0xe1a00004, 0xeb000300});
        const uint32_t start = kBase + 0x100 + shift;
        call = start + 6 * 4;
        Put(start, {0xe5950004, 0xe5901054, 0xe3510000, 0x0a000002, 0xe8bd4070, 0xe2800008,
                    D::EncodeB(call, builder), 0xe8bd8070});
        // Something else at the segment's end, before the room the stub needs.
        Put(kBase + kSize - D::kCaveBytes - D::kCaveSlack - 4, {0xe12fff1e});
    }
    void Put(uint32_t addr, std::initializer_list<uint32_t> words) {
        uint32_t a = addr;
        for (const uint32_t x : words) {
            w[(a - kBase) / 4] = x;
            a += 4;
        }
    }
    uint32_t At(uint32_t addr) const {
        return w[(addr - kBase) / 4];
    }
    D::Code Code() const {
        return {kBase, {reinterpret_cast<const uint8_t*>(w.data()), w.size() * 4}};
    }
    D::Spots Locate() const {
        return D::Locate(Code(), kBase + kSize);
    }
    void Apply(const std::vector<std::pair<uint32_t, uint32_t>>& writes) {
        for (const auto& [a, v] : writes) {
            w[(a - kBase) / 4] = v;
        }
    }
    std::vector<uint32_t> Now(const std::vector<D::Write>& words) const {
        std::vector<uint32_t> out;
        for (const auto& x : words) {
            out.push_back(At(x.addr));
        }
        return out;
    }
};

// The renderer's (rasterizer_accelerated.cpp, mode 3), copied: the game's view rows f, inv_view.
void MatrixTranspose(float m[16], const float src[16]) {
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            m[i * 4 + j] = src[j * 4 + i];
        }
    }
}
void MatrixMultiply(float m[16], const float a[16], const float b[16]) {
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            m[i * 4 + j] = a[j] * b[i * 4] + a[j + 4] * b[i * 4 + 1] + a[j + 8] * b[i * 4 + 2] +
                           a[j + 12] * b[i * 4 + 3];
        }
    }
}
std::array<float, 12> RendererView(const std::array<float, 12>& view,
                                   const std::array<float, 16>& inv_view) {
    float f[16] = {};
    for (int i = 0; i < 12; i++) {
        f[i] = view[static_cast<std::size_t>(i)];
    }
    f[15] = 1.0f;
    float v[16], v2[16], v3[16];
    MatrixTranspose(v, f);
    for (int i = 0; i < 16; i++) {
        v2[i] = inv_view[static_cast<std::size_t>(i)];
    }
    v2[12] = v2[13] = v2[14] = 0.f;
    MatrixMultiply(v3, v2, v);
    MatrixTranspose(f, v3);
    std::array<float, 12> out{};
    for (int i = 0; i < 12; i++) {
        out[static_cast<std::size_t>(i)] = f[i];
    }
    return out;
}

/// immersive.cpp FillInverseView's rotation part, for a head turned by quaternion q.
std::array<float, 16> InverseView(float qx, float qy, float qz, float qw) {
    const float x2 = qx + qx, y2 = qy + qy, z2 = qz + qz;
    const float xx2 = qx * x2, xy2 = qx * y2, xz2 = qx * z2;
    const float yy2 = qy * y2, yz2 = qy * z2, zz2 = qz * z2;
    const float sx2 = qw * x2, sy2 = qw * y2, sz2 = qw * z2;
    const float r[16] = {1 - (yy2 + zz2), xy2 + sz2,       xz2 - sy2,       0.f,
                         xy2 - sz2,       1 - (xx2 + zz2), yz2 + sx2,       0.f,
                         xz2 + sy2,       yz2 - sx2,       1 - (xx2 + yy2), 0.f,
                         0.f,             0.f,             0.f,             1.f};
    std::array<float, 16> inv{};
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            inv[static_cast<std::size_t>(i * 4 + j)] = r[j * 4 + i];
        }
    }
    return inv;
}
std::array<float, 16> HeadYawPitch(float yaw_deg, float pitch_deg) {
    // yaw about y, then pitch about x: q = qy * qx
    const float hy = yaw_deg * 3.14159265f / 360.0f, hp = pitch_deg * 3.14159265f / 360.0f;
    const float ay = std::sin(hy), wy = std::cos(hy), ax = std::sin(hp), wx = std::cos(hp);
    return InverseView(wy * ax, ay * wx, -ay * ax, wy * wx);
}

// A camera as the game's in Farebury (a view looking down a little, camera-relative, and the
// 3DS's sideways projection: row 0 the picture's up and down, row 1 across).
constexpr std::array<float, 12> kView{-0.996926f, 0.0f,      -0.0783471f, -15.93f,
                                      -0.0303495f, 0.921923f, 0.386182f,  115.97f,
                                      0.0722300f, 0.387373f,  -0.919089f, -751.23f};
constexpr std::array<float, 16> kProjection{0, 2.92076f, 0, 0, -1.75246f, 0, 0, 0,
                                            0, 0,        1.00001f, 1.00001f, 0, 0, -1, 0};

std::array<float, 4> Clip(const std::array<float, 12>& v, const std::array<float, 16>& p,
                          const std::array<float, 3>& world) {
    std::array<float, 4> eye{};
    for (int i = 0; i < 3; i++) {
        eye[static_cast<std::size_t>(i)] =
            v[static_cast<std::size_t>(i * 4)] * world[0] +
            v[static_cast<std::size_t>(i * 4 + 1)] * world[1] +
            v[static_cast<std::size_t>(i * 4 + 2)] * world[2] + v[static_cast<std::size_t>(i * 4 + 3)];
    }
    eye[3] = 1.0f;
    std::array<float, 4> c{};
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            c[static_cast<std::size_t>(i)] +=
                p[static_cast<std::size_t>(i * 4 + j)] * eye[static_cast<std::size_t>(j)];
        }
    }
    return c;
}

/// Whether the 3DS's clip x and y are on view, each divided by the margin drawn that way first.
bool OnView(const std::array<float, 4>& c, float div_x = 1.0f, float div_y = 1.0f) {
    return c[3] > 0 && std::abs(c[0] / div_x) <= c[3] && std::abs(c[1] / div_y) <= c[3];
}

} // namespace

TEST_CASE("dq8: the spots are found by their instructions", "[frame_xr][dq8]") {
    for (const uint32_t shift : {0u, 0x40u}) {
        const Image img(shift);
        const D::Spots s = img.Locate();
        REQUIRE(s.Ok());
        CHECK(s.call == img.call);
        CHECK(s.builder == img.builder);
        CHECK(s.cave == kBase + kSize - D::kCaveBytes);
        CHECK_FALSE(D::HomeLayout(s));
    }
}

TEST_CASE("dq8: not found when a spot is missing, doubled, or the room isn't free",
          "[frame_xr][dq8]") {
    Image img;
    img.Put(img.builder + 4 * 5, {0xe2811f53}); // the builder's view at another place
    CHECK(img.Locate().why.find("builder found 0") != std::string::npos);

    Image twice;
    twice.Put(kBase + 0x800, {0xe5950004, 0xe5901054, 0xe3510000, 0x0a000002, 0xe8bd4070,
                              0xe2800008, 0xea000000, 0xe8bd8070});
    CHECK(twice.Locate().why.find("found 2") != std::string::npos);

    Image elsewhere;
    elsewhere.Put(elsewhere.call, {D::EncodeB(elsewhere.call, kBase + 0x1000)});
    CHECK_FALSE(elsewhere.Locate().Ok());

    Image busy; // a cheat's code just before the stub's room
    busy.Put(kBase + kSize - D::kCaveBytes - 0x20, {0xe12fff1e});
    CHECK(busy.Locate().why.find("no room") != std::string::npos);

    // In the room itself: found (a state saved with the stub in), but nothing written over it.
    Image taken;
    taken.Put(kBase + kSize - 0x80, {0xe12fff1e});
    const D::Spots s = taken.Locate();
    REQUIRE(s.Ok());
    const auto words = D::Words(s, D::Block({}));
    CHECK(D::Decide(words, taken.Now(words), true).kind == D::Step::Kind::Refuse);
}

TEST_CASE("dq8: the stub's own offsets", "[frame_xr][dq8]") {
    const auto stub = D::CullStub(0x53bf00, 0x1241dc);
    // adr r12, block: pc (+8) plus its immediate is the block.
    CHECK(stub[4] == 0xe28fc0b4);
    CHECK(4 * 4 + 8 + 0xb4 == D::kBlockOffset);
    // vldr s8, [r12, #36] and s9, [r12, #40]: the block's a and b, after R's nine.
    CHECK((stub[5] & 0xff) * 4 == 36);
    CHECK((stub[6] & 0xff) * 4 == 40);
    // The loop reads R's rows (vldmia r12!, s0-s2) three times: after it r12 has moved 36.
    CHECK(stub[27] == 0xecbc0a03);
    CHECK(stub[26] == 0xe3a03003);
    // bl builder, and the frame it builds the copy in fits the camera's fields it reads.
    CHECK(stub[D::kStubCallIndex] == FrameXr::Sm3dl::EncodeBl(0x53bf00 + 48 * 4, 0x1241dc));
    CHECK(stub[1] == 0xe24ddf9a); // sub sp, sp, #0x268: past +0x260 (4 bytes)
    CHECK(stub[22] == 0xe58d2260);
}

TEST_CASE("dq8: on, again after a state load, off, and a foreign word", "[frame_xr][dq8]") {
    Image img;
    const D::Spots s = img.Locate();
    REQUIRE(s.Ok());
    const T::View turned{T::FromInverseView(HeadYawPitch(40, 0)), 1.4f, 1.3f, true};
    auto words = D::Words(s, D::Block(turned));
    REQUIRE(words.size() == D::kStubWords + D::kBlockWords + 1);
    CHECK(words.back().addr == img.call);

    auto step = D::Decide(words, img.Now(words), true);
    REQUIRE(step.kind == D::Step::Kind::Write);
    img.Apply(step.writes);
    CHECK(img.At(img.call) == D::EncodeB(img.call, s.cave));
    CHECK(std::bit_cast<float>(img.At(s.cave + D::kBlockOffset + 36)) ==
          Catch::Approx(1.0f / 1.3f));
    CHECK(std::bit_cast<float>(img.At(s.cave + D::kBlockOffset + 40)) ==
          Catch::Approx(1.0f / 1.4f));
    CHECK(D::Decide(words, img.Now(words), true).kind == D::Step::Kind::Nothing);

    // Found again with the patch in (a state saved with it on).
    const D::Spots again = img.Locate();
    REQUIRE(again.Ok());
    CHECK(again.call == s.call);
    CHECK(again.builder == s.builder);

    // The head moves: only the block.
    const T::View other{T::FromInverseView(HeadYawPitch(-30, 10)), 1.4f, 1.3f, true};
    words = D::Words(s, D::Block(other));
    step = D::Decide(words, img.Now(words), true);
    REQUIRE(step.kind == D::Step::Kind::Write);
    for (const auto& [a, v] : step.writes) {
        CHECK(D::InBlock(s, a));
    }
    img.Apply(step.writes);

    // Off: every word back.
    step = D::Decide(words, img.Now(words), false);
    img.Apply(step.writes);
    const Image fresh;
    CHECK(img.w == fresh.w);

    // A word that is neither: nothing written.
    img.Put(s.cave + 8, {0x12345678});
    step = D::Decide(words, img.Now(words), true);
    CHECK(step.kind == D::Step::Kind::Refuse);
    CHECK(step.writes.empty());
}

TEST_CASE("dq8: the turn is the renderer's, V' = R V", "[frame_xr][dq8]") {
    for (const auto& [yaw, pitch] : std::vector<std::pair<float, float>>{
             {0, 0}, {40, 0}, {-40, 0}, {30, 15}, {-35, -20}, {90, 0}}) {
        const auto inv = HeadYawPitch(yaw, pitch);
        const auto want = RendererView(kView, inv);
        const auto got =
            D::StubCamera(kView, kProjection, D::Block({T::FromInverseView(inv), 1, 1, true}))
                .view;
        for (std::size_t i = 0; i < 12; i++) {
            CHECK(got[i] == Catch::Approx(want[i]).margin(1e-4));
        }
    }
    // The identity leaves the view as it is.
    const auto same = T::TurnedView(kView, T::kNoTurn);
    for (std::size_t i = 0; i < 12; i++) {
        CHECK(same[i] == kView[i]);
    }
}

TEST_CASE("dq8: what the picture shows after a head turn is inside the cull frustum",
          "[frame_xr][dq8]") {
    // Points round the camera, in the world (the view is camera-relative: the camera at
    // -R^T t). Each one the renderer puts on view (turned, with the margins) must be inside
    // what the stub hands the builder; and a 40 degree turn must show some the game's own
    // frustum left out.
    const float fx = 1.4f, fy = 1.25f;
    for (const float yaw : {40.0f, -40.0f, 30.0f}) {
        const auto inv = HeadYawPitch(yaw, 10.0f);
        const auto drawn_view = RendererView(kView, inv);
        const auto cull =
            D::StubCamera(kView, kProjection, D::Block({T::FromInverseView(inv), fx, fy, true}));
        int shown = 0, left_out_before = 0;
        for (int i = -40; i <= 40; i++) {
            for (int j = -20; j <= 20; j++) {
                for (const float d : {200.0f, 800.0f}) {
                    // A direction from the camera, in the world.
                    const float a = static_cast<float>(i) * 0.05f, b = static_cast<float>(j) * 0.05f;
                    const std::array<float, 3> cam_dir{a * d, b * d, -d};
                    // world = R^T (eye - t), eye = cam_dir
                    std::array<float, 3> world{};
                    for (int k = 0; k < 3; k++) {
                        float x = 0;
                        for (int r = 0; r < 3; r++) {
                            x += kView[static_cast<std::size_t>(r * 4 + k)] *
                                 (cam_dir[static_cast<std::size_t>(r)] -
                                  kView[static_cast<std::size_t>(r * 4 + 3)]);
                        }
                        world[static_cast<std::size_t>(k)] = x;
                    }
                    // The renderer: the clip divided by the margins (3DS x is up and down).
                    if (!OnView(Clip(drawn_view, kProjection, world), fy, fx)) {
                        continue;
                    }
                    shown++;
                    CHECK(OnView(Clip(cull.view, cull.projection, world)));
                    left_out_before += OnView(Clip(kView, kProjection, world)) ? 0 : 1;
                }
            }
        }
        CHECK(shown > 100);
        CHECK(left_out_before > 20);
    }
}

TEST_CASE("dq8: the margins go to the right rows", "[frame_xr][dq8]") {
    const auto c =
        D::StubCamera(kView, kProjection, D::Block({T::kNoTurn, 1.5f /*across*/, 1.2f, false}));
    CHECK(c.projection[1] == Catch::Approx(kProjection[1] / 1.2f)); // row 0: up and down
    CHECK(c.projection[4] == Catch::Approx(kProjection[4] / 1.5f)); // row 1: across
    for (std::size_t i = 8; i < 16; i++) {
        CHECK(c.projection[i] == kProjection[i]);
    }
}

TEST_CASE("dq8: the view held through a pause or a state load", "[frame_xr][dq8]") {
    T::Hold hold;
    T::Published p;
    p.view = {T::FromInverseView(HeadYawPitch(20, 0)), 1.4f, 1.4f, true};
    p.count = 1;
    CHECK(T::Needed(hold.Step(p)));
    // Not published any more (paused): kept for 120 VBlanks.
    for (int i = 0; i < 100; i++) {
        CHECK(T::Needed(hold.Step(p)));
    }
    // A moment of nothing needed (a state load): kept for 60.
    T::Published flat;
    flat.count = 2;
    for (int i = 0; i < 30; i++) {
        flat.count++;
        CHECK(T::Needed(hold.Step(flat)));
    }
    for (int i = 0; i < 40; i++) {
        flat.count++;
        hold.Step(flat);
    }
    CHECK_FALSE(T::Needed(hold.Step(flat)));
    CHECK_FALSE(T::Needed(T::View{}));
}

TEST_CASE("dq8: the Cheats entry", "[frame_xr][dq8]") {
    using A = D::Availability;
    auto items = D::CheatItems(D::kEurTitle, A::Home, true);
    REQUIRE(items.size() == 1);
    CHECK(items[0].name == "Culling Follows Head");
    CHECK(items[0].tooltip == "Draws what the game leaves out where you look.");
    CHECK(items[0].enabled);
    CHECK_FALSE(items[0].recommended);
    CHECK(items[0].version_note.empty());
    CHECK(items[0].source == FrameXr::Menu::CheatSource::BuiltIn);

    items = D::CheatItems(D::kUsaTitle, A::Other, false);
    REQUIRE(items.size() == 1);
    CHECK(items[0].version_note == "for EUR, this game is USA");
    CHECK_FALSE(items[0].enabled);

    items = D::CheatItems(D::kUsaTitle, A::NotFound, true);
    REQUIRE(items.size() == 1);
    CHECK(items[0].unavailable);
    CHECK_FALSE(items[0].enabled);

    CHECK(D::CheatItems(D::kEurTitle, A::Unknown, true).empty());
    CHECK(D::CheatItems(0x0004000000054000ULL, A::Home, true).empty());

    CHECK(D::Wanted(0, A::Home));
    CHECK_FALSE(D::Wanted(0, A::Other));
    CHECK(D::Wanted(1, A::Other));
    CHECK_FALSE(D::Wanted(2, A::Home));
    CHECK_FALSE(D::Wanted(1, A::NotFound));
}
