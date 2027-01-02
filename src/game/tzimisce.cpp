#include "openbl/game/tzimisce.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace openbl::game {

namespace {

constexpr float kDegrees = 57.29577951308232f;
// What stops a body moved about (the world and its clips; characters are
// looked at apart).
constexpr std::int32_t kWorld = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                sim::contents::Moveable | sim::contents::MonsterClip;
// The swings' and the pounce's sequences, by label (creation1_full.mdl).
constexpr const char* kPounce[3] = {"Whole_Biped_Scaled_pounce1", "Whole_Biped_Scaled_pounce2",
                                    "Whole_Biped_Scaled_pounce3"};

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

float flat(const formats::Vec3& a, const formats::Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1]);
}

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

float angle_diff(float dest, float src) {
    return std::remainder(dest - src, 360.0f);
}

float uniform(std::mt19937& rng, float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(rng);
}

int roll(std::mt19937& rng) {
    return std::uniform_int_distribution<int>(0, 99)(rng);
}

// Turns `e` toward `yaw` at `rate` degrees a second; true once it faces it.
bool turn(sim::World& world, sim::Entity& e, float yaw, float rate, float dt) {
    const float off = angle_diff(yaw, e.yaw());
    const float step = std::clamp(off, -rate * dt, rate * dt);
    if (step != 0.0f) {
        e.face(world, e.yaw() + step);
    }
    return std::abs(off - step) < 1.0f;
}

bool hates_player(const sim::Entity& e) {
    return std::string_view(e.value("player_reaction")).starts_with("D_HT");
}

// Its claws: the first weapon of its template's starting kit (items.txt's
// StartingEquip TzimisceCreation1: item_w_tzimisce_melee, which its
// Precache precaches).
std::string kit_weapon(const sim::Rules& rules, const sim::Entity& e) {
    const std::string name(e.value("stattemplate"));
    const formats::CharTemplate t = formats::resolve_char_template(rules.templates, name);
    const std::string_view kit = formats::vdata_field(t.attributes, "Starting_Equipment");
    for (const formats::StartingEquipment& s : rules.items.starting_equipment) {
        if (!kit.empty() && formats::iequals(s.internal_name, kit)) {
            for (const std::string& item : s.items) {
                const auto def = rules.item_defs.find(item);
                if (def != rules.item_defs.end() && sim::melee_item(def->second)) {
                    return item;
                }
            }
        }
    }
    return "item_w_tzimisce_melee";
}

} // namespace

Tzimisce::Sched Tzimisce::melee_choice(bool can_attack, bool interrupt_time, float distance, int roll) {
    if (can_attack) {
        return Sched::Swing; // SCHED_VTZIMISCE_MELEE_ATTACK1_STATIONARY: the swing at once.
    }
    if (interrupt_time) {
        return Sched::MeleeAttack1;
    }
    if (distance > 400.0f) {
        return roll < 70 ? Sched::MeleeAttack1 : Sched::MeleeAttack1Walk;
    }
    if (distance > 200.0f) {
        return roll < 40 ? Sched::MeleeAttack1 : Sched::MeleeAttack1Walk;
    }
    return Sched::MeleeAttack1Walk;
}

bool Tzimisce::pounce_distance(const formats::Vec3& self, const formats::Vec3& known) {
    const float d = distance(self, known);
    return d >= kPounceMin && d <= kPounceMax;
}

formats::Vec3 Tzimisce::throw_velocity(const formats::Vec3& from, const formats::Vec3& aim, float yaw) {
    // ThrowBody (0x103bea90): the squared distance, no root taken.
    formats::Vec3 d{aim[0] - from[0], aim[1] - from[1], aim[2] - from[2]};
    const float dist2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    const float off = angle_diff(std::atan2(d[1], d[0]) * kDegrees, yaw);
    if (off <= -kThrowCone || off > kThrowCone) {
        // Clamped: a unit across, d's height kept (as coded).
        const float y = (yaw + (off > 0 ? kThrowCone : -kThrowCone)) / kDegrees;
        d[0] = std::cos(y);
        d[1] = std::sin(y);
    }
    const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len > 0.0f) {
        d = {d[0] / len, d[1] / len, d[2] / len};
    }
    const float speed = std::min(kThrowPower * dist2, kThrowMaxSpeed);
    return {d[0] * speed, d[1] * speed, d[2] * speed + kThrowHds * dist2};
}

bool Tzimisce::carrying(sim::EntityId id) const {
    const auto it = creations_.find(id);
    return it != creations_.end() && it->second.carrying;
}

std::vector<Tzimisce::Carry> Tzimisce::carries() const {
    std::vector<Carry> out;
    for (const auto& [id, c] : creations_) {
        if (c.carrying && !c.dead_seen && c.pickup != sim::kNoEntity) {
            out.push_back({id, c.pickup, kGrabBones[c.grab_bone]});
        }
    }
    return out;
}

std::string_view Tzimisce::idle_activity(const Creation& c) {
    return c.carrying ? "ACT_IDLE_BODY_L" : "ACT_IDLE";
}

void Tzimisce::reset(std::string_view map) {
    reset(NavGraph::load(files_, map, sim::kTzimisceHull));
}

void Tzimisce::reset(std::optional<NavGraph> graph) {
    graph_ = std::move(graph);
    counted_ = 0;
    weapon_.reset();
    weapon_item_.clear();
    creations_.clear();
    log_.clear();
    bodies_.clear();
    body_events_.clear();
}

void Tzimisce::provoke(sim::EntityId id) {
    if (const auto it = creations_.find(id); it != creations_.end()) {
        it->second.provoked = true;
    }
}

bool Tzimisce::driving(sim::EntityId id) const {
    const auto it = creations_.find(id);
    return it != creations_.end() && !it->second.dead_seen && it->second.sched != Sched::None;
}

bool Tzimisce::fighting(sim::EntityId id) const {
    const auto it = creations_.find(id);
    return it != creations_.end() && !it->second.dead_seen && it->second.state == State::Combat;
}

bool Tzimisce::fighting_anyone() const {
    return std::any_of(creations_.begin(), creations_.end(),
                       [](const auto& c) { return !c.second.dead_seen && c.second.state == State::Combat; });
}

Tzimisce::State Tzimisce::state(sim::EntityId id) const {
    const auto it = creations_.find(id);
    return it == creations_.end() ? State::Idle : it->second.state;
}

Tzimisce::Sched Tzimisce::schedule(sim::EntityId id) const {
    const auto it = creations_.find(id);
    return it == creations_.end() ? Sched::None : it->second.sched;
}

void Tzimisce::say(const sim::World& world, sim::EntityId id, std::string_view what) {
    const sim::Entity* e = world.entity(id);
    const std::string name = !e                        ? std::string("creation")
                             : e->targetname().empty() ? std::string(e->classname())
                                                       : std::string(e->targetname());
    log_.push_back(name + " " + std::string(what));
}

void Tzimisce::sound(sim::World& world, sim::EntityId id, std::string_view group) {
    sim::play_sentence(world, id, group, kVoiceVolume, kVoiceLevel);
}

void Tzimisce::ensure_moves(const sim::Entity& e, Creation& c) {
    if (!c.moves_read) {
        // Its model's plain ACT_MELEE_ATTACK (Whole_Attack01, 02: its claws
        // name no anim_prefix), and the pounce's three, by label.
        c.moves = MeleeMoves::load(files_, formats::normalize_game_path(e.value("model")), "");
        c.moves_read = true;
    }
}

const MeleeAttack* Tzimisce::pick_attack(const sim::World& world, sim::EntityId id, Creation& c,
                                         const sim::Entity& e, const formats::Vec3& target,
                                         std::mt19937& rng) const {
    // The troika melee's choice (ChooseMeleeAttackSequence, 0x10347180; as
    // game::NpcCombat makes it): of its attacks, those made from this
    // distance (origin to the victim's feet, over the ground), whose own
    // movement nothing but the victim stops, and whose swing passes
    // through where the victim stands; one by their weights.
    const formats::Vec3 at = e.position();
    const float d = flat(at, target);
    const float dz = target[2] - at[2];
    const float yaw = yaw_to(at, target) / kDegrees;
    const sim::NpcHull hull = sim::npc_hull(e);
    std::vector<const MeleeAttack*> fit;
    int total = 0;
    for (const MeleeAttack& a : c.moves.ground()) {
        if (d < a.range[0] || d > a.range[1]) {
            continue;
        }
        const float way = std::min(a.travel, std::max(d - hull.maxs[0] - 16.0f, 0.0f));
        if (way > 8.0f) {
            const formats::Vec3 from{at[0], at[1], at[2] + 2.0f};
            const formats::Vec3 to{from[0] + std::cos(yaw) * way, from[1] + std::sin(yaw) * way, from[2]};
            const sim::Trace t = world.trace(from, to, hull.mins, hull.maxs, kWorld, id);
            if (t.start_solid || (1.0f - t.fraction) * way > 8.0f) {
                continue;
            }
        }
        bool swept = a.sweep.empty();
        for (const auto& box : a.sweep) {
            if (box[0] < d + 16.0f && box[3] > d - 16.0f && box[1] < 16.0f && box[4] > -16.0f &&
                box[2] < dz + 72.0f && box[5] > dz) {
                swept = true;
                break;
            }
        }
        if (swept) {
            fit.push_back(&a);
            total += std::max(a.weight, 0);
        }
    }
    if (fit.empty()) {
        return nullptr;
    }
    if (fit.size() == 1 || total < 1) {
        return fit[std::uniform_int_distribution<std::size_t>(0, fit.size() - 1)(rng)];
    }
    int r = std::uniform_int_distribution<int>(0, total - 1)(rng);
    for (const MeleeAttack* a : fit) {
        r -= std::max(a->weight, 0);
        if (r < 0) {
            return a;
        }
    }
    return fit.back();
}

