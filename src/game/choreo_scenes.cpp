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

void ChoreoScenes::update(sim::World& world, NpcActions& actions, float time,
                          const std::function<bool(sim::EntityId)>& walks) {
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
    std::set<sim::EntityId> posed; // Those a scene has the body of.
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
        for (std::size_t a = 0; a < vcd.actors.size() && a < p.actors.size(); ++a) {
            if (scene->places_actors() || std::ranges::any_of(vcd.actors[a].channels, [](const formats::VcdChannel& c) {
                    return std::ranges::any_of(c.events, [](const formats::VcdEvent& e) { return e.type == "sequence"; });
                })) {
                posed.insert(p.actors[a]);
            }
        }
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
    // (One that walked on through it walks on.)
    for (const sim::EntityId a : held_) {
        if (!held.count(a) && !walks_on_.count(a)) {
            actions.stop(world, a);
        }
    }
    // At its own doings as its scene began, or still, and its body its own.
    std::set<sim::EntityId> walks_on;
    for (const sim::EntityId a : held) {
        if (!posed.count(a) && (walks_on_.count(a) || (walks && walks(a)))) {
            walks_on.insert(a);
        }
    }
    walks_on_ = std::move(walks_on);
    held_ = std::move(held);
}

ChoreoScenes::RootEnd ChoreoScenes::root_end(const formats::MdlMatrix& m, const formats::MdlMatrix& own) {
    RootEnd end;
    // The model's origin, carried (0x1008ef79): pose_to_bone's place is the
    // bind's inverse's.
    formats::Vec3 inverse{};
    for (int i = 0; i < 3; ++i) {
        inverse[i] = -(own[0][i] * own[0][3] + own[1][i] * own[1][3] + own[2][i] * own[2][3]);
    }
    for (int i = 0; i < 3; ++i) {
        end.origin[i] = m[i][0] * inverse[0] + m[i][1] * inverse[1] + m[i][2] * inverse[2] + m[i][3];
    }
    // The model's -y, carried (0x1008efab), and its yaw.
    end.yaw = std::atan2(-(m[1][0] * own[1][0] + m[1][1] * own[1][1] + m[1][2] * own[1][2]),
                         -(m[0][0] * own[1][0] + m[0][1] * own[1][1] + m[0][2] * own[1][2])) *
              57.29577951308232f;
    return end;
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
    // MatchOriginAnglesToAnimation (0x1008eec0) asks where the root has
    // carried the actor's model from its bind pose: the root's matrix as
    // posed, times its pose_to_bone. The pose_to_bone is the actor's own
    // model's root's ("bip01" looked up in it), not the animation model's,
    // whose bind is some pose of the scene (the animation model's is used
    // only for an actor whose model has no such bone).
    const auto& m = posed[bone];
    formats::MdlMatrix own = bind[bone];
    if (const auto model = actions.model(std::string(e->value("model")))) {
        for (std::size_t i = 0; i < model->bones.size(); ++i) {
            if (formats::iequals(model->bones[i].name, "Bip01")) {
                try {
                    own = formats::mdl_bind_transforms(model->bones)[i];
                } catch (const formats::FormatError&) {
                }
                break;
            }
        }
    }
    // Its place, height and all (set through SetLocalOrigin and
    // SetAbsOrigin), and its facing (pitch and roll stay).
    const RootEnd end = root_end(m, own);
    const formats::Vec3 carried = end.origin;
    const float turn = end.yaw;
    const formats::Vec3 at = e->position();
    const float y = e->yaw() / 57.29577951308232f, c = std::cos(y), s = std::sin(y);
    // *OpenBL's:* a root that ends a little under where the actor stood
    // (seated, lying: less than a body's height) keeps the actor's height,
    // so that it is not looked for under the floor it is on; then an NPC is
    // put on the floor under it at once (as Npc::settle), where the
    // original leaves that to its step physics. Jack's alley fight ends
    // him 9 units over the alley, which falls away from where it began;
    // the Sheriff's change (la_ventruetower_3) ends the bat in the sky and
    // the player's puppet on the roof, 190 units over the office.
    constexpr float kBody = 48.0f;
    const float height = carried[2] < 0.0f && carried[2] > -kBody ? 0.0f : carried[2];
    e->place(world, {at[0] + c * carried[0] - s * carried[1], at[1] + s * carried[0] + c * carried[1], at[2] + height},
             e->yaw() + turn);
    if (dynamic_cast<sim::Npc*>(e)) {
        if (const auto floor = sim::Npc::floor_under(world, *e, 256.0f, true)) {
            const formats::Vec3 now = e->position();
            e->place(world, {now[0], now[1], *floor}, e->yaw());
        }
    }
    // The player's puppet, which the scene's OnCompletion has taken away by
    // now (RemoveControllerNPC): in the original position_end comes first,
    // so the player is left where the animation left the puppet.
    if (e->removed() && formats::iequals(e->classname(), "npc_VPlayerController") &&
        world.player_controller() == sim::kNoEntity) {
        if (sim::Player* player = world.player()) {
            player->follow(world, e->position(), e->yaw());
            player->teleport(world, player->feet());
            world.update_touches();
        }
    }
    const formats::Vec3 now = e->position();
    log_.push_back(name_of(*e) + " ends on its animation's root, at " + std::to_string(static_cast<int>(now[0])) + " " +
                   std::to_string(static_cast<int>(now[1])) + " " + std::to_string(static_cast<int>(now[2])) +
                   ", turned " + std::to_string(static_cast<int>(std::lround(turn))));
}

} // namespace openbl::game
