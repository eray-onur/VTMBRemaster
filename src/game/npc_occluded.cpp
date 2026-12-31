// NPCs fighting a player out of sight or out of reach
// (docs/scripting/melee.md#out-of-sight-out-of-reach): a gunman's choice
// with the player out of sight (the troika's occluded selector,
// 0x102b8320, from the ranged choice 0x102b7fc0, by the shares Spawn makes
// of its percent_occluded keys, 0x102990f3) and the schedules it picks
// that are not the hunt's (SCHED_TROIKA_WAIT_FOR_OCCLUDED_ENEMY and _LOOK,
// _COVER_FROM_OCCLUDED_ENEMY, _CHASE_ENEMY_LKP_FLANK, and their squads'),
// a cop's own of them (SCHED_VCOP_...), which end in it giving up,
// and a hand-to-hand fighter's cover from a player it sees but cannot
// reach (CNPC_VHuman's melee choice, 0x10385e40: TAKE_COVER_FROM_ENEMY).

#include "openbl/game/npc_combat.hpp"

#include "openbl/sim/collision.hpp"
#include "openbl/sim/perception.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr float kRunReach = 24.0f; // TASK_SET_TOLERANCE_DISTANCE 24.
constexpr float kSpotReach = 8.0f; // OpenBL's for a tolerance of 0: it is there within this.

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? e.classname() : e.targetname();
}

float uniform(std::mt19937& rng, float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(rng);
}

bool cop(const sim::Entity& e) {
    return formats::iequals(e.classname(), "npc_VCop");
}

// The wait's first idle: 3 to 7 s; a cop's (SCHED_VCOP_WAIT_FOR_OCCLUDED_ENEMY,
// vampire.dll 0x106354b0) 1 to 3.
float first_idle(const sim::Entity& e, std::mt19937& rng) {
    return cop(e) ? 1.0f + uniform(rng, 0.0f, 2.0f) : 3.0f + uniform(rng, 0.0f, 4.0f);
}

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

} // namespace

std::array<int, 4> occluded_thresholds(int wait, int cover, int walk, int flank, int chase) {
    // Spawn (0x102990f3): each share times 100 over their sum, added up;
    // the chase's is what is left. A sum of nothing (or less) leaves the
    // chase's 0, which is not 100: the warning "Occluded target reaction
    // percentages ... do not add up to 100%", and the defaults.
    const int sum = wait + cover + walk + flank + chase;
    if (sum <= 0) {
        return {10, 40, 50, 70};
    }
    std::array<int, 4> t{};
    int at = 0;
    const int shares[4] = {wait, cover, walk, flank};
    for (int i = 0; i < 4; ++i) {
        at += shares[i] * 100 / sum;
        t[i] = at;
    }
    return t;
}

bool NpcCombat::unreachable(Fighter& f, const formats::Vec3& feet, float time) const {
    // IsUnreachable (0x102741e0): held while the player is within 120
    // units of where they were when no way led there; GatherConditions
    // forgets it after 3 s.
    if (f.unreachable_at && (time > f.unreachable_until || distance(*f.unreachable_at, feet) >= kUnreachableMove)) {
        f.unreachable_at.reset();
    }
    return f.unreachable_at.has_value();
}

