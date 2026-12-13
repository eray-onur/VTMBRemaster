#include "openbl/audio/mixer.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace openbl::audio {

// The slots MIX_PaintChannels runs (engine.dll 0x20135ab0; docs/AUDIO.md#room-effects),
// as DSP_Init (0x201318c0) makes them: dsp_water (14, mono, 100 ms
// crossfades), dsp_player (mono, 100 ms) and dsp_spatial (40, a side each,
// 300 ms). dsp_room stays at 0 in the shipped game (nothing sets it), which
// passes the sound through, so it is not run here; dsp_speaker never runs in
// the original (its pass is gated on a byte nothing sets).
struct Mixer::Dsp {
    std::vector<dsp::PresetDef> presets;
    dsp::Random random;
    dsp::Slot water, player, spatial;
    int player_saved = 0; // The cvar as last applied (DSP_CheckNewPresets).
    std::vector<int> pairs;
    explicit Dsp(std::vector<dsp::PresetDef> defs)
        : presets(std::move(defs)), water(presets, 14, 100.0f, 1, random), player(presets, 0, 100.0f, 1, random),
          spatial(presets, 40, 300.0f, 2, random) {}
};

Mixer::Mixer() {
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "audio: %s\n", SDL_GetError());
        return;
    }
    // The mix: 32-bit float stereo at 44.1 kHz; SDL converts it for the device.
    const SDL_AudioSpec spec{SDL_AUDIO_F32, 2, kRate};
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &Mixer::callback, this);
    if (!stream_) {
        std::fprintf(stderr, "audio: no playback device (%s)\n", SDL_GetError());
        return;
    }
    SDL_ResumeAudioStreamDevice(stream_);
}

