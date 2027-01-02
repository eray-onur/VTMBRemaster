#include "openbl/game/chang_brothers.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/sim/damage.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

// How much of its health an NPC has lost, 0 to 1 (GetCurrHealthPercent,
// 0x103c6830: Health, which counts damage, over Max_Health).
float damage_of(sim::World& world, sim::EntityId id) {
    const sim::Character* c = world.character(id);
    const int max = c ? c->current("Max_Health") : 0;
    return max > 0 ? static_cast<float>(c->current("Health")) / static_cast<float>(max) : 0.0f;
}

bool alive(sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = world.character(id);
    return e && !e->removed() && !(c && sim::dead(*c));
}

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

} // namespace

int ChangBrothers::sector(const std::optional<formats::Vec3>& centre, const formats::Vec3& p) {
    if (!centre) {
        return 0;
    }
    const float dx = p[0] - (*centre)[0], dy = p[1] - (*centre)[1];
    const float d2 = dx * dx + dy * dy;
    if (p[2] - (*centre)[2] >= 200.0f) {
        return d2 <= 525.0f * 525.0f ? 3 : 4;
    }
    // The original compares the squared distance with 270 here, unsquared.
    return d2 <= 270.0f ? 1 : d2 <= 370.0f * 370.0f ? 2 : 4;
}

float ChangBrothers::jump_apex(float from_z, float to_z) {
    const float rise = std::max(to_z, from_z) - from_z;
    return rise + (std::abs(rise) <= 40.0f ? 150.0f : 50.0f);
}

float ChangBrothers::distance_to_line(const formats::Vec3& p, const formats::Vec3& a, const formats::Vec3& b) {
    const float bx = b[0] - a[0], by = b[1] - a[1];
    const float px = p[0] - a[0], py = p[1] - a[1];
    const float length2 = bx * bx + by * by;
    const float t = length2 > 1e-5f ? std::clamp((px * bx + py * by) / length2, 0.0f, 1.0f) : 0.0f;
    return std::hypot(px - bx * t, py - by * t);
}

void ChangBrothers::reset() {
    looked_ = false;
    brothers_.clear();
    centre_.reset();
    teleports_.clear();
    ledges_.clear();
    bases_.clear();
    effects_.clear();
    log_.clear();
    blows_.clear();
}

bool ChangBrothers::busy(sim::EntityId id) const {
    for (const Brother& b : brothers_) {
        if (b.id == id) {
            return b.phase != Phase::Normal;
        }
    }
    return false;
}

void ChangBrothers::say(const sim::World& world, const Brother& b, std::string_view what) {
    const sim::Entity* e = world.entity(b.id);
    log_.push_back((e && !e->targetname().empty() ? e->targetname() : std::string("a Chang brother")) + " " +
                   std::string(what));
}

void ChangBrothers::find(sim::World& world) {
    looked_ = true;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed()) {
            continue;
        }
        const std::string_view cls = e->classname();
        if (formats::iequals(cls, "npc_VChangBrosBlade") || formats::iequals(cls, "npc_VChangBrosClaw")) {
            Brother b;
            b.id = id;
            b.index = formats::iequals(cls, "npc_VChangBrosClaw") ? 1 : 0; // NPCInit: the blade's 0, the claw's 1.
            b.suffix = b.index == 1 ? "CHANG_CLAW" : "CHANG_BLADE";
            brothers_.push_back(std::move(b));
        } else if (formats::iequals(cls, "info_node_chang_teleport")) {
            teleports_.push_back(e->origin());
        } else if (formats::iequals(cls, "info_node_chang_ledge")) {
            ledges_.push_back(e->origin());
        } else if (formats::iequals(cls, "info_node_chang_jumpbase")) {
            bases_.push_back(e->origin());
        } else if (formats::iequals(cls, "info_node_chang_column")) {
            centre_ = e->origin(); // StoreArenaCenter.
        }
    }
}

