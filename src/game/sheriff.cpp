#include "openbl/game/sheriff.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/scene.hpp"
#include "openbl/sim/sheriff.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr std::int32_t kWorld = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                sim::contents::Moveable | sim::contents::MonsterClip;
constexpr std::string_view kSounds = "character/male/sheriff_manbat/";
constexpr std::string_view kFoot = "Bip01 R Foot"; // What he carries hangs from it (0x1038f430).

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

float flat(const formats::Vec3& a, const formats::Vec3& b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

float uniform(std::mt19937& rng, float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); }

int pick(std::mt19937& rng, int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(rng); }

bool alive(sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = world.character(id);
    return e && !e->removed() && !(c && sim::dead(*c));
}

// The damage an NPC has taken (its sheet's Health counts it) and its full health.
float damage_taken(sim::World& world, sim::EntityId id) {
    const sim::Character* c = world.character(id);
    return c ? static_cast<float>(c->current("Health")) : 0.0f;
}

float full_health(sim::World& world, sim::EntityId id) {
    const sim::Character* c = world.character(id);
    return c ? static_cast<float>(c->current("Max_Health")) : 0.0f;
}

} // namespace

// --- The Sheriff ------------------------------------------------------------------

std::optional<std::size_t> Sheriff::teleport_node(const std::vector<Node>& nodes, const formats::Vec3& sheriff,
                                                  const formats::Vec3& last, const formats::Vec3& player,
                                                  float player_yaw) {
    std::optional<std::size_t> best;
    float best_score = 1e9f;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const formats::Vec3& n = nodes[i].at;
        const float d = std::hypot(n[0] - player[0], n[1] - player[1], (n[2] - player[2]) * 100.0f);
        if (d < kNodeClear || distance(n, sheriff) < kNodeClear || distance(n, last) < kNodeClear ||
            distance(n, player) < kNodeClear) {
            continue;
        }
        // The angle between the player's facing and the way from the node to
        // the player: none for a node straight behind them.
        const float a = std::abs(std::remainder(yaw_to(n, player) - player_yaw, 360.0f)) / 180.0f;
        const float score = 0.6f * std::min(d, 1000.0f) / 1000.0f + 0.4f * a;
        if (score < best_score) {
            best_score = score;
            best = i;
        }
    }
    return best;
}

void Sheriff::reset() {
    looked_ = false;
    id_ = sim::kNoEntity;
    teleports_.clear();
    ledges_.clear();
    centre_.reset();
    lower_.reset();
    upper_.reset();
    phase_ = Phase::Normal;
    phase_end_ = 0;
    fresh_ = beaten_ = taunting_ = engaged_ = false;
    walk_ = {};
    moves_ = {};
    fighter_.stop();
    effects_.clear();
    log_.clear();
    blows_.clear();
    disarmed_.clear();
}

bool Sheriff::busy(sim::EntityId id) const { return id == id_ && id_ != sim::kNoEntity && (phase_ != Phase::Normal || beaten_); }

void Sheriff::find(sim::World& world) {
    looked_ = true;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed()) {
            continue;
        }
        if (const auto* npc = dynamic_cast<const sim::Npc*>(e)) {
            if (id_ == sim::kNoEntity && npc->sheriff() && !npc->transform_double()) {
                id_ = id;
                moves_ = MeleeMoves::load(files_, formats::normalize_game_path(e->value("model")), "");
            }
            continue;
        }
        if (!e->classname().starts_with("info_node")) {
            continue;
        }
        // The hints his nodes are found by (0x103b0630, 0x103b1510): 17000,
        // 18002 and 18003 to teleport to, 18003 the ledges, 18001 the centre.
        const int hint = static_cast<int>(e->number("hinttype", -1.0f));
        if (hint == 17000 || hint == 18002 || hint == 18003) {
            teleports_.push_back({e->origin(), e->yaw()});
        }
        if (hint == 18003) {
            ledges_.push_back(e->origin());
            upper_ = e->origin()[2];
        } else if (hint == 18001) {
            centre_ = e->origin();
            lower_ = e->origin()[2];
        }
    }
}

bool Sheriff::teleport(sim::World& world, NpcActions& actions, const sim::Player& player, sim::SheriffState& s,
                       std::string_view why) {
    sim::Entity& e = *world.entity(id_);
    const formats::Vec3 at = e.position();
    const auto node = teleport_node(teleports_, at, s.last_place, player.feet(), player.facing());
    if (!node) {
        return false; // The schedule fails: he goes on as he was.
    }
    // HIDESHERIFF, the boss's TELEPORT_IN, SHOWSHERIFF, in one think: gone
    // from the one place and at the other at once, the emitter at both, the
    // time noted and his health marked.
    effects_.push_back({"sheriff_teleport_emitter", at, 2.0f});
    actions.stop(world, id_);
    e.place(world, teleports_[*node].at, teleports_[*node].yaw);
    effects_.push_back({"sheriff_teleport_emitter", e.position(), 2.0f});
    s.last_place = teleports_[*node].at;
    s.last_teleport = world.time();
    s.mark = damage_taken(world, id_);
    walk_ = {};
    world.touch();
    say("teleports (" + std::string(why) + ")");
    return true;
}

bool Sheriff::begin_leap(sim::World& world, bool down, const formats::Vec3& player) {
    if (!centre_ || ledges_.empty()) {
        return false;
    }
    // SelectLedgeNode: down, the ledge nearest himself, and from it to the
    // centre; up, the centre first, and from it to the ledge nearest the player.
    const formats::Vec3 from = down ? world.entity(id_)->position() : player;
    const auto ledge = std::min_element(ledges_.begin(), ledges_.end(), [&](const auto& a, const auto& b) {
        return distance(a, from) < distance(b, from);
    });
    first_ = down ? *ledge : *centre_;
    second_ = down ? *centre_ : *ledge;
    down_ = down;
    walk_ = {};
    phase_ = Phase::Run;
    say(down ? "runs to a ledge to leap down from" : "runs to the room's centre to leap up from");
    return true;
}

bool Sheriff::select(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                     sim::SheriffState& s, float time) {
    fresh_ = false;
    const formats::Vec3 at = world.entity(id_)->position(), feet = player.feet();
    // SelectSchedule (0x103ae8c0), in its order. The player on the other
    // floor: the leap, or the teleport where it cannot be made.
    if (lower_ && upper_) {
        const bool up = upper_floor(at[2], *lower_, *upper_);
        if (up != upper_floor(feet[2], *lower_, *upper_)) {
            if (begin_leap(world, up, feet)) {
                run_since_ = time;
                return true;
            }
            return teleport(world, actions, player, s, "no leap to the player's floor");
        }
    }
    // A twentieth of his full health lost since he was last shown, and that
    // more than 3 s ago.
    if (const float full = full_health(world, id_);
        full > 0 && (damage_taken(world, id_) - s.mark) / full >= kTeleportDamage &&
        world.time() - s.last_teleport > kTeleportPause) {
        return teleport(world, actions, player, s, "hurt");
    }
    // His base's choice gives the player up as out of reach: the teleport.
    if (combat.out_of_reach(id_, feet, time)) {
        return teleport(world, actions, player, s, "the player is out of his reach");
    }
    return false;
}

