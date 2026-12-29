#pragma once

// What NPCs say on their own (docs/scripting/voices.md): idle lines and
// floats as the troika's GatherConditions and ShouldPlayIdleSound have
// them, at their think's rate; and the barks their fights and frights give
// them (spotting, losing and finding the player again, fleeing, fear);
// the scheme's activity sounds as NPCs' activities change (cowering,
// panic running, laughing, vomiting...), and the berserk's screams.
// The lines themselves are sim::play_character_sound's.

#include "openbl/game/npc_actions.hpp"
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
        // Frenzied by Dementation (D_INSANE: Berserk's and Bedlam's victims).
        std::function<bool(sim::EntityId)> insane;
        // Calmed (D_CALM: once mesmerized by Presence): its idle lines are Upset.
        std::function<bool(sim::EntityId)> calm;
        // In the alert state (looking into something it heard or saw:
        // NpcReactions' Investigating and Alert): it says idle lines, as
        // the original's gate takes the state (calm ones: its mask, 0x39,
        // lacks the agitated bit).
        std::function<bool(sim::EntityId)> alert;
        // In the criminal suspicion state (NpcReactions' Suspicion): its
        // mask (0x7f) picks Idle_Agitated, as fighting's does (0x8f).
        std::function<bool(sim::EntityId)> suspicious;
        // Comforting someone (SCHED_TROIKA_COMFORT, game::NpcComfort): it
        // says idle lines one think in 21, and they are Comfort.
        std::function<bool(sim::EntityId)> comforting;
    };
    void update(sim::World& world, float time, std::mt19937& rng, const Senses& senses,
                const std::vector<std::pair<sim::EntityId, NpcCombat::Cue>>& fight,
                const std::vector<std::pair<sim::EntityId, NpcReactions::Cue>>& fright,
                const std::vector<NpcActions::ActivityChange>& activities = {});
    // The scheme's sounds that `activity` plays (the Character scheme's
    // Sound blocks naming it), but the feeding's, which the feed plays
    // itself (sim::Player's feeding).
    static std::vector<std::string> activity_sounds(const sim::World& world, std::string_view activity);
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
        float next_insane = 0;  // Its next think while insane.
        sim::SoundId activity_sound = 0; // The sound its activity started.
    };
    void say(sim::World& world, sim::EntityId id, std::string_view name, int soundlevel = sim::kVoiceSoundLevel);

    std::map<sim::EntityId, Npc> npcs_;
    static constexpr float kGiveUpApart = 5.0f; // OpenBL's: seconds between two Target_GiveUps.
    float next_give_up_ = 0;
    std::vector<std::string> log_;
};

} // namespace openbl::game
