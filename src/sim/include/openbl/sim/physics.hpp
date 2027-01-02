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
    // its faces and edges, the farthest apart first (at most kMaxPoints);
    // then the corners left that stand more than kCornerGap from any taken
    // (a barrel's rim has 59), at most kMaxCorners in all.
    std::vector<formats::Vec3> points;
    formats::Vec3 mass_center{};       // Model space.
    formats::Vec3 extent{};            // The points' box, its size along the model's axes.
    float reach = 0;                   // How far its hull reaches from its mass centre.
    float mass = 1;                    // Kilograms: the .phy's, or the entity's "override_mass".
    std::string surface_prop;          // Its material (surfaceproperties.txt), the .phy's first solid's.
    float damping = 0, rot_damping = 0; // The .phy's: of its speed and its turning, each second.
    // What it breaks into (the .phy's "break" blocks: docs/scripting/physics.md#breaking).
    std::vector<formats::PhyBreak> breaks;
    static constexpr std::size_t kMaxPoints = 32, kMaxCorners = 64;
    static constexpr float kCornerGap = 1.0f;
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
        int vel = 400;           // "Scalar applied to thrown objects": nothing in the original reads it.
        float force = 500000;    // Newtons it holds with, and what a throw's speed comes from.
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
    // Stepped a frame at a time (the game's), as PhysFrame (vampire.dll
    // 0x1002ea90) steps the original's: a frame over a second steps none
    // ("Reset physics clock"), any other a tenth of a second at most, so
    // slow frames slow the physics rather than each owing more steps than
    // the last. Off, advance steps all it is given (the tests' long spans).
    void set_frame_limited(bool on) { frame_limited_ = on; }

    struct Body {
        Vec3 x{}, v{}, w{}; // Mass centre in the world; velocity; angular velocity (world, radians/s).
        Quat q{0, 0, 0, 1}; // The model's turn in the world.
        Vec3 com{};         // Mass centre, model space.
        float radius = 0;   // The farthest corner from the mass centre.
        float reach = 0;    // How far its hull reaches from it (radius or more).
        float mass = 1;
        Vec3 inv_inertia{}; // About the mass centre, along the model's axes.
        // Its material's (surfaceproperties.txt): friction and elasticity.
        float friction = 0.8f, elasticity = 0.25f;
        float damping = 0, rot_damping = 0; // The .phy's.
        // A func_pushable: what is parented to it (a vase) is part of it, so
        // it passes through its own family (this id's), and it is pushed
        // through its middle.
        EntityId family = 0xffffffffu;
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
        bool frozen = false; // Motion disabled (DisableMotion).
        // What it touched while it came to rest (characters, props, brush
        // entities): asleep, it wakes once one of them leaves its place, is
        // gone or no longer in the way (wake_unheld). `at`: this body's mass
        // centre from the other's origin, turned back by the other's turn; `high`: how
        // high a character's hull stood.
        struct Rest {
            EntityId on = 0;
            Vec3 at{};
            float high = 0;
        };
        std::vector<Rest> rests;
        int roused = 0;       // How often in a row it woke because another body it lay on had moved,
        std::uint64_t slept_tick = 0; // and the tick it last fell asleep at.
        bool on_edge = false; // An edge of something holds it, between its points (collide_edges).
        // The edges that cut into it where the map places it (their ends):
        // left be until they are out of it, as its buried points are.
        std::vector<std::pair<Vec3, Vec3>> edges_from_start;
        bool stepped = false; // Moved since it was made (one begun asleep has not).
        // Held by a constraint (phys_ballsocket, phys_constraint, ...), which
        // OpenBL does not build yet: kept as the map has it.
        bool held = false;
        bool began_buried = false; // Some corner began deep inside something (as the map places it).
        // A phys_thruster pushes it: hung from a constraint, its swing is
        // left to it (docs/scripting/physics.md#thrusters).
        bool thrust = false;
        // Debris (COLLISION_GROUP_DEBRIS: spawnflag 4, a broken prop's
        // gibs, SetDebris): the player, NPCs and other debris pass through it.
        bool debris = false;
        std::string surface;     // Its material (surfaceproperties.txt), for its impact sound.
        double last_impact = -1; // When it last struck something (its impact sound).
        // Who last let go of it, and until when that counts (the physics
        // attacker: what it strikes is heard as that one's doing).
        EntityId attacker = 0xffffffffu;
        double attacker_until = -1;
        // Who pushed it lately (the player walking into it, an NPC shoving
        // it), and when: what is pushed does not hurt its pusher.
        EntityId pushed_by = 0xffffffffu;
        double pushed_at = -1;
        // Thrown at someone by an NPC whose blow it carries
        // (game::Hengeyokai): that is what it does to a character, not its
        // impact damage.
        bool thrown = false;
        // OpenBL's (docs/scripting/loose_things.md): thrown or shoved by
        // `by`, it hurts whom it meets until `until` (world time), each once.
        struct Hurled {
            EntityId by = 0xffffffffu;
            double until = -1;
            bool shoved = false;
            std::vector<EntityId> met;    // Struck by it already.
            std::vector<EntityId> warned; // Told that it comes (Incoming).
        };
        Hurled hurled;
        float worn = 0; // The points of damage it has stopped as a shield.
        // For drawing between ticks (drawn_motion): its entity's motion as
        // the last tick that stepped it began and as that tick left it, and
        // that tick's number; `tick_start`, as the tick under way began.
        std::optional<Transform> tick_start, tick_from, tick_to;
        std::uint64_t tick = 0;
    };

    void clear() {
        bodies_.clear();
        overlapping_.clear();
        carry_.reset();
        hits_.clear();
        incoming_.clear();
        in_fight_ = false;
        carry_time_ = 0;
        moved_.clear();
        debris_.clear();
        tethers_dirty_ = true;
        links_.clear();
        ignores_.clear();
    }
    // The body of a prop removed (broken, faded out) goes with it.
    void remove(EntityId id);
    // Entity `on` is about to go: the bodies the map made asleep that lie on
    // it (nothing told what they touch) rest on it from now, so they fall.
    void note_riders(World& world, EntityId on);
    void set_debris(EntityId id, bool debris);
    // The same of an entity that has no body (a prop_dynamic's SetDebris).
    void set_debris_entity(EntityId id, bool debris) {
        if (debris) {
            debris_.insert(id);
        } else {
            debris_.erase(id);
        }
    }
    bool debris(EntityId id) const { return debris_.count(id) != 0; }
    bool any_debris() const { return !debris_.empty(); }
    // Its velocity at a point in the world (that of its mass centre, and
    // what its turning adds there); zero for no body.
    formats::Vec3 velocity_at(EntityId id, const formats::Vec3& at) const;
    // Sets it moving (it wakes): `v` its mass centre's velocity, `w` its
    // turning (radians a second, about the world's axes).
    void set_velocity(EntityId id, const Vec3& v, const Vec3& w);
    // `who` (the player, an NPC) pushes it now: it does not hurt them by
    // striking them while they do (TakeDamageFromCollision, 0x100a84a6).
    void note_pushed(World& world, EntityId id, EntityId who);
    // Body::thrown.
    void set_thrown(EntityId id, bool thrown);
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
    // Where body `id`'s entity is drawn, as its motion (Entity::motion's
    // terms; empty: at its map pose). *OpenBL's*: the bodies step 60 times a
    // second, so drawn where each tick leaves them they stand still on some
    // frames and jump on others at any other frame rate. A body the last
    // tick stepped is drawn between where that tick took it from and to, as
    // far as the time not yet stepped is into the next tick, turning about
    // its mass centre: a tick behind. (The original's client draws what
    // moves 0.1 s behind, between the server's updates: engine.dll's
    // cl_interp, "Interpolate object positions starting this many seconds
    // in past", 0.1.) One that tick did not step, or that
    // something else has moved since (a teleport, a load), is drawn where it
    // is. The game sees only where it is (traces, scripts, saves).
    std::optional<Transform> drawn_motion(const World& world, EntityId id) const;
    // A body moved in the last tick: where it is drawn changes each frame.
    bool drawn_between() const { return moved_tick_ != 0 && moved_tick_ == ticks_; }
    // NPCs shove the light props in their way (OpenBL's;
    // docs/scripting/physics.md#characters): each body under kShoveMass whose
    // box an NPC's hull overlaps is set moving away from it, at least at the
    // NPC's speed over `seconds`.
    void shove_by_npcs(World& world, double seconds);
    // A light body the player stands in is set moving away from `at` over the
    // ground, at least at 60 units a second.
    void shove_out(const World& world, EntityId id, const formats::Vec3& at, EntityId by);
    // A solid brush entity that moved from `before` to `now` (its motion)
    // carries the bodies it moved into, as Source's pushers push
    // (docs/scripting/physics.md#moving-brushes): each such body moved as
    // the brush moved, moving at that speed after.
    void push_by_brush(World& world, EntityId brush, std::size_t model, const Transform& before, const Transform& now,
                       double seconds);

    bool has(EntityId id) const { return bodies_.count(id) != 0; }
    const Body* body(EntityId id) const;
    // Whether an active constraint holds it.
    bool held_by_constraint(EntityId body) const;
    // The bodies of this mass or more.
    std::vector<EntityId> heavy(float mass) const {
        std::vector<EntityId> found;
        for (const auto& [id, b] : bodies_) {
            if (b.mass >= mass) {
                found.push_back(id);
            }
        }
        return found;
    }
    // How many are moving: awake, not frozen, and shown (a hidden prop is
    // not simulated until a script shows it).
    std::size_t awake(const World& world) const;
    void wake(EntityId id);
    void sleep(EntityId id);
    // A phys_thruster pushes this body from now on.
    void set_thrust(EntityId id);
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
    // Strength's force over a hundred times the mass, at most 40 under
    // 10 kg and 100 from there, on top of the player's own velocity.
    void throw_carried(World& world);
    const std::optional<Carry>& carried() const { return carry_; }

    // OpenBL's rules for loose things in a fight (loose_things.hpp,
    // docs/scripting/loose_things.md). Whether someone fights the player now,
    // as the game says.
    void set_in_fight(bool fight) { in_fight_ = fight; }
    bool in_fight() const { return in_fight_; }
    // Body `id` was thrown (or shoved) by `by`: whom it meets at speed is in
    // take_hits, for the game to hurt.
    void hurl(const World& world, EntityId id, EntityId by, bool shoved);
    // The player ran into it: shoved, if that is in a fight and it is no
    // heavier nor lighter than the rules have it. It moves as it did.
    void note_ran_into(const World& world, EntityId id, EntityId by);
    // A melee blow of `strength` along `dir` sends it forward.
    void shove_by_blow(const World& world, EntityId id, EntityId by, const formats::Vec3& dir, int strength);
    // A dead body thrown into it at `speed`: knocked along, as fast as a
    // blow's would have it at most; it hurts nobody by it and is nobody's doing.
    void knock_by_body(EntityId id, const formats::Vec3& dir, float speed);
    struct Hit {
        EntityId prop = 0, victim = 0, by = 0;
        float mass = 0, speed = 0; // Units a second, as it came.
        formats::Vec3 at{}, way{}; // Its middle; the way it went (unit).
        bool shoved = false;
        float crush = 0; // What the original's impact damage would have done.
    };
    std::vector<Hit> take_hits() { return std::exchange(hits_, {}); }
    // Something thrown is about to meet a character: told once of each.
    struct Incoming {
        EntityId prop = 0, victim = 0, by = 0;
        float speed = 0;
        formats::Vec3 at{};
    };
    std::vector<Incoming> take_incoming() { return std::exchange(incoming_, {}); }
    // What became of the carried thing in a fight, a line each, for the console.
    std::vector<std::string> take_carry_news() { return std::exchange(carry_news_, {}); }
    // What the player carries as a shield: none if it is too small, used up
    // or nobody fights them.
    enum class Shield { None, Half, Whole };
    Shield shield(const World& world) const;
    // It stopped `points` of damage from `from`: used up, it breaks or is
    // knocked from the hands (true).
    bool wear_shield(World& world, float points, const formats::Vec3& from);
    // A heavy blow from `from` knocks it from the hands.
    void knock_away(World& world, const formats::Vec3& from);
    // Whether `from` is on the side of the player the shield covers.
    bool shield_faces(const World& world, const formats::Vec3& from) const;
    // The player cannot run with what they carry (in a fight).
    bool slows_carrier() const;
    // phys_animlink (vampire.dll 0x1014f210: a shadow controller holding the
    // body's origin at a carrier's bone, turned as the bone is, at any
    // speed): body `id` held by its origin at `at` until unlinked, set again
    // each frame with the bone's place (Ming Xiao's throwing tentacles).
    // *OpenBL's:* only the place is held, not the turn; its spin dies away.
    // It wakes, and it is stepped while held. False if `id` has no body.
    bool link(EntityId id, const formats::Vec3& at);
    void unlink(EntityId id) { links_.erase(id); }
    bool linked(EntityId id) const { return links_.count(id) != 0; }
    // CBaseAnimating::StartIgnoringCollision (0x1008bb70) and its stop:
    // body `id` and character `who` pass through each other until `until`
    // (world time; infinity: until told otherwise).
    void ignore_collisions(EntityId id, EntityId who, double until);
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
    void check_constraints();
    // Tethers (OpenBL's): a body hanging from the world through two links or
    // more is kept no further from the world's point than the links above
    // it reach. Solved after the constraints and moving that body alone, they
    // hold a heavy load on a light link (la_dane_1's ten-ton cargo on its
    // hook under the crane), which the passes alone let sag: each moves the
    // light link nearly all the way.
    struct Tether {
        EntityId body = 0;
        Vec3 local{};                   // The point it hangs by, in its frame.
        Vec3 anchor{};                  // The world's point the links hang from.
        float length = 0;               // How far the links between reach.
        std::vector<std::size_t> links; // Those constraints (the force they bear).
    };
    std::vector<Tether> tethers_;
    bool tethers_dirty_ = true;
    void build_tethers();
    void solve_tethers();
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
    // The edges of what stands still that cut into it between its points.
    void collide_edges(World& world, EntityId id, Body& b, float h, std::int32_t mask, EntityId ignored,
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
    // Where body `b` is from entity `on`, to be told whether that left it;
    // none if `on` is in no body's way now (removed, hidden, dead).
    std::optional<Body::Rest> rest_on(World& world, const Body& b, EntityId on) const;
    // The bodies asleep whose support went (Body::rests) wake.
    void wake_unheld(World& world, std::uint64_t tick);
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
    // The anim links (link): each held body's origin's place.
    std::map<EntityId, formats::Vec3> links_;
    // ignore_collisions: the character each body passes through, and until when.
    struct Ignore {
        EntityId who = 0;
        double until = 0;
    };
    std::map<EntityId, Ignore> ignores_;
    double now_ = 0; // The world's time as the last advance ran (for ignores_).
    // The character body `id` passes through now, else kNoEntity.
    EntityId ignored_by(EntityId id) const;
    // The links pulling their bodies to their places, each substep.
    void pull_links(World& world, float h);
    bool frame_limited_ = false;
    double carry_time_ = 0; // Time not yet stepped.
    std::uint64_t ticks_ = 0;      // Ticks stepped (Body::tick's count).
    std::uint64_t moved_tick_ = 0; // The last that stepped a body.
    std::vector<EntityId> moved_;   // The bodies it stepped, in order (drawn_motion asks only them).
    std::set<EntityId> debris_; // The bodies that are debris, for World::trace.
    // Bodies that touched each other this tick (the lower id first), for impact damage.
    std::set<std::pair<EntityId, EntityId>> touched_;
    std::set<std::pair<EntityId, EntityId>> touched_characters_; // Body, character.
    // Body, and an entity it met that is no body nor a character: one with
    // a static physics object (a solid prop_dynamic, a func_breakable).
    std::set<std::pair<EntityId, EntityId>> touched_statics_;
    // Those touching at the end of the last tick: impact damage is for a
    // collision that begins, not for staying in touch (Ipion's collision
    // events are new contacts; staying is friction).
    std::set<std::pair<EntityId, EntityId>> touching_before_, touching_characters_before_, touching_statics_before_;
    std::map<EntityId, formats::Vec3> npc_places_; // Where each NPC was, for its speed.
    // The player and the NPCs standing (alive, shown) as a tick begins:
    // their hulls, for collide_characters.
    struct CharacterHull {
        EntityId id = 0;
        formats::Vec3 at{}, lo{}, hi{};
    };
    std::vector<CharacterHull> characters_;
    std::vector<Constraint> constraints_;
    std::vector<EntityId> broken_;
    // Impact damage after a tick: each pair that touched, the one struck
    // hurt by the other if that causes it (docs/scripting/physics.md#impact-damage).
    void impact_damage(World& world, const std::map<EntityId, std::pair<Vec3, Vec3>>& before);
    // Impact sounds after a tick (docs/scripting/physics.md#impact-sounds):
    // each body that struck something hard enough plays its material's.
    void impact_sounds(World& world, const std::vector<Contact>& contacts);
    struct NoiseSlot {
        EntityId who = 0;
        double until = 0;
        int loudness = 0;
    };
    std::vector<NoiseSlot> noise_slots_; // Who made a physics noise, until when, how loud.
    bool in_fight_ = false;
    std::vector<Hit> hits_;
    std::vector<Incoming> incoming_;
    std::vector<std::string> carry_news_;
    // What is thrown and lands hard hurts itself (a bottle, a weak crate).
    void hurled_landings(World& world, const std::vector<Contact>& contacts);
    void look_ahead(const World& world);
};

} // namespace openbl::sim
