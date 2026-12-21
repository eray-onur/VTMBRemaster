#include "openbl/game/npc_fires.hpp"

#include "openbl/game/npc_actions.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/world.hpp"

namespace openbl::game {
namespace {

std::string name_of(const sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return "?";
    }
    return e->targetname().empty() ? std::string(e->classname()) : std::string(e->targetname());
}

// Seconds of one pass of `activity` on the NPC's model (0 without one).
float pass(const sim::World& world, NpcActions& actions, sim::EntityId id, std::string_view activity) {
    const auto s = actions.sequence(world, id, activity);
    return s ? s->duration : 0.0f;
}

} // namespace

void NpcFires::ignite(sim::World& world, NpcActions& actions, sim::EntityId id, float time, bool taken) {
    if (taken || !actions.has(world, id, "ACT_BURNING_INTO")) {
        npcs_.erase(id);
        world.deal_held_burns(id);
        return;
    }
    // TASK_STOP_MOVING, the knockback expression (TASK_ADD_EVENT_EXPRESSION:
    // not built), then TASK_ON_FIRE_INTO: the fear sound (vtable +0x7b0,
    // 0x10294400: Fear_Start, every time) and the way in.
    actions.stop(world, id);
    sim::play_character_sound(world, id, "fear_start");
    actions.play(world, id, {"ACT_BURNING_INTO"}, time);
    npcs_[id] = Npc{Phase::Into, time + pass(world, actions, id, "ACT_BURNING_INTO")};
    log_.push_back(name_of(world, id) + " catches fire");
}

void NpcFires::update(sim::World& world, NpcActions& actions, float time) {
    for (auto it = npcs_.begin(); it != npcs_.end();) {
        const sim::EntityId id = it->first;
        Npc& n = it->second;
        const sim::Entity* e = world.entity(id);
        const sim::Character* c = world.character(id);
        if (!e || e->removed() || !c || sim::dead(*c)) {
            it = npcs_.erase(it);
            continue;
        }
        if (time < n.until) {
            ++it;
            continue;
        }
        if (n.phase == Phase::Into) {
            // TASK_ON_FIRE_LOOP: done when one pass of the loop has played
            // (the task asks whether the sequence has finished, which a
            // looping one has at the end of each pass).
            actions.restart_loop(world, id, "ACT_BURNING_LOOP", time);
            n.phase = Phase::Loop;
            n.until = time + pass(world, actions, id, "ACT_BURNING_LOOP");
            ++it;
            continue;
        }
        if (n.phase == Phase::Loop) {
            world.end_burning(id);
            if (const sim::Character* after = world.character(id); !after || sim::dead(*after)) {
                it = npcs_.erase(it);
                continue;
            }
            actions.play(world, id, {"ACT_BURNING_OUTOF"}, time);
            n.phase = Phase::Out;
            n.until = time + pass(world, actions, id, "ACT_BURNING_OUTOF");
            log_.push_back(name_of(world, id) + "'s fire is out");
            ++it;
            continue;
        }
        it = npcs_.erase(it); // The way out has played: the schedule is over.
    }
}

} // namespace openbl::game
