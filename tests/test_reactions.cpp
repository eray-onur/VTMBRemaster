#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <random>

using namespace openbl;

TEST_CASE("Player acts: levels kept for their time, refreshed, raised, cleared") {
    sim::PlayerActs acts;
    acts.criminal_act(10.0, 2, -1, "fists");
    CHECK(acts.criminal == 2);
    CHECK(acts.criminal_count == 1);
    CHECK(acts.criminal_until == doctest::Approx(15.0)); // pl_min_act_timer 5
    // A lower act keeps the level; the same one refreshes it; a higher raises it.
    acts.criminal_act(12.0, 1);
    CHECK(acts.criminal == 2);
    CHECK(acts.criminal_until == doctest::Approx(15.0));
    acts.criminal_act(13.0, 2);
    CHECK(acts.criminal_until == doctest::Approx(18.0));
    acts.criminal_act(14.0, 4, 30.0, "kill");
    CHECK(acts.criminal == 4);
    CHECK(acts.criminal_until == doctest::Approx(44.0));
    CHECK(acts.criminal_count == 4);
    acts.expire(43.0);
    CHECK(acts.criminal == 4);
    acts.expire(44.0);
    CHECK(acts.criminal == 0);
    CHECK(acts.criminal_count == 4); // The count stays: what NPCs tell new acts by.
    acts.supernatural_act(1.0, 2);
    acts.supernatural_act(2.0, 0, -1, "Clear");
    CHECK(acts.supernatural == 0);
    CHECK(acts.supernatural_count == 2);

    // -1 and absent keys never react.
    const sim::Entity e(0, {{"classname", "npc_VPedestrian"}, {"pl_criminal_flee", "2"}, {"pl_criminal_attack", "-1"}});
    CHECK(sim::reaction_level(e, "pl_criminal_flee") == 2);
    CHECK(sim::reaction_level(e, "pl_criminal_attack") == sim::kNeverReacts);
    CHECK(sim::reaction_level(e, "pl_investigate") == sim::kNeverReacts);
}

namespace {

// The hub's pedestrian_male sees the player standing before it.
struct Scene {
    vfs::GameFileSystem gfs;
    game::Session session;
    sim::World* w = nullptr;
    sim::Player* player = nullptr;
    sim::EntityId pedestrian = sim::kNoEntity, cop = sim::kNoEntity;
    explicit Scene(const std::filesystem::path& game) : gfs(game), session(gfs, {}) {
        session.start("sm_hub_1");
        w = &session.world();
        player = w->player();
        pedestrian = w->find("pedestrian_male").front();
        cop = w->find("patrol_cop").front();
    }
    // The player before `npc`, which is turned to face it (whichever side
    // of it has room).
    void face(sim::EntityId npc) {
        sim::Entity* e = w->entity(npc);
        const formats::Vec3 at = e->position();
        bool placed = false;
        for (const float degrees : {0.0f, 180.0f, 90.0f, -90.0f}) {
            const float yaw = (e->yaw() + degrees) * 3.14159265f / 180.0f;
            for (const float d : {80.0f, 60.0f, 48.0f}) {
                if (player->teleport(*w, {at[0] + d * std::cos(yaw), at[1] + d * std::sin(yaw), at[2]})) {
                    e->face(*w, e->yaw() + degrees);
                    placed = true;
                    break;
                }
            }
            if (placed) {
                break;
            }
        }
        REQUIRE(placed);
        w->advance(0.3); // A few perception ticks: it sees the player.
        REQUIRE(w->perception().awareness(npc));
        REQUIRE(w->perception().awareness(npc)->sees);
        w->reactions().take();
    }
};

} // namespace

