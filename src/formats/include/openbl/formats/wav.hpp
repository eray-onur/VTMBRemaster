#pragma once

// WAV audio: uncompressed PCM (8/16-bit) and Microsoft ADPCM (format 2),
// which 98% of the game's .wav files use. See docs/formats/audio.md.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace openbl::formats {

struct AudioClip {
    std::uint32_t sample_rate = 0;
    std::uint16_t channels = 0;
    std::vector<std::int16_t> samples; // Interleaved.
    // Sample count from the file's "fact" chunk, if present (compressed formats).
    std::uint32_t declared_frames = 0;
    // The loop the file marks ("smpl" loop, or a "cue " point looping to the
    // end), in frames: first and one past the last. Empty: none, the sound
    // plays once unless whoever plays it loops it.
    std::optional<std::pair<std::uint32_t, std::uint32_t>> loop;

    std::size_t frames() const { return channels ? samples.size() / channels : 0; }
    double seconds() const { return sample_rate ? static_cast<double>(frames()) / sample_rate : 0.0; }
};

// Throws FormatError on malformed or unsupported data.
AudioClip decode_wav(std::span<const std::byte> data);

// What a WAV file's headers say without decoding it: how long it plays, in
// seconds (the "fact" chunk, else the data's size), and whether it marks a
// loop. Throws FormatError as decode_wav does.
struct WavInfo {
    double seconds = 0;
    bool loops = false;
};
WavInfo wav_info(std::span<const std::byte> data);

} // namespace openbl::formats
