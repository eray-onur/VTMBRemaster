#include "openbl/game/sound_ways.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <utility>

namespace openbl::game {

namespace {

using formats::Vec3;

Vec3 minus(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 along(const Vec3& a, const Vec3& b, float t) {
    return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
}
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
float size(const Vec3& a) { return std::sqrt(dot(a, a)); }
float apart(const Vec3& a, const Vec3& b) { return size(minus(a, b)); }

// The cutting of the space into cells, in doubles: a polygon is cut by
// every plane above it in the tree.
using Point = std::array<double, 3>;
struct Plane {
    Point normal{};
    double dist = 0;
};
double off(const Plane& p, const Point& a) {
    return p.normal[0] * a[0] + p.normal[1] * a[1] + p.normal[2] * a[2] - p.dist;
}
constexpr double kOn = 0.02; // Units: on the plane.

// A polygon's parts in front of a plane and behind it (empty: none).
std::pair<std::vector<Point>, std::vector<Point>> cut(const std::vector<Point>& w, const Plane& p) {
    std::vector<double> d(w.size());
    bool front = false, back = false;
    for (std::size_t i = 0; i < w.size(); ++i) {
        d[i] = off(p, w[i]);
        front = front || d[i] > kOn;
        back = back || d[i] < -kOn;
    }
    if (!back) {
        return {front ? w : std::vector<Point>{}, {}};
    }
    if (!front) {
        return {{}, w};
    }
    std::pair<std::vector<Point>, std::vector<Point>> out;
    for (std::size_t i = 0; i < w.size(); ++i) {
        const std::size_t j = (i + 1) % w.size();
        if (d[i] >= -kOn) {
            out.first.push_back(w[i]);
        }
        if (d[i] <= kOn) {
            out.second.push_back(w[i]);
        }
        if ((d[i] > kOn && d[j] < -kOn) || (d[i] < -kOn && d[j] > kOn)) {
            const double t = d[i] / (d[i] - d[j]);
            Point m;
            for (int k = 0; k < 3; ++k) {
                m[k] = w[i][k] + (w[j][k] - w[i][k]) * t;
            }
            out.first.push_back(m);
            out.second.push_back(m);
        }
    }
    return out;
}

// A square on the plane, larger than any map.
std::vector<Point> sheet(const Plane& p) {
    constexpr double kFar = 100000.0;
    int axis = 0;
    for (int k = 1; k < 3; ++k) {
        if (std::abs(p.normal[k]) > std::abs(p.normal[axis])) {
            axis = k;
        }
    }
    Point up{};
    up[axis == 2 ? 0 : 2] = 1.0;
    const double d = up[0] * p.normal[0] + up[1] * p.normal[1] + up[2] * p.normal[2];
    double len = 0;
    for (int k = 0; k < 3; ++k) {
        up[k] -= p.normal[k] * d;
        len += up[k] * up[k];
    }
    len = std::sqrt(len);
    for (double& v : up) {
        v /= len;
    }
    const Point& n = p.normal;
    const Point side{up[1] * n[2] - up[2] * n[1], up[2] * n[0] - up[0] * n[2], up[0] * n[1] - up[1] * n[0]};
    std::vector<Point> out(4);
    const double s[4][2] = {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};
    for (int i = 0; i < 4; ++i) {
        for (int k = 0; k < 3; ++k) {
            out[static_cast<std::size_t>(i)][k] = n[k] * p.dist + kFar * (s[i][0] * side[k] + s[i][1] * up[k]);
        }
    }
    return out;
}

// How wide a polygon is: its area over its longest reach.
double width(const std::vector<Point>& w) {
    double x = 0, y = 0, z = 0, longest = 0;
    for (std::size_t i = 0; i < w.size(); ++i) {
        const Point& a = w[i];
        const Point& b = w[(i + 1) % w.size()];
        x += a[1] * b[2] - a[2] * b[1];
        y += a[2] * b[0] - a[0] * b[2];
        z += a[0] * b[1] - a[1] * b[0];
        for (std::size_t j = i + 1; j < w.size(); ++j) {
            longest = std::max(longest, std::hypot(a[0] - w[j][0], a[1] - w[j][1], a[2] - w[j][2]));
        }
    }
    return longest > 0 ? 0.5 * std::sqrt(x * x + y * y + z * z) / longest : 0.0;
}

} // namespace

SoundWays::Tree SoundWays::tree(const formats::BspFile& bsp) {
    Tree t;
    t.nodes = bsp.nodes;
    t.planes = bsp.planes;
    t.solid.reserve(bsp.leafs.size());
    for (const formats::BspLeaf& l : bsp.leafs) {
        t.solid.push_back((l.contents & formats::contents::Solid) != 0);
    }
    if (!bsp.models.empty()) {
        t.head = bsp.models[0].head_node;
        t.lo = bsp.models[0].mins;
        t.hi = bsp.models[0].maxs;
    }
    return t;
}

SoundWays::SoundWays(Tree tree)
    : nodes_(std::move(tree.nodes)), planes_(std::move(tree.planes)), solid_leaf_(std::move(tree.solid)),
      head_(tree.head) {
    struct Cut {
        std::vector<Point> points;
        std::array<std::int32_t, 2> place{}; // In front, behind: a node, or a leaf as -(leaf + 1).
        Plane plane;
    };
    const auto cells = static_cast<std::int32_t>(solid_leaf_.size());
    const auto count = static_cast<std::int32_t>(nodes_.size());
    first_.assign(solid_leaf_.size() + 1, 0);
    for (Search& s : search_) {
        s.in_cell.resize(solid_leaf_.size());
        s.from_cell = solid_leaf_.size();
    }
    if (head_ < 0 || head_ >= count || cells == 0) {
        return;
    }
    constexpr std::int32_t kOutside = std::numeric_limits<std::int32_t>::min();
    std::vector<Cut> cuts;
    std::vector<std::vector<std::uint32_t>> of(static_cast<std::size_t>(count) + solid_leaf_.size());
    const auto list = [&](std::int32_t place) -> std::vector<std::uint32_t>& {
        return of[static_cast<std::size_t>(place >= 0 ? place : count - place - 1)];
    };
    // The box round the map.
    std::array<Plane, 6> box;
    for (int k = 0; k < 6; ++k) {
        Plane& p = box[static_cast<std::size_t>(k)];
        const int axis = k / 2;
        p.normal[axis] = k % 2 ? -1.0 : 1.0; // Facing in.
        p.dist = k % 2 ? -(static_cast<double>(tree.hi[axis]) + 64.0) : static_cast<double>(tree.lo[axis]) - 64.0;
    }
    for (std::size_t k = 0; k < 6; ++k) {
        std::vector<Point> w = sheet(box[k]);
        for (std::size_t j = 0; j < 6; ++j) {
            if (j != k) {
                w = cut(w, box[j]).first;
            }
        }
        list(head_).push_back(static_cast<std::uint32_t>(cuts.size()));
        cuts.push_back({std::move(w), {head_, kOutside}, box[k]});
    }
    std::vector<std::int32_t> todo{head_};
    std::vector<bool> seen(nodes_.size());
    while (!todo.empty()) {
        const std::int32_t at = todo.back();
        todo.pop_back();
        if (seen[static_cast<std::size_t>(at)]) {
            continue; // A tree with a loop in it.
        }
        seen[static_cast<std::size_t>(at)] = true;
        const formats::BspNode& node = nodes_[static_cast<std::size_t>(at)];
        const std::array<std::int32_t, 2> child{node.children[0], node.children[1]};
        const auto good = [&](std::int32_t c) { return c < count && c >= -cells; };
        if (node.plane < 0 || static_cast<std::size_t>(node.plane) >= planes_.size() || !good(child[0]) || !good(child[1])) {
            continue;
        }
        const formats::BspPlane& bp = planes_[static_cast<std::size_t>(node.plane)];
        const Plane plane{{bp.normal[0], bp.normal[1], bp.normal[2]}, bp.dist};
        const std::vector<std::uint32_t> sides = std::exchange(list(at), {});
        // The opening between its two halves.
        std::vector<Point> w = sheet(plane);
        for (const std::uint32_t i : sides) {
            if (w.empty()) {
                break;
            }
            auto parts = cut(w, cuts[i].plane);
            w = std::move(cuts[i].place[0] == at ? parts.first : parts.second);
        }
        if (w.size() >= 3) {
            const auto n = static_cast<std::uint32_t>(cuts.size());
            cuts.push_back({std::move(w), child, plane});
            list(child[0]).push_back(n);
            list(child[1]).push_back(n);
        }
        // And those round it, each to the half it lies on.
        for (const std::uint32_t i : sides) {
            const std::size_t s = cuts[i].place[0] == at ? 0 : 1;
            auto [front, back] = cut(cuts[i].points, plane);
            const bool f = front.size() >= 3, b = back.size() >= 3;
            if (f && b) {
                Cut other{std::move(back), cuts[i].place, cuts[i].plane};
                other.place[s] = child[1];
                const auto n = static_cast<std::uint32_t>(cuts.size());
                list(child[1]).push_back(n);
                if (other.place[1 - s] != kOutside) {
                    list(other.place[1 - s]).push_back(n);
                }
                cuts.push_back(std::move(other));
            }
            if (f || b) {
                cuts[i].points = std::move(f ? front : back);
                cuts[i].place[s] = child[f ? 0 : 1];
                list(child[f ? 0 : 1]).push_back(i);
            } else {
                cuts[i].points.clear();
            }
        }
        for (const std::int32_t c : child) {
            if (c >= 0) {
                todo.push_back(c);
            }
        }
    }
    // Those between two open cells, but for cracks.
    constexpr double kCrack = 3.0;
    for (const Cut& c : cuts) {
        if (c.points.size() < 3 || c.place[0] >= 0 || c.place[1] >= 0 || c.place[1] == kOutside || c.place[0] == kOutside) {
            continue;
        }
        const auto a = static_cast<std::uint32_t>(-c.place[0] - 1), b = static_cast<std::uint32_t>(-c.place[1] - 1);
        if (a == b || solid_leaf_[a] || solid_leaf_[b] || width(c.points) < kCrack) {
            continue;
        }
        Opening o;
        o.cell = {a, b};
        o.first = static_cast<std::uint32_t>(points_.size());
        o.count = static_cast<std::uint32_t>(c.points.size());
        for (int k = 0; k < 3; ++k) {
            o.normal[k] = static_cast<float>(c.plane.normal[k]);
        }
        o.dist = static_cast<float>(c.plane.dist);
        for (const Point& p : c.points) {
            points_.push_back({static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])});
        }
        openings_.push_back(o);
        ++first_[a + 1];
        ++first_[b + 1];
    }
    for (std::size_t i = 1; i < first_.size(); ++i) {
        first_[i] += first_[i - 1];
    }
    of_cell_.resize(openings_.size() * 2);
    std::vector<std::uint32_t> next(first_.begin(), first_.end() - 1);
    for (std::size_t i = 0; i < openings_.size(); ++i) {
        for (const std::uint32_t c : openings_[i].cell) {
            of_cell_[next[c]++] = static_cast<std::uint32_t>(i);
        }
    }
    for (Search& s : search_) {
        s.found.resize(openings_.size());
    }
}

