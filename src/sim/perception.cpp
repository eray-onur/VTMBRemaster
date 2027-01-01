#include "openbl/sim/perception.hpp"

#include "openbl/sim/collision.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/ming_xiao.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/npc_camera.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/security_camera.hpp"
#include "openbl/sim/sheriff.hpp"
#include "openbl/sim/stealth_kill.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/sim/zombie.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace openbl::sim {
namespace {

constexpr std::array<std::string_view, 34> kNoiseNames = {
    "PLAYER_FOOTSTEP_SNEAK",     "PLAYER_FOOTSTEP_WALK",     "PLAYER_FOOTSTEP_RUN",
    "PLAYER_JUMP",               "PLAYER_LAND_SOFT",         "PLAYER_LAND_HARD",
    "PLAYER_AGGRESSIVE_FEED",    "PLAYER_GUNSHOT_BASE",      "PLAYER_GUNSHOT_PISTOL",
    "PLAYER_GUNSHOT_MACHINEGUN", "PLAYER_GUNSHOT_SNIPER",    "PLAYER_GUNSHOT_GENERIC",
    "PLAYER_GUNSHOT_SHOTGUN",    "PLAYER_GUNSHOT_SHOTGUN2",  "BULLET_IMPACT",
    "MELEE_IMPACT",              "GRENADE_PRE_DETONATE",     "GRENADE_EXPLOSION",
    "GRENADE_BOUNCE",            "MISSILE_EXPLOSION",        "HOMING_GRENADE_EXPLOSION",
    "MOLOTOV_GRENADE_EXPLOSION", "PATH_GRENADE_EXPLOSION",   "SCANNER_GRENADE_EXPLOSION",
    "BOTTLE_BREAK",              "NPC_TAKE_DAMAGE",          "NPC_FLEE",
    "NPC_DISCIPLINE_ALERT",      "PHYSICS_SOFT",             "PHYSICS_MEDIUM",
    "PHYSICS_LOUD",              "DOOR_STEALTH",             "DOOR_NORMAL",
    "EXPLOSION",
};

// What stops sight (CAI_Senses' FVisible: 0x2804091, windows and grates
// see-through) and what stops a noise (the world).
constexpr std::int32_t kSightMask = 0x2804091;
constexpr std::int32_t kNoiseMask = contents::Solid | contents::Moveable;

// How far an NPC looks (CAI_Senses' m_LookDist: 3072, set by its
// constructor, 0x1027cc50).
constexpr float kLookDistance = 3072;
// A fighting NPC's enemy out of sight and this far from where it was last
// seen has slipped away (SetEnemyOccluded, 0x10270180: 4096 squared).
constexpr float kSlipDistance = 64;
// Struck by its enemy, an NPC sees it through stealth this long; hearing its
// gunfire, this long (m_flStealthVisionOverrideTime, 0x1028e8b0, from
// 0x102bef8f and 0x102b3c7d).
constexpr double kStruckSees = 5;
constexpr double kGunfireSees = 1;
// A player's noise falls this many units a second to a quieter one
// (vampire.dll 0x1016b480).
constexpr float kNoiseDecay = 250;
// Seen this recently breaks Obfuscate's cover (0x10146e20).
constexpr double kSeenBreaks = 5;
// Closer than this to an NPC standing (feet to feet) the player touches it:
// both hulls 16 units wide each side, and a little.
constexpr float kTouch = 34;
// Over the ground, above this the player's activity is a moving one
// (SetAnimation, 0x10164b1d).
constexpr float kMoving = 5;
float length(const formats::Vec3& v) {
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

formats::Vec3 sub(const formats::Vec3& a, const formats::Vec3& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

float dot(const formats::Vec3& a, const formats::Vec3& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

float cell(const std::vector<std::vector<float>>& grid, int row, int column, float fallback) {
    if (row < 0 || row >= static_cast<int>(grid.size())) {
        return fallback;
    }
    const auto& r = grid[static_cast<std::size_t>(row)];
    return column >= 0 && column < static_cast<int>(r.size()) ? r[static_cast<std::size_t>(column)] : fallback;
}

// Where the NPC faces: its yaw (its "angles" and the turn it has made since,
// Entity::yaw).
formats::Vec3 npc_forward(const Entity& npc) {
    const float y = npc.yaw() * 3.14159265f / 180.0f;
    return {std::cos(y), std::sin(y), 0};
}

formats::Vec3 player_centre(const Player& p) {
    const formats::Vec3 f = p.feet();
    return {f[0], f[1], f[2] + p.maxs()[2] / 2};
}

// A point on (or just by) the player's box.
bool within(const formats::Vec3& point, const Player& p) {
    const formats::Vec3 f = p.feet(), lo = p.mins(), hi = p.maxs();
    for (int i = 0; i < 3; ++i) {
        if (point[i] < f[i] + lo[i] - 1 || point[i] > f[i] + hi[i] + 1) {
            return false;
        }
    }
    return true;
}

bool alive_npc(World& world, EntityId id) {
    const Entity* e = world.entity(id);
    if (!e || e->removed() || e->hidden() || e->think_disabled() || !npc_character_class(e->classname())) {
        return false;
    }
    const Character* c = world.character(id);
    return c && !dead(*c);
}

// A camera that looks (openbl/sim/npc_camera.hpp): there, shown and
// thinking. It has no body to die.
bool looking_camera(World& world, EntityId id) {
    const Entity* e = world.entity(id);
    return e && !e->removed() && !e->hidden() && !e->think_disabled() && camera_npc_class(e->classname()) &&
           dynamic_cast<const NpcCamera*>(e);
}

// An npc_VCameraSecurity looks through its security camera: true for one,
// with `through` that camera (null if it has none: it sees nothing).
bool looks_through(const World& world, const Entity& npc, const SecurityCamera*& through) {
    through = nullptr;
    if (!security_camera_npc_class(npc.classname())) {
        return false;
    }
    if (const auto* camera = dynamic_cast<const NpcCamera*>(&npc)) {
        through = camera->linked_camera(world);
    }
    return true;
}

} // namespace

formats::Vec3 npc_eye(const World& world, const Entity& npc) {
    // SetDefaultEyeOffset (0x10274ca0): its model's eye position (a
    // citizen's 68.4 units up, the first Tzimisce creation's 100); with none
    // (zero: the Tzimisce runners'), three quarters of the way up its
    // collision box, mins and maxs added times 0.75, its normal hull's as
    // it starts (a runner's 18, below a pipe's roof, crawling or not). Added
    // to where it stands now, not rotated (Source's EyePosition: the origin
    // plus the view offset). A camera's is its origin: its null.mdl has
    // neither, and its hull is never sized (CNPC_VCamera's Spawn).
    const formats::Vec3 o = npc.position();
    formats::Vec3 offset{};
    if (camera_npc_class(npc.classname())) {
        return o;
    }
    if (const auto eye = world.model_eye(std::string(npc.value("model")))) {
        offset = *eye;
    } else {
        const NpcHull hull = npc_hull(npc.classname());
        for (int k = 0; k < 3; ++k) {
            offset[k] = (hull.mins[k] + hull.maxs[k]) * 0.75f;
        }
    }
    return {o[0] + offset[0], o[1] + offset[1], o[2] + offset[2]};
}

std::string_view noise_type_name(NoiseType type) {
    const auto i = static_cast<std::size_t>(type);
    return i < kNoiseNames.size() ? kNoiseNames[i] : std::string_view();
}

NoiseClass noise_class(NoiseType type) {
    switch (type) {
    case NoiseType::PlayerFootstepSneak:
    case NoiseType::PlayerFootstepWalk:
    case NoiseType::PlayerFootstepRun:
    case NoiseType::PlayerJump:
    case NoiseType::PlayerLandSoft:
    case NoiseType::PlayerLandHard:
        return NoiseClass::Player;
    case NoiseType::PlayerAggressiveFeed:
    case NoiseType::NpcTakeDamage:
    case NoiseType::NpcFlee:
    case NoiseType::NpcDisciplineAlert:
        return NoiseClass::Danger;
    case NoiseType::PlayerGunshotBase:
    case NoiseType::PlayerGunshotPistol:
    case NoiseType::PlayerGunshotMachinegun:
    case NoiseType::PlayerGunshotSniper:
    case NoiseType::PlayerGunshotGeneric:
    case NoiseType::PlayerGunshotShotgun:
    case NoiseType::PlayerGunshotShotgun2:
    case NoiseType::GrenadeExplosion:
    case NoiseType::MissileExplosion:
    case NoiseType::HomingGrenadeExplosion:
    case NoiseType::MolotovGrenadeExplosion:
    case NoiseType::PathGrenadeExplosion:
    case NoiseType::ScannerGrenadeExplosion:
    case NoiseType::Explosion:
        return NoiseClass::Combat;
    case NoiseType::BulletImpact:
    case NoiseType::MeleeImpact:
        return NoiseClass::BulletImpact;
    case NoiseType::GrenadePreDetonate:
        return NoiseClass::Flinch;
    case NoiseType::GrenadeBounce:
    case NoiseType::BottleBreak:
    case NoiseType::PhysicsSoft:
    case NoiseType::PhysicsMedium:
    case NoiseType::PhysicsLoud:
    case NoiseType::DoorStealth:
    case NoiseType::DoorNormal:
        return NoiseClass::World;
    }
    return NoiseClass::World;
}

NoiseLevel noise_level(const formats::SoundVolumeTable& table, NoiseType type) {
    const auto it = table.types.find(std::string(noise_type_name(type)));
    if (it == table.types.end() || it->second < 0 || it->second >= static_cast<int>(table.volumes.size())) {
        return {};
    }
    const auto level = static_cast<std::size_t>(it->second);
    return {table.volumes[level], level < table.occludable.size() && table.occludable[level]};
}

int stealth_light_level(const formats::StealthTables& tables, float light) {
    // The first level whose bound the light is above (vampire.dll 0x10351b80):
    // full light 0, darkness the last.
    if (light >= 1) {
        return 0;
    }
    int level = 0;
    while (level < 10 && level < static_cast<int>(tables.light_range.size()) &&
           !(light > tables.light_range[static_cast<std::size_t>(level)])) {
        ++level;
    }
    return level;
}

PlayerStealth player_stealth(const formats::StealthTables& tables, float light, int sneaking, bool sneak,
                             bool torch) {
    PlayerStealth s;
    s.sneaking = std::clamp(sneaking, 0, 10);
    if (!sneak) {
        s.cone = cell(tables.vision_cone_scalar, 0, 0, 1);
        s.hearing = tables.hearing_distance.empty() ? 0 : tables.hearing_distance.front();
        return s;
    }
    s.light = stealth_light_level(tables, torch ? 1.0f : light);
    s.vision = cell(tables.vision_scalar, s.light, s.sneaking, 1);
    s.cone = cell(tables.vision_cone_scalar, s.light, s.sneaking, 1);
    s.hearing = s.sneaking < static_cast<int>(tables.hearing_distance.size())
                    ? tables.hearing_distance[static_cast<std::size_t>(s.sneaking)]
                    : 0;
    return s;
}

NpcSenses npc_senses(const Rules& rules, const Entity& npc) {
    NpcSenses s;
    // npc_perception: 1..10 (vampire.dll 0x1029aa10 clamps and complains).
    if (const auto p = npc.value("npc_perception"); !p.empty()) {
        s.perception = std::clamp(std::atoi(std::string(p).c_str()), 1, 10);
    }
    s.seek = rules.table("Inspection_Vision_Distances", s.perception, s.seek);
    s.hearing = rules.table("Inspection_Hearing_Scalars", s.perception, s.hearing);
    // -1 (the default): the tables'.
    if (const auto v = npc.value("vision"); !v.empty() && std::strtof(std::string(v).c_str(), nullptr) != -1.0f) {
        s.seek = std::strtof(std::string(v).c_str(), nullptr);
    }
    if (const auto h = npc.value("hearing"); !h.empty() && std::strtof(std::string(h).c_str(), nullptr) != -1.0f) {
        s.hearing = std::strtof(std::string(h).c_str(), nullptr);
    }
    if (const auto name = npc.value("stattemplate"); !name.empty()) {
        const formats::CharTemplate t = formats::resolve_char_template(rules.templates, name);
        s.true_sight = std::atoi(std::string(formats::vdata_field(t.general, "HasTrueSight")).c_str()) != 0;
        s.true_sight_distance =
            std::strtof(std::string(formats::vdata_field(t.general, "TrueSightVisionDistance")).c_str(), nullptr);
    }
    return s;
}

bool in_view_cone(const formats::Vec3& eye, const formats::Vec3& forward, const formats::Vec3& target, float fov,
                  float cone_scale) {
    // In front at all.
    if (!(dot(forward, sub(target, eye)) > 0)) {
        return false;
    }
    // Then from 40 units behind the eye.
    const formats::Vec3 from{eye[0] - forward[0] * 40, eye[1] - forward[1] * 40, eye[2] - forward[2] * 40};
    formats::Vec3 d = sub(target, from);
    const float len = length(d);
    if (len <= 0) {
        return true;
    }
    d = {d[0] / len, d[1] / len, d[2] / len};
    return dot(forward, d) * cone_scale > fov;
}

float light_at(const World& world, const formats::Vec3& point, std::span<const float> styles, float slack) {
    using formats::BspLightType;
    const formats::BspFile& bsp = world.bsp();
    if (bsp.leafs.empty()) {
        return 0;
    }
    const std::int32_t cluster = bsp.leafs[bsp.leaf_at(point)].cluster;
    if (cluster < 0) {
        return 0; // Outside the visible world.
    }
    const bool vis = cluster < bsp.visibility.clusters;
    const std::vector<std::uint8_t> pvs = vis ? bsp.visibility.decompress(cluster) : std::vector<std::uint8_t>{};
    // The trace's mask, 0x4191 (solid, slime, opaque, the fog test,
    // moveable), and its filter (0x200a55d0): the world and the static props
    // without STATIC_PROP_NO_SHADOW, no other entity.
    constexpr std::int32_t kMask = contents::Solid | 0x10 | 0x80 | 0x100 | contents::Moveable | contents::SkipShadowless;
    std::array<float, 3> sum{};
    bool sun_tried = false;
    // The lights that would add something, each with what it adds unless its
    // line is blocked: the lines are traced last, for they are the cost.
    struct Lit {
        const formats::BspWorldLight* light;
        float scale;
        float adds;
    };
    static thread_local std::vector<Lit> lit;
    static thread_local std::vector<float> least;
    lit.clear();
    for (const formats::BspWorldLight& light : bsp.world_lights) {
        if (light.cluster < 0 || light.type == BspLightType::SkyAmbient) {
            continue;
        }
        if (light.type == BspLightType::Sky) {
            // Only the first sun is tried, seen or not.
            if (sun_tried) {
                continue;
            }
            sun_tried = true;
            constexpr float kReach = 56755.84f; // 0xc75db3d7, negated.
            const formats::Vec3 end{point[0] - light.normal[0] * kReach, point[1] - light.normal[1] * kReach,
                                    point[2] - light.normal[2] * kReach};
            const Trace t = world.collision().trace(0, point, end, {}, {}, kMask);
            if (t.fraction < 1 && t.texinfo >= 0 && static_cast<std::size_t>(t.texinfo) < bsp.texinfos.size() &&
                (bsp.texinfos[static_cast<std::size_t>(t.texinfo)].flags & formats::surf_flags::Sky)) {
                for (std::size_t ch = 0; ch < 3; ++ch) {
                    sum[ch] += light.intensity[ch];
                }
            }
            continue;
        }
        if (vis && light.cluster < bsp.visibility.clusters &&
            !(pvs[static_cast<std::size_t>(light.cluster) >> 3] & (1u << (light.cluster & 7)))) {
            continue;
        }
        const formats::Vec3 delta = sub(light.origin, point);
        const float dd = dot(delta, delta);
        const float dist = std::sqrt(dd);
        // The falloff (0x200a5620).
        float scale = 0;
        switch (light.type) {
        case BspLightType::Surface:
            scale = light.radius != 0 && dd > light.radius * light.radius ? 0.0f : 1.0f / std::max(dd, 1.0f);
            break;
        case BspLightType::Point:
        case BspLightType::Spot:
            if (light.radius <= 0 || dist <= light.radius) {
                scale = 1.0f / (light.constant_attn + light.linear_attn * dist + light.quadratic_attn * dd);
            }
            break;
        case BspLightType::QuakeLight:
            scale = std::max(light.linear_attn - dist, 0.0f);
            break;
        default:
            break;
        }
        const float style = light.style >= 0 && static_cast<std::size_t>(light.style) < styles.size()
                                ? styles[static_cast<std::size_t>(light.style)]
                                : 0.0f;
        scale *= style;
        if (!(scale > 0) || dist <= 0) {
            continue;
        }
        // Its cone (0x200a57e0): a spot's ramp, an emissive surface's facing.
        const formats::Vec3 dir{delta[0] / dist, delta[1] / dist, delta[2] / dist};
        const float facing = -dot(light.normal, dir);
        float cone = 1;
        if (light.type == BspLightType::Surface) {
            cone = facing > 0.01f ? facing : 0.0f;
        } else if (light.type == BspLightType::Spot) {
            if (facing <= light.stopdot2) {
                cone = 0;
            } else if (facing < light.stopdot) {
                cone = (facing - light.stopdot2) / (light.stopdot - light.stopdot2);
                if (light.exponent != 0 && light.exponent != 1) {
                    cone = std::pow(cone, light.exponent);
                }
            }
        }
        if (cone == 0) {
            continue;
        }
        scale *= cone;
        const float adds = scale * std::fabs(0.3f * light.intensity[0] + 0.59f * light.intensity[1] + 0.11f * light.intensity[2]);
        lit.push_back({&light, scale, adds});
    }
    // OpenBL's: the faintest, as many as together add no more than `slack`,
    // are left out untraced: those that add `faint` or less.
    float faint = -1.0f;
    if (slack > 0 && !lit.empty()) {
        least.clear();
        for (const Lit& l : lit) {
            least.push_back(l.adds);
        }
        std::sort(least.begin(), least.end());
        float together = 0;
        for (const float adds : least) {
            together += adds;
            if (together > slack) {
                if (adds == faint) {
                    faint = std::nextafter(faint, -1.0f); // As bright as one left out: both stay.
                }
                break;
            }
            faint = adds;
        }
    }
    for (const Lit& l : lit) {
        // All the way to the light.
        if (l.adds <= faint || world.collision().trace(0, point, l.light->origin, {}, {}, kMask).fraction < 1) {
            continue;
        }
        for (std::size_t ch = 0; ch < 3; ++ch) {
            sum[ch] += l.light->intensity[ch] * l.scale;
        }
    }
    return 0.3f * sum[0] + 0.59f * sum[1] + 0.11f * sum[2];
}

std::uint32_t obfuscate_breaking(int level) {
    static constexpr std::array<std::uint32_t, 7> kMasks = {0xffffffff, 0xefa, 0xef8, 0xf78, 0xf40, 0xf00, 0};
    return kMasks[static_cast<std::size_t>(std::clamp(level, 0, 6))];
}

// --- Perception -------------------------------------------------------------

void Perception::make_noise(World& world, NoiseType type, const formats::Vec3& origin, EntityId owner) {
    if (!world.rules()) {
        return;
    }
    const NoiseLevel level = noise_level(world.rules()->sound_volumes, type);
    if (level.volume <= 0) {
        return;
    }
    const Player* p = world.player();
    noises_.push_back({type, noise_class(type), origin, level.volume, level.occludable, owner, p && owner == p->id(),
                       world.time()});
}

void Perception::insert_noise(World& world, NoiseClass klass, const formats::Vec3& origin, float volume, double seconds,
                              bool occludable, EntityId owner) {
    if (volume <= 0) {
        return;
    }
    const Player* p = world.player();
    Noise n{{}, klass, origin, volume, occludable, owner, p && owner == p->id(), world.time()};
    n.until = world.time() + seconds;
    noises_.push_back(n);
}

std::optional<NoiseClass> noise_class_of_bits(int bits) {
    switch (bits) {
    case 0x1:
        return NoiseClass::Combat;
    case 0x2:
        return NoiseClass::World;
    case 0x4:
        return NoiseClass::Player;
    case 0x8:
        return NoiseClass::Danger;
    case 0x10:
        return NoiseClass::BulletImpact;
    case 0x400:
        return NoiseClass::PhysicsDanger;
    case 0x800:
        return NoiseClass::Flinch;
    default:
        return std::nullopt;
    }
}

bool Perception::advance(World& world, double seconds) {
    update_player(world, seconds);
    update_cover(world, seconds);
    if (world.time() + 1e-9 < next_think_) {
        return false;
    }
    next_think_ = world.time() + kThink;
    // What was listened to last think is gone; the player's noise is made anew.
    std::erase_if(noises_, [&](const Noise& n) { return n.listened && world.time() >= n.until; });
    sense(world);
    return true;
}

void Perception::update_player(World& world, double seconds) {
    Player* p = world.player();
    if (!p || !world.rules()) {
        return;
    }
    const Rules& rules = *world.rules();
    Character* c = p->character();
    const int sneaking = c ? c->trait("Sneaking").value_or(0) : 0;
    stealth_ = player_stealth(rules.stealth, player_light_, sneaking, p->crouched());

    // The player's noise (vampire.dll 0x1016b480): by how it moves, falling
    // slowly to a quieter one.
    std::optional<NoiseType> type;
    const formats::Vec3& v = p->velocity();
    const float speed = length(v);
    const bool airborne = !p->on_ground();
    if (p->unnoticed()) {
        // notarget: none of its movement's noise (0x1016b4b8 returns first).
    } else if (airborne && p->jumping()) {
        type = NoiseType::PlayerJump;
    } else if (!airborne && was_airborne_) {
        type = NoiseType::PlayerLandSoft;
    } else if (!airborne && speed > 0.5f) {
        type = p->crouched()                                   ? NoiseType::PlayerFootstepSneak
               : speed > rules.sound_volumes.player_run_speed ? NoiseType::PlayerFootstepRun
                                                               : NoiseType::PlayerFootstepWalk;
    }
    was_airborne_ = airborne;
    const float target = type ? noise_level(rules.sound_volumes, *type).volume : 0;
    if (player_noise_ < target) {
        player_noise_ = target;
    } else {
        player_noise_ = std::max(target, player_noise_ - kNoiseDecay * static_cast<float>(seconds));
    }
}

// Cover broken at `level` by `breaking` (0x101477c9): the HUD says why, the
// type Obfuscate_Failed_* for the lowest breaking bit (the 30th type on, in
// the bits' order), its string after the level's "Level One Obfuscate
// Failed: ".
static CoverBreak say_cover_break(World& world, int level, std::uint32_t breaking) {
    const CoverBreak broke{level, breaking & (~breaking + 1)}; // The lowest bit.
    int bit = 0;
    while (bit < 31 && !(broke.reason & (1u << bit))) {
        ++bit;
    }
    const auto& types = world.rules()->infobar_types;
    if (const std::size_t t = 30 + static_cast<std::size_t>(bit); t < types.size()) {
        world.infobar_text(types[t].internal_name, cover_break_message(*world.rules(), broke));
    }
    return broke;
}

void Perception::update_cover(World& world, double seconds) {
    (void)seconds;
    Player* p = world.player();
    Character* c = p ? p->character() : nullptr;
    if (!c || !world.rules()) {
        return;
    }
    const double now = world.time();
    const int level = c->current("Active_Obfuscate");
    const bool stealth_kill = std::exchange(stealth_kill_, false);

    // What the player does now (0x10146e20, which the player's SetAnimation
    // runs with its activity), Obfuscate up or not: starting it asks too.
    std::uint32_t bits = std::exchange(actions_, 0u);
    bits |= p->crouched() ? kObfuscateCrouching : kObfuscateStanding;
    // By the activity SetAnimation picks (0x10164870): a jump's; else, above
    // 5 units a second over the ground, the sneak ducked, the walk while
    // the speed and the speed asked for are both within the walk's, the run
    // otherwise. Climbing, swimming and falling are none of them.
    const float speed = std::hypot(p->velocity()[0], p->velocity()[1]);
    const bool swimming = p->water_level() >= 2 && !p->on_ground();
    if (!p->on_ground() && p->jumping()) {
        bits |= kObfuscateJumping;
    } else if (speed > kMoving && !p->on_ladder() && !swimming) {
        const float walk = p->settings.walk_speed + 1.0f;
        bits |= p->crouched()                             ? kObfuscateCrawling
                : speed > walk || p->wish_speed() > walk ? kObfuscateRunning
                                                         : kObfuscateWalking;
    }
    // Something in use (the player's use entity, +0x1040: a lock being
    // picked, a bomb site, a dance floor, a sign read), a conversation (its dialogue
    // partner, +0xfe8, SetDialogPartner 0x10107050; 0x1014711d), or
    // carried in the physics hand.
    if (world.lockpicking() != kNoEntity || world.planting() != kNoEntity || world.dancing() != kNoEntity ||
        world.sign_in_use() != kNoEntity || p->talking() || world.physics().carried()) {
        bits |= kObfuscateUsing;
    }
    // An attack outside a stealth kill is one on someone, landed or not
    // (0x10146f5d: the grapple's type at +0x1540 is 3 in a stealth kill).
    if (bits & kObfuscateAttacking) {
        bits = stealth_kill ? bits & ~kObfuscateAttackingNotStealth : bits | kObfuscateAttackingNotStealth;
    }
    constexpr std::uint32_t kAttacks = kObfuscateAttacking | kObfuscateAttackingNotStealth;
    if (!(bits & kAttacks)) {
        stealth_attack_ = false; // (0x1014720c.)
    }
    // In a grapple that is not a stealth kill: feeding, or held by a zombie.
    if (!stealth_kill && (p->feeding() != kNoEntity || p->grabbed_by() != kNoEntity)) {
        bits |= kObfuscateFeeding;
    }
    // Moved into someone (0x10147690, from the move's touches: characters
    // only), unless killing by stealth or attacking. OpenBL's touch: moving,
    // or trying to, against an NPC standing.
    if (!stealth_kill && !(bits & (kObfuscateAttacking | kObfuscateAttackingNotStealth)) &&
        (speed > 0.5f || p->wish_speed() > 0)) {
        // (Over the NPCs the senses keep, the alive ones, not every entity:
        // this runs each frame.)
        const formats::Vec3 f = p->feet();
        for (const auto& [id, a] : awareness_) {
            const Entity* e = world.entity(id);
            if (!e || e->removed() || e->hidden() || !npc_solid_class(e->classname()) || !alive_npc(world, id)) {
                continue;
            }
            const formats::Vec3 o = e->position();
            if (std::hypot(o[0] - f[0], o[1] - f[1]) < kTouch && std::abs(o[2] - f[2]) < 72) {
                bits |= kObfuscateBumped;
                break;
            }
        }
    }
    // Someone who does not like the player saw it in the last 5 seconds
    // (each NPC's look tells the player, by its disposition: 0x1026a3b3,
    // 0x1017ff40; the cover asks all but the liking, 0x101471ab).
    for (const auto& [id, a] : awareness_) {
        if (a.seen_at < 0 || now - a.seen_at >= kSeenBreaks) {
            continue;
        }
        if (const Entity* e = world.entity(id); e && player_disposition(*e) != Disposition::Like) {
            bits |= kObfuscateSeen;
            break;
        }
    }
    bits_ = bits;
    c->obfuscate_actions = bits;
    const float delay = world.rules()->health.obfuscate_reset_delay;

    // Asked for and refused (0x101467b0): the cover's test at the level
    // asked for failed. What broke it is said as a break is, and the reset
    // delay starts; either way Obfuscate_Unhidden.wav (the program plays it
    // with the break's effect).
    if (const auto asked = std::exchange(c->obfuscate_refused, std::nullopt)) {
        if (const std::uint32_t breaking = bits & obfuscate_breaking(*asked)) {
            cover_broken_ = say_cover_break(world, *asked, breaking);
            cover_back_at_ = now + delay;
            stealth_attack_ = stealth_attack_ || (breaking & kAttacks) != 0;
        } else {
            world.play_sound(p->id(), "disciplines/obfuscate/obfuscate_unhidden.wav");
        }
    }
    if (level < 1) {
        // Off: nothing to break. (The original leaves the flag as it was and
        // sets it when Obfuscate next starts; here it waits set.)
        cover_ = true;
        c->obfuscate_recovering = cover_back_at_ != 0 && now <= cover_back_at_;
        if (!c->obfuscate_recovering) {
            cover_back_at_ = 0;
        }
        c->lurking = false;
        return;
    }
    // The timer runs while the player does any of 0x5fa; still, it lurks.
    const bool lurking = (bits & kObfuscateTimerRuns) == 0;
    // Changing, the HUD says so: infobartypes.txt's Obfuscate_Paused ("Lurking:
    // Obfuscate Timer Paused") or Obfuscate_Running, lines at the top left.
    if (lurking != c->lurking) {
        c->lurking = lurking;
        lurking_change_ = lurking;
        world.infobar(lurking ? "Obfuscate_Paused" : "Obfuscate_Running");
    }
    // Breaking (0x10147710): said once, as the cover goes, and the reset
    // delay runs from then. It stays broken while what breaks it goes on,
    // and is back the moment that has stopped and the delay has passed.
    std::uint32_t breaking = bits & obfuscate_breaking(level);
    if (talking_breaks_cover && p->talking()) {
        breaking |= kObfuscateUsing; // OpenBL's: at level 5 too.
    }
    if (breaking) {
        if (cover_) {
            cover_broken_ = say_cover_break(world, level, breaking);
            cover_back_at_ = now + delay;
            // Broken by an attack: a stealth attack (0x10147811).
            stealth_attack_ = stealth_attack_ || (breaking & kAttacks) != 0;
        }
        cover_ = false;
    } else if (!cover_ && (cover_back_at_ == 0 || now > cover_back_at_)) {
        cover_ = true;
        cover_back_at_ = 0;
        cover_regained_ = true;
    }
    c->obfuscate_recovering = cover_back_at_ != 0 && now <= cover_back_at_;
}

std::string cover_break_message(const Rules& rules, const CoverBreak& b) {
    const auto name = [&](std::string_view table, int index) -> std::string {
        const auto it = rules.name_tables.find(std::string(table));
        if (it == rules.name_tables.end() || index < 0 || index >= static_cast<int>(it->second.size())) {
            return {};
        }
        return it->second[static_cast<std::size_t>(index)];
    };
    int bit = 0;
    while (bit < 31 && !(b.reason & (1u << bit))) {
        ++bit;
    }
    const std::string level = name("UIHudObfFeedbackStrs", b.level - 1), reason = name("Infobar_Strings", 30 + bit);
    return level.empty() || reason.empty() ? std::string() : level + reason;
}

bool Perception::obfuscated(World& world) const {
    const Player* p = world.player();
    const Character* c = p ? p->character() : nullptr;
    return c && c->current("Active_Obfuscate") >= 1 && cover_;
}

const Awareness* Perception::awareness(EntityId npc) const {
    const auto it = awareness_.find(npc);
    return it == awareness_.end() ? nullptr : &it->second;
}

bool Perception::player_seen() const {
    return std::any_of(awareness_.begin(), awareness_.end(), [](const auto& kv) { return kv.second.sees; });
}

bool Perception::player_seen_since(const World& world, double when) const {
    return std::any_of(awareness_.begin(), awareness_.end(), [&](const auto& kv) {
        const Entity* e = kv.second.seen_at >= 0 && kv.second.seen_at >= when ? world.entity(kv.first) : nullptr;
        return e && !e->removed() && !scurrying_class(e->classname());
    });
}

bool Perception::sees_place(World& world, EntityId npc, const formats::Vec3& place) {
    if (!world.rules() || !alive_npc(world, npc)) {
        return false;
    }
    const Entity& e = *world.entity(npc);
    const NpcSenses& s = senses_of(world, npc);
    const formats::Vec3 eye = npc_eye(world, e);
    if (length(sub(place, eye)) > kLookDistance || !in_view_cone(eye, npc_forward(e), place, s.fov, 1.0f)) {
        return false;
    }
    // Through NPCs and the player (the body itself, or whoever stands at
    // the place), against the world.
    const Trace t = world.trace(eye, place, {0, 0, 0}, {0, 0, 0}, kSightMask & ~contents::Monster, npc);
    return !t.start_solid && t.fraction >= 1.0f;
}

bool Perception::player_in_view_cone(World& world, EntityId npc) {
    const Player* p = world.player();
    if (!p || !world.rules() || (!alive_npc(world, npc) && !looking_camera(world, npc))) {
        return false;
    }
    const Entity& e = *world.entity(npc);
    // An npc_VCameraSecurity's cone is its camera's (0x10369fb0), on the
    // player's eyes.
    if (const SecurityCamera* through = nullptr; looks_through(world, e, through)) {
        return through && through->in_view_cone(world, p->eye());
    }
    return in_view_cone(npc_eye(world, e), npc_forward(e), player_centre(*p), senses_of(world, npc).fov,
                        stealth_.cone);
}

bool Perception::in_view_cone_of(World& world, EntityId npc, const formats::Vec3& point) {
    if (!world.rules() || !alive_npc(world, npc)) {
        return false;
    }
    const Entity& e = *world.entity(npc);
    return in_view_cone(npc_eye(world, e), npc_forward(e), point, senses_of(world, npc).fov, 1.0f);
}

ThreatReading threat_reading(float seek, float vision, float fudge_percent, float distance) {
    ThreatReading r;
    if (seek <= 0) {
        return r; // Blind (the original would still read red within 56 units).
    }
    // 0x1029c9f0 and 0x1029ca30: A' (not below 0), B 0.7 of it.
    const float left = std::max(seek * vision, 0.0f);
    const float close = 0.7f * left;
    if (distance <= close) {
        r.within = true;
        r.percent = 100;
        r.colour = ThreatReading::Colour::Red;
        return r;
    }
    if (distance > seek) {
        return r;
    }
    r.within = true;
    r.percent = std::clamp(static_cast<int>((seek - distance) * 100.0f / (seek - close)), 0, 100);
    // Orange within (100 + the fudge) percent of A' (0x10182b7f; the 100
    // added as rules.txt is read, 0x101e66e3).
    r.colour = (100.0f + fudge_percent) * 0.01f * left > distance ? ThreatReading::Colour::Orange
                                                                   : ThreatReading::Colour::Green;
    return r;
}

SneakReading Perception::sneak_reading(World& world) const {
    SneakReading r;
    Player* p = world.player();
    if (!p || p->dead() || !world.rules()) {
        return r;
    }
    const Character* c = p->character();
    r.sneaking = p->crouched();
    r.light = std::clamp(stealth_.light, 0, 10);
    // The player's m_bitsCharState (0x10181780): Obfuscate up, and spotted
    // while sneaking or hidden.
    // Bit 1 is Obfuscate up with its cover holding (0x1018186c).
    const bool cloaked = c && c->current("Active_Obfuscate") >= 1 && cover_;
    r.spotted = (r.sneaking || cloaked) && player_seen();
    r.hidden = cloaked && !r.spotted;
    // The nearest threat (SetStealthTarget: by distance alone, from each
    // NPC's SetClosestPlayer, 0x10293a80: origin to origin), then its
    // reading.
    const Rules& rules = *world.rules();
    const formats::Vec3 me = p->feet();
    float nearest = 0;
    for (EntityId id = 0; id < static_cast<EntityId>(world.entity_count()); ++id) {
        if (!alive_npc(world, id) || fighting(id)) {
            continue;
        }
        const Entity& e = *world.entity(id);
        if (player_disposition(e) != Disposition::Hate) {
            continue;
        }
        const float distance = length(sub(me, e.position()));
        if (r.threat == kNoEntity || distance < nearest) {
            r.threat = id;
            nearest = distance;
        }
    }
    if (r.threat != kNoEntity) {
        r.reading = threat_reading(npc_senses(rules, *world.entity(r.threat)).seek, stealth_.vision,
                                   rules.health.stealth_meter_fudge_percent, nearest);
        if (!r.reading.within) {
            r.threat = kNoEntity;
        }
    }
    return r;
}

void Perception::set_alert(EntityId npc, bool alert) {
    alert_[npc] = alert;
}

void Perception::set_fighting(EntityId npc, bool fighting) {
    alert_[npc] = fighting;
    if (!fighting) {
        fights_.erase(npc);
    } else if (!fights_.contains(npc)) {
        fights_[npc] = {}; // Its enemy just found: in sight (SetEnemyOccluded false).
    }
}

void Perception::struck_by_player(World& world, EntityId npc) {
    double& until = sees_until_[npc];
    until = std::max(until, world.time() + kStruckSees);
}

const NpcSenses& Perception::senses_of(World& world, EntityId npc) {
    if (const auto it = senses_.find(npc); it != senses_.end()) {
        return it->second;
    }
    return senses_.emplace(npc, npc_senses(*world.rules(), *world.entity(npc))).first->second;
}

// Whether an NPC looks into the player seen far off, by its investigate_mode
// (ShouldInvestigate, 0x102b3270, as OnSeeEntity asks it). OpenBL's: only
// the NPCs whose reactions OpenBL runs (not the creatures with fights of
// their own, nor one with no alert state).
static bool looks_into_sights(const Entity& e) {
    const std::string_view c = e.classname();
    if (!npc_character_class(c) || zombie_class(c) || scurrying_class(c) || werewolf_class(c) ||
        tzimisce_creation_class(c) || tzimisce_headclaw_class(c) || ming_xiao_class(c) ||
        ming_xiao_tentacle_class(c) || andrei_blood_class(c) || manbat_class(c) ||
        e.number("no_alert_state") != 0) {
        return false;
    }
    return investigate_mode_allows(static_cast<int>(e.number("investigate_mode", 0.0f)), true, player_disposition(e));
}

bool Perception::sees_player(World& world, EntityId npc, bool line_of_sight) {
    Player* p = world.player();
    if (!p || p->dead() || p->unnoticed() || !world.rules() || (!alive_npc(world, npc) && !looking_camera(world, npc))) {
        return false; // notarget: FVisible (0x100a7017) and the senses (0x1030fa27) pass the player by.
    }
    const Entity& e = *world.entity(npc);
    const NpcSenses& s = senses_of(world, npc);
    const formats::Vec3 eye = npc_eye(world, e);
    const formats::Vec3 target = player_centre(*p);
    const float distance = length(sub(target, eye));
    // How far it looks (CAI_Senses::Look), and its seek distance as stealth
    // shrinks it (QuerySeeEntity, 0x102b4760), unless it fights an enemy
    // that has not slipped out of sight (the Combat state, 2 in Troika's
    // numbering, and not m_bEnemyWentOccluded) or was lately struck by it.
    // Alert, it still sees by stealth.
    if (distance > kLookDistance) {
        return false;
    }
    const auto fight = fights_.find(npc);
    const auto lately = sees_until_.find(npc);
    const bool through_stealth = (fight != fights_.end() && !fight->second.slipped) ||
                                 (lately != sees_until_.end() && world.time() < lately->second);
    Awareness& a = awareness_[npc];
    a.close = false;
    a.far = false;
    if (!through_stealth) {
        const float seek = s.seek * stealth_.vision;
        if (distance > seek) {
            return false;
        }
        a.close = distance <= 0.7f * seek;
        a.far = !a.close; // (0x102b4857: the NPC's byte +0x6081.)
    }
    // An npc_VCameraSecurity sees through its security camera: in that
    // one's cone (its FInViewCone, 0x10369fb0), and only once that has
    // spotted the player and sees them still (its FVisible, 0x10369ff0).
    if (const SecurityCamera* through = nullptr; looks_through(world, e, through)) {
        if (!through || !through->in_view_cone(world, p->eye()) ||
            (line_of_sight && !through->watches_player(world))) {
            return false;
        }
    } else if (!in_view_cone(eye, npc_forward(e), target, s.fov, stealth_.cone)) {
        return false;
    }
    // In clear sight: nothing between, or what the line meets the player
    // itself (FVisible: the trace's entity the target).
    if (line_of_sight && !security_camera_npc_class(e.classname())) {
        const Trace t = world.trace(eye, target, {0, 0, 0}, {0, 0, 0}, kSightMask, npc);
        if (t.fraction < 1 && !t.start_solid && !within(t.end, *p)) {
            return false;
        }
    }
    // Obfuscated: seen only by true sight within its distance, or by an
    // NPC with Auspex or Divine Vision in force (0x10146b20).
    return !obfuscated(world) || sees_through(world, npc);
}

bool Perception::zombie_sees_enemy(World& world, EntityId npc) {
    const Player* p = world.player();
    return p && !p->dead() && !p->unnoticed() && player_in_view_cone(world, npc) &&
           (!obfuscated(world) || sees_through(world, npc));
}

bool Perception::sees_through(World& world, EntityId npc) {
    const Player* p = world.player();
    const Entity* e = world.entity(npc);
    if (!p || !e || !world.rules()) {
        return false;
    }
    const Character* c = world.character(npc);
    if (c && (c->current("Active_Auspex") > 0 || c->current("Active_Divine_Vision") > 0)) {
        return true;
    }
    const NpcSenses& s = senses_of(world, npc);
    return s.true_sight &&
           (s.true_sight_distance <= 0 || length(sub(p->feet(), e->position())) <= s.true_sight_distance);
}

bool Perception::hears(World& world, EntityId npc, const Noise& noise) {
    if (noise.owner == npc || !world.rules() || !alive_npc(world, npc)) {
        return false;
    }
    const Entity& e = *world.entity(npc);
    const NpcSenses& s = senses_of(world, npc);
    const formats::Vec3 ear = npc_eye(world, e);
    float range = s.hearing * noise.volume;
    if (noise.player) {
        // An Obfuscated character's sounds go unheard by those it is hidden
        // from (the NPC's QueryHearSound, 0x102b35b0, asks 0x10146b20 of the
        // sound's owner).
        if (obfuscated(world) && !sees_through(world, npc)) {
            return false;
        }
        range = std::max(0.0f, range - stealth_.hearing); // AdjustSoundDistForStealth.
        // Its deaf zone (CAI_BaseNPCTroika 0x102b35b0, InDeafZone): the
        // player sneaking behind it, within the arc and depth, goes unheard
        // (openbl/sim/stealth_kill.hpp).
        const Player* p = world.player();
        if (p && p->crouched() &&
            in_deaf_zone(world.rules()->stealth_kill, stealth_.sneaking, s.hearing, p->feet(), e.position(), e.yaw())) {
            return false;
        }
    }
    if (range <= 0 || length(sub(noise.origin, ear)) > range) {
        return false;
    }
    if (noise.occludable) {
        // The world between stops it altogether (0x102703f0, debug_sound_occlusion 1).
        const Trace t = world.trace(noise.origin, ear, {0, 0, 0}, {0, 0, 0}, kNoiseMask, npc);
        if (t.fraction < 1 && !t.start_solid) {
            return false;
        }
    }
    return true;
}

void Perception::sense(World& world) {
    Player* p = world.player();
    if (!world.rules()) {
        return;
    }
    // The player's noise, made anew each think.
    if (p && player_noise_ > 0) {
        const NoiseType type = p->crouched() ? NoiseType::PlayerFootstepSneak : NoiseType::PlayerFootstepWalk;
        noises_.push_back({type, noise_class(type), player_centre(*p), player_noise_,
                           noise_level(world.rules()->sound_volumes, type).occludable, p->id(), true, world.time()});
    }
    const double now = world.time();
    for (EntityId id = 0; id < static_cast<EntityId>(world.entity_count()); ++id) {
        // A camera only looks (its schedule heeds no noise, and it never
        // fights: CNPC_VCamera's one schedule waits for an enemy, and it is
        // always alert, so stealth shrinks its sight: SelectIdealState,
        // 0x10368f80, state 3).
        const bool npc_alive = alive_npc(world, id);
        const bool camera = !npc_alive && looking_camera(world, id);
        if (!npc_alive && !camera) {
            awareness_.erase(id);
            fights_.erase(id);
            sees_until_.erase(id);
            continue;
        }
        Awareness& a = awareness_[id];
        if (camera) {
            a.sees = p && sees_player(world, id);
            if (a.sees) {
                a.seen_at = now;
            }
            continue;
        }
        // Oblivious, it neither looks nor listens (CAI_BaseNPC::PerformSensing
        // leaves its senses alone, 0x1026e55a): what it sensed last stands.
        // Nor does an undisturbed ghoul croucher, whose GatherConditions
        // (0x1037b570) gathers nothing of its own (docs/scripting/ghoul_crouchers.md).
        const auto* npc = dynamic_cast<const Npc*>(world.entity(id));
        const bool senses = !npc || (!npc->oblivious() && !npc->unaware());
        if (senses) {
            a.sees = p && sees_player(world, id);
            // Seen far off by one that looks into what it sees: an unknown,
            // which its look passes by (CAI_BaseNPC::OnLooked skips its best
            // unknown, 0x1026a362: no enemy of it yet).
            a.unknown = a.sees && a.far && looks_into_sights(*world.entity(id));
            if (a.unknown) {
                a.sees = false;
                a.unknown_at = now;
                a.unknown_from = p->feet();
            }
            if (a.sees) {
                a.seen_at = now;
            }
        }
        // A fight's enemy (GatherEnemyConditions, 0x10270bf8): seen, where it
        // is; out of sight and gone far enough from there, slipped away.
        // (OpenBL's enemy here is the player, whoever the NPC fights.)
        const auto fight = fights_.find(id);
        if (p && fight != fights_.end()) {
            const formats::Vec3 at = player_centre(*p);
            if (a.sees || !fight->second.seen) {
                fight->second.last_seen = at;
                fight->second.seen = true;
                fight->second.slipped = false;
            } else if (length(sub(at, fight->second.last_seen)) > kSlipDistance) {
                fight->second.slipped = true;
            }
        }
        bool heard_world = false, heard_player = false, heard_combat = false;
        for (const Noise& n : noises_) {
            if (senses && (!n.listened || now < n.until) && hears(world, id, n)) {
                if (n.player && fight != fights_.end() && n.klass == NoiseClass::Combat) {
                    double& until = sees_until_[id];
                    until = std::max(until, now + kGunfireSees);
                }
                a.heard_at = now;
                a.heard_from = n.origin;
                a.heard = n.type;
                a.heard_class = n.klass;
                a.heard_owner = n.owner;
                if (n.player) {
                    a.heard_player_at = now;
                }
                heard_world |= n.klass == NoiseClass::World;
                heard_player |= n.klass == NoiseClass::Player;
                heard_combat |= n.klass == NoiseClass::Combat || n.klass == NoiseClass::BulletImpact ||
                                n.klass == NoiseClass::Danger;
            }
        }
        // What it heard, told to the map each time it listens
        // (CAI_BaseNPC::OnListened, 0x1026a6be: COND_HEAR_WORLD; _PLAYER;
        // _COMBAT, _BULLET_IMPACT or _DANGER), itself the activator.
        if (heard_world || heard_player || heard_combat) {
            if (Entity* e = world.entity(id)) {
                if (heard_world) {
                    e->fire_output(world, "OnHearWorld", id);
                }
                if (heard_player) {
                    e->fire_output(world, "OnHearPlayer", id);
                }
                if (heard_combat) {
                    e->fire_output(world, "OnHearCombat", id);
                }
            }
        }
    }
    for (Noise& n : noises_) {
        n.listened = true;
    }
}

} // namespace openbl::sim
