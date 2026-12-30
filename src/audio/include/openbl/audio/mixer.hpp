#pragma once

// Sound output: decoded clips mixed in software (each resampled to the
// device's rate at its pitch, with its own left and right gains, looping or
// not) into one stream on the default audio device. Without an audio device
// it plays nothing and every sound has ended at once. See docs/AUDIO.md.

#include "openbl/audio/binaural.hpp"
#include "openbl/audio/dsp.hpp"
#include "openbl/audio/limiter.hpp"
#include "openbl/audio/reverb.hpp"
#include "openbl/formats/wav.hpp"

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

struct SDL_AudioStream;

namespace openbl::audio {

// The default playback device held open: opening one takes a third of a
// second, and a Mixer made while it is held opens it at once. Opened on a
// thread of its own, so that the program starts meanwhile.
class HeldDevice {
public:
    HeldDevice();
    ~HeldDevice();
    HeldDevice(const HeldDevice&) = delete;
    HeldDevice& operator=(const HeldDevice&) = delete;
    // Returns once it is open (or could not be).
    void wait();

private:
    bool audio_ = false;
    std::uint32_t device_ = 0;
    std::thread opening_;
};

class Mixer {
public:
    Mixer() : Mixer(true) {}
    // `device` false: no device is opened, and the mix is made by render().
    explicit Mixer(bool device);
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
        // The share of it painted into dsp_room's bus (SND_GetDspMix, 0..1;
        // room_share below); the rest goes to the bus the room's output
        // joins. 0 for sounds the world does not place (the menus').
        float room = 0.0f;
        // OpenBL's: how muffled it is behind walls, 0..1: two one-pole
        // low-passes from about 11 kHz at a fifth to 1 kHz at 1
        // (muffle_cutoff); none with dsp_on off (docs/AUDIO.md#occlusion).
        float muffle = 0.0f;
        // How far ahead of the listener it is: the listener's forward .
        // the unit direction to it (1 ahead, -1 behind; 1 for a sound
        // with no place). With 3D Sound on it sets the front and rear
        // speakers' shares (audio::front_rear), or on two speakers how
        // muffled it is behind (audio::rear_muffle).
        float front = 1.0f;
        // OpenBL's: the share of it the room reverb is fed (set_room_reverb),
        // 0..1, beside the sound itself; none for a dry one.
        float echo = 0.0f;
        // It has a place in the world, that its gains tell left from right:
        // what Headphones places round the head.
        bool placed = false;
        // Where in the clip it starts (seconds), and the part it goes round
        // in place of the clip's marked loop (seconds; it loops).
        double start = 0.0;
        std::optional<std::pair<double, double>> span;
    };
    // The low-passes' cutoff for a muffle (Hz): 20 kHz x (1 / 20)^muffle.
    static float muffle_cutoff(float muffle);

