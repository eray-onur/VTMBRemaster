#pragma once

// Plays a recording of the game's or the mod's, one at a time.

#include "openbl/audio/mixer.hpp"

#include <cstddef>
#include <memory>
#include <span>
#include <string>

namespace openbl::editor {

class VoicePlayer {
public:
    // An MP3's bytes or a WAV's. Throws formats::FormatError.
    static formats::AudioClip decode(std::span<const std::byte> file);
    // `name` tells which is playing.
    void play(const std::string& name, std::span<const std::byte> file) { play(name, decode(file)); }
    void play(const std::string& name, const formats::AudioClip& clip);
    void stop();
    bool playing(const std::string& name) const;

private:
    std::unique_ptr<audio::Mixer> mixer_; // Opened with the first.
    audio::Mixer::Sound sound_ = 0;
    std::string name_;
};

} // namespace openbl::editor
