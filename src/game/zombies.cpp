#include "openbl/game/zombies.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/zombie.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace openbl::game {

namespace {

constexpr float kDegrees = 57.29577951308232f;

int ai_type(const sim::Entity& e) {
    return std::atoi(std::string(e.value("ZombieAIType")).c_str());
}

bool fears(int type) {
    return type == static_cast<int>(sim::ZombieAi::FearPlayer) || type == static_cast<int>(sim::ZombieAi::FearFacing);
}

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

} // namespace

void Zombies::reset() {
    counted_ = 0;
    zombies_.clear();
    grabs_.clear();
    ragdolls_.clear();
    log_.clear();
}

void Zombies::say(const sim::Entity& e, std::string_view what) {
    log_.push_back((e.targetname().empty() ? std::string(e.classname()) : std::string(e.targetname())) + " " +
                   std::string(what));
}

void Zombies::provoke(sim::EntityId id) {
    if (const auto it = zombies_.find(id); it != zombies_.end()) {
        it->second.enemy = true;
    }
}

bool Zombies::driving(sim::EntityId id) const {
    const auto it = zombies_.find(id);
    return it != zombies_.end() && !it->second.dead_seen && (it->second.doing != Doing::None || !it->second.crawled);
}

bool Zombies::fighting(sim::EntityId id) const {
    const auto it = zombies_.find(id);
    return it != zombies_.end() && it->second.enemy && !it->second.dead_seen && it->second.crawled;
}

bool Zombies::fighting_anyone() const {
    return std::any_of(zombies_.begin(), zombies_.end(), [](const auto& z) {
        return z.second.enemy && !z.second.dead_seen && z.second.doing != Doing::None && z.second.doing != Doing::Stand &&
               z.second.doing != Doing::Crawl && z.second.doing != Doing::Cower;
    });
}

bool Zombies::buried(sim::EntityId id) const {
    const auto it = zombies_.find(id);
    return it != zombies_.end() && it->second.nodraw;
}

bool Zombies::ragdolls(const sim::Entity& zombie) {
    return zombie.value("should_ragdoll") == "1" && zombie.value("zombie_gib") != "1";
}

void Zombies::die(sim::World& world, NpcActions& actions, sim::EntityId id, Zombie& z, float time) {
    // CNPC_VZombie::CreateCorpse (0x103dfbb0): blown apart if a hit marked
    // it; else a ragdoll with should_ragdoll, or its death played out
    // (SCHED_VZOMBIE_ANIMATED_DEATH: ACT_CAULDRON_DEATH), lying as it ends.
    z.dead_seen = true;
    z.doing = Doing::None;
    z.fighter.stop();
    z.walk = {};
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    if (e->value("zombie_gib") == "1") {
        say(*e, "is blown apart");
        actions.stop(world, id);
        sim::gib_corpse(world, id);
        return;
    }
    if (e->value("should_ragdoll") == "1") {
        ragdolls_.push_back(id);
        return;
    }
    play_death(world, actions, id, z, time);
}

void Zombies::play_death(sim::World& world, NpcActions& actions, sim::EntityId id, Zombie& z, float time) {
    // TASK_VZOMBIE_PERFORM_ANIMATED_DEATH (0x103dfe65, 0x103e01ee):
    // ACT_CAULDRON_DEATH; as it ends, the static corpse.
    z.dead_seen = true;
    z.doing = Doing::None;
    z.fighter.stop();
    z.walk = {};
    const auto info = actions.sequence(world, id, "ACT_CAULDRON_DEATH");
    if (!info || !actions.play(world, id, {"ACT_CAULDRON_DEATH"}, time, 1.0f, false)) {
        ragdolls_.push_back(id); // (No death in the model.)
        return;
    }
    z.death = info->label;
    z.corpse_at = time + info->duration;
}

void Zombies::make_corpse(sim::World& world, sim::EntityId id, Zombie& z, float time) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    const formats::Vec3 at = e->position();
    char origin[96], angles[64];
    std::snprintf(origin, sizeof origin, "%g %g %g", at[0], at[1], at[2]);
    std::snprintf(angles, sizeof angles, "0 %g 0", e->yaw());
    const sim::EntityId corpse = world.create({{"classname", "prop_base"},
                                              {"model", std::string(e->value("model"))},
                                              {"origin", origin},
                                              {"angles", angles},
                                              {"skin", std::to_string(std::max(e->skin(), 0))},
                                              {"corpse_sequence", z.death}});
    world.spawn(corpse);
    e->show(world, false, false); // Not ScriptHidden.
    z.remove_at = time + kCorpseRemove;
}

