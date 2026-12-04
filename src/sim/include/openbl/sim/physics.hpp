#pragma once

// Props that move (docs/scripting/physics.md): prop_physics as rigid
// bodies, falling, tumbling and coming to rest against the world, the
// static props and each other, and asleep while they lie still. What the
// game and its data decide is the original's (asleep or awake, mass,
// materials, damping); the solver is OpenBL's (position-based dynamics, as
// the ragdolls': game::Ragdoll), the original's Ipion not being read.
//
// A body moves its entity by the entity's motion (Entity::motion), so it is
// drawn and traced where it lies like any moved entity.

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/phy.hpp"
#include "openbl/sim/transform.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::vfs {
class GameFileSystem;
}

namespace openbl::sim {

class World;
struct Trace;
using EntityId = std::uint32_t;

// What a body is made of, from its model's .phy.
struct PhysicsShape {
    // Collision points, model space: the hull's corners and the middles of
    // its faces and edges, the farthest apart first (at most kMaxPoints).
    std::vector<formats::Vec3> points;
    formats::Vec3 mass_center{};       // Model space.
    formats::Vec3 extent{};            // The points' box, its size along the model's axes.
    float mass = 1;                    // Kilograms: the .phy's, or the entity's "override_mass".
    std::string surface_prop;          // Its material (surfaceproperties.txt), the .phy's first solid's.
    float damping = 0, rot_damping = 0; // The .phy's: of its speed and its turning, each second.
    // What it breaks into (the .phy's "break" blocks: docs/scripting/physics.md#breaking).
    std::vector<formats::PhyBreak> breaks;
    static constexpr std::size_t kMaxPoints = 32;
    // Nothing if the model has no .phy (or one with no hull).
    static std::optional<PhysicsShape> load(const vfs::GameFileSystem& files, std::string_view model);
    // A brush model's (func_physbox, a brush phys_convert turns): from the
    // map's own collision lump, its solids and their "mass" and
    // "surfaceprop" (the compiler's, from the brushes' volume and material).
    static std::optional<PhysicsShape> from_brush(const formats::BspFile& bsp, std::size_t model);
    // From a .phy's solids and text.
    static std::optional<PhysicsShape> from_phy(const formats::PhyFile& phy);
};

// rules.txt's Physics_Hand (docs/scripting/physics.md#the-physics-hand), as
// vampire.dll reads it (0x101e6d1d): the hand's reach, and for each
// Strength (1 to 10; the file has 7) what it can lift, the force it holds
// with, the throw's scalar and how carrying slows the player. Whole
// numbers are read as such (Strength 2's mass "45.36" is 45).
struct PhysicsHandRules {
    int min_distance = 24;     // Hand_Min_Distance (the file: 0).
    int initial_distance = 80; // Hand_Initial_Distance: how far away something is grabbed (the file: 64).
    int hold_distance = 80;    // Hand_Hold_Distance: how much farther it is kept hold of (the file: 12).
    int damping = 500;         // Hand_Damping: the turning damped.
    struct Strength {
        int mass = 200;          // Kilograms it can lift.
        int vel = 400;           // The throw's scalar.
        float force = 500000;    // Newtons it holds with.
        int torque = 100;        // Unused.
        int glue_radius = 128;
        float encumbrance = 50;  // encumbranceMod: the mass over this divides the player's speed.
    };
    std::array<Strength, 10> strengths{}; // Strength_1 .. Strength_10.
    // The row for a Strength rating (clamped to 1 .. 10).
    const Strength& row(int strength) const;
    static PhysicsHandRules from_rules_txt(const formats::KvDocument& doc);
};

class PhysicsProps {
public:
    using Vec3 = std::array<float, 3>;
    using Quat = std::array<float, 4>; // x, y, z, w.

    static constexpr float kGravity = 800.0f;   // sv_gravity, which vphysics takes.
    // What a character's push moves (the player walking into a prop, an NPC
    // through one; OpenBL's): props up to this many kilograms give way.
    static constexpr float kShoveMass = 85.0f;
    static constexpr double kTick = 1.0 / 60.0; // A step of the simulation.
    static constexpr int kSubsteps = 4;

