#include "openbl/game/nav.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/npc.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

namespace openbl::game {
namespace {

constexpr float kLift = 18.0f;      // Hulls traced a step up, so steps and slopes do not stop them.
constexpr float kNearest = 1024.0f; // How far off a node may be to start or end at.
constexpr std::size_t kTries = 12;  // The nearest nodes tried for a straight line.
constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                               sim::contents::Moveable | sim::contents::MonsterClip;

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

} // namespace

std::optional<NavGraph> NavGraph::load(const vfs::GameFileSystem& files, std::string_view map,
                                       std::size_t hull) {
    const auto data = files.read("maps/graphs/" + std::string(map) + ".ain");
    if (!data) {
        return std::nullopt;
    }
    try {
        NavGraph g(formats::parse_ain({reinterpret_cast<const char*>(data->data()), data->size()}), hull);
        if (g.size() == 0) {
            return std::nullopt;
        }
        return g;
    } catch (const formats::FormatError&) {
        return std::nullopt;
    }
}

NavGraph::NavGraph(formats::AinGraph graph, std::size_t hull) {
    nodes_.reserve(graph.nodes.size());
    for (const formats::AinNode& n : graph.nodes) {
        nodes_.push_back(n.origin);
    }
    // A link is the pathfinder's when the NPC's capabilities (CapabilitiesGet,
    // 0x1026db30: its own and its weapon's) hold its move type for the hull
    // (0x102fd658). No NPC has the jump (bit 2): CapabilitiesAdd (0x1026dc00)
    // is never given it, and nothing else sets them. So every NPC takes the
    // links it walks (bit 1) and none it could only jump.
    const auto links = [&](std::size_t h) {
        Links out(nodes_.size());
        for (const formats::AinLink& l : graph.links) {
            const auto a = static_cast<std::size_t>(l.source), b = static_cast<std::size_t>(l.dest);
            if (a >= nodes_.size() || b >= nodes_.size() || h >= l.hull_moves.size() ||
                (l.hull_moves[h] & 1) == 0) {
                continue;
            }
            const float length = distance(nodes_[a], nodes_[b]);
            out[a].emplace_back(b, length);
            out[b].emplace_back(a, length);
        }
        return out;
    };
    links_ = links(hull);
    // The runners' (CNPC_VTzimisceRunner, hull 13). In hw_609_1's basement
    // three walked links are the runners' alone (and eleven they could only
    // jump); in hw_netcafe_1 21 links, walked or jumped.
    if (hull == 0) {
        runner_links_ = links(sim::kRunnerHull);
    }
}

std::optional<formats::Vec3> NavGraph::cover_node(const sim::World& world, sim::EntityId id,
                                                  const formats::Vec3& from, const formats::Vec3& eye,
                                                  float reach) const {
    std::vector<std::pair<float, formats::Vec3>> near;
    for (const formats::Vec3& n : nodes_) {
        if (const float d = distance(n, from); d <= reach) {
            near.emplace_back(d, n);
        }
    }
    std::sort(near.begin(), near.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    int tried = 0;
    for (const auto& [d, n] : near) {
        const sim::Trace t = world.trace(eye, {n[0], n[1], n[2] + 48.0f}, {0, 0, 0}, {0, 0, 0}, kMask, id);
        if (t.fraction >= 1.0f) {
            continue; // Seen from there.
        }
        if (++tried > 8) {
            break;
        }
        if (clear(world, id, from, n) || !path(world, id, from, n).empty()) {
            return n;
        }
    }
    return std::nullopt;
}

const NavGraph::Links& NavGraph::links_for(const sim::World& world, sim::EntityId id) const {
    const sim::Entity* e = world.entity(id);
    return e && !runner_links_.empty() && sim::tzimisce_runner_class(e->classname()) ? runner_links_ : links_;
}

bool NavGraph::clear(const sim::World& world, sim::EntityId id, const formats::Vec3& from, const formats::Vec3& to) {
    const sim::Entity* e = world.entity(id);
    const sim::NpcHull hull = e ? sim::npc_hull(*e) : sim::npc_hull(std::string_view());
    constexpr float kStep = 18.0f, kEvery = 32.0f, kDrop = 128.0f;
    const auto floor_under = [&](float x, float y, float top, float bottom) -> std::optional<float> {
        const sim::Trace down = world.trace({x, y, top}, {x, y, bottom}, {0, 0, 0}, {0, 0, 0}, kMask, id);
        return !down.start_solid && down.fraction < 1.0f ? std::optional(down.end[2]) : std::nullopt;
    };
    // The floors under both ends. Nodes hover some 25 to 40 units above
    // theirs, so the hull is swept from floor to floor, not between the
    // points themselves: a rat climbing through the air to a node would
    // meet a sewer's low, curving roof that it walks under. At the start,
    // where its hull rests: a box can rest on an edge (a rat on a ledge's
    // corner) with a drop under its middle.
    const auto start = [&]() -> std::optional<float> {
        const sim::Trace down = world.trace({from[0], from[1], from[2] + 1.0f}, {from[0], from[1], from[2] - kDrop},
                                            hull.mins, hull.maxs, kMask, id);
        if (down.start_solid) {
            return floor_under(from[0], from[1], from[2] + kLift, from[2] - kDrop);
        }
        return down.fraction < 1.0f ? std::optional(down.end[2]) : std::nullopt;
    }();
    const auto end = floor_under(to[0], to[1], to[2] + kLift, to[2] - kDrop);
    const float z0 = start ? *start + 1.0f : from[2];
    const float z1 = end ? *end + 1.0f : to[2];
    // Lifted a step, or as far as there is room above it (as Source's move
    // probe steps up, CAI_MoveProbe::TestGroundMove), so steps and slopes do
    // not stop it.
    float lift = kLift;
    if (const sim::Trace up = world.trace({from[0], from[1], z0}, {from[0], from[1], z0 + kLift}, hull.mins, hull.maxs,
                                          kMask, id);
        !up.start_solid) {
        lift = up.end[2] - z0;
    }
    const sim::Trace t = world.trace({from[0], from[1], z0 + lift}, {to[0], to[1], z1 + lift}, hull.mins, hull.maxs,
                                     kMask, id);
    if (t.start_solid || t.fraction < 1.0f) {
        // Something low further on (the Ocean House basement's pipes, at a
        // running ghost's head): along the floor itself. Source's probe
        // steps up only where there is room at each step (TestGroundMove);
        // *OpenBL's:* a level way either lifted or not.
        const sim::Trace flat = world.trace({from[0], from[1], z0}, {to[0], to[1], z1}, hull.mins, hull.maxs, kMask, id);
        if (flat.start_solid || flat.fraction < 1.0f) {
            return false;
        }
    }
    if (!start) {
        return true; // In the air: nothing to say.
    }
    // And a floor to walk on all the way: under each few units of the line
    // a floor no more than a step above the last one's (drops are walked
    // off): a hull sweeping clear over a ledge is no way to walk.
    float last = *start;
    const float dx = to[0] - from[0], dy = to[1] - from[1];
    const int samples = std::max(1, static_cast<int>(std::hypot(dx, dy) / kEvery));
    for (int i = 1; i <= samples; ++i) {
        const float f = static_cast<float>(i) / static_cast<float>(samples);
        const auto floor = floor_under(from[0] + dx * f, from[1] + dy * f, last + kStep + 2.0f, last - kDrop);
        if (!floor) {
            return false;
        }
        last = *floor;
    }
    // And the walk must end on the floor the goal stands on, not on the one
    // under it (a mezzanine's node from the ground floor below).
    return !end || std::abs(*end - last) <= kStep + 2.0f;
}

std::optional<std::size_t> NavGraph::nearest(const sim::World& world, sim::EntityId id, const formats::Vec3& at,
                                             const std::vector<formats::Vec3>* not_these) const {
    std::vector<std::pair<float, std::size_t>> near;
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        if (not_these && std::find(not_these->begin(), not_these->end(), nodes_[i]) != not_these->end()) {
            continue;
        }
        if (const float d = distance(nodes_[i], at); d <= kNearest) {
            near.emplace_back(d, i);
        }
    }
    const std::size_t tries = std::min(kTries, near.size());
    std::partial_sort(near.begin(), near.begin() + static_cast<std::ptrdiff_t>(tries), near.end());
    for (std::size_t k = 0; k < tries; ++k) {
        if (clear(world, id, at, nodes_[near[k].second])) {
            return near[k].second;
        }
    }
    return std::nullopt;
}

std::optional<formats::Vec3> NavGraph::back_away_node(const sim::World& world, sim::EntityId id,
                                                    const formats::Vec3& from, float away,
                                                    const std::function<bool(const formats::Vec3&)>& stands) const {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    const formats::Vec3 me = e->position();
    const auto start = nearest(world, id, me);
    if (!start) {
        return std::nullopt;
    }
    const Links& links = links_for(world, id);
    std::vector<bool> visited(nodes_.size(), false);
    visited[*start] = true;
    std::optional<formats::Vec3> found;
    const auto walk = [&](auto& self, std::size_t n) -> bool {
        const float here = distance(nodes_[n], from);
        for (const auto& [m, length] : links[n]) {
            (void)length;
            const float there = distance(nodes_[m], from);
            if (visited[m] || there <= here || distance(nodes_[m], me) >= there) {
                continue;
            }
            visited[m] = true;
            if (there >= away && stands(nodes_[m])) {
                found = nodes_[m];
                return true;
            }
            if (self(self, m)) {
                return true;
            }
        }
        return false;
    };
    walk(walk, *start);
    return found;
}

std::vector<formats::Vec3> NavGraph::path(const sim::World& world, sim::EntityId id, const formats::Vec3& from,
                                          const formats::Vec3& to, const Avoid* avoid) const {
    const auto start = nearest(world, id, from, avoid ? &avoid->starts : nullptr);
    const auto goal = nearest(world, id, to);
    if (!start || !goal) {
        return {};
    }
    const auto kept_off = [&](std::size_t a, std::size_t b) {
        if (!avoid) {
            return false;
        }
        for (const auto& [p, q] : avoid->links) {
            if (p == nodes_[a] && q == nodes_[b]) {
                return true;
            }
        }
        return false;
    };
    // A* over the links, by their lengths.
    const Links& links = links_for(world, id);
    const float inf = std::numeric_limits<float>::infinity();
    std::vector<float> cost(nodes_.size(), inf);
    std::vector<std::size_t> came(nodes_.size(), nodes_.size());
    using Open = std::pair<float, std::size_t>;
    std::priority_queue<Open, std::vector<Open>, std::greater<>> open;
    cost[*start] = 0;
    open.emplace(distance(nodes_[*start], nodes_[*goal]), *start);
    while (!open.empty()) {
        const std::size_t n = open.top().second;
        open.pop();
        if (n == *goal) {
            break;
        }
        for (const auto& [m, length] : links[n]) {
            if (kept_off(n, m)) {
                continue;
            }
            if (cost[n] + length < cost[m]) {
                cost[m] = cost[n] + length;
                came[m] = n;
                open.emplace(cost[m] + distance(nodes_[m], nodes_[*goal]), m);
            }
        }
    }
    if (cost[*goal] == inf) {
        return {};
    }
    std::vector<formats::Vec3> out{to};
    for (std::size_t n = *goal; n != nodes_.size(); n = came[n]) {
        out.push_back(nodes_[n]);
    }
    std::reverse(out.begin(), out.end());
    return out;
}

} // namespace openbl::game
