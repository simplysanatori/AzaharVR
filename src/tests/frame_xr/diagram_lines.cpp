// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharVR diaglines: the controller diagrams' leader lines (help_layout.h LayoutHelpDiagram)
// for every controller scheme and both pages: no two lines cross, none runs over a part (or a
// ring) its label does not point at or through another label, and no two labels overlap
// (CheckHelpDiagram), on the parts as each scheme's drawings put them.

#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <catch2/catch_test_macros.hpp>
#include "frame_xr/input/default_bindings.h"
#include "frame_xr/vis/controller_diagram.h"
#include "frame_xr/vis/help_content.h"
#include "frame_xr/vis/help_layout.h"
#include "frame_xr/vis/model_file.h"

using namespace FrameXr;
using namespace FrameXr::Vis;
using Input::ControllerScheme;

namespace {

struct Anchor {
    int hand;
    CtrlPart part;
    float x, y, x0, y0, x1, y1;
};

// Where each scheme's drawings put each part (help panel pixels, as panels.cpp HelpArtAnchors),
// measured from the models with the hidden test below: hand, part, the anchor, the bounds.
// (The Frame's from the on-device models, the others from SteamVR's.)
// The Frame's: as vis.cpp kFrameAnchors.
const std::vector<Anchor> kFrameDiagramAnchors = {
    {0, CtrlPart::Stick, 547, 431, 523, 406, 572, 455},
    {0, CtrlPart::Dpad, 473, 404, 441, 372, 506, 436},
    {0, CtrlPart::View, 518, 375, 505, 368, 532, 381},
    {0, CtrlPart::System, 497, 462, 485, 449, 509, 474},
    {0, CtrlPart::Bumper, 516, 190, 477, 167, 561, 218},
    {0, CtrlPart::Trigger, 523, 227, 482, 200, 560, 254},
    {0, CtrlPart::Grip, 532, 509, 522, 497, 542, 519},
    {1, CtrlPart::Stick, 693, 431, 668, 406, 717, 455},
    {1, CtrlPart::Menu, 722, 375, 708, 368, 735, 381},
    {1, CtrlPart::System, 743, 462, 731, 449, 755, 474},
    {1, CtrlPart::A, 769, 428, 756, 416, 781, 440},
    {1, CtrlPart::B, 790, 402, 777, 390, 802, 415},
    {1, CtrlPart::X, 743, 407, 731, 394, 755, 419},
    {1, CtrlPart::Y, 764, 381, 752, 369, 776, 393},
    {1, CtrlPart::Bumper, 724, 190, 679, 167, 763, 218},
    {1, CtrlPart::Trigger, 717, 227, 680, 200, 758, 254},
    {1, CtrlPart::Grip, 708, 509, 698, 497, 718, 519},
};
const std::vector<Anchor> kTouchDiagramAnchors = {
    {0, CtrlPart::Stick, 476, 366, 459, 348, 494, 385},
    {0, CtrlPart::Menu, 463, 420, 451, 408, 475, 432},
    {0, CtrlPart::X, 508, 415, 494, 401, 522, 429},
    {0, CtrlPart::Y, 536, 380, 522, 366, 550, 394},
    {0, CtrlPart::Trigger, 498, 217, 461, 180, 537, 254},
    {0, CtrlPart::Grip, 521, 504, 506, 485, 535, 520},
    {1, CtrlPart::Stick, 764, 366, 746, 348, 781, 385},
    {1, CtrlPart::System, 777, 420, 765, 408, 789, 432},
    {1, CtrlPart::A, 732, 415, 718, 401, 746, 429},
    {1, CtrlPart::B, 704, 380, 690, 366, 718, 394},
    {1, CtrlPart::Trigger, 742, 217, 703, 180, 779, 254},
    {1, CtrlPart::Grip, 719, 504, 705, 485, 734, 520},
};
const std::vector<Anchor> kFocus3DiagramAnchors = {
    {0, CtrlPart::Stick, 492, 381, 475, 365, 508, 395},
    {0, CtrlPart::Menu, 489, 411, 482, 405, 496, 417},
    {0, CtrlPart::X, 521, 409, 512, 400, 531, 417},
    {0, CtrlPart::Y, 535, 391, 526, 382, 545, 399},
    {0, CtrlPart::Trigger, 527, 250, 503, 219, 551, 280},
    {0, CtrlPart::Grip, 524, 472, 516, 455, 531, 487},
    {1, CtrlPart::Stick, 748, 381, 732, 365, 765, 395},
    {1, CtrlPart::System, 751, 411, 744, 405, 758, 417},
    {1, CtrlPart::A, 719, 409, 709, 400, 728, 417},
    {1, CtrlPart::B, 705, 391, 695, 382, 714, 399},
    {1, CtrlPart::Trigger, 713, 250, 689, 219, 737, 280},
    {1, CtrlPart::Grip, 716, 472, 709, 455, 724, 487},
};
const std::vector<Anchor> kIndexDiagramAnchors = {
    {0, CtrlPart::Stick, 480, 367, 465, 350, 495, 384},
    {0, CtrlPart::System, 537, 421, 530, 414, 544, 428},
    {0, CtrlPart::X, 556, 401, 545, 390, 566, 412},
    {0, CtrlPart::Y, 559, 372, 549, 361, 570, 382},
    {0, CtrlPart::Trigger, 475, 234, 450, 217, 500, 254},
    {0, CtrlPart::Grip, 558, 533, 552, 430, 567, 612},
    {0, CtrlPart::Trackpad, 522, 382, 502, 350, 543, 414},
    {1, CtrlPart::Stick, 760, 367, 745, 350, 775, 384},
    {1, CtrlPart::System, 703, 421, 696, 414, 710, 428},
    {1, CtrlPart::A, 684, 401, 674, 390, 695, 412},
    {1, CtrlPart::B, 681, 372, 670, 361, 691, 382},
    {1, CtrlPart::Trigger, 765, 234, 740, 217, 790, 254},
    {1, CtrlPart::Grip, 682, 534, 674, 432, 688, 612},
    {1, CtrlPart::Trackpad, 718, 382, 697, 350, 738, 414},
};

DiagramAnchors AnchorsOf(const std::vector<Anchor>& table) {
    DiagramAnchors an;
    for (const Anchor& a : table) {
        const auto p = static_cast<std::size_t>(a.part);
        an.at[a.hand][p] = DiagramPoint{a.x, a.y};
        an.bounds[a.hand][p] = {a.x0, a.y0, a.x1, a.y1};
    }
    return an;
}

const char* SchemeName(ControllerScheme s) {
    switch (s) {
    case ControllerScheme::Touch:
        return "Touch";
    case ControllerScheme::Index:
        return "Index";
    case ControllerScheme::Focus3:
        return "Focus3";
    default:
        return "Frame";
    }
}

const char* PartName(CtrlPart p) {
    static const char* const names[] = {"Stick",   "Dpad", "View",    "Menu", "System",
                                        "A",       "B",    "X",       "Y",    "Bumper",
                                        "Trigger", "Grip", "Trackpad"};
    return names[static_cast<int>(p)];
}

// A stand-in for Noto Sans, a little wide: every character 0.48 em, bold ones 0.51 (as vis.cpp).
float Measure(float size, bool bold, const std::string& text) {
    return static_cast<float>(text.size()) * size * (bold ? 0.51f : 0.48f);
}

} // namespace

