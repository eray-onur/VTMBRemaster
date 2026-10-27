#include "openbl/formats/mp3.hpp"

#include "openbl/formats/error.hpp"

#include <algorithm>

#define MINIMP3_IMPLEMENTATION
#include <minimp3.h>

namespace openbl::formats {

AudioClip decode_mp3(std::span<const std::byte> data) {
    mp3dec_t dec;
    mp3dec_init(&dec);
    AudioClip clip;
    const auto* p = reinterpret_cast<const std::uint8_t*>(data.data());
    std::size_t left = data.size();
    mp3d_sample_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    while (left > 0) {
        mp3dec_frame_info_t info{};
        const int frames = mp3dec_decode_frame(&dec, p, static_cast<int>(std::min<std::size_t>(left, 1 << 30)), pcm, &info);
        if (info.frame_bytes == 0) {
            break; // No further frame in the remaining data.
        }
        p += info.frame_bytes;
        left -= static_cast<std::size_t>(info.frame_bytes);
        if (frames == 0) {
            continue; // Skipped data (tags, junk) or a frame without output.
        }
        if (clip.channels == 0) {
            clip.sample_rate = static_cast<std::uint32_t>(info.hz);
            clip.channels = static_cast<std::uint16_t>(info.channels);
        } else if (clip.sample_rate != static_cast<std::uint32_t>(info.hz) ||
                   clip.channels != static_cast<std::uint16_t>(info.channels)) {
            throw FormatError("MP3: sample rate or channel count changes mid-stream");
        }
        clip.samples.insert(clip.samples.end(), pcm, pcm + frames * info.channels);
    }
    if (clip.channels == 0) {
        throw FormatError("MP3: no audio frames");
    }
    return clip;
}

double mp3_seconds(std::span<const std::byte> data) {
    const auto* p = reinterpret_cast<const std::uint8_t*>(data.data());
    const std::size_t n = data.size();
    // A Layer III frame header at i: its length in bytes, its samples and rate.
    struct Frame {
        std::size_t bytes = 0;
        int samples = 0, rate = 0;
    };
    auto frame_at = [&](std::size_t i) -> Frame {
        if (i + 4 > n || p[i] != 0xFF || (p[i + 1] & 0xE0) != 0xE0) {
            return {};
        }
        const int version = (p[i + 1] >> 3) & 3; // 3: MPEG-1, 2: MPEG-2, 0: MPEG-2.5.
        const int layer = (p[i + 1] >> 1) & 3;   // 1: Layer III.
        const int bitrate_index = p[i + 2] >> 4;
        const int rate_index = (p[i + 2] >> 2) & 3;
        if (version == 1 || layer != 1 || bitrate_index == 0 || bitrate_index == 15 || rate_index == 3) {
            return {};
        }
        static constexpr int kMpeg1[] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
        static constexpr int kMpeg2[] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
        static constexpr int kRates[] = {44100, 48000, 32000};
        const bool mpeg1 = version == 3;
        const int rate = kRates[rate_index] >> (mpeg1 ? 0 : version == 2 ? 1 : 2);
        const int kbps = (mpeg1 ? kMpeg1 : kMpeg2)[bitrate_index];
        const int padding = (p[i + 2] >> 1) & 1;
        return {static_cast<std::size_t>((mpeg1 ? 144000 : 72000) * kbps / rate + padding), mpeg1 ? 1152 : 576, rate};
    };
    std::size_t i = 0;
    // An ID3v2 tag: its size is four 7-bit bytes after the 6-byte header.
    if (n >= 10 && p[0] == 'I' && p[1] == 'D' && p[2] == '3') {
        i = 10 + ((std::size_t{p[6]} & 0x7F) << 21 | (std::size_t{p[7]} & 0x7F) << 14 |
                  (std::size_t{p[8]} & 0x7F) << 7 | (std::size_t{p[9]} & 0x7F));
    }
    double seconds = 0;
    while (i + 4 <= n) {
        const Frame f = frame_at(i);
        // A frame counts when another follows it, or it ends the file (a
        // stray sync pattern in junk does not).
        if (f.bytes >= 4 && (i + f.bytes >= n || frame_at(i + f.bytes).bytes)) {
            seconds += static_cast<double>(f.samples) / f.rate;
            i += f.bytes;
        } else {
            ++i;
        }
    }
    return seconds;
}

} // namespace openbl::formats
