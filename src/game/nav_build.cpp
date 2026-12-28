#include "openbl/game/nav_build.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/sim/collision.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <map>
#include <numeric>
#include <sstream>

namespace openbl::game {
namespace {

bool same_text(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

std::string_view value_of(const formats::BspEntityPairs& pairs, std::string_view key) {
    for (const auto& [k, v] : pairs) {
        if (same_text(k, key)) {
            return v;
        }
    }
    return {};
}

std::array<float, 3> numbers(std::string_view text) {
    std::array<float, 3> out{};
    std::istringstream in{std::string(text)};
    for (float& v : out) {
        if (!(in >> v)) {
            break;
        }
    }
    return out;
}

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// A graph's file keeps two decimals of a node's place.
bool same_place(const formats::Vec3& a, const formats::Vec3& b) {
    return std::abs(a[0] - b[0]) < 0.011f && std::abs(a[1] - b[1]) < 0.011f && std::abs(a[2] - b[2]) < 0.011f;
}

constexpr std::int32_t kWalked = 1;
// Node types (Source's NODE_DELETED, NODE_GROUND, NODE_AIR, NODE_CLIMB).
constexpr std::int32_t kDeleted = 1, kGround = 2, kAir = 3, kClimb = 4;
constexpr std::int32_t kFirstZone = 4, kLoneZone = 1;

} // namespace

const std::array<sim::NpcHull, kNavHulls>& nav_hulls() {
    static const std::array<sim::NpcHull, kNavHulls> hulls{{
        {{-13, -13, 0}, {13, 13, 72}},    // 0 HUMAN_HULL
        {{-8, -8, 0}, {8, 8, 72}},        // 1 HUMAN_PATHING_HULL
        {{-20, -20, -20}, {20, 20, 20}},  // 2 SMALL_CENTERED_HULL
        {{-15, -15, 0}, {20, 15, 72}},    // 3 WIDE_HUMAN_HULL (as the table has it: 20 on one side)
        {{-12, -12, 0}, {12, 12, 24}},    // 4 TINY_HULL
        {{-35, -35, 0}, {35, 35, 32}},    // 5 WIDE_SHORT_HULL
        {{-25, -25, 0}, {25, 25, 100}},   // 6 WIDE_TALL_HULL
        {{-8, -8, -4}, {8, 8, 4}},        // 7 TINY_CENTERED_HULL
        {{-40, -40, 0}, {40, 40, 100}},   // 8 LARGE_HULL
        {{-38, -38, -38}, {38, 38, 38}},  // 9 LARGE_CENTERED_HULL
        {{-35, -35, 0}, {35, 35, 100}},   // 10 TZIMISCE1_HULL
        {{-25, -25, 0}, {25, 25, 100}},   // 11 TZIMISCE2_HULL
        {{-40, -40, 0}, {40, 40, 110}},   // 12 WEREWOLF_HULL
        {{-12, -12, 0}, {12, 12, 24}},    // 13 TZIMISCERUNNER_HULL
        {{-15, -15, 0}, {15, 15, 100}},   // 14 GARGOYLE_HULL
        {{-34, -34, 0}, {34, 34, 120}},   // 15 MING_XIAO_HULL
        {{-80, -80, 0}, {80, 80, 120}},   // 16 MING_XIAO_PATHING_HULL
        {{-13, -13, 0}, {13, 13, 30}},    // 17 MING_XIAO_TENTACLE_HULL
        {{-30, -30, 0}, {30, 30, 100}},   // 18 HENGEYOKAI_HULL
        {{-6, -6, 0}, {6, 6, 10}},        // 19 RAT_HULL
        {{-40, -40, 0}, {40, 40, 160}},   // 20 MANBAT_HULL
        {{-20, -20, 0}, {20, 20, 100}},   // 21 SHERIFF_HULL
    }};
    return hulls;
}

bool nav_node_class(std::string_view classname) {
    constexpr std::string_view kPrefix = "info_node";
    if (classname.size() < kPrefix.size() || !same_text(classname.substr(0, kPrefix.size()), kPrefix)) {
        return false;
    }
    return !same_text(classname, "info_node_shoot_at") && !same_text(classname, "info_node_link") &&
           !same_text(classname, "info_node_kick_over");
}

std::vector<NavNode> nav_nodes(const std::vector<formats::BspEntityPairs>& entities) {
    std::vector<NavNode> out;
    for (std::size_t i = 0; i < entities.size(); ++i) {
        const formats::BspEntityPairs& pairs = entities[i];
        const std::string_view classname = value_of(pairs, "classname");
        if (!nav_node_class(classname)) {
            continue;
        }
        NavNode n;
        n.entity = i;
        n.origin = numbers(value_of(pairs, "origin"));
        n.yaw = numbers(value_of(pairs, "angles"))[1];
        const std::string_view id = value_of(pairs, "nodeid");
        std::from_chars(id.data(), id.data() + id.size(), n.id);
        n.climb = same_text(classname, "info_node_climb");
        out.push_back(n);
    }
    return out;
}

bool nav_nodes_are(const std::vector<NavNode>& nodes, const formats::AinGraph& graph) {
    if (nodes.size() != graph.nodes.size() || graph.editor_ids.size() != nodes.size()) {
        return false;
    }
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].id != graph.editor_ids[i] || !same_place(nodes[i].origin, graph.nodes[i].origin)) {
            return false;
        }
    }
    return true;
}