TEST_CASE("Diagram lines: none cross, none over a part, no labels overlap", "[vishelp][pchelp]") {
    const std::pair<ControllerScheme, const std::vector<Anchor>*> schemes[] = {
        {ControllerScheme::Frame, &kFrameDiagramAnchors},
        {ControllerScheme::Touch, &kTouchDiagramAnchors},
        {ControllerScheme::Focus3, &kFocus3DiagramAnchors},
        {ControllerScheme::Index, &kIndexDiagramAnchors},
    };
    // The bindings that make labels longer: a changed D-pad direction (one, and all four).
    HelpBindings one = DefaultHelpBindings();
    one.buttons[Settings::NativeButton::Up] = "engine:sdl,button:3";
    HelpBindings all = one;
    all.buttons[Settings::NativeButton::Down] = "";
    all.buttons[Settings::NativeButton::Left] = "engine:frame_xr,button:1";
    all.buttons[Settings::NativeButton::Right] = "engine:frame_xr,button:0";
    using Common::AltCore::CoreKind;
    const std::pair<HelpBindings, CoreKind> shown[] = {{DefaultHelpBindings(), CoreKind::N3DS},
                                                       {one, CoreKind::N3DS},
                                                       {all, CoreKind::N3DS},
                                                       {DefaultHelpBindings(), CoreKind::GBA},
                                                       {DefaultHelpBindings(), CoreKind::GB}};
    for (const auto& [scheme, table] : schemes) {
        const DiagramAnchors an = AnchorsOf(*table);
        for (int faces = 0; faces < 3; faces++) {
            for (std::size_t s = 0; s < std::size(shown); s++) {
                HelpContext ctx;
                ctx.game_running = true;
                ctx.scheme = scheme;
                ctx.pc_faces = faces;
                ctx.face_by_position = faces != 0;
                ctx.console = shown[s].second;
                const HelpDiagram d = BuildHelpDiagram(shown[s].first, ctx);
                for (const DiagramPage& page : d.pages) {
                    const auto placed = LayoutHelpDiagram(page, an, Measure);
                    const DiagramFaults f = CheckHelpDiagram(placed, an);
                    INFO(SchemeName(scheme)
                         << ", " << page.name << ", faces " << faces << ", bindings " << s << ":\n"
                         << f.detail);
                    CHECK(placed.size() == page.labels.size());
                    CHECK(f.crossings == 0);
                    CHECK(f.over_parts == 0);
                    CHECK(f.through_labels == 0);
                    CHECK(f.overlaps == 0);
                    for (const DiagramPlaced& p : placed) {
                        INFO(p.label->lines.front().key);
                        CHECK(p.x0 >= 30.0f);
                        CHECK(p.x1 <= kDiagramPanelW - 30.0f);
                        CHECK(p.y0 >= kDiagramTop - 0.01f);
                        CHECK(p.y1 <= kDiagramBottom + 0.01f);
                    }
                }
            }
        }
    }
}

