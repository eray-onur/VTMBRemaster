// NPCs in a melee (docs/scripting/melee.md#npcs-in-a-melee): the places, the
// attack picked by the distance, and what an NPC does between its attacks,
// as vampire.dll's melee schedules have it. Read from SelectScheduleMeleeCombat
// (CNPC_VHuman's 0x10385e40, CNPC_VChangBros' 0x1036d800), CanEnterMelee,
// LeaveMelee and MustLeaveMelee (0x10385ab0, 0x10385cf0, 0x10385d70), the
// melee manager (0x1025db70-0x1025e0ae), GatherMeleeConditions (0x102b2570),
// the melee weapon's attack condition (0x103ea7e0), ChooseMeleeAttackSequence
// (0x10347180), the tasks' StartTask and RunTask cases (0x102a6ab7,
// 0x102a6bf7, 0x102a7185, 0x102abd3b, 0x102abdb8) and the schedules' texts.
// The runners' own (CNPC_VTzimisceRunner's SelectSchedule, its
// SelectScheduleMeleeCombat and its tasks, 0x103c3310, 0x103c4430,
// 0x103c35d0 and 0x103c3870; docs/scripting/andrei_blood.md#the-runners).

#include "openbl/game/npc_combat.hpp"

#include "openbl/sim/collision.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
// What stops a body moved about (the world and its clips; other bodies are
// looked at apart).
constexpr std::int32_t kWorld = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                sim::contents::Moveable | sim::contents::MonsterClip;
constexpr float kFloorBelow = 36.0f; // A move ends over a floor no further down than this.
constexpr float kTouching = 34.0f;   // Nearer the player than this it closes in no further (the hulls meet at 29).
constexpr float kVeer = 270.0f;      // Degrees a second a combat move's direction turns to a new one (OpenBL's).
// A runner farther than this over the ground from the player, about to
// wait or idle, runs to within it (0x104cdce8)...
constexpr float kRunnerNear = 256.0f;
// ... or for this long at most: the original's run has no end but its
// arrival (OpenBL's).
constexpr float kRunnerNearGiveUp = 6.0f;

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? e.classname() : e.targetname();
}

float uniform(std::mt19937& rng, float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(rng);
}

int whole(std::mt19937& rng, int lo, int hi) {
    return std::uniform_int_distribution<int>(lo, hi)(rng);
}

// The first of `names` its model has, looped; empty: none.
std::string loop_first(sim::World& world, NpcActions& actions, sim::EntityId id, float time,
                       const std::vector<std::string>& names) {
    for (const std::string& name : names) {
        if (actions.loop(world, id, name, time)) {
            return name;
        }
    }
    return {};
}

std::string first_of(sim::World& world, NpcActions& actions, sim::EntityId id, const std::vector<std::string>& names) {
    for (const std::string& name : names) {
        if (actions.has(world, id, name)) {
            return name;
        }
    }
    return {};
}

// TASK_CIRCLE_ENEMY's direction (0x102b59e0), against the facing: toward the
// player when more than 32 units too far, away when as much too near, else
// across; to either side.
float circle_angle(float distance, float wanted, std::mt19937& rng) {
    const float side = whole(rng, 0, 1) ? 1.0f : -1.0f;
    if (wanted + 32.0f < distance) {
        return side * uniform(rng, 30.0f, 45.0f);
    }
    if (wanted - 32.0f > distance) {
        return side * uniform(rng, 170.0f, 179.0f);
    }
    return side * uniform(rng, 80.0f, 120.0f);
}

} // namespace

std::vector<std::string> activity_chain(std::string_view activity, std::string_view suffix) {
    std::vector<std::string> out;
    const std::string base(activity);
    out.push_back(base + "_" + std::string(suffix));
    if (suffix == "CHANG_BLADE") {
        out.push_back(base + "_KATANA");
    } else if (suffix == "CHANG_CLAW") {
        out.push_back(base + "_CLAWS");
    }
    const bool two = suffix == "SLEDGEHAMMER" || suffix == "BUSHHOOK";
    out.push_back(base + (two ? "_MELEESHARED_TWOHAND" : "_MELEESHARED_ONEHAND"));
    out.push_back(base);
    return out;
}

