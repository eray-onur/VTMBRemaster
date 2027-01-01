#include "openbl/sim/ranged.hpp"

#include "openbl/sim/collision.hpp"
#include "openbl/sim/entity.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

namespace openbl::sim {

namespace {

// UTIL_AngleDiff (vampire.dll 0x1013d580): a − b, within ±180.
float angle_diff(float a, float b) {
    float d = a - b;
    while (d > 180.0f) {
        d -= 360.0f;
    }
    while (d < -180.0f) {
        d += 360.0f;
    }
    return d;
}

// The classes over CBreakableProp.
bool breakable_prop_class(std::string_view c) {
    return c == "prop_dynamic" || c == "dynamic_prop" || c == "prop_physics" || c == "prop_destructable";
}

} // namespace

CrosshairSizes CrosshairSizes::from_activation(const formats::VdataFields& activation) {
    CrosshairSizes s;
    const auto read = [&](std::string_view key, float& out) {
        if (const std::string_view v = formats::vdata_field(activation, key); !v.empty()) {
            out = static_cast<float>(std::atof(std::string(v).c_str()));
        }
    };
    // The sizes and speeds are read as whole numbers (the reader's
    // GetInt), the percent as a fraction.
    const auto whole = [&](std::string_view key, float& out) {
        if (const std::string_view v = formats::vdata_field(activation, key); !v.empty()) {
            out = static_cast<float>(std::atoi(std::string(v).c_str()));
        }
    };
    whole("CrosshairMinSize", s.min);
    whole("CrosshairFireSize", s.fire);
    whole("CrosshairFireSizeMin", s.fire_min);
    whole("CrosshairWalkSizeMin", s.walk_min);
    whole("CrosshairWalkSizeMax", s.walk_max);
    whole("CrosshairRunSizeMin", s.run_min);
    whole("CrosshairRunSizeMax", s.run_max);
    whole("CrosshairIncSpeedMin", s.inc_min);
    whole("CrosshairIncSpeedMax", s.inc_max);
    whole("CrosshairDecSpeedMin", s.dec_min);
    whole("CrosshairDecSpeedMax", s.dec_max);
    read("CrosshairFirePercent", s.fire_percent);
    return s;
}

void RangedAccuracy::reset(float pitch, float yaw) {
    value_ = kMax;
    pitch_ = pitch;
    yaw_ = yaw;
}

void RangedAccuracy::update(const CrosshairSizes& s, float skill, float speed, bool moving, float pitch, float yaw,
                            float seconds) {
    // The feat as a tenth: the walking and running sizes go by its cube,
    // the speeds straight.
    const float t = skill * 0.1f;
    const float t3 = t * t * t;
    const float walk = s.walk_max + (s.walk_min - s.walk_max) * t3;
    const float run = s.run_max + (s.run_min - s.run_max) * t3;
    const float inc = s.inc_max + (s.inc_min - s.inc_max) * t;
    const float dec = s.dec_min + (s.dec_max - s.dec_min) * t;
    float grow = inc * seconds * 3.0f;
    const float shrink = dec * seconds * 3.0f;
    // At rest the smallest; a movement key held, the walking size from 60
    // units a second, the running size from 110.
    float target = s.min;
    if (moving) {
        if (speed >= 110.0f) {
            target = run;
        } else if (speed >= 60.0f) {
            target = walk;
        }
    }
    // Turning: the view's change this frame times the frame's time, over
    // 0.05, the share of the way from the smallest to the walking size (and
    // of the growing speed). The original's frame is a usercmd's, so its
    // turning counts for less the faster it runs; OpenBL takes the turn's
    // rate at 60 frames a second whatever its own (OpenBL's choice).
    if (seconds > 0.0f) {
        constexpr float kFrame = 1.0f / 60.0f;
        const float dp = std::abs(angle_diff(pitch_, pitch)) / seconds * kFrame * kFrame / 0.05f;
        const float dy = std::abs(angle_diff(yaw_, yaw)) / seconds * kFrame * kFrame / 0.05f;
        const float share = std::clamp(std::max(dp, dy), 0.0f, 1.0f);
        const float turning = s.min + (walk - s.min) * share;
        if (turning > target) {
            target = turning;
            grow *= share;
        }
    }
    pitch_ = pitch;
    yaw_ = yaw;
    if (value_ < target) {
        value_ = std::min(value_ + grow, target);
    } else if (value_ > target) {
        value_ = std::max(value_ - shrink, target);
    }
    value_ = std::clamp(value_, 0.0f, kMax);
}

void RangedAccuracy::fired(const CrosshairSizes& s, float skill) {
    const float t = skill * 0.1f;
    const float shot = s.fire + (s.fire_min - s.fire) * t;
    value_ = std::clamp(value_ + (shot - s.min) * s.fire_percent, 0.0f, kMax);
}

GunKick GunKick::from_activation(const formats::VdataFields& activation) {
    GunKick k;
    const auto read = [&](std::string_view key, float& out) {
        if (const std::string_view v = formats::vdata_field(activation, key); !v.empty()) {
            out = static_cast<float>(std::atof(std::string(v).c_str()));
        }
    };
    read("KickPitchMin", k.pitch_min);
    read("KickPitchMax", k.pitch_max);
    read("KickPitchDeviationMin", k.pitch_deviation_min);
    read("KickPitchDeviationMax", k.pitch_deviation_max);
    read("KickYawMin", k.yaw_min);
    read("KickYawMax", k.yaw_max);
    read("KickYawDeviationMin", k.yaw_deviation_min);
    read("KickYawDeviationMax", k.yaw_deviation_max);
    return k;
}

std::array<float, 2> GunKick::roll(float skill, std::mt19937& rng) const {
    const float t = std::clamp(skill, 0.0f, 10.0f) / 10.0f;
    const float s = t * t;
    const float pitch_deviation = (pitch_deviation_min - pitch_deviation_max) * s + pitch_deviation_max;
    const float yaw_deviation = (yaw_deviation_min - yaw_deviation_max) * s + yaw_deviation_max;
    const auto uniform = [&](float most) {
        return most > 0.0f ? std::uniform_real_distribution<float>(-most, most)(rng) : 0.0f;
    };
    const float pitch_off = uniform(pitch_deviation);
    const float yaw_off = uniform(yaw_deviation);
    return {(pitch_min - pitch_max) * s + pitch_max + pitch_off, (yaw_min - yaw_max) * s + yaw_max + yaw_off};
}

void ViewPunch::kick(float pitch, float yaw) {
    velocity_[0] += pitch * 20.0f;
    velocity_[1] += yaw * 20.0f;
}

void ViewPunch::at_least(float pitch, float yaw) {
    if (std::fabs(pitch) > std::fabs(angle_[0])) {
        angle_[0] = pitch;
    }
    if (std::fabs(yaw) > std::fabs(angle_[1])) {
        angle_[1] = yaw;
    }
}

void ScopeSway::update(const formats::ItemDef& gun, float seconds, std::mt19937& rng) {
    const auto pick = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, std::max(lo, hi))(rng); };
    for (Phase& p : phases_) {
        p.left -= seconds;
        if (p.left <= 0.0f) {
            p.last_speed = p.speed;
            p.speed = pick(gun.zoom_sway_speed_min, gun.zoom_sway_speed_max);
            p.left = p.stretch = pick(gun.zoom_sway_timer_min, gun.zoom_sway_timer_max);
        }
        const float eased = p.stretch > 0.0f ? p.speed + (p.last_speed - p.speed) * (p.left / p.stretch) : p.speed;
        p.angle += eased * seconds;
        constexpr float kTurn = 6.283185307179586f;
        if (p.angle > kTurn) {
            p.angle -= kTurn;
        }
    }
}

