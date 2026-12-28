#include "openbl/game/hengeyokai.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr float kGravity = 800.0f; // sv_gravity.
constexpr std::int32_t kWorld = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                sim::contents::Moveable | sim::contents::MonsterClip;
constexpr std::string_view kSounds = "character/monster/hengeyokai/";
// His template's kit ("Hengeyokai" in items.txt, StartingEquip) is this alone.
constexpr std::string_view kFist = "item_w_hengeyokai_fist";
constexpr std::string_view kHand = "Bip01 R Hand"; // Where he holds a fish (0x10382670).

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

float flat(const formats::Vec3& a, const formats::Vec3& b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

float angle_diff(float dest, float src) { return std::remainder(dest - src, 360.0f); }

int roll(std::mt19937& rng) { return std::uniform_int_distribution<int>(0, 99)(rng); }

float uniform(std::mt19937& rng, float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); }

bool alive(sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = world.character(id);
    return e && !e->removed() && !(c && sim::dead(*c));
}

const char* sched_name(Hengeyokai::Sched s) {
    using S = Hengeyokai::Sched;
    switch (s) {
    case S::None: return "the melee";
    case S::FindFish: return "FIND_FISH";
    case S::DropFish: return "DROP_FISH";
    case S::MeleeIdle: return "MELEE_IDLE";
    case S::FaceThrow: return "FACE_THROW_TARGET";
    case S::FaceThrowForced: return "FACE_THROW_TARGET_FORCED";
    case S::FaceThrowFake: return "FACE_THROW_TARGET_FAKE";
    case S::Throw: return "THROW_FISH";
    case S::ThrowFake: return "THROW_FISH_FAKE";
    case S::ChaseLkpFish: return "CHASE_ENEMY_LKP_FISH";
    case S::Attack: return "MELEE_ATTACK1";
    case S::AttackWalk: return "MELEE_ATTACK1_WALK";
    case S::Swing: return "a swing";
    case S::Stunned: return "STUNNED";
    case S::Knocked: return "a knockback";
    }
    return "?";
}

} // namespace

// --- The rules ------------------------------------------------------------------

formats::Vec3 Hengeyokai::throw_velocity(const formats::Vec3& from, const formats::Vec3& to, float gravity) {
    // Its fall to 48 units over the enemy's origin, sqrt(2 dz / g) long,
    // and the way across in that time; no upward part. From no higher than
    // that it has no speed: it drops where it is.
    const float dz = from[2] - (to[2] + kThrowUp);
    if (dz <= 0.0f) {
        return {0.0f, 0.0f, 0.0f};
    }
    const float t = std::sqrt(2.0f * dz / gravity);
    return {(to[0] - from[0]) / t, (to[1] - from[1]) / t, 0.0f};
}

bool Hengeyokai::runs_to_attack(float distance, int roll) {
    if (distance > 400.0f) {
        return roll < 70;
    }
    return distance > 200.0f && roll < 40;
}

// --- Finding him ----------------------------------------------------------------

void Hengeyokai::reset(std::string_view map) { reset(NavGraph::load(files_, map, sim::kHengeyokaiHull)); }

void Hengeyokai::reset(std::optional<NavGraph> graph) {
    graph_ = std::move(graph);
    counted_ = 0;
    monsters_.clear();
    effects_.clear();
    stomps_.clear();
    log_.clear();
}

void Hengeyokai::find(sim::World& world, NpcActions& actions) {
    for (; counted_ < world.entity_count(); ++counted_) {
        const auto id = static_cast<sim::EntityId>(counted_);
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed() || !sim::hengeyokai_class(e->classname())) {
            continue;
        }
        const auto* npc = dynamic_cast<const sim::Npc*>(e);
        if (!npc || npc->transform_double()) {
            continue;
        }
        monsters_.emplace(id, Monster{});
        actions.watch_events(id);
    }
}

void Hengeyokai::activate(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m) {
    (void)actions;
    sim::Entity* e = world.entity(id);
    // OpenBL's NPCs fight with their additionalequipment, which no map gives
    // him: his fist is put there.
    e->set_value("additionalequipment", std::string(kFist));
    m.moves = MeleeMoves::load(files_, formats::normalize_game_path(e->value("model")), "");
    if (const auto* npc = dynamic_cast<const sim::Npc*>(e)) {
        m.freezes = npc->freezes();
    }
    m.active = true;
    combat.refit(world, id);
    say(world, id, "is the monster");
}

bool Hengeyokai::busy(sim::EntityId id) const {
    const auto it = monsters_.find(id);
    return it != monsters_.end() && (it->second.sched != Sched::None || it->second.held);
}

Hengeyokai::Sched Hengeyokai::schedule(sim::EntityId id) const {
    const auto it = monsters_.find(id);
    return it == monsters_.end() ? Sched::None : it->second.sched;
}