std::size_t SoundWays::leaf_at(const Vec3& at) const {
    std::int32_t node = head_;
    while (node >= 0 && static_cast<std::size_t>(node) < nodes_.size()) {
        const formats::BspNode& n = nodes_[static_cast<std::size_t>(node)];
        const formats::BspPlane& p = planes_[static_cast<std::size_t>(n.plane)];
        node = n.children[dot(p.normal, at) >= p.dist ? 0 : 1];
    }
    return node < 0 ? static_cast<std::size_t>(-static_cast<std::int64_t>(node) - 1) : solid_leaf_.size();
}

// The open cell a sound is in, or the nearest beside one placed in a wall
// (a loudspeaker's brush, a lamp's fitting); all of them, if there is none.
std::size_t SoundWays::sounding_cell(const Vec3& at) const {
    const auto open = [&](const Vec3& p) {
        const std::size_t c = leaf_at(p);
        return c < solid_leaf_.size() && !solid_leaf_[c] ? c : solid_leaf_.size();
    };
    if (const std::size_t c = open(at); c < solid_leaf_.size()) {
        return c;
    }
    for (const float reach : {8.0f, 20.0f}) {
        for (const int k : {2, 0, 1}) {
            for (const float s : {-1.0f, 1.0f}) {
                Vec3 p = at;
                p[static_cast<std::size_t>(k)] += s * reach;
                if (const std::size_t c = open(p); c < solid_leaf_.size()) {
                    return c;
                }
            }
        }
    }
    return solid_leaf_.size();
}

