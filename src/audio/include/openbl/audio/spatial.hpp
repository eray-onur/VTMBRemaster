#pragma once

// Where a sound is heard from, as the original's engine hears it: Source's
// distance falloff (engine.dll's gain function) and two-speaker
// panning. See docs/AUDIO.md#hearing-a-sound.

namespace openbl::audio {

// How loud a sound of `soundlevel` dB is `distance` units from the listener,
// 0..1: 1 / (distance x its distance multiplier, raised by 4 dB of foliage
// per 1200 units), loud ones compressed above 0.5, the quiet tail falling
// off below 0.01 (snd_refdb 60, snd_refdist 36, snd_gain_min 0.01,
// snd_foliage_db_loss 4). Sound level 0: 1 everywhere.
float distance_gain(int soundlevel, float distance);

struct Stereo {
    float left = 0, right = 0;
};

// Source's two-speaker panning: right = gain (1 + d) / 2, left = gain (1 -
// d) / 2, d the listener's right axis . the unit direction to the sound (0
// when it has none: at the listener, or heard everywhere).
Stereo pan(float gain, float right_dot_direction);

} // namespace openbl::audio
