#include "openbl/game/gargoyle.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr std::string_view kSounds = "character/monster/gargoyle/";
constexpr std::string_view kPillar = "pillar", kCentralPillar = "central_pillar";
constexpr std::string_view kSmash = "ACT_SPECIAL_ATTACK1"; // TASK_BASH_TARGET's.
constexpr std::string_view kDying = "ACT_DIESIMPLE";

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

float flat(const formats::Vec3& a, const formats::Vec3& b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

bool alive(sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = world.character(id);
    return e && !e->removed() && !(c && sim::dead(*c));
}

bool there(const sim::World& world, sim::EntityId id) {
    const sim::Entity* e = id == sim::kNoEntity ? nullptr : world.entity(id);
    return e && !e->removed() && !e->hidden();
}

const char* sched_name(Gargoyle::Sched s) {
    using S = Gargoyle::Sched;
    switch (s) {
    case S::None: return "the melee";
    case S::FindPillar: return "FIND_PILLAR";
    case S::RepeatFindPillar: return "REPEAT_FIND_PILLAR";
    case S::Death: return "DEATH";
    case S::Knocked: return "a knockback";
    }
    return "?";
}

} // namespace

// --- Finding him, and a pillar ----------------------------------------------------

void Gargoyle::reset(std::string_view map) { reset(NavGraph::load(files_, map, sim::kGargoyleHull)); }

void Gargoyle::reset(std::optional<NavGraph> graph) {
    graph_ = std::move(graph);
    counted_ = 0;
    monsters_.clear();
    log_.clear();
}

void Gargoyle::find(sim::World& world, NpcActions& actions) {
    for (; counted_ < world.entity_count(); ++counted_) {
        const auto id = static_cast<sim::EntityId>(counted_);
        const sim::Entity* e = world.entity(id);
        if (e && !e->removed() && sim::gargoyle_class(e->classname()) && dynamic_cast<const sim::Npc*>(e)) {
            monsters_.emplace(id, Monster{});
            actions.watch_events(id);
        }
    }
}

void Gargoyle::activate(sim::World& world, NpcCombat& combat, sim::EntityId id, Monster& m) {
    m.moves = MeleeMoves::load(files_, formats::normalize_game_path(world.entity(id)->value("model")), "");
    m.active = true;
    combat.refit(world, id);
}

sim::EntityId Gargoyle::find_pillar(const sim::World& world, const formats::Vec3& from) {
    sim::EntityId best = sim::kNoEntity;
    float best_d = 0;
    for (const sim::EntityId id : world.find_by_name(kPillar)) {
        if (!there(world, id)) {
            continue;
        }
        if (const float d = distance(from, world.entity(id)->position()); best == sim::kNoEntity || d < best_d) {
            best = id;
            best_d = d;
        }
    }
    return best;
}

bool Gargoyle::busy(sim::EntityId id) const { return schedule(id) != Sched::None; }

Gargoyle::Sched Gargoyle::schedule(sim::EntityId id) const {
    const auto it = monsters_.find(id);
    return it == monsters_.end() ? Sched::None : it->second.sched;
}

sim::EntityId Gargoyle::pillar(sim::EntityId id) const {
    const auto it = monsters_.find(id);
    return it != monsters_.end() && it->second.sched == Sched::FindPillar ? it->second.pillar : sim::kNoEntity;
}

bool Gargoyle::refuses_knockback(const sim::World& world, sim::EntityId id, int bits, std::mt19937& rng) const {
    const auto* npc = monsters_.contains(id) ? dynamic_cast<const sim::Npc*>(world.entity(id)) : nullptr;
    const sim::Npc::Stone* stone = npc ? npc->stone() : nullptr;
    if (!stone) {
        return false;
    }
    return stone->dying || (bits & sim::damage_bits::Buckshot) != 0 ||
           std::uniform_int_distribution<int>(1, 100)(rng) > 50;
}

void Gargoyle::interrupt(sim::EntityId id) {
    const auto it = monsters_.find(id);
    if (it == monsters_.end() || it->second.sched == Sched::None || it->second.sched == Sched::Death) {
        return; // (In the melee, the knockback is NpcCombat's to wait out.)
    }
    it->second.fighter.stop();
    it->second.sched = Sched::Knocked;
}