bool Tzimisce::can_attack(const sim::World& world, sim::EntityId id, Creation& c,
                          const sim::Player& player) const {
    // COND_CAN_MELEE_ATTACK1 (the melee weapon's attack condition,
    // 0x103ea7e0): it sees the player, faces them, and one of its attacks
    // is made from where it stands.
    const sim::Entity* e = world.entity(id);
    if (!e || !c.sees || player.dead()) {
        return false;
    }
    const formats::Vec3 at = e->position(), target = player.feet();
    const float off = angle_diff(yaw_to(at, target), e->yaw());
    if (std::cos(off / kDegrees) <= 0.7f) {
        return false;
    }
    std::mt19937 rng(0); // (Whether one fits; the choice is the swing's.)
    return pick_attack(world, id, c, *e, target, rng) != nullptr;
}

bool Tzimisce::too_far(const sim::World& world, sim::EntityId id, const Creation& c) const {
    // COND_TOO_FAR_FOR_MELEE: its Spawn puts it in the melee for good
    // (+0x6078), so the troika's melee conditions (0x102b2570) are its:
    // the player farther than its longest attack's reach by a fifth, and
    // than 256 units (game::NpcCombat's reading).
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return false;
    }
    float most = 0.0f;
    for (const MeleeAttack& a : c.moves.ground()) {
        most = std::max(most, a.range[1]);
    }
    return distance(e->position(), c.known) > std::max(most * 1.2f, 256.0f);
}

bool Tzimisce::too_close(const sim::World& world, sim::EntityId id, Creation& c,
                         const sim::Player& player) const {
    // COND_TOO_CLOSE_TO_ATTACK (0x103ea7e0): within its longest reach and
    // faced, the player nearer than its shortest attack starts; or, no
    // attack fitting, nearer than a quarter of its swings' boxes' mean
    // distance ahead (about 14 units for this model: inside its own hull).
    const sim::Entity* e = world.entity(id);
    if (!e || !c.sees || player.dead() || c.moves.ground().empty()) {
        return false;
    }
    const float d = distance(e->position(), c.known);
    float least = 1e5f, most = -1e5f, ahead = 0.0f;
    int boxes = 0;
    for (const MeleeAttack& a : c.moves.ground()) {
        least = std::min(least, a.range[0]);
        most = std::max(most, a.range[1]);
        for (const auto& box : a.sweep) {
            ahead += (box[0] + box[3]) * 0.5f;
            ++boxes;
        }
    }
    if (d > most || std::cos(angle_diff(yaw_to(e->position(), c.known), e->yaw()) / kDegrees) <= 0.7f) {
        return false;
    }
    if (d < least) {
        return true;
    }
    return !can_attack(world, id, c, player) && boxes > 0 && d < ahead / static_cast<float>(boxes) * 0.25f;
}

bool Tzimisce::unreachable(const Creation& c, const sim::Player& player) const {
    // IsUnreachable (0x102741e0): no way led to the player, and they have
    // not moved 120 units from where they were then (gather forgets it
    // after its 3 s).
    return c.unreachable_at && distance(*c.unreachable_at, player.feet()) < kUnreachableMove;
}

bool Tzimisce::can_pounce(const sim::World& world, sim::EntityId id, const Creation& c,
                          const sim::Player& player) const {
    // CanPounce (0x103bf660): the player's last known place 200 to 600
    // units off, and its own hull swept there meets the player first.
    const sim::Entity* e = world.entity(id);
    if (!e || !c.enemy || player.dead()) {
        return false;
    }
    formats::Vec3 start = e->position(), target = c.known;
    start[2] += 0.1f;
    target[2] += 0.1f;
    if (!pounce_distance(start, target)) {
        return false;
    }
    // (The trace's entity is the player's: here, the player stands at the
    // place, and the sweep gets to them, their hull and its own touching.)
    const formats::Vec3 feet = player.feet();
    if (flat(feet, c.known) > 32.0f || std::abs(feet[2] - c.known[2]) > 36.0f) {
        return false;
    }
    const sim::NpcHull hull = sim::npc_hull(*e);
    const float d = flat(start, target);
    const float reach = std::max(d - hull.maxs[0] - player.maxs()[0] - 1.0f, 0.0f);
    const formats::Vec3 to{start[0] + (target[0] - start[0]) * reach / d,
                           start[1] + (target[1] - start[1]) * reach / d,
                           start[2] + (target[2] - start[2]) * reach / d};
    const sim::Trace t = world.trace(start, to, hull.mins, hull.maxs, kWorld | sim::contents::Monster, id);
    return !t.start_solid && t.fraction >= 1.0f;
}

std::optional<formats::Vec3> Tzimisce::find_cover(const sim::World& world, sim::EntityId id,
                                                  const sim::Player& player) const {
    // TASK_FIND_COVER_FROM_ENEMY (NavGraph::cover_node).
    const sim::Entity* e = world.entity(id);
    if (!e || !graph_) {
        return std::nullopt;
    }
    return graph_->cover_node(world, id, e->position(), player.feet(), player.eye(), kCoverReach);
}

std::optional<formats::Vec3> Tzimisce::patrol_point(const sim::World& world, sim::EntityId id,
                                                    const formats::Vec3& around, std::mt19937& rng) const {
    // TASK_FIND_HUNT_PATROL_TARGET (OpenBL's: not read): a node at random
    // within reach of where the player was, that a way leads to.
    const sim::Entity* e = world.entity(id);
    if (!e || !graph_) {
        return std::nullopt;
    }
    std::vector<formats::Vec3> near;
    for (const formats::Vec3& n : graph_->nodes()) {
        if (distance(n, around) <= kPatrolReach) {
            near.push_back(n);
        }
    }
    std::shuffle(near.begin(), near.end(), rng);
    const formats::Vec3 at = e->position();
    for (std::size_t i = 0; i < near.size() && i < 6; ++i) {
        if (NavGraph::clear(world, id, at, near[i]) || !graph_->path(world, id, at, near[i]).empty()) {
            return near[i];
        }
    }
    return std::nullopt;
}

