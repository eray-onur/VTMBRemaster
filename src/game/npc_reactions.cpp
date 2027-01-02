#include "openbl/game/npc_reactions.hpp"

#include "openbl/sim/zombie.hpp"

#include "openbl/sim/damage.hpp"
#include "openbl/sim/ming_xiao.hpp"
#include "openbl/sim/sheriff.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

// Those whose fights are their own code's, not NpcCombat's: armed or not by
// its word, they never run (each class picks its own schedules, none of
// which flees).
bool own_fight(const sim::Entity& e) {
    const std::string_view c = e.classname();
    return sim::andrei_blood_class(c) || sim::zombie_class(c) || sim::werewolf_class(c) ||
           sim::tzimisce_creation_class(c) || sim::tzimisce_headclaw_class(c) || sim::ming_xiao_class(c) ||
           sim::ming_xiao_tentacle_class(c) || sim::manbat_class(c) || formats::iequals(c, "npc_VBach");
}

// Those that flee any blow: the pedestrians (CNPC_VPedestrian's
// SelectIdealState, 0x103a2e30, idle or alert: light, heavy or repeated
// damage puts them in NPC_STATE_FLEEING), and, *OpenBL's*, the animals but
// the dog, whose own rules (CNPC_VAnimal's 0x1035fe80) are read only so far
// as that they are others.
bool flees_blows(const sim::Entity& e) {
    const std::string_view c = e.classname();
    return formats::iequals(c, "npc_VPedestrian") || formats::iequals(c, "npc_VDialogPedestrian") ||
           sim::scurrying_class(c) || formats::iequals(c, "npc_VAnimal") ||
           (sim::dog_class(c) && !sim::dog(e));
}

bool cop_class(const sim::Entity& e) {
    return formats::iequals(e.classname(), "npc_VCop");
}

constexpr float kDegrees = 57.29577951308232f;
constexpr float kTurnRate = 360.0f;
constexpr float kCowerSeconds = 20.0f; // m_flCriminalWitnessedTimer: 20 s.
constexpr float kSuspicionSeconds = 10.0f;
constexpr float kSuspicionReach = 96.0f;
constexpr float kAwedSeconds = 10.0f;  // A petty crime looked past, or not, for so long.
constexpr float kWatchTurn = 150.0f;   // Degrees a second, turning to watch the player.
constexpr float kZoneLookSeconds = 4.0f;
constexpr float kZoneReach = 48.0f, kZoneReturnReach = 24.0f;
// The sound schedules' numbers (SCHED_TROIKA_ALERT_STEP_TOWARDS_SOUND,
// INVESTIGATE_SOUND, ALERT_LOOK_AROUND, ALERT_LOOK_AROUND_NI).
constexpr float kSoundLookSeconds = 5.0f;  // The agro look-around fidget, 5 s.
constexpr float kStepSeconds = 2.0f;       // TASK_WALK_PATH_TIMED 2.
constexpr float kSoundReach = 20.0f;       // TASK_SET_TOLERANCE_DISTANCE 20 on the way there...
constexpr float kReturnReach = 5.0f;       // ... 5 on the way back.
constexpr double kUnknownLost = 1.5;       // An unknown unseen that long is lost (0x1028e360).
constexpr float kIgnoreAfterCombat = 2.0f; // A gun heard: no more sounds for 2 s (0x102b9209).
constexpr float kFlinchSeconds = 1.0f;     // The cower-into before a combat sound's investigation.
constexpr float kLookAroundSeconds = 3.0f; // ALERT_LOOK_AROUND_NI: 3 s plus up to 3, then up to 2 idle.
// SCHED_TROIKA_SHOT_BY_UNKNOWN (0x105f68c8).
constexpr float kShelterNearest = 32.0f;   // The cover's least distance (0x102a2253) ...
constexpr float kShelterReach = 1024.0f;   // ... and its most (CoverRadius, vt+0x898).
constexpr float kShelterTolerance = 12.0f; // TASK_SET_TOLERANCE_DISTANCE 12.
constexpr float kShelterLook = 5.0f;       // Each look about, and the first idle: 5 s and up to 5 more;
constexpr float kShelterLastIdle = 20.0f;  // the last idle 20 s and up to 5 more.
constexpr float kShelterRandom = 5.0f;
constexpr float kFearSeen = 3.0f;         // Seconds one that fears the player cowers on once they are out of its sight (OpenBL's).
constexpr float kLeaveReach = 2048.0f, kWanderReach = 4096.0f; // The cops' random nodes.
constexpr float kSentLook = 3.0f, kSentLookRandom = 5.0f;      // SCHED_VCOP_RUN_TO_SAVED's look about.
constexpr float kFleeRadius = 1500.0f;     // Nodes considered when running away.
constexpr float kFleeStraight = 400.0f;    // Without a graph: this far straight away.
constexpr float kFleeBlocked = 1.5f;       // Seconds a fleeing NPC gets no nearer before it cowers (OpenBL's)
constexpr float kFleeProgress = 8.0f;      // by this much.

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

void turn(sim::World& world, sim::Entity& e, float want, float dt) {
    const float off = std::remainder(want - e.yaw(), 360.0f);
    const float step = std::clamp(off, -kTurnRate * dt, kTurnRate * dt);
    if (step != 0.0f) {
        e.face(world, e.yaw() + step);
    }
}

// TASK_WAIT_RANDOM n: a tenth of a second to n.
float wait_random(std::mt19937& rng, float n) {
    return std::uniform_real_distribution<float>(0.1f, std::max(n, 0.1f))(rng);
}

} // namespace

std::string NpcReactions::name_of(const sim::Entity& e) const {
    return e.targetname().empty() ? std::string(e.classname()) : e.targetname();
}

std::string NpcReactions::describe(sim::EntityId id) const {
    const auto it = npcs_.find(id);
    if (it == npcs_.end()) {
        return "none";
    }
    static constexpr const char* kStates[] = {"none", "fleeing", "cowering", "suspicion", "investigating", "alert",
                                              "look-around", "leaving", "sheltering"};
    static constexpr const char* kErrands[] = {"zone", "step", "sound", "sight"};
    const Npc& n = it->second;
    return std::string(kStates[static_cast<int>(n.state)]) + " " + kErrands[static_cast<int>(n.errand)] +
           (n.arrived ? " arrived" : "") + (n.returning ? " returning" : "") + (n.said ? " said" : "") +
           " alert " + std::to_string(n.alert_level) + " until " + std::to_string(n.until) + " move_at " +
           std::to_string(n.move_at) + " goal " + std::to_string(n.goal[0]) + "," + std::to_string(n.goal[1]) +
           " start " + std::to_string(n.start[0]) + "," + std::to_string(n.start[1]);
}

