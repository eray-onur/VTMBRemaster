#include "openbl/render/openness.hpp"

#include "openbl/core/jobs.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <unordered_map>

namespace openbl::render {

namespace {

using formats::Vec3;

glm::vec3 vec(const Vec3& v) { return {v[0], v[1], v[2]}; }
Vec3 arr(const glm::vec3& v) { return {v.x, v.y, v.z}; }

// The rays of the half space over +Z, spread by the cosine, the same for
// every point: neighbouring points then differ by what is there and not by
// their rays.
const std::array<glm::vec3, kOpennessRays>& rays() {
    static const std::array<glm::vec3, kOpennessRays> kRays = [] {
        std::array<glm::vec3, kOpennessRays> out;
        for (std::size_t i = 0; i < kOpennessRays; ++i) {
            const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(kOpennessRays);
            const float a = 2.39996323f * static_cast<float>(i); // The golden angle.
            const float r = std::sqrt(u);
            out[i] = {r * std::cos(a), r * std::sin(a), std::sqrt(1.0f - u)};
        }
        return out;
    }();
    return kRays;
}

// The axes of a frame with `n` for its Z (Duff et al. 2017).
glm::mat3 frame(const glm::vec3& n) {
    const float s = n.z >= 0.0f ? 1.0f : -1.0f;
    const float a = -1.0f / (s + n.z), b = n.x * n.y * a;
    return {glm::vec3(1.0f + s * n.x * n.x * a, s * b, -s * n.x), glm::vec3(b, s + n.y * n.y * a, -n.y), n};
}

float hides(float distance) { return std::max(1.0f - distance / kOpennessReach, 0.0f); }

float solid_from(const formats::BspFile& bsp, std::int32_t node, const Vec3& a, const Vec3& b, float ta, float tb,
                 int depth) {
    while (node >= 0 && depth++ < 256 && static_cast<std::size_t>(node) < bsp.nodes.size()) {
        const formats::BspNode& n = bsp.nodes[static_cast<std::size_t>(node)];
        const formats::BspPlane& p = bsp.planes[static_cast<std::size_t>(n.plane)];
        const float da = p.normal[0] * a[0] + p.normal[1] * a[1] + p.normal[2] * a[2] - p.dist;
        const float db = p.normal[0] * b[0] + p.normal[1] * b[1] + p.normal[2] * b[2] - p.dist;
        if ((da >= 0) == (db >= 0)) {
            node = n.children[da >= 0 ? 0 : 1];
            continue;
        }
        const float t = da / (da - db);
        const Vec3 mid{a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
        const float tm = ta + (tb - ta) * t;
        const float near = solid_from(bsp, n.children[da >= 0 ? 0 : 1], a, mid, ta, tm, depth);
        return near < tm ? near : solid_from(bsp, n.children[da >= 0 ? 1 : 0], mid, b, tm, tb, depth);
    }
    if (node < 0) {
        const auto leaf = static_cast<std::size_t>(-static_cast<std::int64_t>(node) - 1);
        if (leaf < bsp.leafs.size() && (bsp.leafs[leaf].contents & formats::contents::Solid) != 0) {
            return ta;
        }
    }
    return tb;
}

bool in_solid(const formats::BspFile& bsp, const glm::vec3& p) {
    return (bsp.leafs[bsp.leaf_at(arr(p))].contents & formats::contents::Solid) != 0;
}

// A placed tree with its way back, for many rays.
struct Placed {
    const PlacedTree* prop = nullptr;
    glm::mat3 back{1.0f};
    glm::vec3 at{};
};
Placed placed(const PlacedTree& prop) {
    const glm::mat4 m = glm::make_mat4(prop.transform.data());
    return {&prop, glm::transpose(glm::mat3(m)), glm::vec3(m[3])};
}

bool near_box(const glm::vec3& p, const Vec3& mins, const Vec3& maxs, float reach) {
    const glm::vec3 d = glm::max(glm::max(vec(mins) - p, p - vec(maxs)), glm::vec3(0.0f));
    return glm::dot(d, d) < reach * reach;
}

// How far off the first of `props` stops a ray, `most` if none does.
float props_distance(std::span<const Placed> props, const glm::vec3& from, const glm::vec3& direction, float most) {
    const glm::vec3 inv = 1.0f / direction;
    for (const Placed& p : props) {
        const glm::vec3 t0 = (vec(p.prop->mins) - from) * inv, t1 = (vec(p.prop->maxs) - from) * inv;
        const glm::vec3 lo = glm::min(t0, t1), hi = glm::max(t0, t1);
        if (glm::max(glm::max(lo.x, lo.y), glm::max(lo.z, 0.0f)) > glm::min(glm::min(hi.x, hi.y), glm::min(hi.z, most))) {
            continue;
        }
        TriangleTree::Hit hit;
        if (p.prop->tree->first(arr(p.back * (from - p.at)), arr(p.back * direction), most, hit)) {
            most = hit.distance;
        }
    }
    return most;
}

} // namespace

float solid_distance(const formats::BspFile& bsp, const Vec3& from, const Vec3& direction, float most) {
    if (bsp.nodes.empty() || bsp.models.empty()) {
        return most;
    }
    const Vec3 to{from[0] + direction[0] * most, from[1] + direction[1] * most, from[2] + direction[2] * most};
    return solid_from(bsp, bsp.models[0].head_node, from, to, 0.0f, most, 0);
}

TriangleTree::TriangleTree(std::span<const Vec3> positions, std::span<const std::uint32_t> indices) {
    triangles_.reserve(indices.size() / 3);
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const glm::vec3 a = vec(positions[indices[i]]), b = vec(positions[indices[i + 1]]),
                        c = vec(positions[indices[i + 2]]);
        if (glm::length(glm::cross(b - a, c - a)) > 1e-6f) {
            triangles_.push_back({arr(a), arr(b - a), arr(c - a), static_cast<std::uint32_t>(i / 3)});
        }
    }
    if (!triangles_.empty()) {
        nodes_.reserve(triangles_.size());
        split(0, static_cast<std::uint32_t>(triangles_.size()));
    }
}

void TriangleTree::split(std::uint32_t first, std::uint32_t count) {
    const std::size_t at = nodes_.size();
    nodes_.emplace_back();
    glm::vec3 lo(INFINITY), hi(-INFINITY), clo(INFINITY), chi(-INFINITY);
    const auto centre = [](const Triangle& t) { return vec(t.a) + (vec(t.ab) + vec(t.ac)) / 3.0f; };
    for (std::uint32_t i = first; i < first + count; ++i) {
        const Triangle& t = triangles_[i];
        const glm::vec3 a = vec(t.a), b = a + vec(t.ab), c = a + vec(t.ac);
        lo = glm::min(lo, glm::min(a, glm::min(b, c)));
        hi = glm::max(hi, glm::max(a, glm::max(b, c)));
        clo = glm::min(clo, centre(t));
        chi = glm::max(chi, centre(t));
    }
    nodes_[at].lo = arr(lo);
    nodes_[at].hi = arr(hi);
    if (count <= 4) {
        nodes_[at].first = first;
        nodes_[at].count = count;
        return;
    }
    // Parted where the two boxes' faces, each times what it holds, come to the
    // least (Wald 2007), of 15 places along the longest way; in halves where
    // that parts nothing.
    const glm::vec3 size = chi - clo;
    const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
    constexpr std::size_t kBins = 16;
    struct Bin {
        glm::vec3 lo{INFINITY}, hi{-INFINITY};
        std::uint32_t count = 0;
        void take(const glm::vec3& l, const glm::vec3& h, std::uint32_t c) {
            lo = glm::min(lo, l);
            hi = glm::max(hi, h);
            count += c;
        }
        float cost() const {
            const glm::vec3 s = hi - lo;
            return count == 0 ? 0.0f : (s.x * s.y + s.y * s.z + s.z * s.x) * static_cast<float>(count);
        }
    };
    const auto bin_of = [&](const Triangle& t) {
        return std::min(static_cast<std::size_t>((centre(t)[axis] - clo[axis]) / std::max(size[axis], 1e-6f) * kBins),
                        kBins - 1);
    };
    std::array<Bin, kBins> bins{};
    for (std::uint32_t i = first; i < first + count; ++i) {
        const Triangle& t = triangles_[i];
        const glm::vec3 a = vec(t.a), b = a + vec(t.ab), c = a + vec(t.ac);
        bins[bin_of(t)].take(glm::min(a, glm::min(b, c)), glm::max(a, glm::max(b, c)), 1);
    }
    std::array<float, kBins> above{};
    Bin rest;
    for (std::size_t i = kBins; i-- > 1;) {
        rest.take(bins[i].lo, bins[i].hi, bins[i].count);
        above[i] = rest.cost();
    }
    std::size_t part = 0;
    float least = INFINITY;
    rest = {};
    for (std::size_t i = 1; i < kBins; ++i) {
        rest.take(bins[i - 1].lo, bins[i - 1].hi, bins[i - 1].count);
        if (rest.count > 0 && rest.count < count && rest.cost() + above[i] < least) {
            least = rest.cost() + above[i];
            part = i;
        }
    }
    std::uint32_t half = count / 2;
    if (part > 0) {
        const auto middle = std::partition(triangles_.begin() + first, triangles_.begin() + first + count,
                                           [&](const Triangle& t) { return bin_of(t) < part; });
        half = static_cast<std::uint32_t>(middle - triangles_.begin()) - first;
    }
    split(first, half);
    nodes_[at].first = static_cast<std::uint32_t>(nodes_.size());
    split(first + half, count - half);
}

bool TriangleTree::first(const Vec3& from, const Vec3& direction, float most, Hit& hit, const Vec3* but) const {
    if (nodes_.empty()) {
        return false;
    }
    // (Plain floats: some tens of millions of boxes are asked as a map loads.)
    const float ox = from[0], oy = from[1], oz = from[2], dx = direction[0], dy = direction[1], dz = direction[2];
    const auto over = [](float d) { return 1.0f / (std::abs(d) > 1e-12f ? d : 1e-12f); };
    const float ix = over(dx), iy = over(dy), iz = over(dz);
    const auto larger = [](float a, float b) { return a > b ? a : b; };
    const auto smaller = [](float a, float b) { return a < b ? a : b; };
    // Where the ray enters a box; `most` or more: not before what is met already.
    const auto enters = [&](const Node& n) {
        const float x0 = (n.lo[0] - ox) * ix, x1 = (n.hi[0] - ox) * ix;
        const float y0 = (n.lo[1] - oy) * iy, y1 = (n.hi[1] - oy) * iy;
        const float z0 = (n.lo[2] - oz) * iz, z1 = (n.hi[2] - oz) * iz;
        const float in = larger(larger(smaller(x0, x1), smaller(y0, y1)), larger(smaller(z0, z1), 0.0f));
        const float out = smaller(smaller(larger(x0, x1), larger(y0, y1)), larger(z0, z1));
        return in <= out ? in : INFINITY;
    };
    bool any = false;
    struct Waiting {
        std::uint32_t node;
        float at;
    };
    std::array<Waiting, 64> stack;
    std::size_t depth = 0;
    std::uint32_t at = 0;
    if (enters(nodes_[0]) >= most) {
        return false;
    }
    while (true) {
        const Node& n = nodes_[at];
        for (std::uint32_t i = n.first; i < n.first + n.count; ++i) {
            const Triangle& t = triangles_[i];
            const float px = dy * t.ac[2] - dz * t.ac[1], py = dz * t.ac[0] - dx * t.ac[2], pz = dx * t.ac[1] - dy * t.ac[0];
            const float det = t.ab[0] * px + t.ab[1] * py + t.ab[2] * pz;
            if (std::abs(det) < 1e-9f) {
                continue;
            }
            const float inv = 1.0f / det;
            const float sx = ox - t.a[0], sy = oy - t.a[1], sz = oz - t.a[2];
            const float u = (sx * px + sy * py + sz * pz) * inv;
            if (u < 0.0f || u > 1.0f) {
                continue;
            }
            const float qx = sy * t.ab[2] - sz * t.ab[1], qy = sz * t.ab[0] - sx * t.ab[2], qz = sx * t.ab[1] - sy * t.ab[0];
            const float v = (dx * qx + dy * qy + dz * qz) * inv;
            if (v < 0.0f || u + v > 1.0f) {
                continue;
            }
            const float along = (t.ac[0] * qx + t.ac[1] * qy + t.ac[2] * qz) * inv;
            if (along <= 0.0f || along >= most) {
                continue;
            }
            if (but) {
                const glm::vec3 b = vec(*but) - vec(t.a);
                const auto at_corner = [&](const glm::vec3& c) { return glm::dot(b - c, b - c) < 0.0025f; };
                if (at_corner(glm::vec3(0.0f)) || at_corner(vec(t.ab)) || at_corner(vec(t.ac))) {
                    continue;
                }
            }
            most = along;
            hit = {along, t.index};
            any = true;
        }
        if (n.count == 0) {
            std::uint32_t near = at + 1, far = n.first;
            float near_at = enters(nodes_[near]), far_at = enters(nodes_[far]);
            if (far_at < near_at) {
                std::swap(near, far);
                std::swap(near_at, far_at);
            }
            if (near_at < most) {
                if (far_at < most && depth < stack.size()) {
                    stack[depth++] = {far, far_at};
                }
                at = near;
                continue;
            }
        }
        while (depth > 0 && stack[depth - 1].at >= most) {
            --depth;
        }
        if (depth == 0) {
            return any;
        }
        at = stack[--depth].node;
    }
}

OpennessPoints openness_points(std::span<const Vec3> positions, std::span<const Vec3> normals,
                               std::span<const std::uint32_t> indices, const TriangleTree& tree,
                               core::JobPool& pool) {
    OpennessPoints out;
    out.of.resize(positions.size());
    glm::vec3 lo(INFINITY), hi(-INFINITY);
    for (const Vec3& p : positions) {
        lo = glm::min(lo, vec(p));
        hi = glm::max(hi, vec(p));
    }
    const float cell = positions.empty() ? 1.0f
                                         : std::clamp(glm::length(hi - lo) / 48.0f, OpennessPoints::kPointCell,
                                                      OpennessPoints::kPointCellMost);
    struct Key {
        std::array<std::int32_t, 6> k{};
        bool operator==(const Key&) const = default;
    };
    struct Hash {
        std::size_t operator()(const Key& key) const {
            std::size_t h = 1469598103934665603ull;
            for (const std::int32_t v : key.k) {
                h = (h ^ static_cast<std::uint32_t>(v)) * 1099511628211ull;
            }
            return h;
        }
    };
    std::unordered_map<Key, std::uint32_t, Hash> seen;
    // The faces about each place, for whether a ray sets off into the model.
    std::unordered_map<Key, std::vector<std::uint32_t>, Hash> about;
    const auto place = [&](const Vec3& p, float cell = 1.0f / 32.0f) {
        Key key;
        for (std::size_t c = 0; c < 3; ++c) {
            key.k[c] = static_cast<std::int32_t>(std::lround(p[c] / cell));
        }
        return key;
    };
    std::vector<glm::vec3> faces(indices.size() / 3);
    std::vector<float> areas(faces.size());
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const glm::vec3 a = vec(positions[indices[i]]);
        glm::vec3 n = glm::cross(vec(positions[indices[i + 1]]) - a, vec(positions[indices[i + 2]]) - a);
        const float area = glm::length(n);
        const glm::vec3 lie = vec(normals[indices[i]]) + vec(normals[indices[i + 1]]) + vec(normals[indices[i + 2]]);
        n = area > 1e-6f ? n / area * (glm::dot(n, lie) < 0.0f ? -1.0f : 1.0f) : glm::vec3(0.0f);
        faces[i / 3] = n;
        areas[i / 3] = area;
        for (std::size_t c = 0; c < 3; ++c) {
            about[place(positions[indices[i + c]])].push_back(static_cast<std::uint32_t>(i / 3));
        }
    }
    for (std::size_t v = 0; v < positions.size(); ++v) {
        Key key = place(positions[v], cell);
        const float length = glm::length(vec(normals[v]));
        const glm::vec3 n = length > 1e-4f ? vec(normals[v]) / length : glm::vec3(0, 0, 1);
        for (int c = 0; c < 3; ++c) {
            key.k[static_cast<std::size_t>(3 + c)] = static_cast<std::int32_t>(std::lround(n[c] * 3.0f));
        }
        const auto [it, fresh] = seen.emplace(key, static_cast<std::uint32_t>(out.positions.size()));
        if (fresh) {
            out.positions.push_back(positions[v]);
            out.normals.push_back(arr(n));
        }
        out.of[v] = it->second;
    }
    out.edges.resize(out.positions.size());
    for (std::size_t p = 0; p < out.edges.size(); ++p) {
        out.edges[p].fill(static_cast<std::uint32_t>(p));
    }
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        for (std::size_t c = 0; c < 3; ++c) {
            const std::uint32_t a = out.of[indices[i + c]];
            for (const std::size_t other : {(c + 1) % 3, (c + 2) % 3}) {
                const std::uint32_t b = out.of[indices[i + other]];
                for (std::uint32_t& slot : out.edges[a]) {
                    if (slot == b) {
                        break;
                    }
                    if (slot == a) {
                        slot = b;
                        break;
                    }
                }
            }
        }
    }
    out.own.resize(out.positions.size());
    out.from = out.positions;
    // (On every thread: a few models have most of a map's points.)
    pool.parallel_for((out.positions.size() + 63) / 64, [&](std::size_t part) {
      for (std::size_t p = part * 64; p < std::min(out.positions.size(), part * 64 + 64); ++p) {
        const glm::vec3 n = vec(out.normals[p]);
        const auto around = about.find(place(out.positions[p]));
        if (around != about.end()) {
            float largest = 0.0f;
            for (const std::uint32_t f : around->second) {
                if (areas[f] > largest && glm::dot(faces[f], n) > 0.9f) {
                    largest = areas[f];
                    const glm::vec3 middle = (vec(positions[indices[f * 3]]) + vec(positions[indices[f * 3 + 1]]) +
                                              vec(positions[indices[f * 3 + 2]])) / 3.0f;
                    glm::vec3 in = (middle - vec(out.positions[p])) * 0.5f;
                    in *= std::min(1.0f, OpennessPoints::kInward / std::max(glm::length(in), 1e-3f));
                    out.from[p] = arr(vec(out.positions[p]) + in);
                }
            }
        }
        const glm::mat3 turn = frame(n);
        const Vec3 from = arr(vec(out.from[p]) + n * 0.5f);
        for (std::size_t r = 0; r < kOpennessRays; ++r) {
            const glm::vec3 d = turn * rays()[r];
            TriangleTree::Hit hit;
            std::uint8_t& value = out.own[p][r];
            value = OpennessPoints::kPast;
            // Under a face about it: into the model there, if what it meets
            // is a face's back.
            const bool under = around != about.end() &&
                               std::any_of(around->second.begin(), around->second.end(),
                                           [&](std::uint32_t f) { return glm::dot(faces[f], d) < -0.02f; });
            if (!tree.first(from, arr(d), under ? 1e4f : kOpennessReach, hit, &out.positions[p])) {
                continue;
            }
            if (under && glm::dot(faces[hit.triangle], d) > 0.0f) {
                value = OpennessPoints::kInside;
            } else if (hit.distance < kOpennessReach) {
                value = static_cast<std::uint8_t>(hit.distance / kOpennessReach * 200.0f);
            }
        }
      }
    });
    return out;
}

