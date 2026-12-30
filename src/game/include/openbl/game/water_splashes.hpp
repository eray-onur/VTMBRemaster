#pragma once

// The splashes people make in water (docs/scripting/movement.md#splashes), as
// client.dll makes them for each character each frame (0x10099630): a big one
// falling in (OpenBL's own, of the small ones), small ones wading.

#include "openbl/sim/entity.hpp"
#include "openbl/sim/world.hpp"

#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace openbl::game {

class WaterSplashes {
  public:
    // A particle effect, where it starts.
    struct Effect {
        std::string name;
        formats::Vec3 at{};
    };
    // One character now, `dt` seconds after the last call: where its feet
    // are, how fast it goes, and how deep it stands (sim::Player::water_level).
    void update(const sim::World& world, sim::EntityId id, const formats::Vec3& feet, const formats::Vec3& velocity,
                int water_level, float dt, std::mt19937& rng, std::vector<Effect>& out);
    // Everyone near `eye`: the player by their own movement, NPCs by the way
    // they go.
    std::vector<Effect> update(sim::World& world, const formats::Vec3& eye, float dt, std::mt19937& rng);
    void reset() { people_.clear(); }

  private:
    struct Person {
        int level = 0;
        float since = 0; // Seconds since its last small splash.
        formats::Vec3 feet{};
        bool known = false;
    };
    std::unordered_map<sim::EntityId, Person> people_;
};

// The level a character stands in water at, by points at its feet, its middle
// and its eyes, `height` tall: 0 to 3.
int water_level_at(const sim::World& world, const formats::Vec3& feet, float height, sim::EntityId id);
// The water's surface over `p`, a point in it, at most `reach` above
// (UTIL_WaterLevel, vampire.dll 0x101d08e0): by halving.
float water_surface_over(const sim::World& world, const formats::Vec3& p, float reach, sim::EntityId id);

} // namespace openbl::game
