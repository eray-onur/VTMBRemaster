#pragma once

// Using disciplines (docs/scripting/disciplines.md): stats.txt's active
// discipline stats ("Active_Celerity") run them. Activating one at a level
// (the original's vdiscipline) checks its IncPredependency lines (all must
// hold), runs its "Inc" actions (the blood it costs), starts its duration
// (Durations' Initial_N seconds; renewing an active one adds Add_N) and puts
// the trait effect groups of its Effect actions in force while it lasts.
// Powers aimed at others (Is_Instant 0: Animalism, Dominate, Dementation,
// Thaumaturgy, Holy Light) wait for targeting.

#include "openbl/sim/character.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace openbl::sim {

class World;
class Player;

enum class Activation {
    Activated,  // Now active at the level asked.
    Renewed,    // Already active at it: its time extended.
    TurnedOff,  // With Auto Renew, used while on: now off.
    Unknown,    // No such discipline (or no active stat for it).
    NotHad,     // The character lacks it, or that level of it.
    Targeted,   // Aimed at others: not yet.
    Conditions, // An IncPredependency does not hold: "Need More Blood".
    Silent,     // Nothing happens and nothing is said (renewing without the blood; Obfuscate seen).
};

// Activates `discipline` ("Celerity") at `level` (1..its rating; 0: its
// rating), as the original's vdiscipline (UseDiscipline, vampire.dll
// 0x100d8830; docs/scripting/disciplines.md#using-one). `allow_renewables`:
// the cvar vdiscipline_allow_renewables (the options' Auto Renew
// Disciplines), under which a renewable one that is on is turned off.
// Whether using it aims it at someone (its Is_Instant is 0) rather than
// turning it on.
bool discipline_aimed(const Rules& rules, std::string_view discipline);
Activation activate_discipline(Character& character, std::string_view discipline, int level = 0,
                               bool allow_renewables = false);
// Whether one in force hurries the slow healing for blood (Blood Healing in
// the Unofficial Patch and the Preludes; docs/scripting/disciplines.md
// #blood-healing).
bool healing_with_blood(const Character& character);
// Ends one (its effects come off); the original's vdiscipline_endall ends all.
void end_discipline(Character& character, std::string_view discipline);
// An NPC's SetScriptedDiscipline ("potence 5"; CAI_BaseNPCTroika's input,
// vampire.dll 0x102c2c50, then its vtable's 0x934, 0x102c2ec0): the
// discipline in force at `level` (0 to 5) straight off, its level's effects
// and particles with it; no blood, no rating needed, no end but another
// level. The input knows auspex, celerity, corpus_vampirus, fortitude,
// obfuscate, potence, presence, shield_of_faith, divine_vision and
// mind_shield; false (nothing done) for another name or level. *OpenBL's:*
// a mod's own discipline too, by its internal name, if it is an instant one.
bool set_scripted_discipline(Character& character, std::string_view discipline, int level);
// *OpenBL's* (docs/scripting/enemy_powers.md): an NPC uses a discipline of
// its own at `level`: its effects, for the time the player's lasts
// (Character::discipline_time, which run_disciplines ends); the blood is the
// caller's to take. False for one the rules do not have.
bool begin_discipline(Character& character, std::string_view discipline, int level);
// How fast a character moves and acts by a Celerity it uses itself: 1
// without, and for one a script gave (set_scripted_discipline), which
// quickens melee attacks alone.
float own_celerity(const Character& character);
void end_all_disciplines(Character& character);

// One of the disciplines the original's program knows by name (stats.txt's),
// as against one a mod adds (docs/MODS.md#a-new-discipline).
bool original_discipline(std::string_view discipline);
// What using an added discipline does beyond the tables (OpenBL's):
// events_player's OnActivate<InternalName>, and the statement of the stat's
// "OnActivate" key; as it ends, OnDeactivate<InternalName> and
// "OnDeactivate". "{level}" in a statement is the level. Nothing for one of
// the original's, which has its own outputs.
void added_discipline_event(World& world, const Player& player, std::string_view discipline, int level, bool ended);
// Runs their durations `seconds` on, ending those that run out; with
// `allow_renewables`, a renewable one restarts instead while there is
// blood (AutoRenew, 0x100d94a0).
void run_disciplines(Character& character, double seconds, bool allow_renewables = false);