void Tzimisce::gather(sim::World& world, sim::Player& player, sim::EntityId id, Creation& c, float time) {
    const sim::Entity* e = world.entity(id);
    const sim::Character* ch = world.character(id);
    const auto* npc = dynamic_cast<const sim::Npc*>(e);
    if (!e || !ch || !npc) {
        return;
    }
    const formats::Vec3 at = e->position(), feet = player.feet();
    // IsUnreachable (0x102741e0) forgets the player out of reach 3 s after
    // (RememberUnreachable's time, 0x1027412e), or once they have moved 120
    // units: COND_ENEMY_UNREACHABLE is gathered only while it holds.
    if (c.unreachable_at && (time > c.unreachable_until || !unreachable(c, player))) {
        c.unreachable_at.reset();
    }
    // The player for its enemy: one it hates, or that struck it.
    const sim::Awareness* a = world.perception().awareness(id);
    const bool touching =
        flat(at, feet) < sim::npc_hull(*e).maxs[0] + 32.0f && std::abs(at[2] - feet[2]) < 72.0f;
    const bool sees = !player.dead() && (hates_player(*e) || c.provoked) && ((a && a->sees) || touching);
    c.new_enemy = false;
    if (sees) {
        if (!c.enemy) {
            c.new_enemy = true; // COND_NEW_ENEMY.
            say(world, id, "sees the player");
        }
        c.enemy = true;
        c.known = feet;
        c.known_velocity = player.velocity(); // (UpdateMemory, 0x102df700.)
        c.lost_at = -1;
        c.lost = false;
        c.last_news = time;
    } else if (c.enemy) {
        // Its memory of the player (NpcCombat's): their true place 2.5 s
        // after sight, then where it last heard them; a minute unseen and
        // it has lost them (COND_LOST_ENEMY).
        if (c.lost_at < 0) {
            c.lost_at = time;
        }
        if (time - c.lost_at < kFreeKnowledge) {
            c.known = feet;
            c.known_velocity = player.velocity();
        } else if (a && a->heard_player_at >= 0 && world.time() - a->heard_player_at < 0.5) {
            c.known = a->heard_from;
            c.known_velocity = {0, 0, 0}; // (0x10265ed0: no velocity.)
        }
        if (!c.lost && time - c.lost_at >= kDiscard) {
            c.lost = true;
            say(world, id, "has lost the player");
        }
    }
    c.sees = sees;
    // Struck (COND_LIGHT_DAMAGE, COND_HEAVY_DAMAGE): its voice
    // (SPI_TAKE_DAMAGE, the base's pain sound).
    c.hurt = c.hurt_heavy = false;
    const float health = static_cast<float>(ch->current("Health"));
    if (npc->hits() != c.hits) {
        c.hits = npc->hits();
        c.hurt = true;
        c.hurt_heavy = health - c.health_seen >= kHeavyDamage;
        if (npc->last_attacker() == player.id()) {
            c.provoked = true;
            if (!c.enemy) {
                c.enemy = true;
                c.new_enemy = true;
                c.known = feet;
            }
        }
        c.last_news = time;
        sound(world, id, "SPI_TAKE_DAMAGE");
    }
    c.health_seen = health;
    // A noise (COND_HEAR_*).
    c.heard = false;
    if (a && a->heard_at > c.heard_at) {
        c.heard_at = a->heard_at;
        c.heard = true;
        c.heard_from = a->heard_from;
        c.last_news = time;
    }
    // COND_CAN_POUNCE: looked at only while its schedule is cut short by
    // it (the timed chase), at most every 2.5 s.
    if (time > c.pounce_check) {
        c.pounce_check = time + kPounceCheck;
        c.can_pounce = c.sched == Sched::ChaseTimed && can_pounce(world, id, c, player);
    }
    // Carrying: the body pulled 160 units off (SHOULD_DROP_BODY; OpenBL's:
    // or gone), a clear throw (HAVE_ENEMY_THROW_LOS), its time up
    // (FORCE_THROW_BODY).
    c.should_drop = c.throw_los = c.force_throw = false;
    if (c.carrying) {
        const Body* b = body(c.pickup);
        c.should_drop = !b || distance(at, b->origin) > kDropDistance;
        c.throw_los = c.sees && throw_los(world, id, player);
        c.force_throw = time >= c.body_timer;
    }
    // The bodies it failed to find are looked for again every 10 s.
    if (time > c.shunned_reset) {
        c.shunned_reset = time + 10.0f;
        c.shunned_find = 0;
    }
}

std::optional<Tzimisce::State> Tzimisce::ideal_state(sim::World& world, const sim::Player& player,
                                                     sim::EntityId id, Creation& c, float time) {
    // SelectIdealState (0x103bd690). The base's for the rest; its "alert
    // over" test (vt+0x738, not read) is OpenBL's: a minute without news.
    sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    const bool timed_out = c.last_news >= 0 && time - c.last_news > kDiscard;
    switch (c.state) {
    case State::Idle:
        if (c.new_enemy) {
            return State::Combat;
        }
        if (c.hurt) {
            c.turn_yaw = yaw_to(e->position(), c.known);
            return State::Alert;
        }
        if (c.heard) {
            c.turn_yaw = yaw_to(e->position(), c.heard_from);
            return State::Alert;
        }
        return std::nullopt;
    case State::Combat:
        if (c.enemy && !player.dead()) {
            return c.lost ? std::optional(State::Hunting) : std::nullopt;
        }
        return c.sees ? State::Alert : State::Hunting;
    case State::Alert:
        if (c.new_enemy || (c.sees && c.enemy)) {
            return State::Combat;
        }
        if (c.heard) {
            c.turn_yaw = yaw_to(e->position(), c.heard_from);
            return State::Hunting;
        }
        return timed_out ? std::optional(State::Idle) : std::nullopt;
    case State::Hunting:
        if (c.new_enemy || (c.sees && c.enemy)) {
            return State::Combat;
        }
        return timed_out ? std::optional(State::Idle) : std::nullopt;
    }
    return std::nullopt;
}

bool Tzimisce::interrupted(sim::World& world, const sim::Player& player, sim::EntityId id, Creation& c,
                           float time) {
    // The schedules' interrupts (their texts, Appendix A of the reading).
    const bool dead = player.dead();
    const bool occluded = c.enemy && !c.sees;
    const bool damage = c.hurt, heavy = c.hurt_heavy;
    const auto attack = [&] { return can_attack(world, id, c, player); };
    switch (c.sched) {
    case Sched::None:
        return true;
    case Sched::IdleStand:
    case Sched::AlertFace:
        return c.new_enemy || damage || (c.sched == Sched::IdleStand && c.heard);
    case Sched::MeleeIdle:
        return heavy || c.new_enemy || c.lost;
    case Sched::MeleeAttack1:
    case Sched::MeleeAttack1Walk:
        if (c.sched == Sched::MeleeAttack1Walk && c.interrupt_at >= 0 && time >= c.interrupt_at) {
            c.interrupt_time = true;
            return true;
        }
        return dead || heavy || occluded || c.lost || too_far(world, id, c) || attack();
    case Sched::Swing:
        return false;
    case Sched::Pounce:
        return dead || heavy || c.lost;
    case Sched::ChaseTimed:
        return c.new_enemy || dead || unreachable(c, player) || occluded || attack() || c.lost ||
               c.can_pounce;
    case Sched::ChaseLkp:
        return c.sees || dead || unreachable(c, player) || attack() || c.lost;
    case Sched::ChaseFailed:
        return c.new_enemy || dead || attack() || c.lost || damage;
    case Sched::ChaseFailedWait:
        return c.new_enemy || c.sees || dead || attack() || c.lost || damage;
    case Sched::Standoff:
        return attack() || dead || c.new_enemy || c.lost;
    case Sched::HuntSetup:
    case Sched::Hunt:
    case Sched::HuntTurnLeft:
    case Sched::HuntTurnRight:
    case Sched::HuntRoar:
        return c.new_enemy || c.sees || damage || c.heard;
    case Sched::HuntInvestigate:
        return c.new_enemy || c.sees || damage;
    case Sched::FindBody:
    case Sched::FindBodyWalk:
    case Sched::RepeatFindBody: {
        if (dead || c.new_enemy || (c.sched == Sched::FindBodyWalk && c.should_drop)) {
            return true;
        }
        c.cut_by_attack = attack() || too_close(world, id, c, player);
        return c.cut_by_attack;
    }
    case Sched::ChaseLkpBody:
        return c.throw_los || c.force_throw || dead || unreachable(c, player) || attack() || c.lost ||
               c.should_drop;
    case Sched::FaceThrowTarget:
    case Sched::FaceThrowTargetFake:
        return attack() || c.new_enemy || dead || occluded || c.should_drop || c.force_throw;
    case Sched::FaceThrowTargetForced:
        return c.should_drop || c.force_throw;
    case Sched::ThrowBody:
    case Sched::DropBody:
        return dead;
    case Sched::ThrowBodyFake:
        return c.should_drop;
    }
    return false;
}

Tzimisce::Sched Tzimisce::attack_choice(sim::World& world, const sim::Player& player, sim::EntityId id,
                                        Creation& c, std::mt19937& rng) {
    c.shunned_find = 0;
    const sim::Entity* e = world.entity(id);
    const float d = e ? distance(e->position(), c.known) : 0.0f;
    return melee_choice(can_attack(world, id, c, player), c.interrupt_time, d, roll(rng));
}

