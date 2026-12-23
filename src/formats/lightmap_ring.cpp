#include "openbl/formats/lightmap_ring.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <utility>

namespace openbl::formats {

namespace {

constexpr float kTouch = 0.25f; // Units apart at most for two faces to touch.

float dot3(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross3(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
Vec3 along(const std::array<float, 4>& v) { return {v[0], v[1], v[2]}; }

struct Outline {
    std::uint32_t face = 0;
    std::vector<Vec3> points;
    std::vector<std::array<float, 4>> sides; // Each edge's plane: out of the face, distance.
    Vec3 mins{}, maxs{};
    Vec3 origin{}, step_s{}, step_t{}; // Luxel (0, 0)'s place, and a luxel's step along s and t.
    float luxel = 0;                   // The longer step's length.

    // How far outside the outline a point of its plane is (0 or less: inside).
    float outside(const Vec3& p) const {
        float d = -std::numeric_limits<float>::max();
        for (const auto& s : sides) {
            d = std::max(d, dot3(along(s), p) - s[3]);
        }
        return d;
    }
};

std::optional<Outline> outline_of(const BspFile& bsp, std::size_t f) {
    const BspFace& face = bsp.faces[f];
    if (face.dispinfo >= 0 || face.light_offset < 0 || face.style_count() == 0 || face.num_edges < 3 ||
        face.texinfo >= bsp.texinfos.size() || face.plane >= bsp.planes.size()) {
        return std::nullopt;
    }
    Outline o;
    o.face = static_cast<std::uint32_t>(f);
    o.points = bsp.face_polygon(face);
    const BspPlane& plane = bsp.planes[face.plane];
    // Where the plane and the two lightmap coordinates meet.
    const BspTexInfo& ti = bsp.texinfos[face.texinfo];
    const Vec3 s = along(ti.lightmap_vecs[0]), t = along(ti.lightmap_vecs[1]);
    const Vec3 tn = cross3(t, plane.normal), ns = cross3(plane.normal, s), st = cross3(s, t);
    const float det = dot3(s, tn);
    if (std::abs(det) < 1e-9f) {
        return std::nullopt;
    }
    const float s0 = static_cast<float>(face.lightmap_mins[0]) - ti.lightmap_vecs[0][3];
    const float t0 = static_cast<float>(face.lightmap_mins[1]) - ti.lightmap_vecs[1][3];
    Vec3 centre{};
    o.mins = o.maxs = o.points[0];
    for (std::size_t k = 0; k < 3; ++k) {
        o.origin[k] = (tn[k] * s0 + ns[k] * t0 + st[k] * plane.dist) / det;
        o.step_s[k] = tn[k] / det;
        o.step_t[k] = ns[k] / det;
        for (const Vec3& p : o.points) {
            o.mins[k] = std::min(o.mins[k], p[k]);
            o.maxs[k] = std::max(o.maxs[k], p[k]);
            centre[k] += p[k] / static_cast<float>(o.points.size());
        }
    }
    o.luxel = std::sqrt(std::max(dot3(o.step_s, o.step_s), dot3(o.step_t, o.step_t)));
    for (std::size_t i = 0; i < o.points.size(); ++i) {
        const Vec3& a = o.points[i];
        const Vec3& b = o.points[(i + 1) % o.points.size()];
        Vec3 n = cross3({b[0] - a[0], b[1] - a[1], b[2] - a[2]}, plane.normal);
        const float length = std::sqrt(dot3(n, n));
        if (length < 1e-4f) {
            continue;
        }
        float d = 0;
        for (float& c : n) {
            c /= length;
        }
        d = dot3(n, a);
        if (dot3(n, centre) > d) { // Wound the other way.
            n = {-n[0], -n[1], -n[2]};
            d = -d;
        }
        o.sides.push_back({n[0], n[1], n[2], d});
    }
    return o.sides.size() < 3 ? std::nullopt : std::optional(std::move(o));
}

bool touch(const Outline& a, const Outline& b) {
    for (std::size_t k = 0; k < 3; ++k) {
        if (a.mins[k] > b.maxs[k] + kTouch || b.mins[k] > a.maxs[k] + kTouch) {
            return false;
        }
    }
    // Two convex outlines in a plane are apart if a side of one has all of
    // the other outside it.
    const auto apart = [](const Outline& x, const Outline& y) {
        return std::any_of(x.sides.begin(), x.sides.end(), [&](const std::array<float, 4>& s) {
            return std::all_of(y.points.begin(), y.points.end(),
                               [&](const Vec3& p) { return dot3(along(s), p) - s[3] > kTouch; });
        });
    };
    return !apart(a, b) && !apart(b, a);
}

bool same_way(const std::array<float, 4>& a, const std::array<float, 4>& b) {
    const Vec3 u = along(a), v = along(b);
    return dot3(u, v) > 0.999f * std::sqrt(dot3(u, u) * dot3(v, v));
}

} // namespace

std::vector<std::vector<LightmapRingSource>> lightmap_ring_sources(const BspFile& bsp) {
    std::vector<std::vector<LightmapRingSource>> rings(bsp.faces.size());
    // The faces by brush model and plane: a door's face is no part of the
    // wall it is flush with.
    std::vector<std::size_t> model_of(bsp.faces.size(), 0);
    for (std::size_t m = 0; m < bsp.models.size(); ++m) {
        const auto first = static_cast<std::size_t>(std::max(bsp.models[m].first_face, 0));
        const auto count = static_cast<std::size_t>(std::max(bsp.models[m].num_faces, 0));
        for (std::size_t f = first; f < std::min(first + count, bsp.faces.size()); ++f) {
            model_of[f] = m;
        }
    }
    std::map<std::pair<std::size_t, std::uint16_t>, std::vector<Outline>> planes;
    for (std::size_t f = 0; f < bsp.faces.size(); ++f) {
        if (auto o = outline_of(bsp, f)) {
            planes[{model_of[f], bsp.faces[f].plane}].push_back(std::move(*o));
        }
    }
    struct Best {
        LightmapRingSource source;
        float outside = std::numeric_limits<float>::max();
    };
    std::vector<Best> best;
    for (const auto& [key, group] : planes) {
        for (const Outline& a : group) {
            const BspFace& face = bsp.faces[a.face];
            const BspTexInfo& ta = bsp.texinfos[face.texinfo];
            const std::int32_t w = face.lightmap_size[0], h = face.lightmap_size[1];
            best.clear();
            for (const Outline& b : group) {
                if (a.face == b.face || !touch(a, b)) {
                    continue;
                }
                if (best.empty()) {
                    for (std::int32_t y = -1; y <= h + 1; ++y) {
                        for (std::int32_t x = -1; x <= w + 1; x += (y < 0 || y > h || x > w) ? 1 : w + 2) {
                            best.push_back({{x, y, 0, 0, 0, false}, std::numeric_limits<float>::max()});
                        }
                    }
                }
                const BspFace& other = bsp.faces[b.face];
                const BspTexInfo& tb = bsp.texinfos[other.texinfo];
                const bool frame = same_way(ta.texture_vecs[0], tb.texture_vecs[0]) &&
                                   same_way(ta.texture_vecs[1], tb.texture_vecs[1]);
                for (Best& r : best) {
                    Vec3 p{};
                    for (std::size_t k = 0; k < 3; ++k) {
                        p[k] = a.origin[k] + a.step_s[k] * static_cast<float>(r.source.x) +
                               a.step_t[k] * static_cast<float>(r.source.y);
                    }
                    // A lightmap runs up to a luxel past its face's outline.
                    const float outside = std::max(b.outside(p), 0.0f);
                    if (outside > b.luxel || outside >= r.outside) {
                        continue;
                    }
                    constexpr float kSlack = 0.02f;
                    const float s = dot3(along(tb.lightmap_vecs[0]), p) + tb.lightmap_vecs[0][3] -
                                    static_cast<float>(other.lightmap_mins[0]);
                    const float t = dot3(along(tb.lightmap_vecs[1]), p) + tb.lightmap_vecs[1][3] -
                                    static_cast<float>(other.lightmap_mins[1]);
                    const auto smax = static_cast<float>(other.lightmap_size[0]);
                    const auto tmax = static_cast<float>(other.lightmap_size[1]);
                    if (s < -kSlack || t < -kSlack || s > smax + kSlack || t > tmax + kSlack) {
                        continue;
                    }
                    r.outside = outside;
                    r.source.face = b.face;
                    r.source.s = std::clamp(s, 0.0f, smax);
                    r.source.t = std::clamp(t, 0.0f, tmax);
                    r.source.same_frame = frame;
                }
            }
            for (const Best& r : best) {
                if (r.outside < std::numeric_limits<float>::max()) {
                    rings[a.face].push_back(r.source);
                }
            }
        }
    }
    return rings;
}

void extend_lightmap_ring(std::span<std::array<float, 3>> block, std::span<std::uint8_t> known, std::size_t w,
                          std::size_t h) {
    const std::size_t stride = w + 2;
    const auto extend = [&](std::size_t to, std::size_t from, std::size_t next) {
        if (!known[to]) {
            for (std::size_t c = 0; c < 3; ++c) {
                block[to][c] = 2.0f * block[from][c] - block[next][c];
            }
        }
    };
    for (std::size_t y = 1; y <= h; ++y) {
        const std::size_t row = y * stride;
        extend(row, row + 1, row + std::min<std::size_t>(2, w));
        extend(row + w + 1, row + w, row + std::max<std::size_t>(w, 2) - 1);
    }
    // Then the rows over and under, corners and all.
    for (std::size_t x = 0; x < stride; ++x) {
        extend(x, stride + x, std::min<std::size_t>(2, h) * stride + x);
        extend((h + 1) * stride + x, h * stride + x, (std::max<std::size_t>(h, 2) - 1) * stride + x);
    }
}

} // namespace openbl::formats
