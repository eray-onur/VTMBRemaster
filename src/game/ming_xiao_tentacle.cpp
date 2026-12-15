#include "openbl/game/ming_xiao_tentacle.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace openbl::game {

namespace {

constexpr float kDegrees = 57.29577951308232f;
// IsAreaClear's and CanStandAt's mask (0x202400b): the world, windows,
// grates, movers, monster clips and the standing.
constexpr std::int32_t kAreaMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                   sim::contents::Moveable | sim::contents::MonsterClip |
                                   sim::contents::Monster;
constexpr const char* kBabyModel = "models/character/monster/MingXiao/MingXiao_baby/MingXiao_baby.mdl";
constexpr const char* kTransformationModel = "models/character/monster/MingXiao/MingXiao_transformation.mdl";
constexpr const char* kHitGround = "character/monster/ming xiao/tentacle_hit_ground.wav";
constexpr const char* kFlopping = "character/monster/ming xiao/tentacle_flopping_loop.wav";

float uniform(std::mt19937& rng, float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(rng);
}

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

bool hates_player(const sim::Entity& e) {
    return std::string_view(e.value("player_reaction")).starts_with("D_HT");
}

bool dying_sched(MingXiaoTentacle::Sched s) {
    return s == MingXiaoTentacle::Sched::DelayedDie || s == MingXiaoTentacle::Sched::ExplodeDie ||
           s == MingXiaoTentacle::Sched::SimpleDie;
}

constexpr float kNever = std::numeric_limits<float>::infinity();

} // namespace

void MingXiaoTentacle::reset(std::string_view map) {
    reset(NavGraph::load(files_, map, sim::kMingTentacleHull));
}

void MingXiaoTentacle::reset(std::optional<NavGraph> graph) {
    graph_ = std::move(graph);
    lives_.clear();
    handed_.clear();
    hints_.clear();
    hints_read_ = false;
    hint_cursor_ = -1;
    effects_.clear();
    log_.clear();
}

void MingXiaoTentacle::link(MingXiao& ming) {
    ming_ = &ming;
    ming.set_tentacles(this);
}

bool MingXiaoTentacle::driving(sim::EntityId id) const {
    const auto it = lives_.find(id);
    return it != lives_.end() && !it->second.dead_seen && it->second.sched != Sched::None;
}

MingXiaoTentacle::Sched MingXiaoTentacle::schedule(sim::EntityId id) const {
    const auto it = lives_.find(id);
    return it == lives_.end() ? Sched::None : it->second.sched;
}

std::optional<formats::Vec3> MingXiaoTentacle::goal(sim::EntityId id) const {
    const auto it = lives_.find(id);
    return it == lives_.end() ? std::nullopt : it->second.goal;
}

void MingXiaoTentacle::hand_enemy(sim::EntityId id, const formats::Vec3& known) {
    handed_[id] = known;
}

void MingXiaoTentacle::coordinate(sim::World& world, sim::EntityId ming, sim::EntityId id) {
    // 0x103998d0: not in HIDE (0x163) nor SCATTER (0x165), a grub, within
    // 128 units of her (3D), and its way from her, normalised, at least 0.25
    // along her facing (m_vecForward, its x and y alone) -> 0x1039ef90.
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    const sim::Entity* her = world.entity(ming);
    sim::MingXiaoTentacleState* t = npc ? npc->ming_xiao_tentacle() : nullptr;
    if (!t || !her || npc->removed()) {
        return;
    }
    const Sched s = schedule(id);
    if (s == Sched::Hide || s == Sched::Scatter || t->phase != sim::MingXiaoTentacleState::Grub) {
        return;
    }
    const formats::Vec3 at = npc->position(), from = her->position();
    formats::Vec3 way{at[0] - from[0], at[1] - from[1], at[2] - from[2]};
    const float d = std::sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
    if (d > kCoordinateReach) {
        return;
    }
    if (d > 0.0f) {
        way = {way[0] / d, way[1] / d, way[2] / d};
    }
    // (Her m_vecForward: her facing, *inferred*: where the field is written
    // was not read.)
    const float yaw = her->yaw() / kDegrees;
    if (way[0] * std::cos(yaw) + way[1] * std::sin(yaw) < kCoordinateAhead) {
        return;
    }
    if (!t->scatter) {
        log_.push_back(std::string(npc->targetname()) + " #" + std::to_string(id) +
                       " is told to scatter from Ming Xiao");
    }
    t->scatter = true;
    t->scatter_center = from;
    world.touch();
}

void MingXiaoTentacle::say(const sim::World& world, sim::EntityId id, std::string_view what) {
    const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(id));
    const sim::MingXiaoTentacleState* t = npc ? npc->ming_xiao_tentacle() : nullptr;
    std::string name = npc && !npc->targetname().empty() ? std::string(npc->targetname()) : "Tentacle";
    name += " #" + std::to_string(id);
    if (t && t->tentacle_id >= 0) {
        name += " (her tentacle " + std::to_string(t->tentacle_id) + ")";
    }
    log_.push_back(name + " " + std::string(what));
}

bool MingXiaoTentacle::area_clear(const sim::World& world, sim::EntityId id, const formats::Vec3& at) const {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return false;
    }
    const sim::NpcHull hull = sim::npc_hull(*e);
    const sim::Trace t = world.trace(at, at, hull.mins, hull.maxs, kAreaMask, id);
    return !t.start_solid && !t.all_solid;
}

std::optional<formats::Vec3> MingXiaoTentacle::back_away(const sim::World& world, sim::EntityId id,
                                                         const formats::Vec3& from, bool jitter,
                                                         std::mt19937& rng) const {
    // FindBackAwayPos (0x102edae0): FindBackAwayNode (0x103008f0), with
    // CanStandAt at each node, from the node nearest it, 512 units.
    if (!graph_) {
        return std::nullopt;
    }
    const auto node = graph_->back_away_node(
        world, id, from, kBackAway, [&](const formats::Vec3& p) { return area_clear(world, id, p); });
    if (!node || !jitter) {
        return node;
    }
    // FIND_EVADE_PATH (StartTask 0x1039c4c0): five points round the node,
    // the first IsAreaClear kept, else the node. Along the axis where the
    // threat lies farther off, 0 to 60 units in the sign of threat less
    // node; along the other, -80 to 80; half its step height up.
    const float dx = from[0] - (*node)[0], dy = from[1] - (*node)[1];
    for (int i = 0; i < 5; ++i) {
        const bool along_x = std::abs(dx) > std::abs(dy);
        const float major = along_x ? dx : dy;
        const float lean = major > 0.0f ? uniform(rng, 0.0f, 60.0f) : uniform(rng, -60.0f, 0.0f);
        const float side = uniform(rng, -80.0f, 80.0f);
        const formats::Vec3 p{(*node)[0] + (along_x ? lean : side), (*node)[1] + (along_x ? side : lean),
                              (*node)[2] + kStepHeight * 0.5f};
        if (area_clear(world, id, p)) {
            return p;
        }
    }
    return node;
}