Tzimisce::Sched Tzimisce::select_combat(sim::World& world, const sim::Player& player, sim::EntityId id,
                                        Creation& c, float time, std::mt19937& rng) {
    // The combat branch (0x103bbb21).
    if (c.carrying && (player.dead() || c.should_drop)) {
        return Sched::DropBody;
    }
    if (c.carrying && c.force_throw) {
        return Sched::ThrowBody;
    }
    const bool cut = std::exchange(c.cut_by_attack, false);
    if (c.finding) {
        // A search cut short by an attack it can make: the melee; else the
        // search again.
        c.finding = false;
        if (cut) {
            c.pickup = sim::kNoEntity;
            return attack_choice(world, player, id, c, rng);
        }
        if (const auto s = select_find_body(world, player, id, c, time, rng)) {
            return *s;
        }
        c.pickup = sim::kNoEntity;
        return Sched::MeleeIdle;
    }
    if (c.carrying) {
        if (time >= c.body_timer && !unreachable(c, player)) {
            return Sched::FaceThrowTargetForced;
        }
        if (!c.sees && !c.throw_los) {
            return Sched::ChaseLkpBody;
        }
        if (too_close(world, id, c, player)) {
            return Sched::DropBody;
        }
        if (c.throw_los) {
            const bool facing = facing_throw_target(world, id, c, player);
            if (!c.did_fake && roll(rng) < 5) {
                c.did_fake = true; // One feint, ever.
                return facing ? Sched::ThrowBodyFake : Sched::FaceThrowTargetFake;
            }
            return facing ? Sched::ThrowBody : Sched::FaceThrowTarget;
        }
        return Sched::ChaseLkpBody;
    }
    if (const auto s = select_find_body(world, player, id, c, time, rng)) {
        return *s;
    }
    if (unreachable(c, player)) {
        // SelectClawHint: no map places its claw hints (14000, 14001), so
        // none is found.
        return Sched::ChaseFailed;
    }
    if (!c.sees) {
        return Sched::ChaseLkp; // COND_ENEMY_OCCLUDED.
    }
    if (can_pounce(world, id, c, player)) {
        c.can_pounce = false;
        c.shunned_find = 0;
        return Sched::Pounce; // (tzimisce_pounce 1.)
    }
    if (too_far(world, id, c)) {
        return c.sees ? Sched::ChaseTimed : Sched::ChaseLkp;
    }
    switch (c.sched) {
    case Sched::MeleeIdle:
        // SelectFromMeleeIdle (0x103bca20): no dodge nor block (its model
        // has neither), so at the wait's end the choice.
        return c.done ? attack_choice(world, player, id, c, rng) : Sched::MeleeIdle;
    case Sched::MeleeAttack1:
    case Sched::MeleeAttack1Walk:
        // SelectFromMeleeAttack (0x103bcc00).
        return c.done ? Sched::MeleeIdle : attack_choice(world, player, id, c, rng);
    default:
        return Sched::MeleeIdle; // (After a swing, a pounce, a chase.)
    }
}

Tzimisce::Sched Tzimisce::select(sim::World& world, const sim::Player& player, sim::EntityId id, Creation& c,
                                 float time, std::mt19937& rng) {
    // SelectSchedule (0x103bb7c0).
    switch (c.state) {
    case State::Combat:
        return select_combat(world, player, id, c, time, rng);
    case State::Alert:
        // The base's alert picks (0x102b8a60, 0x102b9060: not read): it
        // turns to what it heard or what struck it, then stands.
        return c.sched == Sched::AlertFace && c.done ? Sched::IdleStand : Sched::AlertFace;
    case State::Hunting: {
        if (c.carrying) {
            return Sched::DropBody;
        }
        if (c.heard) {
            return Sched::HuntInvestigate;
        }
        const int r = roll(rng);
        if (r < 20) {
            return Sched::HuntTurnLeft;
        }
        if (r < 40) {
            return Sched::HuntTurnRight;
        }
        if (r < 45) {
            return Sched::HuntRoar;
        }
        return c.made_hunt_path ? Sched::Hunt : Sched::HuntSetup;
    }
    case State::Idle:
        return Sched::IdleStand;
    }
    return Sched::IdleStand;
}

void Tzimisce::choose(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id,
                      Creation& c, float time, std::mt19937& rng) {
    // Half the time, its fidget's voice (vt+0x9cc: SPI_FIDGET).
    if (roll(rng) < 50) {
        sound(world, id, "SPI_FIDGET");
    }
    const Sched s = select(world, player, id, c, time, rng);
    begin(world, actions, player, id, c, s, time, rng);
}

void Tzimisce::begin(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id,
                     Creation& c, Sched s, float time, std::mt19937& rng) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    static constexpr const char* kNames[] = {"none",
                                             "stands",
                                             "turns to look",
                                             "idles in the melee",
                                             "runs at the player",
                                             "walks at the player",
                                             "swings",
                                             "pounces",
                                             "chases the player",
                                             "chases where it last saw the player",
                                             "runs off to hide",
                                             "waits in hiding",
                                             "stands off",
                                             "goes to where the player was",
                                             "hunts",
                                             "turns left",
                                             "turns right",
                                             "roars",
                                             "goes to a noise",
                                             "runs to a body",
                                             "walks to a body",
                                             "stops",
                                             "carries the body to where it last saw the player",
                                             "turns to throw",
                                             "turns to throw",
                                             "turns to throw",
                                             "throws the body",
                                             "feints a throw",
                                             "drops the body"};
    if (s != c.sched) {
        say(world, id, kNames[static_cast<int>(s)]);
    }
    // OnScheduleChange (0x103bf610): one schedule fewer before it looks
    // for a body again.
    if (c.shunned_find > 0) {
        --c.shunned_find;
    }
    c.sched = s;
    c.step = 0;
    c.done = false;
    c.interrupt_time = false;
    c.interrupt_at = -1;
    c.walk = {};
    c.goal.reset();
    c.moved_at = time;
    c.moved_from = e->position();
    if (s != Sched::Swing && s != Sched::Pounce) {
        c.fighter.stop();
    }
    const formats::Vec3 at = e->position();
    switch (s) {
    case Sched::None:
        return;
    case Sched::IdleStand:
        actions.loop(world, id, idle_activity(c), time);
        c.until = time + 5.0f; // TASK_WAIT 5.
        return;
    case Sched::AlertFace:
        actions.loop(world, id, idle_activity(c), time);
        return;
    case Sched::MeleeIdle:
        actions.loop(world, id, idle_activity(c), time);
        c.until = time + kMeleeIdle;
        return;
    case Sched::MeleeAttack1:
        return;
    case Sched::MeleeAttack1Walk:
        // TASK_SET_INTERRUPT_TIME 2, TASK_ADD_RANDOM_INTERRUPT_TIME 1.
        c.interrupt_at = time + 2.0f + uniform(rng, 0.0f, 1.0f);
        return;
    case Sched::Swing:
        if (!swing(world, actions, player, id, c, time, rng)) {
            fail(world, actions, player, id, c, time, rng);
        }
        return;
    case Sched::Pounce:
        ensure_moves(*e, c);
        return;
    case Sched::ChaseTimed:
    case Sched::ChaseLkp:
        return;
    case Sched::ChaseFailed:
        actions.loop(world, id, idle_activity(c), time);
        c.until = time + 0.2f; // TASK_STOP_MOVING, TASK_WAIT 0.2.
        return;
    case Sched::ChaseFailedWait:
        actions.loop(world, id, idle_activity(c), time);
        c.until = time + 15.0f + uniform(rng, 0.0f, 5.0f);
        return;
    case Sched::Standoff:
        actions.loop(world, id, idle_activity(c), time);
        c.until = time + 2.0f; // TASK_WAIT_FACE_ENEMY 2.
        return;
    case Sched::HuntSetup:
        c.goal = c.known;
        return;
    case Sched::Hunt:
        c.goal = patrol_point(world, id, c.known, rng);
        if (!c.goal) {
            fail(world, actions, player, id, c, time, rng);
        }
        return;
    case Sched::HuntTurnLeft:
    case Sched::HuntTurnRight:
        // TASK_TURN_LEFT 60, TASK_WAIT 1, TASK_WAIT_RANDOM 1.
        actions.loop(world, id, idle_activity(c), time);
        c.turn_yaw = e->yaw() + (s == Sched::HuntTurnLeft ? 60.0f : -60.0f);
        c.until = 1.0f + uniform(rng, 0.0f, 1.0f);
        return;
    case Sched::HuntRoar: {
        // TASK_PLAY_SEQUENCE_FACE_ENEMY ACT_ROAR_LONG, then TASK_WAIT 1, TASK_WAIT_RANDOM 1.
        const auto info = actions.sequence(world, id, "ACT_ROAR_LONG");
        if (!info || !actions.play(world, id, {"ACT_ROAR_LONG"}, time, std::nullopt, false)) {
            fail(world, actions, player, id, c, time, rng);
            return;
        }
        c.until = time + info->duration;
        c.turn_yaw = 1.0f + uniform(rng, 0.0f, 1.0f); // (The wait after it.)
        return;
    }
    case Sched::HuntInvestigate:
        c.goal = c.heard_from;
        return;
    case Sched::FindBody:
    case Sched::FindBodyWalk:
        // TASK_STORE_BODY_POSITION_IN_SAVEPOSITION: the way to its grab
        // bone (OpenBL's: to within 80 units of it, no free spot probed).
        if (!body(c.pickup)) {
            fail(world, actions, player, id, c, time, rng);
            return;
        }
        c.goal = c.pickup_at;
        return;
    case Sched::RepeatFindBody:
    case Sched::FaceThrowTarget:
    case Sched::FaceThrowTargetFake:
    case Sched::FaceThrowTargetForced:
        actions.loop(world, id, idle_activity(c), time);
        c.fail_at = time + 1.0f;
        return;
    case Sched::ChaseLkpBody:
        c.until = time + 3.0f; // TASK_RUN_PATH_TIMED 3.
        return;
    case Sched::ThrowBody:
    case Sched::ThrowBodyFake: {
        // TASK_THROW_BODY (_FAKE): ACT_THROW_BODY (its heavy throw; the
        // light one is no activity a task names), turned to the player.
        const char* act = s == Sched::ThrowBody ? "ACT_THROW_BODY" : "ACT_THROW_BODY_FAKE";
        const auto info = actions.sequence(world, id, act);
        if (!info || !actions.play(world, id, {act}, time, std::nullopt, false)) {
            fail(world, actions, player, id, c, time, rng);
            return;
        }
        c.until = time + info->duration;
        return;
    }
    case Sched::DropBody:
        // TASK_STOP_MOVING, TASK_DROP_BODY, TASK_WAIT 0.5, TASK_WAIT_RANDOM 0.25.
        drop_body(world, id, c);
        actions.loop(world, id, idle_activity(c), time);
        c.until = time + 0.5f + uniform(rng, 0.0f, 0.25f);
        return;
    }
    (void)at;
}

