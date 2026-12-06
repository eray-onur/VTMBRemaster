#include "openbl/game/npc_places.hpp"

#include "openbl/sim/werewolf.hpp"
#include "openbl/sim/zombie.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/npc_bodies.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/interesting_place.hpp"
#include "openbl/sim/npc.hpp"

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstdlib>

namespace openbl::game {
namespace {

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? e.classname() : e.targetname();
}

float uniform(std::mt19937& rng, float lo, float hi) {
    return lo + (hi - lo) * std::uniform_real_distribution<float>(0.0f, 1.0f)(rng);
}

// An activity that is the NPC's own standing about: nothing of the place's
// to play.
bool own_idle(std::string_view activity) {
    return activity.empty() || formats::iequals(activity, "ACT_IDLE") || formats::iequals(activity, "ACT_DISPOSITION");
}

} // namespace

std::string PlaceType::pick(const Activities& list, std::mt19937& rng) {
    float left = uniform(rng, 0.0f, 99.99f);
    for (const auto& [activity, frequency] : list) {
        left -= frequency;
        if (left < 0.0f) {
            return activity;
        }
    }
    return "ACT_IDLE";
}

PlaceTypes PlaceTypes::parse(std::string_view text) {
    PlaceTypes out;
    const formats::KvDocument doc = formats::parse_keyvalues(text, formats::KvOptions{.escaped_quotes = true});
    for (const formats::KvNode& root : doc.roots) {
        for (const formats::KvNode& node : root.children) {
            if (!node.is_block || !formats::iequals(node.key, "InterestingPlaceType")) {
                continue;
            }
            PlaceType type;
            if (const formats::KvNode* ids = node.find("Identifiers")) {
                if (const formats::KvNode* name = ids->find("Name")) {
                    type.name = name->value;
                }
            }
            const auto list = [&](std::string_view section, PlaceType::Activities& into) {
                if (const formats::KvNode* block = node.find(section)) {
                    for (const formats::KvNode& a : block->children) {
                        if (!a.is_block) {
                            into.emplace_back(a.key, static_cast<float>(std::atof(a.value.c_str())));
                        }
                    }
                }
            };
            list("Into_Activities", type.into);
            list("Activities", type.activities);
            list("Outof_Activities", type.outof);
            list("Death_Activities", type.death);
            list("Talker_Activities", type.talker);
            list("Listener_Activities", type.listener);
            if (!type.name.empty()) {
                out.types_.push_back(std::move(type));
            }
        }
    }
    return out;
}

PlaceTypes PlaceTypes::load(const vfs::GameFileSystem& files) {
    const auto data = files.read("vdata/system/interestingplacetypelist.txt");
    return data ? parse(std::string_view(reinterpret_cast<const char*>(data->data()), data->size())) : PlaceTypes();
}

const PlaceType* PlaceTypes::find(std::string_view name) const {
    for (const PlaceType& t : types_) {
        if (formats::iequals(t.name, name)) {
            return &t;
        }
    }
    return nullptr;
}

void NpcPlaces::reset(const NavGraph* graph, const NavGraph* rat_graph) {
    graph_ = graph;
    rat_graph_ = rat_graph;
    npcs_.clear();
    counted_ = 0;
    visitors_.clear();
    log_.clear();
}

NpcPlaces::Stage NpcPlaces::stage(sim::EntityId id) const {
    const auto it = visitors_.find(id);
    return it == visitors_.end() ? Stage::None : it->second.stage;
}

sim::EntityId NpcPlaces::place(sim::EntityId id) const {
    const auto it = visitors_.find(id);
    return it == visitors_.end() ? sim::kNoEntity : it->second.place;
}

bool NpcPlaces::driving(sim::EntityId id) const {
    const auto it = visitors_.find(id);
    if (it == visitors_.end() || it->second.paused) {
        return false;
    }
    const Visitor& v = it->second;
    return (v.stage == Stage::None && v.acting && v.wander) || v.stage == Stage::Walk || v.stage == Stage::Face ||
           v.stage == Stage::Into || v.stage == Stage::Outof ||
           (v.stage == Stage::Stay && v.acting);
}

std::optional<formats::Vec3> NpcPlaces::waypoint(sim::EntityId id) const {
    const auto it = visitors_.find(id);
    return it != visitors_.end() && it->second.stage == Stage::Walk ? it->second.walk.next : std::nullopt;
}