    struct Body {
        Vec3 x{}, v{}, w{}; // Mass centre in the world; velocity; angular velocity (world, radians/s).
        Quat q{0, 0, 0, 1}; // The model's turn in the world.
        Vec3 com{};         // Mass centre, model space.
        float radius = 0;   // The farthest corner from the mass centre.
        float mass = 1;
        Vec3 inv_inertia{}; // About the mass centre, along the model's axes.
        // Its material's (surfaceproperties.txt): friction and elasticity.
        float friction = 0.8f, elasticity = 0.25f;
        float damping = 0, rot_damping = 0; // The .phy's.
        std::vector<Vec3> points; // Relative to the mass centre, along the model's axes.
        std::vector<bool> buried; // Points that began inside something: not pushed out until they leave it.
        std::vector<Vec3> outside; // Where each point was last outside everything, in the world.
        std::vector<Vec3> touching; // The surface each point last touched (its normal), none if it left it.
        Vec3 x_prev{};
        Quat q_prev{0, 0, 0, 1};
        Transform map_pose; // The entity's pose in the map.
        float still = 0;    // Seconds it has hardly moved.
        std::vector<Vec3> anchor; // Its corners when it last stopped going anywhere.
        bool asleep = false;
        bool frozen = false; // Motion disabled (spawnflag 8, DisableMotion).
        // Held by a constraint (phys_ballsocket, phys_constraint, ...), which
        // OpenBL does not build yet: kept as the map has it.
        bool held = false;
        bool began_buried = false; // Some corner began deep inside something (as the map places it).
        // Debris (COLLISION_GROUP_DEBRIS: spawnflag 4, a broken prop's
        // gibs, SetDebris): the player, NPCs and other debris pass through it.
        bool debris = false;
    };

    void clear() { bodies_.clear(); overlapping_.clear(); carry_.reset(); carry_time_ = 0; debris_.clear(); }
    // The body of a prop removed (broken, faded out) goes with it.
    void remove(EntityId id);
    void set_debris(EntityId id, bool debris);
    bool debris(EntityId id) const { return debris_.count(id) != 0; }
    bool any_debris() const { return !debris_.empty(); }
    // Its velocity at a point in the world (that of its mass centre, and
    // what its turning adds there); zero for no body.
    formats::Vec3 velocity_at(EntityId id, const formats::Vec3& at) const;
    // Sets it moving (it wakes): `v` its mass centre's velocity, `w` its
    // turning (radians a second, about the world's axes).
    void set_velocity(EntityId id, const Vec3& v, const Vec3& w);
    // A body for prop `id`, where its entity is now. Asleep if its
    // spawnflag 1 says so, or if it rests on something already (as the
    // maps place them): woken by what happens to it.
    void add(World& world, EntityId id, const PhysicsShape& shape, bool held = false);
    // Once every body is added: pairs the map places overlapping (a tray in
    // its bracket) do not collide with each other (OpenBL's: pushed apart
    // they would fling each other, or jostle for ever).
    void pair_overlaps(const World& world);
    bool apart(EntityId a, EntityId b) const { return overlapping_.count({std::min(a, b), std::max(a, b)}) != 0; }
    // Steps every body awake by the fixed ticks `seconds` brings.
    void advance(World& world, double seconds);
    // NPCs shove the light props in their way (OpenBL's;
    // docs/scripting/physics.md#characters): each body under kShoveMass whose
    // box an NPC's hull overlaps is set moving away from it, at least at the
    // NPC's speed over `seconds`.
    void shove_by_npcs(World& world, double seconds);