ChangBrothers::Brother* ChangBrothers::other(const Brother& b) {
    for (Brother& o : brothers_) {
        if (o.id != b.id) {
            return &o;
        }
    }
    return nullptr;
}

bool ChangBrothers::node_clear(sim::World& world, const Brother& b, const formats::Vec3& node) const {
    // PositionClearForTeleport (0x1036d350): not where it stands, not where
    // it last went, and the other brother neither there nor headed there.
    const sim::Entity* e = world.entity(b.id);
    if (!e || distance(e->position(), node) < kNodeClear || distance(b.last_target, node) < kNodeClear) {
        return false;
    }
    for (const Brother& o : brothers_) {
        if (o.id == b.id || !alive(world, o.id)) {
            continue;
        }
        if (distance(world.entity(o.id)->position(), node) < kNodeClear ||
            (o.phase != Phase::Normal && distance(o.target, node) < kNodeClear)) {
            return false;
        }
    }
    return true;
}

std::optional<formats::Vec3> ChangBrothers::teleport_node(sim::World& world, const Brother& b,
                                                          const formats::Vec3& player) const {
    const int theirs = sector(centre_, player);
    std::optional<formats::Vec3> best, best_there;
    float best_d = 1e30f, best_there_d = 1e30f;
    for (const auto* nodes : {&bases_, &ledges_, &teleports_}) {
        for (const formats::Vec3& node : *nodes) {
            const float d = distance(player, node);
            if (d < kNodeClear || !node_clear(world, b, node)) {
                continue;
            }
            if (d < best_d) {
                best_d = d;
                best = node;
            }
            if (sector(centre_, node) == theirs && d < best_there_d) {
                best_there_d = d;
                best_there = node;
            }
        }
    }
    return best_there ? best_there : best;
}

bool ChangBrothers::can_jump(sim::World& world, const Brother& b, const formats::Vec3& node,
                             const formats::Vec3& player) const {
    const formats::Vec3 at = world.entity(b.id)->position();
    if (distance_to_line(player, at, node) <= kNodeClear) {
        return false;
    }
    for (const Brother& o : brothers_) {
        if (o.id != b.id && alive(world, o.id) &&
            distance_to_line(world.entity(o.id)->position(), at, node) <= kNodeClear) {
            return false;
        }
    }
    return sector(centre_, at) != 4 && sector(centre_, node) != 4;
}

std::optional<formats::Vec3> ChangBrothers::ledge_node(sim::World& world, const Brother& b,
                                                       const formats::Vec3& player) const {
    const formats::Vec3 at = world.entity(b.id)->position();
    std::optional<formats::Vec3> best;
    float best_d = 0;
    for (const formats::Vec3& node : ledges_) {
        if (const float d = distance(at, node); d > best_d && can_jump(world, b, node, player)) {
            best_d = d;
            best = node;
        }
    }
    return best;
}

void ChangBrothers::begin_teleport(sim::World& world, NpcActions& actions, Brother& b, Plan plan, bool emergency,
                                   float time, std::string_view why) {
    b.plan = plan;
    b.emergency = emergency;
    b.phase = Phase::TeleportPre;
    b.phase_end = time;
    // TASK_VCHANGBROS_TELEPORT_PRE: its wind-up, then gone. An emergency has none.
    if (!emergency) {
        if (const auto info = actions.sequence(world, b.id, "ACT_CHANG_TELEPORT_IN");
            info && actions.play(world, b.id, {"ACT_CHANG_TELEPORT_IN"}, time, 1.0f, false)) {
            b.phase_end = time + info->duration;
        }
    }
    say(world, b, plan == Plan::United ? "goes to join its brother"
                  : why.empty()         ? std::string("teleports")
                                        : "teleports (" + std::string(why) + ")");
}

void ChangBrothers::begin_jump(sim::World& world, Brother& b, Plan plan, const formats::Vec3& node) {
    b.plan = plan;
    b.target = node;
    b.phase = Phase::JumpTurn;
    say(world, b, plan == Plan::Ledge ? "jumps to a ledge" : "leaps");
}