formats::Vec3 NpcReactions::flee_goal(sim::World& world, sim::EntityId id, const formats::Vec3& from) const {
    const sim::Player* p = world.player();
    const formats::Vec3 threat = p ? p->feet() : from;
    if (graph_) {
        // The node farthest from the player within reach of the NPC.
        float best = -1;
        formats::Vec3 pick = from;
        for (const formats::Vec3& node : graph_->nodes()) {
            const float near = std::hypot(node[0] - from[0], node[1] - from[1]);
            if (near > kFleeRadius || near < 64.0f) {
                continue;
            }
            const float away = std::hypot(node[0] - threat[0], node[1] - threat[1]);
            if (away > best) {
                best = away;
                pick = node;
            }
        }
        if (best > 0) {
            return pick;
        }
    }
    (void)id;
    const float dx = from[0] - threat[0], dy = from[1] - threat[1];
    const float d = std::max(std::hypot(dx, dy), 1.0f);
    return {from[0] + dx / d * kFleeStraight, from[1] + dy / d * kFleeStraight, from[2]};
}

bool NpcReactions::go(sim::World& world, NpcActions& actions, sim::Entity& e, Npc& n, const formats::Vec3& goal,
                      std::string_view activity, float reach, float time, float dt) {
    const formats::Vec3 at = e.position();
    const float distance = std::hypot(goal[0] - at[0], goal[1] - at[1]);
    // Within reach, give or take the step the ground lets it take.
    if (distance <= reach + 0.5f) {
        n.path.clear();
        return true;
    }
    formats::Vec3 next = goal;
    if (graph_ && !NavGraph::clear(world, e.id(), at, goal)) {
        if (n.path.empty() || time >= n.next_plan) {
            n.path = graph_->path(world, e.id(), at, goal);
            n.next_plan = time + 1.0f;
        }
        while (n.path.size() > 1 && (std::hypot(n.path[0][0] - at[0], n.path[0][1] - at[1]) < 16.0f ||
                                     NavGraph::clear(world, e.id(), at, n.path[1]))) {
            n.path.erase(n.path.begin());
        }
        if (!n.path.empty()) {
            next = n.path.front();
            if (std::hypot(next[0] - at[0], next[1] - at[1]) < 16.0f && n.path.size() == 1) {
                n.path.clear();
                return true; // The way ends short of the goal: as far as it goes.
            }
        }
    } else {
        n.path.clear();
    }
    std::string move(activity);
    if (!actions.loop(world, e.id(), move, time)) {
        move = "ACT_RUN";
        actions.loop(world, e.id(), move, time);
    }
    const float dx = next[0] - at[0], dy = next[1] - at[1];
    const float ahead = std::max(std::hypot(dx, dy), 1e-3f);
    turn(world, e, std::atan2(dy, dx) * kDegrees, dt);
    const float speed = std::max(actions.ground_speed(world, e.id(), move), 20.0f);
    const float step = std::min({speed * dt, distance - reach, ahead}); // (Nor past a node on its way.)
    if (step > 0.0f && std::abs(std::remainder(std::atan2(dy, dx) * kDegrees - e.yaw(), 360.0f)) < 90.0f) {
        npc_step(world, e, dx / ahead * step, dy / ahead * step);
    }
    return false;
}

void NpcReactions::begin(sim::World& world, NpcActions& actions, sim::EntityId id, Npc& n, State state, float time) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    // The state changed to fleeing (CAI_BaseNPCTroika's OnStateChange,
    // 0x102ae140, state 8): OnStateFleeing, its enemy the activator, itself
    // if it has none. (OpenBL's flight is from the player.)
    if (state == State::Fleeing && n.state != State::Fleeing) {
        const sim::Player* p = world.player();
        e->fire_output(world, "OnStateFleeing", p ? p->id() : id);
    }
    const State was = n.state;
    n.state = state;
    n.path.clear();
    n.next_plan = 0;
    n.arrived = false;
    n.returning = false;
    n.said = false;
    n.sent = false;
    n.vanishes = false;
    n.wanders = n.stays = false;
    const formats::Vec3 at = e->position();
    switch (state) {
    case State::Fleeing:
        n.goal = flee_goal(world, id, at);
        n.until = time + kCowerSeconds;
        n.best_distance = 1e9f;
        n.moved_at = time;
        world.perception().set_alert(id, true);
        break;
    case State::Cowering:
        if (!actions.knocked(id)) {
            actions.play(world, id, {"ACT_COWER_INTO"}, time, std::nullopt, false);
        }
        n.until = time + kCowerSeconds;
        break;
    case State::Suspicion:
        n.until = time + kSuspicionSeconds;
        world.perception().set_alert(id, true);
        break;
    case State::Investigating:
        if (was != State::Sheltering) { // (From its shelter, its place is still the one it left.)
            n.start = at;
            n.start_yaw = e->yaw();
        }
        n.best_distance = 1e9f;
        n.moved_at = time;
        n.until = 0;
        n.look_yaw = e->yaw();
        n.next_turn = time;
        // A zone's act: straight there. A noise: it stops, looks at it, says
        // its line, then sets off (the wait randoms set by hear()); after a
        // gun, a flinch first.
        if (n.errand == Errand::Zone) {
            n.line_at = n.move_at = time;
        } else {
            if (n.run && !actions.knocked(id)) {
                actions.play(world, id, {"ACT_COWER_INTO"}, time, std::nullopt, false);
            }
            world.perception().set_alert(id, true);
        }
        n.walk_until = n.move_at + kStepSeconds;
        break;
    case State::Alert:
    case State::LookAround:
        world.perception().set_alert(id, true);
        break;
    case State::Leaving:
        n.best_distance = 1e9f;
        n.moved_at = time;
        n.until = 0;
        break;
    case State::Sheltering:
        // (Struck on its way to or from a noise: back to where it stood.)
        if (was != State::Investigating && was != State::Sheltering) {
            n.start = at;
            n.start_yaw = e->yaw();
        }
        n.phase = 0;
        n.best_distance = 1e9f;
        n.moved_at = time;
        world.perception().set_alert(id, true);
        break;
    case State::None:
        if (!actions.knocked(id)) {
            actions.stop(world, id);
        }
        world.perception().set_alert(id, false);
        n.noise_owner = sim::kNoEntity;
        break;
    }
}