void Zombies::choose(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Zombie& z,
                     sim::Entity&, int type, float time) {
    // SelectSchedule (0x103df2e0).
    z.walk = {};
    if (fears(type)) {
        // SCHED_VZOMBIE_FEAR_SOMETHING: it cowers where it stands, in the
        // one of three ways it rolled as it was made.
        const std::string cower = z.cower == 1 ? "ACT_COWER" : z.cower == 2 ? "ACT_COWER2" : "ACT_COWER3";
        if (actions.loop(world, id, cower, time)) {
            z.doing = Doing::Cower;
        } else {
            actions.stop(world, id); // (The undead models have none: the task fails.)
            z.doing = Doing::Stand;
        }
        return;
    }
    if (type == static_cast<int>(sim::ZombieAi::AttackPlayer)) {
        z.enemy = true; // The closest player, each think (0x103e0a00).
    }
    if (z.enemy) {
        // ALERT or COMBAT: the melee attack if it sees the player (through
        // walls: FVisible, 0x103e0bc0), else it stands.
        world.perception().set_alert(id, true);
        if (!player.dead() && world.perception().sees_player(world, id, false)) {
            z.doing = Doing::Chase;
            return;
        }
        actions.stop(world, id);
        z.doing = Doing::Stand;
        return;
    }
    if (type == static_cast<int>(sim::ZombieAi::Idle)) {
        actions.stop(world, id); // SCHED_VZOMBIE_IDLE.
        z.doing = Doing::Stand;
        return;
    }
    // Idle with nothing to do: its interesting places, if it has any
    // (game::NpcPlaces), else it stands.
    if (z.doing != Doing::None) {
        actions.stop(world, id);
    }
    z.doing = Doing::None;
}

