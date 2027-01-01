#pragma once

// Swept-box traces against a map's collision: its brushes (through the BSP
// tree, the compiler's bevel planes included, as the original traces boxes)
// and its displacement surfaces. Brushes plus displacements reproduce the
// compiled world collision (docs/formats/maps.md#brush-collision).
// Brush entities (doors) are traced in their own model space; World combines
// them with their current transforms.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/transform.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace openbl::sim {

namespace contents {
constexpr std::int32_t Solid = 0x1;
constexpr std::int32_t Window = 0x2;
constexpr std::int32_t Grate = 0x8;
// Source's CONTENTS_OPAQUE: the use search's masks keep it. (No shipped
// map has a brush with it and none of Use's other bits: 8 in all have it.)
constexpr std::int32_t Opaque = 0x80;
constexpr std::int32_t Water = 0x20; // Water brushes (not solid: for what is in them).
constexpr std::int32_t Ladder = 0x20000000; // Ladder brushes (solid as grates or windows besides).
constexpr std::int32_t Moveable = 0x4000;
constexpr std::int32_t PlayerClip = 0x10000;
constexpr std::int32_t MonsterClip = 0x20000;
// NPCs standing in the way (World::trace sweeps against their hulls).
constexpr std::int32_t Monster = 0x2000000;
// What stops the player (Source's MASK_PLAYERSOLID).
constexpr std::int32_t PlayerSolid = Solid | Window | Grate | Moveable | PlayerClip | Monster;
// Not contents: a mask with it leaves out the props, static and entities,
// for the map's brushes alone (a physics prop's corner begun inside one).
constexpr std::int32_t SkipProps = 0x40000000;
// Debris props (Source's COLLISION_GROUP_DEBRIS: spawnflag 4, a broken
// prop's gibs): a mask without it passes through them, as the player, NPCs
// and other debris do; no map brush has it.
constexpr std::int32_t Debris = 0x4000000;
// What the player's use search traces stop at (vampire.dll's 0x600408b:
// Source's MASK_SOLID and debris; not the player clips).
constexpr std::int32_t Use = Solid | Window | Grate | Opaque | Moveable | Monster | Debris;
// What a shot stops at (Source's MASK_SHOT, 0x46004003, as OpenBL's traces
// have it: its hitbox bit is the callers' own pass over the hitboxes).
constexpr std::int32_t Shot = Solid | Window | Moveable | Monster | Debris;
// Not contents: a mask with it stops at the light props an NPC's moves pass
// through (it shoves them aside), when it is an NPC's: what it shoots
// (World::trace).
constexpr std::int32_t LightProps = 0x200000;
// Not contents: a mask with it leaves out the static props that cast no
// shadow (their flag 0x10, Source's STATIC_PROP_NO_SHADOW), as the
// engine's light at a point traces (engine.dll 0x200a55d0).
constexpr std::int32_t SkipShadowless = static_cast<std::int32_t>(0x80000000u);
// Not contents: a mask with it leaves out the static props that are solid
// as a box (their lump's solid 2, or 6 with no collision model), as the
// original's traces without CONTENTS_MONSTER do: its box for a SOLID_BBOX
// collideable is a brush of those contents (engine.dll's CM_InitBoxHull,
// 0x2002f943), so the mask a map's node graph is built with
// (MASK_NPCWORLDSTATIC, 0x2000b) passes through such a prop, and what an
// NPC or the player moves with does not. (No brush of the game's maps has
// this bit, Quake 2's CONTENTS_CURRENT_UP.)
constexpr std::int32_t SkipBoxProps = 0x400000;
// Every brush, whatever its contents (trigger volumes).
constexpr std::int32_t Any = -1;
} // namespace contents

struct Trace {
    float fraction = 1.0f;     // How far along start -> end the box got.
    formats::Vec3 end{};       // Where it stopped.
    formats::Vec3 normal{};    // The surface it hit (fraction < 1).
    bool start_solid = false;  // The box started inside something.
    bool all_solid = false;    // It never left it.
    std::int32_t contents = 0; // Of what it hit.
    std::int32_t entity = -1;  // Map entity index of a brush entity it hit; -1: the world.
    // The surface it hit: the texinfo of the brush side or displacement
    // (its material), -1 if none (a prop's hull, an NPC).
    std::int32_t texinfo = -1;
};

class Collision {
public:
    explicit Collision(const formats::BspFile& bsp);

    // Sweeps the box [mins, maxs] (relative to the moving point) from start to
    // end through brush model `model` (0: the world, with its displacements),
    // in that model's own space, against brushes whose contents meet `mask`.
    Trace trace(std::size_t model, const formats::Vec3& start, const formats::Vec3& end, const formats::Vec3& mins,
                const formats::Vec3& maxs, std::int32_t mask) const;
    // The same through a moved model: `transform` takes its model space to
    // the world (map pose and motion). The box stays upright however the
    // model is turned.
    Trace trace_moved(std::size_t model, const Transform& transform, const formats::Vec3& start,
                      const formats::Vec3& end, const formats::Vec3& mins, const formats::Vec3& maxs,
                      std::int32_t mask) const;

