#include "openbl/game/nav.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/sim/collision.hpp"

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

std::optional<NavGraph> NavGraph::load(const vfs::GameFileSystem& files, std::string_view map) {
    const auto data = files.read("maps/graphs/" + std::string(map) + ".ain");
    if (!data) {
        return std::nullopt;
    }
    try {
        NavGraph g(formats::parse_ain({reinterpret_cast<const char*>(data->data()), data->size()}));
        if (g.size() == 0) {
            return std::nullopt;
        }
        return g;
    } catch (const formats::FormatError&) {
        return std::nullopt;
    }
}

NavGraph::NavGraph(formats::AinGraph graph) {
    nodes_.reserve(graph.nodes.size());
    for (const formats::AinNode& n : graph.nodes) {
        nodes_.push_back(n.origin);
    }
    links_.resize(nodes_.size());
    for (const formats::AinLink& l : graph.links) {
        const auto a = static_cast<std::size_t>(l.source), b = static_cast<std::size_t>(l.dest);
        // The first hull is a human's; 0 there: not for it.
        if (a >= nodes_.size() || b >= nodes_.size() || l.hull_moves.empty() || l.hull_moves[0] == 0) {
            continue;
        }
        const float length = distance(nodes_[a], nodes_[b]);
        links_[a].emplace_back(b, length);
        links_[b].emplace_back(a, length);
    }
}

bool NavGraph::clear(const sim::World& world, sim::EntityId id, const formats::Vec3& from, const formats::Vec3& to) {
    const sim::Trace t = world.trace({from[0], from[1], from[2] + kLift}, {to[0], to[1], to[2] + kLift},
                                     sim::kNpcHullMins, sim::kNpcHullMaxs, kMask, id);
    return !t.start_solid && t.fraction >= 1.0f;
}

std::optional<std::size_t> NavGraph::nearest(const sim::World& world, sim::EntityId id, const formats::Vec3& at) const {
    std::vector<std::pair<float, std::size_t>> near;
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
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

std::vector<formats::Vec3> NavGraph::path(const sim::World& world, sim::EntityId id, const formats::Vec3& from,
                                          const formats::Vec3& to) const {
    const auto start = nearest(world, id, from);
    const auto goal = nearest(world, id, to);
    if (!start || !goal) {
        return {};
    }
    // A* over the links, by their lengths.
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
        for (const auto& [m, length] : links_[n]) {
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
