#pragma once

// Sound effects on a stretch of the mix (docs/AUDIO.md#the-frenzys-filter).

#include <array>
#include <vector>

namespace openbl::audio {

// The frenzy's filter: scripts/dsp_presets.txt's preset 140 ("Frenzy
// player DSP"), the frenzying player's dsp_player. In series: a chorus (a
// sine at 10 Hz, depth 1.0, mixed 0.7 with the clean sound), then a
// low-pass at 3000 Hz (MED quality: two filters in series) with gain 0.9;
// the processed sound mixed 0.8 with the clean (the preset's mix_max).
// *OpenBL's:* the chorus's delay (10 ms swung 5 ms either way by the depth)
// and the filters' shape (12 dB an octave each) are its own, Source's DSP
// code not being read; it fades in over 0.1 s and out over 0.75 s (the
// preset's fade).
class FrenzyFilter {
public:
    explicit FrenzyFilter(int rate = 48000);
    // Filters `frames` stereo frames in place, on or fading out: when off
    // and faded, the sound passes untouched.
    void process(float* stereo, int frames, bool on);
    // How much of it is heard now, 0 to 1.
    float level() const { return level_; }

    static constexpr float kChorusRate = 10.0f, kChorusDepth = 1.0f, kChorusMix = 0.7f;
    static constexpr float kCutoff = 3000.0f, kFilterGain = 0.9f, kMix = 0.8f;
    static constexpr float kFadeIn = 0.1f, kFadeOut = 0.75f;
    static constexpr float kChorusDelay = 0.010f, kChorusSwing = 0.005f; // Seconds (OpenBL's).

private:
    struct Biquad {
        float z1 = 0, z2 = 0;
    };
    int rate_;
    std::vector<float> delay_; // A stereo ring.
    std::size_t at_ = 0;
    double phase_ = 0;
    float level_ = 0;
    float b0_ = 0, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0; // The low-pass.
    std::array<Biquad, 4> lp_{};                        // Two in series per side.
};

} // namespace openbl::audio
