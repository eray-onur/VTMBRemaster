#include "openbl/formats/bsp.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/tzimisce_headclaw.hpp"
#include "openbl/script/python_host.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/squads.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace openbl;

namespace {

formats::BspFile map_from(std::string_view entities) {
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(entities);
    return bsp;
}

sim::EntityId named(const sim::World& world, std::string_view name) {
    const auto ids = world.find(name);
    REQUIRE(ids.size() == 1);
    return ids[0];
}

std::string many_guards(int count) {
    std::string map = "{ \"classname\" \"worldspawn\" }\n";
    for (int i = 0; i < count; ++i) {
        map += "{ \"classname\" \"npc_VHumanCombatant\" \"targetname\" \"g" + std::to_string(i) +
               "\" \"squadname\" \"crowd\" \"origin\" \"" + std::to_string(i * 64) + " 0 0\" }\n";
    }
    return map;
}

} // namespace

TEST_CASE("Squads: joined when first met by class, names without case, the 16 listed, left at death") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "npc_VHumanCombatant" "targetname" "a" "squadname" "Guards" "origin" "0 0 0" }
{ "classname" "npc_VTzimisceRunner" "targetname" "b" "squadname" "GUARDS" "origin" "100 0 0" }
{ "classname" "npc_VPedestrian" "targetname" "p" "squadname" "guards" "origin" "200 0 0" }
{ "classname" "npc_VTzimisce" "targetname" "t" "squadname" "guards" "origin" "300 0 0" }
{ "classname" "npc_VHumanCombatant" "targetname" "c" "squadname" "other" "origin" "400 0 0" }
{ "classname" "npc_VHumanCombatant" "targetname" "d" "origin" "500 0 0" }
)");
    sim::World world(bsp);
    world.start();
    world.advance(0.1);
    const sim::Squads& squads = world.squads();
    const sim::EntityId a = named(world, "a"), b = named(world, "b"), p = named(world, "p"),
                        t = named(world, "t"), c = named(world, "c"), d = named(world, "d");
    CHECK(sim::squad_class("npc_vhumancombatant"));
    CHECK_FALSE(sim::squad_class("npc_VPedestrian"));
    CHECK_FALSE(sim::squad_class("npc_VDialogPedestrian"));
    CHECK_FALSE(sim::squad_class("npc_VTzimisce"));
    // The squad keeps the name it was made with; any case finds it.
    CHECK(squads.squad_of(a) == "Guards");
    CHECK(squads.squad_of(b) == "Guards");
    CHECK(squads.same_squad(a, b));
    CHECK(squads.listed("guards") == std::vector<sim::EntityId>{a, b});
    // Pedestrians and the first creation never join; nor do the squadless.
    CHECK(squads.squad_of(p).empty());
    CHECK(squads.squad_of(t).empty());
    CHECK(squads.squad_of(d).empty());
    CHECK_FALSE(squads.same_squad(a, c));
    CHECK_FALSE(squads.same_squad(d, d));
    CHECK(squads.exists("OTHER"));
    CHECK_FALSE(squads.exists("nobody"));

    // At its death (here, gone) a member leaves; the squad stays.
    world.remove(a);
    world.advance(0.1);
    CHECK(squads.squad_of(a).empty());
    CHECK(squads.listed("Guards") == std::vector<sim::EntityId>{b});

    // 18 join one squad: the 17th and the 18th each take the last listed
    // place, but all 18 share it.
    sim::World crowd(map_from(many_guards(18)));
    crowd.start();
    crowd.advance(0.1);
    const std::vector<sim::EntityId> listed = crowd.squads().listed("crowd");
    REQUIRE(listed.size() == sim::Squads::kListed);
    CHECK(listed[14] == named(crowd, "g14"));
    CHECK(listed[15] == named(crowd, "g17"));
    CHECK(crowd.squads().same_squad(named(crowd, "g0"), named(crowd, "g15")));
    CHECK(crowd.squads().same_squad(named(crowd, "g0"), named(crowd, "g16")));
}

