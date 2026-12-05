// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "common/stereo_projection.h"

#include <algorithm>
#include <cmath>

namespace Common::StereoProjection {
namespace {

constexpr double kMinWSpanRatio = 1.02;
constexpr double kMinInvWDiff = 1e-9;
constexpr double kMinZDiff = 1e-6;

bool LinesMatch(const ProjectionLine& a, const ProjectionLine& b) {
    if (!a.valid || !b.valid) {
        return false;
    }
    const double da = std::fabs(a.a - b.a);
    const double db = std::fabs(a.b - b.b);
    const double b_scale = std::max({1.0, std::fabs(a.b), std::fabs(b.b)});
    return da <= 0.02 && db <= 0.05 * b_scale;
}

} // namespace

double ProjectionLine::SolveW(double z, double w_lo, double w_hi) const {
    if (!valid || std::fabs(b) < 1e-12) {
        return std::clamp(w_min > 0.0 ? w_min : 1.0, w_lo, w_hi);
    }
    const double denom = z - a;
    // Check sign consistency with `b`: if `denom` has the opposite sign of `b`, the depth lies
    // beyond infinity (behind far plane -> clamp to w_hi) or past camera (clamp to w_lo).
    if (b < 0.0) {
        // Standard perspective: z increases with w (z -> a as w -> inf, z < a for finite w)
        if (denom >= 0.0) {
            return w_hi;
        }
    } else {
        // Reversed-Z perspective: z decreases with w (z -> a as w -> inf, z > a for finite w)
        if (denom <= 0.0) {
            return w_hi;
        }
    }
    const double w = b / denom;
    if (!std::isfinite(w)) {
        return w_hi;
    }
    return std::clamp(w, w_lo, w_hi);
}

ProjectionLine FitRansacLine(std::span<const Sample> samples, double z_tolerance) {
    ProjectionLine best{};
    const std::size_t n = samples.size();
    if (n < 2) {
        return best;
    }

    // Gather valid positive-w samples range
    double w_min = 1e30;
    double w_max = 0.0;
    std::size_t valid_count = 0;
    for (const Sample& s : samples) {
        if (std::isfinite(s.w) && std::isfinite(s.z) && s.w > 0.0) {
            w_min = std::min(w_min, s.w);
            w_max = std::max(w_max, s.w);
            ++valid_count;
        }
    }
    if (valid_count < 2 || w_max < w_min * kMinWSpanRatio) {
        return best;
    }

    // Deterministic bounded pair search (at most 32 hypotheses -> O(32 * min(n, 64)) fast path)
    const std::size_t stride = std::max<std::size_t>(1u, n / 16u);
    const std::size_t eval_stride = std::max<std::size_t>(1u, n / 64u);
    uint32_t best_inliers = 0;
    double best_a = 0.0;
    double best_b = 0.0;
    double best_err = 1e30;

    std::size_t hypotheses = 0;
    for (std::size_t i = 0; i < n && hypotheses < 32; i += stride) {
        const Sample& p0 = samples[i];
        if (!std::isfinite(p0.w) || !std::isfinite(p0.z) || p0.w <= 0.0) {
            continue;
        }
        const double inv_w0 = 1.0 / p0.w;
        for (std::size_t j = i + stride; j < n && hypotheses < 32; j += stride) {
            const Sample& p1 = samples[j];
            if (!std::isfinite(p1.w) || !std::isfinite(p1.z) || p1.w <= 0.0) {
                continue;
            }
            const double inv_w1 = 1.0 / p1.w;
            const double dx = inv_w0 - inv_w1;
            const double dz = p0.z - p1.z;
            if (std::fabs(dx) < kMinInvWDiff || std::fabs(dz) < kMinZDiff) {
                continue;
            }
            ++hypotheses;
            const double b = dz / dx;
            const double a = p0.z - b * inv_w0;
            if (!std::isfinite(a) || !std::isfinite(b)) {
                continue;
            }
            uint32_t inliers = 0;
            double err_sum = 0.0;
            for (std::size_t k = 0; k < n; k += eval_stride) {
                const Sample& s = samples[k];
                if (!std::isfinite(s.w) || !std::isfinite(s.z) || s.w <= 0.0) {
                    continue;
                }
                const double err = std::fabs(s.z - (a + b / s.w));
                if (err <= z_tolerance) {
                    ++inliers;
                    err_sum += err;
                }
            }
            if (inliers > best_inliers || (inliers == best_inliers && err_sum < best_err)) {
                best_inliers = inliers;
                best_a = a;
                best_b = b;
                best_err = err_sum;
            }
        }
    }

    if (best_inliers < 2) {
        return best;
    }

    // Least-squares refinement over all inliers
    double sum_x = 0.0;
    double sum_z = 0.0;
    double sum_xx = 0.0;
    double sum_xz = 0.0;
    uint32_t refined_count = 0;
    double refined_w_min = 1e30;
    double refined_w_max = 0.0;
    for (const Sample& s : samples) {
        if (!std::isfinite(s.w) || !std::isfinite(s.z) || s.w <= 0.0) {
            continue;
        }
        const double inv_w = 1.0 / s.w;
        if (std::fabs(s.z - (best_a + best_b * inv_w)) <= z_tolerance) {
            sum_x += inv_w;
            sum_z += s.z;
            sum_xx += inv_w * inv_w;
            sum_xz += inv_w * s.z;
            refined_w_min = std::min(refined_w_min, s.w);
            refined_w_max = std::max(refined_w_max, s.w);
            ++refined_count;
        }
    }

    double final_a = best_a;
    double final_b = best_b;
    if (refined_count >= 2) {
        const double denom = static_cast<double>(refined_count) * sum_xx - sum_x * sum_x;
        if (std::fabs(denom) > 1e-18) {
            const double ls_b = (static_cast<double>(refined_count) * sum_xz - sum_x * sum_z) / denom;
            const double ls_a = (sum_z - ls_b * sum_x) / static_cast<double>(refined_count);
            if (std::isfinite(ls_a) && std::isfinite(ls_b) && std::fabs(ls_b) > 1e-12) {
                final_a = ls_a;
                final_b = ls_b;
            }
        }
    }

    best.valid = true;
    best.a = final_a;
    best.b = final_b;
    best.w_min = refined_w_min < 1e29 ? refined_w_min : w_min;
    best.w_max = refined_w_max > 0.0 ? refined_w_max : w_max;
    best.inliers = refined_count > 0 ? refined_count : best_inliers;
    return best;
}

double AlignWToReference(const ProjectionLine& ref, double w, double z, double z_tolerance,
                         double w_min_clamp, double w_max_clamp) {
    if (!ref.valid || !std::isfinite(w) || !std::isfinite(z) || w <= 0.0) {
        return w;
    }
    const double pred = ref.PredictZ(w);
    if (std::fabs(z - pred) <= z_tolerance) {
        return w;
    }
    return ref.SolveW(z, w_min_clamp, w_max_clamp);
}

void Tracker::Reset() {
    clusters = {};
    cluster_count = 0;
    reference = {};
    hold_counter = 0;
}

void Tracker::BeginFrame() {
    cluster_count = 0;
}

void Tracker::AddLine(const ProjectionLine& line, uint32_t weight) {
    if (!line.valid || weight == 0) {
        return;
    }
    const double span = line.w_min > 0.0 ? line.w_max / line.w_min : 1.0;
    for (std::size_t i = 0; i < cluster_count; ++i) {
        if (LinesMatch(clusters[i].line, line)) {
            Cluster& c = clusters[i];
            const double total_w = static_cast<double>(c.votes + weight);
            const double keep = static_cast<double>(c.votes) / total_w;
            const double add = static_cast<double>(weight) / total_w;
            c.line.a = c.line.a * keep + line.a * add;
            c.line.b = c.line.b * keep + line.b * add;
            c.line.w_min = std::min(c.line.w_min, line.w_min);
            c.line.w_max = std::max(c.line.w_max, line.w_max);
            c.line.inliers += line.inliers;
            c.votes += weight;
            c.span = std::max(c.span, span);
            return;
        }
    }
    if (cluster_count < kMaxClusters) {
        clusters[cluster_count++] = Cluster{line, weight, span};
    }
}

void Tracker::AddSamples(std::span<const Sample> samples, uint32_t weight, double z_tolerance) {
    const ProjectionLine line = FitRansacLine(samples, z_tolerance);
    if (line.valid) {
        AddLine(line, weight);
    }
}

void Tracker::EndFrame() {
    if (cluster_count == 0) {
        if (hold_counter > 0) {
            --hold_counter;
        } else {
            reference = {};
        }
        return;
    }
    // Select cluster with highest draw votes (tie-breaking on wider depth span)
    std::size_t best = 0;
    for (std::size_t i = 1; i < cluster_count; ++i) {
        if (clusters[i].votes > clusters[best].votes ||
            (clusters[i].votes == clusters[best].votes && clusters[i].span > clusters[best].span)) {
            best = i;
        }
    }
    reference = clusters[best].line;
    hold_counter = kHoldFrames;
}

} // namespace Common::StereoProjection