void MingXiaoTentacle::gather(sim::World& world, const sim::Player& player, sim::EntityId id, Life& l,
                              float time) {
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    sim::MingXiaoTentacleState* t = npc ? npc->ming_xiao_tentacle() : nullptr;
    if (!t) {
        return;
    }
    const formats::Vec3 feet = player.feet();
    // The base's: the player its enemy once it sees them (it hates them,
    // D_HT 5 from its maker), or struck by them, or handed over by her.
    const sim::Awareness* a = world.perception().awareness(id);
    const bool sees = !player.dead() && hates_player(*npc) && a && a->sees;
    l.new_enemy = false;
    if (const auto h = handed_.find(id); h != handed_.end()) {
        if (!l.enemy && !player.dead()) {
            l.new_enemy = true; // COND_NEW_ENEMY.
            l.known = h->second;
            say(world, id, "is handed the player as its enemy");
        }
        l.enemy = !player.dead();
        l.lost = false;
        l.lost_at = time;
        handed_.erase(h);
    }
    if (npc->hits() != l.hits) {
        l.hits = npc->hits();
        if (npc->last_attacker() == player.id() && !player.dead() && !l.enemy) {
            l.enemy = true;
            l.new_enemy = true;
            l.known = feet;
            l.lost = false;
            l.lost_at = time;
        }
    }
    if (sees) {
        if (!l.enemy) {
            l.new_enemy = true;
            say(world, id, "sees the player");
        }
        l.enemy = true;
        l.known = feet;
        l.lost_at = -1;
        l.lost = false;
    } else if (l.enemy) {
        // Its memory of the player (as game::MingXiao's): their true place a
        // while after sight, then a minute unseen and it has lost them.
        if (l.lost_at < 0) {
            l.lost_at = time;
        }
        if (time - l.lost_at < kFreeKnowledge) {
            l.known = feet;
        }
        if (!l.lost && time - l.lost_at >= kDiscard) {
            l.lost = true; // COND_LOST_ENEMY.
            l.enemy = false;
            say(world, id, "has lost the player");
        }
    }
    if (player.dead()) {
        l.enemy = false;
    }
    l.sees = sees;
    // Its own (0x1039ec10): FLEE and PHASE_EXPIRED cleared, then the
    // player within 256 (m_flEnemyDist: from where it thinks they are) with
    // its failed-evade time out, and its phase over.
    const double now = world.time();
    l.flee = l.enemy && now >= t->failed_evade && distance(l.known, npc->position()) <= kEvadeReach;
    l.phase_expired = now >= t->phase_expire;
}

bool MingXiaoTentacle::interrupted(const sim::MingXiaoTentacleState& t, const Life& l) const {
    // The schedules' interrupts (scheds.txt).
    switch (l.sched) {
    case Sched::None:
        return true;
    case Sched::Wriggle:
    case Sched::TransformToGrubIdle:
        return l.phase_expired;
    case Sched::GrubIdle:
        return l.new_enemy || l.sees || t.scatter;
    case Sched::Evade:
        return l.lost || t.scatter;
    case Sched::EvadeFailed:
        return t.scatter;
    case Sched::Taunt:
        return l.lost || l.flee || t.scatter;
    default:
        return false;
    }
}

MingXiaoTentacle::Sched MingXiaoTentacle::select(sim::World& world, sim::EntityId id, Life& l,
                                                 std::mt19937& rng) {
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    sim::MingXiaoTentacleState* t = npc ? npc->ming_xiao_tentacle() : nullptr;
    if (!t) {
        return Sched::None;
    }
    // SelectIdealState (0x1039e310): alert with an enemy, else idle (the
    // ideal state taken as a schedule is chosen, *inferred*: Source's
    // MaintainSchedule).
    l.combat = l.enemy;
    world.perception().set_fighting(id, l.combat);
    // SelectSchedule (0x1039de20): the phase's time set as it is first
    // chosen in.
    const double now = world.time();
    if (t->phase_expire == 0) {
        const int p = t->phase;
        t->phase_expire = now + (p >= 0 && p <= 3 ? kPhaseTimes[p] : kPhaseTimes[0]);
    }
    const bool expired = now >= t->phase_expire;
    switch (t->phase) {
    case sim::MingXiaoTentacleState::Tentacle:
        return expired ? Sched::TransformToGrub : Sched::Wriggle;
    case sim::MingXiaoTentacleState::TentacleToGrub:
        return expired ? Sched::StartGrub : Sched::TransformToGrubIdle;
    case sim::MingXiaoTentacleState::Grub: {
        // Its phase over and her RequestProxy (0x10397b40) letting it, it
        // rises into a proxy: where it is if there is room for her
        // (TRANSFORM_TO_PROXY), else where a hint has room first (_PRE).
        // Idle, that or GRUB_IDLE; alert, after a scatter it was told.
        const auto rise = [&]() -> std::optional<Sched> {
            if (!expired || !request_proxy(world, id)) {
                return std::nullopt;
            }
            return room_to_rise(world, id, npc->position()) ? Sched::TransformToProxy
                                                            : Sched::TransformToProxyPre;
        };
        if (!l.combat) {
            return rise().value_or(Sched::GrubIdle);
        }
        if (t->scatter) {
            t->scatter = false;
            return Sched::Scatter;
        }
        if (const auto s = rise()) {
            return *s;
        }
        if (now < t->failed_evade) {
            // (The original first offers its enemy to vt+0x970; nothing it
            // runs sets the failed-evade time, so neither is ever reached.)
            return Sched::Wander;
        }
        if (distance(l.known, npc->position()) <= kEvadeReach) {
            return Sched::Evade;
        }
        if (now >= t->hide_ready && std::uniform_int_distribution<int>(0, 99)(rng) < 50) {
            return Sched::Hide;
        }
        return Sched::Taunt;
    }
    default:
        // Rising into a proxy (its morph cut short: a game loaded): again,
        // where there is room for her, else where a hint has it.
        return room_to_rise(world, id, npc->position()) ? Sched::TransformToProxy
                                                        : Sched::TransformToProxyPre;
    }
}

