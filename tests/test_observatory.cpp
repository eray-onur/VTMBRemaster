// The classes sp_observatory_2's werewolf fight needs from the map's side
// (docs/scripting/werewolf.md): the countdown, the telescope doors' inputs,
// the award for the crush.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/script_host.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/session.hpp"
#include "openbl/game/werewolf.hpp"
#include "openbl/sim/werewolf.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <string>

using namespace openbl;
using namespace openbl::sim;

namespace {

formats::BspFile map_from(std::string_view entities) {
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(entities);
    return bsp;
}

int count(const RecordingScriptHost& scripts, std::string_view statement) {
    return static_cast<int>(std::count_if(scripts.calls.begin(), scripts.calls.end(),
                                          [&](const auto& c) { return c.statement == statement; }));
}

} // namespace

TEST_CASE("hud_timer: hidden and at 0 until restarted; counts down, pauses, completes once") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "hud_timer" "targetname" "t" "count_time" "2" "count_type" "-1" "OnTimerComplete" ",,,0,-1,done()," }
{ "classname" "hud_timer" "targetname" "up" "count_time" "10" "count_type" "1" "OnTimerComplete" ",,,0,-1,early()," }
)"),
                &scripts);
    world.start();
    const auto reading = [&](std::string_view name) {
        const EntityId id = world.find_by_name(name).front();
        for (const HudTimerReading& r : hud_timers(world)) {
            if (r.id == id) {
                return r;
            }
        }
        return HudTimerReading{};
    };
    CHECK_FALSE(reading("t").shown);
    CHECK(reading("t").seconds == 0.0f);
    world.queue_input("t", "RestartTimer", "", 0, kNoEntity, kNoEntity);
    world.queue_input("t", "Show", "", 0, kNoEntity, kNoEntity);
    world.advance(0.5);
    CHECK(reading("t").shown);
    CHECK(reading("t").seconds == doctest::Approx(1.5f).epsilon(0.02));
    world.queue_input("t", "PauseTimer", "", 0, kNoEntity, kNoEntity);
    world.advance(1.0);
    CHECK(reading("t").seconds == doctest::Approx(1.5f).epsilon(0.02));
    world.queue_input("t", "StartTimer", "", 0, kNoEntity, kNoEntity);
    world.advance(2.0);
    CHECK(reading("t").seconds == 0.0f);
    CHECK(count(scripts, "done()") == 1);
    // A StartTimer before any restart completes at once (it starts at 0);
    // counting up, it reads the time gone by.
    world.queue_input("up", "StartTimer", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(count(scripts, "early()") == 1);
    CHECK(reading("up").seconds == 10.0f);
}

TEST_CASE("func_movelinear: ToggleMovement opens, closes, and is ignored on the way to the end; StopMoving stops it") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "func_movelinear" "targetname" "door" "angles" "0 0 0" "movedistance" "40" "speed" "10"
  "OnReachEnd" ",,,0,-1,end()," "OnReachStart" ",,,0,-1,start()," "OnMoveTowardsStart" ",,,0,-1,closing()," }
)"),
                &scripts);
    world.start();
    const EntityId door = world.find_by_name("door").front();
    const auto along = [&] { return world.entity(door)->position()[0]; };
    world.queue_input("door", "ToggleMovement", "", 0, kNoEntity, kNoEntity);
    world.advance(1.0);
    CHECK(along() == doctest::Approx(10.0f).epsilon(0.05));
    world.queue_input("door", "ToggleMovement", "", 0, kNoEntity, kNoEntity); // On its way out: nothing.
    world.advance(3.5);
    CHECK(count(scripts, "end()") == 1);
    world.queue_input("door", "ToggleMovement", "", 0, kNoEntity, kNoEntity); // At the end: back.
    world.advance(1.0);
    CHECK(count(scripts, "closing()") == 1);
    world.queue_input("door", "StopMoving", "", 0, kNoEntity, kNoEntity);
    const float stopped = along();
    world.advance(2.0);
    CHECK(along() == doctest::Approx(stopped));
    CHECK(count(scripts, "start()") == 0);
    world.queue_input("door", "ToggleMovement", "", 0, kNoEntity, kNoEntity); // Was going back: out again.
    world.advance(5.0);
    CHECK(count(scripts, "end()") == 2);
}