sim::EntityId NpcPlaces::listening_to(const sim::World& world, sim::EntityId id) const {
    const auto it = visitors_.find(id);
    if (it == visitors_.end() || it->second.paused || it->second.stage != Stage::Stay) {
        return sim::kNoEntity;
    }
    const auto* place = dynamic_cast<const sim::InterestingPlace*>(world.entity(it->second.place));
    const auto* talk =
        place ? dynamic_cast<const sim::PlaceConversation*>(world.entity(place->conversation())) : nullptr;
    const sim::EntityId talker = talk ? talk->talker(world) : sim::kNoEntity;
    return talker != id ? talker : sim::kNoEntity;
}

void NpcPlaces::leave(sim::World& world, NpcActions& actions, sim::EntityId id, Visitor& v, bool stop) {
    if (auto* place = dynamic_cast<sim::InterestingPlace*>(world.entity(v.place))) {
        const bool was_there = place->arrived(id);
        place->release(world, id);
        if (was_there) {
            if (sim::Entity* e = world.entity(id)) {
                e->fire_output(world, "OnInterestingPlaceLeft", v.place);
            }
        }
        v.last = v.place;
    }
    if (stop && v.acting) {
        actions.stop(world, id);
    }
    v.place = sim::kNoEntity;
    v.acting = false;
    v.activity.clear();
    v.mode = sim::TalkMode::None;
    v.walk = {};
}

sim::EntityId NpcPlaces::find_place(sim::World& world, const sim::Entity& npc, const Visitor& v,
                                    std::mt19937& rng) const {
    // BuildCandidateList (0x102db470): the places of the best rating that
    // has any it may use, the one it was last at left out; one of them at
    // random (0x102db590). With none at all, the last one again.
    const std::uint32_t groups = sim::place_groups(npc.value("interesting_place_groups"));
    const formats::Vec3 at = npc.position();
    const auto usable = [&](sim::EntityId id) {
        const auto* p = dynamic_cast<const sim::InterestingPlace*>(world.entity(id));
        return p && types_.find(p->type()) && p->open_to(groups, at) ? p : nullptr;
    };
    for (int rating = 5; rating >= 0; --rating) {
        std::vector<sim::EntityId> found;
        for (sim::EntityId id = 0; id < world.entity_count() && found.size() < 256; ++id) {
            const sim::InterestingPlace* p = id != v.last ? usable(id) : nullptr;
            if (p && p->rating() == rating) {
                found.push_back(id);
            }
        }
        if (!found.empty()) {
            return found[std::uniform_int_distribution<std::size_t>(0, found.size() - 1)(rng)];
        }
    }
    return v.last != sim::kNoEntity && usable(v.last) ? v.last : sim::kNoEntity;
}

void NpcPlaces::start_activity(sim::World& world, NpcActions& actions, sim::EntityId id, Visitor& v,
                               const PlaceType& type, float time, std::mt19937& rng) {
    auto* place = dynamic_cast<sim::InterestingPlace*>(world.entity(v.place));
    sim::Entity* e = world.entity(id);
    if (!place || !e) {
        return;
    }
    // TASK_DO_INTEREST_ACTIVITY's start (0x102a9f40): it has arrived; its
    // time there runs from now; the type's way in first, if it has one.
    place->arrive(world, id);
    e->fire_output(world, "OnInterestingPlaceArrived", v.place);
    v.stay_until = time + uniform(rng, place->min_stay(), place->max_stay());
    v.activity.clear();
    v.acting = false;
    log_.push_back(name_of(*e) + " is at " + name_of(*place) + " (" + type.name + ")");
    if (!type.into.empty()) {
        const std::string into = PlaceType::pick(type.into, rng);
        const auto info = actions.sequence(world, id, into);
        if (info && actions.play(world, id, {into}, time, 1.0f)) {
            v.stage = Stage::Into;
            v.act_until = time + info->duration;
            v.acting = true;
            return;
        }
    }
    v.stage = Stage::Stay;
    v.next_change = time;
    v.act_until = time;
    v.looping = false;
}