// The point of an opening nearest to p.
Vec3 SoundWays::nearest(const Opening& o, const Vec3& p) const {
    const auto w = points(o);
    const float d = dot(o.normal, p) - o.dist;
    const Vec3 on{p[0] - o.normal[0] * d, p[1] - o.normal[1] * d, p[2] - o.normal[2] * d};
    // Inside, where it is on the same side of every edge.
    bool left = false, right = false;
    Vec3 best{};
    float least = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < w.size(); ++i) {
        const Vec3& a = w[i];
        const Vec3 edge = minus(w[(i + 1) % w.size()], a);
        const Vec3 to = minus(on, a);
        const float side = dot(cross(edge, to), o.normal);
        left = left || side > 0;
        right = right || side < 0;
        const float len = dot(edge, edge);
        const float t = len > 0 ? std::clamp(dot(edge, to) / len, 0.0f, 1.0f) : 0.0f;
        const Vec3 q{a[0] + edge[0] * t, a[1] + edge[1] * t, a[2] + edge[2] * t};
        const Vec3 miss = minus(on, q);
        if (const float m = dot(miss, miss); m < least) {
            least = m;
            best = q;
        }
    }
    return left && right ? best : on;
}

// The point of an opening by which the way from a to b is shortest.
Vec3 SoundWays::between(const Opening& o, const Vec3& a, const Vec3& b) const {
    const float da = std::abs(dot(o.normal, a) - o.dist), db = std::abs(dot(o.normal, b) - o.dist);
    // Across its plane; with both on one side, as if b were behind it.
    Vec3 to = b;
    if ((dot(o.normal, a) - o.dist) * (dot(o.normal, b) - o.dist) > 0) {
        const float d = 2.0f * (dot(o.normal, b) - o.dist);
        to = {b[0] - o.normal[0] * d, b[1] - o.normal[1] * d, b[2] - o.normal[2] * d};
    }
    const Vec3 on = along(a, to, da + db > 1e-4f ? da / (da + db) : 0.5f);
    const Vec3 in = nearest(o, on);
    if (apart(in, on) < 0.01f) {
        return in;
    }
    // Outside: by one of its edges, folded flat.
    const auto w = points(o);
    Vec3 best = in;
    float least = apart(a, in) + apart(in, b);
    for (std::size_t i = 0; i < w.size(); ++i) {
        const Vec3& p = w[i];
        const Vec3 edge = minus(w[(i + 1) % w.size()], p);
        const float len = dot(edge, edge);
        if (len <= 0) {
            continue;
        }
        const float ta = dot(edge, minus(a, p)) / len, tb = dot(edge, minus(b, p)) / len;
        const Vec3 fa{p[0] + edge[0] * ta, p[1] + edge[1] * ta, p[2] + edge[2] * ta};
        const Vec3 fb{p[0] + edge[0] * tb, p[1] + edge[1] * tb, p[2] + edge[2] * tb};
        const float ha = apart(a, fa), hb = apart(b, fb);
        const float t = std::clamp(ha + hb > 1e-4f ? (ta * hb + tb * ha) / (ha + hb) : ta, 0.0f, 1.0f);
        const Vec3 q{p[0] + edge[0] * t, p[1] + edge[1] * t, p[2] + edge[2] * t};
        if (const float l = apart(a, q) + apart(q, b); l < least) {
            least = l;
            best = q;
        }
    }
    return best;
}