TEST_CASE("func_movelinear: StartMoving goes on where it was stopped, else from one end to the other") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "func_movelinear" "targetname" "door" "angles" "0 0 0" "movedistance" "40" "speed" "10" }
)"),
                &scripts);
    world.start();
    const EntityId door = world.find_by_name("door").front();
    const auto along = [&] { return world.entity(door)->position()[0]; };
    const auto send = [&](const char* input) { world.queue_input("door", input, "", 0, kNoEntity, kNoEntity); };
    send("StartMoving");
    world.advance(2.0);
    CHECK(along() == doctest::Approx(20.0f).epsilon(0.05));
    send("StopMoving");
    world.advance(1.0);
    send("StartMoving"); // On, to the end.
    world.advance(3.0);
    CHECK(along() == doctest::Approx(40.0f));
    send("StartMoving"); // And back.
    world.advance(5.0);
    CHECK(along() == doctest::Approx(0.0f));
}

TEST_CASE("env_fog_controller changes the world's fog") {
    World world(map_from(R"(
{ "classname" "worldspawn" "fogenable" "0" "fogcolor" "10 20 30" "fogstart" "100" "fogend" "2000" }
{ "classname" "env_fog_controller" "targetname" "fog" }
)"));
    world.start();
    const Entity& ws = *world.entity(world.find_by_class("worldspawn").front());
    const auto send = [&](const char* input, const char* parameter) {
        world.queue_input("fog", input, parameter, 0, kNoEntity, kNoEntity);
        world.advance(0.01);
    };
    send("SetStartDist", "50");
    send("SetEndDist", "700");
    send("SetColor", "1 2 3");
    send("TurnOn", "");
    CHECK(ws.value("fogstart") == "50");
    CHECK(ws.value("fogend") == "700");
    CHECK(ws.value("fogcolor") == "1 2 3");
    CHECK(ws.value("fogenable") == "1");
    send("TurnOff", "");
    CHECK(ws.value("fogenable") == "0");
}

TEST_CASE("game_text: Display shows its text for the player, with spawnflag 1 whoever sent it") {
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "game_text" "targetname" "all" "spawnflags" "1" "message" "A week later..." }
{ "classname" "game_text" "targetname" "one" "message" "You" }
)"));
    world.start();
    world.spawn_player();
    world.queue_input("all", "Display", "", 0, kNoEntity, kNoEntity);
    world.queue_input("one", "Display", "", 0, kNoEntity, kNoEntity);
    world.advance(0.01);
    CHECK(world.take_texts() == std::vector{world.find_by_name("all").front()});
    world.queue_input("one", "Display", "", 0, world.player()->id(), kNoEntity);
    world.advance(0.01);
    CHECK(world.take_texts() == std::vector{world.find_by_name("one").front()});
}

TEST_CASE("SpawnTempParticle plays a params_particle's effect on an entity, once") {
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_target" "targetname" "spot" "origin" "1 2 3" }
{ "classname" "params_particle" "targetname" "puff" "particle_definition" "smoke_emitter" "attach_type" "1" }
)"));
    world.start();
    world.queue_input("spot", "SpawnTempParticle", "puff", 0, kNoEntity, kNoEntity);
    world.queue_input("spot", "SpawnTempParticle", "nothing", 0, kNoEntity, kNoEntity);
    world.advance(0.01);
    const auto played = world.take_attached_particles();
    REQUIRE(played.size() == 1);
    CHECK(played[0].entity == world.find_by_name("spot").front());
    CHECK(played[0].particle == "smoke_emitter");
}