void Tzimisce::fail(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id,
                    Creation& c, float time, std::mt19937& rng) {
    // TaskFail (0x103ba350): a body it could not get to is passed over for
    // 20 s.
    if (c.finding) {
        if (c.pickup != sim::kNoEntity) {
            c.shunned[c.pickup] = time + kShun;
        }
        c.finding = false;
        if (!c.carrying) {
            c.pickup = sim::kNoEntity;
        }
        c.shunned_find = 0;
    }
    // Each schedule's TASK_SET_FAIL_SCHEDULE.
    switch (c.sched) {
    case Sched::FindBody:
    case Sched::FindBodyWalk:
        begin(world, actions, player, id, c, Sched::RepeatFindBody, time, rng);
        return;
    case Sched::ChaseLkpBody:
        begin(world, actions, player, id, c, Sched::FaceThrowTargetForced, time, rng);
        return;
    case Sched::RepeatFindBody:
    case Sched::FaceThrowTarget:
    case Sched::FaceThrowTargetFake:
    case Sched::FaceThrowTargetForced:
    case Sched::ThrowBody:
    case Sched::ThrowBodyFake:
    case Sched::DropBody:
        begin(world, actions, player, id, c, c.carrying ? Sched::DropBody : Sched::MeleeIdle, time, rng);
        return;
    case Sched::ChaseFailed:
        begin(world, actions, player, id, c, Sched::Standoff, time, rng);
        return;
    case Sched::HuntSetup:
    case Sched::Hunt:
        // HUNT_SETUP's: HUNT_TURN_LEFT; HUNT's: HUNT_FINISH (OpenBL: the turn too).
        begin(world, actions, player, id, c, Sched::HuntTurnLeft, time, rng);
        return;
    case Sched::IdleStand:
    case Sched::AlertFace:
    case Sched::HuntTurnLeft:
    case Sched::HuntTurnRight:
    case Sched::HuntRoar:
    case Sched::HuntInvestigate:
        begin(world, actions, player, id, c, Sched::IdleStand, time, rng);
        return;
    default:
        begin(world, actions, player, id, c, Sched::MeleeIdle, time, rng);
        return;
    }
}

// *OpenBL's:* where its wide box (70 units) fits nearest a place it goes to,
// within 48 units; the place itself if nowhere. No node can be walked to
// from where the box is in a wall, so a player who went along the walls and
// the pillars was out of its reach by every way, and it hid from them for
// 20 seconds, over and over, and never attacked (the owner's report).
formats::Vec3 Tzimisce::room_near(const sim::World& world, sim::EntityId id, const formats::Vec3& goal) {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return goal;
    }
    const sim::NpcHull hull = sim::npc_hull(*e);
    constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                   sim::contents::Moveable | sim::contents::MonsterClip;
    // (From above a step: the floor's own slope is no wall.)
    const auto fits = [&](const formats::Vec3& at) {
        const formats::Vec3 up{at[0], at[1], at[2] + 18.0f};
        return !world.trace(up, up, hull.mins, {hull.maxs[0], hull.maxs[1], hull.maxs[2] - 18.0f}, kMask, id).start_solid;
    };
    if (fits(goal)) {
        return goal;
    }
    const formats::Vec3 from = e->position();
    const float first = std::atan2(from[1] - goal[1], from[0] - goal[0]); // Its own side first.
    for (float r = 8.0f; r <= 48.0f; r += 8.0f) {
        for (int k = 0; k < 16; ++k) {
            const float a = first + static_cast<float>((k + 1) / 2) * (k % 2 ? 1.0f : -1.0f) * 0.3926991f;
            const formats::Vec3 at{goal[0] + std::cos(a) * r, goal[1] + std::sin(a) * r, goal[2]};
            // (On the same side of a thin wall as the place.)
            const formats::Vec3 chest{goal[0], goal[1], goal[2] + 40.0f}, there{at[0], at[1], at[2] + 40.0f};
            if (fits(at) && world.trace(chest, there, {0, 0, 0}, {0, 0, 0}, kMask, id).fraction >= 1.0f) {
                return at;
            }
        }
    }
    return goal;
}

std::optional<bool> Tzimisce::walk(sim::World& world, NpcActions& actions, sim::EntityId id, Creation& c,
                                   const formats::Vec3& place, bool run, float reach, float time, float dt) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    if (!c.roomy_for || distance(*c.roomy_for, place) > 4.0f) {
        c.roomy_for = place;
        c.roomy = room_near(world, id, place);
    }
    const formats::Vec3 goal = c.roomy;
    // Carrying, every way is walked with the body (ACT_WALK_BODY_L).
    const char* act = c.carrying ? "ACT_WALK_BODY_L" : run ? "ACT_RUN" : "ACT_WALK";
    const auto there = npc_walk_to(world, actions, graph(), *e, c.walk, goal, act, reach, time, dt);
    if (there && !*there) {
        // A walk that gets nowhere fails (OpenBL's: the original's
        // navigator gives up on a blocked way).
        if (distance(e->position(), c.moved_from) > 16.0f) {
            c.moved_from = e->position();
            c.moved_at = time;
        } else if (time - c.moved_at > kStuck) {
            return std::nullopt;
        }
    }
    return there;
}

bool Tzimisce::swing(sim::World& world, NpcActions& actions, const sim::Player& player, sim::EntityId id,
                     Creation& c, float time, std::mt19937& rng) {
    // SCHED_TROIKA_MELEE_ATTACK1_SWING: TASK_ANNOUNCE_ATTACK (its own
    // StartTask completes it at once), TASK_MELEE_ATTACK1.
    sim::Entity* e = world.entity(id);
    if (!e) {
        return false;
    }
    ensure_moves(*e, c);
    const MeleeAttack* attack = pick_attack(world, id, c, *e, player.feet(), rng);
    if (!attack) {
        return false;
    }
    c.walk = {};
    c.fighter.start(*attack, time);
    actions.play(world, id, {attack->label}, time, std::nullopt, false);
    say(world, id,
        "attacks from " + std::to_string(static_cast<int>(flat(e->position(), player.feet()))) + " units (" +
            attack->label + ")");
    return true;
}

void Tzimisce::strike(sim::World& world, const sim::Player& player, sim::EntityId id, Creation& c, float time,
                      float dt, std::vector<NpcBlow>& blows) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    const auto v = c.fighter.root_velocity(time, e->yaw());
    if (v[0] != 0.0f || v[1] != 0.0f) {
        npc_step(world, *e, v[0] * dt, v[1] * dt);
    }
    const formats::Vec3 target = player.feet();
    const formats::Vec3 lo{target[0] + player.mins()[0], target[1] + player.mins()[1],
                           target[2] + player.mins()[2]};
    const formats::Vec3 hi{target[0] + player.maxs()[0], target[1] + player.maxs()[1],
                           target[2] + player.maxs()[2]};
    for (const MeleeStrike& s : c.fighter.update(c.moves, time, e->position(), e->yaw())) {
        if (!player.dead() && !c.fighter.struck(s, player.id()) && strike_meets_box(s, lo, hi)) {
            c.fighter.mark_struck(s, player.id());
            blows.push_back({id, c.fighter.current(), s.hit});
        }
    }
}

