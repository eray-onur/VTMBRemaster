#pragma once

// What Celerity feels like, beyond the original (OpenBL's;
// docs/scripting/disciplines.md#celeritys-feel): the view widens for a moment
// as it begins and narrows as it ends, slowed bullets are heard as they pass
// the player's head, and the air behind a running player is stirred. Seen and
// heard only: nothing in the game reads it.

#include "openbl/formats/bsp.hpp"

#include <cstdint>
#include <deque>
#include <random>
#include <set>
#include <span>
#include <vector>

namespace openbl::game {

class CelerityFeel {
public:
    static constexpr float kSteps = 9.0f;        // Units between the places kept of the player's way,
    static constexpr float kStepSeconds = 1.2f;  // and how long each is (the world's seconds).
    static constexpr float kHeard = 130.0f;      // A bullet is heard passing within this of the head.
    static constexpr float kStirReach = 48.0f;   // How far from the player's way dust is stirred.
    static constexpr std::size_t kMaxGrains = 160;

    struct Step {
        formats::Vec3 at{};        // The feet.
        formats::Vec3 direction{}; // Along the ground, a unit long.
        float age = 0;             // The world's seconds since.
    };
    struct Flying {
        std::uint32_t number = 0;
        formats::Vec3 position{}, direction{};
        float speed = 0;
    };
    struct Passing {
        formats::Vec3 at{}; // Where it is nearest the head.
        float volume = 0;
    };
    // Dust a foot has thrown up.
    struct Grain {
        formats::Vec3 position{}, velocity{};
        float floor = 0, light = 0, size = 0, age = 0, life = 1;
        bool puff = false; // A faint cloud that spreads, else a speck.
    };

    // `own` seconds of the player's and `world` of the world's have gone by,
    // at Celerity `level` (0: none), the player's feet at `feet`.
    void update(float own, float world, int level, const formats::Vec3& feet);
    // How much wider than its own the view is shown (1: as it is), of the
    // tangent of half its angle.
    float widen() const;
    // The player's way while under Celerity, the newest first.
    const std::deque<Step>& steps() const { return steps_; }
    // Those of the bullets in flight that pass the head now, each once.
    std::vector<Passing> passing(std::span<const Flying> bullets, const formats::Vec3& head);
    // Where a mote of dust at `mote` is moved to by the player's passing.
    formats::Vec3 stirred(const formats::Vec3& mote) const;
    // A step on dry ground at `point`, lit `light` (0..1, as shown).
    void kick_up(const formats::Vec3& point, float light, std::mt19937& rng);
    const std::vector<Grain>& grains() const { return grains_; }
    void clear();

private:
    int level_ = -1; // Not known yet.
    float turned_ = 10.0f; // The player's seconds since it began or ended.
    int from_ = 0;         // The level it began at; 0: it ended.
    std::deque<Step> steps_;
    std::set<std::uint32_t> passed_;
    std::vector<Grain> grains_;
};

} // namespace openbl::game
