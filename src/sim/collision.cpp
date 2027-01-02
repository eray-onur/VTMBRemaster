#include "openbl/sim/collision.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>

namespace openbl::sim {

namespace {

using formats::Vec3;

// Traces stop this far short of what they hit (Quake's SURFACE_CLIP_EPSILON),
// so the next trace does not start inside it.
constexpr float kClipEpsilon = 1.0f / 32.0f;

float dot(const Vec3& a, const Vec3& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

Vec3 sub(const Vec3& a, const Vec3& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

// How far the box reaches along `n` from its centre.
float reach(const Vec3& n, const Vec3& extents) {
    return std::abs(n[0]) * extents[0] + std::abs(n[1]) * extents[1] + std::abs(n[2]) * extents[2];
}

} // namespace

// One trace in progress: the box's centre moves from start to end.
struct Collision::Sweep {
    Vec3 start, end, delta, extents;
    Vec3 lo, hi; // Bounds of the whole sweep.
    std::int32_t mask = 0;
    // A turned group's or model's: the box in its space: the box's own axes and
    // half sizes (extents bounds it there); null for one square to it.
    const Vec3* axes = nullptr;
    Vec3 half{};
    Trace result;
};

Collision::Collision(const formats::BspFile& bsp) : bsp_(bsp), brush_stamp_(bsp.brushes.size(), 0) {
    // Displacements, as triangles of their grids (they belong to the world, model 0).
    for (std::size_t f = 0; f < bsp.faces.size(); ++f) {
        if (bsp.faces[f].dispinfo < 0) {
            continue;
        }
        const auto mesh = formats::build_face_mesh(bsp, f);
        Displacement d;
        d.texinfo = bsp.faces[f].texinfo;
        d.mins = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
        d.maxs = {-d.mins[0], -d.mins[1], -d.mins[2]};
        for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            const Triangle t{mesh.positions[mesh.indices[i]], mesh.positions[mesh.indices[i + 1]],
                             mesh.positions[mesh.indices[i + 2]]};
            for (const Vec3& p : {t.a, t.b, t.c}) {
                for (int k = 0; k < 3; ++k) {
                    d.mins[k] = std::min(d.mins[k], p[k]);
                    d.maxs[k] = std::max(d.maxs[k], p[k]);
                }
            }
            d.triangles.push_back(t);
        }
        if (!d.triangles.empty()) {
            for (const Triangle& t : d.triangles) {
                Vec3 n = cross(sub(t.b, t.a), sub(t.c, t.a));
                const float len = std::sqrt(dot(n, n));
                n = len > 1e-6f ? Vec3{n[0] / len, n[1] / len, n[2] / len} : Vec3{};
                d.planes.emplace_back(n, dot(n, t.a));
            }
            for (std::uint32_t first = 0; first < d.triangles.size(); first += kChunk) {
                Displacement::Chunk c;
                c.first = first;
                c.count = std::min<std::uint32_t>(kChunk, static_cast<std::uint32_t>(d.triangles.size()) - first);
                c.mins = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                          std::numeric_limits<float>::max()};
                c.maxs = {-c.mins[0], -c.mins[1], -c.mins[2]};
                for (std::uint32_t i = first; i < first + c.count; ++i) {
                    for (const Vec3& p : {d.triangles[i].a, d.triangles[i].b, d.triangles[i].c}) {
                        for (int k = 0; k < 3; ++k) {
                            c.mins[k] = std::min(c.mins[k], p[k]);
                            c.maxs[k] = std::max(c.maxs[k], p[k]);
                        }
                    }
                }
                d.chunks.push_back(c);
            }
            displacements_.push_back(std::move(d));
        }
    }
    for (std::uint32_t di = 0; di < displacements_.size(); ++di) {
        for (std::uint32_t ci = 0; ci < displacements_[di].chunks.size(); ++ci) {
            const Displacement::Chunk& c = displacements_[di].chunks[ci];
            const auto index = static_cast<std::uint32_t>(chunk_refs_.size());
            chunk_refs_.push_back({di, ci});
            for (std::int64_t x = cell_of(c.mins[0]); x <= cell_of(c.maxs[0]); ++x) {
                for (std::int64_t y = cell_of(c.mins[1]); y <= cell_of(c.maxs[1]); ++y) {
                    chunk_cells_[cell_key(x, y)].push_back(index);
                }
            }
        }
    }
    chunk_stamp_.assign(chunk_refs_.size(), 0);
    const auto plane_of = [&](std::int64_t index) {
        return index >= 0 && static_cast<std::size_t>(index) < bsp.planes.size()
                   ? bsp.planes[static_cast<std::size_t>(index)]
                   : formats::BspPlane{};
    };
    sides_.reserve(bsp.brush_sides.size());
    for (const formats::BspBrushSide& side : bsp.brush_sides) {
        const formats::BspPlane p = plane_of(side.plane);
        sides_.push_back({p.normal, p.dist, side.texinfo});
    }
    nodes_.reserve(bsp.nodes.size());
    for (const formats::BspNode& n : bsp.nodes) {
        const formats::BspPlane p = plane_of(n.plane);
        nodes_.push_back({p.normal, p.dist, n.children});
    }
    constexpr std::int32_t kShadowBrush = 0x100;
    brush_boxes_.resize(bsp.brushes.size());
    for (std::size_t i = 0; i < bsp.brushes.size(); ++i) {
        const formats::BspBrush& b = bsp.brushes[i];
        BrushBox& box = brush_boxes_[i];
        box.contents = b.contents;
        // A brush of tools/tools_shadow (944 in 57 maps: it only casts a
        // shadow) has water's bit, 0x20, beside one of its own, 0x100, which
        // no water brush has. It is no water: a detail brush, it is in no
        // leaf's contents, and those are what the original asks (waterlevel
        // by GetPointContents). Walked through, it splashed as a puddle
        // (the edges of hw_chinese_1's fallen gallery: the owner's report).
        if (b.contents & kShadowBrush) {
            box.contents &= ~contents::Water;
        }
        box.first_side = static_cast<std::uint32_t>(std::max(b.first_side, 0));
        box.num_sides = static_cast<std::uint32_t>(std::max(b.num_sides, 0));
        box.broken = b.num_sides > 0 && (b.first_side < 0 || static_cast<std::size_t>(b.first_side) +
                                                                     static_cast<std::size_t>(b.num_sides) >
                                                                 bsp.brush_sides.size());
        constexpr float kFar = 1e30f; // (No axial side that way: no bound.)
        box.lo = {-kFar, -kFar, -kFar};
        box.hi = {kFar, kFar, kFar};
        for (std::int32_t k = 0; k < b.num_sides; ++k) {
            const std::size_t side = static_cast<std::size_t>(b.first_side + k);
            if (side >= bsp.brush_sides.size()) {
                break;
            }
            // (Axial exactly: a side a hair off an axis bounds the brush
            // further out than its distance, somewhere along it.)
            const formats::BspPlane& p = bsp.planes[bsp.brush_sides[side].plane];
            for (int a = 0; a < 3; ++a) {
                if (p.normal[(a + 1) % 3] != 0.0f || p.normal[(a + 2) % 3] != 0.0f) {
                    continue;
                }
                if (p.normal[a] == 1.0f) {
                    box.hi[a] = std::min(box.hi[a], p.dist);
                } else if (p.normal[a] == -1.0f) {
                    box.lo[a] = std::max(box.lo[a], -p.dist);
                }
            }
        }
    }
}

std::int64_t Collision::cell_of(float v) {
    return static_cast<std::int64_t>(std::floor(v / kCell));
}

void Collision::next_stamp() const {
    if (++stamp_ == 0) { // Wrapped: forget every brush's, hull's and chunk's stamp.
        std::fill(brush_stamp_.begin(), brush_stamp_.end(), 0);
        std::fill(hull_stamp_.begin(), hull_stamp_.end(), 0);
        std::fill(chunk_stamp_.begin(), chunk_stamp_.end(), 0);
        stamp_ = 1;
    }
}

void Collision::focus(const Vec3& lo, const Vec3& hi) const {
    focus_.active = false;
    focus_.brushes.clear();
    focus_.chunks.clear();
    focus_.hulls.clear();
    if (hull_cells_built_ != hulls_.size()) {
        build_hull_cells();
    }
    next_stamp();
    if (!bsp_.models.empty() && !bsp_.nodes.empty()) {
        gather_node(bsp_.models[0].head_node, lo, hi);
    }
    const auto meets = [&](const Vec3& mins, const Vec3& maxs) {
        return maxs[0] >= lo[0] - 1.0f && mins[0] <= hi[0] + 1.0f && maxs[1] >= lo[1] - 1.0f &&
               mins[1] <= hi[1] + 1.0f && maxs[2] >= lo[2] - 1.0f && mins[2] <= hi[2] + 1.0f;
    };
    const std::int64_t x0 = cell_of(lo[0] - 1.0f), x1 = cell_of(hi[0] + 1.0f), y0 = cell_of(lo[1] - 1.0f),
                       y1 = cell_of(hi[1] + 1.0f);
    if ((x1 - x0 + 1) * (y1 - y0 + 1) > 64) {
        for (std::uint32_t i = 0; i < chunk_refs_.size(); ++i) {
            const Displacement::Chunk& c = displacements_[chunk_refs_[i].displacement].chunks[chunk_refs_[i].chunk];
            if (meets(c.mins, c.maxs)) {
                focus_.chunks.push_back(i);
            }
        }
        for (std::uint32_t i = 0; i < hulls_.size(); ++i) {
            if (meets(hulls_[i].mins, hulls_[i].maxs)) {
                focus_.hulls.push_back(i);
            }
        }
    } else {
        for (std::int64_t x = x0; x <= x1; ++x) {
            for (std::int64_t y = y0; y <= y1; ++y) {
                const std::int64_t key = cell_key(x, y);
                if (const auto it = chunk_cells_.find(key); it != chunk_cells_.end()) {
                    for (const std::uint32_t i : it->second) {
                        if (chunk_stamp_[i] == stamp_) {
                            continue;
                        }
                        chunk_stamp_[i] = stamp_;
                        const Displacement::Chunk& c =
                            displacements_[chunk_refs_[i].displacement].chunks[chunk_refs_[i].chunk];
                        if (meets(c.mins, c.maxs)) {
                            focus_.chunks.push_back(i);
                        }
                    }
                }
                if (const auto it = hull_cells_.find(key); it != hull_cells_.end()) {
                    for (const std::uint32_t i : it->second) {
                        if (hull_stamp_[i] == stamp_) {
                            continue;
                        }
                        hull_stamp_[i] = stamp_;
                        if (meets(hulls_[i].mins, hulls_[i].maxs)) {
                            focus_.hulls.push_back(i);
                        }
                    }
                }
            }
        }
    }
    focus_.active = true;
}

// The brushes of the leaves the box [lo, hi] meets, each once, as trace_node
// finds a sweep's (a box that stays put).
void Collision::gather_node(std::int32_t node, const Vec3& lo, const Vec3& hi) const {
    const Vec3 centre{(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
    const Vec3 extents{(hi[0] - lo[0]) * 0.5f, (hi[1] - lo[1]) * 0.5f, (hi[2] - lo[2]) * 0.5f};
    while (node >= 0) {
        const Node& n = nodes_[static_cast<std::size_t>(node)];
        const float d = dot(n.normal, centre) - n.dist;
        const float offset = reach(n.normal, extents) + 1.0f;
        if (d >= offset) {
            node = n.children[0];
        } else if (d < -offset) {
            node = n.children[1];
        } else {
            gather_node(n.children[0], lo, hi);
            node = n.children[1];
        }
    }
    const formats::BspLeaf& leaf = bsp_.leafs[static_cast<std::size_t>(-(node + 1))];
    for (std::uint32_t i = 0; i < leaf.num_leaf_brushes; ++i) {
        const std::size_t lb = std::size_t{leaf.first_leaf_brush} + i;
        if (lb >= bsp_.leaf_brushes.size()) {
            break;
        }
        const std::size_t brush = bsp_.leaf_brushes[lb];
        if (brush >= bsp_.brushes.size() || brush_stamp_[brush] == stamp_) {
            continue;
        }
        brush_stamp_[brush] = stamp_;
        const BrushBox& box = brush_boxes_[brush];
        if (box.hi[0] < lo[0] - 1.0f || box.lo[0] > hi[0] + 1.0f || box.hi[1] < lo[1] - 1.0f ||
            box.lo[1] > hi[1] + 1.0f || box.hi[2] < lo[2] - 1.0f || box.lo[2] > hi[2] + 1.0f) {
            continue;
        }
        focus_.brushes.push_back(static_cast<std::uint32_t>(brush));
    }
}

Trace Collision::trace(std::size_t model, const Vec3& start, const Vec3& end, const Vec3& mins, const Vec3& maxs,
                       std::int32_t mask) const {
    return trace_turned(model, start, end, mins, maxs, mask, nullptr, {});
}

Trace Collision::trace_turned(std::size_t model, const Vec3& start, const Vec3& end, const Vec3& mins,
                              const Vec3& maxs, std::int32_t mask, const Vec3* axes, const Vec3& half) const {
    Sweep s;
    s.axes = axes;
    s.half = half;
    const Vec3 centre{(mins[0] + maxs[0]) * 0.5f, (mins[1] + maxs[1]) * 0.5f, (mins[2] + maxs[2]) * 0.5f};
    s.extents = {(maxs[0] - mins[0]) * 0.5f, (maxs[1] - mins[1]) * 0.5f, (maxs[2] - mins[2]) * 0.5f};
    s.start = {start[0] + centre[0], start[1] + centre[1], start[2] + centre[2]};
    s.end = {end[0] + centre[0], end[1] + centre[1], end[2] + centre[2]};
    s.delta = sub(s.end, s.start);
    for (int k = 0; k < 3; ++k) {
        s.lo[k] = std::min(s.start[k], s.end[k]) - s.extents[k] - 1.0f;
        s.hi[k] = std::max(s.start[k], s.end[k]) + s.extents[k] + 1.0f;
    }
    s.mask = mask;
    const bool focused = model == 0 && focus_.active;
    if (!focused) {
        next_stamp();
    }
    if (focused) {
        for (const std::uint32_t brush : focus_.brushes) {
            const BrushBox& box = brush_boxes_[brush];
            if ((s.mask != contents::Any && !(box.contents & s.mask)) || box.hi[0] < s.lo[0] || box.lo[0] > s.hi[0] ||
                box.hi[1] < s.lo[1] || box.lo[1] > s.hi[1] || box.hi[2] < s.lo[2] || box.lo[2] > s.hi[2]) {
                continue;
            }
            trace_brush(s, brush);
        }
    } else if (model < bsp_.models.size() && !bsp_.nodes.empty()) {
        trace_node(s, bsp_.models[model].head_node);
    }
    if (focused && (mask & contents::Solid)) {
        for (const std::uint32_t i : focus_.chunks) {
            const Displacement& d = displacements_[chunk_refs_[i].displacement];
            trace_chunk(s, d, d.chunks[chunk_refs_[i].chunk]);
        }
        if (!(mask & contents::SkipProps)) {
            for (const std::uint32_t i : focus_.hulls) {
                const Hull& h = hulls_[i];
                if (h.maxs[0] >= s.lo[0] && h.mins[0] <= s.hi[0] && h.maxs[1] >= s.lo[1] && h.mins[1] <= s.hi[1] &&
                    h.maxs[2] >= s.lo[2] && h.mins[2] <= s.hi[2]) {
                    trace_hull(s, h);
                }
            }
        }
    } else if (model == 0 && (mask & contents::Solid)) {
        trace_displacements(s);
        if (!(mask & contents::SkipProps) && !hulls_.empty()) {
            if (hull_cells_built_ != hulls_.size()) {
                build_hull_cells();
            }
            const std::int64_t x0 = cell_of(s.lo[0]), x1 = cell_of(s.hi[0]), y0 = cell_of(s.lo[1]),
                               y1 = cell_of(s.hi[1]);
            if ((x1 - x0 + 1) * (y1 - y0 + 1) > 64) {
                // A long sweep: every hull.
                for (const Hull& h : hulls_) {
                    if (h.maxs[0] >= s.lo[0] && h.mins[0] <= s.hi[0] && h.maxs[1] >= s.lo[1] && h.mins[1] <= s.hi[1] &&
                        h.maxs[2] >= s.lo[2] && h.mins[2] <= s.hi[2]) {
                        trace_hull(s, h);
                    }
                }
            } else {
                for (std::int64_t x = x0; x <= x1; ++x) {
                    for (std::int64_t y = y0; y <= y1; ++y) {
                        const auto it = hull_cells_.find(cell_key(x, y));
                        if (it == hull_cells_.end()) {
                            continue;
                        }
                        for (const std::uint32_t i : it->second) {
                            if (hull_stamp_[i] == stamp_) {
                                continue;
                            }
                            hull_stamp_[i] = stamp_;
                            const Hull& h = hulls_[i];
                            if (h.maxs[0] >= s.lo[0] && h.mins[0] <= s.hi[0] && h.maxs[1] >= s.lo[1] &&
                                h.mins[1] <= s.hi[1] && h.maxs[2] >= s.lo[2] && h.mins[2] <= s.hi[2]) {
                                trace_hull(s, h);
                            }
                        }
                    }
                }
            }
        }
    }
    Trace& r = s.result;
    for (int k = 0; k < 3; ++k) {
        r.end[k] = start[k] + (end[k] - start[k]) * r.fraction;
    }
    return r;
}

Trace Collision::trace_moved(std::size_t model, const Transform& transform, const Vec3& start, const Vec3& end,
                             const Vec3& mins, const Vec3& maxs, std::int32_t mask) const {
    // Into model space: the inverse of the rigid transform, R^T (p - t).
    const auto& r = transform.rotation;
    auto to_local = [&](const Vec3& p) {
        const Vec3 d = sub(p, transform.translation);
        return Vec3{r[0] * d[0] + r[3] * d[1] + r[6] * d[2], r[1] * d[0] + r[4] * d[1] + r[7] * d[2],
                    r[2] * d[0] + r[5] * d[1] + r[8] * d[2]};
    };
    const Vec3 centre{(mins[0] + maxs[0]) * 0.5f, (mins[1] + maxs[1]) * 0.5f, (mins[2] + maxs[2]) * 0.5f};
    const Vec3 e{(maxs[0] - mins[0]) * 0.5f, (maxs[1] - mins[1]) * 0.5f, (maxs[2] - mins[2]) * 0.5f};
    // The box around the box, turned into model space.
    const Vec3 local_e{std::abs(r[0]) * e[0] + std::abs(r[3]) * e[1] + std::abs(r[6]) * e[2],
                       std::abs(r[1]) * e[0] + std::abs(r[4]) * e[1] + std::abs(r[7]) * e[2],
                       std::abs(r[2]) * e[0] + std::abs(r[5]) * e[1] + std::abs(r[8]) * e[2]};
    const Vec3 a = to_local({start[0] + centre[0], start[1] + centre[1], start[2] + centre[2]});
    const Vec3 b = to_local({end[0] + centre[0], end[1] + centre[1], end[2] + centre[2]});
    // The box stays upright as the model turns, as in trace_group.
    const std::array<Vec3, 3> axes{Vec3{r[0], r[1], r[2]}, Vec3{r[3], r[4], r[5]}, Vec3{r[6], r[7], r[8]}};
    const bool square = std::abs(r[0]) > 0.99999f && std::abs(r[4]) > 0.99999f && std::abs(r[8]) > 0.99999f;
    const bool turned = !square && (e[0] > 0 || e[1] > 0 || e[2] > 0);
    Trace t = trace_turned(model, a, b, {-local_e[0], -local_e[1], -local_e[2]}, local_e, mask,
                           turned ? axes.data() : nullptr, e);
    // Back to the world.
    const Vec3 n = t.normal;
    t.normal = {r[0] * n[0] + r[1] * n[1] + r[2] * n[2], r[3] * n[0] + r[4] * n[1] + r[5] * n[2],
                r[6] * n[0] + r[7] * n[1] + r[8] * n[2]};
    for (int k = 0; k < 3; ++k) {
        t.end[k] = start[k] + (end[k] - start[k]) * t.fraction;
    }
    return t;
}

void Collision::trace_node(Sweep& s, std::int32_t node) const {
    while (node >= 0) {
        const Node& n = nodes_[static_cast<std::size_t>(node)];
        const float t1 = dot(n.normal, s.start) - n.dist;
        const float t2 = dot(n.normal, s.end) - n.dist;
        const float offset = reach(n.normal, s.extents) + 1.0f;
        if (t1 >= offset && t2 >= offset) {
            node = n.children[0];
        } else if (t1 < -offset && t2 < -offset) {
            node = n.children[1];
        } else {
            trace_node(s, n.children[0]);
            node = n.children[1];
        }
    }
    const formats::BspLeaf& leaf = bsp_.leafs[static_cast<std::size_t>(-(node + 1))];
    for (std::uint32_t i = 0; i < leaf.num_leaf_brushes; ++i) {
        const std::size_t lb = std::size_t{leaf.first_leaf_brush} + i;
        if (lb >= bsp_.leaf_brushes.size()) {
            break;
        }
        const std::size_t brush = bsp_.leaf_brushes[lb];
        if (brush >= bsp_.brushes.size() || brush_stamp_[brush] == stamp_) {
            continue;
        }
        brush_stamp_[brush] = stamp_;
        const BrushBox& box = brush_boxes_[brush];
        if ((s.mask != contents::Any && !(box.contents & s.mask)) || box.hi[0] < s.lo[0] || box.lo[0] > s.hi[0] ||
            box.hi[1] < s.lo[1] || box.lo[1] > s.hi[1] || box.hi[2] < s.lo[2] || box.lo[2] > s.hi[2]) {
            continue;
        }
        trace_brush(s, brush);
    }
}

// Quake 3's CM_TraceThroughBrush: the box against the brush's side planes,
// each pushed out by how far the box reaches along it.
void Collision::trace_brush(Sweep& s, std::size_t brush) const {
    const BrushBox& b = brush_boxes_[brush];
    if (b.broken) {
        return;
    }
    float enter = -1.0f, leave = 1.0f;
    bool start_out = false, end_out = false;
    Vec3 hit_normal{};
    std::int32_t hit_texinfo = -1;
    // Whether the sweep misses it by this plane, pushed out by the box's reach.
    const auto misses = [&](const Vec3& n, float dist, std::int32_t texinfo) {
        const float d1 = dot(s.start, n) - dist;
        const float d2 = dot(s.end, n) - dist;
        end_out = end_out || d2 > 0;
        start_out = start_out || d1 > 0;
        // In front of this side at both ends: it misses the brush, however
        // near the side it ends (the original's CM_ClipBoxToBrush,
        // engine.dll 0x20030725: d1 > 0 and d2 > 0). Until 2026-12-13 this
        // was Quake 3's test, which takes an end inside the epsilon for a
        // crossing: a box resting an epsilon off a face and moved along it
        // hit that face at once, time after time, and stayed where it was.
        if (d1 > 0 && d2 > 0) {
            return true;
        }
        if (d1 <= 0 && d2 <= 0) {
            return false;
        }
        if (d1 > d2) { // Entering through this side (the epsilon short of it, never backwards).
            const float f = std::max(d1 - kClipEpsilon, 0.0f) / (d1 - d2);
            if (f > enter) {
                enter = f;
                hit_normal = n;
                hit_texinfo = texinfo;
            }
        } else { // Leaving.
            leave = std::min(leave, (d1 + kClipEpsilon) / (d1 - d2));
        }
        return false;
    };
    for (std::uint32_t side = b.first_side; side < b.first_side + b.num_sides; ++side) {
        const Side& p = sides_[side];
        const float out = s.axes ? reach({dot(p.normal, s.axes[0]), dot(p.normal, s.axes[1]), dot(p.normal, s.axes[2])}, s.half)
                                 : reach(p.normal, s.extents);
        if (misses(p.normal, p.dist + out, p.texinfo)) {
            return;
        }
    }
    if (s.axes) {
        // The turned box's own six faces, against the brush's bounds. (Until
        // 2026-12-31 the box about the turned box stood for it: the open vent
        // cover over sm_beachhouse_1's duct held whoever crept in under it.)
        for (std::size_t k = 0; k < 3; ++k) {
            const Vec3& a = s.axes[k];
            float lo = 0, hi = 0;
            for (int i = 0; i < 3; ++i) {
                if (a[i] != 0) {
                    lo += a[i] * (a[i] > 0 ? b.lo[i] : b.hi[i]);
                    hi += a[i] * (a[i] > 0 ? b.hi[i] : b.lo[i]);
                }
            }
            // (Bounds that are not known hold nothing off.)
            if ((hi < 1e6f && misses(a, hi + s.half[k], -1)) ||
                (lo > -1e6f && misses({-a[0], -a[1], -a[2]}, -lo + s.half[k], -1))) {
                return;
            }
        }
    }
    Trace& r = s.result;
    if (!start_out) {
        r.start_solid = true;
        if (!end_out) {
            r.all_solid = true;
            r.fraction = 0;
            r.contents = b.contents;
        }
        return;
    }
    if (enter < leave && enter > -1 && enter < r.fraction) {
        r.fraction = std::max(enter, 0.0f);
        r.normal = hit_normal;
        r.contents = b.contents;
        r.texinfo = hit_texinfo;
    }
}

void Collision::build_hull_cells() const {
    hull_cells_.clear();
    hull_stamp_.assign(hulls_.size(), 0);
    for (std::uint32_t i = 0; i < hulls_.size(); ++i) {
        const Hull& h = hulls_[i];
        for (std::int64_t x = cell_of(h.mins[0]); x <= cell_of(h.maxs[0]); ++x) {
            for (std::int64_t y = cell_of(h.mins[1]); y <= cell_of(h.maxs[1]); ++y) {
                hull_cells_[cell_key(x, y)].push_back(i);
            }
        }
    }
    hull_cells_built_ = hulls_.size();
}

void Collision::add_hull(std::span<const Vec3> points, std::span<const std::array<std::uint32_t, 3>> triangles,
                         bool shadow, bool box) {
    if (auto h = make_hull(points, triangles)) {
        h->shadow = shadow;
        h->box = box;
        hulls_.push_back(std::move(*h));
    }
}

std::size_t Collision::add_group() {
    groups_.emplace_back();
    group_bounds_.emplace_back();
    group_reach_.push_back(0);
    return groups_.size() - 1;
}

void Collision::clear_group(std::size_t group) {
    groups_[group].clear();
    group_bounds_[group] = {};
    group_reach_[group] = 0;
}

void Collision::add_group_hull(std::size_t group, std::span<const Vec3> points,
                               std::span<const std::array<std::uint32_t, 3>> triangles) {
    if (auto h = make_hull(points, triangles)) {
        groups_[group].push_back(std::move(*h));
        auto& [lo, hi] = group_bounds_[group];
        const Hull& added = groups_[group].back();
        const bool first = groups_[group].size() == 1;
        float offset = 0, radius = 0;
        for (int k = 0; k < 3; ++k) {
            lo[k] = first ? added.mins[k] : std::min(lo[k], added.mins[k]);
            hi[k] = first ? added.maxs[k] : std::max(hi[k], added.maxs[k]);
            offset += (lo[k] + hi[k]) * (lo[k] + hi[k]) * 0.25f;
            radius += (hi[k] - lo[k]) * (hi[k] - lo[k]) * 0.25f;
        }
        group_reach_[group] = std::sqrt(offset) + std::sqrt(radius);
    }
}

Trace Collision::trace_group(std::size_t group, const Transform& transform, const Vec3& start, const Vec3& end,
                             const Vec3& mins, const Vec3& maxs, std::int32_t mask) const {
    // Into the group's space, as trace_moved goes into a model's.
    const auto& r = transform.rotation;
    auto to_local = [&](const Vec3& p) {
        const Vec3 d = sub(p, transform.translation);
        return Vec3{r[0] * d[0] + r[3] * d[1] + r[6] * d[2], r[1] * d[0] + r[4] * d[1] + r[7] * d[2],
                    r[2] * d[0] + r[5] * d[1] + r[8] * d[2]};
    };
    const Vec3 centre{(mins[0] + maxs[0]) * 0.5f, (mins[1] + maxs[1]) * 0.5f, (mins[2] + maxs[2]) * 0.5f};
    const Vec3 e{(maxs[0] - mins[0]) * 0.5f, (maxs[1] - mins[1]) * 0.5f, (maxs[2] - mins[2]) * 0.5f};
    Sweep s;
    s.extents = {std::abs(r[0]) * e[0] + std::abs(r[3]) * e[1] + std::abs(r[6]) * e[2],
                 std::abs(r[1]) * e[0] + std::abs(r[4]) * e[1] + std::abs(r[7]) * e[2],
                 std::abs(r[2]) * e[0] + std::abs(r[5]) * e[1] + std::abs(r[8]) * e[2]};
    s.start = to_local({start[0] + centre[0], start[1] + centre[1], start[2] + centre[2]});
    s.end = to_local({end[0] + centre[0], end[1] + centre[1], end[2] + centre[2]});
    s.delta = sub(s.end, s.start);
    for (int k = 0; k < 3; ++k) {
        s.lo[k] = std::min(s.start[k], s.end[k]) - s.extents[k] - 1.0f;
        s.hi[k] = std::max(s.start[k], s.end[k]) + s.extents[k] + 1.0f;
    }
    s.mask = mask;
    // The box stays upright as the group turns: its axes seen from there.
    const std::array<Vec3, 3> axes{Vec3{r[0], r[1], r[2]}, Vec3{r[3], r[4], r[5]}, Vec3{r[6], r[7], r[8]}};
    const bool square = std::abs(r[0]) > 0.99999f && std::abs(r[4]) > 0.99999f && std::abs(r[8]) > 0.99999f;
    if (!square && (e[0] > 0 || e[1] > 0 || e[2] > 0)) {
        s.axes = axes.data();
        s.half = e;
    }
    if (mask & contents::Solid) {
        for (const Hull& h : groups_[group]) {
            if (h.maxs[0] >= s.lo[0] && h.mins[0] <= s.hi[0] && h.maxs[1] >= s.lo[1] && h.mins[1] <= s.hi[1] &&
                h.maxs[2] >= s.lo[2] && h.mins[2] <= s.hi[2]) {
                trace_hull(s, h);
            }
        }
    }
    Trace t = s.result;
    const Vec3 n = t.normal;
    t.normal = {r[0] * n[0] + r[1] * n[1] + r[2] * n[2], r[3] * n[0] + r[4] * n[1] + r[5] * n[2],
                r[6] * n[0] + r[7] * n[1] + r[8] * n[2]};
    for (int k = 0; k < 3; ++k) {
        t.end[k] = start[k] + (end[k] - start[k]) * t.fraction;
    }
    return t;
}

std::optional<Collision::Hull> Collision::make_hull(std::span<const Vec3> points,
                                                    std::span<const std::array<std::uint32_t, 3>> triangles) {
    if (points.size() < 4) {
        return std::nullopt;
    }
    Hull h;
    h.points.assign(points.begin(), points.end());
    h.mins = points[0];
    h.maxs = points[0];
    Vec3 centre{};
    for (const Vec3& p : points) {
        for (int k = 0; k < 3; ++k) {
            h.mins[k] = std::min(h.mins[k], p[k]);
            h.maxs[k] = std::max(h.maxs[k], p[k]);
            centre[k] += p[k] / static_cast<float>(points.size());
        }
    }
    auto add_plane = [&](Vec3 n, float d) {
        for (const auto& [m, e] : h.planes) {
            if (std::abs(m[0] - n[0]) + std::abs(m[1] - n[1]) + std::abs(m[2] - n[2]) < 1e-3f && std::abs(e - d) < 0.05f) {
                return;
            }
        }
        h.planes.emplace_back(n, d);
    };
    for (const auto& t : triangles) {
        if (t[0] >= points.size() || t[1] >= points.size() || t[2] >= points.size()) {
            continue;
        }
        const Vec3& a = points[t[0]];
        Vec3 n = cross(sub(points[t[1]], a), sub(points[t[2]], a));
        const float len = std::sqrt(dot(n, n));
        if (len < 1e-4f) {
            continue;
        }
        n = {n[0] / len, n[1] / len, n[2] / len};
        float d = dot(n, a);
        if (dot(n, centre) > d) { // Facing inwards: turn it out.
            n = {-n[0], -n[1], -n[2]};
            d = -d;
        }
        add_plane(n, d);
    }
    // The bounds' axial planes as bevels, so a box does not catch on edges.
    for (int k = 0; k < 3; ++k) {
        Vec3 n{};
        n[static_cast<std::size_t>(k)] = 1.0f;
        add_plane(n, h.maxs[static_cast<std::size_t>(k)]);
        n[static_cast<std::size_t>(k)] = -1.0f;
        add_plane(n, -h.mins[static_cast<std::size_t>(k)]);
    }
    return h;
}

namespace {

// The edges of the convex piece the planes bound: each plane's face cut out
// of it by the others. (A plane that only touches it, a bevel, has no face.)
std::vector<Collision::Edge> edges_within(std::span<const std::tuple<Vec3, float, std::int32_t>> planes) {
    std::vector<Collision::Edge> edges;
    const auto near = [](const Vec3& p, const Vec3& q) {
        const Vec3 d = sub(p, q);
        return dot(d, d) < 0.01f * 0.01f;
    };
    std::vector<Vec3> face, cut;
    for (std::size_t i = 0; i < planes.size(); ++i) {
        const auto& [n, dist, texinfo] = planes[i];
        const Vec3 up = std::abs(n[2]) < 0.9f ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
        Vec3 u = cross(up, n);
        const float len = std::sqrt(dot(u, u));
        if (len < 1e-6f) {
            continue;
        }
        u = {u[0] / len, u[1] / len, u[2] / len};
        const Vec3 v = cross(n, u);
        constexpr float kFar = 32768.0f;
        face.clear();
        for (const auto& [s, t] : {std::pair{-kFar, -kFar}, std::pair{kFar, -kFar}, std::pair{kFar, kFar}, std::pair{-kFar, kFar}}) {
            face.push_back({n[0] * dist + u[0] * s + v[0] * t, n[1] * dist + u[1] * s + v[1] * t,
                            n[2] * dist + u[2] * s + v[2] * t});
        }
        for (std::size_t j = 0; j < planes.size() && face.size() >= 3; ++j) {
            const auto& [m, far, other] = planes[j];
            if (j == i || dot(m, n) > 0.99999f) {
                continue;
            }
            cut.clear();
            for (std::size_t k = 0; k < face.size(); ++k) {
                const Vec3& p = face[k];
                const Vec3& q = face[(k + 1) % face.size()];
                const float dp = dot(m, p) - far, dq = dot(m, q) - far;
                if (dp <= 0) {
                    cut.push_back(p);
                }
                if ((dp < 0 && dq > 0) || (dp > 0 && dq < 0)) {
                    const float f = dp / (dp - dq);
                    cut.push_back({p[0] + (q[0] - p[0]) * f, p[1] + (q[1] - p[1]) * f, p[2] + (q[2] - p[2]) * f});
                }
            }
            face.swap(cut);
        }
        if (face.size() < 3) {
            continue;
        }
        Vec3 area{};
        for (std::size_t k = 1; k + 1 < face.size(); ++k) {
            const Vec3 c = cross(sub(face[k], face[0]), sub(face[k + 1], face[0]));
            area = {area[0] + c[0], area[1] + c[1], area[2] + c[2]};
        }
        if (dot(area, area) < 0.05f * 0.05f) {
            continue; // A sliver: the plane touches it along an edge.
        }
        for (std::size_t k = 0; k < face.size(); ++k) {
            const Vec3& p = face[k];
            const Vec3& q = face[(k + 1) % face.size()];
            if (near(p, q)) {
                continue;
            }
            const auto other = std::find_if(edges.begin(), edges.end(), [&](const Collision::Edge& e) {
                return (near(e.a, p) && near(e.b, q)) || (near(e.a, q) && near(e.b, p));
            });
            if (other != edges.end()) {
                other->n2 = n;
            } else {
                edges.push_back({p, q, n, n, texinfo});
            }
        }
    }
    return edges;
}

} // namespace

const std::vector<Collision::Edge>& Collision::edges_of(const Hull& hull) {
    if (!hull.edges) {
        std::vector<std::tuple<Vec3, float, std::int32_t>> planes;
        for (const auto& [n, d] : hull.planes) {
            planes.emplace_back(n, d, -1);
        }
        hull.edges = edges_within(planes);
    }
    return *hull.edges;
}

const std::vector<Collision::Edge>& Collision::edges_of_brush(std::uint32_t brush) const {
    const auto [it, made] = brush_edges_.try_emplace(brush);
    const BrushBox& b = brush_boxes_[brush];
    if (made && !b.broken) {
        std::vector<std::tuple<Vec3, float, std::int32_t>> planes;
        for (std::uint32_t side = b.first_side; side < b.first_side + b.num_sides; ++side) {
            planes.emplace_back(sides_[side].normal, sides_[side].dist, sides_[side].texinfo);
        }
        it->second = edges_within(planes);
    }
    return it->second;
}

void Collision::focus_edges(const Vec3& lo, const Vec3& hi, std::int32_t mask, std::vector<Edge>& out) const {
    const auto add = [&](const Edge& e) {
        for (int k = 0; k < 3; ++k) {
            if (std::max(e.a[k], e.b[k]) < lo[k] || std::min(e.a[k], e.b[k]) > hi[k]) {
                return;
            }
        }
        out.push_back(e);
    };
    for (const std::uint32_t brush : focus_.brushes) {
        if (brush_boxes_[brush].contents & mask) {
            for (const Edge& e : edges_of_brush(brush)) {
                add(e);
            }
        }
    }
    if (!(mask & contents::Solid)) {
        return;
    }
    for (const std::uint32_t i : focus_.chunks) {
        const Displacement& d = displacements_[chunk_refs_[i].displacement];
        const Displacement::Chunk& c = d.chunks[chunk_refs_[i].chunk];
        for (std::uint32_t t = c.first; t < c.first + c.count; ++t) {
            const Triangle& tri = d.triangles[t];
            const Vec3& back = d.planes[t].first; // (trace_chunk: the front is against it.)
            const Vec3 n{-back[0], -back[1], -back[2]};
            add({tri.a, tri.b, n, n, d.texinfo});
            add({tri.b, tri.c, n, n, d.texinfo});
            add({tri.c, tri.a, n, n, d.texinfo});
        }
    }
    if (!(mask & contents::SkipProps)) {
        for (const std::uint32_t i : focus_.hulls) {
            for (const Edge& e : edges_of(hulls_[i])) {
                add(e);
            }
        }
    }
}

void Collision::model_edges(std::size_t model, std::int32_t mask, std::vector<Edge>& out) const {
    const auto [it, made] = model_brushes_.try_emplace(model);
    if (made && model < bsp_.models.size() && !bsp_.nodes.empty()) {
        std::vector<std::int32_t> todo{bsp_.models[model].head_node};
        while (!todo.empty()) {
            const std::int32_t node = todo.back();
            todo.pop_back();
            if (node >= 0) {
                todo.push_back(nodes_[static_cast<std::size_t>(node)].children[0]);
                todo.push_back(nodes_[static_cast<std::size_t>(node)].children[1]);
                continue;
            }
            const formats::BspLeaf& leaf = bsp_.leafs[static_cast<std::size_t>(-(node + 1))];
            for (std::uint32_t i = 0; i < leaf.num_leaf_brushes; ++i) {
                const std::size_t lb = std::size_t{leaf.first_leaf_brush} + i;
                if (lb < bsp_.leaf_brushes.size() && bsp_.leaf_brushes[lb] < bsp_.brushes.size()) {
                    it->second.push_back(static_cast<std::uint32_t>(bsp_.leaf_brushes[lb]));
                }
            }
        }
        std::sort(it->second.begin(), it->second.end());
        it->second.erase(std::unique(it->second.begin(), it->second.end()), it->second.end());
    }
    for (const std::uint32_t brush : it->second) {
        if (brush_boxes_[brush].contents & mask) {
            const std::vector<Edge>& edges = edges_of_brush(brush);
            out.insert(out.end(), edges.begin(), edges.end());
        }
    }
}

void Collision::group_edges(std::size_t group, std::vector<Edge>& out) const {
    for (const Hull& h : groups_[group]) {
        const std::vector<Edge>& edges = edges_of(h);
        out.insert(out.end(), edges.begin(), edges.end());
    }
}

std::optional<Collision::Cut> Collision::cut_group(std::size_t group, const Edge& edge, const Vec3& a0,
                                                   const Vec3& b0) const {
    const Vec3& a = edge.a;
    const Vec3& b = edge.b;
    std::optional<Cut> best;
    const auto along = [](const Vec3& p, const Vec3& q, float t) {
        return Vec3{p[0] + (q[0] - p[0]) * t, p[1] + (q[1] - p[1]) * t, p[2] + (q[2] - p[2]) * t};
    };
    for (const Hull& h : groups_[group]) {
        // The part of it within every plane.
        float t0 = 0, t1 = 1;
        for (const auto& [n, d] : h.planes) {
            const float da = dot(n, a) - d, db = dot(n, b) - d;
            if (da >= 0 && db >= 0) {
                t0 = 1;
                t1 = 0;
                break;
            }
            if (da > 0) {
                t0 = std::max(t0, da / (da - db));
            } else if (db > 0) {
                t1 = std::min(t1, da / (da - db));
            }
            if (t0 >= t1) {
                break;
            }
        }
        if (t0 >= t1) {
            continue;
        }
        const Vec3 p = along(a, b, t0), q = along(a, b, t1);
        const Vec3 before = along(a0, b0, (t0 + t1) * 0.5f);
        Cut cut;
        float least = std::numeric_limits<float>::max();
        bool came = false;
        for (const auto& [n, d] : h.planes) {
            const float dp = d - dot(n, p), dq = d - dot(n, q); // How deep each end is.
            const float out = std::max(dp, dq);
            const bool from = dot(n, before) - d > 0;
            constexpr float kInto = 0.1f;
            if (dot(n, edge.n1) > kInto || dot(n, edge.n2) > kInto) {
                continue; // The hull would go into what the edge bounds.
            }
            if ((from && !came) || (from == came && out < least)) {
                came = from;
                least = out;
                const float f = dp + dq > 1e-6f ? std::clamp(dq / (dp + dq), 0.0f, 1.0f) : 0.5f;
                cut = {along(p, q, f), n, out};
            }
        }
        if (least == std::numeric_limits<float>::max()) {
            // Edge against edge: the hull goes halfway between the two faces,
            // as far as takes the edge out of it.
            Vec3 way{edge.n1[0] + edge.n2[0], edge.n1[1] + edge.n2[1], edge.n1[2] + edge.n2[2]};
            const float len = std::sqrt(dot(way, way));
            if (len < 1e-3f) {
                continue;
            }
            way = {way[0] / len, way[1] / len, way[2] / len};
            for (const auto& [n, d] : h.planes) {
                const float gain = -dot(n, way);
                if (gain < 1e-3f) {
                    continue;
                }
                const float dp = (d - dot(n, p)) / gain, dq = (d - dot(n, q)) / gain;
                if (const float out = std::max(dp, dq); out < least) {
                    least = out;
                    const float f = dp + dq > 1e-6f ? std::clamp(dq / (dp + dq), 0.0f, 1.0f) : 0.5f;
                    cut = {along(p, q, f), {-way[0], -way[1], -way[2]}, out};
                }
            }
        }
        if (least < std::numeric_limits<float>::max() && (!best || cut.depth > best->depth)) {
            best = cut;
        }
    }
    return best;
}

// A hull as a brush: the box against each plane pushed out by its reach.
void Collision::trace_hull(Sweep& s, const Hull& hull) const {
    if ((!hull.shadow && (s.mask & contents::SkipShadowless)) || (hull.box && (s.mask & contents::SkipBoxProps))) {
        return;
    }
    float enter = -1.0f, leave = 1.0f;
    bool start_out = false, end_out = false;
    Vec3 hit_normal{};
    // Whether the sweep misses it by this plane, pushed out by the box's reach.
    const auto misses = [&](const Vec3& n, float dist) {
        const float d1 = dot(s.start, n) - dist;
        const float d2 = dot(s.end, n) - dist;
        end_out = end_out || d2 > 0;
        start_out = start_out || d1 > 0;
        if (d1 > 0 && d2 > 0) { // As trace_brush.
            return true;
        }
        if (d1 <= 0 && d2 <= 0) {
            return false;
        }
        if (d1 > d2) {
            const float f = std::max(d1 - kClipEpsilon, 0.0f) / (d1 - d2);
            if (f > enter) {
                enter = f;
                hit_normal = n;
            }
        } else {
            leave = std::min(leave, (d1 + kClipEpsilon) / (d1 - d2));
        }
        return false;
    };
    if (!s.axes) {
        for (const auto& [n, d] : hull.planes) {
            if (misses(n, d + reach(n, s.extents))) {
                return;
            }
        }
    } else {
        // The box turned to the hull: its reach along each plane by its own
        // axes, and its own six faces against the hull's corners. (Until
        // 2026-12-30 the box about the turned box stood for it: a person's,
        // tall and narrow, lay half over in a tilted prop's space, and was
        // stopped by a small piece 30 units off.)
        for (const auto& [n, d] : hull.planes) {
            const Vec3 along{dot(n, s.axes[0]), dot(n, s.axes[1]), dot(n, s.axes[2])};
            if (misses(n, d + reach(along, s.half))) {
                return;
            }
        }
        for (std::size_t k = 0; k < 3; ++k) {
            const Vec3& a = s.axes[k];
            float lo = dot(hull.points[0], a), hi = lo;
            for (const Vec3& p : hull.points) {
                const float v = dot(p, a);
                lo = std::min(lo, v);
                hi = std::max(hi, v);
            }
            if (misses(a, hi + s.half[k]) || misses({-a[0], -a[1], -a[2]}, -lo + s.half[k])) {
                return;
            }
        }
    }
    Trace& r = s.result;
    if (!start_out) {
        r.start_solid = true;
        if (!end_out) {
            r.all_solid = true;
            r.fraction = 0;
            r.contents = contents::Solid;
        }
        return;
    }
    if (enter < leave && enter > -1 && enter < r.fraction) {
        r.fraction = std::max(enter, 0.0f);
        r.normal = hit_normal;
        r.contents = contents::Solid;
        r.texinfo = -1;
    }
}

// Displacements: the box against each triangle by separating axes (the
// triangle's normal, the box's axes, and the triangle's edges crossed with
// them), each giving the times the box overlaps the triangle along it.
void Collision::trace_displacements(Sweep& s) const {
    const std::int64_t x0 = cell_of(s.lo[0]), x1 = cell_of(s.hi[0]), y0 = cell_of(s.lo[1]), y1 = cell_of(s.hi[1]);
    if ((x1 - x0 + 1) * (y1 - y0 + 1) > 64) {
        // A long sweep: every displacement's chunks.
        for (const Displacement& d : displacements_) {
            if (d.maxs[0] < s.lo[0] || d.mins[0] > s.hi[0] || d.maxs[1] < s.lo[1] || d.mins[1] > s.hi[1] ||
                d.maxs[2] < s.lo[2] || d.mins[2] > s.hi[2]) {
                continue;
            }
            for (const Displacement::Chunk& c : d.chunks) {
                trace_chunk(s, d, c);
            }
        }
        return;
    }
    for (std::int64_t x = x0; x <= x1; ++x) {
        for (std::int64_t y = y0; y <= y1; ++y) {
            const auto it = chunk_cells_.find(cell_key(x, y));
            if (it == chunk_cells_.end()) {
                continue;
            }
            for (const std::uint32_t i : it->second) {
                if (chunk_stamp_[i] == stamp_) {
                    continue;
                }
                chunk_stamp_[i] = stamp_;
                const Displacement& d = displacements_[chunk_refs_[i].displacement];
                trace_chunk(s, d, d.chunks[chunk_refs_[i].chunk]);
            }
        }
    }
}

void Collision::trace_chunk(Sweep& s, const Displacement& d, const Displacement::Chunk& c) const {
    if (c.maxs[0] < s.lo[0] || c.mins[0] > s.hi[0] || c.maxs[1] < s.lo[1] || c.mins[1] > s.hi[1] ||
        c.maxs[2] < s.lo[2] || c.mins[2] > s.hi[2]) {
        return;
    }
    const bool point = s.extents[0] == 0 && s.extents[1] == 0 && s.extents[2] == 0;
    for (std::uint32_t ti = c.first; ti < c.first + c.count; ++ti) {
            const Triangle& t = d.triangles[ti];
            if (point) {
                // A point's sweep: where it crosses the triangle's plane, if
                // that is inside the triangle (what the axes below come to
                // for a box with no size, at a tenth of the work).
                const auto& [n, dist] = d.planes[ti];
                const float d1 = dot(n, s.start) - dist, d2 = dot(n, s.end) - dist;
                if (d1 == d2 || (d1 > 0 && d2 > 0) || (d1 < 0 && d2 < 0)) {
                    continue;
                }
                const float f = d1 / (d1 - d2);
                if (f < 0 || f > 1 || f >= s.result.fraction) {
                    continue;
                }
                const Vec3 p{s.start[0] + s.delta[0] * f, s.start[1] + s.delta[1] * f, s.start[2] + s.delta[2] * f};
                if (dot(cross(sub(t.b, t.a), sub(p, t.a)), n) < 0 || dot(cross(sub(t.c, t.b), sub(p, t.b)), n) < 0 ||
                    dot(cross(sub(t.a, t.c), sub(p, t.c)), n) < 0) {
                    continue;
                }
                const float v = d2 - d1; // Its way along the normal.
                const Vec3 normal = v > 0 ? Vec3{-n[0], -n[1], -n[2]} : n;
                const float approach = std::abs(v);
                const float back_off = approach > 1e-6f ? kClipEpsilon / approach
                                                        : kClipEpsilon / std::max(std::sqrt(dot(s.delta, s.delta)), 1e-6f);
                s.result.fraction = std::max(f - back_off, 0.0f);
                s.result.normal = normal;
                s.result.contents = contents::Solid;
                s.result.texinfo = d.texinfo;
                continue;
            }
            bool outside = false;
            for (int k = 0; k < 3 && !outside; ++k) {
                const float tmin = std::min({t.a[k], t.b[k], t.c[k]}), tmax = std::max({t.a[k], t.b[k], t.c[k]});
                outside = tmax < s.lo[k] || tmin > s.hi[k];
            }
            if (outside) {
                continue;
            }
            const Vec3 e0 = sub(t.b, t.a), e1 = sub(t.c, t.b), e2 = sub(t.a, t.c);
            Vec3 axes[13];
            axes[0] = cross(e0, sub(t.c, t.a));
            axes[1] = {1, 0, 0};
            axes[2] = {0, 1, 0};
            axes[3] = {0, 0, 1};
            int count = 4;
            for (const Vec3& e : {e0, e1, e2}) {
                for (int k = 1; k <= 3; ++k) {
                    axes[count++] = cross(e, axes[k]);
                }
            }
            float enter = -std::numeric_limits<float>::max(), leave = std::numeric_limits<float>::max();
            Vec3 normal{};
            bool separated = false;
            for (int i = 0; i < count && !separated; ++i) {
                Vec3 a = axes[i];
                const float len = std::sqrt(dot(a, a));
                if (len < 1e-6f) {
                    continue;
                }
                a = {a[0] / len, a[1] / len, a[2] / len};
                const float p0 = dot(a, t.a), p1 = dot(a, t.b), p2 = dot(a, t.c);
                const float r = reach(a, s.extents);
                const float c0 = dot(a, s.start), v = dot(a, s.delta);
                const float lo = std::min({p0, p1, p2}) - r - c0;
                const float hi = std::max({p0, p1, p2}) + r - c0;
                if (std::abs(v) < 1e-9f) {
                    separated = lo > 0 || hi < 0;
                    continue;
                }
                float t0 = lo / v, t1 = hi / v;
                if (t0 > t1) {
                    std::swap(t0, t1);
                }
                if (t0 > enter) {
                    enter = t0;
                    normal = v > 0 ? Vec3{-a[0], -a[1], -a[2]} : a;
                }
                leave = std::min(leave, t1);
                separated = enter > leave;
            }
            if (separated || enter > 1 || enter >= s.result.fraction) {
                continue;
            }
            if (enter < 0) {
                // Overlapping already at the start: free to go on, but for
                // a drop into ground it could stand on, which that ground
                // stops at once. (The original stops every sweep that goes
                // further in through a triangle's front, engine.dll
                // 0x2005bb70, where a start before 0 counts as 0. All of
                // that here, and the player sneaking up sm_warehouse_1's
                // rubble, always a hair in one of its faces, stuck. Until
                // 2026-12-30 nothing was stopped: an NPC pushed into the
                // sand of Santa Monica's beach fell through it.)
                // A face's corners go round clockwise seen from its front,
                // and its grid's triangles with them: the front is against
                // their planes' normals.
                constexpr float kStandsOn = 0.7f; // The least upward normal of a floor.
                const Vec3& back = d.planes[ti].first;
                const Vec3 n{-back[0], -back[1], -back[2]};
                const float length = std::sqrt(dot(s.delta, s.delta));
                if (length < 1e-6f || n[2] < kStandsOn || s.delta[2] > -kStandsOn * length) {
                    continue;
                }
                s.result.fraction = 0.0f;
                s.result.normal = n;
                s.result.contents = contents::Solid;
                s.result.texinfo = d.texinfo;
                continue;
            }
            const float approach = -dot(normal, s.delta);
            const float back_off = approach > 1e-6f ? kClipEpsilon / approach
                                                    : kClipEpsilon / std::max(std::sqrt(dot(s.delta, s.delta)), 1e-6f);
            s.result.fraction = std::max(enter - back_off, 0.0f);
            s.result.normal = normal;
            s.result.contents = contents::Solid;
            s.result.texinfo = d.texinfo;
    }
}

} // namespace openbl::sim
