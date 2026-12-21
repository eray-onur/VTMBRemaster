#include "openbl/audio/mixer.hpp"

#include "openbl/audio/resampler.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace openbl::audio {

// The slots MIX_PaintChannels runs (engine.dll 0x20135ab0; docs/AUDIO.md#room-effects),
// as DSP_Init (0x201318c0) makes them: dsp_room (mono, 200 ms crossfades)
// over the room bus alone, then dsp_water (14, mono, 100 ms), dsp_player
// (mono, 100 ms) and dsp_spatial (40, a side each, 300 ms) over the room
// bus's output and the rest together; dsp_speaker never runs in the original
// (its pass is gated on a byte nothing sets).
struct Mixer::Dsp {
    std::vector<dsp::PresetDef> presets;
    dsp::Random random;
    dsp::Slot room, water, player, spatial;
    int room_saved = 0, player_saved = 0; // The cvars as last applied (DSP_CheckNewPresets).
    std::vector<int> pairs, room_pairs;
    explicit Dsp(std::vector<dsp::PresetDef> defs)
        : presets(std::move(defs)), room(presets, 0, 200.0f, 1, random), water(presets, 14, 100.0f, 1, random),
          player(presets, 0, 100.0f, 1, random), spatial(presets, 40, 300.0f, 2, random) {}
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
    room_.assign(static_cast<std::size_t>(frames) * 2, 0.0f);
    std::vector<std::pair<int, float>> spatial;
    const bool high_quality = high_quality_.load();
    const bool dsp_on = dsp_on_.load();
    // Ducking (OpenBL's): the gain every sound but the ducker eases to over
    // this buffer, linearly at the attack's or release's rate.
    const Sound ducker = ducker_.load();
    const float duck0 = duck_;
    float duck1 = duck0;
    constexpr float kUnset = 1e30f; // A low-pass state not yet started.
    SincTaps taps;
    {
        std::lock_guard lock(mutex_);
        spatial.swap(spatial_);
        {
            const auto d = ducker ? sounds_.find(ducker) : sounds_.end();
            const bool under = ducking_.load() && d != sounds_.end() && !d->second.finished &&
                               !(paused_ && d->second.voice.pausable);
            const float span = static_cast<float>(frames) / kRate;
            duck1 = under ? std::max(kDuckVolume, duck0 - span * (1.0f - kDuckVolume) / kDuckAttack)
                          : std::min(1.0f, duck0 + span * (1.0f - kDuckVolume) / kDuckRelease);
            duck_ = duck1;
        }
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
                s.room = s.voice.room;
                s.started = true;
            }
            // Behind walls (OpenBL's): the low-passes' coefficient for this
            // buffer; starting, they start from the sound as it is.
            const bool muffled = dsp_on && s.voice.muffle > 0.001f;
            if (muffled && !s.filtering) {
                s.filtering = true;
                std::fill(std::begin(s.low), std::end(s.low), kUnset);
            }
            s.filtering = muffled;
            const float k = muffled ? 1.0f - std::exp(-2.0f * 3.14159265f * muffle_cutoff(s.voice.muffle) / kRate)
                                    : 1.0f;
            // Gains ease from the last buffer's to the ones set now (and the
            // ducking's, but for the ducker).
            const bool ducked = id != ducker && (duck0 < 1.0f || duck1 < 1.0f);
            const float k0 = ducked ? duck0 : 1.0f, k1 = ducked ? duck1 : 1.0f;
            const float l0 = s.left * k0, r0 = s.right * k0;
            const float dl = (s.voice.left * k1 - l0) / static_cast<float>(frames);
            const float dr = (s.voice.right * k1 - r0) / static_cast<float>(frames);
            // The room share too; a sound with none paints one bus.
            const float m0 = s.voice.dry ? 0.0f : s.room;
            const float dm = s.voice.dry ? 0.0f : (s.voice.room - m0) / static_cast<float>(frames);
            const bool shared = m0 > 0.0f || dm != 0.0f;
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
            // High Quality Audio: frame `k` as the loop wraps it (what came
            // before the loop's start, once it has gone round, is its end),
            // silence outside the clip.
            const auto first_loop = static_cast<std::int64_t>(loop_start);
            const auto end_loop = static_cast<std::int64_t>(loop_end);
            const std::int64_t span = end_loop - first_loop;
            const auto sample = [&](std::int64_t k, int channel) -> float {
                if (loops && span > 0) {
                    if (k >= end_loop) {
                        k = first_loop + (k - first_loop) % span;
                    } else if (k < first_loop && s.wrapped) {
                        k = end_loop - 1 - (first_loop - 1 - k) % span;
                    }
                }
                if (k < 0 || k >= static_cast<std::int64_t>(length)) {
                    return 0.0f;
                }
                return samples[static_cast<std::size_t>(k) * clip.channels + static_cast<std::size_t>(channel)];
            };
            // A clip read frame for frame stays on its frames: nothing to
            // filter. Nor a sound this quiet: linear interpolation's images
            // of it are far below hearing, and it costs a tenth as much.
            constexpr float kQuiet = 0.05f; // -26 dB.
            const bool resample = high_quality && step != 1.0 &&
                                  std::max({std::abs(l0), std::abs(r0), std::abs(s.voice.left),
                                            std::abs(s.voice.right)}) >= kQuiet;
            // Steps up to 1 (the clip at or below the mix's rate) take the
            // table of weights; faster ones have theirs made each frame.
            const bool phased = step <= 1.0;
            for (int f = 0; f < frames; ++f) {
                if (s.frame >= (loops ? loop_end : static_cast<double>(length))) {
                    if (!loops || loop_end <= loop_start) {
                        s.finished = true;
                        break;
                    }
                    s.frame = loop_start + std::fmod(s.frame - loop_start, loop_end - loop_start);
                    s.wrapped = true;
                }
                const auto i = static_cast<std::size_t>(s.frame);
                const auto j = next(i);
                const float t = static_cast<float>(s.frame - static_cast<double>(i));
                const float gl = l0 + dl * static_cast<float>(f);
                const float gr = r0 + dr * static_cast<float>(f);
                float a, b;
                if (resample) {
                    const double frac = s.frame - static_cast<double>(i);
                    SincPhase phase;
                    int first = SincPhase::kFirst, count = SincPhase::kTaps;
                    if (phased) {
                        phase = sinc_phase(frac);
                    } else {
                        sinc_taps(frac, step, taps);
                        first = taps.first;
                        count = taps.count;
                    }
                    const std::int64_t from = static_cast<std::int64_t>(i) + first;
                    const std::int64_t to = from + count;
                    a = b = 0.0f;
                    const bool inside = from >= 0 && to <= static_cast<std::int64_t>(length) &&
                                        (!loops || (to <= end_loop && (!s.wrapped || from >= first_loop)));
                    if (inside && phased) {
                        // The whole window in the clip, inside its loop once it wraps.
                        if (stereo) {
                            sinc_stereo(samples + 2 * from, phase, a, b);
                        } else {
                            a = b = sinc_mono(samples + from, phase);
                        }
                    } else if (inside) {
                        if (stereo) {
                            const std::int16_t* p = samples + 2 * from;
                            for (int n = 0; n < taps.count; ++n) {
                                a += p[2 * n] * taps.weights[n];
                                b += p[2 * n + 1] * taps.weights[n];
                            }
                        } else {
                            const std::int16_t* p = samples + from;
                            for (int n = 0; n < taps.count; ++n) {
                                a += p[n] * taps.weights[n];
                            }
                            b = a;
                        }
                    } else {
                        // At the clip's ends or its loop's seam.
                        for (int n = 0; n < count; ++n) {
                            const float w = phased ? sinc_weight(phase, n) : taps.weights[n];
                            a += sample(from + n, 0) * w;
                            if (stereo) {
                                b += sample(from + n, 1) * w;
                            }
                        }
                        if (!stereo) {
                            b = a;
                        }
                    }
                } else if (stereo) {
                    a = samples[2 * i] + (samples[2 * j] - samples[2 * i]) * t;
                    b = samples[2 * i + 1] + (samples[2 * j + 1] - samples[2 * i + 1]) * t;
                } else {
                    a = b = samples[i] + (samples[j] - samples[i]) * t;
                }
                if (muffled) {
                    if (s.low[0] == kUnset) {
                        s.low[0] = s.low[1] = a;
                        s.low[2] = s.low[3] = b;
                    }
                    s.low[0] += k * (a - s.low[0]);
                    s.low[1] += k * (s.low[0] - s.low[1]);
                    s.low[2] += k * (b - s.low[2]);
                    s.low[3] += k * (s.low[2] - s.low[3]);
                    a = s.low[1];
                    b = s.low[3];
                }
                if (shared) {
                    // MIX_ScaleChannelVolume (0x20135f80): the room bus at
                    // the volume times the share, the other at the rest.
                    const float m = m0 + dm * static_cast<float>(f);
                    into[2 * f] += a * gl * (1.0f - m);
                    into[2 * f + 1] += b * gr * (1.0f - m);
                    room_[2 * f] += a * gl * m;
                    room_[2 * f + 1] += b * gr * m;
                } else {
                    into[2 * f] += a * gl;
                    into[2 * f + 1] += b * gr;
                }
                s.frame += step;
            }
            s.left = s.voice.left;
            s.right = s.voice.right;
            s.room = s.voice.room;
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
        // dsp_room the same way. A change writes the new preset's mix range
        // and sound level threshold into the cvars sounds latch them from.
        const int room = room_dsp_.load();
        if (room == d->room_saved && !d->room.crossfading() && d->room.expired()) {
            room_dsp_.store(d->room.oneshot_return());
        }
        if (room != d->room_saved && !d->room.crossfading()) {
            const int before = d->room.preset();
            d->room.set_preset(room);
            d->room_saved = room;
            if (d->room.preset() != before && room >= 0 && room < static_cast<int>(d->presets.size())) {
                const dsp::PresetDef& def = d->presets[static_cast<std::size_t>(room)];
                std::lock_guard mix_lock(room_mix_mutex_);
                room_mix_ = {def.mix_min, def.mix_max, def.db_min, def.db_mixdrop};
            }
        }
        for (const auto& [channel, value] : spatial) {
            d->spatial.change_value(channel, 0, value);
        }
        // The paint buffers are integers: the samples truncated.
        d->pairs.resize(static_cast<std::size_t>(frames) * 2);
        d->room_pairs.resize(d->pairs.size());
        for (std::size_t i = 0; i < d->pairs.size(); ++i) {
            d->pairs[i] = static_cast<int>(wet_[i]);
            d->room_pairs[i] = static_cast<int>(room_[i]);
        }
        if (dsp_on_.load()) {
            d->room.process(d->room_pairs.data(), frames);
        }
        for (std::size_t i = 0; i < d->pairs.size(); ++i) {
            d->pairs[i] += d->room_pairs[i];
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
            out[i] += wet_[i] + room_[i];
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

void Mixer::set_room(Sound sound, float share) {
    std::lock_guard lock(mutex_);
    if (const auto it = sounds_.find(sound); it != sounds_.end()) {
        it->second.voice.room = share;
    }
}

Mixer::RoomMix Mixer::room_mix() const {
    std::lock_guard lock(room_mix_mutex_);
    return room_mix_;
}

void Mixer::set_muffle(Sound sound, float muffle) {
    std::lock_guard lock(mutex_);
    if (auto it = sounds_.find(sound); it != sounds_.end()) {
        it->second.voice.muffle = std::clamp(muffle, 0.0f, 1.0f);
    }
}

float Mixer::muffle_cutoff(float muffle) {
    return 20000.0f * std::pow(1.0f / 20.0f, std::clamp(muffle, 0.0f, 1.0f));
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