void Gargoyle::say(const sim::World& world, sim::EntityId id, std::string_view what) {
    const sim::Entity* e = world.entity(id);
    log_.push_back((e && !e->targetname().empty() ? std::string(e->targetname()) : std::string("the Gargoyle")) + " " +
                   std::string(what));
}

// --- What he knows, and his choice --------------------------------------------------

void Gargoyle::look(sim::World& world, NpcCombat& combat, const sim::Player& player, sim::EntityId id, Monster& m,
                    float time) {
    const sim::EntityId foe = combat.foe(id);
    const bool npc = foe != sim::kNoEntity;
    m.has_enemy = combat.fighting(id) && (npc ? alive(world, foe) : !player.dead());
    if (!m.has_enemy) {
        m.unreachable = m.missed = false;
        return;
    }
    m.enemy = npc ? Foe::of(world, *world.entity(foe)) : Foe::of(player);
    m.known = combat.known(id).value_or(m.enemy.feet());
    if (time >= m.next_reach_look) {
        // The way from him to his enemy by the node graph (0x102ee380).
        // *OpenBL's:* none twice running, a second apart: an enemy in the
        // air has none either.
        m.next_reach_look = time + kUnreachableLook;
        const formats::Vec3 at = world.entity(id)->position();
        const NavGraph* graph = graph_ ? &*graph_ : combat.graph();
        const bool none =
            graph && !NavGraph::clear(world, id, at, m.known) && graph->path(world, id, at, m.known).empty();
        m.unreachable = none && m.missed;
        m.missed = none;
    }
}

bool Gargoyle::select(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m,
                      float time) {
    if (!m.has_enemy || !m.unreachable) {
        return false;
    }
    m.pillar = find_pillar(world, m.enemy.feet());
    if (m.pillar == sim::kNoEntity) {
        return false; // None left: the vampires' choice (NpcCombat's).
    }
    begin(world, actions, combat, id, m, Sched::FindPillar, time);
    m.stand = stand_by(world, combat, id, m.pillar);
    return true;
}

std::optional<formats::Vec3> Gargoyle::stand_by(const sim::World& world, const NpcCombat& combat, sim::EntityId id,
                                                sim::EntityId pillar) const {
    // (The original's way to it ends at the pillar's own middle, which its
    // tolerance of 40 units keeps him short of; the node its last leg
    // starts from is one a line reaches it from, 0x102f39a0.)
    const sim::Entity& me = *world.entity(id);
    const sim::NpcHull hull = sim::npc_hull(me);
    const formats::Vec3 goal = world.entity(pillar)->position();
    const auto from = [&](const formats::Vec3& a) -> std::optional<formats::Vec3> {
        const float d = flat(a, goal);
        if (d <= kPillarReach) {
            return a;
        }
        const float share = (kPillarReach - 2.0f) / d;
        const formats::Vec3 stand{goal[0] + (a[0] - goal[0]) * share, goal[1] + (a[1] - goal[1]) * share, goal[2]};
        const sim::Trace t = world.trace(
            {a[0], a[1], a[2] + 4.0f}, {stand[0], stand[1], goal[2] + 10.0f}, hull.mins, hull.maxs,
            sim::contents::Solid | sim::contents::Moveable | sim::contents::MonsterClip, id);
        return !t.start_solid && t.fraction >= 1.0f ? std::optional(stand) : std::nullopt;
    };
    if (const auto here = from(me.position())) {
        return here;
    }
    const NavGraph* graph = graph_ ? &*graph_ : combat.graph();
    std::optional<formats::Vec3> best;
    float best_d = 0;
    for (const formats::Vec3& node : graph ? graph->nodes() : std::vector<formats::Vec3>{}) {
        const float d = distance(node, goal);
        if (best && d >= best_d) {
            continue;
        }
        if (const auto stand = from(node)) {
            best = stand;
            best_d = d;
        }
    }
    return best;
}

