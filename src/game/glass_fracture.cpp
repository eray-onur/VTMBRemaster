#include "openbl/game/glass_fracture.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <utility>

namespace openbl::game {

namespace {

using formats::Vec3;

constexpr float kTau = 6.28318530718f;

Vec3 add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 scale(const Vec3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
float length(const Vec3& a) { return std::sqrt(dot(a, a)); }
Vec3 unit(const Vec3& a, const Vec3& otherwise) {
    const float l = length(a);
    return l > 1e-6f ? scale(a, 1.0f / l) : otherwise;
}
// `v` turned by `angle` about the unit `axis`.
Vec3 turned(const Vec3& v, const Vec3& axis, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return add(add(scale(v, c), scale(cross(axis, v), s)), scale(axis, dot(axis, v) * (1.0f - c)));
}

float smoothstep(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// 0 to 1 from two numbers and the seed, the same every time.
float hash(std::uint32_t seed, std::uint32_t a, std::uint32_t b = 0) {
    std::uint32_t h = seed * 0x9e3779b1u ^ (a + 0x7f4a7c15u) * 0x85ebca6bu ^ (b + 0x1656u) * 0xc2b2ae35u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return static_cast<float>(h >> 8) / 16777216.0f;
}

} // namespace

void GlassPolygon::clip(float a, float b, float c, int side) {
    std::vector<GlassPoint> points;
    std::vector<int> edges;
    const std::size_t n = corners.size();
    for (std::size_t i = 0; i < n; ++i) {
        const GlassPoint& p = corners[i];
        const GlassPoint& q = corners[(i + 1) % n];
        const float dp = a * p[0] + b * p[1] - c, dq = a * q[0] + b * q[1] - c;
        const auto meets = [&] {
            const float t = dp / (dp - dq);
            return GlassPoint{p[0] + (q[0] - p[0]) * t, p[1] + (q[1] - p[1]) * t};
        };
        if (dp <= 0.0f) {
            points.push_back(p);
            edges.push_back(sides[i]);
            if (dq > 0.0f) {
                points.push_back(meets()); // Out here: the cut runs from this point.
                edges.push_back(side);
            }
        } else if (dq <= 0.0f) {
            points.push_back(meets()); // In here, along the same side.
            edges.push_back(sides[i]);
        }
    }
    // Corners on top of each other go.
    for (std::size_t i = 0; i < points.size() && points.size() >= 3;) {
        const GlassPoint& p = points[i];
        const GlassPoint& q = points[(i + 1) % points.size()];
        if (std::hypot(p[0] - q[0], p[1] - q[1]) < 1e-3f) {
            points.erase(points.begin() + static_cast<std::ptrdiff_t>(i));
            edges.erase(edges.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
    if (points.size() < 3) {
        points.clear();
        edges.clear();
    }
    corners = std::move(points);
    sides = std::move(edges);
}

float GlassPolygon::area() const {
    float twice = 0;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const GlassPoint& p = corners[i];
        const GlassPoint& q = corners[(i + 1) % corners.size()];
        twice += p[0] * q[1] - q[0] * p[1];
    }
    return twice * 0.5f;
}

GlassPoint GlassPolygon::centre() const {
    if (corners.empty()) {
        return {};
    }
    const GlassPoint o = corners[0]; // (About a corner of its own, so nothing is lost far from the origin.)
    float twice = 0, x = 0, y = 0;
    for (std::size_t i = 1; i + 1 < corners.size(); ++i) {
        const float ax = corners[i][0] - o[0], ay = corners[i][1] - o[1];
        const float bx = corners[i + 1][0] - o[0], by = corners[i + 1][1] - o[1];
        const float k = ax * by - bx * ay;
        twice += k;
        x += (ax + bx) * k;
        y += (ay + by) * k;
    }
    return twice > 1e-6f ? GlassPoint{o[0] + x / (3.0f * twice), o[1] + y / (3.0f * twice)} : o;
}

std::vector<GlassPolygon> fracture_glass(float width, float height, const GlassPoint& hit, std::uint32_t seed) {
    std::vector<GlassPolygon> out;
    if (!(width > 0.0f) || !(height > 0.0f)) {
        return out;
    }
    std::mt19937 rng(seed);
    const auto random = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    float reach = 0;
    for (const GlassPoint& c : {GlassPoint{0, 0}, GlassPoint{width, 0}, GlassPoint{0, height}, GlassPoint{width, height}}) {
        reach = std::max(reach, std::hypot(c[0] - hit[0], c[1] - hit[1]));
    }
    // As plate glass breaks: straight cracks run out from the hit, more of
    // them farther out, and shorter ones cross from each to the next.
    // points[0] is the hit; then ring after ring, one point a crack.
    struct Ring {
        int first = 0, count = 0;
    };
    std::vector<GlassPoint> points{hit};
    std::vector<Ring> rings;
    std::vector<float> angles, radii; // Of the last ring's points.
    int rays = 13;
    for (int j = 0; j < rays; ++j) {
        angles.push_back((static_cast<float>(j) + random(-0.3f, 0.3f)) / static_cast<float>(rays) * kTau);
    }
    float r = 1.6f, step = 1.6f;
    for (bool last = false; !last;) {
        if (!rings.empty() && kTau * r / static_cast<float>(rays) > 13.0f) {
            // Twice the cracks from here on: a new one between each two.
            std::vector<float> more;
            for (int j = 0; j < rays; ++j) {
                const auto a = static_cast<std::size_t>(j), b = static_cast<std::size_t>((j + 1) % rays);
                const float to = angles[b] + (j + 1 == rays ? kTau : 0.0f);
                more.push_back(angles[a]);
                more.push_back(angles[a] + (to - angles[a]) * random(0.35f, 0.65f));
            }
            angles = std::move(more);
            rays *= 2;
        }
        const bool doubled = !rings.empty() && rings.back().count != rays;
        last = r - step * 0.45f > reach * 1.1f; // All of it past the glass's corners.
        radii.assign(static_cast<std::size_t>(rays), 0.0f);
        for (std::size_t j = 0; j < radii.size(); ++j) {
            radii[j] = r + step * random(-0.35f, 0.35f);
        }
        for (std::size_t j = 1; doubled && j < radii.size(); j += 2) {
            // Not within the line from its one neighbour to the other, so
            // that the piece inside stays convex.
            const float a = radii[j - 1], b = radii[(j + 1) % radii.size()];
            const float to = angles[(j + 1) % radii.size()] + (j + 1 == radii.size() ? kTau : 0.0f);
            const float line = a * b * std::sin(to - angles[j - 1]) /
                               (a * std::sin(angles[j] - angles[j - 1]) + b * std::sin(to - angles[j]));
            radii[j] = std::max(radii[j], line * 1.01f);
        }
        rings.push_back({static_cast<int>(points.size()), rays});
        for (std::size_t j = 0; j < radii.size(); ++j) {
            points.push_back({hit[0] + std::cos(angles[j]) * radii[j], hit[1] + std::sin(angles[j]) * radii[j]});
        }
        step = std::min(1.8f + r * 0.38f, 15.0f);
        r += step;
    }
    // The pieces, as their points: between two cracks, from a ring to the
    // next, some over two rings, some split corner to corner into long
    // points.
    std::vector<std::vector<int>> pieces;
    const auto ring_point = [&](std::size_t k, int j) { return rings[k].first + (j + rings[k].count) % rings[k].count; };
    for (int j = 0; j < rings[0].count; ++j) {
        pieces.push_back({0, ring_point(0, j), ring_point(0, j + 1)});
    }
    std::vector<bool> taken; // Of the band between rings k and k + 1, by the one before.
    for (std::size_t k = 0; k + 1 < rings.size(); ++k) {
        std::vector<bool> next(static_cast<std::size_t>(rings[k + 1].count), false);
        const int by = rings[k + 1].count / rings[k].count;
        for (int j = 0; j < rings[k].count; ++j) {
            if (static_cast<std::size_t>(j) < taken.size() && taken[static_cast<std::size_t>(j)]) {
                continue;
            }
            std::vector<int> piece{ring_point(k, j), ring_point(k + 1, j * by)};
            std::size_t outer = k + 1;
            int at = j * by, wide = by;
            if (by == 1 && k + 2 < rings.size() && random(0.0f, 1.0f) < 0.4f) {
                next[static_cast<std::size_t>(j)] = true;
                wide = rings[k + 2].count / rings[k + 1].count;
                at = j * wide;
                outer = k + 2;
                piece.push_back(ring_point(outer, at));
            }
            const std::size_t left = piece.size() - 1;
            for (int m = 1; m <= wide; ++m) {
                piece.push_back(ring_point(outer, at + m));
            }
            const std::size_t right = piece.size() - 1;
            if (outer == k + 2) {
                piece.push_back(ring_point(k + 1, j + 1));
            }
            piece.push_back(ring_point(k, j + 1));
            if (const float roll = random(0.0f, 1.0f); roll < 0.55f) {
                // From one inner corner to the outer one across.
                const std::size_t a = roll < 0.275f ? 0 : left, b = roll < 0.275f ? right : piece.size() - 1;
                std::vector<int> one(piece.begin() + static_cast<std::ptrdiff_t>(a),
                                     piece.begin() + static_cast<std::ptrdiff_t>(b) + 1);
                std::vector<int> two(piece.begin(), piece.begin() + static_cast<std::ptrdiff_t>(a) + 1);
                two.insert(two.end(), piece.begin() + static_cast<std::ptrdiff_t>(b), piece.end());
                pieces.push_back(std::move(one));
                pieces.push_back(std::move(two));
            } else {
                pieces.push_back(std::move(piece));
            }
        }
        taken = std::move(next);
    }
    // Who is beyond each side: the piece that runs along it the other way.
    std::map<std::pair<int, int>, int> along;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        for (std::size_t k = 0; k < pieces[i].size(); ++k) {
            along[{pieces[i][k], pieces[i][(k + 1) % pieces[i].size()]}] = static_cast<int>(i);
        }
    }
    std::vector<int> index(pieces.size(), GlassPolygon::kFrame);
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        GlassPolygon p;
        for (std::size_t k = 0; k < pieces[i].size(); ++k) {
            const int a = pieces[i][k], b = pieces[i][(k + 1) % pieces[i].size()];
            const auto beyond = along.find({b, a});
            p.corners.push_back(points[static_cast<std::size_t>(a)]);
            p.sides.push_back(beyond != along.end() ? beyond->second : GlassPolygon::kFrame);
        }
        p.clip(-1, 0, 0, GlassPolygon::kFrame);
        p.clip(0, -1, 0, GlassPolygon::kFrame);
        p.clip(1, 0, width, GlassPolygon::kFrame);
        p.clip(0, 1, height, GlassPolygon::kFrame);
        if (p.corners.size() >= 3 && p.area() > 1e-3f) {
            index[i] = static_cast<int>(out.size());
            out.push_back(std::move(p));
        }
    }
    for (GlassPolygon& p : out) {
        for (int& side : p.sides) {
            side = side >= 0 ? index[static_cast<std::size_t>(side)] : side;
        }
    }
    return out;
}

std::vector<GlassPolygon> split_glass(const GlassPolygon& piece, int count, std::mt19937& rng) {
    const auto random = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    std::vector<GlassPolygon> out{piece};
    for (int tries = 0; static_cast<int>(out.size()) < count && tries < count * 2; ++tries) {
        const auto largest = std::max_element(out.begin(), out.end(),
                                              [](const GlassPolygon& a, const GlassPolygon& b) { return a.area() < b.area(); });
        const GlassPoint c = largest->centre();
        GlassPoint far = c;
        float reach = 0;
        for (const GlassPoint& p : largest->corners) {
            if (const float d = std::hypot(p[0] - c[0], p[1] - c[1]); d > reach) {
                reach = d;
                far = p;
            }
        }
        // Across the way to its farthest corner, more or less, not quite
        // through its middle.
        const float a = std::atan2(far[1] - c[1], far[0] - c[0]) + random(-0.7f, 0.7f);
        const float nx = std::cos(a), ny = std::sin(a);
        const float at = nx * c[0] + ny * c[1] + random(-0.3f, 0.3f) * reach;
        GlassPolygon one = *largest, two = *largest;
        one.clip(nx, ny, at, GlassPolygon::kCut);
        two.clip(-nx, -ny, -at, GlassPolygon::kCut);
        if (one.corners.size() >= 3 && two.corners.size() >= 3) {
            *largest = std::move(one);
            out.push_back(std::move(two));
        }
    }
    return out;
}

BrokenWindow::BrokenWindow(const sim::GlassPanes& panes, const GlassPoint& hit, std::uint32_t seed)
    : hit_(hit), seed_(seed) {
    if (panes.wide <= 0 || panes.high <= 0) {
        return;
    }
    pieces_ = fracture_glass(static_cast<float>(panes.wide) * panes.panel_width,
                             static_cast<float>(panes.high) * panes.panel_height, hit, seed);
    for (const GlassPolygon& p : pieces_) {
        const GlassPoint c = p.centre();
        centres_.push_back(c);
        pane_.push_back({std::clamp(static_cast<int>(c[0] / panes.panel_width), 0, panes.wide - 1),
                         std::clamp(static_cast<int>(c[1] / panes.panel_height), 0, panes.high - 1)});
    }
}

std::optional<sim::GlassPanes> glass_brush(const formats::BspFile& bsp, std::size_t model, const Vec3& offset,
                                           const std::function<bool(std::int32_t)>& glass) {
    if (model >= bsp.models.size()) {
        return std::nullopt;
    }
    const formats::BspModel& m = bsp.models[model];
    struct Face {
        Vec3 normal{};
        std::vector<Vec3> corners;
        float area = 0;
    };
    std::vector<Face> faces;
    for (std::int32_t i = m.first_face; i < m.first_face + m.num_faces; ++i) {
        const formats::BspFace& f = bsp.faces[static_cast<std::size_t>(i)];
        if (!glass(f.texinfo)) {
            continue;
        }
        Face face;
        face.normal = bsp.planes[f.plane].normal;
        if (f.side != 0) {
            face.normal = scale(face.normal, -1.0f);
        }
        for (std::size_t k = 0; k < f.num_edges; ++k) {
            const std::int32_t e = bsp.surf_edges[static_cast<std::size_t>(f.first_edge) + k];
            const auto& edge = bsp.edges[static_cast<std::size_t>(std::abs(e))];
            face.corners.push_back(add(bsp.vertices[edge[e >= 0 ? 0 : 1]], offset));
        }
        Vec3 twice{};
        for (std::size_t k = 1; k + 1 < face.corners.size(); ++k) {
            twice = add(twice, cross(sub(face.corners[k], face.corners[0]), sub(face.corners[k + 1], face.corners[0])));
        }
        face.area = length(twice) * 0.5f;
        faces.push_back(std::move(face));
    }
    const auto largest = std::max_element(faces.begin(), faces.end(), [](const Face& a, const Face& b) { return a.area < b.area; });
    if (largest == faces.end() || largest->area < 1.0f) {
        return std::nullopt;
    }
    sim::GlassPanes out;
    out.broken = true;
    out.wide = out.high = 1;
    out.normal = largest->normal;
    // Up the pane, or along the world's x where it lies flat.
    const Vec3 up = std::abs(out.normal[2]) < 0.9f ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
    out.right = unit(cross(up, out.normal), {0, 1, 0});
    out.up = cross(out.normal, out.right);
    const Vec3 at = largest->corners.front();
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    for (const Face& f : faces) {
        if (dot(f.normal, out.normal) < 0.99f || std::abs(dot(sub(f.corners.front(), at), out.normal)) > 0.5f) {
            continue;
        }
        for (const Vec3& c : f.corners) {
            const float p[2] = {dot(sub(c, at), out.right), dot(sub(c, at), out.up)};
            for (int k = 0; k < 2; ++k) {
                lo[k] = std::min(lo[k], p[k]);
                hi[k] = std::max(hi[k], p[k]);
            }
        }
    }
    out.corner = add(at, add(scale(out.right, lo[0]), scale(out.up, lo[1])));
    out.panel_width = hi[0] - lo[0];
    out.panel_height = hi[1] - lo[1];
    out.solid[0] = true;
    return out;
}

bool BrokenWindow::there(const sim::GlassPanes& panes, std::size_t piece) const {
    return panes.pane(pane_[piece][0], pane_[piece][1]);
}

std::vector<std::size_t> BrokenWindow::gone(const sim::GlassPanes* before, const sim::GlassPanes& now) const {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        if (!there(now, i) && (!before || !before->broken || there(*before, i))) {
            out.push_back(i);
        }
    }
    return out;
}

std::vector<FramedGlass> BrokenWindow::framed(const sim::GlassPanes& panes) const {
    std::vector<FramedGlass> out;
    const auto world = [&](const GlassPoint& p) {
        return add(panes.corner, add(scale(panes.right, p[0]), scale(panes.up, p[1])));
    };
    // Where the glass is gone, or, with none gone, was struck.
    std::vector<GlassPoint> holes;
    for (int w = 0; w < panes.wide; ++w) {
        for (int h = 0; h < panes.high; ++h) {
            if (!panes.pane(w, h)) {
                holes.push_back({(static_cast<float>(w) + 0.5f) * panes.panel_width,
                                 (static_cast<float>(h) + 0.5f) * panes.panel_height});
            }
        }
    }
    if (holes.empty()) {
        holes.push_back(hit_);
    }
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        const GlassPolygon& piece = pieces_[i];
        const auto id = static_cast<std::uint32_t>(i);
        if (!there(panes, i)) {
            // A splinter the frame holds, on most of the pieces that met it.
            const auto edge = std::find(piece.sides.begin(), piece.sides.end(), GlassPolygon::kFrame);
            if (edge == piece.sides.end() || hash(seed_, id, 1) > 0.7f) {
                continue;
            }
            const auto e = static_cast<std::size_t>(edge - piece.sides.begin());
            const GlassPoint& a = piece.corners[e];
            const GlassPoint& b = piece.corners[(e + 1) % piece.corners.size()];
            const float l = std::hypot(b[0] - a[0], b[1] - a[1]);
            if (l < 0.4f) {
                continue;
            }
            // Cut from each end of the side toward a point over it.
            const float tall = std::min(0.6f + 2.4f * hash(seed_, id, 2), l * 0.9f), at = 0.2f + 0.6f * hash(seed_, id, 3);
            const float dx = (b[0] - a[0]) / l, dy = (b[1] - a[1]) / l;
            const GlassPoint tip{a[0] + dx * l * at - dy * tall, a[1] + dy * l * at + dx * tall};
            GlassPolygon splinter = piece;
            const auto cut = [&](const GlassPoint& from, const GlassPoint& to) { // Keeps what is right of from -> to.
                const float nx = -(to[1] - from[1]), ny = to[0] - from[0];
                splinter.clip(nx, ny, nx * from[0] + ny * from[1], GlassPolygon::kCut);
            };
            cut(a, tip);
            if (splinter.corners.size() >= 3) {
                cut(tip, b);
            }
            if (splinter.corners.size() < 3 || splinter.area() < 0.05f) {
                continue;
            }
            FramedGlass f;
            for (std::size_t k = 0; k < splinter.corners.size(); ++k) {
                f.corners.push_back(world(splinter.corners[k]));
                f.sides.push_back(splinter.sides[k] == GlassPolygon::kFrame ? 0.0f : FramedGlass::kOpen);
            }
            out.push_back(std::move(f));
            continue;
        }
        float nearest = 1e9f;
        for (const GlassPoint& h : holes) {
            nearest = std::min(nearest, std::hypot(h[0] - centres_[i][0], h[1] - centres_[i][1]));
        }
        // The cracks fade out away from the hole, but for a few long ones.
        const float shows = 1.0f - smoothstep(16.0f, 46.0f, nearest);
        FramedGlass f;
        for (std::size_t k = 0; k < piece.corners.size(); ++k) {
            f.corners.push_back(world(piece.corners[k]));
            const int beyond = piece.sides[k];
            if (beyond < 0) {
                f.sides.push_back(0.0f);
            } else if (!there(panes, static_cast<std::size_t>(beyond))) {
                f.sides.push_back(FramedGlass::kOpen);
            } else {
                // The same from both pieces.
                const auto other = static_cast<std::uint32_t>(beyond);
                const bool runs = hash(seed_, std::min(id, other), std::max(id, other) + 16u) < 0.3f;
                f.sides.push_back(std::max(shows, runs ? 0.75f * (1.0f - smoothstep(60.0f, 130.0f, nearest)) : 0.0f));
            }
        }
        const float lean = 0.55f * shows;
        f.lean = add(scale(panes.right, (hash(seed_, id, 4) - 0.5f) * lean), scale(panes.up, (hash(seed_, id, 5) - 0.5f) * lean));
        out.push_back(std::move(f));
    }
    return out;
}

namespace {

// A piece's mesh, about its middle and flat in z, onto `mesh`: what
// GlassDebris::Drawn describes, for the pose `slot`.
void cut_mesh(std::vector<float>& mesh, const GlassPolygon& piece, float thickness, std::size_t index) {
    const GlassPoint c = piece.centre();
    const auto slot = static_cast<float>(index);
    const auto vertex = [&](float x, float y, float z, const Vec3& n, float inside) {
        mesh.insert(mesh.end(), {x, y, z, n[0], n[1], n[2], inside, slot});
    };
    const float half = thickness * 0.5f;
    for (std::size_t k = 0; k < piece.corners.size(); ++k) {
        const GlassPoint &p = piece.corners[k], &q = piece.corners[(k + 1) % piece.corners.size()];
        const float px = p[0] - c[0], py = p[1] - c[1], qx = q[0] - c[0], qy = q[1] - c[1];
        const float l = std::max(std::hypot(qx - px, qy - py), 1e-4f);
        const Vec3 out{(qy - py) / l, -(qx - px) / l, 0.0f};
        const float inside = std::max(out[0] * px + out[1] * py, 0.0f); // The middle's distance from this side.
        // One face for both (it is glass), and the edge.
        vertex(0, 0, 0, {0, 0, 1}, inside);
        vertex(px, py, 0, {0, 0, 1}, 0);
        vertex(qx, qy, 0, {0, 0, 1}, 0);
        vertex(px, py, -half, out, -1);
        vertex(qx, qy, -half, out, -1);
        vertex(qx, qy, half, out, -1);
        vertex(px, py, -half, out, -1);
        vertex(qx, qy, half, out, -1);
        vertex(px, py, half, out, -1);
    }
}

} // namespace

void GlassDebris::throw_out(const BrokenWindow& window, const std::vector<std::size_t>& which, const sim::GlassPanes& panes,
                      const sim::World::Shatter& shatter) {
    Throw t;
    auto mesh = std::make_shared<std::vector<float>>();
    const Vec3 across = cross(panes.right, panes.up);
    for (const std::size_t i : which) {
        const GlassPolygon& piece = window.pieces()[i];
        const GlassPoint c = piece.centre();
        cut_mesh(*mesh, piece, kThickness, t.pieces.size());
        Piece b;
        b.at = add(panes.corner, add(scale(panes.right, c[0]), scale(panes.up, c[1])));
        b.basis = {panes.right, panes.up, across};
        // As the original flings its shards (force x 40 over the square of
        // the distance, most of them), kept in bounds near the hit.
        const Vec3 d = sub(b.at, shatter.force_origin);
        const float d2 = dot(d, d);
        const float share = random(0.0f, 1.0f) < 0.75f ? random(0.6f, 1.2f) : 0.15f;
        b.velocity = scale(shatter.force, share * 40.0f / (d2 + 70.0f));
        if (const float speed = length(b.velocity); speed > 600.0f) {
            b.velocity = scale(b.velocity, 600.0f / speed);
        }
        b.velocity = add(b.velocity, {random(-25.0f, 25.0f), random(-25.0f, 25.0f), random(-25.0f, 25.0f)});
        b.axis = unit({random(-1.0f, 1.0f), random(-1.0f, 1.0f), random(-1.0f, 1.0f)}, {1, 0, 0});
        // Small ones spin faster.
        b.spin = random(-9.0f, 9.0f) / std::max(std::sqrt(piece.area()) * 0.35f, 0.7f);
        b.life = kLies * random(0.8f, 1.2f);
        b.reach = std::sqrt(piece.area() / 3.14159265f) * 1.2f;
        if (b.reach > 1.5f) {
            b.shape = piece;
            for (GlassPoint& p : b.shape.corners) {
                p = {p[0] - c[0], p[1] - c[1]};
            }
        }
        t.pieces.push_back(b);
    }
    keep(std::move(t), std::move(mesh));
}

void GlassDebris::chip(const Vec3& at, const Vec3& normal, int count) {
    Throw t;
    auto mesh = std::make_shared<std::vector<float>>();
    const Vec3 n = unit(normal, {0, 0, 1});
    const Vec3 side = unit(cross(n, std::abs(n[2]) < 0.9f ? Vec3{0, 0, 1} : Vec3{1, 0, 0}), {1, 0, 0});
    for (int i = 0; i < count; ++i) {
        // A crumb: three to five corners round its middle.
        GlassPolygon crumb;
        const int corners = 3 + static_cast<int>(random(0.0f, 2.99f));
        const float size = random(0.25f, 0.9f);
        for (int k = 0; k < corners; ++k) {
            const float a = (static_cast<float>(k) + random(-0.25f, 0.25f)) * 6.2831853f / static_cast<float>(corners);
            const float r = size * random(0.6f, 1.2f);
            crumb.corners.push_back({std::cos(a) * r, std::sin(a) * r});
            crumb.sides.push_back(GlassPolygon::kCut);
        }
        cut_mesh(*mesh, crumb, kThickness, t.pieces.size());
        Piece b;
        b.at = add(at, scale(n, 0.5f));
        b.basis = {side, cross(n, side), n};
        b.velocity = add(scale(n, random(30.0f, 150.0f)),
                         {random(-60.0f, 60.0f), random(-60.0f, 60.0f), random(-30.0f, 90.0f)});
        b.axis = unit({random(-1.0f, 1.0f), random(-1.0f, 1.0f), random(-1.0f, 1.0f)}, {1, 0, 0});
        b.spin = random(-12.0f, 12.0f);
        b.life = kCrumbsLie * random(0.8f, 1.2f);
        b.reach = size;
        t.pieces.push_back(b);
    }
    keep(std::move(t), std::move(mesh));
}

void GlassDebris::keep(Throw t, std::shared_ptr<std::vector<float>> mesh) {
    if (t.pieces.empty()) {
        return;
    }
    t.id = next_++;
    t.mesh = std::move(mesh);
    t.origin = t.pieces.front().at;
    throws_.push_back(std::move(t));
    while (size() > kMost && throws_.size() > 1) {
        throws_.erase(throws_.begin());
    }
}

void GlassDebris::smash(Piece& p, const Vec3& normal, Throw& into, std::vector<float>& mesh) {
    const int count = std::clamp(static_cast<int>(p.shape.area() / 9.0f) + 2, 3, 9);
    for (const GlassPolygon& part : split_glass(p.shape, count, rng_)) {
        const GlassPoint c = part.centre();
        const Vec3 off = add(scale(p.basis[0], c[0]), scale(p.basis[1], c[1]));
        cut_mesh(mesh, part, kThickness, into.pieces.size());
        Piece b;
        b.at = p.at;
        b.basis = p.basis;
        // Apart from the others, and up off what it struck. (Its middle
        // starts on this side of that.)
        const float below = std::min(dot(off, normal), 0.0f);
        b.at = add(b.at, sub(off, scale(normal, below)));
        b.velocity = add(add(scale(p.velocity, random(0.5f, 1.0f)), scale(unit(off, normal), random(15.0f, 70.0f))),
                         scale(normal, random(15.0f, 75.0f)));
        b.axis = unit({random(-1.0f, 1.0f), random(-1.0f, 1.0f), random(-1.0f, 1.0f)}, {1, 0, 0});
        b.spin = random(-10.0f, 10.0f);
        b.life = kLies * random(0.8f, 1.2f);
        b.reach = std::sqrt(part.area() / 3.14159265f) * 1.2f;
        into.pieces.push_back(b);
    }
    p.age = p.life + kFades; // It is those now.
}

Vec3 GlassDebris::overhang(const Piece& p, const Trace& trace) {
    Vec3 off{}, one{};
    int hangs = 0;
    for (const Vec3& way : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{-1, 0, 0}, Vec3{0, -1, 0}}) {
        const Vec3 side = add(p.at, scale(way, p.reach));
        if (trace(p.at, side).fraction < 1.0f) {
            continue; // Against something.
        }
        if (trace(side, add(side, {0, 0, -(p.reach + 2.0f)})).fraction >= 1.0f) {
            off = add(off, way);
            ++hangs;
            if (random(0.0f, 1.0f) * static_cast<float>(hangs) < 1.0f) {
                one = way;
            }
        }
    }
    // Over both edges of something narrow: one way or the other.
    return hangs > 0 ? unit(off, one) : Vec3{};
}

