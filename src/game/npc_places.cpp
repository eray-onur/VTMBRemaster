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
#include <utility>

namespace openbl::game {
namespace {

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? e.classname() : e.targetname();
}

float uniform(std::mt19937& rng, float lo, float hi) {
    return lo + (hi - lo) * std::uniform_real_distribution<float>(0.0f, 1.0f)(rng);
}

// Andrei's creations: about the map's places as anyone, but with no stances
// of a disposition, no floats and no followers' ways (disposition_idle_class).
bool tzimisce_creation(std::string_view classname) {
    return sim::tzimisce_runner_class(classname) || sim::tzimisce_creation_class(classname) ||
           sim::tzimisce_headclaw_class(classname);
}

// An activity that is the NPC's own standing about: nothing of the place's
// to play.
bool own_idle(std::string_view activity) {
    return activity.empty() || formats::iequals(activity, "ACT_IDLE") || formats::iequals(activity, "ACT_DISPOSITION");
}

} // namespace

std::string PlaceType::pick(const Activities& list, std::mt19937& rng, std::string_view leftover) {
    float left = uniform(rng, 0.0f, 99.99f);
    for (const auto& [activity, frequency] : list) {
        left -= frequency;
        if (left < 0.0f) {
            return activity;
        }
    }
    return std::string(leftover);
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
            // 0x102dcf70: at most eight ("has too many activities. Ignoring the
            // rest."), then each times 100 over their sum (0x102dd021): the
            // file's numbers are weights.
            const auto list = [&](std::string_view section, PlaceType::Activities& into) {
                constexpr std::size_t kMost = 8;
                float sum = 0.0f;
                if (const formats::KvNode* block = node.find(section)) {
                    for (const formats::KvNode& a : block->children) {
                        if (!a.is_block && into.size() < kMost) {
                            into.emplace_back(a.key, static_cast<float>(std::atof(a.value.c_str())));
                            sum += into.back().second;
                        }
                    }
                }
                if (sum > 0.0f) {
                    for (auto& [activity, frequency] : into) {
                        frequency *= 100.0f / sum;
                    }
                }
            };
            list("Into_Activities", type.into);
            list("Activities", type.activities);
            list("Outof_Activities", type.outof);
            list("Death_Activities", type.death);
            list("Talker_Activities", type.talker);
            list("Listener_Activities", type.listener);
            type.instant_death = !type.into.empty();
            if (const formats::KvNode* flags = node.find("Flags")) {
                if (const formats::KvNode* f = flags->find("InstantDeathPreference")) {
                    type.instant_death = std::atoi(f->value.c_str()) != 0;
                }
            }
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

bool npc_weapon_away(const NpcWeaponFacts& f) {
    // 0x102ae310: an enemy (vt+0x29c) has it out; else its place's
    // holster_weapon (+0x62ec's +0x571), or its patrol stop place's
    // (+0x6300's), puts it away; else m_NPCState: idle (1), script (4),
    // dialog (12) or oblivious (13) put it away unless it hates its closest
    // player (IRelationType 1, D_HT) or has none; any other has it out.
    if (f.enemy) {
        return false;
    }
    if (f.place_holsters) {
        return true;
    }
    using S = sim::NpcState;
    const bool calm = f.state == S::Idle || f.state == S::Script || f.state == S::Dialog || f.state == S::Oblivious;
    return calm && f.player_known && !f.hates_player;
}

void NpcPlaces::reset(const NavGraph* graph, const NavGraph* rat_graph) {
    graph_ = graph;
    rat_graph_ = rat_graph;
    npcs_.clear();
    counted_ = 0;
    crosswalks_.clear();
    crosswalks_known_ = false;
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

bool NpcPlaces::stop_at(sim::World& world, sim::EntityId npc, sim::EntityId place, float yaw) {
    const auto* p = dynamic_cast<const sim::InterestingPlace*>(world.entity(place));
    const sim::Entity* e = world.entity(npc);
    if (!p || p->removed() || !types_.find(p->type()) || !e) {
        return false;
    }
    Visitor& v = visitors_[npc];
    // A place it had chosen (it should have given it up as the patrol took
    // it) is given up now.
    if (v.place != sim::kNoEntity && !v.patrol) {
        if (auto* had = dynamic_cast<sim::InterestingPlace*>(world.entity(v.place))) {
            had->release(world, npc);
        }
    }
    v.stage = Stage::Face;
    v.place = place;
    v.patrol = true;
    v.stopped = false;
    v.stop_yaw = yaw;
    v.spot = e->position();
    v.walk = {};
    v.paused = false;
    v.acting = false;
    v.activity.clear();
    v.mode = sim::TalkMode::None;
    log_.push_back(name_of(*e) + " stops at " + name_of(*p) + " (" + std::string(p->type()) + ")");
    return true;
}

bool NpcPlaces::stopping(sim::EntityId id) const {
    const auto it = visitors_.find(id);
    return it != visitors_.end() && it->second.patrol && it->second.stage != Stage::None;
}

bool NpcPlaces::holster_place(const sim::World& world, sim::EntityId id) const {
    const auto it = visitors_.find(id);
    if (it == visitors_.end()) {
        return false;
    }
    const Visitor& v = it->second;
    if (v.holstered) {
        return true; // Come to it (TASK_FACE_INTEREST's start).
    }
    // A patrol's stop (+0x6300): looked at as its state changes, not as it
    // stops (no UpdateWeaponHolster there).
    const auto* place = dynamic_cast<const sim::InterestingPlace*>(world.entity(v.place));
    return v.patrol && v.stage != Stage::None && place && place->holster_weapon();
}

namespace {

// What NPC `id` plays now, by its number; 0: nothing.
std::uint32_t played(const NpcActions& actions, sim::EntityId id) {
    const NpcActions::Playing* p = actions.playing(id);
    return p ? p->number : 0;
}

} // namespace

void NpcPlaces::leave(sim::World& world, NpcActions& actions, sim::EntityId id, Visitor& v, bool stop) {
    if (v.holstered) {
        // Gone from the place: its weapon out again (UpdateWeaponHolster
        // as it leaves, 0x102b5554).
        v.holstered = false;
        if (holster_) {
            holster_(id, false);
        }
    }
    if (v.patrol) {
        // A patrol's stop (TASK_DO_PATROL_INTEREST_ACTIVITY's end, 0x102abab5):
        // OnInterestingPlaceLeft and the place's OnNPCLeft, uncounted. Where
        // it last chose to go is not touched.
        auto* place = dynamic_cast<sim::InterestingPlace*>(world.entity(v.place));
        if (place && v.stopped) {
            if (sim::Entity* e = world.entity(id)) {
                e->fire_output(world, "OnInterestingPlaceLeft", v.place);
            }
            place->pass_by(world, id, false);
        }
        if (stop && v.acting) {
            actions.stop(world, id);
        }
        v.place = sim::kNoEntity;
        v.patrol = v.stopped = false;
        v.acting = false;
        v.activity.clear();
        v.mode = sim::TalkMode::None;
        v.walk = {};
        v.stage = Stage::None;
        return;
    }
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

// *OpenBL's:* whether a gate still whole (a prop_destructable) bars the way
// from `npc` to a place. hw_cemetery_1's zombies may pick the place beyond
// the north gate while it stands, as the original's: here half of them did,
// and shuffled along the gate looking for another way for up to a minute
// before they picked the gate itself (the owner's report).
bool NpcPlaces::shut_off(const sim::World& world, const sim::Entity& npc, const sim::InterestingPlace& place) const {
    if (world.find_by_class("prop_destructable").empty()) {
        return false;
    }
    const sim::NpcHull hull = sim::npc_hull(npc);
    const formats::Vec3 mins{hull.mins[0], hull.mins[1], hull.mins[2] + 18.0f};
    const auto barred = [&](const formats::Vec3& a, const formats::Vec3& b) {
        const sim::Trace t = world.trace(a, b, mins, hull.maxs, sim::contents::Solid, npc.id());
        const sim::Entity* hit = t.entity > 0 ? world.entity(static_cast<sim::EntityId>(t.entity)) : nullptr;
        return hit && hit->classname() == "prop_destructable";
    };
    formats::Vec3 from = npc.position();
    const formats::Vec3 goal = place.position();
    if (graph_) {
        for (const formats::Vec3& node : graph_->path(world, npc.id(), from, goal)) {
            if (barred(from, node)) {
                return true;
            }
            from = node;
        }
    }
    return barred(from, goal);
}

sim::EntityId NpcPlaces::find_place(sim::World& world, const sim::Entity& npc, const Visitor& v,
                                    std::mt19937& rng) const {
    // BuildCandidateList (0x102db470): the places of the best rating that
    // has any it may use, the one it was last at left out; one of them at
    // random (0x102db590). With none at all, the last one again.
    const std::uint32_t groups = sim::place_groups(npc.value("interesting_place_groups"));
    const formats::Vec3 at = npc.position();
    const bool zombie = sim::zombie_class(npc.classname());
    const auto usable = [&](sim::EntityId id) {
        const auto* p = dynamic_cast<const sim::InterestingPlace*>(world.entity(id));
        return p && types_.find(p->type()) && p->open_to(groups, at) && !(zombie && shut_off(world, npc, *p)) ? p
                                                                                                             : nullptr;
    };
    // *OpenBL's:* a place for one that someone else stands on is left out
    // while another of its rating is to be had. The original counts a
    // place free from the moment its visitor's time is up, and that one
    // stands on it until the player could see it go (TASK_WAIT_PVS): one
    // sent there meanwhile walks up to it and finds no way. (The player
    // counts too.)
    const auto stood_on = [&](const sim::InterestingPlace& p) {
        return p.capacity() == 1 && npc_standing_at(world, npc, p.position()) != nullptr;
    };
    for (int rating = 5; rating >= 0; --rating) {
        std::vector<sim::EntityId> found, free;
        for (sim::EntityId id = 0; id < world.entity_count() && found.size() < 256; ++id) {
            const sim::InterestingPlace* p = id != v.last ? usable(id) : nullptr;
            if (p && p->rating() == rating) {
                found.push_back(id);
                if (!stood_on(*p)) {
                    free.push_back(id);
                }
            }
        }
        if (!found.empty()) {
            const std::vector<sim::EntityId>& of = free.empty() ? found : free;
            return of[std::uniform_int_distribution<std::size_t>(0, of.size() - 1)(rng)];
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
    // time there runs from now; the type's way in first, if it has one. A
    // patrol's stop (TASK_DO_PATROL_INTEREST_ACTIVITY, the same start) takes
    // no slot.
    if (v.patrol) {
        place->pass_by(world, id, true);
        v.stopped = true;
    } else {
        place->arrive(world, id);
    }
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
            v.played = played(actions, id);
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
                       const std::function<bool(sim::EntityId)>& in_player_pvs,
                       const std::function<bool(sim::EntityId)>& may_show) {
    for (; counted_ < world.entity_count(); ++counted_) {
        if (dynamic_cast<sim::Npc*>(world.entity(static_cast<sim::EntityId>(counted_)))) {
            npcs_.push_back(static_cast<sim::EntityId>(counted_));
        }
    }
    if (!crosswalks_known_) {
        crosswalks_known_ = true;
        crosswalks_ = world.find_by_class("info_node_crosswalk");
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
        // SCHED_VSCURRYING_...; docs/scripting/animals.md#interesting-places),
        // and the dogs (theirs, SCHED_VDOG_...; docs/scripting/animals.md#the-dog).
        // The three Tzimisce creations' SelectSchedule (0x103bb7c0, 0x103c1610,
        // 0x103c3310) leaves their idle to the troika's as well.
        const bool zombie = e && sim::zombie_class(e->classname());
        const bool rat = e && sim::scurrying_class(e->classname());
        // (A patrol's stop, whatever its use_interesting.)
        const bool on_stop = it != visitors_.end() && it->second.patrol && it->second.stage != Stage::None;
        // (The dead go nowhere, whoever else is asked.)
        const sim::Character* alive = e ? world.character(id) : nullptr;
        const bool wants = e && !e->removed() && !(alive && sim::dead(*alive)) &&
                           (on_stop || (e->number("use_interesting") != 0 &&
                                         (disposition_idle_class(e->classname()) || tzimisce_creation(e->classname()) ||
                                          zombie || rat || sim::dog(*e))));
        // Whether a blow would be its death there, as it stands once this
        // update is done with it.
        struct ArmAfter {
            NpcPlaces& self;
            sim::World& world;
            sim::EntityId id;
            ~ArmAfter() { self.arm_death(world, id); }
        } arm_after{*this, world, id};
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
        auto* npc = dynamic_cast<sim::Npc*>(e);
        // Its death at a place (SCHED_TROIKA_DO_INTERESTING_PLACE_DEATH: no
        // interrupts, so before whatever else would have it).
        if (v.stage == Stage::Dying) {
            const sim::Character* c = world.character(id);
            if (!c || sim::dead(*c)) {
                leave(world, actions, id, v, false); // Killed outright meanwhile.
                v.stage = Stage::None;
            } else if (time >= v.act_until) {
                // TASK_DIE_IMMEDIATE (0x102abc76): CBaseCombatCharacter::Die.
                const sim::EntityId killer = v.killer;
                log_.push_back(name_of(*e) + " dies at " + name_of(*world.entity(v.place)));
                leave(world, actions, id, v, false);
                v.stage = Stage::None;
                world.kill_npc(id, killer);
            }
            continue;
        }
        if (npc && npc->place_death_struck()) {
            auto* at = dynamic_cast<sim::InterestingPlace*>(world.entity(v.place));
            const PlaceType* t = at ? types_.find(at->type()) : nullptr;
            const sim::EntityId killer = *npc->place_death_struck();
            npc->clear_place_death();
            if (!v.patrol && t && t->instant_death &&
                (v.stage == Stage::Into || v.stage == Stage::Stay || v.stage == Stage::Outof)) {
                // OnTakeDamage_Alive (0x102beeb2): one of the type's
                // Death_Activities, played to its end, then death; none
                // (a type with no list, or the pick's leftover, which is
                // empty here, 0x102dd4b2) or one the model lacks, death at
                // once.
                const std::string activity = PlaceType::pick(t->death, rng, "");
                const auto info = activity.empty() ? std::nullopt : actions.sequence(world, id, activity);
                if (info && actions.play(world, id, {activity}, time, 1.0f)) {
                    log_.push_back(name_of(*e) + " is struck at " + name_of(*at) + " (" + activity + ")");
                    v.stage = Stage::Dying;
                    v.killer = killer;
                    v.act_until = time + info->duration;
                    v.acting = true;
                    v.played = played(actions, id);
                } else {
                    log_.push_back("Can not find interest death activity '" + activity +
                                   "' in the activity list.  Dying immediately.");
                    log_.push_back(name_of(*e) + " dies at " + name_of(*at) + " at once");
                    leave(world, actions, id, v, true);
                    v.stage = Stage::None;
                    world.kill_npc(id, killer);
                }
                continue;
            }
        }
        const NpcOwner o = owner ? owner(id) : NpcOwner::Idle;
        if (o == NpcOwner::Talking) {
            v.paused = true; // The conversation has it; its place is kept.
            continue;
        }
        if (o != NpcOwner::Idle && o != NpcOwner::Visiting && !(v.patrol && o == NpcOwner::Patrolling)) {
            // Something else has it (a fight, a fright, a script, a
            // patrol): the place is given up, and another picked after.
            if (v.stage != Stage::None) {
                log_.push_back(name_of(*e) + " leaves its place");
                // What it played there once and held ends with it, or it
                // would stand in it for good (the drink's way in, a fight
                // waiting for it to be over). What something else has begun
                // meanwhile is not touched.
                if (v.acting && actions.reacting(id) && played(actions, id) == v.played) {
                    actions.stop(world, id);
                }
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
        if (place && !place->enabled() && !v.patrol) {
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
            v.owed = 0;
            v.stage = Stage::Walk;
            log_.push_back(name_of(*e) + " goes to " + name_of(*to) + " (" + std::string(to->type()) + ")");
            break;
        }
        case Stage::Walk: {
            // Its goal is the original's type 8 (TASK_GET_PATH_TO_INTERESTING_PLACE, 0x102a1fc3),
            // the one whose ways stop at crossings (0x102a0bc0).
            // (Where nothing shows it, a think's walk at a time.)
            if (may_show && v.owed + dt < kThink && !may_show(id)) {
                v.owed += dt;
                break;
            }
            const float since = std::exchange(v.owed, 0.0f) + dt;
            const bool waited = v.walk.waiting;
            v.walk.crosswalks = rat || crosswalks_.empty() ? nullptr : &crosswalks_;
            // Held up on its way (someone at a place in a narrow part of
            // it), it gets on all the same: by another way, or through them.
            v.walk.reroute = !rat;
            // Its goal's tolerance is AI_NavGoal_t's default (-1, 0x1049a1ac),
            // which SetGoal (0x102ecdf0) makes its hull's width.
            const sim::NpcHull hull = sim::npc_hull(*e);
            v.walk.stops_short = hull.maxs[0] - hull.mins[0];
            const int rerouted = v.walk.reroutes, through = v.walk.throughs;
            const auto arrived = npc_walk_to(world, actions, graph, *e, v.walk, v.spot, "ACT_WALK", kReach, time, since);
            if (v.walk.waiting != waited) {
                log_.push_back(name_of(*e) + (waited ? " crosses" : " waits at a crossing"));
            }
            if (v.walk.reroutes != rerouted) {
                log_.push_back(name_of(*e) + " goes another way to " + name_of(*place));
            }
            if (v.walk.throughs != through) {
                const sim::Entity* by = world.entity(v.walk.pass.through);
                log_.push_back(name_of(*e) + " goes through " + (by ? name_of(*by) : std::string("someone")) + " to " +
                               name_of(*place));
            }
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
            v.played = played(actions, id);
            if (*arrived) {
                actions.stop(world, id);
                if (rat) {
                    // SCHED_VSCURRYING_WALK_TO_INTERESTING_PLACE has no turn
                    // to the place's yaw: its activity at once.
                    start_activity(world, actions, id, v, *type, time, rng);
                } else {
                    v.stage = Stage::Face;
                    // TASK_FACE_INTEREST's start (0x102a634a): its weapon
                    // put away at a place that says so (UpdateWeaponHolster,
                    // 0x102ae310).
                    if (place->holster_weapon() && holster_ && !v.holstered) {
                        v.holstered = true; // (Before the call: holster_place says so.)
                        holster_(id, true);
                    }
                }
            }
            break;
        }
        case Stage::Face:
            // TASK_FACE_INTEREST: as the place faces, if it says so. A
            // patrol's stop (TASK_FACE_PATROL_INTEREST, 0x102a63bd) faces as
            // its patrol point does (0x102d12e0), not the place.
            if (!place->match_orientation() ||
                npc_turn_to(world, *e, v.patrol ? v.stop_yaw : place->yaw(), dt)) {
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
                        v.played = played(actions, id);
                        break;
                    }
                }
                log_.push_back(name_of(*e) + " is done at " + name_of(*place));
                // (A patrol's stop goes on with its patrol: TASK_NEXT_PATROL_POINT,
                // no wait for the player's view.)
                const bool patrol = v.patrol;
                leave(world, actions, id, v, true);
                v.stage = patrol ? Stage::None : Stage::Wait;
                break;
            }
            // In a conversation (0x102aa2e9): the talker plays from the
            // type's Talker_Activities and the rest from its
            // Listener_Activities (a type with none: its Activities), at
            // once as the part changes hands; the listeners look at the
            // talker (the viewer's eyes, by listening_to) and, if the
            // conversation says so, turn to them at three quarters of their
            // turning speed.
            // (A patrol's stop is no part of the place's conversation: it
            // has no slot there.)
            const sim::TalkMode mode = v.patrol ? sim::TalkMode::None : place->talk_mode();
            const PlaceType::Activities& list = mode == sim::TalkMode::Talker && !type->talker.empty() ? type->talker
                                                : mode == sim::TalkMode::Listener && !type->listener.empty()
                                                    ? type->listener
                                                    : type->activities;
            if (const auto* talk = v.patrol ? nullptr
                                            : dynamic_cast<const sim::PlaceConversation*>(world.entity(place->conversation()))) {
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
                v.played = played(actions, id);
            } else if (actions.play(world, id, {activity}, time, 1.0f, false)) {
                v.activity = activity;
                v.looping = false;
                v.acting = true;
                v.played = played(actions, id);
                v.act_until = time + info->duration;
            }
            break;
        }
        case Stage::Outof:
            if (time >= v.act_until) {
                log_.push_back(name_of(*e) + " is done at " + name_of(*place));
                const bool patrol = v.patrol;
                leave(world, actions, id, v, false);
                v.stage = patrol ? Stage::None : Stage::Wait;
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

void NpcPlaces::arm_death(sim::World& world, sim::EntityId id) {
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    if (!npc) {
        return;
    }
    // The original's test is m_hInterestingPlace (0x62ec), held from its
    // pick to its leaving and none at a patrol's stop. *OpenBL's:* only
    // once it is there (its way in, its stay, its way out): not on its way,
    // where a booth's spring to its feet would be played in the aisle.
    const auto it = visitors_.find(id);
    bool armed = false;
    if (it != visitors_.end() && !it->second.patrol &&
        (it->second.stage == Stage::Into || it->second.stage == Stage::Stay || it->second.stage == Stage::Outof)) {
        const auto* place = dynamic_cast<const sim::InterestingPlace*>(world.entity(it->second.place));
        const PlaceType* type = place ? types_.find(place->type()) : nullptr;
        armed = type && type->instant_death;
    }
    if (armed) {
        npc->set_place_death(true);
    } else if (npc->place_death()) {
        npc->clear_place_death();
    }
}

} // namespace openbl::game
