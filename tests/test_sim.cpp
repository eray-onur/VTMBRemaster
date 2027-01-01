#include "openbl/formats/bsp.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/entity_io.hpp"
#include "openbl/game/weapon_stances.hpp"
#include "openbl/sim/beam.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/env_particle.hpp"
#include "openbl/sim/filters.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/triggers.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <map>
#include <random>
#include <set>

using namespace openbl;
using namespace openbl::sim;

namespace {

formats::BspFile map_from(std::string_view entities) {
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(entities);
    return bsp;
}

EntityId named(const World& world, std::string_view name) {
    const auto ids = world.find(name);
    REQUIRE(ids.size() == 1);
    return ids[0];
}

// The infobar messages since the last call, their texts.
std::vector<std::string> infobar_texts(World& world) {
    std::vector<std::string> out;
    for (const auto& m : world.take_infobars()) {
        out.push_back(m.text);
    }
    return out;
}

} // namespace

TEST_CASE("Entity outputs: Bloodlines' seven fields") {
    auto o = formats::parse_entity_output("trig_cloud,ChangeNow,,0,-1,,");
    REQUIRE(o);
    CHECK(o->target == "trig_cloud");
    CHECK(o->input == "ChangeNow");
    CHECK(o->parameter.empty());
    CHECK(o->delay == 0.0f);
    CHECK(o->times == -1);
    CHECK(o->python.empty());

    o = formats::parse_entity_output(",,,3,1,YukieFloat(421),");
    REQUIRE(o);
    CHECK(o->input.empty());
    CHECK(o->delay == 3.0f);
    CHECK(o->times == 1);
    CHECK(o->python == "YukieFloat(421)");
    // Commas inside the statement are kept.
    o = formats::parse_entity_output(",,,0,-1,f(1, 2),");
    REQUIRE(o);
    CHECK(o->python == "f(1, 2)");
    // Source's five fields.
    o = formats::parse_entity_output("door,Open,,1.5,1");
    REQUIRE(o);
    CHECK(o->delay == 1.5f);
    CHECK_FALSE(formats::parse_entity_output("door,Open"));
    CHECK_FALSE(formats::parse_entity_output("door,Open,,soon,1"));

    // Repeated output keys survive in the ordered pairs.
    const auto ents = formats::parse_bsp_entity_pairs(R"({ "OnTrigger" "a,Kill,,0,-1,," "OnTrigger" "b,Kill,,0,-1,," })");
    REQUIRE(ents.size() == 1);
    CHECK(ents[0].size() == 2);
}

TEST_CASE("Entity I/O: a logic_auto that starts hidden waits until it is shown") {
    // DispatchSpawn's PostSpawn hides it after Spawn armed its think, and
    // ScriptHide puts that think off for good (vampire.dll 0x100aaf30,
    // 0x100a8710); ScriptUnhide sets it to now (0x100a8990), and the restore
    // hook arms it whether hidden or not (0x10130d40). Prelude II's start
    // maps have one that calls PrepareDisciplineSelection().
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "logic_auto" "StartHidden" "1" "spawnflags" "1" "OnMapLoad" ",,,0,-1,nameless()," }
{ "classname" "logic_auto" "targetname" "later" "StartHidden" "1" "spawnflags" "1" "OnMapLoad" ",,,0,-1,shown()," }
{ "classname" "logic_auto" "targetname" "again" "StartHidden" "1" "OnMapLoad" ",,,0,-1,again()," }
{ "classname" "logic_auto" "OnMapLoad" ",,,0,-1,plain()," }
)"),
                &scripts);
    world.start();
    world.advance(1.0);
    REQUIRE(scripts.calls.size() == 1);
    CHECK(scripts.calls[0].statement == "plain()");
    CHECK(world.find("logic_auto").size() == 4); // None fired, so none is removed.

    // Shown: it fires then, and spawnflag 1 removes it.
    world.queue_input("later", "ScriptUnhide", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    REQUIRE(scripts.calls.size() == 2);
    CHECK(scripts.calls[1].statement == "shown()");
    CHECK(world.find("later").empty());
    // Shown when it was not hidden: nothing more.
    world.queue_input("again", "ScriptUnhide", "", 0, kNoEntity, kNoEntity);
    world.queue_input("again", "ScriptUnhide", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    REQUIRE(scripts.calls.size() == 3);
    CHECK(scripts.calls[2].statement == "again()");

    // Entered again by a level change: the hidden ones fire too.
    world.queue_input("again", "ScriptHide", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    world.revisit();
    world.advance(0.1);
    REQUIRE(scripts.calls.size() == 6);
    CHECK(scripts.calls[3].statement == "nameless()");
    CHECK(scripts.calls[4].statement == "again()");
    CHECK(scripts.calls[5].statement == "plain()");
}

TEST_CASE("Entity I/O: map load, relays, delays, scripts, lights") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "logic_auto" "spawnflags" "1" "OnMapLoad" "relay_*,Trigger,,1,-1,," }
{ "classname" "logic_relay" "targetname" "relay_a"
  "OnTrigger" "lamp,TurnOff,,0,-1,,"
  "OnTrigger" "crate,ScriptUnhide,,0.5,1,,"
  "OnTrigger" ",,,2,-1,G.Quest = 2," }
{ "classname" "light" "targetname" "lamp" "style" "32" }
{ "classname" "prop_dynamic" "targetname" "crate" "StartHidden" "1" }
)"),
                &scripts);
    const EntityId crate = named(world, "crate");
    CHECK(world.entity(crate)->hidden());
    CHECK(world.light_style_on(32));
    CHECK(world.stats().generic_classes.count("prop_dynamic") == 0); // It has a class of its own.

    world.start();
    CHECK(world.find("logic_auto").empty()); // Spawnflag 1: removed once fired.
    world.advance(0.9);
    CHECK(world.light_style_on(32)); // The relay's input waits a second.
    world.advance(0.2);
    CHECK_FALSE(world.light_style_on(32));
    CHECK(world.entity(crate)->hidden());
    world.advance(0.5);
    CHECK_FALSE(world.entity(crate)->hidden());
    CHECK(scripts.calls.empty());
    world.advance(2.0);
    REQUIRE(scripts.calls.size() == 1);
    CHECK(scripts.calls[0].statement == "G.Quest = 2");
    CHECK(scripts.calls[0].context.caller == named(world, "relay_a"));
    CHECK(world.stats().unhandled == 0);
}

TEST_CASE("Entity I/O: fire counts, activator, Kill, FireUser") {
    World world(map_from(R"(
{ "classname" "logic_relay" "targetname" "once" "OnTrigger" "!activator,Kill,,0,1,," }
{ "classname" "logic_relay" "targetname" "user" "OnUser2" "once,Trigger,,0,-1,," }
{ "classname" "logic_relay" "targetname" "victim" }
{ "classname" "logic_relay" "targetname" "victim2" }
)"));
    world.start();
    const EntityId victim = named(world, "victim");
    const EntityId victim2 = named(world, "victim2");
    world.queue_input("user", "FireUser2", "", 0, victim, kNoEntity);
    world.advance(0.1);
    CHECK(world.entity(victim)->removed()); // FireUser2 -> OnUser2 -> once -> !activator Kill.
    // The connection fired once and is gone.
    world.queue_input("once", "Trigger", "", 0, victim2, kNoEntity);
    world.advance(0.1);
    CHECK_FALSE(world.entity(victim2)->removed());
    CHECK(world.find("victim").empty());
}

TEST_CASE("Entities: found by class and by key as they come, go and are put back from a save") {
    const auto map = map_from(R"(
{ "classname" "info_target" "targetname" "first" "Message" "one" "message" "two" }
{ "classname" "env_sprite" }
)");
    const auto pairs = [](const char* classname) {
        formats::BspEntityPairs p;
        p.emplace_back("classname", classname);
        return p;
    };
    World world(map, nullptr);
    const std::vector<EntityId> first = world.find_by_class("info_target");
    REQUIRE(first.size() == 1);
    CHECK(world.find_by_class("INFO_Target") == first);
    CHECK(world.find_by_class("info_targe").empty());
    CHECK(world.find_by_class("").empty());
    // One made later is found, one removed no longer is.
    const EntityId made = world.create(pairs("Info_Target"));
    CHECK(world.find_by_class("info_target") == std::vector<EntityId>{first[0], made});
    CHECK(world.find_by_class("info_*") == std::vector<EntityId>{first[0], made});
    world.fire_input(first[0], "Kill", {}, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(world.find_by_class("info_target") == std::vector<EntityId>{made});
    // A save's, put in the place kept for it, after its class was asked for.
    formats::KvNode saved;
    world.save_state(saved);
    auto with_place = map;
    with_place.entity_pairs.emplace_back();
    World other(with_place, nullptr);
    REQUIRE(other.entity_count() == made + 1);
    CHECK(other.find_by_class("info_target") == first);
    other.load_state(saved);
    CHECK(other.find_by_class("info_target") == std::vector<EntityId>{made});

    // Keys: whatever the case, the last of two alike; set, added and read back.
    World keys(map, nullptr);
    Entity& e = *keys.entity(keys.find_by_class("info_target").front());
    CHECK(e.value("MESSAGE") == "two");
    CHECK(e.value("massage").empty()); // As long, with the same ends.
    CHECK(e.value("messag").empty());
    e.set_value("Message", "three");
    e.set_value("new_key", "four");
    CHECK(e.value("message") == "three");
    CHECK(e.value("NEW_KEY") == "four");
}

TEST_CASE("Entity I/O: timers and oscillators") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "logic_timer" "RefireTime" "2" "OnTimer" ",,,0,-1,tick()," }
{ "classname" "logic_timer" "targetname" "osc" "spawnflags" "1" "RefireTime" "1"
  "OnTimerHigh" ",,,0,-1,high()," "OnTimerLow" ",,,0,-1,low()," }
)"),
                &scripts);
    world.start();
    world.advance(4.05);
    std::size_t ticks = 0, highs = 0, lows = 0;
    for (const auto& c : scripts.calls) {
        ticks += c.statement == "tick()";
        highs += c.statement == "high()";
        lows += c.statement == "low()";
    }
    CHECK(ticks == 2);
    CHECK(highs == 2);
    CHECK(lows == 2);
    world.queue_input("osc", "Disable", "", 0, kNoEntity, kNoEntity);
    scripts.calls.clear();
    world.advance(3);
    CHECK(std::none_of(scripts.calls.begin(), scripts.calls.end(), [](const auto& c) { return c.statement != "tick()"; }));
}

TEST_CASE("Entity I/O: FireTimer fires a running timer only, and its wait starts again") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "logic_timer" "targetname" "t" "RefireTime" "10" "OnTimer" ",,,0,-1,tick()," }
)"),
                &scripts);
    world.start();
    const auto ticks = [&] {
        return std::count_if(scripts.calls.begin(), scripts.calls.end(), [](const auto& c) { return c.statement == "tick()"; });
    };
    world.advance(6);
    world.queue_input("t", "FireTimer", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(ticks() == 1);
    world.advance(6); // 12.1 s: the wait it began with would have ended at 10.
    CHECK(ticks() == 1);
    world.advance(4.1); // 16.2 s: ten seconds after it was fired.
    CHECK(ticks() == 2);
    world.queue_input("t", "Disable", "", 0, kNoEntity, kNoEntity);
    world.queue_input("t", "FireTimer", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(ticks() == 2); // Disabled: nothing.
    world.queue_input("t", "Enable", "", 0, kNoEntity, kNoEntity);
    world.advance(9.5);
    CHECK(ticks() == 2);
    world.queue_input("t", "Enable", "", 0, kNoEntity, kNoEntity); // Its wait starts again.
    world.advance(1.0);
    CHECK(ticks() == 2);
    world.advance(9.2);
    CHECK(ticks() == 3);
}

TEST_CASE("Entity I/O: sprites and model skins") {
    World world(map_from(R"(
{ "classname" "env_sprite" "targetname" "lit" "spawnflags" "1" }
{ "classname" "env_sprite" "targetname" "dark" }
{ "classname" "env_sprite" "spawnflags" "4" "model" "sprites/nameless.vmt" }
{ "classname" "prop_dynamic" "targetname" "lamp" "model" "models/a/lamp.mdl" "skin" "1" }
{ "classname" "logic_relay" "targetname" "r" "skin" "3" }
)"));
    world.start();
    const EntityId lit = named(world, "lit"), dark = named(world, "dark"), lamp = named(world, "lamp");
    CHECK_FALSE(world.entity(lit)->hidden()); // "Start on".
    CHECK(world.entity(dark)->hidden());
    // Without a name nothing could turn it on, and the original starts it on whatever its flags.
    for (const EntityId id : world.find_by_class("env_sprite")) {
        if (world.entity(id)->value("model") == "sprites/nameless.vmt") {
            CHECK_FALSE(world.entity(id)->hidden());
        }
    }
    CHECK(world.entity(lamp)->skin() == 1);
    CHECK(world.entity(named(world, "r"))->skin() == -1); // Not a model.
    const auto before = world.revision();
    world.queue_input("lit", "HideSprite", "", 0, kNoEntity, kNoEntity);
    world.queue_input("dark", "ToggleSprite", "", 0, kNoEntity, kNoEntity);
    world.queue_input("lamp", "Skin", "2", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(world.entity(lit)->hidden());
    CHECK_FALSE(world.entity(dark)->hidden());
    CHECK(world.entity(lamp)->skin() == 2);
    CHECK(world.revision() > before);
}

TEST_CASE("Entity I/O: a play-once sprite turns itself off after its frames") {
    // Without the game's files a sprite has one frame: off at once.
    World world(map_from(R"(
{ "classname" "env_sprite" "targetname" "bolt" "spawnflags" "2" "framerate" "10" }
{ "classname" "env_sprite" "targetname" "lamp" "spawnflags" "0" "framerate" "10" }
)"));
    world.start();
    const EntityId bolt = named(world, "bolt"), lamp = named(world, "lamp");
    world.queue_input("bolt", "TurnOn", "", 0, kNoEntity, kNoEntity);
    world.queue_input("lamp", "TurnOn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    world.advance(0.05);
    CHECK(world.entity(bolt)->hidden());
    CHECK_FALSE(world.entity(lamp)->hidden()); // Loops for good.

    // sm_pier_1's lightning: 4 frames at 10 a second, off after 0.3 s;
    // turned on again by its timer, it plays again.
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    World storm(map_from(R"(
{ "classname" "env_sprite" "targetname" "lightning1" "spawnflags" "2" "framerate" "10.0" "model" "materials/sprites/lightning.vmt" }
)"));
    storm.set_files(&fs);
    storm.start();
    const EntityId lightning = named(storm, "lightning1");
    CHECK(storm.entity(lightning)->hidden());
    for (int round = 0; round < 2; ++round) {
        storm.queue_input("lightning1", "TurnOn", "", 0, kNoEntity, kNoEntity);
        storm.advance(0.1);
        CHECK_FALSE(storm.entity(lightning)->hidden());
        storm.advance(0.15);
        CHECK_FALSE(storm.entity(lightning)->hidden());
        storm.advance(0.1);
        CHECK(storm.entity(lightning)->hidden());
        storm.advance(2.0);
        CHECK(storm.entity(lightning)->hidden());
    }
}

// CFuncParticle is built on CEnvParticle: Grout's escape turns volumes of
// fire on, Prelude's rig kills one.
TEST_CASE("Entity I/O: a func_particle is turned on and off as an env_particle is") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "func_particle" "targetname" "escape_particle_1" "active" "0" }
{ "classname" "func_particle" "targetname" "summon" "active" "1" }
)");
    World world(bsp);
    world.start();
    const auto* escape = dynamic_cast<const EnvParticle*>(world.entity(named(world, "escape_particle_1")));
    const auto* summon = dynamic_cast<const EnvParticle*>(world.entity(named(world, "summon")));
    REQUIRE(escape);
    REQUIRE(summon);
    CHECK_FALSE(escape->on());
    CHECK(escape->starts() == 0);
    CHECK((summon->on() && summon->from_start()));
    world.queue_input("escape_particle_1", "TurnOn", "", 0, kNoEntity, kNoEntity);
    world.queue_input("summon", "TurnOff", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK((escape->on() && escape->starts() == 1 && !escape->from_start()));
    CHECK_FALSE(summon->on());
}

TEST_CASE("Entity I/O: FadeGlobalWetness fades the world's wetness; SetRateScale ramps an emitter") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" "wetness_fadein" "10.0" "wetness_fadeout" "20.0" "wetness_fadetarget" "0.0" }
{ "classname" "events_world" "targetname" "world" }
{ "classname" "env_particle" "targetname" "rain" "active" "1" "attach_type" "11" "ramp_scale" "0" "ramp_time" "10" }
{ "classname" "env_particle" "targetname" "flash" "active" "1" }
)");
    World world(bsp);
    world.start();
    const auto* rain = dynamic_cast<const EnvParticle*>(world.entity(named(world, "rain")));
    const auto* flash = dynamic_cast<const EnvParticle*>(world.entity(named(world, "flash")));
    REQUIRE(rain);
    REQUIRE(flash);
    CHECK(world.wetness() == 0.0f);
    CHECK(rain->rate_scale_at(world.time()) == 0.0f); // As its key, from the start.
    CHECK(flash->rate_scale_at(world.time()) == 1.0f);

    const double t0 = world.time();
    world.queue_input("world", "FadeGlobalWetness", "1", 0, kNoEntity, kNoEntity);
    world.queue_input("rain", "SetRateScale", "1", 0, kNoEntity, kNoEntity);
    world.queue_input("flash", "SetRateScale", "-3", 0, kNoEntity, kNoEntity);
    world.advance(5.0);
    // Up a tenth a second (wetness_fadein 10, ramp_time 10).
    CHECK(world.wetness() == doctest::Approx((world.time() - t0) / 10.0).epsilon(0.02));
    CHECK(rain->rate_scale_at(world.time()) == doctest::Approx((world.time() - t0) / 10.0).epsilon(0.02));
    CHECK(flash->rate_scale_at(world.time()) == 0.0f); // Below 0: 0, at once (no ramp time).
    world.advance(6.0);
    CHECK(world.wetness() == 1.0f);
    CHECK(rain->rate_scale_at(world.time()) == 1.0f);

    // Clamped to 1; then down a twentieth a second (wetness_fadeout 20).
    world.queue_input("world", "FadeGlobalWetness", "7", 0, kNoEntity, kNoEntity);
    world.advance(1.0);
    CHECK(world.wetness_target() == 1.0f);
    const double t1 = world.time();
    world.queue_input("world", "FadeGlobalWetness", "0", 0, kNoEntity, kNoEntity);
    world.queue_input("rain", "SetRateScale", "0", 0, kNoEntity, kNoEntity);
    world.advance(10.0);
    CHECK(world.wetness() == doctest::Approx(1.0 - (world.time() - t1) / 20.0).epsilon(0.02));
    CHECK(rain->rate_scale_at(world.time()) == doctest::Approx(0.0).epsilon(0.02));

    // Saved and loaded halfway down: it goes on from there.
    formats::KvNode saved;
    saved.is_block = true;
    world.save_state(saved);
    World again(bsp);
    again.start();
    again.load_state(saved);
    CHECK(again.wetness() == doctest::Approx(world.wetness()));
    again.advance(5.0);
    world.advance(5.0);
    CHECK(again.wetness() == doctest::Approx(world.wetness()));
    CHECK(again.wetness() < 0.5f);
    world.advance(10.0);
    CHECK(world.wetness() == 0.0f);
}

TEST_CASE("Rain: what counts as the maps' rain, and how hard it falls") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "env_particle" "targetname" "follow" "active" "1" "attach_type" "11" "ramp_scale" "0.5" "particle_definition" "Rain_follow2_emitter" }
{ "classname" "env_particle" "targetname" "house" "active" "1" "attach_type" "10" "ramp_scale" "1" "particle_definition" "particles/Rain_follow_emitter.txt" }
{ "classname" "func_particle" "targetname" "box" "active" "0" "ramp_scale" "0.15" "particle_definition" "Rain_Box_emitter" }
{ "classname" "func_particle" "targetname" "thin" "active" "1" "ramp_scale" "0.01" "particle_definition" "particles/rain_box_emitter.txt" }
{ "classname" "func_particle" "targetname" "roofed" "active" "1" "particle_definition" "rain_box__NoPrcipemitter" }
{ "classname" "env_particle" "targetname" "ash" "active" "1" "attach_type" "11" "particle_definition" "particles/sp_observatory_2_Ash_emitter.txt" }
{ "classname" "env_particle" "targetname" "leaves" "active" "1" "attach_type" "11" "particle_definition" "particles/demo_leaf_rain_emitter.txt" }
)");
    World world(bsp);
    world.start();
    const auto at = [&](const char* name) {
        const auto* e = dynamic_cast<const EnvParticle*>(world.entity(named(world, name)));
        REQUIRE(e);
        return e;
    };
    CHECK(at("follow")->rain());
    CHECK_FALSE(at("follow")->rain_box());
    // As far below the player as above (sm_oceanhouse_1's): half as thick.
    CHECK(at("house")->rain());
    CHECK_FALSE(at("house")->rain_box());
    CHECK(at("house")->rain_at(world.time()) == doctest::Approx(0.5f));
    CHECK(at("follow")->rain_at(world.time()) == doctest::Approx(0.5f));
    CHECK(at("box")->rain_box());
    CHECK(at("box")->rain_at(world.time()) == 0.0f); // Off until its trigger is touched.
    world.queue_input("box", "TurnOn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(at("box")->rain_at(world.time()) == 1.0f); // The mods' pier: as dense as the original's rain there.
    CHECK(at("thin")->rain_at(world.time()) == doctest::Approx(0.18f).epsilon(0.05));
    for (const char* other : {"roofed", "ash", "leaves"}) {
        CHECK_FALSE(at(other)->rain());
        CHECK(at(other)->rain_at(world.time()) == 0.0f);
    }
}

TEST_CASE("Entity I/O: sm_hub_1's rain timer brings the rain and the wet streets in") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_hub_1.bsp"));
    World world(bsp);
    world.set_files(&fs);
    world.start();
    std::vector<const EnvParticle*> rain;
    for (const EntityId id : world.find("rain_emitter")) {
        if (const auto* e = dynamic_cast<const EnvParticle*>(world.entity(id));
            e && e->classname() == "env_particle") {
            rain.push_back(e);
        }
    }
    REQUIRE(rain.size() == 2); // The two that follow the player (the sewers' boxes are func_particles).
    CHECK(rain[0]->rate_scale_at(world.time()) == 0.0f);
    CHECK(world.wetness() == 0.0f);
    // rain_on_timer: 180 to 300 s in.
    double fired = -1;
    while (world.time() < 310.0 && fired < 0) {
        world.advance(1.0);
        if (rain[0]->rate_scale() == 1.0f) {
            fired = world.time();
        }
    }
    REQUIRE(fired >= 179.0);
    CHECK(fired <= 302.0);
    CHECK(world.wetness_target() == 0.0f); // FadeGlobalWetness comes 10 s later.
    world.advance(5.0);
    CHECK(rain[0]->rate_scale_at(world.time()) > 0.3f);
    CHECK(rain[0]->rate_scale_at(world.time()) < 0.7f);
    world.advance(10.0);
    CHECK(rain[1]->rate_scale_at(world.time()) == 1.0f);
    CHECK(world.wetness_target() == 1.0f);
    CHECK(world.wetness() > 0.3f);
    world.advance(10.0);
    CHECK(world.wetness() == 1.0f);
}

TEST_CASE("Movers: a swinging door, its portal, a linked door and a knob it carries") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "func_door_rotating" "targetname" "door" "origin" "100 0 0" "distance" "90" "speed" "100"
  "wait" "2" "spawnflags" "256" "linked_door" "door2"
  "OnFullyOpen" ",,,0,-1,opened()," "OnFullyClosed" ",,,0,-1,closed()," }
{ "classname" "func_door_rotating" "targetname" "door2" "origin" "300 0 0" "distance" "90" "speed" "100" "wait" "-1" }
{ "classname" "func_areaportal" "portalnumber" "7" "StartOpen" "0" "target" "door" }
{ "classname" "prop_doorknob" "parentname" "door" "origin" "110 0 40" }
)"),
                &scripts);
    world.start();
    CHECK_FALSE(world.portal_open(7));
    const EntityId door = named(world, "door");
    const EntityId knob = world.find("prop_doorknob")[0];
    CHECK_FALSE(world.render_transform(knob));
    world.queue_input("door", "Open", "", 0, kNoEntity, kNoEntity);
    world.advance(0.45);
    CHECK(world.portal_open(7)); // Opens as the door starts to move.
    // About 45 degrees about z through the door's origin: (110, 0) -> (100 + 10 cos 45, 10 sin 45).
    const auto t = world.render_transform(knob);
    REQUIRE(t);
    const auto p = t->apply({110, 0, 40});
    CHECK(p[0] == doctest::Approx(107.1).epsilon(0.02));
    CHECK(p[1] == doctest::Approx(7.1).epsilon(0.02));
    CHECK(p[2] == doctest::Approx(40));
    world.advance(0.6);
    REQUIRE(scripts.calls.size() == 1);
    CHECK(scripts.calls[0].statement == "opened()");
    CHECK(world.render_transform(named(world, "door2"))); // The linked door opened too.
    world.advance(2.0 + 1.0);                               // Waits 2 s, then closes in 0.9 s.
    REQUIRE(scripts.calls.size() == 2);
    CHECK(scripts.calls[1].statement == "closed()");
    CHECK_FALSE(world.render_transform(door));
    CHECK_FALSE(world.portal_open(7));
    world.advance(1.0);
    CHECK_FALSE(world.render_transform(named(world, "door2"))); // Linked: it closes with it.
}

