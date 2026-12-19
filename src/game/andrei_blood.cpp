#include "openbl/game/andrei_blood.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr std::string_view kSounds = "character/boss/andrei/";

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Turns `e` toward `yaw` at `rate` degrees a second; true once it faces it.
bool turn(sim::World& world, sim::Entity& e, float yaw, float rate, float dt) {
    const float off = std::remainder(yaw - e.yaw(), 360.0f);
    const float step = std::clamp(off, -rate * dt, rate * dt);
    if (step != 0.0f) {
        e.face(world, e.yaw() + step);
    }
    return std::abs(off - step) < 1.0f;
}

const char* sched_name(AndreiBlood::Sched s) {
    switch (s) {
    case AndreiBlood::Sched::None:
        return "none";
    case AndreiBlood::Sched::Idle:
        return "IDLE_DISPOSITION";
    case AndreiBlood::Sched::WaitForActivation:
        return "WAIT_FOR_ACTIVATION";
    case AndreiBlood::Sched::WaitToTeleport:
        return "WAIT_TO_TELEPORT";
    case AndreiBlood::Sched::Teleport:
        return "TELEPORT";
    case AndreiBlood::Sched::Summon:
        return "SUMMON_HEADRUNNER";
    case AndreiBlood::Sched::Death:
        return "DEATH";
    }
    return "?";
}

} // namespace

void AndreiBlood::reset() {
    looked_ = false;
    bloods_.clear();
    nodes_.clear();
    effects_.clear();
    log_.clear();
}

void AndreiBlood::find(sim::World& world, std::mt19937& rng) {
    looked_ = true;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed()) {
            continue;
        }
        if (sim::andrei_blood_class(e->classname())) {
            Blood b;
            b.id = id;
            // Spawn (0x1035cc20): m_iHitMax RandomInt(2, 4), once.
            b.hit_max = std::uniform_int_distribution<int>(kHitsLeast, kHitsMost)(rng);
            bloods_.push_back(b);
            continue;
        }
        // His nodes: info_node_bach_teleport_1 and _2 (hint types 17000,
        // 17001), alike to him.
        const std::string_view type = e->value("hinttype");
        if (type == "17000" || type == "17001") {
            nodes_.push_back(e->origin());
        }
    }
}

bool AndreiBlood::busy(sim::EntityId id) const {
    return std::any_of(bloods_.begin(), bloods_.end(), [&](const Blood& b) { return b.id == id; });
}

bool AndreiBlood::fighting(const sim::World& world, sim::EntityId id) {
    const sim::Npc* npc = dynamic_cast<const sim::Npc*>(world.entity(id));
    return npc && sim::andrei_blood_class(npc->classname()) && npc->blood_boss().activated;
}

AndreiBlood::Sched AndreiBlood::schedule(sim::EntityId id) const {
    for (const Blood& b : bloods_) {
        if (b.id == id) {
            return b.sched;
        }
    }
    return Sched::None;
}

std::optional<std::size_t> AndreiBlood::teleport_node(const std::vector<formats::Vec3>& nodes,
                                                      const formats::Vec3& player, const formats::Vec3& self,
                                                      const formats::Vec3& last, bool farthest) {
    std::optional<std::size_t> best;
    float best_d = farthest ? 0.0f : std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const float d = distance(player, nodes[i]);
        // PositionClearForTeleport (0x1035e030): away from him, and from
        // the node he last came back at, with no trace or room asked for.
        if (d < kNodeClear || distance(self, nodes[i]) < kNodeClear ||
            distance(last, nodes[i]) < kNodeClear) {
            continue;
        }
        if (farthest ? d > best_d : d < best_d) {
            best = i;
            best_d = d;
        }
    }
    return best;
}

void AndreiBlood::say(const sim::World& world, const Blood& b, std::string_view what) {
    const sim::Entity* e = world.entity(b.id);
    const std::string name =
        e && !e->targetname().empty() ? std::string(e->targetname()) : std::string("Andrei");
    log_.push_back(name + " " + std::string(what));
}

void AndreiBlood::voice(sim::World& world, const Blood& b, std::string_view file) {
    // StartTask's sounds: on his voice channel (CHAN_VOICE), volume 1,
    // attenuation 0.8 (75 dB), pitch 100.
    sim::Sound s;
    s.path = std::string(kSounds) + std::string(file);
    s.source = b.id;
    s.soundlevel = 75;
    world.say(b.id, std::move(s));
}

void AndreiBlood::hide(sim::World& world, Blood& b, bool hidden) {
    if (b.shown == !hidden) {
        return;
    }
    b.shown = !hidden;
    if (!hidden) {
        world.fire_input(b.id, "ScriptUnhide", "", b.id, b.id);
    } else if (sim::Entity* e = world.entity(b.id)) {
        e->show(world, false, false); // Not ScriptHidden: map inputs still reach it.
    }
}

