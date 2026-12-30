#pragma once

// Particle cloth for hair, skirts and coats, as StudioRender.dll simulates it
// (docs/ANIMATION.md#cloth): the model's cloth pieces (formats::MdlCloth) in
// world space, stepped at 300 substeps a second by Verlet integration under
// the piece's own gravity, held by its two constraint groups, its triangles
// kept out of the model's capsules and spheres and the player's capsule. The
// first particles of a piece are attached: they follow the skeleton.

#include "openbl/formats/mdl.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace openbl::anim {

using Vec3 = std::array<float, 3>;

// StudioRender.dll's constants (0x2c001e50, 0x2c002a30, 0x2c0029c0); the
// struct exists so tests can change them.
struct ClothSettings {
    float gravity = 384.0f;            // Units/s² down (world -z), times the piece's gravity scale.
    float damping = 0.97f;             // Share of a substep's motion carried into the next (times dt over the last dt).
    float substep_rate = 300.0f;       // A frame of dt seconds takes ceil(dt × this) substeps,
    std::uint32_t max_substeps = 30;   // at most this many.
    std::uint32_t settle_passes = 15;  // Constraint and collision passes as a piece starts.
    float reset_gap = 0.25f;           // A frame longer than this starts the piece again from its skinned shape.
    // OpenBL's: the attached particles jumping farther than this in one frame
    // (a teleport) start the piece again rather than drag it across. 0: off.
    float teleport = 64.0f;
    // OpenBL's: substeps are always a whole 1/substep_rate second, the rest
    // of a frame carried into the next, as the original's are at 30 and 60
    // frames a second. False: the original's rule, a frame cut into
    // ceil(dt × substep_rate) equal substeps (shorter ones the faster it
    // draws, so its cloth stiffens and shakes at OpenBL's frame rates).
    // Frames of max_substeps substeps or more take the original's rule either way.
    bool whole_substeps = true;
};

// A capsule in world space. The model's own have id 0 and come first, in the
// model's order; others (the player's, id 1) are told apart by id. Each is
// swept from where it was last frame to where it is over the substeps.
struct ClothCapsule {
    Vec3 start{}, end{};
    float radius = 0.0f;
    std::int32_t id = 0;
};

// A sphere in world space, in the model's order.
struct ClothSphere {
    Vec3 centre{};
    float radius = 0.0f;
};

class ClothSimulation {
public:
    // `skinned`: every particle's position with the current skinning (the
    // authored shape), in world space. The cloth starts there and relaxes
    // settle_passes passes.
    ClothSimulation(const formats::MdlCloth& cloth, std::span<const Vec3> skinned, ClothSettings settings = {});

    // A frame of `dt` seconds (0: nothing moves). `skinned` gives every
    // particle's skinned position this frame: the attached ones move there
    // over the frame's substeps.
    void update(float dt, std::span<const Vec3> skinned, std::span<const ClothCapsule> capsules,
                std::span<const ClothSphere> spheres);

    // Starts again from `skinned`, as a new piece (the original drops a piece
    // that has not been drawn for three frames and makes it anew).
    void restart(std::span<const Vec3> skinned);

    const std::vector<Vec3>& positions() const { return positions_; }
    // Per-particle normals from the piece's edge triangles, as StudioRender.dll
    // makes them (0x2c002500): each is the cross product of its two edges,
    // added to its three corners, the sums normalised; zero for particles in
    // none. Its other triangles are for the collisions and cover half the cloth.
    std::vector<Vec3> normals() const;

    std::size_t particle_count() const { return positions_.size(); }

private:
    struct Constraint {
        std::uint16_t a = 0, b = 0;
        float weight_a = 0.0f, weight_b = 0.0f;
        float rest = 0.0f; // First group: the length; second group: its square.
    };
    struct Capsule {
        Vec3 start{}, end{}, axis{}; // axis: unit, start to end.
        float length = 0.0f, radius = 0.0f;
    };
    struct Sphere {
        Vec3 centre{};
        float radius = 0.0f;
    };

    // From `skinned`, then settle_passes passes against last frame's colliders.
    void start(std::span<const Vec3> skinned);
    void integrate(float h, float frac);
    void solve_primary();
    void solve_secondary();
    void collide(std::span<const Capsule> capsules, std::span<const Sphere> spheres);
    // The colliders `frac` of the way from last frame's (where known) to this frame's.
    void sweep(float frac, std::span<const ClothCapsule> capsules, std::span<const ClothSphere> spheres);

    float gravity_ = 0.0f; // settings.gravity × the piece's scale.
    std::uint32_t attached_ = 0;
    std::vector<Constraint> primary_, secondary_;
    std::vector<std::array<std::uint16_t, 3>> triangles_; // For the collisions.
    // For the normals: the first edge's ends, the second's, then the corners.
    std::vector<std::array<std::uint16_t, 7>> edge_triangles_;
    ClothSettings settings_;
    std::vector<Vec3> positions_;
    std::vector<Vec3> previous_;
    // The attached particles' skinned positions at the last frame's end and this frame's.
    std::vector<Vec3> attached_from_, attached_to_;
    float last_substep_ = 1.0f; // Seconds; 1 as a piece starts, as the original's.
    float pending_ = 0.0f;      // Time not yet simulated.
    float span_ = 0.0f;         // Seconds since attached_from_ was skinned (since the last substep).
    // Last frame's colliders, and which of this frame's each was (-1: new).
    std::vector<ClothCapsule> last_capsules_;
    std::vector<ClothSphere> last_spheres_;
    std::uint32_t last_model_capsules_ = 0;
    bool have_last_ = false;
    std::vector<std::int32_t> capsule_from_;
    bool spheres_from_ = false;
    std::vector<Capsule> swept_capsules_;
    std::vector<Sphere> swept_spheres_;
};

} // namespace openbl::anim
