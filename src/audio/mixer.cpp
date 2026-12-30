#include "openbl/audio/mixer.hpp"

#include "openbl/audio/resampler.hpp"
#include "openbl/audio/spatial.hpp"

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
    // OpenBL's: the rear pair's own (docs/AUDIO.md#surround). The
    // original runs each slot over the front and rear pairs' mean and
    // plays the result on both (0x2012fec0, 0x201307a0), so through
    // dsp_spatial, which always runs, only dry sounds kept front from back.
    dsp::Slot rear_water, rear_player, rear_spatial;
    int room_saved = 0, player_saved = 0; // The cvars as last applied (DSP_CheckNewPresets).
    std::vector<int> pairs, room_pairs, rear_pairs, rear_room_pairs;
    explicit Dsp(std::vector<dsp::PresetDef> defs)
        : presets(std::move(defs)), room(presets, 0, 200.0f, 1, random), water(presets, 14, 100.0f, 1, random),
          player(presets, 0, 100.0f, 1, random), spatial(presets, 40, 300.0f, 2, random),
          rear_water(presets, 14, 100.0f, 1, random), rear_player(presets, 0, 100.0f, 1, random),
          rear_spatial(presets, 40, 300.0f, 2, random) {}
};

namespace {
// Headphones: how much more a sound behind is muffled than on two speakers,
// where it is also heard from the room's own walls.
constexpr float kEarsRearMuffle = 1.4f;
} // namespace

HeldDevice::HeldDevice() : audio_(SDL_InitSubSystem(SDL_INIT_AUDIO)) {
    if (audio_) {
        opening_ = std::thread([this] { device_ = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr); });
    }
}

HeldDevice::~HeldDevice() {
    wait();
    if (device_) {
        SDL_CloseAudioDevice(device_);
    }
    if (audio_) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
}

void HeldDevice::wait() {
    if (opening_.joinable()) {
        opening_.join();
    }
}

Mixer::Mixer(bool device_wanted) {
    if (!device_wanted) {
        silent_device_ = true;
        return;
    }
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "audio: %s\n", SDL_GetError());
        return;
    }
    // The mix: 32-bit float at 44.1 kHz; SDL converts it for the device.
    // Stereo, or laid out for the default device's speakers when it has
    // four or more (3D Sound's surround; docs/AUDIO.md#surround).
    SDL_AudioSpec device{};
    if (SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &device, nullptr) && device.channels >= 4) {
        speakers_ = std::min(device.channels, 8);
        std::fprintf(stderr, "audio: %d speakers\n", speakers_);
    }
    const SDL_AudioSpec spec{SDL_AUDIO_F32, speakers_, kRate};
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &Mixer::callback, this);
    if (!stream_) {
        std::fprintf(stderr, "audio: no playback device (%s)\n", SDL_GetError());
        return;
    }
    SDL_ResumeAudioStreamDevice(stream_);
}