bool Sheriff::choose(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                     sim::EntityId id, float time) {
    if (!looked_) {
        find(world);
    }
    if (id != id_ || id_ == sim::kNoEntity || phase_ != Phase::Normal || time < phase_end_ || !alive(world, id)) {
        return false;
    }
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    sim::SheriffState* s = npc ? npc->sheriff() : nullptr;
    if (!s || !s->attacking || s->dead || npc->transform_start() >= 0) {
        return false;
    }
    select(world, actions, combat, player, *s, time);
    return phase_ != Phase::Normal;
}

void Sheriff::update(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, float time,
                     float dt) {
    if (!looked_) {
        find(world);
    }
    auto* npc = id_ != sim::kNoEntity ? dynamic_cast<sim::Npc*>(world.entity(id_)) : nullptr;
    sim::SheriffState* s = npc && !npc->removed() ? npc->sheriff() : nullptr;
    if (!s) {
        phase_ = Phase::Normal;
        engaged_ = false;
        return;
    }
    beaten_ = s->dead;
    engaged_ = s->attacking && !s->dead;
    // His change (SCHED_VSHERIFFMAN_TRANSFORM_TO_BEAST): ACT_SHERIFF_TAUNT
    // while it runs, ACT_IDLE after it.
    if (npc->transform_start() >= 0) {
        if (!std::exchange(taunting_, true)) {
            actions.loop(world, id_, "ACT_SHERIFF_TAUNT", time);
            say("changes shape");
        }
        phase_ = Phase::Normal;
        return;
    }
    if (std::exchange(taunting_, false)) {
        actions.stop(world, id_);
    }
    if (!s->attacking || npc->hidden()) {
        return;
    }
    if (phase_ != Phase::Normal) {
        run(world, actions, combat, player, *s, time, dt);
        return;
    }
    if (s->dead) {
        // KillSheriff (0x103b10f0), at his next choice: the map's relay, and
        // the sword in his hand put away and removed.
        if (!s->relayed) {
            s->relayed = true;
            actions.stop(world, id_);
            npc->set_value("additionalequipment", "");
            disarmed_.push_back(id_);
            say("is beaten");
            for (const sim::EntityId relay : world.find_by_name("logic_zap_player")) {
                world.fire_input(relay, "Trigger", "", id_, id_);
            }
            world.touch();
        }
        return;
    }
    if (actions.reacting(id_) || time < phase_end_) {
        return;
    }
    // He chooses at the end of each of the melee's schedules (choose()).
    // Here: his own moves' ends, and what breaks a schedule of the melee's
    // off: the player gone to the other floor, or out of his reach. (Seen
    // or not: StartAttacking gave him the player as his enemy.)
    const formats::Vec3 at = npc->position(), feet = player.feet();
    const bool floors = lower_ && upper_ && upper_floor(at[2], *lower_, *upper_) != upper_floor(feet[2], *lower_, *upper_);
    if (fresh_ || floors || combat.out_of_reach(id_, feet, time)) {
        select(world, actions, combat, player, *s, time);
    }
}

void Sheriff::run(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, sim::SheriffState& s,
                  float time, float dt) {
    sim::Entity& e = *world.entity(id_);
    const auto done = [&] {
        phase_ = Phase::Normal;
        phase_end_ = time;
        fresh_ = true;
        fighter_.stop();
        actions.stop(world, id_);
    };
    const auto seconds_of = [&](std::string_view activity, float fallback) {
        const auto info = actions.sequence(world, id_, activity);
        return info && info->duration > 0 ? info->duration : fallback;
    };
    // TASK_SET_FAIL_SCHEDULE: a leap that fails becomes a teleport.
    const auto fail = [&](std::string_view why) {
        done();
        teleport(world, actions, player, s, why);
    };
    switch (phase_) {
    case Phase::Run: {
        // TASK_GET_PATH_TO_HINTNODE, TASK_RUN_PATH, TASK_WAIT_FOR_MOVEMENT.
        const auto there = npc_walk_to(world, actions, combat.graph(), e, walk_, first_, "ACT_RUN", kRunReach, time, dt);
        if (!there || time - run_since_ > kRunFor) {
            fail("no way to where he leaps from");
            return;
        }
        if (*there) {
            phase_ = Phase::Turn;
        }
        return;
    }
    case Phase::Turn: {
        // TASK_FACE_HINTNODE, then SetupJump (0x103b1300) and TASK_PRE_JUMP.
        const formats::Vec3 at = e.position();
        if (!npc_turn_to(world, e, yaw_to(at, second_), dt)) {
            return;
        }
        jump_from_ = at;
        apex_ = jump_apex(at[2], second_[2]);
        const float fall = std::max(apex_ - (second_[2] - at[2]), 0.0f);
        jump_seconds_ = std::sqrt(2.0f * apex_ / kGravity) + std::sqrt(2.0f * fall / kGravity);
        actions.play(world, id_, {"ACT_PRE_JUMP"}, time, 1.0f, false);
        phase_ = Phase::PreJump;
        phase_end_ = time + seconds_of("ACT_PRE_JUMP", 0.7f);
        return;
    }
    case Phase::PreJump:
        if (time < phase_end_) {
            return;
        }
        // TASK_JUMP.
        actions.loop(world, id_, "ACT_LEAP", time);
        jump_started_ = time;
        phase_ = Phase::Jump;
        say(down_ ? "leaps down" : "leaps up");
        return;
    case Phase::Jump: {
        const float t = time - jump_started_;
        if (t < jump_seconds_) {
            const float f = t / jump_seconds_;
            const float up = std::sqrt(2.0f * kGravity * apex_) * t - 0.5f * kGravity * t * t;
            e.place(world,
                    {jump_from_[0] + (second_[0] - jump_from_[0]) * f, jump_from_[1] + (second_[1] - jump_from_[1]) * f,
                     jump_from_[2] + up},
                    e.yaw());
            return;
        }
        // TASK_LAND (his StartTask's 0x13b): the blast where he lands, which
        // hurts the player within 300 units, then the landing itself, whose
        // sequence strikes with his sword as any with hit records does.
        e.place(world, second_, e.yaw());
        s.last_place = second_;
        const formats::Vec3 at = e.position(), feet = player.feet();
        effects_.push_back({"sheriff_landblast_emitter", at, 2.0f});
        if (!player.dead() && distance(at, feet) <= kLandRadius) {
            blows_.push_back(boss_blast(world, id_, at, feet, player.facing(), kLandDice));
            say("lands by the player: the blast catches them");
        } else {
            say("lands");
        }
        actions.play(world, id_, {"ACT_LAND"}, time, 1.0f, false);
        struck_ = false;
        if (const auto land = moves_.of_activity("ACT_LAND"); !land.empty()) {
            fighter_.start(*land.front(), time);
        }
        phase_ = Phase::Land;
        phase_end_ = time + seconds_of("ACT_LAND", 1.3f);
        world.touch();
        return;
    }
    case Phase::Land: {
        const Foe foe = Foe::of(player);
        const formats::Vec3 p = foe.feet();
        const formats::Vec3 lo{p[0] + foe.mins()[0], p[1] + foe.mins()[1], p[2] + foe.mins()[2]};
        const formats::Vec3 hi{p[0] + foe.maxs()[0], p[1] + foe.maxs()[1], p[2] + foe.maxs()[2]};
        for (const MeleeStrike& strike : fighter_.update(moves_, time, e.position(), e.yaw())) {
            if (!struck_ && !player.dead() && strike_meets_box(strike, lo, hi)) {
                struck_ = true;
                NpcBlow blow;
                blow.attacker = id_;
                blow.attack = fighter_.current();
                blow.hit = strike.hit;
                blows_.push_back(std::move(blow));
            }
        }
        if (time >= phase_end_) {
            done();
        }
        return;
    }
    case Phase::Normal:
        return;
    }
}

