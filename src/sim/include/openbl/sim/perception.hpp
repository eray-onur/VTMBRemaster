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
#include <span>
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

// The class a noise is inserted with (CSoundEnt's SOUND_ flags, what an
// NPC's hearing tells apart: COMBAT 1, WORLD 2, PLAYER 4, DANGER 8,
// BULLET_IMPACT 0x10, PHYSICS_DANGER 0x400, FLINCH 0x800), as the
// original's emitters pass them (docs/scripting/reactions.md#noises): the
// player's movement PLAYER; guns COMBAT; bullet and melee impacts
// BULLET_IMPACT; feeding, NPCs hurt or fleeing DANGER; physics, doors and
// bottles WORLD. Explosions OpenBL reckons COMBAT.
enum class NoiseClass { Player, Combat, World, Danger, BulletImpact, PhysicsDanger, Flinch };
NoiseClass noise_class(NoiseType type);
// The class of CSoundEnt's SOUND_ bits as a map gives them (an
// ambient_generic's sound_event): one of those above, else none (CARCASS
// 0x20, MEAT 0x40 and the like, which no NPC here listens for).
std::optional<NoiseClass> noise_class_of_bits(int bits);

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

// The light at a point as the engine reckons it for the player's stealth
// (engine.dll 0x20108970, summing the world lights at 0x200a4e90): none
// outside the map's visibility; else the map's world lights whose cluster
// the point's sees, each at its falloff (1 / (constant + linear d +
// quadratic d^2), within its radius; an emissive surface's 1 / d^2), its
// style's brightness now (`styles`, 1 as lit) and its cone, if a line from
// the point reaches the light itself past the world's brushes and the
// static props that cast shadows; and the first sun, at its full
// intensity, where a line against its direction meets the sky. Luminance
// (0.3, 0.59, 0.11), linear, in lightmap units: no lightmaps, no bounce.
// `slack` (OpenBL's): the faintest lights that together add no more than it
// are left out without tracing their lines, so the sum is at most that much
// short; 0: every light, as the engine has it. The stealth's reading is a
// quarter of the mean of three such sums, and its levels lie 0.03 apart or more.
inline constexpr float kLightSlack = 0.004f;
float light_at(const World& world, const formats::Vec3& point, std::span<const float> styles,
               float slack = kLightSlack);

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

// The sneak HUD's reading of a threat (vampire.dll 0x10182a90, sent as the
// player's m_tgtStealthInfo; docs/UI.md#sneaking). With A the NPC's seek
// distance, A' what the player's stealth leaves of it (A times its vision
// scalar) and B 0.7 A': the player at `distance` (origin to origin)
// reads red at 100 percent within B, nothing beyond A, and between them
// (A - distance) / (A - B) of 100 percent, orange within 100 +
// `fudge_percent` percent of A' (rules.txt's 14, which the original reads
// plus 100: 1.14 A'), else green. So the orb turns orange, and its
// percent jumps, as the player steps into more light.
struct ThreatReading {
    enum class Colour { Green, Orange, Red };
    bool within = false; // Within A at all.
    int percent = 0;
    Colour colour = Colour::Green;
};
ThreatReading threat_reading(float seek, float vision, float fudge_percent, float distance);

// What the sneak HUD shows (client.dll's VStealth element): the light gauge
// and the threat orb while the player sneaks, Obfuscate's mask while it
// hides the player, the "!" once an NPC sees it.
struct SneakReading {
    bool sneaking = false;       // Crouched.
    int light = 0;               // The stealth light level, 0 (lit) to 10 (dark): the gauge.
    bool hidden = false;         // Obfuscate is up and its cover holds (m_bitsCharState's bit 1, 0x1018186c).
    bool spotted = false;        // An NPC sees the player while it sneaks or hides.
    EntityId threat = kNoEntity; // The nearest hostile NPC not yet fighting the player, within its seek distance.
    ThreatReading reading;       // Its reading (green at 0 without one).
};