TEST_CASE("Squads: one memory, the same whatever order its members report in; seen lately; forgotten") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "npc_VHumanCombatant" "targetname" "a" "squadname" "s" "origin" "0 0 0" }
{ "classname" "npc_VHumanCombatant" "targetname" "b" "squadname" "s" "origin" "100 0 0" }
{ "classname" "npc_VHumanCombatant" "targetname" "c" "squadname" "s" "origin" "200 0 0" }
{ "classname" "npc_VHumanCombatant" "targetname" "lone" "origin" "300 0 0" }
)");
    // Two worlds, their members reporting the same sightings in opposite
    // orders: their memories come out the same.
    const auto run = [&](bool reversed) {
        sim::World world(bsp);
        world.start();
        sim::Player& player = world.spawn_player();
        world.advance(0.1);
        const sim::EntityId a = named(world, "a"), c = named(world, "c");
        const sim::EntityId enemy = player.id();
        const double now = world.time();
        if (reversed) {
            world.squads().report_seen(c, enemy, {50, 0, 0}, {1, 0, 0}, now);
            world.squads().report_seen(a, enemy, {10, 0, 0}, {2, 0, 0}, now);
        } else {
            world.squads().report_seen(a, enemy, {10, 0, 0}, {2, 0, 0}, now);
            world.squads().report_seen(c, enemy, {50, 0, 0}, {1, 0, 0}, now);
        }
        world.advance(1.0 / 60.0);
        const sim::SquadEnemy* e = world.squads().recall(named(world, "b"), enemy);
        REQUIRE(e);
        return *e;
    };
    const sim::SquadEnemy one = run(false), other = run(true);
    CHECK(one.seen_at == other.seen_at);
    CHECK(one.first_seen == other.first_seen);
    CHECK(one.known == other.known);
    CHECK(one.velocity == other.velocity);

    sim::World world(bsp);
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    sim::Squads& squads = world.squads();
    const sim::EntityId a = named(world, "a"), b = named(world, "b"), lone = named(world, "lone");
    // Not merged until the world's next step: what the members read meanwhile
    // stays as the step began.
    squads.report_seen(a, player.id(), player.feet(), {0, 0, 0}, world.time());
    CHECK_FALSE(squads.recall(b, player.id()));
    world.advance(1.0 / 60.0);
    // b never saw the player, but its squad did, this moment
    // (COND_SQUAD_SEE_ENEMY); not one outside the squad.
    REQUIRE(squads.recall(b, player.id()));
    CHECK(squads.sees(b, player.id(), world.time()));
    // A squadmate saw them, for b; for a only its own sighting (others_see,
    // OpenBL's) until b sees them too, then a's is b's other.
    CHECK(squads.others_see(b, player.id(), world.time()));
    CHECK(squads.sees(a, player.id(), world.time()));
    CHECK_FALSE(squads.others_see(a, player.id(), world.time()));
    squads.report_seen(b, player.id(), player.feet(), {0, 0, 0}, world.time());
    world.advance(1.0 / 60.0);
    CHECK(squads.others_see(a, player.id(), world.time()));
    CHECK(squads.others_see(b, player.id(), world.time()));
    CHECK_FALSE(squads.recall(lone, player.id()));
    squads.report_seen(lone, player.id(), player.feet(), {0, 0, 0}, world.time()); // In none: nowhere.
    // 0.2 s later the squad no longer sees them, but remembers them.
    world.advance(0.25);
    CHECK_FALSE(squads.sees(b, player.id(), world.time()));
    CHECK(squads.recall(b, player.id()));
    // Cut off (Mesmerize), b has no squad and no memory until reconnected;
    // what it reports meanwhile goes nowhere.
    squads.disconnect(b);
    CHECK(squads.squad_of(b).empty());
    CHECK_FALSE(squads.same_squad(a, b));
    CHECK_FALSE(squads.recall(b, player.id()));
    squads.reconnect(b);
    CHECK(squads.same_squad(a, b));
    CHECK(squads.recall(b, player.id()));
    // Unseen a minute, forgotten (at the next step's merge).
    world.advance(61.0);
    world.advance(1.0 / 60.0);
    CHECK_FALSE(squads.recall(b, player.id()));
}

