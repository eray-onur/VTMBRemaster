#pragma once

// The projections of OpenBL's views, with their depth reversed: 1 at the near
// plane, 0 at the far one (docs/RENDERING.md#depth). A float keeps its
// precision near 0, and a perspective's depth crowds towards its far end, so
// the far end is put where the precision is: what lies a tenth of a unit off
// a wall (the decals) stays before it at any distance. The device clears its
// depth to 0 and keeps the greater. The distance of a depth is
// p[3][2] / (depth + p[2][2]), as with a depth that is not reversed.

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec4.hpp>

namespace openbl::render {

// `fovy` in radians; clip space's +Y is left up (Vulkan's is down: the caller flips it).
inline glm::mat4 perspective(float fovy, float aspect, float z_near, float z_far) {
    return glm::perspectiveRH_ZO(fovy, aspect, z_far, z_near);
}

// The player's view's near plane, in units from the eye.
inline constexpr float kNear = 2.0f;

// ...with the eye `height` units over or under a water surface: nearer, so
// that no part of the surface lies before it and is cut out of the view. A
// swimmer's eye floats two to five units over the water, and a strip along
// the bottom of the screen came and went as it bobbed. (Half the height
// clears it however the eye is turned, up to 120 degrees from the screen's
// bottom to its top.)
inline float near_over_water(float height) {
    return std::clamp(0.5f * std::abs(height), 0.1f, kNear);
}

// Moves a projection's near plane onto `plane` (view space; points with
// dot(plane, (p, 1)) >= 0 are kept) while keeping its far plane: oblique
// near-plane clipping (Lengyel), for this depth. Used to draw only what is
// above or below a water surface.
inline glm::mat4 oblique_projection(glm::mat4 projection, const glm::vec4& plane) {
    const glm::mat4 inverse = glm::inverse(projection);
    const glm::vec4 clip_plane = glm::transpose(inverse) * plane;
    const glm::vec4 corner = inverse * glm::vec4(clip_plane.x >= 0 ? 1.0f : -1.0f, clip_plane.y >= 0 ? 1.0f : -1.0f, 0.0f, 1.0f);
    const glm::vec4 w_row(projection[0][3], projection[1][3], projection[2][3], projection[3][3]);
    const glm::vec4 z_row = w_row - plane * (glm::dot(w_row, corner) / glm::dot(plane, corner));
    for (int c = 0; c < 4; ++c) {
        projection[c][2] = z_row[c];
    }
    return projection;
}

// What the reflection in water at height `z` shows, as a plane in the world
// (kept: dot(plane, (p, 1)) >= 0): what is above it, or, for an eye below it,
// what is under it. There it is a quarter of a unit under: what a map lays in
// the surface's own plane (Prelude II's bp_sewer_1 has sheets of black water
// there) would else be kept or clipped by the rounding, anew at each place of
// the eye, and hide the whole picture where kept.
inline glm::vec4 reflected_side(float z, bool eye_above) {
    return eye_above ? glm::vec4(0, 0, 1, -z) : glm::vec4(0, 0, -1, z - 0.25f);
}

// ...and the refraction: what is past the surface from the eye, with a unit
// of overlap to close the shore line, but never so much that the eye itself
// is past the plane (a near plane cannot lie behind the eye: the surface
// vanished for a frame as the eye came within a unit of it).
inline glm::vec4 refracted_side(float z, float eye_z) {
    const float overlap = std::min(1.0f, 0.5f * std::abs(eye_z - z));
    return eye_z >= z ? glm::vec4(0, 0, -1, z + overlap) : glm::vec4(0, 0, 1, overlap - z);
}

} // namespace openbl::render
