#include "voice_player.hpp"

#include "openbl/formats/mp3.hpp"

#include <cstring>
#include <string_view>

namespace openbl::editor {

formats::AudioClip VoicePlayer::decode(std::span<const std::byte> file) {
    // By what it is: some of the game's are not what their names say.
    constexpr std::string_view kWave = "RIFF";
    const bool wave = file.size() >= kWave.size() && std::memcmp(file.data(), kWave.data(), kWave.size()) == 0;
    return wave ? formats::decode_wav(file) : formats::decode_mp3(file);
}

void VoicePlayer::play(const std::string& name, const formats::AudioClip& clip) {
    if (!mixer_) {
        mixer_ = std::make_unique<audio::Mixer>();
    }
    stop();
    sound_ = mixer_->play(clip);
    name_ = name;
}

void VoicePlayer::stop() {
    if (mixer_ && sound_) {
        mixer_->stop(sound_);
    }
    sound_ = 0;
}

bool VoicePlayer::playing(const std::string& name) const { return sound_ && name == name_ && mixer_->playing(sound_); }

} // namespace openbl::editor
