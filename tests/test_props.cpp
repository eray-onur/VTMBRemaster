#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/break_shards.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/triggers.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <string>

using namespace openbl;

namespace {

// A world of the map text, with the inputs its outputs sent counted by the
// name they were sent to ("lamp.TurnOn").
struct Stage {
    formats::BspFile bsp;
    std::unique_ptr<sim::World> world;
    std::map<std::string, int, std::less<>> sent;

    explicit Stage(std::string_view map) {
        bsp.entity_pairs = formats::parse_bsp_entity_pairs(map);
        world = std::make_unique<sim::World>(bsp);
        world->set_trace([this](const sim::TraceEntry& t) {
            if (!t.script) {
                ++sent[std::string(t.target) + "." + std::string(t.input)];
            }
        });
        world->start();
    }
    sim::EntityId id(std::string_view name) const { return world->find_by_name(name).front(); }
    sim::Entity& entity(std::string_view name) const { return *world->entity(id(name)); }
    bool send(std::string_view name, std::string_view input, std::string_view parameter = {}) {
        return world->fire_input(id(name), input, parameter, sim::kNoEntity, sim::kNoEntity);
    }
    void step(double seconds = 0.05) { world->advance(seconds); }
};

} // namespace

TEST_CASE("Props: a switch turns on and off, with its outputs, its skin and its linked switch") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "prop_switch" "targetname" "lever" "model" "models/lever.mdl" "linkedswitch" "twin" "OnUse" "used,Trigger,,0,-1" "OnActivate" "on,Trigger,,0,-1" "OnDeactivate" "off,Trigger,,0,-1" "OnLockedUse" "locked,Trigger,,0,-1" }
{ "classname" "prop_switch" "targetname" "twin" "model" "models/lever.mdl" "OnActivate" "twin_on,Trigger,,0,-1" }
{ "classname" "prop_switch" "targetname" "started" "model" "models/lever.mdl" "spawnflags" "24576" "reset_state" "1" }
)MAP");
    sim::Entity& lever = s.entity("lever");
    CHECK(lever.can_use());
    CHECK_FALSE(lever.is_locked(*s.world));
    CHECK(lever.skin() == 0);
    REQUIRE(lever.animation());
    CHECK(lever.animation()->sequence == "idle_off");
    // Used: OnUse, and it turns on; OnActivate when its sequence has played
    // (at once, the model having none here). Its linked switch turns too.
    CHECK(lever.use(*s.world, sim::kNoEntity));
    CHECK(lever.animation()->sequence == "activate");
    CHECK(lever.animation()->then == "idle_on");
    s.step();
    CHECK(s.sent["used.Trigger"] == 1);
    CHECK(s.sent["on.Trigger"] == 1);
    CHECK(s.sent["twin_on.Trigger"] == 1);
    CHECK(lever.skin() == 1);
    CHECK(s.entity("twin").skin() == 1);
    // Already on: Activate does nothing; Deactivate turns it off without OnUse.
    CHECK(s.send("lever", "Activate"));
    s.step();
    CHECK(s.sent["on.Trigger"] == 1);
    CHECK(s.send("lever", "Deactivate"));
    CHECK(lever.animation()->sequence == "deactivate");
    s.step();
    CHECK(s.sent["off.Trigger"] == 1);
    CHECK(s.sent["used.Trigger"] == 1);
    CHECK(lever.skin() == 0);
    CHECK(s.entity("twin").skin() == 1); // Only using it turns the linked one.
    // Toggle uses it.
    CHECK(s.send("lever", "Toggle"));
    s.step();
    CHECK(s.sent["used.Trigger"] == 2);
    CHECK(s.sent["on.Trigger"] == 2);
    // Locked: only OnLockedUse.
    CHECK(s.send("lever", "Lock"));
    CHECK(lever.is_locked(*s.world));
    lever.use(*s.world, sim::kNoEntity);
    s.step();
    CHECK(s.sent["locked.Trigger"] == 1);
    CHECK(s.sent["used.Trigger"] == 2);
    CHECK(lever.skin() == 1);
    CHECK(s.send("lever", "Unlock"));
    CHECK_FALSE(lever.is_locked(*s.world));
    // Saved on, loaded on.
    formats::KvNode saved;
    lever.save_state(saved);
    s.send("lever", "Deactivate");
    s.step();
    CHECK(lever.skin() == 0);
    lever.load_state(*s.world, saved);
    CHECK(lever.skin() == 1);
    s.send("lever", "Activate"); // On already.
    s.step();
    CHECK(s.sent["on.Trigger"] == 2);

    // Spawnflags: 8192 starts it on, 16384 locked. Entered again, reset_state 1 puts it off.
    sim::Entity& started = s.entity("started");
    CHECK(started.skin() == 1);
    CHECK(started.is_locked(*s.world));
    CHECK(started.animation()->sequence == "idle_on");
    s.world->revisit();
    CHECK(started.skin() == 0);
    CHECK(started.animation()->sequence == "idle_off");
    CHECK(lever.skin() == 1); // No reset_state: as it was left.
    CHECK(s.world->stats().unhandled_inputs.empty());
}

TEST_CASE("Props: a button's states, its lock, and SetState") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "prop_button" "targetname" "call" "model" "models/button.mdl" "locked" "0" "current_state" "0" "max_states" "1" "OnPressed" "pressed,Trigger,,0,-1" "OnSetState1" "dark,Trigger,,0,-1" "OnSetState2" "lit,Trigger,,0,-1" "OnPressedLocked" "refused,Trigger,,0,-1" }
{ "classname" "prop_button" "targetname" "shut" "model" "models/button.mdl" "locked" "1" "max_states" "1" "OnPressed" "pressed2,Trigger,,0,-1" "OnPressedLocked" "refused2,Trigger,,0,-1" }
{ "classname" "prop_button" "targetname" "plain" "model" "models/button.mdl" "max_states" "0" "OnPressed" "pressed3,Trigger,,0,-1" "OnSetState1" "state3,Trigger,,0,-1" }
)MAP");
    sim::Entity& call = s.entity("call");
    CHECK(call.skin() == 0);
    // Pressed: OnPressed, and its next state: lit.
    call.use(*s.world, sim::kNoEntity);
    s.step();
    CHECK(s.sent["pressed.Trigger"] == 1);
    CHECK(s.sent["lit.Trigger"] == 1);
    CHECK(call.skin() == 1);
    // Pressed again: lit again (its state counts from the map's still).
    call.use(*s.world, sim::kNoEntity);
    s.step();
    CHECK(s.sent["lit.Trigger"] == 2);
    CHECK(s.sent["dark.Trigger"] == 0);
    // SetState counts from 1, within the button's states.
    CHECK(s.send("call", "SetState", "1"));
    s.step();
    CHECK(s.sent["dark.Trigger"] == 1);
    CHECK(call.skin() == 0);
    CHECK(s.send("call", "SetState", "7"));
    CHECK(s.send("call", "SetState", "0"));
    s.step();
    CHECK(s.sent["dark.Trigger"] == 3);
    CHECK(s.sent["lit.Trigger"] == 2);
    // The "locked" key locks it; Unlock opens it.
    sim::Entity& shut = s.entity("shut");
    CHECK(shut.is_locked(*s.world));
    shut.use(*s.world, sim::kNoEntity);
    s.step();
    CHECK(s.sent["refused2.Trigger"] == 1);
    CHECK(s.sent["pressed2.Trigger"] == 0);
    CHECK(s.send("shut", "Unlock"));
    shut.use(*s.world, sim::kNoEntity);
    s.step();
    CHECK(s.sent["pressed2.Trigger"] == 1);
    CHECK(s.send("shut", "ToggleLock"));
    CHECK(shut.is_locked(*s.world));
    // A button with no states: pressed, its first; SetState sets nothing.
    s.entity("plain").use(*s.world, sim::kNoEntity);
    CHECK(s.send("plain", "SetState", "1"));
    s.step();
    CHECK(s.sent["pressed3.Trigger"] == 1);
    CHECK(s.sent["state3.Trigger"] == 1);
    CHECK(s.world->stats().unhandled_inputs.empty());
}

