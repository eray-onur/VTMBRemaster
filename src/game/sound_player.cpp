#include "openbl/game/sound_player.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/formats/mp3.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/player.hpp"

#include <cmath>
#include <vector>

namespace openbl::game {

audio::Stereo sound_gains(const sim::World& world, const sim::Sound& sound, const Listener& listener) {
    const sim::Player* player = world.player();
    if (player && sound.source == player->id()) {
        return {sound.volume, sound.volume};
    }
    const formats::Vec3 at = world.sound_position(sound);
    const float dx = at[0] - listener.position[0];
    const float dy = at[1] - listener.position[1];
    const float dz = at[2] - listener.position[2];
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    const float gain = sound.volume * audio::distance_gain(sound.soundlevel, distance);
    float dot = 0.0f;
    if (sound.soundlevel != 0 && distance > 0.001f) {
        dot = (listener.right[0] * dx + listener.right[1] * dy + listener.right[2] * dz) / distance;
    }
    const audio::Stereo s = audio::pan(gain, dot);
    return {2.0f * s.left, 2.0f * s.right};
}

SoundPlayer::~SoundPlayer() {
    stop_all();
}

void SoundPlayer::stop_all() {
    for (const auto& [id, p] : playing_) {
        mixer_.stop(p.handle);
    }
    playing_.clear();
    world_ = nullptr;
}

SoundPlayer::Clip SoundPlayer::clip(const std::string& path, bool& pending) {
    const std::string key = formats::normalize_game_path(path);
    auto it = clips_.find(key);
    if (it == clips_.end()) {
        std::promise<Clip> none;
        std::shared_future<Clip> future;
        if (auto data = files_.read("sound/" + key)) {
            const bool mp3 = key.ends_with(".mp3");
            future = std::async(std::launch::async, [data = std::move(*data), mp3, key]() -> Clip {
                         try {
                             return std::make_shared<const formats::AudioClip>(mp3 ? formats::decode_mp3(data)
                                                                                    : formats::decode_wav(data));
                         } catch (const formats::FormatError&) {
                             return nullptr;
                         }
                     }).share();
        } else {
            none.set_value(nullptr);
            future = none.get_future().share();
        }
        it = clips_.emplace(key, std::move(future)).first;
    }
    pending = it->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
    return pending ? nullptr : it->second.get();
}

std::optional<float> SoundPlayer::position(sim::SoundId id) const {
    const auto it = playing_.find(id);
    if (it == playing_.end() || !it->second.handle || !mixer_.playing(it->second.handle)) {
        return std::nullopt;
    }
    return mixer_.position(it->second.handle);
}

void SoundPlayer::update(const sim::World* world, const Listener& listener, bool paused) {
    if (world != world_) {
        // Another map (or none): its sounds are not these.
        stop_all();
        world_ = world;
    }
    mixer_.set_paused(paused);
    if (!world) {
        return;
    }
    const auto& sounds = world->sounds();
    for (auto it = playing_.begin(); it != playing_.end();) {
        if (!sounds.contains(it->first)) {
            mixer_.stop(it->second.handle);
            it = playing_.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& [id, sound] : sounds) {
        Playing& p = playing_[id];
        if (p.failed) {
            continue;
        }
        const audio::Stereo gains = sound_gains(*world, sound, listener);
        if (p.handle) {
            mixer_.set_gains(p.handle, gains.left, gains.right);
            mixer_.set_pitch(p.handle, sound.pitch);
            continue;
        }
        bool pending = false;
        Clip c = clip(sound.path, pending);
        if (!c) {
            p.failed = !pending;
            continue;
        }
        audio::Mixer::Voice v;
        v.left = gains.left;
        v.right = gains.right;
        v.pitch = sound.pitch;
        v.loop = sound.loop;
        v.pausable = !sound.no_pause;
        p.handle = mixer_.play(std::move(c), v);
        p.failed = p.handle == 0;
    }
    // Decoded files no sound plays any more go once they take much room.
    std::size_t bytes = 0;
    for (const auto& [key, f] : clips_) {
        if (f.wait_for(std::chrono::seconds(0)) == std::future_status::ready && f.get()) {
            bytes += f.get()->samples.size() * sizeof(std::int16_t);
        }
    }
    constexpr std::size_t kKeep = std::size_t{256} << 20;
    if (bytes > kKeep) {
        std::erase_if(clips_, [](const auto& entry) {
            const auto& f = entry.second;
            return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready && f.get().use_count() <= 1;
        });
    }
}

} // namespace openbl::game
