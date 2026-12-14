#include "openbl/game/tzimisce_headclaw.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace openbl::game {

namespace {

constexpr float kDegrees = 57.29577951308232f;
// What stops a body moved about (the world and its clips).
constexpr std::int32_t kWorld = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                sim::contents::Moveable | sim::contents::MonsterClip;
// What stops a bolt, of the world (NpcCombat's bullets'); characters are
// looked for apart.
constexpr std::int32_t kBoltMask = sim::contents::Solid | sim::contents::Moveable;
constexpr const char* kCharge = "ChargeAttack"; // ACT_TZHC_CHARGE's sequence.
// Its walk (SetActivity, 0x103c1cd0: ACT_WALK is ACT_TZ_WALK2 while it has
// an enemy). Its model has no run: its runs are this walk (inferred).
constexpr const char* kWalk = "ACT_TZ_WALK2";
constexpr const char* kSounds = "character/monster/TC_FatGuy/";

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

// Where along `dir` (a unit vector) from `from`, within `length`, the
// segment enters the box [lo, hi]; nothing if it misses.
std::optional<float> line_box(const formats::Vec3& from, const formats::Vec3& dir, float length,
                              const formats::Vec3& lo, const formats::Vec3& hi) {
    float t0 = 0, t1 = length;
    for (int k = 0; k < 3 && t0 <= t1; ++k) {
        if (std::abs(dir[k]) < 1e-6f) {
            if (from[k] < lo[k] || from[k] > hi[k]) {
                return std::nullopt;
            }
            continue;
        }
        float a = (lo[k] - from[k]) / dir[k], b = (hi[k] - from[k]) / dir[k];
        if (a > b) {
            std::swap(a, b);
        }
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
    }
    return t0 <= t1 ? std::optional(t0) : std::nullopt;
}

// Its two weapons: its template's starting kit (items.txt's StartingEquip
// TzimisceCreation2: the claw and the head; Spawn, 0x103c1b90, forces the
// template), the melee one and the other.
std::pair<std::string, std::string> kit_items(const sim::Rules& rules) {
    std::string claw, head;
    const formats::CharTemplate t = formats::resolve_char_template(rules.templates, "TzimisceCreation2");
    const std::string_view kit = formats::vdata_field(t.attributes, "Starting_Equipment");
    for (const formats::StartingEquipment& s : rules.items.starting_equipment) {
        if (kit.empty() || !formats::iequals(s.internal_name, kit)) {
            continue;
        }
        for (const std::string& item : s.items) {
            const auto def = rules.item_defs.find(item);
            if (def == rules.item_defs.end() || def->second.activations.empty()) {
                continue;
            }
            std::string& slot = sim::melee_item(def->second) ? claw : head;
            if (slot.empty()) {
                slot = item;
            }
        }
    }
    return {claw.empty() ? "item_w_tzimisce2_claw" : claw, head.empty() ? "item_w_tzimisce2_head" : head};
}

// Its shots between fake reloads (the reroll, 0x102c54c0: RandomInt of its
// template's NpcFakeReloadCountMin and Max, read at 0x101d439a with 8 and
// the min as the defaults; TzimisceCreation2 has NPCGeneric's 8).
int fake_reload_count(const sim::World& world, std::mt19937& rng) {
    int lo = 8, hi = 8;
    if (const sim::Rules* rules = world.rules()) {
        const formats::CharTemplate t = formats::resolve_char_template(rules->templates, "TzimisceCreation2");
        const auto number = [&](std::string_view key, int fallback) {
            const std::string_view v = formats::vdata_field(t.general, key);
            return v.empty() ? fallback : static_cast<int>(std::atof(std::string(v).c_str()));
        };
        lo = number("NpcFakeReloadCountMin", lo);
        hi = number("NpcFakeReloadCountMax", lo);
    }
    return std::uniform_int_distribution<int>(std::min(lo, hi), std::max(lo, hi))(rng);
}

std::optional<sim::MeleeWeapon> item_weapon(const sim::Rules& rules, const std::string& item) {
    const auto def = rules.item_defs.find(item);
    if (def == rules.item_defs.end() || def->second.activations.empty()) {
        return std::nullopt;
    }
    return sim::MeleeWeapon::from_activation(def->second.activations[def->second.primary()]);
}

} // namespace

TzimisceHeadClaw::Sched TzimisceHeadClaw::ranged_choice(bool in_melee, float distance, bool occluded,
                                                        bool unreachable, int roll, bool place, bool reload,
                                                        bool waiting, int step_roll, bool extended,
                                                        bool squad_sees) {
    if (in_melee) {
        return Sched::SwitchToMelee;
    }
    // (Its attack conditions are gathered while it sees the player: Source's
    // CheckAttacks is under COND_SEE_ENEMY.)
    if (!occluded && distance < kTooCloseForRanged && place) {
        return Sched::SwitchToMelee; // COND_TOO_CLOSE_FOR_RANGED, and EnterMelee took a place.
    }
    if (reload) {
        // Its shots spent (debug_allow_fake_reload is 1, and the head is a
        // ranged weapon): to cover, to fake a reload (its clip is never
        // emptied, so the real reloads never come).
        return Sched::FakeReload;
    }
    if (!occluded && distance < kHeadMin) {
        // Too close for its head (COND_TOO_CLOSE_TO_ATTACK). The step back's
        // test (0x102b7f40) rejects a model only if ACT_WALKB's sequence is
        // 0: this one has none (-1), so it passes three times in four (no
        // COND_STOP_BACKUP).
        const bool step_back = step_roll < 75;
        if (!waiting) {
            // SCHED_TROIKA_STEP_BACK_RANGE_ATTACK1, the shot for this
            // creature; else a quarter of the time the claw and up to the
            // player; else the shot.
            if (step_back) {
                return Sched::RangeAttack;
            }
            return roll < 25 && place ? Sched::AdvanceForMelee : Sched::RangeAttack;
        }
        if (step_back) {
            return Sched::BackAway;
        }
        return place ? Sched::AdvanceForMelee : Sched::RunAway;
    }
    if (occluded) {
        // The occluded selector (0x102b8320): its percent_occluded, forced
        // by its Spawn to the chase alone; out of reach as well, a wait.
        // While its squad sees the player, the chase is at them
        // (SCHED_TROIKA_CHASE_ENEMY_SQUAD: the flank's share and the
        // chase's both take it then), else to where it last saw them.
        if (unreachable) {
            return Sched::WaitForOccluded;
        }
        return squad_sees ? Sched::ChaseSquad : Sched::ChaseLkp;
    }
    if (extended) {
        return Sched::MoveForClearShot; // COND_EXTENDED_BLOCKED_BY_FRIEND (0x102b80be).
    }
    if (distance > kHeadMax) {
        return Sched::ChaseEnemy; // COND_TOO_FAR_TO_ATTACK.
    }
    return Sched::RangeAttack;
}

void TzimisceHeadClaw::reset(std::string_view map) {
    reset(NavGraph::load(files_, map, sim::kTzimisce2Hull));
}

void TzimisceHeadClaw::reset(std::optional<NavGraph> graph) {
    graph_ = std::move(graph);
    counted_ = 0;
    fresh_ = true;
    creatures_.clear();
    head_.reset();
    claw_.reset();
    head_item_.clear();
    claw_item_.clear();
    bolts_.clear();
    world_hits_.clear();
    own_places_.clear();
    log_.clear();
}

void TzimisceHeadClaw::provoke(sim::EntityId id) {
    if (const auto it = creatures_.find(id); it != creatures_.end()) {
        it->second.provoked = true;
    }
}

void TzimisceHeadClaw::interrupt(sim::EntityId id) {
    const auto it = creatures_.find(id);
    if (it == creatures_.end() || it->second.dead_seen) {
        return;
    }
    Creature& c = it->second;
    c.knocked = true;
    c.sched = Sched::None;
    c.fighter.stop();
    c.walk = {};
}

bool TzimisceHeadClaw::driving(sim::EntityId id) const {
    const auto it = creatures_.find(id);
    return it != creatures_.end() && !it->second.dead_seen &&
           (it->second.sched != Sched::None || it->second.knocked);
}

bool TzimisceHeadClaw::fighting(sim::EntityId id) const {
    const auto it = creatures_.find(id);
    return it != creatures_.end() && !it->second.dead_seen && it->second.state == State::Combat;
}

bool TzimisceHeadClaw::fighting_anyone() const {
    return std::any_of(creatures_.begin(), creatures_.end(),
                       [](const auto& c) { return !c.second.dead_seen && c.second.state == State::Combat; });
}