std::vector<float> own_openness(const OpennessPoints& points) {
    std::vector<float> out(points.positions.size(), 1.0f);
    for (std::size_t p = 0; p < out.size(); ++p) {
        float hidden = 0.0f, counted = 0.0f;
        for (const std::uint8_t r : points.own[p]) {
            if (r != OpennessPoints::kInside) {
                counted += 1.0f;
                hidden += r == OpennessPoints::kPast ? 0.0f : 1.0f - static_cast<float>(r) / 200.0f;
            }
        }
        out[p] = counted > 0.0f ? 1.0f - hidden / counted : 1.0f;
    }
    return out;
}

std::vector<float> placed_openness(const formats::BspFile& bsp, const OpennessPoints& points,
                                   const std::array<float, 16>& transform, std::span<const PlacedTree> near) {
    const glm::mat4 m = glm::make_mat4(transform.data());
    const glm::mat3 turn(m);
    std::vector<Placed> others;
    for (const PlacedTree& p : near) {
        others.push_back(placed(p));
    }
    std::vector<Placed> here;
    bool walls = true;
    const auto world = [&](const Vec3& p) { return glm::vec3(m * glm::vec4(vec(p), 1.0f)); };
    // At a place in the open, by the rays of point `p`.
    const auto open_at = [&](std::size_t p, const glm::vec3& at) {
        const glm::vec3 n = turn * vec(points.normals[p]);
        const glm::mat3 rays_turn = turn * frame(vec(points.normals[p]));
        const glm::vec3 from = at + n * 0.5f;
        here.clear();
        for (const Placed& o : others) {
            if (near_box(from, o.prop->mins, o.prop->maxs, kOpennessReach)) {
                here.push_back(o);
            }
        }
        float hidden = 0.0f, counted = 0.0f;
        for (std::size_t r = 0; r < kOpennessRays; ++r) {
            const std::uint8_t own = points.own[p][r];
            if (own == OpennessPoints::kInside) {
                continue;
            }
            counted += 1.0f;
            float d = own == OpennessPoints::kPast ? kOpennessReach : static_cast<float>(own) / 200.0f * kOpennessReach;
            if (d <= 0.0f) {
                hidden += 1.0f;
                continue;
            }
            const glm::vec3 dir = rays_turn * rays()[r];
            if (walls) {
                d = solid_distance(bsp, arr(from), arr(dir), d);
            }
            hidden += hides(props_distance(here, from, dir, d));
        }
        return counted > 0.0f ? 1.0f - hidden / counted : 1.0f;
    };
    std::vector<std::uint8_t> sunk(points.positions.size());
    std::size_t in = 0;
    for (std::size_t p = 0; p < sunk.size(); ++p) {
        sunk[p] = in_solid(bsp, world(points.from[p]) + turn * vec(points.normals[p]) * 0.5f);
        in += sunk[p];
    }
    walls = in * 2 <= sunk.size();
    std::vector<float> out(sunk.size(), 1.0f);
    for (std::size_t p = 0; p < out.size(); ++p) {
        if (!walls || !sunk[p]) {
            out[p] = open_at(p, world(points.from[p]));
            continue;
        }
        // One sunk in a wall or a floor takes the shade of where the prop goes
        // into it, along the longest of its edges that comes out.
        float longest = 0.0f;
        glm::vec3 best{};
        for (const std::uint32_t e : points.edges[p]) {
            if (e == p || sunk[e]) {
                continue;
            }
            const glm::vec3 a = world(points.from[e]) + turn * vec(points.normals[p]) * 0.5f;
            const glm::vec3 along = world(points.from[p]) - world(points.from[e]);
            const float length = glm::length(along);
            if (length <= 1e-3f) {
                continue;
            }
            const float out_of = solid_distance(bsp, arr(a), arr(along / length), length);
            if (out_of > longest) {
                longest = out_of;
                best = world(points.from[e]) + along / length * std::max(out_of - 1.0f, 0.0f);
            }
        }
        if (longest > 0.0f) {
            out[p] = open_at(p, best);
        }
    }
    return out;
}

