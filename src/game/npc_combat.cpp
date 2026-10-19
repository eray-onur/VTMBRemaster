#include "openbl/game/npc_combat.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/collision.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr float kTurnRate = 360.0f;  // Degrees a second, turning to face the player.
constexpr float kSight = 512.0f;     // How far a hater sees the player.
constexpr float kStepSize = 18.0f;   // As the player's.
constexpr float kWalkWithin = 160.0f; // Walks, not runs, this much short of reach.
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

bool NpcCombat::armed(sim::World& world, sim::EntityId id) {
    return fighter(world, id) != nullptr;
}

void NpcCombat::provoke(sim::World& world, sim::EntityId id) {
    if (Fighter* f = fighter(world, id)) {
        f->hostile = true;
        f->next_look = -1; // Struck: it knows where the player is.
    }
}

bool NpcCombat::fighting(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    return it != fighters_.end() && it->second.hostile;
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

void NpcCombat::walk(sim::World& world, sim::Entity& e, float dx, float dy) const {
    const formats::Vec3 p = e.position();
    const formats::Vec3 lifted{p[0], p[1], p[2] + 1.0f};
    sim::Trace t = world.trace(lifted, {lifted[0] + dx, lifted[1] + dy, lifted[2]}, sim::kNpcHullMins,
                               sim::kNpcHullMaxs, kMask, e.id());
    if (t.start_solid) {
        return;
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
    // Haters within sight of the player join the fight.
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->hidden() || e->removed() || fighters_.count(id) || unarmed_.count(id) ||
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
        // A hater fights once it sees the player (struck, it fights at once).
        if (f.next_look >= 0) {
            if (time < f.next_look) {
                continue;
            }
            const formats::Vec3 eye{at[0], at[1], at[2] + 64.0f};
            const formats::Vec3 player_eye = player.eye();
            const sim::Trace seen = world.trace(eye, player_eye, {0, 0, 0}, {0, 0, 0},
                                                sim::contents::Solid | sim::contents::Moveable, id);
            if (seen.fraction < 1.0f) {
                f.next_look = time + 0.5f;
                continue;
            }
            f.next_look = -1; // Seen: no more looking.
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
            continue; // Knocked back, blocking, dodging.
        }
        // Turn to face the player.
        const float dx = target[0] - at[0], dy = target[1] - at[1];
        const float distance = std::hypot(dx, dy);
        const float want = std::atan2(dy, dx) * kDegrees;
        const float off = std::remainder(want - e->yaw(), 360.0f);
        const float turn = std::clamp(off, -kTurnRate * dt, kTurnRate * dt);
        if (turn != 0.0f) {
            e->face(world, e->yaw() + turn);
        }
        if (distance > kReach + 8.0f) {
            // At the player, up to reach: running from afar, the weapon's
            // aggressive walk the last stretch.
            std::string move = (distance > kReach + kWalkWithin ? "ACT_RUN_" : "ACT_WALK_") + f.suffix;
            if (!actions.loop(world, id, move, time)) {
                move = distance > kReach + kWalkWithin ? "ACT_RUN" : "ACT_WALK";
                actions.loop(world, id, move, time);
            }
            const float speed = std::max(actions.ground_speed(world, id, move), 20.0f);
            const float step = std::min(speed * dt, distance - kReach);
            // Arriving, it stands ready a moment before its first swing.
            f.next_attack = std::max(f.next_attack, time + std::uniform_real_distribution<float>(0.5f, 1.0f)(rng));
            if (step > 0.0f && std::abs(off) < 90.0f) {
                walk(world, *e, dx / distance * step, dy / distance * step);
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
            // Then a while before the next: footage of the original shows a
            // tire iron swung every 1.5 to 2.8 s.
            f.next_attack = time + a.duration + std::uniform_real_distribution<float>(1.0f, 2.5f)(rng);
        }
    }
    return blows;
}

} // namespace openbl::game