void NpcReactions::struck(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id,
                          sim::EntityId by, float time) {
    sim::Entity* e = world.entity(id);
    const sim::Character* c = e ? world.character(id) : nullptr;
    if (!c || sim::dead(*c) || own_fight(*e) || combat.fighting(id)) {
        return;
    }
    // No damage to it, no conditions (docs/scripting/damage.md#invincible).
    if (e->number("invincible") != 0 || formats::iequals(e->classname(), "npc_VTaxiDriver")) {
        return;
    }
    // A follower its boss strikes: what it does was not read (*OpenBL's:* nothing).
    if (const auto* npc = dynamic_cast<const sim::Npc*>(e); npc && by != sim::kNoEntity && npc->follower_boss(world) == by) {
        return;
    }
    const auto it = npcs_.find(id);
    const State was = it == npcs_.end() ? State::None : it->second.state;
    if (sim::dog(*e) && was != State::Fleeing && was != State::Cowering &&
        sim::player_disposition(*e) != sim::Disposition::Fear) {
        // The dog goes for whoever hurt it (CNPC_VDog::OnTakeDamage,
        // 0x103601a0, and 0x10374d80: the player; *OpenBL's:* others too).
        if (was != State::None) {
            begin(world, actions, id, npcs_[id], State::None, time);
        }
        combat.provoke(world, id, by);
        log_.push_back(name_of(*e) + " attacks (struck)");
        return;
    }
    const sim::Player* p = world.player();
    // A cop the player hurts fights them, whatever it was at and whatever
    // its no_alert_state says (CNPC_VCop's SelectIdealState, 0x103726c0,
    // asks 0x103723f0 first, idle or alert). *Not built:* its other half, a
    // shot of the player's that misses it (BEING_ATTACKED with the sound).
    if (cop_class(*e) && p && by == p->id() && was != State::Fleeing && was != State::Cowering &&
        !world.reactions().busy(id)) {
        turn_on_player(world, actions, combat, id, time, was == State::Suspicion ? "struck, suspicious already" : "struck");
        return;
    }
    // *OpenBL's:* a boss never runs from a blow, whatever keeps it from its
    // fight for the moment (a weapon changed, a move of its own).
    if (e->number("is_bossmonster") != 0 && combat.hates(world, id, by)) {
        return;
    }
    if (flees_blows(*e) || combat.hates(world, id, by) || was == State::Fleeing || was == State::Cowering) {
        frighten(world, actions, id, time);
        return;
    }
    if (was == State::Suspicion) {
        // By whom it suspects: NPC_STATE_COMBAT (0x102adceb). Unarmed, it runs (OpenBL's).
        if (!p || by != p->id()) {
            return;
        }
        turn_on_player(world, actions, combat, id, time, "struck, suspicious already");
        return;
    }
    // Talked to, held, in a script that cannot be interrupted; with no alert
    // state; walking off: nothing more.
    if (world.reactions().busy(id) || e->number("no_alert_state") != 0 || was == State::Leaving) {
        return;
    }
    Npc& n = npcs_[id];
    if (was == State::Sheltering && !n.returning) {
        return; // Its schedule is not interrupted by damage; the walk back is.
    }
    begin(world, actions, id, n, State::Sheltering, time);
    // Where the blow came from (m_vecLastDamageAttackPos, 0x10265fb0: the
    // attacker's middle), and the nearest node its eyes are hidden from
    // there. None: it stays (*OpenBL's:* and looks about there; the
    // original's schedule fails, what follows was not read).
    const sim::Entity* attacker = world.entity(by);
    n.struck_by = by;
    n.blow_from = p && by == p->id() ? p->feet() : attacker ? attacker->position() : e->position();
    n.blow_from[2] += 36.0f;
    const auto cover = graph_ && (attacker || (p && by == p->id()))
                           ? graph_->cover_by_node(world, id, e->position(), n.blow_from, n.blow_from, kShelterNearest,
                                                   kShelterReach)
                           : std::nullopt;
    if (cover) {
        n.goal = *cover;
    } else {
        n.phase = 1;
    }
    log_.push_back(name_of(*e) + (cover ? " takes shelter (struck)" : " looks about (struck)"));
}

void NpcReactions::turn_on_player(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id,
                                  float time, std::string_view why) {
    sim::Entity* e = world.entity(id);
    const sim::Character* c = e ? world.character(id) : nullptr;
    if (!c || sim::dead(*c) || own_fight(*e) || state(id) == State::Fleeing || state(id) == State::Cowering) {
        return;
    }
    if (!combat.armed(world, id)) {
        frighten(world, actions, id, time);
        return;
    }
    e->set_value("player_reaction", "D_HT 5");
    combat.provoke(world, id);
    begin(world, actions, id, npcs_[id], State::None, time);
    log_.push_back(name_of(*e) + " attacks (" + std::string(why) + ")");
}

void NpcReactions::scare(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, float time) {
    sim::Entity* e = world.entity(id);
    const sim::Character* c = e ? world.character(id) : nullptr;
    if (!c || sim::dead(*c) || sim::player_disposition(*e) != sim::Disposition::Fear || !combat.fighting(id)) {
        return;
    }
    const std::string fears(e->value("player_reaction"));
    combat.stop_hating(world, actions, id);
    e->set_value("player_reaction", fears);
    if (combat.fighting(id)) {
        return; // Another than the player.
    }
    begin(world, actions, id, npcs_[id], State::Fleeing, time);
    log_.push_back(name_of(*e) + " flees (scared off)");
}

void NpcReactions::rouse(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, float time) {
    sim::Entity* e = world.entity(id);
    const sim::Character* c = e ? world.character(id) : nullptr;
    if (!c || sim::dead(*c) || sim::player_disposition(*e) != sim::Disposition::Hate) {
        return;
    }
    if (const State was = state(id); was == State::Fleeing || was == State::Cowering) {
        begin(world, actions, id, npcs_[id], State::None, time);
        log_.push_back(name_of(*e) + " runs no more (roused)");
    }
    if (combat.armed(world, id)) {
        combat.provoke(world, id);
    }
}

void NpcReactions::wander(sim::World& world, NpcActions& actions, sim::EntityId id, bool vanish, float time,
                          std::mt19937& rng) {
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = e ? world.character(id) : nullptr;
    if (!c || sim::dead(*c)) {
        return;
    }
    Npc& n = npcs_[id];
    begin(world, actions, id, n, State::Leaving, time);
    n.wanders = true;
    n.stays = !vanish;
    // No node to go to: its wait where it stands (its ..._FAILED).
    const auto node = graph_ ? graph_->random_node(e->position(), 64.0f, vanish ? kLeaveReach : kWanderReach, rng)
                             : std::nullopt;
    n.goal = node.value_or(e->position());
    log_.push_back(name_of(*e) + (vanish ? " wanders off" : " wanders on patrol"));
}

void NpcReactions::frighten(sim::World& world, NpcActions& actions, sim::EntityId id, float time) {
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = e ? world.character(id) : nullptr;
    if (!c || sim::dead(*c) || own_fight(*e)) {
        return;
    }
    Npc& n = npcs_[id];
    if (n.state == State::Fleeing || n.state == State::Cowering) {
        n.until = time + kCowerSeconds;
        return;
    }
    if (n.state == State::Leaving) {
        n.vanishes = false;
    }
    begin(world, actions, id, n, State::Fleeing, time);
    log_.push_back(name_of(*e) + " flees (struck)");
    cues_.push_back({id, Cue::Fear});
}

// TASK_DIE_IF_PLAYER_CANT_SEE (vampire.dll 0x102a3198): removed when the
// world stands between its eyes and the player's, whichever way they look.
bool NpcReactions::vanish_unseen(sim::World& world, const sim::Player& player, sim::Entity& e) {
    formats::Vec3 eyes = e.position();
    eyes[2] += 64.0f;
    const sim::Trace t = world.trace(eyes, player.eye(), {0, 0, 0}, {0, 0, 0},
                                     sim::contents::Solid | sim::contents::Moveable, e.id(), player.id());
    if (t.fraction >= 1.0f && !t.start_solid) {
        return false;
    }
    log_.push_back(name_of(e) + " is gone, unseen");
    world.remove(e.id());
    return true;
}

