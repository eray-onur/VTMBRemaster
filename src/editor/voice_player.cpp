#include "voice_player.hpp"

#include "openbl/formats/mp3.hpp"

namespace openbl::editor {

void VoicePlayer::play(const std::string& name, std::span<const std::byte> mp3) {
    const formats::AudioClip clip = formats::decode_mp3(mp3);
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