TEST_CASE("events_player AwardExp pays an experience award by its name") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "events_player" "targetname" "player_stuff" }
)"));
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    const int before = player.character()->current("Experience");
    REQUIRE(rules.experience_award("Alliance04"));
    world.queue_input("player_stuff", "AwardExp", "Alliance04", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(player.character()->current("Experience") > before);
}

TEST_CASE("func_keyframed_mover: keyframe to keyframe at its speed, the ends, turning back, the same way again ignored") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "func_keyframed_mover" "targetname" "car" "origin" "0 0 0" "start_key" "k0" "speed" "100"
  "OnReachedKeyframe" ",,,0,-1,key()," "OnReachedEnd" ",,,0,-1,end()," "OnReachedBeginning" ",,,0,-1,begin()," }
{ "classname" "mover_keyframe" "targetname" "k0" "origin" "0 0 0" "NextKey" "k1" }
{ "classname" "mover_keyframe" "targetname" "k1" "origin" "100 0 0" "NextKey" "k2" "OnReached" ",,,0,-1,k1()," }
{ "classname" "mover_keyframe" "targetname" "k2" "origin" "100 100 0" "NextKey" "k3" }
)"),
                &scripts);
    world.start();
    const EntityId car = world.find_by_name("car").front();
    const auto at = [&] { return world.entity(car)->position(); };
    world.queue_input("car", "MoveForwards", "", 0, kNoEntity, kNoEntity);
    world.advance(0.5);
    CHECK(at()[0] == doctest::Approx(50.0f).epsilon(0.05));
    world.queue_input("car", "MoveForwards", "", 0, kNoEntity, kNoEntity); // The same way: nothing.
    world.advance(0.6);
    CHECK(count(scripts, "key()") == 1);
    CHECK(count(scripts, "k1()") == 1);
    world.advance(1.2);
    CHECK(count(scripts, "end()") == 1); // k3 is no keyframe: the line ends at k2.
    CHECK(at()[1] == doctest::Approx(100.0f));
    world.queue_input("car", "SetSpeed", "200", 0, kNoEntity, kNoEntity);
    world.queue_input("car", "MoveBackwards", "", 0, kNoEntity, kNoEntity);
    world.advance(1.2);
    CHECK(count(scripts, "begin()") == 1);
    CHECK(at()[0] == doctest::Approx(0.0f));
}

TEST_CASE("prop_clockhand: turned by its timer's time gone, once round over units_per_rot") {
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "hud_timer" "targetname" "t" "count_time" "240" "count_type" "-1" }
{ "classname" "prop_clockhand" "targetname" "hand" "origin" "0 0 0" "angles" "0 0 0" "timer_entity" "t"
  "units_per_rot" "240" "rotational_axis" "1" }
)"));
    world.start();
    world.queue_input("t", "RestartTimer", "", 0, kNoEntity, kNoEntity);
    world.advance(60.0);
    const auto& motion = world.entity(world.find_by_name("hand").front())->motion();
    REQUIRE(motion);
    // A quarter turn about z (yaw): +x goes to +y.
    const formats::Vec3 p = motion->apply({10, 0, 0});
    CHECK(p[0] == doctest::Approx(0.0f).epsilon(0.02));
    CHECK(p[1] == doctest::Approx(10.0f).epsilon(0.02));
}

