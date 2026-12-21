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

// The original's four speakers (snd_surround; CAudioDirectSound's
// SpatializeChannel, engine.dll 0x20117390): each side's gain split
// between its front speaker, (1 + f) / 2, and its rear one, (1 - f) / 2,
// f the listener's forward . the unit direction to the sound (1 when it
// has none). docs/AUDIO.md#surround.
struct FrontRear {
    float front = 1, rear = 0;
};
FrontRear front_rear(float forward_dot_direction);

// OpenBL's: on two speakers with 3D Sound on, how muffled a sound behind
// the listener is (Mixer::Voice::muffle's scale): kRearMuffle straight
// behind (about 7 kHz), less toward the sides, none beside or ahead.
constexpr float kRearMuffle = 0.35f;
float rear_muffle(float forward_dot_direction);

// The front and rear stereo mixes (`frames` pairs each; `rear` may be
// null: silent) laid out for a device of `channels` speakers, in SDL's
// orders: 4 FL FR BL BR, 5 FL FR LFE BL BR, 6 FL FR FC LFE BL BR, 7 FL FR
// FC LFE BC SL SR, 8 FL FR FC LFE BL BR SL SR. The rear pair goes to the
// back speakers, to the sides on 7, to both at 0.707 on 8; nothing to
// the centre or the LFE. 2 takes the front pair alone.
void spread(const float* front, const float* rear, int frames, int channels, float* out);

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
