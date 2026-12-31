#pragma once

// NPCs finding their way (docs/formats/ai_graphs.md#pathfinding): the map's
// node graph (maps/graphs/<map>.ain), searched for a human-sized NPC.

#include "openbl/formats/ain.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <functional>
#include <map>
#include <optional>
#include <random>
#include <string_view>
#include <vector>

namespace openbl::game {

class NavGraph {
public:
    // The map's graph for hull `hull` (0, a human's; sim::kRatHull, a
    // rat's): the links that hull walks (move type 1). Not those it could
    // only jump (2): no NPC of the original's has the jump capability.
    // Nothing if it has none or no nodes. A human's graph also keeps the
    // runners' links (hull sim::kRunnerHull), and gives them to a runner's
    // ways.
    static std::optional<NavGraph> load(const vfs::GameFileSystem& files, std::string_view map,
                                        std::size_t hull = 0);
    explicit NavGraph(formats::AinGraph graph, std::size_t hull = 0);

    // What an NPC found it could not walk, kept off its next ways: links
    // between two nodes (by their places, in the order walked), nodes it
    // could not reach as a way's first, and spots where someone stood in
    // its way: no part of a way comes into one (its walk to the first
    // node, a link, its walk from the last node to the end).
    struct Avoid {
        struct Spot {
            formats::Vec3 at{};
            float radius = 0;
        };
        std::vector<std::pair<formats::Vec3, formats::Vec3>> links;
        std::vector<formats::Vec3> starts;
        std::vector<Spot> spots;
        bool empty() const { return links.empty() && starts.empty() && spots.empty(); }
    };
    // Whether the straight walk from `a` to `b` comes into one of `spots`:
    // within its radius (across the floor, and within 64 units of its
    // height) at a point past where it starts. One that starts inside a
    // spot and leads out of it does not.
    static bool into_spot(const std::vector<Avoid::Spot>& spots, const formats::Vec3& a, const formats::Vec3& b);

    // A way from `from` to `to` for NPC `id`: the nodes to walk through,
    // then `to`. From the node nearest `from` that it can walk to in a
    // straight line, to the one nearest `to` likewise, along the links its
    // hull can take, less what `avoid` keeps
    // off; the shortest by A*. Empty if there is none. *OpenBL's:* a link
    // with a prop solid as a box standing in the NPC's way counts as
    // kBoxedLink units longer than it is (the graph's builder does not see
    // those props, contents::SkipBoxProps, and the walker does: Hollywood's
    // pavement by the bums' fire runs through their barrel), so a way round
    // it that is not much longer is taken. (Not asked of the Tzimisce
    // runners' own links.)
    static constexpr float kBoxedLink = 384.0f;
    std::vector<formats::Vec3> path(const sim::World& world, sim::EntityId id, const formats::Vec3& from,
                                    const formats::Vec3& to, const Avoid* avoid = nullptr) const;

    // Whether path() would find one, without finding it: for who asks about
    // many places in one go. `near` keeps the nodes nearest the places asked
    // about already; it holds only while nothing moves.
    using NearNodes = std::map<formats::Vec3, std::optional<std::size_t>>;
    bool reaches(const sim::World& world, sim::EntityId id, const formats::Vec3& from, const formats::Vec3& to,
                 NearNodes& near) const;

    // Whether NPC `id`'s hull (sim::npc_hull) can walk straight from `from` to `to`: not
    // stopped by brushes or props (NPCs and the player do not count), and
    // on a floor all the way that ends on the floor `to` stands on.
    // *OpenBL's:* one that stands against something (stopped within a unit
    // of where it starts) is asked again from a unit and a half off what
    // it met, if it can step there: a line that grazes the prop or the wall
    // an NPC was pressed against is no reason it cannot go.
    static bool clear(const sim::World& world, sim::EntityId id, const formats::Vec3& from, const formats::Vec3& to);
    // The same for a hull by its size, stopped by `clip_mask`'s clip
    // brushes; `id` is what the traces pass through (none: nothing).
    // `skip`: what the traces leave out besides (contents::SkipBoxProps, as
    // the original's graph builder does). `off`: asked again from beside
    // what it stands against, as above.
    static bool clear(const sim::World& world, const sim::NpcHull& hull, std::int32_t clip_mask, sim::EntityId id,
                      const formats::Vec3& from, const formats::Vec3& to, std::int32_t skip = 0, bool off = false);