struct ActiveDiscipline {
    std::string discipline; // "Celerity".
    int level = 0;
    double remaining = 0;   // Seconds; negative: no end.
    double duration = 0;    // What it started with (renewals included), for the HUD's bar.
    // Its place among the character's disciplines, which colours its bar
    // (client.dll): the ones it has, blood powers aside, in stats.txt's order.
    int colour = 0;
};
// The active ones, in the order they were turned on.
std::vector<ActiveDiscipline> active_disciplines(const Character& character);

// The particle effects its active disciplines show on the character now:
// the Particle blocks of their active stats' actions whose Value holds at
// the level in use (Potence 1's glow at the pelvis and both hands).
struct DisciplineParticle {
    std::string discipline; // "Potence".
    formats::StatParticle particle;
    std::string value; // The action's Value ("3", ">0"): a level leaving it ends the effect, one entering starts it anew.
};
std::vector<DisciplineParticle> discipline_particles(const Character& character);
// Those `discipline` at `level` would show on it.
std::vector<DisciplineParticle> discipline_particles(const Character& character, std::string_view discipline, int level);

// Celerity: how much faster than the world the character acts (vampire.dll
// keeps it on the player, 0x1488, as 1 / a table of the level,
// 0x1053e3a0: 1, 0.84, 0.73, 0.62, 0.51, 0.40): 1 without it, about 1.19
// at level 1 up to 2.5 at level 5. The world slows by as much: the player
// moves, attacks and animates as ever while everything else runs at
// 1 / rate.
float celerity_rate(const Character& character);

// OpenBL's (docs/scripting/disciplines.md#celeritys-feel): the world winds
// down to its slowed pace, and up again, over kCelerityEase of the player's
// seconds; celerity_rate is that pace throughout, so the player is as quick
// as ever in their own time. Once a step, `seconds` of the player's, for the
// player's character alone: for others it changes at once.
inline constexpr float kCelerityEase = 0.25f;
void ease_celerity(Character& character, double seconds);
// How many seconds of the world's go by in `seconds` of the player's from
// now: over celerity_rate, the easing under way counted in, for a wait set
// once (the next shot).
float celerity_wait(const Character& character, float seconds);
// And its last second: 0 to 1, three swells as the world tries to catch up;
// 0 before, and when it will renew itself.
float celerity_ending(const Character& character, bool allow_renewables);

// The see-through copies drawn behind a character that moves
// (m_nMotionTrail, +0x1484; docs/scripting/disciplines.md#the-trail-of-copies):
// how many, and how long before one another. Its level is its
// Fx_Motion_Trail (Celerity's effects), and 3 more while its
// SetMovementMultiplier is above 1.
struct MotionTrail {
    int count = 0;
    float interval = 0;
};
MotionTrail motion_trail(const Character& character, float movement_multiplier, bool player);

// What the character sees of others (CBaseCombatCharacter::UpdateAuspex):
// the highest of Auspex and Divine Vision shows auras, Protean above both
// its heat; within the Auspex discipline's Auspex_Radius table at that
// level (200, 324, 578, 872, 1200 units).
struct AuraSight {
    enum class Kind { None, Aura, Heat } kind = Kind::None;
    bool divine = false; // Divine Vision's: Kindred angry, the rest innocent.
    int level = 0;
    float radius = 0;
};
AuraSight aura_sight(const Character& character);

// The aura particle effect for a character seen: D_AuspexAura_<mood>_
// <kind>Emitter (vampire.dll's table, 0x10619f20: kinds "", "Diablerist_",
// "Kindred_"; moods Afraid, Angry, Calm, Confused, Frenzied, Innocent,
// Obfuscated, Suspicious).
std::string aura_effect(std::string_view mood, bool kindred, bool diablerist = false);

// The original's NPC states (m_NPCState, +0x5cc0; their names at
// vampire.dll 0x1027e660), as far as Auspex reads them.
enum class NpcState {
    None, Idle, Combat, Alert, Script, Playdead, Prone, Dead, Fleeing, Retreating, Cowering, Hunting, Dialog,
    Oblivious, CriminalSuspicion
};

