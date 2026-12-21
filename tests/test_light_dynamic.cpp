#include "openbl/formats/bsp.hpp"
#include "openbl/sim/light_dynamic.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

using namespace openbl;

TEST_CASE("light_dynamic: its keys as the original reads them, its inputs, and its place on what carries it") {
    // The keys alone.
    const sim::LightDynamic odd(0, {{"classname", "light_dynamic"},
                                    {"_light", "205 219 233 200"},
                                    {"brightness", "205 219 233 5"},
                                    {"pitch", "-66"},
                                    {"angles", "0 90 0"},
                                    {"spawnflags", "1"}});
    CHECK(odd.colour() == std::array<int, 3>{205, 219, 233});
    CHECK(odd.exponent() == -51); // 205 as a signed byte.
    CHECK(odd.flags() == 1);
    CHECK(odd.on());

    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/ch_dragon_1.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_files(&fs);
    world.start();
    world.advance(0.1);

    // The elevator's four lamps: down (pitch -90), 120 far, a 45-degree spot
    // over an 80 pool.
    const std::vector<sim::EntityId>& lights = world.ids_of<sim::LightDynamic>();
    REQUIRE(lights.size() == 4);
    auto* lamp = static_cast<sim::LightDynamic*>(world.entity(lights[0]));
    CHECK(lamp->colour() == std::array<int, 3>{193, 173, 128});
    CHECK(lamp->exponent() == 100);
    CHECK(lamp->radius() == doctest::Approx(120));
    CHECK(lamp->inner_cone() == doctest::Approx(30));
    CHECK(lamp->outer_cone() == doctest::Approx(45));
    CHECK(lamp->spot_radius() == doctest::Approx(80));
    const auto [at, forward] = lamp->beam(world);
    CHECK(forward[2] == doctest::Approx(-1).epsilon(1e-4));
    const formats::Vec3 o = lamp->origin();
    CHECK(at[0] == doctest::Approx(o[0]));
    CHECK(at[2] == doctest::Approx(o[2]));

    // TurnOff lights nothing (flags 3); TurnOn gives back its spawnflags.
    world.fire_input(lamp->id(), "TurnOff", "", sim::kNoEntity, sim::kNoEntity);
    CHECK_FALSE(lamp->on());
    CHECK(lamp->flags() == 3);
    world.fire_input(lamp->id(), "Toggle", "", sim::kNoEntity, sim::kNoEntity);
    CHECK(lamp->on());
    CHECK(lamp->flags() == 0);

    // Carried by its elevator.
    const auto car = world.find_by_name("dragonelevator");
    REQUIRE(car.size() == 1);
    const formats::Vec3 from = world.entity(car[0])->origin();
    REQUIRE(world.set_origin(car[0], {from[0], from[1], from[2] + 200.0f}));
    CHECK(lamp->beam(world).first[2] == doctest::Approx(o[2] + 200.0f));
}
