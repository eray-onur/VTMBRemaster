#include "openbl/audio/dsp.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::audio {

FrenzyFilter::FrenzyFilter(int rate) : rate_(std::max(rate, 1)) {
    const auto length = static_cast<std::size_t>(std::ceil((kChorusDelay + kChorusSwing) * rate_)) + 4;
    delay_.assign(length * 2, 0.0f);
    // The low-pass (a second-order Butterworth, the bilinear transform).
    const float w = 2.0f * 3.14159265f * kCutoff / static_cast<float>(rate_);
    const float cw = std::cos(w), alpha = std::sin(w) / (2.0f * 0.70710678f);
    const float a0 = 1.0f + alpha;
    b0_ = (1.0f - cw) / 2.0f / a0;
    b1_ = (1.0f - cw) / a0;
    b2_ = b0_;
    a1_ = -2.0f * cw / a0;
    a2_ = (1.0f - alpha) / a0;
}

void FrenzyFilter::process(float* stereo, int frames, bool on) {
    if (!on && level_ <= 0.0f) {
        return;
    }
    const float up = 1.0f / (kFadeIn * static_cast<float>(rate_));
    const float down = 1.0f / (kFadeOut * static_cast<float>(rate_));
    const std::size_t ring = delay_.size() / 2;
    const double step = 2.0 * 3.14159265358979 * kChorusRate / rate_;
    for (int f = 0; f < frames; ++f) {
        level_ = on ? std::min(level_ + up, 1.0f) : std::max(level_ - down, 0.0f);
        // The chorus: the sound delayed by a swinging amount, read between samples.
        const float lag = (kChorusDelay + kChorusSwing * kChorusDepth * static_cast<float>(std::sin(phase_))) *
                          static_cast<float>(rate_);
        phase_ += step;
        if (phase_ > 2.0 * 3.14159265358979) {
            phase_ -= 2.0 * 3.14159265358979;
        }
        const float back = static_cast<float>(at_) - lag + static_cast<float>(ring);
        const auto i0 = static_cast<std::size_t>(back) % ring;
        const std::size_t i1 = (i0 + 1) % ring;
        const float t = back - std::floor(back);
        for (int c = 0; c < 2; ++c) {
            const float dry = stereo[2 * f + c];
            delay_[2 * at_ + static_cast<std::size_t>(c)] = dry;
            const float late = delay_[2 * i0 + static_cast<std::size_t>(c)] +
                               (delay_[2 * i1 + static_cast<std::size_t>(c)] - delay_[2 * i0 + static_cast<std::size_t>(c)]) * t;
            float x = dry * (1.0f - kChorusMix) + late * kChorusMix;
            // The low-pass, twice.
            for (int k = 0; k < 2; ++k) {
                Biquad& q = lp_[static_cast<std::size_t>(c * 2 + k)];
                const float y = b0_ * x + q.z1;
                q.z1 = b1_ * x - a1_ * y + q.z2;
                q.z2 = b2_ * x - a2_ * y;
                x = y;
            }
            const float wet = x * kFilterGain;
            const float m = kMix * level_;
            stereo[2 * f + c] = dry * (1.0f - m) + wet * m;
        }
        at_ = (at_ + 1) % ring;
    }
    if (level_ <= 0.0f) {
        // Faded out: nothing left over for the next time.
        std::fill(delay_.begin(), delay_.end(), 0.0f);
        lp_ = {};
    }
}

} // namespace openbl::audio
