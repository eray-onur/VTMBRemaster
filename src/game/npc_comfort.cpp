#include "openbl/game/npc_comfort.hpp"

#include "openbl/game/npc_actions.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/npc_bodies.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

std::string name_of(const sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return "?";
    }
    return e->targetname().empty() ? std::string(e->classname()) : std::string(e->targetname());
}

bool alive(const sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = const_cast<sim::World&>(world).character(id);
    return e && !e->removed() && c && !sim::dead(*c);
}

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

constexpr const char* kSets[2][3] = {{"ACT_COMFORT_INTO", "ACT_COMFORT_IDLE", "ACT_COMFORT_OUTOF"},
                                     {"ACT_COMFORT2_INTO", "ACT_COMFORT2_IDLE", "ACT_COMFORT2_OUTOF"}};

} // namespace

void NpcComfort::update(sim::World& world, NpcActions& actions, const std::vector<sim::EntityId>& listed,
                        const Senses& senses, float time, float dt, std::mt19937& rng) {
    const auto on_list = [&](sim::EntityId id) { return std::find(listed.begin(), listed.end(), id) != listed.end(); };
    // Off the list, the count goes back to none (RemoveFromComfortList
    // zeroes +0xe94).
    for (auto it = counts_.begin(); it != counts_.end();) {
        it = on_list(it->first) ? std::next(it) : counts_.erase(it);
    }
    // The comforters go on, unless an interrupt breaks it off.
    for (auto it = npcs_.begin(); it != npcs_.end();) {
        const sim::EntityId id = it->first;
        if (!alive(world, id) || (senses.interrupted && senses.interrupted(id))) {
            it = npcs_.erase(it);
            continue;
        }
        if (!step(world, actions, id, it->second, on_list(it->second.target), time, dt)) {
            it = npcs_.erase(it);
            continue;
        }
        ++it;
    }
    if (listed.empty()) {
        return;
    }
    // The idle ones look for someone to comfort, every 0.2 to 0.4 s.
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* entity = world.entity(id);
        if (!entity || npcs_.count(id) || !disposition_idle_class(entity->classname()) ||
            formats::iequals(entity->classname(), "npc_VVampireBoss") || !alive(world, id) ||
            !senses.idle || !senses.idle(id)) {
            continue;
        }
        float& next = next_choice_[id];
        if (time < next) {
            continue;
        }
        next = time + std::uniform_real_distribution<float>(0.2f, 0.4f)(rng);
        const formats::Vec3 at = entity->position();
        sim::EntityId best = sim::kNoEntity;
        float nearest = kReach;
        for (const sim::EntityId other : listed) {
            if (other == id || !alive(world, other)) {
                continue;
            }
            const float d = distance(at, world.entity(other)->position());
            if (d < nearest) {
                nearest = d;
                best = other;
            }
        }
        if (best == sim::kNoEntity) {
            continue;
        }
        const std::string_view theirs = world.squads().squad_of(best);
        if (!theirs.empty() && !formats::iequals(theirs, world.squads().squad_of(id))) {
            continue;
        }
        int& count = counts_[best];
        if (count >= kMostComforters) {
            continue;
        }
        ++count;
        Npc n;
        n.target = best;
        n.set = std::uniform_int_distribution<int>(0, 1)(rng);
        npcs_.emplace(id, std::move(n));
        log_.push_back(name_of(world, id) + " comes to comfort " + name_of(world, best));
    }
}

bool NpcComfort::step(sim::World& world, NpcActions& actions, sim::EntityId id, Npc& n, bool listed, float time,
                      float dt) {
    sim::Entity* e = world.entity(id);
    const sim::Entity* t = world.entity(n.target);
    if (!e) {
        return false;
    }
    switch (n.phase) {
    case Phase::Run: {
        if (!t) {
            return false;
        }
        // TASK_GET_PATH_TO_TARGET, TASK_RUN_TO_TARGET, within 60 units; no
        // way there fails it to Idle_Stand.
        const auto there = npc_walk_to(world, actions, graph_, *e, n.walk, t->position(), "ACT_RUN", kTolerance, time, dt);
        if (!there) {
            actions.stop(world, id);
            return false;
        }
        if (*there) {
            actions.stop(world, id);
            n.phase = Phase::Face;
        }
        return true;
    }
    case Phase::Face: {
        if (!t) {
            return false;
        }
        const formats::Vec3 a = e->position(), b = t->position();
        const float yaw = std::atan2(b[1] - a[1], b[0] - a[0]) * 57.29578f;
        if (npc_turn_to(world, *e, yaw, dt)) {
            if (!actions.play(world, id, {kSets[n.set][0]}, time)) {
                return false; // Its model has no comforting.
            }
            const auto s = actions.sequence(world, id, kSets[n.set][0]);
            n.until = time + (s ? s->duration : 0.0f);
            n.phase = Phase::Into;
        }
        return true;
    }
    case Phase::Into:
        if (time >= n.until) {
            actions.loop(world, id, kSets[n.set][1], time);
            n.phase = Phase::Loop;
        }
        return true;
    case Phase::Loop:
        // TASK_DO_COMFORT_LOOP never completes in the original (its run
        // case does nothing, 0x102aad71): the loop lasts until an interrupt.
        // *OpenBL's:* it also ends once the one comforted is off the list
        // (its hit over, or dead), with the way out and the wait.
        if (!listed) {
            actions.play(world, id, {kSets[n.set][2]}, time);
            const auto s = actions.sequence(world, id, kSets[n.set][2]);
            n.until = time + (s ? s->duration : 0.0f);
            n.phase = Phase::Out;
        }
        return true;
    case Phase::Out:
        if (time >= n.until) {
            n.until = time + kWaitAfter;
            n.phase = Phase::Wait;
        }
        return true;
    case Phase::Wait:
        // TASK_WAIT 4, then TASK_WAIT_PVS (*not built:* the wait for the
        // player's PVS).
        return time < n.until;
    }
    return false;
}

} // namespace openbl::game
