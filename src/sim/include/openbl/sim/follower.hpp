#pragma once

// Followers (docs/scripting/followers.md): an NPC with a boss keeps near
// it while nothing else has it. The boss and the distances are the NPC's
// (CAI_BaseNPCTroika's follower_boss and follower_type, and the inputs
// SetFollowerBoss and SetFollowerType); game::Followers walks it.

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/script_host.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace openbl::sim {

class World;

// One of rules.txt's Npc_Follower_Info: within `backaway` of its boss a
// follower backs away, beyond `walk_to` it walks to it, beyond `run_to` it
// runs.
struct FollowerType {
    std::string name;
    float backaway = 64.0f, walk_to = 100.0f, run_to = 150.0f;
};

struct FollowerRules {
    std::vector<FollowerType> types; // In the file's order; the first is the default.
    // The type of that name, without case (LoadFollowerInfo, 0x102c4680),
    // else the first (`known` false: the original warns); walk_to at least
    // backaway + 10 and run_to at least walk_to + 10
    // (FOLLOWER_DISTANCE_OVERLAP), as it forces them.
    FollowerType find(std::string_view name, bool* known = nullptr) const;
    static FollowerRules from_rules_txt(const formats::KvDocument& doc);
};
inline constexpr float kFollowerOverlap = 10.0f; // FOLLOWER_DISTANCE_OVERLAP.

// Whom a boss's name names, for NPC `self` (ResolveFollowerBoss,
// 0x102c44e0), without case: "!player", "!friend" and "!nearestfriend"
// the player, "Player" the player too (the original prints an error),
// "!self" and "!target1" itself, "!enemy" its enemy (OpenBL: no one, as
// the sim keeps no NPC's enemy); any other name the first entity of that
// name, else itself. Itself or no one leaves it without a boss: kNoEntity
// (so "" and "0" disband).
EntityId resolve_follower_boss(const World& world, EntityId self, std::string_view name);

} // namespace openbl::sim