// --- The bat ----------------------------------------------------------------------

formats::Vec3 ManBat::steer(const formats::Vec3& v, const formats::Vec3& at, const formats::Vec3& goal, float speed,
                            float dt) {
    const float d = std::max(distance(at, goal), 1e-3f);
    formats::Vec3 out = v;
    for (int k = 0; k < 3; ++k) {
        const float want = (goal[k] - at[k]) / d * speed;
        // (His fall may change three times as fast.)
        const float most = (k == 2 && want < v[k] ? 3.0f : 1.0f) * kDelta * dt;
        out[k] = v[k] + std::clamp(want - v[k], -most, most);
    }
    return out;
}

void ManBat::reset() {
    looked_ = false;
    fresh_ = true;
    active_ = false;
    scenes_.clear();
    id_ = sim::kNoEntity;
    weapon_.reset();
    moves_ = {};
    fighter_.stop();
    swinging_.clear();
    near_ = struck_ = false;
    sched_ = Sched::None;
    step_ = 0;
    step_end_ = 0;
    velocity_ = {};
    flew_at_ = -1e9f;
    wings_.clear();
    continue_ = false;
    cop_ = missile_ = flung_ = sim::kNoEntity;
    health_seen_ = 0;
    heavy_ = dead_seen_ = false;
    screech_.reset();
    screech_ended_ = false;
    scared_.clear();
    roused_.clear();
    effects_.clear();
    log_.clear();
}

bool ManBat::in_scene(const sim::World& world) const {
    for (const sim::EntityId id : scenes_) {
        const auto* scene = dynamic_cast<const sim::SceneEntity*>(world.entity(id));
        if (scene && !scene->removed() && scene->playing() &&
            std::find(scene->actors().begin(), scene->actors().end(), id_) != scene->actors().end()) {
            return true;
        }
    }
    return false;
}

void ManBat::find(sim::World& world) {
    looked_ = true;
    scenes_.clear();
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        if (dynamic_cast<const sim::SceneEntity*>(world.entity(id))) {
            scenes_.push_back(id);
        }
    }
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(id));
        if (!npc || npc->removed() || !npc->manbat()) {
            continue;
        }
        id_ = id;
        moves_ = MeleeMoves::load(files_, formats::normalize_game_path(npc->value("model")), "");
        if (const sim::Rules* rules = world.rules()) {
            if (const auto def = rules->item_defs.find(std::string(kWeaponItem));
                def != rules->item_defs.end() && !def->second.activations.empty()) {
                weapon_ = sim::MeleeWeapon::from_activation(def->second.activations[def->second.primary()]);
            }
        }
        health_seen_ = damage_taken(world, id);
        return;
    }
}

std::optional<formats::Vec3> ManBat::node(const sim::World& world, const std::string& name,
                                          const formats::Vec3& at) const {
    std::optional<formats::Vec3> best;
    float best_d = kNodeReach;
    for (const sim::EntityId id : world.find_by_name(name)) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed() || !e->classname().starts_with("info_node")) {
            continue;
        }
        if (const float d = distance(e->origin(), at); d <= best_d) {
            best_d = d;
            best = e->origin();
        }
    }
    return best;
}

std::optional<formats::Vec3> ManBat::next_fly_node(const sim::World& world, sim::ManBatState& s,
                                                   const formats::Vec3& at) {
    // TASK_MANBAT_FIND_FLYNODE: "ManBat <n>", n going up, back to 1 where
    // there is no next.
    if (const auto next = node(world, "ManBat " + std::to_string(s.node + 1), at)) {
        ++s.node;
        return next;
    }
    s.node = 1;
    return node(world, "ManBat 1", at);
}

void ManBat::set_flying(sim::World& world, sim::ManBatState& s, bool flying) {
    if (s.flying != flying) {
        s.flying = flying;
        world.touch();
    }
}

void ManBat::scare_minions(sim::World& world, sim::ManBatState& s) {
    // ScareMinions (0x1038fc80): every living ManBat_Minion fears his enemy
    // and is cut off from its squad (0x1026d050). It goes on sensing.
    if (std::exchange(s.minions_scared, true)) {
        return;
    }
    for (const sim::EntityId id : world.find_by_name("ManBat_Minion")) {
        if (auto* npc = dynamic_cast<sim::Npc*>(world.entity(id)); npc && alive(world, id)) {
            npc->set_value("player_reaction", "D_FR 10");
            world.squads().disconnect(id);
            scared_.push_back(id);
        }
    }
    world.touch();
}

void ManBat::rouse_minions(sim::World& world, sim::ManBatState& s) {
    // RouseMinions (0x1038fd40): in their squad again, hating it, and in their fight
    // at once: 0x102ae840 puts each in the combat state and has it choose
    // its schedule anew, whatever it was at (take_roused).
    if (!std::exchange(s.minions_scared, false)) {
        return;
    }
    for (const sim::EntityId id : world.find_by_name("ManBat_Minion")) {
        if (auto* npc = dynamic_cast<sim::Npc*>(world.entity(id)); npc && alive(world, id)) {
            world.squads().reconnect(id);
            npc->set_value("player_reaction", "D_HT 10");
            roused_.push_back(id);
        }
    }
    world.touch();
}

void ManBat::swing(sim::World& world, NpcActions& actions, std::string_view sequence, float time) {
    (void)world;
    (void)actions;
    swinging_ = std::string(sequence);
    if (const MeleeAttack* a = moves_.find(sequence)) {
        fighter_.start(*a, time);
    } else {
        fighter_.stop();
        swinging_.clear();
    }
}

void ManBat::strike(sim::World& world, const sim::Entity& e, const sim::Player& player, float time,
                    std::vector<NpcBlow>& blows) {
    (void)world;
    // MeleeSwingUpdate (0x10346cd0) steps whatever sequence has hit records:
    // his flight's (Fly_Flap and Fly_Glide strike over their whole length)
    // and his claw's. Only near the player is it worth the stepping.
    if (swinging_.empty() || player.dead() || distance(e.position(), player.feet()) > 400.0f) {
        near_ = false;
        return;
    }
    if (!std::exchange(near_, true) || !fighter_.current()) {
        if (const MeleeAttack* a = moves_.find(swinging_)) {
            fighter_.start(*a, time); // A loop's next pass, or the first near them.
        }
    }
    const Foe foe = Foe::of(player);
    const formats::Vec3 p = foe.feet();
    const formats::Vec3 lo{p[0] + foe.mins()[0], p[1] + foe.mins()[1], p[2] + foe.mins()[2]};
    const formats::Vec3 hi{p[0] + foe.maxs()[0], p[1] + foe.maxs()[1], p[2] + foe.maxs()[2]};
    for (const MeleeStrike& s : fighter_.update(moves_, time, e.position(), e.yaw())) {
        if (struck_ || !strike_meets_box(s, lo, hi)) {
            continue;
        }
        struck_ = true; // *OpenBL's:* one blow a pass.
        NpcBlow blow;
        blow.attacker = id_;
        blow.attack = fighter_.current();
        blow.hit = s.hit;
        blows.push_back(std::move(blow));
        say("strikes the player (" + swinging_ + ")");
    }
}