TEST_CASE("Props: env_shake asks for shakes; point_teleport moves its target") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "env_shake" "targetname" "near" "origin" "10 20 30" "amplitude" "8" "frequency" "2.5" "duration" "2" "radius" "512" "spawnflags" "4" }
{ "classname" "env_shake" "targetname" "all" "amplitude" "4" "frequency" "50" "duration" "1" "Radius" "256" "spawnflags" "1" }
{ "classname" "env_shake" "targetname" "none" "amplitude" "4" "frequency" "50" "duration" "1" }
{ "classname" "npc_VHumanCombatant" "targetname" "zyg" "origin" "100 0 0" }
{ "classname" "point_teleport" "targetname" "out" "target" "zyg" "origin" "500 600 7" "angles" "0 45 0" }
{ "classname" "point_teleport" "targetname" "sewer" "target" "!Player" "origin" "-700 -500 -1500" "angles" "0 270 0" }
)MAP");
    CHECK(s.send("near", "StartShake"));
    CHECK(s.send("all", "StartShake"));
    CHECK(s.send("none", "StartShake")); // No radius and not global: nobody feels it.
    CHECK(s.send("near", "Amplitude", "16"));
    CHECK(s.send("near", "StartShake"));
    CHECK(s.send("near", "StopShake"));
    const auto shakes = s.world->take_shakes();
    REQUIRE(shakes.size() == 4);
    CHECK(shakes[0].amplitude == 8.0f);
    CHECK(shakes[0].frequency == 2.5f);
    CHECK(shakes[0].duration == 2.0f);
    CHECK(shakes[0].radius == 512.0f);
    CHECK(shakes[0].origin[2] == 30.0f);
    CHECK(shakes[0].in_air);
    CHECK(shakes[1].radius == 0.0f); // Global.
    CHECK_FALSE(shakes[1].in_air);
    CHECK(shakes[2].amplitude == 16.0f);
    CHECK(shakes[3].stop);
    CHECK(s.world->take_shakes().empty());

    // An NPC is put where the teleport stands, facing as it faces.
    CHECK(s.send("out", "Teleport"));
    const formats::Vec3 at = s.entity("zyg").position();
    CHECK(at[0] == doctest::Approx(500.0f));
    CHECK(at[1] == doctest::Approx(600.0f));
    CHECK(at[2] == doctest::Approx(7.0f));
    CHECK(s.entity("zyg").yaw() == doctest::Approx(45.0f));
    // The player too, and its view turns.
    sim::Player& player = s.world->spawn_player();
    CHECK_FALSE(player.take_view_yaw());
    CHECK(s.send("sewer", "Teleport"));
    CHECK(player.feet()[0] == doctest::Approx(-700.0f));
    CHECK(player.feet()[2] == doctest::Approx(-1500.0f));
    const auto yaw = player.take_view_yaw();
    REQUIRE(yaw);
    CHECK(*yaw == doctest::Approx(270.0f));
    CHECK_FALSE(player.take_view_yaw());
    CHECK(s.world->stats().unhandled_inputs.empty());
}

TEST_CASE("Props integration: a Santa Monica manhole takes the player down to the sewer") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sm_hub_1");
    sim::World& world = session.world();
    sim::Player& player = world.spawn_player();
    const sim::EntityId manhole = world.find_by_name("ManholeA3_street").front();
    sim::Entity& cover = *world.entity(manhole);
    const sim::Entity& below = *world.entity(world.find_by_name("sewerA3_sewer").front());
    // Its sequences, from its model: a second to open, a second to close.
    CHECK(world.sequence_seconds(cover.value("model"), "activate").value_or(0) == doctest::Approx(1.0f));
    CHECK(world.sequence_seconds(cover.value("model"), "DEACTIVATE").value_or(0) == doctest::Approx(1.0f));
    CHECK_FALSE(world.sequence_seconds(cover.value("model"), "no_such_sequence"));
    CHECK(world.sequence_loops("models/scenery/plants/palmtree/palmtree.mdl", "idle"));
    session.advance(0.5);
    const formats::Vec3 street = player.feet();
    REQUIRE(cover.use(world, player.id()));
    REQUIRE(cover.animation());
    CHECK(cover.animation()->sequence == "activate");
    CHECK(cover.animation()->seconds == doctest::Approx(1.0f));
    session.advance(0.9);
    CHECK(player.feet()[2] == doctest::Approx(street[2]).epsilon(0.01)); // The cover still opening.
    CHECK(cover.skin() == 0);
    session.advance(0.2);
    // Open: OnActivate teleports the player to the sewer under it.
    CHECK(cover.skin() == 1);
    const formats::Vec3 down = below.origin();
    CHECK(std::hypot(player.feet()[0] - down[0], player.feet()[1] - down[1]) < 1.0f);
    CHECK(std::abs(player.feet()[2] - down[2]) < 65.0f);
    CHECK(down[2] < street[2] - 500.0f);
    const auto yaw = player.take_view_yaw();
    REQUIRE(yaw);
    CHECK(*yaw == doctest::Approx(below.yaw()));
    // A second later it toggles itself shut again.
    session.advance(1.0);
    CHECK(cover.animation()->sequence == "deactivate");
    session.advance(1.1);
    CHECK(cover.skin() == 0);
}

TEST_CASE("Props integration: the Ocean House dryer pops open, and says when it has") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sm_oceanhouse_2");
    sim::World& world = session.world();
    session.advance(0.5);
    const sim::EntityId dryer = world.find_by_name("dryer").front();
    const sim::Entity& e = *world.entity(dryer);
    const sim::Entity& container = *world.entity(world.find_by_name("dryer_container").front());
    CHECK(container.hidden());
    CHECK_FALSE(e.hidden());
    // A sequence its model lacks does nothing.
    CHECK(world.fire_input(dryer, "SetAnimation", "no_such", sim::kNoEntity, sim::kNoEntity));
    CHECK_FALSE(e.animation());
    CHECK(world.fire_input(dryer, "SetAnimation", "pop", sim::kNoEntity, sim::kNoEntity));
    REQUIRE(e.animation());
    CHECK(e.animation()->sequence == "pop");
    CHECK(e.animation()->seconds == doctest::Approx(2.933f).epsilon(0.01));
    session.advance(2.8);
    CHECK(container.hidden());
    session.advance(0.3);
    // OnAnimationDone: the dryer gives way to its container.
    CHECK_FALSE(container.hidden());
    CHECK(e.hidden());
}

TEST_CASE("Props: an ornament is worn by its owner, or by nobody") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "npc_VHumanCombatant" "targetname" "romero" "origin" "0 0 0" }
{ "classname" "npc_VHumanCombatant" "targetname" "bach" "origin" "100 0 0" }
{ "classname" "prop_dynamic_ornament" "targetname" "shotgun" "model" "models/w_m_m37.mdl" "InitialOwner" "romero" }
{ "classname" "prop_dynamic_ornament" "targetname" "detonator" "model" "models/detonator.mdl" }
{ "classname" "prop_dynamic_ornament" "targetname" "orphan" "model" "models/sign.mdl" "InitialOwner" "nobody" }
{ "classname" "prop_dynamic" "targetname" "crate" "model" "models/crate.mdl" }
)MAP");
    CHECK(s.entity("shotgun").worn_by() == s.id("romero"));
    CHECK(s.entity("detonator").worn_by() == sim::kNoEntity);
    CHECK(s.entity("crate").worn_by() == sim::kNoEntity);
    // Its owner not found: it removes itself.
    CHECK(s.world->find_by_name("orphan").empty());
    CHECK(s.send("detonator", "SetParent", "bach"));
    CHECK(s.send("detonator", "SetAttached", "bach"));
    CHECK(s.entity("detonator").worn_by() == s.id("bach"));
    formats::KvNode saved;
    s.entity("detonator").save_state(saved);
    CHECK(s.send("detonator", "Detach"));
    CHECK(s.entity("detonator").worn_by() == sim::kNoEntity);
    s.entity("detonator").load_state(*s.world, saved);
    CHECK(s.entity("detonator").worn_by() == s.id("bach"));
    // A sequence the model lacks (here: no model to read) changes nothing.
    CHECK(s.send("crate", "SetAnimation", "open"));
    CHECK_FALSE(s.entity("crate").animation());
    CHECK(s.world->stats().unhandled_inputs.empty());
}

