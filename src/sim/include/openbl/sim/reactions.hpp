#pragma once

// NPC reactions to what the player does (docs/scripting/reactions.md): the
// original's criminal and supernatural acts (CBasePlayer::RegisterCriminalAct
// 0x1017e150, RegisterSupernaturalAct 0x1017df50), the NPCs that witness
// them (CAI_BaseNPCTroika 0x1028efc0, each think) against their map keys
// pl_criminal_flee, pl_criminal_attack, pl_supernatural_flee,
// pl_supernatural_attack and pl_investigate, and the Masquerade violations
// witnessed supernatural acts cost (0x1017f4a0). The game answers the
// reactions (openbl/game/npc_reactions.hpp).

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/entity.hpp"

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::sim {

class World;

// The player's acts: the highest criminal and supernatural levels of what
// it did lately, each kept until its time runs out (an act's own, or
// pl_min_act_timer's 5 seconds), refreshed by an act of the same level,
// raised by a higher one, cleared by level 0 ("Clear"); how many acts of
// each kind there were (what NPCs tell new ones by); and the investigate
// level trigger_player_activity_level zones set.
struct PlayerActs {
    static constexpr double kMinActSeconds = 5.0; // pl_min_act_timer

    int criminal = 0, supernatural = 0, investigate = 0;
    double criminal_until = -1, supernatural_until = -1;
    int criminal_count = 0, supernatural_count = 0;
    std::string last_criminal, last_supernatural; // The acts' names, for the log.

    // `seconds` < 0: the minimum.
    void criminal_act(double now, int level, double seconds = -1, std::string_view name = {});
    void supernatural_act(double now, int level, double seconds = -1, std::string_view name = {});
    // Levels that have run their time are over (CBasePlayer's think).
    void expire(double now);
    void clear();
};

enum class ReactionKind {
    Flee,        // COND_CRIMINAL_FLEE_LEVEL, COND_SUPERNATURAL_FLEE_LEVEL: it runs and cowers.
    Attack,      // COND_*_ATTACK_LEVEL: it fights the player (NPC_STATE_COMBAT).
    Suspicion,   // A criminal act of level 1 or 2 before one that may suspect: it confronts the player.
    Investigate, // COND_INVESTIGATE_LEVEL: it looks into what the player is up to.
};
struct Reaction {
    EntityId npc = kNoEntity;
    ReactionKind kind{};
    int level = 0;             // The act's level.
    bool supernatural = false; // A supernatural act (else criminal, or the investigate level).
    formats::Vec3 where{};     // Where the offender was.
};

// What NPCs make of the player's acts, each perception tick (0.1 s): one
// that sees the player (perception.md) and has not yet processed its
// latest act compares the act's level with its keys; -1 (or none) never
// reacts. A level at or over pl_*_flee flees, at or over pl_*_attack
// attacks (criminal acts of level 1 or 2 witnessed by an NPC that may
// suspect, npc_VCop, confront it instead: NPC_STATE_CRIMINAL_SUSPICION);
// the investigate level at or over pl_investigate investigates.
// Supernatural acts count only in a safearea (worldspawn's), and seeing a
// Nosferatu's face within 64 units and 40 degrees is a supernatural act of
// level 2 unless the area is nosferatu_tolerrant. An NPC the game calls
// busy (fighting, talking) does not react.
class Reactions {
public:
    struct Witness {
        int criminal_processed = 0, supernatural_processed = 0; // Acts seen to.
        int criminal_level = 0, supernatural_level = 0;          // The worst witnessed.
        double criminal_at = -1, supernatural_at = -1;           // When (m_fl*WitnessedTimer: 20 s on).
        double nosferatu_at = -1;                                // The last time it noticed one.
        formats::Vec3 where{};
    };
    void set_busy(std::function<bool(EntityId)> busy) { busy_ = std::move(busy); }
    // Run by World::advance.
    void advance(World& world, double seconds);
    // The reactions since last taken.
    std::vector<Reaction> take() { return std::exchange(pending_, {}); }
    const Witness* witness(EntityId npc) const;
    void reset() {
        witnesses_.clear();
        pending_.clear();
        accumulated_ = 0;
    }

private:
    void sense(World& world);
    void react(World& world, EntityId npc, Witness& w, bool supernatural, int level, const formats::Vec3& where,
               int flee, int attack);

    std::map<EntityId, Witness> witnesses_;
    std::vector<Reaction> pending_;
    std::function<bool(EntityId)> busy_;
    double accumulated_ = 0;
};

// An NPC's reaction level from its keys: -1 (never) for -1 or an absent key.
int reaction_level(const Entity& npc, std::string_view key);

// What an NPC thinks of the player, from its player_reaction (Source's
// dispositions: D_HT hate, D_FR fear, D_LI like, D_NU neutral; D_ER and an
// absent key neutral).
enum class Disposition { Hate, Fear, Like, Neutral };
Disposition player_disposition(const Entity& npc);

// Humanity (docs/scripting/reactions.md#humanity). An innocent
// (CBaseCombatCharacter::IsInnocent, 0x1033d580): its template
// AlwaysInnocent, or neither NeverInnocent, Kindred, Supernatural nor Boss,
// one that has never hated the player (here: does not now) nor fights it
// (here: is not alert), in a safe area or Elysium. Killing one pulls the
// player's Humanity a point towards 3 (CBasePlayer's Event_KilledOther,
// 0x1017fb30, through 0x1022d9d0; two points with the
// Fx_Humanity_Mods_Doubled effect), telling Humanity_Loss.
bool innocent(World& world, EntityId npc);
void humanity_toward(World& world, int level);
// InputHumanityAdd (0x1022dc30): the change, doubled by the same effect,
// held within the stat's range, told as a loss or a gain.
void humanity_add(World& world, int delta);

// Whether an NPC's investigate_mode (investigate_mode_combat for combat
// sounds) has it look into a noise (CAI_BaseNPCTroika 0x102b3270): `player`,
// the noise is the player's, toward whom it feels `toward`; else another's
// (an NPC's, the world's), which OpenBL counts neutral. 0 never; 1 a player
// it hates; 2 a player it is not neutral to; 3 any player; 4 anyone it hates;
// 5 anyone it is not neutral to; 6 anyone; over 6, never ("bad investigate
// mode").
bool investigate_mode_allows(int mode, bool player, Disposition toward);
// The key's default when absent: 6 for the shipped NPCs' values; so an
// absent key is -1 here (never), the only reading that fits spawned NPCs.
constexpr int kNeverReacts = -1;

} // namespace openbl::sim
