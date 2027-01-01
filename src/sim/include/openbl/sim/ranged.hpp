#pragma once

// The player's ranged accuracy (docs/scripting/melee.md#ranged-accuracy):
// vampire.dll's m_fCurrentRangedAccuracy, 0 (steady) to 99, which the
// guns' crosshair spreads with and their shots scatter by. It drifts towards
// a size the movement and the turning of the view set and blooms with each
// shot, by the gun's Crosshair* sizes and speeds, which the weapon feat
// scales.

#include "openbl/formats/vdata.hpp"
#include "openbl/sim/script_host.hpp"

#include <array>
#include <string_view>
#include <random>

namespace openbl::sim {

// An activation's Crosshair* keys, with vampire.dll's defaults (its reader,
// 0x10259518): sizes 0 to 99, speeds in size units a third of a second.
struct CrosshairSizes {
    float min = 0;                    // CrosshairMinSize: at rest.
    float fire = 85, fire_min = 0;    // CrosshairFireSize, CrosshairFireSizeMin: a shot's, feat 0 and 10.
    float walk_min = 50, walk_max = 70; // CrosshairWalkSize*: walking, feat 10 and 0.
    float run_min = 70, run_max = 90;   // CrosshairRunSize*: running.
    float inc_min = 50, inc_max = 80;   // CrosshairIncSpeed*: growing, feat 10 and 0.
    float dec_min = 3, dec_max = 99;    // CrosshairDecSpeed*: shrinking, feat 0 and 10.
    float fire_percent = 1;           // CrosshairFirePercent: how much of a shot's size it blooms by.

    static CrosshairSizes from_activation(const formats::VdataFields& activation);
};

class RangedAccuracy {
public:
    static constexpr float kMax = 99;
    // 0x10160520: a gun taken in hand (or another weapon) starts it at the
    // most, the view's angles noted.
    void reset(float pitch, float yaw);
    // 0x101600a0, each frame a gun is in hand: `skill` the weapon feat's
    // value (GetRawAttackValue), `speed` the player's (units a second),
    // `moving` a movement key or jump held, the view's angles (degrees),
    // `seconds` the frame's.
    void update(const CrosshairSizes& sizes, float skill, float speed, bool moving, float pitch, float yaw,
                float seconds);
    // 0x10160560, after each shot: blooms by the shot's size over the
    // smallest, times CrosshairFirePercent.
    void fired(const CrosshairSizes& sizes, float skill);
    float value() const { return value_; }
    // m_iCurrentRangedAccuracy, the client's: the value cut to a whole number.
    int shown() const { return static_cast<int>(value_); }
    // How far a shot scatters (0x10160680): 0.285 at the most, as the
    // tangent of the angle off the line of sight.
    float spread() const { return value_ * (0.285f / kMax); }

private:
    float value_ = kMax;
    float pitch_ = 0, yaw_ = 0;
};

// An activation's Kick* keys, with vampire.dll's defaults (0x1025944f):
// degrees, pitch negative up and yaw negative right; *Min at feat 10,
// *Max at feat 0. KickTime is read by neither DLL.
struct GunKick {
    float pitch_min = -0.75f, pitch_max = -10.0f;
    float pitch_deviation_min = 0.2f, pitch_deviation_max = 3.0f;
    float yaw_min = -0.2f, yaw_max = -1.5f;
    float yaw_deviation_min = 0.1f, yaw_deviation_max = 1.0f;