bool MingXiaoTentacle::request_proxy(sim::World& world, sim::EntityId id) {
    const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(id));
    const sim::MingXiaoTentacleState* t = npc ? npc->ming_xiao_tentacle() : nullptr;
    auto* ming = t ? dynamic_cast<sim::Npc*>(world.entity(t->mother)) : nullptr;
    return ming && !ming->removed() && ming->ming_xiao() && sim::ming_xiao_request_proxy(world, *ming, id);
}

bool MingXiaoTentacle::room_to_rise(const sim::World& world, sim::EntityId id,
                                    const formats::Vec3& at) const {
    // 0x1039ee20: IsAreaClear (0x102a0fb0) at `at`, MASK 0x202400b, past
    // itself, for MING_XIAO_HULL's mins and maxs with their x and y doubled.
    const formats::Vec3 mins{sim::kMingXiaoHullMins[0] * 2.0f, sim::kMingXiaoHullMins[1] * 2.0f,
                             sim::kMingXiaoHullMins[2]};
    const formats::Vec3 maxs{sim::kMingXiaoHullMaxs[0] * 2.0f, sim::kMingXiaoHullMaxs[1] * 2.0f,
                             sim::kMingXiaoHullMaxs[2]};
    const sim::Trace t = world.trace(at, at, mins, maxs, kAreaMask, id);
    return !t.start_solid && !t.all_solid;
}

std::optional<formats::Vec3> MingXiaoTentacle::transform_hint(sim::World& world, sim::EntityId id) {
    // The hints: each entity with a hint type (*inferred:* those the
    // original makes CAI_Hints of), the map's last first (CAI_Hint's list
    // takes each new one at its head, 0x102d2e84).
    if (!hints_read_) {
        hints_read_ = true;
        for (auto i = static_cast<sim::EntityId>(world.entity_count()); i-- > 0;) {
            const sim::Entity* e = world.entity(i);
            const std::string_view type = e && !e->removed() ? e->value("hinttype") : std::string_view{};
            if (!type.empty()) {
                hints_.emplace_back(i, std::atoi(std::string(type).c_str()));
            }
        }
    }
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    // From the cursor (or the head), the first TransformHint; none, the
    // cursor back to the head, and nothing this time (the task neither
    // done nor failed). The cursor then on past it, whatever comes of it.
    std::size_t i = hint_cursor_ < 0 ? 0 : static_cast<std::size_t>(hint_cursor_);
    while (i < hints_.size() && hints_[i].second != sim::kMingTransformHint) {
        ++i;
    }
    if (i >= hints_.size()) {
        hint_cursor_ = -1;
        return std::nullopt;
    }
    hint_cursor_ = i + 1 < hints_.size() ? static_cast<int>(i + 1) : -1;
    const sim::Entity* hint = world.entity(hints_[i].first);
    if (!hint) {
        return std::nullopt;
    }
    // Room for her there, and a way there (the navigator's SetGoal:
    // GOALTYPE_LOCATION, ACT_RUN).
    const formats::Vec3 at = hint->origin();
    if (!room_to_rise(world, id, at) || (!NavGraph::clear(world, id, e->position(), at) &&
                                         (!graph_ || graph_->path(world, id, e->position(), at).empty()))) {
        return std::nullopt;
    }
    return at;
}

bool MingXiaoTentacle::morph(sim::World& world, NpcActions& actions, sim::EntityId id, const Life& l,
                             float time) {
    // Its RunTask (case 0x14c), each frame (its StartTask set
    // m_bForceFrequentThink): with its model's n flex controllers (at most
    // one: done at once), the time since the task began, 0 to 4 s, sweeps
    // them in turn, controller i (F01 the first, SetFlexWeight by name) at
    // 1 when the time is i times 4 / (n - 1) and down to 0 that far either
    // side; at 4 s, done.
    const sim::Entity* e = world.entity(id);
    const auto model =
        e ? actions.model(formats::normalize_game_path(std::string(e->value("model")))) : nullptr;
    const std::size_t n = model ? model->flex_controllers.size() : 0;
    if (n <= 1) {
        return true;
    }
    const float elapsed = std::clamp(time - l.morph_start, 0.0f, kMorphTime);
    const float step = kMorphTime / static_cast<float>(n - 1);
    for (std::size_t i = 0; i < n; ++i) {
        char name[16];
        std::snprintf(name, sizeof name, "F%02d", static_cast<int>(i + 1));
        actions.set_flex(id, name,
                         std::max(0.0f, 1.0f - std::abs(elapsed - static_cast<float>(i) * step) / step));
    }
    return elapsed >= kMorphTime;
}

void MingXiaoTentacle::spawn_proxy(sim::World& world, sim::EntityId id, Life& l) {
    // 0x1039ef10: its Ming's SpawnProxy (her enemy handed to the proxy:
    // game::MingXiao's); with her or without, UTIL_Remove: it goes.
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    const sim::MingXiaoTentacleState* t = npc ? npc->ming_xiao_tentacle() : nullptr;
    auto* ming = t ? dynamic_cast<sim::Npc*>(world.entity(t->mother)) : nullptr;
    if (npc && ming && !ming->removed() && ming->ming_xiao()) {
        const sim::EntityId proxy =
            ming_ ? ming_->spawn_proxy(world, *ming, *npc) : sim::ming_xiao_spawn_proxy(world, *ming, *npc);
        say(world, id, proxy != sim::kNoEntity ? "rises as a proxy, and goes" : "makes no proxy, and goes");
    } else {
        say(world, id, "has no Ming Xiao to rise for, and goes");
    }
    l.sched = Sched::None;
    l.dead_seen = true;
    l.walk = {};
    l.goal.reset();
    world.remove(id);
}

