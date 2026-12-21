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

// SND_GetDspMix (engine.dll 0x20119690): how much of a sound is painted into
// dsp_room's bus (docs/AUDIO.md#room-effects). A sound latches its range the
// first time it is placed and keeps it while it plays: the cvars'
// dsp_mix_min and dsp_mix_max, both times dsp_db_mixdrop for a quiet sound
// (its level, recovered from its distance multiplier as 20 log10(10^(60/20)
// / (36 x mult)) and truncated, at most dsp_db_min; a sound heard everywhere
// has no multiplier and so a level of 0).
struct RoomRange {
    float min = 0, max = 0;
};
RoomRange room_range(float mix_min, float mix_max, float db_min, float mixdrop, int soundlevel);
// The share `distance` units away (truncated, held to dsp_dist_min 0 ..
// dsp_dist_max 1440): min + (max - min) x distance / 1440.
float room_share(const RoomRange& range, float distance);

} // namespace openbl::audio
