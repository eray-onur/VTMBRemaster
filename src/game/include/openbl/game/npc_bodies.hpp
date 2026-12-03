#pragma once

// The NPCs' bodies in their dispositions' stances: one ConversationBody an
// NPC, shared by its conversations and its idle time, as the original keeps
// its stance on the NPC. Idle, an NPC of the classes that run
// SCHED_TROIKA_IDLE_DISPOSITION plays its stances all the while, and every
// 5 seconds may look around. See docs/ANIMATION.md#stances-outside-conversations.

#include "openbl/game/conversation_body.hpp"
#include "openbl/sim/entity.hpp"

#include <functional>
#include <map>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::game {

// The classes whose idle schedule is the disposition's (their SelectSchedule
// falls through to CAI_BaseNPCTroika's): the humans, cops, vampires and
// their kin. Not the animals, zombies, rats, cameras or the bosses with
// schedules of their own.
bool disposition_idle_class(std::string_view classname);

class NpcBodies {
public:
    // An NPC's model's sequence by label, and its heaviest ACT_IDLE.
    using Find = std::function<std::optional<StanceSequence>(sim::EntityId, std::string_view)>;
    using Heaviest = std::function<std::optional<StanceSequence>(sim::EntityId)>;
    NpcBodies(Find find, Heaviest heaviest) : find_(std::move(find)), heaviest_(std::move(heaviest)) {}

    void reset() { npcs_.clear(); }
    // An NPC's body, made at first use.
    ConversationBody& body(sim::EntityId id);
    // Whether its model has the stances `animation` names (a
    // stance_<animation>_idle_1), not just an idle standing in.
    bool has_stances(sim::EntityId id, const std::string& animation);

    // An NPC the idle schedule has this frame.
    struct Idle {
        sim::EntityId id = sim::kNoEntity;
        const DispositionParams* disposition = nullptr;
        bool look_around = false; // allow_alert_lookaround, and no patrol.
        int enemy_sightings = 0;
    };
    // Each idle NPC to `now`: its disposition set; first seen, its stance
    // from a cycle of its own; back from something else, a pick at once;
    // its stance picked twice at each loop's end. Every 5 seconds (at once
    // for one first seen or back) an NPC that may look around and is
    // `in_view` rolls for it: min(30, 5 (enemy sightings + 2)) in 100
    // (0x102af7f4). Returns those that rolled it.
    std::vector<sim::EntityId> update(float now, std::span<const Idle> npcs,
                                      const std::function<bool(sim::EntityId)>& in_view, std::mt19937& rng);
    // The NPC talked to shows its body this frame too (its conversation updates it).
    void keep(sim::EntityId id);

    // What an NPC shows, if its body was updated or kept this frame.
    struct Shown {
        std::string label;
        std::uint32_t number = 0;
        float start_cycle = 0;
    };
    std::optional<Shown> shown(sim::EntityId id) const;
    // Changes when what any NPC shows does.
    std::uint64_t signature() const;

private:
    struct Npc {
        ConversationBody body;
        bool seen = false;
        bool active = false, was_active = false;
        float next_pick = 0;
    };
    Npc& npc(sim::EntityId id);

    Find find_;
    Heaviest heaviest_;
    std::map<sim::EntityId, Npc> npcs_;
};

} // namespace openbl::game