sim::EntityId Hengeyokai::carrying(sim::EntityId id) const {
    const auto it = monsters_.find(id);
    return it != monsters_.end() && it->second.held ? it->second.fish : sim::kNoEntity;
}

bool Hengeyokai::refuses_knockback(sim::EntityId id, std::mt19937& rng) const {
    const auto it = monsters_.find(id);
    if (it == monsters_.end() || !it->second.active) {
        return false;
    }
    return it->second.sched == Sched::Stunned || std::uniform_int_distribution<int>(1, 100)(rng) > 50;
}

void Hengeyokai::interrupt(sim::EntityId id) {
    const auto it = monsters_.find(id);
    if (it == monsters_.end() || !it->second.active || it->second.sched == Sched::Stunned || !busy(id)) {
        return; // (In the melee, the knockback is NpcCombat's to wait out.)
    }
    Monster& m = it->second;
    m.fighter.stop();
    m.going = false;
    m.sched = Sched::Knocked;
}

void Hengeyokai::say(const sim::World& world, sim::EntityId id, std::string_view what) {
    const sim::Entity* e = world.entity(id);
    const std::string name = e && !e->targetname().empty() ? std::string(e->targetname()) : std::string("the Hengeyokai");
    log_.push_back(name + " " + std::string(what));
}

// --- What he sees -----------------------------------------------------------------

bool Hengeyokai::throw_line(const sim::World& world, sim::EntityId id, const Monster& m) const {
    // HasThrowLOS (0x10382020): from 80 units to the right of his eyes, the
    // side of the hand he throws with, to the enemy's eyes, through no wall.
    // *OpenBL's:* past every prop.
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return false;
    }
    const float y = e->yaw() / kDegrees;
    const formats::Vec3 eye = sim::npc_eye(world, *e);
    const formats::Vec3 start{eye[0] + std::sin(y) * kThrowSide, eye[1] - std::cos(y) * kThrowSide, eye[2]};
    return world.trace(start, m.enemy.eye(), {0, 0, 0}, {0, 0, 0}, kWorld | sim::contents::SkipProps, id).fraction >=
           1.0f;
}

bool Hengeyokai::facing(const sim::World& world, sim::EntityId id, const Monster& m) const {
    const sim::Entity* e = world.entity(id);
    return e && std::abs(angle_diff(yaw_to(e->position(), m.known), e->yaw())) <= kThrowCone;
}

const MeleeAttack* Hengeyokai::pick_attack(const sim::World& world, sim::EntityId id, const Monster& m,
                                           std::mt19937* rng) const {
    // COND_CAN_MELEE_ATTACK1 and the attack made (as game::Tzimisce's): he
    // sees and faces the enemy, and stands where one of his attacks is made
    // from, its own way there clear; one of those by their weights (without
    // `rng`, the first).
    const sim::Entity* e = world.entity(id);
    if (!e || !m.has_enemy || !m.sees) {
        return nullptr;
    }
    const formats::Vec3 at = e->position(), target = m.enemy.feet();
    if (std::cos(angle_diff(yaw_to(at, target), e->yaw()) / kDegrees) <= 0.7f ||
        std::abs(target[2] - at[2]) > 72.0f) {
        return nullptr;
    }
    const float d = flat(at, target), yaw = yaw_to(at, target) / kDegrees;
    const sim::NpcHull hull = sim::npc_hull(*e);
    std::vector<const MeleeAttack*> fit;
    int total = 0;
    for (const MeleeAttack& a : m.moves.ground()) {
        // (His claw from against them too: *OpenBL's*, npc_brawl.cpp.)
        const bool against = a.range[0] <= least_range(m.moves);
        if ((d < a.range[0] && !against) || d > a.range[1]) {
            continue;
        }
        if (const float way = std::min(a.travel, std::max(d - hull.maxs[0] - 16.0f, 0.0f)); way > 8.0f) {
            const formats::Vec3 from{at[0], at[1], at[2] + 2.0f};
            const formats::Vec3 to{from[0] + std::cos(yaw) * way, from[1] + std::sin(yaw) * way, from[2]};
            const sim::Trace t = world.trace(from, to, hull.mins, hull.maxs, kWorld, id);
            if (t.start_solid || (1.0f - t.fraction) * way > 8.0f) {
                continue;
            }
        }
        fit.push_back(&a);
        total += std::max(a.weight, 0);
    }
    if (fit.empty()) {
        return nullptr;
    }
    if (rng && total > 0) {
        int r = std::uniform_int_distribution<int>(0, total - 1)(*rng);
        for (const MeleeAttack* a : fit) {
            if ((r -= std::max(a->weight, 0)) < 0) {
                return a;
            }
        }
    }
    return fit.front();
}

