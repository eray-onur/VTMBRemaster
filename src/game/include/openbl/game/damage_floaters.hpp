#pragma once

// Damage floaters (docs/UI.md#damage-floaters): the points of damage an NPC
// takes, rising over its head a digit a sprite. vampire.dll queues them per
// victim (CBaseCombatCharacter::OnTakeDamage_Alive, 0x103302e0; the queue,
// 0x1023e4b0 and 0x1023ea20) and client.dll draws them as temp-entity
// sprites (0x1009a870): bigger, faster and longer-lived the farther the
// victim is from the view, coloured by the health it has left.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/script_host.hpp"

#include <array>
#include <functional>
#include <optional>
#include <vector>

namespace openbl::game {

class DamageFloaters {
public:
    void reset();

    // An NPC took `amount` points (after soak) at `time`. Numbers for one
    // victim are released 0.2 s apart (damage_floaters_queue_time), the
    // latest first; at most 25 victims wait at once, a hit on another is
    // dropped.
    void hit(sim::EntityId victim, int amount, double time);

    // Releases the numbers due at `time`. `eyes`: where a victim's eyes are
    // (nullopt: it is gone, and its numbers with it); `health`: the health
    // it has left now, in hundredths; `view`: where the picture is drawn
    // from.
    void update(double time, const std::function<std::optional<formats::Vec3>(sim::EntityId)>& eyes,
                const std::function<int(sim::EntityId)>& health, const formats::Vec3& view);

    // A number in the air at `time`.
    struct Drawn {
        formats::Vec3 position{}; // Its middle.
        int amount = 0;           // 0 to 999.
        std::array<float, 3> colour{1, 1, 1};
        float alpha = 1;
        float scale = 0.3f;  // A digit is 16 x 32 units times this.
        float spacing = 5;   // Units between digits' places, along the view's left.
    };
    std::vector<Drawn> drawn(double time) const;

    // The colour for a victim with `health` hundredths left (client.dll
    // 0x1009a330): yellow from 90 up, else from red by the health.
    static std::array<float, 3> colour(int health);
    // The view's distance as the sizes take it: (distance - 64) / (800 - 64), not clamped.
    static float distance_fraction(float distance) { return (distance - 64.0f) / (800.0f - 64.0f); }

    static constexpr double kQueueSeconds = 0.2;
    static constexpr std::size_t kMostVictims = 25;

private:
    struct Waiting {
        sim::EntityId victim = sim::kNoEntity;
        std::vector<int> amounts;  // A stack: the last in goes first.
        double last = -1e9;        // When its last number went.
    };
    struct Flying {
        formats::Vec3 start{};
        double born = 0;
        float t = 0; // The distance fraction, as it was when it went.
        int amount = 0;
        std::array<float, 3> colour{};
    };
    std::vector<Waiting> waiting_;
    std::vector<Flying> flying_;
};

} // namespace openbl::game