std::array<float, 2> ScopeSway::offset(float feat) const {
    const float t = std::min(feat * 0.1f, 1.0f);
    const float magnitude = 6.0f + (0.0f - 6.0f) * t;
    return {std::sin(phases_[0].angle) * magnitude, std::sin(phases_[1].angle) * magnitude};
}

void ViewPunch::update(float seconds) {
    const auto square = [](const std::array<float, 3>& v) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; };
    if (square(angle_) <= 0.001f && square(velocity_) <= 0.001f) {
        angle_ = {};
        velocity_ = {};
        return;
    }
    for (std::size_t k = 0; k < 3; ++k) {
        angle_[k] += velocity_[k] * seconds;
    }
    const float damping = std::max(1.0f - 9.0f * seconds, 0.0f);
    const float spring = std::clamp(65.0f * seconds, 0.0f, 2.0f);
    for (std::size_t k = 0; k < 3; ++k) {
        velocity_[k] = velocity_[k] * damping - angle_[k] * spring;
    }
    angle_[0] = std::clamp(angle_[0], -89.0f, 89.0f);
    angle_[1] = std::clamp(angle_[1], -179.0f, 179.0f);
    angle_[2] = std::clamp(angle_[2], -89.0f, 89.0f);
}

KnockbackDistances KnockbackDistances::from_activation(const formats::VdataFields& activation) {
    KnockbackDistances d;
    const auto read = [&](std::string_view key, float& out) {
        if (const std::string_view v = formats::vdata_field(activation, key); !v.empty()) {
            out = static_cast<float>(std::atof(std::string(v).c_str()));
        }
    };
    read("MajorKnockbackDist", d.major);
    read("MinorKnockbackDist", d.minor);
    return d;
}

