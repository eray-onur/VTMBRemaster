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

#include <cstdint>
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

// A static act (the original's CSActs manager, 0x102ca2a0): an act that
// stays at a place for a time, which NPCs that see the place (0x1028ebc0:
// in their view cone, in clear sight) take as an act of its level, each
// once. The shipped sources: a body (an NPC's death, 0x102bf340: criminal
// 3 at the body, 16 units up, for good, with no offender, so it is fled but
// no one is attacked over it), Protean's transformation (0x101f8b81:
// supernatural at the player, a level's worth of seconds, the player the
// offender), and TASK_SUPERNATURAL_ACT (2, for 2 s) on the victims of
// Blood Boil, Purge and Suicide (not built: the targeted disciplines).
struct StaticAct {
    bool supernatural = false;
    formats::Vec3 where{};
    int level = 0;
    double until = 0;              // World time it ends.
    EntityId offender = kNoEntity; // Who to attack over it; none: only fled.
    EntityId owner = kNoEntity;    // What holds it (the body).
    std::uint32_t id = 0;          // Given as added.
    // *OpenBL's:* false: others' doing, no business of the player's. Who sees
    // it flees as ever, but tells neither the cops nor of a broken Masquerade.
    // The original holds every body against the player, whoever killed it: two
    // gangs of la_hub_1 fighting each other were a Criminal Violation (the
    // owner's report).
    bool players = true;
};

// What NPCs make of the player's acts, each perception tick (0.1 s): one
// that sees the player (perception.md) and has not yet processed its
// latest act compares the act's level with its keys; -1 (or none) never
// reacts. A level at or over pl_*_flee flees, at or over pl_*_attack
// attacks (criminal acts of level 1 or 2 witnessed by an NPC that may
// suspect, npc_VCop, confront it instead: NPC_STATE_CRIMINAL_SUSPICION);
// the investigate level at or over pl_investigate investigates.
// Supernatural acts count only in a safearea (worldspawn's), and seeing a
// monstrous visage (monstrous_visage) within 64 units and 40 degrees is a
// supernatural act of level 2 to those it frightens (visage_frightens). An
// NPC the game calls busy (fighting, talking) does not react.
class Reactions {
public:
    struct Witness {
        int criminal_processed = 0, supernatural_processed = 0; // Acts seen to.
        int criminal_level = 0, supernatural_level = 0;          // The worst witnessed.
        double criminal_at = -1, supernatural_at = -1;           // When (m_fl*WitnessedTimer: 20 s on).
        double visage_at = -1;                                   // The last time it noticed the player's face.
        formats::Vec3 where{};
        std::vector<std::uint32_t> static_seen; // The static acts it has taken in.
    };
    void set_busy(std::function<bool(EntityId)> busy) { busy_ = std::move(busy); }
    bool busy(EntityId id) const { return busy_ && busy_(id); }
    // Run by World::advance.
    void advance(World& world, double seconds);
    // The reactions since last taken.
    std::vector<Reaction> take() { return std::exchange(pending_, {}); }
    const Witness* witness(EntityId npc) const;
    // A static act placed (its id given here); those not yet over.
    void add_static_act(StaticAct act);
    const std::vector<StaticAct>& static_acts() const { return static_acts_; }
    // The NPCs the player's looks scared (AddScaredNPC, 0x1017fd60), each
    // kept `scared_seconds` from its last fright. Once more than
    // `scared_count` are on the list, the one longest there witnesses a
    // Masquerade violation and the list is cleared.
    struct Scared {
        EntityId npc = kNoEntity;
        double at = 0;
    };
    int scared_count = 3;        // scarednpc_count
    double scared_seconds = 180; // scarednpc_time
    void add_scared(EntityId npc, double now);
    // OpenBL's (Alternative Balancing; the owner's wish): an animal (sim::animal)
    // that witnesses the player's acts flees or attacks as its keys say, but
    // tells nobody, neither the cops nor a Masquerade violation, and none is an
    // innocent, whatever its template. Off, as in the original: the rats' and
    // the dogs' classes report as people do, and AlwaysInnocent is asked first.
    bool animals_tell_nobody = true;
    const std::vector<Scared>& scared() const { return scared_; }
    // The nearest NPC within 512 units whom the player's face would frighten,
    // looked for every third of a second (0x10181be0, m_idxNosferatuRadarNPC),
    // and, OpenBL's, whom Obfuscate does not hide the player from now;
    // kNoEntity: none, or a face that frightens nobody here.
    EntityId visage_threat() const { return visage_threat_; }
    void reset() {
        visage_threat_ = kNoEntity;
        visage_clock_ = 0;
        scared_.clear();
        witnesses_.clear();
        pending_.clear();
        static_acts_.clear();
        accumulated_ = 0;
    }

private:
    void sense(World& world);
    // `face`: over the player's looks alone (monstrous_visage), which an NPC
    // that only flees is scared by (add_scared) rather than a violation.
    // `players`: StaticAct's.
    void react(World& world, EntityId npc, Witness& w, bool supernatural, int level, const formats::Vec3& where,
               int flee, int attack, bool face = false, bool players = true);
    // The player's think (0x10169c6e): one scared too many is a violation.
    void check_scared(World& world);
    void find_visage_threat(World& world);

    std::map<EntityId, Witness> witnesses_;
    std::vector<Reaction> pending_;
    std::vector<StaticAct> static_acts_;
    std::vector<Scared> scared_;
    EntityId visage_threat_ = kNoEntity;
    double visage_clock_ = 0;
    std::uint32_t next_static_ = 1;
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

// A face that frightens people (docs/scripting/reactions.md#a-monstrous-visage):
// the Nosferatu's (the original asks for the template Player_Nosferatu), and
// OpenBL's, whoever a trait effect "Fx_Monstrous_Visage" gives one, by their
// clan, background, an item or a discipline; -1 takes it from a Nosferatu.
bool monstrous_visage(const Character& c);
// Whether it matters where the player is: the Masquerade's places (safearea
// 1, not Elysium's 2) that are not nosferatu_tolerrant.
bool visage_matters(World& world);
// Whether it frightens (or enrages) this NPC: one that reacts to a
// supernatural act of level 2, has no conversation of its own (`dialogname`)
// and is neither Kindred nor oblivious (0x1028ef20, 0x1028f299).
bool visage_frightens(World& world, EntityId npc);

// Humanity (docs/scripting/reactions.md#humanity). An innocent
// (CBaseCombatCharacter::IsInnocent, 0x1033d580): its template
// AlwaysInnocent, or neither NeverInnocent, Kindred, Supernatural nor Boss,
// no animal (a rat, a dog, a zombie: CNPC_VAnimal), one that has never hated
// the player (here: does not now, nor is alert), in a safe area or Elysium.
// Killing one pulls the player's Humanity a point towards 3 (CBasePlayer's
// Event_KilledOther, 0x1017fb30, through 0x1022d9d0; two points with the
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
