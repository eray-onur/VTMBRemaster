#pragma once

// Ming Xiao in ch_temple_4 (npc_VMingXiao, vampire.dll's CNPC_VMingXiao;
// docs/scripting/ming_xiao.md): what the simulation keeps of her fight.
// sim::Npc holds her state (MingXiaoState) and saves it; game::MingXiao
// runs the fight on it.

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/script_host.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <string_view>
#include <vector>

namespace openbl::sim {

class Npc;
class World;
struct HurtFrom;

// npc_VMingXiao: Ming Xiao, the double of her change, and her proxies.
bool ming_xiao_class(std::string_view classname);
// npc_VMingXiaoTentacle: a severed tentacle, then a grub.
bool ming_xiao_tentacle_class(std::string_view classname);

// rules.txt's Ming_Xiao_Info (read at 0x101e72dd), with the code's own
// defaults (most of them the values the shipped file has commented out).
// Each TentacleCountDependent value is a base and a delta, the delta
// counted once for each tentacle she has lost (6 less those connected).
struct MingXiaoRules {
    struct Scaled {
        float base = 0, delta = 0;
        float at(int connected) const { return base + delta * static_cast<float>(6 - connected); }
    };
    // General. A tentacle's hit points as she spawns and once regrown.
    float tentacle_hp_initial = 200, tentacle_hp_regrown = 160;
    // The % chance, as she picks a schedule, that she looks for a pillar to throw.
    int throw_chance = 60;
    // Between charges: with 3 tentacles or more, with fewer.
    float charge_reset_normal = 10, charge_reset_desperate = 10;
    // A proxy's playback rates, and its time between spits.
    float proxy_speed_general = 1.4f, proxy_speed_attack = 2, proxy_speed_movement = 2;
    float proxy_spit_time = 16;
    // Her body's damage divided (more than 2 tentacles on); a melee
    // weapon's multiplied; the % chance a melee blow on her body hits a
    // tentacle.
    float nohit_damage_divide = 4, melee_damage_scalar = 2;
    int melee_tentacle_hit_percent = 20;
    // Between a front tentacle's blows, and a middle one's.
    float front_time_long = 8, front_time_medium = 5, front_time_short = 8;
    float middle_time_medium = 4, middle_time_short = 1.5f;
    // Her yaw speeds.
    float turn_speed_normal = 6, turn_speed_attack = 2;
    // TentacleCountDependent: her playback rates; after a proxy is killed,
    // before the next; between her spits; the front and middle tentacles'
    // times multiplied; between throws, the player far (over 200) or near.
    Scaled speed_general{1, 0}, speed_attack{1.4f, 0.05f}, speed_movement{1.6f, 0.05f};
    Scaled proxy_respawn{6, -1};
    Scaled spit_time{15, -1};
    Scaled attack_scalar{1, -0.2f};
    Scaled throw_far{16, -3}, throw_near{30, -7};