TEST_CASE("Movers: a door the map turns stands turned, swings from there, and its knobs are not turned again") {
    // As the Smoke Shop's in Clan Quest Mod and the Unofficial Patch: a leaf
    // built along x, stood in a doorway along y by its angles.
    formats::BspFile bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "func_door_rotating" "targetname" "door" "model" "*1" "origin" "100 0 0" "angles" "0 90 0" "distance" "90"
  "speed" "100" "wait" "-1" "spawnflags" "272" }
{ "classname" "prop_doorknob" "targetname" "knob" "parentname" "door" "origin" "104 44 0" }
{ "classname" "func_door_rotating" "targetname" "lever" "model" "*1" "origin" "0 0 0" "angles" "0 270 0" "distance" "90" "speed" "100"
  "wait" "-1" "spawnflags" "144" }
{ "classname" "func_door" "targetname" "sliding" "model" "*1" "origin" "300 0 0" "angles" "0 90 0" }
{ "classname" "func_brush" "targetname" "block" "model" "*1" "origin" "500 0 0" "angles" "0 70 0" }
)");
    bsp.models.resize(2);
    bsp.models[1].mins = {-1, -2, -50};
    bsp.models[1].maxs = {47, 2, 50};
    World world(bsp);
    world.start();
    const auto at = [&](std::string_view name, const formats::Vec3& p) {
        return world.render_transform(named(world, std::string(name))).value_or(Transform{}).apply(p);
    };
    const auto same = [](const formats::Vec3& a, const formats::Vec3& b) {
        for (std::size_t k = 0; k < 3; ++k) {
            CHECK(a[k] == doctest::Approx(b[k]).epsilon(0.001).scale(100));
        }
    };
    // Shut: the leaf's far edge, built at x + 47, is at y + 47.
    same(at("door", {147, 0, 0}), {100, 47, 0});
    CHECK_FALSE(world.render_transform(named(world, "knob"))); // The map puts it on the turned leaf.
    same(at("sliding", {347, 0, 0}), {347, 0, 0});              // Its angles are the way it slides.
    same(at("block", {547, 0, 0}), {500 + 47 * 0.34202f, 47 * 0.93969f, 0});
    // Open: 90 degrees on from there, the knob with it.
    world.queue_input("door", "Open", "", 0, kNoEntity, kNoEntity);
    world.queue_input("lever", "Open", "", 0, kNoEntity, kNoEntity);
    world.advance(1.2);
    same(at("door", {147, 0, 0}), {53, 0, 0});
    same(at("knob", {104, 44, 0}), {56, 4, 0});
    // Its pitch axis is turned too: (0, 1, 0) by 270 degrees is (1, 0, 0).
    same(at("lever", {0, 0, 40}), {0, -40, 0});
    // Shut again, as at first.
    world.queue_input("door", "Close", "", 0, kNoEntity, kNoEntity);
    world.advance(1.2);
    same(at("door", {147, 0, 0}), {100, 47, 0});
    CHECK_FALSE(world.render_transform(named(world, "knob")));
    // SetAngles gives the whole turn, not one on top of the map's.
    REQUIRE(world.set_angles(named(world, "door"), {0, 0, 0}));
    same(at("door", {147, 0, 0}), {147, 0, 0});
    // And SetParent leaves it where it is.
    REQUIRE(world.set_angles(named(world, "door"), {0, 90, 0}));
    world.fire_input(named(world, "door"), "SetParent", "block", kNoEntity, kNoEntity);
    same(at("door", {147, 0, 0}), {100, 47, 0});
}

TEST_CASE("Movers integration: a door the map turns is solid where it stands turned") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    // Vanilla's one turned door is a lever inside a solid prop, so
    // Mercurio's door is given a turn: a quarter, out of its frame.
    for (const char* angles : {"0 0 0", "0 90 0"}) {
        formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/sm_apartment_1.bsp"));
        formats::Vec3 origin{};
        for (auto& pairs : bsp.entity_pairs) {
            const auto value = [&](std::string_view key) -> std::string* {
                for (auto& [k, v] : pairs) {
                    if (k == key) {
                        return &v;
                    }
                }
                return nullptr;
            };
            if (const std::string* n = value("targetname"); n && *n == "door1") {
                std::sscanf(value("origin")->c_str(), "%f %f %f", &origin[0], &origin[1], &origin[2]);
                if (std::string* a = value("angles")) {
                    *a = angles;
                } else {
                    pairs.emplace_back("angles", angles);
                }
            }
        }
        const formats::BspModel& m = bsp.models.at(4);
        const formats::Vec3 middle{(m.mins[0] + m.maxs[0]) * 0.5f, (m.mins[1] + m.maxs[1]) * 0.5f,
                                   (m.mins[2] + m.maxs[2]) * 0.5f};
        const formats::Vec3 built{origin[0] + middle[0], origin[1] + middle[1], origin[2] + middle[2]};
        const bool turned = std::string_view(angles) != "0 0 0";
        const formats::Vec3 now = turned ? formats::Vec3{origin[0] - middle[1], origin[1] + middle[0], origin[2] + middle[2]}
                                         : built;
        World world(bsp);
        world.start();
        const auto door = static_cast<std::int32_t>(named(world, "door1"));
        const auto in_door = [&](const formats::Vec3& p) {
            const Trace t = world.trace(p, p, {0, 0, 0}, {0, 0, 0}, contents::Solid);
            return t.start_solid && t.entity == door;
        };
        CHECK(in_door(now));
        CHECK(in_door(built) != turned);
    }
}

TEST_CASE("Movers: what the map ties to a door that starts open is on it as it stands open") {
    // Turned 90 degrees and swung 90 back, the leaf lies as it was built,
    // and its knob is there (the Unofficial Patch's sp_giovanni_2b, g8). The
    // other's was put on it where it is shut (ch_lotus_1's d2a).
    formats::BspFile bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "func_door_rotating" "targetname" "g8" "model" "*1" "origin" "0 0 0" "angles" "0 90 0" "distance" "90"
  "speed" "100" "wait" "-1" "spawnflags" "275" "OnOpen" ",,,0,-1,opened()," }
{ "classname" "prop_doorknob" "targetname" "knob" "parentname" "g8" "origin" "50 -6 -7" }
{ "classname" "func_door_rotating" "targetname" "d2a" "model" "*1" "origin" "300 0 0" "distance" "90" "speed" "100"
  "wait" "-1" "spawnflags" "273" }
{ "classname" "prop_doorknob" "targetname" "knob2" "parentname" "d2a" "origin" "350 2 -20" }
{ "classname" "func_areaportal" "portalnumber" "7" "StartOpen" "0" "target" "d2a" }
{ "classname" "func_areaportal" "portalnumber" "8" "StartOpen" "0" "target" "g8" }
)");
    bsp.models.resize(2);
    bsp.models[1].mins = {-2, -2, -56};
    bsp.models[1].maxs = {54, 2, 56};
    RecordingScriptHost scripts;
    World world(bsp, &scripts);
    world.start();
    const auto at = [&](std::string_view name, const formats::Vec3& p) {
        return world.render_transform(named(world, std::string(name))).value_or(Transform{}).apply(p);
    };
    const auto same = [](const formats::Vec3& a, const formats::Vec3& b) {
        for (std::size_t k = 0; k < 3; ++k) {
            CHECK(a[k] == doctest::Approx(b[k]).epsilon(0.001).scale(100));
        }
    };
    same(at("g8", {54, 0, 0}), {54, 0, 0});
    same(at("knob", {50, -6, -7}), {50, -6, -7});
    same(at("d2a", {354, 0, 0}), {300, 54, 0});
    same(at("knob2", {350, 2, -20}), {298, 50, -20});
    CHECK(world.portal_open(7));       // d2a stands out of its frame,
    CHECK_FALSE(world.portal_open(8)); // g8 in it.
    // Both count as closed there: Close does nothing, Open swings them to the
    // map's angles (the ambush behind g8 waits on its Open and its OnOpen).
    world.queue_input("g8", "Close", "", 0, kNoEntity, kNoEntity);
    world.advance(1.2);
    same(at("g8", {54, 0, 0}), {54, 0, 0});
    CHECK(scripts.calls.empty());
    world.queue_input("g8", "Open", "", 0, kNoEntity, kNoEntity);
    world.queue_input("d2a", "Open", "", 0, kNoEntity, kNoEntity);
    world.advance(1.2);
    REQUIRE(scripts.calls.size() == 1);
    CHECK(scripts.calls[0].statement == "opened()");
    same(at("g8", {54, 0, 0}), {0, 54, 0});
    same(at("knob", {50, -6, -7}), {6, 50, -7});
    same(at("knob2", {350, 2, -20}), {350, 2, -20});
    CHECK_FALSE(world.portal_open(7));
    CHECK(world.portal_open(8));
    // A save keeps them so; one from before the two places were swapped had
    // them the other way round.
    formats::KvNode saved;
    world.save_state(saved);
    World again(bsp);
    again.start();
    again.load_state(saved);
    same(again.render_transform(named(again, "g8")).value_or(Transform{}).apply({54, 0, 0}), {0, 54, 0});
    const auto old = [](auto& self, formats::KvNode& n) -> void {
        std::erase_if(n.children, [](const formats::KvNode& c) { return c.key == "swapped" || c.key == "swing"; });
        for (formats::KvNode& c : n.children) {
            self(self, c);
        }
    };
    old(old, saved);
    World older(bsp);
    older.start();
    older.load_state(saved);
    same(older.render_transform(named(older, "g8")).value_or(Transform{}).apply({54, 0, 0}), {54, 0, 0});
}

TEST_CASE("Movers: a func_movelinear lift") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "func_movelinear" "targetname" "lift" "origin" "0 0 0" "angles" "-90 0 0" "startposition" "0.25"
  "speed" "100" "movedistance" "160" "OnReachEnd" ",,,0,-1,top()," "OnReachStart" ",,,0,-1,bottom(),"
  "OnStop" ",,,0,-1,stop()," "OnMoveTowardsEnd" ",,,0,-1,up()," }
)"),
                &scripts);
    world.start();
    const EntityId lift = named(world, "lift");
    // A quarter of the way up to begin with.
    auto t = world.render_transform(lift);
    REQUIRE(t);
    CHECK(t->translation[2] == doctest::Approx(40.0).epsilon(0.01));
    world.queue_input("lift", "Open", "", 0, kNoEntity, kNoEntity);
    world.advance(0.7); // 120 units to go at 100 a second: on its way.
    t = world.render_transform(lift);
    REQUIRE(t);
    CHECK(t->translation[2] > 100.0);
    CHECK(t->translation[2] < 160.0);
    REQUIRE(scripts.calls.size() == 1);
    CHECK(scripts.calls[0].statement == "up()");
    world.advance(0.7);
    t = world.render_transform(lift);
    REQUIRE(t);
    CHECK(t->translation[2] == doctest::Approx(160.0));
    REQUIRE(scripts.calls.size() == 3);
    CHECK(scripts.calls[1].statement == "top()");
    CHECK(scripts.calls[2].statement == "stop()");
    world.advance(5.0); // It stays: no wait.
    CHECK(world.render_transform(lift)->translation[2] == doctest::Approx(160.0));
    world.queue_input("lift", "SetPosition", "0.5", 0, kNoEntity, kNoEntity);
    world.advance(1.0);
    CHECK(world.render_transform(lift)->translation[2] == doctest::Approx(80.0));
    REQUIRE(scripts.calls.size() == 4);
    CHECK(scripts.calls[3].statement == "stop()"); // Neither end reached.
    world.queue_input("lift", "Close", "", 0, kNoEntity, kNoEntity);
    world.advance(1.0);
    CHECK_FALSE(world.render_transform(lift)); // At its start: no motion.
    REQUIRE(scripts.calls.size() == 6);
    CHECK(scripts.calls[4].statement == "bottom()");
    CHECK(scripts.calls[5].statement == "stop()");
}

TEST_CASE("Movers: a prop_mover moved to its destination and back, turned on one of its angles") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "prop_mover" "targetname" "cage" "origin" "0 0 100" "angles" "0 90 0" "move_dest" "0 0 -150"
  "move_speed" "250" "rot_axis" "0" "rot_dist" "90" "rot_speed" "90" "OnLinearMoveDone" ",,,0,-1,landed()," }
{ "classname" "info_target" "targetname" "rider" "origin" "10 0 100" "parentname" "cage" }
)"),
                &scripts);
    world.start();
    const EntityId cage = named(world, "cage");
    CHECK_FALSE(world.render_transform(cage));
    // 250 units down at 250 a second: halfway at half a second, there at one.
    world.queue_input("cage", "MoveToDest", "", 0, kNoEntity, kNoEntity);
    world.advance(0.5);
    REQUIRE(world.render_transform(cage));
    CHECK(world.entity(cage)->position()[2] == doctest::Approx(-25.0f).epsilon(0.05));
    CHECK(scripts.calls.empty());
    world.advance(0.6);
    CHECK(world.entity(cage)->position()[2] == doctest::Approx(-150.0f));
    REQUIRE(scripts.calls.size() == 1);
    CHECK(scripts.calls[0].statement == "landed()");
    // Its child rides along.
    const auto rider = world.render_transform(named(world, "rider"));
    REQUIRE(rider);
    CHECK(rider->apply(world.entity(named(world, "rider"))->origin())[2] == doctest::Approx(-150.0f));
    // Turned: rot_dist on its pitch (rot_axis 0) at 90 a second. Facing +y,
    // a point ahead of it ends up below it.
    world.queue_input("cage", "RotateToDest", "", 0, kNoEntity, kNoEntity);
    world.advance(1.1);
    const auto turned = world.render_transform(cage);
    REQUIRE(turned);
    const formats::Vec3 ahead = turned->apply({0, 10, 100});
    CHECK(ahead[0] == doctest::Approx(0.0f).epsilon(0.01));
    CHECK(ahead[1] == doctest::Approx(0.0f).epsilon(0.01));
    CHECK(ahead[2] == doctest::Approx(-160.0f).epsilon(0.01));
    CHECK(scripts.calls.size() == 1); // A turn's end fires nothing.
    // And home again.
    world.queue_input("cage", "RotateToHome", "", 0, kNoEntity, kNoEntity);
    world.queue_input("cage", "MoveToHome", "", 0, kNoEntity, kNoEntity);
    world.advance(1.2);
    CHECK_FALSE(world.render_transform(cage));
    CHECK(scripts.calls.size() == 2);
    // Already there: done at once.
    world.queue_input("cage", "MoveToHome", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK(scripts.calls.size() == 3);
}

TEST_CASE("Screen fades: env_fade out, out and back in, in; colours mixed; the activator's alone") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "env_fade" "targetname" "out" "duration" "2" "holdtime" "1" "renderamt" "255" "rendercolor" "0 0 0"
  "OnBeginFade" ",,,0,-1,began()," }
{ "classname" "env_fade" "targetname" "outin" "spawnflags" "8" "duration" "1" "holdtime" "2" "renderamt" "255" "rendercolor" "255 255 255" }
{ "classname" "env_fade" "targetname" "in" "spawnflags" "1" "duration" "2" "holdtime" "1" "renderamt" "128" "rendercolor" "255 0 0" }
{ "classname" "env_fade" "targetname" "mine" "spawnflags" "4" "duration" "1" "holdtime" "1" "renderamt" "255" "rendercolor" "0 0 0" }
)"),
                &scripts);
    world.start();
    CHECK(world.screen_fade() == 0.0f);
    // Out: up over 2 s, held 1 s, then gone.
    world.queue_input("out", "Fade", "", 0, kNoEntity, kNoEntity);
    world.advance(1.0);
    CHECK(world.screen_fade() == doctest::Approx(0.5f).epsilon(0.05));
    REQUIRE(scripts.calls.size() == 1);
    CHECK(scripts.calls[0].statement == "began()");
    world.advance(1.5);
    CHECK(world.screen_fade() == doctest::Approx(1.0f));
    world.advance(0.6);
    CHECK(world.screen_fade() == 0.0f);
    // Out and back in: up over 1 s, held 2 s, down over 1 s.
    world.queue_input("outin", "Fade", "", 0, kNoEntity, kNoEntity);
    world.advance(0.5);
    CHECK(world.screen_fade() == doctest::Approx(0.5f).epsilon(0.05));
    CHECK(world.screen_fade_view().color[0] == doctest::Approx(1.0f)); // White.
    world.advance(2.0);
    CHECK(world.screen_fade() == doctest::Approx(1.0f));
    world.advance(1.0);
    CHECK(world.screen_fade() == doctest::Approx(0.5f).epsilon(0.05));
    world.advance(0.6);
    CHECK(world.screen_fade() == 0.0f);
    // In: held at its alpha (128) 1 s, then down over 2 s; with another,
    // the colours averaged and the most opaque one's alpha.
    world.queue_input("in", "Fade", "", 0, kNoEntity, kNoEntity);
    world.advance(0.5);
    CHECK(world.screen_fade() == doctest::Approx(128.0f / 255.0f).epsilon(0.01));
    world.queue_input("out", "Fade", "", 0, kNoEntity, kNoEntity);
    world.advance(1.5);
    const auto both = world.screen_fade_view();
    CHECK(both.color[0] == doctest::Approx(0.5f));
    CHECK(both.color[1] == doctest::Approx(0.0f));
    CHECK(both.alpha == doctest::Approx(0.75f).epsilon(0.05)); // The black one, 1.5 s into its 2.
    world.advance(5.0);
    CHECK(world.screen_fade() == 0.0f);
    // The activator's alone: someone else sets it off, no fade (its output
    // still fires).
    world.queue_input("mine", "Fade", "", 0, kNoEntity, kNoEntity);
    world.advance(0.5);
    CHECK(world.screen_fade() == 0.0f);
}

TEST_CASE("Movers: a sliding door and a fan") {
    formats::BspFile bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "func_door" "targetname" "slide" "model" "*1" "angles" "-90 0 0" "speed" "50" "lip" "8" "wait" "-1" }
{ "classname" "func_rotating" "targetname" "fan" "origin" "0 0 100" "maxspeed" "90" "spawnflags" "1" }
)");
    bsp.models.resize(2);
    bsp.models[1].mins = {0, 0, 0};
    bsp.models[1].maxs = {64, 8, 100}; // Moves up by (100 - 2) - 8 = 90 units.
    World world(bsp);
    world.start();
    world.queue_input("slide", "Open", "", 0, kNoEntity, kNoEntity);
    world.advance(3.0);
    const auto t = world.render_transform(named(world, "slide"));
    REQUIRE(t);
    CHECK(t->translation[0] == doctest::Approx(0).epsilon(0.001));
    CHECK(t->translation[2] == doctest::Approx(90));
    // The fan: 90 degrees a second about z through (0, 0, 100).
    const auto f = world.render_transform(named(world, "fan"));
    REQUIRE(f);
    const auto p = f->apply({10, 0, 100});
    CHECK(std::hypot(p[0], p[1]) == doctest::Approx(10));
    world.queue_input("fan", "Stop", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    const auto stopped = world.render_transform(named(world, "fan"))->apply({10, 0, 100});
    world.advance(1.0);
    CHECK(world.render_transform(named(world, "fan"))->apply({10, 0, 100})[0] == doctest::Approx(stopped[0]));
}

TEST_CASE("Entity I/O: every shipped map runs") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    std::size_t maps = 0, entities = 0, outputs = 0, inputs = 0, scripts = 0;
    std::map<std::string, std::size_t> unhandled;
    for (const std::string& path : fs.list_files()) {
        if (!path.starts_with("maps/") || !path.ends_with(".bsp")) {
            continue;
        }
        const auto data = fs.read(path);
        REQUIRE(data);
        const auto bsp = formats::parse_bsp(*data);
        CHECK(bsp.entity_pairs.size() == bsp.entities.size());
        World world(bsp);
        // The map's own connections: what NPC makers and templates spawn
        // later adds theirs.
        outputs += world.stats().outputs;
        world.start();
        for (int step = 0; step < 300; ++step) {
            world.advance(0.1);
        }
        ++maps;
        entities += world.stats().entities;
        inputs += world.stats().inputs;
        scripts += world.stats().scripts;
        for (const auto& [name, n] : world.stats().unhandled_inputs) {
            unhandled[name] += n;
        }
    }
    CHECK(maps == 101);
    CHECK(outputs == 16225); // 8 of them math_counter OutValue, 3 game_ui's (PlayerOn, PressedAttack), the rest On...
    std::vector<std::pair<std::size_t, std::string>> top;
    for (const auto& [name, n] : unhandled) {
        top.emplace_back(n, name);
    }
    std::sort(top.rbegin(), top.rend());
    std::cout << "sim: " << maps << " maps, " << entities << " entities, " << outputs << " outputs; in the first 30 s "
              << inputs << " inputs, " << scripts << " scripts; most unhandled:";
    for (std::size_t i = 0; i < std::min<std::size_t>(top.size(), 12); ++i) {
        std::cout << " " << top[i].second << " " << top[i].first;
    }
    std::cout << "\n";
}

TEST_CASE("Collision: player starts, floors, walls, and agreement with line-of-sight") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const formats::Vec3 mins{-16, -16, 0}, maxs{16, 16, 72};
    std::size_t maps = 0, starts = 0, embedded = 0, stuck = 0, floors = 0, walls = 0, compared = 0, missed = 0;
    std::string notes;
    std::mt19937 rng(7);
    for (const std::string& path : fs.list_files()) {
        if (!path.starts_with("maps/") || !path.ends_with(".bsp")) {
            continue;
        }
        const auto bsp = formats::parse_bsp(*fs.read(path));
        World world(bsp);
        world.start();
        ++maps;
        for (const auto& e : bsp.entities) {
            const auto cls = e.find("classname");
            const auto o = e.find("origin");
            if (cls == e.end() || cls->second != "info_player_start" || o == e.end()) {
                continue;
            }
            formats::Vec3 p{};
            std::sscanf(o->second.c_str(), "%f %f %f", &p[0], &p[1], &p[2]);
            ++starts;
            p[2] += 1.0f; // The player spawns a unit above its spawn point, as in Source.
            if (world.trace(p, p, mins, maxs).start_solid) {
                // A few starts sit inside geometry (a cutscene's taxi); lift out of it.
                ++embedded;
                notes += " embedded:" + path;
                int lift = 1;
                while (lift <= 64 && world.trace({p[0], p[1], p[2] + lift}, {p[0], p[1], p[2] + lift}, mins, maxs).start_solid) {
                    ++lift;
                }
                if (lift > 64) {
                    ++stuck;
                    continue;
                }
                p[2] += static_cast<float>(lift);
            }
            const Trace down = world.trace(p, {p[0], p[1], p[2] - 1024}, mins, maxs);
            const bool floor = down.fraction < 1 && down.normal[2] > 0.7f;
            floors += floor;
            if (floor && p[2] - down.end[2] > 128) {
                notes += " high:" + path; // Standing on a static prop (no collision for those yet).
            }
            const Trace across = world.trace(p, {p[0] + 16384, p[1], p[2]}, mins, maxs);
            walls += across.fraction < 1;
        }
        // Point traces against the world: where the leaf-based line test is
        // blocked, the trace is too. (The trace also stops at detail brushes,
        // windows and displacements, which the leaves do not hold.)
        const auto& w = bsp.models[0];
        std::uniform_real_distribution<float> ux(w.mins[0], w.maxs[0]), uy(w.mins[1], w.maxs[1]), uz(w.mins[2], w.maxs[2]);
        for (int i = 0; i < 50; ++i) {
            const formats::Vec3 a{ux(rng), uy(rng), uz(rng)}, b{ux(rng), uy(rng), uz(rng)};
            if ((bsp.leafs[bsp.leaf_at(a)].contents & formats::contents::Solid) ||
                (bsp.leafs[bsp.leaf_at(b)].contents & formats::contents::Solid)) {
                continue; // The void around a map is solid to the leaf test but holds no brushes.
            }
            ++compared;
            if (bsp.segment_blocked(a, b)) {
                const Trace t = world.collision().trace(0, a, b, {0, 0, 0}, {0, 0, 0}, contents::Solid);
                missed += t.fraction == 1 && !t.start_solid;
            }
        }
    }
    CHECK(maps == 101);
    MESSAGE(starts << " player starts: " << embedded << " embedded, " << stuck << " stuck, " << floors << " above a floor, "
                   << walls << " with a wall along +x; " << missed << " of " << compared
                   << " blocked lines missed by the trace;" << notes);
    CHECK(stuck == 0);
    CHECK(floors == starts);
    CHECK(missed == 0);
}

TEST_CASE("Player: a window opening stops them on the ground, not in the air") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const auto data = fs.read("maps/sm_pawnshop_1.bsp");
    REQUIRE(data);
    const formats::BspFile bsp = formats::parse_bsp(*data);
    World world(bsp);
    world.start();
    Player& player = world.spawn_player();
    UserCommand run, idle;
    run.yaw = idle.yaw = player.facing();
    for (int i = 0; i < 20; ++i) {
        player.move(world, idle, 0.05f); // Onto the floor.
    }
    REQUIRE(player.on_ground());
    const auto flat = [&] { return std::hypot(player.velocity()[0], player.velocity()[1]); };
    for (int turn = 0; turn < 8 && flat() < 50.0f; ++turn) {
        run.yaw = idle.yaw = player.facing() + 45.0f * static_cast<float>(turn); // A way that is free.
        run.forward = 1.0f;
        for (int i = 0; i < 4; ++i) {
            player.move(world, run, 0.05f);
        }
    }
    REQUIRE(flat() >= 50.0f);
    player.halt();
    const formats::Vec3 at = player.feet();
    for (int i = 0; i < 5; ++i) {
        player.move(world, idle, 0.05f);
    }
    CHECK(player.feet()[0] == doctest::Approx(at[0]));
    CHECK(player.feet()[1] == doctest::Approx(at[1]));
    player.launch({60.0f, 0.0f, 200.0f});
    player.halt();
    CHECK(player.velocity()[0] == 60.0f);
    CHECK(player.velocity()[2] == 200.0f);
}

TEST_CASE("Player: water: the level by depth, swimming up, and floating") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    // The deepest water leaf among the maps with water.
    std::optional<formats::BspFile> found;
    std::string map;
    formats::Vec3 bottom{};
    float surface = 0, depth = 0;
    for (const char* name : {"hw_warrens_2", "hw_hub_1", "la_hub_1", "ch_temple_2", "hw_warrens_4", "hw_ash_sewer_1"}) {
        const auto data = fs.read(std::string("maps/") + name + ".bsp");
        if (!data) {
            continue;
        }
        formats::BspFile bsp = formats::parse_bsp(*data);
        // The tallest leaf of water contents: its top is the surface there
        // (the leaf water's surface_z is a sentinel on some).
        for (const formats::BspLeaf& leaf : bsp.leafs) {
            if (!(leaf.contents & formats::contents::Water) || (leaf.contents & formats::contents::Solid)) {
                continue;
            }
            const float d = static_cast<float>(leaf.maxs[2] - leaf.mins[2]);
            if (d > depth && leaf.maxs[0] - leaf.mins[0] >= 48 && leaf.maxs[1] - leaf.mins[1] >= 48) {
                depth = d;
                surface = leaf.maxs[2];
                bottom = {(leaf.mins[0] + leaf.maxs[0]) * 0.5f, (leaf.mins[1] + leaf.maxs[1]) * 0.5f,
                          static_cast<float>(leaf.mins[2])};
                map = name;
                found = bsp;
            }
        }
        if (depth >= 80) {
            break;
        }
    }
    REQUIRE(found);
    REQUIRE(depth >= 80);
    World world(*found);
    world.start();
    Player& player = world.spawn_player();
    // The surface proper: the highest point above the bottom still in water
    // (the leaf's bounds are loose).
    const auto in_water = [&](float z) {
        const formats::Vec3 p{bottom[0], bottom[1], z};
        return world.trace(p, p, {0, 0, 0}, {0, 0, 0}, contents::Water).start_solid;
    };
    REQUIRE(in_water(bottom[2] + 2.0f));
    surface = bottom[2] + 2.0f;
    while (surface < bottom[2] + 4096.0f && in_water(surface + 4.0f)) {
        surface += 4.0f;
    }
    depth = surface - bottom[2];
    MESSAGE("water in " << map << " at " << bottom[0] << " " << bottom[1] << " " << bottom[2] << ", surface " << surface
                        << ", depth " << depth);
    REQUIRE(depth >= 80);
    // Standing on the bottom: swimming (the waist under), the eyes under if it is deep enough.
    REQUIRE(player.teleport(world, {bottom[0], bottom[1], bottom[2] + 2.0f}));
    UserCommand idle;
    player.move(world, idle, 0.05f);
    CHECK(player.water_level() >= 2);
    if (depth >= 70) {
        CHECK(player.water_level() == 3);
    }
    // Only the feet in it near the surface.
    REQUIRE(player.teleport(world, {bottom[0], bottom[1], surface - 10.0f}));
    player.move(world, idle, 0.05f);
    CHECK(player.water_level() == 1);
    // Swimming up with the jump key: it rises. Let go at the bottom, it
    // rises slowly by itself (40 units a second x 0.8; WaterMove,
    // vampire.dll 0x101200c0), to float at the surface: test_water.cpp.
    REQUIRE(player.teleport(world, {bottom[0], bottom[1], bottom[2] + 2.0f}));
    UserCommand up;
    up.jump = true;
    for (int i = 0; i < 40; ++i) {
        player.move(world, up, 0.05f);
    }
    const float risen = player.feet()[2];
    CHECK(risen > bottom[2] + 30.0f);
    REQUIRE(player.teleport(world, {bottom[0], bottom[1], bottom[2] + 2.0f}));
    for (int i = 0; i < 20; ++i) {
        player.move(world, idle, 0.05f);
    }
    CHECK(player.feet()[2] == doctest::Approx(bottom[2] + 2.0f + 28.0f).epsilon(0.05));
    // +moveup swims straight up too (cl_upspeed); +movedown down.
    REQUIRE(player.teleport(world, {bottom[0], bottom[1], bottom[2] + 2.0f}));
    UserCommand moveup;
    moveup.up = 1.0f;
    for (int i = 0; i < 20; ++i) {
        player.move(world, moveup, 0.05f);
    }
    const float climbed = player.feet()[2];
    CHECK(climbed > bottom[2] + 20.0f);
    UserCommand movedown;
    movedown.up = -1.0f;
    for (int i = 0; i < 10; ++i) {
        player.move(world, movedown, 0.05f);
    }
    CHECK(player.feet()[2] < climbed - 10.0f);
}

