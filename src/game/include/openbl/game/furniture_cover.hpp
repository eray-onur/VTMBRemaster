#pragma once

// *OpenBL's own:* loose furniture as cover (docs/scripting/loose_things.md#furniture-as-cover).
// A heavy crate, desk or machine nobody holds in place hides who crouches
// behind it: NPCs with guns (NpcCombat::cover_think) and the player
// (WallCover), who can push one where it is wanted.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/entity.hpp"

#include <optional>
#include <vector>

namespace openbl::sim {
class World;
}

namespace openbl::game {

// The whole of it, on or off.
inline constexpr bool kFurnitureCover = true;

inline constexpr float kFurnitureMass = 40.0f;   // At least this many kilograms,
inline constexpr float kFurnitureWide = 32.0f;   // this wide across the way to the enemy,
inline constexpr float kFurnitureTall = 30.0f;   // and this tall over the floor behind it.
inline constexpr float kFurnitureOver = 50.0f;   // No taller, to shoot over.
inline constexpr float kFurnitureHalf = 46.0f;   // From here half crouched hides one, else low down.
inline constexpr float kFurnitureReach = 400.0f; // How far off a gunman goes to one.
inline constexpr float kFurnitureNear = 256.0f;  // The enemy no nearer than this to it (as at a hint),
inline constexpr float kFurnitureClose = 128.0f; // or, once he is there, than this.
inline constexpr float kFurnitureMoved = 6.0f;   // Moved this far, it is left.

struct FurnitureSpot {
    sim::EntityId prop = sim::kNoEntity;
    formats::Vec3 feet{}; // Where one stands behind it, on the floor,
    float yaw = 0;        // facing it, square to its side.
    float top = 0;        // Its height over that floor.
    float wide = 0;       // From the middle to either end of it.
    std::vector<formats::Vec3> round; // On the way there: the corners to go round.
    formats::Vec3 at{};   // Where the prop was (its mass centre).
    bool low() const { return top < kFurnitureHalf; } // Low down behind it, not half crouched.
};

// Whether a prop may be cover at all: loose, whole, heavy enough and lying
// still, not carried nor flying.
bool is_furniture(const sim::World& world, sim::EntityId prop);
// The place behind it for a body of half width `half` who has what they hide
// from along `yaw`: none if it is too narrow, too low or too tall there, or
// without floor and room. `who` and the player are no hindrance.
std::optional<FurnitureSpot> behind_furniture(const sim::World& world, sim::EntityId prop, float yaw, float half,
                                              sim::EntityId who);
// It stops what is shot from `eye` at one crouched in the spot.
bool furniture_hides(const sim::World& world, const FurnitureSpot& spot, const formats::Vec3& eye, sim::EntityId who);
// The nearest place behind furniture for the player, standing at `feet` and
// looking over it along `yaw`: within `reach`, with a clear way there.
std::optional<FurnitureSpot> find_furniture_cover(const sim::World& world, sim::EntityId player, const formats::Vec3& feet,
                                                  float yaw, float reach);
// The way from `from` to the spot, on foot: straight, or by `spot.round`
// where that would lead through the prop. False if neither is clear of it.
bool way_behind(const sim::World& world, FurnitureSpot& spot, const formats::Vec3& from, float half);
// The prop is there still, and has not been moved.
bool furniture_holds(const sim::World& world, const FurnitureSpot& spot);

} // namespace openbl::game
