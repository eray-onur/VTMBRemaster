// The player in water, on shipped maps: climbing out onto an edge, the sounds
// of going in and out and swimming up, and the splashes (docs/scripting/movement.md#water).

#include "openbl/formats/bsp.hpp"
#include "openbl/game/water_splashes.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

using namespace openbl;
using namespace openbl::sim;

namespace {

// Water at least 100 deep and 96 wide on `map`: its bottom's middle and surface.
struct Pool {
    formats::Vec3 bottom{};
    float surface = 0;
};
std::vector<Pool> pools(const formats::BspFile& bsp, const World& world) {
    std::vector<Pool> out;
    const auto wet = [&](const formats::Vec3& p) {
        return world.trace(p, p, {0, 0, 0}, {0, 0, 0}, contents::Water).start_solid;
    };
    for (const formats::BspLeaf& leaf : bsp.leafs) {
        if (!(leaf.contents & formats::contents::Water) || (leaf.contents & formats::contents::Solid) ||
            leaf.maxs[2] - leaf.mins[2] < 100 || leaf.maxs[0] - leaf.mins[0] < 96 || leaf.maxs[1] - leaf.mins[1] < 96) {
            continue;
        }
        Pool p;
        p.bottom = {(leaf.mins[0] + leaf.maxs[0]) * 0.5f, (leaf.mins[1] + leaf.maxs[1]) * 0.5f,
                    static_cast<float>(leaf.mins[2])};
        if (!wet({p.bottom[0], p.bottom[1], p.bottom[2] + 2.0f})) {
            continue;
        }
        p.surface = p.bottom[2] + 2.0f;
        while (p.surface < p.bottom[2] + 4096.0f && wet({p.bottom[0], p.bottom[1], p.surface + 1.0f})) {
            p.surface += 1.0f;
        }
        if (p.surface - p.bottom[2] >= 90) {
            out.push_back(p);
        }
    }
    return out;
}

// The first of them open for the player's hull from 60 above the surface to
// 150 under it.
std::optional<Pool> open_pool(const formats::BspFile& bsp, const World& world) {
    for (const Pool& p : pools(bsp, world)) {
        const Trace t = world.trace({p.bottom[0], p.bottom[1], p.surface + 60.0f},
                                    {p.bottom[0], p.bottom[1], p.surface - 150.0f}, {-16, -16, 0}, {16, 16, 72},
                                    contents::PlayerSolid);
        if (t.fraction == 1.0f && !t.start_solid) {
            return p;
        }
    }
    return std::nullopt;
}

} // namespace

TEST_CASE("Water: with no key down the player comes up and floats, the head out; looking up swims nobody out of it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/sp_soc_3.bsp"));
    World world(bsp);
    world.start();
    const std::optional<Pool> pool = open_pool(bsp, world);
    REQUIRE(pool);
    Player& player = world.spawn_player();
    const UserCommand idle;
    // From the depths, and let down from over the surface.
    for (const float from : {-150.0f, -30.0f}) {
        CAPTURE(from);
        REQUIRE(player.teleport(world, {pool->bottom[0], pool->bottom[1], pool->surface + from}));
        for (int i = 0; i < 160; ++i) {
            player.move(world, idle, 0.05f);
        }
        const float floating = player.feet()[2];
        CHECK(player.water_level() == 2); // The waist under, the eyes out.
        CHECK(floating + 59.0f > pool->surface - 5.0f);
        CHECK(floating + 59.0f < pool->surface + 5.0f);
        for (int i = 0; i < 100; ++i) {
            player.move(world, idle, 0.05f);
            CHECK(std::abs(player.feet()[2] - floating) < 4.0f);
        }
    }
    // Come up by the jump key and swimming on, they settle to where they
    // float: they do not go along with the waist out of the water.
    UserCommand up;
    up.jump = true;
    for (int i = 0; i < 20; ++i) {
        player.move(world, up, 0.05f);
    }
    UserCommand level;
    level.forward = 1.0f;
    for (int i = 0; i < 60; ++i) {
        level.yaw = static_cast<float>(i) * 20.0f;
        player.move(world, level, 0.05f);
    }
    CHECK(player.feet()[2] < pool->surface - 52.0f);
    CHECK(player.feet()[2] > pool->surface - 80.0f);
    for (int i = 0; i < 60; ++i) {
        player.move(world, idle, 0.05f);
    }
    // Looking up and swimming on, round and round, the player stays in the
    // water; looking down, they dive.
    const float floating = player.feet()[2];
    UserCommand on;
    on.forward = 1.0f;
    on.pitch = -60.0f;
    for (int i = 0; i < 40; ++i) {
        on.yaw = static_cast<float>(i) * 30.0f;
        player.move(world, on, 0.05f);
        CHECK(player.water_level() >= 2);
        CHECK(player.feet()[2] < pool->surface - 35.0f); // The waist never leaves it.
    }
    on.pitch = 80.0f;
    for (int i = 0; i < 10; ++i) {
        player.move(world, on, 0.05f);
    }
    CHECK(player.feet()[2] < floating - 15.0f);
    CHECK(player.water_level() == 3);
}