float Hengeyokai::least_range(const MeleeMoves& moves) {
    float least = 1e5f;
    for (const MeleeAttack& a : moves.ground()) {
        least = std::min(least, a.range[0]);
    }
    return least;
}

bool Hengeyokai::too_close(const sim::World& world, sim::EntityId id, const Monster& m) const {
    // COND_TOO_CLOSE_TO_ATTACK: the enemy nearer than his shortest attack
    // is made from. *OpenBL's:* that alone, however he faces.
    const sim::Entity* e = world.entity(id);
    if (!e || !m.has_enemy || m.moves.ground().empty()) {
        return false;
    }
    return distance(e->position(), m.enemy.feet()) < least_range(m.moves);
}

void Hengeyokai::look(sim::World& world, NpcCombat& combat, const sim::Player& player, sim::EntityId id, Monster& m,
                      float time) {
    const sim::EntityId foe = combat.foe(id);
    const bool npc = foe != sim::kNoEntity;
    m.has_enemy = combat.fighting(id) && (npc ? alive(world, foe) : !player.dead());
    if (!m.has_enemy) {
        m.sees = m.throw_line = m.unreachable = false;
        return;
    }
    const sim::EntityId was = m.enemy.id();
    m.enemy = npc ? Foe::of(world, *world.entity(foe)) : Foe::of(player);
    const sim::Entity& e = *world.entity(id);
    const formats::Vec3 at = e.position(), to = m.enemy.feet();
    m.sees = (flat(at, to) < 64.0f && std::abs(at[2] - to[2]) < 100.0f) ||
             (npc ? world.perception().sees_place(world, id, m.enemy.eye()) : world.perception().sees_player(world, id));
    if (m.sees || was != m.enemy.id()) {
        m.known = to;
    } else if (const auto known = combat.known(id); known && !busy(id)) {
        m.known = *known;
    }
    m.throw_line = m.sees && throw_line(world, id, m);
    if (time >= m.next_reach_look) {
        m.next_reach_look = time + kUnreachableLook;
        const NavGraph* graph = graph_ ? &*graph_ : combat.graph();
        m.unreachable = graph && !NavGraph::clear(world, id, at, m.known) && graph->path(world, id, at, m.known).empty();
    }
}

// --- The choice -------------------------------------------------------------------

bool Hengeyokai::look_for_fish(sim::World& world, sim::EntityId id, Monster& m, float time, std::mt19937& rng) {
    // 0x10382d40: for an enemy he has no way to always; else four times in
    // five, and two in five having just found one. The nearest fish
    // (FindFish, 0x10381cd0) within 1024 units that lies still and is not
    // shunned; not one farther off than the enemy.
    const sim::Entity* e = world.entity(id);
    const bool always = !m.has_enemy || m.unreachable;
    if (!e || (!always && roll(rng) >= (m.just_found ? kFishChanceAgain : kFishChance))) {
        m.just_found = false;
        return false;
    }
    const formats::Vec3 at = e->position();
    std::optional<sim::EntityId> best;
    float best_d = kFishSearch;
    for (const sim::EntityId f : world.find_by_name("fish")) {
        const sim::Entity* fish = world.entity(f);
        const sim::PhysicsProps::Body* body = world.physics().body(f);
        if (!fish || fish->removed() || fish->hidden() || !body || body->frozen || body->held ||
            world.physics().linked(f)) {
            continue;
        }
        if (!body->asleep && std::hypot(body->v[0], body->v[1], body->v[2]) > 1.0f) {
            continue;
        }
        if (const auto s = m.shunned.find(f); s != m.shunned.end() && time < s->second) {
            continue;
        }
        if (const float d = distance(at, fish->position()); d < best_d) {
            best_d = d;
            best = f;
        }
    }
    if (!best || (!always && best_d > distance(at, m.enemy.feet()))) {
        m.just_found = false;
        return false;
    }
    m.fish = *best;
    m.going = true;
    m.just_found = true;
    return true;
}

Hengeyokai::Sched Hengeyokai::melee(const sim::World& world, sim::EntityId id, const Monster& m,
                                    std::mt19937& rng) const {
    // 0x10382f60.
    const sim::Entity* e = world.entity(id);
    if (!e || !m.has_enemy) {
        return Sched::None;
    }
    return runs_to_attack(distance(e->position(), m.enemy.feet()), roll(rng)) ? Sched::Attack : Sched::AttackWalk;
}