void MingXiaoTentacle::scatter_grubs(sim::World& world, sim::EntityId id) {
    // Her 0x10397e00 (its Ming's): each severed tentacle of hers alive but
    // this one told to scatter (0x1039ef90: COND_VMING_XIAO_TENTACLE_SCATTER)
    // from this one's place, whatever its phase.
    const sim::Entity* e = world.entity(id);
    const auto* npc = dynamic_cast<const sim::Npc*>(e);
    const sim::MingXiaoTentacleState* t = npc ? npc->ming_xiao_tentacle() : nullptr;
    const auto* ming = t ? dynamic_cast<const sim::Npc*>(world.entity(t->mother)) : nullptr;
    if (!ming || !ming->ming_xiao()) {
        return;
    }
    for (const sim::EntityId other : ming->ming_xiao()->severed) {
        auto* o = other != id ? dynamic_cast<sim::Npc*>(world.entity(other)) : nullptr;
        const sim::Character* c = o ? world.character(other) : nullptr;
        if (o && !o->removed() && o->ming_xiao_tentacle() && c && !sim::dead(*c)) {
            o->ming_xiao_tentacle()->scatter = true;
            o->ming_xiao_tentacle()->scatter_center = e->position();
        }
    }
    world.touch();
}

void MingXiaoTentacle::loop(sim::World& world, NpcActions& actions, sim::EntityId id, Life& l,
                            std::string_view activity, float time) {
    if (l.activity == activity && actions.playing(id)) {
        return;
    }
    l.activity = std::string(activity);
    actions.loop(world, id, activity, time);
}

bool MingXiaoTentacle::play(sim::World& world, NpcActions& actions, sim::EntityId id, Life& l,
                            std::string_view activity, float time, std::mt19937& rng, bool hold) {
    // TASK_PLAY_SEQUENCE: one of the activity's sequences by weight, played
    // to its end.
    const auto info = actions.weighted(world, id, activity, rng);
    if (!info || !actions.play(world, id, {info->label}, time,
                               hold ? std::optional<float>(1.0f) : std::nullopt, false)) {
        return false;
    }
    l.activity = std::string(activity);
    l.until = time + info->duration;
    return true;
}

void MingXiaoTentacle::stop_flopping(sim::World& world, Life& l) {
    // 0x1039f310: EmitSound(SND_STOP) on its channel.
    if (l.flopping != 0) {
        world.stop_sound(l.flopping);
        l.flopping = 0;
    }
}

void MingXiaoTentacle::change_model(sim::World& world, sim::EntityId id, int phase) {
    // TASK_VMING_XIAO_TENTACLE_CHANGE_MODEL (0x1039c4c0's case 0x14b): the
    // grub's model and MING_XIAO_TENTACLE_HULL, turning into one with
    // Ming_xiao_tentacle_transform_emitter at its place; rising into a proxy,
    // MingXiao_transformation.mdl and her hull with
    // Ming_xiao_baby_transform_emitter (not in the shipped particles/); then
    // its hull size (SetHullSizeNormal). Its attack extents (SetAttackExtents:
    // 64 by 64 by 32 rising, 0 as the grub) OpenBL keeps none of.
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    sim::MingXiaoTentacleState* t = npc ? npc->ming_xiao_tentacle() : nullptr;
    if (!t) {
        return;
    }
    const formats::Vec3 at = npc->position();
    if (phase == sim::MingXiaoTentacleState::GrubToProxy) {
        world.set_model(id, kTransformationModel);
        t->hull = sim::kMingXiaoHull;
        effects_.push_back({"Ming_xiao_baby_transform_emitter", id, false, 5.0f, {}, at});
    } else {
        world.set_model(id, kBabyModel);
        t->hull = sim::kMingTentacleHull;
        if (phase != sim::MingXiaoTentacleState::Grub) {
            effects_.push_back({"Ming_xiao_tentacle_transform_emitter", id, false, 5.0f, {}, at});
        }
    }
    world.touch();
}

void MingXiaoTentacle::change_phase(sim::World& world, sim::EntityId id, Life& l, int phase) {
    // TASK_VMING_XIAO_TENTACLE_CHANGE_PHASE (case 0x14a): unchanged, done;
    // else its flopping stopped, the phase, invincible but as the grub, and
    // the phase's time to be set.
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    sim::MingXiaoTentacleState* t = npc ? npc->ming_xiao_tentacle() : nullptr;
    if (!t || t->phase == phase) {
        return;
    }
    stop_flopping(world, l);
    t->phase = phase;
    npc->set_value("invincible", phase != sim::MingXiaoTentacleState::Grub ? "1" : "0");
    t->phase_expire = 0;
    world.touch();
    static constexpr const char* kPhases[] = {"is a flopping tentacle", "is turning into a grub", "is a grub",
                                              "is rising into a proxy"};
    say(world, id, kPhases[std::clamp(phase, 0, 3)]);
}

std::optional<bool> MingXiaoTentacle::run_to(sim::World& world, NpcActions& actions, sim::EntityId id,
                                             Life& l, float time, float dt) {
    sim::Entity* e = world.entity(id);
    if (!e || !l.goal) {
        return std::nullopt;
    }
    // TASK_RUN_PATH, TASK_WAIT_FOR_MOVEMENT: ACT_RUN (its Walk and Run both).
    l.activity = "ACT_RUN";
    const auto there = npc_walk_to(world, actions, graph_ ? &*graph_ : nullptr, *e, l.walk, *l.goal,
                                   "ACT_RUN", l.tolerance, time, dt);
    if (there && !*there) {
        // A run that gets nowhere fails (OpenBL's, as game::MingXiao's).
        if (distance(e->position(), l.moved_from) > 16.0f) {
            l.moved_from = e->position();
            l.moved_at = time;
        } else if (time - l.moved_at > kStuck) {
            return std::nullopt;
        }
    }
    return there;
}