TEST_CASE("Player: ladders: climbing a ladder brush, and leaping off it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/sm_hub_1.bsp"));
    World world(bsp);
    world.start();
    Player& player = world.spawn_player();
    // A ladder brush (CONTENTS_LADDER), its box from its axial sides, and a
    // side of it the player can stand before, facing it.
    bool found = false;
    formats::Vec3 stand{};
    float yaw = 0;
    for (std::size_t b = 0; b < bsp.brushes.size() && !found; ++b) {
        const formats::BspBrush& brush = bsp.brushes[b];
        if (!(brush.contents & contents::Ladder)) {
            continue;
        }
        formats::Vec3 lo{-1e9f, -1e9f, -1e9f}, hi{1e9f, 1e9f, 1e9f};
        for (std::int32_t s = 0; s < brush.num_sides; ++s) {
            const formats::BspBrushSide& side = bsp.brush_sides[static_cast<std::size_t>(brush.first_side + s)];
            const formats::BspPlane& plane = bsp.planes[side.plane];
            for (int k = 0; k < 3; ++k) {
                if (plane.normal[k] > 0.99f) {
                    hi[k] = std::min(hi[k], plane.dist);
                } else if (plane.normal[k] < -0.99f) {
                    lo[k] = std::max(lo[k], -plane.dist);
                }
            }
        }
        if (hi[0] - lo[0] > 4096 || hi[1] - lo[1] > 4096 || hi[2] - lo[2] > 4096 || hi[2] - lo[2] < 192) {
            continue;
        }
        // Before each of its four sides in turn.
        const formats::Vec3 centre{(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, lo[2]};
        const float tries[4][3] = {{lo[0] - 24, centre[1], 0}, {hi[0] + 24, centre[1], 180},
                                   {centre[0], lo[1] - 24, 90}, {centre[0], hi[1] + 24, 270}};
        for (const auto& t : tries) {
            if (!player.teleport(world, {t[0], t[1], lo[2]})) {
                continue;
            }
            // Settle on the floor, then push into the ladder for a second.
            UserCommand idle;
            for (int i = 0; i < 20; ++i) {
                player.move(world, idle, 0.05f);
            }
            if (!player.on_ground()) {
                continue;
            }
            const float start = player.feet()[2];
            UserCommand push;
            push.forward = 1;
            push.yaw = t[2];
            for (int i = 0; i < 20; ++i) {
                player.move(world, push, 0.05f);
            }
            if (player.on_ladder() && player.feet()[2] > start + 80.0f) {
                found = true;
                stand = {t[0], t[1], lo[2]};
                yaw = t[2];
                MESSAGE("ladder brush " << b << " climbed from " << t[0] << " " << t[1] << " " << lo[2] << " facing "
                                        << t[2] << ": up " << player.feet()[2] - start << " in a second");
                break;
            }
        }
    }
    REQUIRE(found);
    // Hanging there without a key: it stays; back climbs down; jump leaps off.
    UserCommand hold;
    hold.yaw = yaw;
    const float hung = player.feet()[2];
    for (int i = 0; i < 20; ++i) {
        player.move(world, hold, 0.05f);
    }
    CHECK(player.on_ladder());
    CHECK(player.feet()[2] == doctest::Approx(hung).epsilon(0.01));
    UserCommand down = hold;
    down.forward = -1;
    for (int i = 0; i < 6; ++i) {
        player.move(world, down, 0.05f);
    }
    CHECK(player.feet()[2] < hung - 20.0f);
    // The view picks the way (vampire.dll 0x10123540: the pitched forward
    // folded up the face): forward looking down past 45 degrees descends,
    // looking up climbs; always at rules.txt's 100 a second (OpenBL's: the
    // original's speed follows the fold, nothing at 45 degrees down).
    const auto climbs = [&](const UserCommand& cmd, int frames) {
        const float from = player.feet()[2];
        for (int i = 0; i < frames; ++i) {
            player.move(world, cmd, 0.05f);
        }
        return player.feet()[2] - from;
    };
    UserCommand look_down = hold;
    look_down.forward = 1;
    look_down.pitch = 60; // Down positive.
    CHECK(climbs(look_down, 6) == doctest::Approx(-30.0f).epsilon(0.1));
    CHECK(player.on_ladder());
    UserCommand look_up = look_down;
    look_up.pitch = -30;
    CHECK(climbs(look_up, 6) == doctest::Approx(30.0f).epsilon(0.1));
    UserCommand level = look_down;
    level.pitch = 0;
    CHECK(climbs(level, 4) == doctest::Approx(20.0f).epsilon(0.1));
    // Near 45 degrees down the way already taken is kept (the original
    // would crawl down at 12 a second here); pressed afresh there, the
    // original's way, at the full speed.
    UserCommand near = level;
    near.pitch = 50;
    CHECK(climbs(near, 4) == doctest::Approx(20.0f).epsilon(0.1));
    climbs(hold, 1);
    CHECK(climbs(near, 4) == doctest::Approx(-20.0f).epsilon(0.1));
    // The side keys stop at its edge, not off it (OpenBL's); this ladder's
    // brush is too narrow for the hull to slide at all.
    for (const float side : {1.0f, -1.0f}) {
        UserCommand sideways = hold;
        sideways.side = side;
        const float at = player.feet()[2];
        float moved = 0;
        for (int i = 0; i < 80; ++i) {
            const formats::Vec3 was = player.feet();
            player.move(world, sideways, 0.05f);
            moved += std::hypot(player.feet()[0] - was[0], player.feet()[1] - was[1]);
        }
        CHECK(player.on_ladder());
        CHECK(player.feet()[2] == doctest::Approx(at).epsilon(0.01));
        CHECK(moved < 150.0f); // Not 4 seconds of it: stopped at the edge.
    }
    UserCommand leap = hold;
    leap.jump = true;
    player.move(world, leap, 0.05f);
    CHECK_FALSE(player.on_ladder());
    const formats::Vec3 v = player.velocity();
    CHECK(std::sqrt(v[0] * v[0] + v[1] * v[1]) > 100.0f);
}

TEST_CASE("Player: ladders: a grate fallen open hangs as one, the crypt's climbed out of its pit") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/sp_giovanni_4.bsp"));
    World world(bsp);
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);
    world.queue_input("trap1", "Open", "", 0, kNoEntity, kNoEntity);
    world.queue_input("trap1b", "Open", "", 0, kNoEntity, kNoEntity);
    for (int i = 0; i < 120; ++i) {
        world.advance(1.0 / 60.0);
    }
    REQUIRE(player.teleport(world, {-1800.0f, 2627.0f, -900.0f}));
    UserCommand cmd;
    cmd.yaw = 180.0f;
    cmd.forward = 1.0f;
    bool climbed = false;
    float highest = player.feet()[2];
    for (int i = 0; i < 60 * 4; ++i) {
        world.advance(1.0 / 60.0);
        player.move(world, cmd, 1.0f / 60.0f);
        climbed = climbed || player.on_ladder();
        highest = std::max(highest, player.feet()[2]);
    }
    CHECK(climbed);
    // Out at the top: the pit is as wide as the passage, so they stand on
    // the grate's upper edge by the wall, and walk along it to the floor.
    CHECK(highest > -753.0f);
    CHECK(player.on_ground());
    cmd.yaw = 90.0f;
    for (int i = 0; i < 60 * 2; ++i) {
        world.advance(1.0 / 60.0);
        player.move(world, cmd, 1.0f / 60.0f);
    }
    CHECK(player.on_ground());
    CHECK(player.feet()[2] > -760.0f);
    CHECK(player.feet()[1] > 2760.0f);
}

TEST_CASE("Player: ladders: the side keys slide along a wide ladder to its edges") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    // hw_warrens_4's shaft: a ladder brush 64 wide (y -1247 to -1183) with
    // its face at x 3032, its rungs 32 wide in the middle; the body slides
    // to 24 inside each edge (half the hull and a hand) and no further.
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/hw_warrens_4.bsp"));
    World world(bsp);
    world.start();
    Player& player = world.spawn_player();
    REQUIRE(player.teleport(world, {3049, -1216, 2760}));
    UserCommand on;
    on.forward = 1;
    on.yaw = 181;
    for (int i = 0; i < 10; ++i) {
        player.move(world, on, 0.05f);
    }
    REQUIRE(player.on_ladder());
    for (const auto& [side, edge] : {std::pair{-1.0f, -1223.0f}, std::pair{1.0f, -1207.0f}}) {
        UserCommand sideways;
        sideways.yaw = 181;
        sideways.side = side;
        for (int i = 0; i < 80; ++i) {
            player.move(world, sideways, 0.05f);
        }
        CHECK(player.on_ladder());
        CHECK(player.feet()[1] == doctest::Approx(edge).epsilon(0.002));
    }
}

TEST_CASE("Player: standing, falling, jumping, and walking every map without passing into solid") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    {
        const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
        World world(bsp);
        world.start();
        Player& player = world.spawn_player();
        CHECK(world.find("!player").empty()); // A keyword, not a name...
        world.queue_input("!player", "FireUser1", "", 0, kNoEntity, kNoEntity);
        world.advance(0.1);
        CHECK(world.stats().inputs >= 1); // ...that reaches the player.
        auto run = [&](const UserCommand& cmd, float seconds) {
            for (float t = 0; t < seconds; t += 1.0f / 60.0f) {
                player.move(world, cmd, 1.0f / 60.0f);
            }
        };
        // The start floats 8 units above its floor; the player settles on it.
        const formats::Vec3 spawn = player.feet();
        const Trace floor = world.trace(spawn, {spawn[0], spawn[1], spawn[2] - 256}, player.mins(), player.maxs());
        run({}, 1.0f);
        CHECK(player.on_ground());
        CHECK(player.feet()[2] == doctest::Approx(floor.end[2]).epsilon(0.001));
        const formats::Vec3 start = player.feet();
        // Dropped from 40 units, it lands where it stood.
        REQUIRE(player.teleport(world, {start[0], start[1], start[2] + 40}));
        CHECK_FALSE(player.on_ground());
        run({}, 2.0f);
        CHECK(player.on_ground());
        CHECK(std::abs(player.feet()[2] - start[2]) < 0.5f);
        // A jump held rises about 65 units in 0.82 s (rules.txt's 185 units
        // a second, kept for 0.2 s while held); a tapped one about 28 in 0.62 s.
        for (const bool held : {true, false}) {
            float top = player.feet()[2];
            UserCommand jump;
            jump.jump = true;
            CHECK_FALSE(player.jumping());
            player.move(world, jump, 1.0f / 60.0f);
            CHECK(player.jumping()); // Until it lands.
            int air = 1;
            for (int i = 0; i < 90; ++i) {
                player.move(world, held ? jump : UserCommand{}, 1.0f / 60.0f);
                top = std::max(top, player.feet()[2]);
                air += player.jumping() ? 1 : 0;
            }
            CHECK(top - start[2] == doctest::Approx(held ? 65.5f : 28.5f).epsilon(0.08));
            CHECK(air / 60.0f == doctest::Approx(held ? 0.82f : 0.62f).epsilon(0.08));
            CHECK_FALSE(player.jumping());
            player.move(world, {}, 1.0f / 60.0f); // Let go, to jump again.
        }
    }
    std::size_t maps = 0, walks = 0, inside = 0, moved = 0;
    for (const std::string& path : fs.list_files()) {
        if (!path.starts_with("maps/") || !path.ends_with(".bsp")) {
            continue;
        }
        const auto bsp = formats::parse_bsp(*fs.read(path));
        World world(bsp);
        world.start();
        Player& player = world.spawn_player();
        const formats::Vec3 start = player.feet();
        ++maps;
        for (int d = 0; d < 8; ++d) {
            player.teleport(world, start);
            UserCommand cmd;
            cmd.forward = 1;
            cmd.yaw = d * 45.0f;
            for (int i = 0; i < 120; ++i) {
                player.move(world, cmd, 1.0f / 60.0f);
            }
            ++walks;
            const auto p = player.feet();
            moved += std::hypot(p[0] - start[0], p[1] - start[1]) > 16;
            if (world.trace(p, p, player.mins(), player.maxs()).start_solid) {
                ++inside;
                MESSAGE("inside solid after walking: " << path << " yaw " << d * 45 << " at " << p[0] << " " << p[1] << " " << p[2]);
            }
        }
    }
    MESSAGE(maps << " maps, " << walks << " walks of 2 s: " << moved << " moved more than 16 units, " << inside
                 << " ended inside solid");
    CHECK(inside == 0);
}

TEST_CASE("Triggers: the player standing in a trigger_once fires it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    std::size_t candidates = 0, fired = 0, kept_out = 0;
    for (const std::string& path : fs.list_files()) {
        if (!path.starts_with("maps/") || !path.ends_with(".bsp")) {
            continue;
        }
        const auto bsp = formats::parse_bsp(*fs.read(path));
        World world(bsp);
        world.start();
        Player& player = world.spawn_player();
        for (EntityId id : world.find("trigger_once")) {
            auto* trigger = dynamic_cast<Trigger*>(world.entity(id));
            const std::string_view model = trigger->value("model");
            if (!trigger->active() || model.size() < 2) {
                continue;
            }
            const auto& m = bsp.models[std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10)];
            const auto o = trigger->origin();
            const formats::Vec3 centre{o[0] + (m.mins[0] + m.maxs[0]) * 0.5f, o[1] + (m.mins[1] + m.maxs[1]) * 0.5f,
                                       o[2] + m.mins[2]};
            ++candidates;
            // Stand in it (lifted out of the floor if needed), then check touches.
            if (!player.teleport(world, centre)) {
                ++kept_out; // No room for the player there.
                continue;
            }
            world.update_touches();
            fired += world.entity(id)->removed();
        }
    }
    MESSAGE(candidates << " touchable trigger_once: " << fired << " fired with the player in them, " << kept_out
                       << " with no room to stand");
    CHECK(fired >= (candidates - kept_out) * 9 / 10);
}

TEST_CASE("Use: buttons") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "func_button" "targetname" "b" "wait" "2"
  "OnPressed" ",,,0,-1,pressed()," "OnOut" ",,,0,-1,out()," "OnUseLocked" ",,,0,-1,locked()," }
)"),
                &scripts);
    world.start();
    Entity& button = *world.entity(named(world, "b"));
    CHECK(button.use(world, kNoEntity));
    CHECK(button.use(world, kNoEntity)); // Still in: no second press.
    world.advance(2.1);
    world.queue_input("b", "Lock", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    button.use(world, kNoEntity);
    world.advance(0.1);
    std::vector<std::string> calls;
    for (const auto& c : scripts.calls) {
        calls.push_back(c.statement);
    }
    CHECK(calls == std::vector<std::string>{"pressed()", "out()", "locked()"});
}

TEST_CASE("Use: a button to step on (spawnflag 256) is pressed by the player's touch, never by use") {
    // Bloodlines' ButtonTouch (vampire.dll 0x100c9430): the temple's traps.
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "func_button" "targetname" "step" "wait" "2" "spawnflags" "256" "OnPressed" ",,,0,-1,step()," }
{ "classname" "func_button" "targetname" "plain" "wait" "2" "spawnflags" "1024" "OnPressed" ",,,0,-1,plain()," }
{ "classname" "func_button" "targetname" "block" "spawnflags" "8193" }
)"),
                &scripts);
    world.start();
    Entity& step = *world.entity(named(world, "step"));
    CHECK_FALSE(step.can_use());
    CHECK(world.entity(named(world, "plain"))->can_use());
    CHECK_FALSE(world.entity(named(world, "block"))->can_use());
    const auto touch = [&] {
        step.player_touch(world, kNoEntity, {0, 0, 0});
        world.entity(named(world, "plain"))->player_touch(world, kNoEntity, {0, 0, 0});
        world.advance(0.1);
    };
    touch();
    touch(); // Still in.
    CHECK(scripts.calls.size() == 1);
    world.advance(2.1);
    touch(); // Out again.
    CHECK(scripts.calls.size() == 2);
    world.advance(2.1);
    // Locked (the temple's lever), a step on it is nothing at all.
    world.queue_input("step", "Lock", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    touch();
    CHECK(scripts.calls.size() == 2);
}

TEST_CASE("Use: a toggle button comes back out when used again, one that stays in does not") {
    // The havens' TVs: spawnflags 1057 (toggle, does not move, use activates),
    // wait -1. CBaseButton::ButtonUse (vampire.dll 0x100c9250).
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "func_button" "targetname" "tv" "wait" "-1" "spawnflags" "1057"
  "OnPressed" ",,,0,-1,pressed()," "OnIn" ",,,0,-1,on()," "OnOut" ",,,0,-1,off()," }
{ "classname" "func_button" "targetname" "once" "wait" "-1" "spawnflags" "1025"
  "OnPressed" ",,,0,-1,once()," "OnOut" ",,,0,-1,never()," }
)"),
                &scripts);
    world.start();
    Entity& tv = *world.entity(named(world, "tv"));
    Entity& once = *world.entity(named(world, "once"));
    for (int i = 0; i < 3; ++i) {
        CHECK(tv.use(world, kNoEntity));
        CHECK(once.use(world, kNoEntity));
        world.advance(0.1);
    }
    world.advance(5.0);
    std::vector<std::string> calls;
    for (const auto& c : scripts.calls) {
        calls.push_back(c.statement);
    }
    CHECK(calls == std::vector<std::string>{"pressed()", "on()", "once()", "pressed()", "off()", "pressed()", "on()"});
}

TEST_CASE("Use: the player opens a door away from where they stand, and not a locked one") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    // tutchopdoord: hinged at (116.5, 579.5), its knob at x = 160; a wall along y = 579.5.
    // Its knob (difficulty 1, the stairs key's) locks it until unlocked.
    for (const float side : {-1.0f, 1.0f}) {
        World world(bsp);
        world.start();
        world.queue_input("tutdoordknob", "Unlock", "", 0, kNoEntity, kNoEntity);
        world.advance(0.05);
        Player& player = world.spawn_player();
        REQUIRE(player.teleport(world, {140, 579.5f + side * 40, 150}));
        for (int i = 0; i < 60; ++i) {
            player.move(world, {}, 1.0f / 60.0f); // Settle on the floor.
        }
        const auto eye = player.eye();
        const formats::Vec3 to{140 - eye[0], 579.5f - eye[1], 150 - eye[2]};
        const float len = std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
        const EntityId used = world.use(player.id(), eye, {to[0] / len, to[1] / len, to[2] / len});
        REQUIRE(used != kNoEntity);
        world.advance(1.5);
        const EntityId door = named(world, "tutchopdoord");
        const auto t = world.render_transform(door);
        REQUIRE(t);
        const auto moved = t->apply({140, 579.5f, 150}); // A point on the closed door.
        CHECK((moved[1] - 579.5f) * side < -10); // It went to the far side.
    }
    World world(bsp);
    world.start();
    Player& player = world.spawn_player();
    const EntityId locked = named(world, "tutchopdoorc");
    CHECK(world.entity(locked)->use(world, player.id())); // Answers (locked)...
    world.advance(1.5);
    CHECK_FALSE(world.render_transform(locked)); // ...and stays shut.
    // Its knob open (picked), the door the map locked (2048) opens: a door
    // with a knob goes by the knob (0x100eec70). The player stands outside
    // the office, nearer office_knob than the inside one.
    REQUIRE(player.teleport(world, {380, 420, 120}));
    world.queue_input("office_knob", "Unlock", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK_FALSE(world.entity(locked)->is_locked(world));
    CHECK(world.entity(locked)->use(world, player.id()));
    world.advance(1.5);
    CHECK(world.render_transform(locked));
}


TEST_CASE("Collision: a func_lod is solid unless its Solid key says not") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    // sm_warehouse_1's landing over the steps by the platform (model *1,
    // Solid 0): 32 units above the floor it lies on. A thug stood chest deep
    // in it, and the player fell through.
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    World world(bsp);
    world.start();
    const Trace landing = world.trace({-680, -1500, -200}, {-680, -1500, -400}, {0, 0, 0}, {0, 0, 0}, contents::Solid);
    CHECK(landing.end[2] == doctest::Approx(-256.0f).epsilon(0.001));
    // The map's func_lod stop a drop through their middle (but the few
    // whose brushes leave the middle of their box empty), or say they are
    // not solid.
    std::size_t solid = 0, open = 0, stopped = 0;
    for (const EntityId id : world.find_by_class("func_lod")) {
        const Entity* e = world.entity(id);
        const std::string_view model = e->value("model");
        const auto index = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
        REQUIRE(index < bsp.models.size());
        const auto& m = bsp.models[index];
        if (e->number("Solid", 0.0f) != 0.0f) {
            ++open;
            continue;
        }
        ++solid;
        const formats::Vec3 middle{(m.mins[0] + m.maxs[0]) * 0.5f, (m.mins[1] + m.maxs[1]) * 0.5f, (m.mins[2] + m.maxs[2]) * 0.5f};
        stopped += world.trace(middle, middle, {0, 0, 0}, {0, 0, 0}, contents::Solid).start_solid ||
                   world.trace({middle[0], middle[1], m.maxs[2] + 1.0f}, {middle[0], middle[1], m.mins[2] - 1.0f}, {0, 0, 0},
                               {0, 0, 0}, contents::Solid)
                           .fraction < 1.0f;
    }
    MESSAGE(solid << " solid func_lod, " << open << " not solid; a drop stopped in " << stopped);
    CHECK(solid == 47);
    CHECK(stopped > solid * 9 / 10);
}

TEST_CASE("Bosses: TransformModel changes an npc_VVampireBoss into its MorphModel over two seconds") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    // sm_warehouse_1's Beckett: a wolf, whose OnTransformComplete starts
    // his conversation.
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    World world(bsp);
    world.start();
    const auto found = world.find("Beckett");
    REQUIRE(found.size() == 1);
    const EntityId id = found.front();
    auto* beckett = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(beckett);
    const std::string wolf(beckett->value("model")), man(beckett->value("MorphModel"));
    REQUIRE(formats::normalize_game_path(wolf).ends_with("wolf_form_2.mdl"));
    REQUIRE(formats::normalize_game_path(man).ends_with("beckett.mdl"));
    world.fire_input(id, "ScriptUnhide", {}, kNoEntity, kNoEntity);
    world.advance(0.1);
    world.take_dialogue_request();
    // The map's teleport_wolf_land sets him 9 units over the platform for
    // his landing: he comes down onto it.
    const auto land = world.find("teleport_wolf_land");
    REQUIRE(land.size() == 1);
    world.fire_input(land.front(), "Teleport", {}, kNoEntity, kNoEntity);
    CHECK(beckett->position()[0] == doctest::Approx(-1067.0f));
    CHECK(beckett->position()[1] == doctest::Approx(-1211.0f));
    CHECK(beckett->position()[2] == doctest::Approx(-256.0f).epsilon(0.001));
    const std::size_t before = world.find_by_class("npc_VVampireBoss").size();

    CHECK(world.fire_input(id, "TransformModel", {}, kNoEntity, kNoEntity));
    // Its double: a second boss of the new model where it stands, each
    // knowing the other.
    REQUIRE(beckett->transform_partner() != kNoEntity);
    const EntityId twin = beckett->transform_partner();
    const auto* other = dynamic_cast<const Npc*>(world.entity(twin));
    REQUIRE(other);
    CHECK(world.find_by_class("npc_VVampireBoss").size() == before + 1);
    CHECK(other->classname() == "npc_VVampireBoss");
    CHECK(other->value("model") == man);
    CHECK(other->transform_double());
    CHECK(!beckett->transform_double());
    CHECK(other->transform_partner() == id);
    CHECK(other->position()[0] == doctest::Approx(beckett->position()[0]));
    CHECK(other->position()[1] == doctest::Approx(beckett->position()[1]));
    CHECK(other->position()[2] == doctest::Approx(beckett->position()[2]).epsilon(0.01));
    CHECK(other->yaw() == doctest::Approx(beckett->yaw()));
    const double start = beckett->transform_start();
    CHECK(start == doctest::Approx(world.time()));
    // A second input meanwhile starts nothing more.
    world.fire_input(id, "TransformModel", {}, kNoEntity, kNoEntity);
    CHECK(beckett->transform_partner() == twin);

    // Under way: still the wolf, no word of it.
    world.advance(1.9);
    CHECK(beckett->value("model") == wolf);
    CHECK(beckett->transform_start() == doctest::Approx(start));
    CHECK(!other->removed());
    CHECK(!world.take_dialogue_request());

    // Two seconds on: the boss has the model, the double is gone, and his
    // OnTransformComplete has him start talking.
    world.advance(0.3);
    CHECK(beckett->value("model") == man);
    CHECK(beckett->transform_start() < 0);
    CHECK(beckett->transform_partner() == kNoEntity);
    CHECK(world.entity(twin)->removed());
    CHECK(world.take_model_changes() == std::vector<EntityId>{id});
    const auto talk = world.take_dialogue_request();
    REQUIRE(talk);
    CHECK(talk->npc == id);

    // One without a MorphModel does nothing.
    formats::BspEntityPairs pairs;
    pairs.emplace_back("classname", "npc_VVampireBoss");
    pairs.emplace_back("model", wolf);
    pairs.emplace_back("origin", "0 0 0");
    const EntityId plain = world.create(std::move(pairs));
    world.spawn(plain);
    CHECK(world.fire_input(plain, "TransformModel", {}, kNoEntity, kNoEntity));
    CHECK(dynamic_cast<const Npc*>(world.entity(plain))->transform_partner() == kNoEntity);
}