std::optional<NavRebuild> follow_nav_nodes(const formats::BspFile& bsp, const vfs::GameFileSystem& files,
                                           std::string_view map) {
    const std::vector<NavNode> nodes = nav_nodes(bsp);
    std::optional<formats::AinGraph> shipped;
    if (const auto data = files.read("maps/graphs/" + std::string(map) + ".ain")) {
        try {
            shipped = formats::parse_ain({reinterpret_cast<const char*>(data->data()), data->size()});
        } catch (const formats::FormatError&) {
        }
    }
    const bool same_nodes = shipped ? nav_nodes_are(nodes, *shipped) : nodes.empty();
    if (same_nodes && (bsp.changed_boxes.empty() || !shipped)) {
        return std::nullopt;
    }
    const NavBuildWorld built(bsp, files);
    NavRebuild made = rebuild_nav_graph(built.world(), nodes, shipped ? &*shipped : nullptr, false, bsp.changed_boxes);
    if (same_nodes && !made.changed()) {
        return std::nullopt; // Nothing went through what changed.
    }
    return made;
}

NavBuildWorld::NavBuildWorld(const formats::BspFile& bsp, const vfs::GameFileSystem& files)
    : bsp_(std::make_unique<formats::BspFile>(bsp)) {
    // The world alone: its entity, and no other.
    std::vector<formats::BspEntityPairs> only;
    if (!bsp_->entity_pairs.empty()) {
        only.push_back(bsp_->entity_pairs.front());
    }
    bsp_->set_entities(std::move(only));
    world_ = std::make_unique<sim::World>(*bsp_);
    world_->load_prop_collision(files);
}

NavBuildWorld::~NavBuildWorld() = default;

float nav_hull_offset(const sim::World& world, const sim::NpcHull& hull, const formats::Vec3& origin) {
    const formats::Vec3 top{origin[0], origin[1], origin[2] + 1.0f};
    const formats::Vec3 bottom{origin[0], origin[1], origin[2] - 128.0f};
    // (The builder's mask, MASK_NPCWORLDSTATIC, passes through the props
    // that are solid as a box: contents::SkipBoxProps.)
    const std::int32_t mask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                              sim::contents::MonsterClip | sim::contents::SkipBoxProps;
    sim::Trace down = world.trace(top, bottom, hull.mins, hull.maxs, mask);
    if (down.start_solid) {
        down = world.trace(top, bottom, {0, 0, 0}, {0, 0, 0}, mask);
    }
    return !down.start_solid && down.fraction < 1.0f ? down.end[2] - origin[2] + 0.1f : 0.1f;
}