Hengeyokai::Sched Hengeyokai::select(sim::World& world, sim::EntityId id, Monster& m, float time, std::mt19937& rng) {
    if (!m.has_enemy) {
        m.going = false;
        return m.held ? Sched::DropFish : Sched::None;
    }
    if (std::exchange(m.going, false) && !m.held) {
        // On his way to a fish, cut short: at an enemy near enough, the
        // melee; else on to a fish again.
        if (pick_attack(world, id, m, nullptr) || too_close(world, id, m)) {
            return melee(world, id, m, rng);
        }
        return look_for_fish(world, id, m, time, rng) ? Sched::FindFish : Sched::MeleeIdle;
    }
    if (m.held) {
        if (time >= m.throw_by && !m.unreachable) {
            return Sched::FaceThrowForced;
        }
        if (!m.sees) {
            return Sched::ChaseLkpFish;
        }
        if (too_close(world, id, m)) {
            return Sched::DropFish;
        }
        if (!m.throw_line) {
            return Sched::ChaseLkpFish;
        }
        const bool faces = facing(world, id, m);
        if (!m.faked && roll(rng) < kFakeChance) {
            m.faked = true;
            return faces ? Sched::ThrowFake : Sched::FaceThrowFake;
        }
        return faces ? Sched::Throw : Sched::FaceThrow;
    }
    // No fish in hand: one if he looks for it; else the melee's, its
    // chases with it (CHASE_ENEMY_*, 0x10384ee0).
    return look_for_fish(world, id, m, time, rng) ? Sched::FindFish : Sched::None;
}

bool Hengeyokai::choose(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                        sim::EntityId id, float time, std::mt19937& rng) {
    const auto it = monsters_.find(id);
    if (it == monsters_.end() || !it->second.active || busy(id) || !alive(world, id)) {
        return false;
    }
    Monster& m = it->second;
    if (time - m.until < kThink) {
        return false; // He has just chosen the melee (finish).
    }
    look(world, combat, player, id, m, time);
    const Sched s = select(world, id, m, time, rng);
    if (s == Sched::None) {
        return false;
    }
    begin(world, actions, combat, id, m, s, time, rng);
    return m.sched != Sched::None;
}

// --- The schedules ------------------------------------------------------------------

void Hengeyokai::begin(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m, Sched s,
                       float time, std::mt19937& rng) {
    sim::Entity* e = world.entity(id);
    if (m.sched == Sched::None) {
        combat.interrupt(id); // The melee's swing under way, if any, ends.
    }
    m.fighter.stop();
    if (s != m.sched && s != Sched::Swing) {
        say(world, id, std::string("starts ") + sched_name(s));
    }
    m.sched = s;
    m.step = 0;
    m.started = time;
    m.walk = {};
    m.last_move = time;
    m.last_at = e->position();
    const auto play = [&](std::string_view activity) {
        const auto info = actions.sequence(world, id, activity);
        actions.play(world, id, {std::string(activity)}, time, 1.0f, false);
        m.until = time + (info ? info->duration : 0.0f);
    };
    switch (s) {
    case Sched::None:
    case Sched::Knocked:
    case Sched::FindFish:
    case Sched::ChaseLkpFish:
    case Sched::Attack:
    case Sched::AttackWalk:
        return;
    case Sched::FaceThrow:
    case Sched::FaceThrowForced:
    case Sched::FaceThrowFake:
        actions.loop(world, id, "ACT_PICKUP_LIGHTIDLE", time);
        return;
    case Sched::Throw:
    case Sched::ThrowFake:
        play("ACT_PICKUP_LIGHTTHROW");
        return;
    case Sched::DropFish:
        let_go(world, id, m);
        actions.loop(world, id, "ACT_IDLE", time);
        m.until = time + 0.5f + uniform(rng, 0.0f, 0.25f);
        return;
    case Sched::MeleeIdle:
        actions.loop(world, id, "ACT_IDLE", time);
        m.until = time + kMeleeIdle;
        return;
    case Sched::Swing: {
        const MeleeAttack* a = std::exchange(m.next_swing, nullptr);
        if (!a) {
            m.until = time;
            return;
        }
        actions.play(world, id, {a->label}, time, 1.0f, false);
        m.fighter.start(*a, time);
        m.until = time + a->duration;
        world.play_sound(id, std::string(kSounds) + "exert_heavy_" +
                                 std::to_string(std::uniform_int_distribution<int>(1, 3)(world.sound_rng())) + ".wav");
        return;
    }
    case Sched::Stunned:
        // 0x103830e0: his frozen skin at once, his fish dropped, standing.
        let_go(world, id, m);
        world.call_input(id, "Skin", "1", sim::kNoEntity, sim::kNoEntity);
        actions.loop(world, id, "ACT_IDLE", time);
        m.until = time + kStunned;
        return;
    }
}

void Hengeyokai::finish(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m,
                        float time, std::mt19937& rng) {
    const Sched s = select(world, id, m, time, rng);
    if (s != Sched::None) {
        begin(world, actions, combat, id, m, s, time, rng);
        return;
    }
    m.sched = Sched::None;
    m.until = time;
    m.fighter.stop();
    actions.stop(world, id);
}

