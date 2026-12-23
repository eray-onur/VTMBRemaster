#pragma once

// OpenBL's storm sounds (docs/AUDIO.md#storm-sounds): rain heard from where
// it lands round the listener, muffled through walls and drumming on a low
// roof, and thunder some seconds after a flash. In place of the maps' own
// rain loops, heard the same everywhere; the maps have next to no thunder.

#include "openbl/sim/world.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <random>
#include <string_view>
#include <vector>

namespace openbl::game {

struct Listener;

// What rain falling at one place round the listener does to be heard.
struct RainPlace {
    bool rained = false; // Rain lands there.
    bool clear = false;  // Nothing between it and the listener.
    bool hard = false;   // It lands on metal or glass.
    float above = 0;     // How far over the listener it lands, units.
};

// How loud, 0..1, and how muffled (Mixer::Voice::muffle) one of the rain's
// voices is.
struct RainVoice {
    float gain = 0, muffle = 0;
};
struct RainHeard {
    std::array<RainVoice, 4> sides; // From +x+y, -x+y, -x-y and +x-y.
    RainVoice roof;                 // Overhead.
    bool hard_roof = false;
    float open = 0; // How far out in the open the listener is, 0..1.
};

// Thunder from `metres` away, `open` as above: its delay behind the flash, and how it sounds.
struct Thunder {
    float delay = 0, gain = 0, muffle = 0;
};
Thunder thunder(float metres, float open);

class StormSounds {
public:
    // Places looked at: straight overhead, then eight ways round at three distances.
    static constexpr std::size_t kPlaces = 25;
    using Places = std::array<RainPlace, kPlaces>;
    static RainHeard rain_heard(const Places& places);

    // A sound to play: the rain's voices loop, always in this order (four
    // sides, roof); a clap is played once.
    struct Clap {
        const char* path;
        float left, right, front, pitch, muffle;
    };
    struct State {
        float rain = 0;  // How hard it rains, 0..1.
        RainHeard heard; // Eased.
        std::vector<Clap> claps;
        int thunders = 0; // Claps so far, on this map.
    };
    // A step of the game: looks at one place more (all of them somewhere new).
    const State& update(const sim::World& world, const Listener& listener, float dt);

    // One of the maps' own rain loops, which these replace.
    static bool replaces(std::string_view path);

private:
    struct Pending {
        float in = 0, metres = 0;
        formats::Vec3 way{}; // Unit, toward the strike.
    };
    float between(float lo, float hi);

    const sim::World* world_ = nullptr;
    formats::Vec3 at_{};
    Places places_{};
    std::size_t next_ = 0;
    std::vector<sim::EntityId> flashes_; // The maps' lightning's glows.
    std::vector<bool> lit_;
    std::optional<Pending> pending_;
    float quiet_ = 0; // Until thunder may follow a flash again, seconds.
    std::minstd_rand random_{7};
    State state_;
};

} // namespace openbl::game
