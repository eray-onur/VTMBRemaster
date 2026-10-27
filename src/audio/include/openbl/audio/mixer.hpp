#pragma once

// Sound output: decoded clips mixed in software (each resampled to the
// device's rate at its pitch, with its own left and right gains, looping or
// not) into one stream on the default audio device. Without an audio device
// it plays nothing and every sound has ended at once. See docs/AUDIO.md.

#include "openbl/formats/wav.hpp"

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>

struct SDL_AudioStream;

namespace openbl::audio {

class Mixer {
public:
    Mixer();
    ~Mixer();
    Mixer(const Mixer&) = delete;
    Mixer& operator=(const Mixer&) = delete;

    bool has_device() const { return stream_ != nullptr; }

    // How a sound plays.
    struct Voice {
        float left = 1.0f, right = 1.0f; // Gains per speaker; a stereo clip's channels keep to their sides.
        float pitch = 1.0f;              // Playback rate (2: an octave up, twice as fast).
        // Loops the clip's marked loop (AudioClip::loop), else all of it.
        // Clips with a marked loop loop anyway, as the original's do.
        bool loop = false;
        // Holds while the mixer is paused: the game's sounds, but not its
        // music marked NoPause, the menus' or a conversation's.
        bool pausable = false;
    };

    using Sound = std::uint32_t; // 0: none.
    Sound play(std::shared_ptr<const formats::AudioClip> clip, const Voice& voice);
    // Starts playing a copy of a clip, once, centred; volume 0..1.
    Sound play(const formats::AudioClip& clip, float volume = 1.0f);
    // Whether it is still playing (false for 0, stopped or finished sounds).
    bool playing(Sound sound) const;
    // How far it has played, in seconds of the clip (what has been mixed for
    // the device); 0 for a sound that is not playing.
    float position(Sound sound) const;
    void stop(Sound sound);
    void stop_all();
    // Changes a playing sound's gains (eased over the next buffer, so they
    // do not click) or pitch.
    void set_gains(Sound sound, float left, float right);
    void set_pitch(Sound sound, float pitch);
    // Pausable sounds hold where they are (the game stopped for a menu).
    void set_paused(bool paused);
    // Every sound's loudness, 0..1 (the options' Volume).
    void set_volume(float volume);
    // Frees finished sounds (call once a frame).
    void update();

    // The device's rate and channels the mix is made at.
    static constexpr int kRate = 48000;

private:
    struct Playing {
        std::shared_ptr<const formats::AudioClip> clip;
        Voice voice;
        double frame = 0;         // Where in the clip, in its frames.
        float left = 0, right = 0; // The gains last mixed with.
        bool started = false;      // Mixed at least once (gains start where they are set).
        bool finished = false;
    };
    // Mixes `frames` stereo frames into `out` (the audio thread).
    void mix(float* out, int frames);
    static void callback(void* self, SDL_AudioStream* stream, int additional, int total);

    SDL_AudioStream* stream_ = nullptr;
    mutable std::mutex mutex_;
    std::map<Sound, Playing> sounds_;
    Sound next_ = 1;
    bool paused_ = false;
    std::atomic<float> volume_{1.0f};
};

} // namespace openbl::audio