TEST_CASE("Scared NPCs: a Nosferatu's face costs a violation once it has scared too many at a time") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*dir);
    sim::World& w = *s.w;
    sim::Reactions& r = w.reactions();
    *s.player->character() = sim::Character::from_template(s.session.rules(), "Player_Nosferatu", 1);
    s.face(s.pedestrian);
    // Within 64 units, before its eyes.
    const sim::Entity* e = w.entity(s.pedestrian);
    const formats::Vec3 at = e->position();
    const float yaw = e->yaw() * 3.14159265f / 180.0f;
    const auto violations = [&] { return s.player->character()->current("Masquerade"); };
    const int before = violations();
    s.player->teleport(w, {at[0] + 50 * std::cos(yaw), at[1] + 50 * std::sin(yaw), at[2]});
    w.advance(6.0); // Past its ignore timer, had it noticed already.
    bool fled = false;
    for (const sim::Reaction& reaction : r.take()) {
        fled |= reaction.npc == s.pedestrian && reaction.supernatural && reaction.kind == sim::ReactionKind::Flee;
    }
    CHECK(fled);
    // It flees, and is on the list: no violation of itself.
    CHECK(std::any_of(r.scared().begin(), r.scared().end(), [&](const auto& x) { return x.npc == s.pedestrian; }));
    CHECK(violations() == before);

    // The same one counts once; one more than scarednpc_count is a violation.
    r.reset();
    for (sim::EntityId id = 1; id <= 3; ++id) {
        r.add_scared(id, w.time());
        r.add_scared(id, w.time());
    }
    CHECK(r.scared().size() == 3);
    s.player->teleport(w, {at[0] + 4000, at[1], at[2] + 2000}); // Out of everyone's sight.
    w.advance(0.2);
    CHECK(violations() == before);
    r.add_scared(4, w.time());
    w.advance(0.2);
    CHECK(violations() == before + 1);
    CHECK(r.scared().empty());

    // They are forgotten after scarednpc_time.
    r.scared_seconds = 1;
    r.add_scared(5, w.time());
    w.advance(0.5);
    CHECK(r.scared().size() == 1);
    w.advance(1.0);
    CHECK(r.scared().empty());
}

TEST_CASE("Static acts integration: a body in a pedestrian's view is fled, and the cops hear of it") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*dir);
    sim::World& w = *s.w;
    // The witness faces the player; another pedestrian, put at the player's
    // feet, dies there by no one's hand: its body is a criminal act of 3
    // the witness sees.
    s.face(s.pedestrian);
    sim::EntityId victim = sim::kNoEntity;
    for (const sim::EntityId id : w.find_by_class("npc_VPedestrian")) {
        if (id != s.pedestrian && w.character(id) && !w.entity(id)->hidden()) {
            victim = id;
            break;
        }
    }
    REQUIRE(victim != sim::kNoEntity);
    const formats::Vec3 at = s.player->feet();
    w.entity(victim)->place(w, {at[0], at[1], at[2]}, 0.0f);
    w.reactions().take();
    w.take_infobars();
    REQUIRE(w.hurt_npc(victim, 10000, 0, sim::kNoEntity));
    REQUIRE(w.reactions().static_acts().size() == 1);
    const sim::StaticAct& body = w.reactions().static_acts().front();
    CHECK_FALSE(body.supernatural);
    CHECK(body.level == 3);
    CHECK(body.owner == victim);
    CHECK(body.offender == sim::kNoEntity);
    w.advance(0.3);
    bool fled = false, attacked = false;
    for (const sim::Reaction& r : w.reactions().take()) {
        if (r.npc != s.pedestrian) {
            continue;
        }
        fled = fled || (r.kind == sim::ReactionKind::Flee && r.level == 3 && !r.supernatural);
        attacked = attacked || r.kind == sim::ReactionKind::Attack;
    }
    CHECK(fled);
    CHECK_FALSE(attacked); // No one to attack over a body.
    CHECK(w.cops().due() >= 0);
    // Taken in once: no second reaction to the same body.
    w.advance(0.5);
    for (const sim::Reaction& r : w.reactions().take()) {
        CHECK(r.npc != s.pedestrian);
    }
    CHECK(w.reactions().static_acts().size() == 1); // For good.
}

