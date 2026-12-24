#pragma once

// *OpenBL's:* what a boss throws (Zygaena's fish, Ming Xiao's pedestals)
// hurts whom it strikes. In the original only a prop flagged for it
// (spawnflag 2) does, which neither's are: they shove
// (docs/scripting/zygaena.md#openbls, docs/scripting/ming_xiao.md#her-throws).

#include "openbl/formats/bsp.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/world.hpp"

#include <span>

namespace openbl::game {

class ThrownObject {
public:
    // What one does: dice of bashing damage, soaked as any.
    static constexpr int kDice = 24;
    // Seconds it can.
    static constexpr double kFor = 3.0;

    // `object` just let go, moving; it can hurt while it goes `least` units
    // a second. One thrown before is done with.
    void start(sim::World& world, sim::EntityId object, float least);
    void stop(sim::World& world);
    bool flying() const { return object_ != sim::kNoEntity; }

    // Once a frame, the first of `foes` its box has met since the last, if
    // any (its index): then, or once slowed or timed out, it is done.
    int step(sim::World& world, std::span<const Foe> foes);
    // Where its middle was a step before the last.
    const formats::Vec3& from() const { return from_; }

    static sim::DiceDamage damage() { return {sim::DamageKind::Bashing, kDice, sim::damage_bits::Crush}; }

private:
    sim::EntityId object_ = sim::kNoEntity;
    double at_ = 0;
    float least_ = 0, speed_ = 0;
    formats::Vec3 was_{}, from_{};
};

} // namespace openbl::game
