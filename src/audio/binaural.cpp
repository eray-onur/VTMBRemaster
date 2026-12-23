#include "openbl/audio/binaural.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::audio {
namespace {

constexpr float kRate = 44100.0f;      // Mixer::kRate.
constexpr float kPi = 3.14159265f;
constexpr float kAcross = 0.0875f / 343.0f * kRate; // A head's radius, in samples of sound's travel.
constexpr float kCorner = 2.0f * 343.0f / 0.0875f;  // Where the shadow sets in, radians a second.

// The highs an ear gets from `angle` off its axis.
float shadow(float angle) {
    return 1.05f + 0.95f * std::cos(angle * 1.2f);
}

} // namespace

EarPath ear_path(float toward) {
    const float t = std::clamp(toward, -1.0f, 1.0f);
    const float angle = std::acos(t);
    // Woodworth: straight to a near ear, round the head to a far one;
    // counted from the nearest a sound can be.
    const float way = angle < kPi / 2 ? -t : angle - kPi / 2;
    // Over what a sound straight ahead gets, so that one is heard as it is.
    return {(1.0f + way) * kAcross, shadow(angle) / shadow(kPi / 2)};
}

void Binaural::start(float side, int frames) {
    for (std::size_t e = 0; e < 2; ++e) {
        const EarPath to = ear_path(e == 0 ? -side : side);
        Ear& ear = ears_[e];
        if (!started_) {
            ear.delay = to.delay;
            ear.highs = to.highs;
        }
        ear.delay_step = (to.delay - ear.delay) / static_cast<float>(std::max(frames, 1));
        ear.highs_step = (to.highs - ear.highs) / static_cast<float>(std::max(frames, 1));
    }
    started_ = true;
}

void Binaural::next(float x, float& left, float& right) {
    held_[at_] = x;
    constexpr float k = 2.0f * kRate;
    float out[2];
    for (std::size_t e = 0; e < 2; ++e) {
        Ear& ear = ears_[e];
        ear.delay += ear.delay_step;
        ear.highs += ear.highs_step;
        const float d = std::clamp(ear.delay, 0.0f, static_cast<float>(kHistory - 2));
        const auto whole = static_cast<std::size_t>(d);
        const float part = d - static_cast<float>(whole);
        const float a = held_[(at_ - whole) & (kHistory - 1)];
        const float b = held_[(at_ - whole - 1) & (kHistory - 1)];
        const float in = a + (b - a) * part;
        // (highs s + corner) / (s + corner), by the bilinear transform.
        const float y = ((kCorner + ear.highs * k) * in + (kCorner - ear.highs * k) * ear.x1 - (kCorner - k) * ear.y1) /
                        (kCorner + k);
        ear.x1 = in;
        ear.y1 = y;
        out[e] = y;
    }
    at_ = (at_ + 1) & (kHistory - 1);
    left = out[0];
    right = out[1];
}

} // namespace openbl::audio