void Hengeyokai::fail(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m,
                      float time, std::mt19937& rng) {
    // TaskFail (0x10380510): the fish he was going for is left alone for a
    // while, and no longer passed through.
    say(world, id, std::string("fails ") + sched_name(m.sched));
    if (m.sched == Sched::FindFish && !m.held) {
        m.shunned[m.fish] = time + kFishShunned;
        m.going = false;
        m.fish = m.ignoring = sim::kNoEntity;
    }
    if (m.sched == Sched::ChaseLkpFish) {
        begin(world, actions, combat, id, m, Sched::FaceThrowForced, time, rng);
        return;
    }
    finish(world, actions, combat, id, m, time, rng);
}

bool Hengeyokai::interrupted(const sim::World& world, sim::EntityId id, const Monster& m) const {
    switch (m.sched) {
    case Sched::FindFish:
        return m.step < 2 && (!m.has_enemy || pick_attack(world, id, m, nullptr) || too_close(world, id, m));
    case Sched::ChaseLkpFish:
        return !m.has_enemy || m.throw_line || too_close(world, id, m);
    case Sched::FaceThrow:
    case Sched::FaceThrowFake:
        return !m.has_enemy || !m.sees || too_close(world, id, m);
    case Sched::FaceThrowForced:
    case Sched::Attack:
    case Sched::AttackWalk:
        return !m.has_enemy;
    default:
        return false;
    }
}