float SoundWays::open_share(const Search& search, std::uint32_t cell, const Vec3& a, const Vec3& b) const {
    float share = 1.0f;
    for (const std::uint16_t i : search.in_cell[cell]) {
        const sim::SoundBlocker& s = search.blockers[i];
        if (s.open >= 1.0f) {
            continue;
        }
        const sim::Trace t = collision_->trace_moved(s.model, s.pose, a, b, {0, 0, 0}, {0, 0, 0},
                                                     sim::contents::Solid | sim::contents::Moveable);
        if (t.fraction < 1.0f || t.start_solid) {
            // Half open lets by most of what it does wide open.
            share *= kThroughShut + (1.0f - kThroughShut) * std::sqrt(std::clamp(s.open, 0.0f, 1.0f));
        }
    }
    return share;
}

void SoundWays::flood(const Vec3& from, std::span<const sim::SoundBlocker> blockers, const sim::Collision& collision) {
    begin(from, blockers, collision);
    step(std::numeric_limits<std::size_t>::max());
}

void SoundWays::begin(const Vec3& from, std::span<const sim::SoundBlocker> blockers, const sim::Collision& collision) {
    Search& search = search_[1 - now_];
    searching_ = true;
    ++search.stamp;
    search.reached.clear();
    search.next = {};
    collision_ = &collision;
    search.blockers.assign(blockers.begin(), blockers.end());
    for (const std::uint32_t c : search.touched) {
        search.in_cell[c].clear();
    }
    search.touched.clear();
    search.from_cell = sounding_cell(from);
    if (search.from_cell >= solid_leaf_.size()) {
        return;
    }
    // The cells each brush's box reaches into.
    std::vector<std::int32_t> stack;
    for (std::size_t i = 0; i < search.blockers.size() && i < 0xffff; ++i) {
        const sim::SoundBlocker& s = search.blockers[i];
        Vec3 mid{}, half{};
        float away = 0;
        for (int k = 0; k < 3; ++k) {
            mid[k] = (s.lo[k] + s.hi[k]) * 0.5f;
            half[k] = (s.hi[k] - s.lo[k]) * 0.5f;
            const float out = std::max(std::abs(from[k] - mid[k]) - half[k], 0.0f);
            away += out * out;
        }
        if (away > kReach * kReach) {
            continue;
        }
        stack.assign(1, head_);
        while (!stack.empty()) {
            const std::int32_t at = stack.back();
            stack.pop_back();
            if (at < 0) {
                const auto c = static_cast<std::uint32_t>(-static_cast<std::int64_t>(at) - 1);
                if (!solid_leaf_[c]) {
                    if (search.in_cell[c].empty()) {
                        search.touched.push_back(c);
                    }
                    search.in_cell[c].push_back(static_cast<std::uint16_t>(i));
                }
                continue;
            }
            const formats::BspNode& n = nodes_[static_cast<std::size_t>(at)];
            const formats::BspPlane& p = planes_[static_cast<std::size_t>(n.plane)];
            const float r = std::abs(p.normal[0]) * half[0] + std::abs(p.normal[1]) * half[1] + std::abs(p.normal[2]) * half[2];
            const float d = dot(p.normal, mid) - p.dist;
            if (d >= -r) {
                stack.push_back(n.children[0]);
            }
            if (d <= r) {
                stack.push_back(n.children[1]);
            }
        }
    }
    expand(search, search.from_cell, kNone, from, 0.0f, 1.0f);
}

