#pragma once

// Which of a model's levels of detail is drawn: StudioRender's choice
// (StudioRender.dll 0x2c004b50; docs/RENDERING.md#levels-of-detail), for the
// options' Geometric Detail.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>

namespace openbl::render {

// What the views' LOD choice goes by, once a frame.
struct LodView {
    std::array<float, 3> eye{};
    // The metric per unit of distance: 100 / (viewport height x proj[1][1]).
    // StudioRender projects two points a unit apart at the model's distance
    // and takes the viewport height times their distance in normalised
    // device coordinates as the model's size on screen; the metric is 100
    // over that.
    float metric_scale = 0.0f;
    // engine.dll's factor for StudioRender (game::lod_scale): 1 at High, 2 at Low.
    float factor = 1.0f;
    // Off (Geometric Detail at High): LOD 0 everywhere, OpenBL's.
    bool enabled = false;
};

// The distance from `eye` to a world-space box (0 inside it), as
// StudioRender measures it.
inline float box_distance(const std::array<float, 3>& eye, const std::array<float, 3>& mins,
                          const std::array<float, 3>& maxs) {
    float d2 = 0.0f;
    for (std::size_t k = 0; k < 3; ++k) {
        const float out = eye[k] < mins[k] ? mins[k] - eye[k] : eye[k] > maxs[k] ? eye[k] - maxs[k] : 0.0f;
        d2 += out * out;
    }
    return std::sqrt(d2);
}

// The LOD for `metric` (100 / the model's size on screen) among the VTX's
// switch points (LOD 0's first). A negative last switch point marks a
// shadow-only LOD, never drawn. With more than one drawn LOD the metric past
// LOD 1's switch point is stretched by `factor`; the LOD is the first whose
// next switch point is beyond the metric.
inline int studio_lod(std::span<const float> switch_points, float metric, float factor) {
    const int count = static_cast<int>(switch_points.size());
    if (count <= 1) {
        return 0;
    }
    const bool shadow_lod = switch_points[static_cast<std::size_t>(count - 1)] < 0.0f;
    if (count > (shadow_lod ? 2 : 1)) {
        metric = (metric - switch_points[1]) * factor + switch_points[1];
    }
    for (int lod = 0; lod < count - 1; ++lod) {
        if (switch_points[static_cast<std::size_t>(lod + 1)] > metric) {
            return lod;
        }
    }
    return shadow_lod ? count - 2 : count - 1;
}

// A model's LOD in `view`: 0 when the choice is off.
inline int studio_lod(const LodView& view, std::span<const float> switch_points, const std::array<float, 3>& mins,
                      const std::array<float, 3>& maxs) {
    if (!view.enabled || switch_points.size() <= 1) {
        return 0;
    }
    return studio_lod(switch_points, box_distance(view.eye, mins, maxs) * view.metric_scale, view.factor);
}

} // namespace openbl::render