TEST_CASE("Bosses: StartTransformation changes Andrei into his beast over two seconds") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    // la_bradbury_3's Andrei (npc_VSabbatLeader): his conversation's end
    // sends StartTransformation (CNPC_VSabbatLeader's, 0x103aa3b0).
    const auto bsp = formats::parse_bsp(*fs.read("maps/la_bradbury_3.bsp"));
    World world(bsp);
    world.start();
    const auto found = world.find("Andrei");
    REQUIRE(found.size() == 1);
    const EntityId id = found.front();
    auto* andrei = dynamic_cast<Npc*>(world.entity(id));
    REQUIRE(andrei);
    world.fire_input(id, "ScriptUnhide", {}, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(formats::normalize_game_path(std::string(andrei->value("model"))).ends_with("hollywood/andrei/andrei.mdl"));
    const std::size_t before = world.find_by_class("npc_VSabbatLeader").size();

    CHECK(world.fire_input(id, "StartTransformation", {}, kNoEntity, kNoEntity));
    // He hates the player (AddClassRelationship: CLASS_PLAYER, D_HT, 10),
    // wears the mouthless head, and his double is an npc_VSabbatLeader of
    // the beast where he stands.
    CHECK(andrei->value("player_reaction") == "D_HT 10");
    CHECK(formats::normalize_game_path(std::string(andrei->value("model"))).ends_with("andrei_no_mouth.mdl"));
    REQUIRE(andrei->transform_partner() != kNoEntity);
    const EntityId twin = andrei->transform_partner();
    const auto* other = dynamic_cast<const Npc*>(world.entity(twin));
    REQUIRE(other);
    CHECK(world.find_by_class("npc_VSabbatLeader").size() == before + 1);
    CHECK(other->transform_double());
    CHECK(other->think_disabled());
    CHECK(formats::normalize_game_path(std::string(other->value("model"))) == "models/character/monster/andrei/andrei.mdl");
    CHECK(other->position()[0] == doctest::Approx(andrei->position()[0]));
    CHECK(other->position()[1] == doctest::Approx(andrei->position()[1]));

    world.advance(1.9);
    CHECK(formats::normalize_game_path(std::string(andrei->value("model"))).ends_with("andrei_no_mouth.mdl"));
    CHECK(!other->removed());
    // Two seconds on: the beast, the double gone.
    world.advance(0.3);
    CHECK(formats::normalize_game_path(std::string(andrei->value("model"))) == "models/character/monster/andrei/andrei.mdl");
    CHECK(andrei->transform_start() < 0);
    CHECK(world.entity(twin)->removed());
}

TEST_CASE("Movement: sneaking up sm_warehouse_1's tunnel ramp into the station") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    // The map's way in: from the tunnel up a ramp of dirt, rubble and a
    // fallen toilet, under the rim of a broken vault, into the station's
    // ladies' room (floor -256). Under the rim there is room for the sneak
    // hull only (36 tall; standing, 72). The player rubs along the rubble's
    // faces and the rim all the way: holding forward was enough to stop
    // dead in every lane while a box moved along a face it rested against
    // hit that face again (Quake 3's test, not the original's), and while
    // each bump was clipped from the velocity the move began with.
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    World world(bsp);
    world.load_prop_collision(fs);
    world.start();
    Player& player = world.spawn_player();
    const auto climb = [&](float x, bool sneak) {
        const Trace down = world.trace({x, -2100, -300}, {x, -2100, -600}, {-16, -16, 0}, {16, 16, 36}, contents::Solid);
        REQUIRE(player.teleport(world, {x, -2100, down.end[2] + 1}));
        UserCommand cmd;
        cmd.yaw = 90;
        player.move(world, cmd, 1.0f / 60);
        if (player.crouched() != sneak) {
            cmd.crouch = true;
            player.move(world, cmd, 1.0f / 60);
            cmd.crouch = false;
        }
        for (int i = 0; i < 60; ++i) {
            player.move(world, cmd, 1.0f / 60);
        }
        REQUIRE(player.crouched() == sneak);
        cmd.forward = 1;
        for (int i = 0; i < 60 * 10 && player.feet()[1] < -1790; ++i) {
            player.move(world, cmd, 1.0f / 60);
        }
        return player.feet();
    };
    for (const float x : {-1792.0f, -1784.0f, -1776.0f, -1768.0f, -1760.0f, -1752.0f}) {
        CAPTURE(x);
        const formats::Vec3 top = climb(x, true);
        CHECK(top[1] >= -1790);
        CHECK(top[2] > -262);
    }
    // Standing, the rim stops them short of the room, as the map has it.
    const formats::Vec3 stood = climb(-1776.0f, false);
    CHECK(stood[1] < -1900);
}

TEST_CASE("Movement: along sm_beachhouse_1's slanted railing, and into its vent under the open cover") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_beachhouse_1.bsp"));
    World world(bsp);
    world.load_prop_collision(fs);
    world.start();
    Player& player = world.spawn_player();
    UserCommand cmd;
    const auto walk = [&](const formats::Vec3& from, float yaw, float seconds) {
        REQUIRE(player.teleport(world, from));
        player.set_velocity({0, 0, 0});
        cmd.yaw = yaw;
        cmd.forward = 1;
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            player.move(world, cmd, 1.0f / 60);
        }
        cmd.forward = 0;
        return player.feet();
    };
    // The walkway's lower landing: holding forward along its railing, which
    // is 7 degrees off the way there, stopped dead (x 3017, 3045 and 3071)
    // once the 1/32 unit kept before it was used up.
    for (const float y : {-1586.0f, -1589.0f, -1592.0f, -1598.0f}) {
        CAPTURE(y);
        CHECK(walk({2985, y, -363.6f}, 0, 2)[0] > 3080);
    }
    // The vent by the washing machine: its cover, 120 degrees up, is clear
    // of the sneak hull, though the box about the turned hull is not.
    EntityId cover = kNoEntity;
    for (const EntityId id : world.find_by_class("func_door_rotating")) {
        const formats::Vec3 at = world.entity(id)->position();
        if (std::abs(at[0] - 3231.5f) < 1 && std::abs(at[1] + 2781) < 1) {
            cover = id;
        }
    }
    REQUIRE(cover != kNoEntity);
    cmd.crouch = true;
    player.move(world, cmd, 1.0f / 60);
    cmd.crouch = false;
    for (int i = 0; i < 60; ++i) {
        player.move(world, cmd, 1.0f / 60);
    }
    REQUIRE(player.crouched());
    CHECK(walk({3180, -2779.5f, -111}, 0, 2)[0] < 3216); // Shut, it is in the way.
    REQUIRE(player.teleport(world, {3180, -2779.5f, -111}));
    world.fire_input(cover, "Unlock", "", kNoEntity, kNoEntity);
    world.fire_input(cover, "Open", "", kNoEntity, kNoEntity);
    world.advance(1.5);
    CHECK(walk({3180, -2779.5f, -111}, 0, 2)[0] > 3260);
}

TEST_CASE("Collision: static props and prop entities stand in the way") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    World world(bsp);
    const std::size_t solid = world.load_prop_collision(fs);
    // A drop onto each solid prop stops on it, above its origin (props
    // were see-through before).
    std::size_t props = 0, stopped = 0;
    for (const auto& prop : bsp.static_props) {
        if (prop.solid == 0) {
            continue;
        }
        ++props;
        const formats::Vec3 above{prop.origin[0], prop.origin[1], prop.origin[2] + 400};
        const formats::Vec3 at{prop.origin[0], prop.origin[1], prop.origin[2] + 1};
        // Against the props alone: what the world's brushes stop says nothing.
        const Trace with = world.trace(above, at, {0, 0, 0}, {0, 0, 0}, contents::Solid);
        stopped += with.fraction < 1.0f;
    }
    MESSAGE(solid << " solid props loaded (static and entities), " << props << " static; a drop stopped above "
                  << stopped);
    CHECK(solid > props * 9 / 10);
    CHECK(world.collision().hull_count() >= props * 9 / 10);
    CHECK(stopped > props * 3 / 4);

    // Prop entities (prop_physics, prop_dynamic...) too, where they stand:
    // a drop onto one stops sooner than in a world without props.
    World bare(bsp);
    std::size_t entities = 0, sooner = 0, walked_through = 0;
    for (EntityId id = 0; id < world.entity_count(); ++id) {
        const Entity* e = world.entity(id);
        if (!e->classname().starts_with("prop_") || e->classname().starts_with("prop_doorknob") ||
            e->value("solid") == "0" || !std::string(e->value("model")).ends_with(".mdl") || e->hidden()) {
            continue;
        }
        const formats::Vec3 o = e->origin();
        // From under whatever is above it (a ceiling, a shelf).
        const Trace up = bare.trace({o[0], o[1], o[2] + 4}, {o[0], o[1], o[2] + 300}, {0, 0, 0}, {0, 0, 0},
                                    contents::Solid);
        const formats::Vec3 above{o[0], o[1], up.end[2] - 1}, below{o[0], o[1], o[2] - 8};
        const Trace with = world.trace(above, below, {0, 0, 0}, {0, 0, 0}, contents::Solid);
        const Trace without = bare.trace(above, below, {0, 0, 0}, {0, 0, 0}, contents::Solid);
        const bool stops = with.fraction < without.fraction - 1e-3f;
        // Solid 6 and no .phy: hit by nothing, as in the original (the
        // ceiling lights, the knobs placed as prop_dynamic, the wolves).
        std::string phy = formats::normalize_game_path(std::string(e->value("model")));
        phy.replace(phy.size() - 4, 4, ".phy");
        if (e->value("solid") == "6" && !fs.read(phy)) {
            ++walked_through;
            CHECK(with.entity != static_cast<std::int32_t>(id)); // (A static prop above may stop it.)
            continue;
        }
        ++entities;
        sooner += stops ? 1 : 0;
    }
    MESSAGE(entities << " solid prop entities shown; a drop stopped sooner on " << sooner << "; " << walked_through
                     << " solid 6 without a .phy passed through");
    CHECK(entities > 0);
    CHECK(walked_through > 0);
    CHECK(sooner > entities * 2 / 3);
}

TEST_CASE("NPC makers make the NPCs they carry") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.start();
    world.advance(0.1);
    const auto makers = world.find_by_name("guard_maker");
    REQUIRE(makers.size() == 1);
    const Entity* maker = world.entity(makers[0]);
    const std::string name(maker->value("NPCTargetname"));
    REQUIRE_FALSE(name.empty());
    CHECK(world.find_by_name(name).empty());

    // Spawn: one NPC of its type, named, where it stands, with its keys
    // (and a sheet from its stattemplate).
    world.fire_input(makers[0], "Spawn", {}, kNoEntity, kNoEntity);
    const auto made = world.find_by_name(name);
    REQUIRE(made.size() == 1);
    const Entity* npc = world.entity(made[0]);
    CHECK(npc->classname() == maker->value("NPCType"));
    CHECK(npc->value("model") == maker->value("model"));
    CHECK(npc->value("additionalequipment") == maker->value("additionalequipment"));
    CHECK(std::hypot(npc->position()[0] - maker->origin()[0], npc->position()[1] - maker->origin()[1]) < 1.0f);
    CHECK(world.character(made[0]) != nullptr);
    // No more than MaxLiveChildren alive at once (1).
    world.fire_input(makers[0], "Spawn", {}, kNoEntity, kNoEntity);
    CHECK(world.find_by_name(name).size() == 1);
}

TEST_CASE("Use icons: what the map gives, locked or not; computers; someone to talk to") {
    formats::BspFile bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "func_door_rotating" "targetname" "door" "model" "*1" "spawnflags" "2304" "use_icon" "10" "locked_icon" "3" }
{ "classname" "prop_doorknob" "targetname" "knob" "parentname" "door" "origin" "0 0 40" "difficulty" "1" "use_icon" "10" "locked_icon" "3" "key_icon" "4" }
{ "classname" "prop_hacking" "targetname" "computer" "origin" "100 0 0" }
{ "classname" "npc_VPedestrian" "targetname" "bum" "origin" "200 0 0" "dialogname" "dlg/test.dlg" }
{ "classname" "func_button" "targetname" "plain" "model" "*1" "use_icon" "0" }
)");
    bsp.models.resize(2);
    bsp.models[1].maxs = {8, 64, 100};
    World world(bsp);
    world.start();
    // Locked: its locked_icon (3, Intrusion); unlocked, its use_icon (10, Portal).
    auto icon = world.use_icon(named(world, "knob"));
    REQUIRE(icon);
    CHECK(icon->material == "hud/context_icons/Intrusion");
    CHECK(icon->highlight == "hud/LockHighlight_LOCKED"); // Knobs glow by their lock.
    CHECK_FALSE(icon->talk);
    CHECK(world.use_icon(named(world, "door"))->material == "hud/context_icons/Intrusion");
    // The knob's lock is its own: the door unlocked leaves it locked
    // (0x10224100), and the door goes by the knob (0x100eec70).
    world.queue_input("door", "Unlock", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(world.use_icon(named(world, "knob"))->material == "hud/context_icons/Intrusion");
    world.queue_input("knob", "Unlock", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(world.use_icon(named(world, "knob"))->material == "hud/context_icons/Portal");
    CHECK(world.use_icon(named(world, "knob"))->highlight == "hud/LockHighlight_OPEN");
    CHECK(world.use_icon(named(world, "computer"))->material == "hud/context_icons/Hacking");
    icon = world.use_icon(named(world, "bum"));
    REQUIRE(icon);
    CHECK(icon->talk);
    CHECK(icon->material == "hud/context_icons/Talk_Male");
    CHECK(icon->highlight.empty());
    CHECK(world.talk_refusal(named(world, "bum")).empty());
    // One that will not talk now shows nothing (CanTalk, 0x102c21c0):
    // fighting, in a state the game says refuses, afraid of the player.
    world.perception().set_fighting(named(world, "bum"), true);
    CHECK(world.talk_refusal(named(world, "bum")) == "busy");
    CHECK_FALSE(world.use_icon(named(world, "bum")));
    world.perception().set_fighting(named(world, "bum"), false);
    CHECK(world.use_icon(named(world, "bum")));
    world.set_npc_refuses_talk([&](EntityId id) { return id == named(world, "bum"); });
    CHECK(world.talk_refusal(named(world, "bum")) == "busy");
    CHECK_FALSE(world.use_icon(named(world, "bum")));
    world.set_npc_refuses_talk({});
    // Oblivious (m_iIsOblivious), as the NPC of a script that cannot be
    // interrupted is, it talks: CanTalk reads its state, not the count.
    auto* bum_npc = dynamic_cast<Npc*>(world.entity(named(world, "bum")));
    REQUIRE(bum_npc);
    bum_npc->make_oblivious(world);
    CHECK(world.talk_refusal(named(world, "bum")).empty());
    CHECK(world.use_icon(named(world, "bum")));
    bum_npc->make_not_oblivious(world);
    world.entity(named(world, "bum"))->set_value("player_reaction", "D_FR");
    CHECK(world.talk_refusal(named(world, "bum")) == "afraid");
    CHECK_FALSE(world.use_icon(named(world, "bum")));
    world.entity(named(world, "bum"))->set_value("player_reaction", "D_NU");
    CHECK(world.use_icon(named(world, "bum")));
    // Busy with a discipline (D_IS_BUSY), voicing a line (PlayDialogFile's
    // m_bIsTalking), a level change on its way (the game rules' +0x4ac),
    // hidden by a script (+0xf4): none talk.
    world.set_npc_busy_with_discipline([&](EntityId id) { return id == named(world, "bum"); });
    CHECK(world.talk_refusal(named(world, "bum")) == "busy");
    world.set_npc_busy_with_discipline({});
    Sound line;
    line.path = "character/test/line1.mp3";
    const SoundId said = world.say_line(named(world, "bum"), line);
    CHECK(world.talk_refusal(named(world, "bum")) == "talking");
    world.stop_sound(said);
    CHECK(world.talk_refusal(named(world, "bum")).empty());
    world.say(named(world, "bum"), line); // A bark is no such line.
    CHECK(world.talk_refusal(named(world, "bum")).empty());
    world.request_level_change("sm_hub_1", "");
    CHECK(world.talk_refusal(named(world, "bum")) == "the level is changing");
    world.take_level_change();
    CHECK(world.talk_refusal(named(world, "bum")).empty());
    // The search's further look (0x10167470): a talker 160 units along the
    // view, beyond the 96 of OpenBL's own search; not one that refuses,
    // nor one further off.
    const EntityId bum = named(world, "bum");
    // (From the far side: the computer stands on the near one.)
    CHECK(world.use_target(kNoEntity, {340, 0, 40}, {-1, 0, 0}) == bum);  // Its hull's face 127 off.
    CHECK(world.use_target(kNoEntity, {380, 0, 40}, {-1, 0, 0}) != bum); // 167 off.
    world.perception().set_fighting(bum, true);
    CHECK(world.use_target(kNoEntity, {340, 0, 40}, {-1, 0, 0}) != bum);
    world.perception().set_fighting(bum, false);
    world.queue_input("bum", "ScriptHide", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(world.talk_refusal(bum) == "hidden");
    CHECK_FALSE(world.use_icon(named(world, "plain"))); // 0: none.
}

TEST_CASE("Use icons integration: an item lying about shows its picture and name") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_apartment_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.start();
    const auto icon = world.use_icon(named(world, "moolah"));
    REQUIRE(icon);
    const formats::ItemDef& clip = rules.item_defs.at("item_m_money_clip");
    CHECK(icon->material == clip.sprite);
    CHECK(icon->label == clip.print_name);
    CHECK_FALSE(icon->label.empty());
    CHECK(icon->highlight == "highlights/default");
    MESSAGE("money clip: " << icon->material << ", " << icon->label);
}

TEST_CASE("Locks integration: lockpicks, the time it takes, skill against difficulty, keys") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    formats::BspFile bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "func_door_rotating" "targetname" "door" "model" "*1" "spawnflags" "256" "use_icon" "10" "locked_icon" "3" }
{ "classname" "prop_doorknob" "targetname" "easy" "parentname" "door" "origin" "30 0 40" "difficulty" "3" "use_icon" "10" "locked_icon" "3" "key_icon" "4" "OnSkillSuccess" "picked,Trigger,,0,-1,," }
{ "classname" "prop_doorknob" "targetname" "hard" "origin" "30 10 40" "difficulty" "10" }
{ "classname" "prop_doorknob" "targetname" "keyed" "parentname" "door" "origin" "30 20 40" "difficulty" "10" "key_name" "item_k_test_key" "delete_key" "1" "locked_icon" "3" }
{ "classname" "prop_doorknob_electronic" "targetname" "keypad" "origin" "30 30 40" "difficulty" "1" "key_name" "item_k_test_key" }
{ "classname" "logic_relay" "targetname" "picked" }
)");
    bsp.models.resize(2);
    bsp.models[1].maxs = {8, 64, 100};
    World world(bsp);
    world.set_rules(&rules);
    Character me = Character::from_template(rules, "Player_Brujah", 1);
    me.set("Dexterity", 2);
    me.set("Security", 2);
    world.set_player_character(std::move(me));
    world.start();
    Player& player = world.spawn_player();
    Character& c = *player.character();
    REQUIRE(c.trait("Intrusion") == 4);
    // "health", as scripts ask it: the hit points left; "vhealth", the stat:
    // the damage taken.
    REQUIRE(c.max_health() > 80);
    c.set("Health", 80);
    CHECK(c.field("health") == c.max_health() - 80);
    CHECK(c.field("vhealth") == 80);
    c.set("Health", 0);
    CHECK(c.field("health") == c.max_health());
    const EntityId easy = named(world, "easy"), hard = named(world, "hard"), keyed = named(world, "keyed");
    CHECK(world.entity(easy)->is_locked(world));
    CHECK(world.use_icon(easy)->material == "hud/context_icons/Intrusion");

    // No lockpicks: nothing, but the message.
    world.take_infobars();
    world.entity(easy)->use(world, player.id());
    CHECK(world.entity(easy)->is_locked(world));
    CHECK(infobar_texts(world) == std::vector<std::string>{"Need Lockpicks"});
    CHECK_FALSE(world.entity(easy)->lock_progress(world));
    CHECK(world.lockpicking() == kNoEntity);
    CHECK_FALSE(world.progress_bar());

    // With them: (5 - 4 / 4) = 4 seconds, then Lockpicking 4 against 3 opens it.
    c.items["item_g_lockpick"] = 1;
    world.entity(easy)->use(world, player.id());
    world.advance(2.0);
    REQUIRE(world.entity(easy)->lock_progress(world));
    CHECK(*world.entity(easy)->lock_progress(world) == doctest::Approx(0.5f).epsilon(0.05));
    CHECK(world.entity(easy)->is_locked(world));
    // The player's lockpick is on it; the bar shows how far, the lock's
    // difficulty and the player's Lockpicking (the lock's ProgBar message).
    CHECK(world.lockpicking() == easy);
    REQUIRE(world.progress_bar());
    CHECK(world.progress_bar()->flags == (World::kBarLockpick | World::kBarShown));
    CHECK(world.progress_bar()->percent >= 45);
    CHECK(world.progress_bar()->percent <= 50);
    CHECK(world.progress_bar()->difficulty == 3);
    CHECK(world.progress_bar()->skill == 4);
    world.advance(2.2);
    CHECK_FALSE(world.entity(easy)->lock_progress(world));
    CHECK_FALSE(world.entity(easy)->is_locked(world));
    // Over: the bar told to go, as a success.
    CHECK(world.lockpicking() == kNoEntity);
    CHECK(world.progress_bar()->flags == (World::kBarLockpick | World::kBarHidden | World::kBarSuccess));
    CHECK(world.progress_bar()->percent == 100);
    CHECK(infobar_texts(world) == std::vector<std::string>{"Lockpicking skill succeeded."});
    // The notice: vanilla's is a finished sentence, a mod's ends open and
    // has the lock's difficulty after it.
    {
        Rules open = rules;
        open.name_tables["Infobar_Strings"].at(75) = "Lockpicking succeeded at lock difficulty of ";
        world.set_rules(&open);
        world.infobar("Lockpicking_Skill_Success", 75, "3");
        CHECK(infobar_texts(world).back() == "Lockpicking succeeded at lock difficulty of 3");
        world.set_rules(&rules);
    }
    CHECK(world.use_icon(easy)->material == "hud/context_icons/Portal");
    CHECK(c.items["item_g_lockpick"] == 1); // Not used up.

    // Too hard: it stays locked, the message saying how hard.
    world.entity(hard)->use(world, player.id());
    world.advance(4.2);
    CHECK(world.entity(hard)->is_locked(world));
    CHECK(infobar_texts(world) == std::vector<std::string>{"Lockpicking skill below lock difficulty: 10"});
    CHECK(world.progress_bar()->flags == (World::kBarLockpick | World::kBarHidden)); // "Failed".
    CHECK(world.progress_bar()->difficulty == 10);

    // An electronic knob takes only its key, whatever its difficulty
    // (0x102262f0 sets its requires_key): no picking, and no message.
    const EntityId keypad = named(world, "keypad");
    world.entity(keypad)->use(world, player.id());
    CHECK(world.lockpicking() == kNoEntity);
    CHECK_FALSE(world.entity(keypad)->lock_progress(world));
    CHECK(world.entity(keypad)->is_locked(world));
    CHECK(infobar_texts(world).empty());

    // Its key opens it at once, and is gone after; carried, the icon says so.
    c.items["item_k_test_key"] = 1;
    world.entity(keypad)->use(world, player.id());
    CHECK_FALSE(world.entity(keypad)->is_locked(world));
    CHECK(c.items["item_k_test_key"] == 1); // Kept: no delete_key.
    world.take_infobars();
    CHECK(world.use_icon(keyed)->material == "hud/context_icons/Intrusion"); // No key_icon on it.
    world.entity(keyed)->set_value("key_icon", "4");
    CHECK(world.use_icon(keyed)->material == "hud/context_icons/Key");
    world.entity(keyed)->use(world, player.id());
    CHECK_FALSE(world.entity(keyed)->is_locked(world));
    CHECK_FALSE(c.items.contains("item_k_test_key"));
    const auto said = infobar_texts(world);
    REQUIRE(said.size() == 2);
    CHECK(said[0].starts_with("Used Key: "));
    CHECK(said[1].starts_with("Lost Key: "));
}

TEST_CASE("Locks integration: use again stops the attempt; OnUseEnd as it ends; opened meanwhile, it stops") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    formats::BspFile bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "func_door_rotating" "targetname" "door" "model" "*1" "spawnflags" "256" }
{ "classname" "prop_doorknob" "targetname" "knob" "parentname" "door" "origin" "30 0 40" "difficulty" "3" "OnUseBegin" "began,Trigger,,0,-1,," "OnUseEnd" "ended,Trigger,,0,-1,," "OnSkillSuccess" "picked,Trigger,,0,-1,," }
{ "classname" "logic_relay" "targetname" "began" }
{ "classname" "logic_relay" "targetname" "ended" }
{ "classname" "logic_relay" "targetname" "picked" }
)");
    bsp.models.resize(2);
    bsp.models[1].maxs = {8, 64, 100};
    World world(bsp);
    world.set_rules(&rules);
    Character me = Character::from_template(rules, "Player_Brujah", 1);
    me.set("Dexterity", 2);
    me.set("Security", 2);
    me.items["item_g_lockpick"] = 1;
    world.set_player_character(std::move(me));
    world.start();
    Player& player = world.spawn_player();
    REQUIRE(player.character()->trait("Intrusion") == 4);
    const EntityId knob = named(world, "knob");
    std::map<std::string, int> fired;
    world.set_trace([&](const TraceEntry& t) {
        if (t.input == "Trigger") {
            ++fired[std::string(t.target)];
        }
    });

    // Picking: OnUseBegin now, OnUseEnd only as the attempt ends.
    CHECK(world.entity(knob)->use(world, player.id()));
    CHECK(world.lockpicking() == knob);
    world.advance(1.0); // A quarter of its 4 seconds.
    CHECK(fired["began"] == 1);
    CHECK(fired["ended"] == 0);
    // Use pressed again, looking anywhere: the attempt stops, unrolled
    // (PlayerUse, 0x10167850). The bar fades at the percent it reached, not
    // a success ("Failed"); no message.
    world.take_infobars();
    CHECK(world.use(player.id(), player.eye(), {0, 0, 1}) == knob);
    CHECK(world.lockpicking() == kNoEntity);
    CHECK_FALSE(world.entity(knob)->lock_progress(world));
    CHECK(world.entity(knob)->is_locked(world));
    REQUIRE(world.progress_bar());
    CHECK(world.progress_bar()->flags == (World::kBarLockpick | World::kBarHidden));
    CHECK(world.progress_bar()->percent >= 20);
    CHECK(world.progress_bar()->percent <= 30);
    world.advance(0.1);
    CHECK(fired["ended"] == 1);
    CHECK(fired["picked"] == 0);
    CHECK(infobar_texts(world).empty());
    // Not picked meanwhile: 4 seconds on, still locked.
    world.advance(4.0);
    CHECK(world.entity(knob)->is_locked(world));

    // Opened some other way while picked (its Unlock): the attempt stops
    // too, unrolled (CanBegin no longer, 0x101678e5).
    CHECK(world.entity(knob)->use(world, player.id()));
    CHECK(world.lockpicking() == knob);
    world.advance(0.5);
    world.fire_input(knob, "Unlock", {}, kNoEntity, kNoEntity);
    world.advance(0.2);
    CHECK(world.lockpicking() == kNoEntity);
    CHECK_FALSE(world.entity(knob)->is_locked(world));
    CHECK(world.progress_bar()->flags == (World::kBarLockpick | World::kBarHidden));
    CHECK(fired["picked"] == 0);
    CHECK(fired["began"] == 2);
    CHECK(fired["ended"] == 2);

    // Picked to the end: OnSkillSuccess, then OnUseEnd, once.
    world.fire_input(knob, "Lock", {}, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(world.entity(knob)->use(world, player.id()));
    world.advance(4.2);
    CHECK_FALSE(world.entity(knob)->is_locked(world));
    CHECK(world.progress_bar()->flags == (World::kBarLockpick | World::kBarHidden | World::kBarSuccess));
    CHECK(fired["picked"] == 1);
    CHECK(fired["began"] == 3);
    CHECK(fired["ended"] == 3);
}