std::vector<std::vector<std::uint8_t>> lightmap_openness(const formats::BspFile& bsp, std::span<const PlacedTree> props,
                                                          core::JobPool& pool) {
    std::vector<std::vector<std::uint8_t>> out(bsp.faces.size());
    if (bsp.models.empty() || props.empty()) {
        return out;
    }
    std::vector<Placed> all;
    for (const PlacedTree& p : props) {
        all.push_back(placed(p));
    }
    const auto first = static_cast<std::size_t>(bsp.models[0].first_face);
    pool.parallel_for(static_cast<std::size_t>(bsp.models[0].num_faces), [&](std::size_t i) {
        const std::size_t f = first + i;
        const formats::BspFace& face = bsp.faces[f];
        if (face.light_offset < 0 || face.style_count() == 0 || face.dispinfo >= 0 || face.num_edges < 3) {
            return;
        }
        std::vector<glm::vec3> corners;
        glm::vec3 lo(INFINITY), hi(-INFINITY);
        for (std::size_t e = 0; e < face.num_edges; ++e) {
            const std::int32_t se = bsp.surf_edges[static_cast<std::size_t>(face.first_edge) + e];
            const auto& edge = bsp.edges[static_cast<std::size_t>(std::abs(se))];
            corners.push_back(vec(bsp.vertices[se >= 0 ? edge[0] : edge[1]]));
            lo = glm::min(lo, corners.back());
            hi = glm::max(hi, corners.back());
        }
        const formats::BspPlane& plane = bsp.planes[face.plane];
        const glm::vec3 n = vec(plane.normal);
        std::vector<Placed> near;
        for (const Placed& p : all) {
            const glm::vec3 mins = vec(p.prop->mins) - kOpennessReach, maxs = vec(p.prop->maxs) + kOpennessReach;
            if (glm::all(glm::lessThanEqual(mins, hi)) && glm::all(glm::greaterThanEqual(maxs, lo))) {
                near.push_back(p);
            }
        }
        if (near.empty()) {
            return;
        }
        // From luxels to the world: the lightmap's two rows and the plane, turned round.
        const formats::BspTexInfo& ti = bsp.texinfos[face.texinfo];
        const auto row = [](const std::array<float, 4>& r) { return glm::vec3(r[0], r[1], r[2]); };
        const glm::mat3 to_luxels = glm::transpose(glm::mat3(row(ti.lightmap_vecs[0]), row(ti.lightmap_vecs[1]), n));
        if (std::abs(glm::determinant(to_luxels)) < 1e-9f) {
            return;
        }
        const glm::mat3 to_world = glm::inverse(to_luxels);
        glm::vec3 middle(0.0f);
        for (const glm::vec3& c : corners) {
            middle += c / static_cast<float>(corners.size());
        }
        const int w = face.lightmap_size[0] + 1, h = face.lightmap_size[1] + 1;
        std::vector<std::uint8_t> values(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 255);
        const glm::mat3 turn = frame(n);
        std::vector<Placed> here;
        bool any = false;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                glm::vec3 at = to_world * glm::vec3(static_cast<float>(face.lightmap_mins[0] + x) - ti.lightmap_vecs[0][3],
                                                    static_cast<float>(face.lightmap_mins[1] + y) - ti.lightmap_vecs[1][3],
                                                    plane.dist);
                // A luxel past the face's edge lies in a wall, or behind it: brought back on to the face.
                for (std::size_t c = 0; c < corners.size(); ++c) {
                    const glm::vec3& a = corners[c];
                    const glm::vec3 edge = corners[(c + 1) % corners.size()] - a;
                    glm::vec3 in = glm::cross(n, edge);
                    const float length = glm::length(in);
                    if (length < 1e-4f) {
                        continue;
                    }
                    in *= (glm::dot(in, middle - a) < 0.0f ? -1.0f : 1.0f) / length;
                    if (const float off = glm::dot(at - a, in); off < 0.5f) {
                        at += in * (0.5f - off);
                    }
                }
                const glm::vec3 from = at + n * 0.5f;
                here.clear();
                for (const Placed& p : near) {
                    if (near_box(from, p.prop->mins, p.prop->maxs, kOpennessReach)) {
                        here.push_back(p);
                    }
                }
                if (here.empty()) {
                    continue;
                }
                float hidden = 0.0f;
                for (const glm::vec3& r : rays()) {
                    const glm::vec3 dir = turn * r;
                    const float d = props_distance(here, from, dir, kOpennessReach);
                    if (d < kOpennessReach && solid_distance(bsp, arr(from), arr(dir), d) >= d) {
                        hidden += hides(d);
                    }
                }
                const float open = 1.0f - hidden / static_cast<float>(kOpennessRays);
                values[static_cast<std::size_t>(y * w + x)] = static_cast<std::uint8_t>(std::lround(open * 255.0f));
                any = any || open < 0.996f;
            }
        }
        if (any) {
            out[f] = std::move(values);
        }
    });
    return out;
}

