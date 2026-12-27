#pragma once

// Mesh helpers shared by the model renderers (header-only, so that the tests reach them).

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace openbl::render::detail {

// Area-weighted smooth vertex normals for an indexed triangle list, wound as
// the game's models are: clockwise seen from the front, so a triangle's
// normal is (c - a) x (b - a). Over the 4.5 million vertices of the game's
// models the stored normal lies along it (a mean dot product of 0.92; against
// it for 98.5% of them the other way round, as this was until 2026-12-27).
inline std::vector<std::array<float, 3>> smooth_normals(const std::vector<std::array<float, 3>>& positions,
                                                        const std::vector<std::uint32_t>& indices) {
    std::vector<std::array<float, 3>> acc(positions.size(), {0.0f, 0.0f, 0.0f});
    for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
        const auto& a = positions[indices[t]];
        const auto& b = positions[indices[t + 1]];
        const auto& c = positions[indices[t + 2]];
        const std::array<float, 3> ab{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const std::array<float, 3> ac{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const std::array<float, 3> n{ac[1] * ab[2] - ac[2] * ab[1], ac[2] * ab[0] - ac[0] * ab[2],
                                     ac[0] * ab[1] - ac[1] * ab[0]};
        for (std::size_t k = 0; k < 3; ++k) {
            auto& v = acc[indices[t + k]];
            v[0] += n[0];
            v[1] += n[1];
            v[2] += n[2];
        }
    }
    for (auto& v : acc) {
        const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        v = len > 0 ? std::array<float, 3>{v[0] / len, v[1] / len, v[2] / len} : std::array<float, 3>{0, 0, 1};
    }
    return acc;
}

} // namespace openbl::render::detail