// CBaseCombatCharacter::FinViewCone3dNew (0x103264d0): `target` in front of
// `eye` along unit `forward`, and within the cone seen from 40 units behind
// the eye (debug_viewcone_back_dist): its direction's dot with `forward`,
// times the target's cone scale, above `fov`.
bool in_view_cone(const formats::Vec3& eye, const formats::Vec3& forward, const formats::Vec3& target, float fov,
                  float cone_scale = 1);

// An NPC's eyes, where it stands now (SetDefaultEyeOffset, 0x10274ca0):
// its model's eye position, or three quarters up its class's hull if its
// model has none.
formats::Vec3 npc_eye(const World& world, const Entity& npc);

// Obfuscate's cover (vampire.dll 0x10146e20, 0x10147710): what the player
// does each moment, as bits (named by infobartypes.txt's
// Obfuscate_Failed_* messages, 30 on, in their order); a level's mask
// (0x1046bae4) says which of them break it. Level 1 holds only keeping
// still; 2 and 3 moving crouched (walking, running or jumping break them);
// 3 and up a stealth kill, though no other attack; 4 moving freely; 5 also
// using things. Being seen, feeding and bumping into someone break every
// level. docs/scripting/perception.md#obfuscate has where each bit comes
// from.
enum ObfuscateAction : std::uint32_t {
    kObfuscateCrouching = 0x1,
    kObfuscateCrawling = 0x2, // Moving crouched (ACT_SNEAK).
    kObfuscateStanding = 0x4,
    kObfuscateWalking = 0x8,  // ACT_WALK and its kin.
    kObfuscateRunning = 0x10, // ACT_RUN and its kin.
    kObfuscateJumping = 0x20,
    kObfuscateUsing = 0x40,   // The use key held, something in use or carried, an item taken.
    kObfuscateAttacking = 0x80, // An attack's animation, or the feed key held.
    // Any attack outside a stealth kill: Perception adds it to
    // kObfuscateAttacking itself. With it, a shot fired or a discipline
    // cast at someone.
    kObfuscateAttackingNotStealth = 0x100,
    kObfuscateSeen = 0x200,   // Someone who does not like the player saw it in the last 5 seconds.
    kObfuscateFeeding = 0x400, // In a grapple that is not a stealth kill.
    kObfuscateBumped = 0x800, // Moved into someone.
};
// The bits that break cover at `level` (1..5): 0xefa, 0xef8, 0xf78, 0xf40, 0xf00.
std::uint32_t obfuscate_breaking(int level);
// The bits that run Obfuscate's timer (0x10147218: 0x5fa); otherwise it is
// paused, the player "lurking".
constexpr std::uint32_t kObfuscateTimerRuns = 0x5fa;
// Cover broken: at what level, and why (the lowest breaking bit).
struct CoverBreak {
    int level = 0;
    std::uint32_t reason = 0;
};
// The HUD's message for it: strings.txt's UIHudObfFeedbackStrs for the
// level ("Level Two Obfuscate Failed: ") and Infobar_Strings 30 on for the
// reason ("Running"). Empty without the tables.
std::string cover_break_message(const Rules& rules, const CoverBreak& b);
// The timer's ("Lurking: Obfuscate Timer Paused", "Obfuscate Timer
// Running": Infobar_Strings 63, 64).

// A noise in the world (CSoundEnt's sounds): heard by NPCs within its
// volume (scaled by their hearing) at its origin.
struct Noise {
    NoiseType type{};      // (A map's noise, by its class alone: the default.)
    NoiseClass klass{};    // noise_class(type) for a kind's.
    formats::Vec3 origin{};
    float volume = 0;
    bool occludable = false;
    EntityId owner = kNoEntity;
    bool player = false; // The player's: stealth's hearing distance comes off its range.
    double time = 0;     // When it was made.
    bool listened = false; // NPCs have had their chance to hear it (the next think drops it).
    double until = 0;      // Heard at every think until then (CSound's expiry); a kind's: none after the first.
};

