// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

#include "frame_xr/vis/help_layout.h"

namespace FrameXr::Vis {

namespace {

struct Widest {
    float control = 0.0f;
    float action = 0.0f;
};

Widest Measure(const std::vector<HelpRow>& rows, float size, const TextMeasure& measure) {
    Widest w;
    for (const HelpRow& r : rows) {
        if (r.kind != HelpRow::Kind::Row) {
            continue;
        }
        w.control = std::max(w.control, measure(size, true, r.control));
        w.action = std::max(w.action, measure(size, false, r.action));
    }
    return w;
}

bool Fits(const Widest& w, const HelpColumnSpan& span) {
    return w.control + kHelpColumnGap + w.action <= span.x1 - span.x0;
}

} // namespace

HelpTextLayout LayoutHelpText(const HelpPage& page, const HelpColumnSpan& game_span,
                              const HelpColumnSpan& window_span, float max_size,
                              const TextMeasure& measure) {
    HelpTextLayout out;
    float size = max_size;
    while (true) {
        const Widest g = Measure(page.game, size, measure);
        const Widest w = Measure(page.window, size, measure);
        const bool fits = Fits(g, game_span) && Fits(w, window_span);
        if (fits || size <= kHelpMinTextSize) {
            out.size = size;
            out.fits = fits;
            out.game.action_x = game_span.x0 + g.control + kHelpColumnGap;
            out.window.action_x = window_span.x0 + w.control + kHelpColumnGap;
            return out;
        }
        size = std::max(kHelpMinTextSize, size - 0.5f);
    }
}

// ---- AzaharFrame ctrldiag -----------------------------------------------------------------------

float DiagramTopX(int hand) {
    return hand == 0 ? kDiagramPanelW * 0.5f - kDiagramTopGap * 0.5f - kDiagramTopW
                     : kDiagramPanelW * 0.5f + kDiagramTopGap * 0.5f;
}

float DiagramFrontX(int hand) {
    return DiagramTopX(hand) + (kDiagramTopW - kDiagramFrontW) * 0.5f;
}

float DiagramFrontY(int height) {
    return std::max(kDiagramTop, kDiagramTopY - 6.0f - static_cast<float>(height));
}

float DiagramLineWidth(const DiagramLine& l, const TextMeasure& measure) {
    const float indent = l.sub ? kDiagramSubIndent : 0.0f;
    if (l.heading) {
        return indent + measure(kDiagramLabelSize, true, l.key);
    }
    const std::string key = l.key.empty() ? std::string{} : l.key + ": ";
    return indent + measure(kDiagramLabelSize, l.title, key) +
           measure(kDiagramLabelSize, l.title, l.action);
}

namespace {

constexpr float kColumnGap = 18.0f; ///< between a column and the drawings
constexpr float kEdge = 36.0f;      ///< the nearest a label comes to the panel's side
constexpr float kBlockGap = 16.0f;
constexpr float kAttachGap = 10.0f; ///< between a leader's end and its label
constexpr float kPartInset = 3.0f;  ///< a line may graze a part's edge

// ---- Geometry ----

float Cross(const DiagramPoint& o, const DiagramPoint& a, const DiagramPoint& b) {
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

// Do the segments p0-p1 and q0-q1 cross (not merely touch at an end)?
bool SegmentsCross(const DiagramPoint& p0, const DiagramPoint& p1, const DiagramPoint& q0,
                   const DiagramPoint& q1) {
    constexpr float kEps = 1e-3f;
    const float d1 = Cross(q0, q1, p0), d2 = Cross(q0, q1, p1);
    const float d3 = Cross(p0, p1, q0), d4 = Cross(p0, p1, q1);
    return ((d1 > kEps && d2 < -kEps) || (d1 < -kEps && d2 > kEps)) &&
           ((d3 > kEps && d4 < -kEps) || (d3 < -kEps && d4 > kEps));
}

// Does the segment p-q pass through the inside of the box (x0, y0, x1, y1)? (Liang-Barsky)
bool SegmentInBox(const DiagramPoint& p, const DiagramPoint& q, float x0, float y0, float x1,
                  float y1) {
    if (x1 <= x0 || y1 <= y0) {
        return false;
    }
    float t0 = 0.0f, t1 = 1.0f;
    const float dx = q.x - p.x, dy = q.y - p.y;
    const float pk[4] = {-dx, dx, -dy, dy};
    const float qk[4] = {p.x - x0, x1 - p.x, p.y - y0, y1 - p.y};
    for (int i = 0; i < 4; i++) {
        if (pk[i] == 0.0f) {
            if (qk[i] <= 0.0f) {
                return false;
            }
            continue;
        }
        const float t = qk[i] / pk[i];
        if (pk[i] < 0.0f) {
            t0 = std::max(t0, t);
        } else {
            t1 = std::min(t1, t);
        }
        if (t0 >= t1) {
            return false;
        }
    }
    return true;
}

// The distance from c to the segment p-q.
float SegmentDistance(const DiagramPoint& p, const DiagramPoint& q, const DiagramPoint& c) {
    const float dx = q.x - p.x, dy = q.y - p.y;
    const float len2 = dx * dx + dy * dy;
    const float t =
        len2 > 0.0f ? std::clamp(((c.x - p.x) * dx + (c.y - p.y) * dy) / len2, 0.0f, 1.0f) : 0.0f;
    return std::hypot(p.x + dx * t - c.x, p.y + dy * t - c.y);
}

// Does the segment p-q pass over a part: near its mark `at`, within the circle that fits in its
// bounds (a little inside), at least kMarkZone (the dot drawn there, about 9 pixels in the
// menu, and a little more) and at most kPartZone? A line may cross a big part (the Index's
// trackpad, its long grip) away from its mark.
constexpr float kMarkZone = 12.0f, kPartZone = 18.0f;
bool SegmentOverPart(const DiagramPoint& p, const DiagramPoint& q, const DiagramPoint& at,
                     const std::array<float, 4>& b) {
    const float fit = std::min(b[2] - b[0], b[3] - b[1]) * 0.5f - kPartInset;
    return SegmentDistance(p, q, at) < std::clamp(fit, kMarkZone, kPartZone);
}

int LeaderHand(const DiagramLeader& l) {
    return l.dot.x < kDiagramPanelW * 0.5f ? 0 : 1;
}

bool PointsAt(const DiagramPlaced& p, int hand, CtrlPart part) {
    const auto& parts = p.label->parts;
    return (p.label->hand == 2 || p.label->hand == hand) &&
           std::find(parts.begin(), parts.end(), part) != parts.end();
}

// Does leader `l` of `p` pass over a part, or one of `rings` (not its own), it does not point
// at? A part is
// as SegmentOverPart or, with `boxes`, its whole bounds (the stricter test).
bool OverPart(const DiagramPlaced& p, const DiagramLeader& l, const DiagramAnchors& an,
              const std::vector<DiagramLeader>& rings, std::string* what = nullptr,
              bool boxes = false) {
    const float sx0 = std::min(l.from.x, l.to.x), sx1 = std::max(l.from.x, l.to.x);
    const float sy0 = std::min(l.from.y, l.to.y), sy1 = std::max(l.from.y, l.to.y);
    for (int h = 0; h < 2; h++) {
        for (std::size_t i = 0; i < kCtrlParts; i++) {
            const auto& b = an.bounds[h][i];
            if (!an.at[h][i] || b[2] < sx0 || b[0] > sx1 || b[3] < sy0 || b[1] > sy1 ||
                (h == LeaderHand(l) && PointsAt(p, h, static_cast<CtrlPart>(i)))) {
                continue;
            }
            if (boxes ? SegmentInBox(l.from, l.to, b[0] + kPartInset, b[1] + kPartInset,
                                     b[2] - kPartInset, b[3] - kPartInset)
                      : SegmentOverPart(l.from, l.to, *an.at[h][i], b)) {
                if (what != nullptr) {
                    *what = "part " + std::to_string(i) + " of hand " + std::to_string(h);
                }
                return true;
            }
        }
    }
    for (const DiagramLeader& r : rings) {
        if ((r.dot.x != l.dot.x || r.dot.y != l.dot.y) &&
            SegmentDistance(l.from, l.to, r.dot) < r.ring - kPartInset) {
            if (what != nullptr) {
                *what = "a ring";
            }
            return true;
        }
    }
    return false;
}

// ---- Leaders ----

// The middle of the parts of `hand` a label points at, if any of them shows.
std::optional<DiagramPoint> Centre(const DiagramAnchors& an, int hand,
                                   const std::vector<CtrlPart>& parts) {
    float x = 0.0f, y = 0.0f;
    int n = 0;
    for (const CtrlPart p : parts) {
        if (const auto& at = an.at[hand][static_cast<std::size_t>(p)]) {
            x += at->x;
            y += at->y;
            n++;
        }
    }
    if (n == 0) {
        return std::nullopt;
    }
    return DiagramPoint{x / n, y / n};
}

// For a group of parts (the face buttons): the radius of a ring round them, else 0.
float Ring(const DiagramAnchors& an, int hand, const std::vector<CtrlPart>& parts,
           const DiagramPoint& centre) {
    if (parts.size() < 2) {
        return 0.0f;
    }
    float r = 0.0f;
    for (const CtrlPart p : parts) {
        if (!an.at[hand][static_cast<std::size_t>(p)]) {
            continue;
        }
        const auto& b = an.bounds[hand][static_cast<std::size_t>(p)];
        for (const float bx : {b[0], b[2]}) {
            for (const float by : {b[1], b[3]}) {
                r = std::max(r, std::hypot(bx - centre.x, by - centre.y));
            }
        }
    }
    // The bounds' corners overstate a round button: a little inside them, a little out.
    return r * 0.92f + 4.0f;
}

// Where a leader from `p` meets the label: its side facing p, by the first line, or its top or
// bottom edge when p is above or below it.
DiagramPoint Attach(const DiagramPlaced& b, const DiagramPoint& p) {
    const float first = b.y0 + kDiagramLabelLine * 0.5f;
    if (p.x < b.x0 - kAttachGap) {
        return {b.x0 - kAttachGap, first};
    }
    if (p.x > b.x1 + kAttachGap) {
        return {b.x1 + kAttachGap, first};
    }
    const float x = std::clamp(p.x, b.x0 + 12.0f, b.x1 - 12.0f);
    return p.y < b.y0 ? DiagramPoint{x, b.y0 - kAttachGap * 0.5f}
                      : DiagramPoint{x, b.y1 + kAttachGap * 0.5f};
}

// The leaders of `p`: one from its parts (a ring's edge for a group) to the label, for its hand
// or, for the grips' label, each hand.
void Lead(DiagramPlaced& p, const DiagramAnchors& an) {
    p.leaders.clear();
    for (int h = 0; h < 2; h++) {
        if (p.label->hand != 2 && p.label->hand != h) {
            continue;
        }
        const auto centre = Centre(an, h, p.label->parts);
        if (!centre) {
            continue;
        }
        DiagramLeader l;
        l.dot = *centre;
        l.ring = Ring(an, h, p.label->parts, *centre);
        l.to = Attach(p, *centre);
        l.from = *centre;
        if (l.ring > 0.0f) {
            const float dx = l.to.x - centre->x, dy = l.to.y - centre->y;
            const float len = std::max(1.0f, std::hypot(dx, dy));
            l.from = {centre->x + dx / len * l.ring, centre->y + dy / len * l.ring};
        }
        p.leaders.push_back(l);
    }
}

// ---- Columns ----
// AzaharVR diaglines: each side's labels in the order whose straight leaders do not cross, run
// over a part they do not point at or through a label, and, of those, stay nearest level with
// what they point at. A column has a handful of labels, so every order is tried.

struct Block {
    DiagramPlaced placed;
    float want_y = 0.0f; ///< the middle of the parts it points at: where its first line wants
    float nudge = 0.0f;  ///< moved this much from there to keep a line clear (PlaceColumn)
};

// The blocks of `order`, top to bottom, each first line as near its want as the others allow:
// least squares, so blocks pushed together share the difference (pool adjacent violators),
// then all inside [kDiagramTop, kDiagramBottom].
void StackOrder(const std::vector<Block*>& order) {
    const std::size_t n = order.size();
    std::vector<float> off(n), want(n);
    float total = 0.0f;
    for (std::size_t i = 0; i < n; i++) {
        off[i] = total;
        want[i] = order[i]->want_y + order[i]->nudge - kDiagramLabelLine * 0.5f - total;
        total += order[i]->placed.y1 - order[i]->placed.y0 + kBlockGap;
    }
    total -= kBlockGap;
    // The tops less their offsets never decrease: the closest such sequence to the wants.
    struct Pool {
        float sum;
        std::size_t count;
        float Mean() const {
            return sum / static_cast<float>(count);
        }
    };
    std::vector<Pool> pools;
    for (std::size_t i = 0; i < n; i++) {
        pools.push_back({want[i], 1});
        while (pools.size() > 1 && pools[pools.size() - 2].Mean() > pools.back().Mean()) {
            pools[pools.size() - 2].sum += pools.back().sum;
            pools[pools.size() - 2].count += pools.back().count;
            pools.pop_back();
        }
    }
    const float lo = kDiagramTop;
    const float hi = std::max(lo, kDiagramBottom - total);
    std::size_t i = 0;
    for (const Pool& pool : pools) {
        const float z = std::clamp(pool.Mean(), lo, hi);
        for (std::size_t k = 0; k < pool.count; k++, i++) {
            const float h = order[i]->placed.y1 - order[i]->placed.y0;
            order[i]->placed.y0 = z + off[i];
            order[i]->placed.y1 = order[i]->placed.y0 + h;
        }
    }
}

constexpr float kFault = 1e7f; ///< a crossing, a line over a part or a ring, through a label
constexpr float kGraze = 1e4f; ///< a line over a part's bounds, away from its mark

// How untidy a column is: faults first, then lines over parts' bounds, then how
// far its first lines are from level with their parts. `fixed` are lines it must not cross.
float ColumnCost(const std::vector<Block*>& order, const DiagramAnchors& an,
                 const std::vector<std::array<DiagramPoint, 2>>& fixed,
                 std::vector<DiagramLeader>& rings,
                 float bound = std::numeric_limits<float>::infinity()) {
    float cost = 0.0f;
    rings.clear();
    for (Block* b : order) {
        Lead(b->placed, an);
        for (const DiagramLeader& l : b->placed.leaders) {
            if (l.ring > 0.0f) {
                rings.push_back(l);
            }
        }
        const float dy = b->placed.y0 + kDiagramLabelLine * 0.5f - b->want_y;
        cost += dy * dy;
    }
    // Past `bound` the rest no longer matters.
    for (std::size_t i = 0; i < order.size() && cost < bound; i++) {
        const DiagramPlaced& p = order[i]->placed;
        for (const DiagramLeader& l : p.leaders) {
            if (OverPart(p, l, an, rings)) {
                cost += kFault;
            } else if (OverPart(p, l, an, rings, nullptr, true)) {
                cost += kGraze;
            }
            for (const auto& f : fixed) {
                if (SegmentsCross(l.from, l.to, f[0], f[1])) {
                    cost += kFault;
                }
            }
            for (std::size_t j = 0; j < order.size(); j++) {
                const DiagramPlaced& q = order[j]->placed;
                if (j == i) {
                    continue;
                }
                if (SegmentInBox(l.from, l.to, q.x0, q.y0, q.x1, q.y1)) {
                    cost += kFault;
                }
                if (j > i) {
                    for (const DiagramLeader& m : q.leaders) {
                        if (SegmentsCross(l.from, l.to, m.from, m.to)) {
                            cost += kFault;
                        }
                    }
                }
            }
        }
    }
    return cost;
}

// Places a column: the tidiest order (ColumnCost), stacked (StackOrder). Ties keep the blocks
// in the order of their parts, top to bottom. When no order is clean, the best few are tried
// again with single blocks moved up or down (the others making room), a step at a time while
// that helps: a line can then pass over or under a part in its way.
void PlaceColumn(std::vector<Block>& col, const DiagramAnchors& an,
                 const std::vector<std::array<DiagramPoint, 2>>& fixed) {
    std::stable_sort(col.begin(), col.end(),
                     [](const Block& p, const Block& q) { return p.want_y < q.want_y; });
    const std::size_t n = col.size();
    std::vector<std::size_t> idx(n);
    for (std::size_t i = 0; i < n; i++) {
        idx[i] = i;
    }
    std::vector<Block*> order(n);
    std::vector<DiagramLeader> rings;
    const auto cost_of = [&](const std::vector<std::size_t>& by, float bound) {
        for (std::size_t i = 0; i < n; i++) {
            order[i] = &col[by[i]];
        }
        StackOrder(order);
        return ColumnCost(order, an, fixed, rings, bound);
    };
    constexpr float kAny = std::numeric_limits<float>::infinity();
    // Every order (up to kMaxTried labels), the best kNudged of them kept.
    constexpr std::size_t kMaxTried = 7;
    constexpr std::size_t kNudged = 4;
    std::vector<std::pair<float, std::vector<std::size_t>>> best;
    do {
        const float cost = cost_of(idx, best.size() < kNudged ? kAny : best.back().first);
        if (best.size() < kNudged || cost < best.back().first) {
            const auto at =
                std::upper_bound(best.begin(), best.end(), cost,
                                 [](float c, const std::pair<float, std::vector<std::size_t>>& b) {
                                     return c < b.first;
                                 });
            best.insert(at, {cost, idx});
            if (best.size() > kNudged) {
                best.pop_back();
            }
        }
    } while (n <= kMaxTried && std::next_permutation(idx.begin(), idx.end()));

    std::vector<std::size_t> chosen = best.front().second;
    std::vector<float> chosen_nudge(n, 0.0f);
    if (best.front().first >= kGraze) {
        float chosen_cost = best.front().first;
        constexpr float kStep = 12.0f, kReach = 240.0f;
        constexpr int kRounds = 8;
        for (const auto& [start_cost, by] : best) {
            for (Block& b : col) {
                b.nudge = 0.0f;
            }
            float cost = start_cost;
            for (int round = 0; round < kRounds && cost >= kGraze; round++) {
                float round_cost = cost;
                std::size_t move = n;
                float move_by = 0.0f;
                for (std::size_t i = 0; i < n; i++) {
                    Block& b = col[by[i]];
                    const float was = b.nudge;
                    for (float d = -kReach; d <= kReach; d += kStep) {
                        if (d == 0.0f) {
                            continue;
                        }
                        b.nudge = was + d;
                        const float c = cost_of(by, round_cost);
                        if (c < round_cost) {
                            round_cost = c;
                            move = i;
                            move_by = b.nudge;
                        }
                    }
                    b.nudge = was;
                }
                if (move == n) {
                    break;
                }
                col[by[move]].nudge = move_by;
                cost = round_cost;
            }
            if (cost < chosen_cost) {
                chosen_cost = cost;
                chosen = by;
                for (std::size_t i = 0; i < n; i++) {
                    chosen_nudge[i] = col[i].nudge;
                }
            }
        }
    }
    for (std::size_t i = 0; i < n; i++) {
        col[i].nudge = chosen_nudge[i];
    }
    cost_of(chosen, kAny);
    std::vector<Block> sorted;
    for (const std::size_t i : chosen) {
        sorted.push_back(std::move(col[i]));
    }
    col = std::move(sorted);
}

std::string Name(const DiagramPlaced& p) {
    return p.label->lines.empty() ? std::string{} : p.label->lines.front().key;
}

} // namespace

std::vector<DiagramPlaced> LayoutHelpDiagram(const DiagramPage& page, const DiagramAnchors& an,
                                             const TextMeasure& measure) {
    std::vector<Block> left, right, under;
    for (const DiagramLabel& label : page.labels) {
        const int hand = label.hand == 2 ? 0 : label.hand;
        const auto centre = label.parts.empty() ? std::nullopt : Centre(an, hand, label.parts);
        if (label.lines.empty() || !centre) {
            continue;
        }
        float width = 0.0f, height = 0.0f;
        for (std::size_t i = 0; i < label.lines.size(); i++) {
            width = std::max(width, DiagramLineWidth(label.lines[i], measure));
            height += kDiagramLabelLine + (label.lines[i].heading && i > 0 ? kDiagramHeadingGap : 0.0f);
        }
        Block b;
        b.placed.label = &label;
        b.want_y = centre->y;
        if (label.hand == 2) {
            b.placed.x0 = kDiagramPanelW * 0.5f - width * 0.5f;
            b.placed.y0 = kDiagramTopY + kDiagramTopH + 10.0f;
        } else if (label.hand == 0) {
            // A label too wide for its column keeps to the panel and comes nearer the drawing.
            b.placed.x0 = std::max(kEdge, DiagramTopX(0) - kColumnGap - width);
        } else {
            b.placed.x0 = std::min(kDiagramPanelW - kEdge - width,
                                   DiagramTopX(1) + kDiagramTopW + kColumnGap);
        }
        b.placed.x1 = b.placed.x0 + width;
        b.placed.y1 = b.placed.y0 + height;
        (label.hand == 2 ? under : label.hand == 0 ? left : right).push_back(std::move(b));
    }
    // The grips' label's lines, as they will about be (straight down from each grip to under the
    // drawings): the columns' lines keep clear of them.
    std::vector<std::array<DiagramPoint, 2>> fixed;
    for (const Block& b : under) {
        for (int h = 0; h < 2; h++) {
            if (const auto c = Centre(an, h, b.placed.label->parts)) {
                fixed.push_back({*c, DiagramPoint{c->x, b.placed.y0}});
            }
        }
    }
    PlaceColumn(left, an, fixed);
    PlaceColumn(right, an, fixed);

    std::vector<DiagramPlaced> out;
    for (auto* col : {&left, &right}) {
        for (Block& b : *col) {
            out.push_back(std::move(b.placed));
        }
    }
    // The grips' label: as high under the drawings as the columns let it be, its lines crossing
    // none of theirs (a column pushed down by a long label sends its last line under the
    // drawings).
    const auto clear = [&out, &an](DiagramPlaced& p) {
        Lead(p, an);
        for (const DiagramPlaced& q : out) {
            if (p.x0 < q.x1 + kBlockGap && q.x0 < p.x1 + kBlockGap && p.y0 < q.y1 + kBlockGap &&
                q.y0 < p.y1 + kBlockGap) {
                return false;
            }
            for (const DiagramLeader& l : q.leaders) {
                if (SegmentInBox(l.from, l.to, p.x0 - 8.0f, p.y0 - 8.0f, p.x1 + 8.0f, p.y1)) {
                    return false;
                }
                for (const DiagramLeader& m : p.leaders) {
                    if (SegmentsCross(l.from, l.to, m.from, m.to)) {
                        return false;
                    }
                }
            }
        }
        return true;
    };
    for (Block& b : under) {
        // Down as far as the footer, and a little to either side, the nearest place that is clear.
        const DiagramPlaced base = b.placed;
        DiagramPlaced& p = b.placed;
        bool found = false;
        for (float dy = 0.0f; !found && base.y1 + dy <= kDiagramBottom; dy += 2.0f) {
            for (const float dx : {0.0f, 12.0f, -12.0f, 24.0f, -24.0f, 36.0f, -36.0f, 48.0f, -48.0f}) {
                p = base;
                p.x0 += dx;
                p.x1 += dx;
                p.y0 += dy;
                p.y1 += dy;
                if (clear(p)) {
                    found = true;
                    break;
                }
            }
        }
        if (!found) {
            p = base;
        }
        Lead(p, an);
        out.push_back(std::move(p));
    }
    return out;
}

DiagramFaults CheckHelpDiagram(const std::vector<DiagramPlaced>& placed, const DiagramAnchors& an) {
    DiagramFaults f;
    std::vector<DiagramLeader> rings;
    for (const DiagramPlaced& p : placed) {
        for (const DiagramLeader& l : p.leaders) {
            if (l.ring > 0.0f) {
                rings.push_back(l);
            }
        }
    }
    const auto note = [&f](const std::string& s) { f.detail += s + "\n"; };
    for (std::size_t i = 0; i < placed.size(); i++) {
        const DiagramPlaced& p = placed[i];
        for (const DiagramLeader& l : p.leaders) {
            std::string what;
            if (OverPart(p, l, an, rings, &what)) {
                f.over_parts++;
                note(Name(p) + ": line over " + what);
            } else if (OverPart(p, l, an, rings, &what, true)) {
                f.grazes++;
                note(Name(p) + ": line over the bounds of " + what + " (not a fault)");
            }
        }
        for (std::size_t j = 0; j < placed.size(); j++) {
            if (j == i) {
                continue;
            }
            const DiagramPlaced& q = placed[j];
            if (j > i && p.x0 < q.x1 && q.x0 < p.x1 && p.y0 < q.y1 && q.y0 < p.y1) {
                f.overlaps++;
                note(Name(p) + " overlaps " + Name(q));
            }
            for (const DiagramLeader& l : p.leaders) {
                if (SegmentInBox(l.from, l.to, q.x0, q.y0, q.x1, q.y1)) {
                    f.through_labels++;
                    note(Name(p) + ": line through " + Name(q));
                }
                if (j > i) {
                    for (const DiagramLeader& m : q.leaders) {
                        if (SegmentsCross(l.from, l.to, m.from, m.to)) {
                            f.crossings++;
                            note(Name(p) + ": line crosses " + Name(q) + "'s");
                        }
                    }
                }
            }
        }
    }
    return f;
}

// AzaharVR pchelp
std::size_t HelpColumnBreak(const std::vector<HelpRow>& rows) {
    const std::size_t n = rows.size();
    const std::size_t half = (n + 1) / 2;
    if (n < 2) {
        return n;
    }
    const auto heading = [&](std::size_t i) {
        return i > 0 && i < n && rows[i].kind == HelpRow::Kind::Heading;
    };
    for (std::size_t d = 0; d <= 2; d++) {
        if (heading(half - std::min(d, half))) {
            return half - d;
        }
        if (heading(half + d)) {
            return half + d;
        }
    }
    return half;
}

} // namespace FrameXr::Vis