void NpcCombat::occluded_choose(sim::World& world, sim::EntityId id, Fighter& f, const sim::Entity& e,
                                bool squad_sees, float time, std::mt19937& rng) {
    (void)world;
    f.occluded = {};
    f.occluded.squad = squad_sees;
    f.brain.dodge_due = f.brain.block_due = false; // The schedule it picks clears them (SetSchedule).
    f.hunt_walks = false;
    f.hunt_settles = false;
    f.hunt_on.reset();
    const auto plan = [&](Fighter::Occluded::Plan p, const char* what) {
        f.occluded.plan = p;
        f.hunt = Fighter::Hunt::None;
        log_.push_back(name_of(e) + " " + what + (squad_sees ? " (its squad sees the player)" : ""));
    };
    const auto hunt = [&](bool walks, bool settles, const char* what) {
        f.hunt = Fighter::Hunt::Chase;
        f.hunt_walks = walks;
        f.hunt_settles = settles;
        f.path.clear();
        f.stood = e.position();
        f.moved_at = time;
        log_.push_back(name_of(e) + " " + what + (squad_sees ? " (its squad sees the player)" : ""));
    };
    // The selector: out of reach as well, the wait; else a roll of 0 to
    // 99 against its thresholds. (Not built: its frenzied flag's chase,
    // m_bfNPCFrenziedFlags 0x100, OpenBL having no frenzy for them; and
    // two flags of its own, at +0x14bc and a one-shot at +0x14b8 cleared
    // as it is read, that make the flank seven or eight times in ten:
    // what sets them was not traced.)
    if (f.unreachable_at) {
        plan(Fighter::Occluded::Plan::Wait, "waits for the player to show (out of reach)");
        f.occluded.until = time + first_idle(e, rng);
        return;
    }
    const int roll = std::uniform_int_distribution<int>(0, 99)(rng);
    const auto& t = f.occluded_shares;
    if (roll < t[0]) {
        plan(Fighter::Occluded::Plan::Wait, "waits for the player to show");
        f.occluded.until = time + first_idle(e, rng);
    } else if (roll < t[1]) {
        plan(Fighter::Occluded::Plan::Cover, "takes cover from where the player was");
    } else if (roll < t[2]) {
        // SCHED_TROIKA_CHASE_ENEMY_LKP_WALK; its squad seeing them,
        // SCHED_TROIKA_CHASE_ENEMY_WALK_SQUAD: a walk at them that ends
        // where it gets to.
        hunt(true, squad_sees, squad_sees ? "walks at the player" : "walks to where the player was");
    } else if (roll < t[3] && !squad_sees) {
        plan(Fighter::Occluded::Plan::Flank, "flanks the player");
    } else {
        // SCHED_TROIKA_CHASE_ENEMY_LKP; its squad seeing them, the flank's
        // share as well as the chase's take SCHED_TROIKA_CHASE_ENEMY_SQUAD.
        hunt(false, false, squad_sees ? "runs at the player" : "runs to where the player was");
    }
}