AndreiBlood::Sched AndreiBlood::select(sim::World& world, const Blood& b) const {
    // SelectSchedule (0x1035d010).
    const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(b.id));
    if (!npc || !npc->blood_boss().activated) {
        return Sched::WaitForActivation;
    }
    if (npc->blood_boss().dying) {
        return Sched::Death;
    }
    if (!b.force_teleport && npc->blood_boss().hits < b.hit_max) {
        return sim::fleshpile_runners(world) < kRunnersMost ? Sched::Summon : Sched::WaitToTeleport;
    }
    return Sched::Teleport;
}

void AndreiBlood::begin(sim::World& world, NpcActions& actions, Blood& b, Sched s, float time) {
    b.sched = s;
    b.step = 0;
    b.started = time;
    say(world, b, std::string("starts ") + sched_name(s));
    // TASK_STOP_MOVING; the idle stands in while he turns.
    if (s != Sched::Idle) {
        actions.loop(world, b.id, "ACT_IDLE", time);
    }
}

void AndreiBlood::update(sim::World& world, NpcActions& actions, const sim::Player& player, float time,
                         float dt, std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken,
                         const std::function<bool(sim::EntityId)>& in_pvs) {
    if (!looked_) {
        find(world, rng);
    }
    for (auto it = bloods_.begin(); it != bloods_.end();) {
        sim::Entity* e = world.entity(it->id);
        auto* npc = dynamic_cast<sim::Npc*>(e);
        if (!npc || e->removed()) {
            it = bloods_.erase(it);
            continue;
        }
        Blood& b = *it;
        sim::Npc::BloodBoss& boss = npc->blood_boss();
        // RunAI (0x1035e980): before his fight he is kept neutral to the
        // player (AddClassRelationship: D_NU, priority 10).
        if (!boss.activated && !npc->value("player_reaction").starts_with("D_NU")) {
            npc->set_value("player_reaction", "D_NU 10");
        }
        const bool waiting =
            b.sched == Sched::None || b.sched == Sched::Idle || b.sched == Sched::WaitForActivation;
        if (waiting && taken && taken(b.id)) {
            ++it; // His conversation, or a power holding him.
            continue;
        }
        if (boss.activated && waiting) {
            // InputTriggerCombat: SetSchedule(SCHED_VANDREIBLOOD_WAIT_TO_TELEPORT).
            begin(world, actions, b, Sched::WaitToTeleport, time);
        } else if (b.sched == Sched::None) {
            // Activate (0x1035dc30): SCHED_TROIKA_IDLE_DISPOSITION.
            begin(world, actions, b, Sched::Idle, time);
        }
        if (b.sched == Sched::Idle && in_pvs && in_pvs(b.id)) {
            begin(world, actions, b, select(world, b), time); // TASK_WAIT_PVS done.
        }
        if (!run(world, actions, b, player, time, dt, rng)) {
            if (world.entity(b.id) == nullptr || world.entity(b.id)->removed()) {
                it = bloods_.erase(it);
                continue;
            }
            begin(world, actions, b, select(world, b), time);
        }
        ++it;
    }
}