Mixer::~Mixer() {
    if (silent_device_) {
        return;
    }
    if (stream_) {
        SDL_DestroyAudioStream(stream_); // Stops the callback first.
    }
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

namespace {

// The part of a clip a voice goes round, in its frames: the voice's own, the
// one the clip marks, else all of it.
std::pair<double, double> loop_of(const formats::AudioClip& clip, const Mixer::Voice& voice) {
    const auto length = static_cast<double>(clip.frames());
    if (voice.span) {
        const double first = std::clamp(std::round(voice.span->first * clip.sample_rate), 0.0, length);
        return {first, std::clamp(std::round(voice.span->second * clip.sample_rate), first, length)};
    }
    return clip.loop ? std::pair<double, double>(clip.loop->first, clip.loop->second) : std::pair(0.0, length);
}

} // namespace

void Mixer::callback(void* self, SDL_AudioStream* stream, int additional, int) {
    if (additional <= 0) {
        return;
    }
    Mixer& m = *static_cast<Mixer*>(self);
    const int channels = m.speakers_;
    const int frames = additional / static_cast<int>(channels * sizeof(float));
    if (frames <= 0) {
        return;
    }
    const bool ears = m.headphones_.load();
    const bool on = m.sound_3d_.load() && !ears; // Headphones: the front pair alone.
    thread_local std::vector<float> front, rear, buffer;
    front.assign(static_cast<std::size_t>(frames) * 2, 0.0f);
    if (channels == 2) {
        m.mix(front.data(), nullptr, frames, on, ears);
        SDL_PutAudioStreamData(stream, front.data(), frames * static_cast<int>(2 * sizeof(float)));
        return;
    }
    if (on) {
        rear.assign(front.size(), 0.0f);
    }
    m.mix(front.data(), on ? rear.data() : nullptr, frames, false, ears);
    buffer.assign(static_cast<std::size_t>(frames) * static_cast<std::size_t>(channels), 0.0f);
    spread(front.data(), on ? rear.data() : nullptr, frames, channels, buffer.data());
    SDL_PutAudioStreamData(stream, buffer.data(), frames * channels * static_cast<int>(sizeof(float)));
}

void Mixer::render(float* out, int frames) {
    std::fill(out, out + static_cast<std::size_t>(frames) * 2, 0.0f);
    const bool ears = headphones_.load();
    mix(out, nullptr, frames, sound_3d_.load() && !ears, ears);
}

std::vector<float> Mixer::take_recording() {
    recording_.store(false);
    std::lock_guard lock(mutex_);
    return std::move(recorded_);
}

void Mixer::set_room_reverb(const RoomAcoustics& room) {
    std::lock_guard lock(mutex_);
    room_acoustics_ = room;
}

void Mixer::mix(float* out, float* rear, int frames, bool rear_cue, bool ears) {
    wet_.assign(static_cast<std::size_t>(frames) * 2, 0.0f);
    room_.assign(static_cast<std::size_t>(frames) * 2, 0.0f);
    echo_.assign(static_cast<std::size_t>(frames) * 2, 0.0f);
    RoomAcoustics acoustics;
    const bool quad = rear != nullptr;
    if (quad) {
        wet_rear_.assign(wet_.size(), 0.0f);
        room_rear_.assign(wet_.size(), 0.0f);
    }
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
        acoustics = room_acoustics_;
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
            float* const into_rear = !quad ? nullptr : s.voice.dry ? rear : wet_rear_.data();
            // Its moment is not yet, or within this buffer.
            if (s.wait >= frames) {
                s.wait -= frames;
                continue;
            }
            const int begin = static_cast<int>(s.wait);
            s.wait = 0;
            const formats::AudioClip& clip = *s.clip;
            const std::size_t length = clip.frames();
            const bool loops = s.voice.loop || s.voice.span || clip.loop.has_value();
            const auto [loop_start, loop_end] = loop_of(clip, s.voice);
            const double step = static_cast<double>(s.voice.pitch) * clip.sample_rate / kRate;
            if (!s.started) {
                s.left = s.voice.left;
                s.right = s.voice.right;
                s.room = s.voice.room;
                s.front = s.voice.front;
                s.echo = s.voice.echo;
                s.started = true;
            }
            // Behind walls, and on two speakers behind the listener
            // (OpenBL's): the low-passes' coefficient for this buffer;
            // starting, they start from the sound as it is.
            const float muffle = 1.0f - (1.0f - (dsp_on ? s.voice.muffle : 0.0f)) *
                                            (1.0f - (rear_cue ? rear_muffle(s.voice.front)
                                                     : ears && s.voice.placed
                                                         ? kEarsRearMuffle * rear_muffle(s.voice.front)
                                                         : 0.0f));
            const bool muffled = muffle > 0.001f;
            if (muffled && !s.filtering) {
                s.filtering = true;
                std::fill(std::begin(s.low), std::end(s.low), kUnset);
            }
            s.filtering = muffled;
            const float k = muffled ? 1.0f - std::exp(-2.0f * 3.14159265f * muffle_cutoff(muffle) / kRate)
                                    : 1.0f;
            // Gains ease from the last buffer's to the ones set now (and the
            // ducking's, but for the ducker).
            const bool ducked = id != ducker && (duck0 < 1.0f || duck1 < 1.0f);
            const float k0 = ducked ? duck0 : 1.0f, k1 = ducked ? duck1 : 1.0f;
            // Headphones: a placed sound at both sides' mean gain, its place
            // in what each ear gets.
            const bool placed = ears && s.voice.placed;
            float left0 = s.left, right0 = s.right, left1 = s.voice.left, right1 = s.voice.right;
            if (placed) {
                const float both = left1 + right1;
                s.ears.start(both > 1e-6f ? (right1 - left1) / both : 0.0f, frames);
                left0 = right0 = (left0 + right0) * 0.5f;
                left1 = right1 = both * 0.5f;
            }
            const float l0 = left0 * k0, r0 = right0 * k0;
            const float dl = (left1 * k1 - l0) / static_cast<float>(frames);
            const float dr = (right1 * k1 - r0) / static_cast<float>(frames);
            // What feeds the room reverb.
            const float e0 = s.voice.dry ? 0.0f : s.echo;
            const float de = s.voice.dry ? 0.0f : (s.voice.echo - e0) / static_cast<float>(frames);
            const bool echoes = e0 > 0.0f || de != 0.0f;
            // The room share too; a sound with none paints one bus.
            const float m0 = s.voice.dry ? 0.0f : s.room;
            const float dm = s.voice.dry ? 0.0f : (s.voice.room - m0) / static_cast<float>(frames);
            const bool shared = m0 > 0.0f || dm != 0.0f;
            // The front pair's share, the rest the rear's (3D Sound on four
            // speakers or more), eased as the gains are.
            const float c0 = quad ? front_rear(s.front).front : 1.0f;
            const float dc = quad ? (front_rear(s.voice.front).front - c0) / static_cast<float>(frames) : 0.0f;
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
            for (int f = begin; f < frames; ++f) {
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
                if (placed) {
                    s.ears.next((a + b) * 0.5f, a, b);
                }
                const float pa = a * gl, pb = b * gr;
                if (echoes) {
                    const float e = e0 + de * static_cast<float>(f);
                    echo_[2 * f] += pa * e;
                    echo_[2 * f + 1] += pb * e;
                }
                if (quad) {
                    // Split as the original's SpatializeChannel splits it.
                    const float c = c0 + dc * static_cast<float>(f);
                    const float m = shared ? m0 + dm * static_cast<float>(f) : 0.0f;
                    into[2 * f] += pa * (1.0f - m) * c;
                    into[2 * f + 1] += pb * (1.0f - m) * c;
                    into_rear[2 * f] += pa * (1.0f - m) * (1.0f - c);
                    into_rear[2 * f + 1] += pb * (1.0f - m) * (1.0f - c);
                    if (shared) {
                        room_[2 * f] += pa * m * c;
                        room_[2 * f + 1] += pb * m * c;
                        room_rear_[2 * f] += pa * m * (1.0f - c);
                        room_rear_[2 * f + 1] += pb * m * (1.0f - c);
                    }
                } else if (shared) {
                    // MIX_ScaleChannelVolume (0x20135f80): the room bus at
                    // the volume times the share, the other at the rest.
                    const float m = m0 + dm * static_cast<float>(f);
                    into[2 * f] += pa * (1.0f - m);
                    into[2 * f + 1] += pb * (1.0f - m);
                    room_[2 * f] += pa * m;
                    room_[2 * f + 1] += pb * m;
                } else {
                    into[2 * f] += pa;
                    into[2 * f + 1] += pb;
                }
                s.frame += step;
            }
            s.left = s.voice.left;
            s.right = s.voice.right;
            s.room = s.voice.room;
            s.front = s.voice.front;
            s.echo = s.voice.echo;
        }
    }
    // The room reverb (OpenBL's), joining the sounds that are not dry where
    // dsp_room's output does.
    if (!dsp_on || underwater_.load() || room_dsp_.load() != 0) {
        acoustics.level = 0.0f;
    }
    reverb_.set_room(acoustics);
    if (!reverb_.silent()) {
        echoed_.assign(echo_.size(), 0.0f);
        reverb_.process(echo_.data(), echoed_.data(), frames);
        // Four speakers or more: from all round, as loud in all.
        const float share = quad ? 0.70710678f : 1.0f;
        for (std::size_t i = 0; i < echoed_.size(); ++i) {
            wet_[i] += echoed_[i] * share;
            if (quad) {
                wet_rear_[i] += echoed_[i] * share;
            }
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
            d->rear_player.set_preset(wanted);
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
            d->rear_spatial.change_value(channel, 0, value);
        }
        // The paint buffers are integers: the samples truncated.
        d->pairs.resize(static_cast<std::size_t>(frames) * 2);
        d->room_pairs.resize(d->pairs.size());
        for (std::size_t i = 0; i < d->pairs.size(); ++i) {
            d->pairs[i] = static_cast<int>(wet_[i]);
            d->room_pairs[i] = static_cast<int>(room_[i]);
        }
        if (quad) {
            d->rear_pairs.resize(d->pairs.size());
            d->rear_room_pairs.resize(d->pairs.size());
            for (std::size_t i = 0; i < d->pairs.size(); ++i) {
                d->rear_pairs[i] = static_cast<int>(wet_rear_[i]);
                d->rear_room_pairs[i] = static_cast<int>(room_rear_[i]);
            }
        }
        if (dsp_on_.load()) {
            const bool room_runs = d->room.preset() != 0 || d->room.crossfading();
            if (quad && room_runs) {
                // The original's mono slot over four speakers (0x2012fec0):
                // the four's mean through it, its output on all four.
                for (std::size_t i = 0; i < d->room_pairs.size(); ++i) {
                    d->room_pairs[i] = (d->room_pairs[i] + d->rear_room_pairs[i]) >> 1;
                }
                d->room.process(d->room_pairs.data(), frames);
                d->rear_room_pairs = d->room_pairs;
            } else {
                d->room.process(d->room_pairs.data(), frames);
            }
        }
        for (std::size_t i = 0; i < d->pairs.size(); ++i) {
            d->pairs[i] += d->room_pairs[i];
        }
        if (quad) {
            for (std::size_t i = 0; i < d->pairs.size(); ++i) {
                d->rear_pairs[i] += d->rear_room_pairs[i];
            }
        }
        if (dsp_on_.load()) {
            if (underwater_.load()) {
                d->water.process(d->pairs.data(), frames);
                if (quad) {
                    d->rear_water.process(d->rear_pairs.data(), frames);
                }
            }
            d->player.process(d->pairs.data(), frames);
            if (!ears) {
                d->spatial.process(d->pairs.data(), frames);
            }
            if (quad) {
                d->rear_player.process(d->rear_pairs.data(), frames);
                d->rear_spatial.process(d->rear_pairs.data(), frames);
            }
        }
        for (std::size_t i = 0; i < d->pairs.size(); ++i) {
            out[i] += static_cast<float>(d->pairs[i]);
        }
        if (quad) {
            for (std::size_t i = 0; i < d->pairs.size(); ++i) {
                rear[i] += static_cast<float>(d->rear_pairs[i]);
            }
        }
    } else {
        for (std::size_t i = 0; i < wet_.size(); ++i) {
            out[i] += wet_[i] + room_[i];
        }
        if (quad) {
            for (std::size_t i = 0; i < wet_.size(); ++i) {
                rear[i] += wet_rear_[i] + room_rear_[i];
            }
        }
    }
    // OpenBL's: peaks over full scale turned down, before they would be cut.
    if (limiter_on_.load()) {
        if (!limiting_) {
            limiter_.reset();
        }
        limiter_.process(out, quad ? rear : nullptr, frames);
        limiting_ = true;
    } else {
        limiting_ = false;
    }
    // Samples are 16-bit integers: clipped to them (MIX_ClipPaintBuffer), to
    // -1..1 with the master volume.
    const float scale = volume_.load() / 32768.0f;
    if (recording_.load()) {
        const std::size_t at = recorded_.size();
        recorded_.resize(at + static_cast<std::size_t>(frames) * 2);
        for (std::size_t i = 0; i < static_cast<std::size_t>(frames) * 2; ++i) {
            recorded_[at + i] = std::clamp(out[i], -32767.0f, 32767.0f) / 32768.0f;
        }
    }
    for (int i = 0; i < frames * 2; ++i) {
        out[i] = std::clamp(out[i], -32767.0f, 32767.0f) * scale;
    }
    if (quad) {
        for (int i = 0; i < frames * 2; ++i) {
            rear[i] = std::clamp(rear[i], -32767.0f, 32767.0f) * scale;
        }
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
    return play_on(std::move(clip), voice, {});
}