std::vector<std::uint8_t> nav_neighbours(const sim::World& world, const std::vector<formats::AinNode>& nodes,
                                         std::size_t self) {
    const std::size_t count = nodes.size();
    std::vector<std::uint8_t> bit(count, 0);
    const formats::AinNode& me = nodes[self];
    if (me.type == kDeleted) {
        return bit;
    }
    // Those it sees (InitVisibility, 0x102fa630): a line between the two
    // places, or between both 70 units up, or from either 70 units up to the
    // other, gets all the way (mask 0x2000b). A ground node's place is its
    // origin and its offset for hull 2.
    constexpr std::int32_t kSight = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                    sim::contents::MonsterClip | sim::contents::SkipBoxProps;
    constexpr float kUp = 70.0f;
    const auto place = [](const formats::AinNode& n) {
        formats::Vec3 p = n.origin;
        if (n.type == kGround && n.hull_offsets.size() > 2) {
            p[2] += n.hull_offsets[2];
        }
        return p;
    };
    const auto line = [&](const formats::Vec3& from, const formats::Vec3& to) {
        const sim::Trace t = world.trace(from, to, {0, 0, 0}, {0, 0, 0}, kSight);
        return !t.start_solid && t.fraction >= 1.0f;
    };
    const formats::Vec3 mine = place(me), mine_up{mine[0], mine[1], mine[2] + kUp};
    for (std::size_t i = 0; i < count; ++i) {
        const formats::AinNode& n = nodes[i];
        // One at the very place of another is given up by the original
        // (made a deleted node); here it is no neighbour.
        if (i == self || n.type == kDeleted || distance(me.origin, n.origin) > (n.type == kAir ? 2048.0f : kNavLinkReach) ||
            (n.origin == me.origin && n.type != kClimb)) {
            continue;
        }
        const formats::Vec3 its = place(n), its_up{its[0], its[1], its[2] + kUp};
        bit[i] = line(mine, its) || line(its_up, mine_up) || line(its_up, mine) || line(mine_up, its);
    }
    // Less those behind a nearer one (InitNeighbors, 0x102fac00): of two
    // whose directions from the node are within 0.9 (their dot product), the
    // farther goes. In the nodes' order, and one that has gone still sends
    // those behind it away, as the original's loop has it. A climb node is
    // never sent away; air nodes and the others do not send each other.
    const auto to = [&](std::size_t i, float& length) {
        formats::Vec3 d{nodes[i].origin[0] - me.origin[0], nodes[i].origin[1] - me.origin[1],
                        nodes[i].origin[2] - me.origin[2]};
        length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (length > 0) {
            d = {d[0] / length, d[1] / length, d[2] / length};
        }
        return d;
    };
    for (std::size_t c = 0; c < count; ++c) {
        if (c == self || !bit[c]) {
            continue;
        }
        float far_c = 0;
        const formats::Vec3 dir_c = to(c, far_c);
        for (std::size_t t = 0; t < count; ++t) {
            if (t == c || t == self || !bit[t] || (nodes[c].type == kAir) != (nodes[t].type == kAir) ||
                nodes[c].type == kClimb) {
                continue;
            }
            float far_t = 0;
            const formats::Vec3 dir_t = to(t, far_t);
            if (dir_c[0] * dir_t[0] + dir_c[1] * dir_t[1] + dir_c[2] * dir_t[2] < 0.9f) {
                continue;
            }
            bit[far_t < far_c ? c : t] = 0;
        }
    }
    return bit;
}

void count_nav_zones(formats::AinGraph& g) {
    const std::size_t count = g.nodes.size();
    std::vector<std::size_t> parent(count);
    std::iota(parent.begin(), parent.end(), std::size_t{0});
    const auto find = [&](std::size_t x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };
    std::vector<std::int32_t> links(count, 0);
    for (const formats::AinLink& l : g.links) {
        const auto a = static_cast<std::size_t>(l.source), b = static_cast<std::size_t>(l.dest);
        if (a < count && b < count) {
            parent[find(a)] = find(b);
            ++links[a];
            ++links[b];
        }
    }
    std::map<std::size_t, std::int32_t> zone_of;
    std::int32_t next = kFirstZone;
    std::int32_t lone = 0;
    for (std::size_t i = 0; i < count; ++i) {
        g.nodes[i].link_count = links[i];
        if (links[i] == 0) {
            g.nodes[i].zone = kLoneZone;
            ++lone;
            continue;
        }
        const auto [it, fresh] = zone_of.try_emplace(find(i), next);
        next += fresh;
        g.nodes[i].zone = it->second;
    }
    // The list: each zone's nodes; a node without links is counted twice.
    // A graph without nodes has none.
    g.zones.clear();
    if (count == 0) {
        return;
    }
    g.zones.assign(static_cast<std::size_t>(std::max(next, kFirstZone)), 0);
    for (const formats::AinNode& n : g.nodes) {
        ++g.zones[static_cast<std::size_t>(n.zone)];
    }
    g.zones[kLoneZone] = 2 * lone;
}