void MingXiaoTentacle::begin(sim::World& world, NpcActions& actions, sim::EntityId id, Life& l, Sched s,
                             float time, std::mt19937& rng) {
    sim::Entity* e = world.entity(id);
    auto* npc = dynamic_cast<sim::Npc*>(e);
    sim::MingXiaoTentacleState* t = npc ? npc->ming_xiao_tentacle() : nullptr;
    if (!t) {
        return;
    }
    static constexpr const char* kNames[] = {"none",
                                             "wriggles",
                                             "turns into a grub",
                                             "waits, turning into a grub",
                                             "starts as a grub",
                                             "waits as a grub",
                                             "runs from the player",
                                             "fails to run from the player",
                                             "taunts the player",
                                             "hides behind Ming Xiao",
                                             "scatters",
                                             "scatters anywhere",
                                             "fails to scatter",
                                             "flinches",
                                             "wanders",
                                             "dies, a moment on",
                                             "dies, bursting",
                                             "dies",
                                             "morphs",
                                             "looks for room to rise into a proxy",
                                             "finds no room to rise, and scatters the grubs"};
    if (s != l.sched || s == Sched::TakeHit || s == Sched::Scatter) {
        say(world, id, kNames[static_cast<int>(s)]);
    }
    l.sched = s;
    l.step = 0;
    l.walk = {};
    l.goal.reset();
    l.tolerance = kTolerance;
    l.moved_at = time;
    l.moved_from = e->position();
    l.face = false;
    l.until = kNever;
    switch (s) {
    case Sched::None:
        return;
    case Sched::Wriggle:
    case Sched::TransformToGrubIdle:
        // TASK_PLAY_SEQUENCE ACT_IDLE, TASK_WAIT_INDEFINITE.
        loop(world, actions, id, l, "ACT_IDLE", time);
        return;
    case Sched::TransformToGrub:
        // CHANGE_MODEL and CHANGE_PHASE TENTACLE_TO_GRUB, TASK_PLAY_SEQUENCE ACT_IDLE.
        change_model(world, id, sim::MingXiaoTentacleState::TentacleToGrub);
        change_phase(world, id, l, sim::MingXiaoTentacleState::TentacleToGrub);
        if (!play(world, actions, id, l, "ACT_IDLE", time, rng)) {
            l.until = time;
        }
        return;
    case Sched::StartGrub:
        // CHANGE_MODEL and CHANGE_PHASE GRUB, ACT_IDLE, TASK_WAIT_RANDOM 1.
        change_model(world, id, sim::MingXiaoTentacleState::Grub);
        change_phase(world, id, l, sim::MingXiaoTentacleState::Grub);
        loop(world, actions, id, l, "ACT_IDLE", time);
        l.until = time + uniform(rng, 0.0f, 1.0f);
        return;
    case Sched::GrubIdle:
        // ACT_IDLE, TASK_WAIT 5, TASK_WAIT_RANDOM 5.
        loop(world, actions, id, l, "ACT_IDLE", time);
        l.until = time + 5.0f + uniform(rng, 0.0f, 5.0f);
        return;
    case Sched::Evade: {
        // TASK_SET_TOLERANCE_DISTANCE 12, FIND_EVADE_PATH (case 0x14f):
        // FindBackAwayPos from the player, jittered; the run there found
        // (SetGoal, ACT_RUN), its re-aim due in 1 to 2 s; TASK_RUN_PATH,
        // TASK_WAIT_FOR_MOVEMENT.
        l.tolerance = kEvadeTolerance;
        const sim::Player* player = world.player();
        if (!l.enemy || !player) {
            fail(world, actions, id, l, time, rng); // (6: no enemy.)
            return;
        }
        l.goal = back_away(world, id, player->feet(), true, rng);
        if (!l.goal) {
            say(world, id, "finds nowhere to run from the player");
            fail(world, actions, id, l, time, rng); // (7.)
            return;
        }
        if (!NavGraph::clear(world, id, e->position(), *l.goal) &&
            (!graph_ || graph_->path(world, id, e->position(), *l.goal).empty())) {
            say(world, id, "finds no way to run from the player");
            fail(world, actions, id, l, time, rng); // (0xc: SetGoal.)
            return;
        }
        t->update_evade = world.time() + uniform(rng, 1.0f, 2.0f);
        return;
    }
    case Sched::EvadeFailed:
        // TASKS_FACE_ENEMY, ACT_SMALL_FLINCH, TASK_WAIT 0.25, _RANDOM 0.5.
        l.face = true;
        loop(world, actions, id, l, "ACT_SMALL_FLINCH", time);
        l.until = time + 0.25f + uniform(rng, 0.0f, 0.5f);
        return;
    case Sched::Taunt:
        // ACT_IDLE, TASKS_FACE_ENEMY, TASK_WAIT 1, TASK_WAIT_RANDOM 2.
        loop(world, actions, id, l, "ACT_IDLE", time);
        l.face = true;
        l.until = time + 1.0f + uniform(rng, 0.0f, 2.0f);
        return;
    case Sched::Hide:
    case Sched::Scatter:
        // ACT_IDLE, TASK_WAIT 0.2, TASK_WAIT_RANDOM 0.4; then its path.
        loop(world, actions, id, l, "ACT_IDLE", time);
        l.until = time + 0.2f + uniform(rng, 0.0f, 0.4f);
        return;
    case Sched::ScatterRandom: {
        // TASK_GET_PATH_TO_RANDOM_NODE 256 (the base's, 0x10285d7f):
        // SetRandomGoal along its facing; TASK_RUN_PATH, _WAIT_FOR_MOVEMENT.
        const float yaw = e->yaw() / kDegrees;
        const auto path = graph_
                              ? graph_->short_random_path(
                                    world, id, kRandomPath, {std::cos(yaw), std::sin(yaw), 0.0f},
                                    [&](std::size_t n) { return ming_ && ming_->node_locked(n, time); }, rng)
                              : std::vector<formats::Vec3>{};
        if (path.empty()) {
            say(world, id, "finds no way anywhere");
            fail(world, actions, id, l, time, rng);
            return;
        }
        l.goal = path.back();
        l.walk.path = path;
        l.walk.planned_for = path.back();
        l.walk.next_plan = time + 1.0f;
        return;
    }
    case Sched::ScatterFailed:
        // ACT_IDLE, TASK_SET_SCHEDULE SCATTER.
        loop(world, actions, id, l, "ACT_IDLE", time);
        begin(world, actions, id, l, Sched::Scatter, time, rng);
        return;
    case Sched::TakeHit:
        // TASK_VMING_XIAO_TENTACLE_PLAY_HIT (case 0x154): ACT_SMALL_FLINCH
        // to its end, then ACT_IDLE; TASKS_FACE_ENEMY, TASK_WAIT 0.25,
        // TASK_WAIT_RANDOM 0.5.
        if (!play(world, actions, id, l, "ACT_SMALL_FLINCH", time, rng)) {
            l.until = time;
        }
        return;
    case Sched::Wander:
        // ACT_IDLE, and over.
        loop(world, actions, id, l, "ACT_IDLE", time);
        l.sched = Sched::None;
        return;
    case Sched::DelayedDie:
    case Sched::ExplodeDie:
    case Sched::SimpleDie:
        // DONT_INVESTIGATE, NO_DIALOG, ACT_IDLE, TASK_WAIT 1, TASK_WAIT_RANDOM 3.
        loop(world, actions, id, l, "ACT_IDLE", time);
        l.until = time + 1.0f + uniform(rng, 0.0f, 3.0f);
        return;
    case Sched::TransformToProxy:
        // CHANGE_MODEL and CHANGE_PHASE GRUB_TO_PROXY (invincible from now
        // on), then TASK_VMING_XIAO_TENTACLE_MORPH: its start. *OpenBL's:*
        // the transformation model's one sequence (idle) looped meanwhile.
        change_model(world, id, sim::MingXiaoTentacleState::GrubToProxy);
        change_phase(world, id, l, sim::MingXiaoTentacleState::GrubToProxy);
        l.activity.clear();
        loop(world, actions, id, l, "ACT_IDLE", time);
        l.morph_start = time;
        return;
    case Sched::TransformToProxyPre:
        // TASK_SET_TOLERANCE_DISTANCE 0, then FIND_TRANSFORM_PATH: a hint
        // looked at each think until one is taken.
        l.tolerance = 0.0f;
        l.next_hint = time;
        return;
    case Sched::TransformToProxyFailed:
        // TASK_PLAY_SEQUENCE ACT_IDLE.
        if (!play(world, actions, id, l, "ACT_IDLE", time, rng)) {
            l.until = time;
        }
        return;
    }
}

