#pragma once

// OpenBL's headphone sound (docs/AUDIO.md#headphones): where a sound is, as
// two ears hear it. A head is a ball (Brown and Duda's model): the ear
// turned away gets the sound later (up to 0.66 ms) and duller, the near one
// brighter; low notes reach both alike.

#include <array>
#include <cstddef>

namespace openbl::audio {

// For one ear, a sound `toward` (the ear's outward axis . the unit direction
// to the sound: 1 straight at it, -1 on the far side).
struct EarPath {
    float delay = 0;  // Samples at the mix's rate, 0 or more.
    float highs = 1;  // The gain of the highs; the lows' is 1.
};
EarPath ear_path(float toward);

class Binaural {
public:
    static constexpr std::size_t kHistory = 64; // A power of two past the longest delay.
    // One buffer's worth of mono samples to each ear (`left`, `right`
    // written), easing from where the sound was last to `side` (the
    // listener's right . the direction to it).
    void start(float side, int frames);
    void next(float x, float& left, float& right);

private:
    struct Ear {
        float delay = 0, delay_step = 0;
        float highs = 1, highs_step = 0;
        float x1 = 0, y1 = 0;
    };
    std::array<Ear, 2> ears_{};
    std::array<float, kHistory> held_{};
    std::size_t at_ = 0;
    bool started_ = false;
};

} // namespace openbl::audio