TEST_CASE("Water: swimming against a shore climbs out onto it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    int climbed = 0, tried = 0;
    float highest = 0;
    for (const char* map : {"hw_warrens_1", "sp_soc_3"}) {
        const auto data = fs.read(std::string("maps/") + map + ".bsp");
        if (!data) {
            continue;
        }
        const formats::BspFile bsp = formats::parse_bsp(*data);
        World world(bsp);
        world.start();
        Player& player = world.spawn_player();
        int here = 0;
        for (const Pool& pool : pools(bsp, world)) {
            if (++here > 12) {
                break;
            }
            for (int way = 0; way < 8; ++way) {
                if (!player.teleport(world, {pool.bottom[0], pool.bottom[1], pool.surface - 59.0f})) {
                    break;
                }
                ++tried;
                UserCommand cmd;
                cmd.forward = 1;
                cmd.yaw = static_cast<float>(way) * 45.0f;
                for (int i = 0; i < 200; ++i) {
                    player.move(world, cmd, 0.03f);
                    if (player.on_ground() && player.water_level() == 0) {
                        // On a ledge higher than a step, not a beach walked up.
                        const float up = player.feet()[2] - pool.surface;
                        if (up > 18.5f && up < 60.0f) {
                            highest = std::max(highest, up);
                            ++climbed;
                        }
                        break;
                    }
                }
            }
        }
    }
    MESSAGE(climbed << " of " << tried << ", the highest " << highest);
    // sp_soc_3's two ledges, 32 and 40 over its water.
    CHECK(climbed >= 2);
    CHECK(highest == doctest::Approx(40.0f).epsilon(0.02));
}

TEST_CASE("Water integration: the brushes of the shadow tool texture are no water") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto data = fs.read("maps/hw_chinese_1.bsp");
    REQUIRE(data);
    const formats::BspFile bsp = formats::parse_bsp(*data);
    World world(bsp);
    world.start();
    // The brush along the edge of the fallen gallery, [-448, 128, 128] to
    // [-352, 640, 136].
    const formats::Vec3 in{-400.0f, 400.0f, 132.0f};
    CHECK_FALSE(world.trace(in, in, {0, 0, 0}, {0, 0, 0}, contents::Water, kNoEntity).start_solid);
}

TEST_CASE("Water: a sound going in and coming out, and each second of swimming up") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/sp_soc_3.bsp"));
    World world(bsp);
    world.start();
    const std::optional<Pool> found = open_pool(bsp, world);
    REQUIRE(found);
    const Pool& pool = *found;
    Player& player = world.spawn_player();
    const auto splashes = [&] {
        return std::count_if(world.sounds().begin(), world.sounds().end(), [&](const auto& kv) {
            const Sound& s = kv.second;
            return s.source == player.id() && s.path.starts_with("surfaces/wade/step");
        });
    };
    UserCommand cmd;
    REQUIRE(player.teleport(world, {pool.bottom[0], pool.bottom[1], pool.surface + 30.0f}));
    player.move(world, cmd, 0.02f);
    CHECK(player.water_level() == 0);
    CHECK(splashes() == 0);
    for (int i = 0; i < 60 && player.water_level() == 0; ++i) {
        player.move(world, cmd, 0.02f);
    }
    CHECK(player.water_level() > 0);
    CHECK(splashes() == 1);
    // The jump key held from the depths: one as it starts, and one a second.
    REQUIRE(player.teleport(world, {pool.bottom[0], pool.bottom[1], pool.surface - 150.0f}));
    player.move(world, cmd, 0.02f);
    REQUIRE(player.water_level() == 3);
    const auto before = splashes();
    cmd.jump = true;
    int held = 0;
    for (int i = 0; i < 125 && player.water_level() == 3; ++i, ++held) {
        player.move(world, cmd, 0.02f);
    }
    CHECK(held > 10);
    CHECK(splashes() - before == 1 + (held - 1) / 50);
}