Mixer::~Mixer() {
    if (stream_) {
        SDL_DestroyAudioStream(stream_); // Stops the callback first.
    }
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

void Mixer::callback(void* self, SDL_AudioStream* stream, int additional, int) {
    if (additional <= 0) {
        return;
    }
    const int frames = additional / static_cast<int>(2 * sizeof(float));
    thread_local std::vector<float> buffer;
    buffer.assign(static_cast<std::size_t>(frames) * 2, 0.0f);
    static_cast<Mixer*>(self)->mix(buffer.data(), frames);
    SDL_PutAudioStreamData(stream, buffer.data(), frames * static_cast<int>(2 * sizeof(float)));
}

void Mixer::mix(float* out, int frames) {
    wet_.assign(static_cast<std::size_t>(frames) * 2, 0.0f);
    std::vector<std::pair<int, float>> spatial;
    {
        std::lock_guard lock(mutex_);
        spatial.swap(spatial_);
        for (auto& [id, s] : sounds_) {
            if (s.finished || (paused_ && s.voice.pausable)) {
                continue;
            }
            // The dry sounds straight out; the rest through the DSP.
            float* const into = s.voice.dry ? out : wet_.data();
            const formats::AudioClip& clip = *s.clip;
            const std::size_t length = clip.frames();
            const bool loops = s.voice.loop || clip.loop.has_value();
            const double loop_start = clip.loop ? clip.loop->first : 0.0;
            const double loop_end = clip.loop ? clip.loop->second : static_cast<double>(length);
            const double step = static_cast<double>(s.voice.pitch) * clip.sample_rate / kRate;
            if (!s.started) {
                s.left = s.voice.left;
                s.right = s.voice.right;
                s.started = true;
            }
            // Gains ease from the last buffer's to the ones set now.
            const float l0 = s.left, r0 = s.right;
            const float dl = (s.voice.left - l0) / static_cast<float>(frames);
            const float dr = (s.voice.right - r0) / static_cast<float>(frames);
            const std::int16_t* samples = clip.samples.data();
            const bool stereo = clip.channels == 2;
            // The frame after `i`, as the loop wraps it.
            auto next = [&](std::size_t i) -> std::size_t {
                ++i;
                if (loops && static_cast<double>(i) >= loop_end) {
                    i = static_cast<std::size_t>(loop_start);
                }
                return std::min(i, length - 1);
            };
            for (int f = 0; f < frames; ++f) {
                if (s.frame >= (loops ? loop_end : static_cast<double>(length))) {
                    if (!loops || loop_end <= loop_start) {
                        s.finished = true;
                        break;
                    }
                    s.frame = loop_start + std::fmod(s.frame - loop_start, loop_end - loop_start);
                }
                const auto i = static_cast<std::size_t>(s.frame);
                const auto j = next(i);
                const float t = static_cast<float>(s.frame - static_cast<double>(i));
                const float gl = l0 + dl * static_cast<float>(f);
                const float gr = r0 + dr * static_cast<float>(f);
                if (stereo) {
                    const float a = samples[2 * i] + (samples[2 * j] - samples[2 * i]) * t;
                    const float b = samples[2 * i + 1] + (samples[2 * j + 1] - samples[2 * i + 1]) * t;
                    into[2 * f] += a * gl;
                    into[2 * f + 1] += b * gr;
                } else {
                    const float a = samples[i] + (samples[j] - samples[i]) * t;
                    into[2 * f] += a * gl;
                    into[2 * f + 1] += a * gr;
                }
                s.frame += step;
            }
            s.left = s.voice.left;
            s.right = s.voice.right;
        }
    }
    std::unique_lock dsp_lock(mutex_); // set_dsp_presets replaces it under the lock.
    if (Dsp* d = dsp_.get()) {
        // DSP_CheckNewPresets: a one-shot that ran out sets its cvar back
        // (applied on the next buffer); a changed cvar is taken when its slot
        // is not crossfading.
        const int wanted = player_dsp_.load();
        if (wanted == d->player_saved && !d->player.crossfading() && d->player.expired()) {
            player_dsp_.store(d->player.oneshot_return());
        }
        if (wanted != d->player_saved && !d->player.crossfading()) {
            d->player.set_preset(wanted);
            d->player_saved = wanted;
        }
        for (const auto& [channel, value] : spatial) {
            d->spatial.change_value(channel, 0, value);
        }
        // The paint buffer is integers: the samples truncated.
        d->pairs.resize(static_cast<std::size_t>(frames) * 2);
        for (std::size_t i = 0; i < d->pairs.size(); ++i) {
            d->pairs[i] = static_cast<int>(wet_[i]);
        }
        if (dsp_on_.load()) {
            if (underwater_.load()) {
                d->water.process(d->pairs.data(), frames);
            }
            d->player.process(d->pairs.data(), frames);
            d->spatial.process(d->pairs.data(), frames);
        }
        for (std::size_t i = 0; i < d->pairs.size(); ++i) {
            out[i] += static_cast<float>(d->pairs[i]);
        }
    } else {
        for (std::size_t i = 0; i < wet_.size(); ++i) {
            out[i] += wet_[i];
        }
    }
    // Samples are 16-bit integers: clipped to them (MIX_ClipPaintBuffer), to
    // -1..1 with the master volume.
    const float scale = volume_.load() / 32768.0f;
    for (int i = 0; i < frames * 2; ++i) {
        out[i] = std::clamp(out[i], -32767.0f, 32767.0f) * scale;
    }
}

void Mixer::set_dsp_presets(std::string_view text) {
    auto d = std::make_unique<Dsp>(dsp::parse_presets(text));
    std::lock_guard lock(mutex_);
    dsp_ = std::move(d);
}

void Mixer::set_spatial(int channel, float value) {
    std::lock_guard lock(mutex_);
    spatial_.emplace_back(channel, value);
}

Mixer::Sound Mixer::play(std::shared_ptr<const formats::AudioClip> clip, const Voice& voice) {
    if (!stream_ || !clip || clip->samples.empty() || clip->channels == 0 || clip->channels > 2 ||
        clip->sample_rate == 0) {
        return 0;
    }
    std::lock_guard lock(mutex_);
    const Sound sound = next_++;
    Playing& p = sounds_[sound];
    p.clip = std::move(clip);
    p.voice = voice;
    return sound;
}

Mixer::Sound Mixer::play(const formats::AudioClip& clip, float volume) {
    Voice voice;
    voice.left = voice.right = volume;
    return play(std::make_shared<const formats::AudioClip>(clip), voice);
}

bool Mixer::playing(Sound sound) const {
    std::lock_guard lock(mutex_);
    const auto it = sounds_.find(sound);
    return it != sounds_.end() && !it->second.finished;
}

float Mixer::position(Sound sound) const {
    std::lock_guard lock(mutex_);
    const auto it = sounds_.find(sound);
    if (it == sounds_.end() || it->second.finished) {
        return 0.0f;
    }
    return static_cast<float>(it->second.frame / it->second.clip->sample_rate);
}

void Mixer::stop(Sound sound) {
    std::shared_ptr<const formats::AudioClip> clip; // Freed after the lock is let go.
    std::lock_guard lock(mutex_);
    if (const auto it = sounds_.find(sound); it != sounds_.end()) {
        clip = std::move(it->second.clip);
        sounds_.erase(it);
    }
}

void Mixer::stop_all() {
    std::map<Sound, Playing> old;
    {
        std::lock_guard lock(mutex_);
        old.swap(sounds_);
    }
}

void Mixer::set_gains(Sound sound, float left, float right) {
    std::lock_guard lock(mutex_);
    if (const auto it = sounds_.find(sound); it != sounds_.end()) {
        it->second.voice.left = left;
        it->second.voice.right = right;
    }
}

void Mixer::set_pitch(Sound sound, float pitch) {
    std::lock_guard lock(mutex_);
    if (const auto it = sounds_.find(sound); it != sounds_.end()) {
        it->second.voice.pitch = pitch;
    }
}

void Mixer::set_paused(bool paused) {
    std::lock_guard lock(mutex_);
    paused_ = paused;
}

void Mixer::set_volume(float volume) {
    volume_.store(volume);
}

void Mixer::update() {
    std::vector<std::shared_ptr<const formats::AudioClip>> done; // Freed outside the lock.
    std::lock_guard lock(mutex_);
    for (auto it = sounds_.begin(); it != sounds_.end();) {
        if (it->second.finished) {
            done.push_back(std::move(it->second.clip));
            it = sounds_.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace openbl::audio