void NpcPlaces::update(sim::World& world, NpcActions& actions, float time, float dt, std::mt19937& rng,
                       const std::function<NpcOwner(sim::EntityId)>& owner,
                       const std::function<bool(sim::EntityId)>& in_player_pvs) {
    for (; counted_ < world.entity_count(); ++counted_) {
        if (dynamic_cast<sim::Npc*>(world.entity(static_cast<sim::EntityId>(counted_)))) {
            npcs_.push_back(static_cast<sim::EntityId>(counted_));
        }
    }
    // Animation event 1003 in what an NPC plays (CAI_BaseNPC::HandleAnimEvent,
    // 0x10274e30), its option n from 1 to 8: its scripted_sequence's
    // OnScriptEvent0n if one has it (FireScriptEvent, 0x101a7230: the
    // Gargoyle's entrance, Mercurio's door, the Malkavian sconce); else its
    // hint's OnAnimEventn (0x102d09b0: the werewolf's hints);
    // else its interesting place's OnAnimEventn (0x102db3e0: a zombie's
    // BangGate, event 1, takes a point off the cemetery's gate).
    for (const NpcActions::ScriptEvent& ev : actions.take_script_events()) {
        if (ev.number < 1 || ev.number > 8) {
            continue;
        }
        const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(ev.npc));
        if (npc && npc->script() != sim::kNoEntity) {
            if (sim::Entity* script = world.entity(npc->script()); script && !script->removed()) {
                char output[24];
                std::snprintf(output, sizeof output, "OnScriptEvent%02d", ev.number);
                script->fire_output(world, output, ev.npc);
            }
            continue;
        }
        if (event_hint_) {
            if (auto* hint = dynamic_cast<sim::WerewolfHint*>(world.entity(event_hint_(ev.npc)))) {
                hint->fire_anim_event(world, ev.number, ev.npc);
                continue;
            }
        }
        const auto v = visitors_.find(ev.npc);
        if (v == visitors_.end() || v->second.stage != Stage::Stay) {
            continue;
        }
        if (sim::Entity* place = world.entity(v->second.place); place && !place->removed()) {
            place->fire_output(world, "OnAnimEvent" + std::to_string(ev.number), ev.npc);
        }
    }
    for (const sim::EntityId id : npcs_) {
        sim::Entity* e = world.entity(id);
        const auto it = visitors_.find(id);
        // The classes whose idle is CAI_BaseNPCTroika's (0x102af6eb), the
        // zombies (their own copies of the schedules, SCHED_VZOMBIE_...;
        // docs/scripting/zombies.md#the-gates) and the rats (theirs,
        // SCHED_VSCURRYING_...; docs/scripting/animals.md#interesting-places).
        const bool zombie = e && sim::zombie_class(e->classname());
        const bool rat = e && sim::scurrying_class(e->classname());
        const bool wants = e && !e->removed() && e->number("use_interesting") != 0 &&
                           (disposition_idle_class(e->classname()) || zombie || rat);
        const NavGraph* graph = rat && rat_graph_ ? rat_graph_ : graph_; // A rat goes by the rat hull's.
        if (!wants) {
            // Told to stop (UseInteresting 0), or gone: its place is free.
            // Where it was last is kept, should it go on again.
            if (it != visitors_.end() && it->second.stage != Stage::None) {
                leave(world, actions, id, it->second, true);
                it->second.stage = Stage::None;
                it->second.retry_at = 0;
            }
            continue;
        }
        Visitor& v = it != visitors_.end() ? it->second : visitors_[id];
        const NpcOwner o = owner ? owner(id) : NpcOwner::Idle;
        if (o == NpcOwner::Talking) {
            v.paused = true; // The conversation has it; its place is kept.
            continue;
        }
        if (o != NpcOwner::Idle && o != NpcOwner::Visiting) {
            // Something else has it (a fight, a fright, a script, a
            // patrol): the place is given up, and another picked after.
            if (v.stage != Stage::None) {
                log_.push_back(name_of(*e) + " leaves its place");
                leave(world, actions, id, v, false);
            }
            v.stage = Stage::None;
            v.paused = false;
            v.retry_at = 0;
            continue;
        }
        if (v.paused) {
            // Talked to and let go: on with what it was at.
            v.paused = false;
            v.walk = {};
            v.activity.clear();
            v.acting = false;
            v.next_change = v.act_until = time;
        }
        auto* place = dynamic_cast<sim::InterestingPlace*>(world.entity(v.place));
        const PlaceType* type = place ? types_.find(place->type()) : nullptr;
        if (v.stage != Stage::None && v.stage != Stage::Wait && (!place || place->removed() || !type)) {
            leave(world, actions, id, v, true);
            v.stage = Stage::None;
        }
        if (place && !place->enabled()) {
            // The place switched off (0x102daac0): one on its way gives it
            // up and looks again after a while; one at its activity is
            // done there, by the way out if the type has one.
            if (v.stage == Stage::Walk || v.stage == Stage::Face || v.stage == Stage::Into) {
                log_.push_back(name_of(*e) + " gives up " + name_of(*place) + " (switched off)");
                leave(world, actions, id, v, true);
                v.stage = Stage::None;
                v.retry_at = time + kRetryMin + uniform(rng, 0.0f, kRetryRandom);
            } else if (v.stage == Stage::Stay) {
                v.stay_until = time;
            }
        }
        switch (v.stage) {
        case Stage::None: {
            // TASK_FIND_INTERESTING_PLACE; none to go to: it stands 5 to
            // 10 s and looks again (..._WALK_TO_INTERESTING_PLACE_FAILED).
            if (time < v.retry_at) {
                break;
            }
            const sim::EntityId found = find_place(world, *e, v, rng);
            auto* to = dynamic_cast<sim::InterestingPlace*>(world.entity(found));
            const auto spot = to ? to->reserve(id, uniform(rng, 0.0f, 1.0f), uniform(rng, 0.0f, 1.0f)) : std::nullopt;
            if (!spot && zombie) {
                // A zombie's setup fails to SCHED_VZOMBIE_WANDER instead
                // (TASK_VZOMBIE_WANDER_GET_PATH, 0x103dfd80): towards the
                // node nearest it, a cycle of its walk at a time, until it
                // is there; then it looks for a place again.
                if (!v.wander && graph) {
                    v.wander = graph->nearest_node(world, id, e->position());
                }
                if (v.wander) {
                    const auto there = npc_walk_to(world, actions, graph, *e, v.walk, *v.wander, "ACT_WALK", kReach, time, dt);
                    if (!there || *there) {
                        actions.stop(world, id);
                        v.walk = {};
                        v.retry_at = time + kRetryMin + uniform(rng, 0.0f, kRetryRandom);
                    }
                    v.acting = there && !*there;
                    break;
                }
            }
            if (!spot) {
                v.retry_at = time + kRetryMin + uniform(rng, 0.0f, kRetryRandom);
                break;
            }
            v.wander.reset();
            v.place = found;
            v.spot = *spot;
            v.walk = {};
            v.stage = Stage::Walk;
            log_.push_back(name_of(*e) + " goes to " + name_of(*to) + " (" + std::string(to->type()) + ")");
            break;
        }
        case Stage::Walk: {
            const auto arrived = npc_walk_to(world, actions, graph, *e, v.walk, v.spot, "ACT_WALK", kReach, time, dt);
            if (!arrived) {
                // No way there: it stands, and looks for another. (A rat's
                // walk fails straight back to its setup, with no pause: at
                // its next think, a tenth of a second on, as the schedule
                // runs no faster; every frame, one stranded where no node is
                // in reach, as one of ch_temple_1's starts, searched for ways
                // over and over.)
                log_.push_back(name_of(*e) + " can't reach " + name_of(*place));
                actions.stop(world, id);
                leave(world, actions, id, v, false);
                v.stage = Stage::None;
                v.retry_at = rat ? time + kThink : time + kRetryMin + uniform(rng, 0.0f, kRetryRandom);
                break;
            }
            v.acting = true;
            if (*arrived) {
                actions.stop(world, id);
                if (rat) {
                    // SCHED_VSCURRYING_WALK_TO_INTERESTING_PLACE has no turn
                    // to the place's yaw: its activity at once.
                    start_activity(world, actions, id, v, *type, time, rng);
                } else {
                    v.stage = Stage::Face;
                }
            }
            break;
        }
        case Stage::Face:
            // TASK_FACE_INTEREST: as the place faces, if it says so.
            if (!place->match_orientation() || npc_turn_to(world, *e, place->yaw(), dt)) {
                start_activity(world, actions, id, v, *type, time, rng);
            }
            break;
        case Stage::Into:
            if (time >= v.act_until) {
                v.stage = Stage::Stay;
                v.next_change = time;
                v.activity.clear();
            }
            break;
        case Stage::Stay: {
            if (time >= v.stay_until) {
                // Its time is up (0x102aa492): a type with a way in has a
                // way out, played before it goes.
                if (!type->into.empty()) {
                    const std::string outof = PlaceType::pick(type->outof, rng);
                    const auto info = actions.sequence(world, id, outof);
                    if (info && !own_idle(outof) && actions.play(world, id, {outof}, time)) {
                        v.stage = Stage::Outof;
                        v.act_until = time + info->duration;
                        v.acting = true;
                        break;
                    }
                }
                log_.push_back(name_of(*e) + " is done at " + name_of(*place));
                leave(world, actions, id, v, true);
                v.stage = Stage::Wait;
                break;
            }
            // In a conversation (0x102aa2e9): the talker plays from the
            // type's Talker_Activities and the rest from its
            // Listener_Activities (a type with none: its Activities), at
            // once as the part changes hands; the listeners look at the
            // talker (the viewer's eyes, by listening_to) and, if the
            // conversation says so, turn to them at three quarters of their
            // turning speed.
            const sim::TalkMode mode = place->talk_mode();
            const PlaceType::Activities& list = mode == sim::TalkMode::Talker && !type->talker.empty() ? type->talker
                                                : mode == sim::TalkMode::Listener && !type->listener.empty()
                                                    ? type->listener
                                                    : type->activities;
            if (const auto* talk = dynamic_cast<const sim::PlaceConversation*>(world.entity(place->conversation()))) {
                const sim::Entity* talker = world.entity(talk->talker(world));
                if (talker && talker->id() != id && talk->turn_towards_talker()) {
                    const formats::Vec3 to = talker->position(), at = e->position();
                    if (std::hypot(to[0] - at[0], to[1] - at[1]) > 1.0f) {
                        const float yaw = std::atan2(to[1] - at[1], to[0] - at[0]) * 57.29578f;
                        npc_turn_to(world, *e, yaw, dt * kListenerTurn);
                    }
                }
            }
            // Its activity: picked again as a sequence that does not loop
            // ends, and every 2 to 10 s while one loops (0x102aa210).
            const bool over = mode != v.mode || (!v.activity.empty() && !v.looping ? time >= v.act_until
                                                                                   : time >= v.next_change);
            if (!over) {
                break;
            }
            if (mode != v.mode) {
                log_.push_back(name_of(*e) + (mode == sim::TalkMode::Talker     ? " talks at "
                                              : mode == sim::TalkMode::Listener ? " listens at "
                                                                                : " is done talking at ") +
                               name_of(*place));
            }
            v.mode = mode;
            const std::string activity = PlaceType::pick(list, rng);
            const auto info = own_idle(activity) ? std::nullopt : actions.sequence(world, id, activity);
            v.next_change = time + uniform(rng, kChangeMin, kChangeMax);
            if (!info) {
                // Its own standing about (or an activity its model lacks).
                if (v.acting) {
                    actions.stop(world, id);
                }
                v.activity.clear();
                v.acting = false;
            } else if (info->looping) {
                if (!formats::iequals(activity, v.activity) || !v.acting) {
                    actions.loop(world, id, activity, time);
                }
                v.activity = activity;
                v.looping = true;
                v.acting = true;
            } else if (actions.play(world, id, {activity}, time, 1.0f, false)) {
                v.activity = activity;
                v.looping = false;
                v.acting = true;
                v.act_until = time + info->duration;
            }
            break;
        }
        case Stage::Outof:
            if (time >= v.act_until) {
                log_.push_back(name_of(*e) + " is done at " + name_of(*place));
                leave(world, actions, id, v, false);
                v.stage = Stage::Wait;
            }
            break;
        case Stage::Wait:
            // TASK_WAIT_PVS: it sets off again once the player could see it
            // (a zombie's schedule has no such wait).
            if (zombie || !in_player_pvs || in_player_pvs(id)) {
                v.stage = Stage::None;
                v.retry_at = 0;
            }
            break;
        }
    }
}

} // namespace openbl::game