void MingXiaoTentacle::fail(sim::World& world, NpcActions& actions, sim::EntityId id, Life& l, float time,
                            std::mt19937& rng) {
    // TaskFail: the schedule's fail schedule (TASK_SET_FAIL_SCHEDULE).
    switch (l.sched) {
    case Sched::Evade:
        begin(world, actions, id, l, Sched::EvadeFailed, time, rng);
        return;
    case Sched::Hide:
        begin(world, actions, id, l, Sched::Taunt, time, rng);
        return;
    case Sched::Scatter:
        begin(world, actions, id, l, Sched::ScatterRandom, time, rng);
        return;
    case Sched::ScatterRandom:
        begin(world, actions, id, l, Sched::ScatterFailed, time, rng);
        return;
    case Sched::TransformToProxyPre:
        begin(world, actions, id, l, Sched::TransformToProxyFailed, time, rng);
        return;
    default:
        // (The base's SCHED_FAIL: OpenBL's, a choice again.)
        l.sched = Sched::None;
        return;
    }
}

void MingXiaoTentacle::run_ai(sim::World& world, sim::EntityId id, Life& l, float time, std::mt19937& rng) {
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    sim::MingXiaoTentacleState* t = npc ? npc->ming_xiao_tentacle() : nullptr;
    if (!t) {
        return;
    }
    (void)time;
    // RunAI (0x1039e3d0): its run's goal re-aimed each 1 to 2 s while the
    // player is within 256 (FindBackAwayPos from them; none, the task
    // fails; no enemy, it fails too).
    const double now = world.time();
    if (now >= t->update_evade) {
        t->update_evade = now + uniform(rng, 1.0f, 2.0f);
        if (l.goal) {
            const sim::Player* player = world.player();
            if (!l.enemy || !player) {
                l.goal.reset();
                l.step = -1; // (6: failed below.)
            } else if (distance(l.known, npc->position()) <= kEvadeReach) {
                l.goal = back_away(world, id, player->feet(), false, rng);
                l.walk = {};
                if (!l.goal) {
                    l.step = -1; // (7.)
                }
            }
        }
    }
    // Its landing (the first think on the ground): tentacle_hit_ground on
    // CHAN_BODY and its flopping loop on CHAN_WEAPON, both at volume 1,
    // attenuation 0.8. (OpenBL's put it on the floor as it was made.)
    if (!t->hit_ground) {
        t->hit_ground = true;
        world.play_on_channel(id, 4, kHitGround, 1.0f, kSoundLevel);
        l.flopping = world.play_on_channel(id, 2, kFlopping, 1.0f, kSoundLevel);
        world.touch();
    }
}

void MingXiaoTentacle::die(sim::World& world, sim::EntityId id, Life& l) {
    // Its second Event_Killed (0x1039e900, its death begun): her
    // OnSeveredTentacleDied (0x103979d0: the severed tentacle she has for
    // it this one, it is lost for good, 0x10397930), then the base's.
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    sim::MingXiaoTentacleState* t = npc ? npc->ming_xiao_tentacle() : nullptr;
    if (!t) {
        return;
    }
    if (auto* ming = dynamic_cast<sim::Npc*>(world.entity(t->mother)); ming && ming->ming_xiao()) {
        const int i = t->tentacle_id;
        if (i >= 0 && i < sim::kMingTentacles &&
            ming->ming_xiao()->severed[static_cast<std::size_t>(i)] == id) {
            sim::ming_xiao_tentacle_lost(world, *ming, i);
            say(world, id, "is gone for good");
        }
    }
    stop_flopping(world, l);
    l.dead_seen = true;
    l.sched = Sched::None;
    l.walk = {};
    l.goal.reset();
    world.kill_npc(id, t->killer);
    say(world, id, "dies");
}