void Hengeyokai::run(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m,
                     float time, float dt, std::mt19937& rng, std::vector<NpcBlow>& blows) {
    sim::Entity& e = *world.entity(id);
    const formats::Vec3 at = e.position();
    const NavGraph* graph = graph_ ? &*graph_ : combat.graph();
    const auto done = [&] { finish(world, actions, combat, id, m, time, rng); };
    // Walks to `goal`: nullopt when it has no way or gets nowhere.
    const auto walk = [&](const formats::Vec3& goal, std::string_view gait, float reach) -> std::optional<bool> {
        const auto there = npc_walk_to(world, actions, graph, e, m.walk, goal, gait, reach, time, dt);
        if (flat(at, m.last_at) > 4.0f) {
            m.last_at = at;
            m.last_move = time;
        } else if (time - m.last_move > kStuck) {
            return std::nullopt;
        }
        return there;
    };
    switch (m.sched) {
    case Sched::None:
        return;
    case Sched::Knocked:
        if (!actions.reacting(id)) {
            done();
        }
        return;
    case Sched::FindFish: {
        const sim::Entity* fish = world.entity(m.fish);
        if (m.step < 2 && (!fish || fish->removed() || !world.physics().body(m.fish))) {
            fail(world, actions, combat, id, m, time, rng);
            return;
        }
        if (m.step == 0) {
            const formats::Vec3 goal = fish->position();
            if (flat(at, goal) > kFishReach) {
                const auto there = walk(goal, "ACT_RUN", kFishReach);
                if (!there || (*there && flat(e.position(), goal) > kFishReach * 1.5f)) {
                    fail(world, actions, combat, id, m, time, rng);
                    return;
                }
                if (!*there) {
                    return;
                }
            }
            actions.loop(world, id, "ACT_IDLE", time);
            m.step = 1;
        }
        if (m.step == 1) {
            if (npc_turn_to(world, e, yaw_to(at, fish->position()), dt)) {
                // PICKUP_FISH: event 2040 puts it in his hand.
                const auto info = actions.sequence(world, id, "ACT_PICKUP_LIGHT");
                actions.play(world, id, {"ACT_PICKUP_LIGHT"}, time, 1.0f, false);
                m.until = time + (info ? info->duration : 0.0f);
                m.step = 2;
            }
            return;
        }
        if (time >= m.until) {
            if (m.held) {
                done();
            } else {
                fail(world, actions, combat, id, m, time, rng);
            }
        }
        return;
    }
    case Sched::ChaseLkpFish: {
        const auto there = walk(m.known, "ACT_PICKUP_LIGHTCARRY", 24.0f);
        if (!there || *there || time - m.started > kChaseFor) {
            fail(world, actions, combat, id, m, time, rng); // Nowhere nearer: he throws it as it is.
        }
        return;
    }
    case Sched::FaceThrow:
    case Sched::FaceThrowForced:
    case Sched::FaceThrowFake: {
        npc_turn_to(world, e, yaw_to(at, m.known), dt, kThrowTurn);
        if (facing(world, id, m)) {
            begin(world, actions, combat, id, m, m.sched == Sched::FaceThrowFake ? Sched::ThrowFake : Sched::Throw, time,
                  rng);
        } else if (time - m.started > kFaceFor && m.sched != Sched::FaceThrowForced) {
            fail(world, actions, combat, id, m, time, rng);
        }
        return;
    }
    case Sched::Throw:
    case Sched::ThrowFake:
        if (m.has_enemy) {
            npc_turn_to(world, e, yaw_to(at, m.known), dt, kThrowTurn);
        }
        if (time < m.until) {
            return;
        }
        if (m.step == 0) {
            m.step = 1;
            const bool fake = m.sched == Sched::ThrowFake;
            actions.loop(world, id, m.held ? "ACT_PICKUP_LIGHTIDLE" : "ACT_IDLE", time);
            m.until = time + (fake ? 0.30f + uniform(rng, 0.0f, 0.50f) : 0.25f + uniform(rng, 0.0f, 0.20f));
            return;
        }
        if (m.sched == Sched::ThrowFake && m.held && m.has_enemy) {
            begin(world, actions, combat, id, m, Sched::FaceThrowForced, time, rng);
            return;
        }
        let_go(world, id, m); // (OpenBL's: a throw whose event never came.)
        done();
        return;
    case Sched::DropFish:
    case Sched::MeleeIdle:
        if (time >= m.until) {
            done();
        }
        return;
    case Sched::Attack:
    case Sched::AttackWalk: {
        // At the enemy until one of his attacks can be made; then that.
        if (m.sees && flat(at, m.enemy.feet()) < 128.0f) {
            npc_turn_to(world, e, yaw_to(at, m.enemy.feet()), dt);
        }
        if (const MeleeAttack* a = pick_attack(world, id, m, &rng)) {
            m.next_swing = a;
            begin(world, actions, combat, id, m, Sched::Swing, time, rng);
            return;
        }
        if (time - m.started > kAttackFor) {
            done();
            return;
        }
        if (too_close(world, id, m)) {
            // Too near for any: back a step (ACT_STEPBACK).
            actions.loop(world, id, "ACT_STEPBACK", time);
            const float y = yaw_to(m.enemy.feet(), at) / kDegrees;
            const float v = std::max(actions.ground_speed(world, id, "ACT_STEPBACK"), 24.0f) * dt;
            npc_step(world, e, std::cos(y) * v, std::sin(y) * v);
            return;
        }
        const auto there = walk(m.known, m.sched == Sched::Attack ? "ACT_RUN" : "ACT_WALK", 48.0f);
        if (!there || (*there && !m.sees)) {
            done();
        }
        return;
    }
    case Sched::Swing: {
        if (m.sees) {
            npc_turn_to(world, e, yaw_to(at, m.enemy.feet()), dt, kThrowTurn);
        }
        if (const auto v = m.fighter.root_velocity(time, e.yaw()); v[0] != 0.0f || v[1] != 0.0f) {
            npc_step(world, e, v[0] * dt, v[1] * dt, false);
        }
        combat.note_swing(id, m.fighter, time);
        const formats::Vec3 p = m.enemy.feet();
        const formats::Vec3 lo{p[0] + m.enemy.mins()[0], p[1] + m.enemy.mins()[1], p[2] + m.enemy.mins()[2]};
        const formats::Vec3 hi{p[0] + m.enemy.maxs()[0], p[1] + m.enemy.maxs()[1], p[2] + m.enemy.maxs()[2]};
        for (const MeleeStrike& s : m.fighter.update(m.moves, time, e.position(), e.yaw())) {
            combat.swing_at_things(world, id, m.fighter, s);
            if (m.has_enemy && !m.fighter.struck(s, m.enemy.id()) && strike_meets_box(s, lo, hi)) {
                m.fighter.mark_struck(s, m.enemy.id());
                if (time - m.landed_at < kZygaenaBlowApart) {
                    continue;
                }
                m.landed_at = time;
                NpcBlow blow;
                blow.attacker = id;
                blow.attack = m.fighter.current();
                blow.hit = s.hit;
                blow.victim = m.enemy.player ? sim::kNoEntity : m.enemy.id();
                blows.push_back(std::move(blow));
            }
        }
        if (time >= m.until) {
            m.fighter.stop();
            done();
        }
        return;
    }
    case Sched::Stunned:
        if (time >= m.until) {
            thaw(world, id);
            done();
        }
        return;
    }
}

void Hengeyokai::thaw(sim::World& world, sim::EntityId id) {
    // 0x10383130: his own skin again, the ice falling off him.
    world.call_input(id, "Skin", "0", sim::kNoEntity, sim::kNoEntity);
    effects_.push_back({"Hengeyokai_freeze_emitter", id});
    say(world, id, "thaws");
}

// --- The fish -----------------------------------------------------------------------