void OpennessKey::add(const formats::BspFile& bsp) {
    std::vector<std::uint32_t> words;
    const auto f = [&](float v) { words.push_back(std::bit_cast<std::uint32_t>(v)); };
    const auto n = [&](std::int64_t v) { words.push_back(static_cast<std::uint32_t>(v)); };
    for (const formats::BspPlane& p : bsp.planes) {
        f(p.normal[0]), f(p.normal[1]), f(p.normal[2]), f(p.dist);
    }
    for (const formats::BspNode& node : bsp.nodes) {
        n(node.plane), n(node.children[0]), n(node.children[1]);
    }
    for (const formats::BspLeaf& leaf : bsp.leafs) {
        n(leaf.contents);
    }
    for (const formats::BspFace& face : bsp.faces) {
        n(face.plane), n(face.first_edge), n(face.num_edges), n(face.texinfo), n(face.dispinfo), n(face.light_offset);
        n(face.lightmap_mins[0]), n(face.lightmap_mins[1]), n(face.lightmap_size[0]), n(face.lightmap_size[1]);
    }
    for (const formats::BspTexInfo& ti : bsp.texinfos) {
        for (const auto& row : ti.lightmap_vecs) {
            f(row[0]), f(row[1]), f(row[2]), f(row[3]);
        }
    }
    add(words);
    add(bsp.vertices);
}

