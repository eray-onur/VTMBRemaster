#include "openbl/game/choreo_scenes.hpp"

#include "openbl/sim/npc.hpp"
#include "openbl/sim/scene.hpp"

#include <algorithm>

namespace openbl::game {

namespace {

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? e.classname() : e.targetname();
}

} // namespace

void ChoreoScenes::update(sim::World& world, NpcActions& actions, float time) {
    for (; counted_ < world.entity_count(); ++counted_) {
        if (dynamic_cast<sim::SceneEntity*>(world.entity(static_cast<sim::EntityId>(counted_)))) {
            scenes_.push_back(static_cast<sim::EntityId>(counted_));
        }
    }
    std::set<sim::EntityId> held;
    for (const sim::EntityId id : scenes_) {
        const auto* scene = dynamic_cast<const sim::SceneEntity*>(world.entity(id));
        const bool playing = scene && !scene->removed() && scene->playing() && scene->scene();
        auto it = playing_.find(id);
        if (!playing) {
            if (it != playing_.end()) {
                // Over (or cancelled): its actors their own again.
                for (const sim::EntityId a : it->second.actors) {
                    if (faced_.erase(a)) {
                        ended_.push_back(a);
                    }
                }
                playing_.erase(it);
            }
            continue;
        }
        const formats::VcdScene& vcd = *scene->scene();
        const double now = scene->time_in(world);
        if (it == playing_.end() || it->second.number != scene->play_count()) {
            // Begun: its actors held; their faces the scene's.
            Playing p;
            p.number = scene->play_count();
            p.actors = scene->actors();
            it = playing_.insert_or_assign(id, std::move(p)).first;
            log_.push_back(name_of(*scene) + " begins");
            for (std::size_t a = 0; a < vcd.actors.size() && a < it->second.actors.size(); ++a) {
                const sim::EntityId who = it->second.actors[a];
                if (who == sim::kNoEntity) {
                    continue;
                }
                SceneFace face;
                face.actor = who;
                face.ago = static_cast<float>(now);
                for (const formats::VcdChannel& channel : vcd.actors[a].channels) {
                    if (!vcd.actors[a].active || !channel.active) {
                        continue;
                    }
                    for (const formats::VcdEvent& event : channel.events) {
                        if (event.type == "expression") {
                            face.expressions.push_back({event.param2, event.start, event.end, event.ramp});
                        } else if (event.type == "loud") {
                            face.loud.emplace_back(event.start, event.end);
                        }
                    }
                }
                faced_.insert(who);
                faces_.push_back(std::move(face));
            }
        }
        Playing& p = it->second;
        if (scene->paused() || scene->hidden()) {
            for (const sim::EntityId a : p.actors) {
                if (dynamic_cast<const sim::Npc*>(world.entity(a))) {
                    held.insert(a);
                }
            }
            continue;
        }
        for (std::size_t a = 0; a < vcd.actors.size() && a < p.actors.size(); ++a) {
            const sim::EntityId who = p.actors[a];
            if (!dynamic_cast<const sim::Npc*>(world.entity(who))) {
                continue; // The player, or nobody: no body of an NPC to move.
            }
            held.insert(who);
            for (const formats::VcdChannel& channel : vcd.actors[a].channels) {
                if (!vcd.actors[a].active || !channel.active) {
                    continue;
                }
                for (const formats::VcdEvent& event : channel.events) {
                    if (event.start <= p.last || event.start > now) {
                        continue;
                    }
                    if (event.type == "sequence") {
                        // LookupSequence, SetActivity, ResetSequence from its
                        // start (0x10272400), at its own rate; a sequence
                        // that does not loop holds its last frame (the AI
                        // does not move it on). On the scene's spot (AI off)
                        // its root motion does not move the actor.
                        const auto loops = actions.loops(world, who, event.param);
                        if (!loops) {
                            log_.push_back(name_of(*scene) + ": " + name_of(*world.entity(who)) + " has no " +
                                           event.param);
                            continue;
                        }
                        actions.play(world, who, {event.param}, time - static_cast<float>(now - event.start),
                                     *loops ? std::nullopt : std::optional<float>(0.999f), !scene->places_actors());
                    } else if (event.type == "gesture") {
                        gestures_.push_back({who, event.param, static_cast<float>(now - event.start),
                                             std::max(event.end - event.start, 0.1f)});
                    }
                }
            }
        }
        p.last = now;
    }
    // Those no scene holds now: back to their idle.
    for (const sim::EntityId a : held_) {
        if (!held.count(a)) {
            actions.stop(world, a);
        }
    }
    held_ = std::move(held);
}

} // namespace openbl::game