    bool has(EntityId id) const { return bodies_.count(id) != 0; }
    const Body* body(EntityId id) const;
    // How many are moving: awake, not frozen, and shown (a hidden prop is
    // not simulated until a script shows it).
    std::size_t awake(const World& world) const;
    void wake(EntityId id);
    void sleep(EntityId id);
    void set_frozen(EntityId id, bool frozen);
    // An impulse (kilograms × units/s) at a point in the world: it wakes.
    void push(EntityId id, const formats::Vec3& at, const formats::Vec3& impulse);
    // Damage's push (CBaseEntity::VPhysicsTakeDamage, vampire.dll
    // 0x100a1580; docs/scripting/physics.md#damage): `points` x 100 x
    // phys_pushscale, against the surface a line from `from` meets the body
    // at, none if it meets something else first; meeting nothing, at the
    // middle away from `from` unless the damage is a bullet's or buckshot's.
    void push_by_damage(World& world, EntityId id, float points, int bits, const formats::Vec3& from,
                        EntityId attacker);
    // Collision point `i` of a body, in the world.
    static formats::Vec3 corner(const Body& b, std::size_t i);
    // A point given in the body's frame (about its mass centre), in the world.
    static formats::Vec3 point(const Body& b, const formats::Vec3& local);
    // The physics hand (docs/scripting/physics.md#the-physics-hand): what
    // the player carries, held at `distance` in front of the eyes by the
    // point it was grabbed at, with the force of their Strength.
    struct Carry {
        EntityId body = 0;
        Vec3 grip{};          // The point held, in the body's frame.
        float distance = 64;  // From the eyes.
        float force = 0;      // Newtons.
        float encumbrance = 1; // The player's speed is divided by this.
        int vel = 0;          // The throw's scalar.
        // The Masquerade's bookkeeping (vampire.dll 0x1014abe0): where it
        // was taken, its lowest, and whether lifting or dragging it was seen.
        Vec3 start{};
        float lowest = 0;
        int lift_level = 0, drag_level = 0, throw_level = 0;
        bool lifted = false, dragged = false;
    };
    // What the player could take hold of with use: a body not frozen,
    // within the hand's reach of the eyes, no heavier than their Strength's
    // mass. Why not, if not (for the tests): an empty string if it can.
    std::string why_not_grab(const World& world, EntityId id, const formats::Vec3& eye) const;
    // Takes hold of body `id` at world point `at` (where the use ray met it).
    bool grab(World& world, EntityId id, const formats::Vec3& at);
    void drop(World& world);
    // Thrown along the view (vampire.dll 0x1014dd50): at 18 times the
    // Strength's vel over a hundred times the mass, at most 40 under 10 kg
    // and 100 from there, on top of the player's own velocity.
    void throw_carried(World& world);
    const std::optional<Carry>& carried() const { return carry_; }
    // Moves a body to its entity's pose now (a save loaded, a teleport).
    void sync(const World& world, EntityId id);

    void save_state(formats::KvNode& out) const;
    void load_state(const World& world, const formats::KvNode* in);