void ChangBrothers::update(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, float time,
                           float dt, std::mt19937& rng) {
    if (!looked_) {
        find(world);
    }
    const formats::Vec3 feet = player.feet();
    for (Brother& b : brothers_) {
        sim::Entity* e = world.entity(b.id);
        if (!alive(world, b.id)) {
            if (b.phase != Phase::Normal && e && e->hidden()) {
                world.fire_input(b.id, "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity);
            }
            b.phase = Phase::Normal;
            continue;
        }
        // UpdateFacingTimer (0x1036d600): how long the player has had it in
        // front of them, close by on their level.
        const formats::Vec3 at = e->position();
        const float d = std::hypot(at[0] - feet[0], at[1] - feet[1]);
        const bool faced = std::abs(at[2] - feet[2]) < 50.0f && d > 1e-5f && d <= 150.0f &&
                           std::abs(std::remainder(yaw_to(feet, at) - player.facing(), 360.0f)) <= 70.0f;
        if (!faced) {
            b.faced_since = time;
        }
        if (b.phase != Phase::Normal) {
            run(world, actions, combat, player, b, time, dt, rng);
            continue;
        }
        if (!combat.fighting(b.id) || actions.reacting(b.id) || time < b.phase_end) {
            continue;
        }
        // He chooses when a schedule of his ends: none of these moves
        // interrupts one. The melee's schedules' ends (an attack over, a
        // combat move done, a run up ended) ask him first (choose(), by
        // NpcCombat::set_chooser), so an attack chained on an attack never
        // keeps a move of his waiting. Here: his own moves' ends, wherever
        // he is; a player he has no way to (the pit against the gallery);
        // and the melee's own choice of the teleport past his brother.
        const bool blocked = combat.take_blocked(b.id);
        if (b.fresh || blocked || unreachable(at, feet)) {
            select(world, actions, combat, player, b, time, blocked);
        }
    }
}

bool ChangBrothers::choose(sim::World& world, NpcActions& actions, NpcCombat& combat,
                           const sim::Player& player, sim::EntityId id, float time) {
    if (!looked_) {
        find(world);
    }
    for (Brother& b : brothers_) {
        if (b.id == id) {
            return b.phase == Phase::Normal && time >= b.phase_end && alive(world, id) &&
                   select(world, actions, combat, player, b, time, false);
        }
    }
    return false;
}

bool ChangBrothers::unreachable(const formats::Vec3& at, const formats::Vec3& player) const {
    const auto pit = [](int s) { return s == 1 || s == 2; };
    const int mine = sector(centre_, at), theirs = sector(centre_, player);
    return (theirs == 3 && pit(mine)) || (pit(theirs) && mine == 3);
}

bool ChangBrothers::select(sim::World& world, NpcActions& actions, NpcCombat& combat,
                           const sim::Player& player, Brother& b, float time, bool blocked) {
    b.fresh = false;
    const formats::Vec3 feet = player.feet();
    const formats::Vec3 at = world.entity(b.id)->position();
    Brother* o = other(b);
    const bool partner = o && alive(world, o->id);
    if (o && !(partner && combat.fighting(o->id))) {
        o = nullptr;
    }
    const float damage = damage_of(world, b.id);
    const int mine = sector(centre_, at), theirs = sector(centre_, feet);
    // SelectSchedule (0x1036b250), in its order. The united attack: every
    // 30 s once either brother has lost half its health.
    if (o && bases_.size() >= 2 && centre_ && time >= b.last_united + kUnitedPause &&
        (damage >= kUnitedDamage || damage_of(world, o->id) >= kUnitedDamage)) {
        begin_teleport(world, actions, b, Plan::United, false, time);
        return true;
    }
    // The jump attack (the blade's; CheckForJumpAttack 0x1036c8d0, the
    // schedule JUMP_TO_LEDGE): a leap to a ledge of the gallery to throw an
    // energy ball from, unless either brother landed on the gallery in the
    // last 16 s, and with neither he nor the player outside the arena. With
    // no ledge the way to which is clear (the player or the other brother
    // within 100 units of it) he teleports, and the attack is due still at
    // his next choice.
    if (b.index == 0 && theirs != 4 && mine != 4 && time - b.last_jump >= kJumpPause &&
        (!o || time - o->last_jump >= kJumpPause)) {
        if (const auto ledge = ledge_node(world, b, feet)) {
            begin_jump(world, b, Plan::Ledge, *ledge);
        } else {
            begin_teleport(world, actions, b, Plan::Teleport, false, time, "no ledge is clear to leap to");
        }
        return true;
    }
    // The teleport (the blade's; CheckForTeleport 0x1036cab0): a tenth of
    // its health lost since the last, or the player has faced it for 21 s
    // with the other alive. Left alone he is never faced out of his place
    // (GetOtherBrother, 0x1036e2f0, is asked first, at 0x1036cb34; the 7 s
    // the original has for it are out of reach).
    if (b.index == 0 && (damage - b.damage_at_teleport >= kTeleportDamage ||
                         (partner && time - b.faced_since >= kFacedTogether))) {
        begin_teleport(world, actions, b, Plan::Teleport, false, time,
                       damage - b.damage_at_teleport >= kTeleportDamage ? "hurt" : "faced too long");
        return true;
    }
    // COND_ENEMY_UNREACHABLE: either brother super-jumps to a node by the
    // player; a way that is not clear is teleported instead (the
    // schedule's failure). So a brother comes down from his ledge.
    if (unreachable(at, feet)) {
        if (const auto node = teleport_node(world, b, feet); node && can_jump(world, b, *node, feet)) {
            begin_jump(world, b, Plan::SuperJump, *node);
        } else {
            begin_teleport(world, actions, b, Plan::Teleport, false, time, "no way to leap to the player");
        }
        return true;
    }
    // The melee schedule's own teleport (SelectScheduleMeleeCombat,
    // 0x1036d800): too far to strike, with the other brother between him
    // and the player.
    if (blocked) {
        begin_teleport(world, actions, b, Plan::Teleport, false, time, "his brother is in the way");
        return true;
    }
    return false;
}

void ChangBrothers::run(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, Brother& b,
                        float time, float dt, std::mt19937& rng) {
    sim::Entity& e = *world.entity(b.id);
    const formats::Vec3 feet = player.feet();
    const auto done = [&] {
        b.phase = Phase::Normal;
        b.plan = Plan::None;
        b.phase_end = time;
        b.fresh = true; // A move's end is a moment to choose the next, at once, where he stands.
        actions.stop(world, b.id);
    };
    const auto seconds_of = [&](std::string_view activity, float fallback) {
        const auto info = actions.sequence(world, b.id, activity);
        return info && info->duration > 0 ? info->duration : fallback;
    };
    const auto appear = [&] {
        world.fire_input(b.id, "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity);
        effects_.push_back({"chang_teleport_out_emitter", e.position(), 2.0f});
        b.waiting = false;
        b.phase = Phase::TeleportPost;
        b.phase_end = time + seconds_of("ACT_CHANG_TELEPORT_OUT", 0.5f);
        actions.play(world, b.id, {"ACT_CHANG_TELEPORT_OUT"}, time, 1.0f, false);
    };
    switch (b.phase) {
    case Phase::TeleportPre: {
        if (time < b.phase_end) {
            return;
        }
        // Gone: where to (FIND_TELEPORT_NODE, FIND_UNITED_NODE), then out.
        std::optional<formats::Vec3> node;
        if (b.plan == Plan::United) {
            node = bases_[static_cast<std::size_t>(b.index) % bases_.size()];
        } else {
            node = teleport_node(world, b, feet);
        }
        if (!node) {
            done(); // Nowhere to go: it stays.
            return;
        }
        effects_.push_back({"chang_teleport_in_emitter", e.position(), 2.0f});
        b.damage_at_teleport = damage_of(world, b.id);
        b.faced_since = time;
        b.target = *node;
        b.last_target = *node;
        e.show(world, false, false); // Not ScriptHidden: map inputs still reach him.
        e.place(world, *node, b.plan == Plan::United && centre_ ? yaw_to(*node, *centre_) : yaw_to(*node, feet));
        actions.stop(world, b.id);
        b.phase = Phase::Vanished;
        b.phase_end = time + (b.emergency ? kVanishedEmergency : kVanished);
        b.waiting = b.plan == Plan::United;
        b.waited_since = time;
        return;
    }
    case Phase::Vanished: {
        if (b.plan == Plan::United) {
            // WAIT_FOR_UNITED_BROTHER: until the other is there too
            // (ReadyForUnited, 0x1036e820). Alone, it comes back as from a teleport.
            const Brother* o = other(b);
            const bool there = o && alive(world, o->id) && o->plan == Plan::United &&
                               (o->waiting || o->phase == Phase::TeleportPost || o->phase == Phase::UnitedPre);
            if (!there) {
                if (!o || !alive(world, o->id) || time - b.waited_since > 10.0f) {
                    b.plan = Plan::Teleport;
                    if (const auto node = teleport_node(world, b, feet)) {
                        e.place(world, *node, yaw_to(*node, feet));
                        b.target = b.last_target = *node;
                    }
                    appear();
                }
                return;
            }
        } else if (time < b.phase_end) {
            return;
        }
        appear();
        return;
    }
    case Phase::TeleportPost:
        if (time < b.phase_end) {
            return;
        }
        if (b.plan != Plan::United || !centre_) {
            done();
            return;
        }
        // UNITED_MOVE_PRE: facing the centre; the blast comes 4 s on.
        e.face(world, yaw_to(e.position(), *centre_));
        actions.play(world, b.id, {"ACT_CHANG_UNITED_PRE"}, time, 1.0f, false);
        b.united_until = time + kUnitedHold;
        b.phase = Phase::UnitedPre;
        b.phase_end = time + seconds_of("ACT_CHANG_UNITED_PRE", 1.3f);
        say(world, b, "begins the united attack");
        return;
    case Phase::UnitedPre:
        if (time < b.phase_end) {
            return;
        }
        if (b.index == 0) {
            effects_.push_back({"chang_center_emitter", {(*centre_)[0], (*centre_)[1], (*centre_)[2] + 50.0f},
                                std::max(b.united_until - time, 0.5f)});
        }
        actions.loop(world, b.id, "ACT_CHANG_UNITED_IDLE", time);
        b.phase = Phase::UnitedIdle;
        return;
    case Phase::UnitedIdle: {
        // UNITED_MOVE_IDLE: the later of the two's times; alone, it is off.
        const Brother* o = other(b);
        if (!o || !alive(world, o->id) || o->plan != Plan::United) {
            done();
            return;
        }
        b.united_until = std::max(b.united_until, o->united_until);
        if (time < b.united_until) {
            return;
        }
        // UNITED_MOVE_POST (0x1036bbe8): the blade's blast at the centre
        // hurts the player anywhere in the arena (CausePlayerAOEDamage,
        // 0x1036bd4f: 1000 units, the template's dice, the knockback).
        b.last_united = time;
        actions.play(world, b.id, {"ACT_CHANG_UNITED_POST"}, time, 1.0f, false);
        b.phase = Phase::UnitedPost;
        b.phase_end = time + seconds_of("ACT_CHANG_UNITED_POST", 0.67f);
        if (b.index == 0) {
            const formats::Vec3 at{(*centre_)[0], (*centre_)[1], (*centre_)[2] + 50.0f};
            effects_.push_back({"chang_blast_emitter", at, 3.0f});
            if (sector(centre_, feet) != 4 && distance(feet, at) <= kUnitedRadius) {
                blows_.push_back(boss_blast(world, b.id, at, feet, player.facing(), kUnitedDice));
                log_.push_back("the brothers' united attack hits you");
            } else {
                log_.push_back("the brothers' united attack misses you");
            }
        }
        return;
    }
    case Phase::UnitedPost:
        if (time >= b.phase_end) {
            done();
        }
        return;
    case Phase::JumpTurn: {
        // TASK_FACE_HINTNODE, then SetupSuperJump (0x1036e160).
        const formats::Vec3 at = e.position();
        if (!npc_turn_to(world, e, yaw_to(at, b.target), dt)) {
            return;
        }
        b.jump_from = at;
        b.apex = jump_apex(at[2], b.target[2]);
        const float fall = std::max(b.apex - (b.target[2] - at[2]), 0.0f);
        b.jump_seconds = std::sqrt(2.0f * b.apex / kGravity) + std::sqrt(2.0f * fall / kGravity);
        b.jump_started = time;
        b.phase = Phase::Jump;
        if (!actions.play(world, b.id, {"ACT_LEAP_ASCEND_" + b.suffix}, time, 1.0f, false)) {
            actions.play(world, b.id, {"ACT_LEAP_ASCEND"}, time, 1.0f, false);
        }
        return;
    }
    case Phase::Jump: {
        const float t = time - b.jump_started;
        if (t < b.jump_seconds) {
            const float f = t / b.jump_seconds;
            const float up = std::sqrt(2.0f * kGravity * b.apex) * t - 0.5f * kGravity * t * t;
            e.place(world,
                    {b.jump_from[0] + (b.target[0] - b.jump_from[0]) * f,
                     b.jump_from[1] + (b.target[1] - b.jump_from[1]) * f, b.jump_from[2] + up},
                    e.yaw());
            return;
        }
        // TASK_LAND; landed on the gallery, the jump attacks wait 16 s.
        e.place(world, b.target, e.yaw());
        b.last_target = b.target;
        if (sector(centre_, b.target) == 3) {
            b.last_jump = time;
        }
        if (!actions.play(world, b.id, {"ACT_LAND_" + b.suffix}, time, 1.0f, false)) {
            actions.play(world, b.id, {"ACT_LAND"}, time, 1.0f, false);
        }
        b.phase = Phase::Land;
        b.phase_end = time + seconds_of("ACT_LAND_" + b.suffix, 0.7f);
        return;
    }
    case Phase::Land:
        if (time < b.phase_end) {
            return;
        }
        if (b.plan != Plan::Ledge) {
            done();
            return;
        }
        // ENERGY_BALL_CHARGE (0x1036b998): a second and a half, its hands glowing.
        actions.loop(world, b.id, "ACT_CHANG_UNITED_IDLE", time);
        combat.charge(b.id, time);
        b.phase = Phase::Charge;
        b.phase_end = time + kCharge;
        say(world, b, "charges an energy ball");
        return;
    case Phase::Charge:
        npc_turn_to(world, e, yaw_to(e.position(), feet), dt);
        if (time < b.phase_end) {
            return;
        }
        // ENERGY_BALL_RELEASE: the throw; the ball leaves at its 0.591.
        actions.play(world, b.id, {"ACT_CHANG_RANGE_ATTACK"}, time, std::nullopt, false);
        b.thrown = false;
        b.jump_started = time;
        b.phase = Phase::Release;
        b.phase_end = time + NpcCombat::kThrowSeconds;
        return;
    case Phase::Release:
        npc_turn_to(world, e, yaw_to(e.position(), feet), dt);
        if (!b.thrown && time - b.jump_started >= NpcCombat::kThrowRelease * NpcCombat::kThrowSeconds) {
            b.thrown = true;
            combat.release(world, b.id, time, rng);
            say(world, b, "throws an energy ball");
        }
        if (time >= b.phase_end) {
            combat.end_throw(b.id);
            done();
        }
        return;
    case Phase::Normal:
        return;
    }
}

} // namespace openbl::game