void MingXiaoTentacle::run(sim::World& world, NpcActions& actions, const sim::Player& player,
                           sim::EntityId id, Life& l, float time, float dt, std::mt19937& rng) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    const auto face = [&] {
        if (l.face && l.enemy) {
            npc_turn_to(world, *e, yaw_to(e->position(), l.known), dt);
        }
    };
    const auto finish = [&] { l.sched = Sched::None; };
    // A run step: the walk to its goal, then `next` (true: the schedule
    // goes on, false: it was failed).
    const auto running = [&]() -> std::optional<bool> {
        if (l.step < 0) {
            return false;
        }
        const auto there = run_to(world, actions, id, l, time, dt);
        if (!there) {
            return false;
        }
        return *there ? std::optional<bool>(true) : std::nullopt;
    };
    switch (l.sched) {
    case Sched::None:
    case Sched::Wander:
        return;
    case Sched::Wriggle:
    case Sched::TransformToGrubIdle:
        return; // Until its phase is over.
    case Sched::TransformToGrub:
    case Sched::StartGrub:
    case Sched::GrubIdle:
        if (time >= l.until) {
            finish();
        }
        return;
    case Sched::Evade:
    case Sched::ScatterRandom: {
        const auto r = running();
        if (r && !*r) {
            fail(world, actions, id, l, time, rng);
        } else if (r) {
            loop(world, actions, id, l, "ACT_IDLE", time);
            finish();
        }
        return;
    }
    case Sched::EvadeFailed:
        face();
        if (time < l.until) {
            return;
        }
        if (l.step == 0) {
            // ACT_IDLE, TASK_WAIT 0.25, TASK_WAIT_RANDOM 0.75, then
            // MARK_EVADE_FAIL 3 (case 0x14d: it completes, and sets nothing).
            loop(world, actions, id, l, "ACT_IDLE", time);
            l.until = time + 0.25f + uniform(rng, 0.0f, 0.75f);
            l.step = 1;
            return;
        }
        finish();
        return;
    case Sched::Taunt:
        face();
        if (time >= l.until) {
            finish();
        }
        return;
    case Sched::Hide:
    case Sched::Scatter: {
        if (l.step == 0) {
            if (time < l.until) {
                return;
            }
            auto* npc = dynamic_cast<sim::Npc*>(e);
            sim::MingXiaoTentacleState* t = npc ? npc->ming_xiao_tentacle() : nullptr;
            const sim::Entity* her = t ? world.entity(t->mother) : nullptr;
            if (!t) {
                fail(world, actions, id, l, time, rng);
                return;
            }
            if (l.sched == Sched::Hide) {
                // FIND_HIDE_PATH (case 0x151): her and its enemy, else it
                // fails; 200 units past her from the player, -20 to 20 off
                // each way (x the third roll, y the second, z the first);
                // not clear there, it fails; the run there found, its re-aim
                // put off 600 s, and its next hide not before 5 to 15 s.
                if (!her || !l.enemy) {
                    fail(world, actions, id, l, time, rng);
                    return;
                }
                const formats::Vec3 m = her->position(), p = player.feet();
                formats::Vec3 dir{m[0] - p[0], m[1] - p[1], m[2] - p[2]};
                const float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
                if (len > 0.0f) {
                    dir = {dir[0] / len, dir[1] / len, dir[2] / len};
                }
                const float jz = uniform(rng, -kHideJitter, kHideJitter);
                const float jy = uniform(rng, -kHideJitter, kHideJitter);
                const float jx = uniform(rng, -kHideJitter, kHideJitter);
                const formats::Vec3 spot{m[0] + dir[0] * kHideBehind + jx, m[1] + dir[1] * kHideBehind + jy,
                                         m[2] + dir[2] * kHideBehind + jz};
                if (!area_clear(world, id, spot)) {
                    say(world, id, "finds no room to hide behind Ming Xiao");
                    fail(world, actions, id, l, time, rng);
                    return;
                }
                l.goal = spot;
            } else {
                // FIND_SCATTER_PATH (case 0x152): away from her place, the
                // player weighed in a quarter when within 512; none so, from
                // her place alone; none, it fails. Its re-aim put off 600 s.
                const formats::Vec3 c = t->scatter_center, p = player.feet(), at = e->position();
                std::optional<formats::Vec3> to;
                const float dx = p[0] - at[0], dy = p[1] - at[1], dz = p[2] - at[2];
                if (l.enemy && dx * dx + dy * dy + dz * dz < kScatterNear * kScatterNear) {
                    to = back_away(world, id,
                                   {(3.0f * p[0] + c[0]) / 4.0f, (3.0f * p[1] + c[1]) / 4.0f,
                                    (3.0f * p[2] + c[2]) / 4.0f},
                                   false, rng);
                }
                if (!to) {
                    to = back_away(world, id, c, false, rng);
                }
                if (!to) {
                    say(world, id, "finds nowhere to scatter to");
                    fail(world, actions, id, l, time, rng);
                    return;
                }
                l.goal = to;
            }
            if (!NavGraph::clear(world, id, e->position(), *l.goal) &&
                (!graph_ || graph_->path(world, id, e->position(), *l.goal).empty())) {
                say(world, id, "finds no way there");
                l.goal.reset();
                fail(world, actions, id, l, time, rng);
                return;
            }
            t->update_evade = world.time() + 600.0;
            if (l.sched == Sched::Hide) {
                t->hide_ready = world.time() + uniform(rng, 5.0f, 15.0f);
            }
            l.step = 1;
            l.moved_at = time;
            l.moved_from = e->position();
            return;
        }
        if (l.step == 1 || l.step < 0) {
            const auto r = running();
            if (r && !*r) {
                fail(world, actions, id, l, time, rng);
                return;
            }
            if (!r) {
                return;
            }
            if (l.sched == Sched::Scatter) {
                loop(world, actions, id, l, "ACT_IDLE", time);
                finish();
                return;
            }
            // HIDE's end: TASKS_FACE_ENEMY, ACT_IDLE, TASK_WAIT 0.25,
            // TASK_WAIT_RANDOM 0.5.
            l.goal.reset();
            l.face = true;
            loop(world, actions, id, l, "ACT_IDLE", time);
            l.until = time + 0.25f + uniform(rng, 0.0f, 0.5f);
            l.step = 2;
            return;
        }
        face();
        if (time >= l.until) {
            finish();
        }
        return;
    }
    case Sched::ScatterFailed:
        return; // (Set on to SCATTER as it began.)
    case Sched::TakeHit:
        if (l.step == 0) {
            if (time < l.until) {
                return;
            }
            loop(world, actions, id, l, "ACT_IDLE", time);
            l.face = true;
            l.until = time + 0.25f + uniform(rng, 0.0f, 0.5f);
            l.step = 1;
            return;
        }
        face();
        if (time >= l.until) {
            finish();
        }
        return;
    case Sched::DelayedDie:
    case Sched::ExplodeDie:
    case Sched::SimpleDie:
        if (time < l.until) {
            return;
        }
        if (l.step == 0 && l.sched == Sched::DelayedDie) {
            // TASK_PLAY_SEQUENCE ACT_DIESIMPLE, held at its end.
            l.step = 1;
            if (play(world, actions, id, l, "ACT_DIESIMPLE", time, rng, true)) {
                return;
            }
        }
        // TASK_VMING_XIAO_TENTACLE_PARTICLE_EXPLODE (case 0x155):
        // Ming_xiao_baby_death_emitter at its place; then TASK_DIE (or
        // TASK_DIE_IMMEDIATE).
        effects_.push_back({"Ming_xiao_baby_death_emitter", id, false, 5.0f, {}, e->position()});
        die(world, id, l);
        return;
    case Sched::TransformToProxy:
        // The morph, then TASK_VMING_XIAO_TENTACLE_SPAWN_PROXY.
        if (morph(world, actions, id, l, time)) {
            spawn_proxy(world, id, l);
        }
        return;
    case Sched::TransformToProxyPre: {
        if (l.step == 0) {
            if (time < l.next_hint) {
                return;
            }
            l.next_hint = time + kThink;
            l.goal = transform_hint(world, id);
            if (l.goal) {
                say(world, id, "runs to a hint with room to rise");
                l.step = 1;
                l.moved_at = time;
                l.moved_from = e->position();
            }
            return;
        }
        // TASK_RUN_PATH, TASK_WAIT_FOR_MOVEMENT.
        const auto r = running();
        if (r && !*r) {
            fail(world, actions, id, l, time, rng);
        } else if (r) {
            loop(world, actions, id, l, "ACT_IDLE", time);
            finish();
        }
        return;
    }
    case Sched::TransformToProxyFailed:
        // Played: TASK_WAIT 0.5; SCATTER_GRUBS; TASK_WAIT 2, TASK_WAIT_RANDOM 1.
        if (time < l.until) {
            return;
        }
        if (l.step == 0) {
            l.until = time + 0.5f;
            l.step = 1;
            return;
        }
        if (l.step == 1) {
            scatter_grubs(world, id);
            l.until = time + 2.0f + uniform(rng, 0.0f, 1.0f);
            l.step = 2;
            return;
        }
        finish();
        return;
    }
}