bool Gargoyle::choose(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                      sim::EntityId id, float time) {
    const auto it = monsters_.find(id);
    if (it == monsters_.end() || !it->second.active || busy(id) || !alive(world, id)) {
        return false;
    }
    look(world, combat, player, id, it->second, time);
    return select(world, actions, combat, id, it->second, time);
}

// --- The schedules ------------------------------------------------------------------

void Gargoyle::begin(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m, Sched s,
                     float time) {
    if (m.sched == Sched::None) {
        combat.interrupt(id); // The melee's swing under way, if any, ends.
    }
    m.fighter.stop();
    say(world, id, std::string("starts ") + sched_name(s));
    m.sched = s;
    m.step = 0;
    m.until = time;
    m.walk = {};
    m.last_move = time;
    m.last_at = world.entity(id)->position();
    if (s == Sched::RepeatFindPillar) {
        actions.loop(world, id, "ACT_IDLE", time);
        m.until = time + kThink;
    } else if (s == Sched::Death) {
        // TASK_PLAY_SEQUENCE ACT_DIESIMPLE, held at its last frame until he
        // bursts, the same moment.
        const auto info = actions.sequence(world, id, kDying);
        actions.play(world, id, {std::string(kDying)}, time, 1.0f, false);
        m.until = time + (info && info->duration > 0.05f ? info->duration : kDeathFor);
    }
}

void Gargoyle::finish(sim::World& world, NpcActions& actions, Monster& m, sim::EntityId id) {
    m.sched = Sched::None;
    m.fighter.stop();
    m.pillar = sim::kNoEntity;
    actions.stop(world, id);
}

void Gargoyle::run(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, Monster& m, float time,
                   float dt, std::vector<NpcBlow>& blows) {
    sim::Entity& e = *world.entity(id);
    switch (m.sched) {
    case Sched::None:
        return;
    case Sched::Knocked:
        if (!actions.reacting(id)) {
            finish(world, actions, m, id);
        }
        return;
    case Sched::RepeatFindPillar:
        if (time >= m.until) {
            finish(world, actions, m, id);
        }
        return;
    case Sched::Death:
        if (time >= m.until) {
            // TASK_DIE_GIB (0x103790d0): OnGibDeath, then his death, the
            // killer himself, and his bursting (CorpseGib, 0x10327a90).
            say(world, id, "bursts");
            e.fire_output(world, "OnGibDeath", id);
            m.sched = Sched::None;
            world.kill_npc(id, id, true);
        }
        return;
    case Sched::FindPillar:
        break;
    }
    const formats::Vec3 at = e.position();
    if (m.step < 2 && !there(world, m.pillar)) {
        finish(world, actions, m, id); // Broken on his way to it (his walking into it does that too).
        return;
    }
    if (m.step == 0) {
        const formats::Vec3 goal = world.entity(m.pillar)->position();
        if (flat(at, goal) > kPillarReach) {
            const NavGraph* graph = graph_ ? &*graph_ : combat.graph();
            const auto there_now = m.stand ? npc_walk_to(world, actions, graph, e, m.walk, *m.stand, "ACT_WALK", 1.0f,
                                                         time, dt)
                                           : std::nullopt;
            if (flat(at, m.last_at) > 4.0f) {
                m.last_at = at;
                m.last_move = time;
            }
            if (!there_now || time - m.last_move > kStuck) {
                say(world, id, "finds no way to the pillar");
                begin(world, actions, combat, id, m, Sched::RepeatFindPillar, time);
                return;
            }
            if (!*there_now) {
                return;
            }
        }
        actions.loop(world, id, "ACT_IDLE", time);
        m.step = 1;
    }
    if (m.step == 1) {
        if (!npc_turn_to(world, e, yaw_to(at, world.entity(m.pillar)->position()), dt)) {
            return;
        }
        // TASK_BASH_TARGET: ACT_SPECIAL_ATTACK1, whose swing strikes it.
        const std::vector<const MeleeAttack*> smash = m.moves.of_activity(kSmash);
        if (smash.empty()) {
            finish(world, actions, m, id);
            return;
        }
        actions.play(world, id, {smash.front()->label}, time, 1.0f, false);
        m.fighter.start(*smash.front(), time);
        m.until = time + smash.front()->duration;
        m.step = 2;
        say(world, id, "smashes a pillar");
        return;
    }
    combat.note_swing(id, m.fighter, time);
    const formats::Vec3 p = m.enemy.feet();
    const formats::Vec3 lo{p[0] + m.enemy.mins()[0], p[1] + m.enemy.mins()[1], p[2] + m.enemy.mins()[2]};
    const formats::Vec3 hi{p[0] + m.enemy.maxs()[0], p[1] + m.enemy.maxs()[1], p[2] + m.enemy.maxs()[2]};
    for (const MeleeStrike& s : m.fighter.update(m.moves, time, at, e.yaw())) {
        combat.swing_at_things(world, id, m.fighter, s);
        // *OpenBL's:* the smash that reaches the pillar breaks it. Its
        // fist's blow alone is 1 of its 100 points (CVDmg_t::GetDmg).
        if (m.pillar != sim::kNoEntity && there(world, m.pillar) && m.fighter.struck(s, m.pillar)) {
            world.fire_input(m.pillar, "Break", "", id, id);
        }
        if (m.has_enemy && !m.fighter.struck(s, m.enemy.id()) && strike_meets_box(s, lo, hi)) {
            m.fighter.mark_struck(s, m.enemy.id());
            NpcBlow blow;
            blow.attacker = id;
            blow.attack = m.fighter.current();
            blow.hit = s.hit;
            blow.victim = m.enemy.player ? sim::kNoEntity : m.enemy.id();
            blows.push_back(std::move(blow));
        }
    }
    if (time >= m.until) {
        finish(world, actions, m, id);
    }
}

