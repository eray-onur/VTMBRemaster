#pragma once

// How loud a recording sounds (ITU-R BS.1770, what broadcasters measure by),
// and making it louder without clipping: for evening the voices
// (docs/AUDIO.md#even-voices; OpenBL's).

#include "openbl/formats/wav.hpp"

#include <optional>

namespace openbl::audio {

// Its integrated loudness, LUFS: K-weighted, over 400 ms blocks, those
// silent (under -70) or 10 below the rest left out. Nothing for silence.
std::optional<float> loudness(const formats::AudioClip& clip);

// The clip `decibels` louder. Its peaks are held just under full scale by
// lowering what is round them (5 ms before, back over about 80 ms), not by
// cutting them off.
formats::AudioClip louder(const formats::AudioClip& clip, float decibels);

// `clip` from `from` to `until` (seconds), eased in over 3 ms and out over
// its last 40%, its peak brought to half of full scale.
formats::AudioClip part(const formats::AudioClip& clip, float from, float until);

} // namespace openbl::audio