namespace {

constexpr std::array<char, 8> kRecordMark{'O', 'B', 'L', 'O', 'P', 'E', 'N', '1'}; // The last: raised as the work changes.

void put(std::vector<char>& out, const void* data, std::size_t size) {
    const char* p = static_cast<const char*>(data);
    out.insert(out.end(), p, p + size);
}
void put(std::vector<char>& out, std::span<const std::uint8_t> bytes) {
    const auto size = static_cast<std::uint32_t>(bytes.size());
    put(out, &size, 4);
    put(out, bytes.data(), bytes.size());
}

} // namespace

bool write_openness(const std::filesystem::path& file, std::uint64_t key, const OpennessRecord& record) {
    std::vector<char> out;
    put(out, kRecordMark.data(), kRecordMark.size());
    put(out, &key, 8);
    for (const auto* lists : {&record.models, &record.world}) {
        const auto count = static_cast<std::uint32_t>(lists->size());
        put(out, &count, 4);
        for (const auto& list : *lists) {
            put(out, list);
        }
    }
    put(out, record.placed);
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::filesystem::path beside = file;
    beside += ".new";
    {
        std::ofstream stream(beside, std::ios::binary | std::ios::trunc);
        if (!stream.write(out.data(), static_cast<std::streamsize>(out.size())) || !stream.flush()) {
            return false;
        }
    }
    std::filesystem::rename(beside, file, ec);
    return !ec;
}