const sim::MeleeWeapon* TzimisceHeadClaw::weapon(sim::EntityId id) const {
    const auto it = creatures_.find(id);
    return it != creatures_.end() && it->second.claw ? claw() : head();
}

std::string TzimisceHeadClaw::item(sim::EntityId id) const {
    const auto it = creatures_.find(id);
    return it != creatures_.end() && it->second.claw ? claw_item_ : head_item_;
}

std::vector<sim::EntityId> TzimisceHeadClaw::slowing() const {
    std::vector<sim::EntityId> out;
    for (const auto& [id, c] : creatures_) {
        if (c.slowed_expire > 0.0f) {
            out.push_back(id);
        }
    }
    return out;
}

TzimisceHeadClaw::State TzimisceHeadClaw::state(sim::EntityId id) const {
    const auto it = creatures_.find(id);
    return it == creatures_.end() ? State::Idle : it->second.state;
}

TzimisceHeadClaw::Sched TzimisceHeadClaw::schedule(sim::EntityId id) const {
    const auto it = creatures_.find(id);
    return it == creatures_.end() ? Sched::None : it->second.sched;
}

bool TzimisceHeadClaw::claw_out(sim::EntityId id) const {
    const auto it = creatures_.find(id);
    return it != creatures_.end() && it->second.claw;
}

int TzimisceHeadClaw::shots_to_reload(sim::EntityId id) const {
    const auto it = creatures_.find(id);
    return it == creatures_.end() ? -1 : it->second.fake_reload_count;
}

void TzimisceHeadClaw::set_shots_to_reload(sim::EntityId id, int shots) {
    if (const auto it = creatures_.find(id); it != creatures_.end()) {
        it->second.fake_reload_count = shots;
    }
}

void TzimisceHeadClaw::set_next_shot(sim::EntityId id, float time) {
    if (const auto it = creatures_.find(id); it != creatures_.end()) {
        it->second.next_fire = time;
    }
}

void TzimisceHeadClaw::say(const sim::World& world, sim::EntityId id, std::string_view what) {
    const sim::Entity* e = world.entity(id);
    const std::string name = !e                        ? std::string("creature")
                             : e->targetname().empty() ? std::string(e->classname())
                                                       : std::string(e->targetname());
    log_.push_back(name + " " + std::string(what));
}

float TzimisceHeadClaw::distance_to(const sim::World& world, sim::EntityId id,
                                    const formats::Vec3& to) const {
    const sim::Entity* e = world.entity(id);
    return e ? distance(e->position(), to) : 1e9f;
}

void TzimisceHeadClaw::ensure_moves(const sim::Entity& e, Creature& c) {
    if (!c.moves_read) {
        // Its model's plain ACT_MELEE_ATTACK (Attack1, Attack2: its claw
        // names no anim_prefix), and the charge, by label.
        c.moves = MeleeMoves::load(files_, formats::normalize_game_path(e.value("model")), "");
        c.moves_read = true;
    }
}

