#include "openbl/game/npc_combat.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/collision.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace openbl::game {
namespace {

// Where along `dir` (a unit vector) from `from`, within `length`, the
// segment enters the box [lo, hi]; nothing if it misses.
std::optional<float> segment_box(const formats::Vec3& from, const formats::Vec3& dir, float length,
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


constexpr float kDegrees = 57.29577951308232f;
constexpr float kTurnRate = 360.0f;  // Degrees a second, turning to face the player.
constexpr float kSight = 2048.0f;    // How far a hater looks (whether it sees: openbl/sim/perception.hpp).
constexpr float kStepSize = 18.0f;   // As the player's.
constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                               sim::contents::Moveable | sim::contents::MonsterClip | sim::contents::Monster;

std::string upper(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return s;
}

} // namespace

NpcCombat::Fighter* NpcCombat::fighter(sim::World& world, sim::EntityId id) {
    if (const auto it = fighters_.find(id); it != fighters_.end()) {
        return &it->second;
    }
    if (unarmed_.count(id)) {
        return nullptr;
    }
    const sim::Entity* e = world.entity(id);
    const sim::Rules* rules = world.rules();
    unarmed_[id] = true;
    if (!e || !rules || !world.character(id)) {
        return nullptr;
    }
    const auto item = rules->item_defs.find(e->value("additionalequipment"));
    if (item != rules->item_defs.end() && item->second.type.starts_with("weapon_firearm") &&
        !item->second.activations.empty()) {
        // A gun.
        const formats::VdataFields& a = item->second.activations.front();
        const auto number = [&](std::string_view key, float fallback) {
            const std::string_view v = formats::vdata_field(a, key);
            return v.empty() ? fallback : static_cast<float>(std::atof(std::string(v).c_str()));
        };
        unarmed_.erase(id);
        Fighter f;
        f.ranged = true;
        f.weapon = sim::MeleeWeapon::from_activation(a);
        f.suffix = gun_class(item->first, item->second.anim_prefix);
        f.spread = number("SpreadAngle", 5.0f);
        f.range = number("Range", 30.0f) * 40.0f;
        f.attack_rate = number("Attack_Rate", 0.5f);
        f.npc_rate_min = number("NPC_Attack_Rate_Min", 1.0f);
        f.npc_rate_max = number("NPC_Attack_Rate_Max", 2.5f);
        f.npc_rate_range = std::max(number("NPC_Attack_Rate_Base_Range", 120.0f), 1.0f);
        f.fires_projectile = item->second.fires_projectile;
        f.projectile_velocity = item->second.projectile_velocity;
        f.projectile_particles = item->second.projectile_particles;
        return &fighters_.emplace(id, std::move(f)).first->second;
    }
    if (item == rules->item_defs.end() || !sim::melee_item(item->second) || item->second.anim_prefix.empty()) {
        return nullptr;
    }
    // The weapon's activities: its anim_prefix in capitals (TIREIRON), or
    // that plural (fist: FISTS, claw: CLAWS).
    const std::string model = formats::normalize_game_path(e->value("model"));
    for (const std::string& suffix : {upper(item->second.anim_prefix), upper(item->second.anim_prefix) + "S"}) {
        MeleeMoves moves = MeleeMoves::load(files_, model, suffix);
        if (moves.ground().empty()) {
            continue;
        }
        unarmed_.erase(id);
        Fighter f;
        f.moves = std::move(moves);
        f.weapon = sim::MeleeWeapon::from_activation(item->second.activations.front());
        f.suffix = suffix;
        return &fighters_.emplace(id, std::move(f)).first->second;
    }
    return nullptr;
}

void NpcCombat::reset(std::optional<NavGraph> graph) {
    fighters_.clear();
    unarmed_.clear();
    bullets_.clear();
    last_.reset();
    graph_ = std::move(graph);
}

std::string gun_class(std::string_view item, std::string_view anim_prefix) {
    static constexpr std::pair<std::string_view, std::string_view> kClasses[] = {
        {"item_w_thirtyeight", "SMITH"},        {"item_w_sw_m64", "SMITH"},
        {"item_w_glock_17c", "GLOCK"},          {"item_w_colt_anaconda", "ANACONDA"},
        {"item_w_deserteagle", "DESERTEAGLE"},  {"item_w_mac_10", "SUBMACHINEGUN"},
        {"item_w_uzi", "SUBMACHINEGUN"},        {"item_w_ithaca_m_37", "M37"},
        {"item_w_steyr_aug", "STEYR"},          {"item_w_remington_m_700", "REM700"},
        {"item_w_rem_m_700_bach", "REM700"},    {"item_w_crossbow", "CROSSBOW"},
        {"item_w_crossbow_flaming", "CROSSBOW"}, {"item_w_supershotgun", "SUPERSHOTGUN"},
        {"item_w_flamethrower", "FLAMETHROWER"},
    };
    for (const auto& [name, cls] : kClasses) {
        if (formats::iequals(name, item)) {
            return std::string(cls);
        }
    }
    return upper(std::string(anim_prefix));
}

bool NpcCombat::shoots(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    return it != fighters_.end() && it->second.ranged;
}

bool NpcCombat::armed(sim::World& world, sim::EntityId id) {
    return fighter(world, id) != nullptr;
}

void NpcCombat::provoke(sim::World& world, sim::EntityId id) {
    if (Fighter* f = fighter(world, id)) {
        f->hostile = true;
        f->next_look = -1; // Struck: it knows where the player is.
        world.perception().set_alert(id, true); // Fighting, it sees as far as it looks.
    }
}

bool NpcCombat::fighting(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    return it != fighters_.end() && it->second.hostile;
}

bool NpcCombat::fighting_anyone(sim::World& world) const {
    for (const auto& [id, f] : fighters_) {
        const sim::Entity* e = world.entity(id);
        const sim::Character* c = world.character(id);
        if (f.hostile && e && !e->removed() && c && !sim::dead(*c)) {
            return true;
        }
    }
    return false;
}

const sim::MeleeWeapon* NpcCombat::weapon(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    return it == fighters_.end() ? nullptr : &it->second.weapon;
}

void NpcCombat::recoil(sim::World& world, NpcActions& actions, sim::EntityId id, float time) {
    const auto it = fighters_.find(id);
    if (it == fighters_.end() || !it->second.fighter.current()) {
        return;
    }
    Fighter& f = it->second;
    if (const MeleeAttack* r = f.moves.reaction(f.fighter.current()->blocked)) {
        f.fighter.recoil(*r, time);
        actions.play(world, id, {r->label}, time);
    } else {
        f.fighter.stop();
    }
}

void NpcCombat::interrupt(sim::EntityId id) {
    if (const auto it = fighters_.find(id); it != fighters_.end()) {
        it->second.fighter.stop();
    }
}

void npc_step(sim::World& world, sim::Entity& e, float dx, float dy) {
    const formats::Vec3 p = e.position();
    const formats::Vec3 lifted{p[0], p[1], p[2] + 1.0f};
    sim::Trace t = world.trace(lifted, {lifted[0] + dx, lifted[1] + dy, lifted[2]}, sim::kNpcHullMins,
                               sim::kNpcHullMaxs, kMask, e.id());
    if (t.start_solid) {
        return;
    }
    if (t.fraction < 0.5f && (t.contents & sim::contents::Monster)) {
        // Another NPC (or the player) in the way: a step aside, to the
        // left or the right, whichever is clear.
        for (const float turn : {60.0f, -60.0f, 90.0f, -90.0f}) {
            const float c = std::cos(turn / kDegrees), s = std::sin(turn / kDegrees);
            const float ax = c * dx - s * dy, ay = s * dx + c * dy;
            const sim::Trace aside = world.trace(lifted, {lifted[0] + ax, lifted[1] + ay, lifted[2]}, sim::kNpcHullMins,
                                                 sim::kNpcHullMaxs, kMask, e.id());
            if (!aside.start_solid && aside.fraction >= 1.0f) {
                dx = ax;
                dy = ay;
                t = aside;
                break;
            }
        }
    }
    formats::Vec3 to = t.end;
    if (t.fraction < 1.0f) {
        // Up a step and on, if that gets further.
        const sim::Trace up = world.trace(lifted, {lifted[0], lifted[1], lifted[2] + kStepSize}, sim::kNpcHullMins,
                                          sim::kNpcHullMaxs, kMask, e.id());
        const sim::Trace over = world.trace(up.end, {up.end[0] + dx, up.end[1] + dy, up.end[2]}, sim::kNpcHullMins,
                                            sim::kNpcHullMaxs, kMask, e.id());
        if (!over.start_solid && over.fraction > t.fraction) {
            to = over.end;
        } else {
            // Slide along what it hit.
            const float into = dx * t.normal[0] + dy * t.normal[1];
            const float sx = dx - into * t.normal[0], sy = dy - into * t.normal[1];
            const sim::Trace slide = world.trace(t.end, {t.end[0] + sx * (1 - t.fraction), t.end[1] + sy * (1 - t.fraction), t.end[2]},
                                                 sim::kNpcHullMins, sim::kNpcHullMaxs, kMask, e.id());
            if (!slide.start_solid) {
                to = slide.end;
            }
        }
    }
    // Down to the floor (a step down, or off a ledge).
    const sim::Trace down = world.trace(to, {to[0], to[1], to[2] - kStepSize - 1.0f - 8.0f}, sim::kNpcHullMins,
                                        sim::kNpcHullMaxs, kMask, e.id());
    if (!down.start_solid) {
        to = down.end;
    }
    e.place(world, {to[0], to[1], to[2] - 1.0f}, e.yaw());
}

std::vector<NpcBlow> NpcCombat::update(sim::World& world, NpcActions& actions, const sim::Player& player, float time,
                                       std::mt19937& rng) {
    std::vector<NpcBlow> blows;
    const float dt = last_ ? std::clamp(time - *last_, 0.0f, 0.1f) : 0.0f;
    last_ = time;
    const formats::Vec3 target = player.feet();
    const formats::Vec3 box_lo{target[0] - 16, target[1] - 16, target[2]}, box_hi{target[0] + 16, target[1] + 16, target[2] + 72};
    // Bullets in flight: on along their line; one that crosses the player's
    // box before the world hits.
    for (auto it = bullets_.begin(); it != bullets_.end();) {
        Bullet& b = *it;
        const float step = std::min(b.speed * dt, b.left);
        const formats::Vec3 to{b.position[0] + b.direction[0] * step, b.position[1] + b.direction[1] * step,
                               b.position[2] + b.direction[2] * step};
        const sim::Trace wall = world.trace(b.position, to, {0, 0, 0}, {0, 0, 0},
                                            sim::contents::Solid | sim::contents::Moveable, b.attacker);
        const auto t = segment_box(b.position, b.direction, step, box_lo, box_hi);
        if (t && *t <= wall.fraction * step) {
            blows.push_back({b.attacker, nullptr, nullptr});
            it = bullets_.erase(it);
            continue;
        }
        b.left -= step;
        if (wall.fraction < 1.0f || b.left <= 0) {
            it = bullets_.erase(it);
            continue;
        }
        b.position = to;
        ++it;
    }
    // Haters within sight of the player join the fight.
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (const auto it = fighters_.find(id); it != fighters_.end() && it->second.hostile) {
            continue;
        }
        if (!e || e->hidden() || e->removed() || unarmed_.count(id) ||
            !sim::npc_character_class(e->classname()) || !std::string_view(e->value("player_reaction")).starts_with("D_HT")) {
            continue;
        }
        const formats::Vec3 at = e->position();
        if (std::hypot(at[0] - target[0], at[1] - target[1]) > kSight) {
            continue;
        }
        // Armed or not, it is looked at once; armed, it fights once it sees
        // the player.
        if (Fighter* f = fighter(world, id)) {
            f->hostile = true;
        }
    }
    for (auto& [id, f] : fighters_) {
        sim::Entity* e = world.entity(id);
        const sim::Character* c = world.character(id);
        if (!e || e->hidden() || e->removed() || !c || sim::dead(*c)) {
            continue;
        }
        if (!f.hostile) {
            continue;
        }
        const formats::Vec3 at = e->position();
        // A hater fights once it sees the player (struck, it fights at once):
        // as its senses have it (docs/scripting/perception.md), within its
        // sight and view cone, in clear sight, not Obfuscated from it. One
        // that hears the player turns to where the noise was.
        if (f.next_look >= 0) {
            if (time < f.next_look) {
                continue;
            }
            const sim::Awareness* a = world.perception().awareness(id);
            if (!a || !a->sees) {
                if (a && a->heard_player_at >= 0 && world.time() - a->heard_player_at < 0.5 &&
                    !(handled_ && handled_(id))) {
                    const float yaw = std::atan2(a->heard_from[1] - at[1], a->heard_from[0] - at[0]) * 57.29578f;
                    e->set_value("angles", "0 " + std::to_string(yaw) + " 0");
                }
                f.next_look = time + 0.1f;
                continue;
            }
            f.next_look = -1; // Seen: no more looking.
            world.perception().set_alert(id, true);
        }
        // An attack under way: its strikes on the player.
        if (f.fighter.current()) {
            const std::uint32_t number = f.fighter.count();
            for (const MeleeStrike& s : f.fighter.update(f.moves, time, at, e->yaw())) {
                const float dx = s.at[0] - target[0], dy = s.at[1] - target[1];
                if (f.landed != number && dx * dx + dy * dy <= (16.0f + s.radius) * (16.0f + s.radius) &&
                    s.at[2] >= target[2] - s.radius && s.at[2] <= target[2] + 72.0f + s.radius) {
                    f.landed = number;
                    blows.push_back({id, f.fighter.current(), s.hit});
                }
            }
            continue;
        }
        if (actions.reacting(id)) {
            continue; // Knocked back, blocking, dodging, firing.
        }
        const float distance = std::hypot(target[0] - at[0], target[1] - at[1]);
        // A gunman stands where he sees the player within his gun's range;
        // others close in to reach.
        bool shooting = false;
        if (f.ranged && distance <= f.range) {
            const sim::Trace line = world.trace({at[0], at[1], at[2] + 56.0f}, player.eye(), {0, 0, 0}, {0, 0, 0},
                                                sim::contents::Solid | sim::contents::Moveable, id);
            shooting = line.fraction >= 1.0f;
        }
        const float reach = shooting ? distance : kReach;
        // Where it heads: the player, or the next node on its way to them
        // (the way looked for again every second, nodes passed once reached
        // or once the one after is in a straight line).
        formats::Vec3 goal = target;
        if (graph_ && distance > reach + 8.0f && !NavGraph::clear(world, id, at, target)) {
            if (f.path.empty() || time >= f.next_plan) {
                f.path = graph_->path(world, id, at, target);
                f.next_plan = time + 1.0f;
            }
            while (f.path.size() > 1 && (std::hypot(f.path[0][0] - at[0], f.path[0][1] - at[1]) < 16.0f ||
                                         NavGraph::clear(world, id, at, f.path[1]))) {
                f.path.erase(f.path.begin());
            }
            if (!f.path.empty()) {
                goal = f.path.front();
                // A closed door in the way: it opens it.
                const sim::Trace door = world.trace({at[0], at[1], at[2] + 18.0f}, {goal[0], goal[1], goal[2] + 18.0f},
                                                    sim::kNpcHullMins, sim::kNpcHullMaxs, kMask & ~sim::contents::Monster, id);
                if (door.fraction < 1.0f && door.entity >= 0) {
                    if (sim::Entity* d = world.entity(static_cast<sim::EntityId>(door.entity))) {
                        d->open_for(world, id);
                    }
                }
            }
        } else {
            f.path.clear();
        }
        // Turn to face it.
        const float dx = goal[0] - at[0], dy = goal[1] - at[1];
        const float ahead = std::max(std::hypot(dx, dy), 1e-3f);
        const float want = std::atan2(dy, dx) * kDegrees;
        const float off = std::remainder(want - e->yaw(), 360.0f);
        const float turn = std::clamp(off, -kTurnRate * dt, kTurnRate * dt);
        if (turn != 0.0f) {
            e->face(world, e->yaw() + turn);
        }
        if (distance > reach + 8.0f) {
            // Running at the player, up to reach.
            std::string move = "ACT_RUN_" + f.suffix;
            if (!actions.loop(world, id, move, time)) {
                move = "ACT_RUN";
                actions.loop(world, id, move, time);
            }
            const float speed = std::max(actions.ground_speed(world, id, move), 20.0f);
            const float step = std::min(speed * dt, distance - reach);
            // Arriving, it stands ready a moment before its first swing.
            f.next_attack = std::max(f.next_attack, time + std::uniform_real_distribution<float>(0.5f, 1.0f)(rng));
            if (step > 0.0f && std::abs(off) < 90.0f) {
                walk(world, *e, dx / ahead * step, dy / ahead * step);
            }
            continue;
        }
        if (f.ranged) {
            // Aiming (its weapon's idle), then firing every while: the
            // NPC_Attack_Rate's pause at its base range, scaled by distance
            // (down to Attack_Rate up close).
            if (!actions.loop(world, id, "ACT_IDLE_" + f.suffix, time)) {
                actions.loop(world, id, "ACT_IDLE", time);
            }
            if (!f.aiming) {
                f.aiming = true;
                f.next_attack = std::max(f.next_attack, time + std::uniform_real_distribution<float>(0.5f, 1.0f)(rng));
            }
            if (!shooting || time < f.next_attack || std::abs(off) > 10.0f) {
                continue;
            }
            actions.play(world, id, {"ACT_RANGE_ATTACK_" + f.suffix}, time, std::nullopt, false);
            sim::play_item_sound(world, e->value("additionalequipment"), "attack_npc", id);
            const float pause = std::uniform_real_distribution<float>(f.npc_rate_min, f.npc_rate_max)(rng);
            f.next_attack = time + std::max(f.attack_rate, f.attack_rate + (pause - f.attack_rate) * distance / f.npc_rate_range);
            // The shot: at the player's chest, off by up to half the spread.
            const formats::Vec3 muzzle{at[0], at[1], at[2] + 56.0f};
            const formats::Vec3 chest{target[0], target[1], target[2] + 40.0f};
            formats::Vec3 dir{chest[0] - muzzle[0], chest[1] - muzzle[1], chest[2] - muzzle[2]};
            const float len = std::max(std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]), 1e-3f);
            dir = {dir[0] / len, dir[1] / len, dir[2] / len};
            const float cone = f.spread * 0.5f / kDegrees * std::sqrt(std::uniform_real_distribution<float>(0, 1)(rng));
            const float around = std::uniform_real_distribution<float>(0, 6.2831853f)(rng);
            formats::Vec3 side{-dir[1], dir[0], 0};
            const float sl = std::max(std::hypot(side[0], side[1]), 1e-3f);
            side = {side[0] / sl, side[1] / sl, 0};
            const formats::Vec3 up{dir[1] * side[2] - dir[2] * side[1], dir[2] * side[0] - dir[0] * side[2],
                                   dir[0] * side[1] - dir[1] * side[0]};
            const float cc = std::cos(cone), sc = std::sin(cone);
            for (int k = 0; k < 3; ++k) {
                dir[k] = cc * dir[k] + sc * (std::cos(around) * side[k] + std::sin(around) * up[k]);
            }
            // A projectile: it flies, and hits what it meets on the way.
            if (f.fires_projectile || slow_bullets_ > 0) {
                const float divisor = f.fires_projectile ? 1.0f : slow_bullets_;
                bullets_.push_back({++bullet_number_, id, muzzle, dir, f.projectile_velocity / divisor,
                                    std::max(f.range, len * 2 + 64), f.projectile_particles});
                continue;
            }
            // Against the player's box, unless the world is in the way first.
            const auto t0 = segment_box(muzzle, dir, len * 2 + 64, box_lo, box_hi);
            if (!t0) {
                continue; // Missed.
            }
            const formats::Vec3 hit{muzzle[0] + dir[0] * *t0, muzzle[1] + dir[1] * *t0, muzzle[2] + dir[2] * *t0};
            const sim::Trace wall = world.trace(muzzle, hit, {0, 0, 0}, {0, 0, 0},
                                                sim::contents::Solid | sim::contents::Moveable, id);
            if (wall.fraction >= 1.0f) {
                blows.push_back({id, nullptr, nullptr});
            }
            continue;
        }
        if (!actions.loop(world, id, "ACT_READY_" + f.suffix, time)) {
            actions.loop(world, id, "ACT_IDLE", time);
        }
        if (time >= f.next_attack && std::abs(off) < 20.0f) {
            const auto& attacks = f.moves.ground();
            const MeleeAttack& a = attacks[std::uniform_int_distribution<std::size_t>(0, attacks.size() - 1)(rng)];
            f.fighter.start(a, time);
            actions.play(world, id, {a.label}, time, std::nullopt, false); // In place.
            if (!sim::play_item_sound(world, e->value("additionalequipment"), "attack_npc", id)) {
                sim::play_item_sound(world, e->value("additionalequipment"), "swish", id);
            }
            // Then a while before the next: footage of the original shows a
            // tire iron swung every 1.5 to 2.8 s.
            f.next_attack = time + a.duration + std::uniform_real_distribution<float>(1.0f, 2.5f)(rng);
        }
    }
    return blows;
}

} // namespace openbl::game