TEST_CASE("Props integration: the cemetery's gate, its bats, and Romero's shotgun") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("hw_cemetery_1");
    sim::World& world = session.world();
    const sim::Entity& shotgun = *world.entity(world.find_by_name("romero_shotgun").front());
    CHECK(shotgun.worn_by() == world.find_by_name("romero").front());
    // Props with a LoopSequence start it within a second of the map.
    session.advance(1.0);
    int looping = 0;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (e && e->classname() == "prop_dynamic" && e->animation() && e->animation()->loops) {
            CHECK(formats::iequals(e->animation()->sequence, e->value("LoopSequence")));
            ++looping;
        }
    }
    CHECK(looping >= 1); // The bats.
    // The north gate breaks: shown, then half a second on its "bang", 1.467 s long, held at its end.
    const sim::Entity& gate = *world.entity(world.find_by_name("gate_north_break").front());
    CHECK_FALSE(gate.animation());
    world.fire_input(world.find_by_name("Relay_north_gate_break").front(), "Trigger", "", sim::kNoEntity, sim::kNoEntity);
    session.advance(0.6);
    REQUIRE(gate.animation());
    CHECK(gate.animation()->sequence == "bang");
    CHECK(gate.animation()->seconds == doctest::Approx(1.467f).epsilon(0.01));
    CHECK_FALSE(gate.animation()->loops);
    CHECK(gate.animation()->then.empty());
    CHECK_FALSE(gate.hidden());
}

// (The hub's prophet_trigger volumes, for clients and NPCs, are set off by
// the prophet himself as the map starts, and disable themselves.)
TEST_CASE("Triggers integration: NPCs touch the triggers that let them") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sm_hub_1");
    sim::World& world = session.world();
    std::map<std::string, int, std::less<>> sent;
    int scripts = 0;
    world.set_trace([&](const sim::TraceEntry& t) {
        if (t.script) {
            scripts += t.input == "prostituteInit()";
        } else {
            ++sent[std::string(t.target) + "." + std::string(t.input)];
        }
    });
    session.advance(1.0);
    const int inits = scripts;
    // A place to stand in a trigger's volume (its brushes need not fill its box).
    const auto spot_in = [&](sim::EntityId trigger) {
        const sim::Entity& t = *world.entity(trigger);
        const auto index = static_cast<std::size_t>(std::atoi(std::string(t.value("model")).c_str() + 1));
        const auto& m = world.bsp().models[index];
        const formats::Vec3 o = t.origin();
        const sim::Transform pose = sim::Transform::translate(o);
        for (float x = m.mins[0] + 20; x < m.maxs[0]; x += 40) {
            for (float y = m.mins[1] + 20; y < m.maxs[1]; y += 40) {
                const formats::Vec3 p{o[0] + x, o[1] + y, o[2] + m.mins[2] + 2.0f};
                if (world.collision().trace_moved(index, pose, p, p, sim::kNpcHullMins, sim::kNpcHullMaxs, sim::contents::Any).start_solid) {
                    return p;
                }
            }
        }
        FAIL("no spot in the trigger");
        return o;
    };
    // Two NPCs: the patrol cop, and one of the street's prostitutes.
    sim::Entity& cop = *world.entity(world.find_by_name("patrol_cop").front());
    const auto girls = world.find_by_name("prostitut*");
    REQUIRE_FALSE(girls.empty());
    sim::Entity& girl = *world.entity(girls.front());
    const formats::Vec3 cop_home = cop.position();
    // A trigger filtered to the prostitutes' names: the cop does not pass, a prostitute does.
    const formats::Vec3 corner = spot_in(world.find_by_name("trigger_prostitute_3").front());
    cop.place(world, corner, 0.0f);
    session.advance(0.05);
    CHECK(scripts == inits);
    cop.place(world, cop_home, 0.0f);
    girl.place(world, corner, 0.0f);
    session.advance(0.05);
    CHECK(scripts == inits + 1);
    // OnStartTouch is for entering: standing there fires no more; out and in again does.
    session.advance(2.5);
    CHECK(scripts == inits + 1);
    girl.place(world, cop_home, 0.0f);
    session.advance(0.05);
    girl.place(world, corner, 0.0f);
    session.advance(0.05);
    CHECK(scripts == inits + 2);
    // Hidden, she is not there: the touch ends; shown again, it starts anew.
    world.fire_input(girl.id(), "ScriptHide", "", sim::kNoEntity, sim::kNoEntity);
    session.advance(0.05);
    world.fire_input(girl.id(), "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity);
    session.advance(0.05);
    CHECK(scripts == inits + 3);
}

TEST_CASE("Lights: a switchable light's pattern") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "light" "targetname" "flame" "style" "33" }
{ "classname" "light_spot" "targetname" "sconce" "style" "34" "pattern" "mz" }
)MAP");
    sim::World& w = *s.world;
    CHECK(w.light_pattern(33).empty());
    CHECK(w.light_style_value(33, 0.0) == 1.0f);
    CHECK(w.light_pattern(34) == "mz"); // From its key.
    CHECK(s.send("flame", "SetPattern", "mtoz"));
    CHECK(w.light_pattern(33) == "mtoz");
    // Ten letters a second: 'm' as lit, 'z' 25/12 of it, round again.
    CHECK(w.light_style_value(33, 0.0) == doctest::Approx(1.0f));
    CHECK(w.light_style_value(33, 0.1) == doctest::Approx(19.0f / 12.0f));
    CHECK(w.light_style_value(33, 0.25) == doctest::Approx(14.0f / 12.0f));
    CHECK(w.light_style_value(33, 0.3) == doctest::Approx(25.0f / 12.0f));
    CHECK(w.light_style_value(33, 0.4) == doctest::Approx(1.0f));
    CHECK(s.send("flame", "SetPattern", "a"));
    CHECK(w.light_style_value(33, 5.0) == 0.0f);
    // Off is off, whatever its pattern; on again, the pattern is still its.
    CHECK(s.send("sconce", "TurnOff"));
    CHECK(w.light_style_value(34, 0.1) == 0.0f);
    CHECK(s.send("sconce", "TurnOn"));
    CHECK(w.light_style_value(34, 0.1) == doctest::Approx(25.0f / 12.0f));
    // Saved and loaded with the world.
    formats::KvNode saved;
    w.save_state(saved);
    s.send("sconce", "SetPattern", "m");
    w.load_state(saved);
    CHECK(w.light_pattern(34) == "mz");
    CHECK(w.light_pattern(33) == "a");
    CHECK(w.stats().unhandled_inputs.empty());
}

TEST_CASE("Lights: FadeToPattern walks a letter at a time, then plays the pattern") {
    Stage s(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "light" "targetname" "room" "style" "53" "spawnflags" "1" "pattern" "a" "fade_time" ".05" }
)MAP");
    sim::World& w = *s.world;
    CHECK_FALSE(w.light_style_on(53)); // Starts dark.
    CHECK(s.send("room", "FadeToPattern", "m"));
    CHECK(w.light_style_on(53)); // On at once.
    s.step(0.001);
    CHECK(w.light_pattern(53) == "b"); // The first step comes straight away.
    s.step(0.3);
    const char mid = w.light_pattern(53).empty() ? '?' : w.light_pattern(53)[0];
    CHECK(mid > 'b');
    CHECK(mid < 'm');
    s.step(0.5);
    CHECK(w.light_pattern(53) == "m"); // Twelve steps, 0.6 s.
    // Dark at once, then up again into a flicker.
    CHECK(s.send("room", "SetPattern", "a"));
    CHECK(w.light_pattern(53) == "a");
    CHECK(s.send("room", "FadeToPattern", "mmnmmommommnonmmonqnmmo"));
    // Saved halfway, the fade carries on after loading.
    s.step(0.2);
    formats::KvNode saved;
    w.save_state(saved);
    s.step(1.0);
    CHECK(w.light_pattern(53) == "mmnmmommommnonmmonqnmmo");
    w.load_state(saved);
    CHECK(w.light_pattern(53).size() == 1);
    s.step(1.0);
    CHECK(w.light_pattern(53) == "mmnmmommommnonmmonqnmmo");
    CHECK(w.stats().unhandled_inputs.empty());
}

