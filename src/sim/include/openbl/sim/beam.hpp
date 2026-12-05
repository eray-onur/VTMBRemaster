#pragma once

// env_beam (docs/scripting/beams.md): vampire.dll's CEnvBeam (on CBeam) —
// a beam of light or lightning between two entities, on or off, striking
// again and again for a moment, and hurting what crosses it.

#include "openbl/sim/entity.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace openbl::sim {

class EnvBeam final : public Entity {
public:
    EnvBeam(EntityId id, formats::BspEntityPairs kv);

    void activate(World& world) override;
    // TurnOn, TurnOff, Toggle, StrikeOnce, Color ("r g b"), Width, Noise.
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    void think(World& world) override;
    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

    // What the client draws of it now; nullopt while it is not shown.
    struct View {
        formats::Vec3 start{}, end{};
        float width = 0, noise = 0; // BoltWidth, NoiseAmplitude.
        std::array<float, 4> color{}; // rendercolor and renderamt, 0..1.
        std::string material;         // Under materials/, without extension.
        float scroll = 0;             // TextureScroll.
        bool shade_start = false, shade_end = false; // Spawnflags 128, 256: faded at that end.
    };
    std::optional<View> view(const World& world) const;

    static constexpr int kStartOn = 1, kToggle = 2, kRandom = 4, kShadeStart = 128, kShadeEnd = 256;

private:
    // Its ends: the entities LightningStart and LightningEnd name (first of each).
    bool ends(const World& world, formats::Vec3& start, formats::Vec3& end) const;
    void strike(World& world);
    // Its damage to the player crossing it: `seconds`' worth.
    void hurt(World& world, double seconds);

    bool active_ = false;
    double shown_until_ = 0;   // A strike's (life > 0).
    double fired_ = 0;         // m_flFireTime: when it last hurt.
    std::array<float, 3> color_{1, 1, 1};
    // Drawn while on for good (life 0): BoltWidth and NoiseAmplitude until
    // the Width and Noise inputs change them (CBeam's m_fWidth, m_fAmplitude).
    float width_ = 0, noise_ = 0;
};

} // namespace openbl::sim
