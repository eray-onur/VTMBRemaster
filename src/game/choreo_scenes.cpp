#include "openbl/game/choreo_scenes.hpp"

#include "openbl/anim/animation.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/scene.hpp"

#include <algorithm>
#include <cmath>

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
    const auto playing_scene = [&](sim::EntityId id) -> const sim::SceneEntity* {
        const auto* scene = dynamic_cast<const sim::SceneEntity*>(world.entity(id));
        return scene && !scene->removed() && scene->playing() && scene->scene() ? scene : nullptr;
    };
    // The scenes over (or cancelled) first, then those playing. A scene's
    // OnCompletion often starts the next on the same actors
    // (sp_ninesintro's part 1 starts part 2), and the simulation has begun
    // it by now; the original begins it a frame after the end, from its
    // event queue. Ended after the next had begun, part 1 put Nines where
    // its own animation left him and took part 2's animation models off
    // him: he was lost from the shot for the rest of the scene.
    for (const sim::EntityId id : scenes_) {
        auto it = playing_.find(id);
        if (it == playing_.end() || playing_scene(id)) {
            continue;
        }
        const auto* scene = dynamic_cast<const sim::SceneEntity*>(world.entity(id));
        for (const sim::EntityId a : it->second.actors) {
            // Taken by a scene playing now: its to place, pose and face.
            const sim::SceneEntity* taker = nullptr;
            for (const sim::EntityId other : scenes_) {
                const sim::SceneEntity* s = other != id ? playing_scene(other) : nullptr;
                if (s && std::find(s->actors().begin(), s->actors().end(), a) != s->actors().end()) {
                    taker = s;
                    break;
                }
            }
            // position_end 3 (run to its end); not for one the next scene
            // has stood on its own spot (position_start 1), which in the
            // original comes after.
            if (scene && scene->completed() && scene->number("position_end") == 3 &&
                dynamic_cast<const sim::Npc*>(world.entity(a)) && !(taker && taker->places_actors())) {
                match_root(world, actions, *scene, it->second, a);
            }
            if (taker) {
                continue;
            }
            // Its own again.
            if (faced_.erase(a)) {
                ended_.push_back(a);
            }
            if (extras_.erase(a)) {
                actions.set_extra_models(a, {});
            }
        }
        playing_.erase(it);
    }
    std::set<sim::EntityId> held;
    for (const sim::EntityId id : scenes_) {
        const sim::SceneEntity* scene = playing_scene(id);
        if (!scene) {
            continue;
        }
        auto it = playing_.find(id);
        const formats::VcdScene& vcd = *scene->scene();
        const double now = scene->time_in(world);
        if (it == playing_.end() || it->second.number != scene->play_count()) {
            // Begun: its actors held; their faces the scene's.
            Playing p;
            p.number = scene->play_count();
            p.actors = scene->actors();
            it = playing_.insert_or_assign(id, std::move(p)).first;
            log_.push_back(name_of(*scene) + " begins");
            // The extra animation models (0x100843d0): the player's
            // gender's MaleAnim or FemaleAnim, then BaseAnim; each actor's
            // skeleton named there by its bonerename.
            std::vector<std::string> models;
            const sim::Player* pl = world.player();
            const bool male = !pl || !pl->character() || pl->character()->male();
            for (const std::string_view key : {male ? std::string_view("MaleAnim") : std::string_view("FemaleAnim"),
                                               std::string_view("BaseAnim")}) {
                if (const std::string_view m = scene->value(key); !m.empty()) {
                    models.push_back(formats::normalize_game_path(m));
                }
            }
            for (std::size_t a = 0; a < vcd.actors.size() && a < it->second.actors.size(); ++a) {
                const sim::EntityId who = it->second.actors[a];
                if (!dynamic_cast<const sim::Npc*>(world.entity(who))) {
                    continue;
                }
                if (models.empty()) {
                    // None of its own: not those of a scene it came from.
                    if (extras_.erase(who)) {
                        actions.set_extra_models(who, {});
                    }
                    continue;
                }
                Extra extra;
                extra.models = models;
                if (!vcd.actors[a].bone_renames.empty()) {
                    extra.from = vcd.actors[a].bone_renames.front().first;
                    extra.to = vcd.actors[a].bone_renames.front().second;
                }
                actions.set_extra_models(who, models);
                extras_[who] = std::move(extra);
            }
            for (std::size_t a = 0; a < vcd.actors.size() && a < it->second.actors.size(); ++a) {
                const sim::EntityId who = it->second.actors[a];
                if (who == sim::kNoEntity) {
                    continue;
                }
                SceneFace face;
                face.actor = who;
                face.ago = static_cast<float>(now);
                // (Inactive actors and channels too: the original never
                // asks, formats::VcdActor.)
                for (const formats::VcdChannel& channel : vcd.actors[a].channels) {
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
                std::erase(ended_, who); // (Its face this scene's, not its own again.)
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
                        p.sequence[who] = {event.param, event.start};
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

void ChoreoScenes::match_root(sim::World& world, NpcActions& actions, const sim::SceneEntity& scene, const Playing& p,
                              sim::EntityId actor) {
    sim::Entity* e = world.entity(actor);
    const auto last = p.sequence.find(actor);
    if (!e || last == p.sequence.end()) {
        return;
    }
    const auto found = actions.find_sequence(world, actor, last->second.first);
    if (!found || !found->file) {
        return;
    }
    const formats::MdlFile& file = *found->file;
    // Where the sequence is as the scene ends.
    const float into = scene.end_time() - last->second.second;
    float cycle = found->duration > 0 ? into / found->duration : 1.0f;
    const bool loops = (file.sequences[found->index].flags & 1) != 0;
    cycle = loops ? cycle - std::floor(cycle) : std::clamp(cycle, 0.0f, 1.0f);
    // The root: "bip01" as the actor's skeleton names it there.
    const auto extra = extras_.find(actor);
    const std::string root = extra != extras_.end() && !extra->second.from.empty() ? extra->second.from : "Bip01";
    std::size_t bone = file.bones.size();
    for (std::size_t b = 0; b < file.bones.size(); ++b) {
        if (formats::iequals(file.bones[b].name, root)) {
            bone = b;
            break;
        }
    }
    if (bone == file.bones.size()) {
        return;
    }
    std::vector<formats::MdlMatrix> posed, bind;
    try {
        const std::vector<float> params(file.pose_parameters.size(), 0.0f);
        posed = formats::mdl_world_transforms(file.bones, anim::sample_sequence(file, found->index, cycle, params));
        bind = formats::mdl_bind_transforms(file.bones);
    } catch (const formats::FormatError&) {
        return;
    }
    // Its facing: the root's own -y, posed against as it binds (the model
    // facing +x); its place: the root's, then on the floor under it. The
    // original moves only across and leaves the height to the NPC's step
    // physics, under which it falls, or steps up, to the floor; here it is
    // put there at once (OpenBL's, as Npc::settle). Jack's alley fight
    // ends him 9 units over the alley, which falls away from where it began.
    const auto& m = posed[bone];
    const auto& b = bind[bone];
    const float yaw_posed = std::atan2(-m[1][1], -m[0][1]), yaw_bind = std::atan2(-b[1][1], -b[0][1]);
    const float turn = (yaw_posed - yaw_bind) * 57.29577951308232f;
    const formats::Vec3 at = e->position();
    const float y = e->yaw() / 57.29577951308232f, c = std::cos(y), s = std::sin(y);
    const float x = m[0][3], ly = m[1][3];
    e->place(world, {at[0] + c * x - s * ly, at[1] + s * x + c * ly, at[2]}, e->yaw() + turn);
    if (dynamic_cast<sim::Npc*>(e)) {
        if (const auto floor = sim::Npc::floor_under(world, *e, 256.0f, true)) {
            const formats::Vec3 now = e->position();
            e->place(world, {now[0], now[1], *floor}, e->yaw());
        }
    }
    log_.push_back(name_of(*e) + " ends on its animation's root");
}

} // namespace openbl::game
