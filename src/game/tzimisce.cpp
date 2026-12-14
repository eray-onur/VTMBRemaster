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

void Tzimisce::reset(std::string_view map) {
    reset(NavGraph::load(files_, map, sim::kTzimisceHull, true));
}

void Tzimisce::reset(std::optional<NavGraph> graph) {
    graph_ = std::move(graph);
    counted_ = 0;
    weapon_.reset();
    weapon_item_.clear();
    creations_.clear();
    log_.clear();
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

bool Tzimisce::unreachable(const Creation& c, const sim::Player& player) const {
    // IsUnreachable: no way led to the player, and they have not moved 120
    // units from where they were then.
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
    // TASK_FIND_COVER_FROM_ENEMY (OpenBL's: the original's cover search is
    // not read): the nearest node within reach the player cannot see from
    // their eyes, that a way leads to.
    const sim::Entity* e = world.entity(id);
    if (!e || !graph_) {
        return std::nullopt;
    }
    const formats::Vec3 at = e->position(), eye = player.eye();
    std::vector<std::pair<float, formats::Vec3>> nodes;
    for (const formats::Vec3& n : graph_->nodes()) {
        const float d = distance(n, at);
        if (d <= kCoverReach) {
            nodes.emplace_back(d, n);
        }
    }
    std::sort(nodes.begin(), nodes.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    int tried = 0;
    for (const auto& [d, n] : nodes) {
        const sim::Trace t = world.trace(eye, {n[0], n[1], n[2] + 48.0f}, {0, 0, 0}, {0, 0, 0}, kWorld, id);
        if (t.fraction >= 1.0f) {
            continue; // Seen from there.
        }
        if (++tried > 8) {
            break;
        }
        if (NavGraph::clear(world, id, at, n) || !graph_->path(world, id, at, n).empty()) {
            return n;
        }
    }
    return std::nullopt;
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
        } else if (a && a->heard_player_at >= 0 && world.time() - a->heard_player_at < 0.5) {
            c.known = a->heard_from;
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
}

std::optional<Tzimisce::State> Tzimisce::ideal_state(sim::World& world, const sim::Player& player,
                                                     sim::EntityId id, Creation& c) {
    // SelectIdealState (0x103bd690). The base's for the rest; its "alert
    // over" test (vt+0x738, not read) is OpenBL's: a minute without news.
    sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    const bool timed_out = c.last_news >= 0 && world.time() - c.last_news > kDiscard;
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
    }
    return false;
}

Tzimisce::Sched Tzimisce::select_combat(sim::World& world, const sim::Player& player, sim::EntityId id,
                                        Creation& c, std::mt19937& rng) {
    // The combat branch (0x103bbb21), not carrying a body.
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
        return Sched::Pounce; // (tzimisce_pounce 1.)
    }
    if (too_far(world, id, c)) {
        return c.sees ? Sched::ChaseTimed : Sched::ChaseLkp;
    }
    const sim::Entity* e = world.entity(id);
    const float d = e ? distance(e->position(), c.known) : 0.0f;
    switch (c.sched) {
    case Sched::MeleeIdle:
        // SelectFromMeleeIdle (0x103bca20): no dodge nor block (its model
        // has neither), so at the wait's end the choice.
        return c.done ? melee_choice(can_attack(world, id, c, player), false, d, roll(rng))
                      : Sched::MeleeIdle;
    case Sched::MeleeAttack1:
    case Sched::MeleeAttack1Walk:
        // SelectFromMeleeAttack (0x103bcc00).
        return c.done ? Sched::MeleeIdle
                      : melee_choice(can_attack(world, id, c, player), c.interrupt_time, d, roll(rng));
    default:
        return Sched::MeleeIdle; // (After a swing, a pounce, a chase.)
    }
}

