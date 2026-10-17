#include "openbl/audio/mixer.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>

namespace openbl::audio {

Mixer::Mixer() {
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "audio: %s\n", SDL_GetError());
        return;
    }
    device_ = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
    if (!device_) {
        std::fprintf(stderr, "audio: no playback device (%s)\n", SDL_GetError());
    }
}

Mixer::~Mixer() {
    for (auto& [sound, s] : streams_) {
        SDL_DestroyAudioStream(s.stream);
    }
    if (device_) {
        SDL_CloseAudioDevice(device_);
    }
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

void Mixer::set_volume(float volume) {
    if (device_) {
        SDL_SetAudioDeviceGain(device_, volume);
    }
}

Mixer::Sound Mixer::play(const formats::AudioClip& clip, float volume) {
    if (!device_ || clip.samples.empty() || clip.channels == 0 || clip.sample_rate == 0) {
        return 0;
    }
    const SDL_AudioSpec spec{SDL_AUDIO_S16, static_cast<int>(clip.channels), static_cast<int>(clip.sample_rate)};
    SDL_AudioStream* stream = SDL_CreateAudioStream(&spec, nullptr);
    if (!stream) {
        return 0;
    }
    SDL_SetAudioStreamGain(stream, volume);
    // Bound first: binding gives the stream its destination format, which it
    // needs before it takes data.
    if (!SDL_BindAudioStream(device_, stream) ||
        !SDL_PutAudioStreamData(stream, clip.samples.data(),
                                static_cast<int>(clip.samples.size() * sizeof(std::int16_t)))) {
        std::fprintf(stderr, "audio: %s\n", SDL_GetError());
        SDL_DestroyAudioStream(stream);
        return 0;
    }
    SDL_FlushAudioStream(stream);
    const Sound sound = next_++;
    streams_[sound] = {stream, static_cast<int>(clip.samples.size() * sizeof(std::int16_t)),
                       static_cast<float>(clip.sample_rate * clip.channels * sizeof(std::int16_t))};
    return sound;
}

bool Mixer::playing(Sound sound) const {
    const auto it = streams_.find(sound);
    if (it == streams_.end()) {
        return false;
    }
    return SDL_GetAudioStreamQueued(it->second.stream) > 0 || SDL_GetAudioStreamAvailable(it->second.stream) > 0;
}

float Mixer::position(Sound sound) const {
    const auto it = streams_.find(sound);
    if (it == streams_.end() || it->second.bytes_per_second <= 0) {
        return 0.0f;
    }
    const int queued = SDL_GetAudioStreamQueued(it->second.stream);
    return static_cast<float>(it->second.bytes - std::max(queued, 0)) / it->second.bytes_per_second;
}

void Mixer::stop(Sound sound) {
    if (const auto it = streams_.find(sound); it != streams_.end()) {
        SDL_DestroyAudioStream(it->second.stream);
        streams_.erase(it);
    }
}

void Mixer::update() {
    for (auto it = streams_.begin(); it != streams_.end();) {
        if (!playing(it->first)) {
            SDL_DestroyAudioStream(it->second.stream);
            it = streams_.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace openbl::audio