void Hengeyokai::hold(sim::World& world, sim::EntityId id, Monster& m, const BonePosition& bone_position) {
    // Each frame: the fish he goes for or let go of passes through him, and
    // one he holds is at his hand's bone as it is drawn (its phys_animlink).
    // *OpenBL's*, no bone to be had: before him, at his chest.
    sim::PhysicsProps& physics = world.physics();
    if (m.going || m.held) {
        m.ignoring = m.fish;
        m.ignoring_until = world.time() + kLetGo;
    }
    if (m.ignoring != sim::kNoEntity) {
        if (world.time() < m.ignoring_until && physics.has(m.ignoring)) {
            physics.ignore_collisions(m.ignoring, id, m.ignoring_until);
        } else {
            m.ignoring = sim::kNoEntity;
        }
    }
    if (!m.held) {
        return;
    }
    const sim::Entity* fish = world.entity(m.fish);
    if (!fish || fish->removed() || !physics.has(m.fish)) {
        m.held = false; // Broken in his hand.
        m.fish = sim::kNoEntity;
        return;
    }
    std::optional<formats::Vec3> at = bone_position ? bone_position(id, kHand) : std::nullopt;
    if (!at) {
        const sim::Entity& e = *world.entity(id);
        const float y = e.yaw() / kDegrees;
        const formats::Vec3 o = e.position();
        at = formats::Vec3{o[0] + std::cos(y) * 40.0f, o[1] + std::sin(y) * 40.0f, o[2] + 90.0f};
    }
    physics.link(m.fish, *at);
}

void Hengeyokai::let_go(sim::World& world, sim::EntityId id, Monster& m) {
    // DropFish (0x103828a0): it falls.
    m.going = false;
    if (!std::exchange(m.held, false)) {
        return;
    }
    world.physics().unlink(m.fish);
    if (world.physics().has(m.fish)) {
        world.physics().wake(m.fish);
        world.physics().note_pushed(world, m.fish, id);
    }
    m.fish = sim::kNoEntity;
    say(world, id, "drops the fish");
}

void Hengeyokai::fly(sim::World& world, sim::EntityId id, Monster& m, const sim::Player& player, std::mt19937& rng,
                     std::vector<NpcBlow>& blows) {
    if (!m.thrown.flying()) {
        return;
    }
    std::vector<Foe> foes;
    if (!player.dead()) {
        foes.push_back(Foe::of(player));
    }
    if (m.has_enemy && !m.enemy.player) {
        foes.push_back(m.enemy);
    }
    const int met = m.thrown.step(world, foes);
    if (met < 0) {
        if (!m.thrown.flying()) {
            say(world, id, "misses with what he threw");
        }
        return;
    }
    const sim::DiceDamage damage = ThrownObject::damage();
    if (foes[met].player) {
        NpcBlow blow;
        blow.attacker = id;
        blow.blast = damage;
        blow.knockback = blast_knockback(player.feet(), player.facing(), m.thrown.from());
        blows.push_back(std::move(blow));
        say(world, id, "strikes the player with what he threw");
    } else {
        if (const sim::Character* sheet = world.character(m.enemy.id())) {
            world.hurt_npc(m.enemy.id(), static_cast<float>(sim::roll_damage(*sheet, damage, rng)), damage.bits, id);
        }
        say(world, id, "strikes his enemy with what he threw");
    }
}

void Hengeyokai::throw_fish(sim::World& world, sim::EntityId id, Monster& m) {
    if (!std::exchange(m.held, false)) {
        return;
    }
    const sim::EntityId fish = std::exchange(m.fish, sim::kNoEntity);
    sim::PhysicsProps& physics = world.physics();
    physics.unlink(fish);
    const sim::Entity* e = world.entity(fish);
    if (!e || !physics.has(fish)) {
        return;
    }
    if (!m.has_enemy) {
        physics.wake(fish);
        return;
    }
    const formats::Vec3 v = throw_velocity(e->position(), m.sees ? m.enemy.feet() : m.known, kGravity);
    physics.set_velocity(fish, {v[0], v[1], v[2]}, {0.0f, 0.0f, 0.0f});
    physics.note_pushed(world, fish, id);
    m.thrown.start(world, fish, kThrownSpeed);
    say(world, id, "throws the fish at " + std::to_string(static_cast<int>(std::hypot(v[0], v[1]))) + " units a second");
}

void Hengeyokai::event(sim::World& world, sim::EntityId id, Monster& m, std::int32_t number, float time,
                       std::mt19937& rng) {
    // HandleAnimEvent.
    switch (number) {
    case 2040: // PickupFish (0x10382670).
        if (m.sched == Sched::FindFish && !m.held && world.physics().has(m.fish)) {
            m.held = true;
            m.going = false;
            m.faked = false;
            m.throw_by = time + uniform(rng, kCarryMin, kCarryMax);
            say(world, id, "picks up a fish");
        }
        return;
    case 3005:
        if (m.sched == Sched::Throw) {
            throw_fish(world, id, m);
        }
        return;
    case 2050:
    case 2051: {
        // His steps, once he has changed (+0x6694, which his change's end
        // sets; so one that never changed, Prelude I's beast, has none).
        const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(id));
        if (!npc || !npc->hengeyokai_changed()) {
            return;
        }
        stomps_.push_back({npc->position()});
        const int n = std::uniform_int_distribution<int>(1, 4)(world.sound_rng());
        world.play_sound(id, std::string(kSounds) + "stomp_" + std::to_string(n) + ".wav", 1.0f, 75);
        return;
    }
    default:
        return;
    }
}