TEST_CASE("Locks: a door that opens unlocks the knobs on both its sides") {
    for (const bool by_map : {false, true}) {
        CAPTURE(by_map);
        formats::BspFile bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "func_door_rotating" "targetname" "door" "model" "*1" "spawnflags" "256" }
{ "classname" "prop_doorknob" "targetname" "near" "parentname" "door" "origin" "10 0 40" "difficulty" "3" }
{ "classname" "prop_doorknob" "targetname" "far" "parentname" "door" "origin" "90 0 40" "difficulty" "5" }
{ "classname" "prop_doorknob" "targetname" "other" "origin" "50 0 40" "difficulty" "5" }
)");
        bsp.models.resize(2);
        bsp.models[1].maxs = {8, 64, 100};
        World world(bsp);
        world.start();
        Player& player = world.spawn_player();
        const auto locked = [&](std::string_view name) { return world.entity(named(world, name))->is_locked(world); };
        const EntityId door = named(world, "door");
        REQUIRE(locked("near"));
        REQUIRE(locked("far"));
        if (by_map) {
            world.fire_input(door, "Open", "", kNoEntity, kNoEntity);
        } else {
            // Unlocked, as a pick leaves it: the far side stays locked until
            // the door is opened.
            world.fire_input(named(world, "near"), "Unlock", "", kNoEntity, kNoEntity);
            CHECK(locked("far"));
            CHECK(world.entity(named(world, "near"))->use(world, player.id()));
        }
        CHECK_FALSE(locked("near"));
        CHECK_FALSE(locked("far"));
        CHECK(locked("other")); // Not the door's.
        // A map can lock one again.
        world.fire_input(named(world, "far"), "Lock", "", kNoEntity, kNoEntity);
        CHECK(locked("far"));
    }
}

TEST_CASE("Locks integration: picking the tutorial's office door puts the player in front of its knob") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    Character me = Character::from_template(rules, "Player_Brujah", 1);
    me.set("Dexterity", 2);
    me.set("Security", 2);
    me.items["item_g_lockpick"] = 1;
    world.set_player_character(std::move(me));
    world.start();
    Player& player = world.spawn_player();
    // office_knob (388 459 148, yaw 270): doorknob_round_brass, its
    // camera_position 20 units out from its lock and camera_target on it.
    const EntityId knob = named(world, "office_knob");
    const auto from = world.attachment_position(knob, "camera_position");
    const auto to = world.attachment_position(knob, "camera_target");
    REQUIRE(from);
    REQUIRE(to);
    CHECK((*from)[0] == doctest::Approx(388).epsilon(0.001));
    CHECK((*from)[1] == doctest::Approx(439).epsilon(0.001));
    CHECK((*to)[1] == doctest::Approx(459).epsilon(0.001));
    CHECK((*from)[2] == doctest::Approx((*to)[2]));
    // Used from off to one side, the player is swept to 31 units out in
    // front of it, on the floor, and turned to it (0x10224440).
    REQUIRE(player.teleport(world, {378, 405, 120}));
    for (int i = 0; i < 60; ++i) {
        player.move(world, {}, 1.0f / 60.0f);
    }
    const float floor = player.feet()[2];
    CHECK(world.entity(knob)->use(world, player.id()));
    CHECK(world.lockpicking() == knob);
    CHECK(player.feet()[0] == doctest::Approx(388).epsilon(0.001));
    CHECK(player.feet()[1] == doctest::Approx(428).epsilon(0.001));
    CHECK(player.feet()[2] == doctest::Approx(floor).epsilon(0.01));
    const auto yaw = player.take_view_yaw();
    REQUIRE(yaw);
    CHECK(*yaw == doctest::Approx(90.0f));
    // Walked off, put back in front of it; picked (Lockpicking 4 against 1)
    // in 4 seconds.
    REQUIRE(player.teleport(world, {380, 330, floor}));
    world.advance(0.2);
    CHECK(player.feet()[1] == doctest::Approx(428).epsilon(0.001));
    world.advance(4.0);
    CHECK(world.lockpicking() == kNoEntity);
    CHECK_FALSE(world.entity(knob)->is_locked(world));
}

TEST_CASE("Locks integration: an antique knob's camera is before it, where its idle pose has it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_giovanni_2a.bsp"));
    World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.start();
    // The double door g20, a knob on each side of each leaf: drknobantique
    // and drknobantiquel, at yaw 90 on the locked side and 270 on the
    // corridor's. Each faces out along its yaw (the model's +x, as its idle
    // sequence holds it, the way it is drawn). Its bone rests there a
    // quarter turn from its bind pose, and camera_position 20 units from
    // camera_target with it: straight out of the door before the handle,
    // where the bind pose had it along the door, 20 units to one side.
    int knobs = 0;
    for (const EntityId id : world.ids_of<Entity>()) {
        const Entity* e = world.entity(id);
        if (e->classname() != "prop_doorknob" || (e->value("parentname") != "g20a" && e->value("parentname") != "g20b")) {
            continue;
        }
        ++knobs;
        float pitch = 0, yaw = 0, roll = 0;
        std::sscanf(std::string(e->value("angles")).c_str(), "%f %f %f", &pitch, &yaw, &roll);
        CAPTURE(yaw);
        const float fx = std::cos(yaw * 3.14159265f / 180.0f), fy = std::sin(yaw * 3.14159265f / 180.0f);
        const auto from = world.attachment_position(id, "camera_position");
        const auto to = world.attachment_position(id, "camera_target");
        REQUIRE(from);
        REQUIRE(to);
        CHECK((*from)[0] - (*to)[0] == doctest::Approx(20.0f * fx).epsilon(0.01));
        CHECK((*from)[1] - (*to)[1] == doctest::Approx(20.0f * fy).epsilon(0.01));
        CHECK((*from)[2] == doctest::Approx((*to)[2]));
        // The camera 16 units out before the knob (whose origin is at the
        // handle's end, 4 units out from the door).
        const formats::Vec3 at = e->origin();
        CHECK(((*from)[0] - at[0]) * fx + ((*from)[1] - at[1]) * fy > 10.0f);
    }
    CHECK(knobs == 4);
}

TEST_CASE("Infobar messages: their types' colours, and which are centred") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    // infobartypes.txt in order: the type numbers the server sends, which
    // index Infobar_Strings too.
    REQUIRE(rules.infobar_types.size() == 83);
    CHECK(rules.infobar_types[5].internal_name == "Criminal_Violation");
    CHECK(rules.infobar_types[59].internal_name == "Cop_Heightened_Alert_Start");
    const formats::InfobarType* quest = rules.infobar_type("Quest_Log_Updated");
    REQUIRE(quest);
    CHECK_FALSE(quest->hud_msg);
    CHECK(quest->r == 230);
    CHECK(quest->g == 100);
    CHECK(quest->b == 100);
    CHECK(rules.infobar_type("Need_Lockpicks")->hud_msg);
    CHECK(rules.infobar_type("Frenzy")->reset_timer);
    CHECK(rules.infobar_type("Experience_Rewarded")->print_type == "Data");
    // A world's messages carry them: lines at the top left, or centred.
    World world(map_from("{ \"classname\" \"worldspawn\" }"));
    world.set_rules(&rules);
    world.infobar("Need_Lockpicks", 15);
    world.infobar("Quest_Log_Updated", 8);
    world.infobar("Game_Saved", 54);
    const auto said = world.take_infobars();
    REQUIRE(said.size() == 3);
    CHECK(said[0].text == "Need Lockpicks");
    CHECK(said[0].hud);
    CHECK(said[0].r == 230);
    CHECK_FALSE(said[1].hud);
    CHECK(said[1].type == "Quest_Log_Updated");
    CHECK(said[1].g == 100);
    CHECK(said[2].hud);
    CHECK(said[2].r == 25);
    CHECK(said[2].g == 250);

    // A session's first moments (OpenBL's): the centred ones raised in them
    // are dropped, the lines are not; after them all show again.
    world.hush_notices(2.0);
    world.infobar("Quest_Log_Updated", 8);
    world.infobar("Need_Lockpicks", 15);
    world.advance(1.0);
    world.infobar("Experience_Rewarded", "16");
    const auto hushed = world.take_infobars();
    REQUIRE(hushed.size() == 1);
    CHECK(hushed[0].type == "Need_Lockpicks");
    world.advance(1.1);
    world.infobar("Quest_Log_Updated", 8);
    CHECK(world.take_infobars().size() == 1);
}

TEST_CASE("Computers integration: using one asks for its terminal") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_apartment_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);
    const EntityId computer = named(world, "Carson_Computer");
    CHECK(world.entity(computer)->can_use());
    CHECK(world.use_icon(computer)->material == "hud/context_icons/Hacking");
    CHECK(world.fire_input(computer, "Use", {}, player.id(), kNoEntity));
    CHECK(world.take_terminal_request() == computer);
    CHECK_FALSE(world.take_terminal_request());
}

TEST_CASE("Keypads integration: used, it asks for its screen; solved, it is done with") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/ch_hub_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);
    const EntityId pad = world.find("glaze_keypad").front();
    world.fire_input(pad, "ScriptUnhide", {}, kNoEntity, kNoEntity);
    CHECK(world.entity(pad)->can_use());
    CHECK(world.use_icon(pad)->material == "hud/context_icons/Hacking");
    CHECK(world.fire_input(pad, "Use", {}, player.id(), kNoEntity));
    CHECK(world.take_terminal_request() == pad);
    world.fire_input(pad, "Solved", {}, kNoEntity, kNoEntity);
    CHECK_FALSE(world.entity(pad)->can_use());
    CHECK_FALSE(world.use_icon(pad));
}

TEST_CASE("Containers integration: the haven's trunk, locked, picked, looted; money picked up") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_apartment_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);
    Character& c = *player.character();
    const EntityId trunk = named(world, "trunk"), lock = named(world, "trunk_lock");
    Entity& box = *world.entity(trunk);
    REQUIRE(box.contents());
    CHECK(*box.contents() == std::vector<std::string>{"item_g_garys_tape"});
    CHECK(world.use_icon(trunk)->material == "hud/context_icons/Lootable");

    // Locked: using it goes to its lock (no lockpicks: the message).
    CHECK(box.is_locked(world));
    world.take_infobars();
    box.use(world, player.id());
    CHECK_FALSE(world.take_loot_request());
    CHECK(infobar_texts(world) == std::vector<std::string>{"Need Lockpicks"});

    // Open: it asks for its loot screen; take, give back, take.
    world.fire_input(lock, "Unlock", {}, kNoEntity, kNoEntity);
    CHECK_FALSE(box.is_locked(world));
    CHECK(box.use(world, player.id()));
    CHECK(world.take_loot_request() == trunk);
    CHECK(box.take_item(world, 0, player.id()));
    CHECK(box.contents()->empty());
    CHECK(c.items["item_g_garys_tape"] == 1);
    CHECK(box.give_item(world, "item_g_garys_tape", player.id()));
    CHECK_FALSE(c.items.contains("item_g_garys_tape"));
    CHECK_FALSE(box.give_item(world, "item_g_garys_tape", player.id())); // None left.
    // Scripts' inputs.
    world.fire_input(trunk, "SpawnItemInContainer", "item_g_bloodpack", kNoEntity, kNoEntity);
    CHECK(box.contents()->size() == 2);
    world.fire_input(trunk, "DeleteItems", {}, kNoEntity, kNoEntity);
    CHECK(box.contents()->empty());

    // A money clip: its starting_money as cash, not an item.
    const EntityId clip = named(world, "moolah");
    const int cash = static_cast<int>(world.entity(clip)->number("starting_money"));
    REQUIRE(cash > 0);
    const int before = c.money;
    CHECK(world.entity(clip)->use(world, player.id()));
    CHECK(c.money == before + cash);
    CHECK_FALSE(c.items.contains("item_m_money_clip"));
}

TEST_CASE("Bodies integration: a dead NPC drops the weapon in its hand, and its body holds nothing") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_hub_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);
    const formats::Vec3 at = world.entity(world.find("pedestrian_male").front())->position();
    char origin[96];
    std::snprintf(origin, sizeof origin, "%g %g %g", at[0], at[1] + 200.0f, at[2]);
    const auto thug = [&](const char* keeps) {
        const EntityId id = world.create({{"classname", "npc_VHumanCombatant"},
                                          {"origin", origin},
                                          {"angles", "0 0 0"},
                                          {"model", "models/character/npc/common/gangmember_male_2/gangmember_male_2.mdl"},
                                          {"stattemplate", "NPCGeneric"},
                                          {"additionalequipment", "item_w_thirtyeight"},
                                          {"alternateequipment", "item_w_baton"},
                                          {"cantdropweapons", keeps}});
        world.spawn(id);
        return id;
    };
    const auto bare = [&](World& w, EntityId id) {
        CHECK(dead(*w.character(id)));
        CHECK_FALSE(w.entity(id)->can_use());
        CHECK_FALSE(w.entity(id)->contents());
        CHECK_FALSE(w.use_icon(id));
    };
    // Its .38 falls; its second weapon does not, and is nowhere to be had.
    const EntityId gunman = thug("0");
    std::size_t count = world.entity_count();
    REQUIRE(world.hurt_npc(gunman, 1000.0f, 0, player.id()));
    CHECK(world.entity_count() == count + 1);
    CHECK(world.entity(static_cast<EntityId>(count))->classname() == "item_w_thirtyeight");
    bare(world, gunman);
    // One that cannot drop its weapons leaves nothing at all.
    const EntityId keeper = thug("1");
    count = world.entity_count();
    REQUIRE(world.hurt_npc(keeper, 1000.0f, 0, player.id()));
    CHECK(world.entity_count() == count);
    bare(world, keeper);
    const formats::Vec3 eye{at[0], at[1] + 200.0f - 40.0f, at[2] + 64.0f};
    world.use(player.id(), eye, {0, 1, -0.5f});
    CHECK_FALSE(world.take_loot_request());

    // Saved and loaded: the dead stay dead.
    formats::KvNode saved;
    saved.is_block = true;
    world.save_state(saved);
    World again(bsp);
    again.set_rules(&rules);
    again.start();
    again.load_state(saved);
    bare(again, gunman);
    bare(again, keeper);
}

TEST_CASE("NPC equipment: with only an alternate weapon, that is the one in hand") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
)");
    World world(bsp);
    const auto held = [&](const char* main, const char* other) {
        const EntityId id = world.create({{"classname", "npc_VVampire"},
                                          {"additionalequipment", main},
                                          {"alternateequipment", other}});
        const Entity* e = world.entity(id);
        return std::pair(std::string(e->value("additionalequipment")), std::string(e->value("alternateequipment")));
    };
    using Both = std::pair<std::string, std::string>;
    CHECK(held("0", "item_w_thirtyeight") == Both{"item_w_thirtyeight", ""});
    CHECK(held("", "item_w_tire_iron") == Both{"item_w_tire_iron", ""});
    CHECK(held("item_w_unarmed", "item_w_knife") == Both{"item_w_knife", ""});
    CHECK(held("item_w_thirtyeight", "item_w_tire_iron") == Both{"item_w_thirtyeight", "item_w_tire_iron"});
    CHECK(held("0", "0") == Both{"0", "0"});
}

TEST_CASE("Containers integration: solid; the change machine breaks open; the lids open and close") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/hw_sinbin_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.load_prop_collision(fs);
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);
    const EntityId machine = named(world, "change_machine"), hopper = named(world, "change_hopper");
    Entity& box = *world.entity(machine);
    world.fire_input(machine, "ScriptUnhide", {}, kNoEntity, kNoEntity); // (Shown on the Venus quest.)
    // Its padlock is never drawn, whatever shows it (EF_NODRAW from its
    // spawn, kept by ScriptUnhide); the machine is.
    world.fire_input(hopper, "ScriptHide", {}, kNoEntity, kNoEntity);
    world.fire_input(hopper, "ScriptUnhide", {}, kNoEntity, kNoEntity);
    CHECK_FALSE(world.entity(hopper)->drawn());
    CHECK(box.drawn());

    // Solid, by its .phy: a line down onto it stops on it.
    const auto bounds = world.prop_box(machine);
    REQUIRE(bounds);
    const formats::Vec3 mid{(bounds->first[0] + bounds->second[0]) * 0.5f, (bounds->first[1] + bounds->second[1]) * 0.5f,
                            (bounds->first[2] + bounds->second[2]) * 0.5f};
    const Trace down = world.trace({mid[0], mid[1], bounds->second[2] + 16.0f}, mid, {0, 0, 0}, {0, 0, 0},
                                   contents::Solid, kNoEntity);
    CHECK(down.entity == static_cast<std::int32_t>(machine));

    // Its 50 health: the points off it whole, broken at none left.
    CHECK(box.breakable());
    CHECK(box.is_locked(world));
    CHECK(world.damage(machine, {30.5f, 0, mid, player.id()}));
    CHECK(box.number("health") == 19.0f);
    CHECK(box.breakable());
    CHECK_FALSE(world.entity(hopper)->removed());
    CHECK(world.damage(machine, {30.0f, 0, mid, player.id()}));
    CHECK_FALSE(box.breakable());
    CHECK(box.value("model") == "models/scenery/misc/changemachine/changemachine_damaged.mdl");
    CHECK(world.entity(hopper)->removed()); // Its lock gone,
    CHECK_FALSE(box.is_locked(world));
    CHECK_FALSE(world.damage(machine, {30.0f, 0, mid, player.id()})); // and it takes no more.

    // Open to anyone now. The damaged model has no "open": its first sequence.
    CHECK(box.use(world, player.id()));
    CHECK(world.take_loot_request() == machine);
    REQUIRE(box.animation());
    CHECK(box.animation()->sequence == "#0");
    box.close_container(world, player.id());

    // Broken, saved and loaded: still broken, the damaged model kept.
    formats::KvNode saved;
    saved.is_block = true;
    world.save_state(saved);
    World again(bsp);
    again.set_rules(&rules);
    again.start();
    again.load_state(saved);
    CHECK_FALSE(again.entity(machine)->breakable());
    CHECK(again.entity(machine)->value("model") == "models/scenery/misc/changemachine/changemachine_damaged.mdl");
    CHECK(again.entity(hopper)->removed());

    // A wooden box's lid (the woodbox's "open" and "close", 44 frames at 30
    // a second each), held at its end; one without health does not break.
    const EntityId crate = world.create({{"classname", "item_container_animated"},
                                         {"origin", "0 0 0"},
                                         {"model", "models/scenery/misc/woodbox/woodbox_container.mdl"}});
    world.spawn(crate);
    Entity& lid = *world.entity(crate);
    CHECK_FALSE(lid.breakable());
    CHECK_FALSE(world.damage(crate, {30.0f, 0, mid, player.id()}));
    REQUIRE(lid.use(world, player.id()));
    REQUIRE(lid.animation());
    CHECK(lid.animation()->sequence == "open");
    CHECK(lid.animation()->seconds == doctest::Approx(44.0f / 30.0f));
    CHECK(lid.animation()->then.empty());
    lid.close_container(world, player.id());
    CHECK(lid.animation()->sequence == "close");
}

TEST_CASE("Guns integration: an NPC's dropped gun, picked up; one the player has is ammunition") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    // skill1.cfg's caps by the guns' ammunition.
    CHECK(rules.ammo_cap("item_w_thirtyeight") == 128);
    CHECK(rules.ammo_cap("item_w_glock_17c") == 360);
    CHECK(rules.ammo_cap("item_w_remington_m_700") == 20);
    CHECK(rules.ammo_cap("item_w_knife") == 0);
    // Every gun's ammunition is one the table names; blood packs stack. (The
    // throwing star's ThrowingStar is not vampire.dll's; OpenBL, building the
    // cut star, carries skill1.cfg's sk_max_throwing_star of it, 10.)
    for (const auto& [name, def] : rules.item_defs) {
        if (keeps_rounds(def) && def.type.starts_with("weapon_firearm")) {
            INFO(name << " takes " << def.ammo_type);
            CHECK(rules.ammo_caps.contains(def.ammo_type));
        }
    }
    CHECK_FALSE(keeps_rounds(rules.item_defs.at("item_g_bloodpack")));
    CHECK(rules.ammo_cap("item_w_throwing_star") == 10);
    const auto& thirtyeight = rules.item_defs.at("item_w_thirtyeight");
    CHECK(thirtyeight.magazine == 6);
    CHECK(thirtyeight.magazine_default == 0);
    CHECK(thirtyeight.dropped_ammo == 3);

    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_hub_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.start();
    Player& player = world.spawn_player();
    world.advance(0.1);
    Character& c = *player.character();
    c.items.erase("item_w_thirtyeight");
    c.ammo.erase("item_w_thirtyeight");
    const formats::Vec3 at = world.entity(world.find("pedestrian_male").front())->position();
    int made = 0;
    const auto gunman_drops = [&]() -> EntityId {
        char origin[96];
        std::snprintf(origin, sizeof origin, "%g %g %g", at[0], at[1] + 200.0f + 40.0f * made++, at[2]);
        const EntityId gunman = world.create({{"classname", "npc_VHumanCombatant"},
                                              {"origin", origin},
                                              {"angles", "0 0 0"},
                                              {"model", "models/character/npc/common/gangmember_male_2/gangmember_male_2.mdl"},
                                              {"stattemplate", "NPCGeneric"},
                                              {"additionalequipment", "item_w_thirtyeight"}});
        world.spawn(gunman);
        const EntityId before = static_cast<EntityId>(world.entity_count());
        REQUIRE(world.hurt_npc(gunman, 1000.0f, 0, player.id()));
        REQUIRE(world.entity_count() == before + 1);
        return before; // The .38 on the floor.
    };

    // Dropped, a gun holds 1 to Dropped_Ammo (3) rounds.
    const EntityId first = gunman_drops();
    const int rounds = static_cast<int>(world.entity(first)->number("rounds"));
    CHECK(rounds >= 1);
    CHECK(rounds <= 3);
    // Not had: it joins the items with them in its magazine, and the top
    // centre says so (Item_Gained: "Item Gained: " and its printname).
    world.take_infobars();
    CHECK(world.entity(first)->use(world, player.id()));
    CHECK(world.entity(first)->removed());
    CHECK(c.items["item_w_thirtyeight"] == 1);
    CHECK(c.magazines["item_w_thirtyeight"] == rounds);
    {
        const auto said = world.take_infobars();
        REQUIRE(said.size() == 1);
        CHECK(said[0].type == "Item_Gained");
        CHECK_FALSE(said[0].hud); // The centred notice, not a top-left line.
        CHECK(said[0].text == "Item Gained: " + thirtyeight.print_name);
    }
    // Had: its rounds join the ammunition, and the gun is gone; nothing is
    // gained.
    const EntityId second = gunman_drops();
    const int more = static_cast<int>(world.entity(second)->number("rounds"));
    world.take_infobars();
    CHECK(world.entity(second)->use(world, player.id()));
    CHECK(world.entity(second)->removed());
    CHECK(c.items["item_w_thirtyeight"] == 1);
    CHECK(c.ammo["item_w_thirtyeight"] == more);
    CHECK(infobar_texts(world).empty());
    // A blood pack is gained once: a second only grows the stack.
    c.items.erase("item_g_bloodpack");
    for (const int had : {0, 1}) {
        const EntityId pack = world.create({{"classname", "item_g_bloodpack"}, {"origin", "0 0 0"}});
        world.spawn(pack);
        CHECK(world.entity(pack)->use(world, player.id()));
        CHECK(c.items["item_g_bloodpack"] == had + 1);
        CHECK(infobar_texts(world) ==
              (had ? std::vector<std::string>{}
                   : std::vector<std::string>{"Item Gained: " + rules.item_defs.at("item_g_bloodpack").print_name}));
    }
    // Up to the cap (128): what does not fit stays in it, where it lies.
    c.ammo["item_w_thirtyeight"] = 127;
    const EntityId third = gunman_drops();
    world.entity(third)->set_value("rounds", "3");
    CHECK(world.entity(third)->use(world, player.id()));
    CHECK_FALSE(world.entity(third)->removed());
    CHECK(world.entity(third)->number("rounds") == 2.0f);
    CHECK(c.ammo["item_w_thirtyeight"] == 128);

    // A container's gun is full: had, its 6 rounds are ammunition.
    c.ammo["item_w_thirtyeight"] = 10;
    const EntityId trunk = world.create({{"classname", "item_container_animated"},
                                         {"origin", "0 0 0"},
                                         {"model", "models/scenery/misc/woodbox/woodbox_container.mdl"}});
    world.spawn(trunk);
    world.fire_input(trunk, "SpawnItemInContainer", "item_w_thirtyeight", kNoEntity, kNoEntity);
    CHECK(world.entity(trunk)->take_item(world, 0, player.id()));
    CHECK(c.ammo["item_w_thirtyeight"] == 16);
    CHECK(c.items["item_w_thirtyeight"] == 1);
    // Past the cap, the rest stays in the gun, laid at the player's feet.
    c.ammo["item_w_thirtyeight"] = 126;
    world.fire_input(trunk, "SpawnItemInContainer", "item_w_thirtyeight", kNoEntity, kNoEntity);
    const EntityId count = static_cast<EntityId>(world.entity_count());
    CHECK(world.entity(trunk)->take_item(world, 0, player.id()));
    CHECK(c.ammo["item_w_thirtyeight"] == 128);
    REQUIRE(world.entity_count() == count + 1);
    CHECK(world.entity(count)->classname() == "item_w_thirtyeight");
    CHECK(world.entity(count)->number("rounds") == 4.0f);
}