TEST_CASE("Humanity integration: killing an innocent in the hub, and HumanityAdd") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*dir);
    sim::World& w = *s.w;
    sim::Character& me = *s.player->character();
    me.set("Humanity", 7);
    std::vector<sim::EntityId> folk;
    for (const sim::EntityId id : w.find_by_class("npc_VPedestrian")) {
        if (w.character(id) && !w.entity(id)->hidden()) {
            folk.push_back(id);
        }
    }
    REQUIRE(folk.size() >= 4);
    // A pedestrian of the hub (safearea 1) is an innocent: killed by the
    // player's hand, the kill is a criminal act of 4 and costs a point.
    CHECK(sim::innocent(w, folk[0]));
    w.take_infobars();
    REQUIRE(w.hurt_npc(folk[0], 10000, 0, s.player->id()));
    CHECK(me.current("Humanity") == 6);
    CHECK(w.acts().criminal == 4);
    auto said = w.take_infobars();
    REQUIRE_FALSE(said.empty());
    CHECK(said.back().type == "Humanity_Loss");
    // One that hates the player is no innocent; nor is one killed by another.
    w.entity(folk[1])->set_value("player_reaction", "D_HT 5");
    CHECK_FALSE(sim::innocent(w, folk[1]));
    w.hurt_npc(folk[1], 10000, 0, s.player->id());
    CHECK(me.current("Humanity") == 6);
    w.hurt_npc(folk[2], 10000, 0, folk[1]);
    CHECK(me.current("Humanity") == 6);
    // The cost pulls towards 3 and no further.
    me.set("Humanity", 3);
    w.hurt_npc(folk[3], 10000, 0, s.player->id());
    CHECK(me.current("Humanity") == 3);
    // HumanityAdd: within 0 and 10, told; nothing to tell at the ends.
    w.take_infobars();
    sim::humanity_add(w, 20);
    CHECK(me.current("Humanity") == 10);
    said = w.take_infobars();
    REQUIRE_FALSE(said.empty());
    CHECK(said.back().type == "Humanity_Gain");
    sim::humanity_add(w, -20);
    CHECK(me.current("Humanity") == 0);
    CHECK(w.take_infobars().back().type == "Humanity_Loss");
    sim::humanity_add(w, -1);
    CHECK(w.take_infobars().empty());
    // A combat area: no one is innocent.
    const auto events = w.find_by_class("events_world");
    REQUIRE_FALSE(events.empty());
    REQUIRE(w.fire_input(events.front(), "SetSafeArea", "0", sim::kNoEntity, sim::kNoEntity));
    if (folk.size() >= 5) {
        CHECK_FALSE(sim::innocent(w, folk[4]));
    }
}