    // Constraints (docs/scripting/physics.md#constraints): phys_ballsocket
    // holds a point of `a` to `b` (or to the world), phys_constraint welds
    // them, phys_hinge lets `a` turn about an axis through the point.
    enum class ConstraintKind { BallSocket, Fixed, Hinge };
    struct ConstraintSpec {
        ConstraintKind kind = ConstraintKind::BallSocket;
        EntityId entity = 0;           // The phys_* entity.
        EntityId a = 0;                // A body.
        EntityId b = 0xffffffffu;      // A body, or kWorld.
        formats::Vec3 origin{};        // The point held, in the world.
        formats::Vec3 axis{0, 0, 1};   // A hinge's axis, in the world (unit).
        float force_limit = 0;         // kg·units/s² it holds before it breaks; 0: never.
        float torque_limit = 0;        // The same for turning (kg·units²/s²).
        bool active = true;            // Inactive: made, but holding nothing until turned on.
        bool no_collide = false;       // The two pass through each other while it holds.
    };
    static constexpr EntityId kWorld = 0xffffffffu;
    // False if `a` has no body. Where the bodies are now is how it holds them.
    bool add_constraint(const ConstraintSpec& spec);
    // Gone (broken, killed): the bodies free, colliding again.
    void remove_constraint(EntityId entity);
    void set_constraint_active(EntityId entity, bool active);
    bool has_constraint(EntityId entity) const;
    // The constraints that broke since last asked (too much force).
    std::vector<EntityId> take_broken() { return std::exchange(broken_, {}); }

private:
    struct Constraint {
        ConstraintSpec spec;
        Vec3 local_a{}, local_b{}; // The point in each body's frame (b's: the world point for the world).
        Quat rel{0, 0, 0, 1};      // Fixed: b's turn in a's frame.
        Vec3 axis_a{}, axis_b{};   // A hinge's axis in each frame (b's: the world's for the world).
        bool added_apart = false;  // It made the pair pass through each other.
        float force = 0, torque = 0; // Corrections this tick, for breaking.
    };
    void solve_constraints(float h);
    bool held_by_constraint(EntityId body) const;
    void check_constraints();
    // A contact found in a substep, for the bounce after it.
    struct Contact {
        EntityId body = 0, other = 0; // `other`: kNoBody for the world.
        Vec3 at{}, n{};               // Where, and the way out of the surface for `body`.
        float closing = 0;            // How fast the point came at the surface before the substep.
        float elasticity = 0;         // The two materials'.
    };
    static constexpr EntityId kNoBody = 0xffffffffu;
    // Body `id`'s corners pushed out of what they entered this substep;
    // another body it struck shares the push (and is added to `woken` if
    // it slept).
    void collide(World& world, EntityId id, Body& b, float h, std::vector<EntityId>& woken,
                 std::vector<Contact>& contacts);
    // The bounce: each contact's point leaving its surface at the
    // elasticity times the speed it came at it.
    void bounce(const std::vector<Contact>& contacts, float h);
    // The friction and elasticity of what a trace hit.
    std::pair<float, float> surface_of(const World& world, const Trace& t) const;
    // The other way round: the corners of the bodies near `b` that its
    // moving has put inside it (an edge or a face of it come down on a
    // corner of theirs, as a box set on a smaller one); only those of
    // bodies asleep or frozen, an awake one's being its own to push out.
    void collide_others(World& world, EntityId id, Body& b, std::vector<EntityId>& woken,
                        std::vector<Contact>& contacts);
    void place_entity(World& world, EntityId id, const Body& b) const;
    // The other way round for characters: the points of the player's and
    // NPCs' hulls a body's moving put inside it (a car come down on the
    // player, whose box fits between its corners), the body pushed back off
    // them; the characters do not move.
    void collide_characters(World& world, EntityId id, Body& b, std::vector<Contact>& contacts);
    // The hand pulling the carried body towards the point in front of the
    // eyes, each substep; let go when it is held back too far.
    void hold(World& world, float h);
    // Letting go of what is carried while it moves fast: the momentum throw.
    void momentum_throw(World& world);
    void watch_carried(World& world);
    // A point clear of everything at corner `p` or on its way into the body.
    static std::optional<formats::Vec3> free_point(const World& world, EntityId id, const Body& b,
                                                   const formats::Vec3& p);
    // What a body's corners collide with: debris, all but other debris.
    static std::int32_t mask_of(const Body& b);

    std::map<EntityId, Body> bodies_;
    std::set<std::pair<EntityId, EntityId>> overlapping_;
    std::optional<Carry> carry_;
    double carry_time_ = 0; // Time not yet stepped.
    std::set<EntityId> debris_; // The bodies that are debris, for World::trace.
    // Bodies that touched each other this tick (the lower id first), for impact damage.
    std::set<std::pair<EntityId, EntityId>> touched_;
    std::set<std::pair<EntityId, EntityId>> touched_characters_; // Body, character.
    std::map<EntityId, formats::Vec3> npc_places_; // Where each NPC was, for its speed.
    std::vector<Constraint> constraints_;
    std::vector<EntityId> broken_;
    // Impact damage after a tick: each pair that touched, the one struck
    // hurt by the other if that causes it (docs/scripting/physics.md#impact-damage).
    void impact_damage(World& world, const std::map<EntityId, std::pair<Vec3, Vec3>>& before);
};

} // namespace openbl::sim