// --- What is in his way ---------------------------------------------------------------

void Gargoyle::obstructions(sim::World& world, sim::EntityId id, const formats::Vec3& velocity) {
    // RunAI (0x10378b80), each think: what stands in the 24 units before him
    // and he cannot step onto. A prop_dynamic breaks (0x10379b40: its Break,
    // whatever its health); a physics prop is pushed aside.
    const auto named_pillar = [&](sim::EntityId other) {
        const sim::Entity* e = other == sim::kNoEntity ? nullptr : world.entity(other);
        return e && (formats::iequals(e->targetname(), kPillar) || formats::iequals(e->targetname(), kCentralPillar));
    };
    const sim::EntityId met = npc_push_obstruction(world, id, velocity, true);
    if (const sim::Entity* e = met == sim::kNoEntity ? nullptr : world.entity(met);
        e && formats::iequals(e->classname(), "prop_dynamic")) {
        say(world, id, "breaks " + (e->targetname().empty() ? std::string("what stands in his way") : e->targetname()));
        world.fire_input(met, "Break", "", id, id);
        return;
    }
    // Touch (0x1037a270): a pillar he moves against, wherever he faces, takes
    // a club's 10.
    const float speed = std::hypot(velocity[0], velocity[1]);
    if (speed < 1.0f) {
        return;
    }
    const sim::Entity& me = *world.entity(id);
    const formats::Vec3 at = me.position();
    const sim::NpcHull hull = sim::npc_hull(me);
    const formats::Vec3 from{at[0], at[1], at[2] + 4.0f};
    const formats::Vec3 to{from[0] + velocity[0] / speed * kTouch, from[1] + velocity[1] / speed * kTouch, from[2]};
    const sim::Trace t = world.trace(from, to, hull.mins, hull.maxs, sim::contents::Solid | sim::contents::Moveable, id);
    if (t.entity >= 0 && (t.fraction < 1.0f || t.start_solid) && named_pillar(static_cast<sim::EntityId>(t.entity))) {
        world.damage(static_cast<sim::EntityId>(t.entity), {kTouchDamage, sim::damage_bits::Club, at, id, {}, 0});
    }
}

// --- His animations' events -------------------------------------------------------------

