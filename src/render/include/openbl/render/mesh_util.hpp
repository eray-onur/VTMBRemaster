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

// The tangents a model without any needs for a normal map: at each vertex the
// way the texture's u runs over the triangles round it, by their area, square
// to the normal; w is the side its v runs to (cross(normal, tangent) * w), as
// in the tangents the game's models store. Zero where the texture has no
// extent (the shader then takes the normal alone).
inline std::vector<std::array<float, 4>> texture_tangents(const std::vector<std::array<float, 3>>& positions,
                                                          const std::vector<std::array<float, 3>>& normals,
                                                          const std::vector<std::array<float, 2>>& uvs,
                                                          const std::vector<std::uint32_t>& indices) {
    using V = std::array<float, 3>;
    const auto dot = [](const V& a, const V& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    std::vector<V> along_u(positions.size(), V{}), along_v(positions.size(), V{});
    for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
        const std::uint32_t i[3] = {indices[t], indices[t + 1], indices[t + 2]};
        const float u1 = uvs[i[1]][0] - uvs[i[0]][0], v1 = uvs[i[1]][1] - uvs[i[0]][1];
        const float u2 = uvs[i[2]][0] - uvs[i[0]][0], v2 = uvs[i[2]][1] - uvs[i[0]][1];
        const float det = u1 * v2 - u2 * v1;
        if (std::abs(det) < 1e-12f) {
            continue;
        }
        V s{}, r{}, e1{}, e2{};
        for (std::size_t k = 0; k < 3; ++k) {
            e1[k] = positions[i[1]][k] - positions[i[0]][k];
            e2[k] = positions[i[2]][k] - positions[i[0]][k];
            s[k] = (e1[k] * v2 - e2[k] * v1) / det;
            r[k] = (e2[k] * u1 - e1[k] * u2) / det;
        }
        const V n{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        const float area = std::sqrt(dot(n, n)), ls = std::sqrt(dot(s, s)), lr = std::sqrt(dot(r, r));
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t k = 0; k < 3; ++k) {
                along_u[i[c]][k] += ls > 0 ? s[k] / ls * area : 0.0f;
                along_v[i[c]][k] += lr > 0 ? r[k] / lr * area : 0.0f;
            }
        }
    }
    std::vector<std::array<float, 4>> out(positions.size(), {0.0f, 0.0f, 0.0f, 0.0f});
    for (std::size_t v = 0; v < out.size(); ++v) {
        const V& n = normals[v];
        V t = along_u[v];
        const float d = dot(n, t);
        for (std::size_t k = 0; k < 3; ++k) {
            t[k] -= n[k] * d;
        }
        const float len = std::sqrt(dot(t, t));
        if (!(len > 0)) {
            continue;
        }
        const V side{n[1] * t[2] - n[2] * t[1], n[2] * t[0] - n[0] * t[2], n[0] * t[1] - n[1] * t[0]};
        out[v] = {t[0] / len, t[1] / len, t[2] / len, dot(side, along_v[v]) < 0 ? -1.0f : 1.0f};
    }
    return out;
}

} // namespace openbl::render::detail