TEST_CASE("Reactions integration: pedestrians flee crimes and the supernatural, cops suspect and attack") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    // pedestrian_male: pl_criminal_flee 2, pl_supernatural_flee 1, attacks never.
    s.face(s.pedestrian);
    w.criminal_act(1, -1, "fists");
    w.advance(0.2);
    CHECK(w.reactions().take().empty()); // Below its flee level.
    w.criminal_act(3, -1, "knife");
    w.advance(0.2);
    auto rs = w.reactions().take();
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].npc == s.pedestrian);
    CHECK(rs[0].kind == sim::ReactionKind::Flee);
    CHECK(rs[0].level == 3);
    CHECK_FALSE(rs[0].supernatural);
    // Seen to once: the same act is not reacted to again.
    w.advance(0.2);
    CHECK(w.reactions().take().empty());
    const sim::Reactions::Witness* witness = w.reactions().witness(s.pedestrian);
    REQUIRE(witness);
    CHECK(witness->criminal_level == 3);

    // The Masquerade: a supernatural act seen in the hub (a safearea) costs a
    // violation, and the pedestrian flees; another within 300 s costs none.
    const int before = s.player->character()->current("Masquerade");
    w.supernatural_act(2, -1, "Protean");
    w.advance(0.2);
    rs = w.reactions().take();
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].kind == sim::ReactionKind::Flee);
    CHECK(rs[0].supernatural);
    CHECK(s.player->character()->current("Masquerade") == before + 1);
    CHECK(w.masquerade_grace_until() == doctest::Approx(w.time() + 300.0).epsilon(0.01));
    w.supernatural_act(2, -1, "Protean");
    w.advance(0.2);
    rs = w.reactions().take();
    REQUIRE(rs.size() == 1);
    CHECK(s.player->character()->current("Masquerade") == before + 1);

    // patrol_cop (npc_VCop): attacks at criminal 1 and supernatural 1; a
    // small crime is a confrontation first, a worse one the fight. (Others
    // about see the player too: only the cop's reactions are looked at.)
    const auto of = [&](sim::EntityId npc) {
        std::vector<sim::Reaction> mine;
        for (const sim::Reaction& r : w.reactions().take()) {
            if (r.npc == npc) {
                mine.push_back(r);
            }
        }
        return mine;
    };
    // The knife is still a level-3 act for its 5 seconds: cleared first.
    w.criminal_act(0, -1, "Clear");
    w.supernatural_act(0, -1, "Clear");
    s.face(s.cop);
    CHECK(w.acts().criminal == 0);
    w.criminal_act(1, -1, "fists");
    w.advance(0.2);
    rs = of(s.cop);
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].kind == sim::ReactionKind::Suspicion);
    w.criminal_act(3, -1, "knife");
    w.advance(0.2);
    rs = of(s.cop);
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].kind == sim::ReactionKind::Attack);
    w.supernatural_act(1, -1, "Celerity");
    w.advance(0.2);
    rs = of(s.cop);
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].kind == sim::ReactionKind::Attack);
    CHECK(rs[0].supernatural);

    // Busy NPCs (fighting, talking) do not react.
    w.reactions().set_busy([&](sim::EntityId id) { return id == s.cop; });
    w.criminal_act(3, -1, "knife");
    w.advance(0.2);
    CHECK(of(s.cop).empty());
    w.reactions().set_busy({});

    // SetRelationship on the NPC itself.
    sim::Entity* cop = w.entity(s.cop);
    CHECK(cop->value("player_reaction") == "D_NU 0");
    w.fire_input(s.cop, "SetRelationship", "player D_HT 5", s.player->id(), s.player->id());
    CHECK(cop->value("player_reaction") == "D_HT 5");

    // The investigate level, as a trigger_player_activity_level sets it.
    w.acts().investigate = 1; // patrol_cop's pl_investigate is 1.
    w.advance(0.2);
    rs = of(s.cop);
    REQUIRE_FALSE(rs.empty());
    CHECK(rs[0].kind == sim::ReactionKind::Investigate);
}