// What an NPC has sensed of the player.
struct Awareness {
    bool sees = false;      // Sees the player now.
    bool close = false;     // Within 70% of the distance it can see it at.
    bool far = false;       // Beyond that, by its stealth-shrunk sight (not in a fight's clear sight).
    double seen_at = -1;    // World time it last saw the player.
    // An unknown: the player seen far off by an NPC that looks into what it
    // sees (docs/scripting/reactions.md#an-unknown-seen). Not a sighting:
    // `sees` stays false. When it last was one, and where the player stood.
    bool unknown = false;
    double unknown_at = -1;
    formats::Vec3 unknown_from{};
    double heard_at = -1;   // World time it last heard a noise: what, where, and whose.
    formats::Vec3 heard_from{};
    NoiseType heard{};
    NoiseClass heard_class{};
    EntityId heard_owner = kNoEntity; // Its maker (kNoEntity: the world's).
    double heard_player_at = -1;      // ... one the player made.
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
    // A noise of a class rather than a kind (CSoundEnt::InsertSound as a
    // map's ambient_generic calls it): `volume` units for an average human,
    // heard at each think for `seconds`.
    void insert_noise(World& world, NoiseClass klass, const formats::Vec3& origin, float volume, double seconds,
                      bool occludable, EntityId owner);
    // The player did something Obfuscate's cover cares about (attacking,
    // using, a shot or a cast): bits of ObfuscateAction, for this moment.
    void note_player_action(std::uint32_t bits) { actions_ |= bits; }
    // A stealth kill under way this moment (the player's grapple of type
    // 3): its attack is not kObfuscateAttackingNotStealth, and nothing
    // bumped into counts.
    void note_stealth_kill() { stealth_kill_ = true; }
    // What the player does now, as the cover sees it (bits of
    // ObfuscateAction), Obfuscate up or not.
    std::uint32_t player_actions() const { return bits_; }

    // Runs `seconds` on (World::advance calls it). True when the NPCs and
    // the cameras looked and listened (every kThink seconds).
    bool advance(World& world, double seconds);

    const PlayerStealth& stealth() const { return stealth_; }
    // The player's noise now (its volume, after decaying), 0 when silent.
    float player_noise() const { return player_noise_; }
    // Whether the player is hidden by Obfuscate now (Active_Obfuscate and its
    // cover holding).
    bool obfuscated(World& world) const;
    // Whether Obfuscate's cover holds (it breaks on what its level forbids,
    // and comes back once that has stopped and Obf_Broke_Reset_Delay
    // seconds have passed since it broke).
    bool cover() const { return cover_; }
    // OpenBL's (Alternative Balancing): talking breaks the cover whatever its
    // level, and the use key begins a conversation from it at once
    // (World::talk_refusal). Off, as in the original: at level 5 it holds,
    // and below, the key's press breaks it and the next one talks.
    bool talking_breaks_cover = true;
    // Whether an NPC sees an Obfuscated player regardless (0x10146b20):
    // Auspex or Divine Vision in force, or its template's true sight
    // within its distance, origin to origin.
    bool sees_through(World& world, EntityId npc);
    // Cover broken since the last call (the original's D_ObfuscateBroke_
    // Emitter on the player's spine; Obfuscate_Unhidden.wav), and regained.
    std::optional<CoverBreak> take_cover_broken() { return std::exchange(cover_broken_, std::nullopt); }
    // An attack broke the cover (its breaking bits had 0x80 or 0x100: the
    // break, vampire.dll 0x10147811, sets the player's misc flag 0x100000),
    // and the player has attacked since: the next melee blow to land takes
    // the stealth attack bonus (MeleeHit, 0x10257eba, which clears it). The
    // cover's bits clear it the first time they hold no attack (0x1014720c).
    bool take_stealth_attack() { return std::exchange(stealth_attack_, false); }
    bool take_cover_regained() { return std::exchange(cover_regained_, false); }
    // Obfuscate's timer paused (true) or running again (false) since the
    // last call (Character::lurking).
    std::optional<bool> take_lurking_change() { return std::exchange(lurking_change_, std::nullopt); }

