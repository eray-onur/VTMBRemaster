#include "openbl/sim/scripted.hpp"

#include "classes.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <cmath>
#include <utility>

namespace openbl::sim {
namespace {

ScriptedSequence* script_of(World& world, EntityId id) {
    auto* s = dynamic_cast<ScriptedSequence*>(world.entity(id));
    return s && !s->removed() ? s : nullptr;
}

Npc* npc_of(World& world, EntityId id) {
    auto* n = dynamic_cast<Npc*>(world.entity(id));
    return n && !n->removed() ? n : nullptr;
}

bool moving(ScriptState s) {
    return s == ScriptState::WalkToMark || s == ScriptState::RunToMark || s == ScriptState::CustomMoveToMark;
}

} // namespace

bool ScriptedSequence::aiscripted() const {
    return iequals(classname(), "aiscripted_sequence");
}

template <typename Fn> void ScriptedSequence::each_named(World& world, Fn&& fn) {
    if (targetname().empty()) {
        fn(*this);
        return;
    }
    for (const EntityId id : world.find_by_name(targetname())) {
        if (ScriptedSequence* s = script_of(world, id)) {
            fn(*s);
        }
    }
}

void ScriptedSequence::spawn(World& world) {
    Entity::spawn(world);
    if (!targetname().empty() && !has(script_flags::StartOnSpawn)) {
        return;
    }
    searching_ = true;
    set_next_think(world.time() + 1.0);
    if (!targetname().empty()) {
        start_ = world.time() + 1e6; // Held before the action until BeginSequence.
    }
}

void ScriptedSequence::activate(World& world) {
    Entity::activate(world);
    if (const std::string_view name = value("m_iszNextScript"); !name.empty()) {
        for (const EntityId id : world.find_by_name(name)) {
            if (script_of(world, id)) {
                chained_ = id;
                break;
            }
        }
    }
    next_ = chained_;
}

void ScriptedSequence::think(World& world) {
    if (removing_) {
        world.remove(id());
        return;
    }
    if (searching_ && !find_and_possess(world)) {
        // CineThink (0x101a8070): nobody to take; whoever this name's
        // scripts hold is let go, and it looks again in a second.
        cancel(world);
        set_next_think(world.time() + 1.0);
    }
}

bool ScriptedSequence::input(World& world, std::string_view name, std::string_view, EntityId activator, EntityId) {
    const bool begin = iequals(name, "BeginSequence");
    if (begin || iequals(name, "MoveToPosition")) {
        const double after = begin ? 0.05 : 1e6;
        if (Npc* held = npc_of(world, npc_); held && held->script() == id()) {
            // It has its NPC already. In its post-idle, the script waits
            // its own turn again (it starts over, when Repeatable).
            start_ = world.time() + after;
            if (held->script_state() == ScriptState::PostIdle) {
                next_ = id();
            }
            return true;
        }
        if (next_think()) {
            start_ = *next_think() + after; // About to look (or to go): after that.
            return true;
        }
        start_ = world.time() + after;
        activator_ = activator;
        searching_ = true;
        think(world);
        return true;
    }
    if (iequals(name, "CancelSequence")) {
        cancel(world);
        return true;
    }
    if (iequals(name, "Kill") || iequals(name, "KillHierarchy")) {
        release(world); // Then removed, as any entity.
    }
    return false;
}

int ScriptedSequence::can_play(World& world, EntityId npc_id) const {
    const Npc* npc = npc_of(world, npc_id);
    if (!npc) {
        return 0;
    }
    if (npc->script() != kNoEntity && npc->script() != id()) {
        // In a script: this one may wait its turn (CanEnqueueAfter,
        // 0x101a8ac0), unless that script's next is the map's own or has
        // Priority. An aiscripted_sequence does not queue.
        const ScriptedSequence* in = script_of(world, npc->script());
        if (in) {
            if (aiscripted()) {
                return 0;
            }
            if (in->next_ == kNoEntity) {
                return 2;
            }
            const ScriptedSequence* queued = script_of(world, in->next_);
            return in->next_ != in->chained_ && !(queued && queued->has(script_flags::Priority)) ? 2 : 0;
        }
    }
    if (const Character* c = world.character(npc_id); c && dead(*c)) {
        return 0;
    }
    if (aiscripted() || has(script_flags::OverrideState)) {
        return 1;
    }
    return world.npc_busy(npc_id, only_turns()) ? 0 : 1;
}

bool ScriptedSequence::find_and_possess(World& world) {
    const std::string_view target = value("m_iszEntity");
    std::vector<EntityId> candidates;
    if (iequals(target, "!activator")) {
        candidates.push_back(activator_);
    } else if (iequals(target, "!playercontroller")) {
        // The player's controller NPC, taken as any NPC is; without one
        // there is nobody (and the player itself, "!player", is no NPC).
        candidates.push_back(world.player_controller());
    } else if (!target.empty() && target.front() != '!') {
        // By targetname, then by classname (FindEntityGenericWithin).
        candidates = world.find_by_name(target);
        const auto by_class = world.find_by_class(target);
        candidates.insert(candidates.end(), by_class.begin(), by_class.end());
    }
    const float radius = number("m_flRadius");
    const formats::Vec3 at = position();
    EntityId waits = kNoEntity;
    for (const EntityId id : candidates) {
        const Npc* npc = npc_of(world, id);
        if (!npc) {
            continue;
        }
        const formats::Vec3 p = npc->position();
        if (radius > 0 && std::hypot(p[0] - at[0], p[1] - at[1], p[2] - at[2]) > radius) {
            continue;
        }
        const int can = can_play(world, id);
        if (can == 1) {
            possess(world, id);
            return true;
        }
        if (can == 2 && waits == kNoEntity) {
            waits = id;
        }
    }
    if (waits != kNoEntity) {
        possess(world, waits);
        return true;
    }
    return false;
}

void ScriptedSequence::possess(World& world, EntityId npc_id) {
    Npc* npc = npc_of(world, npc_id);
    if (!npc) {
        return;
    }
    searching_ = false;
    if (npc->script() != kNoEntity && npc->script() != id()) {
        if (ScriptedSequence* in = script_of(world, npc->script())) {
            in->next_ = id(); // Its turn comes when that script ends.
            return;
        }
    }
    if (npc_ != npc_id) {
        unhold(world);
    }
    npc_ = npc_id;
    ScriptState state = ScriptState::Wait;
    switch (move_to()) {
    case 1: state = ScriptState::WalkToMark; break;
    case 2: state = ScriptState::RunToMark; break;
    case 3: state = ScriptState::CustomMoveToMark; break;
    case 5: state = ScriptState::FaceMark; break;
    case 4:
        npc->place(world, position(), yaw());
        // The player's controller comes down from a mark over the floor, as
        // from a point_teleport's (the warrens' Tzimisce scene's is 5 up).
        if (npc_id == world.player_controller()) {
            npc->land(world);
        }
        break;
    default: break;
    }
    npc->set_script(kNoEntity, ScriptState::None); // Taken anew, were it this script's already.
    npc->set_script(id(), state);
    // One that cannot be interrupted makes it oblivious as it takes it
    // (PossessEntity, 0x101a916b: m_interruptable, false with spawnflag 32,
    // 0x101a7082), until it lets it go (CineCleanup, 0x1027d1c8).
    if (!interruptible() && !oblivious_) {
        npc->make_oblivious(world, false);
        oblivious_ = true;
    }
    if (moving(state)) {
        delay_start(world, true);
    }
    world.touch();
}

void ScriptedSequence::delay_start(World& world, bool on_its_way) {
    each_named(world, [&](ScriptedSequence& s) {
        if (on_its_way) {
            ++s.delay_;
        } else if (--s.delay_ <= 0) {
            s.delay_ = 0;
            s.start_ = world.time() + 0.05;
        }
    });
}

void ScriptedSequence::arrived(World& world) {
    Npc* npc = npc_of(world, npc_);
    if (!npc || npc->script() != id()) {
        return;
    }
    const bool moved = moving(npc->script_state());
    npc->set_script(id(), ScriptState::Wait);
    if (moved) {
        delay_start(world, false);
    }
}

bool ScriptedSequence::ready(const World& world) const {
    return delay_ <= 0 && world.time() >= start_;
}

void ScriptedSequence::begin_action(World& world) {
    if (Npc* npc = npc_of(world, npc_); npc && npc->script() == id()) {
        npc->set_script(id(), ScriptState::Playing);
        fire_output(world, "OnBeginSequence", npc_);
    }
}

bool ScriptedSequence::action_done(World& world) {
    Npc* npc = npc_of(world, npc_);
    if (!npc || npc->script() != id()) {
        return false;
    }
    fire_output(world, "OnEndSequence", npc_);
    if (!post_idle().empty() && next_ == kNoEntity) {
        npc->set_script(id(), ScriptState::PostIdle);
        return true;
    }
    post_idle_done(world);
    return false;
}

void ScriptedSequence::post_idle_done(World& world) {
    const EntityId npc = npc_, next = next_;
    release(world);
    next_ = chained_; // One that waited its turn has had it.
    if (!has(script_flags::Repeatable)) {
        removing_ = true;
        searching_ = false;
        set_next_think(world.time() + 0.1);
    }
    // PostIdleDone (0x101a8640): the next script takes the same NPC; itself
    // only when Repeatable.
    if (npc != kNoEntity && next != kNoEntity && (next != id() || has(script_flags::Repeatable))) {
        if (ScriptedSequence* s = script_of(world, next)) {
            s->possess(world, npc);
        }
    }
}

void ScriptedSequence::release(World& world) {
    if (Npc* npc = npc_of(world, npc_); npc && npc->script() == id()) {
        npc->set_script(kNoEntity, ScriptState::None);
        world.touch();
    }
    unhold(world);
    npc_ = kNoEntity;
    delay_ = 0;
}

void ScriptedSequence::unhold(World& world) {
    if (std::exchange(oblivious_, false)) {
        if (Npc* npc = npc_of(world, npc_)) {
            npc->make_not_oblivious(world, false);
        }
    }
}

void ScriptedSequence::loaded(World& world) {
    if (oblivious_) {
        if (Npc* npc = npc_of(world, npc_)) {
            npc->make_oblivious(world, false);
        } else {
            oblivious_ = false;
        }
    }
}

void ScriptedSequence::cancel(World& world) {
    each_named(world, [&](ScriptedSequence& s) { s.release(world); });
}

void ScriptedSequence::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    if (npc_ != kNoEntity) {
        formats::add_number(out, "npc", npc_);
    }
    if (next_ != chained_) {
        formats::add_number(out, "next", next_ == kNoEntity ? -1.0 : static_cast<double>(next_));
    }
    if (activator_ != kNoEntity) {
        formats::add_number(out, "activator", activator_);
    }
    if (start_ != 0) {
        formats::add_number(out, "start", start_);
    }
    if (delay_ != 0) {
        formats::add_number(out, "delay", delay_);
    }
    if (searching_) {
        formats::add_value(out, "searching", "1");
    }
    if (removing_) {
        formats::add_value(out, "removing", "1");
    }
    if (oblivious_) {
        formats::add_value(out, "oblivious", "1");
    }
}

