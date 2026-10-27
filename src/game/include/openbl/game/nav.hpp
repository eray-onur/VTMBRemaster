#pragma once

// NPCs finding their way (docs/formats/ai_graphs.md#pathfinding): the map's
// node graph (maps/graphs/<map>.ain), searched for a human-sized NPC.

#include "openbl/formats/ain.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <optional>
#include <string_view>
#include <vector>

namespace openbl::game {

class NavGraph {
public:
    // The map's graph; nothing if it has none or no nodes.
    static std::optional<NavGraph> load(const vfs::GameFileSystem& files, std::string_view map);
    explicit NavGraph(formats::AinGraph graph);

    // A way from `from` to `to` for NPC `id`: the nodes to walk through,
    // then `to`. From the node nearest `from` that it can walk to in a
    // straight line, to the one nearest `to` likewise, along the links its
    // hull (the graph's first, a human's) can take; the shortest by A*.
    // Empty if there is none.
    std::vector<formats::Vec3> path(const sim::World& world, sim::EntityId id, const formats::Vec3& from,
                                    const formats::Vec3& to) const;

    // Whether NPC `id`'s hull can go straight from `from` to `to` (not
    // stopped by brushes or props; NPCs and the player do not count).
    static bool clear(const sim::World& world, sim::EntityId id, const formats::Vec3& from, const formats::Vec3& to);

    std::size_t size() const { return nodes_.size(); }
    const std::vector<formats::Vec3>& nodes() const { return nodes_; }

private:
    std::optional<std::size_t> nearest(const sim::World& world, sim::EntityId id, const formats::Vec3& at) const;

    std::vector<formats::Vec3> nodes_;
    std::vector<std::vector<std::pair<std::size_t, float>>> links_; // Per node: neighbour, length.
};

} // namespace openbl::game