void ManBat::animate(sim::World& world, NpcActions& actions, const sim::Entity& e, float time, float turn) {
    (void)e;
    // (His model's sequences are all named with his own name before.)
    // 0x1038e720: Fly_Flap for 2.3 s and Fly_Glide for 4 in turn, a bank
    // where the way turns more than 30 degrees, the flap while he climbs.
    std::string want;
    if (missile_ != sim::kNoEntity && velocity_[2] >= 30.0f) {
        want = "manbat_Fly_Up_With_Missile";
    } else if (turn > 30.0f) {
        want = "manbat_Bank_Left";
    } else if (turn < -30.0f) {
        want = "manbat_Bank_Right";
    } else {
        if (velocity_[2] >= 30.0f) {
            if (!flapping_) {
                flapping_ = true;
                wings_since_ = time;
            }
        } else if (time - wings_since_ > (flapping_ ? kFlap : kGlide)) {
            flapping_ = !flapping_;
            wings_since_ = time;
        }
        want = flapping_ ? "manbat_Fly_Flap" : "manbat_Fly_Glide";
    }
    if (want != wings_) {
        if (!actions.loop(world, id_, want, time) && want != "manbat_Fly_Flap") {
            want = "manbat_Fly_Flap";
            actions.loop(world, id_, want, time);
        }
        wings_ = want;
        swing(world, actions, want, time);
    }
}

bool ManBat::fly(sim::World& world, NpcActions& actions, sim::Entity& e, const formats::Vec3& goal, float time,
                 float dt, std::mt19937& rng) {
    const formats::Vec3 at = e.position();
    if (time - std::exchange(flew_at_, time) > 0.2f) {
        stood_ = at;
        stood_since_ = time;
    }
    const float speed = speed_to(at, goal);
    if (distance(at, goal) < kArrive * speed) {
        return true;
    }
    const sim::NpcHull hull = sim::npc_hull(e);
    // A hull trace a tenth of a second ahead that meets something sends him
    // straight up instead.
    formats::Vec3 want = goal;
    if (std::hypot(velocity_[0], velocity_[1], velocity_[2]) > 1.0f) {
        const formats::Vec3 ahead{at[0] + velocity_[0] * 0.1f, at[1] + velocity_[1] * 0.1f, at[2] + velocity_[2] * 0.1f};
        if (world.trace(at, ahead, hull.mins, hull.maxs, kWorld, id_, missile_).fraction < 1.0f) {
            want = {at[0], at[1], at[2] + 1000.0f};
        }
    }
    velocity_ = steer(velocity_, at, want, speed, dt);
    formats::Vec3 to{at[0] + velocity_[0] * dt, at[1] + velocity_[1] * dt, at[2] + velocity_[2] * dt};
    if (const sim::Trace t = world.trace(at, to, hull.mins, hull.maxs, kWorld, id_, missile_); t.start_solid) {
        // In something by a hair (where a move ended against a brush
        // entity's face): on, if where he goes is clear of it.
        if (world.trace(to, to, hull.mins, hull.maxs, kWorld, id_, missile_).start_solid) {
            to = at;
        }
    } else if (t.fraction < 1.0f) {
        // MOVETYPE_FLY: stopped by what he meets, his speed into it lost;
        // half a unit off it, so that the next move does not start in it.
        to = {t.end[0] + t.normal[0] * 0.5f, t.end[1] + t.normal[1] * 0.5f, t.end[2] + t.normal[2] * 0.5f};
        const float into = velocity_[0] * t.normal[0] + velocity_[1] * t.normal[1] + velocity_[2] * t.normal[2];
        if (into < 0.0f) {
            for (int k = 0; k < 3; ++k) {
                velocity_[k] -= t.normal[k] * into;
            }
        }
    }
    // He faces his way over the ground.
    const float heading = std::hypot(goal[0] - at[0], goal[1] - at[1]) > 16.0f ? yaw_to(at, goal) : e.yaw();
    const float turn = std::remainder(heading - e.yaw(), 360.0f);
    npc_turn_to(world, e, heading, dt, 180.0f);
    e.place(world, to, e.yaw());
    animate(world, actions, e, time, turn);
    // Where he has not moved for half a second: the emitter at both ends,
    // and he is put at a dive point drawn from the three.
    if (distance(to, stood_) > 8.0f) {
        stood_ = to;
        stood_since_ = time;
    } else if (time - stood_since_ > kStuck) {
        stood_since_ = time;
        if (const auto out = node(world, "ManBat Divepoint " + std::to_string(pick(rng, 1, 3)), to)) {
            effects_.push_back({"sheriff_teleport_emitter", to, 2.0f});
            effects_.push_back({"sheriff_teleport_emitter", *out, 2.0f});
            e.place(world, *out, e.yaw());
            velocity_ = {};
            stood_ = *out;
            char where[96];
            std::snprintf(where, sizeof where, " (at %.0f %.0f %.0f for %.0f %.0f %.0f)", to[0], to[1], to[2], goal[0],
                          goal[1], goal[2]);
            say("is stuck: put at a dive point" + std::string(where));
        }
    }
    return false;
}

void ManBat::screech(sim::World& world, sim::ManBatState& s, sim::Player& player, std::mt19937& rng) {
    // Screech (0x1038e9c0): on the player a shake, a knockback away from
    // him, their moves slowed (BeginSlowEntity, 500 of Encumbrance), their
    // hearing dulled (room effect 16) and the emitters, for 15 to 25 s.
    const sim::Entity* e = world.entity(id_);
    if (!e || player.dead()) {
        return;
    }
    const float seconds = uniform(rng, kScreechMin, kScreechMax);
    if (s.screech_until <= 0.0) {
        if (sim::Character* me = player.character()) {
            me->add("Encumbrance", kScreechSlow);
        }
        player.set_deafened(true);
    }
    s.screech_until = world.time() + seconds;
    screech_ = Screech{id_, e->position(), seconds};
    world.touch();
    say("screeches: the player is deafened and slowed for " + std::to_string(static_cast<int>(seconds)) + " s");
}

void ManBat::end_screech(sim::World& world, sim::ManBatState& s, sim::Player& player) {
    // 0x1038f020: at its time, and at his death.
    if (s.screech_until <= 0.0) {
        return;
    }
    s.screech_until = 0.0;
    if (sim::Character* me = player.character()) {
        me->add("Encumbrance", -std::min(kScreechSlow, std::max(me->current("Encumbrance"), 0)));
    }
    player.set_deafened(false);
    screech_ended_ = true;
    world.touch();
    say("is heard no more: the screech wears off");
}

