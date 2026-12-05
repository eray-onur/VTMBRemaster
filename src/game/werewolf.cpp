#include "openbl/game/werewolf.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/werewolf.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr std::int32_t kWorld = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                sim::contents::Moveable | sim::contents::MonsterClip;

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? std::string(e.classname()) : std::string(e.targetname());
}

// The werewolf's zone word: every zone's reports (trigger_werewolf_zone).
std::uint32_t zone_word(const sim::World& world) {
    std::uint32_t word = 0;
    for (const sim::EntityId id : world.find_by_class("trigger_werewolf_zone")) {
        if (const auto* z = dynamic_cast<const sim::WerewolfZone*>(world.entity(id))) {
            word |= z->reports();
        }
    }
    return word;
}

} // namespace

void Werewolf::reset(std::string_view map) {
    reset(NavGraph::load(files_, map, kHull));
}

void Werewolf::reset(std::optional<NavGraph> graph) {
    graph_ = std::move(graph);
    wolves_.clear();
    log_.clear();
}

bool Werewolf::driving(sim::EntityId id) const {
    const auto it = wolves_.find(id);
    return it != wolves_.end() && it->second.doing != Doing::None;
}

bool Werewolf::fighting_anyone() const {
    return std::any_of(wolves_.begin(), wolves_.end(), [](const auto& w) {
        return w.second.doing == Doing::Hunt || w.second.doing == Doing::Attack;
    });
}

sim::EntityId Werewolf::event_hint(sim::EntityId) const {
    return sim::kNoEntity; // (Its hints come with its special moves.)
}

void Werewolf::say(const sim::Entity& e, std::string_view what) {
    log_.push_back(name_of(e) + " " + std::string(what));
}

std::string Werewolf::event_sound(const sim::World& world, sim::EntityId id, std::mt19937& rng) const {
    const auto it = wolves_.find(id);
    if (it == wolves_.end()) {
        return {};
    }
    const std::string& a = it->second.activity;
    const auto pick = [&](std::initializer_list<const char*> names) {
        const auto* list = names.begin();
        const std::size_t n = names.size();
        return std::string("character/monster/werewolf/") +
               list[std::uniform_int_distribution<std::size_t>(0, n - 1)(rng)] + ".wav";
    };
    (void)world;
    // 0x103d8df0: by the activity it plays.
    if (a == "ACT_LEAP" || a == "ACT_ROOF_EGRESS") {
        return pick({"exert_heavy_1", "exert_heavy_2", "exert_heavy_3"});
    }
    if (a == "ACT_LAND" || a == "ACT_PLATFORM_JUMPDOWN" || a == "ACT_PLATFORM_JUMPUP") {
        return pick({"jump_landing_1"});
    }
    if (a == "ACT_ROAR_LONG") {
        return pick({"roar_long_1"});
    }
    if (a == "ACT_ROOF_JUMP_DOWN") {
        return pick({"skylight_smash_1", "skylight_smash_2"});
    }
    if (a == "ACT_PATIO_LEAP") {
        return pick({"patio_leap"});
    }
    if (a == "ACT_FENCE_LEAP") {
        return pick({"fence_leap_1", "fence_leap_2"});
    }
    if (a.find("_QUICK") != std::string::npos && a.find("SQUEEZETHROUGH") != std::string::npos) {
        return pick({"squeezethough_front_quick_1", "squeezethough_front_quick_2"});
    }
    if (a.find("SQUEEZETHROUGH") != std::string::npos) {
        return pick({"squeezethough_front_slow_1", "squeezethough_front_slow_2"});
    }
    if (a.starts_with("ACT_SMASH_DOOR") || a == "ACT_DEATH_INTO" || a == "ACT_DEATH_OUTOF") {
        return pick({"smash_door_1", "smash_door_2"});
    }
    if (a == "ACT_DEATH_FINALE") {
        return pick({"death_finale"});
    }
    if (a == "ACT_SNIFFING") {
        return pick({"air_sniff_1"});
    }
    if (a == "ACT_MELEE_ATTACK" || a == "ACT_STEPBACK" || a == "ACT_DESTROY_STAIRS" || a == "ACT_DEATH_ATTACK" ||
        a == "ACT_MELEE_ATTACK_WEREWOLF") {
        // The Exert_Heavy or the Pain voice, at random.
        return std::uniform_int_distribution<int>(0, 1)(rng) == 0
                   ? pick({"exert_heavy_1", "exert_heavy_2", "exert_heavy_3"})
                   : pick({"pain_1", "pain_2", "pain_3"});
    }
    return {};
}