TEST_CASE("Triggers integration: the Ocean House dryer pops when looked at; disciplines end for a scene") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sm_oceanhouse_2");
    sim::World& world = session.world();
    sim::Player& player = world.spawn_player();
    session.advance(0.5);
    const sim::Entity& dryer = *world.entity(world.find_by_name("dryer").front());
    const sim::EntityId look_id = world.find_by_name("HeadInDryer_Triggers").front();
    const sim::Entity& look = *world.entity(look_id);
    REQUIRE(look.classname() == "trigger_look");
    const float seconds = look.number("LookTime");
    const sim::Entity& target = *world.entity(world.find(look.value("target")).front());
    // A place to stand in its volume.
    const auto index = static_cast<std::size_t>(std::atoi(std::string(look.value("model")).c_str() + 1));
    const auto& m = world.bsp().models[index];
    const formats::Vec3 o = look.origin();
    bool placed = false;
    for (float x = m.mins[0] + 8; x < m.maxs[0] && !placed; x += 16) {
        for (float y = m.mins[1] + 8; y < m.maxs[1] && !placed; y += 16) {
            const formats::Vec3 p{o[0] + x, o[1] + y, o[2] + m.mins[2] + 1.0f};
            if (player.teleport(world, p) &&
                world.collision().trace_moved(index, sim::Transform::translate(o), player.feet(), player.feet(), player.mins(),
                                              player.maxs(), sim::contents::Any).start_solid) {
                placed = true;
            }
        }
    }
    REQUIRE(placed);
    // Hidden until the map shows it: nothing to look at yet.
    CHECK(look.hidden());
    // Looking for `time` along the line to the target (or straight away from it).
    const auto look_for = [&](double time, bool away) {
        for (double t = 0; t < time; t += 0.05) {
            const formats::Vec3 eye = player.eye(), at = target.position();
            const float dx = at[0] - eye[0], dy = at[1] - eye[1], dz = at[2] - eye[2];
            sim::UserCommand cmd;
            cmd.yaw = std::atan2(dy, dx) * 57.29578f + (away ? 180.0f : 0.0f);
            cmd.pitch = away ? 0.0f : -std::atan2(dz, std::hypot(dx, dy)) * 57.29578f;
            player.move(world, cmd, 0.05f);
            world.update_touches();
            session.advance(0.05);
        }
    };
    look_for(seconds + 0.5, false);
    CHECK_FALSE(dryer.animation());
    world.fire_input(look_id, "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity);
    look_for(seconds + 1.0, true);
    CHECK_FALSE(dryer.animation());
    look_for(std::max(seconds - 0.15, 0.0), false);
    CHECK_FALSE(dryer.animation()); // Not long enough yet.
    look_for(0.4, false);
    REQUIRE(dryer.animation());
    CHECK(dryer.animation()->sequence == "pop");
    if (look.spawnflags() & 128) {
        CHECK(look.removed()); // Once.
    }

    // RemoveDisciplinesNow, as the scenes' events_player entities are sent it, and scripts send the player.
    sim::Character& c = *player.character();
    c.set("Fortitude", 2);
    c.set("BloodPool", 10);
    sim::activate_discipline(c, "Fortitude");
    REQUIRE(sim::active_disciplines(c).size() == 1);
    CHECK(world.fire_input(player.id(), "RemoveDisciplinesNow", "", sim::kNoEntity, sim::kNoEntity));
    CHECK(sim::active_disciplines(c).empty());
}

TEST_CASE("Props integration: Gallery Noir's paintings cut in order summon the guardian; out of order they heal") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    REQUIRE(session.scripts().exec("G.Jeanette_Quest = 1"));
    session.start("sm_gallery_1");
    sim::World& world = session.world();
    sim::Player& player = world.spawn_player();
    session.advance(0.5);
    auto painting = [&](int i) { return world.find_by_name("painting_" + std::to_string(i)).front(); };
    REQUIRE_FALSE(world.entity(painting(0))->hidden()); // Hung by paintingsInGallery.
    auto cut = [&](int i) {
        return world.damage(painting(i), {10.0f, 4 /* DMG_SLASH */, player.position(), player.id()});
    };
    // Fists do nothing to them.
    player.set_active_weapon("item_w_unarmed");
    CHECK_FALSE(cut(0));
    CHECK(world.entity(painting(0))->skin() == 0);
    player.set_active_weapon("item_w_knife");
    // Out of order: painting 1 (the script's 2) before 0: they heal and the
    // player loses blood.
    const int blood = player.character()->current("BloodPool");
    CHECK(cut(0));
    CHECK(world.entity(painting(0))->skin() == 1); // Its damaged_skin.
    CHECK(cut(1));
    session.advance(0.1);
    CHECK(world.entity(painting(0))->skin() == 0); // painting_healer.
    CHECK(world.entity(painting(1))->skin() == 10);
    CHECK(player.character()->current("BloodPool") == blood - 1);
    // In order (the script's numbers: painting_0, _1 is 2, _2 is 3, _3 is 1).
    for (const int i : {0, 3, 1, 2}) {
        CHECK(cut(i));
        session.advance(0.1);
    }
    CHECK(player.character()->current("BloodPool") == blood - 1);
    // summon_relay: the guardian shows after 10 s.
    const sim::EntityId guardian = world.find_by_name("BloodGuardian").front();
    session.advance(11.0);
    CHECK_FALSE(world.entity(guardian)->hidden());
    // SetBloodShieldDiscipline 1 (at 10.1 s): Blood Shield cast on itself,
    // its own hit table's 300 buffer, half of each damage taken by it.
    sim::Character& sheet = *world.character(guardian);
    CHECK(sheet.current("HealthBuffer") == 300);
    CHECK(sheet.health_buffer_block_percent == 50);
    CHECK(sim::impact_blood_shield(sheet));
    const int health = sim::hit_points(sheet);
    world.hurt_npc(guardian, 100.0f, 0, player.id());
    CHECK(sheet.current("HealthBuffer") == 250);
    CHECK(sim::hit_points(sheet) == health - 50);
    // Spent, it stops soaking but still shows the shield (Forced_BloodShield).
    for (int i = 0; i < 5 && sheet.current("HealthBuffer") > 0; ++i) {
        sim::heal(sheet, 10000);
        world.hurt_npc(guardian, 200.0f, 0, player.id());
    }
    CHECK(sheet.current("HealthBuffer") <= 0);
    session.advance(0.1); // The shield's hit ends with its buffer (its OnEnd).
    CHECK(sheet.health_buffer_block_percent == 0);
    CHECK_FALSE(world.discipline_hits().on(guardian));
    CHECK(sim::impact_blood_shield(sheet));
    for (const auto& [input, count] : world.stats().unhandled_inputs) {
        MESSAGE("unhandled: " << input);
    }
}

TEST_CASE("Doors integration: a door with knobs opens through them without \"use opens\" (Ocean House room 218)") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sm_oceanhouse_2");
    sim::World& world = session.world();
    sim::Player& player = world.spawn_player();
    player.teleport(world, {575.0f, 716.0f, 400.0f});
    session.advance(0.5);
    // room4JDA: spawnflags 0, two knobs of difficulty 0.
    const sim::EntityId door = world.find_by_name("room4JDA").front();
    CHECK_FALSE(world.entity(door)->can_use()); // The door itself: no "use opens".
    const float p = 18.0f / 57.29578f, y = 65.0f / 57.29578f;
    const sim::EntityId knob = world.use_target(player.id(), {575.0f, 716.0f, 456.0f},
                                                {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)});
    REQUIRE(knob != sim::kNoEntity);
    CHECK(world.entity(knob)->classname() == "prop_doorknob");
    CHECK(world.entity(knob)->parent() == door);
    CHECK(world.entity(knob)->use(world, player.id()));
    session.advance(1.0);
    CHECK(world.render_transform(door).has_value()); // Swung open.
}