TEST_CASE("Water: where two pushes overlap both act: hw_warrens_1's drain") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/hw_warrens_1.bsp"));
    World world(bsp);
    world.start();
    Player& player = world.spawn_player();
    // Drain_SuckDown (400 down) is the map's 253rd entity, Drain_PushBack
    // (400 towards -x) its 255th; they meet at x 5236.
    for (const char* name : {"Drain_PushBack", "Drain_SuckDown"}) {
        const auto found = world.find_by_name(name);
        REQUIRE(found.size() == 1);
        world.fire_input(found.front(), "ScriptUnhide", "", kNoEntity, kNoEntity);
    }
    REQUIRE(player.teleport(world, {5300.0f, 1400.0f, -450.0f}));
    player.move(world, {}, 0.02f);
    player.move(world, {}, 0.02f);
    CHECK(player.velocity()[0] == doctest::Approx(-400.0f)); // The one alone.
    REQUIRE(player.teleport(world, {5240.0f, 1400.0f, -450.0f}));
    player.move(world, {}, 0.02f);
    player.move(world, {}, 0.02f);
    CHECK(player.velocity()[2] == doctest::Approx(-400.0f)); // Both.
    CHECK(player.velocity()[0] == doctest::Approx(-400.0f));
}

TEST_CASE("Water: hw_warrens_1's open drain takes whoever comes in from the side down its shaft") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/hw_warrens_1.bsp"));
    World world(bsp);
    world.start();
    Player& player = world.spawn_player();
    for (const sim::EntityId id : world.find_by_name("Drain_Event_Relay")) {
        world.fire_input(id, "Trigger", "", kNoEntity, kNoEntity);
    }
    for (int i = 0; i < 360; ++i) { // The water sinks, the hatch opens.
        world.advance(1.0 / 30);
        player.move(world, {}, 1.0f / 30);
    }
    // The rim is at z -593; they stood on its edge at x 5242.
    for (const float x : {5232.0f, 5300.0f, 5450.0f}) {
        for (const float y : {1360.0f, 1400.0f, 1440.0f}) {
            CAPTURE(x);
            CAPTURE(y);
            REQUIRE(player.teleport(world, {x, y, -480.0f}));
            float deepest = -480.0f;
            for (int i = 0; i < 90 && deepest > -900.0f; ++i) {
                world.advance(1.0 / 30);
                player.move(world, {}, 1.0f / 30);
                deepest = std::min(deepest, player.feet()[2]);
            }
            CHECK(deepest < -700.0f);
        }
    }
}

TEST_CASE("Water: a ring of splashes falling in, small ones wading, none under water or standing") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/hw_warrens_5.bsp"));
    World world(bsp);
    world.start();
    const std::vector<Pool> found = pools(bsp, world);
    REQUIRE(!found.empty());
    const Pool& pool = found.front();
    game::WaterSplashes splashes;
    std::mt19937 rng(1);
    std::vector<game::WaterSplashes::Effect> out;
    const auto at = [&](float feet) { return formats::Vec3{pool.bottom[0], pool.bottom[1], pool.surface + feet}; };
    const auto count = [&](const char* name) {
        return std::count_if(out.begin(), out.end(), [&](const auto& e) { return e.name == name; });
    };
    // Falling in: a ring of them and one in its middle, at the surface.
    splashes.update(world, 1, at(10), {0, 0, -400}, 0, 0.02f, rng, out);
    CHECK(out.empty());
    splashes.update(world, 1, at(-8), {0, 0, -400}, 1, 0.02f, rng, out);
    REQUIRE(count("watersplash_emitter") == 7);
    for (const auto& e : out) {
        CHECK(std::abs(e.at[2] - pool.surface) < 2.0f);
        CHECK(std::hypot(e.at[0] - pool.bottom[0], e.at[1] - pool.bottom[1]) < 25.0f);
    }
    // Stepping in makes none.
    out.clear();
    splashes.update(world, 2, at(10), {0, 0, -50}, 0, 0.02f, rng, out);
    splashes.update(world, 2, at(-8), {0, 0, -50}, 1, 0.02f, rng, out);
    CHECK(out.empty());
    // Wading at 200 a second: one each 0.0344 s passed, behind the feet and
    // up to 8 over the surface.
    for (int i = 0; i < 100; ++i) {
        splashes.update(world, 2, at(-20), {200, 0, 0}, 1, 0.01f, rng, out);
    }
    CHECK(count("watersplash_emitter") == 25);
    for (const auto& e : out) {
        CHECK(e.at[0] == doctest::Approx(pool.bottom[0] - 7.0f));
        CHECK(e.at[2] > pool.surface - 2.0f);
        CHECK(e.at[2] < pool.surface + 10.0f);
    }
    // Slowly, and under water: none.
    out.clear();
    for (int i = 0; i < 100; ++i) {
        splashes.update(world, 2, at(-20), {40, 0, 0}, 1, 0.01f, rng, out);
        splashes.update(world, 3, at(-90), {200, 0, 0}, 3, 0.01f, rng, out);
    }
    CHECK(out.empty());
}