// Hidden: prints the tables above from the models. AZAHARVR_PCDIAG_STEAMVR
// is a SteamVR install, AZAHARVR_PCHELP_CACHE a scratch folder, AZAHARVR_FRAME_MODELS a folder
// with frame_controller_left.model and frame_controller_right.model.
TEST_CASE("Diagram lines: print the parts' places", "[.diaganchors]") {
    const char* steamvr = std::getenv("AZAHARVR_PCDIAG_STEAMVR");
    const char* cache = std::getenv("AZAHARVR_PCHELP_CACHE");
    const char* frame = std::getenv("AZAHARVR_FRAME_MODELS");
    for (const ControllerScheme scheme : {ControllerScheme::Frame, ControllerScheme::Touch,
                                          ControllerScheme::Focus3, ControllerScheme::Index}) {
        std::array<ModelFile, 2> files;
        std::string error;
        if (scheme == ControllerScheme::Frame) {
            if (frame == nullptr ||
                !LoadModelFile(std::string(frame) + "/frame_controller_left.model", files[0],
                               error) ||
                !LoadModelFile(std::string(frame) + "/frame_controller_right.model", files[1],
                               error)) {
                WARN("no Frame models: " << error);
                continue;
            }
        } else if (steamvr == nullptr || cache == nullptr ||
                   !ReadSchemeModelsFrom(scheme, {steamvr}, cache, files, error)) {
            WARN("no " << SchemeName(scheme) << " models: " << error);
            continue;
        }
        const SchemeHands hands = DrawSchemeHands(
            files[0], files[1], scheme, {kDiagramTopW, kDiagramTopH, kDiagramFrontW, 440, 40, 36});
        std::printf("const std::vector<Anchor> k%sDiagramAnchors = {\n", SchemeName(scheme));
        for (int h = 0; h < 2; h++) {
            for (std::size_t p = 0; p < kCtrlParts; p++) {
                const bool front = DiagramPartInFront(static_cast<CtrlPart>(p));
                const DiagramImage& img = front ? hands.front[h] : hands.top[h];
                const float ox = front ? DiagramFrontX(h) : DiagramTopX(h);
                const float oy = front ? DiagramFrontY(img.height) : kDiagramTopY;
                if (const auto& at = img.anchor[p]) {
                    const auto& b = img.bounds[p];
                    std::printf("    {%d, CtrlPart::%s, %.0f, %.0f, %.0f, %.0f, %.0f, %.0f},\n", h,
                                PartName(static_cast<CtrlPart>(p)), at->x + ox, at->y + oy,
                                b[0] + ox, b[1] + oy, b[2] + ox, b[3] + oy);
                }
            }
        }
        std::printf("};\n");
    }
}
