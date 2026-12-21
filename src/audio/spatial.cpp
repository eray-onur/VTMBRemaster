#include "openbl/audio/spatial.hpp"

#include <algorithm>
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

RoomRange room_range(float mix_min, float mix_max, float db_min, float mixdrop, int soundlevel) {
    // The channel's distance multiplier (a float), as the falloff uses it.
    int level = 0;
    if (soundlevel != 0) {
        const float dist_mult =
            std::pow(10.0f, kRefDb / 20.0f) / std::pow(10.0f, static_cast<float>(soundlevel) / 20.0f) / kRefDistance;
        const double db = 20.0 * std::log10(std::pow(10.0, static_cast<double>(kRefDb) / 20.0) /
                                            (static_cast<double>(kRefDistance) * static_cast<double>(dist_mult)));
        level = static_cast<int>(db); // _ftol: toward zero.
    }
    RoomRange r{mix_min, mix_max};
    if (level <= static_cast<int>(db_min)) { // The cvar's integer value.
        r.min *= mixdrop;
        r.max *= mixdrop;
    }
    return r;
}

float room_share(const RoomRange& range, float distance) {
    constexpr float kDistMin = 0.0f, kDistMax = 1440.0f; // dsp_dist_min, dsp_dist_max.
    const float d = std::clamp(static_cast<float>(static_cast<int>(distance)), kDistMin, kDistMax);
    return range.min + (range.max - range.min) * ((d - kDistMin) / (kDistMax - kDistMin));
}

} // namespace openbl::audio
