#pragma once

// The werewolf (npc_VWerewolf, sp_observatory_2; docs/scripting/werewolf.md),
// as vampire.dll's CNPC_VWerewolf runs it. Built so far: it hunts the
// player from the moment it is unhidden (the player is always its enemy,
// and it always "sees" them), running by the node graph's links for its own
// hull, and strikes with its attacks (the troika melee's choice: those made
// from this distance whose swing passes through the player, by their
// weights), never dodging, blocking or flinching. Its hint moves, teleports
// and the telescope doors' trap are still to come.
//
// Unlike the original's, it can be hurt and killed: CNPC_VWerewolf::NPCInit
// sets m_takedamage to DAMAGE_EVENTS_ONLY (0x103cafb5) and its TraceAttack
// zeroes every blow's and shot's damage (0x103ccc63); OpenBL does neither.
// Dying, by damage or (to come) the crush, it plays the crush's finale
// (death_finale), firing OnBeginCrushAnimation, then OnFinishCrushAnimation
// as it ends, and lies in play_dead for good. (The original's crush fires
// those; a health death is OpenBL's, and fires them too: the cable car comes,
// the countdown stops, the award is paid.)

#include "openbl/game/melee.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <functional>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

class Werewolf {
public:
    explicit Werewolf(const vfs::GameFileSystem& files) : files_(files) {}

    // A new map: its node graph for the werewolf's hull (12).
    void reset(std::string_view map);
    void reset(std::optional<NavGraph> graph);

    // Moves the werewolves on to `time`. `taken`: something outranks its
    // own doings (a script). Returns the blows landing on the player.
    std::vector<NpcBlow> update(sim::World& world, NpcActions& actions, sim::Player& player, float time, float dt,
                                std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken);

    enum class Doing { None, Hunt, Attack, Finale, Dead };
    Doing doing(sim::EntityId id) const {
        const auto it = wolves_.find(id);
        return it == wolves_.end() ? Doing::None : it->second.doing;
    }
    // It has the werewolf (always, once it is out): nothing else moves it.
    bool driving(sim::EntityId id) const;
    bool fighting_anyone() const;
    // The hint whose OnAnimEvent its animation event 1003 fires (its
    // teleport hint, else its move hint, else its break hint); kNoEntity if
    // none (HandleAnimEvent, 0x103d88e0).
    sim::EntityId event_hint(sim::EntityId id) const;
    // The sound its animation event 2101 plays, by what it is doing
    // (0x103d8df0); empty if none.
    std::string event_sound(const sim::World& world, sim::EntityId id, std::mt19937& rng) const;
    // Its claws' dice (item_w_werewolf_attacks), for the blows.
    const sim::MeleeWeapon* weapon() const { return weapon_ ? &*weapon_ : nullptr; }
    const NavGraph* graph() const { return graph_ ? &*graph_ : nullptr; }
    // "werewolf runs at the player".
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    static constexpr float kThink = 0.1f;
    static constexpr std::size_t kHull = 12; // WEREWOLF_HULL in the node graphs.
    // Within this of the player it steps back (COND_TOO_CLOSE_TO_ATTACK: its
    // hull's half-diagonal, 56.6, the player's, 22.6, and 1).
    static constexpr float kTooClose = 80.2f;
    // No melee across the platform's step (GatherAttackConditions, 0x103d02b0).
    static constexpr float kPlatformStep = 40.0f;

private:
    struct Wolf {
        Doing doing = Doing::None;
        float next_think = 0;
        float finale_end = 0;
        bool finale_begun = false;
        std::string activity; // What it plays now, for its sounds.
        NpcWalk walk;
        MeleeMoves moves;
        bool moves_read = false;
        MeleeFighter fighter;
    };
    const MeleeAttack* pick_attack(const sim::World& world, sim::EntityId id, Wolf& w, const sim::Entity& e,
                                   const formats::Vec3& target, std::mt19937& rng);
    void begin_finale(sim::World& world, NpcActions& actions, sim::EntityId id, Wolf& w, float time);
    void say(const sim::Entity& e, std::string_view what);

    const vfs::GameFileSystem& files_;
    std::optional<NavGraph> graph_;
    std::map<sim::EntityId, Wolf> wolves_;
    std::optional<sim::MeleeWeapon> weapon_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