void NpcCombat::brawl_leave(sim::EntityId id, Fighter& f) {
    places_.remove(id);
    for (auto& [foe, places] : npc_places_) {
        places.remove(id);
    }
    f.brain.placed = false;
    f.brain.doing = Brawl::None;
}

bool NpcCombat::friend_between(sim::World& world, sim::EntityId id, const sim::Entity& e, const formats::Vec3& target,
                               float length) const {
    // The original sweeps a box twice the hull's width from its middle to
    // the player's and asks whether it meets a character it does not hate
    // (0x102a11d0): here, the other fighters by where they stand, but its
    // own foe and those it hates.
    const auto mine = fighters_.find(id);
    const sim::EntityId foe = mine == fighters_.end() ? sim::kNoEntity : mine->second.foe;
    const formats::Vec3 at = e.position();
    const float dx = target[0] - at[0], dy = target[1] - at[1];
    const float flat = std::hypot(dx, dy);
    if (flat < 1.0f) {
        return false;
    }
    for (const auto& [other, of] : fighters_) {
        const sim::Entity* o = world.entity(other);
        const sim::Character* c = world.character(other);
        if (other == id || other == foe || !of.hostile || !o || o->hidden() || o->removed() || !c || sim::dead(*c) ||
            hates(world, id, other)) {
            continue;
        }
        const formats::Vec3 p = o->position();
        if (std::abs(p[2] - at[2]) > 72.0f) {
            continue;
        }
        const float along = ((p[0] - at[0]) * dx + (p[1] - at[1]) * dy) / flat;
        const float across = std::abs((p[0] - at[0]) * dy - (p[1] - at[1]) * dx) / flat;
        if (along > 0.0f && along < std::min(flat, length) && across < 45.0f) {
            return true;
        }
    }
    return false;
}

const MeleeAttack* NpcCombat::pick_attack(sim::World& world, sim::EntityId id, const Fighter& f, const sim::Entity& e,
                                          const formats::Vec3& target, std::mt19937& rng) const {
    // ChooseMeleeAttackSequence (0x10347180), as it goes for an NPC: of its
    // weapon's attacks, those made from this distance (the attacker's
    // origin to the victim's middle, over the ground), whose own movement
    // nothing but the victim stops (by more than 8 units), and whose swing
    // passes through where the victim stands, taken as straight ahead; one
    // of them by their weights.
    const formats::Vec3 at = e.position();
    const float flat = std::hypot(target[0] - at[0], target[1] - at[1]);
    const float dz = target[2] - at[2];
    const float yaw = e.yaw() / kDegrees;
    std::vector<const MeleeAttack*> fit;
    int total = 0;
    for (const std::size_t index : f.brain.attacks) {
        const MeleeAttack& a = f.moves.ground()[index];
        if (flat < a.range[0] || flat > a.range[1]) {
            continue;
        }
        // (Its movement ends at the victim, which stops it: what lies
        // beyond them does not count.)
        const float way = std::min(a.travel, std::max(flat - 29.0f, 0.0f));
        if (way > 8.0f) {
            const formats::Vec3 from{at[0], at[1], at[2] + 2.0f};
            const formats::Vec3 to{from[0] + std::cos(yaw) * way, from[1] + std::sin(yaw) * way, from[2]};
            const sim::NpcHull hull = sim::npc_hull(e); // (A runner's, out of its pipe.)
            const sim::Trace t = world.trace(from, to, hull.mins, hull.maxs, kWorld, id);
            if (t.start_solid || (1.0f - t.fraction) * way > 8.0f || friend_between(world, id, e, target, way)) {
                continue;
            }
        }
        bool swept = a.sweep.empty();
        for (const auto& box : a.sweep) {
            if (box[0] < flat + 16.0f && box[3] > flat - 16.0f && box[1] < 16.0f && box[4] > -16.0f && box[2] < dz + 72.0f &&
                box[5] > dz) {
                swept = true;
                break;
            }
        }
        if (!swept) {
            continue;
        }
        fit.push_back(&a);
        total += std::max(a.weight, 0);
    }
    if (fit.empty()) {
        return nullptr;
    }
    // ChooseSequenceFromList (0x10348100).
    if (fit.size() == 1) {
        return fit.front();
    }
    if (total < 1) {
        return fit[static_cast<std::size_t>(whole(rng, 0, static_cast<int>(fit.size()) - 1))];
    }
    int r = whole(rng, 0, total - 1);
    for (const MeleeAttack* a : fit) {
        r -= std::max(a->weight, 0);
        if (r < 0) {
            return a;
        }
    }
    return fit.back();
}