    using Sound = std::uint32_t; // 0: none.
    Sound play(std::shared_ptr<const formats::AudioClip> clip, const Voice& voice);
    // When a sound begins, against another that plays: so that the moment
    // `lead` seconds into it falls where the other next reaches `first` plus
    // a whole number of `period`s (seconds of its clip), or goes round its
    // loop. Counted in samples, not in calls.
    struct Cue {
        Sound on = 0;
        double first = 0.0, period = 0.0, lead = 0.0;
    };
    // Plays a clip from such a moment on; at once if the other is over.
    Sound play_on(std::shared_ptr<const formats::AudioClip> clip, const Voice& voice, const Cue& cue);
    // Whether it still waits for its moment.
    bool waiting(Sound sound) const;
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
    // Changes a playing sound's room share (eased as its gains are).
    void set_room(Sound sound, float share);
    // Changes how muffled a playing sound is (Voice::muffle).
    void set_muffle(Sound sound, float muffle);
    // Changes how far ahead of the listener a playing sound is (Voice::front).
    void set_front(Sound sound, float front);
    // Changes a playing sound's share for the room reverb (Voice::echo).
    void set_echo(Sound sound, float echo);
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
    // dsp_room, as its cvar: the preset dsp_room's slot runs over the room
    // bus (the player's room type, which trigger_environmental_audio sets;
    // 0 none). Applied when the slot is not crossfading; a one-shot that runs
    // out sets it back. Each change writes the preset's mix range (below).
    void set_room_dsp(int preset) { room_dsp_.store(preset); }
    int room_dsp() const { return room_dsp_.load(); }
    // dsp_mix_min, dsp_mix_max, dsp_db_min and dsp_db_mixdrop: their cvar
    // defaults until a room preset is applied, then that preset's
    // (DSP_SetPreset 0x2012d0c0, for the room slot alone).
    struct RoomMix {
        float min = 0.6f, max = 0.99f;
        float db_min = 70.0f, mixdrop = 0.85f;
    };
    RoomMix room_mix() const;
    // dsp_on (the options' Environmental Effects): off, DSP_Process
    // (0x2012f310) returns at once, and no slot runs over the mix.
    void set_dsp_enabled(bool on) { dsp_on_.store(on); }
    // OpenBL's: the options' High Quality Audio (hisound, which changes
    // nothing in the original): each sound resampled through a windowed sinc
    // (audio::sinc_taps), else by linear interpolation (docs/AUDIO.md#the-mixer).
    void set_high_quality(bool on) { high_quality_.store(on); }
    // OpenBL's: while `sound` (a conversation's line) plays, every other
    // sound is lowered to kDuckVolume, easing down over kDuckAttack seconds
    // and back over kDuckRelease: engine.dll's ducking (snd_duckvolume,
    // snd_duckattacktime, snd_duckreleasetime), which the original runs
    // only under voice chat (docs/AUDIO.md#hearing-a-sound). 0: none.
    // `on` is the options' Lower Sounds Under Dialogue.
    void set_ducker(Sound sound) { ducker_.store(sound); }
    void set_ducking(bool on) { ducking_.store(on); }
    // OpenBL's: the options' 3D Sound (docs/AUDIO.md#surround). On a
    // device of four speakers or more, each sound is split between the
    // front and rear pairs as the original's snd_surround split it (which
    // only a command-line token turned on); on two, sounds behind lose a
    // little of their highs. Off: the front pair alone, as vanilla.
    void set_3d(bool on) { sound_3d_.store(on); }
    // OpenBL's: the reverb of the room the listener is in, as measured
    // (game::RoomProbe; docs/AUDIO.md#room-reverb): level 0, none. Silent
    // with dsp_on off and while dsp_room runs a preset, the map's own.
    void set_room_reverb(const RoomAcoustics& room);
    // OpenBL's: the options' Headphones (docs/AUDIO.md#headphones): placed
    // sounds are heard as two ears hear them, on two channels, and
    // dsp_spatial, whose delays a side would undo that, does not run.
    void set_headphones(bool on) { headphones_.store(on); }
    // OpenBL's: half of the options' Balanced Mix (docs/AUDIO.md#balanced-mix):
    // a mix over full scale is turned down round its peaks (audio::Limiter),
    // not cut off, 3 ms late. Off: cut off, as in the original.
    void set_limiter(bool on) { limiter_on_.store(on); }
    // Mixes the next `frames` stereo pairs, -1..1 (for a mixer without a
    // device).
    void render(float* out, int frames);
    // Keeps what is mixed from now on, before the master volume (stereo;
    // the front pair of more speakers), until take_recording.
    void record() { recording_.store(true); }
    std::vector<float> take_recording();
    // The speakers the mix is laid out for: the default device's (4 to
    // 8), else 2.
    int speakers() const { return speakers_; }
    static constexpr float kDuckVolume = 0.4f, kDuckAttack = 0.25f, kDuckRelease = 3.0f;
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
        std::int64_t wait = 0;    // Frames of the mix until it begins (play_on).
        float left = 0, right = 0; // The gains last mixed with.
        float room = 0;            // The room share last mixed with.
        bool started = false;      // Mixed at least once (gains start where they are set).
        bool wrapped = false;      // Gone round its loop at least once (what comes before the loop's start).
        bool filtering = false;    // Its low-passes run (muffle); their states, two a side.
        float low[4] = {0, 0, 0, 0};
        float front = 1;           // Voice::front last mixed with.
        float echo = 0;            // Voice::echo last mixed with.
        Binaural ears;             // Headphones: the sound on its way to each ear.
        bool finished = false;
    };
    // Mixes `frames` stereo frames into `out` (the audio thread); with
    // `rear`, the rear pair's into it; with `rear_cue`, sounds behind
    // are muffled a little (audio::rear_muffle); with `ears`, placed sounds
    // are heard by two ears (audio::Binaural).
    void mix(float* out, float* rear, int frames, bool rear_cue, bool ears);
    static void callback(void* self, SDL_AudioStream* stream, int additional, int total);

    SDL_AudioStream* stream_ = nullptr;
    mutable std::mutex mutex_;
    std::map<Sound, Playing> sounds_;
    Sound next_ = 1;
    bool paused_ = false;
    bool silent_device_ = false; // Made without a device: render() mixes.
    std::atomic<float> volume_{1.0f};
    // The DSP (the audio thread's, but for the queue of spatial values).
    struct Dsp;
    std::unique_ptr<Dsp> dsp_;
    std::vector<std::pair<int, float>> spatial_; // Waiting for the next buffer (under mutex_).
    std::atomic<int> player_dsp_{0};
    std::atomic<int> room_dsp_{0};
    mutable std::mutex room_mix_mutex_;
    RoomMix room_mix_;
    std::atomic<bool> underwater_{false};
    std::atomic<bool> dsp_on_{true};
    std::atomic<bool> high_quality_{true};
    std::atomic<Sound> ducker_{0};
    std::atomic<bool> ducking_{true};
    std::atomic<bool> sound_3d_{true};
    std::atomic<bool> headphones_{false};
    std::atomic<bool> limiter_on_{false};
    Limiter limiter_;         // The audio thread's.
    bool limiting_ = false;   // It ran for the last buffer.
    std::atomic<bool> recording_{false};
    std::vector<float> recorded_; // Under mutex_.
    RoomAcoustics room_acoustics_; // Under mutex_.
    RoomReverb reverb_;            // The audio thread's.
    int speakers_ = 2;
    float duck_ = 1.0f; // The other sounds' gain under the ducker (the audio thread's).
    std::vector<float> wet_;  // This buffer's sounds that are not dry, but for their room shares.
    std::vector<float> room_; // Their room shares: dsp_room's bus.
    std::vector<float> echo_, echoed_; // What feeds the room reverb, and what it gives back.
    std::vector<float> wet_rear_, room_rear_; // The same for the rear pair.
};

} // namespace openbl::audio