void Tzimisce::run(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Creation& c,
                   float time, float dt, std::mt19937& rng, std::vector<NpcBlow>& blows) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    const formats::Vec3 at = e->position(), feet = player.feet();
    const auto finish = [&] {
        c.done = true;
        choose(world, actions, player, id, c, time, rng);
    };
    const auto face = [&](const formats::Vec3& to, float rate) {
        return turn(world, *e, yaw_to(at, to), rate, dt);
    };
    switch (c.sched) {
    case Sched::None:
        finish();
        return;
    case Sched::IdleStand:
        if (time >= c.until) {
            finish();
        }
        return;
    case Sched::AlertFace:
        if (turn(world, *e, c.turn_yaw, kTurnIdle, dt)) {
            finish();
        }
        return;
    case Sched::MeleeIdle:
        if (c.enemy) {
            face(c.known, kTurnIdle);
        }
        if (time >= c.until) {
            finish();
        }
        return;
    case Sched::MeleeAttack1:
    case Sched::MeleeAttack1Walk: {
        const bool runs = c.sched == Sched::MeleeAttack1;
        if (c.step == 0) {
            // TASK_SET_TOLERANCE_DISTANCE -5, TASK_GET_PATH_TO_ENEMY, the
            // walk or the run: up to the player.
            const float reach = sim::npc_hull(*e).maxs[0] + player.maxs()[0] + 1.0f;
            const auto there = walk(world, actions, id, c, c.known, runs, reach, time, dt);
            if (!there) {
                c.unreachable_at = feet;
                c.unreachable_until = time + kUnreachableTime;
                say(world, id, "finds no way to the player");
                fail(world, actions, player, id, c, time, rng);
                return;
            }
            if (*there) {
                actions.loop(world, id, idle_activity(c), time);
                c.walk = {};
                c.step = 1;
            }
            return;
        }
        // TASK_FACE_ENEMY, TASK_STOP_MOVING, then the swing.
        if (face(c.known, kTurnOther)) {
            begin(world, actions, player, id, c, Sched::Swing, time, rng);
        }
        return;
    }
    case Sched::Swing:
        // The attack task's run keeps it turned to the player (0x102ab2b2).
        if (c.sees) {
            face(feet, kTurnOther);
        }
        strike(world, player, id, c, time, dt, blows);
        if (!c.fighter.current()) {
            finish();
        }
        return;
    case Sched::Pounce: {
        if (c.step == 0) {
            // TASK_FACE_ENEMY.
            if (face(c.known, kTurnIdle)) {
                c.step = 1;
            }
            return;
        }
        if (c.step <= 3 && !c.fighter.current()) {
            // TASK_POUNCE_ATTACK1 (fails if it can no longer pounce), 2, 3:
            // each its sequence, its own movement carrying it.
            if (c.step == 1 && !can_pounce(world, id, c, player)) {
                fail(world, actions, player, id, c, time, rng);
                return;
            }
            const MeleeAttack* leg = c.moves.find(kPounce[c.step - 1]);
            if (!leg) {
                fail(world, actions, player, id, c, time, rng);
                return;
            }
            c.fighter.start(*leg, time);
            actions.play(world, id, {leg->label}, time, std::nullopt, false);
            ++c.step;
        }
        // Turned to where it thinks the player is through the first two.
        if (c.step <= 3) {
            face(c.known, kTurnOther);
        }
        strike(world, player, id, c, time, dt, blows);
        if (c.step > 3 && !c.fighter.current()) {
            // TASK_SET_SCHEDULE SCHED_VTZIMISCE_MELEE_ATTACK1.
            begin(world, actions, player, id, c, Sched::MeleeAttack1, time, rng);
        }
        return;
    }
    case Sched::ChaseTimed: {
        const auto there = walk(world, actions, id, c, c.known, true, kChaseTolerance, time, dt);
        if (!there) {
            c.unreachable_at = feet;
            c.unreachable_until = time + kUnreachableTime;
            say(world, id, "finds no way to the player");
            fail(world, actions, player, id, c, time, rng);
        } else if (*there) {
            actions.loop(world, id, idle_activity(c), time);
            finish();
        }
        return;
    }
    case Sched::ChaseLkp: {
        // Three goes on where the player was going
        // (TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP 1, 3 and 5: their speed when
        // last seen times that many seconds, along the graph from where
        // they were; NavGraph::directed_point): run, run, walk, a second's
        // idle between. Then TASK_SET_ENEMY_ELUDED and a wait with no end.
        // No way and the player is out of its reach (RememberUnreachable,
        // 0x102a3f25).
        if (c.step >= 6) {
            return;
        }
        if (c.step % 2 == 1) {
            if (time >= c.until) {
                c.walk = {};
                c.goal.reset();
                ++c.step;
            }
            return;
        }
        if (!c.goal) {
            static constexpr float kAhead[] = {1.0f, 3.0f, 5.0f};
            c.goal = graph_ ? graph_->directed_point(world, id, c.known, c.known_velocity, kAhead[c.step / 2])
                            : std::optional<formats::Vec3>(c.known);
        }
        const auto there = c.goal
                               ? walk(world, actions, id, c, *c.goal, c.step < 4, kChaseTolerance, time, dt)
                               : std::nullopt;
        if (!there) {
            c.unreachable_at = feet;
            c.unreachable_until = time + kUnreachableTime;
            say(world, id, "finds no way to where it saw the player");
            fail(world, actions, player, id, c, time, rng);
        } else if (*there) {
            actions.loop(world, id, idle_activity(c), time);
            c.until = time + 1.0f;
            ++c.step;
        }
        return;
    }
    case Sched::ChaseFailed: {
        if (c.step == 0) {
            if (time >= c.until) {
                c.goal = find_cover(world, id, player);
                if (!c.goal) {
                    fail(world, actions, player, id, c, time, rng);
                    return;
                }
                c.step = 1;
            }
            return;
        }
        const auto there = walk(world, actions, id, c, *c.goal, true, kChaseTolerance, time, dt);
        if (!there) {
            fail(world, actions, player, id, c, time, rng);
        } else if (*there) {
            // TASK_SET_SCHEDULE SCHED_VTZIMISCE_CHASE_ENEMY_FAILED_WAIT.
            begin(world, actions, player, id, c, Sched::ChaseFailedWait, time, rng);
        }
        return;
    }
    case Sched::ChaseFailedWait:
    case Sched::Standoff:
        face(c.known, kTurnIdle);
        if (time >= c.until) {
            finish();
        }
        return;
    case Sched::HuntSetup:
    case Sched::Hunt:
    case Sched::HuntInvestigate: {
        if (c.step == 0) {
            if (!c.goal) {
                fail(world, actions, player, id, c, time, rng);
                return;
            }
            const float reach = c.sched == Sched::HuntInvestigate ? 5.0f : kChaseTolerance;
            const auto there = walk(world, actions, id, c, *c.goal, false, reach, time, dt);
            if (!there) {
                fail(world, actions, player, id, c, time, rng);
            } else if (*there) {
                c.walk = {};
                c.step = 1;
                if (c.sched == Sched::HuntInvestigate) {
                    // TASK_PLAY_SEQUENCE ACT_IDLE: its idle once through.
                    const auto info = actions.sequence(world, id, "ACT_IDLE");
                    actions.loop(world, id, idle_activity(c), time);
                    c.until = time + (info && info->duration > 0.05f ? info->duration : 1.0f);
                } else {
                    // HUNT_SETUP: TASK_FIND_HUNT_PATROL_TARGET,
                    // MADE_HUNT_PATH, TASK_WAIT 1. HUNT:
                    // TASK_NEXT_PATROL_POINT_HUNT.
                    actions.loop(world, id, idle_activity(c), time);
                    c.made_hunt_path = true;
                    c.until = time + (c.sched == Sched::HuntSetup ? 1.0f : 0.0f);
                }
            }
            return;
        }
        if (time >= c.until) {
            finish();
        }
        return;
    }
    case Sched::HuntTurnLeft:
    case Sched::HuntTurnRight:
        if (c.step == 0) {
            if (turn(world, *e, c.turn_yaw, kTurnIdle, dt)) {
                c.step = 1;
                c.until += time; // (The waits, from now.)
            }
            return;
        }
        if (time >= c.until) {
            finish();
        }
        return;
    case Sched::HuntRoar:
        if (c.step == 0) {
            face(c.known, kTurnIdle);
            if (time >= c.until) {
                actions.loop(world, id, idle_activity(c), time);
                c.until = time + c.turn_yaw;
                c.step = 1;
            }
            return;
        }
        if (time >= c.until) {
            finish();
        }
        return;
    case Sched::FindBody:
    case Sched::FindBodyWalk: {
        const Body* b = body(c.pickup);
        if (!b || !c.goal) {
            fail(world, actions, player, id, c, time, rng);
            return;
        }
        if (c.step == 0) {
            // TASK_SET_TOLERANCE_DISTANCE 80, the run (or walk) there.
            const auto there =
                walk(world, actions, id, c, *c.goal, c.sched == Sched::FindBody, 80.0f, time, dt);
            if (!there) {
                fail(world, actions, player, id, c, time, rng);
            } else if (*there) {
                actions.loop(world, id, idle_activity(c), time);
                c.walk = {};
                c.step = 1;
            }
            return;
        }
        if (c.step == 1) {
            // TASK_FACE_PICKUP_TARGET, then TASK_PICKUP_BODY: its pickup
            // (the grab is its event 2040's).
            if (face(b->origin, kTurnOther)) {
                const auto info = actions.sequence(world, id, "ACT_PICKUP_BODY_NORMAL_L");
                if (!info ||
                    !actions.play(world, id, {"ACT_PICKUP_BODY_NORMAL_L"}, time, std::nullopt, false)) {
                    fail(world, actions, player, id, c, time, rng);
                    return;
                }
                c.until = time + info->duration;
                c.step = 2;
            }
            return;
        }
        if (time >= c.until) {
            finish();
        }
        return;
    }
    case Sched::RepeatFindBody:
        finish(); // TASK_STOP_MOVING.
        return;
    case Sched::ChaseLkpBody: {
        const auto there = walk(world, actions, id, c, c.known, true, kChaseTolerance, time, dt);
        if (!there) {
            fail(world, actions, player, id, c, time, rng);
        } else if (*there || time >= c.until) {
            actions.loop(world, id, idle_activity(c), time);
            finish();
        }
        return;
    }
    case Sched::FaceThrowTarget:
    case Sched::FaceThrowTargetFake: {
        // TASK_FACE_THROW_TARGET: turned to where it last saw the player;
        // facing them with a clear throw, or after a second facing them
        // without one, it throws (or feints).
        const Sched next = c.sched == Sched::FaceThrowTarget ? Sched::ThrowBody : Sched::ThrowBodyFake;
        const bool facing = facing_throw_target(world, id, c, player);
        if (c.step == 0 && c.throw_los && facing) {
            begin(world, actions, player, id, c, next, time, rng);
            return;
        }
        c.step = 1;
        face(c.known, kTurnIdle);
        if (facing_throw_target(world, id, c, player) && (c.throw_los || time >= c.fail_at)) {
            begin(world, actions, player, id, c, next, time, rng);
        }
        return;
    }
    case Sched::FaceThrowTargetForced:
        // TASK_FACE_THROW_TARGET_FORCED: turned until it faces them, then the throw.
        if (facing_throw_target(world, id, c, player)) {
            begin(world, actions, player, id, c, Sched::ThrowBody, time, rng);
            return;
        }
        face(c.known, kTurnIdle);
        return;
    case Sched::ThrowBody:
    case Sched::ThrowBodyFake:
        if (c.step == 0) {
            // ThrowStartTurn (0x103bf440): turned to the player at a yaw
            // speed of 20 (200 degrees a second) as it throws.
            if (c.enemy) {
                face(feet, kThrowTurn);
            }
            if (time >= c.until) {
                actions.loop(world, id, idle_activity(c), time);
                // TASK_WAIT 0.25 and TASK_WAIT_RANDOM 0.2; the feint's 0.3 and 0.5.
                c.until = time + (c.sched == Sched::ThrowBody ? 0.25f + uniform(rng, 0.0f, 0.2f)
                                                              : 0.3f + uniform(rng, 0.0f, 0.5f));
                c.step = 1;
            }
            return;
        }
        if (time >= c.until) {
            if (c.sched == Sched::ThrowBodyFake) {
                begin(world, actions, player, id, c, Sched::FaceThrowTargetForced, time, rng);
            } else {
                finish();
            }
        }
        return;
    case Sched::DropBody:
        if (time >= c.until) {
            finish();
        }
        return;
    }
}