// The mood Auspex reads off an NPC (CAI_BaseNPCTroika's vtable 0x59c,
// 0x1029e750, the same for every NPC class): Frenzied while it frenzies
// (+0x146c), Confused while D_MILDLY_CRAZY (0x80000 of +0x14bc), else by
// its state: Combat and Hunting Angry; Alert and CriminalSuspicion
// Suspicious; Playdead, Prone, Fleeing, Retreating, Cowering and Oblivious
// Afraid; Dead none (""); the rest (Idle, Script, Dialog) Calm when it
// hates the player (IRelationType D_HT) and Innocent when not.
std::string_view aura_mood(NpcState state, bool hates_player, bool frenzied = false, bool confused = false);

// Potence on a melee blow (CBaseCombatCharacter::OnTakeDamage and
// CreatePotenceHitEffect): which of D_Potence_Hit-1..4_Emitter shows on
// the victim for a blow of `points` damage from `attacker`: 0 when its
// Potence is not active; 4 for a blow that kills (with
// melee_hit_deathblow.wav), else 3 past 5 points, 2 past 1, else 1 (with
// melee_hit.wav).
int potence_hit(const Character& attacker, float points, bool killed);

// The disciplines the character can use (those it has at 1 or more), in
// the order the wheel goes through them (vamp_BuildSubSlotDisciplineInfo,
// vampire.dll 0x10202140): stats.txt's order, but one with a Force_Ordering
// at that place, the rest numbered from 1 around those: Blood Healing
// first, Blood Buff after Thaumaturgy.
std::vector<std::string> usable_disciplines(const Character& character);
// The wheel (vlastdiscipline_next and _prev, vampire.dll 0x100d9820 and
// 0x100d99e0): the next (or previous) power of the discipline shown, if its
// powers are chosen and it has one that way; else the next (previous)
// usable discipline, around the ends, at its first power (going back: at
// its last). Returns the discipline now selected, empty if there is none.
std::string select_next_discipline(Character& character, bool previous = false);
class World;
class Player;
// The acts the player's disciplines are seen as, at each update of the
// character (CBaseCombatCharacter::UpdateDisciplineVisuals, vampire.dll
// 0x100521e0): Celerity at level 2 or more while the player moves (speed
// squared over 12, or a base velocity) a supernatural act of the level less
// one for 0.5 s ("Celerity N", 0x1017e760); Protean in force one of 1, 2,
// 2, 4, 5 by its level for the acts' least time ("Protean N", 0x1017e840).
void discipline_acts(World& world, const Player& player);
// The blood ring dims the discipline shown (client.dll 0x1004bff0): a
// power whose RecoveryTime since its last use is not up (PowerReady,
// 0x100a54c0), or, with `allow_renewables` (vdiscipline_allow_renewables,
// the options' Auto Renew Disciplines; 0 by default), a renewable
// discipline (Is_Renewable) that is on (CVStatInfo_t::IsRenewable,
// 0x1015bdb0, is the flag and the cvar).
bool discipline_unready(const World& world, const Character& character, const DisciplinePower& shown,
                        bool allow_renewables = false);
// Activates the selected (shown) discipline, as the original's
// vdiscipline_last; Unknown if there is none.
Activation activate_selected_discipline(Character& character, bool allow_renewables = false);
// What the HUD's message line says of a discipline's level changing (the
// InfoBar's Discipline_Activated and _Deactivated): "Celerity ( 3 )",
// "-Celerity ( 0 )" (vampire.dll's "%s ( %d )" and strings.txt's
// UI_Discipline_Feedback), by the discipline's Name.
std::string discipline_feedback(const Character& character, std::string_view discipline, int level, bool lowered);
// What an activation's outcome tells the player, empty when it worked.
std::string_view activation_message(Activation a);
// Whether `value` meets a stat action's "Value": ">0", "<3", ">=2", "==1",
// "!=0" or a number (equal).
bool action_value_holds(std::string_view condition, int value);
// Whether a stat action's Predependency keys all hold for the character.
bool action_predependencies_hold(const Character& character, const formats::StatAction& action);

} // namespace openbl::sim