    // The node nearest `at` that NPC `id` can walk to straight; nullopt if none.
    std::optional<formats::Vec3> nearest_node(const sim::World& world, sim::EntityId id, const formats::Vec3& at) const {
        const auto n = nearest(world, id, at);
        return n ? std::optional(nodes_[*n]) : std::nullopt;
    }
    // The zone of that node: nodes the graph's links join share one.
    std::optional<std::int32_t> zone_near(const sim::World& world, sim::EntityId id, const formats::Vec3& at) const {
        const auto n = nearest(world, id, at);
        return n ? std::optional(zones_[*n]) : std::nullopt;
    }
    std::size_t size() const { return nodes_.size(); }
    const std::vector<formats::Vec3>& nodes() const { return nodes_; }

    // Cover for NPC `id` at `from` from an enemy standing at `threat`, its
    // eyes at `eye` (TASK_FIND_COVER_FROM_ENEMY, the base's StartTask at
    // 0x10283558). A place is cover if `eye` cannot see the NPC's eyes
    // there (sim::npc_eye's height). First a place to its side
    // (FindLateralCover, 0x102784a0): where it stands, then 48 to 240 units
    // either way across the line from the threat, left before right, that
    // it can walk to straight. Else the nearest node (FindCoverNode,
    // 0x10301720): searched outward from the node nearest it, nearest first,
    // over the links it takes, within `reach`. There `eye` must not see its
    // sides either (1.4 times its half-width either way). A node whose
    // squared distance to the threat, times 1.5, is no more than its
    // squared distance to the NPC is not searched past. Nothing if none.
    std::optional<formats::Vec3> cover_node(const sim::World& world, sim::EntityId id, const formats::Vec3& from,
                                            const formats::Vec3& threat, const formats::Vec3& eye,
                                            float reach) const;
    // Its second half alone, the node, at least `nearest` units off: what
    // TASK_FIND_COVER_FROM_SAVEPOSITION asks (StartTask 0x102a2231, by
    // 0x102edc80), with no look to its side first.
    std::optional<formats::Vec3> cover_by_node(const sim::World& world, sim::EntityId id, const formats::Vec3& from,
                                               const formats::Vec3& threat, const formats::Vec3& eye, float nearest_off,
                                               float reach) const;

    // Where an enemy last seen at `lkp`, moving at `velocity`, would be
    // after `seconds`, along the graph (TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP,
    // StartTask 0x102a3d48; the pathfinder's 0x10300140). Still, `lkp`
    // itself. Else from the node nearest `lkp` that NPC `id` could walk to
    // there: its speed times `seconds` is spent along the links. Each step
    // goes to the neighbour not yet visited whose direction from `lkp` lies
    // most along `velocity`, if any lies along it at all. The point is where
    // that runs out, on a link or at the last node. A first node behind
    // `lkp` costs twice its distance less (it is walked back past). Nothing
    // if no node is near.
    std::optional<formats::Vec3> directed_point(const sim::World& world, sim::EntityId id,
                                                const formats::Vec3& lkp, const formats::Vec3& velocity,
                                                float seconds) const;

    // A node to back away to (CAI_Pathfinder::FindBackAwayNode, 0x103008f0):
    // from the node nearest NPC `id`, a depth-first walk over the links, each
    // step to a node not yet visited, farther from `from` than the one it
    // comes from and nearer the NPC's place than `from`; the first at least
    // `distance` from `from` where `stands` holds. Nothing if none.
    std::optional<formats::Vec3> back_away_node(const sim::World& world, sim::EntityId id, const formats::Vec3& from,
                                                float distance,
                                                const std::function<bool(const formats::Vec3&)>& stands) const;