std::optional<float> NpcCombat::brawl_think(sim::World& world, NpcActions& actions, const Foe& player,
                                            sim::EntityId id, Fighter& f, sim::Entity& e, float time, std::mt19937& rng) {
    Brain& b = f.brain;
    const auto& ground = f.moves.ground();
    if (!b.ready) {
        // An NPC's attacks are those answering no movement key (the
        // sequence's attack directions -1: tireiron_attack_slash, where
        // the player's is tireiron_attack_slash2), made from the distances
        // they name.
        b.ready = true;
        for (const bool npc_only : {true, false}) {
            for (std::size_t i = 0; i < ground.size(); ++i) {
                if (ground[i].range[1] > 0.0f && (!npc_only || ground[i].directions < 0)) {
                    b.attacks.push_back(i);
                }
            }
            if (!b.attacks.empty()) {
                break;
            }
        }
        b.least = 1e9f;
        b.most = 0.0f;
        for (const std::size_t i : b.attacks) {
            b.least = std::min(b.least, ground[i].range[0]);
            b.most = std::max(b.most, ground[i].range[1]);
        }
        if (b.attacks.empty()) {
            b.least = 0.0f;
        }
    }
    const formats::Vec3 at = e.position(), target = player.feet();
    const float dx = target[0] - at[0], dy = target[1] - at[1], dz = target[2] - at[2];
    const float flat = std::hypot(dx, dy);
    const float distance = std::sqrt(flat * flat + dz * dz); // m_flEnemyDist.
    const float off = std::remainder(std::atan2(dy, dx) * kDegrees - e.yaw(), 360.0f);
    const bool facing = std::cos(off / kDegrees) > 0.7f;
    const auto distance_of = [&](sim::EntityId m) {
        const sim::Entity* o = world.entity(m);
        if (!o) {
            return 20000.0f;
        }
        const formats::Vec3 p = o->position();
        return std::sqrt((p[0] - target[0]) * (p[0] - target[0]) + (p[1] - target[1]) * (p[1] - target[1]) +
                         (p[2] - target[2]) * (p[2] - target[2]));
    };

    // The melee weapon's attack condition (0x103ea7e0). Attacks that name
    // no distances are made from within reach, as before.
    enum class Cond { None, CanAttack, TooFarForMelee, TooFarToAttack, NotFacing, TooClose } cond = Cond::None;
    const MeleeAttack* attack = nullptr;
    if (player.player && time < no_attack_until_) {
        // The player is knocked back, or just up again: no attack begins.
    } else if (b.attacks.empty()) {
        b.most = kReach + 16.0f;
        if (facing && flat <= b.most && !ground.empty()) {
            attack = &ground[static_cast<std::size_t>(whole(rng, 0, static_cast<int>(ground.size()) - 1))];
        }
    } else if (facing) {
        attack = pick_attack(world, id, f, e, target, rng);
    }
    if (attack) {
        cond = Cond::CanAttack;
    } else if (distance > std::max(b.most * 1.2f, 256.0f)) {
        cond = Cond::TooFarForMelee;
    } else if (distance > b.most) {
        cond = Cond::TooFarToAttack;
    } else if (!facing) {
        cond = Cond::NotFacing;
    } else if (distance < b.least) {
        cond = Cond::TooClose;
    }
    const bool can = cond == Cond::CanAttack;
    const bool far = cond == Cond::TooFarForMelee || cond == Cond::TooFarToAttack;

    // The Chang brothers' own choice has no step back and no leaving; nor
    // has a runner's (its GatherConditions, 0x103c35a0, clears
    // COND_SHOULD_STEPBACK and COND_SHOULD_KICK; it never asks whether it
    // must leave).
    const bool brother = f.throws;
    const bool runner = sim::tzimisce_runner_class(e.classname());
    const std::string stepback = brother || runner
                                     ? std::string()
                                     : first_of(world, actions, id, activity_chain("ACT_STEPBACK", f.suffix));
    const bool think = time >= b.next_think;
    if (think) {
        b.next_think = time + 0.1f;
        // GatherMeleeConditions (0x102b2570): the step back, once it has
        // attacked since the last one or 3 s have passed, a time in five
        // while the player is too close, or a time in eleven with nothing
        // to do in reach.
        b.stepback = false;
        if (b.placed && !stepback.empty() && (b.last_stepback < b.last_attack || time > b.last_stepback + 3.0f)) {
            if ((cond == Cond::TooClose && whole(rng, 0, 99) < 20) || (!far && !can && whole(rng, 0, 10) == 0)) {
                b.stepback = true;
            }
        }
    }

    // A combat move (TASK_MELEE_CIRCLE_ENEMY, TASK_CIRCLE_ENEMY): its
    // direction against the facing, for the schedule's wait. Room for it is
    // asked first (0x102a1650): 40 units a second ahead and 64 to the side,
    // for the wait.
    const std::vector<std::string> move_names = activity_chain("ACT_COMBATMOVE", f.suffix);
    const auto can_move = [&](float angle) {
        if (first_of(world, actions, id, move_names).empty()) {
            return false;
        }
        const float yaw = e.yaw() / kDegrees, a = angle / kDegrees;
        const float ahead = std::cos(a) * 40.0f * b.wait, side = std::sin(a) * 64.0f * b.wait;
        const formats::Vec3 from{at[0], at[1], at[2] + 2.0f};
        const formats::Vec3 to{from[0] + std::cos(yaw) * ahead + std::sin(yaw) * side,
                               from[1] + std::sin(yaw) * ahead - std::cos(yaw) * side, from[2]};
        const sim::NpcHull hull = sim::npc_hull(e);
        const sim::Trace t = world.trace(from, to, hull.mins, hull.maxs, kWorld | sim::contents::Monster, id);
        if (t.start_solid || t.fraction < 1.0f) {
            return false;
        }
        const sim::Trace floor =
            world.trace(to, {to[0], to[1], to[2] - kFloorBelow}, hull.mins, hull.maxs, kWorld, id);
        return floor.fraction < 1.0f;
    };
    const auto start_move = [&](float angle) {
        b.angle = angle;
        b.move_until = time + b.wait;
        const auto info = actions.sequence(world, id, first_of(world, actions, id, move_names));
        b.cycle = info && info->duration > 0.05f ? info->duration : 1.0f;
        b.cycle_end = time + b.cycle;
    };
    // Round the player, away from the other in the melee (the manager's
    // side, 0x1025df40), 80 to 120 degrees off the facing; the other way if
    // there is no room.
    const auto melee_move = [&] {
        int side = places_of(f).spread(id, target, [&](sim::EntityId m) {
            const sim::Entity* o = world.entity(m);
            return o ? o->position() : formats::Vec3{};
        });
        if (side == 0) {
            side = whole(rng, 0, 1) ? 1 : -1;
        }
        for (int attempt = 0; attempt < 2; ++attempt, side = -side) {
            const float angle = static_cast<float>(side) * uniform(rng, 80.0f, 120.0f);
            if (can_move(angle)) {
                start_move(angle);
                return true;
            }
        }
        return false;
    };
    const auto circle_move = [&](float wanted) {
        for (int attempt = 0; attempt < 2; ++attempt) {
            const float angle = circle_angle(flat, wanted, rng);
            if (can_move(angle)) {
                start_move(angle);
                return true;
            }
        }
        return false;
    };

    // What it does: over, or cut short by what it sees (a schedule's
    // interrupts, looked at as its conditions are gathered).
    bool over = false;
    bool advance_next = false; // The circle round a friend failed: it advances.
    switch (b.doing) {
    case Brawl::None:
    case Brawl::Attack:   // Played out: here only once it is.
    case Brawl::Stepback:
        over = true;
        break;
    case Brawl::Idle:
        // (Cut short by a condition come up since it was chosen. The
        // original's schedule is cut short by one that holds, so with the
        // player too close it starts over ten times a second, each time to
        // either side: OpenBL lets the move run.)
        if (think && static_cast<int>(cond) != b.chose_in && (can || far || cond == Cond::TooClose)) {
            over = true;
        } else if (time >= b.cycle_end) {
            // A move ends with its sequence's cycle, once its time is up
            // (or a step back is wanted); then the next of the four.
            if (time >= b.move_until || b.stepback) {
                if (--b.moves <= 0) {
                    over = true;
                } else if (!melee_move()) {
                    b.doing = Brawl::StandStill;
                    b.until = time + 0.5f;
                }
            } else {
                b.cycle_end += b.cycle;
            }
        }
        break;
    case Brawl::StandStill:
        over = time >= b.until ||
               (think && (b.stepback || (static_cast<int>(cond) != b.chose_in && (can || far || cond == Cond::TooClose))));
        break;
    case Brawl::CircleAdvance:
        if (think && (can || cond == Cond::TooFarForMelee)) {
            over = true;
        } else if (time >= b.move_until) {
            if (--b.moves <= 0) {
                over = true;
            } else if (!circle_move(16.0f)) {
                over = advance_next = true;
            }
        }
        break;
    case Brawl::Advance:
        over = flat <= b.tolerance + 8.0f || time >= b.until || (think && can);
        break;
    case Brawl::AdvanceSlow:
        over = flat <= kTouching || distance > b.outside || (think && can);
        break;
    case Brawl::WaitCircle:
        if (time >= b.cycle_end) {
            if (time >= b.move_until) {
                over = true;
            } else {
                b.cycle_end += b.cycle;
            }
        }
        break;
    case Brawl::WaitCheer:
        over = time >= b.until || (b.inside > 0.0f && distance < b.inside);
        break;
    case Brawl::WaitAdvance:
        over = flat <= b.tolerance + 8.0f;
        break;
    case Brawl::WaitStill:
        over = time >= b.until || (b.breaks && think && can);
        break;
    case Brawl::AdvanceNear:
        over = flat <= b.tolerance + 8.0f || time >= b.until;
        break;
    }
    const auto running = [&]() -> std::optional<float> {
        return b.doing == Brawl::Advance || b.doing == Brawl::WaitAdvance || b.doing == Brawl::AdvanceNear
                   ? std::optional(b.tolerance)
                   : std::nullopt;
    };
    if (!over) {
        return running();
    }
    if (b.doing == Brawl::AdvanceNear && flat <= b.tolerance + 8.0f) {
        // The run's schedule goes on: facing the player, its idle played
        // once through (TASK_PLAY_SEQUENCE_FACE_ENEMY ACT_IDLE; OpenBL's
        // the model's first ACT_IDLE, not one by the weights).
        const auto idle = actions.sequence(world, id, "ACT_IDLE");
        b.until = time + (idle && idle->duration > 0.05f ? idle->duration : 1.0f);
        b.breaks = false;
        b.cheer = "ACT_IDLE";
        b.doing = Brawl::WaitStill;
        return std::nullopt;
    }

    // Its own SelectSchedule first (game::Andrei's): a move of its own.
    if (chooser_ && chooser_(id)) {
        ++b.choices;
        b.doing = Brawl::None;
        return std::nullopt;
    }
    // The next choice (SelectScheduleMeleeCombat).
    const Brawl was = b.doing;
    ++b.choices;
    b.blocked = false;
    b.chose_in = static_cast<int>(cond);
    const auto begin = [&](Brawl doing, std::string_view what) {
        b.doing = doing;
        if (doing != was) {
            log_.push_back(name_of(e) + " " + std::string(what));
        }
    };
    const auto cheer = [&](bool near_ends) {
        // TASK_MELEE_CHEER (0x102a7185): its idle or its fidget, for 1 to
        // 3 s; the first of the two schedules ends when the player comes
        // within the combat move distance less 64.
        b.until = time + 1.0f + uniform(rng, 0.0f, 2.0f);
        b.inside = near_ends ? kCombatMove - 64.0f : 0.0f;
        b.cheer = whole(rng, 0, 1) == 0 ? "ACT_IDLE" : "ACT_FIDGET";
        begin(Brawl::WaitCheer, "waits its turn, standing by");
    };
    const auto wait_out = [&] {
        // No place: it runs up to circling distance from farther than 200
        // units beyond it; else it stands by, three times in four for a
        // human not nearer than that distance, or circles there.
        if (distance > kCombatMove + 200.0f) {
            b.tolerance = kCombatMove + uniform(rng, 0.0f, 64.0f);
            begin(Brawl::WaitAdvance, "waits its turn, coming nearer");
        } else if (!brother && whole(rng, 0, 99) >= 25 && distance >= kCombatMove) {
            cheer(true);
        } else {
            b.wait = 1.0f + uniform(rng, 0.0f, 2.0f);
            if (circle_move(kCombatMove)) {
                begin(Brawl::WaitCircle, "waits its turn, circling");
            } else {
                cheer(false);
            }
        }
    };
    // A runner's wait where the others circle (its StartTask and RunTask
    // for TASK_MELEE_CIRCLE_ENEMY, TASK_CIRCLE_ENEMY and _FULLCYCLE): its
    // idle, turned to face the player, until the wait is out.
    const auto stand_wait = [&](float seconds, bool breaks, std::string_view what) {
        b.until = time + seconds;
        b.breaks = breaks;
        b.cheer = "ACT_IDLE";
        begin(Brawl::WaitStill, what);
    };
    // About to wait or idle (SCHED_TROIKA_MELEE_IDLE, ..._WAIT_FOR_MELEE,
    // ..._WAIT_FOR_MELEE_ADVANCE), a runner farther than 256 units over the
    // ground runs at the player instead
    // (SCHED_VTZIMISCERUNNER_ADVANCE_ON_POTENTIAL_ENEMY, uninterrupted).
    const auto runner_near = [&] {
        if (flat <= kRunnerNear) {
            return false;
        }
        b.tolerance = kRunnerNear;
        b.until = time + kRunnerNearGiveUp;
        begin(Brawl::AdvanceNear, "runs nearer");
        return true;
    };
    if (!b.placed) {
        // CanEnterMelee (0x10385ab0): a place of its own, a free one, or
        // that of one farther from the player. (A runner's asks the
        // manager alone, 0x103c3960: no frenzy, no timers.)
        const std::vector<sim::EntityId> before = places_of(f).members();
        b.placed = places_of(f).add(id, distance_of);
        if (!b.placed && runner) {
            // No place: from more than 200 units beyond circling distance
            // it runs up to it and up to 128 more (its own
            // SCHED_VTZIMISCERUNNER_WAIT_FOR_MELEE_ADVANCE), else it stands
            // 1 to 3 s.
            if (!runner_near()) {
                if (distance > kCombatMove + 200.0f) {
                    b.tolerance = kCombatMove + uniform(rng, 0.0f, 128.0f);
                    begin(Brawl::WaitAdvance, "waits its turn, coming nearer");
                } else {
                    stand_wait(1.0f + uniform(rng, 0.0f, 2.0f), false, "waits its turn, standing by");
                }
            }
            return running();
        }
        if (!b.placed) {
            wait_out();
            return running();
        }
        log_.push_back(name_of(e) + " takes a place in the melee");
        for (const sim::EntityId m : before) {
            if (!places_of(f).member(m)) {
                if (const sim::Entity* o = world.entity(m)) {
                    log_.push_back(name_of(*o) + " loses its place in the melee");
                }
            }
        }
    } else if (!brother && !runner &&
               ((distance >= kCombatMove * 2.0f && !places_of(f).has_room()) || !places_of(f).member(id))) {
        // MustLeaveMelee (0x10385d70), for one with no gun to turn to: 200
        // units off with the places full, or its place taken.
        places_of(f).remove(id);
        b.placed = false;
        log_.push_back(name_of(e) + " leaves the melee");
        if (distance >= kCombatMove * 2.0f) {
            b.tolerance = kCombatMove + uniform(rng, 0.0f, 64.0f);
            begin(Brawl::WaitAdvance, "waits its turn, coming nearer");
        } else {
            b.wait = 1.0f + uniform(rng, 0.0f, 2.0f);
            if (circle_move(kCombatMove)) {
                begin(Brawl::WaitCircle, "waits its turn, circling");
            } else {
                cheer(false);
            }
        }
        return running();
    }
    if (b.stepback && !stepback.empty() && actions.play(world, id, {stepback}, time)) {
        b.last_stepback = time;
        b.stepback = false;
        begin(Brawl::Stepback, "steps back");
        return std::nullopt;
    }
    if (can) {
        // SCHED_TROIKA_MELEE_ATTACK1: the attack, its own movement carrying
        // it; the next may follow as it ends (the weapon's next attack time
        // is the swing's end, 0x103e9e00).
        f.fighter.start(*attack, time);
        actions.play(world, id, {attack->label}, time);
        if (runner) {
            sim::play_runner_exert(world, id); // (TASK_MELEE_ATTACK1's start.)
        }
        if (!sim::play_item_sound(world, e.value("additionalequipment"), "attack_npc", id)) {
            sim::play_item_sound(world, e.value("additionalequipment"), "swish", id);
        }
        b.last_attack = time;
        b.doing = Brawl::Attack;
        log_.push_back(name_of(e) + " attacks from " + std::to_string(static_cast<int>(flat)) + " units (" + attack->label + ")");
        return std::nullopt;
    }
    // A player above or below for 3 to 4 s: it runs at them.
    bool climb = false;
    if (std::abs(dz) > 64.0f) {
        if (b.high_at < 0.0f) {
            b.high_at = time + uniform(rng, 3.0f, 4.0f);
        } else if (time >= b.high_at) {
            climb = true;
        }
    } else {
        b.high_at = -1.0f;
    }
    if (!far && runner) {
        // A runner's SCHED_TROIKA_MELEE_IDLE is always the standing one
        // (its TranslateSchedule, 0x103c3560).
        if (!runner_near()) {
            b.until = time + 0.5f;
            begin(Brawl::StandStill, "stands facing the player");
        }
        return running();
    }
    if (!far) {
        // In reach with nothing to strike with yet: SCHED_TROIKA_MELEE_IDLE,
        // four combat moves of half a second to a second.
        b.wait = 0.5f + uniform(rng, 0.0f, 0.5f);
        b.moves = 4;
        if (melee_move()) {
            begin(Brawl::Idle, "moves about the player");
        } else {
            b.until = time + 0.5f;
            begin(Brawl::StandStill, "stands facing the player");
        }
        return std::nullopt;
    }
    if (!advance_next && friend_between(world, id, e, target, flat)) {
        if (runner) {
            // SCHED_TROIKA_MELEE_CIRCLE_ADVANCE_NR's two circlings, each a
            // wait of 0.5 to 1 s standing, until it can strike.
            stand_wait(2.0f * (0.5f + uniform(rng, 0.0f, 0.5f)), true, "waits for a friend in its way");
            return std::nullopt;
        }
        if (brother) {
            b.blocked = true; // His own teleport (game::ChangBrothers); he advances until it takes him.
        } else {
            b.wait = 0.5f + uniform(rng, 0.0f, 0.5f);
            b.moves = 2;
            if (circle_move(16.0f)) {
                begin(Brawl::CircleAdvance, "goes round a friend in its way");
                return std::nullopt;
            }
        }
    }
    if (distance >= kCombatMove || climb) {
        // SCHED_TROIKA_MELEE_ADVANCE_NR: at a run to within the combat move
        // distance less up to 64, for 2 to 3 s at most.
        b.tolerance = kCombatMove - uniform(rng, 0.0f, 64.0f);
        b.until = time + 2.0f + uniform(rng, 0.0f, 1.0f);
        begin(Brawl::Advance, "runs up");
    } else {
        // ..._ADVANCE_SLOW_NR: closing in at the combat move's pace, unless
        // the player gets beyond twice that distance and up to 64.
        b.outside = kCombatMove * 2.0f + uniform(rng, 0.0f, 64.0f);
        begin(Brawl::AdvanceSlow, "closes in");
    }
    return running();
}