void Gargoyle::exert(sim::World& world, sim::EntityId id) {
    // AttackSound (0x1037a100), as an attack's task starts.
    const int n = std::uniform_int_distribution<int>(1, 3)(world.sound_rng());
    world.play_sound(id, std::string(kSounds) + "exert_heavy_" + std::to_string(n) + ".wav", 1.0f, 75);
}

void Gargoyle::event(sim::World& world, sim::EntityId id, std::int32_t number) {
    // HandleAnimEvent (0x103786c0).
    if (number == 2) {
        world.play_sound(id, std::string(kSounds) + "roar2.wav", 1.0f, 75); // As his charge begins.
    } // (His steps, 2050 and 2051: sim::play_npc_footstep.)
}

// --- Each step ----------------------------------------------------------------------

std::vector<NpcBlow> Gargoyle::update(sim::World& world, NpcActions& actions, NpcCombat& combat,
                                      const sim::Player& player, float time, float dt,
                                      const std::function<bool(sim::EntityId)>& taken) {
    find(world, actions);
    std::vector<NpcBlow> blows;
    if (monsters_.empty()) {
        return blows;
    }
    for (const NpcActions::ModelEvent& ev :
         actions.take_model_events([this](sim::EntityId id) { return monsters_.contains(id); })) {
        if (alive(world, ev.npc)) {
            event(world, ev.npc, ev.id);
        }
    }
    for (auto& [id, m] : monsters_) {
        const sim::Entity* e = world.entity(id);
        if (!alive(world, id) || e->hidden()) {
            m.sched = Sched::None;
            m.fighter.stop();
            m.pushed_at = -1;
            continue;
        }
        const auto* npc = dynamic_cast<const sim::Npc*>(e);
        if (!m.active) {
            activate(world, combat, id, m);
            m.hits = npc->hits();
        }
        if (npc->stone() && npc->stone()->dying) {
            // SCHED_VGARGOYLE_DEATH: nothing cuts it short.
            if (m.sched != Sched::Death) {
                begin(world, actions, combat, id, m, Sched::Death, time);
            }
            run(world, actions, combat, id, m, time, dt, blows);
            continue;
        }
        if (taken && taken(id)) {
            m.sched = Sched::None;
            m.fighter.stop();
            m.pushed_at = -1;
            continue;
        }
        // Hurt, he hates the player (World::hurt_npc) and turns on
        // them, seen or not (SCHED_VGARGOYLE_INVESTIGATE_UNKNOWN_ATTACK
        // looks at the player).
        if (npc->hits() != m.hits) {
            m.hits = npc->hits();
            if (e->hates_player() && !player.dead() && !combat.fighting(id)) {
                combat.provoke(world, id);
            }
        }
        if (time >= m.next_think) {
            m.next_think = time + kThink;
            const sim::EntityId was = m.has_enemy ? m.enemy.id() : sim::kNoEntity;
            const bool had = m.has_enemy;
            look(world, combat, player, id, m, time);
            const formats::Vec3 at = e->position();
            if (const float past = time - m.pushed_at; m.pushed_at >= 0 && past > 0 && past <= 3.0f * kThink) {
                obstructions(world, id,
                             {(at[0] - m.pushed_from[0]) / past, (at[1] - m.pushed_from[1]) / past,
                              (at[2] - m.pushed_from[2]) / past});
            }
            m.pushed_from = at;
            m.pushed_at = time;
            if (m.sched == Sched::FindPillar && (!m.has_enemy || (had && was != m.enemy.id()))) {
                finish(world, actions, m, id); // (ENEMY_DEAD, NEW_ENEMY.)
            } else if (m.sched == Sched::None && m.has_enemy && combat.brawl(id) == NpcCombat::Brawl::None &&
                       time - m.until > kUnreachableLook) {
                // Out of the melee (hunting, or an enemy out of reach), where
                // none of its schedules end: his choice every second.
                m.until = time;
                select(world, actions, combat, id, m, time);
            }
        }
        if (const float swung = combat.last_attack(id); swung != m.combat_attack) {
            m.combat_attack = swung;
            if (swung > -1e8f) {
                exert(world, id);
            }
        }
        run(world, actions, combat, id, m, time, dt, blows);
    }
    return blows;
}

} // namespace openbl::game
