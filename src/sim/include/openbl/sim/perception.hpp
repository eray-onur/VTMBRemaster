#pragma once

// What NPCs see and hear of the player (docs/scripting/perception.md), as
// vampire.dll's CAI_Senses and its stealth rules have it: noises heard as
// far as sound_volume_table.txt says, scaled by the hearer's Inspection;
// the player seen within the NPC's seek distance and view cone, both
// shrunk by stealth.txt while it sneaks in the dark; and Obfuscate's cover,
// which only true sight and Auspex see through.

#include "openbl/formats/vdata.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/entity.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::sim {

class World;

// The kinds of noise: sound_volume_table.txt's SoundTypes, in vampire.dll's
// order (0x10597c48).
enum class NoiseType {
    PlayerFootstepSneak,
    PlayerFootstepWalk,
    PlayerFootstepRun,
    PlayerJump,
    PlayerLandSoft,
    PlayerLandHard,
    PlayerAggressiveFeed,
    PlayerGunshotBase,
    PlayerGunshotPistol,
    PlayerGunshotMachinegun,
    PlayerGunshotSniper,
    PlayerGunshotGeneric,
    PlayerGunshotShotgun,
    PlayerGunshotShotgun2,
    BulletImpact,
    MeleeImpact,
    GrenadePreDetonate,
    GrenadeExplosion,
    GrenadeBounce,
    MissileExplosion,
    HomingGrenadeExplosion,
    MolotovGrenadeExplosion,
    PathGrenadeExplosion,
    ScannerGrenadeExplosion,
    BottleBreak,
    NpcTakeDamage,
    NpcFlee,
    NpcDisciplineAlert,
    PhysicsSoft,
    PhysicsMedium,
    PhysicsLoud,
    DoorStealth,
    DoorNormal,
    Explosion,
};
// Its name in the table ("PLAYER_FOOTSTEP_SNEAK").
std::string_view noise_type_name(NoiseType type);

// How far an average human hears a kind of noise (its level's volume, in
// units) and whether the world stops it (its level occludable). Unknown
// kinds or levels: 0, unheard.
struct NoiseLevel {
    float volume = 0;
    bool occludable = false;
};
NoiseLevel noise_level(const formats::SoundVolumeTable& table, NoiseType type);

// The player's stealth (vampire.dll 0x103517e0): while it sneaks
// (crouched), the light on it picks a row of stealth.txt's tables
// (StealthLightRangeTable: the first level whose bound the light is above;
// 0 brightest, 10 darkest) and its Sneaking feat (capped at 10) a column,
// for how far it is seen (a scale on NPCs' seek distance), how wide (a
// scale on their view cones' dot) and how much less it is heard (units off
// its noises' range). Standing, or carrying a torch (item_w_torch, the
// light then full): seen as ever, the cone's scale its row 0 column 0.
struct PlayerStealth {
    float vision = 1;  // StealthVisionScalarTable.
    float cone = 1;    // StealthVisionConeScalarTable.
    float hearing = 0; // StealthHearingDistTable.
    int light = -1;    // The light level; -1 when not sneaking.
    int sneaking = 0;  // The column.
};
// `light`: 0 (dark) to 1 (lit), the light on the player.
int stealth_light_level(const formats::StealthTables& tables, float light);
PlayerStealth player_stealth(const formats::StealthTables& tables, float light, int sneaking, bool sneak,
                             bool torch = false);

// An NPC's senses (CAI_BaseNPC, 0x1028fb70): its "npc_perception"
// keyvalue (1..10, as nearly every shipped NPC sets it) picks its seek
// distance from feats.txt's Inspection_Vision_Distances and its hearing
// from Inspection_Hearing_Scalars, unless its "vision" or "hearing" (-1:
// the tables') sets them; 0 is blind or deaf. Its template's HasTrueSight
// sees the Obfuscated within TrueSightVisionDistance (0: any distance).
struct NpcSenses {
    int perception = 3;
    float seek = 440;    // Units.
    float hearing = 1;   // A scale on noises' volumes.
    float fov = 0.2f;    // The view cone's cosine (CAI_BaseNPC's 0.2: about 78 degrees each side).
    bool true_sight = false;
    float true_sight_distance = 0;
};
NpcSenses npc_senses(const Rules& rules, const Entity& npc);

// CBaseCombatCharacter::FinViewCone3dNew (0x103264d0): `target` in front of
// `eye` along unit `forward`, and within the cone seen from 40 units behind
// the eye (debug_viewcone_back_dist): its direction's dot with `forward`,
// times the target's cone scale, above `fov`.
bool in_view_cone(const formats::Vec3& eye, const formats::Vec3& forward, const formats::Vec3& target, float fov,
                  float cone_scale = 1);