Mixer::Sound Mixer::play_on(std::shared_ptr<const formats::AudioClip> clip, const Voice& voice, const Cue& cue) {
    if ((!stream_ && !silent_device_) || !clip || clip->samples.empty() || clip->channels == 0 || clip->channels > 2 ||
        clip->sample_rate == 0) {
        return 0;
    }
    std::lock_guard lock(mutex_);
    const Sound sound = next_++;
    Playing& p = sounds_[sound];
    p.clip = std::move(clip);
    p.voice = voice;
    p.frame = std::clamp(voice.start * p.clip->sample_rate, 0.0, static_cast<double>(p.clip->frames() - 1));
    const auto on = cue.on && cue.period > 0.0 ? sounds_.find(cue.on) : sounds_.end();
    if (on != sounds_.end() && !on->second.finished && on->second.voice.pitch > 0.0f) {
        const Playing& o = on->second;
        const double rate = o.clip->sample_rate;
        const double now = o.frame / rate, end = loop_of(*o.clip, o.voice).second / rate;
        // The first of its beats that leaves room for the lead, or its end.
        double next = cue.first + std::ceil((now + cue.lead - cue.first) / cue.period - 1e-6) * cue.period;
        if (next > end && now + cue.lead <= end) {
            next = end;
        }
        p.wait = o.wait + std::max<std::int64_t>(0, std::llround((next - cue.lead - now) / o.voice.pitch * kRate));
    }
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

bool Mixer::waiting(Sound sound) const {
    std::lock_guard lock(mutex_);
    const auto it = sounds_.find(sound);
    return it != sounds_.end() && it->second.wait > 0;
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

void Mixer::set_front(Sound sound, float front) {
    std::lock_guard lock(mutex_);
    if (auto it = sounds_.find(sound); it != sounds_.end()) {
        it->second.voice.front = std::clamp(front, -1.0f, 1.0f);
    }
}

void Mixer::set_echo(Sound sound, float echo) {
    std::lock_guard lock(mutex_);
    if (auto it = sounds_.find(sound); it != sounds_.end()) {
        it->second.voice.echo = std::clamp(echo, 0.0f, 1.0f);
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
