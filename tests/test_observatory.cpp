// The classes sp_observatory_2's werewolf fight needs from the map's side
// (docs/scripting/werewolf.md): the countdown, the telescope doors' inputs,
// the award for the crush.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/script_host.hpp"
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