TEST_CASE("Werewolf hints and zones: the map's 132 hints by type; the platform zone reports the player on it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sp_observatory_2");
    World& w = session.world();
    int hints = 0, disabled = 0;
    const WerewolfHint* death = nullptr;
    for (const EntityId id : w.find_by_class("info_node_werewolf_hint")) {
        const auto* h = dynamic_cast<const WerewolfHint*>(w.entity(id));
        REQUIRE(h);
        ++hints;
        disabled += h->enabled() ? 0 : 1;
        if (h->targetname() == "death_hint") {
            death = h;
        }
    }
    CHECK(hints == 132);
    // (44 by StartHintDisabled; 32 start hidden, 16 of them not among the 44.)
    CHECK(disabled == 60);
    REQUIRE(death);
    CHECK(death->type() == WerewolfHintType::DeathSequence);
    CHECK(death->target_name() == "death_hint_endpoint");
    // The telescope platform's zone (zone_type 3).
    const WerewolfZone* platform = nullptr;
    for (const EntityId id : w.find_by_class("trigger_werewolf_zone")) {
        const auto* z = dynamic_cast<const WerewolfZone*>(w.entity(id));
        REQUIRE(z);
        if (z->zone_type() == 3) {
            platform = z;
        }
    }
    REQUIRE(platform);
    CHECK(in_brush(w, platform->id(), {-262.0f, 214.0f, 285.0f}));
    Player& player = *w.player();
    REQUIRE(player.teleport(w, {-262.0f, 214.0f, 262.0f}));
    player.move(w, UserCommand{}, 0.05f);
    w.advance(0.1);
    CHECK((platform->reports() & werewolf_zone::PlayerOnPlatform) != 0);
    REQUIRE(player.teleport(w, {-262.0f, 600.0f, 262.0f}));
    player.move(w, UserCommand{}, 0.05f);
    w.advance(0.1);
    CHECK((platform->reports() & werewolf_zone::PlayerOnPlatform) == 0);
}

TEST_CASE("Werewolf: unhidden, it hunts and strikes the player; hurt to death it plays the crush's finale and its outputs") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sp_observatory_2");
    World& w = session.world();
    Player& player = *w.player();
    game::NpcActions actions(fs);
    game::Werewolf werewolf(fs);
    werewolf.reset("sp_observatory_2");
    REQUIRE(werewolf.graph());
    const EntityId wolf = w.find_by_name("werewolf").front();
    std::mt19937 rng(1);
    float t = 0;
    std::vector<game::NpcBlow> blows;
    const auto step = [&](float seconds) {
        for (float s = 0; s < seconds; s += 0.05f) {
            t += 0.05f;
            w.advance(0.05);
            for (const game::NpcBlow& b : werewolf.update(w, actions, player, t, 0.05f, rng, {})) {
                blows.push_back(b);
            }
            actions.update(w, t);
        }
    };
    step(0.5f);
    CHECK(werewolf.doing(wolf) == game::Werewolf::Doing::None); // Hidden until the cutscene's end.
    w.queue_input("werewolf", "ScriptUnhide", "", 0, kNoEntity, kNoEntity);
    // The player 150 units in front of it, where it was staged.
    const formats::Vec3 at = w.entity(wolf)->position();
    REQUIRE(player.teleport(w, {at[0] + 150.0f, at[1], at[2] + 4.0f}));
    step(3.0f);
    CHECK(werewolf.doing(wolf) != game::Werewolf::Doing::None);
    CHECK_FALSE(blows.empty());
    // Ordinary damage hurts and kills it (the original refuses it all).
    const Character* c = w.character(wolf);
    REQUIRE(c);
    const int before = player.character()->current("Experience");
    CHECK(c->current("Max_Health") == 80); // The Werewolf template, which its Spawn forces.
    CHECK(w.hurt_npc(wolf, 50.0f, 0, player.id()) == false);
    CHECK(hit_points(*c) < c->current("Max_Health"));
    CHECK(w.hurt_npc(wolf, 100.0f, 0, player.id()));
    step(0.2f);
    CHECK(werewolf.doing(wolf) == game::Werewolf::Doing::Finale);
    step(7.0f);
    CHECK(werewolf.doing(wolf) == game::Werewolf::Doing::Dead);
    CHECK(player.character()->current("Experience") > before); // OnFinishCrushAnimation: AwardExp Alliance04.
    CHECK_FALSE(w.entity(wolf)->removed());
}