bool ManBat::grab(sim::World& world, const std::string& model, bool explodes) {
    // GrabMissile (0x1038f2c0): a prop_physics of the model hung from his
    // foot (phys_animlink), gone 20 s on if not thrown; the taxi set to
    // burst with the map's Cab_Explosion.
    const sim::Entity* e = world.entity(id_);
    if (!e) {
        return false;
    }
    const formats::Vec3 at = e->position();
    char origin_text[96], angles_text[96];
    std::snprintf(origin_text, sizeof origin_text, "%g %g %g", at[0], at[1], at[2] - 40.0f);
    std::snprintf(angles_text, sizeof angles_text, "0 %g 0", e->yaw());
    formats::BspEntityPairs pairs{{"classname", "prop_physics"},
                                  {"targetname", "openbl_manbat_missile"},
                                  {"model", model},
                                  {"origin", origin_text},
                                  {"angles", angles_text}};
    if (explodes) {
        pairs.emplace_back("explosion_params", "Cab_Explosion");
    }
    const sim::EntityId prop = world.create(std::move(pairs));
    world.spawn(prop);
    if (!world.physics().has(prop)) {
        world.remove(prop);
        say("finds nothing to carry (" + model + " has no physics)");
        return false;
    }
    missile_ = prop;
    missile_explodes_ = explodes;
    missile_until_ = world.time() + kMissileLife;
    world.physics().ignore_collisions(prop, id_, missile_until_);
    say("takes up " + model);
    return true;
}

void ManBat::hold(sim::World& world, const BonePosition& bone_position) {
    if (missile_ == sim::kNoEntity) {
        return;
    }
    sim::PhysicsProps& physics = world.physics();
    const sim::Entity* prop = world.entity(missile_);
    if (!prop || prop->removed() || !physics.has(missile_)) {
        missile_ = sim::kNoEntity;
        return;
    }
    if (world.time() >= missile_until_) {
        // Its think, 20 s after it was made: it goes.
        physics.unlink(missile_);
        world.remove(missile_);
        missile_ = sim::kNoEntity;
        return;
    }
    // At his foot's bone as it is drawn. *OpenBL's*, no bone to be had:
    // under him.
    std::optional<formats::Vec3> at = bone_position ? bone_position(id_, kFoot) : std::nullopt;
    if (!at) {
        const formats::Vec3 o = world.entity(id_)->position();
        at = formats::Vec3{o[0], o[1], o[2] - 24.0f};
    }
    physics.ignore_collisions(missile_, id_, world.time() + 1.0);
    physics.link(missile_, *at);
}

void ManBat::drop(sim::World& world) {
    // 0x1038f600: what he carries falls.
    if (missile_ == sim::kNoEntity) {
        return;
    }
    sim::PhysicsProps& physics = world.physics();
    physics.unlink(missile_);
    if (physics.has(missile_)) {
        physics.wake(missile_);
        physics.note_pushed(world, missile_, id_);
    }
    missile_ = sim::kNoEntity;
    say("drops what he carries");
}

void ManBat::toss(sim::World& world, const sim::Player& player) {
    // 0x1038f790, as ACT_THROW ends: a ballistic velocity to 48 units over
    // the player's origin: its fall there, and the way across in that time.
    if (missile_ == sim::kNoEntity) {
        return;
    }
    const sim::EntityId prop = std::exchange(missile_, sim::kNoEntity);
    sim::PhysicsProps& physics = world.physics();
    physics.unlink(prop);
    const sim::Entity* e = world.entity(prop);
    if (!e || !physics.has(prop)) {
        return;
    }
    const formats::Vec3 from = e->position(), to = player.feet();
    const float dz = from[2] - (to[2] + kThrowUp);
    formats::Vec3 v{};
    if (dz > 0.0f) {
        const float t = std::sqrt(2.0f * dz / kGravity);
        v = {(to[0] - from[0]) / t, (to[1] - from[1]) / t, 0.0f};
    }
    physics.set_velocity(prop, {v[0], v[1], v[2]}, {0.0f, 0.0f, 0.0f});
    physics.note_pushed(world, prop, id_);
    physics.ignore_collisions(prop, id_, world.time() + 1.0);
    thrown_.start(world, prop, kThrownSpeed);
    flung_ = prop;
    flung_explodes_ = missile_explodes_;
    say("throws it at " + std::to_string(static_cast<int>(std::hypot(v[0], v[1]))) + " units a second");
}

void ManBat::thrown(sim::World& world, const sim::Player& player, std::vector<NpcBlow>& blows) {
    if (flung_ == sim::kNoEntity) {
        return;
    }
    // *OpenBL's:* what he throws hurts the player it strikes
    // (game::ThrownObject, as Zygaena's fish does); the taxi bursts where
    // its flight ends.
    std::vector<Foe> foes;
    if (!player.dead()) {
        foes.push_back(Foe::of(player));
    }
    const int met = thrown_.step(world, foes);
    if (met >= 0) {
        NpcBlow blow;
        blow.attacker = id_;
        blow.blast = ThrownObject::damage();
        blow.knockback = blast_knockback(player.feet(), player.facing(), thrown_.from());
        blows.push_back(std::move(blow));
        say("strikes the player with what he threw");
    }
    if (thrown_.flying()) {
        return;
    }
    const sim::EntityId prop = std::exchange(flung_, sim::kNoEntity);
    if (flung_explodes_ && world.entity(prop) && !world.entity(prop)->removed()) {
        world.fire_input(prop, "Break", "", id_, id_);
    }
}

void ManBat::break_spotlight(sim::World& world, const formats::Vec3& at) {
    // TASK_MANBAT_BREAK_SPOTLIGHT (0x1038d865): the nearest "Spotlight *"
    // takes its skin 2 at once (SetSkinFadeTime 0, FadeToSkin 2) and is
    // locked, and the nearest "Spotlightbeam <n>" of its number is removed.
    sim::EntityId light = sim::kNoEntity;
    float best = 1e9f;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed() || e->targetname().size() < 10 ||
            !formats::iequals(std::string_view(e->targetname()).substr(0, 10), "Spotlight ")) {
            continue;
        }
        if (const float d = distance(e->position(), at); d < best) {
            best = d;
            light = id;
        }
    }
    if (light == sim::kNoEntity) {
        return;
    }
    const std::string name = world.entity(light)->targetname();
    const int number = formats::iequals(name, "Spotlight 1") ? 1 : formats::iequals(name, "Spotlight 2") ? 2 : 0;
    if (number == 0) {
        return;
    }
    world.call_input(light, "SetSkinFadeTime", "0", id_, id_);
    world.call_input(light, "FadeToSkin", "2", id_, id_);
    world.call_input(light, "Lock", "", id_, id_);
    sim::EntityId beam = sim::kNoEntity;
    best = 1e9f;
    const formats::Vec3 from = world.entity(light)->position();
    for (const sim::EntityId id : world.find_by_name("Spotlightbeam " + std::to_string(number))) {
        const sim::Entity* e = world.entity(id);
        if (e && !e->removed() && distance(e->position(), from) < best) {
            best = distance(e->position(), from);
            beam = id;
        }
    }
    if (beam != sim::kNoEntity) {
        world.remove(beam);
    }
    world.touch();
    say("breaks " + name);
}