Tzimisce::Sched Tzimisce::select(sim::World& world, const sim::Player& player, sim::EntityId id, Creation& c,
                                 std::mt19937& rng) {
    // SelectSchedule (0x103bb7c0).
    switch (c.state) {
    case State::Combat:
        return select_combat(world, player, id, c, rng);
    case State::Alert:
        // The base's alert picks (0x102b8a60, 0x102b9060: not read): it
        // turns to what it heard or what struck it, then stands.
        return c.sched == Sched::AlertFace && c.done ? Sched::IdleStand : Sched::AlertFace;
    case State::Hunting: {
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
    const Sched s = select(world, player, id, c, rng);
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
                                             "goes to a noise"};
    if (s != c.sched) {
        say(world, id, kNames[static_cast<int>(s)]);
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
        actions.loop(world, id, "ACT_IDLE", time);
        c.until = time + 5.0f; // TASK_WAIT 5.
        return;
    case Sched::AlertFace:
        actions.loop(world, id, "ACT_IDLE", time);
        return;
    case Sched::MeleeIdle:
        actions.loop(world, id, "ACT_IDLE", time);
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
        actions.loop(world, id, "ACT_IDLE", time);
        c.until = time + 0.2f; // TASK_STOP_MOVING, TASK_WAIT 0.2.
        return;
    case Sched::ChaseFailedWait:
        actions.loop(world, id, "ACT_IDLE", time);
        c.until = time + 15.0f + uniform(rng, 0.0f, 5.0f);
        return;
    case Sched::Standoff:
        actions.loop(world, id, "ACT_IDLE", time);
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
        actions.loop(world, id, "ACT_IDLE", time);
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
    }
    (void)at;
}

void Tzimisce::fail(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id,
                    Creation& c, float time, std::mt19937& rng) {
    // Each schedule's TASK_SET_FAIL_SCHEDULE.
    switch (c.sched) {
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

std::optional<bool> Tzimisce::walk(sim::World& world, NpcActions& actions, sim::EntityId id, Creation& c,
                                   const formats::Vec3& goal, bool run, float reach, float time, float dt) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    const auto there =
        npc_walk_to(world, actions, graph(), *e, c.walk, goal, run ? "ACT_RUN" : "ACT_WALK", reach, time, dt);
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
                say(world, id, "finds no way to the player");
                fail(world, actions, player, id, c, time, rng);
                return;
            }
            if (*there) {
                actions.loop(world, id, "ACT_IDLE", time);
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
            say(world, id, "finds no way to the player");
            fail(world, actions, player, id, c, time, rng);
        } else if (*there) {
            actions.loop(world, id, "ACT_IDLE", time);
            finish();
        }
        return;
    }
    case Sched::ChaseLkp: {
        // Three goes at where it last saw the player (run, run, walk, a
        // second's idle between), then TASK_SET_ENEMY_ELUDED and a wait
        // with no end.
        if (c.step >= 6) {
            return;
        }
        if (c.step % 2 == 1) {
            if (time >= c.until) {
                c.walk = {};
                ++c.step;
            }
            return;
        }
        const auto there = walk(world, actions, id, c, c.known, c.step < 4, kChaseTolerance, time, dt);
        if (!there) {
            fail(world, actions, player, id, c, time, rng);
        } else if (*there) {
            actions.loop(world, id, "ACT_IDLE", time);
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
                    actions.loop(world, id, "ACT_IDLE", time);
                    c.until = time + (info && info->duration > 0.05f ? info->duration : 1.0f);
                } else {
                    // HUNT_SETUP: TASK_FIND_HUNT_PATROL_TARGET,
                    // MADE_HUNT_PATH, TASK_WAIT 1. HUNT:
                    // TASK_NEXT_PATROL_POINT_HUNT.
                    actions.loop(world, id, "ACT_IDLE", time);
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
                actions.loop(world, id, "ACT_IDLE", time);
                c.until = time + c.turn_yaw;
                c.step = 1;
            }
            return;
        }
        if (time >= c.until) {
            finish();
        }
        return;
    }
}

void Tzimisce::event(sim::World& world, sim::EntityId id, Creation& c, std::int32_t number) {
    // HandleAnimEvent (0x103ba410): its voice by the event, its swish.
    switch (number) {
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
    for (const NpcActions::ModelEvent& ev : actions.take_model_events()) {
        if (const auto it = creations_.find(ev.npc); it != creations_.end() && !it->second.dead_seen) {
            event(world, ev.npc, it->second, ev.id);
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
            gather(world, player, id, c, time);
            world.perception().set_fighting(id, c.state == State::Combat);
            if (const auto state = ideal_state(world, player, id, c); state && *state != c.state) {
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