bool NpcReactions::schedule(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id,
                            std::string_view schedule, float time, std::mt19937& rng) {
    const bool die = formats::iequals(schedule, "SCHED_TROIKA_FLEE_AND_DIE");
    const bool leave = formats::iequals(schedule, "SCHED_VCOP_WANDER_AND_VANISH");
    if (!die && !leave && !formats::iequals(schedule, "SCHED_TROIKA_FLEE_AND_COWER")) {
        return false;
    }
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = e ? world.character(id) : nullptr;
    if (!c || sim::dead(*c)) {
        return true;
    }
    Npc& n = npcs_[id];
    if (n.state == State::Fleeing && n.vanishes) {
        return true; // (FleeAndDie, no schedule after it: DELAY_INTERRUPTS.)
    }
    combat.forget(id);
    if (leave) {
        begin(world, actions, id, n, State::Leaving, time);
        // A random node within 2048 units.
        const formats::Vec3 at = e->position();
        const auto node = graph_ ? graph_->random_node(at, 64.0f, kLeaveReach, rng) : std::nullopt;
        n.goal = node ? *node : flee_goal(world, id, at);
        log_.push_back(name_of(*e) + " wanders off (" + std::string(schedule) + ")");
        return true;
    }
    begin(world, actions, id, n, State::Fleeing, time);
    n.vanishes = die;
    log_.push_back(name_of(*e) + " flees (" + std::string(schedule) + ")");
    return true;
}

bool NpcReactions::searching(sim::World& world) const {
    const sim::Player* p = world.player();
    return p && std::ranges::any_of(npcs_, [&](const auto& entry) {
        const Npc& n = entry.second;
        const sim::Entity* e = world.entity(entry.first);
        const sim::Character* c = e && !e->removed() && !e->hidden() ? world.character(entry.first) : nullptr;
        if (!c || sim::dead(*c)) {
            return false;
        }
        switch (n.state) {
        case State::Suspicion:
            return true;
        case State::Investigating:
            if (n.returning) {
                return false;
            }
            if (n.errand == Errand::Zone || n.sent) {
                return true;
            }
            [[fallthrough]];
        case State::Alert:
            return n.noise_owner == p->id() && sim::player_disposition(*e) == sim::Disposition::Hate;
        default:
            return false;
        }
    });
}

void NpcReactions::send(sim::World& world, NpcActions& actions, sim::EntityId id, const formats::Vec3& where,
                        float time) {
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = e ? world.character(id) : nullptr;
    if (!c || sim::dead(*c)) {
        return;
    }
    Npc& n = npcs_[id];
    n.alert_level = kHeightened;
    n.errand = Errand::Sound;
    n.run = true;
    n.goal = where;
    n.noise_owner = sim::kNoEntity;
    n.line_at = n.move_at = time;
    begin(world, actions, id, n, State::Investigating, time);
    n.said = true; // No line: it was sent.
    n.sent = true;
    log_.push_back(name_of(*e) + " is sent to the scene");
}

void NpcReactions::look_about(sim::World& world, NpcActions& actions, sim::Entity& e, Npc& n, std::string_view fidget,
                              float time, float dt, std::mt19937& rng) {
    if (actions.loop(world, e.id(), fidget, time)) {
        return; // The fidget turns its head itself.
    }
    actions.loop(world, e.id(), "ACT_IDLE", time);
    // Looking about: a new way every second or so.
    if (time >= n.next_turn) {
        n.look_yaw = e.yaw() + std::uniform_real_distribution<float>(-120.0f, 120.0f)(rng);
        n.next_turn = time + 1.0f;
    }
    turn(world, e, n.look_yaw, dt);
}

void NpcReactions::watch(sim::World& world, sim::EntityId id, bool awed, float time, float dt) {
    const sim::Player* p = world.player();
    sim::Entity* e = world.entity(id);
    const auto it = npcs_.find(id);
    if (!p || !e || (!awed && (it == npcs_.end() || !it->second.watching))) {
        return;
    }
    Npc& n = npcs_[id];
    if (n.state != State::None) {
        return;
    }
    const formats::Vec3 at = e->position(), feet = p->feet();
    if (awed && time >= n.watch_look) {
        n.watch_look = time + 0.5f;
        const formats::Vec3 from{at[0], at[1], at[2] + 60.0f};
        const sim::Trace t = world.trace(from, p->eye(), {0, 0, 0}, {0, 0, 0},
                                         sim::contents::Solid | sim::contents::Moveable, id, p->id());
        n.watch_sees = t.fraction >= 1.0f && !t.start_solid;
    }
    const bool sees = awed && n.watch_sees;
    if (sees && !n.watching) {
        n.watching = true;
        n.watch_yaw = e->yaw();
        log_.push_back(name_of(*e) + " turns to watch the player");
    }
    if (!n.watching) {
        return;
    }
    const float want = sees ? yaw_to(at, feet) : n.watch_yaw;
    const float off = std::remainder(want - e->yaw(), 360.0f);
    if (sees && std::abs(off) < 15.0f) {
        return; // Near enough: the eyes do the rest.
    }
    const float step = std::clamp(off, -kWatchTurn * dt, kWatchTurn * dt);
    if (step != 0.0f) {
        e->face(world, e->yaw() + step);
    }
    if (!sees && std::abs(off) < 1.0f) {
        n.watching = false;
    }
}

void NpcReactions::look_around(sim::World& world, NpcActions& actions, sim::EntityId id, float time,
                               std::mt19937& rng) {
    const sim::Entity* e = world.entity(id);
    // A model without the fidget stays in its stance (the original falls
    // back to ACT_DISPOSITION for an activity it has no sequence for).
    if (!e || !actions.has(world, id, "ACT_ALERT_FIDGET_LOOKAROUND")) {
        return;
    }
    Npc& n = npcs_[id];
    if (n.state != State::None) {
        return;
    }
    begin(world, actions, id, n, State::LookAround, time);
    n.until = time + kLookAroundSeconds + wait_random(rng, 3.0f) + wait_random(rng, 2.0f);
    log_.push_back(name_of(*e) + " looks around");
}