NavRebuild rebuild_nav_graph(const sim::World& world, const std::vector<NavNode>& nodes,
                             const formats::AinGraph* shipped, bool all, std::span<const NavChange> changed) {
    NavRebuild out;
    // Whether the way between two places goes through a changed place: the
    // line between them and a changed box, widened by a hull's half width
    // and let down by its height (a node stands on the floor, the box may
    // hang over it).
    const auto through_change = [&](const formats::Vec3& a, const formats::Vec3& b) {
        for (const NavChange& box : changed) {
            const formats::Vec3 lo{box[0][0] - 24.0f, box[0][1] - 24.0f, box[0][2] - 72.0f};
            const formats::Vec3 hi{box[1][0] + 24.0f, box[1][1] + 24.0f, box[1][2] + 16.0f};
            float near = 0.0f, far = 1.0f;
            bool met = true;
            for (std::size_t k = 0; k < 3 && met; ++k) {
                const float d = b[k] - a[k];
                if (std::abs(d) < 1e-6f) {
                    met = a[k] >= lo[k] && a[k] <= hi[k];
                    continue;
                }
                float t0 = (lo[k] - a[k]) / d, t1 = (hi[k] - a[k]) / d;
                if (t0 > t1) {
                    std::swap(t0, t1);
                }
                near = std::max(near, t0);
                far = std::min(far, t1);
                met = near <= far;
            }
            if (met) {
                return true;
            }
        }
        return false;
    };
    const auto near_change = [&](const formats::Vec3& p) {
        for (const NavChange& box : changed) {
            float d2 = 0.0f;
            for (std::size_t k = 0; k < 3; ++k) {
                const float d = std::max({box[0][k] - p[k], p[k] - box[1][k], 0.0f});
                d2 += d * d;
            }
            if (d2 <= kNavLinkReach * kNavLinkReach) {
                return true;
            }
        }
        return false;
    };
    formats::AinGraph& g = out.graph;
    g.version = 30;
    g.used_hull_bits = shipped && shipped->used_hull_bits ? shipped->used_hull_bits : 1;
    const std::size_t count = nodes.size();
    const std::size_t words = (count + 31) / 32;
    const auto& hulls = nav_hulls();
    const auto used = [&](std::size_t h) { return (static_cast<std::uint32_t>(g.used_hull_bits) >> h) & 1u; };

    // Which of the shipped graph's nodes each is.
    constexpr std::size_t kNone = static_cast<std::size_t>(-1);
    std::vector<std::size_t> was(count, kNone);
    std::vector<std::size_t> now(shipped ? shipped->nodes.size() : 0, kNone);
    if (shipped) {
        // Mostly in step: the same node at the same place in both lists.
        std::size_t from = 0;
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t tried = 0; tried < now.size(); ++tried) {
                const std::size_t k = (from + tried) % now.size();
                if (now[k] == kNone && shipped->editor_ids[k] == nodes[i].id &&
                    same_place(shipped->nodes[k].origin, nodes[i].origin)) {
                    was[i] = k;
                    now[k] = i;
                    from = k + 1;
                    break;
                }
            }
        }
    }

    g.nodes.resize(count);
    g.editor_ids.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        formats::AinNode& n = g.nodes[i];
        g.editor_ids[i] = nodes[i].id;
        n.mask.assign(words, 0);
        if (was[i] != kNone) {
            const formats::AinNode& old = shipped->nodes[was[i]];
            n.origin = old.origin;
            n.yaw = nodes[i].yaw;
            n.hull_offsets = old.hull_offsets;
            n.type = old.type;
            n.info = old.info;
            // Its mask, by the nodes' new numbers.
            for (std::size_t k = 0; k < now.size(); ++k) {
                if (now[k] != kNone && old.mask_bit(k)) {
                    n.mask[now[k] / 32] |= 1u << (now[k] % 32);
                }
            }
            ++out.nodes_kept;
            continue;
        }
        ++out.nodes_new;
        n.origin = nodes[i].origin;
        n.yaw = nodes[i].yaw;
        n.type = nodes[i].climb ? kClimb : kGround;
        // Where each hull in use rests under it, a tenth above; a tenth for
        // the others (as the shipped graphs have them: -8.87 for a node 9
        // units over its floor, the trace ending 1/32 short).
        n.hull_offsets.assign(kNavHulls, 0.1f);
        for (std::size_t h = 0; h < kNavHulls; ++h) {
            if (!used(h) || nodes[i].climb) {
                continue;
            }
            n.hull_offsets[h] = nav_hull_offset(world, hulls[h], n.origin);
        }
    }
    out.nodes_gone = static_cast<std::size_t>(std::count(now.begin(), now.end(), kNone));

    // The shipped links between nodes that stay.
    std::vector<std::vector<std::size_t>> linked(count); // Per node: whom it has a link with.
    if (shipped && !all) {
        for (const formats::AinLink& l : shipped->links) {
            const std::size_t a = now[static_cast<std::size_t>(l.source)], b = now[static_cast<std::size_t>(l.dest)];
            if (a == kNone || b == kNone) {
                ++out.links_gone;
                continue;
            }
            formats::AinLink kept = l;
            kept.source = static_cast<std::int32_t>(a);
            kept.dest = static_cast<std::int32_t>(b);
            if (!changed.empty() && through_change(g.nodes[a].origin, g.nodes[b].origin)) {
                // Walked again by each hull that walked it.
                bool any = false;
                for (std::size_t h = 0; h < kept.hull_moves.size(); ++h) {
                    if ((kept.hull_moves[h] & kWalked) && h < kNavHulls &&
                        !NavGraph::clear(world, hulls[h], sim::contents::MonsterClip, sim::kNoEntity, g.nodes[a].origin,
                                         g.nodes[b].origin, sim::contents::SkipBoxProps)) {
                        kept.hull_moves[h] &= ~kWalked;
                    }
                    any = any || kept.hull_moves[h] != 0;
                }
                if (!any) {
                    ++out.links_closed;
                    continue;
                }
            }
            g.links.push_back(std::move(kept));
            linked[a].push_back(b);
            linked[b].push_back(a);
            ++out.links_kept;
        }
    }
    // And those looked for, after them: a new node's, or all. As the
    // original's builder goes (CAI_Node::InitLinks, 0x102fb4e0): each node
    // in turn, to each of its neighbours it has no link with yet, walked
    // from the node to the neighbour.
    const bool every = all || !shipped;
    std::vector<std::uint8_t> fresh(count, 0); // New, or within reach of a new one.
    for (std::size_t a = 0; a < count; ++a) {
        if (was[a] != kNone) {
            continue;
        }
        for (std::size_t b = 0; b < count; ++b) {
            fresh[b] |= distance(g.nodes[a].origin, g.nodes[b].origin) <= kNavLinkReach;
        }
    }
    for (std::size_t a = 0; a < count && !changed.empty(); ++a) {
        fresh[a] = fresh[a] || near_change(g.nodes[a].origin);
    }
    std::size_t made = 0;
    for (std::size_t a = 0; a < count; ++a) {
        if (!every && !fresh[a]) {
            continue;
        }
        const std::vector<std::uint8_t> neighbours = nav_neighbours(world, g.nodes, a);
        for (std::size_t b = 0; b < count; ++b) {
            if (!neighbours[b] || (!every && was[a] != kNone && was[b] != kNone &&
                                   (changed.empty() || !through_change(g.nodes[a].origin, g.nodes[b].origin)))) {
                continue;
            }
            if (std::find(linked[a].begin(), linked[a].end(), b) != linked[a].end()) {
                g.nodes[a].mask[b / 32] |= 1u << (b % 32); // The link is the other's; the neighbour stays.
                continue;
            }
            if (g.nodes[a].type != kGround || g.nodes[b].type != kGround) {
                continue;
            }
            formats::AinLink l;
            l.source = static_cast<std::int32_t>(a);
            l.dest = static_cast<std::int32_t>(b);
            l.hull_moves.assign(kNavHulls, 0);
            bool any = false;
            for (std::size_t h = 0; h < kNavHulls; ++h) {
                if (used(h) && NavGraph::clear(world, hulls[h], sim::contents::MonsterClip, sim::kNoEntity,
                                               g.nodes[a].origin, g.nodes[b].origin, sim::contents::SkipBoxProps)) {
                    l.hull_moves[h] = kWalked;
                    any = true;
                }
            }
            if (any) {
                g.nodes[a].mask[b / 32] |= 1u << (b % 32);
                g.links.push_back(std::move(l));
                linked[a].push_back(b);
                linked[b].push_back(a);
                ++made;
            }
        }
    }
    out.links_made = made;
    if (all && shipped) {
        out.links_gone = shipped->links.size();
    }
    count_nav_zones(g);
    return out;
}

} // namespace openbl::game