bool AndreiBlood::run(sim::World& world, NpcActions& actions, Blood& b, const sim::Player& player, float time,
                      float dt, std::mt19937& rng) {
    sim::Entity& e = *world.entity(b.id);
    auto& npc = dynamic_cast<sim::Npc&>(e);
    sim::Npc::BloodBoss& boss = npc.blood_boss();
    const formats::Vec3 at = e.position(), feet = player.feet();
    const float to_player = yaw_to(at, feet);
    // An animation's seconds by its activity, as the model has it.
    const auto play = [&](const char* activity, float fallback) {
        actions.play(world, b.id, {activity}, time, std::nullopt, false);
        const auto seq = actions.sequence(world, b.id, activity);
        b.length = seq ? seq->duration : fallback;
        b.started = time;
    };
    const auto emitter = [&](const char* name, const char* bone, bool summon) {
        effects_.push_back({b.id, name, bone, summon});
    };
    switch (b.sched) {
    case Sched::None:
    case Sched::Idle:
        return true; // TASK_WAIT_PVS (update).
    case Sched::WaitForActivation:
        // TASK_FACE_PLAYER, ACT_IDLE, then WAIT_FOREVER's FacePlayerAdvance.
        if (turn(world, e, to_player, b.step == 0 ? kFaceTurn : kTrackTurn, dt)) {
            b.step = 1;
        }
        return true;
    case Sched::WaitToTeleport:
        if (b.step == 0) {
            if (turn(world, e, to_player, kFaceTurn, dt)) {
                actions.loop(world, b.id, "ACT_IDLE", time);
                b.wait_start = time; // WAIT_BEFORE_TELEPORT.
                b.step = 1;
            }
            return true;
        }
        // Until forced, the blows he may take, or 5 s (no turning meanwhile);
        // then TASK_SET_SCHEDULE: the teleport, not a new choice.
        if (b.force_teleport || boss.hits >= b.hit_max || time - b.wait_start >= kWait) {
            begin(world, actions, b, Sched::Teleport, time);
        }
        return true;
    case Sched::Summon:
        if (b.step == 0) {
            if (!turn(world, e, to_player, kFaceTurn, dt)) {
                return true;
            }
            // TASK_VANDREIBLOOD_SUMMON_HEADRUNNER (0x1035d547): its sound, his
            // ACT_ANDREI_SUMMON, the emitter in his right hand, and one
            // runner from the pile nearest him, at once.
            voice(world, b, "summon.wav");
            play("ACT_ANDREI_SUMMON", 3.0f);
            emitter("Andrei_Summon-Emitter", "Bip01 R Hand", true);
            const sim::EntityId runner = sim::summon_from_fleshpile(world, at);
            say(world, b, runner != sim::kNoEntity ? "summons a runner" : "summons, and no runner comes");
            b.step = 1;
            return true;
        }
        if (time - b.started >= b.length) {
            b.force_teleport = true;
            return false;
        }
        return true;
    case Sched::Teleport:
    case Sched::Death:
        switch (b.step) {
        case 0: // TASK_FACE_PLAYER; then TASK_VANDREIBLOOD_TELEPORT_OUT.
            if (turn(world, e, to_player, kFaceTurn, dt)) {
                voice(world, b, "teleportout.wav");
                emitter("Andrei_Teleport_Out-Emitter", "", false);
                play("ACT_ANDREI_TELEPORT_OUT", 2.0f);
                say(world, b, "vanishes");
                b.step = 1;
            }
            return true;
        case 1: {
            // Out of reach from the animation's middle (m_takedamage 0).
            if (time - b.started >= kUntouchable * b.length) {
                boss.untouchable = true;
            }
            if (time - b.started < b.length) {
                return true;
            }
            // FIND_TELEPORT_NODE: the nearest node or the farthest, at random.
            const bool farthest = std::uniform_int_distribution<int>(0, 1)(rng) != 0;
            if (const auto i = teleport_node(nodes_, feet, at, b.last, farthest)) {
                b.node = nodes_[*i];
                b.last = *b.node;
            } else {
                // *OpenBL's:* none far enough from the player, him and his
                // last (SelectTeleportNode dereferences NULL then, a crash in
                // the original): he comes back where he went.
                b.node = at;
            }
            // TASK_VVAMPIREBOSS_TELEPORT_OUT: hidden.
            hide(world, b, true);
            if (b.sched == Sched::Death) {
                // TASK_VANDREIBLOOD_DIE (0x1035d677): OnDeath, the player its
                // activator, and he is removed (no Event_Killed, no body).
                say(world, b, "is gone for good");
                e.fire_output(world, "OnDeath", player.id());
                world.remove(b.id);
                return false;
            }
            b.started = time;
            b.step = 2;
            return true;
        }
        case 2: // TASK_WAIT 1.2; then TASK_VVAMPIREBOSS_TELEPORT_IN, still hidden.
            if (time - b.started < kAway) {
                return true;
            }
            e.place(world, *b.node, e.yaw());
            npc.land(world);
            b.step = 3;
            return true;
        case 3: // TASK_FACE_PLAYER at the node; then TASK_VANDREIBLOOD_TELEPORT_IN.
            if (!turn(world, e, to_player, kFaceTurn, dt)) {
                return true;
            }
            voice(world, b, "teleportin.wav");
            emitter("Andrei_Teleport_In-Emitter", "", false);
            play("ACT_ANDREI_TELEPORT_IN", 2.33f);
            // Its first tick: seen, within reach, his count of blows anew.
            hide(world, b, false);
            boss.untouchable = false;
            boss.hits = 0;
            b.force_teleport = false;
            say(world, b,
                "comes back at " + std::to_string(static_cast<int>((*b.node)[0])) + " " +
                    std::to_string(static_cast<int>((*b.node)[1])) + " " +
                    std::to_string(static_cast<int>((*b.node)[2])));
            b.step = 4;
            return true;
        default: // FacePlayerAdvance until the animation ends.
            turn(world, e, to_player, kTrackTurn, dt);
            return time - b.started < b.length;
        }
    }
    return true;
}

} // namespace openbl::game