// --- Each step ----------------------------------------------------------------------

std::vector<NpcBlow> Hengeyokai::update(sim::World& world, NpcActions& actions, NpcCombat& combat,
                                        const sim::Player& player, float time, float dt, std::mt19937& rng,
                                        const std::function<bool(sim::EntityId)>& taken,
                                        const BonePosition& bone_position) {
    find(world, actions);
    std::vector<NpcBlow> blows;
    if (monsters_.empty()) {
        return blows;
    }
    for (const NpcActions::ModelEvent& ev :
         actions.take_model_events([this](sim::EntityId id) { return monsters_.contains(id); })) {
        if (alive(world, ev.npc)) {
            event(world, ev.npc, monsters_.at(ev.npc), ev.id, time, rng);
        }
    }
    for (auto& [id, m] : monsters_) {
        fly(world, id, m, player, rng, blows);
        const sim::Entity* e = world.entity(id);
        if (!alive(world, id) || e->hidden()) {
            // Dead or gone, he lets go of what he holds.
            let_go(world, id, m);
            if (m.sched == Sched::Stunned) {
                thaw(world, id);
            }
            m.sched = Sched::None;
            m.fighter.stop();
            continue;
        }
        const auto* npc = dynamic_cast<const sim::Npc*>(e);
        if (!npc || npc->transform_start() >= 0) {
            m.changed = m.changed || npc;
            continue; // Changing (sim::Npc runs it).
        }
        if (!m.active) {
            // The monster by its model: the man has nothing to pick up with.
            if (!actions.has(world, id, "ACT_PICKUP_LIGHT")) {
                continue;
            }
            activate(world, actions, combat, id, m);
        }
        if (taken && taken(id)) {
            let_go(world, id, m);
            if (m.sched == Sched::Stunned) {
                thaw(world, id);
            }
            m.sched = Sched::None;
            m.fighter.stop();
            continue;
        }
        // Fresh from his change he is on the player he turned for. One the
        // monster from the start (the Preludes') fights once he sees them,
        // as any hater does (NpcCombat): the one in the vision under
        // Prelude II's church knows nothing of the player upstairs.
        if (m.changed && e->hates_player() && !player.dead() && !combat.fighting(id)) {
            combat.provoke(world, id);
        }
        hold(world, id, m, bone_position);
        if (npc->freezes() != m.freezes) {
            m.freezes = npc->freezes();
            say(world, id, "is frozen");
            begin(world, actions, combat, id, m, Sched::Stunned, time, rng);
        }
        if (time >= m.next_think) {
            m.next_think = time + kThink;
            look(world, combat, player, id, m, time);
            const formats::Vec3 at = e->position();
            if (const float past = time - m.pushed_at; m.pushed_at >= 0 && past > 0 && past <= 3.0f * kThink) {
                npc_push_obstruction(world, id,
                                     {(at[0] - m.pushed_from[0]) / past, (at[1] - m.pushed_from[1]) / past,
                                      (at[2] - m.pushed_from[2]) / past},
                                     true, m.fish);
            }
            m.pushed_from = at;
            m.pushed_at = time;
            if (m.sched != Sched::None && interrupted(world, id, m)) {
                finish(world, actions, combat, id, m, time, rng);
            } else if (!busy(id) && m.has_enemy && combat.brawl(id) == NpcCombat::Brawl::None &&
                       time - m.until > kUnreachableLook) {
                // Out of the melee (hunting, or an enemy out of reach),
                // where none of its schedules end: his choice every second.
                m.until = time;
                if (const Sched s = select(world, id, m, time, rng); s != Sched::None) {
                    begin(world, actions, combat, id, m, s, time, rng);
                }
            } else if (m.held && m.sched == Sched::None) {
                finish(world, actions, combat, id, m, time, rng);
            }
        }
        // The melee's swings begin with his voice too (AttackSound).
        if (const float swung = combat.last_attack(id); swung != m.combat_attack) {
            m.combat_attack = swung;
            if (swung > -1e8f) {
                const int n = std::uniform_int_distribution<int>(1, 3)(world.sound_rng());
                world.play_sound(id, std::string(kSounds) + "exert_heavy_" + std::to_string(n) + ".wav", 1.0f, 75);
            }
        }
        run(world, actions, combat, id, m, time, dt, rng, blows);
    }
    return blows;
}

} // namespace openbl::game
