#pragma once

// Frenzy (docs/scripting/frenzy.md), as vampire.dll's CBaseCombatCharacter
// runs it for the player (FrenzyCheck 0x1033eb60, HungerCheck 0x1033f4c0,
// InputFrenzyTrigger 0x1033f270, InputFrenzyUpdate 0x1033f590, the end
// 0x1033f6d0): a check against Humanity when a blow is big enough, when
// the blood runs low, or when a script asks, which lost gives the player to
// the Beast for ten seconds: the clan's FrenzyEffect on (Strength, Stamina
// and Wits up, the claws out), the Frenzy message, OnFrenzyBegin on the
// map's events_player, and the game driving the player at whoever is near
// (CheckForPlayerFrenzy 0x10161fc0: the npc_VFrenzyShadow controller,
// which wants someone alive within a box 1024 units across each way and
// 128 up and down to turn on).

#include "openbl/sim/entity.hpp"

#include <optional>
#include <random>
#include <string>
#include <utility>

namespace openbl::sim {

class Player;
class World;

// One the frenzy may turn on (the frenzy shadow's enemy list, 0x10376d00:
// UTIL_EntitiesInBox for NPCs, the dead and the hidden left out): an NPC
// alive and shown whose place now (not its map origin) is within the box
// about the player's feet, Frenzy::kReach each way across and kReachUp up
// and down.
bool frenzy_prey(World& world, const Player& player, EntityId id);

class Frenzy {
public:
    enum class Outcome { Skipped, Resisted, Frenzied };
    static constexpr int kCount = 10;        // FrenzyUpdates a frenzy lasts.
    static constexpr double kUpdate = 1.0;   // Seconds between them (one over the character's speed scale, 1).
    static constexpr int kForced = 1000;     // A difficulty from here on is neither waited for nor resisted.
    static constexpr float kReach = 1024.0f; // The box about the player searched for someone to turn on,
    static constexpr float kReachUp = 128.0f; // its half-height (0x10376d46).
    static constexpr int kNeedBlood = 4;     // A check resisted with less blood than this tells Need_Blood.

    // FrenzyCheck at `difficulty`: nothing while frenzying, in a no-frenzy
    // area, or within the cooldown of the last check (unless forced). The
    // dice are Humanity less the blood short of BloodPool_Min_Penalty,
    // against the difficulty less Frenzy_Check_Mod; two successes resist.
    // Lost, the frenzy begins if someone is near to turn on; else, or
    // resisted, the failure cooldown, and Need_Blood with little blood.
    Outcome check(World& world, int difficulty);
    // InputFrenzyTrigger: the frenzy begins without a roll, whoever is near.
    bool trigger(World& world);
    // HungerCheck: a check that, lost, is a hunger frenzy.
    Outcome hunger_check(World& world, int difficulty);
    // A blow on the player: a check at the default difficulty when it is
    // Dmg_Amount or more, or aggravated and AggrDmg_Amount or more.
    void on_damage(World& world, int points, int bits);
    // OpenBL's (Alternative Balancing; docs/scripting/frenzy.md#hands-full):
    // a check while the player feeds or is in a stealth kill waits until
    // their hands are free, where the original counts it as resisted.
    bool waits_for_hands = false;
    // Such a check waiting (the hardest of those asked).
    bool waiting() const { return waiting_.has_value(); }
    // World::advance: hunger checks with the blood under
    // BloodPool_Min_For_Hunger (difficulty Hunger_Difficulty less the
    // blood), the frenzy's seconds counted down, its end.
    void advance(World& world);
    void end(World& world);
    // A feed the frenzy began (the shadow's TASK_VFRENZYSHADOW_ATTEMPT_FEED,
    // the player's Replenish(1) succeeding): the frenzy ends at once
    // (FrenzyEnd) and the embrace is the frenzy's (m_bIsFrenzyGrapple): the
    // player cannot let it go (m_bCantBreakGrapple), and the view stays red,
    // until it ends (grapple_over).
    void fed(World& world);
    bool grapple() const { return grapple_; }
    void grapple_over() { grapple_ = false; }

    // The npc_VFrenzyShadow scripts find while a frenzy lasts (the original's
    // driving NPC, whose stats the frenzy fights with). OpenBL's frenzy
    // fights with the player's own, the clan's FrenzyEffect in force on
    // them; this has no stats of its own.
    EntityId shadow() const { return shadow_; }

    bool frenzying() const { return count_ > 0; }
    bool hunger() const { return hunger_; }
    int count() const { return count_; }
    // When the next check may come (world time); below 0: now.
    double next_check() const { return next_check_; }
    // A frenzy begun (true) or ended since last taken, for the game.
    std::optional<bool> take_change() { return std::exchange(change_, std::nullopt); }

private:
    bool begin(World& world, bool anyone);

    int count_ = 0;
    bool hunger_ = false;
    bool grapple_ = false;
    double next_check_ = -1, next_update_ = -1;
    std::optional<int> waiting_; // The difficulty of the check that waits.
    EntityId shadow_ = kNoEntity;
    std::string effect_; // The clan's FrenzyEffect while it is on.
    std::optional<bool> change_;
    std::mt19937 rng_{20041116}; // The dice; seeded so that runs repeat.
};

} // namespace openbl::sim
