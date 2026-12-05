#pragma once

// The client's half of sound (docs/AUDIO.md): plays what the world has
// playing (sim::World::sounds) on the mixer, each sound at its distance and
// direction from the listener as the original's engine hears it.

#include "openbl/audio/mixer.hpp"
#include "openbl/audio/spatial.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <future>
#include <map>
#include <memory>
#include <string>

namespace openbl::game {

// Where sounds are heard from: the view (the camera's eye in third person).
struct Listener {
    formats::Vec3 position{};
    formats::Vec3 right{0, -1, 0}; // Unit; Source's +y is left.
};

// The gains a sound plays at: its volume, its fall-off with distance
// (audio::distance_gain) and its pan, twice Source's two-speaker levels so
// that a sound in front plays at its full volume. The player's own sounds
// (music on the player) are in front at full volume, as Source treats the
// view entity's.
audio::Stereo sound_gains(const sim::World& world, const sim::Sound& sound, const Listener& listener);

class SoundPlayer {
public:
    SoundPlayer(audio::Mixer& mixer, const vfs::GameFileSystem& files) : mixer_(mixer), files_(files) {}
    ~SoundPlayer();
    SoundPlayer(const SoundPlayer&) = delete;
    SoundPlayer& operator=(const SoundPlayer&) = delete;

    // Once a frame: starts the world's new sounds (once their files are
    // decoded, which happens off this thread), stops those it no longer has
    // and sets each one's gains and pitch. `paused`: the game is stopped (a
    // menu); its sounds hold, except music marked NoPause. No world: nothing
    // plays.
    void update(const sim::World* world, const Listener& listener, bool paused);
    void stop_all();
    // Sounds playing now.
    std::size_t playing() const { return playing_.size(); }
    // How far into the world's sound `id` its file has played (seconds);
    // nullopt while it has not started (decoding, no file) or once over.
    std::optional<float> position(sim::SoundId id) const;

private:
    using Clip = std::shared_ptr<const formats::AudioClip>;
    // The decoded file, empty while it is decoding or if it cannot be.
    Clip clip(const std::string& path, bool& pending);

    audio::Mixer& mixer_;
    const vfs::GameFileSystem& files_;
    const sim::World* world_ = nullptr;
    struct Playing {
        audio::Mixer::Sound handle = 0; // 0: not started (decoding, or no file).
        bool failed = false;
    };
    std::map<sim::SoundId, Playing> playing_;
    std::map<std::string, std::shared_future<Clip>> clips_; // By normalised path.
};

} // namespace openbl::game