TEST_CASE("Werewolf: the trap. The player on the platform with the doors open: it reaches in at the death hint; closing them crushes it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sp_observatory_2");
    World& w = session.world();
    Player& player = *w.player();
    game::NpcActions actions(fs);
    game::Werewolf werewolf(fs);
    werewolf.reset("sp_observatory_2");
    const EntityId wolf = w.find_by_name("werewolf").front();
    std::mt19937 rng(2);
    float t = 0;
    const auto step = [&](float seconds) {
        for (float s = 0; s < seconds; s += 0.05f) {
            t += 0.05f;
            player.move(w, UserCommand{}, 0.05f);
            w.advance(0.05);
            werewolf.update(w, actions, player, t, 0.05f, rng, {});
            actions.update(w, t);
        }
    };
    w.queue_input("werewolf", "ScriptUnhide", "", 0, kNoEntity, kNoEntity);
    REQUIRE(player.teleport(w, {-200.0f, 260.0f, 258.0f})); // On the telescope platform.
    w.entity(wolf)->place(w, {-90.0f, 460.0f, 258.0f}, 232.0f); // On the ledge by the doors.
    // The doors opened (as the lever would: ToggleMovement to both).
    w.queue_input("rotdoor1", "ToggleMovement", "", 0, kNoEntity, kNoEntity);
    w.queue_input("rotdoor2", "ToggleMovement", "", 0, kNoEntity, kNoEntity);
    step(4.5f);
    CHECK(w.entity(wolf)->value("door_state") == "2");
    CHECK(game::Werewolf::doors_open_enough(w, 2));
    // It goes to the death hint and reaches in.
    bool reaching = false;
    for (int i = 0; i < 300 && !reaching; ++i) {
        step(0.05f);
        const auto* p = actions.playing(wolf);
        reaching = werewolf.doing(wolf) == game::Werewolf::Doing::DeathHint && p && p->sequence == "death_attack";
    }
    REQUIRE(reaching);
    // Closing the doors on it: the crush.
    w.queue_input("rotdoor1", "ToggleMovement", "", 0, kNoEntity, kNoEntity);
    w.queue_input("rotdoor2", "ToggleMovement", "", 0, kNoEntity, kNoEntity);
    step(0.3f);
    CHECK(werewolf.doing(wolf) == game::Werewolf::Doing::Finale);
    CHECK(dead(*w.character(wolf)));
}

TEST_CASE("func_breakable: damage off its health, OnHealthChanged and OnBreak; its filter; Break; gone 0.1 s later") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "func_breakable" "targetname" "box" "health" "10" "material" "1" "spawnflags" "256"
  "OnHealthChanged" ",,,0,-1,changed()," "OnBreak" ",,,0,-1,broke()," }
{ "classname" "func_breakable" "targetname" "stairs" "health" "1" "material" "1" "dmg_filter_name" "only_wolf"
  "OnBreak" ",,,0,-1,stairs()," }
{ "classname" "filter_activator_class" "targetname" "only_wolf" "filterclass" "npc_VWerwolf" "Negated" "0" }
)"),
                &scripts);
    world.start();
    const EntityId box = world.find_by_name("box").front();
    const EntityId stairs = world.find_by_name("stairs").front();
    CHECK(world.entity(box)->breakable());
    CHECK(world.damage(box, {4.0f, 0, {0, 0, 0}, kNoEntity}));
    world.advance(0.01);
    CHECK(count(scripts, "changed()") == 1);
    CHECK(count(scripts, "broke()") == 0);
    CHECK(world.damage(box, {7.0f, 0, {0, 0, 0}, kNoEntity}));
    world.advance(0.01);
    CHECK(count(scripts, "broke()") == 1);
    world.advance(0.2);
    CHECK(world.entity(box)->removed());
    // The misspelt class in the stairs' filter refuses everyone: only Break breaks them.
    world.damage(stairs, {5.0f, 0, {0, 0, 0}, kNoEntity});
    world.advance(0.01);
    CHECK(count(scripts, "stairs()") == 0);
    world.queue_input("stairs", "Break", "", 0, kNoEntity, kNoEntity);
    world.advance(0.01);
    CHECK(count(scripts, "stairs()") == 1);
}