std::vector<NpcBlow> Zombies::update(sim::World& world, NpcActions& actions, const NavGraph* graph, sim::Player& player,
                                     float time, float dt, std::mt19937& rng,
                                     const std::function<bool(sim::EntityId)>& taken) {
    std::vector<NpcBlow> blows;
    const sim::Rules* rules = world.rules();
    const sim::ZombieGrabRules grab = rules ? rules->zombie_grab : sim::ZombieGrabRules{};
    for (; counted_ < world.entity_count(); ++counted_) {
        const auto id = static_cast<sim::EntityId>(counted_);
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed() || !sim::zombie_class(e->classname())) {
            continue;
        }
        // AttackRandom (4) as a key: one of 1 to 3, as the input and the
        // makers roll it. (The original reads the key raw and never rolls
        // it: OpenBL leaves that out.)
        if (ai_type(*e) == static_cast<int>(sim::ZombieAi::AttackRandom)) {
            world.entity(id)->set_value("ZombieAIType", std::to_string(std::uniform_int_distribution<int>(1, 3)(rng)));
        }
        Zombie z;
        // NPCInit (0x103defc0): no grab this soon after it is made.
        z.grab_ready = time + grab.delay_first;
        z.cower = std::uniform_int_distribution<int>(1, 3)(rng);
        if (const auto* npc = dynamic_cast<const sim::Npc*>(e)) {
            z.hits = npc->hits();
        }
        // A saved game's zombies are out already.
        const sim::Character* c = world.character(id);
        z.crawled = e->value("zombie_out") == "1";
        z.nodraw = !z.crawled;
        z.unhides = e->unhides();
        z.dead_seen = c && sim::dead(*c);
        if (z.dead_seen && !ragdolls(*e) && !e->hidden()) {
            // A loaded game's dead: lying as its death left it.
            actions.play(world, id, {"ACT_CAULDRON_DEATH"}, time - 30.0f, 1.0f, false);
        }
        zombies_.emplace(id, std::move(z));
    }
    if (!weapon_ && rules) {
        if (const auto item = rules->item_defs.find("item_w_zombie_fists");
            item != rules->item_defs.end() && !item->second.activations.empty()) {
            weapon_ = sim::MeleeWeapon::from_activation(item->second.activations[item->second.primary()]);
        }
    }
    const formats::Vec3 target = player.feet();
    const formats::Vec3 lo{target[0] + player.mins()[0], target[1] + player.mins()[1], target[2] + player.mins()[2]};
    const formats::Vec3 hi{target[0] + player.maxs()[0], target[1] + player.maxs()[1], target[2] + player.maxs()[2]};
    for (auto it = zombies_.begin(); it != zombies_.end();) {
        const sim::EntityId id = it->first;
        Zombie& z = it->second;
        sim::Entity* e = world.entity(id);
        if (!e || e->removed()) {
            it = zombies_.erase(it);
            continue;
        }
        ++it;
        sim::Character* c = world.character(id);
        auto* npc = dynamic_cast<sim::Npc*>(e);
        if (!c || !npc) {
            continue;
        }
        // ScriptUnhide shows it, out of the ground or not (CBaseEntity::Unhide
        // clears the EF_NODRAW its NPCInit set).
        if (e->unhides() != z.unhides) {
            z.unhides = e->unhides();
            z.nodraw = false;
        }
        // Its death played out: the static corpse in its place, then it goes
        // (its health set to nothing first: a zombie that never died, struck
        // as it crawled out, dies so without OnDeath).
        if (z.remove_at > 0) {
            if (time >= z.remove_at) {
                c->set("Health", c->current("Max_Health"));
                world.remove(id);
            }
            continue;
        }
        if (z.corpse_at > 0) {
            if (time >= z.corpse_at) {
                make_corpse(world, id, z, time);
            }
            continue;
        }
        if (sim::dead(*c)) {
            if (!z.dead_seen) {
                die(world, actions, id, z, time);
            }
            continue;
        }
        if (e->hidden() || e->think_disabled()) {
            continue; // It does not think: still in the ground if it never has.
        }
        if (taken && taken(id)) {
            // A script or a hold has it, mid-crawl or before it (the
            // original's CanPlaySequence asks nothing of its schedule): not
            // shown unless something unhid it, and still to crawl out after
            // if its crawl had not begun.
            if (z.doing != Doing::None) {
                z.doing = Doing::None;
                z.fighter.stop();
                z.walk = {};
            }
            z.hits = npc->hits();
            continue;
        }
        const int type = ai_type(*e);
        const formats::Vec3 at = e->position();
        // Out of the ground first (SCHED_VZOMBIE_CRAWL_OUT_OF_GROUND:
        // ACT_GETUP_FRONT, one of its sequences by their weights: a man's
        // model has CrawlOut and GetUpFront).
        if (!z.crawled) {
            z.crawled = true;
            e->set_value("zombie_out", "1");
            z.nodraw = false; // TASK_VZOMBIE_CRAWL_OUT_OF_GROUND: Unhide.
            const auto info = actions.weighted(world, id, "ACT_GETUP_FRONT", rng);
            if (info && actions.play(world, id, {info->label}, time, std::nullopt, false)) {
                z.doing = Doing::Crawl;
                z.until = time + info->duration;
                say(*e, "crawls out of the ground");
                continue;
            }
        }
        // Struck (OnTakeDamage, 0x103e06d0): it flinches at every hit; one
        // that cowered attacks the player from now on.
        if (npc->hits() != z.hits) {
            z.hits = npc->hits();
            if (npc->last_attacker() == player.id()) {
                z.enemy = true; // Whatever its type, it turns on the player who struck it.
                // (Where they are, into its squad's memory: docs/scripting/squads.md.)
                world.squads().report_seen(id, player.id(), player.feet(), player.velocity(), world.time());
            }
            if (z.doing == Doing::Crawl) {
                // Struck as it crawls out: no flinch. One that does not
                // ragdoll dies: its death played, OnDeath fired. (The
                // original forces the death schedule on it alive, 0x103e0826,
                // so it lies down a corpse without dying and OnDeath never
                // fires: OpenBL leaves that out.)
                if (e->value("should_ragdoll") != "1") {
                    say(*e, "is struck as it crawls out, and dies");
                    world.hurt_npc(id, static_cast<float>(sim::hit_points(*c)) + 1.0f, 0, npc->last_attacker(), {.certain = true});
                    continue;
                }
            } else {
                if (fears(type)) {
                    e->set_value("ZombieAIType", "1");
                }
                z.fighter.stop();
                z.walk = {};
                const auto info = actions.weighted(world, id, "ACT_BIG_FLINCH", rng);
                if (info && actions.play(world, id, {info->label}, time, std::nullopt, false)) {
                    z.doing = Doing::Flinch;
                    z.until = time + info->duration;
                } else {
                    z.doing = Doing::None;
                }
                continue;
            }
        }
        // Its AI, ten times a second (RunAI, 0x103df850).
        const bool thinks = time >= z.next_think;
        if (thinks) {
            z.next_think = time + kThink;
            const float player_distance = distance(at, target);
            if (type == static_cast<int>(sim::ZombieAi::AttackPlayer) && z.doing != Doing::Crawl &&
                player_distance > e->number("remove_distance", 1024.0f)) {
                // "player too far away, killing self": a death.
                say(*e, "is too far from the player and dies");
                world.hurt_npc(id, static_cast<float>(sim::hit_points(*c)) + 1.0f, 0, sim::kNoEntity, {.certain = true});
                continue;
            }
            // Its groans (0x103e0fa0, 0x103e1080): within Float_Sound_Info's
            // zombie distance (250) of the player, not in a grapple, its last
            // groan's delay (FloatSoundMinDelay, 5 s) over, one check in ten:
            // its voice's "float" (float_1 to float_12).
            if (rules && z.crawled && z.doing != Doing::Crawl && player.grabbed_by() != id &&
                player_distance <= rules->table("Float_Sound_Info", 3, 250.0f) && time >= z.next_groan &&
                std::uniform_int_distribution<int>(0, kGroanChance - 1)(rng) == 0) {
                sim::play_character_sound(world, id, "float");
                z.next_groan = time + static_cast<float>(static_cast<int>(rules->table("Float_Sound_Info", 1, 5.0f)));
            }
            // One that hates the player and sees them takes them for its
            // enemy (the entity's own relationship; AttackPlayer needs none).
            // In a squad, the squad's memory is its own: once a squadmate
            // has seen them, it has them too (docs/scripting/squads.md).
            const sim::Awareness* a = world.perception().awareness(id);
            if (!z.enemy && !fears(type) && std::string_view(e->value("player_reaction")).starts_with("D_HT")) {
                const bool told = !player.dead() && world.squads().recall(id, player.id());
                if (((a && a->sees) || told) && type == static_cast<int>(sim::ZombieAi::None)) {
                    z.enemy = true;
                    if (told && !(a && a->sees)) {
                        say(*e, "learns of the player from its squad");
                    }
                }
            }
            // What it sees of its enemy, its squad knows.
            if (z.enemy && a && a->sees && !player.dead()) {
                world.squads().report_seen(id, player.id(), player.feet(), player.velocity(), world.time());
            }
            // The feed lunge.
            if ((type == 0 || type == 1) && z.enemy && z.crawled &&
                (z.doing == Doing::Chase || z.doing == Doing::Stand || z.doing == Doing::Failed) && !player.dead() &&
                player.grabbed_by() == sim::kNoEntity && player_distance >= grab.lunge_min &&
                player_distance <= grab.lunge_max && time >= z.grab_ready &&
                world.perception().sees_player(world, id, false) &&
                grab.percent > std::uniform_int_distribution<int>(0, 99)(rng)) {
                z.grab_ready = time + grab.delay_between;
                z.doing = Doing::Lunge;
                // TASK_VZOMBIE_FEED_LUNGE_PATH's timeout: LungeTimeMin to
                // LungeTimeMax (3.6 s), as rules.txt means it. (The original
                // reads the lunge's distances there, 98 to 160 seconds: a
                // bug OpenBL leaves out.) Its path's end may come first.
                z.until = time + std::uniform_real_distribution<float>(grab.lunge_time_min,
                                                                       std::max(grab.lunge_time_min, grab.lunge_time_max))(rng);
                z.walk = {};
                say(*e, "lunges to grab the player");
            }
        }
        switch (z.doing) {
        case Doing::Crawl:
        case Doing::Flinch:
        case Doing::Failed:
            if (z.doing == Doing::Failed) {
                npc_turn_to(world, *e, yaw_to(at, target), dt); // TASKS_FACE_ENEMY.
            }
            if (time >= z.until) {
                choose(world, actions, player, id, z, *e, ai_type(*e), time);
            }
            break;
        case Doing::Cower:
            if (!fears(type)) {
                choose(world, actions, player, id, z, *e, type, time);
            } else if (type == static_cast<int>(sim::ZombieAi::FearPlayer)) {
                npc_turn_to(world, *e, yaw_to(at, target), dt); // It keeps the player in front of it.
            }
            break;
        case Doing::None:
        case Doing::Stand:
            if (thinks) {
                choose(world, actions, player, id, z, *e, type, time);
            }
            break;
        case Doing::Chase: {
            // SCHED_VZOMBIE_MELEE_ATTACK: the way to the enemy run (its
            // ACT_RUN, a shamble), then the attack; no way, it waits two to
            // three seconds facing them.
            if (player.dead()) {
                choose(world, actions, player, id, z, *e, type, time);
                break;
            }
            const auto there = npc_walk_to(world, actions, graph, *e, z.walk, target, "ACT_RUN", kReach, time, dt);
            if (!there) {
                actions.stop(world, id);
                z.doing = Doing::Failed;
                z.until = time + kFailedWait + std::uniform_real_distribution<float>(0.0f, kFailedRandom)(rng);
                z.walk = {};
            } else if (*there) {
                // TASK_MELEE_ATTACK1: turned to the enemy, one of its fists'
                // attacks by their weights (ACT_MELEE_ATTACK as the fists
                // have it: Claw1, Claw2, Lunge).
                if (!z.moves_read) {
                    z.moves = MeleeMoves::load(files_, formats::normalize_game_path(e->value("model")), "FISTS");
                    z.moves_read = true;
                }
                const auto& attacks = z.moves.ground();
                int total = 0;
                for (const MeleeAttack& a : attacks) {
                    total += std::max(a.weight, 1);
                }
                const MeleeAttack* attack = nullptr;
                if (total > 0) {
                    int roll = std::uniform_int_distribution<int>(0, total - 1)(rng);
                    for (const MeleeAttack& a : attacks) {
                        roll -= std::max(a.weight, 1);
                        if (roll < 0) {
                            attack = &a;
                            break;
                        }
                    }
                }
                z.walk = {};
                if (!attack) {
                    z.doing = Doing::Failed;
                    z.until = time + kFailedWait;
                    break;
                }
                e->face(world, yaw_to(e->position(), target));
                z.fighter.start(*attack, time);
                actions.play(world, id, {attack->label}, time, std::nullopt, false);
                z.doing = Doing::Attack;
            }
            break;
        }
        case Doing::Attack: {
            // The attack's strikes on the player, and its own motion (the
            // Lunge's steps forward).
            const auto v = z.fighter.root_velocity(time, e->yaw());
            if (v[0] != 0.0f || v[1] != 0.0f) {
                npc_step(world, *e, v[0] * dt, v[1] * dt);
            }
            for (const MeleeStrike& s : z.fighter.update(z.moves, time, e->position(), e->yaw())) {
                if (!z.fighter.struck(s, player.id()) && strike_meets_box(s, lo, hi)) {
                    z.fighter.mark_struck(s, player.id());
                    blows.push_back({id, z.fighter.current(), s.hit});
                }
            }
            if (!z.fighter.current()) {
                choose(world, actions, player, id, z, *e, type, time);
            }
            break;
        }
        case Doing::Lunge: {
            // SCHED_VZOMBIE_FEED_LUNGE: the way to the enemy at its lunge's
            // run (ACT_ZOMBIE_FEED_LUNGE), then the try at the grab.
            const auto there =
                npc_walk_to(world, actions, graph, *e, z.walk, target, "ACT_ZOMBIE_FEED_LUNGE", kLungeReach, time, dt);
            if (!there || *there || time >= z.until || player.dead()) {
                actions.stop(world, id);
                z.walk = {};
                z.doing = Doing::None;
                if (there && *there) {
                    e->face(world, yaw_to(e->position(), target));
                    grabs_.push_back(id); // TASK_VZOMBIE_ATTEMPT_FEED.
                }
                z.next_think = time; // It chooses anew at once.
            }
            break;
        }
        }
    }
    return blows;
}

} // namespace openbl::game