void ManBat::begin(sim::World& world, NpcActions& actions, sim::ManBatState& s, Sched sched, float time) {
    (void)world;
    (void)actions;
    (void)s;
    sched_ = sched;
    step_ = 0;
    step_end_ = time;
    static constexpr const char* kNames[] = {"",          "takes off",         "flies on",       "swoops",
                                             "goes to screech", "comes in to claw", "goes for a missile",
                                             "goes for a cop",  "is stunned",       "flies his script", "",
                                             ""};
    if (const char* what = kNames[static_cast<int>(sched)]; what[0] != '\0') {
        say(what);
    }
}

void ManBat::select(sim::World& world, NpcActions& actions, sim::ManBatState& s, const sim::Player& player,
                    float time, std::mt19937& rng) {
    // SelectSchedule (0x1038e340). Taking off, and after an attack broken
    // off or a stun, he begins at "ManBat 1" again (+0x6674).
    if (!s.flying) {
        s.node = 0;
        begin(world, actions, s, Sched::FlyStart, time);
        return;
    }
    if (std::exchange(continue_, false) || player.dead()) {
        s.node = 0;
        begin(world, actions, s, Sched::FlyContinue, time); // An attack not over (his state not 0).
        return;
    }
    switch (choice(pick(rng, 1, 10))) {
    case Choice::Missile:
        begin(world, actions, s, Sched::Missile, time);
        return;
    case Choice::Screech:
        begin(world, actions, s, Sched::Screech, time);
        return;
    case Choice::CopToss:
        begin(world, actions, s, Sched::CopToss, time);
        return;
    case Choice::Swoop:
        begin(world, actions, s, Sched::Swoop, time);
        return;
    case Choice::Fly:
        begin(world, actions, s, Sched::FlyContinue, time);
        return;
    }
}

std::vector<NpcBlow> ManBat::update(sim::World& world, NpcActions& actions, sim::Player& player, float time, float dt,
                                    std::mt19937& rng, const BonePosition& bone_position) {
    std::vector<NpcBlow> blows;
    if (!looked_) {
        find(world);
    }
    auto* npc = id_ != sim::kNoEntity ? dynamic_cast<sim::Npc*>(world.entity(id_)) : nullptr;
    sim::ManBatState* s = npc && !npc->removed() ? npc->manbat() : nullptr;
    active_ = false;
    if (!s) {
        return blows;
    }
    if (std::exchange(fresh_, false) && s->screech_until > 0.0) {
        // *OpenBL's:* a new map or a loaded game starts with the screech
        // over (the player's slowing is not carried over, as the other
        // bosses' is not).
        s->screech_until = 0.0;
        if (sim::Character* me = player.character(); me && me->current("Encumbrance") > 0) {
            me->set("Encumbrance", 0);
        }
    }
    thrown(world, player, blows);
    if (s->screech_until > 0.0 && world.time() >= s->screech_until) {
        end_screech(world, *s, player);
    }
    if (!alive(world, id_)) {
        // Event_Killed (0x1038e8c0): the screech's effects end, what he
        // carries drops, the minions go in; he falls.
        if (!std::exchange(dead_seen_, true)) {
            end_screech(world, *s, player);
            drop(world);
            rouse_minions(world, *s);
            set_flying(world, *s, false);
            fighter_.stop();
            swinging_.clear();
            sched_ = Sched::Dead;
            say("is killed");
        }
        return blows;
    }
    if (npc->hidden()) {
        return blows; // Not yet shown by the map's relay.
    }
    if (in_scene(world)) {
        // A scene's actor has its AI off (position_start 1, 0x10081ed0):
        // the change's flight to the roof plays him (logic_choreo,
        // Manbat_Trans.vcd); his own schedules begin where it leaves him.
        sched_ = Sched::None;
        step_ = 0;
        health_seen_ = damage_taken(world, id_);
        return blows;
    }
    active_ = true;
    // COND_HEAVY_DAMAGE: a blow of 20 or more since the last look.
    const float damage = damage_taken(world, id_);
    if (damage - health_seen_ >= NpcCombat::kHeavyDamage) {
        heavy_ = true;
    }
    health_seen_ = damage;
    // The map's inputs: the spotlight's beam, the scripted flight.
    if (std::exchange(s->stun, false) && sched_ != Sched::Stun) {
        begin(world, actions, *s, Sched::Stun, time);
    }
    if (s->script > 0 && sched_ != Sched::Script && sched_ != Sched::Stun) {
        begin(world, actions, *s, Sched::Script, time);
    }
    if (sched_ == Sched::None) {
        select(world, actions, *s, player, time, rng);
    }
    run(world, actions, *s, player, time, dt, rng, blows);
    hold(world, bone_position);
    strike(world, *npc, player, time, blows);
    return blows;
}

