#pragma once

// OpenBL's: the mix kept under full scale by turning it down round its
// peaks, in place of cutting them off (docs/AUDIO.md#balanced-mix).

#include <cstddef>
#include <vector>

namespace openbl::audio {

// Looks kAhead frames ahead: the gain is down to where a peak needs it as
// the peak is heard, and comes back over about kRelease seconds. A mix under
// kTop goes through as it is, kDelay frames late.
class Limiter {
public:
    static constexpr float kTop = 32767.0f * 0.966f; // -0.3 dB, 16-bit scale.
    static constexpr std::size_t kAhead = 128;       // 2.9 ms at 44.1 kHz.
    static constexpr std::size_t kDelay = kAhead - 1;
    static constexpr float kRelease = 0.12f;

    // `frames` stereo frames in place; `rear`, the rear pair's (or null),
    // turned down with them.
    void process(float* front, float* rear, int frames);
    // Forgets what is on its way through.
    void reset();
    // The least gain of the last buffer (1: nothing was turned down).
    float least() const { return least_; }

private:
    // Rings of the last kAhead frames, at `at_`.
    std::vector<float> late_ = std::vector<float>(kAhead * 4, 0.0f); // The sound: front and rear pairs.
    std::vector<float> need_ = std::vector<float>(kAhead, 1.0f);     // The gain each frame needs.
    std::vector<float> held_ = std::vector<float>(kAhead, 1.0f);     // The gain held for it.
    std::size_t at_ = 0;
    std::size_t down_ = 0; // Frames in held_ under 1.
    float now_ = 1.0f;
    float least_ = 1.0f;
};

} // namespace openbl::audio