void NpcCombat::brawl_act(sim::World& world, NpcActions& actions, const Foe& player, sim::EntityId id, Fighter& f,
                          sim::Entity& e, float time, float dt) {
    Brain& b = f.brain;
    {
        // In the player's own space (each moved into the other): out of
        // it, straight away from them. OpenBL's.
        const formats::Vec3 at = e.position(), target = player.feet();
        const float ax = at[0] - target[0], ay = at[1] - target[1];
        const float flat = std::hypot(ax, ay);
        if (flat < 27.0f && std::abs(at[2] - target[2]) < 72.0f) {
            const float yaw = e.yaw() / kDegrees;
            const float ux = flat > 0.5f ? ax / flat : -std::cos(yaw), uy = flat > 0.5f ? ay / flat : -std::sin(yaw);
            walk(world, e, ux * 80.0f * dt, uy * 80.0f * dt);
        }
    }
    const std::vector<std::string> move_names = activity_chain("ACT_COMBATMOVE", f.suffix);
    const auto step = [&](float angle) {
        // The combat move: its sequence blended to the direction, at its
        // pace, the facing kept on the player.
        const std::string name = loop_first(world, actions, id, time, move_names);
        if (name.empty()) {
            return;
        }
        // A new direction is turned to, not jumped to (but from standing).
        if (time - b.stepped > 0.25f) {
            b.going = angle;
        } else {
            const float turn = std::remainder(angle - b.going, 360.0f);
            b.going = std::remainder(b.going + std::clamp(turn, -kVeer * dt, kVeer * dt), 360.0f);
        }
        b.stepped = time;
        actions.set_move_yaw(id, b.going);
        const float speed = std::max(actions.ground_speed(world, id, name, b.going), 20.0f);
        const float heading = (e.yaw() - b.going) / kDegrees;
        walk(world, e, std::cos(heading) * speed * dt, std::sin(heading) * speed * dt);
    };
    switch (b.doing) {
    case Brawl::Idle:
    case Brawl::CircleAdvance:
    case Brawl::WaitCircle:
        step(b.angle);
        break;
    case Brawl::AdvanceSlow: {
        const formats::Vec3 at = e.position(), target = player.feet();
        const float off = std::remainder(std::atan2(target[1] - at[1], target[0] - at[0]) * kDegrees - e.yaw(), 360.0f);
        if (std::abs(off) < 90.0f && std::hypot(target[0] - at[0], target[1] - at[1]) > kTouching) {
            step(0.0f);
        }
        break;
    }
    case Brawl::WaitCheer:
        if (loop_first(world, actions, id, time, {b.cheer + "_" + f.suffix, b.cheer, "ACT_IDLE_" + f.suffix, "ACT_IDLE"}).empty()) {
            actions.stop(world, id);
        }
        break;
    case Brawl::StandStill:
        loop_first(world, actions, id, time, {"ACT_READY_" + f.suffix, "ACT_IDLE_" + f.suffix, "ACT_IDLE"});
        break;
    case Brawl::WaitStill:
        if (!actions.loop(world, id, b.cheer, time)) {
            actions.stop(world, id);
        }
        break;
    default:
        break;
    }
}

} // namespace openbl::game
