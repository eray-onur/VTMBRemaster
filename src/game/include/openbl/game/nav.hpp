#pragma once

// NPCs finding their way (docs/formats/ai_graphs.md#pathfinding): the map's
// node graph (maps/graphs/<map>.ain), searched for a human-sized NPC.

#include "openbl/formats/ain.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <functional>
#include <optional>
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
    // between two nodes (by their places, in the order walked) and nodes it
    // could not reach as a way's first.
    struct Avoid {
        std::vector<std::pair<formats::Vec3, formats::Vec3>> links;
        std::vector<formats::Vec3> starts;
        bool empty() const { return links.empty() && starts.empty(); }
    };

    // A way from `from` to `to` for NPC `id`: the nodes to walk through,
    // then `to`. From the node nearest `from` that it can walk to in a
    // straight line, to the one nearest `to` likewise, along the links its
    // hull can take, less what `avoid` keeps
    // off; the shortest by A*. Empty if there is none.
    std::vector<formats::Vec3> path(const sim::World& world, sim::EntityId id, const formats::Vec3& from,
                                    const formats::Vec3& to, const Avoid* avoid = nullptr) const;

    // Whether NPC `id`'s hull (sim::npc_hull) can walk straight from `from` to `to`: not
    // stopped by brushes or props (NPCs and the player do not count), and
    // on a floor all the way that ends on the floor `to` stands on.
    static bool clear(const sim::World& world, sim::EntityId id, const formats::Vec3& from, const formats::Vec3& to);

    // The node nearest `at` that NPC `id` can walk to straight; nullopt if none.
    std::optional<formats::Vec3> nearest_node(const sim::World& world, sim::EntityId id, const formats::Vec3& at) const {
        const auto n = nearest(world, id, at);
        return n ? std::optional(nodes_[*n]) : std::nullopt;
    }
    std::size_t size() const { return nodes_.size(); }
    const std::vector<formats::Vec3>& nodes() const { return nodes_; }

    // Cover from an enemy whose eyes are at `eye` for NPC `id` at `from`
    // (TASK_FIND_COVER_FROM_ENEMY; *OpenBL's*: the original's cover search
    // was not read): of the eight nearest nodes within `reach` that `eye`
    // cannot see (48 units over them), the nearest it can walk to straight
    // or by a way. Nothing if none.
    std::optional<formats::Vec3> cover_node(const sim::World& world, sim::EntityId id, const formats::Vec3& from,
                                            const formats::Vec3& eye, float reach) const;

    // A node to back away to (CAI_Pathfinder::FindBackAwayNode, 0x103008f0):
    // from the node nearest NPC `id`, a depth-first walk over the links, each
    // step to a node not yet visited, farther from `from` than the one it
    // comes from and nearer the NPC's place than `from`; the first at least
    // `distance` from `from` where `stands` holds. Nothing if none.
    std::optional<formats::Vec3> back_away_node(const sim::World& world, sim::EntityId id, const formats::Vec3& from,
                                                float distance,
                                                const std::function<bool(const formats::Vec3&)>& stands) const;

private:
    std::optional<std::size_t> nearest(const sim::World& world, sim::EntityId id, const formats::Vec3& at,
                                       const std::vector<formats::Vec3>* not_these = nullptr) const;

    using Links = std::vector<std::vector<std::pair<std::size_t, float>>>; // Per node: neighbour, length.
    // The links NPC `id` takes: a runner's, or the graph's hull's.
    const Links& links_for(const sim::World& world, sim::EntityId id) const;

    std::vector<formats::Vec3> nodes_;
    Links links_;
    Links runner_links_; // In a human's graph.
};

} // namespace openbl::game
