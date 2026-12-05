// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// Clean-room multi-projection stereo alignment engine (inspired by PCSX2 Stereoscopic's
// per-draw RANSAC projection fitting, draw-vote clustering, and stereo-only reference alignment).
//
// Fits perspective depth-to-reciprocal-W lines (`z = a + b / w`) across draws/polygons, clusters
// matching projections by draw votes, maintains a temporally stable world reference projection,
// and maps secondary projections (first-person weapons, skyboxes, reflections, overlays) into the
// reference projection's effective `w` for stereo horizontal shift without altering the Z-buffer.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Common::StereoProjection {

/// One vertex depth sample: clip-space `w > 0` and normalized depth `z_norm` in [0, 1].
struct Sample {
    double w = 0.0;
    double z = 0.0;
};

/// Fitted perspective depth relationship `z = a + b * (1 / w)`.
struct ProjectionLine {
    bool valid = false;
    double a = 0.0;
    double b = 0.0;
    double w_min = 0.0;
    double w_max = 0.0;
    uint32_t inliers = 0;

    /// Evaluates predicted `z` at `w`.
    constexpr double PredictZ(double w) const {
        return w > 0.0 ? (a + b / w) : a;
    }

    /// Solves `z = a + b / w` for `w`, clamped cleanly to `[w_lo, w_hi]`.
    double SolveW(double z, double w_lo = 1e-4, double w_hi = 1e7) const;
};

/// Fits a deterministic bounded RANSAC line `z = a + b / w` to `samples` and refines via
/// least-squares over inliers. Rejects degenerate/orthographic sample sets (`w_max / w_min < 1.02`
/// or flat `z`).
ProjectionLine FitRansacLine(std::span<const Sample> samples, double z_tolerance = 1.0 / 256.0);

/// Maps a vertex's `(w, z)` from a secondary projection into the reference projection's effective
/// `w` for stereo-only horizontal disparity. If `(w, z)` already lies on `ref` within `z_tolerance`,
/// returns `w` unchanged.
double AlignWToReference(const ProjectionLine& ref, double w, double z,
                         double z_tolerance = 1.0 / 256.0, double w_min_clamp = 1e-4,
                         double w_max_clamp = 1e7);

/// Frame-level multi-projection clusterer & temporal reference tracker.
class Tracker {
public:
    static constexpr std::size_t kMaxClusters = 12;
    static constexpr uint32_t kHoldFrames = 3;

    void Reset();

    /// Begins collecting draws/polygons for a new frame.
    void BeginFrame();

    /// Adds a fitted draw/polygon projection line to this frame's vote clusters.
    void AddLine(const ProjectionLine& line, uint32_t weight = 1);

    /// Convenience: fits a line from `samples` and adds it if valid.
    void AddSamples(std::span<const Sample> samples, uint32_t weight = 1,
                    double z_tolerance = 1.0 / 256.0);

    /// Finalizes the frame, picking the dominant cluster as the reference projection (or holding
    /// the previous reference for up to `kHoldFrames` across brief cuts/empty frames).
    void EndFrame();

    /// Dominant world reference projection (may be `!valid` before the first perspective frame).
    const ProjectionLine& Reference() const {
        return reference;
    }

    /// Number of distinct projection clusters observed in the last finalized frame.
    std::size_t ClusterCount() const {
        return cluster_count;
    }

    /// Stereo-only effective `w` aligned to the current reference projection.
    double AlignW(double w, double z, double z_tolerance = 1.0 / 256.0, double w_min_clamp = 1e-4,
                  double w_max_clamp = 1e7) const {
        return AlignWToReference(reference, w, z, z_tolerance, w_min_clamp, w_max_clamp);
    }

private:
    struct Cluster {
        ProjectionLine line{};
        uint64_t votes = 0;
        double span = 0.0;
    };

    std::array<Cluster, kMaxClusters> clusters{};
    std::size_t cluster_count = 0;
    ProjectionLine reference{};
    uint32_t hold_counter = 0;
};

} // namespace Common::StereoProjection