// vampire.dll: what the use search finds stands for what is used (its
// virtual 0x98: a door's, 0x100ef030, its knob on the player's side), and
// an entity found about the player must be seen from the eye
// (PassesFindEntityFOVTrace, 0x100a5070). The pawnshop's back door
// (nextdoor, locked, difficulty 5) has a knob on each face, 3 units apart.
TEST_CASE("Doors integration: a door and its knobs are one thing to use, the knob on the player's side, never the far one") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sm_pawnshop_1");
    sim::World& world = session.world();
    sim::Player& player = world.spawn_player();
    const sim::EntityId door = world.find_by_name("nextdoor").front();
    sim::EntityId east = sim::kNoEntity, west = sim::kNoEntity; // x -2083 and -2086: the door between.
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        if (const sim::Entity* k = world.entity(id); k && k->parent() == door) {
            (k->origin()[0] > -2084.5f ? east : west) = id;
        }
    }
    REQUIRE(east != sim::kNoEntity);
    REQUIRE(west != sim::kNoEntity);
    const auto aim = [&](const formats::Vec3& at) {
        const formats::Vec3 eye = player.eye();
        formats::Vec3 d{at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        d = {d[0] / len, d[1] / len, d[2] / len};
        return world.use_target(player.id(), eye, d);
    };
    const formats::Vec3 at_east = world.entity(east)->origin(), at_west = world.entity(west)->origin();

    // East of it: the east knob, aimed at, aimed through the door at the
    // west one (until 2026-12-14 the west knob: props were taken up to their
    // radius beyond what the ray hit), or the door anywhere.
    player.teleport(world, {-2045.0f, -2606.6f, 150.0f});
    session.advance(0.5);
    CHECK(aim(at_east) == east);
    CHECK(aim(at_west) == east);
    CHECK(aim({-2083.0f, -2590.0f, 205.0f}) == east); // The door's middle, off the knob.
    CHECK(aim({-2083.0f, -2575.0f, 170.0f}) == east);
    CHECK_FALSE(world.use_choice(player.id(), east, player.eye())); // One door: nothing to choose between.
    // Looking down past both, about 20 degrees: the ray passes within a
    // prop's use radius (12) of the west knob and not of the east one. The
    // west one stood beyond the door by less than that radius and was taken
    // (the program showed it so, 2026-12-14); now it is not seen.
    {
        const formats::Vec3 eye = player.eye();
        const auto off = [&](const formats::Vec3& d, const formats::Vec3& p) {
            const formats::Vec3 w{p[0] - eye[0], p[1] - eye[1], p[2] - eye[2]};
            const float along = w[0] * d[0] + w[1] * d[1] + w[2] * d[2];
            return std::sqrt(std::max(w[0] * w[0] + w[1] * w[1] + w[2] * w[2] - along * along, 0.0f));
        };
        std::optional<formats::Vec3> past;
        for (int tenth = 0; tenth < 600 && !past; ++tenth) {
            const float p = tenth / 10.0f / 57.29578f;
            const formats::Vec3 d{-std::cos(p), 0.0f, -std::sin(p)};
            if (off(d, at_west) <= 12.0f && off(d, at_east) > 12.0f) {
                past = d;
            }
        }
        REQUIRE(past);
        CHECK(world.use_target(player.id(), eye, *past) == east);
    }

    // Used there, locked: the east knob is picked (the door used is its knob).
    player.character()->items["item_g_lockpick"] = 1;
    {
        const formats::Vec3 eye = player.eye();
        formats::Vec3 d{-2083.0f - eye[0], -2590.0f - eye[1], 205.0f - eye[2]};
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        CHECK(world.use(player.id(), eye, {d[0] / len, d[1] / len, d[2] / len}) == east);
        CHECK(world.lockpicking() == east);
        CHECK(world.use(player.id(), eye, {d[0] / len, d[1] / len, d[2] / len}) == east); // Stopped.
        CHECK(world.lockpicking() == sim::kNoEntity);
    }

    // West of it, the other way round.
    player.teleport(world, {-2125.0f, -2606.6f, 150.0f});
    session.advance(0.5);
    CHECK(aim(at_west) == west);
    CHECK(aim(at_east) == west);
    CHECK(aim({-2086.0f, -2590.0f, 205.0f}) == west);
}

TEST_CASE("Props integration: the pawnshop's radio plays Deb of Night's show, on and off, and keeps it in a save") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    std::string text;
    {
        game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
        session.start("sm_pawnshop_1");
        sim::World& world = session.world();
        sim::Player& player = world.spawn_player();
        session.advance(0.5);
        // Radio1: spawnflag 1 (on), volume 1, radius 800, facing yaw 14.
        const auto found = world.find_by_name("Radio1");
        REQUIRE(found.size() == 1);
        const sim::EntityId radio = found.front();
        const auto show = [&]() -> const sim::Sound* {
            for (const auto& [id, s] : world.sounds()) {
                if (s.source == radio) {
                    return &s;
                }
            }
            return nullptr;
        };
        // A new game's Story_State is 0: the first show (Story_State < 10).
        REQUIRE(show());
        CHECK(show()->path == "radio/radio_loop_1.mp3");
        CHECK(show()->loop);
        CHECK(show()->volume == doctest::Approx(1.0f));
        CHECK(show()->soundlevel == sim::soundlevel_for_radius(800.0f));
        CHECK_FALSE(world.entity(radio)->fake_silent());
        const sim::Sound* playing = show();

        // In front of it, looking at it: it glows, with no icon.
        const formats::Vec3 at = world.entity(radio)->origin();
        player.teleport(world, {at[0] + 40.0f * std::cos(14.0f / 57.29578f), at[1] + 40.0f * std::sin(14.0f / 57.29578f),
                                at[2] - 30.0f});
        session.advance(0.5);
        const formats::Vec3 eye = player.eye();
        formats::Vec3 d{at[0] - eye[0], at[1] - eye[1], at[2] + 6.0f - eye[2]};
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        d = {d[0] / len, d[1] / len, d[2] / len};
        REQUIRE(world.use_target(player.id(), eye, d) == radio);
        const auto icon = world.use_icon(radio);
        REQUIRE(icon);
        CHECK(icon->material.empty());
        CHECK(icon->highlight == "highlights/default");

        // Used: off. The show plays on (the same sound), unheard: far away,
        // where the original's client puts a fake-silent entity's sounds.
        // Used again, heard again from the radio.
        const sim::Entity& r = *world.entity(radio);
        CHECK(world.use(player.id(), eye, d) == radio);
        REQUIRE(show() == playing);
        CHECK(r.fake_silent());
        CHECK(world.sound_position(*show())[0] == 4096.0f);
        CHECK(world.use(player.id(), eye, d) == radio);
        REQUIRE(show() == playing);
        CHECK_FALSE(r.fake_silent());
        CHECK(world.sound_position(*show())[0] == doctest::Approx(at[0]));
        // Activate on, nothing; Deactivate off; again, nothing.
        CHECK(world.fire_input(radio, "Activate", "", sim::kNoEntity, sim::kNoEntity));
        CHECK_FALSE(r.fake_silent());
        CHECK(world.fire_input(radio, "Deactivate", "", sim::kNoEntity, sim::kNoEntity));
        CHECK(r.fake_silent());
        CHECK(world.fire_input(radio, "Deactivate", "", sim::kNoEntity, sim::kNoEntity));
        CHECK(r.fake_silent());
        REQUIRE(show() == playing);
        CHECK(show()->volume == doctest::Approx(1.0f));

        // Saved off, at Story_State 50.
        REQUIRE(session.scripts().exec("G.Story_State = 50"));
        text = session.save_game({0.0f, 0.0f}, "Pawnshop");
    }
    // Loaded: still off, and the show picked again by Story_State (45 to 69:
    // the fourth).
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.load_game(text);
    session.advance(0.5);
    sim::World& world = session.world();
    const sim::EntityId radio = world.find_by_name("Radio1").front();
    const sim::Sound* show = nullptr;
    for (const auto& [id, s] : world.sounds()) {
        if (s.source == radio) {
            CHECK(show == nullptr); // One show.
            show = &s;
        }
    }
    REQUIRE(show);
    CHECK(show->path == "radio/radio_loop_4.mp3");
    CHECK(world.entity(radio)->fake_silent());
    CHECK(world.fire_input(radio, "Activate", "", sim::kNoEntity, sim::kNoEntity));
    CHECK_FALSE(world.entity(radio)->fake_silent());
}

TEST_CASE("Props integration: an item lying on a table, its origin inside the top, is picked up (the net cafe's horror tape)") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("hw_netcafe_1");
    sim::World& world = session.world();
    sim::Player& player = world.spawn_player();
    session.advance(0.5);
    // HorrorTape_2 (item_g_horrortape_2: no model of its own, its
    // playermodel 7 units high on its origin) at z -33, on the folding table
    // "table", a prop_dynamic whose top is at -30.5: its origin inside the
    // top, the middle of its model above it.
    const auto found = world.find_by_name("HorrorTape_2");
    REQUIRE(found.size() == 1);
    const sim::EntityId tape = found.front();
    REQUIRE(world.entity(tape)->value("model").empty());
    REQUIRE(world.entity(tape)->origin()[2] == doctest::Approx(-33.0f));
    const sim::EntityId table = world.find_by_name("table").front();
    player.teleport(world, {455.0f, 977.0f, -64.0f});
    session.advance(0.5);
    const formats::Vec3 eye = player.eye();
    const auto toward = [&](const formats::Vec3& at) {
        formats::Vec3 d{at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        return formats::Vec3{d[0] / len, d[1] / len, d[2] / len};
    };
    // Looked at, the look stops on the table; the tape is what is used, and
    // a little off it too.
    const formats::Vec3 d = toward({510.0f, 977.0f, -29.0f});
    const sim::Trace look = world.trace(eye, {eye[0] + d[0] * 96.0f, eye[1] + d[1] * 96.0f, eye[2] + d[2] * 96.0f},
                                        {0, 0, 0}, {0, 0, 0}, sim::contents::Use, player.id());
    CHECK(look.entity == static_cast<std::int32_t>(table));
    CHECK(world.use_target(player.id(), eye, d) == tape);
    CHECK(world.use_target(player.id(), eye, toward({514.0f, 981.0f, -30.5f})) == tape);
    // Picked up: it joins the inventory, and its OnPlayerPickup runs
    // (G.Netcafe_Key = 2, the haunting's triggers).
    CHECK(world.use(player.id(), eye, d) == tape);
    CHECK(world.entity(tape)->removed());
    CHECK(player.character()->items["item_g_horrortape_2"] == 1);
    session.advance(0.1);
    CHECK(session.scripts().eval("G.Netcafe_Key") == "2");
}

