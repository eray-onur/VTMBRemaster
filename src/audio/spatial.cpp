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

FrontRear front_rear(float forward_dot_direction) {
    const float f = std::clamp(forward_dot_direction, -1.0f, 1.0f);
    return {(1.0f + f) / 2.0f, (1.0f - f) / 2.0f};
}

float rear_muffle(float forward_dot_direction) {
    return kRearMuffle * std::clamp(-forward_dot_direction, 0.0f, 1.0f);
}

void spread(const float* front, const float* rear, int frames, int channels, float* out) {
    // Where the front left and the rear left (each the right one after
    // it) go; -1: nowhere.
    int fl = 0, rl = -1, rl2 = -1;
    float rear_gain = 1.0f;
    switch (channels) {
    case 4: rl = 2; break;
    case 5: rl = 3; break;
    case 6: rl = 4; break;
    case 7: rl = 5; break;
    case 8:
        rl = 4;
        rl2 = 6;
        rear_gain = 0.70710678f;
        break;
    default: break;
    }
    for (int i = 0; i < frames; ++i) {
        float* o = out + static_cast<std::ptrdiff_t>(i) * channels;
        std::fill(o, o + channels, 0.0f);
        o[fl] = front[2 * i];
        o[fl + 1] = front[2 * i + 1];
        if (rear && rl >= 0) {
            o[rl] = rear[2 * i] * rear_gain;
            o[rl + 1] = rear[2 * i + 1] * rear_gain;
            if (rl2 >= 0) {
                o[rl2] = rear[2 * i] * rear_gain;
                o[rl2 + 1] = rear[2 * i + 1] * rear_gain;
            }
        }
    }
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
