#include "openbl/sim/ranged.hpp"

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

} // namespace openbl::sim