void MingXiaoTentacle::update(sim::World& world, NpcActions& actions, const sim::Player& player, float time,
                              float dt, std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken) {
    for (const sim::EntityId id : world.find_by_class("npc_VMingXiaoTentacle")) {
        const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(id));
        if (!npc || npc->removed() || !npc->ming_xiao_tentacle() || lives_.contains(id)) {
            continue;
        }
        Life l;
        l.hits = npc->hits();
        if (const sim::Character* c = world.character(id)) {
            l.dead_seen = sim::dead(*c);
        }
        lives_.emplace(id, std::move(l));
    }
    for (auto it = lives_.begin(); it != lives_.end();) {
        const sim::EntityId id = it->first;
        Life& l = it->second;
        auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
        if (!npc || npc->removed()) {
            it = lives_.erase(it);
            continue;
        }
        ++it;
        sim::MingXiaoTentacleState* t = npc->ming_xiao_tentacle();
        const sim::Character* ch = world.character(id);
        if (!t || !ch || l.dead_seen) {
            continue;
        }
        if (sim::dead(*ch)) {
            // Dead by other means (a script's, OpenBL's NPC deaths).
            stop_flopping(world, l);
            l.dead_seen = true;
            l.sched = Sched::None;
            l.walk = {};
            continue;
        }
        if (npc->hidden() || npc->think_disabled()) {
            continue;
        }
        if (taken && taken(id) && !t->dying) {
            if (l.sched != Sched::None) {
                l.sched = Sched::None;
                l.walk = {};
                l.goal.reset();
                l.activity.clear();
            }
            t->take_hit = false;
            l.hits = npc->hits();
            continue;
        }
        // Its death begun (Die, 0x1039e970): by its phase, the flopping
        // tentacle or the one turning into a grub stops flopping and bursts
        // (EXPLODE_DIE); the grub dies a moment on (DELAYED_DIE); one rising
        // into a proxy as the grub if its model has ACT_DIESIMPLE, else
        // SIMPLE_DIE.
        if (t->dying && !dying_sched(l.sched)) {
            t->take_hit = false;
            Sched s = Sched::DelayedDie;
            if (t->phase == sim::MingXiaoTentacleState::Tentacle ||
                t->phase == sim::MingXiaoTentacleState::TentacleToGrub) {
                stop_flopping(world, l);
                s = Sched::ExplodeDie;
            } else if (t->phase == sim::MingXiaoTentacleState::GrubToProxy &&
                       !actions.sequence(world, id, "ACT_DIESIMPLE")) {
                s = Sched::SimpleDie;
            }
            begin(world, actions, id, l, s, time, rng);
        } else if (std::exchange(t->take_hit, false) && !t->dying) {
            begin(world, actions, id, l, Sched::TakeHit, time, rng); // SetSchedule(TAKE_HIT).
        }
        if (time >= l.next_think) {
            l.next_think = time + kThink;
            gather(world, player, id, l, time);
            if (!t->dying) {
                run_ai(world, id, l, time, rng);
            }
            if (!t->dying && interrupted(*t, l)) {
                begin(world, actions, id, l, select(world, id, l, rng), time, rng);
            }
        }
        run(world, actions, player, id, l, time, dt, rng);
        // A schedule over: the next at once (as the original's MaintainSchedule).
        if (l.sched == Sched::None && !l.dead_seen && !t->dying) {
            begin(world, actions, id, l, select(world, id, l, rng), time, rng);
        }
    }
}

} // namespace openbl::game