std::optional<Tzimisce::Sched> Tzimisce::select_find_body(sim::World& world, const sim::Player& player,
                                                          sim::EntityId id, Creation& c, float time,
                                                          std::mt19937& rng) {
    // SelectFindBodySchedule (0x103bc4e0).
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    const auto failed = [&]() -> std::optional<Sched> {
        c.shunned_find = 2;
        c.just_found = false;
        return std::nullopt;
    };
    const bool unreach = !c.enemy || unreachable(c, player);
    if (!unreach &&
        (!too_far(world, id, c) || c.shunned_find != 0 || roll(rng) >= (c.just_found ? 55 : 85))) {
        return failed();
    }
    if (!find_body(world, id, c, time)) {
        return failed();
    }
    const formats::Vec3 at = e->position();
    const Body* b = body(c.pickup);
    const float body_d = distance(b->origin, at);
    if (!unreach) {
        // Not one farther than the player, nor one well behind it on the
        // way to them (more than 120 degrees off, nearer than a fifth of
        // their distance squared).
        const float enemy_d = distance(c.known, at);
        const float off = angle_diff(yaw_to(at, c.known), yaw_to(at, b->origin));
        if (body_d > enemy_d || (std::abs(off) > 120.0f && body_d * body_d < 0.2f * enemy_d * enemy_d)) {
            c.pickup = sim::kNoEntity;
            return std::nullopt;
        }
    }
    c.finding = true;
    c.just_found = true;
    say(world, id, "goes for a body");
    return body_d < 300.0f ? Sched::FindBodyWalk : Sched::FindBody;
}

const Tzimisce::Body* Tzimisce::body(sim::EntityId id) const {
    for (const Body& b : bodies_) {
        if (b.id == id) {
            return &b;
        }
    }
    return nullptr;
}

bool Tzimisce::find_body(const sim::World& world, sim::EntityId id, Creation& c, float time) const {
    // FindBody (0x103be180, tzimisce_pickup 1): the nearest body at rest
    // within 1024 units, not passed over; then ChooseGrabBone (0x103be3d0):
    // of its forearms and feet, the one nearest.
    c.pickup = sim::kNoEntity;
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return false;
    }
    const formats::Vec3 at = e->position();
    float best = kBodyReach + 1.0f;
    for (const Body& b : bodies_) {
        const auto shun = c.shunned.find(b.id);
        if (shun != c.shunned.end() && time < shun->second) {
            continue;
        }
        const float d = distance(b.origin, at);
        if (b.resting && d <= kBodyReach && d < best) {
            best = d;
            c.pickup = b.id;
        }
    }
    const Body* b = body(c.pickup);
    if (!b) {
        return false;
    }
    float nearest = kBodyReach + 1.0f;
    bool found = false;
    for (int i = 0; i < 4; ++i) {
        if (b->grab[i] && distance(*b->grab[i], at) < nearest) {
            nearest = distance(*b->grab[i], at);
            c.pickup_at = *b->grab[i];
            c.grab_bone = i;
            found = true;
        }
    }
    if (!found) {
        c.pickup = sim::kNoEntity;
    }
    return found;
}

bool Tzimisce::throw_los(const sim::World& world, sim::EntityId id, const sim::Player& player) const {
    // HasThrowLOS (0x103be630): a line from its eyes 80 units to its right
    // (tzimisce_throw_pos_y -80) to the player's eyes, through no wall.
    // *OpenBL's:* past every prop (its filter hits no entity of the kinds
    // 0x83e names, not read).
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return false;
    }
    const float y = e->yaw() / kDegrees;
    const formats::Vec3 at = e->position();
    const formats::Vec3 start{at[0] - std::sin(y) * kThrowPosY, at[1] + std::cos(y) * kThrowPosY,
                              at[2] + kEyeHeight};
    constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                   sim::contents::Moveable | sim::contents::SkipProps;
    return world.trace(start, player.eye(), {0, 0, 0}, {0, 0, 0}, kMask, id).fraction >= 1.0f;
}

formats::Vec3 Tzimisce::lead(const Creation& c, const sim::Player& player) const {
    // The lead (0x102c36d0) at tzimisce_throw_power's speed: its time is a
    // second at any distance, and the aim is where it remembers the player
    // plus half a second of their way over the ground.
    const formats::Vec3 v = player.velocity();
    return {c.known[0] + v[0] * 0.5f, c.known[1] + v[1] * 0.5f, c.known[2]};
}

bool Tzimisce::facing_throw_target(const sim::World& world, sim::EntityId id, const Creation& c,
                                   const sim::Player& player) const {
    // FacingThrowTarget (0x103be8e0): no enemy, yes; else the lead within
    // 20 degrees of its facing.
    const sim::Entity* e = world.entity(id);
    if (!c.enemy || !e) {
        return true;
    }
    const formats::Vec3 aim = lead(c, player);
    return std::abs(angle_diff(yaw_to(e->position(), aim), e->yaw())) <= kThrowCone;
}