TEST_CASE("Reactions integration: a pedestrian runs from the player and cowers") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    s.face(s.pedestrian);
    game::NpcActions actions(s.gfs);
    game::NpcCombat combat(s.gfs);
    combat.reset(game::NavGraph::load(s.gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(1);
    const formats::Vec3 start = w.entity(s.pedestrian)->position();
    const float before = std::hypot(start[0] - s.player->feet()[0], start[1] - s.player->feet()[1]);
    // OnStateFleeing as it starts to run (vampire.dll 0x102ae140).
    int fled = 0;
    w.set_trace([&](const sim::TraceEntry& entry) {
        if (entry.target == "probe_fled") {
            ++fled;
        }
    });
    w.fire_input(s.pedestrian, "AddOutput", "OnStateFleeing probe_fled:Trigger::0:-1", sim::kNoEntity, sim::kNoEntity);
    w.criminal_act(3, -1, "knife");
    w.advance(0.2);
    float t = 0;
    reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
    REQUIRE(reactions.state(s.pedestrian) == game::NpcReactions::State::Fleeing);
    const auto log = reactions.take_log();
    REQUIRE(log.size() == 1);
    CHECK(log[0] == "pedestrian_male flees (criminal 3)");
    // It runs off (ACT_PANIC_RUN), getting further from the player.
    for (int i = 0; i < 40; ++i) {
        t += 0.05f;
        w.advance(0.05);
        reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
        actions.update(w, t);
    }
    const formats::Vec3 at = w.entity(s.pedestrian)->position();
    const float after = std::hypot(at[0] - s.player->feet()[0], at[1] - s.player->feet()[1]);
    CHECK(after > before + 100.0f);
    const game::NpcActions::Playing* playing = actions.playing(s.pedestrian);
    REQUIRE(playing);
    CHECK((playing->sequence == "panic_run" || playing->sequence.find("cower") != std::string::npos));
    // Far enough, it cowers, and gets up 20 s after the fright.
    bool cowered = false;
    for (int i = 0; i < 600 && !cowered; ++i) {
        t += 0.05f;
        w.advance(0.05);
        reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
        actions.update(w, t);
        cowered = reactions.state(s.pedestrian) == game::NpcReactions::State::Cowering;
    }
    CHECK(cowered);
    for (int i = 0; i < 500 && reactions.state(s.pedestrian) != game::NpcReactions::State::None; ++i) {
        t += 0.05f;
        w.advance(0.05);
        reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
        actions.update(w, t);
    }
    CHECK(reactions.state(s.pedestrian) == game::NpcReactions::State::None);
    CHECK(fled == 1); // Once for the whole flight, its cowering and all.
    // Struck, an unarmed NPC runs too.
    reactions.struck(w, actions, s.pedestrian, t);
    CHECK(reactions.state(s.pedestrian) == game::NpcReactions::State::Fleeing);
    CHECK(reactions.take_log().back() == "pedestrian_male flees (struck)");
    w.advance(0.1);
    CHECK(fled == 2);
}

TEST_CASE("Reactions integration: FleeAndDie and ChangeSchedule: away, and gone once the player cannot see it") {
    const auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    s.face(s.pedestrian);
    game::NpcActions actions(s.gfs);
    game::NpcCombat combat(s.gfs);
    combat.reset(game::NavGraph::load(s.gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(1);
    float t = 0;
    const sim::EntityId npc = s.pedestrian;
    using State = game::NpcReactions::State;
    const auto schedules = [&] {
        w.advance(0.01);
        for (const auto& c : w.take_schedules()) {
            CHECK(c.npc == npc);
            CHECK(reactions.schedule(w, actions, combat, c.npc, c.schedule, t, rng));
        }
    };
    const auto there = [&] { return w.entity(npc) && !w.entity(npc)->removed(); };
    w.fire_input(npc, "ChangeSchedule", "-", sim::kNoEntity, sim::kNoEntity); // None.
    schedules();
    CHECK(reactions.state(npc) == State::None);
    CHECK_FALSE(reactions.schedule(w, actions, combat, npc, "SCHED_TROIKA_SWAT_INSECTS", t, rng));
    w.fire_input(npc, "ChangeSchedule", "SCHED_TROIKA_FLEE_AND_COWER", sim::kNoEntity, sim::kNoEntity);
    schedules();
    CHECK(reactions.state(npc) == State::Fleeing);
    w.fire_input(npc, "ChangeSchedule", "SCHED_VCOP_WANDER_AND_VANISH", sim::kNoEntity, sim::kNoEntity);
    schedules();
    CHECK(reactions.state(npc) == State::Leaving);
    w.fire_input(npc, "FleeAndDie", "", sim::kNoEntity, sim::kNoEntity);
    schedules();
    CHECK(reactions.state(npc) == State::Fleeing);
    // In sight it only runs; at the end of a run out of sight, it goes. The
    // player steps out of its sight after 20 s.
    bool seen = true;
    for (int i = 0; i < 2400 && there(); ++i) {
        const formats::Vec3 at = w.entity(npc)->position();
        if (i == 400) {
            for (const formats::Vec3& node : combat.graph()->nodes()) {
                if (std::hypot(node[0] - at[0], node[1] - at[1]) < 2500.0f && s.player->teleport(w, node) &&
                    w.trace({at[0], at[1], at[2] + 64.0f}, s.player->eye(), {0, 0, 0}, {0, 0, 0},
                            sim::contents::Solid | sim::contents::Moveable, npc, s.player->id())
                            .fraction < 0.9f) {
                    break;
                }
            }
        }
        seen = w.trace({at[0], at[1], at[2] + 64.0f}, s.player->eye(), {0, 0, 0}, {0, 0, 0},
                       sim::contents::Solid | sim::contents::Moveable, npc, s.player->id())
                   .fraction >= 1.0f;
        t += 0.05f;
        w.advance(0.05);
        reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
        actions.update(w, t);
        if (there()) {
            CHECK(reactions.state(npc) == State::Fleeing);
        }
    }
    CHECK_FALSE(there());
    CHECK(t > 0.5f);
    CHECK_FALSE(seen);
}

TEST_CASE("Actions integration: SetMovementMultiplier slows an NPC's walk, and 1 sets it back") {
    const auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    game::NpcActions actions(s.gfs);
    const float speed = actions.ground_speed(w, s.pedestrian, "ACT_WALK");
    REQUIRE(speed > 10.0f);
    const auto set = [&](const char* v) {
        w.fire_input(s.pedestrian, "SetMovementMultiplier", v, sim::kNoEntity, sim::kNoEntity);
        w.advance(0.01);
        return actions.ground_speed(w, s.pedestrian, "ACT_WALK");
    };
    CHECK(set("0.5") == doctest::Approx(speed * 0.5f));
    CHECK(set("-1") == doctest::Approx(speed));
    CHECK(set("2") == doctest::Approx(speed * 2));
    CHECK(set("1") == doctest::Approx(speed));
}

TEST_CASE("Noises: their classes, and whose an NPC's investigate_mode looks into") {
    using sim::Disposition;
    using sim::NoiseClass;
    using sim::NoiseType;
    CHECK(sim::noise_class(NoiseType::PlayerFootstepWalk) == NoiseClass::Player);
    CHECK(sim::noise_class(NoiseType::PlayerJump) == NoiseClass::Player);
    CHECK(sim::noise_class(NoiseType::PlayerGunshotPistol) == NoiseClass::Combat);
    CHECK(sim::noise_class(NoiseType::Explosion) == NoiseClass::Combat);
    CHECK(sim::noise_class(NoiseType::BulletImpact) == NoiseClass::BulletImpact);
    CHECK(sim::noise_class(NoiseType::MeleeImpact) == NoiseClass::BulletImpact);
    CHECK(sim::noise_class(NoiseType::PlayerAggressiveFeed) == NoiseClass::Danger);
    CHECK(sim::noise_class(NoiseType::NpcTakeDamage) == NoiseClass::Danger);
    CHECK(sim::noise_class(NoiseType::NpcFlee) == NoiseClass::Danger);
    CHECK(sim::noise_class(NoiseType::DoorNormal) == NoiseClass::World);
    CHECK(sim::noise_class(NoiseType::PhysicsLoud) == NoiseClass::World);
    // 0 never; 1 a hated player; 2 a non-neutral player; 3 any player; 4
    // anyone hated; 5 anyone non-neutral; 6 anyone.
    CHECK_FALSE(sim::investigate_mode_allows(0, true, Disposition::Hate));
    CHECK(sim::investigate_mode_allows(1, true, Disposition::Hate));
    CHECK_FALSE(sim::investigate_mode_allows(1, true, Disposition::Fear));
    CHECK_FALSE(sim::investigate_mode_allows(1, false, Disposition::Hate));
    CHECK(sim::investigate_mode_allows(2, true, Disposition::Fear));
    CHECK(sim::investigate_mode_allows(2, true, Disposition::Like));
    CHECK_FALSE(sim::investigate_mode_allows(2, true, Disposition::Neutral));
    CHECK(sim::investigate_mode_allows(3, true, Disposition::Neutral));
    CHECK_FALSE(sim::investigate_mode_allows(3, false, Disposition::Neutral));
    CHECK(sim::investigate_mode_allows(4, false, Disposition::Hate));
    CHECK_FALSE(sim::investigate_mode_allows(4, true, Disposition::Neutral));
    CHECK(sim::investigate_mode_allows(5, false, Disposition::Like));
    CHECK_FALSE(sim::investigate_mode_allows(5, false, Disposition::Neutral));
    CHECK(sim::investigate_mode_allows(6, false, Disposition::Neutral));
    CHECK_FALSE(sim::investigate_mode_allows(7, true, Disposition::Hate));
}

namespace {

// The player's footsteps where it stands, as its own noise.
void footstep(sim::World& w, const sim::Player& player) {
    const formats::Vec3 feet = player.feet();
    w.make_noise(sim::NoiseType::PlayerFootstepWalk, {feet[0], feet[1], feet[2] + 36.0f}, player.id());
}

// Runs the scene `seconds` on, the reactions with it.
void run(Scene& s, game::NpcActions& actions, game::NpcCombat& combat, game::NpcReactions& reactions, float& t,
         float seconds, std::mt19937& rng) {
    for (float end = t + seconds; t < end - 1e-4f;) {
        t += 0.05f;
        s.w->advance(0.05);
        reactions.update(*s.w, actions, combat, *s.player, t, 0.05f, rng);
        actions.update(*s.w, t);
    }
}

} // namespace

TEST_CASE("Reactions integration: noises heard, the alert level rising from a turn to a step to a walk") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    s.face(s.pedestrian);
    sim::Entity* ped = w.entity(s.pedestrian);
    game::NpcActions actions(s.gfs);
    game::NpcCombat combat(s.gfs);
    combat.reset(game::NavGraph::load(s.gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(5);
    float t = 0;
    using State = game::NpcReactions::State;
    using Errand = game::NpcReactions::Errand;
    // As shipped (investigate_mode 4, neutral to the player, no looking
    // around): its footsteps are no business of its.
    REQUIRE(ped->value("investigate_mode") == "4");
    ped->set_value("allow_alert_lookaround", "0");
    footstep(w, *s.player);
    run(s, actions, combat, reactions, t, 0.3f, rng);
    CHECK(reactions.state(s.pedestrian) == State::None);
    CHECK(reactions.alert_level(s.pedestrian) == 0);
    CHECK(reactions.take_log().empty());
    // Any player's (mode 3): the first noise turns it (alert 1).
    ped->set_value("investigate_mode", "3");
    const formats::Vec3 start = ped->position();
    const float start_yaw = ped->yaw();
    footstep(w, *s.player);
    run(s, actions, combat, reactions, t, 0.2f, rng);
    REQUIRE(reactions.state(s.pedestrian) == State::Alert);
    CHECK(reactions.alert_level(s.pedestrian) == 1);
    auto log = reactions.take_log();
    REQUIRE(log.size() == 1);
    CHECK(log[0] == "pedestrian_male turns to a noise (alert 1)");
    // Its footsteps meanwhile are the same noise, looked into already.
    footstep(w, *s.player);
    run(s, actions, combat, reactions, t, 0.2f, rng);
    CHECK(reactions.alert_level(s.pedestrian) == 1);
    for (int i = 0; i < 80 && reactions.state(s.pedestrian) != State::None; ++i) {
        run(s, actions, combat, reactions, t, 0.05f, rng);
    }
    CHECK(reactions.state(s.pedestrian) == State::None);
    CHECK(std::hypot(ped->position()[0] - start[0], ped->position()[1] - start[1]) < 2.0f);
    // The second: two seconds' walk towards it (alert 2), a look around,
    // and back where it stood.
    footstep(w, *s.player);
    run(s, actions, combat, reactions, t, 0.2f, rng);
    REQUIRE(reactions.state(s.pedestrian) == State::Investigating);
    CHECK(reactions.errand(s.pedestrian) == Errand::Step);
    CHECK(reactions.alert_level(s.pedestrian) == 2);
    CHECK(reactions.take_log().back() == "pedestrian_male steps towards a noise (alert 2)");
    const formats::Vec3 player_at = s.player->feet();
    const float before = std::hypot(start[0] - player_at[0], start[1] - player_at[1]);
    float nearest = before;
    for (int i = 0; i < 600 && reactions.state(s.pedestrian) != State::None; ++i) {
        run(s, actions, combat, reactions, t, 0.05f, rng);
        const formats::Vec3 at = ped->position();
        nearest = std::min(nearest, std::hypot(at[0] - player_at[0], at[1] - player_at[1]));
    }
    CHECK(reactions.state(s.pedestrian) == State::None);
    CHECK(nearest < before - 20.0f);
    CHECK(std::hypot(ped->position()[0] - start[0], ped->position()[1] - start[1]) < 8.0f);
    CHECK(std::abs(std::remainder(ped->yaw() - start_yaw, 360.0f)) < 6.0f);
    // The third: all the way (alert 3, heightened), the player having moved
    // off; it ends within 20 units of where the noise was.
    footstep(w, *s.player);
    const formats::Vec3 noise_at = s.player->feet();
    run(s, actions, combat, reactions, t, 0.2f, rng);
    REQUIRE(reactions.state(s.pedestrian) == State::Investigating);
    CHECK(reactions.errand(s.pedestrian) == Errand::Sound);
    CHECK(reactions.alert_level(s.pedestrian) == game::NpcReactions::kHeightened);
    CHECK(reactions.take_log().back() == "pedestrian_male investigates a noise (alert 3)");
    const bool moved_off = s.player->teleport(w, {noise_at[0] + 120.0f, noise_at[1], noise_at[2]}) ||
                           s.player->teleport(w, {noise_at[0] - 120.0f, noise_at[1], noise_at[2]}) ||
                           s.player->teleport(w, {noise_at[0], noise_at[1] + 120.0f, noise_at[2]});
    REQUIRE(moved_off);
    float closest = 1e9f;
    for (int i = 0; i < 800 && reactions.state(s.pedestrian) != State::None; ++i) {
        run(s, actions, combat, reactions, t, 0.05f, rng);
        const formats::Vec3 at = ped->position();
        closest = std::min(closest, std::hypot(at[0] - noise_at[0], at[1] - noise_at[1]));
    }
    CHECK(reactions.state(s.pedestrian) == State::None);
    CHECK(closest <= 21.0f);
    CHECK(std::hypot(ped->position()[0] - start[0], ped->position()[1] - start[1]) < 12.0f);
    // Heightened it stays: the next noise is a walk again.
    footstep(w, *s.player);
    run(s, actions, combat, reactions, t, 0.2f, rng);
    CHECK(reactions.errand(s.pedestrian) == Errand::Sound);
    CHECK(reactions.alert_level(s.pedestrian) == 3);
}

TEST_CASE("Reactions integration: a gunshot heard is heightened at once and run to; no_alert_state hears nothing") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    s.face(s.cop);
    sim::Entity* cop = w.entity(s.cop);
    game::NpcActions actions(s.gfs);
    game::NpcCombat combat(s.gfs);
    combat.reset(game::NavGraph::load(s.gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(9);
    float t = 0;
    using State = game::NpcReactions::State;
    // The patrol cop as shipped: investigate_mode 0 (never), the combat mode
    // 6 (anyone), looking around allowed.
    REQUIRE(cop->value("investigate_mode") == "0");
    REQUIRE(cop->value("investigate_mode_combat") == "6");
    const formats::Vec3 feet = s.player->feet();
    w.make_noise(sim::NoiseType::PlayerGunshotPistol, {feet[0], feet[1], feet[2] + 60.0f}, s.player->id());
    run(s, actions, combat, reactions, t, 0.2f, rng);
    REQUIRE(reactions.state(s.cop) == State::Investigating);
    CHECK(reactions.errand(s.cop) == game::NpcReactions::Errand::Sound);
    CHECK(reactions.alert_level(s.cop) == game::NpcReactions::kHeightened);
    CHECK(reactions.take_log().back() == "patrol_cop investigates a noise (alert 3, at a run)");
    // Footsteps now: a mode of 0 never looks into them. Looking around is
    // the idle schedule's roll (NpcBodies), not a noise's.
    for (int i = 0; i < 800 && reactions.state(s.cop) != State::None; ++i) {
        run(s, actions, combat, reactions, t, 0.05f, rng);
    }
    REQUIRE(reactions.state(s.cop) == State::None);
    for (int i = 0; i < 10; ++i) {
        footstep(w, *s.player);
        run(s, actions, combat, reactions, t, 1.0f, rng);
    }
    CHECK(reactions.state(s.cop) == State::None);
    reactions.look_around(w, actions, s.cop, t, rng);
    CHECK(reactions.state(s.cop) == State::LookAround);
    CHECK(reactions.take_log().back() == "patrol_cop looks around");
    CHECK(reactions.alert_level(s.cop) == game::NpcReactions::kHeightened); // Unchanged by a look.
    // no_alert_state: deaf to it all.
    sim::Entity* ped = w.entity(s.pedestrian);
    ped->set_value("investigate_mode", "6");
    ped->set_value("no_alert_state", "1");
    s.face(s.pedestrian);
    w.make_noise(sim::NoiseType::PlayerGunshotPistol, s.player->feet(), s.player->id());
    run(s, actions, combat, reactions, t, 0.3f, rng);
    CHECK(reactions.state(s.pedestrian) == State::None);
    CHECK(reactions.alert_level(s.pedestrian) == 0);
}