TEST_CASE("Squads: TweakParam SQUAD moves an NPC of any class; logic_squad_condition; saved and loaded") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "npc_VHumanCombatant" "targetname" "a" "squadname" "first" "origin" "0 0 0" }
{ "classname" "npc_VPedestrian" "targetname" "p" "origin" "100 0 0" }
{ "classname" "logic_squad_condition" "targetname" "ask" "condition" "COND_SEE_PLAYER" "squad_name" "nobody"
  "OnTrue" "yes,Kill,,0,-1,," "OnFalse" "no,Kill,,0,-1,," }
{ "classname" "logic_squad_condition" "targetname" "odd" "condition" "COND_WHATEVER" "squad_name" "first"
  "OnFalse" "no2,Kill,,0,-1,," }
{ "classname" "info_target" "targetname" "yes" }
{ "classname" "info_target" "targetname" "no" }
{ "classname" "info_target" "targetname" "no2" }
)");
    sim::World world(bsp);
    world.start();
    world.advance(0.1);
    const sim::EntityId a = named(world, "a"), p = named(world, "p");
    sim::Entity& ped = *world.entity(p);
    // "Param Value", cut at spaces and commas; the key without case.
    ped.input(world, "TweakParam", "squad,FIRST", sim::kNoEntity, sim::kNoEntity);
    CHECK(world.squads().same_squad(a, p));
    CHECK(world.squads().squad_of(p) == "first");
    CHECK(ped.value("squadname") == "FIRST");
    ped.input(world, "TweakParam", "SQUAD", sim::kNoEntity, sim::kNoEntity); // Wrong format: nothing.
    CHECK(world.squads().same_squad(a, p));
    // Another key: its squad stays.
    ped.input(world, "TweakParam", "VISION 500", sim::kNoEntity, sim::kNoEntity);
    CHECK(world.squads().same_squad(a, p));
    ped.input(world, "TweakParam", "SQUAD second", sim::kNoEntity, sim::kNoEntity);
    CHECK(world.squads().squad_of(p) == "second");
    CHECK(world.squads().listed("first") == std::vector<sim::EntityId>{a});

    // A squad never made, and a condition it does not know: false.
    world.entity(named(world, "ask"))->input(world, "Test", "", sim::kNoEntity, sim::kNoEntity);
    world.entity(named(world, "odd"))->input(world, "Test", "", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    CHECK(world.find("yes").size() == 1);
    CHECK(world.find("no").empty()); // Killed.
    CHECK(world.find("no2").empty());

    // Saved and loaded: the squads, their lists and memories; the pedestrian
    // stays in the squad TweakParam put it in. A cut is not kept: its maker,
    // when kept, makes it again (Entity::loaded), and this one has none.
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    world.squads().report_seen(a, player.id(), {1, 2, 3}, {0, 0, 0}, world.time());
    world.squads().disconnect(p);
    world.advance(1.0 / 60.0);
    const sim::SquadEnemy before = *world.squads().recall(a, player.id());
    formats::KvNode saved;
    saved.is_block = true;
    world.save_state(saved);
    sim::World again(bsp);
    again.start();
    again.load_state(saved);
    again.advance(0.0);
    CHECK(again.squads().squad_of(a) == "first");
    CHECK(again.squads().squad_of(p) == "second");
    const sim::SquadEnemy* after = again.squads().recall(a, before.enemy);
    REQUIRE(after);
    CHECK(after->seen_at == doctest::Approx(before.seen_at));
    CHECK(after->first_seen == doctest::Approx(before.first_seen));
}

TEST_CASE("Tzimisce: the second creation's occluded choice while its squad sees the player") {
    using H = game::TzimisceHeadClaw;
    using S = H::Sched;
    // SCHED_TROIKA_CHASE_ENEMY_SQUAD at them; out of reach, the wait still.
    CHECK(H::ranged_choice(false, 500.0f, true, false, 0, true, false, false, 99, false, true) ==
          S::ChaseSquad);
    CHECK(H::ranged_choice(false, 500.0f, true, true, 0, true, false, false, 99, false, true) ==
          S::WaitForOccluded);
    CHECK(H::ranged_choice(false, 500.0f, true, false, 0, true, false, false, 99, false, false) ==
          S::ChaseLkp);
    // Seen by itself: the squad's sight changes nothing.
    CHECK(H::ranged_choice(false, 500.0f, false, false, 0, true, false, false, 99, false, true) ==
          S::RangeAttack);
}