void ScriptedSequence::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    const auto id_of = [&](std::string_view key, EntityId fallback) {
        const double n = formats::number_of(in, key, -2.0);
        return n == -2.0 ? fallback : n < 0 ? kNoEntity : static_cast<EntityId>(n);
    };
    npc_ = id_of("npc", kNoEntity);
    next_ = id_of("next", chained_);
    activator_ = id_of("activator", kNoEntity);
    start_ = formats::number_of(in, "start", 0.0);
    delay_ = static_cast<int>(formats::number_of(in, "delay", 0.0));
    searching_ = formats::value_of(in, "searching") == "1";
    removing_ = formats::value_of(in, "removing") == "1";
    oblivious_ = formats::value_of(in, "oblivious") == "1"; // Its NPC made so again in loaded().
}

// aiscripted_schedule (vampire.dll's CAI_ScriptedSchedule, vtable
// 0x10478854; docs/scripting/scripted_sequences.md#aiscripted_schedule):
// StartSchedule (0x101a9b30) looks for its NPC at once and every second
// until it finds one (0x101a8070): m_iszEntity, a targetname (then a
// classname) within m_flRadius of it (0: anywhere), alive. Found, it gives
// the NPC its order (0x101a98c0): the goal (goalent; !player the player)
// first, nothing at all without one ("... can't find goal entity"); then
// the state (forcestate) and the schedule, which the game carries out.
class AiScriptedSchedule final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "StartSchedule")) {
            set_next_think(world.time());
            return true;
        }
        return Entity::input(world, name, parameter, activator, caller);
    }
    void think(World& world) override {
        const EntityId npc = find(world);
        if (npc == kNoEntity) {
            set_next_think(world.time() + 1.0);
            return;
        }
        set_next_think(std::nullopt);
        const std::string_view goal_name = value("goalent");
        EntityId goal = kNoEntity;
        if (iequals(goal_name, "!player")) {
            goal = world.player() ? world.player()->id() : kNoEntity;
        } else if (!goal_name.empty()) {
            const auto found = world.find_by_name(goal_name);
            goal = found.empty() ? kNoEntity : found.front();
        }
        if (goal == kNoEntity) {
            return;
        }
        world.request_schedule({npc, goal, id(), static_cast<int>(number("schedule")), static_cast<int>(number("forcestate"))});
    }

private:
    EntityId find(World& world) const {
        const std::string_view target = value("m_iszEntity");
        if (target.empty() || target.front() == '!') {
            return kNoEntity;
        }
        std::vector<EntityId> candidates = world.find_by_name(target);
        const auto by_class = world.find_by_class(target);
        candidates.insert(candidates.end(), by_class.begin(), by_class.end());
        const float radius = number("m_flRadius");
        const formats::Vec3 at = position();
        for (const EntityId id : candidates) {
            const Npc* npc = npc_of(world, id);
            const Character* c = world.character(id);
            if (!npc || npc->removed() || npc->hidden() || (c && dead(*c))) {
                continue;
            }
            const formats::Vec3 p = npc->position();
            if (radius > 0 && std::hypot(p[0] - at[0], p[1] - at[1], p[2] - at[2]) > radius) {
                continue;
            }
            return id;
        }
        return kNoEntity;
    }
};

void add_scripted_classes(EntityClasses& classes) {
    classes["aiscripted_schedule"] = make<AiScriptedSchedule>();
    classes["scripted_sequence"] = make<ScriptedSequence>();
    classes["aiscripted_sequence"] = make<ScriptedSequence>();
}

} // namespace openbl::sim
