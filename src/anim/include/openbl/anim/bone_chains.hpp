#pragma once

// Bone chains, client.dll's "physics chains" (docs/ANIMATION.md#bone-chains):
// the bones of a model's bone chain table (formats::MdlBoneChain) dangle in
// the world as the model moves: hair, ears, breasts, coat tails, tentacles.
// Each link is a bone whose tip is a point moved by Verlet integration under
// the chain's gravity; each substep turns the bone toward its point, by no
// more than the chain's largest angle, and springs it back toward where its
// parent holds it. Run after the skeleton is posed (SetupBones, client.dll
// 0x1009022c), on the posed bones.

#include "openbl/formats/mdl.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace openbl::anim {

// client.dll's console variables' defaults; the struct exists so tests can
// change them. (bc_override and its bc_maxangle, bc_spring, bc_damp and
// bc_gravity, which replace every chain's own parameters, are left out, as
// is "money", which scales the bone of a chain of one link by 1.)
struct BoneChainSettings {
    float fade = 0.2f;  // bc_fade: seconds a chain takes to blend in over the animation, or out of it.
    bool ground = true; // bc_ground: links with a hitbox kept above the ground.
};

// One chain: client.dll 0x100ac0f0 makes it, 0x100ac880 updates it.
class BoneChain {
public:
    // Without links (and so never moved) if its first bone has no parent.
    BoneChain(const formats::MdlFile& mdl, const formats::MdlBoneChain& chain);

    // To be settled at the next update (0x100ac780), as made, and when its
    // entity jumps or turns sharply; from its bones' rest (OpenBL's: the
    // original settles from where its links' tips were, so a chain jumped
    // 50 units first leans back toward where it was, by up to its largest
    // angle, and takes a second to recover).
    void reset() {
        settle_ = true;
        restart_ = true;
    }

    // `world`: every bone in the world, posed; the chain's bones are turned
    // in it. `time` in seconds; `enabled` false fades the chain out, back to
    // the animation; `ground`: the height the links with a hitbox stay above
    // (each by its hitbox's reach).
    void update(float time, bool enabled, std::span<formats::MdlMatrix> world, float ground,
                const BoneChainSettings& settings = {});

    std::int32_t first_bone() const { return first_; }
    // Its bones, from the first.
    const std::vector<std::int32_t>& bones() const { return bones_; }

private:
    using Vec3 = std::array<float, 3>;
    struct Link {
        std::int32_t bone = 0, parent = 0;
        float radius = -32000.0f;   // How far below its tip it reaches (its hitbox); far below without one.
        formats::MdlMatrix bind{};  // Its place on its parent in the bind pose.
        Vec3 axis{};                // Toward its tip, in its own space (unit),
        float length = 0.0f;        // and how far.
        Vec3 point{}, last{};       // Its tip in the world, now and a substep ago.
    };
    void restart(std::span<const formats::MdlMatrix> world);                 // 0x100ad130
    void step(float dt, float ground);                                       // 0x100ad1c0
    void solve(float dt, std::span<formats::MdlMatrix> world, float ground); // 0x100ad2c0

    std::int32_t first_ = 0;
    std::int32_t root_ = -1; // The first bone's parent, which the chain hangs from.
    float max_angle_ = 0.0f; // Radians.
    float spring_ = 1.0f;    // The share of a link's swing kept a second: 10^-spring.
    float damping_ = 0.0f;
    float gravity_ = 0.0f;
    std::vector<Link> links_;
    std::vector<std::int32_t> bones_; // Each link's.
    float last_time_ = -1.0f; // Below 0: never updated.
    float last_dt_ = 0.0f;    // The last substep's length; 0 after a restart.
    float fade_ = 0.0f;       // How much it holds the bones over the animation, 0 to 1.
    // Where its root was at the last update; the substeps move it from there.
    std::array<float, 4> root_turn_{0, 0, 0, 1};
    Vec3 root_at_{};
    bool settle_ = true;
    bool restart_ = false; // Settle from the bones' rest, not from the tips.
};

// A model's bone chains, in the order of its table.
class BoneChains {
public:
    explicit BoneChains(const formats::MdlFile& mdl);

    bool empty() const { return chains_.empty(); }
    std::size_t size() const { return chains_.size(); }
    const BoneChain& operator[](std::size_t i) const { return chains_[i]; }

    void reset();

    // `bones`: every bone in the model's space, posed; the chains' bones are
    // turned in it. `to_world`: the model's place in the world, where gravity
    // pulls down. Bit i of `disabled` turns chain i off
    // (m_nPhysicsChainDisableMask). `ground`: the height of its entity's feet.
    void update(float time, std::uint32_t disabled, std::span<formats::MdlMatrix> bones,
                const formats::MdlMatrix& to_world, float ground, const BoneChainSettings& settings = {});

    // The first chain starting at `bone` (vampire.dll's LookupPhysicsChain,
    // 0x100979a0), or -1.
    std::int32_t find(std::int32_t bone) const;

private:
    std::vector<BoneChain> chains_;
    std::vector<formats::MdlMatrix> world_; // Scratch, kept between updates.
};

// Animation events that turn the chain starting at the bone their options
// name off or on again (vampire.dll's HandleAnimEvent; only Ming Xiao's
// tentacle attacks and regrowth gestures use them).
constexpr std::int32_t kEventPhysicsChainOff = 2070;
constexpr std::int32_t kEventPhysicsChainOn = 2071;

} // namespace openbl::anim