    static GunKick from_activation(const formats::VdataFields& activation);
    // A shot's kick (CWeaponRanged, 0x102397b0): by t², t the feat's value
    // over 10 (0 to 1), from the Max keys to the Min ones, each off by a
    // uniform number within its deviation (pitch drawn first); no roll.
    std::array<float, 2> roll(float skill, std::mt19937& rng) const;
};

// The player's punch angle (m_vecPunchangle, player +0x1efc, and its
// velocity, +0x1f08): Source's spring. The view (client.dll's normal view,
// 0x10191427) and the aim of the shots (0x10176520) are the view's angles
// plus it.
class ViewPunch {
public:
    // CBasePlayer::ViewPunch (0x101710b0): 20 times the kick onto the velocity.
    void kick(float pitch, float yaw);
    // DecayPunchAngle (0x1011f720), each step: on by the velocity, the
    // velocity damped by 9 a second and pulled back by 65 a second (at
    // most twice the angle a step); clamped to ±89 pitch, ±179 yaw. Both
    // squared lengths under 0.001: back to rest.
    void update(float seconds);
    float pitch() const { return angle_[0]; }
    float yaw() const { return angle_[1]; }
    void reset() { *this = {}; }
    // Each angle set to the one given where that is the larger (the scope's
    // sway, 0x102361dd); the velocity is left alone.
    void at_least(float pitch, float yaw);

private:
    std::array<float, 3> angle_{}, velocity_{};
};

// A scoped gun's sway while zoomed (CWeaponRanged's 0x10236130, each
// frame the gun is in hand): two phases, pitch's and yaw's, each turning at
// a speed picked at random from the item's ZoomSwayDeltaMagnitudeMin to Max
// (radians a second) for a stretch picked from ZoomSwayTimerMin to Max
// seconds, easing from the last speed to the new over the stretch
// (0x10235bf0). Zoomed, the view's punch is held at least at sin(phase)
// times 6 (1 - t) degrees, t the weapon feat's value over 10 (at most 1):
// a novice's scope wanders 6 degrees, a master's not at all.
class ScopeSway {
public:
    void update(const formats::ItemDef& gun, float seconds, std::mt19937& rng);
    // {pitch, yaw} in degrees (Source's: pitch down positive).
    std::array<float, 2> offset(float feat) const;

private:
    struct Phase {
        float angle = 0, stretch = 0, left = 0, speed = 0, last_speed = 0;
    };
    std::array<Phase, 2> phases_{};
};

// A shot's knockback on the NPC it strikes (the NPCs' slot 0x528,
// vampire.dll 0x1029fbe0, before the damage is taken), by the distance from
// the shot's source to the NPC's middle: within the activation's
// MajorKnockbackDist a flying one, within MinorKnockbackDist a small one
// (both 0 by default: none). The struck side picks the direction
// (0x1013d900's table: ACT_KNOCKBACK_FLYING_INTO_BACK ..., the high row).
enum class ShotKnockback { None, Small, Flying };
struct KnockbackDistances {
    float major = 0, minor = 0;
    static KnockbackDistances from_activation(const formats::VdataFields& activation);
    ShotKnockback at(float distance) const;
};
// The activity's name without its side (BACK, LEFT, FORWARD, RIGHT); empty
// for none.
std::string_view knockback_activity(ShotKnockback k);

// A shot's direction (0x10268170): `forward` off by up to `spread` (a
// tangent) towards `right` and `up`, by x and y each the sum of two uniform
// numbers in [-0.5, 0.5], drawn again until x² + y² <= 1. Not normalised,
// as the original's.
std::array<float, 3> spread_direction(const std::array<float, 3>& forward, const std::array<float, 3>& right,
                                      const std::array<float, 3>& up, float spread, std::mt19937& rng);

class Entity;
class World;

// The gun's target, its m_hEntTgt (docs/UI.md#crosshair), for which the
// crosshair shows Interactive_Crosshair: every ranged weapon asks it each
// frame from its buttons' handling (0x10253f41, through 0x1023a210, its slot
// 0x494: 0x10239f70). A shot's trace along the aim, 4096 units (MASK_SHOT),
// that meets a breakable prop (CBreakableProp: prop_dynamic, prop_physics,
// prop_destructable; not a character) with spawnflag 0x2000 (m_spawnflags,
// +0x204, bit 13): the props a map means to be shot, as ch_fulab_1's gas
// tanks or the Society's laser emitters. kNoEntity otherwise.
bool shootable_prop(const Entity& e);

// Whether a class is one of those under CBreakableProp (the prop classes
// above) or CBreakable (func_breakable), which take twice a club's blow
// (0x1018f475, 0x1010e100; sim::blow_points).
bool breakable_class(std::string_view classname);
EntityId gun_target(const World& world, EntityId shooter, const std::array<float, 3>& eye,
                    const std::array<float, 3>& dir);

} // namespace openbl::sim