void ManBat::run(sim::World& world, NpcActions& actions, sim::ManBatState& s, sim::Player& player, float time,
                 float dt, std::mt19937& rng, std::vector<NpcBlow>& blows) {
    (void)blows;
    sim::Entity& e = *world.entity(id_);
    const formats::Vec3 at = e.position();
    const auto done = [&] {
        sched_ = Sched::None;
        step_ = 0;
    };
    const auto next = [&] {
        ++step_;
        step_end_ = time;
    };
    const auto seconds_of = [&](std::string_view sequence, float fallback) {
        const auto info = actions.sequence(world, id_, sequence);
        return info && info->duration > 0 ? info->duration : fallback;
    };
    // The top of the player's head (their origin, their height and 1 over).
    const auto head = [&] {
        const Foe foe = Foe::of(player);
        return formats::Vec3{foe.feet()[0], foe.feet()[1], foe.feet()[2] + foe.maxs()[2] + 1.0f};
    };
    const auto play = [&](std::string_view sequence) {
        wings_.clear();
        actions.play(world, id_, {std::string(sequence)}, time, 1.0f, false);
    };
    // TASK_MANBAT_FIND_FLYNODE and TASK_MANBAT_FLY_TO_HINT, as two steps.
    const auto find_node = [&] {
        if (const auto n = next_fly_node(world, s, at)) {
            goal_ = *n;
            return true;
        }
        return false;
    };
    // TASK_MANBAT_THROW_MISSILE: ACT_THROW, facing the player; as it ends, the toss.
    const auto throw_step = [&](int first) {
        if (step_ == first) {
            scare_minions(world, s);
            e.face(world, yaw_to(at, player.feet()));
            play("manbat_Throw");
            step_end_ = time + seconds_of("manbat_Throw", 1.0f);
            ++step_;
            return true;
        }
        if (step_ == first + 1) {
            if (time >= step_end_) {
                toss(world, player);
                if (!find_node()) {
                    rouse_minions(world, s);
                    done();
                    return true;
                }
                next();
            }
            return true;
        }
        if (step_ == first + 2) {
            if (fly(world, actions, e, goal_, time, dt, rng)) {
                rouse_minions(world, s);
                done();
            }
            return true;
        }
        return false;
    };
    switch (sched_) {
    case Sched::FlyStart:
        // SCHED_MANBAT_FLY_START: the minions back, the next node, the
        // take-off towards it at 200, the minions in again, the flight.
        if (step_ == 0) {
            scare_minions(world, s);
            if (!find_node()) {
                rouse_minions(world, s);
                set_flying(world, s, true);
                done();
                return;
            }
            set_flying(world, s, true);
            e.face(world, yaw_to(at, goal_));
            play("manbat_Take_Off");
            const float d = std::max(distance(at, goal_), 1e-3f);
            velocity_ = {(goal_[0] - at[0]) / d * kTakeOffSpeed, (goal_[1] - at[1]) / d * kTakeOffSpeed,
                         std::max((goal_[2] - at[2]) / d, 0.3f) * kTakeOffSpeed};
            stood_ = at;
            stood_since_ = time;
            next();
            step_end_ = time + seconds_of("manbat_Take_Off", 1.0f);
        } else if (step_ == 1) {
            const sim::NpcHull hull = sim::npc_hull(e);
            const formats::Vec3 to{at[0] + velocity_[0] * dt, at[1] + velocity_[1] * dt, at[2] + velocity_[2] * dt};
            const sim::Trace t = world.trace(at, to, hull.mins, hull.maxs, kWorld, id_, missile_);
            e.place(world, t.start_solid ? to : t.end, e.yaw());
            if (time >= step_end_) {
                rouse_minions(world, s);
                stood_since_ = time;
                next();
            }
        } else if (fly(world, actions, e, goal_, time, dt, rng)) {
            done();
        }
        return;
    case Sched::FlyContinue:
        if (step_ == 0) {
            if (!find_node()) {
                done();
                return;
            }
            next();
        } else if (fly(world, actions, e, goal_, time, dt, rng)) {
            done();
        }
        return;
    case Sched::Swoop:
        // SCHED_MANBAT_SWOOP_ATTACK: the minions back, at the top of the
        // player's head (a fly-by sound once within 400), and on for a
        // second; then the minions in. A heavy blow breaks it off.
        if (heavy_) {
            heavy_ = false;
            begin(world, actions, s, Sched::Cleanup, time);
            return;
        }
        if (step_ == 0) {
            scare_minions(world, s);
            struck_ = false;
            fly_by_sounded_ = false;
            next();
        } else if (step_ == 1) {
            goal_ = head();
            if (!fly_by_sounded_ && distance(at, goal_) < kFlyBySound) {
                fly_by_sounded_ = true;
                world.play_sound(id_, std::string(kSounds) + "fly_by_" + std::to_string(pick(rng, 1, 3)) + ".wav", 1.0f, 75);
            }
            if (fly(world, actions, e, goal_, time, dt, rng) || struck_ || player.dead()) {
                next();
                step_end_ = time + kPostSwoop;
            }
        } else {
            // TASK_MANBAT_POST_SWOOP: on as he goes.
            const sim::NpcHull hull = sim::npc_hull(e);
            const formats::Vec3 to{at[0] + velocity_[0] * dt, at[1] + velocity_[1] * dt, at[2] + velocity_[2] * dt};
            const sim::Trace t = world.trace(at, to, hull.mins, hull.maxs, kWorld, id_, missile_);
            e.place(world, t.start_solid ? at : t.end, e.yaw());
            animate(world, actions, e, time, 0.0f);
            if (time >= step_end_ || t.fraction < 1.0f) {
                rouse_minions(world, s);
                continue_ = true;
                stood_since_ = time;
                done();
            }
        }
        return;
    case Sched::Screech:
        // SCHED_MANBAT_SCREECH_ATTACK: the minions back, to 150 over the
        // player, the screech, the minions in, the next node, and from
        // there the claw (SCHED_MANBAT_FLYBY_ATTACK).
        if (step_ == 0) {
            scare_minions(world, s);
            next();
        } else if (step_ == 1) {
            const formats::Vec3 feet = player.feet();
            goal_ = {feet[0], feet[1], feet[2] + kAbovePlayer};
            if (fly(world, actions, e, goal_, time, dt, rng) || player.dead()) {
                e.face(world, yaw_to(at, feet));
                velocity_ = {};
                play("manbat_Screech");
                screech(world, s, player, rng);
                next();
                step_end_ = time + seconds_of("manbat_Screech", 2.0f);
            }
        } else if (step_ == 2) {
            if (time >= step_end_) {
                rouse_minions(world, s);
                stood_since_ = time;
                if (!find_node()) {
                    begin(world, actions, s, Sched::FlyBy, time);
                    return;
                }
                next();
            }
        } else if (fly(world, actions, e, goal_, time, dt, rng)) {
            begin(world, actions, s, Sched::FlyBy, time);
        }
        return;
    case Sched::FlyBy:
        // SCHED_MANBAT_FLYBY_ATTACK: the minions back, to the player's
        // head, put 10 units to his side of it, and the claw
        // (TASK_MELEE_ATTACK1); then its cleanup. A heavy blow breaks it off.
        if (heavy_) {
            heavy_ = false;
            begin(world, actions, s, Sched::Cleanup, time);
            return;
        }
        if (step_ == 0) {
            scare_minions(world, s);
            next();
        } else if (step_ == 1) {
            goal_ = head();
            if (fly(world, actions, e, goal_, time, dt, rng) || player.dead()) {
                const float d = std::max(distance(at, goal_), 1e-3f);
                e.place(world,
                        {goal_[0] + (at[0] - goal_[0]) / d * 10.0f, goal_[1] + (at[1] - goal_[1]) / d * 10.0f,
                         goal_[2] + (at[2] - goal_[2]) / d * 10.0f},
                        yaw_to(at, player.feet()));
                velocity_ = {};
                play("manbat_Melee_Attack");
                struck_ = false;
                near_ = false;
                swing(world, actions, "manbat_Melee_Attack", time);
                next();
                step_end_ = time + seconds_of("manbat_Melee_Attack", 1.0f);
            }
        } else if (time >= step_end_) {
            begin(world, actions, s, Sched::Cleanup, time);
        }
        return;
    case Sched::Cleanup:
        // SCHED_MANBAT_FLYBY_ATTACK_CLEANUP: he rises 10 units, the minions go in.
        e.place(world, {at[0], at[1], at[2] + 10.0f}, e.yaw());
        rouse_minions(world, s);
        swinging_.clear();
        fighter_.stop();
        continue_ = true;
        stood_since_ = time;
        done();
        return;
    case Sched::Missile:
        // SCHED_MANBAT_MISSILE_ATTACK: to a dive point, down to its bottom
        // under the roof's edge, put at another's bottom, something taken
        // up, a wait of up to 5 s, up to that dive point, the throw, the
        // next node.
        if (step_ == 0) {
            dive_ = pick(rng, 1, 3);
            const auto n = node(world, "ManBat Divepoint " + std::to_string(dive_), at);
            if (!n) {
                begin(world, actions, s, Sched::FlyContinue, time);
                return;
            }
            goal_ = *n;
            next();
        } else if (step_ == 1) {
            if (fly(world, actions, e, goal_, time, dt, rng)) {
                const auto n = node(world, "ManBat Divepoint " + std::to_string(dive_) + " Bottom", at);
                if (!n) {
                    begin(world, actions, s, Sched::FlyContinue, time);
                    return;
                }
                goal_ = *n;
                next();
            }
        } else if (step_ == 2) {
            if (fly(world, actions, e, goal_, time, dt, rng)) {
                // TASK_MANBAT_TELEPORT, TASK_MANBAT_GRAB_MISSILE.
                dive_ = pick(rng, 1, 3);
                if (const auto n = node(world, "ManBat Divepoint " + std::to_string(dive_) + " Bottom", at)) {
                    e.place(world, *n, e.yaw());
                }
                velocity_ = {};
                static constexpr const char* kMissiles[] = {
                    "models/character/monster/manbat/Throw_Objects/ThrowTaxi.mdl",
                    "models/character/monster/manbat/Throw_Objects/supportb.mdl",
                    "models/character/npc/common/corpse/security_guard/sg_corpse_full.mdl",
                    "models/character/npc/common/prostitute/prostitute_1/prostitute_1.mdl"};
                const int which = pick(rng, 1, 4);
                grab(world, kMissiles[which - 1], which == 1);
                next();
                step_end_ = time + uniform(rng, 0.0f, kMissileWait);
            }
        } else if (step_ == 3) {
            if (time >= step_end_) {
                const auto n = node(world, "ManBat Divepoint " + std::to_string(dive_), at);
                if (!n || missile_ == sim::kNoEntity) {
                    begin(world, actions, s, Sched::FlyContinue, time);
                    return;
                }
                goal_ = *n;
                stood_ = at;
                stood_since_ = time;
                next();
            }
        } else if (step_ == 4) {
            if (fly(world, actions, e, goal_, time, dt, rng)) {
                next();
            }
        } else {
            throw_step(5);
        }
        return;
    case Sched::CopToss:
        // SCHED_MANBAT_COP_TOSS: the nearest entity named Cop flown at; the
        // claw, at whose end the cop is gone and a thing of its model hangs
        // from his foot; up to a dive point, the throw, the next node.
        if (step_ == 0) {
            cop_ = sim::kNoEntity;
            float best = kNodeReach;
            for (const sim::EntityId id : world.find_by_name("Cop")) {
                const sim::Entity* c = world.entity(id);
                if (!c || c->hidden() || !world.character(id) || !alive(world, id)) {
                    continue;
                }
                if (const float d = distance(c->position(), at); d < best) {
                    best = d;
                    cop_ = id;
                }
            }
            if (cop_ == sim::kNoEntity) {
                begin(world, actions, s, Sched::FlyContinue, time); // Its fail schedule.
                return;
            }
            next();
        } else if (step_ == 1) {
            const sim::Entity* c = world.entity(cop_);
            if (!c || !alive(world, cop_)) {
                begin(world, actions, s, Sched::FlyContinue, time);
                return;
            }
            const formats::Vec3 feet = c->position();
            goal_ = {feet[0], feet[1], feet[2] + sim::npc_hull(*c).maxs[2] + 1.0f};
            if (fly(world, actions, e, goal_, time, dt, rng)) {
                velocity_ = {};
                e.face(world, yaw_to(at, feet));
                play("manbat_Melee_Attack");
                swinging_.clear();
                fighter_.stop();
                next();
                step_end_ = time + seconds_of("manbat_Melee_Attack", 1.0f);
            }
        } else if (step_ == 2) {
            if (time >= step_end_) {
                const sim::Entity* c = world.entity(cop_);
                const std::string model = c ? std::string(c->value("model")) : std::string();
                if (c && alive(world, cop_)) {
                    world.remove(cop_);
                }
                cop_ = sim::kNoEntity;
                dive_ = pick(rng, 1, 3);
                const auto n = node(world, "ManBat Divepoint " + std::to_string(dive_), at);
                if (model.empty() || !grab(world, model, false) || !n) {
                    begin(world, actions, s, Sched::FlyContinue, time);
                    return;
                }
                goal_ = *n;
                stood_ = at;
                stood_since_ = time;
                next();
            }
        } else if (step_ == 3) {
            if (fly(world, actions, e, goal_, time, dt, rng)) {
                next();
            }
        } else {
            throw_step(4);
        }
        return;
    case Sched::Stun:
        // SCHED_MANBAT_FLY_STUN (ManBatStun, 0x1038fa50): what he carries
        // dropped, a fall to the landing point in an arc, 10 s writhing
        // there, the spotlight broken. Then he takes off again.
        if (step_ == 0) {
            drop(world);
            rouse_minions(world, s);
            swinging_.clear();
            fighter_.stop();
            heavy_ = false;
            const auto land = node(world, "ManBat Landpoint", at);
            goal_ = land ? *land : formats::Vec3{at[0], at[1], at[2]};
            if (!land) {
                // No landing point: straight down to what is under him.
                const sim::NpcHull hull = sim::npc_hull(e);
                goal_ = world.trace(at, {at[0], at[1], at[2] - 4000.0f}, hull.mins, hull.maxs, kWorld, id_).end;
            }
            set_flying(world, s, false);
            fall_from_ = at;
            const float dz = std::max(at[2] - goal_[2], 0.0f);
            fall_seconds_ = std::max(std::sqrt(2.0f * dz / kGravity), 0.3f);
            fall_started_ = time;
            velocity_ = {};
            world.play_sound(id_, std::string(kSounds) + "fall.wav", 1.0f, 75);
            wings_.clear();
            if (!actions.loop(world, id_, "manbat_Fall_Idle", time)) {
                actions.loop(world, id_, "manbat_Fly_Glide", time);
            }
            next();
        } else if (step_ == 1) {
            const float t = time - fall_started_;
            if (t < fall_seconds_) {
                const float f = t / fall_seconds_;
                e.place(world,
                        {fall_from_[0] + (goal_[0] - fall_from_[0]) * f, fall_from_[1] + (goal_[1] - fall_from_[1]) * f,
                         fall_from_[2] - (fall_from_[2] - goal_[2]) * f * f},
                        e.yaw());
                return;
            }
            e.place(world, goal_, e.yaw());
            wings_.clear();
            actions.loop(world, id_, "ACT_MANBAT_WRITHE", time);
            s.stunned_until = world.time() + kWrithe;
            world.touch();
            next();
            step_end_ = time + kWrithe;
        } else if (step_ == 2) {
            if (time >= step_end_) {
                // TASK_MANBAT_BREAK_SPOTLIGHT: its activity, at whose end the light goes.
                play("manbat_GetUp");
                next();
                step_end_ = time + seconds_of("manbat_GetUp", 1.0f);
            }
        } else if (time >= step_end_) {
            break_spotlight(world, at);
            s.stunned_until = 0.0;
            done();
        }
        return;
    case Sched::Script:
        // SCHED_MANBAT_FLY_SCRIPT (ManBatFlyBegin, 0x1038fa90): along
        // "ManBat Script Node 1" to its count.
        if (step_ == 0) {
            script_at_ = 1;
            if (!s.flying) {
                set_flying(world, s, true);
            }
            next();
        }
        if (script_at_ > s.script) {
            s.script = 0;
            continue_ = true;
            done();
            return;
        }
        if (const auto n = node(world, "ManBat Script Node " + std::to_string(script_at_), at);
            !n || fly(world, actions, e, *n, time, dt, rng)) {
            ++script_at_;
        }
        return;
    case Sched::None:
    case Sched::Dead:
        return;
    }
}

} // namespace openbl::game
