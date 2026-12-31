#include "openbl/game/nav.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"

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
        climbs_.push_back(n.type == 4);
        zones_.push_back(n.zone);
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

// What a place is hidden from (IsCoverPosition): its eyes over the place
// (EyeOffset: standing, its cover activity at a plain node), and whether the
// enemy's eyes see them, by the sight mask, characters left out.
static constexpr std::int32_t kCoverSight = 0x2804091 & ~sim::contents::Monster;

std::optional<formats::Vec3> NavGraph::cover_node(const sim::World& world, sim::EntityId id,
                                                  const formats::Vec3& from, const formats::Vec3& threat,
                                                  const formats::Vec3& eye, float reach) const {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    const float eye_height = sim::npc_eye(world, *e)[2] - e->position()[2];
    const auto hidden = [&](const formats::Vec3& at) {
        const formats::Vec3 eyes{at[0], at[1], at[2] + eye_height};
        return world.trace(eye, eyes, {0, 0, 0}, {0, 0, 0}, kCoverSight, id).fraction < 1.0f;
    };

    // FindLateralCover: steps of 48 across the line from the threat.
    formats::Vec3 away{from[0] - threat[0], from[1] - threat[1], 0.0f};
    if (const float len = std::hypot(away[0], away[1]); len > 1e-3f) {
        const formats::Vec3 step{away[1] / len * 48.0f, -away[0] / len * 48.0f, 0.0f};
        if (hidden(from)) {
            return from;
        }
        for (int i = 1; i <= 5; ++i) {
            const float k = static_cast<float>(i);
            for (const float side : {-k, k}) {
                const formats::Vec3 at{from[0] + step[0] * side, from[1] + step[1] * side, from[2]};
                if (hidden(at) && clear(world, id, from, at)) {
                    return at;
                }
            }
        }
    }

    return cover_by_node(world, id, from, threat, eye, 0.0f, reach);
}

std::optional<formats::Vec3> NavGraph::cover_by_node(const sim::World& world, sim::EntityId id,
                                                     const formats::Vec3& from, const formats::Vec3& threat,
                                                     const formats::Vec3& eye, float nearest_off, float reach) const {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    const float eye_height = sim::npc_eye(world, *e)[2] - e->position()[2];
    const auto hidden = [&](const formats::Vec3& at) {
        const formats::Vec3 eyes{at[0], at[1], at[2] + eye_height};
        return world.trace(eye, eyes, {0, 0, 0}, {0, 0, 0}, kCoverSight, id).fraction < 1.0f;
    };
    // FindCoverNode: outward from its node, nearest first.
    const auto start = nearest(world, id, from);
    if (!start) {
        return std::nullopt;
    }
    const float half = sim::npc_hull(*e).maxs[0] * 1.4f;
    const auto sides_hidden = [&](const formats::Vec3& at) {
        // Across the threat's line of sight, at its eyes.
        const formats::Vec3 seen{at[0] - eye[0], at[1] - eye[1], 0.0f};
        const float len = std::hypot(seen[0], seen[1]);
        if (len < 1e-3f) {
            return false;
        }
        const formats::Vec3 across{-seen[1] / len * half, seen[0] / len * half, 0.0f};
        for (const float s : {-1.0f, 1.0f}) {
            const formats::Vec3 to{at[0] + across[0] * s, at[1] + across[1] * s, at[2] + eye_height};
            if (world.trace(eye, to, {0, 0, 0}, {0, 0, 0}, kCoverSight, id).fraction >= 1.0f) {
                return false;
            }
        }
        return true;
    };
    const Links& links = links_for(world, id);
    const auto squared = [](const formats::Vec3& a, const formats::Vec3& b) {
        return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
    };
    using Entry = std::pair<float, std::size_t>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
    std::vector<bool> visited(nodes_.size(), false);
    visited[*start] = true;
    open.emplace(squared(nodes_[*start], from), *start);
    while (!open.empty()) {
        const auto [d, n] = open.top();
        open.pop();
        if (d >= nearest_off * nearest_off && d < reach * reach && hidden(nodes_[n]) && sides_hidden(nodes_[n])) {
            return nodes_[n];
        }
        for (const auto& [m, length] : links[n]) {
            (void)length;
            if (visited[m]) {
                continue;
            }
            visited[m] = true;
            const float to_me = squared(nodes_[m], from);
            if (squared(nodes_[m], threat) * 1.5f <= to_me) {
                continue; // Nearer the threat than it: not past there.
            }
            open.emplace(to_me, m);
        }
    }
    return std::nullopt;
}