const MeleeAttack* TzimisceHeadClaw::pick_attack(const sim::World& world, sim::EntityId id, Creature& c,
                                                 const sim::Entity& e, const formats::Vec3& target,
                                                 std::mt19937& rng) const {
    // The troika melee's choice (ChooseMeleeAttackSequence, 0x10347180; as
    // game::Tzimisce makes it): of its attacks, those made from this
    // distance, whose own movement nothing but the victim stops, and whose
    // swing passes through where the victim stands; one by their weights.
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

bool TzimisceHeadClaw::can_melee(const sim::World& world, sim::EntityId id, Creature& c,
                                 const sim::Player& player) const {
    // COND_CAN_MELEE_ATTACK1 (the melee weapon's condition, 0x103ea7e0):
    // only with the claw out; it sees the player, faces them, and one of its
    // attacks is made from where it stands.
    const sim::Entity* e = world.entity(id);
    if (!e || !c.claw || !c.sees || player.dead() || c.blocked) {
        return false;
    }
    const formats::Vec3 at = e->position(), target = player.feet();
    if (std::cos(angle_diff(yaw_to(at, target), e->yaw()) / kDegrees) <= 0.7f) {
        return false;
    }
    std::mt19937 rng(0); // (Whether one fits; the choice is the swing's.)
    return pick_attack(world, id, c, *e, target, rng) != nullptr;
}

bool TzimisceHeadClaw::can_range(const sim::World& world, sim::EntityId id, const Creature& c,
                                 float time) const {
    // COND_CAN_RANGE_ATTACK1 (the ranged weapon's condition): the head out
    // and ready, the player seen within its ranges, faced within 60 degrees.
    const sim::Entity* e = world.entity(id);
    if (!e || c.claw || !c.sees || time < c.next_fire || c.blocked) {
        return false;
    }
    const float d = distance(e->position(), c.known);
    if (d < kHeadMin || d > kHeadMax) {
        return false;
    }
    return std::cos(angle_diff(yaw_to(e->position(), c.known), e->yaw()) / kDegrees) >= 0.5f;
}

bool TzimisceHeadClaw::unreachable(const Creature& c, const sim::Player& player) const {
    // IsUnreachable (0x102741e0): no way led to the player, and they have
    // not moved 120 units from where they were then (gather forgets it
    // after its 3 s).
    return c.unreachable_at && distance(*c.unreachable_at, player.feet()) < kUnreachableMove;
}

float TzimisceHeadClaw::claw_reach(const Creature& c) const {
    float most = 0.0f;
    for (const MeleeAttack& a : c.moves.ground()) {
        most = std::max(most, a.range[1]);
    }
    return most;
}

bool TzimisceHeadClaw::too_far_for_melee(const sim::World& world, sim::EntityId id, const Creature& c) const {
    // The troika's melee conditions (0x102b2570) while it holds a place:
    // farther than its longest swing by a fifth, and than 256 units.
    return c.in_melee && distance_to(world, id, c.known) > std::max(claw_reach(c) * 1.2f, 256.0f);
}

bool TzimisceHeadClaw::too_close_to_attack(const sim::World& world, sim::EntityId id,
                                           const Creature& c) const {
    if (!c.sees) {
        return false;
    }
    const float d = distance_to(world, id, c.known);
    if (!c.claw) {
        return d < kHeadMin;
    }
    float least = 1e5f;
    for (const MeleeAttack& a : c.moves.ground()) {
        least = std::min(least, a.range[0]);
    }
    return d < least;
}

bool TzimisceHeadClaw::too_far_to_attack(const sim::World& world, sim::EntityId id, const Creature& c) const {
    const float d = distance_to(world, id, c.known);
    return d > (c.claw ? claw_reach(c) : kHeadMax);
}

bool TzimisceHeadClaw::enter_melee(sim::World& world, const sim::Player& player, sim::EntityId id,
                                   Creature& c) {
    // EnterMelee (0x103c19e0): a place from the melee manager, whatever the
    // distance, its weapon or how long since it left.
    const formats::Vec3 feet = player.feet();
    const bool ok = places().add(id, [&](sim::EntityId m) { return distance_to(world, m, feet); });
    c.in_melee = ok;
    return ok;
}

void TzimisceHeadClaw::leave_melee(sim::EntityId id, Creature& c) {
    places().remove(id);
    c.in_melee = false;
}

bool TzimisceHeadClaw::must_leave_melee(const sim::World& world, sim::EntityId id, Creature& c) {
    // MustLeaveMelee (0x103c1b10): 200 units off over the ground with the
    // places all taken, or its place taken from it.
    const sim::Entity* e = world.entity(id);
    if (e && flat(e->position(), c.known) >= 2.0f * kCombatMove && !places().has_room()) {
        return true;
    }
    return !places().member(id);
}

void TzimisceHeadClaw::gather(sim::World& world, sim::Player& player, sim::EntityId id, Creature& c,
                              float time) {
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
    // The player for its enemy: its Spawn forces "D_HT 10", so whenever it
    // sees them (or touches them).
    const sim::Awareness* a = world.perception().awareness(id);
    const bool touching =
        flat(at, feet) < sim::npc_hull(*e).maxs[0] + 32.0f && std::abs(at[2] - feet[2]) < 72.0f;
    const bool sees = !player.dead() && ((a && a->sees) || touching);
    c.new_enemy = false;
    // In a squad, its memory is the squad's (docs/scripting/squads.md):
    // what it sees, the squad knows (at the world's next step).
    if (sees) {
        world.squads().report_seen(id, player.id(), feet, player.velocity(), world.time());
    }
    if (sees) {
        if (!c.enemy) {
            c.new_enemy = true;
            say(world, id, "sees the player");
        }
        c.enemy = true;
        c.known = feet;
        c.known_velocity = player.velocity(); // (UpdateMemory, 0x102df700.)
        c.lost_at = -1;
        c.lost = false;
        c.last_news = time;
    } else if (c.enemy) {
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
    // What a squadmate saw since it last knew where the player was: the
    // place and the time are the squad's (their true place for 2.5 s
    // after). Unknown or forgotten to it, they are its new enemy
    // (BestEnemy over the squad's memory).
    const sim::SquadEnemy* told = player.dead() ? nullptr : world.squads().recall(id, player.id());
    if (!sees && told) {
        const float told_at = time - static_cast<float>(world.time() - told->seen_at);
        if (told_at > c.lost_at) {
            if (!c.enemy || c.lost) {
                c.new_enemy = true;
                say(world, id, "learns of the player from its squad");
            }
            c.enemy = true;
            c.lost = false;
            c.lost_at = told_at;
            c.known = told->known;
            c.known_velocity = told->velocity;
            c.last_news = time;
        }
    }
    c.squad_sees = sees || (told && world.squads().sees(id, player.id(), world.time()));
    c.sees = sees;
    c.hurt = c.hurt_heavy = false;
    const float health = static_cast<float>(ch->current("Health"));
    if (npc->hits() != c.hits) {
        c.hits = npc->hits();
        c.hurt = true;
        c.hurt_heavy = health - c.health_seen >= kHeavyDamage;
        if (npc->last_attacker() == player.id() && !c.enemy) {
            c.enemy = c.new_enemy = true;
            c.known = feet;
        }
        if (npc->last_attacker() == player.id()) {
            // (Struck: where the player is goes into its memory, the
            // squad's, as NpcCombat's blows tell it.)
            world.squads().report_seen(id, player.id(), feet, player.velocity(), world.time());
        }
        c.last_news = time;
    }
    c.health_seen = health;
    c.heard = false;
    if (a && a->heard_at > c.heard_at) {
        c.heard_at = a->heard_at;
        c.heard = true;
        c.heard_from = a->heard_from;
        c.last_news = time;
    }

    // CheckAttacks (0x1026dfd0): with the head out and a shot it could
    // make by range and facing (COND_CAN_RANGE_ATTACK1 from the weapon's
    // condition), its line of fire (WeaponLOSCondition, 0x1024f3d0): from
    // its muzzle to the player's chest, MASK_SHOT, past itself. A character
    // it does not hate there blocks it (*OpenBL's:* NPCs hate only the
    // player, so any NPC). Blocked, it stays so 1.5 s; blocked 2.5 s
    // without a break, the extended condition. While blocked, neither its
    // shot nor its swing can be made (their conditions cleared).
    bool in_way = false;
    if (!c.claw && sees) {
        const float d = distance(at, c.known);
        if (d >= kHeadMin && d <= kHeadMax &&
            std::cos(angle_diff(yaw_to(at, c.known), e->yaw()) / kDegrees) >= 0.5f) {
            constexpr std::int32_t kShot = sim::contents::Solid | sim::contents::Window |
                                           sim::contents::Moveable | sim::contents::Monster |
                                           sim::contents::Debris;
            const formats::Vec3 muzzle{at[0], at[1], at[2] + kMuzzle};
            const formats::Vec3 chest{feet[0], feet[1], feet[2] + 40.0f};
            const sim::Trace t = world.trace(muzzle, chest, {0, 0, 0}, {0, 0, 0}, kShot, id);
            const sim::Entity* hit = t.fraction < 1.0f && t.entity >= 0
                                         ? world.entity(static_cast<sim::EntityId>(t.entity))
                                         : nullptr;
            in_way = hit && hit->id() != player.id() && dynamic_cast<const sim::Npc*>(hit);
        }
    }
    if (in_way) {
        if (c.blocked_extended_at < 0) {
            c.blocked_extended_at = time + kBlockedExtended;
        }
        c.blocked_until = time + kBlockedHold;
    } else if (time >= c.blocked_until) {
        c.blocked_extended_at = -1;
    }
    c.extended_blocked = c.blocked_extended_at >= 0 && time > c.blocked_extended_at;
    c.blocked = time < c.blocked_until;
}

std::optional<TzimisceHeadClaw::State> TzimisceHeadClaw::ideal_state(sim::World& world,
                                                                     const sim::Player& player,
                                                                     sim::EntityId id, Creature& c,
                                                                     float time) {
    // The base's SelectIdealState (not read: as game::Tzimisce has it, with
    // no hunt): combat while it has the player for its enemy; alert, a
    // minute without news, idle (OpenBL's).
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    const bool timed_out = c.last_news >= 0 && time - c.last_news > kDiscard;
    switch (c.state) {
    case State::Idle:
        if (c.new_enemy) {
            return State::Combat;
        }
        if (c.hurt || c.heard) {
            c.turn_yaw = yaw_to(e->position(), c.hurt ? c.known : c.heard_from);
            return State::Alert;
        }
        return std::nullopt;
    case State::Combat:
        if (c.enemy && !player.dead() && !c.lost) {
            return std::nullopt;
        }
        return State::Alert;
    case State::Alert:
        if (c.new_enemy || (c.sees && c.enemy)) {
            return State::Combat;
        }
        if (c.heard) {
            c.turn_yaw = yaw_to(e->position(), c.heard_from);
        }
        return timed_out ? std::optional(State::Idle) : std::nullopt;
    }
    return std::nullopt;
}

bool TzimisceHeadClaw::interrupted(sim::World& world, const sim::Player& player, sim::EntityId id,
                                   Creature& c, float time) {
    // The schedules' interrupts; every one of them also by COND_SHOULD_CHARGE
    // (BuildScheduleTestBits, 0x103c16f0).
    if (c.should_charge && c.sched != Sched::None) {
        return true;
    }
    const bool dead = player.dead();
    const bool occluded = c.enemy && !c.sees;
    const auto melee = [&] { return can_melee(world, id, c, player); };
    const auto range = [&] { return can_range(world, id, c, time); };
    const auto interrupt_time = [&] {
        if (c.interrupt_at >= 0 && time >= c.interrupt_at) {
            c.interrupt_time = true;
        }
        return c.interrupt_time;
    };
    switch (c.sched) {
    case Sched::None:
        return true;
    case Sched::IdleStand:
    case Sched::AlertFace:
        return c.new_enemy || c.hurt || c.squad_sees || (c.sched == Sched::IdleStand && c.heard);
    case Sched::Charge:
        return dead || too_far_for_melee(world, id, c);
    case Sched::MeleeAdvance:
        return c.hurt_heavy || c.new_enemy || c.lost || too_far_for_melee(world, id, c) || melee() ||
               interrupt_time();
    case Sched::MeleeAttack1:
        return dead || c.hurt || c.lost || too_far_for_melee(world, id, c);
    case Sched::Swing:
        return false;
    case Sched::StandStill:
        return c.hurt_heavy || c.new_enemy || c.lost || melee() || too_close_to_attack(world, id, c) ||
               too_far_to_attack(world, id, c) || too_far_for_melee(world, id, c);
    case Sched::SwitchToRanged:
    case Sched::SwitchToMelee:
    case Sched::WaitForMeleeAdvance:
        return dead || c.lost;
    case Sched::AdvanceForMelee:
        return c.new_enemy || dead || c.lost || interrupt_time() || melee();
    case Sched::WaitForMelee:
    case Sched::Cheer:
        return c.new_enemy || dead || c.lost;
    case Sched::RangeAttack:
        return dead;
    case Sched::ChaseEnemy:
        return c.new_enemy || dead || unreachable(c, player) || occluded || range() || melee() ||
               too_close_to_attack(world, id, c) || c.lost;
    case Sched::ChaseLkp:
        // (COND_SQUAD_SEE_ENEMY too: its squad seeing them, it runs at them.)
        return c.sees || c.squad_sees || dead || unreachable(c, player) || range() || melee() || c.lost;
    case Sched::ChaseSquad:
        return c.new_enemy || c.sees || dead || unreachable(c, player) || range() || melee() ||
               too_close_to_attack(world, id, c) || c.lost;
    case Sched::ChaseFailed:
        return c.new_enemy || dead || range() || melee() || c.lost;
    case Sched::BackAway:
        return c.new_enemy || range() || melee();
    case Sched::RunAway:
        return c.new_enemy;
    case Sched::Standoff:
        return too_close_to_attack(world, id, c) || range() || melee() || dead || c.new_enemy || c.lost;
    case Sched::WaitForOccluded:
    case Sched::WaitLook:
        // COND_SEE_ENEMY, COND_SQUAD_SEE_ENEMY, COND_ENEMY_DEAD,
        // COND_ENEMY_UNREACHABLE, the attacks, COND_LOST_ENEMY (and fear's
        // and doors', which it never has). It is picked only while the
        // player is out of reach, so it starts again each think until that
        // is forgotten.
        return c.sees || c.squad_sees || dead || unreachable(c, player) || range() || melee() || c.lost;
    case Sched::FakeReload:
    case Sched::FakeReload2:
        return c.hurt_heavy;
    }
    return false;
}

TzimisceHeadClaw::Sched TzimisceHeadClaw::select_melee(sim::World& world, const sim::Player& player,
                                                       sim::EntityId id, Creature& c, float time,
                                                       std::mt19937& rng) {
    // SelectScheduleMeleeCombat (0x102b6c30) with the claw out; its head is
    // a ranged weapon it can always use.
    const bool occluded = c.enemy && !c.sees;
    if (c.in_melee) {
        if (must_leave_melee(world, id, c)) {
            leave_melee(id, c);
            return Sched::SwitchToRanged;
        }
    } else if (!enter_melee(world, player, id, c)) {
        return occluded ? Sched::SwitchToRanged : Sched::WaitForMelee;
    }
    if (occluded) {
        leave_melee(id, c);
        return Sched::SwitchToRanged;
    }
    if (can_melee(world, id, c, player)) {
        return Sched::MeleeAttack1;
    }
    // The player above it (over 64 units up) for 3 to 4 s: the head.
    bool above = false;
    const sim::Entity* e = world.entity(id);
    if (e && c.known[2] - e->position()[2] > kAbove) {
        if (c.above_at < 0) {
            c.above_at = time + uniform(rng, 3.0f, 4.0f);
        }
        above = time >= c.above_at;
    } else {
        c.above_at = -1;
    }
    const bool far_for_melee = too_far_for_melee(world, id, c);
    if (far_for_melee || c.interrupt_time || unreachable(c, player) || above) {
        leave_melee(id, c);
        return Sched::SwitchToRanged;
    }
    if (!too_far_to_attack(world, id, c)) {
        return Sched::StandStill; // SCHED_TROIKA_MELEE_IDLE, translated.
    }
    return Sched::MeleeAdvance;
}

TzimisceHeadClaw::Sched TzimisceHeadClaw::select(sim::World& world, const sim::Player& player,
                                                 sim::EntityId id, Creature& c, float time,
                                                 std::mt19937& rng) {
    switch (c.state) {
    case State::Idle:
        return Sched::IdleStand;
    case State::Alert:
        // The base's alert picks (not read): it turns to what it heard or
        // what struck it, then stands.
        return c.sched == Sched::AlertFace && c.done ? Sched::IdleStand : Sched::AlertFace;
    case State::Combat:
        break;
    }
    // SelectSchedule (0x103c1610).
    if (c.should_charge) {
        return Sched::Charge;
    }
    if (c.claw) {
        return select_melee(world, player, id, c, time, rng);
    }
    // The head out: while its slow is on the player, and four times in ten
    // besides (RandomInt(0, 100) < 40), it walks at them, the head kept out.
    if (c.slowed_expire > 0.0f || std::uniform_int_distribution<int>(0, 100)(rng) < 40) {
        return Sched::MeleeAdvance;
    }
    const sim::Entity* e = world.entity(id);
    const float d = e ? distance(e->position(), c.known) : 0.0f;
    const bool place =
        c.in_melee || places().has_room() ||
        std::any_of(places().members().begin(), places().members().end(), [&](sim::EntityId m) {
            return distance_to(world, m, player.feet()) > distance_to(world, id, player.feet());
        });
    const int r = std::uniform_int_distribution<int>(0, 99)(rng);
    const int step_roll = std::uniform_int_distribution<int>(0, 99)(rng);
    // COND_WAITING_ATTACK_TIME: its head's next shot not yet due (the
    // weapon's next attack, 0x10252410); or COND_WEAPON_BLOCKED_BY_FRIEND,
    // which the near choice takes alike.
    const bool waiting = time < c.next_fire || c.blocked;
    const Sched s =
        ranged_choice(c.in_melee, d, c.enemy && !c.sees, unreachable(c, player), r, place,
                      c.fake_reload_count <= 0, waiting, step_roll, c.extended_blocked, c.squad_sees);
    if (s == Sched::FakeReload) {
        c.fake_reload_count = fake_reload_count(world, rng);
    }
    if ((s == Sched::SwitchToMelee || s == Sched::AdvanceForMelee) && !c.in_melee) {
        enter_melee(world, player, id, c);
    }
    return s;
}

void TzimisceHeadClaw::choose(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id,
                              Creature& c, float time, std::mt19937& rng) {
    const Sched s = select(world, player, id, c, time, rng);
    begin(world, actions, player, id, c, s, time, rng);
}

void TzimisceHeadClaw::begin(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id,
                             Creature& c, Sched s, float time, std::mt19937& rng) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    static constexpr const char* kNames[] = {"none",
                                             "stands",
                                             "turns to look",
                                             "charges",
                                             "walks at the player",
                                             "turns to swing",
                                             "swings its claw",
                                             "stands still",
                                             "takes out its head",
                                             "takes out its claw",
                                             "takes out its claw and goes at the player",
                                             "waits for a place in the melee",
                                             "takes out its claw and closes in",
                                             "waits",
                                             "aims its head",
                                             "chases the player",
                                             "goes to where it last saw the player",
                                             "gives up the chase",
                                             "waits for the player to show",
                                             "runs for cover to reload",
                                             "fakes a reload",
                                             "backs away from the player",
                                             "runs away from the player",
                                             "stands off",
                                             "looks about for the player",
                                             "waits for a clear shot",
                                             "runs at the player, seen by its squad"};
    if (s != c.sched) {
        say(world, id, kNames[static_cast<int>(s)]);
    }
    // SetSchedule clears its conditions: COND_SHOULD_CHARGE with them.
    c.should_charge = false;
    c.sched = s;
    c.step = 0;
    c.done = false;
    c.interrupt_time = false;
    c.interrupt_at = -1;
    c.walk = {};
    c.moved_at = time;
    c.moved_from = e->position();
    c.fired = false;
    if (s != Sched::Swing && s != Sched::Charge) {
        c.fighter.stop();
    }
    ensure_moves(*e, c);
    switch (s) {
    case Sched::None:
        return;
    case Sched::IdleStand:
        actions.loop(world, id, "ACT_IDLE", time);
        c.until = time + 5.0f;
        return;
    case Sched::AlertFace:
        actions.loop(world, id, "ACT_IDLE", time);
        return;
    case Sched::Charge:
        // TASK_FACE_ENEMY, TASK_STOP_MOVING, then the way to within 240.
        actions.loop(world, id, "ACT_IDLE", time);
        return;
    case Sched::MeleeAdvance:
        // TASK_SET_SPECIAL_DISTANCE_ACCUM COMBATMOVE, _RND -64: to within
        // 100 less up to 64; TASK_SET_INTERRUPT_TIME 2, _RANDOM 1.
        c.reach = kCombatMove - uniform(rng, 0.0f, 64.0f);
        c.interrupt_at = time + 2.0f + uniform(rng, 0.0f, 1.0f);
        return;
    case Sched::MeleeAttack1:
        actions.loop(world, id, "ACT_IDLE", time);
        return;
    case Sched::Swing:
        if (!swing(world, actions, player, id, c, time, rng)) {
            fail(world, actions, player, id, c, time, rng);
        }
        return;
    case Sched::StandStill:
        // TASK_SET_ACTIVITY ACT_IDLE, TASK_WAIT_FACE_ENEMY 0.5.
        actions.loop(world, id, "ACT_IDLE", time);
        c.until = time + 0.5f;
        return;
    case Sched::SwitchToRanged:
        // TASK_CHOOSE_BEST_RANGED_WEAPON; TASK_WAIT_FINISH 1 to 2 s (the
        // step back after it fails: no ACT_WALKB).
        c.claw = false;
        actions.loop(world, id, "ACT_IDLE", time);
        c.until = time + 1.0f + uniform(rng, 0.0f, 1.0f);
        return;
    case Sched::SwitchToMelee:
        c.claw = true;
        return;
    case Sched::AdvanceForMelee:
        // TASK_SET_INTERRUPT_TIME 2, _RANDOM 1; tolerance 24; the claw.
        c.interrupt_at = time + 2.0f + uniform(rng, 0.0f, 1.0f);
        c.reach = kAdvanceTolerance;
        c.claw = true;
        return;
    case Sched::WaitForMelee:
    case Sched::Cheer:
        // TASK_WAIT_FINISH 1 to 3 s (its circling and its cheer: ACT_IDLE).
        actions.loop(world, id, "ACT_IDLE", time);
        c.until = time + 1.0f + uniform(rng, 0.0f, 2.0f);
        return;
    case Sched::WaitForMeleeAdvance:
        // To within 100 and up to 128 more; the claw.
        c.reach = kCombatMove + uniform(rng, 0.0f, 128.0f);
        c.claw = true;
        return;
    case Sched::RangeAttack:
        // TASK_STOP_MOVING, TASK_FACE_ENEMY.
        actions.loop(world, id, "ACT_IDLE", time);
        return;
    case Sched::ChaseEnemy:
    case Sched::ChaseLkp:
    case Sched::ChaseSquad:
        // (_SQUAD: TASK_SET_TOLERANCE_DISTANCE 24, TASK_GET_PATH_TO_ENEMY,
        // TASK_RUN_PATH; failing, CHASE_ENEMY_FAILED.)
        c.reach = kAdvanceTolerance;
        c.away.reset();
        return;
    case Sched::ChaseFailed:
        // SCHED_TROIKA_CHASE_ENEMY_FAILED: TASK_STOP_MOVING, a wait of 0.2 s,
        // then cover (below).
        actions.loop(world, id, "ACT_IDLE", time);
        c.until = time + 0.2f;
        c.cover.reset();
        return;
    case Sched::BackAway:
        // TASK_STOP_MOVING, TASK_FACE_ENEMY, then TASK_STEP_BACK for 1.5 to
        // 3 s (TASK_WAIT_FINISH_SET, _ADD_RANDOM).
        actions.loop(world, id, "ACT_IDLE", time);
        c.until = 1.5f + uniform(rng, 0.0f, 1.5f); // (Its length, until it starts.)
        c.away.reset();
        return;
    case Sched::RunAway: {
        // TASK_STOP_MOVING, TASK_STORE_ENEMY_POSITION_IN_SAVEPOSITION,
        // TASK_FIND_BACKAWAY_FROM_SAVEPOSITION (FindBackAwayNode, 64 units).
        actions.loop(world, id, "ACT_IDLE", time);
        c.away = graph_ ? graph_->back_away_node(world, id, c.known, kBackAwayNode,
                                                 [](const formats::Vec3&) { return true; })
                        : std::nullopt;
        if (!c.away) {
            fail(world, actions, player, id, c, time, rng);
        }
        return;
    }
    case Sched::Standoff:
        // TASK_STOP_MOVING, ACT_IDLE, TASK_WAIT_FACE_ENEMY 2.
        actions.loop(world, id, "ACT_IDLE", time);
        c.until = time + 2.0f;
        return;
    case Sched::WaitForOccluded:
        // TASK_SET_NPC_FLAG TASKS_FACE_ENEMY, ACT_IDLE, a wait of 3 s and up
        // to 4 more.
        actions.loop(world, id, "ACT_IDLE", time);
        c.until = time + 3.0f + uniform(rng, 0.0f, 4.0f);
        c.away.reset();
        return;
    case Sched::MoveForClearShot:
        // TASK_WAIT_FINISH_SET, _ADD_RANDOM, then TASK_CIRCLE_ENEMY_FULLCYCLE,
        // which its StartTask (0x103c1820) makes TASK_SET_ACTIVITY ACT_IDLE:
        // over at once.
        actions.loop(world, id, "ACT_IDLE", time);
        c.until = time;
        return;
    case Sched::WaitLook:
        // Facing the player: the lookaround (its idle: its model has no
        // ACT_ALERT_FIDGET_AGRO_LOOKAROUND) 3 to 6 s, its idle up to 1 s, a
        // wait of 3; again, with a wait of 2; then _LOOK_DONE's 0.1 s.
        actions.loop(world, id, "ACT_IDLE", time);
        c.until = time + 3.0f + uniform(rng, 0.0f, 3.0f) + uniform(rng, 0.0f, 1.0f) + 3.0f + 3.0f +
                  uniform(rng, 0.0f, 3.0f) + uniform(rng, 0.0f, 1.0f) + 2.0f + 0.1f;
        return;
    case Sched::FakeReload:
        // TASK_STOP_MOVING, TASK_FIND_COVER_FROM_ENEMY: none, the reload
        // where it stands (its fail schedule).
        actions.loop(world, id, "ACT_IDLE", time);
        c.cover = graph_
                      ? graph_->cover_node(world, id, e->position(), player.feet(), player.eye(), kCoverReach)
                      : std::nullopt;
        if (!c.cover) {
            fail(world, actions, player, id, c, time, rng);
        }
        return;
    case Sched::FakeReload2:
        actions.loop(world, id, "ACT_IDLE", time);
        return;
    }
}

void TzimisceHeadClaw::fail(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id,
                            Creature& c, float time, std::mt19937& rng) {
    // Each schedule's TASK_SET_FAIL_SCHEDULE.
    switch (c.sched) {
    case Sched::Charge:
    case Sched::MeleeAdvance:
    case Sched::MeleeAttack1:
    case Sched::Swing:
        begin(world, actions, player, id, c, Sched::StandStill, time, rng);
        return;
    case Sched::AdvanceForMelee:
    case Sched::ChaseEnemy:
    case Sched::ChaseLkp:
    case Sched::ChaseSquad:
        begin(world, actions, player, id, c, Sched::ChaseFailed, time, rng);
        return;
    case Sched::WaitForMeleeAdvance:
    case Sched::WaitForMelee:
        begin(world, actions, player, id, c, Sched::Cheer, time, rng);
        return;
    case Sched::FakeReload:
        begin(world, actions, player, id, c, Sched::FakeReload2, time, rng);
        return;
    case Sched::BackAway:
        begin(world, actions, player, id, c, Sched::RunAway, time, rng);
        return;
    case Sched::RunAway:
    case Sched::ChaseFailed:
        begin(world, actions, player, id, c, Sched::Standoff, time, rng);
        return;
    case Sched::WaitForOccluded:
        begin(world, actions, player, id, c, Sched::WaitLook, time, rng);
        return;
    default:
        // SCHED_TROIKA_IGNORE_FAILURE, and the rest: picked anew.
        c.done = true;
        choose(world, actions, player, id, c, time, rng);
        return;
    }
}

std::optional<bool> TzimisceHeadClaw::walk(sim::World& world, NpcActions& actions, sim::EntityId id,
                                           Creature& c, const formats::Vec3& goal, float reach, float time,
                                           float dt) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    const auto there = npc_walk_to(world, actions, graph(), *e, c.walk, goal, kWalk, reach, time, dt);
    if (there && !*there) {
        // A walk that gets nowhere fails (OpenBL's, as game::Tzimisce's).
        if (distance(e->position(), c.moved_from) > 16.0f) {
            c.moved_from = e->position();
            c.moved_at = time;
        } else if (time - c.moved_at > kStuck) {
            return std::nullopt;
        }
    }
    return there;
}

