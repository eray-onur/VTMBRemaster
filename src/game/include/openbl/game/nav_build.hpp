#pragma once

// A map's node graph made again from the map
// (docs/formats/ai_graphs.md#rebuilding): the nodes are the map's node
// entities, the links between them what each hull can walk. For maps a mod
// has changed: the shipped graph's links are kept where both their nodes
// stand as they did, so what the original's builder found stays.

#include "openbl/formats/ain.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace openbl::game {

// vampire.dll's hulls, in the graphs' order (its table at 0x1060a750, filled
// from 0x102d4440 on): HUMAN, HUMAN_PATHING, SMALL_CENTERED, WIDE_HUMAN,
// TINY, WIDE_SHORT, WIDE_TALL, TINY_CENTERED, LARGE, LARGE_CENTERED,
// TZIMISCE1, TZIMISCE2, WEREWOLF, TZIMISCERUNNER, GARGOYLE, MING_XIAO,
// MING_XIAO_PATHING, MING_XIAO_TENTACLE, HENGEYOKAI, RAT, MANBAT, SHERIFF.
inline constexpr std::size_t kNavHulls = 22;
const std::array<sim::NpcHull, kNavHulls>& nav_hulls();

// No shipped link is longer (Source's MAX_NODE_LINK_DIST is 720).
inline constexpr float kNavLinkReach = 800.0f;

// Whether a map entity of this class is a node of the graph: the
// info_node classes, but for info_node_shoot_at, info_node_link and
// info_node_kick_over. So it is in all 100 shipped graphs: their nodes are
// these entities, in the map's order, at their origins.
bool nav_node_class(std::string_view classname);

struct NavNode {
    std::size_t entity = 0;  // Its place in the map's list.
    formats::Vec3 origin{};
    float yaw = 0;           // Its "angles", the second.
    std::int32_t id = 0;     // Its "nodeid": the editor's number, not unique.
    bool climb = false;      // info_node_climb.
};
std::vector<NavNode> nav_nodes(const std::vector<formats::BspEntityPairs>& entities);
inline std::vector<NavNode> nav_nodes(const formats::BspFile& bsp) { return nav_nodes(bsp.entity_pairs); }
// Whether they are a graph's nodes, one for one in its order.
bool nav_nodes_are(const std::vector<NavNode>& nodes, const formats::AinGraph& graph);

// The map as links are tested against it: its walls, clip brushes and
// static props, and none of its entities (doors, breakables, prop entities,
// NPCs). So the shipped graphs fit best: with the brush entities or the prop
// entities in the way, links the original has are not found (measured,
// docs/formats/ai_graphs.md#rebuilding).
class NavBuildWorld {
  public:
    NavBuildWorld(const formats::BspFile& bsp, const vfs::GameFileSystem& files);
    ~NavBuildWorld();
    const sim::World& world() const { return *world_; }

  private:
    std::unique_ptr<formats::BspFile> bsp_;
    std::unique_ptr<sim::World> world_;
};

struct NavRebuild {
    formats::AinGraph graph;
    std::size_t nodes_kept = 0, nodes_new = 0, nodes_gone = 0;
    std::size_t links_kept = 0, links_made = 0, links_gone = 0;
    std::size_t links_closed = 0; // Kept nodes' links no hull walks any more, where the map changed.
    bool changed() const { return nodes_new || nodes_gone || links_made || links_gone || links_closed; }
};

// A place where what is solid in the map is not as it was when its graph
// was made (formats::BspFile::changed_boxes): lo, hi.
using NavChange = std::array<formats::Vec3, 2>;

// The graph of `nodes`. With `shipped`: a node of its at the same place
// with the same editor's number is that node, with all it had; links
// between two such are kept as they are, links to nodes that are gone go
// with them, and only a new node's links are looked for (a moved node is a
// new one). Without, or with `all`: every link is looked for.
//
// A link is looked for as the original's builder does (CAI_Node::InitLinks,
// vampire.dll 0x102fb4e0): from each node in turn to each of its neighbours
// (nav_neighbours) it has no link with yet, for each hull the graph is used
// with (`shipped`'s UsedHullBits; a human's alone without it), and made
// where the hull can walk straight from the node to the neighbour
// (NavGraph::clear, on `world`: OpenBL's own walk, not the original's move
// probe). Only walked links are made: no NPC takes one it could only jump
// (NavGraph), and the original's tests for jumping, climbing and flying are
// not rebuilt, so a climb node gets none.
//
// A new node's offsets are where each hull in use comes to rest under it;
// a node's mask has the neighbours it is linked to. Zones are counted again as the
// original's are: the nodes joined by links of any hull, numbered from 4 in
// the nodes' order, a node without links in zone 1.
//
// `changed` (OpenBL's): where the map's solid shape is another than the
// shipped graph was made for (a static prop a mod moved, removed or added).
// What goes through such a place is tried again, kept nodes' too: a kept
// link loses the hulls that no longer walk it, and goes if none is left
// (its jumps and climbs stay as they are); two kept nodes without a link
// are looked at as a new node's are.
NavRebuild rebuild_nav_graph(const sim::World& world, const std::vector<NavNode>& nodes,
                             const formats::AinGraph* shipped, bool all = false, std::span<const NavChange> changed = {});

// A node's offset for a hull: where the hull comes to rest under `origin`,
// from it, and a tenth (the shipped graphs': -8.87 for a node 9 units over
// its floor, the trace ending 1/32 short); a tenth alone where it finds no
// floor within 128 units.
float nav_hull_offset(const sim::World& world, const sim::NpcHull& hull, const formats::Vec3& origin);

// The graph of a map whose mods changed its nodes or what is solid in it
// (`bsp` as they have it, `map` its name), made from the one the files have
// for it; nothing where its nodes are that graph's already and no link
// through a changed place comes or goes. For the game as it loads a map
// (game::Session), which then gives it to the files in the other's place
// (GameFileSystem::set_derived).
std::optional<NavRebuild> follow_nav_nodes(const formats::BspFile& bsp, const vfs::GameFileSystem& files,
                                           std::string_view map);

// The nodes that node `self` may be linked to, one flag a node: the
// original's neighbours (CAI_Node::InitNeighbors, vampire.dll 0x102fac00;
// docs/formats/ai_graphs.md#rebuilding).
std::vector<std::uint8_t> nav_neighbours(const sim::World& world, const std::vector<formats::AinNode>& nodes,
                                         std::size_t self);

// The zones of a graph from its links, set in its nodes and its list (as
// rebuild_nav_graph counts them).
void count_nav_zones(formats::AinGraph& graph);

} // namespace openbl::game