// Prelude II's watch under a bench of bp_chase_1 could not be taken (the
// owner's report, 2026-12-31): the bench's collision is one solid piece.
TEST_CASE("Props integration: an item under a bench is taken from its open sides, not through the seat or a wall") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto rules = sim::Rules::load(fs);
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"({ "classname" "worldspawn" }
{ "classname" "item_g_watch_fancy" "targetname" "watch" "origin" "-10 0 2" })");
    bsp.static_prop_models = {"models/scenery/furniture/bench/bencha.mdl"};
    formats::BspStaticProp bench{};
    bench.solid = 6;
    bsp.static_props = {bench};
    sim::World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    REQUIRE(world.load_prop_collision(fs) == 1);
    world.start();
    const sim::EntityId player = world.spawn_player().id();
    const sim::EntityId watch = world.find_by_name("watch").front();
    const auto from = [&](const formats::Vec3& eye) {
        formats::Vec3 d{-10.0f - eye[0], -eye[1], 2.5f - eye[2]};
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        return world.use_target(player, eye, {d[0] / len, d[1] / len, d[2] / len});
    };
    // Its front, standing and crouched, straight and at an angle.
    CHECK(from({-60.0f, 0.0f, 64.0f}) == watch);
    CHECK(from({-60.0f, 0.0f, 30.0f}) == watch);
    CHECK(from({-50.0f, 30.0f, 40.0f}) == watch);
    // Its back, and from above the seat.
    CHECK(from({50.0f, 0.0f, 64.0f}) == sim::kNoEntity);
    CHECK(from({-5.0f, 0.0f, 80.0f}) == sim::kNoEntity);
}

TEST_CASE("Props integration: of a lift's buttons the one looked at is used, and none beside them (the Empire Arms)") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("la_empire_1");
    sim::World& world = session.world();
    // The panel's 1, 5 (button_7) and 6 (button_8), 5 and 10 units apart,
    // facing +y; its other buttons are painted on.
    const sim::EntityId one = world.find_by_name("button_1").front();
    const sim::EntityId five = world.find_by_name("button_7").front();
    const sim::EntityId six = world.find_by_name("button_8").front();
    // From straight ahead, from the side and from above, near and further.
    for (const formats::Vec3& from : {formats::Vec3{0, 20, 0}, formats::Vec3{8, 30, 10}, formats::Vec3{-12, 18, 20},
                                      formats::Vec3{4, 50, 14}}) {
        const formats::Vec3 mid = world.entity(five)->origin();
        const formats::Vec3 eye{mid[0] + from[0], mid[1] + from[1], mid[2] + from[2]};
        const auto aim = [&](const formats::Vec3& at) {
            formats::Vec3 d{at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
            const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            return world.use_target(sim::kNoEntity, eye, {d[0] / len, d[1] / len, d[2] / len});
        };
        for (const sim::EntityId button : {one, five, six}) {
            CHECK(world.use_choice(sim::kNoEntity, button, eye)); // The others are beside it.
            const formats::Vec3 o = world.entity(button)->origin();
            CHECK(aim(o) == button);
            CHECK(aim({o[0] + 1.2f, o[1], o[2]}) == button);
            CHECK(aim({o[0], o[1], o[2] - 1.2f}) == button);
        }
        // The painted 3 between 5 and 1, and the plate above 6 and 5.
        for (const formats::Vec3& beside : {formats::Vec3{mid[0], mid[1], mid[2] - 5.0f},
                                            formats::Vec3{mid[0] - 5.0f, mid[1], mid[2] + 5.0f}}) {
            const sim::EntityId found = aim(beside);
            CHECK(found != one);
            CHECK(found != five);
            CHECK(found != six);
        }
    }
}

TEST_CASE("Movers integration: a lift's moving sound stops as it arrives (the Ventrue tower's, 25 seconds long)") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("la_ventruetower_2");
    sim::World& world = session.world();
    const sim::EntityId lift = world.find_by_name("const_office").front();
    const auto playing = [&](std::string_view key) {
        int n = 0;
        for (const auto& [id, s] : world.sounds()) {
            n += s.source == lift && s.path == world.entity(lift)->value(key) ? 1 : 0;
        }
        return n;
    };
    world.fire_input(lift, "SnapToFloor", "1", sim::kNoEntity, sim::kNoEntity);
    world.fire_input(lift, "GotoFloor", "2", sim::kNoEntity, sim::kNoEntity);
    world.advance(0.5);
    CHECK(playing("startsound") == 1);
    CHECK(playing("stopsound") == 0);
    double took = 0.5;
    while (playing("stopsound") == 0 && took < 20.0) {
        world.advance(0.1);
        took += 0.1;
    }
    CHECK(took < 20.0);
    CHECK(playing("startsound") == 0);
    CHECK(playing("stopsound") == 1);
}

TEST_CASE("Props integration: a prop with its origin and middle out of sight is used by the near side of its bounds (a bed sunk in the floor)") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("hw_netcafe_1");
    sim::World& world = session.world();
    sim::Player& player = world.spawn_player();
    player.teleport(world, {455.0f, 977.0f, -64.0f});
    session.advance(0.5);
    const formats::Vec3 eye = player.eye(), feet = player.feet();
    // As Prelude II's church bed is: pitched up 90, lying from 6 units below
    // its origin to 38 above it; here its middle 4 units under the floor.
    const formats::Vec3 at{feet[0], feet[1] + 40.0f, feet[2] - 20.0f};
    const sim::EntityId bed = world.create({{"classname", "prop_switch"},
                                            {"targetname", "bed"},
                                            {"model", "models/scenery/furniture/bed2/bed2.mdl"},
                                            {"angles", "90 90 0"},
                                            {"use_icon", "52"},
                                            {"origin", std::to_string(at[0]) + " " + std::to_string(at[1]) + " " +
                                                           std::to_string(at[2])}});
    REQUIRE(bed != sim::kNoEntity);
    formats::Vec3 d{at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
    const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    d = {d[0] / len, d[1] / len, d[2] / len};
    CHECK(world.trace(eye, at, {0, 0, 0}, {0, 0, 0}, sim::contents::Use, player.id()).fraction < 1.0f);
    CHECK(world.use_target(player.id(), eye, d) == bed);
    // Looked away from, it is not.
    CHECK(world.use_target(player.id(), eye, {-d[0], -d[1], -d[2]}) != bed);
}

TEST_CASE("Props integration: a weapon lying beyond the near search is taken along the view's 160 units; a second melee weapon is refused") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("hw_netcafe_1");
    sim::World& world = session.world();
    sim::Player& player = world.spawn_player();
    player.teleport(world, {455.0f, 977.0f, -64.0f});
    session.advance(0.5);
    const formats::Vec3 eye = player.eye();
    const auto toward = [&](const formats::Vec3& at) {
        formats::Vec3 d{at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        return formats::Vec3{d[0] / len, d[1] / len, d[2] / len};
    };
    // A katana laid 130 units off, where nothing stands between: past the
    // near search's 96, inside the far look's 160.
    sim::EntityId katana = sim::kNoEntity;
    formats::Vec3 at{};
    const float floor = player.feet()[2];
    for (int k = 0; k < 16 && katana == sim::kNoEntity; ++k) {
        const float a = static_cast<float>(k) * 3.14159265f / 8.0f;
        const formats::Vec3 spot{eye[0] + std::cos(a) * 130.0f, eye[1] + std::sin(a) * 130.0f, floor};
        const sim::EntityId laid = world.lay_item("item_w_katana", spot, 0.0f);
        REQUIRE(laid != sim::kNoEntity);
        const formats::Vec3 o = world.entity(laid)->origin();
        const formats::Vec3 d = toward(o);
        const sim::Trace t = world.trace(eye, o, {0, 0, 0}, {0, 0, 0}, sim::contents::Use, player.id());
        const float flat = std::hypot(o[0] - eye[0], o[1] - eye[1]);
        if ((t.fraction >= 0.99f || t.entity == static_cast<std::int32_t>(laid)) && flat > 110.0f &&
            world.use_target(player.id(), eye, d) == laid) {
            katana = laid;
            at = o;
        } else {
            world.remove(laid);
        }
    }
    REQUIRE(katana != sim::kNoEntity);
    // Looked past it, not taken.
    const formats::Vec3 d = toward(at);
    const formats::Vec3 aside = toward({at[0], at[1], at[2] + 40.0f});
    CHECK(world.use_target(player.id(), eye, aside) != katana);
    // Taken from there.
    CHECK(world.use(player.id(), eye, d) == katana);
    CHECK(world.entity(katana)->removed());
    CHECK(player.character()->items["item_w_katana"] == 1);
    world.take_infobars();
    // A second: found, but not taken. "You already have this weapon."
    // (Cant_Get_Weapon, the original's BumpWeapon refusal.)
    const sim::EntityId second = world.lay_item("item_w_katana", at, 0.0f);
    REQUIRE(second != sim::kNoEntity);
    CHECK(world.use_target(player.id(), eye, d) == second);
    CHECK(world.use(player.id(), eye, d) == sim::kNoEntity);
    CHECK_FALSE(world.entity(second)->removed());
    CHECK(player.character()->items["item_w_katana"] == 1);
    bool told = false;
    for (const auto& m : world.take_infobars()) {
        told = told || (m.type == "Cant_Get_Weapon" && m.text == "You already have this weapon.");
    }
    CHECK(told);
    world.remove(second);
    // A gun they have passes: its rounds go to their ammunition.
    player.character()->items["item_w_glock_17c"] = 1;
    const sim::EntityId glock = world.lay_item("item_w_glock_17c", at, 0.0f);
    REQUIRE(glock != sim::kNoEntity);
    CHECK(world.use(player.id(), eye, toward(world.entity(glock)->origin())) == glock);
}

