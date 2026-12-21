#include "openbl/formats/bsp.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <map>
#include <string>

using namespace openbl;

namespace {

struct Fired {
    std::map<std::string, int> count;
    void watch(sim::World& world) {
        world.set_trace([this](const sim::TraceEntry& t) {
            if (!t.script) {
                ++count[std::string(t.target) + "." + std::string(t.input)];
            }
        });
    }
    int take(const std::string& key) {
        const int n = count[key];
        count.erase(key);
        return n;
    }
};

sim::EntityId only(const sim::World& world, const char* name) {
    const auto ids = world.find_by_name(name);
    REQUIRE(ids.size() == 1);
    return ids[0];
}

} // namespace

TEST_CASE("logic_visibility_test: the clinic guard sees the player only facing them, within the radius") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_medical_1.bsp"));
    sim::World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    sim::Player& player = world.spawn_player();
    world.advance(0.1);
    Fired fired;
    fired.watch(world);

    const sim::EntityId guard = only(world, "clinic_guard");
    const sim::EntityId test = only(world, "guard_sees_player");
    const formats::Vec3 at = world.entity(guard)->position();
    // A clear spot 150 units from the guard.
    float toward = -1;
    for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f, 45.0f, 135.0f, 225.0f, 315.0f}) {
        const float r = yaw / 57.29578f;
        const formats::Vec3 to{at[0] + 150.0f * std::cos(r), at[1] + 150.0f * std::sin(r), at[2]};
        const sim::Trace clear = world.trace({at[0], at[1], at[2] + 64}, {to[0], to[1], to[2] + 64}, {0, 0, 0},
                                             {0, 0, 0}, sim::contents::Solid, guard);
        if (clear.fraction == 1.0f && player.teleport(world, to)) {
            toward = yaw;
            break;
        }
    }
    REQUIRE(toward >= 0);
    const auto check = [&](float yaw) {
        world.entity(guard)->place(world, world.entity(guard)->position(), yaw);
        world.fire_input(test, "CheckVisibility", {}, sim::kNoEntity, sim::kNoEntity);
        world.advance(0.01);
        return fired.take("guard_warning.Trigger");
    };
    // Both are characters: the guard's view cone counts.
    CHECK(check(toward) == 1);
    CHECK(check(toward + 180) == 0);
    CHECK(check(toward) == 1);
    // Beyond the radius (768, along the axes), facing them still.
    const float r = toward / 57.29578f;
    const formats::Vec3 far{at[0] + 900.0f * std::cos(r), at[1] + 900.0f * std::sin(r), at[2]};
    const sim::Trace open = world.trace({at[0], at[1], at[2] + 64}, {far[0], far[1], far[2] + 64}, {0, 0, 0},
                                        {0, 0, 0}, sim::contents::Solid, guard);
    if (open.fraction == 1.0f && player.teleport(world, far)) {
        CHECK(check(toward) == 0);
    }
}

TEST_CASE("logic_visibility_test: the bodyguard and Ricky's spot, with no view cone to ask") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/ch_glaze_1.bsp"));
    sim::World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    world.spawn_player();
    world.advance(0.1);
    Fired fired;
    fired.watch(world);

    const sim::EntityId guard = only(world, "gangster_bodyguard");
    const sim::EntityId test = only(world, "logic_see_ricky");
    const formats::Vec3 spot = world.entity(only(world, "pt_ricky"))->position(); // -544 873 53
    const auto check = [&](const formats::Vec3& at, float yaw) {
        world.entity(guard)->place(world, at, yaw);
        world.fire_input(test, "CheckVisibility", {}, sim::kNoEntity, sim::kNoEntity);
        world.advance(0.01);
        return fired.take("logic_ricky_timer.Disable"); // Its undelayed output.
    };
    // In the open by the bar stool, back turned or not: a point_target is
    // no character, so only distance and the line count.
    const formats::Vec3 near{spot[0] + 120, spot[1], 0};
    REQUIRE(world.trace({near[0], near[1], 64}, spot, {0, 0, 0}, {0, 0, 0}, sim::contents::Solid, guard).fraction ==
            1.0f);
    CHECK(check(near, 180) == 1);
    CHECK(check(near, 0) == 1);
    // Far off (beyond 768 along the axes): unseen.
    CHECK(check({spot[0] + 600, spot[1] + 400, 0}, 180) == 0);

    // A test naming nobody removes itself at its first check.
    formats::BspEntityPairs pairs{{"classname", "logic_visibility_test"},
                                  {"targetname", "nobody_test"},
                                  {"source_ent", "nobody_here"},
                                  {"target_ent", "!player"},
                                  {"radius", "768"}};
    const sim::EntityId lone = world.create(pairs);
    world.spawn(lone);
    world.fire_input(lone, "CheckVisibility", {}, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.01);
    CHECK((world.entity(lone) == nullptr || world.entity(lone)->removed()));
}
