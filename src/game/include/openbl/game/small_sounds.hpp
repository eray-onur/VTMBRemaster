#pragma once

// OpenBL's Small Sounds (docs/AUDIO.md#small-sounds): the maps whose sound
// schemes play nothing now and then, as nearly all the others do, are given
// a creak, a drip or a draught from the game's own library, by the kind of
// place. For the ear alone: no noise NPCs hear.

#include "openbl/sim/world.hpp"

#include <cstddef>
#include <deque>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>

namespace openbl::game {

struct Listener;

// What kind of place a map is, for the sounds it may make.
enum class PlaceKind { Mansion, Theatre, Hotel, Tower, Museum, Garage, Temple, UnderTemple, Crypt, Shop };
// A shipped map's, if it is one of the near-mute ones.
std::optional<PlaceKind> place_kind(std::string_view map);

struct SmallSound {
    // Where it comes from: a wall or a ceiling; the air under the ceiling; the
    // floor; the floor under a drip, several times over; the far side of a wall.
    enum class From { Surface, Air, Floor, Drip, Beyond };
    const char* path;
    float lufs;    // How loud the file is, by BS.1770.
    float seconds; // How much of it is heard, for one that is eased.
    float ease;    // Faded in and out over this long, a steady sound's start and end being cuts; 0: as it is.
    From from;
    int weight;
};
// The sounds a kind of place may make.
std::span<const SmallSound> small_sounds(PlaceKind kind);

class SmallSounds {
public:
    explicit SmallSounds(std::uint32_t seed = 1) : rng_(seed) {}

    // A step of the game on `map`: starts a sound now and then in `world`.
    // `held`: nothing starts and what plays goes, as in a conversation or a
    // scene; a fight or an alert holds them by itself.
    void update(sim::World& world, std::string_view map, const Listener& listener, bool held, float dt);
    // Stops what plays (the option turned off), or forgets it with its world.
    void stop(sim::World* world);

    // Sounds started so far on this map, drips counted once a series.
    int started() const { return started_; }
    // The one that plays now, if any.
    sim::SoundId playing() const { return sound_; }

    // Seconds from one's end to the next: drawn between these, and up to
    // kStill times as long for a player who stands still.
    static constexpr float kLeast = 14.0f, kMost = 40.0f, kStill = 3.0f;
    // How loud they are at their source (LUFS), and how much louder on the
    // far side of a wall, which takes 11 dB and the highs.
    static constexpr float kLoud = -30.0f, kBeyond = 12.0f;
    static constexpr int kLevel = 75; // dB, Source's ATTN_NORM.

private:
    // Where a sound of a kind can come from round the listener now.
    std::optional<formats::Vec3> place(const sim::World& world, const Listener& listener, SmallSound::From from);
    float between(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng_); }
    void start(sim::World& world, const SmallSound& what, const formats::Vec3& at);

    std::string map_;
    std::optional<PlaceKind> kind_;
    float wait_ = 0;
    float still_ = 0; // How long the listener has stood in one place.
    formats::Vec3 last_{};
    sim::SoundId sound_ = 0;
    const SmallSound* what_ = nullptr;
    formats::Vec3 at_{};
    float age_ = 0, full_ = 0, held_ = 1; // The playing one's, its volume, and 0..1 as it is held.
    int drips_ = 0;                       // Still to fall.
    int started_ = 0;
    std::deque<const char*> recent_;
    std::mt19937 rng_;
};

} // namespace openbl::game
