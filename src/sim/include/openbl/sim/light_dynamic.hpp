#pragma once

// light_dynamic (docs/RENDERING.md#moving-lights): a light that goes with
// what it is parented to (the elevators' lamps), vampire.dll's
// CDynamicLight, Source's (factory 0x10056416, datadesc 0x1053f0f4). The
// server keeps its keys and whether it is on; the client lights with it
// (client.dll's C_DynamicLight::ClientThink, 0x100ae070).

#include "openbl/sim/entity.hpp"

#include <array>
#include <optional>

namespace openbl::sim {

class World;

class LightDynamic final : public Entity {
public:
    LightDynamic(EntityId id, formats::BspEntityPairs kv);

    // TurnOn (0x10056a00: its spawnflags back), TurnOff (0x10056a30: flags
    // 3, nothing lit), Toggle (0x10056a60).
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

    // On from its Spawn (0x10056b19), whatever its keys.
    bool on() const { return on_; }
    // m_Flags: 1 lights no world faces, 2 no models (its "spawnflags",
    // 0x10056983); 3 while off.
    int flags() const { return on_ ? actual_flags_ : 3; }
    // "_light": its colour's bytes (0x100568d7; a fourth value is not read).
    const std::array<int, 3>& colour() const { return colour_; }
    // "brightness" (m_Exponent): the colour times 2 ^ it, the engine's
    // dlight exponent, a signed byte ("205 219 233 5" reads 205: -51).
    int exponent() const { return exponent_; }
    float radius() const { return radius_; }      // "distance" (m_Radius).
    float inner_cone() const { return inner_; }   // "_inner_cone", degrees from the axis.
    float outer_cone() const { return outer_; }   // "_cone": over 0, a spot.
    float spot_radius() const { return spot_; }   // "spotlight_radius".
    int style() const { return style_; }          // "style" (m_LightStyle).
    // Where it is in the world now and its forward: its map angles, with
    // "pitch" (when not 0) as minus their pitch (0x1005694d: -90 points it
    // down), carried by its parents. `drawn`: where it is drawn (between
    // the last tick's places).
    std::pair<formats::Vec3, formats::Vec3> beam(const World& world, bool drawn = false) const;

private:
    bool on_ = true;
    int actual_flags_ = 0;
    std::array<int, 3> colour_{255, 255, 255};
    int exponent_ = 0;
    float radius_ = 0, inner_ = 0, outer_ = 0, spot_ = 0;
    int style_ = 0;
    formats::Vec3 angles_{};
};

} // namespace openbl::sim