    // A solid convex piece that is not a brush (a static prop's collision
    // hull), by its points and triangles in world space: traces of model 0
    // with contents::Solid in their mask stop at it as at a brush (its
    // faces' planes, with the axial planes of its bounds as bevels).
    // `shadow` false: one that casts no shadow (contents::SkipShadowless).
    // `box`: a prop solid as a box (contents::SkipBoxProps).
    void add_hull(std::span<const formats::Vec3> points, std::span<const std::array<std::uint32_t, 3>> triangles,
                  bool shadow = true, bool box = false);
    std::size_t hull_count() const { return hulls_.size(); }

    // Hull groups: the convex pieces of a model that moves (a prop entity's
    // collision hulls), in its own space. add_group_hull adds a piece to a
    // group (made as add_hull makes them); trace_group sweeps a box against
    // the group posed by `transform`, the box upright however it is turned.
    std::size_t add_group();
    void add_group_hull(std::size_t group, std::span<const formats::Vec3> points,
                        std::span<const std::array<std::uint32_t, 3>> triangles);
    bool group_empty(std::size_t group) const { return groups_[group].empty(); }
    // Empties a group, to be filled again (a prop whose model changed).
    void clear_group(std::size_t group);
    // The group's bounds in its own space, and how far from its origin it
    // reaches however it is turned.
    std::pair<formats::Vec3, formats::Vec3> group_bounds(std::size_t group) const { return group_bounds_[group]; }
    float group_reach(std::size_t group) const { return group_reach_[group]; }
    Trace trace_group(std::size_t group, const Transform& transform, const formats::Vec3& start,
                      const formats::Vec3& end, const formats::Vec3& mins, const formats::Vec3& maxs,
                      std::int32_t mask) const;

    // Until unfocus, traces of model 0 test only the world's brushes,
    // displacement chunks and static hulls that meet the box [lo, hi],
    // found once here (World::focus_traces): they must stay inside it.
    void focus(const formats::Vec3& lo, const formats::Vec3& hi) const;
    void unfocus() const { focus_.active = false; }
    // Displacements in the focus: surfaces a box test does not find
    // something starting in (a box overlapping one is let out of it).
    bool focus_has_displacements() const { return focus_.active && !focus_.chunks.empty(); }

    // The edges of what is solid, for bodies that meet them between their own
    // points (PhysicsProps::collide_edges): a step's nose under a rifle. Each
    // piece's are worked out once. Those of the focus (the world's, in the
    // box [lo, hi]), a brush model's or a hull group's in its own space.
    struct Edge {
        formats::Vec3 a, b;
        formats::Vec3 n1{}, n2{};  // The two faces that meet at it, outwards.
        std::int32_t texinfo = -1; // Of a face beside it.
    };
    void focus_edges(const formats::Vec3& lo, const formats::Vec3& hi, std::int32_t mask, std::vector<Edge>& out) const;
    void model_edges(std::size_t model, std::int32_t mask, std::vector<Edge>& out) const;
    void group_edges(std::size_t group, std::vector<Edge>& out) const;
    // How an edge cuts into the group's hulls, all in the group's space,
    // `a0`-`b0` being where it was a step before: its way out of the hull
    // (`normal`), how deep the deepest of it lies along that way, and where
    // (`at`). Out by the face it came in through; begun inside, by the
    // nearest. Only such as takes the hull off the edge's own two faces, not
    // into what they bound; with no such face, halfway between the two.
    // Empty: it cuts none.
    struct Cut {
        formats::Vec3 at{}, normal{};
        float depth = 0;
    };
    std::optional<Cut> cut_group(std::size_t group, const Edge& edge, const formats::Vec3& a0,
                                 const formats::Vec3& b0) const;

private:
    struct Sweep;
    // trace, for a box that is turned in the model's space: `axes` its own
    // three axes there and `half` its half sizes, [mins, maxs] the box about
    // it. Null: a box square to the model.
    Trace trace_turned(std::size_t model, const formats::Vec3& start, const formats::Vec3& end,
                       const formats::Vec3& mins, const formats::Vec3& maxs, std::int32_t mask,
                       const formats::Vec3* axes, const formats::Vec3& half) const;
    void trace_node(Sweep& s, std::int32_t node) const;
    void trace_brush(Sweep& s, std::size_t brush) const;
    void trace_displacements(Sweep& s) const;
    // The column of the grid (kCell units, x and y) a coordinate is in, and
    // a column's key.
    static std::int64_t cell_of(float v);
    static std::int64_t cell_key(std::int64_t x, std::int64_t y) { return (x << 32) ^ (y & 0xffffffff); }