    static MingXiaoRules from_rules_txt(const formats::KvDocument& doc);
};

// Her tentacles, as her code numbers them (and her model's body parts 1 to
// 6 order them): 0 front right, 1 front left, 2 middle right, 3 middle
// left, 4 back right, 5 back left.
inline constexpr int kMingTentacles = 6;

// The bone each tentacle grows from (her table at 0x106433ac, looked up at
// 0x10398680): 0 "Bip01 R Forearm", 1 "Bip01 L Forearm", 2 and 3 the
// "...ForearmPiercing", 4 and 5 the "...ForearmThrowing"; any other number
// the first. Its burst plays there as it is severed, and the severed
// tentacle is put by it.
std::string_view ming_xiao_tentacle_bone(int tentacle);
// The maker of her severed tentacles (an npc_maker by that name; 0x10390d00).
inline constexpr std::string_view kMingTentacleMaker = "TentacleGenerator";
// MING_XIAO_TENTACLE_HULL (hull 17, 0x102d5a90): a severed tentacle's once
// it turns into a grub, and the space her Sever looks for to put one in.
inline constexpr formats::Vec3 kMingTentacleHullMins{-13, -13, 0};
inline constexpr formats::Vec3 kMingTentacleHullMaxs{13, 13, 30};
inline constexpr std::size_t kMingTentacleHull = 17; // Its index in the node graphs' hulls.

// CNPC_VMingXiao's own fields (its datadesc, 0x10642e88), as her Spawn
// (0x103927a0) sets them. Times are the world's.
struct MingXiaoState {
    static constexpr double kNever = std::numeric_limits<double>::infinity(); // FLT_MAX: no regrowth due.
    // m_hParentMingZhao: a proxy's Ming Xiao. m_iTentacleID: the tentacle
    // a proxy rose from; -1 Ming herself.
    EntityId parent = kNoEntity;
    int tentacle_id = -1;
    // m_rbProxyRegistered, m_rhProxies (kNoEntity: none), m_flProxyReadyTimer.
    std::array<bool, kMingTentacles> proxy_registered{};
    std::array<EntityId, kMingTentacles> proxies{};
    double proxy_ready = 0;
    // m_rhSeveredTentacles: each severed one's npc_VMingXiaoTentacle.
    std::array<EntityId, kMingTentacles> severed{};
    // m_flSpitAttackTimer: her next spit not before.
    double spit_timer = 0;
    // m_rflAttackTimers, m_rflHitPoints, m_rflRegrowTimers (shown again from then).
    std::array<double, kMingTentacles> attack_timers{};
    std::array<float, kMingTentacles> hit_points{};
    std::array<double, kMingTentacles> regrow_timers{};
    // When each tentacle's regrowth gesture began (Regrow's AddGesture of
    // ACT_TENTACLE_REGROW_*: an overlay layer of hers, saved with her);
    // kNever: none. game::MingXiao forgets one once it is over.
    std::array<double, kMingTentacles> regrow_gestures{};
    // m_iConnectedTentacleCount; m_iSeveredTentacleMask (bit i: tentacle i
    // gone); m_eLastLostTentacle (her Spawn leaves it 0).
    int connected = kMingTentacles;
    std::uint32_t severed_mask = 0;
    int last_lost = 0;
    // m_flIdealRange: HOLD_DISTANCE's. m_flChargeReadyTime. m_bBlockedByFriend.
    float ideal_range = 300;
    double charge_ready = 0;
    bool blocked_by_friend = false;
    // m_iCoordinateTentacleID: CoordinateTroops' turn. m_bPlayedDeathAnim:
    // the killing blow taken, the death schedule begun (Die, 0x10395c70).
    int coordinate_id = 0;
    bool played_death_anim = false;
    // Dying (the life state Die sets: its death schedule plays out, and
    // its second Event_Killed kills it), and who struck the killing blow.
    bool dying = false;
    EntityId killer = kNoEntity;
    // Blood Boil's hit on her or a proxy (SCHED_TROIKA_D_BLOODBOIL_EXPLODE,
    // which her TranslateSchedule, 0x10394570, makes
    // SCHED_VMING_XIAO_D_BLOODBOIL_EXPLODE), for game::MingXiao to play
    // out; it ends in her death (ming_xiao_blood_boil).
    bool blood_boil = false;
    // Her throws (docs/scripting/ming_xiao.md#her-throws): m_hThrowObject,
    // the prop she goes for or holds; m_eThrowingTentacle, the back tentacle
    // (4 or 5) that takes it; m_vecPickupTargetPos, where she stands to take
    // it; m_vecPickupSavedForward, her facing as she chose it, kept on the
    // way; m_hPhysicsAnimlink: the prop a phys_animlink of hers holds to
    // that tentacle (game::MingXiao keeps the physics link going while it
    // does; kNoEntity none), which a failed task can leave held after
    // m_hThrowObject is cleared; m_eThrowableObjectMode.
    enum ThrowMode { ThrowNone = 0, ThrowPathing = 1, ThrowGrabbing = 2, ThrowCarrying = 3, ThrowThrowing = 4 };
    EntityId throw_object = kNoEntity;
    int throwing_tentacle = 0;
    formats::Vec3 pickup_target{}, pickup_forward{};
    EntityId animlink = kNoEntity;
    int throw_mode = ThrowNone;
    // StartIgnoringCollision (CBaseAnimating, 0x1008bb70) of the prop she
    // chose, and when it stops (kNever while she goes for it or holds it;
    // 0.75 s after she lets go: 0x102c43b0): she and it pass through each other.
    EntityId ignoring = kNoEntity;
    double ignoring_until = 0;
    // m_LastHitGroup (CBaseCombatCharacter's, +0x1594): the hit group the
    // last traced blow on her met. Of all the NPCs only her damage code
    // reads it, so OpenBL keeps it here.
    std::int32_t last_hit_group = 0;

