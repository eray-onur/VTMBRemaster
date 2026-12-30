#pragma once

// Ragdolls (docs/scripting/melee.md#ragdolls): a dead character's body falling
// limp, one rigid body per solid of its model's .phy (each a bone), held
// together at the joints and within the joints' limits, colliding with the
// world. Each solid's mass, damping, turn damping, material and shape are
// the .phy's, as the original's RagdollCreate takes them; the solving is
// position-based dynamics, OpenBL's, not the original's Ipion.

#include "openbl/formats/mdl.hpp"
#include "openbl/formats/phy.hpp"
#include "openbl/sim/world.hpp"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::game {

class Ragdoll {
public:
    // From the character's pose (every bone of `mdl` in the world, as the
    // renderer gives it), moving at `velocity`. Nothing if the .phy is not a
    // ragdoll's (fewer than two solids naming bones of the model).
    // `spin`: the whole of it turning about its root body, radians a second.
    static std::optional<Ragdoll> make(const formats::MdlFile& mdl, const formats::PhyFile& phy,
                                       const std::vector<formats::MdlMatrix>& pose, const formats::Vec3& velocity,
                                       const formats::Vec3& spin = {});
    // A map's prop_ragdoll as CRagdollProp's Spawn (vampire.dll 0x10154e40)
    // poses it before its physics takes it: every bone of `mdl` as its first
    // sequence has them at its first frame (SetupBones), placed by the
    // entity's origin and angles (the bind pose if it has no sequence).
    static std::vector<formats::MdlMatrix> placed_pose(const formats::MdlFile& mdl, const formats::Vec3& origin,
                                                       const formats::Vec3& angles);

    // Moves it on by `dt` seconds (gravity 800 units/s²), against the
    // world's brushes and props (`ignore`: the dead character itself). It
    // focuses the world's traces on itself meanwhile (World::focus_traces):
    // several stepped one after another cost less between the world's
    // begin_trace_focus and end_trace_focus, with no entity moved between.
    void step(sim::World& world, float dt, sim::EntityId ignore = sim::kNoEntity);
    // Every bone in the world: the solids' as they lie, the others carried
    // by their parents as they were posed.
    std::vector<formats::MdlMatrix> pose() const;
    // The root solid's bone (the pelvis), in the world.
    formats::Vec3 centre() const;
    // Lying still (it is no longer stepped).
    bool asleep() const { return asleep_; }
    // Struck (a shot through it: client.dll's CRagdollBulletEnumerator gives
    // the ragdoll's root body the impulse at the point struck, kg·units/s):
    // woken, moving and turning by it.
    void push(const formats::Vec3& at, const formats::Vec3& impulse);
    // Where the body of `bone` puts the bone's origin (the original's
    // GetPhysObjectForBone and the object's position); nothing if the bone
    // has no body of its own.
    std::optional<formats::Vec3> bone_origin(std::string_view bone) const;
    // Held by `bone`'s body with its origin at `at` until released, as a
    // phys_animlink holds it to a carrier's bone (the first Tzimisce
    // creation's hand): that body goes where it is held, the rest hangs
    // from it. Called each frame with the hand's place; false if the bone
    // has no body. *OpenBL's:* only its place is held, not its turn.
    bool hold(std::string_view bone, const formats::Vec3& at);
    void release() { held_.reset(); }
    bool held() const { return held_.has_value(); }
    // Every body set moving at `velocity`, not turning, and released (the
    // creation's throw: the ragdoll's velocity set as a whole).
    void launch(const formats::Vec3& velocity);

  private:
    using Vec3 = std::array<float, 3>;
    using Quat = std::array<float, 4>; // x, y, z, w.
    struct Body {
        std::int32_t bone = -1;
        Vec3 x{}, v{}, w{};  // Mass centre in the world, velocity, angular velocity.
        Quat q{0, 0, 0, 1};  // The bone's rotation in the world.
        Vec3 com{};          // Mass centre in the bone's space.
        float inv_mass = 1, inv_inertia = 1;
        float damping = 0, rot_damping = 0; // The solid's: of its speed and its turning, each second.
        std::string surface;               // Its material (surfaceproperties.txt).
        std::vector<Vec3> points; // Collision points, relative to the mass centre, in the bone's space.
        Vec3 x_prev{};
        Quat q_prev{0, 0, 0, 1};
    };
    struct Joint {
        std::size_t parent = 0, child = 0;
        Vec3 anchor{};        // The child bone's origin in the parent's mass-centre frame.
        Quat rest{0, 0, 0, 1}; // The child's rotation relative to the parent in the bind pose.
        std::array<std::array<float, 2>, 3> limits{}; // Radians, about the child's x, y, z.
        std::array<float, 3> friction{};              // Torque (kg·units²/s²) about each.
    };
    void solve_joint(const Joint& j);
    void collide(const sim::World& world, Body& b, sim::EntityId ignore);

    std::vector<Body> bodies_;
    std::vector<Joint> joints_;
    std::vector<formats::MdlBone> bones_;
    std::vector<std::int32_t> body_of_bone_;  // Per bone: its body, or -1.
    std::vector<formats::MdlMatrix> local_;   // Per bone without a body: relative to its parent as posed (or the root body's bone).
    std::vector<bool> above_;                 // Per bone: without a body, nor one above it.
    std::size_t root_ = 0;
    float still_ = 0; // Seconds every body has stayed within reach of its anchor.
    std::vector<Vec3> anchors_; // Where each body was when it last went anywhere.
    bool asleep_ = false;
    struct Held {
        std::size_t body = 0;
        Vec3 from{}, to{}; // The bone origin's place at the last step's end, and where it is now held.
    };
    std::optional<Held> held_;
    std::int32_t body_for(std::string_view bone) const;
};

// A ragdoll's .phy for a model that ships none (the rats and the cat;
// docs/scripting/animals.md#dead): a solid to each bone with hitboxes, of
// their size, and joints between each and the nearest above it. A bone
// without any (the rat's legs and tail) stays as `pose` has it, and counts
// for the shape of the one that carries it. Nothing for a model without
// hitboxes on two bones, or of more than one creature (rat_crowd).
std::optional<formats::PhyFile> hitbox_ragdoll(const formats::MdlFile& mdl,
                                               const std::vector<formats::MdlMatrix>& pose);
// The turn that lays one standing on its legs on its side, the way it is
// thrown (radians a second, about its length), with `velocity` made to lift
// it off its feet; none for one that does not stand.
formats::Vec3 topple_spin(const formats::MdlFile& mdl, const std::vector<formats::MdlMatrix>& pose,
                          formats::Vec3& velocity);

} // namespace openbl::game
