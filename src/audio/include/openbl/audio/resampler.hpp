#pragma once

// OpenBL's resampling for the options' High Quality Audio (docs/AUDIO.md#the-mixer):
// in place of linear interpolation between a clip's two nearest frames, a
// Kaiser-windowed sinc over the frames around the position, which keeps a
// clip's highs and leaves out the images of them that linear interpolation
// adds when it plays a 11 or 22 kHz clip at the mix's 44.1 kHz.

#include <cstdint>

namespace openbl::audio {

struct SincTaps {
    static constexpr int kZeroCrossings = 16; // Each side of the middle.
    static constexpr int kMaxStep = 4;        // Steps above it are cut off as at it.
    static constexpr double kCutoff = 0.92;   // Of the lower Nyquist rate.
    // Each side: kZeroCrossings / (kCutoff / kMaxStep), rounded up.
    static constexpr int kMaxTaps = 2 * (static_cast<int>(kZeroCrossings * kMaxStep / kCutoff) + 1);
    // weights[n] is for the frame `first + n` frames from the frame before
    // the position.
    int first = 0;
    int count = 0;
    float weights[kMaxTaps];
};

// The weights of the frames around a position `frac` (0..1) past a frame,
// for a clip read `step` frames an output frame: the windowed sinc (beta 8)
// cut off at 0.92 of the lower of the clip's and the output's Nyquist
// rates, the weights summing to 1.
void sinc_taps(double frac, double step, SincTaps& out);

// Steps up to 1 (a clip at or below the output's rate), quicker: sinc_taps'
// weights made at kPhases fractions once, read between the two nearest,
// over the frames kFirst.. kFirst + kTaps - 1 from the frame before the
// position.
struct SincPhase {
    static constexpr int kHalf = 18; // kZeroCrossings / kCutoff, rounded up.
    static constexpr int kTaps = 2 * kHalf;
    static constexpr int kFirst = 1 - kHalf;
    static constexpr int kPhases = 256;
    int row = 0;    // The fraction at or below, in kPhases.
    float t = 0.0f; // How far towards the next.
};
SincPhase sinc_phase(double frac);
// The weight of tap `n` (0..kTaps).
float sinc_weight(const SincPhase& phase, int n);
// The value at the phase of kTaps frames from `frames` (16-bit, one channel
// or two interleaved).
float sinc_mono(const std::int16_t* frames, const SincPhase& phase);
void sinc_stereo(const std::int16_t* frames, const SincPhase& phase, float& left, float& right);

} // namespace openbl::audio