TEST_CASE("Props integration: the cemetery's gate breaks by stages under RemoveHealth alone, and at the last breaks for good") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("hw_cemetery_1");
    sim::World& world = session.world();
    sim::Player& player = world.spawn_player();
    session.advance(0.2);
    // gate_south: health 33, neogate then neogate_2 to _4, only_dmg_on_input,
    // break_on_end. (The zombies' bangs send it RemoveHealth 1; 33 at once
    // is a level whatever they took.)
    const auto found = world.find_by_name("gate_south");
    REQUIRE(found.size() == 1);
    const sim::EntityId gate = found.front();
    const auto model = [&] { return std::string(world.entity(gate)->value("model")); };
    REQUIRE(model() == "models/scenery/misc/gate/neogate.mdl");
    // Blows and shots do nothing to it.
    CHECK_FALSE(world.damage(gate, {500.0f, 128 /* DMG_CLUB */, player.position(), player.id()}));
    CHECK(model() == "models/scenery/misc/gate/neogate.mdl");
    // Nothing past damage_absorption (0): nothing.
    world.fire_input(gate, "RemoveHealth", "0", player.id(), sim::kNoEntity);
    const auto hit = [&] {
        world.fire_input(gate, "RemoveHealth", "33", player.id(), sim::kNoEntity);
        session.advance(0.05);
    };
    hit();
    CHECK(model() == "models/scenery/misc/gate/neogate_2.mdl");
    // OnHealthChanged's relay bangs it (PlayAnimation bang).
    REQUIRE(world.entity(gate)->animation());
    CHECK(world.entity(gate)->animation()->sequence == "bang");
    hit();
    CHECK(model() == "models/scenery/misc/gate/neogate_3.mdl");
    hit();
    CHECK(model() == "models/scenery/misc/gate/neogate_4.mdl");
    CHECK_FALSE(world.entity(gate)->removed());
    hit();
    CHECK(world.entity(gate)->removed());
}

TEST_CASE("Props integration: Zhao's crates break by stages under fire, and at the last uncover the low cover") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("ch_zhaos_1");
    sim::World& world = session.world();
    sim::Player& player = world.spawn_player();
    session.advance(0.2);
    // cover_1: health 1, BoxesBreakable_D0 to D3, not break_on_end; at the
    // last level it hides med_01 to 03 and shows low_01 to 03.
    const auto found = world.find_by_name("cover_1");
    REQUIRE(found.size() == 1);
    const sim::EntityId cover = found.front();
    const auto model = [&] { return std::string(world.entity(cover)->value("model")); };
    const sim::EntityId med = world.find_by_name("med_01").front();
    const sim::EntityId low = world.find_by_name("low_01").front();
    REQUIRE_FALSE(world.entity(med)->script_hidden());
    const auto shoot = [&] {
        CHECK(world.damage(cover, {5.0f, 2 /* DMG_BULLET */, player.position(), player.id()}));
        session.advance(0.05);
    };
    shoot();
    CHECK(model() == "models/scenery/misc/BoxesBreakable/BoxesBreakable_D1.mdl");
    shoot();
    shoot();
    CHECK(model() == "models/scenery/misc/BoxesBreakable/BoxesBreakable_D3.mdl");
    CHECK_FALSE(world.entity(med)->script_hidden());
    shoot();
    CHECK(model() == "models/scenery/misc/BoxesBreakable/BoxesBreakable_D3.mdl");
    CHECK_FALSE(world.entity(cover)->removed());
    CHECK(world.entity(med)->script_hidden());
    CHECK_FALSE(world.entity(low)->script_hidden());
    // A save keeps its stage.
    formats::KvNode saved;
    world.entity(cover)->save_state(saved);
    CHECK(formats::number_of(saved, "damage_level") == 3);
}

TEST_CASE("Props integration: an original save's prop sequence, by the model's index, as far through as saved") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"({
"classname" "prop_dynamic"
"targetname" "stake"
"model" "models/cinematic/Santa_Monica/Haven/Cin_Stake.mdl"
"OnAnimationBegun" "begun,Trigger,,0,-1"
"OnAnimationDone" "done,Trigger,,0,-1"
})");
    sim::World world(bsp);
    std::map<std::string, int, std::less<>> sent;
    world.set_trace([&](const sim::TraceEntry& t) {
        if (!t.script) {
            ++sent[std::string(t.target)];
        }
    });
    world.set_files(&fs);
    world.start();
    const std::string stake = "models/cinematic/Santa_Monica/Haven/Cin_Stake.mdl";
    const auto lower = [](std::string s) {
        for (char& c : s) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return s;
    };
    // Its own sequences in their order (no includes): idle01, pc_pre, pc_post,
    // sire_pre, sire_fly, sire_post, pc_post_female.
    CHECK(world.sequence_label(stake, 0) == "idle01");
    CHECK(world.sequence_label(stake, 5) == "sire_post");
    CHECK(world.sequence_label(stake, 6) == "pc_post_female");
    CHECK_FALSE(world.sequence_label(stake, 7));
    CHECK_FALSE(world.sequence_label(stake, -1));
    // A body's: its own, then its includes' (a label already numbered not
    // again).
    const std::string body = "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl";
    const auto file = fs.model(body);
    REQUIRE(file);
    REQUIRE_FALSE(file->include_models.empty());
    const auto first = fs.model(file->include_models.front());
    REQUIRE(first);
    REQUIRE_FALSE(first->sequences.empty());
    const int own = static_cast<int>(file->sequences.size());
    if (own > 0) {
        CHECK(world.sequence_label(body, 0) == lower(file->sequences.front().label));
    }
    bool repeated = false;
    for (const auto& s : file->sequences) {
        repeated = repeated || formats::iequals(s.label, first->sequences.front().label);
    }
    if (!repeated) {
        CHECK(world.sequence_label(body, own) == lower(first->sequences.front().label));
    }

    // Saved halfway through sire_post (m_nSequence 5, m_flCycle 0.5): in it,
    // begun half its length ago, not begun again; done at its end.
    sim::Entity& prop = *world.entity(world.find_by_name("stake").front());
    const float seconds = world.sequence_seconds(stake, "sire_post").value_or(0);
    REQUIRE(seconds > 0.2f);
    std::vector<formats::SaveRecord> records(2);
    records[0].name = "m_nSequence";
    records[1].name = "m_flCycle";
    const std::int32_t index = 5;
    const float cycle = 0.5f;
    records[0].data.resize(4);
    records[1].data.resize(4);
    std::memcpy(records[0].data.data(), &index, 4);
    std::memcpy(records[1].data.data(), &cycle, 4);
    const sim::SavedFields saved{{"m_nSequence", &records[0]}, {"m_flCycle", &records[1]}};
    prop.restore(world, saved);
    REQUIRE(prop.animation());
    CHECK(prop.animation()->sequence == "sire_post");
    CHECK(world.time() - prop.animation()->started == doctest::Approx(seconds * 0.5));
    world.advance(seconds * 0.5 - 0.15);
    CHECK(sent["done"] == 0);
    world.advance(0.3);
    CHECK(sent["done"] == 1);
    CHECK(sent["begun"] == 0);
}