void Tzimisce::pick_up(sim::World& world, sim::EntityId id, Creation& c, float time, std::mt19937& rng) {
    // PickupBody (0x103bef20): within 160 units, held by its grab bone to
    // the creation's hand; it must throw it in 7.5 to 10 s.
    const sim::Entity* e = world.entity(id);
    const Body* b = body(c.pickup);
    if (!e || !b || distance(e->position(), b->origin) >= kDropDistance) {
        return;
    }
    c.finding = false;
    c.carrying = true;
    c.body_timer = time + uniform(rng, 7.5f, 10.0f);
    say(world, id, "picks up a body");
}

void Tzimisce::throw_body(sim::World& world, sim::EntityId id, Creation& c, const sim::Player& player) {
    // ThrowBody (0x103bea90): at the player led, 48 units up; no damage of
    // its own (CRagdollProp's damage hooks answer no).
    const sim::Entity* e = world.entity(id);
    const Body* b = body(c.pickup);
    if (b && e && c.enemy) {
        formats::Vec3 aim = lead(c, player);
        aim[2] += 48.0f;
        body_events_.push_back({BodyEvent::Kind::Throw, b->id, throw_velocity(b->origin, aim, e->yaw())});
        say(world, id, "throws the body at the player");
    } else if (b) {
        body_events_.push_back({BodyEvent::Kind::Drop, b->id, {}});
    }
    c.pickup = sim::kNoEntity;
    c.carrying = false;
}

void Tzimisce::drop_body(sim::World& world, sim::EntityId id, Creation& c) {
    // DropBody (0x103bf170): let go; it falls.
    (void)world;
    (void)id;
    if (c.carrying && c.pickup != sim::kNoEntity) {
        body_events_.push_back({BodyEvent::Kind::Drop, c.pickup, {}});
    }
    c.pickup = sim::kNoEntity;
    c.carrying = false;
}

void Tzimisce::event(sim::World& world, sim::EntityId id, Creation& c, std::int32_t number,
                     const sim::Player& player, float time, std::mt19937& rng) {
    // HandleAnimEvent (0x103ba410): its voice by the event, its swish, the
    // pickup and the throw.
    switch (number) {
    case 2040:
        if (!c.carrying) {
            pick_up(world, id, c, time, rng);
        }
        return;
    case 3005:
        if (c.carrying) {
            throw_body(world, id, c, player);
        }
        return;
    case 2:
        if (c.state == State::Idle) {
            sound(world, id, "SPI_IDLE");
        }
        return;
    case 3:
        if (c.state == State::Idle) {
            sound(world, id, "SPI_FIDGET");
        }
        return;
    case 4:
        sound(world, id, "SPI_RUNNING");
        return;
    case 5:
        sound(world, id, "SPI_LAND_HARD");
        return;
    case 6:
        sound(world, id, "SPI_ATTACK_HIT");
        return;
    case 7:
        sound(world, id, "SPI_ATTACK_HIT_MASSIVE");
        return;
    case 8:
        sound(world, id, "SPI_JUMP_ATTACK");
        return;
    case 9:
        sound(world, id, "SPI_AGGRO");
        return;
    case 3003: {
        // One of its three swishes on its weapon channel, volume 1, 75 dB
        // (attenuation 0.8).
        const int n = std::uniform_int_distribution<int>(1, 3)(world.sound_rng());
        world.play_on_channel(
            id, 1, "character/monster/spiderchick/spi_attack_swish_" + std::to_string(n) + ".wav", 1.0f, 75);
        return;
    }
    default:
        return;
    }
}

void Tzimisce::die(sim::World& world, NpcActions& actions, sim::EntityId id, Creation& c) {
    // Its death sound (SPI_DIES); then the base's death: the ragdoll, its
    // template's burning death.
    c.dead_seen = true;
    c.sched = Sched::None;
    c.fighter.stop();
    c.walk = {};
    (void)actions;
    sound(world, id, "SPI_DIES");
    say(world, id, "dies");
    // Event_Killed (0x103be010): what it carries let go, and every ragdoll
    // within 150 units removed.
    const sim::EntityId carried = c.carrying ? c.pickup : sim::kNoEntity;
    drop_body(world, id, c);
    if (const sim::Entity* e = world.entity(id)) {
        for (const Body& b : bodies_) {
            if (b.id != carried && distance(b.origin, e->position()) <= kKillReach) {
                body_events_.push_back({BodyEvent::Kind::Remove, b.id, {}});
            }
        }
        if (carried != sim::kNoEntity) {
            if (const Body* b = body(carried); b && distance(b->origin, e->position()) <= kKillReach) {
                body_events_.push_back({BodyEvent::Kind::Remove, carried, {}});
            }
        }
    }
}

void Tzimisce::push_obstruction(sim::World& world, sim::EntityId id, Creation& c, float time) {
    // Its velocity (CBaseAnimating::GetVelocity; OpenBL's: its move since
    // its last think, if that was lately).
    const sim::Entity* e = world.entity(id);
    const formats::Vec3 at = e->position();
    formats::Vec3 v{0, 0, 0};
    if (const float dt = time - c.last_at_time; c.last_at && dt > 0.0f && dt <= 2.0f * kThink) {
        for (int k = 0; k < 3; ++k) {
            v[k] = (at[k] - (*c.last_at)[k]) / dt;
        }
    }
    c.last_at = at;
    c.last_at_time = time;
    npc_push_obstruction(world, id, v);
}

std::vector<NpcBlow> Tzimisce::update(sim::World& world, NpcActions& actions, sim::Player& player, float time,
                                      float dt, std::mt19937& rng,
                                      const std::function<bool(sim::EntityId)>& taken) {
    std::vector<NpcBlow> blows;
    const sim::Rules* rules = world.rules();
    for (; counted_ < world.entity_count(); ++counted_) {
        const auto id = static_cast<sim::EntityId>(counted_);
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed() || !sim::tzimisce_creation_class(e->classname())) {
            continue;
        }
        Creation c;
        if (const auto* npc = dynamic_cast<const sim::Npc*>(e)) {
            c.hits = npc->hits();
        }
        if (const sim::Character* ch = world.character(id)) {
            c.health_seen = static_cast<float>(ch->current("Health"));
            c.dead_seen = sim::dead(*ch);
        }
        c.last_news = -1;
        actions.watch_events(id);
        if (!weapon_ && rules) {
            const std::string item = kit_weapon(*rules, *e);
            if (const auto def = rules->item_defs.find(item);
                def != rules->item_defs.end() && !def->second.activations.empty()) {
                weapon_ = sim::MeleeWeapon::from_activation(def->second.activations[def->second.primary()]);
                weapon_item_ = item;
            }
        }
        creations_.emplace(id, std::move(c));
    }
    // Its model's events (HandleAnimEvent).
    for (const NpcActions::ModelEvent& ev :
         actions.take_model_events([this](sim::EntityId id) { return creations_.contains(id); })) {
        if (const auto it = creations_.find(ev.npc); it != creations_.end() && !it->second.dead_seen) {
            event(world, ev.npc, it->second, ev.id, player, time, rng);
        }
    }
    for (auto it = creations_.begin(); it != creations_.end();) {
        const sim::EntityId id = it->first;
        Creation& c = it->second;
        sim::Entity* e = world.entity(id);
        if (!e || e->removed()) {
            it = creations_.erase(it);
            continue;
        }
        ++it;
        const sim::Character* ch = world.character(id);
        if (!ch || c.dead_seen) {
            continue;
        }
        if (sim::dead(*ch)) {
            die(world, actions, id, c);
            continue;
        }
        if (e->hidden() || e->think_disabled()) {
            continue;
        }
        if (taken && taken(id)) {
            // A script has it (hw_warrens_3's drop from the vent).
            if (c.sched != Sched::None) {
                c.sched = Sched::None;
                c.fighter.stop();
                c.walk = {};
            }
            if (const auto* npc = dynamic_cast<const sim::Npc*>(e)) {
                c.hits = npc->hits();
            }
            continue;
        }
        if (time >= c.next_think) {
            c.next_think = time + kThink;
            push_obstruction(world, id, c, time);
            gather(world, player, id, c, time);
            world.perception().set_fighting(id, c.state == State::Combat);
            if (const auto state = ideal_state(world, player, id, c, time); state && *state != c.state) {
                c.state = *state;
                c.made_hunt_path = c.made_hunt_path && c.state == State::Hunting;
                choose(world, actions, player, id, c, time, rng);
            } else if (interrupted(world, player, id, c, time)) {
                choose(world, actions, player, id, c, time, rng);
            }
        }
        run(world, actions, player, id, c, time, dt, rng, blows);
    }
    return blows;
}

} // namespace openbl::game