    // A node to see an enemy from (CAI_TacticalServices::FindLosNode,
    // 0x10302e50, as FindLos calls it, with no flank): searched outward from
    // the node nearest NPC `id`, nearest it first, over the links it takes.
    // The first but that one, not `locked`, more than `min` and less than
    // `max` from `threat`, where `shoots` (its weapon's line from there)
    // holds. Its index; nothing if none.
    std::optional<std::size_t> los_node(const sim::World& world, sim::EntityId id,
                                        const formats::Vec3& threat, float min, float max,
                                        const std::function<bool(std::size_t)>& locked,
                                        const std::function<bool(const formats::Vec3&)>& shoots) const;

    // Where a cop is made for the player's crime (CopGenerator, vampire.dll
    // 0x10310d70): outward over the links from the node nearest the player
    // at `feet`, the node nearest them first, the first at least 512 units
    // off that `eye` has no clear line to (mask 0x2804091) and where
    // `free` holds. Not searched past 8192 units, nor made at a climbing
    // node. The node; nothing if none.
    std::optional<formats::Vec3> unseen_node(const sim::World& world, sim::EntityId player, const formats::Vec3& feet,
                                             const formats::Vec3& eye,
                                             const std::function<bool(const formats::Vec3&)>& free) const;
    // A node between `nearest` and `reach` units across the floor from
    // `at`, any of them (TASK_GET_PATH_TO_RANDOM_NODE's, as OpenBL's cops
    // have it); nothing if none.
    std::optional<formats::Vec3> random_node(const formats::Vec3& at, float nearest, float reach,
                                             std::mt19937& rng) const;

    // A random way of at least `min` units for NPC `id`
    // (CAI_Pathfinder::FindShortRandomPath, 0x102ff3e0, as
    // TASK_GET_PATH_TO_RANDOM_NODE's SetRandomGoal asks it: `direction` the
    // NPC's facing). From the node nearest it, which must have links, each
    // step takes the neighbour of the last node (not visited, not the one
    // before, its link the NPC's to take) whose way back to where the step
    // starts (the NPC's place for the first) lies most along `direction`,
    // and `direction` becomes that way back: so from the first node on it
    // keeps on straight (a zero `direction` takes any at random, and stays
    // zero). A `locked` neighbour is taken, at random, only when there is
    // no other. It ends once its links add up to `min`, or after 20 steps,
    // or where there is nowhere on. The nodes to walk through; empty if
    // none.
    std::vector<formats::Vec3> short_random_path(const sim::World& world, sim::EntityId id, float min,
                                                 const formats::Vec3& direction,
                                                 const std::function<bool(std::size_t)>& locked,
                                                 std::mt19937& rng) const;

  private:
    // `spots`: not a node the walk to (or, `from_node`, from) comes into one of them by.
    std::optional<std::size_t> nearest(const sim::World& world, sim::EntityId id, const formats::Vec3& at,
                                       const std::vector<formats::Vec3>* not_these = nullptr,
                                       const std::vector<Avoid::Spot>* spots = nullptr, bool from_node = false) const;

    using Links = std::vector<std::vector<std::pair<std::size_t, float>>>; // Per node: neighbour, length.
    // The links NPC `id` takes: a runner's, or the graph's hull's.
    const Links& links_for(const sim::World& world, sim::EntityId id) const;

    std::vector<formats::Vec3> nodes_;
    std::vector<bool> climbs_; // A climbing node (type 4).
    std::vector<std::int32_t> zones_;
    Links links_;
    Links runner_links_; // In a human's graph.
    // Whether a prop solid as a box stands in the way of a hull along a
    // link (path), asked once for a hull's width and height: per node and
    // neighbour as links_, -1 not asked.
    mutable std::map<std::pair<float, float>, std::vector<std::vector<std::int8_t>>> boxed_;
    bool boxed(const sim::World& world, const sim::NpcHull& hull, std::size_t a, std::size_t k) const;
};

} // namespace openbl::game
