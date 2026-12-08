#pragma once

// The player's ranged accuracy (docs/scripting/melee.md#ranged-accuracy):
// vampire.dll's m_fCurrentRangedAccuracy, 0 (steady) to 99, which the
// guns' crosshair spreads with and their shots scatter by. It drifts towards
// a size the movement and the turning of the view set and blooms with each
// shot, by the gun's Crosshair* sizes and speeds, which the weapon feat
// scales.

#include "openbl/formats/vdata.hpp"

#include <array>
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

// A shot's direction (0x10268170): `forward` off by up to `spread` (a
// tangent) towards `right` and `up`, by x and y each the sum of two uniform
// numbers in [-0.5, 0.5], drawn again until x² + y² <= 1. Not normalised,
// as the original's.
std::array<float, 3> spread_direction(const std::array<float, 3>& forward, const std::array<float, 3>& right,
                                      const std::array<float, 3>& up, float spread, std::mt19937& rng);

} // namespace openbl::sim
