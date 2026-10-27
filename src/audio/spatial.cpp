#include "openbl/audio/spatial.hpp"

#include <cmath>

namespace openbl::audio {
namespace {

constexpr float kRefDb = 60.0f;      // snd_refdb.
constexpr float kRefDistance = 36.0f; // snd_refdist.
constexpr float kGainMin = 0.01f;    // snd_gain_min.
constexpr float kFoliageDbLoss = 4.0f; // snd_foliage_db_loss, per 1200 units.

} // namespace

float distance_gain(int soundlevel, float distance) {
    if (soundlevel == 0) {
        return 1.0f;
    }
    const float dist_mult = std::pow(10.0f, kRefDb / 20.0f) / std::pow(10.0f, soundlevel / 20.0f) / kRefDistance;
    const float foliage = std::pow(10.0f, kFoliageDbLoss * (distance / 1200.0f) / 20.0f);
    const float relative = distance * dist_mult * foliage;
    float gain = relative > 0.1f ? 1.0f / relative : 10.0f;
    if (gain > 0.5f) {
        // Loud sounds near the listener are compressed towards 1, the louder
        // ones (over 90 dB) less steeply.
        float power = 2.5f;
        if (soundlevel > 90) {
            power = 2.5f - (soundlevel - 90) * 1.7f / 50.0f;
        }
        const float y = -1.0f / (std::pow(0.5f, power) * (0.5f - 1.0f));
        gain = 1.0f - 1.0f / (y * std::pow(gain, power));
    }
    if (gain < kGainMin) {
        // Below the minimum it falls off to nothing over the distance it
        // took to fall that far (never quite zero, as in the original).
        gain = kGainMin * (2.0f - relative * kGainMin);
        if (gain <= 0.0f) {
            gain = 0.001f;
        }
    }
    return gain;
}

Stereo pan(float gain, float right_dot_direction) {
    return {gain * (1.0f - right_dot_direction) / 2.0f, gain * (1.0f + right_dot_direction) / 2.0f};
}

} // namespace openbl::audio