bool NpcCombat::occluded_think(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id,
                               Fighter& f, sim::Entity& e, bool sees, float time, float dt, std::mt19937& rng) {
    Fighter::Occluded& o = f.occluded;
    if (o.plan == Fighter::Occluded::Plan::None) {
        return false;
    }
    const formats::Vec3 at = e.position();
    // Its own cover from a player out of reach runs while it sees them;
    // the rest end on sight (COND_SEE_ENEMY).
    if (o.plan != Fighter::Occluded::Plan::TakeCover) {
        if (sees) {
            o = {};
            return false;
        }
        const bool squad_sees = world.squads().others_see(id, foe.id(), world.time());
        const bool out_of_reach = unreachable(f, foe.feet(), time);
        // COND_SQUAD_SEE_ENEMY cuts short the plans chosen without it, and
        // COND_ENEMY_UNREACHABLE all of them: chosen anew. (The wait's
        // first idle, which the player out of reach chooses at every think,
        // stays where it is.)
        if ((squad_sees && !o.squad) ||
            (out_of_reach && !(o.plan == Fighter::Occluded::Plan::Wait && o.step == 0))) {
            occluded_choose(world, id, f, e, squad_sees, time, rng);
            if (o.plan == Fighter::Occluded::Plan::None) {
                return false; // The hunt's.
            }
        }
        if (out_of_reach && o.plan == Fighter::Occluded::Plan::Wait && o.step == 0) {
            o.until = std::max(o.until, time + 0.1f);
        }
    }
    const formats::Vec3 eye_offset{foe.eye()[0] - foe.feet()[0], foe.eye()[1] - foe.feet()[1],
                                   foe.eye()[2] - foe.feet()[2]};
    const formats::Vec3 known_eye{f.known[0] + eye_offset[0], f.known[1] + eye_offset[1], f.known[2] + eye_offset[2]};
    const auto face = [&](const formats::Vec3& p) {
        const float yaw = std::atan2(p[1] - at[1], p[0] - at[0]) * kDegrees;
        return npc_turn_to(world, e, yaw, dt);
    };
    const auto idle = [&] {
        if (!actions.loop(world, id, "ACT_IDLE_" + f.suffix, time)) {
            actions.loop(world, id, "ACT_IDLE", time);
        }
    };
    const auto look = [&] {
        if (!actions.loop(world, id, "ACT_ALERT_FIDGET_AGRO_LOOKAROUND_" + f.suffix, time) &&
            !actions.loop(world, id, "ACT_ALERT_FIDGET_AGRO_LOOKAROUND", time) &&
            !actions.loop(world, id, "ACT_ALERT_FIDGET_LOOKAROUND", time)) {
            actions.loop(world, id, "ACT_IDLE", time);
        }
    };
    const auto walk_to = [&](const formats::Vec3& spot, std::string_view activity, float reach) {
        return npc_walk_to(world, actions, graph_ ? &*graph_ : nullptr, e, o.walk, spot, activity, reach, time, dt);
    };
    const auto start_walk = [&](const formats::Vec3& spot) {
        o.spot = spot;
        o.walk = {};
        o.until = time + kPlanGiveUp;
    };
    // The plan is over: it chooses anew (a gunman by the selector; a
    // fighter's next choice is the melee's).
    const auto done = [&] {
        if (o.plan == Fighter::Occluded::Plan::TakeCover) {
            o = {};
        } else {
            occluded_choose(world, id, f, e, world.squads().others_see(id, foe.id(), world.time()), time, rng);
        }
        return true;
    };
    // A cop's wait, look and cover end in SCHED_VCOP_WAIT_FOR_OCCLUDED_ENEMY_LOOK_DONE
    // (0x106349a0), whose TASK_SUGGEST_STATE ALERT takes it out of the
    // fight: it gives the player up there and then.
    const bool gives_up = foe.player && cop(e);
    const auto give_up = [&] {
        log_.push_back(name_of(e) + " gives up looking");
        o = {};
        stop_hating(world, actions, id);
        return true;
    };
    // SCHED_TROIKA_WAIT_FOR_OCCLUDED_ENEMY_LOOK (_SQUAD), from its step 5:
    // facing them, it looks about 3 to 6 s, idles up to 1 s and waits 3 s,
    // then again with a wait of 2 s; _LOOK_DONE waits 0.1 s.
    const auto to_look = [&] {
        o.plan = Fighter::Occluded::Plan::Wait;
        o.step = 5;
        o.until = time + 3.0f + uniform(rng, 0.0f, 3.0f);
    };
    switch (o.plan) {
    case Fighter::Occluded::Plan::Wait: {
        // SCHED_TROIKA_WAIT_FOR_OCCLUDED_ENEMY (_SQUAD), facing where it
        // last knew them throughout (TASKS_FACE_ENEMY) but in its step
        // back: it idles 3 to 7 s, looks about 1 to 4 s, idles up to 1 s,
        // steps back 0.5 to 1 s, waits up to 4 s; then the look (a step back
        // that fails goes there at once). A cop's idles 1 to 3 s first,
        // waits up to 2 s after the step back and gives up there; its look
        // (a step back that fails) gives up after the first wait of 3 s.
        if (o.step != 3) {
            face(f.known);
        }
        switch (o.step) {
        case 0:
        case 2:
        case 4:
        case 6:
        case 7:
        case 9:
        case 10:
        case 11:
            idle();
            break;
        case 1:
        case 5:
        case 8:
            look();
            break;
        default:
            break;
        }
        if (o.step == 3) {
            // The step back. *Inferred*, as the second Tzimisce
            // creation's: straight away from them, 40 units a second, a
            // way it can walk straight or none.
            const auto there = walk_to(*o.spot, "ACT_WALK", kSpotReach);
            if (!there || *there || time >= o.until) {
                o.step = 4;
                o.until = time + uniform(rng, 0.0f, gives_up ? 2.0f : 4.0f);
            }
            return true;
        }
        if (time < o.until) {
            return true;
        }
        switch (o.step) {
        case 0:
            o.step = 1;
            o.until = time + 1.0f + uniform(rng, 0.0f, 3.0f);
            break;
        case 1:
            o.step = 2;
            o.until = time + uniform(rng, 0.0f, 1.0f);
            break;
        case 2: {
            const float lasts = (0.5f + uniform(rng, 0.0f, 0.5f)) / own_quickness(e);
            const formats::Vec3 back{at[0] - f.known[0], at[1] - f.known[1], 0.0f};
            const float len = std::hypot(back[0], back[1]);
            const float go = kStepBackPace * own_quickness(e) * lasts;
            const formats::Vec3 spot{at[0] + back[0] / std::max(len, 1e-3f) * go,
                                     at[1] + back[1] / std::max(len, 1e-3f) * go, at[2]};
            if (len < 1e-3f || !NavGraph::clear(world, id, at, spot)) {
                to_look();
            } else {
                start_walk(spot);
                o.until = time + lasts;
                o.step = 3;
            }
            break;
        }
        case 4:
            if (gives_up) {
                return give_up();
            }
            to_look();
            break;
        case 5:
            o.step = 6;
            o.until = time + uniform(rng, 0.0f, 1.0f);
            break;
        case 6:
            o.step = 7;
            o.until = time + 3.0f;
            break;
        case 7:
            if (gives_up) {
                return give_up();
            }
            o.step = 8;
            o.until = time + 3.0f + uniform(rng, 0.0f, 3.0f);
            break;
        case 8:
            o.step = 9;
            o.until = time + uniform(rng, 0.0f, 1.0f);
            break;
        case 9:
            o.step = 10;
            o.until = time + 2.0f;
            break;
        case 10:
            o.step = 11;
            o.until = time + 0.1f;
            break;
        default:
            return done();
        }
        return true;
    }
    case Fighter::Occluded::Plan::Cover: {
        // SCHED_TROIKA_COVER_FROM_OCCLUDED_ENEMY (_SQUAD): cover from where
        // it last knew them (TASK_FIND_COVER_FROM_LASTENEMY_LKP), run there
        // (FORCE_RELAXED_ANIMS: ACT_RUN), then the wait's look. None found,
        // or the run failing: the wait (its fail schedule). A cop gives up
        // once there.
        if (o.step == 0) {
            const auto spot = graph_ ? graph_->cover_node(world, id, at, f.known, known_eye, kOccludedCoverReach)
                                     : std::nullopt;
            if (!spot) {
                o.plan = Fighter::Occluded::Plan::Wait;
                o.step = 0;
                o.until = time + first_idle(e, rng);
                return true;
            }
            start_walk(*spot);
            o.step = 1;
        }
        const auto there = walk_to(*o.spot, "ACT_RUN", kSpotReach);
        if (!there || time >= o.until) {
            o.plan = Fighter::Occluded::Plan::Wait;
            o.step = 0;
            o.until = time + first_idle(e, rng);
        } else if (*there) {
            if (gives_up) {
                return give_up();
            }
            to_look();
        }
        return true;
    }
    case Fighter::Occluded::Plan::Flank: {
        // SCHED_TROIKA_CHASE_ENEMY_LKP_FLANK: a node it would see them
        // from (TASK_FIND_FLANK_NODE_TO_ENEMY, 0x102a24b1: FindLos, the
        // threat's eyes over where it last knew them, beyond its weapon's
        // least range and within its greatest; OpenBL: its gun's Range, and
        // a clear line from its eyes there to theirs), run there
        // (FORCE_RELAXED_ANIMS), look about 3 to 6 s, idle up to 1 s, wait
        // 10 to 30 s. None found, or the run failing: the chase (its fail
        // schedule, SCHED_TROIKA_CHASE_ENEMY_LKP). *Not separated:* the
        // task asks FindLos two ways, as the player was seen within 2 s or
        // longer ago (0x102ed9c0, 0x102edaa0: the second with a vector of
        // its own); OpenBL makes one search.
        if (o.step == 0) {
            const float eye_height = sim::npc_eye(world, e)[2] - at[2];
            constexpr std::int32_t kSight = sim::contents::Solid | sim::contents::Moveable;
            const auto node =
                graph_ ? graph_->los_node(
                             world, id, known_eye, 0.0f, std::max(f.range, 1.0f), nullptr,
                             [&](const formats::Vec3& p) {
                                 const formats::Vec3 from{p[0], p[1], p[2] + eye_height};
                                 return world.trace(from, known_eye, {0, 0, 0}, {0, 0, 0}, kSight, id).fraction >= 1.0f;
                             })
                       : std::nullopt;
            if (!node) {
                o = {};
                f.hunt = Fighter::Hunt::Chase;
                f.path.clear();
                f.stood = at;
                f.moved_at = time;
                log_.push_back(name_of(e) + " finds no way round: runs to where the player was");
                return false;
            }
            start_walk(graph_->nodes()[*node]);
            o.step = 1;
        }
        if (o.step == 1) {
            const auto there = walk_to(*o.spot, "ACT_RUN", kRunReach);
            if (!there || time >= o.until) {
                o = {};
                f.hunt = Fighter::Hunt::Chase;
                f.path.clear();
                f.stood = at;
                f.moved_at = time;
                return false;
            }
            if (*there) {
                o.step = 2;
                o.until = time + 3.0f + uniform(rng, 0.0f, 3.0f);
            }
            return true;
        }
        if (o.step == 2) {
            look();
            if (time >= o.until) {
                o.step = 3;
                o.until = time + uniform(rng, 0.0f, 1.0f);
            }
            return true;
        }
        idle();
        if (time >= o.until) {
            if (o.step == 3) {
                o.step = 4;
                o.until = time + 10.0f + uniform(rng, 0.0f, 20.0f);
            } else {
                return done();
            }
        }
        return true;
    }
    case Fighter::Occluded::Plan::TakeCover: {
        // TAKE_COVER_FROM_ENEMY (schedule 0x17), the melee choice's for a
        // player it sees but cannot reach: it stops, waits 0.2 s, finds
        // cover from them (TASK_FIND_COVER_FROM_ENEMY), runs there
        // (tolerance 24), faces them, idles 1 s. No cover: FAIL_TAKE_COVER,
        // its idle, and the next choice.
        if (o.step == 0) {
            idle();
            if (time < o.until) {
                return true;
            }
            const auto spot = graph_ ? graph_->cover_node(world, id, at, foe.feet(), foe.eye(), kOccludedCoverReach)
                                     : std::nullopt;
            if (!spot) {
                log_.push_back(name_of(e) + " finds no cover");
                return done();
            }
            start_walk(*spot);
            o.step = 1;
        }
        if (o.step == 1) {
            std::string run = "ACT_RUN_" + f.suffix;
            if (!actions.has(world, id, run)) {
                run = "ACT_RUN";
            }
            const auto there = walk_to(*o.spot, run, kRunReach);
            if (!there || time >= o.until) {
                return done();
            }
            if (*there) {
                o.step = 2;
            }
            return true;
        }
        idle();
        if (o.step == 2) {
            if (face(foe.feet())) {
                o.step = 3;
                o.until = time + 1.0f;
            }
            return true;
        }
        if (time >= o.until) {
            return done();
        }
        return true;
    }
    case Fighter::Occluded::Plan::None:
        break;
    }
    return false;
}

} // namespace openbl::game