// Obfuscate's cover (vampire.dll 0x10146e20, 0x10147710): what the player
// does each moment, as bits; a level's mask (0x1046bae4) says which of
// them break it. Level 1 holds only standing still; 2 sneaking (moving
// crouched); 3 also attacking (stealth kills) but not touching anyone; 4
// also moving freely; 5 also using things.
enum ObfuscateAction : std::uint32_t {
    kObfuscateCrouched = 0x1,
    kObfuscateSneakMove = 0x2,
    kObfuscateStanding = 0x4,
    kObfuscateWalk = 0x8,
    kObfuscateRun = 0x10,
    kObfuscateJump = 0x20,
    kObfuscateUse = 0x40,
    kObfuscateAttack = 0x80,
    kObfuscateTouch = 0x100,  // An attack on someone that is not a stealth kill (from level 3: attacks break 1 and 2).
    kObfuscateHurt = 0x200,   // Hurt in the last 5 seconds.
};
// The bits that break cover at `level` (1..5): 0xefa, 0xef8, 0xf78, 0xf40, 0xf00.
std::uint32_t obfuscate_breaking(int level);

// A noise in the world (CSoundEnt's sounds): heard by NPCs within its
// volume (scaled by their hearing) at its origin.
struct Noise {
    NoiseType type{};
    formats::Vec3 origin{};
    float volume = 0;
    bool occludable = false;
    EntityId owner = kNoEntity;
    bool player = false; // The player's: stealth's hearing distance comes off its range.
    double time = 0;     // When it was made.
};

// What an NPC has sensed of the player.
struct Awareness {
    bool sees = false;      // Sees the player now.
    bool close = false;     // Within 70% of the distance it can see it at.
    double seen_at = -1;    // World time it last saw the player.
    double heard_at = -1;   // World time it last heard a noise: what, and where.
    formats::Vec3 heard_from{};
    NoiseType heard{};
    double heard_player_at = -1; // ... one the player made.
};

// Perception over a world: the noises, the player's stealth and noise, and
// each NPC's senses, run every tenth of a second of world time.
class Perception {
public:
    static constexpr double kThink = 0.1;

    // The light on the player, 0 to 1 (the renderer measures it).
    void set_player_light(float light) { player_light_ = light; }
    float player_light() const { return player_light_; }
    // A noise made at `origin` (by `owner`, the player's own when it is the
    // player): what an NPC hears at its next think.
    void make_noise(World& world, NoiseType type, const formats::Vec3& origin, EntityId owner = kNoEntity);
    // The player did something Obfuscate's cover cares about (attacking,
    // using, touching someone): bits of ObfuscateAction, for this moment.
    void note_player_action(std::uint32_t bits) { actions_ |= bits; }

    // Runs `seconds` on (World::advance calls it).
    void advance(World& world, double seconds);

    const PlayerStealth& stealth() const { return stealth_; }
    // The player's noise now (its volume, after decaying), 0 when silent.
    float player_noise() const { return player_noise_; }
    // Whether the player is hidden by Obfuscate now (Active_Obfuscate and its
    // cover holding).
    bool obfuscated(World& world) const;
    // Whether Obfuscate's cover holds (it breaks on what its level forbids,
    // and comes back Obf_Broke_Reset_Delay seconds after).
    bool cover() const { return cover_; }
    // Cover broken since the last call (the original's D_ObfuscateBroke_
    // Emitter on the player's spine; Obfuscate_Unhidden.wav), and regained.
    bool take_cover_broken() { return std::exchange(cover_broken_, false); }
    bool take_cover_regained() { return std::exchange(cover_regained_, false); }

    const Awareness* awareness(EntityId npc) const;
    // Whether any NPC sees the player now (Obfuscate's ObfuscateCanInc
    // asks that none does).
    bool player_seen() const;
    const std::vector<Noise>& noises() const { return noises_; }

    // An NPC's look at the player now: within its seek distance (times the
    // stealth's vision; unless it is fighting or alert), in its view cone,
    // in clear sight, and not Obfuscated from it.
    bool sees_player(World& world, EntityId npc);
    // Whether an NPC hears a noise: within its volume times the NPC's
    // hearing (less stealth's hearing distance for the player's), and,
    // when occludable, nothing solid between.
    bool hears(World& world, EntityId npc, const Noise& noise);

    // An NPC fighting (or alerted) sees as far as it looks, not just its seek
    // distance (vampire.dll 0x102b4760).
    void set_alert(EntityId npc, bool alert);

private:
    void update_player(World& world, double seconds);
    void update_cover(World& world, double seconds);
    void sense(World& world);
    const NpcSenses& senses_of(World& world, EntityId npc);

    float player_light_ = 1;
    PlayerStealth stealth_;
    float player_noise_ = 0;
    std::vector<Noise> noises_;
    std::map<EntityId, Awareness> awareness_;
    std::map<EntityId, NpcSenses> senses_;
    std::map<EntityId, bool> alert_;
    double next_think_ = 0;
    double last_listen_ = -1;
    std::uint32_t actions_ = 0;
    double hurt_at_ = -1e9;
    int last_health_ = -1;
    bool cover_ = true;
    double cover_back_at_ = -1;
    bool cover_broken_ = false, cover_regained_ = false;
    bool was_airborne_ = false;
};

} // namespace openbl::sim
