#include "openbl/game/water_splashes.hpp"

#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {

namespace {

constexpr float kReach = 1500.0f;     // NPCs further from the eye make none (OpenBL's).
constexpr float kFallIn = -200.0f;    // Falling in faster than this splashes high.
constexpr float kWade = 50.0f;        // The slowest wading that splashes.

bool in_water(const sim::World& world, const formats::Vec3& p, sim::EntityId id) {
    return world.trace(p, p, {0, 0, 0}, {0, 0, 0}, sim::contents::Water, id).start_solid;
}

} // namespace

int water_level_at(const sim::World& world, const formats::Vec3& feet, float height, sim::EntityId id) {
    const auto wet = [&](float up) { return in_water(world, {feet[0], feet[1], feet[2] + up}, id); };
    if (!wet(1.0f)) {
        return 0;
    }
    return !wet(height * 0.5f) ? 1 : wet(height * 64.0f / 72.0f) ? 3 : 2;
}

float water_surface_over(const sim::World& world, const formats::Vec3& p, float reach, sim::EntityId id) {
    float lo = p[2], hi = p[2] + reach;
    if (in_water(world, {p[0], p[1], hi}, id)) {
        return hi;
    }
    while (hi - lo > 1.0f) {
        const float mid = (lo + hi) * 0.5f;
        (in_water(world, {p[0], p[1], mid}, id) ? lo : hi) = mid;
    }
    return (lo + hi) * 0.5f;
}

void WaterSplashes::update(const sim::World& world, sim::EntityId id, const formats::Vec3& feet,
                           const formats::Vec3& velocity, int water_level, float dt, std::mt19937& rng,
                           std::vector<Effect>& out) {
    Person& person = people_[id];
    person.since += dt;
    if (person.known && person.level == 0 && water_level > 0 && velocity[2] < kFallIn) {
        // OpenBL's: a ring of the wading's splashes. The original starts
        // waterbigsplash_emitter, blue drops thrown to the map's east, and
        // out of sight: it adds the height of the feet to the surface's
        // (docs/ORIGINAL_ISSUES.md).
        const float surface = water_surface_over(world, {feet[0], feet[1], feet[2] + 1.0f}, 1024.0f, id);
        out.push_back({"watersplash_emitter", {feet[0], feet[1], surface}});
        for (int k = 0; k < 6; ++k) {
            const float a = static_cast<float>(k) * 3.14159265f / 3.0f;
            out.push_back({"watersplash_emitter", {feet[0] + 22.0f * std::cos(a), feet[1] + 22.0f * std::sin(a), surface}});
        }
    }
    if (water_level == 1 || water_level == 2) {
        const float speed = std::hypot(velocity[0], velocity[1]);
        if (speed >= kWade && person.since > 0.05f - 7.8e-5f * speed) {
            person.since = 0;
            const float up = static_cast<float>(std::uniform_int_distribution<int>(0, 8)(rng));
            const float surface = water_surface_over(world, {feet[0], feet[1], feet[2] + 1.0f}, 1024.0f, id);
            out.push_back({"watersplash_emitter",
                           {feet[0] - velocity[0] * 0.035f, feet[1] - velocity[1] * 0.035f, surface + up}});
        }
    }
    person.level = water_level;
    person.feet = feet;
    person.known = true;
}

std::vector<WaterSplashes::Effect> WaterSplashes::update(sim::World& world, const formats::Vec3& eye, float dt,
                                                         std::mt19937& rng) {
    std::vector<Effect> out;
    if (dt <= 0) {
        return out;
    }
    const sim::Player* player = world.player();
    if (player && !player->dead()) {
        update(world, player->id(), player->feet(), player->velocity(), player->water_level(), dt, rng, out);
    }
    for (const sim::EntityId id : world.ids_of<sim::Npc>()) {
        const sim::Entity* e = world.entity(id);
        const sim::Character* c = world.character(id);
        if (!e || e->removed() || e->hidden() || !c || sim::dead(*c)) {
            people_.erase(id);
            continue;
        }
        const formats::Vec3 at = e->position();
        const float dx = at[0] - eye[0], dy = at[1] - eye[1], dz = at[2] - eye[2];
        if (dx * dx + dy * dy + dz * dz > kReach * kReach) {
            people_.erase(id);
            continue;
        }
        formats::Vec3 velocity{};
        if (const auto it = people_.find(id); it != people_.end() && it->second.known) {
            for (int k = 0; k < 3; ++k) {
                velocity[k] = (at[k] - it->second.feet[k]) / dt;
            }
            if (std::hypot(velocity[0], velocity[1]) > 800.0f) {
                velocity = {}; // Put there, not gone there.
            }
        }
        update(world, id, at, velocity, water_level_at(world, at, 72.0f, id), dt, rng, out);
    }
    return out;
}

} // namespace openbl::game