TEST_CASE("Logic: logic_case's values and random picks") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "logic_case" "targetname" "cases" "Case01" "red" "Case02" "blue"
  "OnCase01" ",,,0,-1,one()," "OnCase02" ",,,0,-1,two()," "OnCase03" ",,,0,-1,three()," "OnDefault" ",,,0,-1,other()," }
)"),
                &scripts);
    world.start();
    const auto fired = [&] {
        world.advance(0.1);
        std::string out;
        for (const auto& c : scripts.calls) {
            out += c.statement + ";";
        }
        scripts.calls.clear();
        return out;
    };
    world.queue_input("cases", "InValue", "BLUE", 0, kNoEntity, kNoEntity);
    CHECK(fired() == "two();");
    world.queue_input("cases", "InValue", "green", 0, kNoEntity, kNoEntity);
    CHECK(fired() == "other();");
    // PickRandom: one of the three cases with a connection, each in turn.
    std::set<std::string> picked;
    for (int i = 0; i < 40; ++i) {
        world.queue_input("cases", "PickRandom", "", 0, kNoEntity, kNoEntity);
        const std::string f = fired();
        CHECK((f == "one();" || f == "two();" || f == "three();"));
        picked.insert(f);
    }
    CHECK(picked.size() == 3);
}

TEST_CASE("Character: the journal's order, given at a quest's first state") {
    auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    Character c = Character::from_template(rules, "Player_Brujah", 1);
    c.order_quest("Tutorial");
    c.order_quest("Mercurio");
    c.order_quest("Tutorial"); // A later state keeps its place.
    c.order_quest("Strauss");
    CHECK(c.quest_order.at("Tutorial") == 1);
    CHECK(c.quest_order.at("Mercurio") == 2);
    CHECK(c.quest_order.at("Strauss") == 3);
    // Kept in OpenBL's saves.
    c.quests["Tutorial"] = 1;
    c.quests["Mercurio"] = 1;
    c.quests["Strauss"] = 1;
    formats::KvNode node;
    c.save_state(node);
    Character back = Character::from_template(rules, "Player_Brujah", 1);
    back.load_state(node);
    CHECK(back.quest_order.at("Mercurio") == 2);
    CHECK(back.quest_order.at("Strauss") == 3);
}

TEST_CASE("Character: the name and the journal's new quests, kept in saves; the log closed sees its region's") {
    auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    Character c = Character::from_template(rules, "Player_Brujah", 1);
    c.player_name = "Elliot";
    const formats::Quest* tutorial = rules.quest("Tutorial");
    const formats::Quest* elsewhere = nullptr;
    for (const formats::Quest& q : rules.quests) {
        if (tutorial && !formats::iequals(q.region, tutorial->region)) {
            elsewhere = &q;
        }
    }
    REQUIRE(tutorial);
    REQUIRE(elsewhere);
    c.quests_new = {tutorial->title, elsewhere->title};
    formats::KvNode node;
    c.save_state(node);
    Character back = Character::from_template(rules, "Player_Brujah", 1);
    back.load_state(node);
    CHECK(back.player_name == "Elliot");
    CHECK(back.quests_new.size() == 2);
    back.see_quests(tutorial->region);
    CHECK_FALSE(back.quests_new.contains(tutorial->title));
    CHECK(back.quests_new.contains(elsewhere->title));

    // The region the log opens on: Santa Monica at first, the changed
    // quest's, then the one it was closed on; kept in saves.
    CHECK(c.quest_region == "santamonica");
    const auto bsp = map_from(R"({ "classname" "worldspawn" })");
    World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    Character& pc = *player.character();
    REQUIRE(rules.quest("Romero"));
    CHECK(player.set_quest(world, "Romero", 1));
    CHECK(pc.quest_region == "hollywood");
    formats::KvNode kept;
    pc.save_state(kept);
    Character loaded = Character::from_template(rules, "Player_Brujah", 1);
    loaded.load_state(kept);
    CHECK(loaded.quest_region == "hollywood");
    pc.see_quests("downtown");
    CHECK(pc.quest_region == "downtown");
    // A save from before it was kept: the quest given last says it.
    std::erase_if(kept.children, [](const formats::KvNode& n) { return n.key == "quest_region"; });
    loaded.load_state(kept);
    CHECK(loaded.quest_region == "hollywood");
}

TEST_CASE("Logic: logic_case_toggle keeps its case and steps through those set") {
    RecordingScriptHost scripts;
    // The tutorial's lift (case_elev): Case01 "1", Case02 "2", InitialCase 1.
    World world(map_from(R"(
{ "classname" "logic_case_toggle" "targetname" "lift" "Case01" "1" "Case02" "2" "InitialCase" "1"
  "OnCase01" ",,,0,-1,one()," "OnCase02" ",,,0,-1,two()," "OnDefault" ",,,0,-1,other()," }
)"),
                &scripts);
    world.start();
    const auto fired = [&] {
        world.advance(0.1);
        std::string out;
        for (const auto& c : scripts.calls) {
            out += c.statement + ";";
        }
        scripts.calls.clear();
        return out;
    };
    // From case 1 (Case02) one on, past the unset ones and round: Case01.
    world.queue_input("lift", "InValueDelta", "1", 0, kNoEntity, kNoEntity);
    CHECK(fired() == "one();");
    world.queue_input("lift", "InValueDelta", "1", 0, kNoEntity, kNoEntity);
    CHECK(fired() == "two();");
    world.queue_input("lift", "InValueDelta", "-1", 0, kNoEntity, kNoEntity);
    CHECK(fired() == "one();");
    // InValue as logic_case's, making the case current; none matched: none
    // current, and the next step starts from the first.
    world.queue_input("lift", "InValue", "2", 0, kNoEntity, kNoEntity);
    CHECK(fired() == "two();");
    world.queue_input("lift", "InValue", "9", 0, kNoEntity, kNoEntity);
    CHECK(fired() == "other();");
    world.queue_input("lift", "InValueDelta", "1", 0, kNoEntity, kNoEntity);
    CHECK(fired() == "one();");
    // The original's save: m_iCurrentCase, left out when 0 (Case01).
    world.queue_input("lift", "InValue", "2", 0, kNoEntity, kNoEntity);
    CHECK(fired() == "two();");
    Entity* lift = world.entity(world.find_by_name("lift").front());
    lift->restore(world, {});
    world.queue_input("lift", "InValueDelta", "1", 0, kNoEntity, kNoEntity);
    CHECK(fired() == "two();");
}

TEST_CASE("Logic: math_counter restored from the original's save") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "math_counter" "targetname" "deaths" "startvalue" "0" "min" "0" "max" "4" "OnHitMax" ",,,0,-1,all()," }
)"),
                &scripts);
    world.start();
    // m_OutValue as the save packs it: an i32 count; "Value", the variant's
    // type (1, float); "m_Value", an i32 and the value in a record of its own.
    const auto u8 = [](int v) { return static_cast<std::byte>(v); };
    formats::SaveRecord out_value;
    out_value.name = "m_OutValue";
    out_value.data = {u8(1),    u8(0),    u8(0),    u8(0),    u8(4),    u8(0),    u8(0x7d), u8(0x29), u8(1),
                      u8(0),    u8(0),    u8(0),    u8(12),   u8(0),    u8(0x74), u8(0x06), u8(1),    u8(0),
                      u8(0),    u8(0),    u8(4),    u8(0),    u8(0x74), u8(0x06), u8(0),    u8(0),    u8(0x40),
                      u8(0x40), u8(4),    u8(0),    u8(0xe4), u8(0x03)};
    const SavedFields saved{{"m_OutValue", &out_value}};
    REQUIRE(saved_output_value(saved, "m_OutValue"));
    CHECK(*saved_output_value(saved, "m_OutValue") == 3.0f);
    world.entity(world.find_by_name("deaths").front())->restore(world, saved);
    world.queue_input("deaths", "Add", "1", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    REQUIRE(scripts.calls.size() == 1);
    CHECK(scripts.calls.front().statement == "all()");
}

TEST_CASE("Logic: math_counter counts within its bounds and fires on reaching them") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "math_counter" "targetname" "deaths" "startvalue" "0" "min" "0" "max" "2"
  "OnHitMax" ",,,0,-1,all()," "OnHitMin" ",,,0,-1,none()," "OutValue" ",,,0,-1,now()," }
{ "classname" "math_counter" "targetname" "free" "startvalue" "5" "min" "0" "max" "0" "OnHitMax" ",,,0,-1,never()," }
)"),
                &scripts);
    world.start();
    const auto fired = [&] {
        world.advance(0.1);
        std::string out;
        for (const auto& c : scripts.calls) {
            out += c.statement + ";";
        }
        scripts.calls.clear();
        return out;
    };
    // The Chang brothers' deaths (sp_giovanni_5): the second fires OnHitMax, once.
    world.queue_input("deaths", "Add", "1", 0, kNoEntity, kNoEntity);
    CHECK(fired() == "now();");
    world.queue_input("deaths", "Add", "1", 0, kNoEntity, kNoEntity);
    CHECK(fired() == "all();now();");
    world.queue_input("deaths", "Add", "1", 0, kNoEntity, kNoEntity); // Held at the maximum: not again.
    CHECK(fired() == "now();");
    world.queue_input("deaths", "Subtract", "1", 0, kNoEntity, kNoEntity);
    CHECK(fired() == "now();");
    world.queue_input("deaths", "Add", "1", 0, kNoEntity, kNoEntity); // Back up to it: again.
    CHECK(fired() == "all();now();");
    world.queue_input("deaths", "SetValue", "-3", 0, kNoEntity, kNoEntity);
    CHECK(fired() == "none();now();");
    // Without bounds (both 0) nothing is reached.
    world.queue_input("free", "Multiply", "4", 0, kNoEntity, kNoEntity);
    world.queue_input("free", "Divide", "0", 0, kNoEntity, kNoEntity);
    CHECK(fired().empty());
}

TEST_CASE("Filters: by name, class and several, reversed; TestActivator") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "logic_relay" "targetname" "prostitute_2" }
{ "classname" "logic_relay" "targetname" "Ash" }
{ "classname" "info_target" "targetname" "thing" }
{ "classname" "filter_activator_name" "targetname" "f_whores" "filtername" "prostitut*" }
{ "classname" "filter_activator_name" "targetname" "f_not_ash" "filtername" "ash" "reverse_outcome" "1" }
{ "classname" "filter_activator_class" "targetname" "f_target" "filterclass" "INFO_TARGET" }
{ "classname" "filter_multi" "targetname" "f_any" "filtertype" "1" "Filter01" "f_whores" "Filter02" "f_target"
  "OnPass" ",,,0,-1,pass()," "OnFail" ",,,0,-1,fail()," }
{ "classname" "filter_multi" "targetname" "f_all" "filtertype" "0" "Filter01" "f_whores" "Filter02" "f_not_ash" }
)"),
                &scripts);
    world.start();
    const EntityId whore = named(world, "prostitute_2"), ash = named(world, "Ash"), thing = named(world, "thing");
    CHECK(passes_filter(world, "f_whores", whore));
    CHECK_FALSE(passes_filter(world, "f_whores", ash));
    CHECK_FALSE(passes_filter(world, "f_not_ash", ash));
    CHECK(passes_filter(world, "f_not_ash", thing));
    CHECK(passes_filter(world, "f_target", thing));
    CHECK(passes_filter(world, "f_any", thing));
    CHECK_FALSE(passes_filter(world, "f_any", ash));
    CHECK(passes_filter(world, "f_all", whore));
    CHECK_FALSE(passes_filter(world, "f_all", thing));
    // No such filter: everyone passes.
    CHECK(passes_filter(world, "nobody", ash));
    world.queue_input("f_any", "TestActivator", "", 0, thing, kNoEntity);
    world.queue_input("f_any", "TestActivator", "", 0, ash, kNoEntity);
    world.advance(0.1);
    REQUIRE(scripts.calls.size() == 2);
    CHECK(scripts.calls[0].statement == "pass()");
    CHECK(scripts.calls[1].statement == "fail()");
}

TEST_CASE("Filters integration: the theatre's camera mount takes only a player with a camera") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_theatre.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    Player& player = world.spawn_player();
    const EntityId button = named(world, "camera_button_2");
    // Without a wireless camera the mount is as good as locked.
    CHECK(world.entity(button)->is_locked(world));
    CHECK_FALSE(passes_filter(world, "filter_inventory", player.id()));
    world.entity(button)->use(world, player.id());
    world.advance(0.1);
    CHECK(world.entity(named(world, "camera_placed_relay")) != nullptr);
    CHECK_FALSE(world.entity(named(world, "camera_placed_relay"))->removed());
    // With one, it takes it: the relay fires once and goes.
    player.character()->items["item_g_wireless_camera_3"] = 1;
    CHECK(passes_filter(world, "filter_inventory", player.id()));
    CHECK_FALSE(world.entity(button)->is_locked(world));
    world.entity(button)->use(world, player.id());
    world.advance(0.5);
    CHECK(world.find("camera_placed_relay").empty());
}

TEST_CASE("NPCs: stood on the floor as the map starts") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    {
        // Santa Monica: the map has its people some units over the street
        // (9 for most; they floated). Each stands on what is under it now.
        const auto bsp = formats::parse_bsp(*fs.read("maps/sm_hub_1.bsp"));
        World world(bsp);
        world.load_prop_collision(fs);
        world.start();
        std::size_t npcs = 0, came_down = 0;
        float furthest = 0;
        for (EntityId id = 0; id < static_cast<EntityId>(world.entity_count()); ++id) {
            const Entity* e = world.entity(id);
            if (!npc_character_class(e->classname())) {
                continue;
            }
            ++npcs;
            const float drop = e->origin()[2] - e->position()[2];
            CHECK(drop >= 0.0f);
            came_down += drop > 0.5f;
            furthest = std::max(furthest, drop);
            // Nothing further under it than a trace's hair, unless it is in
            // something (and was left there).
            const auto floor = Npc::floor_under(world, *e, 64.0f, false);
            CHECK((!floor || e->position()[2] - *floor < 0.1f));
            // Only its height changed.
            CHECK(e->position()[0] == doctest::Approx(e->origin()[0]).epsilon(1e-4));
            CHECK(e->position()[1] == doctest::Approx(e->origin()[1]).epsilon(1e-4));
        }
        CHECK(npcs == 35);
        CHECK(came_down >= 25);
        CHECK(furthest == doctest::Approx(39.97f).epsilon(0.01)); // "Intercom", the furthest in the game but two.
        const Entity* woman = world.entity(named(world, "prostitute_3"));
        CHECK(woman->origin()[2] - woman->position()[2] == doctest::Approx(7.9f).epsilon(0.02));

        // A saved game has them where they stood, and one from before this
        // (no "settled") brings those that never moved down as it is loaded.
        formats::KvNode saved;
        woman->save_state(saved);
        CHECK(formats::value_of(saved, "settled") == "1");
        formats::KvNode old;
        const float stood = woman->position()[2];
        world.entity(named(world, "prostitute_3"))->load_state(world, old);
        CHECK(woman->position()[2] == doctest::Approx(stood));
    }
    {
        // Mercurio on his sofa is in it, and stays as the map has him.
        const auto bsp = formats::parse_bsp(*fs.read("maps/sm_apartment_1.bsp"));
        World world(bsp);
        world.load_prop_collision(fs);
        world.start();
        const Entity* mercurio = world.entity(named(world, "Mercurio"));
        CHECK(mercurio->position()[2] == mercurio->origin()[2]);
    }
}

TEST_CASE("Player: walks, runs and creeps at its body's paces, as vampire.dll reads them") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    // The keys' ways, as client.dll's table has them: the move blend's columns.
    CHECK(PlayerPaces::column(1, 0) == 4);
    CHECK(PlayerPaces::column(-1, 0) == 0);
    CHECK(PlayerPaces::column(0, -1) == 2);
    CHECK(PlayerPaces::column(0, 1) == 6);
    CHECK(PlayerPaces::column(1, -1) == 3);
    CHECK(PlayerPaces::column(1, 1) == 5);
    CHECK(PlayerPaces::column(-1, -1) == 1);
    CHECK(PlayerPaces::column(-1, 1) == 7);
    CHECK(PlayerPaces::column(0, 0) == -1);

    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_hub_1.bsp"));
    World world(bsp);
    world.set_files(&fs);
    world.start();
    Player& player = world.spawn_player();
    // No body model: OpenBL's own speeds.
    const auto speed_after = [&](UserCommand cmd, float seconds) {
        for (float t = 0; t < seconds; t += 1.0f / 60.0f) {
            player.move(world, cmd, 1.0f / 60.0f);
        }
        return std::hypot(player.velocity()[0], player.velocity()[1]);
    };
    REQUIRE(player.teleport(world, {300, -2300, -100}));
    UserCommand walk;
    walk.forward = 1;
    walk.walk = true;
    walk.yaw = 270; // Along the street by the pier's gate: 400 units clear each way but north.
    CHECK(speed_after(walk, 1.0f) == doctest::Approx(90.0f).epsilon(0.01));
    CHECK_FALSE(player.settings.paces);
    // (A sequence's root motion is then within the run speed.)
    {
        REQUIRE(player.teleport(world, {300, -2300, -100}));
        speed_after({}, 0.5f);
        UserCommand lunge;
        lunge.yaw = 270;
        lunge.driven = std::array<float, 2>{0.0f, -1500.0f};
        lunge.driven_up = 0.0f;
        player.move(world, lunge, 1.0f / 60.0f);
        CHECK(player.velocity()[1] == doctest::Approx(-190.0f));
    }
    // Guarding, the player stands still at once, whatever the keys; a jump
    // still leaves the ground, and in the air the guard holds nothing.
    {
        REQUIRE(player.teleport(world, {300, -2300, -100}));
        CHECK(speed_after(walk, 1.0f) > 80.0f);
        UserCommand guard = walk;
        guard.guard = true;
        const formats::Vec3 at = player.feet();
        CHECK(speed_after(guard, 0.5f) == 0.0f);
        CHECK(std::hypot(player.feet()[0] - at[0], player.feet()[1] - at[1]) < 0.1f);
        guard.jump = true;
        player.move(world, guard, 1.0f / 60.0f);
        CHECK_FALSE(player.on_ground());
        CHECK(player.velocity()[2] > 0.0f);
        guard.jump = false;
        CHECK(speed_after(guard, 0.1f) > 0.0f);
        guard.guard = false;
        CHECK(speed_after(guard, 1.5f) > 80.0f); // Let go: walking again.
    }

    // The male Brujah's body: its walk is move_and_ranged's, its run its own.
    player.set_value("model", "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl");
    REQUIRE(player.teleport(world, {300, -2300, -100}));
    CHECK(speed_after(walk, 1.5f) == doctest::Approx(53.81f).epsilon(0.01));
    REQUIRE(player.settings.paces);
    const PlayerPaces& paces = *player.settings.paces;
    CHECK(paces.walk.forward[4] == doctest::Approx(53.81f).epsilon(0.001));
    CHECK(paces.walk.forward[0] == doctest::Approx(-34.89f).epsilon(0.001)); // Backward.
    CHECK(paces.walk.side[6] == doctest::Approx(23.89f).epsilon(0.001));     // Right.
    CHECK(paces.walk.side[2] == doctest::Approx(-38.23f).epsilon(0.001));    // Left.
    CHECK(paces.run.forward[4] == doctest::Approx(188.46f).epsilon(0.001));
    CHECK(paces.run.forward[0] == doctest::Approx(-205.53f).epsilon(0.001));
    CHECK(paces.sneak.forward[4] == doctest::Approx(28.41f * 2.3f).epsilon(0.001));
    CHECK(paces.max == doctest::Approx(207.99f).epsilon(0.001));
    CHECK(player.settings.walk_speed == paces.walk.forward[4]);
    CHECK(player.settings.run_speed == paces.run.forward[4]);

    UserCommand run = walk;
    run.walk = false;
    REQUIRE(player.teleport(world, {300, -2300, -100}));
    speed_after({}, 1.0f);
    CHECK(speed_after(run, 1.5f) == doctest::Approx(188.46f).epsilon(0.01));
    // Backing off at a run is the back run's 205.
    UserCommand back = run;
    back.forward = -1;
    back.yaw = 90;
    REQUIRE(player.teleport(world, {300, -2300, -100}));
    speed_after({}, 1.0f);
    CHECK(speed_after(back, 1.5f) == doctest::Approx(205.53f).epsilon(0.01));
    // Strafing right at a walk.
    UserCommand right = walk;
    right.forward = 0;
    right.side = 1;
    right.yaw = 0; // Right is down the street.
    REQUIRE(player.teleport(world, {300, -2300, -100}));
    speed_after({}, 1.0f);
    CHECK(speed_after(right, 1.5f) == doctest::Approx(23.89f).epsilon(0.01));
    // Crouched.
    UserCommand creep = walk;
    creep.crouch = true;
    REQUIRE(player.teleport(world, {300, -2300, -100}));
    speed_after({}, 1.0f);
    CHECK(speed_after(creep, 2.0f) == doctest::Approx(28.41f * 2.3f).epsilon(0.01));

    // An animation moving the player. A velocity alone is taken as it is; a
    // sequence's root motion (with its speed upward) is kept within the
    // fastest pace, the three ways together, its direction kept (the
    // original's maxspeed: vampire.dll's CheckParameters, 0x1011f140).
    REQUIRE(player.teleport(world, {300, -2300, -100}));
    speed_after({}, 1.0f);
    UserCommand lunge;
    lunge.yaw = 270;
    lunge.driven = std::array<float, 2>{0.0f, -1500.0f};
    player.move(world, lunge, 1.0f / 60.0f);
    CHECK(player.velocity()[0] == doctest::Approx(0.0f));
    CHECK(player.velocity()[1] == doctest::Approx(-1500.0f));
    lunge.driven_up = 0.0f;
    player.move(world, lunge, 1.0f / 60.0f);
    CHECK(player.velocity()[0] == doctest::Approx(0.0f));
    CHECK(player.velocity()[1] == doctest::Approx(-paces.max));
    lunge.driven = std::array<float, 2>{-900.0f, -1200.0f}; // As fast, aslant.
    player.move(world, lunge, 1.0f / 60.0f);
    CHECK(player.velocity()[0] == doctest::Approx(-0.6f * paces.max));
    CHECK(player.velocity()[1] == doctest::Approx(-0.8f * paces.max));
    // The speed upward counts, though it moves nothing: as much up as along
    // leaves the ground 1/sqrt(2) of the pace.
    lunge.driven = std::array<float, 2>{0.0f, -1500.0f};
    lunge.driven_up = 1500.0f;
    player.move(world, lunge, 1.0f / 60.0f);
    CHECK(player.velocity()[1] == doctest::Approx(-paces.max / std::sqrt(2.0f)));
    CHECK(player.on_ground());
    // A slow one is as it is.
    lunge.driven = std::array<float, 2>{0.0f, -100.0f};
    lunge.driven_up = 0.0f;
    player.move(world, lunge, 1.0f / 60.0f);
    CHECK(player.velocity()[1] == doctest::Approx(-100.0f));

    // In the air it only pulls, as the controls would (AirMove, 0x10121120):
    // an attack in a running jump goes on at the speed of the run.
    REQUIRE(player.teleport(world, {300, -2300, -100}));
    speed_after({}, 0.5f);
    UserCommand up; // The key again: out of the crouch.
    up.crouch = true;
    player.move(world, up, 1.0f / 60.0f);
    speed_after({}, 0.5f);
    UserCommand leap;
    leap.forward = 1;
    leap.yaw = 270;
    const float ran = speed_after(leap, 1.5f);
    CHECK(ran > 150.0f);
    leap.jump = true;
    player.move(world, leap, 1.0f / 60.0f);
    REQUIRE_FALSE(player.on_ground());
    UserCommand air;
    air.yaw = 270;
    air.driven = std::array<float, 2>{0.0f, 0.0f}; // A swing that stays where it is.
    air.driven_up = 0.0f;
    CHECK(speed_after(air, 0.2f) == doctest::Approx(ran).epsilon(0.02));
    REQUIRE_FALSE(player.on_ground());
    air.driven = std::array<float, 2>{150.0f, 0.0f}; // One that goes aside: 30 units a second at most.
    speed_after(air, 0.1f);
    CHECK(player.velocity()[0] == doctest::Approx(30.0f).epsilon(0.02));
    CHECK(player.velocity()[1] == doctest::Approx(-ran).epsilon(0.02));
    // Down again, the ground takes the swing's own motion.
    air.driven = std::array<float, 2>{0.0f, 0.0f};
    CHECK(speed_after(air, 1.0f) == doctest::Approx(0.0f));
    CHECK(player.on_ground());
}

TEST_CASE("Player: sneak mode: a press of the key goes down in 0.4 s, a second stands in 0.2 s") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_hub_1.bsp"));
    World world(bsp);
    world.set_files(&fs);
    world.start();
    Player& player = world.spawn_player();
    REQUIRE(player.teleport(world, {300, -2300, -100})); // The street by the pier's gate.
    const float dt = 1.0f / 60.0f;
    const auto run = [&](const UserCommand& cmd, int frames) {
        for (int i = 0; i < frames; ++i) {
            player.move(world, cmd, dt);
        }
    };
    const auto eye = [&] { return player.eye()[2] - player.feet()[2]; };
    UserCommand none;
    UserCommand key;
    key.crouch = true;
    run(none, 30);
    REQUIRE(player.on_ground());
    CHECK(eye() == doctest::Approx(64.0f));

    // The press: the eyes ease down over 0.4 s; the hull and the pace
    // change only at the end.
    run(key, 1);
    CHECK(player.changing_stance());
    CHECK_FALSE(player.crouched());
    CHECK(eye() == doctest::Approx(64.0f));
    run(key, 12); // 0.2 s in: half way (the spline's middle).
    CHECK_FALSE(player.crouched());
    CHECK(player.maxs()[2] == 72.0f);
    CHECK(eye() == doctest::Approx(46.0f).epsilon(0.01));
    run(key, 11);
    CHECK_FALSE(player.crouched());
    CHECK(eye() < 30.0f);
    run(key, 2);
    CHECK(player.crouched());
    CHECK_FALSE(player.changing_stance());
    CHECK(player.maxs()[2] == 36.0f);
    CHECK(eye() == doctest::Approx(28.0f));
    // Neither holding the key nor letting it go does anything more.
    run(key, 60);
    CHECK(player.crouched());
    run(none, 60);
    CHECK(player.crouched());

    // A second press stands in 0.2 s, crouched until then.
    run(key, 1);
    CHECK(player.changing_stance());
    CHECK(player.crouched());
    CHECK(eye() == doctest::Approx(28.0f));
    run(key, 6); // 0.1 s in, half way up.
    CHECK(player.crouched());
    CHECK(eye() == doctest::Approx(46.0f).epsilon(0.01));
    // A press while the stance changes is dropped.
    run(none, 1);
    run(key, 1);
    run(none, 6);
    CHECK_FALSE(player.crouched());
    CHECK_FALSE(player.changing_stance());
    CHECK(eye() == doctest::Approx(64.0f));

    // In the air there is no wait: the legs are drawn up 18 units, and let
    // down again.
    UserCommand jump;
    jump.jump = true;
    run(jump, 1);
    run(none, 5);
    REQUIRE_FALSE(player.on_ground());
    float feet = player.feet()[2];
    run(key, 1);
    CHECK(player.crouched());
    CHECK(player.feet()[2] - feet > 14.0f); // 18, less a frame's fall or more its rise.
    CHECK(player.feet()[2] - feet < 22.0f);
    run(none, 1);
    feet = player.feet()[2];
    run(key, 1);
    CHECK_FALSE(player.crouched());
    CHECK(player.feet()[2] - feet < -14.0f);
    run(none, 1);
    // A jump does not leave sneak mode.
    run(key, 1);
    CHECK(player.crouched());
    run(none, 120);
    REQUIRE(player.on_ground());
    CHECK(player.crouched());
    run(jump, 1);
    run(none, 120);
    REQUIRE(player.on_ground());
    CHECK(player.crouched());

    // Held by ImmobilizePlayer the key is dropped; held down through it, it
    // is a press when the hold ends (the original's too).
    player.immobile = true;
    run(key, 60);
    CHECK(player.crouched());
    CHECK_FALSE(player.changing_stance());
    player.immobile = false;
    run(key, 1);
    CHECK(player.changing_stance());
    run(key, 30);
    CHECK_FALSE(player.crouched());

    // Kept in a save, the change under way too.
    run(none, 1);
    run(key, 1);
    run(none, 11);
    REQUIRE(player.changing_stance());
    const float half = eye();
    formats::KvNode saved;
    player.save_state(saved);
    run(none, 60);
    REQUIRE(player.crouched());
    player.load_state(world, saved);
    CHECK(player.changing_stance());
    CHECK_FALSE(player.crouched());
    CHECK(eye() == doctest::Approx(half));
    run(none, 30);
    CHECK(player.crouched());
}