std::optional<formats::Vec3> NavGraph::directed_point(const sim::World& world, sim::EntityId id,
                                                      const formats::Vec3& lkp, const formats::Vec3& velocity,
                                                      float seconds) const {
    const float speed =
        std::sqrt(velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
    if (speed < 0.01f) {
        return lkp;
    }
    const auto start = nearest(world, id, lkp);
    if (!start) {
        return std::nullopt;
    }
    const auto score = [&](std::size_t n) {
        const formats::Vec3 d{nodes_[n][0] - lkp[0], nodes_[n][1] - lkp[1], nodes_[n][2] - lkp[2]};
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        return len > 1e-3f ? (d[0] * velocity[0] + d[1] * velocity[1] + d[2] * velocity[2]) / (len * speed)
                           : 0.0f;
    };
    const auto along = [](const formats::Vec3& a, const formats::Vec3& b, float f) {
        return formats::Vec3{a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f, a[2] + (b[2] - a[2]) * f};
    };
    float budget = speed * seconds;
    std::size_t n = *start;
    const float first = distance(lkp, nodes_[n]);
    if (score(n) < 0.0f) {
        budget += 2.0f * first;
    } else if (first > budget) {
        return along(lkp, nodes_[n], budget / first);
    }
    budget -= first;
    const Links& links = links_for(world, id);
    std::vector<bool> visited(nodes_.size(), false);
    visited[n] = true;
    for (;;) {
        std::optional<std::pair<std::size_t, float>> best;
        float best_score = 0.0f;
        for (const auto& [m, length] : links[n]) {
            if (const float s = score(m); !visited[m] && s > best_score) {
                best_score = s;
                best = std::pair{m, length};
            }
        }
        if (!best) {
            return nodes_[n];
        }
        const auto [m, cost] = *best;
        if (cost >= budget) {
            return along(nodes_[n], nodes_[m], cost > 0.0f ? budget / cost : 0.0f);
        }
        budget -= cost;
        n = m;
        visited[n] = true;
    }
}

const NavGraph::Links& NavGraph::links_for(const sim::World& world, sim::EntityId id) const {
    const sim::Entity* e = world.entity(id);
    return e && !runner_links_.empty() && sim::tzimisce_runner_class(e->classname()) ? runner_links_ : links_;
}

bool NavGraph::clear(const sim::World& world, sim::EntityId id, const formats::Vec3& from, const formats::Vec3& to) {
    const sim::Entity* e = world.entity(id);
    // *OpenBL's:* the player, whom the frenzy drives along the graph's
    // ways, is asked with its own hull (32 units wide, not 26), stopped by
    // player clip as well as monster clip (the original's frenzy shadow, an
    // NPC, keeps to the monster clip, and the player copies its place):
    // asked as an NPC, it was sent through gaps it could not fit, and stood
    // against them.
    const bool player = e && e->classname() == "player";
    const sim::NpcHull hull = player ? sim::NpcHull{{-16, -16, 0}, {16, 16, 72}}
                              : e    ? sim::npc_hull(*e)
                                     : sim::npc_hull(std::string_view());
    const std::int32_t clip_mask =
        player ? sim::contents::MonsterClip | sim::contents::PlayerClip : sim::contents::MonsterClip;
    return clear(world, hull, clip_mask, id, from, to, 0, true);
}

bool NavGraph::clear(const sim::World& world, const sim::NpcHull& hull, std::int32_t clip_mask, sim::EntityId id,
                     const formats::Vec3& from, const formats::Vec3& to, std::int32_t skip, bool off) {
    if (off) {
        // Standing against something: stopped within a unit of the start by
        // a wall or a prop's side (not a floor or a step). From a unit and
        // a half off it instead, if the hull can step there.
        const float length = std::hypot(to[0] - from[0], to[1] - from[1]);
        const formats::Vec3 a{from[0], from[1], from[2] + 1.0f};
        const sim::Trace t = world.trace(a, {to[0], to[1], from[2] + 1.0f}, hull.mins, hull.maxs,
                                         kMask | clip_mask | skip, id);
        const float flat = std::hypot(t.normal[0], t.normal[1]);
        if (!t.start_solid && t.fraction < 1.0f && t.fraction * length < 1.0f && flat > 0.7f) {
            const formats::Vec3 beside{a[0] + t.normal[0] / flat * 1.5f, a[1] + t.normal[1] / flat * 1.5f, a[2]};
            const sim::Trace step = world.trace(a, beside, hull.mins, hull.maxs, kMask | clip_mask | skip, id);
            if (!step.start_solid && step.fraction >= 1.0f) {
                return clear(world, hull, clip_mask, id, {beside[0], beside[1], from[2]}, to, skip, false);
            }
        }
    }
    const std::int32_t mask = kMask | clip_mask | skip;
    constexpr float kStep = 18.0f, kEvery = 32.0f, kDrop = 128.0f;
    constexpr int kHalvings = 3; // 32 units down to 4.
    // Starting inside monster clip, the brushes that stop NPCs alone, is no
    // reason it cannot go. The original's AI asks only whether its traces
    // got all the way, and one that starts inside a brush and gets out of
    // it has met nothing (Source's trace: start solid, its fraction whole):
    // so its nearest node to a place (CAI_Network::NearestNodeToNPCAtPoint,
    // vampire.dll 0x102f3c10) is one the line from there to it, mask
    // 0x202400b, reaches whole (0x102f39a0), start solid or not.
    // la_malkavian_1's point_teleport (MingDialogPlayerTeleport) puts the
    // player inside the clip across the mansion's gate, and Nines walks
    // down the path to them (StartPlayerDialog). So a trace that starts
    // solid where `from` is inside clip is taken again without it: floors
    // are found through that clip, and a sweep is stopped only by what it
    // meets on the way or by starting inside anything else. (Asked only of
    // a trace that starts solid: this runs for every walker's look.)
    std::optional<bool> clip;
    const auto in_clip = [&] {
        if (!clip) {
            clip = world.trace({from[0], from[1], from[2] + 2.0f}, {from[0], from[1], from[2] + 1.0f}, {0, 0, 0},
                               {0, 0, 0}, clip_mask | skip, id)
                       .start_solid;
        }
        return *clip;
    };
    const auto sweep = [&](const formats::Vec3& a, const formats::Vec3& b, const formats::Vec3& mins,
                           const formats::Vec3& maxs) {
        sim::Trace t = world.trace(a, b, mins, maxs, mask, id);
        if (t.start_solid && in_clip()) {
            t = world.trace(a, b, mins, maxs, mask & ~clip_mask, id);
        }
        return t;
    };
    // Stopped on the way, or by starting inside something other than clip.
    const auto stopped = [&](const formats::Vec3& a, const formats::Vec3& b) {
        const sim::Trace t = world.trace(a, b, hull.mins, hull.maxs, mask, id);
        if (t.fraction < 1.0f || !t.start_solid) {
            return t.fraction < 1.0f;
        }
        return !in_clip() ||
               world.trace(a, b, hull.mins, hull.maxs, mask & ~clip_mask, id).start_solid;
    };
    const auto floor_under = [&](float x, float y, float top, float bottom) -> std::optional<float> {
        const sim::Trace down = sweep({x, y, top}, {x, y, bottom}, {0, 0, 0}, {0, 0, 0});
        return !down.start_solid && down.fraction < 1.0f ? std::optional(down.end[2]) : std::nullopt;
    };
    // The floors under both ends. Nodes hover some 25 to 40 units above
    // theirs, so the hull is swept from floor to floor, not between the
    // points themselves: a rat climbing through the air to a node would
    // meet a sewer's low, curving roof that it walks under. At the start,
    // where its hull rests: a box can rest on an edge (a rat on a ledge's
    // corner) with a drop under its middle.
    const auto start = [&]() -> std::optional<float> {
        const sim::Trace down =
            sweep({from[0], from[1], from[2] + 1.0f}, {from[0], from[1], from[2] - kDrop}, hull.mins, hull.maxs);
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
    if (const sim::Trace up = sweep({from[0], from[1], z0}, {from[0], from[1], z0 + kLift}, hull.mins, hull.maxs);
        !up.start_solid) {
        lift = up.end[2] - z0;
    }
    // A way swept between two points, lifted, or else along the floor
    // itself: something low further on (the Ocean House basement's pipes,
    // at a running ghost's head). Source's probe steps up only where there
    // is room at each step (TestGroundMove); *OpenBL's:* a level way either
    // lifted or not.
    const auto blocked = [&](const formats::Vec3& a, const formats::Vec3& b) {
        return stopped({a[0], a[1], a[2] + lift}, {b[0], b[1], b[2] + lift}) && stopped(a, b);
    };
    const bool straight = !blocked({from[0], from[1], z0}, {to[0], to[1], z1});
    if (!start) {
        return straight; // In the air: nothing more to say.
    }
    // And a floor to walk on all the way: under each few units of the line
    // a floor no more than a step above the last one's (drops are walked
    // off): a hull sweeping clear over a ledge is no way to walk.
    // Where the floor a sample on rises more than a step (the sample starts
    // inside what rises), or drops more than one, the stretch is halved,
    // down to 4 units, before it is taken for a wall or a drop: stairs rise
    // more than a step in kEvery units (sm_warehouse_1's, 13.5 units in
    // 20), one step at a time, and were taken for a wall; and a sample
    // started a step over the last floor but already under a hollow ramp
    // that rises faster (its second flight, 0.9 up for 1 along) fell
    // through to the floor below it.
    float last = *start;
    const float dx = to[0] - from[0], dy = to[1] - from[1];
    std::vector<formats::Vec3> floors{{from[0], from[1], z0}}; // Each point's floor, lifted a unit.
    const auto walk = [&](auto&& self, float f0, float f1, int halvings) -> bool {
        const float x = from[0] + dx * f1, y = from[1] + dy * f1;
        const auto floor = floor_under(x, y, last + kStep + 2.0f, last - kDrop);
        if (floor && (*floor >= last - kStep - 2.0f || halvings == 0)) {
            last = *floor;
            floors.push_back({x, y, *floor + 1.0f});
            return true;
        }
        const float mid = 0.5f * (f0 + f1);
        return halvings > 0 && self(self, f0, mid, halvings - 1) && self(self, mid, f1, halvings - 1);
    };
    const int samples = std::max(1, static_cast<int>(std::hypot(dx, dy) / kEvery));
    for (int i = 1; i <= samples; ++i) {
        if (!walk(walk, static_cast<float>(i - 1) / static_cast<float>(samples),
                  static_cast<float>(i) / static_cast<float>(samples), kHalvings)) {
            return false;
        }
    }
    // And the walk must end on the floor the goal stands on, not on the one
    // under it (a mezzanine's node from the ground floor below).
    if (end && std::abs(*end - last) > kStep + 2.0f) {
        return false;
    }
    if (straight) {
        return true;
    }
    // The straight sweep stopped: swept again from floor to floor along
    // the samples, as the walk goes. A ramp or stairs that start a way on
    // rise more steeply than the line from floor to floor, which cut into
    // them (sm_warehouse_1's second flight, 0.9 up for 1 along, from 20
    // units of level floor).
    for (std::size_t i = 1; i < floors.size(); ++i) {
        if (blocked(floors[i - 1], floors[i])) {
            return false;
        }
    }
    return true;
}

bool NavGraph::into_spot(const std::vector<Avoid::Spot>& spots, const formats::Vec3& a, const formats::Vec3& b) {
    const float dx = b[0] - a[0], dy = b[1] - a[1];
    const float length2 = dx * dx + dy * dy;
    for (const Avoid::Spot& s : spots) {
        const float t =
            length2 > 1e-6f ? std::clamp(((s.at[0] - a[0]) * dx + (s.at[1] - a[1]) * dy) / length2, 0.0f, 1.0f) : 0.0f;
        if (t <= 0.0f) {
            continue; // Nowhere nearer it than at its start.
        }
        const float x = a[0] + dx * t - s.at[0], y = a[1] + dy * t - s.at[1];
        const float z = a[2] + (b[2] - a[2]) * t - s.at[2];
        if (x * x + y * y < s.radius * s.radius && std::abs(z) < 64.0f) {
            return true;
        }
    }
    return false;
}

std::optional<std::size_t> NavGraph::nearest(const sim::World& world, sim::EntityId id, const formats::Vec3& at,
                                             const std::vector<formats::Vec3>* not_these,
                                             const std::vector<Avoid::Spot>* spots, bool from_node) const {
    std::vector<std::pair<float, std::size_t>> near;
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        if (not_these && std::find(not_these->begin(), not_these->end(), nodes_[i]) != not_these->end()) {
            continue;
        }
        if (spots && !spots->empty() &&
            (from_node ? into_spot(*spots, nodes_[i], at) : into_spot(*spots, at, nodes_[i]))) {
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

std::optional<formats::Vec3> NavGraph::unseen_node(const sim::World& world, sim::EntityId player,
                                                   const formats::Vec3& feet, const formats::Vec3& eye,
                                                   const std::function<bool(const formats::Vec3&)>& free) const {
    constexpr float kLeast = 512.0f, kMost = 8192.0f;
    constexpr std::int32_t kSight = 0x2804091;
    auto start = nearest(world, player, feet);
    if (!start) {
        // *OpenBL's:* no node the player could walk to straight: the nearest of all.
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            if (!start || distance(nodes_[i], feet) < distance(nodes_[*start], feet)) {
                start = i;
            }
        }
    }
    if (!start) {
        return std::nullopt;
    }
    using Entry = std::pair<float, std::size_t>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
    std::vector<bool> visited(nodes_.size(), false);
    visited[*start] = true;
    open.emplace(distance(nodes_[*start], feet), *start);
    while (!open.empty()) {
        const auto [d, n] = open.top();
        open.pop();
        if (d >= kLeast && !climbs_[n] &&
            world.trace(eye, nodes_[n], {0, 0, 0}, {0, 0, 0}, kSight, player).fraction < 1.0f && free(nodes_[n])) {
            return nodes_[n];
        }
        for (const auto& [m, length] : links_[n]) {
            (void)length;
            if (!visited[m]) {
                visited[m] = true;
                if (const float there = distance(nodes_[m], feet); there <= kMost) {
                    open.emplace(there, m);
                }
            }
        }
    }
    return std::nullopt;
}

std::optional<formats::Vec3> NavGraph::random_node(const formats::Vec3& at, float nearest, float reach,
                                                   std::mt19937& rng) const {
    std::vector<std::size_t> near;
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        const float d = std::hypot(nodes_[i][0] - at[0], nodes_[i][1] - at[1]);
        if (d >= nearest && d <= reach) {
            near.push_back(i);
        }
    }
    if (near.empty()) {
        return std::nullopt;
    }
    return nodes_[near[std::uniform_int_distribution<std::size_t>(0, near.size() - 1)(rng)]];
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

std::optional<std::size_t> NavGraph::los_node(const sim::World& world, sim::EntityId id,
                                              const formats::Vec3& threat, float min, float max,
                                              const std::function<bool(std::size_t)>& locked,
                                              const std::function<bool(const formats::Vec3&)>& shoots) const {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    const formats::Vec3 me = e->position();
    const auto start = nearest(world, id, me);
    if (!start) {
        return std::nullopt; // "FindCover() - %s has no nearest node!"
    }
    // Its node list: nearest to the NPC first (the squared distance from
    // its origin to each node as it is put in). The node it starts at is
    // passed over; no node is pruned. (The original turns each node's links
    // a little further round each search, nSearchRandomizer; OpenBL takes
    // them in order: only equal distances would tell.)
    const auto squared = [](const formats::Vec3& a, const formats::Vec3& b) {
        return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
    };
    const Links& links = links_for(world, id);
    using Entry = std::pair<float, std::size_t>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
    std::vector<bool> visited(nodes_.size(), false);
    visited[*start] = true;
    open.emplace(0.0f, *start);
    while (!open.empty()) {
        const std::size_t n = open.top().second;
        open.pop();
        if (n != *start && !(locked && locked(n))) {
            // (No climb nodes in the shipped graphs: none is type 4.)
            const float d = distance(nodes_[n], threat);
            if (d < max && d > min && shoots(nodes_[n])) {
                return n;
            }
        }
        for (const auto& [m, length] : links[n]) {
            (void)length;
            if (!visited[m]) {
                visited[m] = true;
                open.emplace(squared(me, nodes_[m]), m);
            }
        }
    }
    return std::nullopt;
}

bool NavGraph::boxed(const sim::World& world, const sim::NpcHull& hull, std::size_t a, std::size_t k) const {
    std::vector<std::vector<std::int8_t>>& asked = boxed_[{hull.maxs[0] - hull.mins[0], hull.maxs[2] - hull.mins[2]}];
    if (asked.size() != links_.size()) {
        asked.assign(links_.size(), {});
    }
    if (asked[a].size() != links_[a].size()) {
        asked[a].assign(links_[a].size(), -1);
    }
    std::int8_t& is = asked[a][k];
    if (is < 0) {
        // Stopped as the world is, and not without the props that are
        // boxes. (A link the walk test fails for another reason, which the
        // original made all the same, is left as it is.)
        const formats::Vec3& p = nodes_[a];
        const formats::Vec3& q = nodes_[links_[a][k].first];
        is = !clear(world, hull, sim::contents::MonsterClip, sim::kNoEntity, p, q) &&
                     clear(world, hull, sim::contents::MonsterClip, sim::kNoEntity, p, q, sim::contents::SkipBoxProps)
                 ? 1
                 : 0;
    }
    return is == 1;
}

std::vector<formats::Vec3> NavGraph::path(const sim::World& world, sim::EntityId id, const formats::Vec3& from,
                                          const formats::Vec3& to, const Avoid* avoid) const {
    const auto start = nearest(world, id, from, avoid ? &avoid->starts : nullptr, avoid ? &avoid->spots : nullptr);
    const auto goal = nearest(world, id, to, nullptr, avoid ? &avoid->spots : nullptr, true);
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
        return !avoid->spots.empty() && into_spot(avoid->spots, nodes_[a], nodes_[b]);
    };
    // A* over the links, by their lengths (a boxed one's with kBoxedLink).
    const Links& links = links_for(world, id);
    const sim::Entity* walker = world.entity(id);
    const bool walks = &links == &links_ && walker;
    const sim::NpcHull hull = walker ? sim::npc_hull(*walker) : sim::NpcHull{sim::kNpcHullMins, sim::kNpcHullMaxs};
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
        for (std::size_t k = 0; k < links[n].size(); ++k) {
            const std::size_t m = links[n][k].first;
            if (kept_off(n, m)) {
                continue;
            }
            float length = links[n][k].second;
            if (cost[n] + length < cost[m] && walks && boxed(world, hull, n, k)) {
                length += kBoxedLink;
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

bool NavGraph::reaches(const sim::World& world, sim::EntityId id, const formats::Vec3& from, const formats::Vec3& to,
                       NearNodes& near) const {
    const auto node = [&](const formats::Vec3& at) {
        const auto [it, added] = near.try_emplace(at);
        if (added) {
            it->second = nearest(world, id, at);
        }
        return it->second;
    };
    // Whichever end is known already first: one with no node settles it.
    const bool to_first = near.count(to) != 0;
    if (!node(to_first ? to : from)) {
        return false;
    }
    const auto start = node(from), goal = node(to);
    if (!start || !goal) {
        return false;
    }
    // Its links alone: a prop in the way of one makes it longer, not shut.
    const Links& links = links_for(world, id);
    std::vector<bool> visited(nodes_.size(), false);
    std::vector<std::size_t> open{*start};
    visited[*start] = true;
    while (!open.empty() && !visited[*goal]) {
        const std::size_t n = open.back();
        open.pop_back();
        for (const auto& link : links[n]) {
            if (!visited[link.first]) {
                visited[link.first] = true;
                open.push_back(link.first);
            }
        }
    }
    return visited[*goal];
}

std::vector<formats::Vec3> NavGraph::short_random_path(const sim::World& world, sim::EntityId id, float min,
                                                       const formats::Vec3& direction,
                                                       const std::function<bool(std::size_t)>& locked,
                                                       std::mt19937& rng) const {
    const sim::Entity* e = world.entity(id);
    if (!e || !(min > 0.0f)) {
        return {};
    }
    // NearestNodeToNPC, then FindShortRandomPath (0x102ff3e0). (Climb nodes,
    // type 4, keep the walk going past its length; no shipped graph has one.)
    const auto start = nearest(world, id, e->position());
    const Links& links = links_for(world, id);
    if (!start || links[*start].empty()) {
        return {};
    }
    const std::size_t none = nodes_.size();
    const auto pick = [&](const std::vector<std::size_t>& from) {
        return from[std::uniform_int_distribution<std::size_t>(0, from.size() - 1)(rng)];
    };
    std::vector<std::size_t> parent(nodes_.size(), none);
    std::vector<bool> visited(nodes_.size(), false);
    std::vector<std::size_t> open{*start}, stale;
    formats::Vec3 dir = direction;
    std::size_t current = none;
    float length = 0.0f;
    int searches = 0;
    for (;;) {
        ++searches;
        if (current != none && open.empty() && stale.empty()) {
            break; // Nowhere on: the way so far.
        }
        const std::size_t last = current;
        if (dir[0] != 0.0f || dir[1] != 0.0f || dir[2] != 0.0f) {
            const formats::Vec3 from = current == none ? e->position() : nodes_[current];
            if (open.empty()) {
                current = pick(stale);
            } else {
                // The neighbour whose way back to `from` lies most along the
                // direction (better than -1).
                float best = -1.0f;
                for (const std::size_t n : open) {
                    formats::Vec3 back{from[0] - nodes_[n][0], from[1] - nodes_[n][1],
                                       from[2] - nodes_[n][2]};
                    const float l = std::sqrt(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]);
                    if (l > 0.0f) {
                        back = {back[0] / l, back[1] / l, back[2] / l};
                    }
                    const float d = back[0] * dir[0] + back[1] * dir[1] + back[2] * dir[2];
                    if (d > best) {
                        best = d;
                        current = n;
                    }
                }
                // *OpenBL's:* none better than -1 (each exactly back along
                // it) ends the way; the original's goes on from the node it
                // is at as if it were the next, a node its own parent.
                if (current == last) {
                    break;
                }
            }
            if (current != none) {
                dir = {from[0] - nodes_[current][0], from[1] - nodes_[current][1],
                       from[2] - nodes_[current][2]};
                const float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
                if (l > 0.0f) {
                    dir = {dir[0] / l, dir[1] / l, dir[2] / l};
                }
            }
        } else {
            current = pick(open.empty() ? stale : open);
        }
        if (current == none) {
            return {};
        }
        parent[current] = last;
        visited[current] = true;
        if (last != none) {
            length += distance(nodes_[last], nodes_[current]);
        }
        if (length >= min || searches > 20) {
            break;
        }
        // Its neighbours: those not yet on the way, but the one it came
        // from, by the links the NPC takes; a node locked now is stale.
        open.clear();
        stale.clear();
        for (const auto& [n, l] : links[current]) {
            (void)l;
            if (visited[n] || n == last) {
                continue;
            }
            (locked && locked(n) ? stale : open).push_back(n);
        }
    }
    std::vector<formats::Vec3> out;
    for (std::size_t n = current; n != none; n = parent[n]) {
        out.push_back(nodes_[n]);
    }
    std::reverse(out.begin(), out.end());
    return out;
}

} // namespace openbl::game
