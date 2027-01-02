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
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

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

// How fast NPC `id`'s melee attacks go: by its Active_Celerity, 1.19 to 2.5
// times (+0x1488, 0x103ea21a), which scripts give it (SetScriptedDiscipline).
// Its walk and its shots do not.
float attack_pace(sim::World& world, sim::EntityId id) {
    const sim::Character* c = world.character(id);
    return c && c->any_active_discipline() ? sim::celerity_rate(*c) : 1.0f;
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

// Whether `e` has room for a combat move at `angle` against its facing for
// `wait` seconds (0x102a1650): 40 units a second ahead and 64 to the side,
// with a floor there.
bool room_to_move(const sim::World& world, sim::EntityId id, const sim::Entity& e, float angle, float wait) {
    const formats::Vec3 at = e.position();
    const float yaw = e.yaw() / kDegrees, a = angle / kDegrees;
    const float ahead = std::cos(a) * 40.0f * wait, side = std::sin(a) * 64.0f * wait;
    const formats::Vec3 from{at[0], at[1], at[2] + 2.0f};
    const formats::Vec3 to{from[0] + std::cos(yaw) * ahead + std::sin(yaw) * side,
                           from[1] + std::sin(yaw) * ahead - std::cos(yaw) * side, from[2]};
    const sim::NpcHull hull = sim::npc_hull(e);
    const sim::Trace t = world.trace(from, to, hull.mins, hull.maxs, kWorld | sim::contents::Monster, id);
    if (t.start_solid || t.fraction < 1.0f) {
        return false;
    }
    const sim::Trace floor = world.trace(to, {to[0], to[1], to[2] - kFloorBelow}, hull.mins, hull.maxs, kWorld, id);
    return floor.fraction < 1.0f;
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
        // (Zygaena's claw strikes one against him too: *OpenBL's*, below.)
        const bool against = sim::hengeyokai_class(e.classname()) && a.range[0] <= f.brain.least;
        if ((flat < a.range[0] && !against) || flat > a.range[1]) {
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
        std::vector<const MeleeAttack*> made;
        for (const std::size_t i : b.attacks) {
            b.least = std::min(b.least, ground[i].range[0]);
            b.most = std::max(b.most, ground[i].range[1]);
            made.push_back(&ground[i]);
        }
        if (b.attacks.empty()) {
            b.least = 0.0f;
        }
        b.middle = melee_middle(made, b.least, b.most);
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
    // *OpenBL's:* Zygaena (and Prelude I's beast) keeps at the enemy: no step
    // back (his takes 2.7 s), his claw from against them, and closing in
    // while they are knocked down. As in the original he struck every 5 s or
    // so, and one that stood against him hardly at all.
    const bool hengeyokai = sim::hengeyokai_class(e.classname());
    // (Nor does one begin while the player's Presence has it hold back, OpenBL's.)
    const bool victim_open = (!player.player || time >= no_attack_until_) && time >= b.next_attack;
    enum class Cond { None, CanAttack, TooFarForMelee, TooFarToAttack, NotFacing, TooClose } cond = Cond::None;
    const MeleeAttack* attack = nullptr;
    if (!victim_open) {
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
    } else if (hengeyokai && !victim_open && distance > kCombatMove) {
        cond = Cond::TooFarToAttack; // Closing in on the player knocked down, to strike as they are up.
    } else if (!facing) {
        cond = Cond::NotFacing;
    } else if (distance < b.least) {
        cond = Cond::TooClose;
    } else if (victim_open && b.middle > 0.0f) {
        // Between its attacks' distances (Zygaena's claw and his charge), or
        // the way of each blocked: it closes in, unless all but touching.
        cond = distance < b.middle * 0.25f ? Cond::TooClose : Cond::TooFarToAttack;
    }
    // The Gargoyle's GatherConditions (0x10378df0): within 50 units on the
    // ground nobody is too close for him, nor does he step back from them; he
    // asks for no place in the melee and never leaves it
    // (docs/scripting/gargoyle.md#his-fight).
    const bool stone = sim::gargoyle_class(e.classname());
    if (stone) {
        b.placed = true;
        if (flat < 50.0f && cond == Cond::TooClose) {
            cond = Cond::None;
        }
    }
    const bool can = cond == Cond::CanAttack;
    const bool far = cond == Cond::TooFarForMelee || cond == Cond::TooFarToAttack;

    // The Chang brothers' own choice has no step back and no leaving; nor
    // has a runner's (its GatherConditions, 0x103c35a0, clears
    // COND_SHOULD_STEPBACK and COND_SHOULD_KICK; it never asks whether it
    // must leave).
    const bool brother = f.throws;
    const bool runner = sim::tzimisce_runner_class(e.classname());
    const std::string stepback = brother || runner || hengeyokai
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
        if (b.placed && !stepback.empty() && !(stone && flat < 50.0f) && (b.last_stepback < b.last_attack || time > b.last_stepback + 3.0f)) {
            if ((cond == Cond::TooClose && whole(rng, 0, 99) < 20) || (!far && !can && whole(rng, 0, 10) == 0)) {
                b.stepback = true;
            }
        }
    }

    // A combat move (TASK_MELEE_CIRCLE_ENEMY, TASK_CIRCLE_ENEMY): its
    // direction against the facing, for the schedule's wait. Room for it is
    // asked first (room_to_move).
    const std::vector<std::string> move_names = activity_chain("ACT_COMBATMOVE", f.suffix);
    const auto can_move = [&](float angle) {
        return !first_of(world, actions, id, move_names).empty() && room_to_move(world, id, e, angle, b.wait);
    };
    const auto start_move = [&](float angle, bool melee) {
        b.angle = angle;
        b.move_until = time + b.wait / (melee ? 1.0f : own_quickness(e));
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
                start_move(angle, true);
                return true;
            }
        }
        return false;
    };
    const auto circle_move = [&](float wanted) {
        for (int attempt = 0; attempt < 2; ++attempt) {
            const float angle = circle_angle(flat, wanted, rng);
            if (can_move(angle)) {
                start_move(angle, false);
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
    case Brawl::Dodge:
    case Brawl::Guard:
    case Brawl::Block:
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
    // COND_SHOULD_BLOCK interrupts the melee's idles, advances and waits
    // (their schedules' interrupts), as its conditions are gathered.
    if (think && b.block_due && b.doing != Brawl::AdvanceNear) {
        over = true;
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

    // The conditions the notice set are read by this choice, then cleared
    // as the schedule it picks begins (SetSchedule, 0x10280e50, clears them
    // all), whatever it picks.
    const bool dodge_due = std::exchange(b.dodge_due, false);
    const bool block_due = std::exchange(b.block_due, false);
    // Its own SelectSchedule first (game::Andrei's): a move of its own.
    if (chooser_ && chooser_(id)) {
        ++b.choices;
        b.doing = Brawl::None;
        return std::nullopt;
    }
    // The next choice (SelectScheduleMeleeCombat).
    const Brawl was = b.doing;
    ++b.choices;
    b.countering = false;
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
    // One with a gun besides (docs/scripting/melee.md#the-second-weapon).
    const bool gun = !brother && !runner && spare(world, id) == Spare::Ranged;
    const bool yukie = e.classname() == "npc_VYukie";
    if (gun && !b.placed && !yukie && (time < f.no_melee_until || distance > kCombatMove * 2.0f)) {
        wait_out(); // It asks for no place from this far, nor so soon after its last.
        return running();
    }
    if (gun && b.placed && f.melee_until && time >= *f.melee_until) {
        // MustLeaveMelee: its time in the melee is up.
        to_gun(id, f, time, rng);
        return std::nullopt;
    }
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
        if (gun) {
            f.melee_until = time + uniform(rng, yukie ? kYukieForMin : kMeleeForMin, yukie ? kYukieForMax : kMeleeForMax);
        }
        for (const sim::EntityId m : before) {
            if (!places_of(f).member(m)) {
                if (const sim::Entity* o = world.entity(m)) {
                    log_.push_back(name_of(*o) + " loses its place in the melee");
                }
            }
        }
    } else if (!brother && !runner && !gun && !stone &&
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
    // COND_SHOULD_DODGE: warned of a blow while busy, the dodge now;
    // COND_SHOULD_BLOCK, the guard.
    if (dodge_due && dodge_start(world, actions, id, f, e, time)) {
        return std::nullopt;
    }
    if (block_due && guard_start(world, actions, id, f, e, time)) {
        return std::nullopt;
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
        const float quick = attack_pace(world, id);
        f.fighter.start(*attack, time, quick);
        actions.play(world, id, {attack->label}, time, std::nullopt, true, quick);
        if (runner) {
            sim::play_runner_exert(world, id); // (TASK_MELEE_ATTACK1's start.)
        }
        if (!sim::play_item_sound(world, e.value("additionalequipment"), "attack_npc", id)) {
            sim::play_item_sound(world, e.value("additionalequipment"), "swish", id);
        }
        b.last_attack = time;
        // *OpenBL's:* under the player's Presence it waits a part of the
        // swing's own length after it (Character::presence_pace).
        if (const sim::Character* c = world.character(id); c && c->presence_pace > 1.0f) {
            const auto info = actions.sequence(world, id, attack->label);
            b.next_attack = time + (info && info->duration > 0.05f ? info->duration : 1.0f) / quick * c->presence_pace;
        }
        b.doing = Brawl::Attack;
        log_.push_back(name_of(e) + " attacks from " + std::to_string(static_cast<int>(flat)) + " units (" + attack->label + ")");
        return std::nullopt;
    }
    // Unable to move on the ground (set_rooted): it stands facing them
    // (OpenBL's, for the moves' schedules failing).
    if (rooted_ && rooted_(id)) {
        b.until = time + 0.5f;
        begin(Brawl::StandStill, "stands facing the player");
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
    // One with a gun turns to it when its enemy is too far for the melee,
    // out of its reach above or below, or its run up took too long
    // (COND_TOO_FAR_FOR_MELEE, COND_INTERRUPT_TIME; 0x10386176).
    if (gun && (climb || cond == Cond::TooFarForMelee || (was == Brawl::Advance && time >= b.until))) {
        to_gun(id, f, time, rng);
        return std::nullopt;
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

void NpcCombat::combat_step(sim::World& world, NpcActions& actions, sim::EntityId id, Fighter& f, sim::Entity& e,
                            const std::vector<std::string>& names, float angle, float time, float dt) {
    Brain& b = f.brain;
    // The combat move: its sequence blended to the direction, at its
    // pace, the facing kept on the player.
    const std::string name = loop_first(world, actions, id, time, names);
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
}

bool NpcCombat::clear_shot_think(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id, Fighter& f,
                                 sim::Entity& e, float time, float dt, std::mt19937& rng) {
    Fighter::Line& l = f.line;
    if (time >= l.blocked_until) {
        l.move_until = l.stand_until = -1; // His shot is clear, which ends either schedule.
        return false;
    }
    // Moving, he keeps his gun on them: TASK_CIRCLE_ENEMY's combat move, or
    // with none the walk (0x102a6cf6), which is every gun's: the shipped
    // models have combat moves for melee weapons alone.
    const std::vector<std::string> names{"ACT_COMBATMOVE_" + f.suffix, "ACT_COMBATMOVE", "ACT_WALK_" + f.suffix,
                                         "ACT_WALK"};
    if (time < l.move_until) {
        combat_step(world, actions, id, f, e, names, l.angle, time, dt);
        return true;
    }
    // Blocked 2.5 s without a break: SCHED_TROIKA_MOVE_FOR_CLEAR_SHOT_NOEX,
    // round his enemy for 1 to 3 s, tried twice where there is room; without
    // any, its fail schedule stands facing them 5 s (WAIT_FOR_CLEAR_SHOT_NOEX).
    if (l.extended_at >= 0 && time > l.extended_at && time >= l.stand_until && !(rooted_ && rooted_(id)) &&
        !first_of(world, actions, id, names).empty()) {
        const formats::Vec3 at = e.position(), target = foe.feet();
        const float flat = std::hypot(target[0] - at[0], target[1] - at[1]);
        const float wait = 1.0f + uniform(rng, 0.0f, 2.0f);
        for (int attempt = 0; attempt < 2; ++attempt) {
            const float angle = circle_angle(flat, kCombatMove, rng);
            if (room_to_move(world, id, e, angle, wait)) {
                l.angle = angle;
                l.move_until = time + wait / own_quickness(e);
                if (l.shielded) {
                    l.blocked_until = l.shield_since = l.move_until; // Then he fires again.
                }
                log_.push_back(name_of(e) + " moves for a clear shot");
                combat_step(world, actions, id, f, e, names, angle, time, dt);
                return true;
            }
        }
        if (l.shielded) {
            // No room to go round it: he fires on at the shield.
            l.shielded = false;
            l.shield_since = time;
            l.blocked_until = l.extended_at = -1;
            return false;
        }
        l.stand_until = time + 5.0f;
    }
    // SCHED_TROIKA_WAIT_FOR_CLEAR_SHOT: he stands facing them, his gun up.
    if (!actions.loop(world, id, "ACT_IDLE_" + f.suffix, time)) {
        actions.loop(world, id, "ACT_IDLE", time);
    }
    return true;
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
    const auto step = [&](float angle) { combat_step(world, actions, id, f, e, move_names, angle, time, dt); };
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
            if (sim::gargoyle_class(e.classname()) || sim::dog(e)) {
                // The Gargoyle's model has no combat move: he walks up
                // (*OpenBL's:* the original's schedule would fail).
                const std::string name = loop_first(world, actions, id, time, {"ACT_WALK"});
                const float speed = std::max(actions.ground_speed(world, id, name, 0.0f), 20.0f);
                const float heading = e.yaw() / kDegrees;
                walk(world, e, std::cos(heading) * speed * dt, std::sin(heading) * speed * dt);
            } else {
                step(0.0f);
            }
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


// The NPC's dodge (docs/scripting/melee.md#the-npcs-dodge).

bool NpcCombat::dodge_cuts_in(const sim::World& world, NpcActions& actions, sim::EntityId id, const Fighter& f) {
    // vt+0x938 (0x1029f940): free to act (0x1028a190: alive, in no scene and
    // no script that cannot be interrupted), and its activity one of these (m_Activity, the activity
    // asked for before its weapon's translation: ACT_IDLE for
    // ACT_IDLE_KNIFE). Others (a block, a blocked recoil, a counter, a
    // flying knockback, a kick, a fidget) leave the dodge to its next
    // choice.
    static constexpr std::string_view kCutInto[] = {
        "ACT_IDLE", "ACT_WALK", "ACT_RUN", "ACT_LAND", "ACT_MELEE_ATTACK", "ACT_MELEE_ATTACK_2COMBO", "ACT_STEPBACK",
        "ACT_HIT_HEAD", "ACT_HIT_TORSO", "ACT_KNOCKBACK_SMALLLOW", "ACT_KNOCKBACK_SMALLHIGH",
        "ACT_KNOCKBACK_BIGHIGHLEFT", "ACT_KNOCKBACK_BIGHIGHRIGHT", "ACT_KNOCKBACK_BIGUPPERCUT",
        "ACT_KNOCKBACK_BIGUPPERCUTLEFT", "ACT_KNOCKBACK_BIGUPPERCUTRIGHT", "ACT_KNOCKBACK_BIGLOW",
        "ACT_KNOCKBACK_KNOCKDOWNRIGHT", "ACT_KNOCKBACK_SMALLHIGHRIGHT", "ACT_KNOCKBACK_SMALLHIGHLEFT",
        "ACT_KNOCKBACK_SMALLDAZED", "ACT_KNOCKBACK_SMALL_LOW_BACK", "ACT_KNOCKBACK_SMALL_HIGH_FORWARD",
        "ACT_KNOCKBACK_SMALL_HIGH_RIGHT", "ACT_KNOCKBACK_SMALL_HIGH_LEFT", "ACT_KNOCKBACK_SMALL_HIGH_BACK",
        "ACT_KNOCKBACK_NORMAL_LOW_BACK", "ACT_KNOCKBACK_NORMAL_HIGH_FORWARD", "ACT_KNOCKBACK_NORMAL_HIGH_RIGHT",
        "ACT_KNOCKBACK_NORMAL_HIGH_LEFT", "ACT_KNOCKBACK_NORMAL_HIGH_BACK", "ACT_COMBATMOVE_MELEESHARED_ONEHAND",
        "ACT_COMBATMOVE_MELEESHARED_TWOHAND", "ACT_COMBATMOVE", "ACT_DODGE_DUCK", "ACT_DODGE_SIDE"};
    if (!fighting(id)) {
        return false;
    }
    if (const MeleeAttack* a = f.fighter.current()) {
        // An attack of its own (ACT_MELEE_ATTACK), not a blocked recoil.
        return f.moves.find(a->label) != nullptr;
    }
    const NpcActions::Playing* p = actions.playing(id);
    if (!p) {
        return true; // Standing or moving: idles, walks, runs, combat moves.
    }
    std::string activity = p->activity;
    if (activity.empty()) {
        if (const auto found = actions.find_sequence(world, id, p->sequence)) {
            activity = found->file->sequences[found->index].activity_name;
        }
    }
    // The weapon's (ACT_STEPBACK_MELEESHARED_ONEHAND) as the plain one it
    // stands for.
    for (const std::string_view plain : kCutInto) {
        if (activity.size() >= plain.size() && formats::iequals(std::string_view(activity).substr(0, plain.size()), plain) &&
            (activity.size() == plain.size() || activity[plain.size()] == '_')) {
            return true;
        }
    }
    return false;
}

bool NpcCombat::dodge_start(sim::World& world, NpcActions& actions, sim::EntityId id, Fighter& f, sim::Entity& e,
                            float time) {
    // TASK_STOP_MOVING, TASK_MELEE_DODGE (CNPC_VHuman's start, 0x103848dc):
    // turned to the attacker, the dodge the blow's attack calls for
    // (ACT_DODGE_DUCK), else ACT_STEPBACK, in its weapon's form. Its model
    // without it: the schedule fails (OpenBL: no dodge).
    Brain& b = f.brain;
    const std::string activity = b.dodge_activity.empty() ? std::string("ACT_STEPBACK") : b.dodge_activity;
    const std::string name = first_of(world, actions, id, activity_chain(activity, f.suffix));
    if (name.empty()) {
        return false;
    }
    f.fighter.stop();
    const formats::Vec3 at = e.position();
    e.face(world, std::atan2(b.dodge_from[1] - at[1], b.dodge_from[0] - at[0]) * kDegrees);
    if (!actions.play(world, id, {name}, time)) {
        return false;
    }
    b.dodge_due = b.block_due = false; // The schedule begun clears them.
    const auto info = actions.sequence(world, id, name);
    b.dodge_length = info && info->duration > 0.05f ? info->duration : 1.0f;
    b.dodge_started = time;
    b.ducking = formats::iequals(activity, "ACT_DODGE_DUCK");
    b.doing = Brawl::Dodge;
    log_.push_back(name_of(e) + " dodges (" + name + ")");
    return true;
}

bool NpcCombat::counter_start(sim::World& world, NpcActions& actions, sim::EntityId id, Fighter& f,
                              sim::Entity& e, float time) {
    // TASK_MELEE_DODGE_ATTACK (0x102a733f): ACT_DODGE_ATTACK in its
    // weapon's form, facing the enemy, an attack of its own whose hits
    // strike. (OpenBL: none without one with hits.)
    Brain& b = f.brain;
    const MeleeAttack* attack = f.moves.reaction("ACT_DODGE_ATTACK");
    if (!attack || attack->hits.empty()) {
        return false;
    }
    const float quick = attack_pace(world, id);
    f.fighter.start(*attack, time, quick);
    actions.play(world, id, {attack->label}, time, std::nullopt, true, quick);
    // (OpenBL's: the attack's sounds, as an attack of its own.)
    if (!sim::play_item_sound(world, e.value("additionalequipment"), "attack_npc", id)) {
        sim::play_item_sound(world, e.value("additionalequipment"), "swish", id);
    }
    b.last_attack = time;
    b.doing = Brawl::Attack;
    b.countering = true;
    log_.push_back(name_of(e) + " counters (" + attack->label + ")");
    return true;
}

bool NpcCombat::guard_start(sim::World& world, NpcActions& actions, sim::EntityId id, Fighter& f, sim::Entity& e,
                            float time) {
    // TASK_STOP_MOVING, TASK_MELEE_PREBLOCK (CNPC_VHuman's start,
    // 0x1038498d): ACT_PREBLOCK in its weapon's form, turned to the
    // attacker.
    Brain& b = f.brain;
    const std::string name = first_of(world, actions, id, activity_chain("ACT_PREBLOCK", f.suffix));
    if (name.empty()) {
        return false;
    }
    f.fighter.stop();
    const formats::Vec3 at = e.position();
    e.face(world, std::atan2(b.dodge_from[1] - at[1], b.dodge_from[0] - at[0]) * kDegrees);
    if (!actions.play(world, id, {name}, time)) {
        return false;
    }
    b.dodge_due = b.block_due = false; // The schedule begun clears them.
    b.doing = Brawl::Guard;
    log_.push_back(name_of(e) + " raises its guard (" + name + ")");
    return true;
}

bool NpcCombat::dodge_think(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id, Fighter& f,
                            sim::Entity& e, float time, float dt) {
    Brain& b = f.brain;
    if (b.doing != Brawl::Dodge && b.doing != Brawl::Guard && b.doing != Brawl::Block) {
        return false;
    }
    // Each faces the enemy throughout (their runs, 0x10384b40, 0x10384cd8,
    // 0x10384c4e).
    const formats::Vec3 at = e.position(), target = foe.feet();
    const float want = std::atan2(target[1] - at[1], target[0] - at[0]) * kDegrees;
    const float turn = std::clamp(std::remainder(want - e.yaw(), 360.0f), -360.0f * dt, 360.0f * dt);
    if (turn != 0.0f) {
        e.face(world, e.yaw() + turn);
    }
    const bool swing_on = time < b.swing_end;
    bool counter = false;
    if (b.doing == Brawl::Dodge) {
        // CNPC_VHuman's run of TASK_MELEE_DODGE (0x10384b40). Ducking, it
        // ends with the blow's swing (IsMeleeSwingOver); else at half its
        // sequence while the attacker's roll against it stands
        // (GetMeleeDiceRolls; OpenBL: until the swing is over), at its end
        // when not. Then, the roll a dodge with a counter, the counter;
        // else the schedule fails into the melee's idle (OpenBL: its next
        // choice). Never after a duck.
        const float cycle = (time - b.dodge_started) / b.dodge_length;
        const bool done = b.ducking ? !swing_on : cycle >= (swing_on ? 0.5f : 1.0f) || !actions.reacting(id);
        if (!done) {
            return true;
        }
        counter = !b.ducking && swing_on && b.counter;
    } else if (b.doing == Brawl::Guard) {
        // TASK_MELEE_PREBLOCK's run (0x10384cd8): held until the attacker's
        // swing has reached each of its hit windows; then the task is
        // complete and its next choice comes at once, the guard's sequence
        // cut off; the swing over (the attacker's sequence with no hit
        // records) ends it too. (OpenBL's: the warned swing's windows, by
        // its start and length, not the attacker's live animation.)
        const float length = b.swing_end - b.swing_start;
        const float cycle = length > 0.0f ? (time - b.swing_start) / length : 1.0f;
        if (swing_on && cycle < b.guard_until_cycle) {
            return true;
        }
    } else {
        // TASK_MELEE_BLOCK, _BLOCK_HEAVY's run (0x10384c4e): until its
        // sequence ends, or 0.3 s after it began (+0x1564). After a heavy
        // block, the counter.
        if (time < b.block_until && actions.reacting(id)) {
            return true;
        }
        counter = b.heavy;
    }
    if (counter && counter_start(world, actions, id, f, e, time)) {
        return true;
    }
    actions.stop(world, id);
    b.doing = Brawl::None;
    return false;
}

bool NpcCombat::warn_dodge(sim::World& world, NpcActions& actions, sim::EntityId id, const formats::Vec3& from,
                           const MeleeAttack* attack, float swing_end, bool counter, float time) {
    const auto it = fighters_.find(id);
    sim::Entity* e = world.entity(id);
    if (it == fighters_.end() || it->second.ranged || !e) {
        return false;
    }
    if (sim::gargoyle_class(e->classname())) {
        return true; // COND_SHOULD_DODGE is cleared as it comes (0x10378df0).
    }
    if (sim::dog(*e)) {
        return true; // A dog neither dodges nor blocks (CNPC_VDog's vt+0x5b8 does nothing).
    }
    Fighter& f = it->second;
    Brain& b = f.brain;
    // The notice (0x1029fa50): COND_BEING_ATTACKED; able to dodge (vt+0x514,
    // the troika's always), COND_SHOULD_DODGE; doing what a dodge cuts
    // into, the dodge's schedule now; else the condition waits for its
    // next choice (or a schedule begun otherwise, which clears it).
    b.dodge_due = true;
    b.dodge_from = from;
    b.dodge_activity = attack ? attack->dodge : std::string();
    b.swing_end = swing_end;
    b.counter = counter;
    if (dodge_cuts_in(world, actions, id, f)) {
        dodge_start(world, actions, id, f, *e, time);
    }
    return true;
}


bool NpcCombat::warn_block(sim::World& world, sim::EntityId id, const formats::Vec3& from, const MeleeAttack* attack,
                           float swing_start, float swing_end, float time) {
    const auto it = fighters_.find(id);
    if (it == fighters_.end() || it->second.ranged || !world.entity(id)) {
        return false;
    }
    if (sim::gargoyle_class(world.entity(id)->classname())) {
        return true; // COND_SHOULD_BLOCK too.
    }
    if (sim::dog(*world.entity(id))) {
        return true;
    }
    Brain& b = it->second.brain;
    // The notice (0x1029fa50): able to block (vt+0x510, the troika's
    // always), COND_SHOULD_BLOCK; no schedule now: it waits for its next
    // choice (or a schedule begun otherwise, which clears it).
    b.block_due = true;
    b.dodge_from = from;
    b.swing_start = swing_start;
    b.swing_end = swing_end;
    b.guard_until_cycle = 0.0f;
    if (attack) {
        for (const MeleeHitWindow& h : attack->hits) {
            b.guard_until_cycle = std::max(b.guard_until_cycle, h.start);
        }
    }
    return true;
}

bool NpcCombat::blocked(sim::World& world, NpcActions& actions, sim::EntityId id, const formats::Vec3& from,
                        sim::DefenderReaction reaction, float time) {
    const auto it = fighters_.find(id);
    sim::Entity* e = world.entity(id);
    if (it == fighters_.end() || it->second.ranged || !e || !fighting(id) || actions.thrown(id)) {
        return false; // (OpenBL's: one in the air is left to its flight.)
    }
    Fighter& f = it->second;
    Brain& b = f.brain;
    // vt+0x4f8 (0x1029fcf0): free to act (0x1028a190), the block now, heavy on
    // a staggering block (the roll's reaction 3); it lasts until 0.3 s
    // on (+0x1564). TASK_STOP_MOVING, TASK_MELEE_BLOCK (ACT_BLOCK,
    // 0x10384966) or TASK_MELEE_BLOCK_HEAVY (ACT_BLOCK_HEAVY, 0x10384978),
    // in its weapon's form. Its model without it: the schedule fails
    // (OpenBL: nothing).
    const bool heavy = reaction == sim::DefenderReaction::BlockStagger;
    const std::string name =
        first_of(world, actions, id, activity_chain(heavy ? "ACT_BLOCK_HEAVY" : "ACT_BLOCK", f.suffix));
    if (name.empty()) {
        return false;
    }
    f.fighter.stop();
    b.dodge_due = b.block_due = false;
    const formats::Vec3 at = e->position();
    e->face(world, std::atan2(from[1] - at[1], from[0] - at[0]) * kDegrees);
    if (!actions.play(world, id, {name}, time)) {
        return false;
    }
    b.block_until = time + 0.3f;
    b.heavy = heavy;
    b.doing = Brawl::Block;
    log_.push_back(name_of(*e) + (heavy ? " blocks heavily (" : " blocks (") + name + ")");
    return true;
}

} // namespace openbl::game