void NpcReactions::hear(sim::World& world, NpcActions& actions, NpcCombat& combat, float time, std::mt19937& rng) {
    const sim::Player* p = world.player();
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->hidden() || e->removed() || e->think_disabled() ||
            !sim::npc_character_class(e->classname()) || sim::zombie_class(e->classname()) ||
            sim::scurrying_class(e->classname()) || sim::werewolf_class(e->classname()) ||
            sim::tzimisce_creation_class(e->classname()) || sim::tzimisce_headclaw_class(e->classname()) ||
            sim::ming_xiao_class(e->classname()) || sim::ming_xiao_tentacle_class(e->classname()) ||
            sim::manbat_class(e->classname()) || combat.fighting(id) || e->number("no_alert_state") != 0) {
            continue;
        }
        const sim::Character* c = world.character(id);
        if (!c || sim::dead(*c)) {
            continue;
        }
        const sim::Awareness* a = world.perception().awareness(id);
        if (!a || a->heard_at < 0) {
            continue;
        }
        Npc& n = npcs_[id];
        if (skip_ && skip_(id)) {
            // Talked to, held, fed on, in a script: a noise is for the think
            // it is heard in (its conditions are gathered anew each time), so
            // what it hears meanwhile is not kept for after.
            n.last_noise = a->heard_at;
            continue;
        }
        if (a->heard_at == n.last_noise) {
            continue; // Weighed already.
        }
        n.last_noise = a->heard_at;
        if (time < n.ignore_until || n.state == State::Fleeing || n.state == State::Cowering ||
            n.state == State::Suspicion || (n.state == State::Sheltering && !n.arrived) ||
            (n.sent && !n.returning)) {
            continue; // (On its way to shelter: DONT_INVESTIGATE; to a crime, no sound interrupts it.)
        }
        // Whether its investigate_mode has it look into whose noise this is
        // (0x102b1cd0: danger always; a gun or an impact by the combat mode).
        const bool player_noise = p && a->heard_owner == p->id();
        const sim::NoiseClass cls = a->heard_class;
        const bool combat_sound = cls == sim::NoiseClass::Combat || cls == sim::NoiseClass::BulletImpact;
        const int mode = static_cast<int>(e->number(combat_sound ? "investigate_mode_combat" : "investigate_mode", 0.0f));
        const bool looks =
            cls == sim::NoiseClass::Danger ||
            sim::investigate_mode_allows(mode, player_noise,
                                         player_noise ? sim::player_disposition(*e) : sim::Disposition::Neutral);
        if (!looks) {
            continue; // Not its business.
        }
        const bool on_it = (n.state == State::Alert || (n.state == State::Investigating && n.errand != Errand::Zone)) &&
                           n.noise_owner == a->heard_owner;
        if (on_it) {
            continue; // Still looking into that one's last noise (the original's ignored entity).
        }
        // What the noise asks of it, by its alert level (0x102b9060, 0x102b8980).
        State state = State::Investigating;
        n.errand = Errand::Sound;
        n.run = false;
        if (combat_sound) {
            n.alert_level = kHeightened;
            n.ignore_until = time + kIgnoreAfterCombat;
            n.run = true;
        } else if (cls != sim::NoiseClass::World) {
            if (e->number("full_investigate") != 0) {
                n.alert_level = kHeightened;
            }
            if (n.alert_level <= 0) {
                n.alert_level = 1;
                state = State::Alert;
            } else if (n.alert_level == 1) {
                n.alert_level = 2;
                n.errand = Errand::Step;
            } else {
                n.alert_level = kHeightened;
            }
        }
        n.goal = a->heard_from;
        n.noise_owner = a->heard_owner;
        // It looks at the noise a moment, says its line, and sets off.
        const float flinch = n.run ? kFlinchSeconds : 0.0f;
        n.line_at = time + flinch + wait_random(rng, 0.5f);
        n.move_at = n.line_at + wait_random(rng, 1.5f);
        begin(world, actions, id, n, state, time);
        if (state == State::Alert) {
            n.until = n.move_at;
            log_.push_back(name_of(*e) + " turns to a noise (alert 1)");
        } else if (n.errand == Errand::Step) {
            log_.push_back(name_of(*e) + " steps towards a noise (alert 2)");
        } else {
            log_.push_back(name_of(*e) + " investigates a noise (alert " + std::to_string(n.alert_level) +
                           (n.run ? ", at a run)" : ")"));
        }
    }
}

// An unknown seen: the player far off, to an NPC that looks into what it
// sees (sim::Awareness::unknown; docs/scripting/reactions.md#an-unknown-seen).
// One that fears the player (IRelationType D_FR, by SetRelationship or the
// map's player_reaction) and sees them: they are its enemy (BestEnemy,
// 0x102743c0, takes the feared as it does the hated), and what it does about
// one it sees is to make its sound of fear and run (0x102afd0f, 0x1028a703:
// SCHED_RUN_FROM_ENEMY). *OpenBL's:* by the flight and the cowering of any
// frightened NPC, that schedule's tasks not having been found; and it does
// not get up while it still sees them.
void NpcReactions::fear(sim::World& world, NpcActions& actions, NpcCombat& combat, float time) {
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Awareness* a = world.perception().awareness(id);
        if (!a || !a->sees) {
            continue;
        }
        const sim::Entity* e = world.entity(id);
        if (!e || sim::player_disposition(*e) != sim::Disposition::Fear || e->hidden() || e->removed() ||
            e->think_disabled() || !sim::npc_character_class(e->classname()) ||
            sim::scurrying_class(e->classname()) || own_fight(*e) || combat.fighting(id) || (skip_ && skip_(id))) {
            continue;
        }
        const sim::Character* c = world.character(id);
        if (!c || sim::dead(*c)) {
            continue;
        }
        Npc& n = npcs_[id];
        if (n.state == State::Fleeing || n.state == State::Cowering) {
            n.until = std::max(n.until, time + kFearSeen);
            continue;
        }
        if (n.state == State::Leaving) {
            continue; // Told to go: it is on its way.
        }
        begin(world, actions, id, n, State::Fleeing, time);
        log_.push_back(name_of(*e) + " flees (afraid of the player)");
        cues_.push_back({id, Cue::Fear});
    }
}