const MeleeAttack* Werewolf::pick_attack(const sim::World& world, sim::EntityId id, Wolf& w, const sim::Entity& e,
                                         const formats::Vec3& target, std::mt19937& rng) {
    // The troika melee's choice (ChooseMeleeAttackSequence, 0x10347180; as
    // game::NpcCombat makes it): of its attacks, those made from this
    // distance (origin to the victim's middle, over the ground), whose own
    // movement nothing but the victim stops, and whose swing passes through
    // where the victim stands; one by their weights.
    if (!w.moves_read) {
        w.moves = MeleeMoves::load(files_, formats::normalize_game_path(e.value("model")), "WEREWOLF");
        w.moves_read = true;
    }
    const formats::Vec3 at = e.position();
    const float flat = std::hypot(target[0] - at[0], target[1] - at[1]);
    const float dz = target[2] - at[2];
    const float yaw = yaw_to(at, target) / kDegrees;
    const sim::NpcHull hull = sim::npc_hull(e.classname());
    std::vector<const MeleeAttack*> fit;
    int total = 0;
    for (const MeleeAttack& a : w.moves.ground()) {
        if (flat < a.range[0] || flat > a.range[1]) {
            continue;
        }
        const float way = std::min(a.travel, std::max(flat - 29.0f, 0.0f));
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
            if (box[0] < flat + 16.0f && box[3] > flat - 16.0f && box[1] < 16.0f && box[4] > -16.0f &&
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

void Werewolf::begin_finale(sim::World& world, NpcActions& actions, sim::EntityId id, Wolf& w, float time) {
    // TASK_VWEREWOLF_DEATH_FINALE (StartTask 0x103cda62): death_finale, not
    // solid, OnBeginCrushAnimation (the activator its enemy).
    sim::Entity* e = world.entity(id);
    const sim::Player* p = world.player();
    w.fighter.stop();
    w.walk = {};
    w.doing = Doing::Finale;
    w.activity = "ACT_DEATH_FINALE";
    const auto info = actions.sequence(world, id, "ACT_DEATH_FINALE");
    actions.play(world, id, {"ACT_DEATH_FINALE"}, time, std::nullopt, false);
    w.finale_end = time + (info ? info->duration : 6.4f);
    if (e) {
        e->fire_output(world, "OnBeginCrushAnimation", p ? p->id() : sim::kNoEntity);
        say(*e, "dies (death_finale)");
    }
}

std::vector<NpcBlow> Werewolf::update(sim::World& world, NpcActions& actions, sim::Player& player, float time,
                                      float dt, std::mt19937& rng, const std::function<bool(sim::EntityId)>& taken) {
    std::vector<NpcBlow> blows;
    if (!weapon_) {
        if (const sim::Rules* rules = world.rules()) {
            if (const auto item = rules->item_defs.find("item_w_werewolf_attacks");
                item != rules->item_defs.end() && !item->second.activations.empty()) {
                weapon_ = sim::MeleeWeapon::from_activation(item->second.activations.front());
            }
        }
    }
    const formats::Vec3 target = player.feet();
    const formats::Vec3 lo{target[0] + player.mins()[0], target[1] + player.mins()[1], target[2] + player.mins()[2]};
    const formats::Vec3 hi{target[0] + player.maxs()[0], target[1] + player.maxs()[1], target[2] + player.maxs()[2]};
    const std::uint32_t zones = zone_word(world);
    for (const sim::EntityId id : world.find_by_class("npc_VWerewolf")) {
        sim::Entity* e = world.entity(id);
        const sim::Character* c = world.character(id);
        if (!e || e->removed() || !c) {
            wolves_.erase(id);
            continue;
        }
        Wolf& w = wolves_[id];
        // Dead (by damage, or the crush): the finale, then the pose for good.
        if (sim::dead(*c)) {
            if (w.doing != Doing::Finale && w.doing != Doing::Dead) {
                begin_finale(world, actions, id, w, time);
            }
            if (w.doing == Doing::Finale && time >= w.finale_end) {
                // RunTask 0x103ce480: its life over, OnFinishCrushAnimation;
                // then TASK_VWEREWOLF_PLAY_DEAD, the play_dead pose, never done.
                w.doing = Doing::Dead;
                w.activity = "ACT_PLAY_DEAD";
                actions.loop(world, id, "ACT_PLAY_DEAD", time);
                e->fire_output(world, "OnFinishCrushAnimation", player.id());
            }
            continue;
        }
        // Hidden (StartHidden until the cutscene's end unhides it): nothing.
        if (e->hidden() || e->think_disabled() || (taken && taken(id))) {
            if (w.doing == Doing::Hunt || w.doing == Doing::Attack) {
                w.fighter.stop();
                w.walk = {};
            }
            w.doing = Doing::None;
            continue;
        }
        if (w.doing == Doing::None) {
            // TASK_VWEREWOLF_ESTABLISH_ENEMY: the player, always.
            w.doing = Doing::Hunt;
            world.perception().set_alert(id, true);
            say(*e, "hunts the player");
        }
        const formats::Vec3 at = e->position();
        if (w.doing == Doing::Attack) {
            // The attack's strikes, its own motion (the leaps), and it turns
            // to keep facing the player through it (0x102ab2b2).
            npc_turn_to(world, *e, yaw_to(at, target), dt);
            const auto v = w.fighter.root_velocity(time, e->yaw());
            if (v[0] != 0.0f || v[1] != 0.0f) {
                npc_step(world, *e, v[0] * dt, v[1] * dt);
            }
            for (const MeleeStrike& s : w.fighter.update(w.moves, time, e->position(), e->yaw())) {
                if (!w.fighter.struck(s, player.id()) && strike_meets_box(s, lo, hi)) {
                    w.fighter.mark_struck(s, player.id());
                    blows.push_back({id, w.fighter.current(), s.hit});
                }
            }
            if (!w.fighter.current()) {
                w.doing = Doing::Hunt;
                w.next_think = time;
            }
            continue;
        }
        // Hunting: run at the player by its hull's graph; strike once an
        // attack fits (COND_CAN_MELEE_ATTACK), not across the platform's step.
        if (player.dead()) {
            actions.loop(world, id, "ACT_IDLE", time);
            w.activity = "ACT_IDLE";
            continue;
        }
        if (time >= w.next_think) {
            w.next_think = time + kThink;
            const bool on_platform =
                (zones & (sim::werewolf_zone::PlayerOnPlatform | sim::werewolf_zone::WolfOnPlatform)) != 0;
            const bool step = on_platform && std::abs(target[2] - at[2]) > kPlatformStep;
            const formats::Vec3 middle{target[0], target[1], target[2] + (player.mins()[2] + player.maxs()[2]) * 0.5f};
            if (!step) {
                if (const MeleeAttack* attack = pick_attack(world, id, w, *e, middle, rng)) {
                    e->face(world, yaw_to(at, target));
                    w.walk = {};
                    w.fighter.start(*attack, time);
                    actions.play(world, id, {attack->label}, time, std::nullopt, false);
                    w.doing = Doing::Attack;
                    w.activity = "ACT_MELEE_ATTACK_WEREWOLF";
                    say(*e, "strikes (" + attack->label + ")");
                    continue;
                }
            }
        }
        const auto there = npc_walk_to(world, actions, graph(), *e, w.walk, target, "ACT_RUN", kTooClose, time, dt);
        if (!there || *there) {
            // (No way to the player: its unreachable fidget and special
            // moves come with them; it stands for now.)
            if (!there) {
                w.walk = {};
            }
            actions.loop(world, id, "ACT_IDLE", time);
            w.activity = "ACT_IDLE";
            npc_turn_to(world, *e, yaw_to(at, target), dt);
        } else {
            w.activity = "ACT_RUN";
        }
    }
    return blows;
}

} // namespace openbl::game
