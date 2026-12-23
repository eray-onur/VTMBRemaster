#pragma once

// OpenBL's realistic glass, heard (docs/AUDIO.md#breaking-glass): the break
// of a window the map gives no sound, and its pieces landing. For the ear
// alone: no noise NPCs hear.

#include "openbl/game/glass_fracture.hpp"

#include <optional>
#include <random>
#include <utility>
#include <vector>

namespace openbl::game {

class GlassSounds {
public:
    struct Cue {
        const char* path = "";
        std::optional<std::pair<float, float>> part; // sim::Sound::part.
        formats::Vec3 at{};
        float volume = 1, pitch = 1;
        int soundlevel = 75;
    };
    explicit GlassSounds(std::uint32_t seed = 1) : rng_(seed) {}
    // A window breaks at `at`, losing `area` square units of its glass.
    // `first`: whole until now; `scripted`: the map plays a sound as it breaks.
    void broke(const formats::Vec3& at, float area, bool first, bool scripted);
    // The sounds to start now, `landings` those of the last `dt` seconds.
    std::vector<Cue> update(float dt, const std::vector<GlassDebris::Landing>& landings);
    void clear();

    static constexpr float kBetweenTinkles = 0.045f; // Seconds, at the least, from one to the next.
    static constexpr float kBetweenBreaks = 0.2f;

private:
    float random(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng_); }
    std::vector<Cue> breaks_;
    float since_tinkle_ = 1e9f, since_break_ = 1e9f;
    std::mt19937 rng_;
};

} // namespace openbl::game
