#pragma once

// OpenBL's Hungry Hearts (docs/AUDIO.md#hungry-hearts): a vampire who has
// next to no blood left faintly hears the hearts of the living close by, each
// from where it beats. For the player's ear alone: no noise NPCs hear.

#include "openbl/sim/world.hpp"

#include <functional>
#include <map>
#include <vector>

namespace openbl::game {

class HungryHearts {
public:
    // Whether an NPC is frightened: its heart races.
    using Afraid = std::function<bool(sim::EntityId)>;

    // A step of the game. `held`: none is heard, as in a conversation or a
    // scene; a fight (not the hunt after it), a feed and death hold them by
    // themselves.
    void update(sim::World& world, bool held, const Afraid& afraid, float dt);
    // Stops them (the option turned off), or forgets them with their world.
    void stop(sim::World* world);

    // Whose are heard now.
    std::vector<sim::EntityId> heard() const;

    // How hungry the player is, 0..1: nothing with the four points or more at
    // which the game says nothing of needing blood (Frenzy::kNeedBlood), all
    // of it with none. A point sooner than the Beast's own checks: a warning.
    static float hunger(const sim::World& world);

    static constexpr std::size_t kMost = 3;    // The nearest.
    static constexpr float kReach = 640.0f;    // Units: 12 m.
    static constexpr int kLevel = 78;          // dB. Nearly even that near: it is kReach they fall off by.
    static constexpr const char* kFile = "Interface/heartbeat_loop.wav";

private:
    struct Heart {
        sim::SoundId sound = 0;
        float share = 0;   // Faded in and out.
        float pitch = 1;   // 0.92 to 1.12, its own; to 1.45 times that in fright.
        float fright = 0;
        bool wanted = true;
    };
    void choose(sim::World& world);

    const sim::World* world_ = nullptr;
    std::map<sim::EntityId, Heart> hearts_;
    std::map<sim::EntityId, bool> prey_; // Asked once a while: a template is slow to look up.
    float next_ = 0;
};

} // namespace openbl::game