void NpcReactions::see_unknowns(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                                float time, std::mt19937& rng) {
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Awareness* a = world.perception().awareness(id);
        if (!a || a->unknown_at < 0) {
            continue;
        }
        // Its best unknown is lost a second and a half after it was last
        // seen (0x1028e360); the walk to where it stood goes on
        // (SCHED_TROIKA_INVESTIGATE_UNKNOWN_LOST).
        if (world.time() - a->unknown_at >= kUnknownLost) {
            if (const auto it = npcs_.find(id); it != npcs_.end()) {
                it->second.unknown = false;
            }
            continue;
        }
        sim::Entity* e = world.entity(id);
        const sim::Character* c = e ? world.character(id) : nullptr;
        if (!e || !c || sim::dead(*c) || e->hidden() || e->removed() || e->think_disabled() || combat.fighting(id) ||
            (skip_ && skip_(id))) {
            continue;
        }
        Npc& n = npcs_[id];
        if (n.state == State::Fleeing || n.state == State::Cowering || n.state == State::Suspicion ||
            (n.state == State::Leaving && !n.wanders) ||
            (n.state == State::Investigating && (n.errand == Errand::Zone || (n.sent && !n.returning))) ||
            (n.state == State::Sheltering && !n.arrived)) {
            continue;
        }
        if (!n.unknown) {
            // A new best unknown (OnSeeEntity, 0x102b3e00). One it has not
            // had before: OnUnknownVisionPlayer, the player the activator,
            // and the timer after which it minds an ignored one walking up
            // (5 to 10 s). The same one again: one more sighting of it.
            n.unknown = true;
            if (n.unknown_known) {
                ++n.unknown_repeats;
            } else {
                n.unknown_known = true;
                n.unknown_repeats = 0;
                n.unknown_run_at = time + std::uniform_real_distribution<float>(5.0f, 10.0f)(rng);
                e->fire_output(world, "OnUnknownVisionPlayer", player.id());
            }
            // Its first answer (0x102b1623): it lets the sighting be half
            // the time, 20 in a hundred less for each time before, never
            // with full_investigate.
            // (*OpenBL's:* the more with the player's Presence about it.)
            const int chance = std::min(std::max(0, 50 - 20 * n.unknown_repeats) + world.discipline_hits().presence_awe(world, id), 90);
            n.unknown_ignored =
                e->number("full_investigate") == 0 && chance > std::uniform_int_distribution<int>(0, 99)(rng);
            n.unknown_shrugged = false;
        }
        const formats::Vec3 at = e->position();
        if (n.unknown_ignored) {
            // Let be, unless it comes nearer at more than 20 units a second
            // once the timer is past (0x102b174a): then it is looked into.
            const formats::Vec3 feet = player.feet();
            const float dx = at[0] - feet[0], dy = at[1] - feet[1];
            const float d = std::max(std::hypot(dx, dy), 1e-3f);
            const formats::Vec3 v = player.velocity();
            if ((v[0] * dx + v[1] * dy) / d > 20.0f && time >= n.unknown_run_at) {
                n.unknown_ignored = false;
            } else {
                // A look at it and its line, once, and as it was
                // (SCHED_TROIKA_INVESTIGATE_UNKNOWN_IGNORE).
                if (!n.unknown_shrugged && n.state == State::None) {
                    n.unknown_shrugged = true;
                    n.goal = a->unknown_from;
                    n.noise_owner = player.id();
                    n.line_at = time + wait_random(rng, 0.5f);
                    n.move_at = n.line_at + wait_random(rng, 1.5f);
                    begin(world, actions, id, n, State::Alert, time);
                    n.until = n.move_at;
                    log_.push_back(name_of(*e) + " sees something far off and lets it be");
                }
                continue;
            }
        }
        if (n.state == State::Investigating && n.errand == Errand::Sight) {
            // On its way, the unknown in sight: to where it stands now
            // (TASK_GET_PATH_TO_BESTUNKNOWN, each time the walk is chosen);
            // seen again while it looked about or walked back, it sets off
            // again (COND_INVESTIGATE_SIGHT interrupts the return).
            if (n.arrived || std::hypot(a->unknown_from[0] - n.goal[0], a->unknown_from[1] - n.goal[1]) > 32.0f) {
                if (n.arrived) {
                    n.arrived = n.returning = false;
                    n.said = true;
                    n.line_at = n.move_at = time;
                    n.moved_at = time;
                    log_.push_back(name_of(*e) + " sees it again and goes on");
                }
                n.goal = a->unknown_from;
                n.best_distance = 1e9f;
                n.path.clear();
                n.next_plan = 0;
            }
            continue;
        }
        // It stops, looks at it, says its line and walks over
        // (SCHED_TROIKA_INVESTIGATE_UNKNOWN, then ..._UNKNOWN_OTHER).
        n.errand = Errand::Sight;
        n.run = false;
        n.goal = a->unknown_from;
        n.noise_owner = player.id();
        n.line_at = time + wait_random(rng, 0.5f);
        n.move_at = n.line_at + wait_random(rng, 1.5f);
        begin(world, actions, id, n, State::Investigating, time);
        log_.push_back(name_of(*e) + " sees something far off and looks into it" +
                       (n.unknown_repeats > 0 ? " (sighting " + std::to_string(n.unknown_repeats + 1) + ")" : ""));
    }
}

// Struck by one it does not hate: SCHED_TROIKA_SHOT_BY_UNKNOWN (0x105f68c8)
// task by task, then SCHED_TROIKA_IDLE_RETURN_TO_INITIAL (0x10600a48), which
// an NPC that was alert runs when it is idle again (m_bReturnToInitialPos,
// set at 0x102ae140).
void NpcReactions::shelter(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Entity& e, Npc& n,
                           float time, float dt, std::mt19937& rng) {
    const sim::EntityId id = e.id();
    if (world.reactions().busy(id)) {
        begin(world, actions, id, n, State::None, time); // Talked to, fed on, held: no longer its own.
        return;
    }
    // Turned to hate since (the map's OnDamaged, SetRelationship), with
    // nothing to fight with (Hollywood's thugs): it runs, as one that hated
    // already does (OpenBL's). Armed, it fights as it sees them.
    if (combat.hates(world, id, n.struck_by) && !combat.armed(world, id)) {
        frighten(world, actions, id, time);
        return;
    }
    // Held up (someone in its way, a wall): no nearer for that long, this is
    // as far as it gets.
    const auto held_up = [&](const formats::Vec3& goal, float seconds) {
        const formats::Vec3 now = e.position();
        const float left = std::hypot(goal[0] - now[0], goal[1] - now[1]);
        if (left < n.best_distance - 1.0f) {
            n.best_distance = left;
            n.moved_at = time;
        }
        return time - n.moved_at > seconds;
    };
    const auto wait = [&](int phase, float seconds) {
        n.phase = phase;
        n.until = time + seconds + wait_random(rng, kShelterRandom);
        n.look_yaw = e.yaw();
        n.next_turn = time;
    };
    if (n.returning) {
        if (!go(world, actions, e, n, n.start, "ACT_WALK", kReturnReach, time, dt) && !held_up(n.start, 3.0f)) {
            return;
        }
        actions.loop(world, id, "ACT_IDLE", time);
        turn(world, e, n.start_yaw, dt);
        if (std::abs(std::remainder(n.start_yaw - e.yaw(), 360.0f)) < 5.0f) {
            begin(world, actions, id, n, State::None, time);
        }
        return;
    }
    switch (n.phase) {
    case 0: // TASK_RUN_PATH to the cover.
        if (go(world, actions, e, n, n.goal, "ACT_RUN", kShelterTolerance, time, dt) || held_up(n.goal, 1.0f)) {
            n.phase = 1;
        }
        break;
    case 1: { // TASK_GET_PATH_TO_SAVEPOSITION, TASK_FACE_PATH: the way back to where the blow came from.
        if (n.path.empty()) {
            const formats::Vec3 at = e.position();
            formats::Vec3 look{n.blow_from[0], n.blow_from[1], n.blow_from[2] - 36.0f};
            if (graph_ && !NavGraph::clear(world, id, at, look)) {
                for (const formats::Vec3& p : graph_->path(world, id, at, look)) {
                    if (std::hypot(p[0] - at[0], p[1] - at[1]) > 16.0f) {
                        look = p;
                        break;
                    }
                }
            }
            n.path = {look};
            n.look_yaw = yaw_to(at, look);
        }
        actions.loop(world, id, "ACT_IDLE", time);
        turn(world, e, n.look_yaw, dt);
        if (std::abs(std::remainder(n.look_yaw - e.yaw(), 360.0f)) < 5.0f) {
            n.arrived = true; // DONT_INVESTIGATE cleared: a noise or a sight takes it from here.
            n.path.clear();
            wait(2, kShelterLook);
        }
        break;
    }
    case 2:
    case 4:
        look_about(world, actions, e, n, "ACT_ALERT_FIDGET_AGRO_LOOKAROUND", time, dt, rng);
        if (time >= n.until) {
            wait(n.phase + 1, n.phase == 2 ? kShelterLook : kShelterLastIdle);
        }
        break;
    case 3:
        actions.loop(world, id, "ACT_IDLE", time);
        if (time >= n.until) {
            wait(4, kShelterLook);
        }
        break;
    default:
        actions.loop(world, id, "ACT_IDLE", time);
        if (time >= n.until) {
            n.returning = true;
            n.path.clear();
            n.best_distance = 1e9f;
            n.moved_at = time;
        }
        break;
    }
}

