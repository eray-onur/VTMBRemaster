#pragma once

// What NPCs say on their own (docs/scripting/voices.md): idle lines and
// floats as the troika's GatherConditions and ShouldPlayIdleSound have
// them, at their think's rate; and the barks their fights and frights give
// them (spotting, losing and finding the player again, fleeing, fear).
// The lines themselves are sim::play_character_sound's.

#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_owner.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/sim/world.hpp"

#include <functional>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace openbl::game {

class NpcVoices {
public:
    void reset();
    struct Senses {
        // Which system has each NPC (its NPC state: idle when idle, at a
        // place, patrolling or following).
        std::function<NpcOwner(sim::EntityId)> owner;
        // Whether it is in the player's PVS, and in their sight.
        std::function<bool(sim::EntityId)> in_pvs, in_sight;
        bool player_talking = false; // The player in a conversation (no floats).
    };
    void update(sim::World& world, float time, std::mt19937& rng, const Senses& senses,
                const std::vector<std::pair<sim::EntityId, NpcCombat::Cue>>& fight,
                const std::vector<std::pair<sim::EntityId, NpcReactions::Cue>>& fright);
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // CalcNextNormalThink (0x10290b60): an NPC's think interval, 0.1 s in
    // the player's sight; else by its distance from them, 0.1 to 3 s from
    // 2048 units on (`spread` 0 to 1 adds up to 0.3 s at 3), three times
    // that (6 at most) in their PVS but out of sight, ten times (16 at
    // most) out of it.
    static float think_interval(float distance, bool in_pvs, bool in_sight, float spread);

private:
    struct Npc {
        float next_think = 0;
        float next_float = 0;
        float acquired_at = -1; // When its Target_Acquired is due.
    };
    void say(sim::World& world, sim::EntityId id, std::string_view name, int soundlevel = sim::kVoiceSoundLevel);

    std::map<sim::EntityId, Npc> npcs_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
