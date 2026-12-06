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

// Occlusion (engine.dll 0x2011a6a8..0x2011aec1, docs/AUDIO.md#occlusion):
// the gain a sound behind walls aims for. A trace from the listener to the
// sound through the world's solid and moveable brushes and props (mask
// 0x4091; not characters); clear, 1. Blocked, four more to points offset
// around the sound across the line of sight by 138 units (the channel's
// radius, which the engine computes from a level read as 0: (0 - 60) x 216
// / 80 + 24), and each blocked trace past the first takes off
// snd_obscured_gain_dB, -2.7 dB. Sounds on the player and those heard
// everywhere are never obscured.
float obscured_target(const sim::World& world, const sim::Sound& sound, const Listener& listener);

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
    void update(const sim::World* world, const Listener& listener, bool paused, float dt = 0.0f);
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
        // Its obscured gain, easing toward the last target (0x2011a460:
        // a quarter of a second), and when to trace it again.
        float obscured = 1.0f, obscured_target = 1.0f;
        double next_trace = 0.0;
        bool traced = false;
    };
    double clock_ = 0.0; // Seconds of updates, for the traces' pace.
    std::map<sim::SoundId, Playing> playing_;
    std::map<std::string, std::shared_future<Clip>> clips_; // By normalised path.
};

} // namespace openbl::game