    const Awareness* awareness(EntityId npc) const;
    // Whether any NPC sees the player now (Obfuscate's ObfuscateCanInc
    // asks that none does).
    bool player_seen() const;
    // Whether any, animals aside, has seen the player since `when` (each
    // one's look tells the player: 0x1017ff40).
    bool player_seen_since(const World& world, double when) const;
    // The sneak HUD's state now. Its threat is the server's stealth target
    // (0x101828b0): the nearest alive NPC hating the player whose enemy it
    // is not yet (here, one not fighting).
    SneakReading sneak_reading(World& world) const;
    const std::vector<Noise>& noises() const { return noises_; }

    // An NPC's look at the player now, or a camera's (npc_camera.hpp): within
    // its seek distance (times the stealth's vision; unless it is fighting,
    // set_fighting), in its view cone, in clear sight, and not Obfuscated
    // from it.
    // `line_of_sight` false: what is between is not asked.
    bool sees_player(World& world, EntityId npc, bool line_of_sight = true);
    // FInViewCone alone (the troika's, 0x102b4540, on FinViewCone3dNew):
    // the player within the NPC's view cone (or a camera's), as its senses
    // and the player's stealth have it, however far and whatever is between.
    bool player_in_view_cone(World& world, EntityId npc);
    // Whether a zombie sees the player it has for its enemy
    // (GatherEnemyConditions' COND_SEE_ENEMY, 0x10270cba): in its view cone
    // and not Obfuscated (CNPC_VZombie::FVisible, 0x103e0bc0), however far
    // and whatever is between.
    bool zombie_sees_enemy(World& world, EntityId npc);
    // FInViewCone on anything else: `point` within the NPC's own view cone
    // (unshrunk: stealth shrinks it for the player only), however far and
    // whatever is between.
    bool in_view_cone_of(World& world, EntityId npc, const formats::Vec3& point);
    // Whether an NPC sees a place: within its view cone (its own, unshrunk)
    // and in clear sight from its eyes through NPCs and the player (what
    // stands at the place): the static acts' test (0x1028ebc0).
    bool sees_place(World& world, EntityId npc, const formats::Vec3& place);
    // Whether an NPC hears a noise: within its volume times the NPC's
    // hearing (less stealth's hearing distance for the player's), and,
    // when occludable, nothing solid between.
    bool hears(World& world, EntityId npc, const Noise& noise);

    // An NPC out of the idle state: alerted by a noise, or fighting.
    void set_alert(EntityId npc, bool alert);
    bool alert(EntityId npc) const {
        const auto it = alert_.find(npc);
        return it != alert_.end() && it->second;
    }
    // An NPC fighting (alert too): it sees the player as far as it looks,
    // not just its seek distance, until its enemy slips out of sight
    // (vampire.dll 0x102b4760; docs/scripting/perception.md).
    void set_fighting(EntityId npc, bool fighting);
    // Its senses' keyvalues changed (TweakParam VISION, HEARING,
    // NPCPERCEPTION): worked out anew at its next look (0x1028fb70).
    void forget_senses(EntityId npc) { senses_.erase(npc); }
    bool fighting(EntityId npc) const { return fights_.contains(npc); }
    // Struck by the player: the NPC sees it through stealth for 5 s.
    void struck_by_player(World& world, EntityId npc);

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
    // A fight's hold on its enemy (m_bEnemyWentOccluded and where it was
    // last seen).
    struct Fight {
        formats::Vec3 last_seen{};
        bool seen = false;
        bool slipped = false;
    };
    std::map<EntityId, Fight> fights_;
    // Until when each NPC sees the player through stealth, struck or shot at
    // (m_flStealthVisionOverrideTime).
    std::map<EntityId, double> sees_until_;
    double next_think_ = 0;
    std::uint32_t actions_ = 0;
    std::uint32_t bits_ = 0;
    bool stealth_kill_ = false;
    bool cover_ = true;
    // When a broken cover may come back (+0x14e0: set as it breaks, 0 none).
    double cover_back_at_ = 0;
    std::optional<CoverBreak> cover_broken_;
    bool stealth_attack_ = false;
    bool cover_regained_ = false;
    std::optional<bool> lurking_change_;
    bool was_airborne_ = false;
};

} // namespace openbl::sim