TEST_CASE("Squads integration: a hw_warrens_4 runner that sees the player brings the second creation of its "
          "squad") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/hw_warrens_4.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_files(&fs);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    player.unkillable = true;
    world.advance(0.1);

    // tz4: a runner and the second creation; all else in the map put away.
    sim::EntityId claw = sim::kNoEntity, runner = sim::kNoEntity;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed() || !sim::npc_character_class(e->classname())) {
            continue;
        }
        const bool tz4 = sim::iequals(e->value("squadname"), "tz4");
        if (tz4 && sim::tzimisce_headclaw_class(e->classname())) {
            claw = id;
        } else if (tz4 && sim::tzimisce_runner_class(e->classname())) {
            runner = id;
        } else {
            world.remove(id);
        }
    }
    REQUIRE(claw != sim::kNoEntity);
    REQUIRE(runner != sim::kNoEntity);
    CHECK(world.squads().same_squad(claw, runner));
    CHECK(world.squads().squad_of(claw) == "tz4");

    // A place the runner sees the player from and the creation does not
    // (the runner turned whichever way finds one).
    sim::Entity& r = *world.entity(runner);
    const formats::Vec3 home = r.position();
    bool found = false;
    for (const float face : {0.0f, 180.0f, 90.0f, 270.0f}) {
        r.place(world, home, face);
        for (const float d : {96.0f, 160.0f, 240.0f, 320.0f}) {
            for (const float off : {0.0f, -20.0f, 20.0f}) {
                const float y = (face + off) / 57.29577951308232f;
                const formats::Vec3 at{home[0] + std::cos(y) * d, home[1] + std::sin(y) * d, home[2] + 2.0f};
                if (!player.teleport(world, at)) {
                    continue;
                }
                if (world.perception().sees_player(world, runner) &&
                    !world.perception().sees_player(world, claw)) {
                    found = true;
                    break;
                }
            }
            if (found) {
                break;
            }
        }
        if (found) {
            break;
        }
    }
    REQUIRE(found);
    const formats::Vec3 spot = player.feet();
    const auto claw_distance = [&] {
        const formats::Vec3 o = world.entity(claw)->position();
        return std::hypot(o[0] - spot[0], o[1] - spot[1]);
    };
    const float start = claw_distance();

    game::NpcActions actions(fs);
    game::NpcCombat combat(fs);
    combat.reset(game::NavGraph::load(fs, "hw_warrens_4"));
    game::TzimisceHeadClaw hc(fs);
    hc.reset("hw_warrens_4");
    combat.set_busy([&](sim::EntityId id) { return id == claw; });
    std::mt19937 rng(11);
    std::vector<std::string> log;
    float t = 1.0f;
    bool told = false, saw_first = false;
    for (; t < 12.0f; t += 1.0f / 60.0f) {
        player.teleport(world, spot);
        world.advance(1.0 / 60.0);
        combat.update(world, actions, player, t, rng);
        hc.update(world, actions, player, t, 1.0f / 60.0f, rng, nullptr);
        actions.update(world, t);
        for (std::string& line : hc.take_log()) {
            log.push_back(std::move(line));
        }
        // Until the squad remembers the player, the creation has not seen them.
        if (!told && world.squads().recall(claw, player.id())) {
            told = true;
            const sim::Awareness* a = world.perception().awareness(claw);
            saw_first = a && a->seen_at >= 0;
        }
    }
    std::string all;
    for (const std::string& l : log) {
        all += l + "\n";
    }
    INFO(all);
    // The runner saw the player: its squad, and so the creation, know of them.
    CHECK(told);
    CHECK_FALSE(saw_first);
    CHECK(combat.fighting(runner));
    const auto said = [&](std::string_view what) {
        return std::count_if(log.begin(), log.end(),
                             [&](const std::string& l) { return l.find(what) != std::string::npos; });
    };
    CHECK(said("learns of the player from its squad") >= 1);
    CHECK(hc.state(claw) == game::TzimisceHeadClaw::State::Combat);
    // Out of its sight while its squad sees them, it runs at them
    // (SCHED_TROIKA_CHASE_ENEMY_SQUAD), and comes for them.
    CHECK(said("runs at the player, seen by its squad") >= 1);
    CHECK(claw_distance() < start - 64.0f);

    // Python's SquadSeesPlayer: the creation faces the player now.
    script::PythonHost host([](std::string_view) -> std::optional<std::string> { return std::nullopt; },
                            [](std::string_view) {});
    host.bind(&world);
    CHECK(host.eval("SquadSeesPlayer('TZ4')") == "1");
    CHECK(host.eval("SquadSeesPlayer('nobody')") == "0");
}
