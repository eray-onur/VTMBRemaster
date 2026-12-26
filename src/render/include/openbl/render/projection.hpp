#pragma once

// The projections of OpenBL's views, with their depth reversed: 1 at the near
// plane, 0 at the far one (docs/RENDERING.md#depth). A float keeps its
// precision near 0, and a perspective's depth crowds towards its far end, so
// the far end is put where the precision is: what lies a tenth of a unit off
// a wall (the decals) stays before it at any distance. The device clears its
// depth to 0 and keeps the greater. The distance of a depth is
// p[3][2] / (depth + p[2][2]), as with a depth that is not reversed.

#include <glm/gtc/matrix_transform.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec4.hpp>

namespace openbl::render {

// `fovy` in radians; clip space's +Y is left up (Vulkan's is down: the caller flips it).
inline glm::mat4 perspective(float fovy, float aspect, float z_near, float z_far) {
    return glm::perspectiveRH_ZO(fovy, aspect, z_far, z_near);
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

} // namespace openbl::render