    struct Triangle {
        formats::Vec3 a, b, c;
    };
    struct Displacement {
        formats::Vec3 mins, maxs;
        std::vector<Triangle> triangles;
        // Each triangle's plane: its unit normal (by the winding a, b, c)
        // and distance; none (a zero normal) for a sliver.
        std::vector<std::pair<formats::Vec3, float>> planes;
        std::int32_t texinfo = -1; // Its face's.
        // Runs of kChunk triangles (neighbours on the grid) and their boxes:
        // a trace tests the few runs its box meets, not all 512 triangles.
        struct Chunk {
            formats::Vec3 mins, maxs;
            std::uint32_t first = 0, count = 0;
        };
        std::vector<Chunk> chunks;
    };
    static constexpr std::uint32_t kChunk = 8;
    void trace_chunk(Sweep& s, const Displacement& d, const Displacement::Chunk& c) const;
    // The displacements' chunks by the grid's columns, as the hulls are: a
    // trace tests the chunks of the columns its box meets.
    struct ChunkRef {
        std::uint32_t displacement = 0, chunk = 0;
    };
    std::vector<ChunkRef> chunk_refs_;
    std::unordered_map<std::int64_t, std::vector<std::uint32_t>> chunk_cells_;
    mutable std::vector<std::uint32_t> chunk_stamp_; // Each chunk once per trace.
    // Each brush's bounds (by its axial sides, which every compiled brush
    // has) and contents, side by side: a trace skips the brushes of its
    // leaves that its box does not meet without reading their sides.
    // Its sides too (in sides_), so a trace reads a brush in one place; a
    // brush whose sides run past the map's is passed over, as the sides'
    // loop always left it.
    struct BrushBox {
        formats::Vec3 lo, hi;
        std::int32_t contents = 0;
        std::uint32_t first_side = 0, num_sides = 0;
        bool broken = false;
    };
    std::vector<BrushBox> brush_boxes_;
    // The brushes' sides with their planes beside them, as the map orders
    // the sides; and the world's tree, each node with its plane. Read on
    // every trace: one place each rather than a side and then its plane.
    struct Side {
        formats::Vec3 normal;
        float dist = 0;
        std::int32_t texinfo = -1;
    };
    std::vector<Side> sides_;
    struct Node {
        formats::Vec3 normal;
        float dist = 0;
        std::array<std::int32_t, 2> children{};
    };
    std::vector<Node> nodes_;
    struct Hull {
        std::vector<std::pair<formats::Vec3, float>> planes; // Outward normal, distance.
        std::vector<formats::Vec3> points; // Its corners.
        formats::Vec3 mins, maxs;
        bool shadow = true;
        bool box = false;
        mutable std::optional<std::vector<Edge>> edges; // Worked out when asked.
    };
    static const std::vector<Edge>& edges_of(const Hull& hull);
    const std::vector<Edge>& edges_of_brush(std::uint32_t brush) const;
    mutable std::unordered_map<std::uint32_t, std::vector<Edge>> brush_edges_;
    // The brushes of each brush model asked for (model_edges).
    mutable std::unordered_map<std::size_t, std::vector<std::uint32_t>> model_brushes_;
    void trace_hull(Sweep& s, const Hull& hull) const;
    std::vector<Hull> hulls_;
    // The static props' hulls by a grid of kCell-unit columns (x, y): a
    // trace tests those of the columns its box meets. Built once, on the
    // first trace after hulls were added.
    static constexpr float kCell = 256.0f;
    mutable std::unordered_map<std::int64_t, std::vector<std::uint32_t>> hull_cells_;
    mutable std::size_t hull_cells_built_ = 0; // How many hulls the grid holds.
    mutable std::vector<std::uint32_t> hull_stamp_; // Each hull once per trace.
    void build_hull_cells() const;
    std::vector<std::vector<Hull>> groups_;
    std::vector<std::pair<formats::Vec3, formats::Vec3>> group_bounds_;
    std::vector<float> group_reach_;
    static std::optional<Hull> make_hull(std::span<const formats::Vec3> points,
                                         std::span<const std::array<std::uint32_t, 3>> triangles);

    const formats::BspFile& bsp_;
    std::vector<Displacement> displacements_;
    mutable std::vector<std::uint32_t> brush_stamp_; // Each brush once per trace.
    mutable std::uint32_t stamp_ = 0;
    void next_stamp() const;
    struct Focus {
        bool active = false;
        std::vector<std::uint32_t> brushes, chunks, hulls;
    };
    mutable Focus focus_;
    void gather_node(std::int32_t node, const formats::Vec3& lo, const formats::Vec3& hi) const;
};

} // namespace openbl::sim