TEST_CASE("Werewolf: unseen by the player for 4 s it teleports out, and in again at a hint 2 s later") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sp_observatory_2");
    World& w = session.world();
    Player& player = *w.player();
    game::NpcActions actions(fs);
    game::Werewolf werewolf(fs);
    werewolf.reset("sp_observatory_2");
    const EntityId wolf = w.find_by_name("werewolf").front();
    std::mt19937 rng(3);
    float t = 0;
    std::vector<std::string> log;
    const auto step = [&](float seconds) {
        for (float s = 0; s < seconds; s += 0.05f) {
            t += 0.05f;
            w.advance(0.05);
            werewolf.update(w, actions, player, t, 0.05f, rng, {});
            actions.update(w, t);
            for (std::string& line : werewolf.take_log()) {
                log.push_back(std::move(line));
            }
        }
    };
    w.queue_input("werewolf", "ScriptUnhide", "", 0, kNoEntity, kNoEntity);
    // The player far off, looking away from it.
    const formats::Vec3 at = w.entity(wolf)->position();
    REQUIRE(player.teleport(w, {at[0] + 600.0f, at[1], at[2] + 4.0f}));
    UserCommand away;
    away.yaw = 0.0f; // Along +x, away from the werewolf.
    player.move(w, away, 0.01f);
    bool out = false, in = false, gone = true;
    for (int i = 0; i < 400 && !(out && in); ++i) {
        step(0.05f);
        out = out || werewolf.doing(wolf) == game::Werewolf::Doing::Out;
        if (werewolf.doing(wolf) == game::Werewolf::Doing::Out) {
            // Out, it is not drawn (CBaseEntity::Hide), yet takes inputs.
            gone = gone && w.entity(wolf)->hidden() && !w.entity(wolf)->script_hidden();
        }
        in = in || (out && werewolf.doing(wolf) != game::Werewolf::Doing::Out && !w.entity(wolf)->hidden());
        player.move(w, away, 0.01f);
    }
    CHECK(out);
    CHECK(gone);
    CHECK(in);
}

TEST_CASE("Map fixes: after the crush both telescope doors stop; breaking one skylight shows only its own broken model") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sp_observatory_2");
    World& w = session.world();
    // The skylights' broken models: one name each.
    REQUIRE(w.find_by_name("skylight_1_damaged").size() == 1);
    REQUIRE(w.find_by_name("skylight_2_damaged").size() == 1);
    CHECK(w.find_by_name("skylight_damaged").empty());
    w.queue_input("skylight_1_relay", "Trigger", "", 0, kNoEntity, kNoEntity);
    w.advance(0.1);
    CHECK_FALSE(w.entity(w.find_by_name("skylight_1_damaged").front())->hidden());
    CHECK(w.entity(w.find_by_name("skylight_2_damaged").front())->hidden());
    // The crush's outputs stop both doors: open them, then fire the finale's output.
    w.queue_input("rotdoor1", "ToggleMovement", "", 0, kNoEntity, kNoEntity);
    w.queue_input("rotdoor2", "ToggleMovement", "", 0, kNoEntity, kNoEntity);
    w.advance(1.0);
    const EntityId wolf = w.find_by_name("werewolf").front();
    w.entity(wolf)->fire_output(w, "OnBeginCrushAnimation", kNoEntity);
    w.advance(3.0);
    const formats::Vec3 a1 = w.entity(w.find_by_name("rotdoor1").front())->position();
    const formats::Vec3 a2 = w.entity(w.find_by_name("rotdoor2").front())->position();
    w.advance(5.0);
    const formats::Vec3 b1 = w.entity(w.find_by_name("rotdoor1").front())->position();
    const formats::Vec3 b2 = w.entity(w.find_by_name("rotdoor2").front())->position();
    CHECK(std::hypot(b1[0] - a1[0], b1[1] - a1[1]) < 0.01f);
    CHECK(std::hypot(b2[0] - a2[0], b2[1] - a2[1]) < 0.01f);
}

