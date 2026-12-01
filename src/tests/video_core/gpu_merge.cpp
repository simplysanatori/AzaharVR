// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame gpumerge: the switch AZAHARFRAME_GPU_MERGE and the decision when two passes may be
// open at once (video_core/gpu_merge.h), on the frame orders the desktop measured.

#include <optional>
#include <sstream>
#include <string>
#include <catch2/catch_test_macros.hpp>
#include "video_core/gpu_merge.h"

namespace GM = VideoCore::GpuMerge;

namespace {

/// A target by letter: a and b are the two eyes (1280x2560, colour and depth), A and B the same
/// framebuffers' colour-only versions, the others offscreen targets of their own sizes.
GM::Pass Target(char t) {
    GM::Pass p;
    p.game = true;
    p.area = {0, 0, 1200, 2000};
    p.width = 1280;
    p.height = 2560;
    switch (t) {
    case 'a':
    case 'A':
        p.color = 1;
        p.depth = t == 'a' ? 2 : 0;
        break;
    case 'b':
    case 'B':
        p.color = 3;
        p.depth = t == 'b' ? 4 : 0;
        break;
    default:
        p.color = 100 + static_cast<unsigned>(t);
        p.width = p.height = 32 + static_cast<unsigned>(t);
        p.area = {0, 0, p.width, p.height};
        break;
    }
    p.framebuffer = p.color * 16 + p.depth;
    p.render_pass = p.depth ? 7 : 8;
    return p;
}

/// Runs an order through the decision: letters are draws into that target, '|' work outside
/// passes (it ends what is open). Returns the passes begun, and of them on the eyes.
std::pair<int, int> Count(const std::string& order, bool eyes) {
    std::optional<GM::Pass> open, aside;
    int passes = 0, eye_passes = 0;
    const auto begin = [&](const GM::Pass& p) {
        ++passes;
        eye_passes += p.color == 1 || p.color == 3;
    };
    for (const char c : order) {
        if (c == ' ') {
            continue;
        }
        if (c == '|') {
            open.reset();
            aside.reset();
            continue;
        }
        const GM::Pass next = Target(c);
        if (open && !aside && open->framebuffer == next.framebuffer) {
            continue; // the same pass (RenderManager compares the whole pass first)
        }
        switch (GM::Decide(open ? &*open : nullptr, aside ? &*aside : nullptr, next, eyes)) {
        case GM::Step::Continue:
            break;
        case GM::Step::Switch:
            std::swap(*open, *aside);
            break;
        case GM::Step::Start:
            aside = open;
            open = next;
            begin(next);
            break;
        case GM::Step::Close:
            aside.reset();
            open = next;
            begin(next);
            break;
        case GM::Step::Begin:
            open = next;
            begin(next);
            break;
        }
    }
    return {passes, eye_passes};
}

} // namespace

TEST_CASE("gpu merge: the switch", "[gpumerge]") {
    REQUIRE(GM::Parse(nullptr) == GM::Flags{true, true}); // unset: on
    REQUIRE(GM::Parse("") == GM::Flags{true, true});
    REQUIRE(GM::Parse("1") == GM::Flags{true, true});
    REQUIRE(GM::Parse("0") == GM::Flags{false, false}); // as before
    REQUIRE(GM::Parse("eyes") == GM::Flags{true, false});
    REQUIRE(GM::Parse("fov,") == GM::Flags{false, true});
    REQUIRE(GM::Parse("nonsense") == GM::Flags{false, false});
}

TEST_CASE("gpu merge: areas", "[gpumerge]") {
    const GM::Area eye{0, 0, 1200, 2000};
    REQUIRE(GM::Inside(eye, eye));
    REQUIRE(GM::Inside(eye, {100, 200, 50, 50}));
    REQUIRE_FALSE(GM::Inside(eye, {0, 0, 1201, 2000}));
    REQUIRE_FALSE(GM::Inside(eye, {0, 1, 1200, 2000}));
    REQUIRE_FALSE(GM::Inside({100, 100, 50, 50}, eye));
}

TEST_CASE("gpu merge: which passes pair", "[gpumerge]") {
    const GM::Pass a = Target('a'), b = Target('b'), A = Target('A'), c = Target('c');
    REQUIRE(GM::Pairs(a, b));
    REQUIRE(GM::Pairs(A, Target('B')));
    REQUIRE_FALSE(GM::Pairs(a, Target('B'))); // other formats (render pass)
    REQUIRE_FALSE(GM::Pairs(a, A));           // the same colour image
    REQUIRE_FALSE(GM::Pairs(a, c));           // another size
    GM::Pass shared = b;
    shared.depth = a.depth; // one depth buffer for both
    REQUIRE_FALSE(GM::Pairs(a, shared));
    GM::Pass helper = b;
    helper.game = false; // a helper's pass (a conversion, a filter)
    REQUIRE_FALSE(GM::Pairs(a, helper));
    GM::Pass cleared = b;
    cleared.clear = true;
    REQUIRE_FALSE(GM::Pairs(a, cleared));
    // A run ends at a draw outside its pass's area, a third target, or one sampling either.
    GM::Pass wide = a;
    wide.area = {0, 0, 1280, 2560};
    REQUIRE(GM::Decide(&b, &a, wide, true) == GM::Step::Close);
    REQUIRE(GM::Decide(&b, &a, c, true) == GM::Step::Close);
    REQUIRE(GM::Decide(&b, &a, a, true) == GM::Step::Switch);
    REQUIRE(GM::Decide(&b, &a, b, true) == GM::Step::Continue);
    REQUIRE(GM::Decide(&a, nullptr, b, false) == GM::Step::Begin); // switched off
    REQUIRE(GM::Samples(a, b, b.depth));
    REQUIRE_FALSE(GM::Samples(a, b, c.color));
    REQUIRE_FALSE(GM::Samples(a, b, 0));
}

TEST_CASE("gpu merge: the measured frames", "[gpumerge]") {
    // Run s1 (desktop, drawn 5x), "one frame's order" lines; offscreen targets as letters c-o.
    const std::string land = "|a|b|c|d|ef|A|B|ghijklmnklABABABAB|o||";
    const std::string air = "|a|babab|A|B|cdefghijghABABAB|k|";
    REQUIRE(Count(land, false) == std::pair{27, 12}); // as the timer counted (27.0)
    REQUIRE(Count(land, true) == std::pair{21, 6});
    REQUIRE(Count(air, false) == std::pair{25, 14});
    REQUIRE(Count(air, true) == std::pair{18, 7});
}
