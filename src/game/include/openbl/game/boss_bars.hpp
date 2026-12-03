#pragma once

// The bosses whose health the HUD shows (docs/UI.md#boss-health-bars): NPCs
// flagged "is_bossmonster" (or SetBossMonster), listed in the order they
// enter combat, two at most, as vampire.dll's CAI_BaseNPCTroika::UpdateCharacter
// lists them (0x10298070) and the player's client update sends them
// (the BossHP message, 0x10175df7): each one's health as a hundredth of its
// whole, and its character template's name.

#include "openbl/sim/world.hpp"

#include <functional>
#include <string>
#include <vector>

namespace openbl::game {

class BossBars {
public:
    void reset() { listed_.clear(); }

    // To `time`. `fighting`: the NPC is in its combat state.
    void update(sim::World& world, double time, const std::function<bool(sim::EntityId)>& fighting);

    struct Bar {
        sim::EntityId npc = sim::kNoEntity;
        std::string name; // The template's Name ("Blade Brother").
        int percent = 0;  // Health left, 0 to 100.
    };
    // What the HUD shows, the first to have entered combat on top; empty
    // when no boss is listed or none of them has health left.
    std::vector<Bar> bars() const;

    static constexpr std::size_t kMost = 2;
    // A dead boss leaves the list this long after it died: OpenBL's, for the
    // original's removal of the body (12.7 s in footage of the Chang
    // brothers' fight), which OpenBL keeps.
    static constexpr double kDeadSeconds = 12.7;

private:
    struct Listed {
        Bar bar;
        double died = -1; // When its health ran out; below 0: alive.
    };
    std::vector<Listed> listed_;
};

} // namespace openbl::game