void NpcReactions::update(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                          float time, float dt, std::mt19937& rng) {
    // The new reactions.
    for (const sim::Reaction& r : world.reactions().take()) {
        sim::Entity* e = world.entity(r.npc);
        if (!e || combat.fighting(r.npc) || own_fight(*e)) {
            continue;
        }
        Npc& n = npcs_[r.npc];
        const std::string who = name_of(*e);
        const std::string act = (r.supernatural ? "supernatural " : "criminal ") + std::to_string(r.level);
        switch (r.kind) {
        case sim::ReactionKind::Attack:
            if (combat.armed(world, r.npc)) {
                e->set_value("player_reaction", "D_HT 5");
                combat.provoke(world, r.npc);
                begin(world, actions, r.npc, n, State::None, time);
                log_.push_back(who + " attacks (" + act + ")");
                break;
            }
            [[fallthrough]]; // Unarmed: it runs.
        case sim::ReactionKind::Flee:
            if (n.state != State::Fleeing && n.state != State::Cowering) {
                begin(world, actions, r.npc, n, State::Fleeing, time);
                log_.push_back(who + " flees (" + act + ")");
                cues_.push_back({r.npc, Cue::Flee});
            } else {
                n.until = time + kCowerSeconds; // Frightened afresh.
            }
            break;
        case sim::ReactionKind::Suspicion:
            if (n.state == State::Suspicion) {
                // Caught at it again: the fight (0x102ad340, a suspecting NPC in its suspicion state).
                if (combat.armed(world, r.npc)) {
                    e->set_value("player_reaction", "D_HT 5");
                    combat.provoke(world, r.npc);
                    begin(world, actions, r.npc, n, State::None, time);
                    log_.push_back(who + " attacks (" + act + ", suspected already)");
                }
            } else if (n.state == State::None || n.state == State::Alert || n.state == State::Investigating ||
                       n.state == State::LookAround || n.state == State::Sheltering ||
                       (n.state == State::Leaving && n.wanders)) {
                // *OpenBL's:* with the player's Presence about it, it may
                // look past a petty crime: rolled once for a while, not for
                // each act (a lock being picked is one after another).
                if (const int awe = world.discipline_hits().presence_awe(world, r.npc); awe > 0) {
                    if (time >= n.awed_until) {
                        n.awed_until = time + kAwedSeconds;
                        n.awed = std::uniform_int_distribution<int>(0, 99)(rng) < awe;
                        if (n.awed) {
                            log_.push_back(who + " looks past it, awed (" + act + ")");
                        }
                    }
                    if (n.awed) {
                        break;
                    }
                }
                begin(world, actions, r.npc, n, State::Suspicion, time);
                log_.push_back(who + " suspects (" + act + ")");
            }
            break;
        case sim::ReactionKind::Investigate:
            if (n.state == State::None || n.state == State::Alert || n.state == State::LookAround) {
                n.errand = Errand::Zone;
                n.run = false;
                begin(world, actions, r.npc, n, State::Investigating, time);
                n.goal = r.where;
                log_.push_back(who + " investigates (level " + std::to_string(r.level) + ")");
            }
            break;
        }
    }
    // The noises heard, and the player seen far off.
    hear(world, actions, combat, time, rng);
    see_unknowns(world, actions, combat, player, time, rng);
    fear(world, actions, combat, time);
    // Each under way.
    const formats::Vec3 feet = player.feet();
    for (auto it = npcs_.begin(); it != npcs_.end();) {
        const sim::EntityId id = it->first;
        Npc& n = it->second;
        sim::Entity* e = world.entity(id);
        const sim::Character* c = e ? world.character(id) : nullptr;
        if (!e || !c || sim::dead(*c) || e->removed()) {
            it = npcs_.erase(it);
            continue;
        }
        if (n.state == State::None) {
            ++it; // Its alert level kept.
            continue;
        }
        if (taken_ && taken_(id, n.state)) {
            n.state = State::None; // (Not begin(): that would stop what the taker has it play.)
            n.path.clear();
            n.noise_owner = sim::kNoEntity;
            world.perception().set_alert(id, false);
            ++it;
            continue;
        }
        if (actions.knocked(id) || (held_ && held_(id))) {
            // Knocked back or thrown: that plays out first (its schedule has
            // no interrupts), and is not a way it cannot get on. So with a
            // power's hold, whose schedule has taken the errand's place.
            n.moved_at = time;
            ++it;
            continue;
        }
        if (combat.fighting(id) && !n.vanishes && !(afraid_ && afraid_(id))) {
            begin(world, actions, id, n, State::None, time);
            ++it;
            continue;
        }
        const formats::Vec3 at = e->position();
        switch (n.state) {
        case State::Leaving: {
            if (n.until > 0) { // There: its waits, 3 s and up to 3 more.
                if (time >= n.until) {
                    begin(world, actions, id, n, State::None, time);
                }
                break;
            }
            const bool there = go(world, actions, *e, n, n.goal, "ACT_WALK", 12.0f, time, dt);
            const formats::Vec3 now = e->position();
            if (const float d = std::hypot(n.goal[0] - now[0], n.goal[1] - now[1]); d < n.best_distance - kFleeProgress) {
                n.best_distance = d;
                n.moved_at = time;
            }
            if (there || time - n.moved_at >= kFleeBlocked) {
                if (!n.stays && vanish_unseen(world, player, *e)) {
                    it = npcs_.erase(it);
                    continue;
                }
                actions.loop(world, id, "ACT_IDLE", time);
                n.until = time + 3.0f + wait_random(rng, 3.0f);
            }
            break;
        }
        case State::Fleeing: {
            const bool there = go(world, actions, *e, n, n.goal, "ACT_PANIC_RUN", 48.0f, time, dt);
            // Blocked (someone standing at an alley's end, the way it runs):
            // after a while without getting nearer, it cowers where it is.
            // OpenBL's: it ran on the spot, stepping from side to side, until
            // its fright was over.
            const formats::Vec3 now = e->position();
            if (const float d = std::hypot(n.goal[0] - now[0], n.goal[1] - now[1]); d < n.best_distance - kFleeProgress) {
                n.best_distance = d;
                n.moved_at = time;
            }
            if (there || time - n.moved_at >= kFleeBlocked) {
                if (n.vanishes) {
                    // Gone if unseen; else half a second, and on to where
                    // the player is farthest from now.
                    if (vanish_unseen(world, player, *e)) {
                        it = npcs_.erase(it);
                        continue;
                    }
                    if (n.move_at <= n.moved_at) {
                        n.move_at = time + 0.5f;
                    }
                    actions.loop(world, id, "ACT_IDLE", time);
                    if (time >= n.move_at) {
                        begin(world, actions, id, n, State::Fleeing, time);
                        n.vanishes = true;
                    }
                    break;
                }
                begin(world, actions, id, n, State::Cowering, time);
            }
            break;
        }
        case State::Cowering:
            if (!actions.reacting(id)) {
                actions.loop(world, id, "ACT_COWER", time);
            }
            turn(world, *e, yaw_to(at, feet), dt);
            if (time >= n.until) {
                actions.play(world, id, {"ACT_COWER_OUTOF"}, time, std::nullopt, false);
                n.state = State::None;
                world.perception().set_alert(id, false);
            }
            break;
        case State::Suspicion:
            if (go(world, actions, *e, n, feet, "ACT_WALK", kSuspicionReach, time, dt)) {
                actions.loop(world, id, "ACT_IDLE", time);
                turn(world, *e, yaw_to(at, feet), dt);
            }
            if (time >= n.until) {
                begin(world, actions, id, n, State::None, time);
            }
            break;
        case State::Investigating: {
            const bool zone = n.errand == Errand::Zone;
            if (!n.arrived) {
                if (time < n.move_at) {
                    // Looking at the noise, its line in between (TASK_ALERT_LOOK_AT_BEST_SOUND, Target_Suspect).
                    if (!actions.reacting(id)) {
                        actions.loop(world, id, "ACT_IDLE", time);
                        turn(world, *e, yaw_to(at, n.goal), dt);
                    }
                    if (!n.said && time >= n.line_at) {
                        sim::play_character_sound(world, id, "target_suspect");
                        n.said = true;
                    }
                    break;
                }
                if (n.sent && n.run) {
                    // To within sight of the place at a run, on to it at a
                    // walk (TASK_GET_PATH_TO_SAVEPOSITION_LOS_NOATTACK, then
                    // _GET_PATH_TO_SAVEPOSITION).
                    const formats::Vec3 place{n.goal[0], n.goal[1], n.goal[2] + 36.0f};
                    n.run = world.trace(sim::npc_eye(world, *e), place, {0, 0, 0}, {0, 0, 0},
                                        sim::contents::Solid | sim::contents::Moveable, id)
                                .fraction < 1.0f;
                }
                bool there = go(world, actions, *e, n, n.goal, n.run ? "ACT_RUN" : "ACT_WALK",
                                zone ? kZoneReach : kSoundReach, time, dt);
                // Held up (the player standing on the spot, a wall): getting no
                // nearer for most of a second, it is as far as it gets.
                const formats::Vec3 now = e->position();
                const float left = std::hypot(n.goal[0] - now[0], n.goal[1] - now[1]);
                if (left < n.best_distance - 1.0f) {
                    n.best_distance = left;
                    n.moved_at = time;
                } else if (time - n.moved_at > 0.75f && time > n.move_at + 0.75f) {
                    there = true;
                }
                if (there || (n.errand == Errand::Step && time >= n.walk_until)) {
                    n.arrived = true;
                    n.until = time + (n.sent ? kSentLook + wait_random(rng, kSentLookRandom)
                                      : zone ? kZoneLookSeconds
                                             : kSoundLookSeconds);
                    actions.loop(world, id, "ACT_IDLE", time);
                    n.look_yaw = e->yaw();
                    n.next_turn = time;
                    n.said = false;
                }
            } else if (!n.returning) {
                if (n.said) {
                    // Its line said: a moment's idle (TASK_WAIT_RANDOM 1), then back.
                    if (time >= n.until) {
                        n.returning = true;
                        n.path.clear();
                        if (n.sent) { // Not back: on to a random node.
                            n.start = graph_ ? graph_->random_node(at, 64.0f, kLeaveReach, rng).value_or(at) : at;
                            n.best_distance = 1e9f;
                            n.moved_at = time;
                        }
                    }
                    break;
                }
                look_about(world, actions, *e, n, "ACT_ALERT_FIDGET_AGRO_LOOKAROUND", time, dt, rng);
                if (time >= n.until) {
                    if (zone) {
                        n.returning = true;
                        n.path.clear();
                    } else {
                        if (!n.sent) {
                            sim::play_character_sound(world, id, "suspect_giveup");
                        }
                        n.said = true;
                        n.until = time + wait_random(rng, 1.0f);
                        actions.loop(world, id, "ACT_IDLE", time);
                    }
                }
            } else if (n.sent) {
                // SCHED_VCOP_RUN_TO_SAVED's end: at the node (or as far as
                // it gets) it stops hating the player (0x106358c8).
                const bool there = go(world, actions, *e, n, n.start, "ACT_WALK", 24.0f, time, dt);
                const formats::Vec3 now = e->position();
                if (const float d = std::hypot(n.start[0] - now[0], n.start[1] - now[1]);
                    d < n.best_distance - kFleeProgress) {
                    n.best_distance = d;
                    n.moved_at = time;
                }
                if (there || time - n.moved_at >= kFleeBlocked) {
                    begin(world, actions, id, n, State::None, time);
                    combat.stop_hating(world, actions, id);
                    log_.push_back(name_of(*e) + " found nobody at the scene");
                }
            } else if (go(world, actions, *e, n, n.start, "ACT_WALK", zone ? kZoneReturnReach : kReturnReach, time,
                          dt)) {
                // Back where it stood, facing as it did (TASK_FACE_LASTANGLE).
                actions.loop(world, id, "ACT_IDLE", time);
                turn(world, *e, n.start_yaw, dt);
                if (std::abs(std::remainder(n.start_yaw - e->yaw(), 360.0f)) < 5.0f) {
                    begin(world, actions, id, n, State::None, time);
                }
            }
            break;
        }
        case State::Alert:
            // Turned to the noise, its line, then as it was.
            if (!actions.reacting(id)) {
                actions.loop(world, id, "ACT_IDLE", time);
            }
            turn(world, *e, yaw_to(at, n.goal), dt);
            if (!n.said && time >= n.line_at) {
                sim::play_character_sound(world, id, "target_suspect");
                n.said = true;
            }
            if (time >= n.until) {
                begin(world, actions, id, n, State::None, time);
            }
            break;
        case State::LookAround:
            look_about(world, actions, *e, n, "ACT_ALERT_FIDGET_LOOKAROUND", time, dt, rng);
            if (time >= n.until) {
                begin(world, actions, id, n, State::None, time);
            }
            break;
        case State::Sheltering:
            shelter(world, actions, combat, *e, n, time, dt, rng);
            break;
        case State::None:
            break;
        }
        ++it;
    }
}

} // namespace openbl::game
