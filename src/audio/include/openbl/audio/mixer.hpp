#pragma once

// Sound output: decoded clips mixed in software (each resampled to the
// device's rate at its pitch, with its own left and right gains, looping or
// not) into one stream on the default audio device. Without an audio device
// it plays nothing and every sound has ended at once. See docs/AUDIO.md.

#include "openbl/audio/dsp.hpp"
#include "openbl/formats/wav.hpp"

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string_view>
#include <vector>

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
        // No room effects (sound flag 0x800: a scheme's Dry, ambient_generic's
        // flag_no_sfx): added after the DSP slots, as engine.dll's dry buffer.
        bool dry = false;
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
    // engine.dll's DSP slots over every sound but the dry ones
    // (docs/AUDIO.md#room-effects), from scripts/dsp_presets.txt's text: none
    // run until it is given.
    void set_dsp_presets(std::string_view text);
    // dsp_player, as its cvar: the preset it runs (the frenzy's 140; 0 none).
    // A one-shot preset that runs out sets it back.
    void set_player_dsp(int preset) { player_dsp_.store(preset); }
    int player_dsp() const { return player_dsp_.load(); }
    // dsp_on (the options' Environmental Effects): off, DSP_Process
    // (0x2012f310) returns at once, and no slot runs over the mix.
    void set_dsp_enabled(bool on) { dsp_on_.store(on); }
    // The local player's eyes under water: dsp_water's preset (14) runs.
    void set_underwater(bool under) { underwater_.store(under); }
    // The spatial pass's value for dsp_spatial's delay on `channel` (0 left,
    // 1 right): DSP_ChangePresetValue on its first processor.
    void set_spatial(int channel, float value);
    // Frees finished sounds (call once a frame).
    void update();

    // The device's rate and channels the mix is made at: engine.dll's 44100,
    // which its DSP is written for.
    static constexpr int kRate = 44100;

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
    // The DSP (the audio thread's, but for the queue of spatial values).
    struct Dsp;
    std::unique_ptr<Dsp> dsp_;
    std::vector<std::pair<int, float>> spatial_; // Waiting for the next buffer (under mutex_).
    std::atomic<int> player_dsp_{0};
    std::atomic<bool> underwater_{false};
    std::atomic<bool> dsp_on_{true};
    std::vector<float> wet_; // This buffer's sounds that are not dry.
};

} // namespace openbl::audio