TEST_CASE("Map fixes: after the crush the cutscene's queued car call no longer reverses the car") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sp_observatory_2");
    World& w = session.world();
    const EntityId wolf = w.find_by_name("werewolf").front();
    const EntityId car = w.find_by_name("tram_mover").front();
    w.advance(15.0); // The arrival ride ends at the station.
    // The cutscene's call, queued ahead; then the crush.
    w.queue_input("tram_to_station", "Trigger", "", 20.0, kNoEntity, kNoEntity);
    w.entity(wolf)->fire_output(w, "OnBeginCrushAnimation", kNoEntity);
    w.advance(2.0);
    // The player boards: the car leaves.
    w.queue_input("tram_mover", "MoveBackwards", "", 0, kNoEntity, kNoEntity);
    w.advance(10.0);
    const float leaving = w.entity(car)->position()[0];
    w.advance(15.0); // Past the queued call.
    CHECK(w.entity(car)->position()[0] > leaving); // Still going out (towards +x), not back.
}

TEST_CASE("Map fixes: the countdown hides 5 s after it runs out; the stairs break only to the werewolf, and only with the player on them") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sp_observatory_2");
    World& w = session.world();
    // The countdown route: shown and restarted by the cutscene, it runs out
    // and tram_timer_complete hides it 5 s later (its alpha then fades).
    const EntityId timer = w.find_by_name("tram_timer").front();
    const auto shown = [&] {
        for (const HudTimerReading& r : hud_timers(w)) {
            if (r.id == timer) {
                return r.shown;
            }
        }
        return false;
    };
    w.queue_input("tram_timer", "RestartTimer", "", 0, kNoEntity, kNoEntity);
    w.queue_input("tram_timer", "Show", "", 0, kNoEntity, kNoEntity);
    w.advance(241.0);
    CHECK(shown());
    w.advance(5.0);
    CHECK_FALSE(shown());

    // The stairs' filter names the werewolf's class; their first zone makes
    // them undamageable as the player leaves, not as the player arrives.
    const EntityId wolf = w.find_by_name("werewolf").front();
    const EntityId stairs = w.find_by_name("breakable_stairs_brush_1").front();
    const Entity* filter = w.entity(w.find_by_name("filter_werewolf_class").front());
    CHECK(filter->value("filterclass") == "npc_VWerewolf");
    const Entity* zone = w.entity(w.find_by_name("breakable_stairs_trigger_1").front());
    CHECK(zone->output_connections("OnEndTouch") == 1);
    CHECK(zone->output_connections("OnStartTouch") == 1);
    CHECK(w.entity(w.find_by_name("breakable_stairs_hint_3").front())->value("target_name") ==
          "breakable_stairs_endpoint_3");
    // Not damageable (the player off them): a werewolf's blow does nothing.
    w.queue_input("breakable_stairs_brush_1", "SetDamageable", "0", 0, kNoEntity, kNoEntity);
    w.advance(0.1);
    w.entity(stairs)->take_damage(w, Entity::Damage{5.0f, 0, {}, wolf});
    w.advance(0.2);
    REQUIRE(w.entity(stairs));
    CHECK_FALSE(w.entity(stairs)->removed());
    // Damageable (the player on them): anyone else's blow does nothing, the
    // werewolf's breaks them, and the third stairs' break kills its zone.
    w.queue_input("breakable_stairs_brush_1", "SetDamageable", "1", 0, kNoEntity, kNoEntity);
    w.advance(0.1);
    w.entity(stairs)->take_damage(w, Entity::Damage{5.0f, 0, {}, kNoEntity});
    w.advance(0.2);
    CHECK_FALSE(w.entity(stairs)->removed());
    w.entity(stairs)->take_damage(w, Entity::Damage{5.0f, 0, {}, wolf});
    w.advance(0.2);
    CHECK(w.entity(stairs)->removed());
    const EntityId zone3 = w.find_by_name("breakable_stairs_trigger_3").front();
    w.queue_input("breakable_stairs_brush_3", "Break", "", 0, kNoEntity, kNoEntity);
    w.advance(0.2);
    CHECK(w.entity(zone3)->removed());
}