void SoundWays::expand(Search& search, std::size_t cell, std::uint32_t before, const Vec3& at, float cost,
                       float through) const {
    const bool brushes = !search.in_cell[cell].empty();
    for (std::uint32_t k = first_[cell]; k < first_[cell + 1]; ++k) {
        const std::uint32_t i = of_cell_[k];
        Found& f = search.found[i];
        const bool known = f.stamp == search.stamp;
        if (i == before || (known && f.done)) {
            continue;
        }
        const Opening& o = openings_[i];
        Vec3 p = nearest(o, at);
        float c = cost + apart(at, p);
        if (c > kReach || (known && c >= f.cost)) {
            continue;
        }
        float t = through;
        if (brushes) {
            float share = open_share(search, static_cast<std::uint32_t>(cell), at, p);
            c += (1.0f - share) * kShut;
            if (share < 1.0f) {
                // Beside it: one leaf of a double door open, a grille's end.
                const auto w = points(o);
                Vec3 mid{};
                for (const Vec3& v : w) {
                    for (int j = 0; j < 3; ++j) {
                        mid[j] += v[j] / static_cast<float>(w.size());
                    }
                }
                for (std::size_t v = 0; v <= w.size() && v <= 8; ++v) {
                    const Vec3 q = v == 0 ? mid : along(w[v - 1], mid, 0.25f);
                    const float other = open_share(search, static_cast<std::uint32_t>(cell), at, q);
                    if (const float total = cost + apart(at, q) + (1.0f - other) * kShut; total < c) {
                        c = total;
                        p = q;
                        share = other;
                    }
                }
            }
            t *= share;
            if (c > kReach || (known && c >= f.cost)) {
                continue;
            }
        }
        if (!known) {
            search.reached.push_back(i);
        }
        f = {search.stamp, before, c, t, p, false, static_cast<std::uint8_t>(o.cell[0] == cell ? 1 : 0)};
        search.next.emplace(c, i);
    }
}