bool TzimisceHeadClaw::swing(sim::World& world, NpcActions& actions, const sim::Player& player,
                             sim::EntityId id, Creature& c, float time, std::mt19937& rng) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return false;
    }
    const MeleeAttack* attack = pick_attack(world, id, c, *e, player.feet(), rng);
    if (!attack) {
        return false;
    }
    c.walk = {};
    c.fighter.start(*attack, time);
    actions.play(world, id, {attack->label}, time, std::nullopt, false);
    // Its grunt as it swings (StartTask 0x103c1820: Exert, 0x103c24d0): one
    // of Exert_Heavy_1 to 3 on its body channel, volume 1, 75 dB.
    const int n = std::uniform_int_distribution<int>(1, 3)(world.sound_rng());
    world.play_on_channel(id, sim::kBodyChannel,
                          std::string(kSounds) + "Exert_Heavy_" + std::to_string(n) + ".wav", 1.0f, 75);
    say(world, id,
        "attacks from " + std::to_string(static_cast<int>(flat(e->position(), player.feet()))) + " units (" +
            attack->label + ")");
    return true;
}

void TzimisceHeadClaw::strike(sim::World& world, const sim::Player& player, sim::EntityId id, Creature& c,
                              float time, float dt, std::vector<NpcBlow>& blows) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    // The attack's own movement, up to whoever it meets (AutoMovement):
    // the charge runs into the player, not around them.
    const auto v = c.fighter.root_velocity(time, e->yaw());
    if (v[0] != 0.0f || v[1] != 0.0f) {
        npc_step(world, *e, v[0] * dt, v[1] * dt, false);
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

void TzimisceHeadClaw::fire(sim::World& world, const sim::Player& player, sim::EntityId id, Creature& c,
                            float time, std::mt19937& rng) {
    // The head's fire (CWeaponRanged's, 0x102387b0, on its animation's event
    // 3031): its sound (attack_npc, Fire_Sluge.wav) and one bolt
    // (FireBullets, 0x10268900, its projectile) aimed at where it thinks the
    // player is, at their chest (BodyTarget; no lead), off by the spread
    // each way.
    const sim::Entity* e = world.entity(id);
    if (!e || c.fired) {
        return;
    }
    c.fired = true;
    c.next_fire = time + kFireRate;
    --c.fake_reload_count; // (FireBullets, 0x10268919.)
    sim::play_item_sound(world, head_item_, "attack_npc", id);
    const formats::Vec3 at = e->position();
    const formats::Vec3 muzzle{at[0], at[1], at[2] + kMuzzle};
    const formats::Vec3 chest{c.known[0], c.known[1], c.known[2] + 40.0f};
    formats::Vec3 aim{chest[0] - muzzle[0], chest[1] - muzzle[1], chest[2] - muzzle[2]};
    const float len = std::max(std::sqrt(aim[0] * aim[0] + aim[1] * aim[1] + aim[2] * aim[2]), 1e-3f);
    aim = {aim[0] / len, aim[1] / len, aim[2] / len};
    formats::Vec3 right{aim[1], -aim[0], 0};
    const float rl = std::max(std::hypot(right[0], right[1]), 1e-3f);
    right = {right[0] / rl, right[1] / rl, 0};
    const formats::Vec3 up{right[1] * aim[2] - right[2] * aim[1], right[2] * aim[0] - right[0] * aim[2],
                           right[0] * aim[1] - right[1] * aim[0]};
    // Source's spread: two halves of a unit's worth each way, added.
    const float x = uniform(rng, -0.5f, 0.5f) + uniform(rng, -0.5f, 0.5f);
    const float y = uniform(rng, -0.5f, 0.5f) + uniform(rng, -0.5f, 0.5f);
    formats::Vec3 dir{};
    for (int k = 0; k < 3; ++k) {
        dir[k] = aim[k] + x * kBoltSpread * right[k] + y * kBoltSpread * up[k];
    }
    const float dl = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    dir = {dir[0] / dl, dir[1] / dl, dir[2] / dl};
    // Its speed, divided while the player's Celerity slows the shots.
    const float speed = kBoltSpeed / std::max(slow_bullets_, 1.0f);
    bolts_.push_back({++bolt_number_, id, muzzle, dir, speed, kBoltReach});
    (void)player;
    say(world, id, "fires its head");
}

void TzimisceHeadClaw::fly(sim::World& world, sim::Player& player, float time, float dt, std::mt19937& rng,
                           std::vector<NpcBlow>& blows) {
    // Its bolts (CVampireProjectile, PerformCustomPhysics 0x101ee850): on
    // along their lines at their speed. One that meets the player's box
    // before the world strikes them (the player's hitboxes then decide the
    // damage: NpcBlow::shot) and tells its creature (OnProjectileImpact);
    // one that meets the world is gone there.
    const formats::Vec3 feet = player.feet();
    const formats::Vec3 lo{feet[0] + player.mins()[0], feet[1] + player.mins()[1],
                           feet[2] + player.mins()[2]};
    const formats::Vec3 hi{feet[0] + player.maxs()[0], feet[1] + player.maxs()[1],
                           feet[2] + player.maxs()[2]};
    for (auto it = bolts_.begin(); it != bolts_.end();) {
        Bolt& b = *it;
        const float step = std::min(b.speed * dt, b.left);
        const formats::Vec3 to{b.position[0] + b.direction[0] * step, b.position[1] + b.direction[1] * step,
                               b.position[2] + b.direction[2] * step};
        const sim::Trace wall = world.trace(b.position, to, {0, 0, 0}, {0, 0, 0}, kBoltMask, b.attacker);
        const auto t = player.dead() ? std::nullopt : line_box(b.position, b.direction, step, lo, hi);
        // Another character's hull before the world and the player: its
        // Touch stops there too, its damage on them (and OnProjectileImpact
        // slows only the player).
        const sim::Trace body =
            world.trace(b.position, to, {0, 0, 0}, {0, 0, 0}, sim::contents::Monster, b.attacker);
        if (body.fraction < wall.fraction && body.entity >= 0 &&
            body.entity != static_cast<std::int32_t>(player.id()) && (!t || body.fraction * step < *t)) {
            const float on = body.fraction * step + 64.0f;
            blows.push_back(
                {b.attacker, nullptr, nullptr, std::nullopt,
                 std::array<formats::Vec3, 2>{b.position, formats::Vec3{b.position[0] + b.direction[0] * on,
                                                                        b.position[1] + b.direction[1] * on,
                                                                        b.position[2] + b.direction[2] * on}},
                 static_cast<sim::EntityId>(body.entity)});
            say(world, b.attacker, "hits a character in its way");
            it = bolts_.erase(it);
            continue;
        }
        if (t && *t <= wall.fraction * step) {
            // The line on through the player's box, for their hitboxes.
            const float on = step + 64.0f;
            blows.push_back({b.attacker, nullptr, nullptr, std::nullopt,
                             std::array<formats::Vec3, 2>{
                                 b.position, formats::Vec3{b.position[0] + b.direction[0] * on,
                                                           b.position[1] + b.direction[1] * on,
                                                           b.position[2] + b.direction[2] * on}}});
            const sim::EntityId attacker = b.attacker;
            it = bolts_.erase(it);
            impact(world, player, attacker, time, rng);
            continue;
        }
        b.left -= step;
        if (wall.fraction < 1.0f || b.left <= 0) {
            if (wall.fraction < 1.0f && !wall.start_solid) {
                world_hits_.push_back({b.attacker, wall});
            }
            it = bolts_.erase(it);
            continue;
        }
        b.position = to;
        ++it;
    }
}

void TzimisceHeadClaw::impact(sim::World& world, sim::Player& player, sim::EntityId id, float time,
                              std::mt19937& rng) {
    // OnProjectileImpact (0x103c1d80): not slowing the player already, it
    // slows them (BeginSlowEntity: Encumbrance +500, which divides their
    // moves); 5 to 8 s from this hit; its two sounds on the player (on
    // channels 4 and 3, volume 1, 75 dB); and from 240 units off or farther
    // over the ground, the charge.
    const auto it = creatures_.find(id);
    if (it == creatures_.end() || it->second.dead_seen) {
        return;
    }
    Creature& c = it->second;
    if (sim::Character* me = player.character(); me && c.slowed_expire == 0.0f) {
        me->add("Encumbrance", static_cast<int>(kSlow));
        say(world, id, "slows the player");
    }
    c.slowed_expire = time + uniform(rng, 5.0f, 8.0f);
    world.play_on_channel(player.id(), sim::kBodyChannel, std::string(kSounds) + "Sluge_Hit.wav", 1.0f, 75);
    c.affected = world.play_on_channel(player.id(), 3, std::string(kSounds) + "Sluge_Affected.wav", 1.0f, 75);
    if (const sim::Entity* e = world.entity(id); e && flat(e->position(), player.feet()) >= kChargeDistance) {
        c.should_charge = true;
    }
}

void TzimisceHeadClaw::clear_slow(sim::World& world, sim::Player& player, Creature& c, float time,
                                  bool force) {
    // ClearSlow (0x103c2230): at its time (each think), or at its death.
    if (c.slowed_expire <= 0.0f || (!force && time < c.slowed_expire)) {
        return;
    }
    c.slowed_expire = 0.0f;
    if (sim::Character* me = player.character()) {
        me->add("Encumbrance", -static_cast<int>(kSlow));
    }
    if (c.affected != 0) {
        world.stop_sound(c.affected);
        c.affected = 0;
    }
}

void TzimisceHeadClaw::run(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id,
                           Creature& c, float time, float dt, std::mt19937& rng,
                           std::vector<NpcBlow>& blows) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    const formats::Vec3 at = e->position(), feet = player.feet();
    const auto finish = [&] {
        c.done = true;
        choose(world, actions, player, id, c, time, rng);
    };
    const auto face = [&](const formats::Vec3& to) { return npc_turn_to(world, *e, yaw_to(at, to), dt); };
    // A walk to the player: no way there and they are out of its reach
    // (COND_ENEMY_UNREACHABLE) and the task fails. While they are
    // remembered so, TASK_GET_PATH_TO_ENEMY fails at once and the memory is
    // not renewed (0x102a3406).
    const auto approach = [&]() -> std::optional<bool> {
        if (unreachable(c, player)) {
            return std::nullopt;
        }
        const auto there = walk(world, actions, id, c, c.known, c.reach, time, dt);
        if (!there) {
            c.unreachable_at = feet;
            c.unreachable_until = time + kUnreachableTime;
            say(world, id, "finds no way to the player");
        }
        return there;
    };
    // TASK_STEP_BACK without ACT_WALKB (0x102a68df): it turns about and
    // walks (ACT_WALK, its walk) for `lasts` seconds, away from the player.
    // A way that cannot be walked fails (code 21).
    const auto step_back = [&](float lasts) {
        const formats::Vec3 back{at[0] - c.known[0], at[1] - c.known[1], 0.0f};
        const float len = std::hypot(back[0], back[1]);
        if (len < 1e-3f) {
            return false;
        }
        const float go = kStepBackPace * lasts;
        c.away = formats::Vec3{at[0] + back[0] / len * go, at[1] + back[1] / len * go, at[2]};
        if (!NavGraph::clear(world, id, at, *c.away)) {
            return false;
        }
        c.until = time + lasts;
        c.walk = {};
        c.moved_at = time;
        c.moved_from = at;
        return true;
    };
    switch (c.sched) {
    case Sched::None:
        finish();
        return;
    case Sched::IdleStand:
    case Sched::StandStill:
    case Sched::WaitForMelee:
    case Sched::Cheer:
    case Sched::Standoff:
    case Sched::WaitLook:
    case Sched::MoveForClearShot:
    case Sched::SwitchToRanged:
        if (c.enemy && c.sched != Sched::IdleStand) {
            face(c.known);
        }
        if (time >= c.until) {
            finish();
        }
        return;
    case Sched::AlertFace:
        if (npc_turn_to(world, *e, c.turn_yaw, dt)) {
            finish();
        }
        return;
    case Sched::SwitchToMelee:
        finish();
        return;
    case Sched::Charge: {
        if (c.step == 0) {
            if (face(c.known)) {
                c.step = 1;
            }
            return;
        }
        if (c.step == 1) {
            // To within 240 of the player (its run, its walk).
            c.reach = kChargeDistance;
            const auto there = approach();
            if (!there) {
                fail(world, actions, player, id, c, time, rng);
                return;
            }
            if (!*there) {
                return;
            }
            // TASK_PLAY_SEQUENCE ACT_TZHC_CHARGE: its own movement carries it,
            // and its blow strikes with the weapon out, the head.
            const MeleeAttack* charge = c.moves.find(kCharge);
            if (!charge) {
                fail(world, actions, player, id, c, time, rng);
                return;
            }
            c.walk = {};
            c.fighter.start(*charge, time);
            actions.play(world, id, {charge->label}, time, std::nullopt, false);
            say(world, id, "charges from " + std::to_string(static_cast<int>(flat(at, feet))) + " units");
            c.step = 2;
            return;
        }
        strike(world, player, id, c, time, dt, blows);
        if (!c.fighter.current()) {
            // TASK_CHOOSE_BEST_MELEE_WEAPON: the claw.
            c.claw = true;
            finish();
        }
        return;
    }
    case Sched::MeleeAdvance:
    case Sched::AdvanceForMelee:
    case Sched::WaitForMeleeAdvance:
    case Sched::ChaseEnemy:
    case Sched::ChaseSquad: {
        const auto there = approach();
        if (!there) {
            fail(world, actions, player, id, c, time, rng);
        } else if (*there) {
            actions.loop(world, id, "ACT_IDLE", time);
            finish();
        }
        return;
    }
    case Sched::ChaseLkp: {
        // To where it last saw the player (TASK_GET_PATH_TO_ENEMY_LKP). No
        // way there, nor on, and the player is out of its reach
        // (RememberUnreachable, 0x1028449f and 0x102a3f25).
        if (c.step == 0) {
            if (unreachable(c, player)) {
                fail(world, actions, player, id, c, time, rng); // (0x1028435a, as the path to them.)
                return;
            }
            const auto there = walk(world, actions, id, c, c.known, c.reach, time, dt);
            if (!there) {
                c.unreachable_at = feet;
                c.unreachable_until = time + kUnreachableTime;
                say(world, id, "finds no way to where it saw the player");
                fail(world, actions, player, id, c, time, rng);
            } else if (*there) {
                // TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP_RND 2.5: on where the
                // player was going, 1.25 to 2.5 s at their speed then.
                c.away = graph_ ? graph_->directed_point(world, id, c.known, c.known_velocity,
                                                         uniform(rng, 1.25f, 2.5f))
                                : std::nullopt;
                if (!c.away) {
                    c.unreachable_at = feet;
                    c.unreachable_until = time + kUnreachableTime;
                    say(world, id, "finds no way on");
                    fail(world, actions, player, id, c, time, rng);
                    return;
                }
                c.walk = {};
                c.moved_at = time;
                c.moved_from = at;
                c.step = 1;
            }
            return;
        }
        if (c.step == 1) {
            // TASK_WALK_PATH_HUNT: ACT_HUNT_WALK, which its model lacks, so
            // its walk.
            const auto there = walk(world, actions, id, c, *c.away, c.reach, time, dt);
            if (!there) {
                fail(world, actions, player, id, c, time, rng);
            } else if (*there) {
                // Then the lookaround (its idle: its model has no
                // ACT_ALERT_FIDGET_AGRO_LOOKAROUND) 3 to 6 s, its idle up to
                // 1 s more, and a wait of 10 to 30 s.
                actions.loop(world, id, "ACT_IDLE", time);
                c.until = time + 3.0f + uniform(rng, 0.0f, 3.0f) + uniform(rng, 0.0f, 1.0f) + 10.0f +
                          uniform(rng, 0.0f, 20.0f);
                c.step = 2;
            }
            return;
        }
        if (time >= c.until) {
            finish();
        }
        return;
    }
    case Sched::ChaseFailed: {
        // After its 0.2 s: TASK_FIND_COVER_FROM_ENEMY (none: the standoff),
        // TASK_RUN_PATH (its walk), TASK_FACE_ENEMY, ACT_IDLE, a wait of 1 s.
        if (c.step == 0) {
            if (time < c.until) {
                return;
            }
            c.cover =
                graph_ ? graph_->cover_node(world, id, at, feet, player.eye(), kCoverReach) : std::nullopt;
            if (!c.cover) {
                fail(world, actions, player, id, c, time, rng);
                return;
            }
            c.walk = {};
            c.moved_at = time;
            c.moved_from = at;
            c.step = 1;
        }
        if (c.step == 1) {
            const auto there = walk(world, actions, id, c, *c.cover, kAdvanceTolerance, time, dt);
            if (!there) {
                fail(world, actions, player, id, c, time, rng);
            } else if (*there) {
                actions.loop(world, id, "ACT_IDLE", time);
                c.step = 2;
            }
            return;
        }
        if (c.step == 2) {
            if (face(c.known)) {
                c.until = time + 1.0f;
                c.step = 3;
            }
            return;
        }
        if (time >= c.until) {
            finish();
        }
        return;
    }
    case Sched::WaitForOccluded: {
        // Facing the player throughout (TASKS_FACE_ENEMY) but in its step
        // back: the wait; the lookaround (its idle) 1 to 4 s; its idle up to
        // 1 s; the step back, 0.5 to 1 s (TASK_WAIT_FINISH_SET,
        // _ADD_RANDOM); a wait of up to 4 s; then
        // SCHED_TROIKA_WAIT_FOR_OCCLUDED_ENEMY_LOOK (TASK_SET_SCHEDULE),
        // which a step back that fails goes to as well.
        if (c.step != 3) {
            face(c.known);
            if (time < c.until) {
                return;
            }
        }
        if (c.step == 0) {
            c.until = time + 1.0f + uniform(rng, 0.0f, 3.0f);
            c.step = 1;
        } else if (c.step == 1) {
            c.until = time + uniform(rng, 0.0f, 1.0f);
            c.step = 2;
        } else if (c.step == 2) {
            if (!step_back(0.5f + uniform(rng, 0.0f, 0.5f))) {
                fail(world, actions, player, id, c, time, rng);
                return;
            }
            c.step = 3;
        } else if (c.step == 3) {
            const auto there = walk(world, actions, id, c, *c.away, kAdvanceTolerance, time, dt);
            if (!there) {
                fail(world, actions, player, id, c, time, rng);
            } else if (*there || time >= c.until) {
                actions.loop(world, id, "ACT_IDLE", time);
                c.until = time + uniform(rng, 0.0f, 4.0f);
                c.step = 4;
            }
        } else {
            begin(world, actions, player, id, c, Sched::WaitLook, time, rng);
        }
        return;
    }
    case Sched::BackAway: {
        if (c.step == 0) {
            if (!face(c.known)) {
                return;
            }
            if (!step_back(c.until)) {
                fail(world, actions, player, id, c, time, rng);
                return;
            }
            c.step = 1;
            return;
        }
        const auto there = walk(world, actions, id, c, *c.away, kAdvanceTolerance, time, dt);
        if (!there) {
            fail(world, actions, player, id, c, time, rng);
        } else if (*there || time >= c.until) {
            actions.loop(world, id, "ACT_IDLE", time);
            finish();
        }
        return;
    }
    case Sched::RunAway: {
        // TASK_RUN_PATH (its walk) to the node, TASK_WAIT_FOR_MOVEMENT.
        if (!c.away) {
            finish();
            return;
        }
        const auto there = walk(world, actions, id, c, *c.away, kAdvanceTolerance, time, dt);
        if (!there) {
            fail(world, actions, player, id, c, time, rng);
        } else if (*there) {
            actions.loop(world, id, "ACT_IDLE", time);
            finish();
        }
        return;
    }
    case Sched::MeleeAttack1:
        // TASK_FACE_ENEMY, TASK_STOP_MOVING, then the swing.
        if (face(c.known)) {
            begin(world, actions, player, id, c, Sched::Swing, time, rng);
        }
        return;
    case Sched::Swing:
        if (c.sees) {
            face(feet);
        }
        strike(world, player, id, c, time, dt, blows);
        if (!c.fighter.current()) {
            finish();
        }
        return;
    case Sched::RangeAttack: {
        if (c.step == 0) {
            // TASK_FACE_ENEMY, then TASK_RANGE_ATTACK1: ACT_RANGE_ATTACK1
            // (HeadHandFullAttack), its event 3031 the shot.
            if (!face(c.known)) {
                return;
            }
            const auto info = actions.sequence(world, id, "ACT_RANGE_ATTACK1");
            if (!info || !actions.play(world, id, {"ACT_RANGE_ATTACK1"}, time, std::nullopt, false)) {
                fail(world, actions, player, id, c, time, rng);
                return;
            }
            c.until = time + info->duration;
            c.step = 1;
            return;
        }
        if (c.step == 1) {
            // Turned to where it thinks the player is as it shoots.
            face(c.known);
            if (time < c.until) {
                return;
            }
            // TASK_WAIT_FINISH_SET 0, _ADD_RANDOM 1; then
            // TASK_WAIT_ATTACK_TIME1: until its next shot may be, and the
            // NPC's pause besides: U(0.5, 0.75) less its rate of 0.25,
            // times the root of the distance over 120 (0x102c5730).
            actions.loop(world, id, "ACT_IDLE", time);
            const float d = distance(at, c.known);
            const float pause = (uniform(rng, 2.0f * kFireRate, 3.0f * kFireRate) - kFireRate) *
                                std::sqrt(std::max(d, 0.0f) / 120.0f);
            c.until = std::max(time + uniform(rng, 0.0f, 1.0f), c.next_fire + pause);
            c.step = 2;
            return;
        }
        face(c.known);
        if (time >= c.until) {
            finish();
        }
        return;
    }
    case Sched::FakeReload: {
        // TASK_RUN_PATH to the cover (its walk: it has no run), then
        // TASK_REMEMBER INCOVER and the reload.
        const auto there = c.cover ? walk(world, actions, id, c, *c.cover, kAdvanceTolerance, time, dt)
                                   : std::optional<bool>{};
        if (!there) {
            fail(world, actions, player, id, c, time, rng);
        } else if (*there) {
            begin(world, actions, player, id, c, Sched::FakeReload2, time, rng);
        }
        return;
    }
    case Sched::FakeReload2:
        // TASK_FACE_ENEMY, then TASK_PLAY_SEQUENCE ACT_RELOAD_FAST: its
        // model has none, so it is over at once (*inferred*: how the
        // original's task ends without the sequence was not read).
        if (c.step == 0) {
            if (face(c.known)) {
                const auto info = actions.sequence(world, id, "ACT_RELOAD_FAST");
                if (!info || !actions.play(world, id, {"ACT_RELOAD_FAST"}, time, std::nullopt, false)) {
                    finish();
                    return;
                }
                c.until = time + info->duration;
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

void TzimisceHeadClaw::event(sim::World& world, sim::EntityId id, Creature& c, std::int32_t number,
                             const sim::Player& player, float time, std::mt19937& rng) {
    // Its weapon's events (the base's HandleAnimEvent to the active
    // weapon's, 3030 to 3044: the head's fire).
    if (number >= 3030 && number <= 3044 && !c.claw && c.sched == Sched::RangeAttack) {
        fire(world, player, id, c, time, rng);
    }
}

void TzimisceHeadClaw::die(sim::World& world, sim::Player& player, sim::EntityId id, Creature& c,
                           float time) {
    // Event_Killed (0x103c1d50): its slow ends with it; then the base's death.
    clear_slow(world, player, c, time, true);
    leave_melee(id, c);
    c.dead_seen = true;
    c.sched = Sched::None;
    c.fighter.stop();
    c.walk = {};
    say(world, id, "dies");
}

std::vector<NpcBlow> TzimisceHeadClaw::update(sim::World& world, NpcActions& actions, sim::Player& player,
                                              float time, float dt, std::mt19937& rng,
                                              const std::function<bool(sim::EntityId)>& taken) {
    std::vector<NpcBlow> blows;
    if (std::exchange(fresh_, false)) {
        // OpenBL's: a new map or a loaded game starts unslowed (the
        // creatures' slow is not carried over nor saved with them).
        if (sim::Character* me = player.character(); me && me->current("Encumbrance") > 0) {
            me->set("Encumbrance", 0);
        }
    }
    const sim::Rules* rules = world.rules();
    for (; counted_ < world.entity_count(); ++counted_) {
        const auto id = static_cast<sim::EntityId>(counted_);
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed() || !sim::tzimisce_headclaw_class(e->classname())) {
            continue;
        }
        Creature c;
        if (const auto* npc = dynamic_cast<const sim::Npc*>(e)) {
            c.hits = npc->hits();
        }
        if (const sim::Character* ch = world.character(id)) {
            c.health_seen = static_cast<float>(ch->current("Health"));
            c.dead_seen = sim::dead(*ch);
        }
        actions.watch_events(id);
        c.fake_reload_count = fake_reload_count(world, rng); // (NPCInit, 0x1029a556.)
        if (!head_ && rules) {
            const auto kit = kit_items(*rules);
            claw_item_ = kit.first;
            head_item_ = kit.second;
            claw_ = item_weapon(*rules, claw_item_);
            head_ = item_weapon(*rules, head_item_);
        }
        creatures_.emplace(id, std::move(c));
    }
    for (const NpcActions::ModelEvent& ev :
         actions.take_model_events([this](sim::EntityId id) { return creatures_.contains(id); })) {
        if (const auto it = creatures_.find(ev.npc); it != creatures_.end() && !it->second.dead_seen) {
            event(world, ev.npc, it->second, ev.id, player, time, rng);
        }
    }
    fly(world, player, time, dt, rng, blows);
    for (auto it = creatures_.begin(); it != creatures_.end();) {
        const sim::EntityId id = it->first;
        Creature& c = it->second;
        sim::Entity* e = world.entity(id);
        if (!e || e->removed()) {
            // (Its slow stays: its removal does not end it, as read; OpenBL
            // ends it, there being nothing left to.)
            clear_slow(world, player, c, time, true);
            places().remove(id);
            it = creatures_.erase(it);
            continue;
        }
        ++it;
        const sim::Character* ch = world.character(id);
        if (!ch || c.dead_seen) {
            continue;
        }
        if (sim::dead(*ch)) {
            die(world, player, id, c, time);
            continue;
        }
        // NPCThink (0x103c1d20): its slow ends at its time.
        clear_slow(world, player, c, time, false);
        if (e->hidden() || e->think_disabled()) {
            continue;
        }
        if (taken && taken(id)) {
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
        if (c.knocked) {
            // A knockback playing: its own doings wait for it to end.
            if (actions.reacting(id)) {
                continue;
            }
            c.knocked = false;
            c.next_think = 0;
        }
        if (time >= c.next_think) {
            c.next_think = time + kThink;
            gather(world, player, id, c, time);
            world.perception().set_fighting(id, c.state == State::Combat);
            if (const auto state = ideal_state(world, player, id, c, time); state && *state != c.state) {
                c.state = *state;
                if (c.state != State::Combat) {
                    leave_melee(id, c);
                }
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
