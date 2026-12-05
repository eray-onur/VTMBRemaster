#pragma once

// Which of the game's systems has an NPC now, in the order vampire.dll's
// CAI_BaseNPCTroika::SelectSchedule (0x102af660) settles it: a script
// outranks everything alive; the conversation outranks fights and
// reactions for the NPC talked to; idle, a patrol comes before its
// interesting places, and those before the disposition's stances. See
// docs/ARCHITECTURE.md.

#include <cstdint>

namespace openbl::game {

enum class NpcOwner : std::uint8_t {
    Gone,
    Dead,
    Held,
    Scripted,
    Talking,
    Fighting,
    Reacting,
    Following, // Its follower boss's (game::Followers): before patrols and places.
    Patrolling,
    Visiting, // At an interesting place, or on its way to one.
    Idle
};

// What is true of an NPC now. gone: removed, hidden, or no character;
// held: fed on, grappled or under a power; scripted: a scripted_sequence
// has it; talking: the conversation is with it; reacting: it flees, looks
// into something, or plays a reaction.
struct NpcFacts {
    bool gone = false, dead = false, held = false, scripted = false, talking = false, fighting = false,
         reacting = false, following = false, patrolling = false, visiting = false;
};

// The first true fact in the enum's order; none: Idle.
constexpr NpcOwner npc_owner(const NpcFacts& f) {
    return f.gone         ? NpcOwner::Gone
           : f.dead       ? NpcOwner::Dead
           : f.held       ? NpcOwner::Held
           : f.scripted   ? NpcOwner::Scripted
           : f.talking    ? NpcOwner::Talking
           : f.fighting   ? NpcOwner::Fighting
           : f.reacting   ? NpcOwner::Reacting
           : f.following  ? NpcOwner::Following
           : f.patrolling ? NpcOwner::Patrolling
           : f.visiting   ? NpcOwner::Visiting
                          : NpcOwner::Idle;
}

} // namespace openbl::game