TEST_CASE("Pushers: hw_warrens_4's fan carries the player, and they slip through it to the bottom of the shaft") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/hw_warrens_4.bsp"));
    World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    Player& player = world.spawn_player();
    // The fan: a func_rotating hub with three func_brush blades parented to
    // it, turning at 180 degrees a second, a clip bar across the shaft above.
    const EntityId fan = world.find_by_name("fan_rotator_1").at(0);
    CHECK(world.family(fan) == fan);
    std::size_t blades = 0;
    for (const EntityId id : world.find_by_class("func_brush")) {
        blades += world.entity(id)->parent() == fan;
    }
    CHECK(blades == 3);
    // Dropped onto it, where the footage had the player stuck on the blades.
    REQUIRE(player.teleport(world, {3243, -1175, 160}));
    bool rode = false, through = false;
    float lowest = 1e9f;
    for (int i = 0; i < 60 * 4; ++i) {
        const formats::Vec3 before = player.feet();
        player.move(world, {}, 1.0f / 60.0f);
        world.advance(1.0 / 60.0);
        const formats::Vec3 now = player.feet();
        rode = rode || (std::hypot(now[0] - before[0], now[1] - before[1]) > 0.5f && now[2] > 40.0f);
        through = through || player.passing_through() != kNoEntity;
        lowest = std::min(lowest, now[2]);
    }
    CHECK(rode);    // Carried round by a blade...
    CHECK(through); // ...pinned against the bar, it slips through...
    CHECK(lowest == doctest::Approx(-511.97f).epsilon(0.001)); // ...and is at the bottom of the shaft.
    CHECK(player.on_ground());
    CHECK(player.passing_through() == kNoEntity);
}

// (vampire.dll: CBaseDoor::Blocked 0x100f14b0, CRotDoor::Blocked 0x100f3900.)
TEST_CASE("Pushers integration: sm_asylum_1's lift carries an NPC, and its doors and a swinging one turn back at one") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_asylum_1.bsp"));
    World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    world.advance(0.1);
    const auto run = [&](double seconds) {
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            world.advance(1.0 / 60.0);
        }
    };
    EntityId id = kNoEntity;
    for (const EntityId n : world.npc_solids()) {
        if (!world.entity(n)->hidden() && world.entity(n)->parent() == kNoEntity) {
            id = n;
            break;
        }
    }
    REQUIRE(id != kNoEntity);
    Entity& npc = *world.entity(id);
    const formats::Vec3 away{-1181, 601, 300};
    // The lower doorway's halves, two pairs: how far each has slid.
    const std::vector<EntityId> halves = world.find_by_name("elev");
    REQUIRE(halves.size() == 4);
    const auto slid = [&](EntityId d) {
        const auto t = world.render_transform(d);
        return t ? std::abs(t->translation[0]) : 0.0f;
    };
    for (const EntityId d : halves) {
        world.fire_input(d, "Open", "", kNoEntity, kNoEntity);
    }
    run(2);
    REQUIRE(slid(halves[0]) == doctest::Approx(23.0f));
    npc.place(world, {-1184, 537, -198}, 0);
    float least = 23.0f;
    for (int i = 0; i < 60 * 6; ++i) {
        world.advance(1.0 / 60.0);
        least = std::min(least, slid(halves[0]));
    }
    CHECK(least > 10.0f); // Closing after their wait, they stop at the NPC, 26 units across...
    CHECK(least < 16.0f);
    for (const EntityId d : halves) {
        CHECK(slid(d) > least + 1.0f); // ...and all four, one name, go back.
    }
    // (A door's "dmg", a func_movelinear's "blockdamage".)
    CHECK(world.entity(halves[0])->crush_damage() == 0.0f);
    world.entity(halves[0])->set_value("dmg", "10");
    CHECK(world.entity(halves[0])->crush_damage() == 10.0f);

    // Out of the way, the doors shut and unlock the lift, which carries the
    // NPC on its floor up its 48.5 + 215 units.
    npc.place(world, {-1181, 601, -281.969f}, 30.0f);
    run(8);
    CHECK(slid(halves[0]) == 0.0f);
    world.queue_input("elevator", "GotoFloor", "2", 0, kNoEntity, kNoEntity);
    run(8);
    const auto car = world.render_transform(world.find_by_name("elevator").front());
    REQUIRE(car);
    CHECK(car->translation[2] == doctest::Approx(263.5f));
    CHECK(npc.position()[2] == doctest::Approx(-281.969f + 263.5f).epsilon(0.01));
    CHECK(npc.position()[0] == doctest::Approx(-1181.0f));
    CHECK(npc.yaw() == doctest::Approx(30.0f));

    // The bathroom's door swings into the corridor, 50 units wide: an NPC
    // there with the wall beside them turns it back shut; with nobody there
    // it opens.
    const EntityId bath = world.find_by_name("bathroom_door").front();
    const auto swung = [&] {
        const auto t = world.render_transform(bath);
        return t ? std::abs(std::atan2(t->rotation[3], t->rotation[0])) * 57.29578f : 0.0f;
    };
    const auto most = [&](EntityId by) {
        float m = 0;
        world.fire_input(bath, "Open", "", by, kNoEntity);
        for (int i = 0; i < 90; ++i) {
            world.advance(1.0 / 60.0);
            m = std::max(m, swung());
        }
        return m;
    };
    npc.place(world, {-1010, 360, -14.96f}, 0);
    CHECK(most(kNoEntity) < 45.0f);
    CHECK(swung() == 0.0f);
    CHECK_FALSE(world.entity(bath)->open_for(world, id)); // NPCs let it be for a while.
    npc.place(world, away, 0);
    CHECK(most(kNoEntity) == doctest::Approx(90.0f));
    run(8);
    CHECK(swung() == 0.0f);
    // Who opens it does not turn it back (OpenBL's).
    npc.place(world, {-1010, 360, -14.96f}, 0);
    CHECK(most(id) == doctest::Approx(90.0f));
}

TEST_CASE("Pushes: sm_junkyard_1's trigger_push drives a falling player down; disabled it does not; SetTargetSpeed eases its speed") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_junkyard_1.bsp"));
    World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    Player& player = world.spawn_player();
    // push_down: speed 500, angles 90 0 0 (straight down), accel 20, the
    // player's; a volume over the yard from z 44 to 232 (the ground at
    // about -110), keeping the player off the junk piles' tops.
    const EntityId push = world.find_by_name("push_down").at(0);
    const formats::Vec3 above{104.0f, 2088.0f, 150.0f};
    const auto fall = [&] {
        REQUIRE(player.teleport(world, above));
        player.set_velocity({0, 0, 0});
        float most = 0;
        for (int i = 0; i < 12; ++i) { // 0.2 s
            player.move(world, {}, 1.0f / 60.0f);
            world.advance(1.0 / 60.0);
            most = std::max(most, -player.base_velocity()[2]);
        }
        return std::pair{above[2] - player.feet()[2], most};
    };
    const auto [pushed, base] = fall();
    CHECK(base == doctest::Approx(500.0f).epsilon(0.01));
    world.entity(push)->input(world, "Disable", "", kNoEntity, kNoEntity);
    const auto [free, none] = fall();
    CHECK(none == 0.0f);
    // Free: about 800 x 0.2^2 / 2 = 16 units; pushed, 500 a second more
    // each second besides (StartGravity), some 10 units further.
    CHECK(free == doctest::Approx(16.0f).epsilon(0.25));
    CHECK(pushed > free + 6.0f);
    // SetTargetSpeed 100: eased there at accel 20 a second; SetSpeed at once.
    auto speed = [&] {
        formats::KvNode node;
        world.entity(push)->save_state(node);
        return formats::number_of(node, "push_speed");
    };
    world.entity(push)->input(world, "SetTargetSpeed", "100", kNoEntity, kNoEntity);
    world.advance(1.0);
    CHECK(speed() == doctest::Approx(480.0).epsilon(0.01));
    world.entity(push)->input(world, "SetSpeed", "60", kNoEntity, kNoEntity);
    CHECK(speed() == doctest::Approx(60.0));
}

TEST_CASE("Rooms: la_museum_1's trigger_environmental_audio gives the player its room; leaving it, the room goes; a room type lapses after five frames") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/la_museum_1.bsp"));
    World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    Player& player = world.spawn_player();
    // The start (251 1156 438) stands in the museum's great volume
    // (room_type 25, about 2530 x 2820 x 950 units round 218 -206.5 766.5).
    // (sp_tutorial_1's 17 all start disabled, and nothing enables them.)
    const auto step = [&](int frames) {
        for (int i = 0; i < frames; ++i) {
            player.move(world, {}, 1.0f / 60.0f);
            world.advance(1.0 / 60.0);
        }
    };
    step(3);
    CHECK(player.room_type() == 25);
    CHECK(player.room_dsp(world) == 25);
    EntityId room = kNoEntity;
    for (const EntityId id : world.find_by_class("trigger_environmental_audio")) {
        if (world.entity(id)->value("room_type") == "25" && std::abs(world.entity(id)->origin()[0] - 218.0f) < 1.0f) {
            room = id;
        }
    }
    REQUIRE(room != kNoEntity);
    // Disabled, its touch ends: -1, and the museum's schemes have no RoomDSP.
    world.entity(room)->input(world, "Disable", "", kNoEntity, kNoEntity);
    step(2);
    CHECK(player.room_type() == -1);
    CHECK(player.room_dsp(world) == 0);
    world.entity(room)->input(world, "Enable", "", kNoEntity, kNoEntity);
    step(2);
    CHECK(player.room_dsp(world) == 25);
    // A room type no touch renews lasts five frames (0x10175290).
    world.entity(room)->input(world, "Disable", "", kNoEntity, kNoEntity);
    step(2);
    player.set_room_type(world, 7);
    for (int i = 0; i < 5; ++i) {
        world.advance(1.0 / 60.0);
        CHECK(player.room_dsp(world) == 7);
    }
    world.advance(1.0 / 60.0);
    CHECK(player.room_dsp(world) == 0);
    // dsp_player: none here (not in a frenzy, Obfuscate off, dry).
    CHECK(player.player_dsp(world) == 0);
}

TEST_CASE("Beams: on, struck for its life again and again, switched off; its damage to the player crossing it") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_target" "targetname" "a" "origin" "0 0 40" }
{ "classname" "info_target" "targetname" "b" "origin" "200 0 40" }
{ "classname" "env_beam" "targetname" "laser" "LightningStart" "a" "LightningEnd" "b" "life" "0" "damage" "100"
  "BoltWidth" "10" "NoiseAmplitude" "0" "texture" "materials/sprites/beama.vmt" "rendercolor" "255 0 0" "renderamt" "200" }
{ "classname" "env_beam" "targetname" "arc" "LightningStart" "a" "LightningEnd" "b" "life" ".1" "StrikeTime" "2"
  "spawnflags" "385" "NoiseAmplitude" "200" "BoltWidth" "6" "texture" "materials/sprites/beama.vmt" }
)"),
                &scripts);
    world.start();
    const auto* laser = dynamic_cast<const EnvBeam*>(world.entity(named(world, "laser")));
    const auto* arc = dynamic_cast<const EnvBeam*>(world.entity(named(world, "arc")));
    REQUIRE(laser);
    REQUIRE(arc);
    world.advance(0.01);
    // Not "Start on": off until turned on. The arc (spawnflag 1) strikes at
    // once, shown its life (0.1 s), and again its life and StrikeTime on.
    CHECK_FALSE(laser->view(world));
    REQUIRE(arc->view(world));
    CHECK(arc->view(world)->shade_start);
    CHECK(arc->view(world)->shade_end);
    world.advance(0.2);
    CHECK_FALSE(arc->view(world));
    world.advance(1.93);
    CHECK(arc->view(world));
    // On: between its ends, its colour and alpha.
    world.queue_input("laser", "TurnOn", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    const auto v = laser->view(world);
    REQUIRE(v);
    CHECK(v->start[0] == doctest::Approx(0.0f));
    CHECK(v->end[0] == doctest::Approx(200.0f));
    CHECK(v->color[0] == doctest::Approx(1.0f));
    CHECK(v->color[3] == doctest::Approx(200.0f / 255.0f));
    CHECK(v->material == "sprites/beama");
    CHECK(v->width == doctest::Approx(10.0f));
    // Width and Noise change how it is drawn on for good, not a strike.
    world.queue_input("laser", "Width", "1", 0, kNoEntity, kNoEntity);
    world.queue_input("laser", "Noise", "3", 0, kNoEntity, kNoEntity);
    world.queue_input("arc", "Width", "1", 0, kNoEntity, kNoEntity);
    world.advance(0.01);
    CHECK(laser->view(world)->width == doctest::Approx(1.0f));
    CHECK(laser->view(world)->noise == doctest::Approx(3.0f));
    world.queue_input("laser", "TurnOff", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    CHECK_FALSE(laser->view(world));
    // Off, struck once: shown for its life all the same.
    world.queue_input("arc", "TurnOff", "", 0, kNoEntity, kNoEntity);
    world.advance(0.2);
    CHECK_FALSE(arc->view(world));
    world.queue_input("arc", "StrikeOnce", "", 0, kNoEntity, kNoEntity);
    world.advance(0.05);
    REQUIRE(arc->view(world));
    CHECK(arc->view(world)->width == doctest::Approx(6.0f)); // BoltWidth still.
    world.advance(0.1);
    CHECK_FALSE(arc->view(world));
    world.advance(3.0);
    CHECK_FALSE(arc->view(world)); // Not striking again.
}

TEST_CASE("Beams integration: the Malkavian mansion's beams shine; the Fu lab's lasers hurt the player crossing them") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    {
        const auto bsp = formats::parse_bsp(*fs.read("maps/la_malkavian_2.bsp"));
        RecordingScriptHost scripts;
        World world(bsp, &scripts);
        world.set_files(&fs);
        world.start();
        world.advance(0.1);
        int shown = 0;
        for (EntityId id = 0; id < world.entity_count(); ++id) {
            if (const auto* b = dynamic_cast<const EnvBeam*>(world.entity(id)); b && b->view(world)) {
                ++shown;
            }
        }
        CHECK(shown >= 13); // The "Start on" ones not hidden.
    }
    {
        const auto bsp = formats::parse_bsp(*fs.read("maps/ch_fulab_1.bsp"));
        RecordingScriptHost scripts;
        World world(bsp, &scripts);
        world.set_files(&fs);
        const sim::Rules rules = sim::Rules::load(fs);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        Player& player = world.spawn_player();
        world.advance(0.1);
        const EntityId beam = named(world, "beam_1");
        const auto* laser = dynamic_cast<const EnvBeam*>(world.entity(beam));
        REQUIRE(laser);
        world.queue_input("beam_1", "TurnOn", "", 0, kNoEntity, kNoEntity);
        world.advance(0.05);
        const auto v = laser->view(world);
        REQUIRE(v);
        // The player in its way: 600 dice a second, a tenth of a second at a
        // time.
        const formats::Vec3 mid{(v->start[0] + v->end[0]) * 0.5f, (v->start[1] + v->end[1]) * 0.5f,
                                std::min(v->start[2], v->end[2]) - 30.0f};
        // Off for seconds and on again: only the time it is on counts
        // (0x100fefc3). Two looks at most in a tenth of a second and a bit,
        // each 60 dice less the soak; until 2027-01-02 the first billed the
        // three seconds too, 1800 points.
        world.queue_input("beam_1", "TurnOff", "", 0, kNoEntity, kNoEntity);
        world.advance(3.0);
        REQUIRE(player.teleport(world, mid));
        const int earlier = player.character()->current("Health");
        world.queue_input("beam_1", "TurnOn", "", 0, kNoEntity, kNoEntity);
        for (int i = 0; i < 7; ++i) {
            world.advance(1.0 / 60.0);
        }
        const int taken = player.character()->current("Health") - earlier;
        CAPTURE(taken);
        CHECK(taken > 0);
        CHECK(taken < 120);
        world.advance(0.35);
        CHECK(player.character()->current("Health") > earlier + taken);
    }
}

// (Event_Killed, vampire.dll 0x102bf3e4; the scripts' IsDead.)
TEST_CASE("Deaths: an NPC that dies is put in the scripts' list of the dead by its name, one without a name is not") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "npc_VHumanCombatant" "targetname" "Zygaena" "stattemplate" "TutorialThug" "origin" "0 0 0" }
{ "classname" "npc_VHumanCombatant" "stattemplate" "TutorialThug" "origin" "100 0 0" }
)"),
                &scripts);
    world.set_rules(&rules);
    world.start();
    world.advance(0.1);
    const EntityId named_one = named(world, "Zygaena");
    REQUIRE(world.character(named_one));
    REQUIRE(world.character(named_one + 1));
    const auto marks = [&] {
        return std::count_if(scripts.calls.begin(), scripts.calls.end(),
                             [](const auto& c) { return c.statement.find("MarkAsDead") != std::string::npos; });
    };
    world.kill_npc(named_one + 1, kNoEntity);
    CHECK(marks() == 0);
    world.kill_npc(named_one, kNoEntity);
    REQUIRE(marks() == 1);
    CHECK(scripts.calls.back().statement == "MarkAsDead(\"Zygaena\")");
}

// la_ventruetower_2's bomb, armed in its cargo lift and sent up to the guards
// (docs/scripting/physics.md#params_explosion).
TEST_CASE("Movers: what rides a lift blows up and shakes where the lift has taken it") {
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "func_elevator" "targetname" "lift" "origin" "0 0 -100" "speed" "100" "numfloors" "2"
  "floor1" "-100" "floor2" "300" "OnReachFloor2" "bomb,Break,,0,-1," }
{ "classname" "prop_dynamic" "targetname" "bomb" "parentname" "lift" "origin" "10 20 -90" "health" "1"
  "explosion_params" "blast" "OnBreak" "rumble,StartShake,,0,-1," }
{ "classname" "point_explosion" "targetname" "spark" "parentname" "lift" "origin" "-10 0 -90"
  "explosion_params" "blast" }
{ "classname" "env_shake" "targetname" "rumble" "parentname" "lift" "origin" "5 0 -95" "amplitude" "1"
  "frequency" "1" "duration" "1" "radius" "256" }
{ "classname" "params_explosion" "targetname" "blast" "particle" "particles/boom.txt" "spawnflags" "4" }
)"));
    world.start();
    const auto blown_at = [&](const formats::Vec3& at) {
        const auto effects = world.take_explosion_effects();
        REQUIRE(effects.size() == 1);
        for (int k = 0; k < 3; ++k) {
            CHECK(effects[0].origin[k] == doctest::Approx(at[k]));
        }
    };
    REQUIRE(world.fire_input(named(world, "spark"), "Explode", "", kNoEntity, kNoEntity));
    blown_at({-10, 0, -90}); // Where the map has it.
    world.queue_input("lift", "GotoFloor", "2", 0, kNoEntity, kNoEntity);
    world.advance(2.0);
    REQUIRE(world.fire_input(named(world, "spark"), "Explode", "", kNoEntity, kNoEntity));
    blown_at({-10, 0, 110}); // Half way.
    CHECK(world.take_shakes().empty());
    world.advance(3.0);
    blown_at({10, 20, 310}); // The bomb, as the lift gets there.
    const auto shakes = world.take_shakes();
    REQUIRE(shakes.size() == 1);
    CHECK(shakes[0].origin[2] == doctest::Approx(305.0));
}

TEST_CASE("Movers: a func_elevator goes floor to floor, passing those between") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "func_elevator" "targetname" "lift" "origin" "0 0 -100" "speed" "100" "numfloors" "3"
  "floor1" "-100" "floor2" "0" "floor3" "100" "locked" "1"
  "OnMoveStart" ",,,0,-1,start()," "OnReachFloorAny" ",,,0,-1,any()," "OnReachFloor3" ",,,0,-1,third(),"
  "OnPassFloor2" ",,,0,-1,pass2()," "OnPassFloorAny" ",,,0,-1,passany()," }
)"),
                &scripts);
    world.start();
    const EntityId lift = named(world, "lift");
    // At floor 1 and unlocked to begin with, whatever "locked" says.
    CHECK_FALSE(world.render_transform(lift));
    world.queue_input("lift", "GotoFloor", "3", 0, kNoEntity, kNoEntity);
    world.advance(1.5); // 150 of the 200 units: past floor 2.
    auto t = world.render_transform(lift);
    REQUIRE(t);
    CHECK(t->translation[2] > 100.0);
    CHECK(t->translation[2] < 200.0);
    std::vector<std::string> said;
    for (const auto& c : scripts.calls) {
        said.push_back(c.statement);
    }
    CHECK(said == std::vector<std::string>{"start()", "passany()", "pass2()"});
    // Asked again while moving: nothing.
    world.queue_input("lift", "GotoFloor", "1", 0, kNoEntity, kNoEntity);
    world.advance(1.0);
    CHECK(world.render_transform(lift)->translation[2] == doctest::Approx(200.0));
    REQUIRE(scripts.calls.size() == 5);
    CHECK(scripts.calls[3].statement == "any()");
    CHECK(scripts.calls[4].statement == "third()");
    // At floor 3, asked for floor 3: its outputs again, no move.
    world.queue_input("lift", "GotoFloor", "3", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    REQUIRE(scripts.calls.size() == 7);
    CHECK(scripts.calls[6].statement == "third()");
    // Locked: it stays; SnapToFloor puts it at floor 1 at once, silently.
    world.queue_input("lift", "Lock", "", 0, kNoEntity, kNoEntity);
    world.queue_input("lift", "GotoFloor", "2", 0, kNoEntity, kNoEntity);
    world.advance(0.5);
    CHECK(world.render_transform(lift)->translation[2] == doctest::Approx(200.0));
    world.queue_input("lift", "SnapToFloor", "1", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK_FALSE(world.render_transform(lift));
    CHECK(scripts.calls.size() == 7);
}

TEST_CASE("Player: the item in hand's walk, run and sneak give the paces, as vampire.dll translates them") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_hub_1.bsp"));
    World world(bsp);
    world.set_files(&fs);
    world.start();
    const char* model = "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl";
    const auto of = [](std::string_view item) {
        PaceActivities a;
        a.walk = game::player_weapon_activities(item, "ACT_WALK");
        a.run = game::player_weapon_activities(item, "ACT_RUN");
        a.sneak = game::player_weapon_activities(item, "ACT_SNEAK");
        return a;
    };
    CHECK(of("item_w_katana").walk.front() == "ACT_WALK_KATANA");
    CHECK(of("item_w_katana").walk.back() == "ACT_WALK");
    // Holstered: the plain ones.
    const auto bare = read_paces(world, model, of("item_w_unarmed"));
    REQUIRE(bare);
    CHECK(bare->walk.forward[4] == doctest::Approx(53.81f).epsilon(0.001));
    CHECK(bare->max == doctest::Approx(207.99f).epsilon(0.001));
    // The claws walk faster and run slower (ACT_WALK_CLAWS, ACT_RUN_CLAWS).
    const auto claws = read_paces(world, model, of("item_w_claws"));
    REQUIRE(claws);
    CHECK(claws->walk.forward[4] == doctest::Approx(67.85f).epsilon(0.001));
    CHECK(claws->run.forward[4] == doctest::Approx(175.88f).epsilon(0.001));
    // A gun's run's fastest way is slower.
    const auto glock = read_paces(world, model, of("item_w_glock_17c"));
    REQUIRE(glock);
    CHECK(glock->max == doctest::Approx(204.76f).epsilon(0.001));

    // The player re-reads them as the item changes.
    Player& player = world.spawn_player();
    player.set_value("model", model);
    REQUIRE(player.teleport(world, {300, -2300, -100}));
    UserCommand walk;
    walk.forward = 1;
    walk.walk = true;
    walk.yaw = 270;
    const auto speed_after = [&](UserCommand cmd, float seconds) {
        for (float t = 0; t < seconds; t += 1.0f / 60.0f) {
            player.move(world, cmd, 1.0f / 60.0f);
        }
        return std::hypot(player.velocity()[0], player.velocity()[1]);
    };
    CHECK(speed_after(walk, 1.5f) == doctest::Approx(53.81f).epsilon(0.01));
    player.set_pace_activities(of("item_w_claws"));
    REQUIRE(player.teleport(world, {300, -2300, -100}));
    speed_after({}, 1.0f);
    CHECK(speed_after(walk, 1.5f) == doctest::Approx(67.85f).epsilon(0.01));
    REQUIRE(player.settings.paces);
    CHECK(player.settings.walk_speed == doctest::Approx(67.85f).epsilon(0.001));
}

