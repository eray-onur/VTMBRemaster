#pragma once

// Swept-box traces against a map's collision: its brushes (through the BSP
// tree, the compiler's bevel planes included, as the original traces boxes)
// and its displacement surfaces. Brushes plus displacements reproduce the
// compiled world collision (docs/formats/maps.md#brush-collision).
// Brush entities (doors) are traced in their own model space; World combines
// them with their current transforms.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/transform.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace openbl::sim {

namespace contents {
constexpr std::int32_t Solid = 0x1;
constexpr std::int32_t Window = 0x2;
constexpr std::int32_t Grate = 0x8;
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
    // the world (map pose and motion). A rotated box is traced as the box
    // around it.
    Trace trace_moved(std::size_t model, const Transform& transform, const formats::Vec3& start,
                      const formats::Vec3& end, const formats::Vec3& mins, const formats::Vec3& maxs,
                      std::int32_t mask) const;

    // A solid convex piece that is not a brush (a static prop's collision
    // hull), by its points and triangles in world space: traces of model 0
    // with contents::Solid in their mask stop at it as at a brush (its
    // faces' planes, with the axial planes of its bounds as bevels).
    void add_hull(std::span<const formats::Vec3> points, std::span<const std::array<std::uint32_t, 3>> triangles);
    std::size_t hull_count() const { return hulls_.size(); }

    // Hull groups: the convex pieces of a model that moves (a prop entity's
    // collision hulls), in its own space. add_group_hull adds a piece to a
    // group (made as add_hull makes them); trace_group sweeps a box against
    // the group posed by `transform`, a rotated box as the box around it.
    std::size_t add_group();
    void add_group_hull(std::size_t group, std::span<const formats::Vec3> points,
                        std::span<const std::array<std::uint32_t, 3>> triangles);
    bool group_empty(std::size_t group) const { return groups_[group].empty(); }
    // The group's bounds in its own space.
    std::pair<formats::Vec3, formats::Vec3> group_bounds(std::size_t group) const;
    Trace trace_group(std::size_t group, const Transform& transform, const formats::Vec3& start,
                      const formats::Vec3& end, const formats::Vec3& mins, const formats::Vec3& maxs,
                      std::int32_t mask) const;

private:
    struct Sweep;
    void trace_node(Sweep& s, std::int32_t node) const;
    void trace_brush(Sweep& s, std::size_t brush) const;
    void trace_displacements(Sweep& s) const;

    struct Triangle {
        formats::Vec3 a, b, c;
    };
    struct Displacement {
        formats::Vec3 mins, maxs;
        std::vector<Triangle> triangles;
        std::int32_t texinfo = -1; // Its face's.
    };
    struct Hull {
        std::vector<std::pair<formats::Vec3, float>> planes; // Outward normal, distance.
        formats::Vec3 mins, maxs;
    };
    void trace_hull(Sweep& s, const Hull& hull) const;
    std::vector<Hull> hulls_;
    std::vector<std::vector<Hull>> groups_;
    static std::optional<Hull> make_hull(std::span<const formats::Vec3> points,
                                         std::span<const std::array<std::uint32_t, 3>> triangles);

    const formats::BspFile& bsp_;
    std::vector<Displacement> displacements_;
    mutable std::vector<std::uint32_t> brush_stamp_; // Each brush once per trace.
    mutable std::uint32_t stamp_ = 0;
};

} // namespace openbl::sim
