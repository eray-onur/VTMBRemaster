#pragma once

// What the cops (npc_VCop) do of the police's modes
// (docs/scripting/reactions.md#cops; sim::CopResponse keeps the modes), as
// vampire.dll's CNPC_VCop has it: all of them hate the player while they are
// wanted (0x10372b70) and no longer after; the first one after the player
// turns the suspecting ones on them (0x103705e0), the alert's start and its
// end calm them all (0x103706b0); those made for a crime come from out of the
// player's sight (0x10310c10), run to the scene, and once nobody is there
// leave the map again but for three who walk it (0x10371ee0).

#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/sim/world.hpp"

#include <functional>
#include <random>
#include <set>

namespace openbl::game {

class Police {
public:
    static constexpr int kPatrolling = 3; // Made cops that stay to walk the map.

    // A new map: its node graph (null: none, and its cops are made where
    // their maker stands).
    void reset(sim::World& world, const NavGraph* graph);
    // The cops, to `time` (the fight clock), after NpcCombat and
    // NpcReactions: who chases the player told to the response, its new cops
    // sent to the scene, the modes' changes and the idle ones' wandering.
    // `idle`: nothing else has the NPC (its owner Idle, at a place or on a
    // patrol).
    void update(sim::World& world, NpcActions& actions, NpcCombat& combat, NpcReactions& reactions, float time,
                std::mt19937& rng, const std::function<bool(sim::EntityId)>& idle);
    // Cop `id` is on its way out of the map.
    bool vanishing(sim::EntityId id) const { return vanishing_.contains(id); }

private:
    const NavGraph* graph_ = nullptr;
    bool heightened_ = false; // Whether the alert was on at the last update.
    std::set<sim::EntityId> vanishing_;
};

} // namespace openbl::game