std::optional<OpennessRecord> read_openness(const std::filesystem::path& file, std::uint64_t key) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        return std::nullopt;
    }
    const std::vector<char> in((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    std::size_t at = 0;
    const auto take = [&](void* to, std::size_t size) {
        if (size > in.size() - at) {
            return false;
        }
        std::memcpy(to, in.data() + at, size);
        at += size;
        return true;
    };
    const auto bytes = [&](std::vector<std::uint8_t>& to) {
        std::uint32_t size = 0;
        if (!take(&size, 4) || size > in.size() - at) {
            return false;
        }
        to.resize(size);
        return size == 0 || take(to.data(), size);
    };
    std::array<char, 8> mark{};
    std::uint64_t of = 0;
    if (!take(mark.data(), mark.size()) || mark != kRecordMark || !take(&of, 8) || of != key) {
        return std::nullopt;
    }
    OpennessRecord record;
    for (auto* lists : {&record.models, &record.world}) {
        std::uint32_t count = 0;
        if (!take(&count, 4) || count > (in.size() - at) / 4) {
            return std::nullopt;
        }
        lists->resize(count);
        for (auto& list : *lists) {
            if (!bytes(list)) {
                return std::nullopt;
            }
        }
    }
    if (!bytes(record.placed) || at != in.size()) {
        return std::nullopt;
    }
    return record;
}

} // namespace openbl::render
