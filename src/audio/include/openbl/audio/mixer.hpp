#pragma once

// Sound output: decoded clips played on the default audio device, mixed by
// SDL (one stream per sound, resampled to the device's rate). Without an
// audio device it plays nothing and every sound has ended at once.

#include "openbl/formats/wav.hpp"

#include <cstdint>
#include <map>

struct SDL_AudioStream;

namespace openbl::audio {

class Mixer {
public:
    Mixer();
    ~Mixer();
    Mixer(const Mixer&) = delete;
    Mixer& operator=(const Mixer&) = delete;

    bool has_device() const { return device_ != 0; }

    using Sound = std::uint32_t; // 0: none.
    // Starts playing a clip; volume 0..1.
    Sound play(const formats::AudioClip& clip, float volume = 1.0f);
    // Whether it is still playing (false for 0, stopped or finished sounds).
    bool playing(Sound sound) const;
    // How far it has played, in seconds (what has left the stream for the
    // device); 0 for a sound that is not playing.
    float position(Sound sound) const;
    void stop(Sound sound);
    // Every sound's loudness, 0..1 (the options' Volume).
    void set_volume(float volume);
    // Frees finished sounds' streams (call once a frame).
    void update();

private:
    std::uint32_t device_ = 0;
    struct Stream {
        SDL_AudioStream* stream = nullptr;
        int bytes = 0;            // Put into it.
        float bytes_per_second = 0;
    };
    std::map<Sound, Stream> streams_;
    Sound next_ = 1;
};

} // namespace openbl::audio