TEST_CASE("func_breakable: its pieces are the client's temp entities: their count, scatter, bounces, rest and fade") {
    // The box's faces over 432, at most 100.
    CHECK(game::BreakShards::count_for({48.0f, 48.0f, 48.0f}) == 16);
    CHECK(game::BreakShards::count_for({1000.0f, 1000.0f, 1000.0f}) == 100);
    CHECK(game::BreakShards::count_for({4.0f, 4.0f, 4.0f}) == 0);
    sim::World::BreakModel b;
    b.origin = {0.0f, 0.0f, 100.0f};
    b.size = {48.0f, 48.0f, 48.0f};
    b.model = "models/gibs/glass_shard.mdl";
    b.flags = 1; // Glass: half transparent.
    game::BreakShards shards(7);
    shards.add(b, 10.0);
    std::vector<game::BreakShards::Piece> pieces = shards.pieces();
    REQUIRE(pieces.size() == 16);
    for (const game::BreakShards::Piece& p : pieces) {
        CHECK(*p.model == b.model);
        CHECK(p.body == 0); // (The first 33.)
        CHECK(p.alpha == doctest::Approx(128.0f / 255.0f));
        for (int k = 0; k < 3; ++k) {
            CHECK(std::abs(p.at[k] - b.origin[k]) <= 24.0f);
        }
    }
    // A floor at z 0: they bounce, halved each time, and come to rest on it
    // level (pitch and roll 0), within 4 s; all still there (2.5 to 4.5 s,
    // then a 2 s fade).
    const auto floor = [](const formats::Vec3& from, const formats::Vec3& to) {
        if (from[2] < 0.0f || to[2] >= 0.0f) {
            return game::BreakShards::Hit{};
        }
        return game::BreakShards::Hit{from[2] / (from[2] - to[2]), {0.0f, 0.0f, 1.0f}};
    };
    double t = 10.0;
    float highest = 0.0f;
    for (int i = 0; i < 400; ++i) {
        t += 0.01;
        shards.step(0.01f, t, 800.0f, floor);
        for (const game::BreakShards::Piece& p : shards.pieces()) {
            highest = std::max(highest, p.at[2]);
        }
    }
    CHECK(highest > 100.0f); // (Thrown up by 0 to 100 at the start.)
    pieces = shards.pieces();
    REQUIRE(pieces.size() == 16);
    for (const game::BreakShards::Piece& p : pieces) {
        CHECK(std::abs(p.at[2]) < 0.01f);
        CHECK(p.angles[0] == 0.0f);
        CHECK(p.angles[2] == 0.0f);
    }
    // Faded out and gone 2 s after their life, 6.5 s at the latest.
    while (t < 16.6) {
        t += 0.05;
        shards.step(0.05f, t, 800.0f, floor);
    }
    CHECK(shards.size() == 0);
}

TEST_CASE("Props integration: sm_warehouse_1's crush boxes break when stood on, throwing their wood") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("sm_warehouse_1");
    sim::World& world = session.world();
    sim::Player& player = world.spawn_player();
    session.advance(0.2);
    // truckyard_crush_boxes: *216, 1718 to 1754, 610 to 646, -320 to -284
    // (the model's bounds), health 10000, spawnflags 6; its OnBreak breaks
    // truckyard_crush_boxes2 and sets off the tower's explosion.
    const auto first = world.find_by_name("truckyard_crush_boxes");
    const auto second = world.find_by_name("truckyard_crush_boxes2");
    REQUIRE(first.size() == 1);
    REQUIRE(second.size() == 1);
    const sim::EntityId boxes = first.front();
    world.take_break_models();
    // Blows do not get through 10000.
    CHECK(world.damage(boxes, {50.0f, sim::damage_bits::Club, player.position(), player.id()}));
    CHECK_FALSE(world.entity(boxes)->removed());
    // Stood on: it breaks at once (PressureDelay 0), whatever its health.
    REQUIRE(player.teleport(world, {1736.0f, 628.0f, -283.0f}));
    sim::UserCommand still;
    for (int i = 0; i < 30; ++i) {
        player.move(world, still, 1.0f / 60.0f);
        world.advance(1.0 / 60.0);
    }
    CHECK(world.entity(boxes)->removed());
    CHECK(world.entity(second.front())->removed());
    // Each threw its material's pieces (wood: woodgibs, break type 8) from
    // its middle over its box.
    const std::vector<sim::World::BreakModel> thrown = world.take_break_models();
    REQUIRE(thrown.size() == 2);
    CHECK(thrown[0].model == "models/gibs/woodgibs.mdl");
    CHECK(thrown[0].flags == 8);
    CHECK(thrown[0].origin[0] == doctest::Approx(1736.0f));
    CHECK(thrown[0].origin[2] == doctest::Approx(-302.0f));
    CHECK(thrown[0].size[2] == doctest::Approx(36.0f));
    CHECK(game::BreakShards::count_for(thrown[0].size) == 9);
}

TEST_CASE("Props integration: sm_oceanhouse_2's vent cover breaks when the player runs into it at 100 units a second") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("sm_oceanhouse_2");
    sim::World& world = session.world();
    sim::Player& player = world.spawn_player();
    session.advance(0.2);
    // vent_door: *45, health 1, metal, spawnflags 258 (touch).
    const auto found = world.find_by_name("vent_door");
    REQUIRE(found.size() == 1);
    const sim::EntityId vent = found.front();
    sim::Entity& e = *world.entity(vent);
    world.take_break_models();
    // Under 100 units a second: nothing (× 0.01 short of its health).
    e.player_touch(world, player.id(), {0.0f, 99.0f, 0.0f});
    CHECK_FALSE(e.removed());
    // Only the player touches it so.
    e.player_touch(world, sim::kNoEntity, {0.0f, 300.0f, 0.0f});
    session.advance(0.2);
    CHECK_FALSE(e.removed());
    const int health = sim::hit_points(*player.character());
    e.player_touch(world, player.id(), {0.0f, 400.0f, 0.0f});
    session.advance(0.2);
    CHECK(e.removed());
    // A quarter of the 4 on the player.
    CHECK(sim::hit_points(*player.character()) == health - 1);
    const std::vector<sim::World::BreakModel> thrown = world.take_break_models();
    REQUIRE(thrown.size() == 1);
    CHECK(thrown[0].model == "models/gibs/metalgibs.mdl");
    CHECK(thrown[0].flags == 2);
}

TEST_CASE("Triggers integration: the Society's light beam, turned on its own men, lets the player through") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sp_soc_2");
    sim::World& world = session.world();
    session.advance(0.5);
    sim::Player& player = *world.player();
    const sim::EntityId beam = world.find_by_name("beam_1_trigger").front();
    const sim::Entity& terminal = *world.entity(world.find_by_name("beam_1_terminal").front());
    REQUIRE_FALSE(terminal.hidden());
    // Its terminal's second choice (OnTrigger2): NPCs, not clients.
    REQUIRE(world.fire_input(beam, "EnableFlagNPC", "", sim::kNoEntity, sim::kNoEntity));
    REQUIRE(world.fire_input(beam, "DisableFlagClient", "", sim::kNoEntity, sim::kNoEntity));
    CHECK(world.entity(beam)->spawnflags() == 2);
    // A place to stand in the beam.
    const sim::Entity& t = *world.entity(beam);
    const auto index = static_cast<std::size_t>(std::atoi(std::string(t.value("model")).c_str() + 1));
    const auto& m = world.bsp().models[index];
    const formats::Vec3 o = t.origin();
    const formats::Vec3 spot{o[0] + (m.mins[0] + m.maxs[0]) * 0.5f, o[1] + (m.mins[1] + m.maxs[1]) * 0.5f,
                             o[2] + m.mins[2] + 2.0f};
    const formats::Vec3 home = player.feet();
    REQUIRE(player.teleport(world, spot));
    session.advance(0.1);
    CHECK_FALSE(terminal.hidden()); // The player crosses it.
    REQUIRE(player.teleport(world, home));
    session.advance(0.1);
    // One of the Society's men does not: the alarm (the terminal goes dark).
    const auto men = world.find_by_class("npc_VHumanCombatant");
    REQUIRE_FALSE(men.empty());
    world.entity(men.front())->place(world, spot, 0.0f);
    session.advance(0.1);
    CHECK(terminal.hidden());
}