bool SoundWays::step(std::size_t count) {
    if (!searching_) {
        return false;
    }
    Search& search = search_[1 - now_];
    for (; count > 0 && !search.next.empty(); --count) {
        const auto [cost, i] = search.next.top();
        search.next.pop();
        Found& f = search.found[i];
        if (f.done || cost > f.cost) {
            continue;
        }
        f.done = true;
        expand(search, openings_[i].cell[f.into], i, f.at, f.cost, f.through);
    }
    if (!search.next.empty()) {
        return false;
    }
    now_ = 1 - now_;
    searching_ = false;
    return true;
}

std::optional<SoundWays::Way> SoundWays::way(const Vec3& from, const Vec3& to) const {
    const Search& search = search_[now_];
    const std::size_t cell = sounding_cell(to);
    if (cell >= solid_leaf_.size() || search.from_cell >= solid_leaf_.size() || search.stamp == 0) {
        return std::nullopt;
    }
    const std::size_t here = sounding_cell(from);
    // The last opening before it.
    std::uint32_t last = kNone;
    float least = kReach, through = 1.0f;
    if (cell == here || cell == search.from_cell) {
        through = open_share(search, static_cast<std::uint32_t>(cell), from, to);
        least = apart(from, to) + (1.0f - through) * kShut;
    }
    for (std::uint32_t k = first_[cell]; k < first_[cell + 1]; ++k) {
        const Found& f = search.found[of_cell_[k]];
        if (f.stamp != search.stamp || !f.done || openings_[of_cell_[k]].cell[f.into] != cell) {
            continue;
        }
        const float straight = f.cost + apart(f.at, to);
        if (straight >= least) {
            continue;
        }
        const float share = open_share(search, static_cast<std::uint32_t>(cell), f.at, to);
        if (const float cost = straight + (1.0f - share) * kShut; cost < least) {
            least = cost;
            last = of_cell_[k];
            through = f.through * share;
        }
    }
    if (least >= kReach) {
        return std::nullopt;
    }
    // The openings on the way, from the listener on; those passed since the
    // flood began left out.
    std::vector<std::uint32_t> chain;
    for (std::uint32_t i = last; i != kNone; i = search.found[i].before) {
        const bool passed = openings_[i].cell[search.found[i].into] == here;
        if (passed) {
            break;
        }
        chain.push_back(i);
    }
    std::reverse(chain.begin(), chain.end());
    std::vector<Vec3> at;
    at.push_back(from);
    for (const std::uint32_t i : chain) {
        at.push_back(search.found[i].at);
    }
    at.push_back(to);
    // Pulled tight: each point to where the way past it is shortest, up and
    // down the line until none moves.
    const std::size_t n = chain.size();
    for (int round = 0; round < 48; ++round) {
        float moved = 0;
        for (std::size_t k = 0; k < n; ++k) {
            const std::size_t j = round % 2 ? n - k : k + 1;
            const Vec3 p = between(openings_[chain[j - 1]], at[j - 1], at[j + 1]);
            moved = std::max(moved, apart(p, at[j]));
            at[j] = p;
        }
        if (moved < 0.5f) {
            break;
        }
    }
    // Points on top of each other (openings that meet at a corner) are one.
    std::vector<Vec3> line{from};
    for (std::size_t j = 1; j < at.size(); ++j) {
        if (apart(at[j], line.back()) > 4.0f) {
            line.push_back(at[j]);
        } else if (j + 1 == at.size() && line.size() > 1) {
            line.back() = to;
        }
    }
    if (line.size() == 1) {
        line.push_back(to);
    }
    Way out;
    out.through = through;
    out.corner = to;
    constexpr float kStraight = 0.12f; // Radians: no corner yet.
    bool turned = false;
    for (std::size_t j = 1; j < line.size(); ++j) {
        out.length += apart(line[j - 1], line[j]);
        if (j + 1 == line.size()) {
            break;
        }
        const Vec3 in = minus(line[j], line[j - 1]), on = minus(line[j + 1], line[j]);
        const float c = dot(in, on) / std::max(size(in) * size(on), 1e-6f);
        out.bend += std::acos(std::clamp(c, -1.0f, 1.0f));
        if (!turned && out.bend > kStraight) {
            turned = true;
            out.corner = line[j];
        }
    }
    const Vec3 d = minus(out.corner, from);
    const float len = std::max(size(d), 1e-3f);
    out.toward = {d[0] / len, d[1] / len, d[2] / len};
    return out;
}

} // namespace openbl::game