void GlassDebris::step(float dt, const Trace& trace) {
    dt = std::min(dt, 0.1f);
    landings_.clear();
    Throw smashed; // This step's, together.
    auto mesh = std::make_shared<std::vector<float>>();
    for (Throw& t : throws_) {
        for (Piece& p : t.pieces) {
            p.age += dt;
            if (p.age >= p.life + kFades) {
                continue;
            }
            if (p.lies) {
                // Settling onto its flat side.
                const Vec3 z = p.basis[2];
                const Vec3 to = dot(z, p.ground) < 0.0f ? scale(p.ground, -1.0f) : p.ground;
                const float angle = std::acos(std::clamp(dot(z, to), -1.0f, 1.0f));
                if (angle > 1e-3f) {
                    const Vec3 axis = unit(cross(z, to), p.basis[0]);
                    const float by = angle * (1.0f - std::exp(-14.0f * dt));
                    for (Vec3& v : p.basis) {
                        v = turned(v, axis, by);
                    }
                }
                continue;
            }
            p.velocity[2] -= kGravity * dt;
            if (p.spin != 0.0f) {
                for (Vec3& v : p.basis) {
                    v = turned(v, p.axis, p.spin * dt);
                }
                // Kept square.
                p.basis[2] = unit(p.basis[2], {0, 0, 1});
                p.basis[0] = unit(sub(p.basis[0], scale(p.basis[2], dot(p.basis[0], p.basis[2]))), {1, 0, 0});
                p.basis[1] = cross(p.basis[2], p.basis[0]);
            }
            const Vec3 to = add(p.at, scale(p.velocity, dt));
            const Hit hit = trace(p.at, to);
            // (Glass may stand inside its grille, or its brush not be gone yet.)
            if (hit.fraction >= 1.0f || hit.inside) {
                p.at = to;
                continue;
            }
            // A little off what it struck.
            p.at = add(add(p.at, scale(sub(to, p.at), hit.fraction)), scale(hit.normal, kThickness * 0.5f + 0.05f));
            const float into = dot(p.velocity, hit.normal);
            const Vec3 along = sub(p.velocity, scale(hit.normal, into));
            p.velocity = add(scale(along, random(0.45f, 0.7f)), scale(hit.normal, -into * random(0.12f, 0.3f)));
            p.axis = unit({random(-1.0f, 1.0f), random(-1.0f, 1.0f), random(-1.0f, 1.0f)}, {1, 0, 0});
            p.spin *= 0.6f;
            if (-into > 40.0f) {
                landings_.push_back({p.at, p.reach * p.reach * 2.18f, -into}); // (reach is 1.2 its circle's.)
            }
            if (!p.shape.corners.empty() && -into > random(kHolds, kBreaks)) {
                smash(p, hit.normal, smashed, *mesh);
                continue;
            }
            if (hit.normal[2] > 0.6f && length(p.velocity) < 60.0f) {
                p.lies = true;
                p.ground = hit.normal;
                if (p.reach > 1.5f && p.slips < 5) {
                    if (const Vec3 off = overhang(p, trace); dot(off, off) > 0.0f) {
                        // It tips over the edge.
                        ++p.slips;
                        p.lies = false;
                        p.velocity = add(scale(off, random(45.0f, 80.0f)), {0, 0, random(25.0f, 45.0f)});
                        p.axis = unit(cross({0, 0, 1}, off), {1, 0, 0});
                        p.spin = random(2.0f, 5.0f);
                    }
                }
            }
        }
    }
    keep(std::move(smashed), std::move(mesh));
    std::erase_if(throws_, [](const Throw& t) {
        return std::all_of(t.pieces.begin(), t.pieces.end(), [](const Piece& p) { return p.age >= p.life + kFades; });
    });
}

std::vector<GlassDebris::Drawn> GlassDebris::drawn() const {
    std::vector<Drawn> out;
    for (const Throw& t : throws_) {
        Drawn d{t.id, t.mesh, {}, t.origin};
        d.poses.reserve(t.pieces.size());
        for (const Piece& p : t.pieces) {
            Pose pose;
            for (std::size_t r = 0; r < 3; ++r) {
                pose.rows[r * 4] = p.basis[0][r];
                pose.rows[r * 4 + 1] = p.basis[1][r];
                pose.rows[r * 4 + 2] = p.basis[2][r];
                pose.rows[r * 4 + 3] = p.at[r];
            }
            pose.fade = 1.0f - std::clamp((p.age - p.life) / kFades, 0.0f, 1.0f);
            d.poses.push_back(pose);
        }
        out.push_back(std::move(d));
    }
    return out;
}

std::size_t GlassDebris::size() const {
    std::size_t n = 0;
    for (const Throw& t : throws_) {
        n += static_cast<std::size_t>(
            std::count_if(t.pieces.begin(), t.pieces.end(), [](const Piece& p) { return p.age < p.life + kFades; }));
    }
    return n;
}

} // namespace openbl::game