    // What her damage did, for game::MingXiao to play out (kept until it
    // takes them; not saved).
    struct Event {
        enum class Kind {
            // A tentacle still on struck: Ming_xiao_tentacle_damage_emitter
            // where the blow landed (`at`), facing as she does.
            TentacleStruck,
            // Sever (0x10397410): SCHED_HIT_IN_TENTACLE, the prop it carries
            // dropped, Ming_xiao_tentacle_burst_emitter at its bone, and the
            // severed tentacle made by it (`made`: her mask already says it
            // is gone; without the maker nothing is made and it stays on).
            Severed,
            // Her head struck with two tentacles on or fewer:
            // SCHED_HIT_IN_HEAD and the prop she carries dropped.
            HeadStruck,
        };
        Kind kind = Kind::TentacleStruck;
        int tentacle = -1;
        formats::Vec3 at{};
        bool made = false;
    };
    std::vector<Event> events;

    MingXiaoState() {
        proxies.fill(kNoEntity);
        severed.fill(kNoEntity);
        regrow_timers.fill(kNever);
        regrow_gestures.fill(kNever);
    }
    // IsProxy (0x10398870).
    bool proxy() const { return tentacle_id != -1; }
    // IsTentacleConnected (0x10398000).
    bool connected_tentacle(int i) const { return (severed_mask & (1u << i)) == 0; }
    // Her body value (0x10398800): her severed mask, so bit i hides
    // tentacle i (docs/scripting/ming_xiao.md#her-body-groups).
    std::int32_t body() const { return static_cast<std::int32_t>(severed_mask); }
};

// A severed tentacle's own fields (CNPC_VMingXiaoTentacle's datadesc,
// 0x106474f0; docs/scripting/ming_xiao.md#the-severed-tentacle), as its
// Spawn (0x1039c380) and her Sever set them. Times are the world's.
struct MingXiaoTentacleState {
    // m_ePhase: the flopping tentacle, turning into a grub, the grub,
    // rising into a proxy.
    enum Phase { Tentacle = 0, TentacleToGrub = 1, Grub = 2, GrubToProxy = 3 };
    // m_hMingXiao, whose it is, and m_iTentacleID, which of hers it was.
    EntityId mother = kNoEntity;
    int tentacle_id = -1;
    int phase = Tentacle;
    // m_flPhaseExpireTimer: the phase is over then (0: not yet set; its
    // SelectSchedule sets it).
    double phase_expire = 0;
    // m_flFailedEvadeTimer (nothing the original runs sets it: it stays 0),
    // m_flUpdateEvadeTimer, m_flHideReadyTimer.
    double failed_evade = 0, update_evade = 0, hide_ready = 0;
    // m_vecScatterCenter, and COND_VMING_XIAO_TENTACLE_SCATTER (Ming's
    // CoordinateTroops sets both: 0x1039ef90).
    formats::Vec3 scatter_center{};
    bool scatter = false;
    // m_bHitGroundSound: its landing heard; m_bPlayedDeathAnim: its death
    // begun (Die, 0x1039e970).
    bool hit_ground = false;
    bool played_death_anim = false;
    // The hull CHANGE_MODEL gave it (m_HullType; its constructor's 0, the
    // human one, until then): kMingTentacleHull, or kMingXiaoHull rising
    // into a proxy.
    std::size_t hull = 0;
    // Dying (m_lifeState LIFE_DYING, its Event_Killed's) since its killing
    // blow, by `killer`; game::MingXiaoTentacle plays the death out.
    bool dying = false;
    EntityId killer = kNoEntity;
    // SCHED_VMING_XIAO_TENTACLE_TAKE_HIT forced by its damage
    // (OnTakeDamage_Alive's SetSchedule), for game::MingXiaoTentacle
    // (not saved).
    bool take_hit = false;
};

// A severed tentacle's damage (CNPC_VMingXiaoTentacle::OnTakeDamage_Alive,
// 0x1039e890, then the base's): its hide timer cleared and TAKE_HIT forced.
// A blow that leaves it no hit points (its first: the death not begun) is
// its Event_Killed (0x1039e900): its death begins, invincible from then on
// (Die, 0x1039e970). `dying` says so: *OpenBL's*, its health keeps a point
// until game::MingXiaoTentacle's death schedule ends with World::kill_npc,
// as the original's TASK_DIE ends it. World::hurt_npc asks it.
struct MingXiaoTentacleHurt {
    bool dying = false;
};
MingXiaoTentacleHurt ming_xiao_tentacle_take_damage(World& world, Npc& npc, float points, EntityId attacker);
// Her severed tentacle `tentacle` gone for good (0x10397930, as its
// OnSeveredTentacleDied, 0x103979d0, calls it when it is the one she has
// for it): no severed tentacle, nor a proxy registered or alive for it;
// its hit points TentacleHPRegrown; its next blow not before 10 s from now;
// regrown 1 s from now; and its regrowth gesture begun now (AddGesture,
// 0x100991b0, of ACT_TENTACLE_REGROW_FRONT_RIGHT + `tentacle`, autokilled:
// begun again if it plays still).
void ming_xiao_tentacle_lost(World& world, Npc& ming, int tentacle);
// The activity of tentacle `i`'s regrowth gesture (0x1124 + i:
// ACT_TENTACLE_REGROW_FRONT_RIGHT, _FRONT_LEFT, _MID_RIGHT, _MID_LEFT,
// _BACK_RIGHT, _BACK_LEFT).
std::string_view ming_xiao_regrow_activity(int i);
// Her think's regrowth (CNPC_VMingXiao::NPCThink, 0x10394bd8; not a
// proxy's): each tentacle whose regrowth time has passed is on again, its
// time no longer due, her count, body value and ideal range with it.
// Returns whether any came back.
bool ming_xiao_regrow(World& world, Npc& ming);

// The maker of her proxies (an npc_maker by that name; cached at 0x1093bc54).
inline constexpr std::string_view kMingProxyMaker = "ProxyGenerator";
// The hint type a grub goes to to rise into a proxy where there is room
// (FIND_TRANSFORM_PATH: ch_temple_4's twelve info_hint "TransformHint").
inline constexpr int kMingTransformHint = 19000;
// RequestProxy (0x10397b40): may her severed tentacle `grub` rise into a
// proxy? Her proxy time come (m_flProxyReadyTimer), `grub` the severed
// tentacle she has for its tentacle, and then yes if it is registered for
// a proxy already; else only while no tentacle of hers has a proxy alive
// or registered, and then it is registered.
bool ming_xiao_request_proxy(World& world, Npc& ming, EntityId grub);
// SpawnProxy (0x10397c70): `grub` the severed tentacle she has for its
// tentacle and registered, her ProxyGenerator makes a proxy, forced
// (0x10310cf0: MakeNPC(true), then put at the grub's place), facing as the
// grub does: an npc_VMingXiao of her template's line (MingXiaoProxy), the
// proxy for that tentacle, its tentacle the grub's, its parent her, changed
// (m_bHasTransformed). Then it thinks at once (vt+0x998) and is handed her
// enemy (game::MingXiao). The proxy, else kNoEntity.
EntityId ming_xiao_spawn_proxy(World& world, Npc& ming, Npc& grub);
// OnProxyKilled (0x10397a50), from a proxy's second Event_Killed: her next
// proxy not before ProxyRespawnTime by her tentacles (at least 0) from now;
// and the proxy she has for its tentacle this one, that tentacle lost for
// good (ming_xiao_tentacle_lost).
void ming_xiao_proxy_killed(World& world, Npc& ming, EntityId proxy);
// Her or a proxy's killing blow (CNPC_VMingXiao::Event_Killed, 0x10395ba0,
// its death not begun): ming_xiao_die. True if this blow began it
// (*OpenBL's:* the health keeps a point until game::MingXiao's death
// schedule ends with World::kill_npc, as the tentacle's; and she must have
// changed into the monster: before, OpenBL's death of an NPC takes her).
// World::hurt_npc asks it.
bool ming_xiao_take_killing_blow(World& world, Npc& npc, float points, EntityId attacker);
// Die (0x10395c70): SCHED_VMING_XIAO_DIE_PROXY for a proxy, else
// SCHED_VMING_XIAO_DIE (game::MingXiao's, by `dying`); its death begun
// (m_bPlayedDeathAnim), dying, invincible.
void ming_xiao_die(World& world, Npc& npc, EntityId killer);
// ming_xiao_grub_death (a cvar of the original's, 1; always on here): read in
// her second Event_Killed (0x10395be2), not a proxy's.
inline constexpr bool kMingGrubDeath = true;
// Her second Event_Killed with ming_xiao_grub_death: each severed tentacle
// of hers whose death has not begun begins it (0x10397e90, each one's
// 0x1039ea60: its Die), and each proxy of hers likewise (0x10397f00, each
// one's 0x10395ce0: ming_xiao_die). Their deaths play out as their own.
void ming_xiao_kill_brood(World& world, Npc& ming);
// A severed tentacle's Die (0x1039e970), its death not begun: dying (its
// death schedule by its phase, game::MingXiaoTentacle's), its death begun
// and invincible.
void ming_xiao_tentacle_die(World& world, Npc& tentacle, EntityId killer);
// Blood Boil's SCHED_TROIKA_D_BLOODBOIL_EXPLODE (Hit_Human's, by
// disciplinetgt_004: a proxy's DisciplineStrata 4 and a severed tentacle's
// 1 come to it; Ming herself, strata 6, takes Hit_Strata_6's damage and no
// schedule) on one of hers, as their TranslateSchedule makes it theirs:
// her or a proxy's SCHED_VMING_XIAO_D_BLOODBOIL_EXPLODE (0x16f; `blood_boil`
// for game::MingXiao: SUPERNATURAL_ACT 2, a wait of 3 s and up to 2 more,
// then VMING_XIAO_FORCED_DEATH, 0x10395ce0: ming_xiao_die unless its death
// has begun); a severed tentacle's _TENTACLE_D_BLOODBOIL_EXPLODE (0x16d:
// SUPERNATURAL_ACT 2, then TENTACLE_FORCED_DEATH, 0x1039ea60: its Die
// unless begun). True if it is one of hers.
bool ming_xiao_blood_boil(World& world, Npc& npc);

// Her HealthToPercent (CNPC_VMingXiao, vtable +0x570, 0x103970d0), what
// her boss bar shows: her body's share and her tentacles' blended by the
// body's health left. M her Max_Health, S her Health (the damage taken), H
// m_iMaxHealth (the scale, 100); B = int(TentacleHPInitial x 6 x 0.25),
// q the sum of int(0.25 x hit points) over her connected tentacles;
// X = H(M-S)/M, Y = H((M-S) + q)/(M + B), both whole numbers, r = (M-S)/M:
// int(X(1-r) + Yr). (The base's, 0x1032fe60: H(M-S)/M.)
int ming_xiao_health_percent(const MingXiaoRules& rules, const MingXiaoState& state, int max_health, int damage,
                             int scale = 100);

// Her ideal range (0x103986b0): 400 for each front tentacle connected and
// 300 for each middle one, over twice their number; 300 with none.
float ming_xiao_ideal_range(const MingXiaoState& state);
// GetAttackDelay (0x103983d0): a tentacle's time between blows, by the
// player's distance. Front: Medium over 150, else Short (its Long is read
// for over 200 and thrown away); middle: Medium over 150, else Short; both
// times max(0, the scalar). Back: the far throw time over 200, else the
// near, at least 0. Any other: 20.
float ming_xiao_attack_delay(const MingXiaoRules& rules, const MingXiaoState& state, int tentacle,
                             float player_distance);
// Her time between spits (0x10397f70): a proxy's ProxySpitAttackTime, else
// SpitAttackTime by her tentacles, at least 0.
float ming_xiao_spit_delay(const MingXiaoRules& rules, const MingXiaoState& state);

// The tentacle a blow struck (0x10395650): -2 her head, -1 her body, else
// the tentacle, on or not. By her last hit group: 1 the head, 2 and 3 the
// body, 4 to 9 a tentacle's (4 front left, 5 front right, 6 back left, 7
// back right, 8 middle left, 9 middle right), any other the body. A melee
// weapon's blow (0x103952b0): the head the head; an arm's group the first
// tentacle still on from it back along that side (4: 1, 3, 5; 5: 0, 2, 4;
// 8: 3, 5; 9: 2, 4; 6 and 7 only their own), else the body; the body or no
// group, a roll of 0 to 99 under MeleeTentacleHitPercent the first still on
// of 1, 0, 3, 2, 5, 4, else the body.
int ming_xiao_struck_tentacle(const MingXiaoRules& rules, const MingXiaoState& state, bool melee,
                              std::mt19937& rng);
// What her body takes of `damage` not on a tentacle still on (0x10395750):
// its whole points over NohitDamageDivide, whole points again, at least 1.
float ming_xiao_body_damage(const MingXiaoRules& rules, float damage);

// Her damage code (OnTakeDamage_Alive, 0x10395ae0, before the base's): `points` of
// damage that came as `from` says; what her health takes is returned, and
// `floater` set when her code floats a number of its own in place of the
// base's (docs/scripting/ming_xiao.md#her-damage). A proxy's goes to the base
// as it is. World::hurt_npc asks it.
struct MingXiaoHurt {
    float health = 0;
    std::optional<int> floater;
};
MingXiaoHurt ming_xiao_take_damage(World& world, Npc& npc, float points, const HurtFrom& from);

} // namespace openbl::sim