TEST_CASE("Triggers: the flag inputs change who touches") {
    World world(map_from(R"(
{ "classname" "trigger_once" "targetname" "beam" "spawnflags" "1" }
)"));
    world.start();
    const Entity& beam = *world.entity(named(world, "beam"));
    const auto send = [&](const char* input) {
        REQUIRE(world.fire_input(beam.id(), input, "", kNoEntity, kNoEntity));
        return beam.spawnflags();
    };
    // Bit 1 the player, bit 2 NPCs (vampire.dll 0x101c57e0 to 0x101c58d0).
    CHECK(send("EnableFlagNPC") == 3);
    CHECK(send("DisableFlagClient") == 2);
    CHECK(send("ToggleFlagClient") == 3);
    CHECK(send("ToggleFlagNPC") == 1);
    CHECK(send("DisableFlagNPC") == 1);
    CHECK(send("EnableFlagClient") == 1);
}

TEST_CASE("Brushes: a func_brush that starts disabled is hidden, Disable hides one, Enable brings none back") {
    World world(map_from(R"(
{ "classname" "func_brush" "targetname" "window" "StartDisabled" "1" }
{ "classname" "func_brush" "targetname" "brace" }
{ "classname" "func_brush" "targetname" "lobby" "StartDisabled" "1" }
)"));
    world.start();
    const Entity& window = *world.entity(named(world, "window"));
    const Entity& brace = *world.entity(named(world, "brace"));
    const Entity& lobby = *world.entity(named(world, "lobby"));
    CHECK(window.hidden());
    CHECK_FALSE(brace.hidden());
    // Disable is ScriptHide's worker (0x1013e420, 0x100a8710).
    world.queue_input("brace", "Disable", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(brace.hidden());
    // A hidden entity takes ScriptUnhide alone, so Enable brings none back:
    // sm_warehouse_1's broken windows stay unseen, as in the original.
    world.queue_input("window", "Enable", "", 0, kNoEntity, kNoEntity);
    world.queue_input("brace", "Enable", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(window.hidden());
    CHECK(brace.hidden());
    // ScriptUnhide does (sm_oceanhouse_2's lobby brush).
    world.queue_input("lobby", "ScriptUnhide", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK_FALSE(lobby.hidden());
    // Toggle hides one that shows, and that is all it can do.
    world.queue_input("lobby", "Toggle", "", 0, kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK(lobby.hidden());
}

TEST_CASE("Skins: FadeToSkin gives a model its skin; events_player's outputs switch off and on") {
    World world(map_from(R"(
{ "classname" "prop_dynamic" "targetname" "ghost" "model" "models/character/npc/unique/eugene.mdl" "skin" "0" }
{ "classname" "events_player" "targetname" "crush" "enabled" "0" }
{ "classname" "events_player" "targetname" "watch" }
)"));
    world.start();
    const Entity& ghost = *world.entity(named(world, "ghost"));
    CHECK(ghost.skin() == 0);
    REQUIRE(world.fire_input(ghost.id(), "SetSkinFadeTime", "2", kNoEntity, kNoEntity));
    REQUIRE(world.fire_input(ghost.id(), "FadeToSkin", "1", kNoEntity, kNoEntity));
    CHECK(ghost.skin() == 1);

    // CPlayerEvents fires only while enabled (0x102271d0); EnableOutputs and
    // DisableOutputs set it (0x10227210, 0x10227230).
    const EntityId crush = named(world, "crush"), watch = named(world, "watch");
    CHECK(world.player_events() == std::vector<EntityId>{watch});
    REQUIRE(world.fire_input(crush, "EnableOutputs", "", kNoEntity, kNoEntity));
    CHECK(world.player_events() == std::vector<EntityId>{crush, watch});
    REQUIRE(world.fire_input(watch, "DisableOutputs", "", kNoEntity, kNoEntity));
    CHECK(world.player_events() == std::vector<EntityId>{crush});
}

TEST_CASE("Parents: SetParent has an entity ride another from where it is, ClearParent leaves it where it is") {
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "prop_mover" "targetname" "cage" "origin" "0 0 100" "move_dest" "0 0 -150" "move_speed" "250" }
{ "classname" "info_target" "targetname" "thing" "origin" "10 0 100" }
)"));
    world.start();
    const EntityId cage = named(world, "cage"), thing = named(world, "thing");
    const auto at = [&](EntityId id) {
        const auto moved = world.render_transform(id);
        const formats::Vec3 o = world.entity(id)->origin();
        return moved ? moved->apply(o) : o;
    };
    // Free, it stays where it is as the cage goes down.
    world.queue_input("cage", "MoveToDest", "", 0, kNoEntity, kNoEntity);
    world.advance(0.5);
    CHECK(at(thing)[2] == doctest::Approx(100.0f));
    // Given the cage as its parent on the way (CBaseEntity's SetParent,
    // vampire.dll 0x100ad030): still where it is, then along with it.
    const float from = at(cage)[2];
    REQUIRE(world.fire_input(thing, "SetParent", "cage", kNoEntity, kNoEntity));
    CHECK(world.entity(thing)->parent() == cage);
    CHECK(at(thing)[2] == doctest::Approx(100.0f));
    world.advance(0.6);
    CHECK(at(cage)[2] == doctest::Approx(-150.0f));
    CHECK(at(thing)[2] == doctest::Approx(100.0f + (-150.0f - from)));
    // A name nothing has, or itself, changes nothing.
    REQUIRE(world.fire_input(thing, "SetParent", "nobody", kNoEntity, kNoEntity));
    CHECK(world.entity(thing)->parent() == cage);
    REQUIRE(world.fire_input(cage, "SetParent", "thing", kNoEntity, kNoEntity)); // (It rides the cage already.)
    CHECK(world.entity(cage)->parent() == kNoEntity);
    // Let go (ClearParent, 0x100ad100), it stays there as the cage goes home.
    const formats::Vec3 left = at(thing);
    REQUIRE(world.fire_input(thing, "ClearParent", "", kNoEntity, kNoEntity));
    CHECK(world.entity(thing)->parent() == kNoEntity);
    CHECK(at(thing)[2] == doctest::Approx(left[2]));
    world.queue_input("cage", "MoveToHome", "", 0, kNoEntity, kNoEntity);
    world.advance(1.2);
    CHECK(at(cage)[2] == doctest::Approx(100.0f));
    CHECK(at(thing)[2] == doctest::Approx(left[2]));
}

// The owner's report: the Unofficial Patch's bats, which a few hits on the
// Sheriff bring (an NPC made where the player stands, SetParent !player),
// stayed behind in the air.
TEST_CASE("Parents: what is given the player for a parent goes and turns with them, after a load too") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "100 0 0" }
{ "classname" "info_target" "targetname" "bats" "origin" "110 0 50" }
)");
    World world(bsp);
    world.start();
    Player& player = world.spawn_player();
    player.follow(world, {100, 0, 0}, 0);
    const EntityId bats = named(world, "bats");
    REQUIRE(world.fire_input(bats, "SetParent", "!player", kNoEntity, kNoEntity));
    const auto near = [](const formats::Vec3& a, const formats::Vec3& b) {
        return std::abs(a[0] - b[0]) < 0.01f && std::abs(a[1] - b[1]) < 0.01f && std::abs(a[2] - b[2]) < 0.01f;
    };
    CHECK(near(world.abs_origin(bats), {110, 0, 50})); // From where it is.
    player.follow(world, {300, 40, 8}, 0);
    CHECK(near(world.abs_origin(bats), {310, 40, 58}));
    player.follow(world, {300, 40, 8}, 90);
    CHECK(near(world.abs_origin(bats), {300, 50, 58}));
    CHECK(world.rides_player(bats));
    formats::KvNode saved;
    world.save_state(saved);
    World again(bsp);
    again.start();
    again.spawn_player();
    again.load_state(saved);
    again.player()->follow(again, {300, 40, 8}, 90); // (The view is the program's to put back.)
    CHECK(again.rides_player(named(again, "bats")));
    CHECK(near(again.abs_origin(named(again, "bats")), {300, 50, 58}));
    // Let go, it stays where it is.
    REQUIRE(world.fire_input(bats, "ClearParent", "", kNoEntity, kNoEntity));
    player.follow(world, {0, 0, 0}, 0);
    CHECK(near(world.abs_origin(bats), {300, 50, 58}));
    CHECK_FALSE(world.rides_player(bats));
}

TEST_CASE("Props: FadeOutKill fades a prop_dynamic out and removes it; a save keeps the fade") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "prop_dynamic" "targetname" "phone" "origin" "0 0 0" "model" "models/none.mdl" }
)");
    World world(bsp);
    world.start();
    const EntityId phone = named(world, "phone");
    // CBreakableProp's (vampire.dll 0x1018f890): whole for the delay given,
    // then one to two seconds of fading, then gone.
    REQUIRE(world.fire_input(phone, "FadeOutKill", "1", kNoEntity, kNoEntity));
    world.advance(0.9);
    CHECK(world.entity(phone)->alpha(world.time()) == doctest::Approx(1.0f));
    world.advance(0.6);
    const float fading = world.entity(phone)->alpha(world.time());
    CHECK(fading < 1.0f);
    CHECK(fading > 0.0f);
    CHECK_FALSE(world.entity(phone)->removed());

    formats::KvNode saved;
    saved.is_block = true;
    world.save_state(saved);
    World again(bsp);
    again.start();
    again.load_state(saved);
    CHECK(again.entity(phone)->alpha(again.time()) == doctest::Approx(fading));
    again.advance(1.6);
    CHECK(again.entity(phone)->removed());

    world.advance(1.6);
    CHECK(world.entity(phone)->removed());
}

TEST_CASE("Colours: Color and Alpha are every entity's, kept as its rendercolor and renderamt and listed for the drawing") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "env_sprite" "targetname" "light" "origin" "0 0 0" "model" "sprites/glow.vmt" "rendermode" "3" "renderamt" "150" "rendercolor" "255 28 28" }
{ "classname" "env_sprite" "targetname" "other" "origin" "8 0 0" "model" "sprites/glow.vmt" }
)");
    World world(bsp);
    world.start();
    const EntityId light = named(world, "light");
    CHECK(world.recolored().empty());
    // CBaseEntity's (vampire.dll 0x100ac920, 0x100ac810).
    REQUIRE(world.fire_input(light, "Color", "0 192 0", kNoEntity, kNoEntity));
    CHECK(world.entity(light)->value("rendercolor") == "0 192 0");
    CHECK(world.entity(light)->value("renderamt") == "150");
    REQUIRE(world.fire_input(light, "Alpha", "300", kNoEntity, kNoEntity)); // 0 to 255.
    CHECK(world.entity(light)->value("renderamt") == "255");
    REQUIRE(world.recolored().size() == 1);
    CHECK(world.recolored().front() == light);

    formats::KvNode saved;
    saved.is_block = true;
    world.save_state(saved);
    World again(bsp);
    again.start();
    again.load_state(saved);
    REQUIRE(again.recolored().size() == 1);
    CHECK(again.recolored().front() == light);
    CHECK(again.entity(light)->value("rendercolor") == "0 192 0");
}

TEST_CASE("Ropes: Break lets a rope's start go, and the end of every rope that leads to it; a save keeps it") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "keyframe_rope" "targetname" "rope_a" "NextKey" "rope_b" "origin" "0 0 100" }
{ "classname" "keyframe_rope" "targetname" "rope_b" "NextKey" "rope_c" "origin" "0 0 50" }
{ "classname" "keyframe_rope" "targetname" "rope_c" "origin" "0 0 0" }
{ "classname" "move_rope" "targetname" "other_a" "NextKey" "other_b" "origin" "64 0 100" }
{ "classname" "keyframe_rope" "targetname" "other_b" "origin" "64 0 0" }
{ "classname" "info_target" "targetname" "plain" "origin" "0 0 0" }
)");
    World world(bsp);
    world.start();
    const auto free_of = [](const World& w, std::string_view name) {
        return static_cast<int>(w.entity(named(w, name))->number("_rope_free", 0.0f));
    };
    CHECK(free_of(world, "rope_a") == 0);
    // CRopeKeyframe::Break (vampire.dll 0x1019ee40) on the middle key: its
    // own rope's start (bit 1), and the end of the rope from rope_a (bit 2).
    REQUIRE(world.fire_input(named(world, "rope_b"), "Break", "", kNoEntity, kNoEntity));
    CHECK(free_of(world, "rope_a") == 2);
    CHECK(free_of(world, "rope_b") == 1);
    CHECK(free_of(world, "rope_c") == 0);
    CHECK(free_of(world, "other_a") == 0);
    // On every key of a rope (the tower's "rope_1*"): all of it is let go.
    for (const char* key : {"rope_a", "rope_c"}) {
        REQUIRE(world.fire_input(named(world, key), "Break", "", kNoEntity, kNoEntity));
    }
    CHECK(free_of(world, "rope_a") == 3);
    CHECK(free_of(world, "rope_b") == 3);
    CHECK(free_of(world, "rope_c") == 1); // No rope starts there; nothing reads it.
    CHECK(free_of(world, "other_a") == 0);
    // Not an input of anything else.
    CHECK_FALSE(world.fire_input(named(world, "plain"), "Break", "", kNoEntity, kNoEntity));

    formats::KvNode saved;
    saved.is_block = true;
    world.save_state(saved);
    World again(bsp);
    again.start();
    again.load_state(saved);
    CHECK(free_of(again, "rope_a") == 3);
    CHECK(free_of(again, "other_a") == 0);
}

TEST_CASE("Locks: one whose model has no camera points is seen straight out from its door") {
    // The leaf is built along x and turned to stand along y, a knob on either
    // face of it, one of them turned along the leaf (as sm_hub_1's gallery's).
    formats::BspFile bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "func_door_rotating" "targetname" "door" "model" "*1" "origin" "100 0 0" "angles" "0 90 0" "distance" "90"
  "speed" "100" "wait" "-1" "spawnflags" "272" }
{ "classname" "prop_doorknob" "targetname" "out" "parentname" "door" "origin" "103 44 0" "angles" "0 0 0" "difficulty" "3" }
{ "classname" "prop_doorknob" "targetname" "in" "parentname" "door" "origin" "97 44 0" "angles" "0 90 0" "difficulty" "3" }
{ "classname" "prop_doorknob" "targetname" "loose" "origin" "300 200 40" "angles" "0 270 0" "difficulty" "3" }
)");
    bsp.models.resize(2);
    bsp.models[1].mins = {-1, -2, -50};
    bsp.models[1].maxs = {47, 2, 50};
    World world(bsp);
    world.start();
    Player& player = world.spawn_player();
    const auto seen = [&](std::string_view name) {
        const auto view = world.lock_view(named(world, std::string(name)));
        REQUIRE(view);
        CHECK(view->from[2] == doctest::Approx(view->to[2] + 3));
        return std::array{std::lround(view->to[0]), std::lround(view->to[1]), std::lround(view->from[0] - view->to[0]),
                          std::lround(view->from[1] - view->to[1])};
    };
    // Wherever the player is: against the door, to one side, in a jump.
    for (const formats::Vec3& p : {formats::Vec3{140, 44, 0}, formats::Vec3{116, 80, 0}, formats::Vec3{116, 80, 45}}) {
        player.teleport(world, p);
        CHECK(seen("out") == std::array{103L, 44L, 20L, 0L});
        CHECK(seen("in") == std::array{97L, 44L, -20L, 0L});
        CHECK(seen("loose") == std::array{300L, 200L, 0L, -20L});
    }
    // Open, it is seen from the face it is on still.
    world.queue_input("door", "Open", "", 0, kNoEntity, kNoEntity);
    world.advance(1.2);
    CHECK(seen("out") == std::array{56L, 3L, 0L, 20L});
}

TEST_CASE("Locks: every roll fires OnSkillAttemptCycle, then OnSkillSuccess or OnSkillFail") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    RecordingScriptHost scripts;
    const formats::BspFile bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "prop_doorknob" "targetname" "easy" "origin" "30 0 40" "difficulty" "3"
  "OnSkillAttemptBegin" ",,,0,-1,begin()," "OnSkillAttemptCycle" ",,,0,-1,cycle(),"
  "OnSkillSuccess" ",,,0,-1,success()," "OnSkillFail" ",,,0,-1,fail()," }
{ "classname" "prop_doorknob" "targetname" "hard" "origin" "30 10 40" "difficulty" "10"
  "OnSkillAttemptBegin" ",,,0,-1,begin()," "OnSkillAttemptCycle" ",,,0,-1,cycle(),"
  "OnSkillSuccess" ",,,0,-1,success()," "OnSkillFail" ",,,0,-1,fail()," }
)");
    World world(bsp, &scripts);
    world.set_rules(&rules);
    Character me = Character::from_template(rules, "Player_Brujah", 1);
    me.set("Dexterity", 2);
    me.set("Security", 2);
    world.set_player_character(std::move(me));
    world.start();
    Player& player = world.spawn_player();
    player.character()->items["item_g_lockpick"] = 1;
    const auto fired = [&] {
        world.advance(0.1);
        std::string out;
        for (const auto& c : scripts.calls) {
            out += c.statement + ";";
        }
        scripts.calls.clear();
        return out;
    };
    // Lockpicking 4 against 3 (CBaseVampireSkillEntity's roll, vampire.dll
    // 0x1020b090): the cycle, then the success.
    world.entity(named(world, "easy"))->use(world, player.id());
    CHECK(fired() == "begin();");
    world.advance(4.2);
    CHECK(fired() == "cycle();success();");
    // Against 10: the cycle all the same, then the failure.
    world.entity(named(world, "hard"))->use(world, player.id());
    CHECK(fired() == "begin();");
    world.advance(4.2);
    CHECK(fired() == "cycle();fail();");
}

TEST_CASE("NPCs: oblivion tells the map; the LookAtEntity inputs name what its eyes hold; SetInvestigateMode takes 0 to 6") {
    RecordingScriptHost scripts;
    const formats::BspFile bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "npc_VPedestrian" "targetname" "guard" "origin" "0 0 0"
  "OnIncapacitatedStart" ",,,0,-1,out()," "OnIncapacitatedEnd" ",,,0,-1,back()," }
{ "classname" "info_target" "targetname" "key" "origin" "100 0 40" }
)");
    World world(bsp, &scripts);
    world.start();
    const EntityId guard = named(world, "guard"), key = named(world, "key");
    auto* npc = dynamic_cast<Npc*>(world.entity(guard));
    REQUIRE(npc);
    const auto fired = [&] {
        world.advance(0.1);
        std::string out;
        for (const auto& c : scripts.calls) {
            out += c.statement + ";";
        }
        scripts.calls.clear();
        return out;
    };
    // Taken out by a power or a schedule (TASK_MAKE_OBLIVIOUS, vampire.dll
    // 0x102a72e3), and back (OpenBL's: the original never tells of that).
    npc->make_oblivious(world);
    CHECK(fired() == "out();");
    npc->make_not_oblivious(world);
    CHECK(fired() == "back();");
    // A scripted sequence's own hold tells nothing.
    npc->make_oblivious(world, false);
    npc->make_not_oblivious(world, false);
    CHECK(fired().empty());

    // The eyes told where to look (0x10325940 to 0x10325c10): Eye and
    // Center both the eyes' mode, Origin its own, Default none.
    CHECK(npc->look_at() == kNoEntity);
    REQUIRE(world.fire_input(guard, "LookAtEntityEye", "key", kNoEntity, kNoEntity));
    CHECK(npc->look_at() == key);
    CHECK(npc->look_at_mode() == 1);
    REQUIRE(world.fire_input(guard, "LookAtEntityOrigin", "key", kNoEntity, kNoEntity));
    CHECK(npc->look_at_mode() == 3);
    REQUIRE(world.fire_input(guard, "LookAtEntityCenter", "key", kNoEntity, kNoEntity));
    CHECK(npc->look_at() == key);
    CHECK(npc->look_at_mode() == 1);
    REQUIRE(world.fire_input(guard, "LookAtEntityDefault", "", kNoEntity, kNoEntity));
    CHECK(npc->look_at() == kNoEntity);
    CHECK(npc->look_at_mode() == 0);
    REQUIRE(world.fire_input(guard, "LookAtEntityEye", "!self", kNoEntity, kNoEntity));
    CHECK(npc->look_at() == guard);
    // A name that finds nobody: its own looks again.
    REQUIRE(world.fire_input(guard, "LookAtEntityEye", "nobody", kNoEntity, kNoEntity));
    CHECK(npc->look_at() == kNoEntity);
    CHECK(npc->look_at_mode() == 0);

    // The investigate modes, 0 to 6 (0x102c2ab0, 0x102c2b20).
    REQUIRE(world.fire_input(guard, "SetInvestigateMode", "4", kNoEntity, kNoEntity));
    CHECK(world.entity(guard)->value("investigate_mode") == "4");
    REQUIRE(world.fire_input(guard, "SetInvestigateModeCombat", "6", kNoEntity, kNoEntity));
    CHECK(world.entity(guard)->value("investigate_mode_combat") == "6");
    REQUIRE(world.fire_input(guard, "SetInvestigateModeCombat", "7", kNoEntity, kNoEntity));
    CHECK(world.entity(guard)->value("investigate_mode_combat") == "6");
}

TEST_CASE("Masquerade: a step tells events_world its level and that it changed; the music's modes start and end") {
    RecordingScriptHost scripts;
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "events_world" "targetname" "world"
  "OnMasqueradeLevel1" "count,Add,,0,-1,," "OnMasqueradeLevel1" ",,,0,-1,one(),"
  "OnMasqueradeLevel2" "count,Add,,0,-1,," "OnMasqueradeLevel2" ",,,0,-1,two(),"
  "OnMasqueradeLevel5" ",,,0,-1,five(),"
  "OnMasqueradeLevelChanged" ",,,0,-1,checkMasquerade(),"
  "OnNormalMusicStart" ",,,0,-1,calm()," "OnNormalMusicEnd" ",,,0,-1,calm_over(),"
  "OnCombatMusicStart" ",,,0,-1,fight()," "OnCombatMusicEnd" ",,,0,-1,fight_over()," }
{ "classname" "math_counter" "targetname" "count" }
)"),
                &scripts);
    world.start();
    std::string sent;
    world.set_trace([&](const TraceEntry& t) {
        if (!t.script) {
            sent += std::string(t.input) + " " + std::string(t.parameter) + ";";
        }
    });
    const auto fired = [&] {
        world.advance(0.1);
        std::string out;
        for (const auto& c : scripts.calls) {
            out += c.statement + ";";
        }
        scripts.calls.clear();
        return out;
    };
    // The level's own output, its parameter the level, then the change's
    // (vampire.dll 0x1022dea0).
    world.masquerade_changed(1, true);
    CHECK(fired() == "one();checkMasquerade();");
    CHECK(sent == "Add 1;");
    world.masquerade_changed(2, true);
    CHECK(fired() == "two();checkMasquerade();");
    CHECK(sent == "Add 1;Add 2;");
    CHECK_FALSE(world.take_level_change());
    // A redemption down to none has no level to name.
    world.masquerade_changed(1, false);
    CHECK(fired() == "one();checkMasquerade();");
    world.masquerade_changed(0, false);
    CHECK(fired() == "checkMasquerade();");
    // The fifth violation: the story's state 666 and the map of the end.
    world.masquerade_changed(5, true);
    CHECK(fired() == "__main__.G.Story_State=666;five();checkMasquerade();");
    const auto end = world.take_level_change();
    REQUIRE(end);
    CHECK(end->map == "sp_masquerade_1");
    CHECK(end->landmark == "masq_landmark");

    // The music: the new mode's start, then the old one's end (0x10228e80).
    // (The mood is read at a step's end: its outputs run in the next.)
    world.note_combat();
    world.advance(0.1);
    CHECK(fired() == "fight();calm_over();");
    world.advance(16.0);
    CHECK(fired() == "calm();fight_over();");
}

TEST_CASE("ai_changetarget: Activate gives what it names another target") {
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "ai_changetarget" "targetname" "change" "target" "walker" "m_iszNewTarget" "corner_b" }
{ "classname" "info_target" "targetname" "walker" "target" "corner_a" }
{ "classname" "info_target" "targetname" "walker" "target" "corner_a" }
{ "classname" "info_target" "targetname" "other" "target" "corner_a" }
)"));
    world.start();
    // CAI_ChangeTarget::InputActivate (vampire.dll 0x101c99c0): each entity
    // of that name.
    REQUIRE(world.fire_input(named(world, "change"), "Activate", "", kNoEntity, kNoEntity));
    for (const EntityId id : world.find("walker")) {
        CHECK(world.entity(id)->value("target") == "corner_b");
    }
    CHECK(world.entity(named(world, "other"))->value("target") == "corner_a");
}

TEST_CASE("SetDebris: a dynamic prop becomes debris, or solid to characters again; a save keeps it") {
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "prop_dynamic" "targetname" "urn" "origin" "0 0 0" }
{ "classname" "prop_dynamic" "targetname" "vase" "origin" "64 0 0" }
)");
    World world(bsp);
    world.start();
    const EntityId urn = named(world, "urn"), vase = named(world, "vase");
    CHECK_FALSE(world.physics().debris(urn));
    // CBreakableProp::InputSetDebris (vampire.dll 0x1018f920): a number that
    // is not 0 makes it debris; 0, or no number at all, takes that away.
    REQUIRE(world.fire_input(urn, "SetDebris", "1", kNoEntity, kNoEntity));
    CHECK(world.physics().debris(urn));
    CHECK_FALSE(world.physics().debris(vase));
    formats::KvNode saved;
    saved.is_block = true;
    world.save_state(saved);
    World again(bsp);
    again.start();
    again.load_state(saved);
    CHECK(again.physics().debris(named(again, "urn")));
    CHECK_FALSE(again.physics().debris(named(again, "vase")));
    REQUIRE(world.fire_input(urn, "SetDebris", "", kNoEntity, kNoEntity));
    CHECK_FALSE(world.physics().debris(urn));
}

TEST_CASE("npc_freeze: the NPC the view is on stops where it is, and goes on at the next") {
    World world(map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "npc_VHuman" "targetname" "ahead" "origin" "200 0 0" "model" "models/character/npc/common/thug/thug.mdl" }
{ "classname" "npc_VHuman" "targetname" "aside" "origin" "0 200 0" "model" "models/character/npc/common/thug/thug.mdl" }
{ "classname" "info_target" "targetname" "plain" "origin" "300 0 0" }
)"));
    world.start();
    const EntityId ahead = named(world, "ahead"), aside = named(world, "aside");
    // FindPickerEntity (vampire.dll 0x10172710): what the line of sight
    // meets, else what is nearest to it (within 18 degrees or so).
    CHECK(picker_entity(world, {0, 0, 36}, {1, 0, 0}, kNoEntity) == ahead);
    CHECK(picker_entity(world, {0, 0, 36}, {0, 1, 0}, kNoEntity) == aside);
    // ToggleFreeze (0x1027c1f0): no thinking, its animation's rate 0 (what
    // the Antitribu mod's scripts look for); again: as before.
    REQUIRE(npc_toggle_freeze(world, ahead));
    CHECK(npc_frozen(*world.entity(ahead)));
    CHECK(world.entity(ahead)->think_disabled());
    CHECK(world.entity(ahead)->number("playbackrate", 1.0f) == 0.0f);
    CHECK_FALSE(npc_frozen(*world.entity(aside)));
    CHECK_FALSE(world.entity(aside)->think_disabled());
    REQUIRE(npc_toggle_freeze(world, ahead));
    CHECK_FALSE(npc_frozen(*world.entity(ahead)));
    CHECK_FALSE(world.entity(ahead)->think_disabled());
    CHECK(world.entity(ahead)->number("playbackrate", 0.0f) == 1.0f);
    // Only an NPC's.
    CHECK_FALSE(npc_toggle_freeze(world, named(world, "plain")));
}
