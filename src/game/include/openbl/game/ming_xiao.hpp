#pragma once

// Ming Xiao's fight (ch_temple_4; docs/scripting/ming_xiao.md): what
// CNPC_VMingXiao does beyond what the simulation keeps of her (sim::Npc: her
// change, her tentacles' state). Built so far: the effects of her change.

#include "openbl/sim/world.hpp"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace openbl::game {

class MingXiao {
public:
    // A new map.
    void reset();

    // Moves her on to the world's time.
    void update(sim::World& world);

    // A particle effect to play on her: over her body's bones (`tree`,
    // attach type 1) or at her place (0), for `seconds`.
    struct Effect {
        std::string name;
        sim::EntityId on = sim::kNoEntity;
        bool tree = false;
        float seconds = 3.0f;
    };
    std::vector<Effect> take_effects() { return std::exchange(effects_, {}); }
    // "MingXiao2 changes into the monster".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

private:
    std::map<sim::EntityId, double> changes_; // The change starts already seen, by Ming.
    std::vector<Effect> effects_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