ShotKnockback KnockbackDistances::at(float distance) const {
    if (distance <= major) {
        return ShotKnockback::Flying;
    }
    return distance <= minor ? ShotKnockback::Small : ShotKnockback::None;
}

std::string_view knockback_activity(ShotKnockback k) {
    switch (k) {
    case ShotKnockback::Flying:
        return "ACT_KNOCKBACK_FLYING_INTO_";
    case ShotKnockback::Small:
        return "ACT_KNOCKBACK_SMALL_HIGH_";
    default:
        return {};
    }
}

std::array<float, 3> spread_direction(const std::array<float, 3>& forward, const std::array<float, 3>& right,
                                      const std::array<float, 3>& up, float spread, std::mt19937& rng) {
    std::uniform_real_distribution<float> half(-0.5f, 0.5f);
    float x = 0, y = 0;
    do {
        x = half(rng) + half(rng);
        y = half(rng) + half(rng);
    } while (x * x + y * y > 1.0f);
    std::array<float, 3> d{};
    for (int k = 0; k < 3; ++k) {
        d[k] = forward[k] + x * spread * right[k] + y * spread * up[k];
    }
    return d;
}

bool breakable_class(std::string_view classname) {
    return breakable_prop_class(classname) || classname == "func_breakable";
}

bool shootable_prop(const Entity& e) {
    // The classes over CBreakableProp (their RTTI: CDynamicProp,
    // CPhysicsProp, CPropDestructable). prop_switch is a CBaseProp alone,
    // so the three switches marked so (sp_tutorial_1's among them) are not
    // targets, nor is hw_netcafe_1's marked prop_ragdoll.
    return breakable_prop_class(e.classname()) && !e.removed() && (e.spawnflags() & 0x2000) != 0;
}

EntityId gun_target(const World& world, EntityId shooter, const std::array<float, 3>& eye,
                    const std::array<float, 3>& dir) {
    constexpr float kReach = 4096.0f;
    const formats::Vec3 end{eye[0] + dir[0] * kReach, eye[1] + dir[1] * kReach, eye[2] + dir[2] * kReach};
    const Trace t = world.trace(eye, end, {0, 0, 0}, {0, 0, 0}, contents::Shot, shooter);
    if (t.fraction >= 1.0f || t.entity < 0) {
        return kNoEntity;
    }
    const auto id = static_cast<EntityId>(t.entity);
    const Entity* e = world.entity(id);
    // (The original also refuses a combat character, +0x9c; none of these
    // classes is one.)
    return e && shootable_prop(*e) ? id : kNoEntity;
}

} // namespace openbl::sim
