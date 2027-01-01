#include "openbl/game/session.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/phy.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/breakable_surf.hpp"
#include "openbl/sim/env_particle.hpp"
#include "openbl/sim/filters.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/physics.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace openbl;
using namespace openbl::sim;

namespace {

float length_of(const std::array<float, 3>& v) {
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// The lowest of a body's corners, in the world.
float lowest(const PhysicsProps::Body& b) {
    float low = 1e9f;
    for (std::size_t i = 0; i < b.points.size(); ++i) {
        low = std::min(low, PhysicsProps::corner(b, i)[2]);
    }
    return low;
}

struct Tutorial {
    vfs::GameFileSystem fs;
    formats::BspFile bsp;
    std::unique_ptr<World> world;
    std::vector<EntityId> props;

    explicit Tutorial(const std::filesystem::path& dir) : fs(dir) {
        bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
        world = std::make_unique<World>(bsp);
        world->load_prop_collision(fs);
        world->set_files(&fs);
        world->start();
        for (const EntityId id : world->find_by_class("prop_physics")) {
            props.push_back(id);
        }
    }
    EntityId barrel(std::string_view model) const {
        for (const EntityId id : props) {
            if (world->entity(id)->value("model").ends_with(model)) {
                return id;
            }
        }
        return kNoEntity;
    }
};

} // namespace

TEST_CASE("Physics: a prop's shape from its .phy") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto shape = PhysicsShape::load(fs, "models/scenery/trash/barrels/barrela.mdl");
    REQUIRE(shape);
    // Its rim's 59 corners besides: lying down, it does not sink in between.
    CHECK(shape->points.size() > PhysicsShape::kMaxPoints);
    CHECK(shape->points.size() <= PhysicsShape::kMaxCorners);
    CHECK(shape->mass > 1.0f);
    // An upright barrel: taller than it is wide, its mass centre inside.
    CHECK(shape->extent[2] > shape->extent[0]);
    for (std::size_t k = 0; k < 3; ++k) {
        float lo = 1e9f, hi = -1e9f;
        for (const auto& p : shape->points) {
            lo = std::min(lo, p[k]);
            hi = std::max(hi, p[k]);
        }
        CHECK(shape->mass_center[k] > lo);
        CHECK(shape->mass_center[k] < hi);
    }
    CHECK_FALSE(PhysicsShape::load(fs, "models/does/not/exist.mdl"));
}

TEST_CASE("Physics integration: sp_tutorial_1's props rest, fall, tumble back and sleep") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Tutorial t(*dir);
    World& world = *t.world;
    PhysicsProps& physics = world.physics();
    REQUIRE(t.props.size() == 19);
    std::size_t bodies = 0;
    for (const EntityId id : t.props) {
        bodies += physics.has(id);
    }
    CHECK(bodies == 19);

    // As the map places them they lie at rest: asleep, or soon so, and
    // hardly moved.
    std::vector<formats::Vec3> placed;
    for (const EntityId id : t.props) {
        placed.push_back(world.entity(id)->position());
    }
    world.advance(3.0);
    CHECK(physics.awake(world) == 0);
    for (std::size_t i = 0; i < t.props.size(); ++i) {
        CHECK(distance(world.entity(t.props[i])->position(), placed[i]) < 2.0f);
    }

    // A barrel thrown up comes down where it was and lies there, asleep;
    // on its side or upright, its lowest corner on the floor.
    const EntityId barrel = t.barrel("barrela.mdl");
    REQUIRE(barrel != kNoEntity);
    const PhysicsProps::Body& b = *physics.body(barrel);
    const float floor = lowest(b);
    const formats::Vec3 start = b.x;
    physics.push(barrel, {b.x[0], b.x[1], b.x[2] + 10.0f}, {0, b.mass * 40.0f, b.mass * 300.0f});
    CHECK(physics.awake(world) == 1);
    world.advance(0.25);
    CHECK(b.x[2] > start[2] + 20.0f); // Up in the air.
    CHECK(world.entity(barrel)->motion().has_value());
    world.advance(6.0);
    CHECK(b.asleep);
    CHECK(lowest(b) == doctest::Approx(floor).epsilon(0.02));
    CHECK(distance(b.x, start) < 120.0f);
    // The other barrels it may have struck sleep again too.
    CHECK(physics.awake(world) == 0);

    // Its motion disabled, a push does nothing; enabled again, it moves.
    world.fire_input(barrel, "DisableMotion", "", kNoEntity, kNoEntity);
    const formats::Vec3 held = b.x;
    physics.push(barrel, b.x, {b.mass * 200.0f, 0, 0});
    world.advance(0.5);
    CHECK(distance(b.x, held) < 0.01f);
    world.fire_input(barrel, "EnableMotion", "", kNoEntity, kNoEntity);
    physics.push(barrel, b.x, {b.mass * 200.0f, 0, 0});
    world.advance(0.2);
    CHECK(distance(b.x, held) > 5.0f);
    world.advance(5.0);
    CHECK(b.asleep);

    // Saved and loaded into a fresh world: where it lay, asleep.
    formats::KvNode saved;
    world.save_state(saved);
    Tutorial again(*dir);
    again.world->load_state(saved);
    const PhysicsProps::Body& b2 = *again.world->physics().body(barrel);
    CHECK(distance(b2.x, b.x) < 0.01f);
    CHECK(distance(again.world->entity(barrel)->position(), world.entity(barrel)->position()) < 0.01f);
    CHECK(b2.asleep);
    again.world->advance(1.0);
    CHECK(distance(b2.x, b.x) < 0.01f);
}

TEST_CASE("Physics integration: a body is drawn between its ticks, moving on every frame (OpenBL's)") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Tutorial t(*dir);
    World& world = *t.world;
    PhysicsProps& physics = world.physics();
    const auto same = [](const std::optional<Transform>& a, const std::optional<Transform>& b) {
        return a.has_value() == b.has_value() && (!a || (a->rotation == b->rotation && a->translation == b->translation));
    };
    world.advance(3.0);
    const EntityId barrel = t.barrel("barrela.mdl");
    REQUIRE(barrel != kNoEntity);
    const PhysicsProps::Body& b = *physics.body(barrel);
    // At rest: drawn where it is.
    CHECK_FALSE(physics.drawn_between());
    CHECK(same(world.drawn_transform(barrel), world.render_transform(barrel)));

    // Thrown up and watched at 144 frames a second: the ticks (60 a second)
    // fall on some frames and not others, but what is drawn rises on every
    // frame, never ahead of where the body is.
    physics.push(barrel, b.x, {0, 0, b.mass * 300.0f});
    const formats::Vec3 centre = b.map_pose.apply(b.com); // The mass centre where the map has it.
    float last = 0;
    int still = 0;
    for (int frame = 0; frame < 36; ++frame) { // A quarter of a second, rising all the while.
        const float was = b.x[2];
        world.advance(1.0 / 144.0);
        still += b.x[2] == was;
        const std::optional<Transform> drawn = world.drawn_transform(barrel);
        REQUIRE(drawn);
        const float z = drawn->apply(centre)[2];
        if (frame > 2) {
            CHECK(physics.drawn_between());
            CHECK(z > last);
        }
        CHECK(z <= b.x[2] + 0.01f);
        CHECK(z > b.x[2] - 300.0f / 60.0f - 0.01f); // A tick behind at most.
        last = z;
    }
    CHECK(still > 0);
    // The game's own pose is where the ticks left it.
    CHECK(same(world.entity(barrel)->motion(), b.tick_to));

    // Moved by something else since its tick (a teleport): drawn where it is.
    world.entity(barrel)->place(world, {b.x[0] + 64.0f, b.x[1], b.x[2]}, world.entity(barrel)->yaw());
    CHECK(same(world.drawn_transform(barrel), world.render_transform(barrel)));
    physics.sync(world, barrel);
    world.advance(6.0);
    CHECK(b.asleep);
    CHECK_FALSE(physics.drawn_between());
    CHECK(same(world.drawn_transform(barrel), world.render_transform(barrel)));
}

TEST_CASE("Physics integration: a prop starting asleep stays so until woken") {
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
    PhysicsProps& physics = world.physics();
    // The junked cars: asleep (spawnflags 11: 1), their spawnflag 8
    // freezing nothing in Bloodlines (docs/scripting/physics.md).
    const EntityId car = world.find_by_name("first_car").at(0);
    REQUIRE(physics.body(car));
    CHECK(physics.body(car)->asleep);
    CHECK_FALSE(physics.body(car)->frozen);
    // The barrels: asleep (1), woken by Wake.
    const EntityId barrel = world.find_by_name("barrel").at(0);
    REQUIRE(physics.body(barrel));
    CHECK(physics.body(barrel)->asleep);
    world.fire_input(barrel, "Wake", "", kNoEntity, kNoEntity);
    CHECK_FALSE(physics.body(barrel)->asleep);
    world.advance(3.0);
    CHECK(physics.body(barrel)->asleep); // Resting where it stood.
}

TEST_CASE("Physics integration: every map's props come to rest as the map starts") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    std::size_t maps = 0, bodies = 0, moved = 0;
    for (const std::string& path : fs.list_files()) {
        if (!path.starts_with("maps/") || !path.ends_with(".bsp")) {
            continue;
        }
        const auto data = fs.read(path);
        formats::BspFile bsp;
        try {
            bsp = formats::parse_bsp(*data);
        } catch (const std::exception&) {
            continue;
        }
        World world(bsp);
        world.load_prop_collision(fs);
        world.set_files(&fs);
        world.start();
        // (Not the pushes some maps keep up: la_dane_1's timers sway its
        // cargo and hooks with env_physexplosions, sp_soc's bang the shutters
        // in the wind with env_physimpacts, every few seconds.)
        // (Nor sp_soc_3's thrusters, which sway its cages for good.)
        for (const char* cls : {"env_physimpact", "env_physexplosion", "phys_thruster"}) {
            for (const EntityId id : world.find_by_class(cls)) {
                world.remove(id);
            }
        }
        std::vector<std::pair<EntityId, formats::Vec3>> placed;
        for (const char* cls : {"prop_physics", "func_physbox"}) {
            for (const EntityId id : world.find_by_class(cls)) {
                if (world.physics().has(id)) {
                    placed.emplace_back(id, world.entity(id)->position());
                }
            }
        }
        if (placed.empty()) {
            continue;
        }
        ++maps;
        bodies += placed.size();
        // (la_hospital_1 places two morgue trays through one another, which slide
        // down their rack for ten seconds.)
        world.advance(6.0); // (One call steps ten at most.)
        world.advance(6.0);
        CHECK_MESSAGE(world.physics().awake(world) == 0, path);
        for (const auto& [id, at] : placed) {
            // Props the maps leave in the air fall, as the original wakes
            // them too; none goes through a floor or off across the map.
            const float d = distance(world.entity(id)->position(), at);
            moved += d > 4.0f;
            CHECK_MESSAGE(d < 400.0f, path << ": " << world.entity(id)->value("model") << " moved " << d);
            const auto* b = world.physics().body(id);
            const formats::Vec3 c = b->x;
            const Trace inside = world.trace(c, c, {0, 0, 0}, {0, 0, 0}, contents::Solid | contents::SkipProps, id);
            // (Some begin inside walls: Bradbury's breakable wall pieces, the
            // morgue's trays in their drawers.)
            CHECK_MESSAGE((d < 4.0f || b->began_buried || !inside.start_solid), path << ": " << world.entity(id)->value("model") << " ends inside something");
        }
    }
    MESSAGE(bodies << " bodies in " << maps << " maps, " << moved << " moved more than 4 units as they settled");
    CHECK(maps >= 60);
    CHECK(moved * 5 < bodies); // Most lie as the maps place them.
}

TEST_CASE("Physics hand: rules.txt's Physics_Hand as vampire.dll reads it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const PhysicsHandRules& hand = rules.hand;
    CHECK(hand.min_distance == 0);
    CHECK(hand.initial_distance == 64);
    CHECK(hand.hold_distance == 12);
    CHECK(hand.damping == 500);
    CHECK(hand.row(1).mass == 18);
    CHECK(hand.row(2).mass == 45); // "45.36", read as a whole number.
    CHECK(hand.row(5).mass == 294);
    CHECK(hand.row(7).mass == 408);
    CHECK(hand.row(1).vel == 1000);
    CHECK(hand.row(1).force == doctest::Approx(17640.0f));
    CHECK(hand.row(3).encumbrance == 70.0f);
    CHECK(hand.row(0).mass == 18);   // Clamped to Strength 1...
    CHECK(hand.row(10).mass == 680); // ...and 10, the file's last.
    CHECK(hand.row(11).mass == 680);
    // The weights in pounds where the acts begin.
    CHECK(rules.table("Physics_Throw_Criminal_Value", 1) == doctest::Approx(10.0f));
    CHECK(rules.table("Physics_Lift_Supernatural_Value", 1) == doctest::Approx(300.0f));
}

TEST_CASE("Physics hand integration: taking a trash bin, holding it up, letting go, throwing it, pushing it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    Player& player = world.spawn_player();
    PhysicsProps& physics = world.physics();
    world.advance(3.0); // Everything settled.
    // The trash bin in the street by the start (3 kg), and a crate (100 kg).
    EntityId barrel = kNoEntity, crate = kNoEntity;
    for (const EntityId id : world.find_by_class("prop_physics")) {
        const std::string_view model = world.entity(id)->value("model");
        barrel = barrel == kNoEntity && model.ends_with("trashgarage.mdl") ? id : barrel;
        crate = model.ends_with("break_crate.mdl") ? id : crate;
    }
    REQUIRE(barrel != kNoEntity);
    REQUIRE(crate != kNoEntity);
    const PhysicsProps::Body& b = *physics.body(barrel);
    CHECK(player.character()->current("Strength") == 1); // The template's (the wizard raises it).

    // Standing 40 units off it on its floor, looking at it.
    const formats::Vec3 at = b.x;
    const float floor_z = lowest(b);
    const auto stand_by = [&](const formats::Vec3& c) {
        for (const float r : {40.0f, 50.0f}) {
            for (int k = 0; k < 16; ++k) {
                const float a = static_cast<float>(k) * 0.392699f;
                const formats::Vec3 to{c[0] + r * std::cos(a), c[1] + r * std::sin(a), floor_z + 1.0f};
                // Room to stand, on the barrel's floor, and a clear walk
                // most of the way to it.
                const formats::Vec3 up{to[0], to[1], to[2] + 18.0f};
                const formats::Vec3 near{up[0] + (c[0] - up[0]) * 0.3f, up[1] + (c[1] - up[1]) * 0.3f, up[2]};
                if (!world.trace(to, to, player.mins(), player.maxs(), contents::PlayerSolid, player.id()).start_solid &&
                    world.trace(up, near, player.mins(), player.maxs(), contents::PlayerSolid, player.id()).fraction >= 1.0f &&
                    player.teleport(world, to) && std::abs(player.feet()[2] - floor_z - 1.0f) < 4.0f) {
                    return true;
                }
            }
        }
        return false;
    };
    REQUIRE(stand_by(at));
    UserCommand look;
    const auto aim = [&](const formats::Vec3& p) {
        const formats::Vec3 eye = player.eye();
        const float dx = p[0] - eye[0], dy = p[1] - eye[1], dz = p[2] - eye[2];
        look.yaw = std::atan2(dy, dx) * 57.29578f;
        look.pitch = -std::atan2(dz, std::hypot(dx, dy)) * 57.29578f;
    };
    aim(at);
    const auto run = [&](float seconds) {
        for (float t = 0; t < seconds; t += 1.0f / 60.0f) {
            player.move(world, look, 1.0f / 60.0f);
            world.advance(1.0 / 60.0);
        }
    };
    run(0.1f);
    CHECK(physics.why_not_grab(world, barrel, player.eye()) == "");
    CHECK(physics.why_not_grab(world, crate, player.eye()) != ""); // 100 kg, far away and heavy.
    REQUIRE(physics.grab(world, barrel, at));
    REQUIRE(physics.carried());
    CHECK(physics.carried()->encumbrance == 1.0f); // 3 kg over Strength 1's 50.
    CHECK(physics.carried()->throw_level == 0);    // 6.6 lb: under the throw table's 10.
    CHECK(physics.carried()->lift_level == 0);     // Under 300 lb: lifting it is nothing.
    // Looking up, the bin follows to where the eyes look.
    look.pitch = -10;
    run(1.0f);
    REQUIRE(physics.carried());
    const formats::Vec3 eye = player.eye();
    const formats::Vec3 dir_v = player.view_direction();
    const float d = physics.carried()->distance;
    const formats::Vec3 want{eye[0] + dir_v[0] * d, eye[1] + dir_v[1] * d, eye[2] + dir_v[2] * d};
    // Its grip within a couple of units of the point.
    CHECK(distance(PhysicsProps::point(b, physics.carried()->grip), want) < 3.0f);
    CHECK_FALSE(b.asleep);

    // Thrown: along the view at 18 x 40, all a thing under 10 kg gets
    // (Strength 1's 17,640 x 0.01 / 3 is more), plus the player's speed.
    const formats::Vec3 forward = player.view_direction();
    physics.throw_carried(world);
    CHECK_FALSE(physics.carried());
    const float speed = 18.0f * 40.0f;
    for (std::size_t k = 0; k < 3; ++k) {
        CHECK(b.v[k] == doctest::Approx(forward[k] * speed + player.velocity()[k]).epsilon(0.01));
    }
    CHECK(world.acts().criminal == 0); // Too light to count.
    run(10.0f);
    CHECK(b.asleep); // Down again (a round bin tumbles and rolls a while).

    // Walked into, the other bin is shoved along the way the player goes.
    EntityId other_bin = kNoEntity;
    for (const EntityId id : world.find_by_class("prop_physics")) {
        if (id != barrel && world.entity(id)->value("model").ends_with("trashgarage.mdl")) {
            other_bin = id;
            break;
        }
    }
    REQUIRE(other_bin != kNoEntity);
    const PhysicsProps::Body& bin = *physics.body(other_bin);
    // Taken and walked away from: let go beyond the reach and the hold.
    REQUIRE(stand_by(bin.x));
    aim(bin.x);
    run(0.1f);
    REQUIRE(physics.grab(world, other_bin, bin.x));
    const formats::Vec3 stood = player.feet();
    REQUIRE(player.teleport(world, {stood[0] + (stood[0] - bin.x[0]) * 6.0f, stood[1] + (stood[1] - bin.x[1]) * 6.0f, stood[2] + 1.0f}));
    run(0.1f);
    CHECK_FALSE(physics.carried());
    REQUIRE(player.teleport(world, stood));
    run(3.0f);
    REQUIRE(stand_by(bin.x));
    aim(bin.x);
    look.pitch = 0;
    run(0.1f);
    const formats::Vec3 before = bin.x;
    const float yaw = look.yaw / 57.29578f;
    look.forward = 1;
    run(0.6f);
    look.forward = 0;
    const float along = (bin.x[0] - before[0]) * std::cos(yaw) + (bin.x[1] - before[1]) * std::sin(yaw);
    MESSAGE("pushed " << along << " units");
    CHECK(along > 3.0f);
}

// A point `far` from body `id`'s middle, level with it, from which a line
// to the middle meets the body first (nothing else in the way).
static std::optional<formats::Vec3> clear_side(const World& world, EntityId id, float far) {
    const formats::Vec3 c = world.physics().body(id)->x;
    for (int k = 0; k < 16; ++k) {
        const float a = static_cast<float>(k) * 0.392699f;
        const formats::Vec3 from{c[0] + far * std::cos(a), c[1] + far * std::sin(a), c[2]};
        const Trace t = world.trace(from, c, {0, 0, 0}, {0, 0, 0}, contents::Solid | contents::Debris);
        if (!t.start_solid && t.fraction < 1.0f && t.entity == static_cast<std::int32_t>(id)) {
            return from;
        }
    }
    return std::nullopt;
}

TEST_CASE("Physics: damage names as the original reads them") {
    formats::VdataFields fields;
    fields.emplace_back("Dmg", "2 Aggravated Close_Combat_Brawl DMG_SUPERCLAWBITE");
    MeleeWeapon w = MeleeWeapon::from_activation(fields);
    CHECK(w.damage.dice == 2);
    CHECK(w.damage.bits == damage_bits::SuperClawBite);
    fields.clear();
    fields.emplace_back("Dmg", "1 Lethal Close_Combat_Melee DMG_CLUB DMG_SLASH");
    CHECK(MeleeWeapon::from_activation(fields).damage.bits == (damage_bits::Club | damage_bits::Slash));
    fields.clear();
    fields.emplace_back("Dmg", "2 Lethal Ranged_Combat DMG_BUCKSHOT");
    CHECK(MeleeWeapon::from_activation(fields).damage.bits == damage_bits::Buckshot);
    fields.clear();
    fields.emplace_back("Dmg", "2 Bashing Close_Combat_Brawl DMG_FIST");
    CHECK(MeleeWeapon::from_activation(fields).damage.bits == 0);
    // A stat before the number (CVDmg_t::Parse).
    fields.clear();
    fields.emplace_back("Dmg", "Strength 2 Lethal Close_Combat_Melee DMG_FAITH");
    w = MeleeWeapon::from_activation(fields);
    CHECK(w.dice_stat == "Strength");
    CHECK(w.damage.dice == 2);
    CHECK(w.damage.kind == DamageKind::Lethal);
    CHECK(w.feat == "Close_Combat_Melee");
    CHECK(w.damage.bits == damage_bits::Faith);
}

TEST_CASE("Physics integration: a shot's TraceAttack pushes a prop by its lethality x 10 along the shot") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Tutorial t(*dir);
    World& world = *t.world;
    world.advance(3.0);
    const EntityId bottle = t.barrel("bottle.mdl");
    REQUIRE(bottle != kNoEntity);
    const PhysicsProps::Body& b = *world.physics().body(bottle);
    const auto side = clear_side(world, bottle, 30.0f);
    REQUIRE(side);
    const formats::Vec3 at = b.x;
    // No damage (so no VPhysicsTakeDamage push) and no TraceAttack push:
    // it stays.
    world.damage(bottle, {0.0f, damage_bits::Bullet, *side, kNoEntity, std::array<formats::Vec3, 2>{*side, at}});
    CHECK(std::hypot(b.v[0], b.v[1], b.v[2]) < 1e-3f);
    // A lethality of 5 struck at its mass centre: an impulse of 50 along the
    // line (CBaseEntity::TraceAttack, 0x100a7ed3).
    world.damage(bottle, {0.0f, damage_bits::Bullet, *side, kNoEntity, std::array<formats::Vec3, 2>{*side, at}, 5.0f});
    const formats::Vec3 d{at[0] - (*side)[0], at[1] - (*side)[1], at[2] - (*side)[2]};
    const float len = std::hypot(d[0], d[1], d[2]);
    for (int k = 0; k < 3; ++k) {
        CHECK(b.v[k] == doctest::Approx(50.0f / b.mass * d[k] / len).epsilon(0.01));
    }
}

TEST_CASE("Physics integration: blows push props, break the crates and spill their gibs") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Tutorial t(*dir);
    World& world = *t.world;
    PhysicsProps& physics = world.physics();
    world.advance(3.0);
    std::vector<std::pair<EntityId, std::string>> fired;
    world.set_trace([&](const TraceEntry& e) {
        if (!e.script) {
            fired.emplace_back(e.caller, std::string(e.input));
        }
    });

    // The crate that hides breakable_cover_7 when it breaks (health 10).
    EntityId crate = kNoEntity;
    for (const EntityId id : t.props) {
        const Entity& e = *world.entity(id);
        if (e.value("model").ends_with("break_crate.mdl") && e.output_connections("OnBreak") > 0 &&
            crate == kNoEntity) {
            crate = id;
        }
    }
    REQUIRE(crate != kNoEntity);
    const PhysicsProps::Body& b = *physics.body(crate);
    const float mass = b.mass;
    // A blow of 3 from 60 units off level with it: pushed away at 300 / mass
    // (damage x 100), the push against the face the line met.
    const auto side = clear_side(world, crate, 60.0f);
    REQUIRE(side);
    const formats::Vec3 from = *side;
    REQUIRE(world.damage(crate, {3.0f, damage_bits::Club, from, kNoEntity}));
    const float away = (b.v[0] * (b.x[0] - from[0]) + b.v[1] * (b.x[1] - from[1])) / 60.0f;
    CHECK(away > 0.5f * 300.0f / mass);
    CHECK(std::hypot(b.v[0], b.v[1]) == doctest::Approx(300.0f / mass).epsilon(0.05));
    world.advance(0.1);
    // OnHealthChanged with what is left: 10 - 3.
    CHECK(world.entity(crate)->output_connections("OnHealthChanged") == 0); // (The map gives it none.)
    CHECK_FALSE(world.entity(crate)->removed());
    world.damage(crate, {3.0f, 0, from, kNoEntity}); // 4 left.
    world.damage(crate, {2.9f, 0, from, kNoEntity}); // 4 - 2.9 cut short: 1.
    CHECK_FALSE(world.entity(crate)->removed());
    const std::size_t before = world.entity_count();
    world.damage(crate, {1.0f, 0, from, kNoEntity}); // 0: it breaks a moment later.
    CHECK_FALSE(world.entity(crate)->removed());
    CHECK_FALSE(world.damage(crate, {1.0f, 0, from, kNoEntity})); // No more damage meanwhile.
    world.advance(0.01);
    CHECK(world.entity(crate)->removed());
    CHECK_FALSE(physics.has(crate));
    // OnBreak: breakable_cover_7 hidden.
    world.advance(0.01);
    bool hid = false;
    for (const auto& [caller, input] : fired) {
        hid = hid || (caller == crate && input == "ScriptHide");
    }
    CHECK(hid);
    // Its gibs: the .phy's seven crate pieces and four splinters, debris
    // (they fade: collideable_gibs 2), each a prop_physics with a body.
    std::vector<EntityId> gibs;
    for (EntityId id = static_cast<EntityId>(before); id < world.entity_count(); ++id) {
        if (world.entity(id)->classname() == "prop_physics") {
            gibs.push_back(id);
        }
    }
    CHECK(gibs.size() == 11);
    for (const EntityId g : gibs) {
        CHECK(physics.has(g));
        CHECK(physics.debris(g));
        CHECK(world.entity(g)->value("health") == "1"); // The .phy gives none: 1.
    }
    // Debris: the player's traces pass through a gib, a mask with Debris meets it.
    REQUIRE(!gibs.empty());
    world.advance(2.0);
    const PhysicsProps::Body& gb = *physics.body(gibs.front());
    const formats::Vec3 above{gb.x[0], gb.x[1], gb.x[2] + 40.0f}, below{gb.x[0], gb.x[1], gb.x[2] - 0.5f};
    const Trace through = world.trace(above, below, {0, 0, 0}, {0, 0, 0}, contents::PlayerSolid);
    CHECK((through.entity != static_cast<std::int32_t>(gibs.front()) || through.fraction >= 1.0f));
    const Trace meets = world.trace(above, below, {0, 0, 0}, {0, 0, 0}, contents::Solid | contents::Debris);
    CHECK(meets.entity == static_cast<std::int32_t>(gibs.front()));
    // Faded and gone by their fadetime (13 s at most) and two seconds more.
    for (const EntityId g : gibs) {
        CHECK(world.entity(g)->alpha(world.time()) == 1.0f);
    }
    world.advance(14.0);
    for (const EntityId g : gibs) {
        CHECK(world.entity(g)->removed());
        CHECK_FALSE(physics.has(g));
    }
}

TEST_CASE("Physics integration: the tutorial's bottles tell of a shot, the inputs break props") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Tutorial t(*dir);
    World& world = *t.world;
    PhysicsProps& physics = world.physics();
    world.advance(3.0);
    const EntityId bottle = t.barrel("bottle.mdl");
    REQUIRE(bottle != kNoEntity);
    std::vector<std::string> parameters;
    world.set_trace([&](const TraceEntry& e) {
        if (e.caller == bottle && e.input == "ScriptHide") {
            parameters.emplace_back(e.parameter);
        }
    });
    const auto popup = world.find_by_name("trig_popup_shoot");
    REQUIRE_FALSE(popup.empty());
    // A new Brujah's shot with the Brokk (lethality 5 x its 2 dice, a bullet:
    // RangedDamage's plain damage) from where the player shoots: pushed by
    // the line meeting it, 10 of its 100 gone, OnHealthChanged hides the
    // popup.
    const PhysicsProps::Body& b = *physics.body(bottle);
    const auto side = clear_side(world, bottle, 30.0f);
    REQUIRE(side);
    REQUIRE(world.damage(bottle, {10.0f, damage_bits::Bullet, *side, kNoEntity}));
    CHECK(std::hypot(b.v[0], b.v[1]) > 50.0f);
    world.advance(0.1);
    CHECK(world.entity(popup.front())->hidden());
    CHECK_FALSE(world.entity(bottle)->removed());

    // RemoveHealth past nothing breaks it at once: a bottle's .phy lists no
    // gibs, so it is simply gone.
    const std::size_t before = world.entity_count();
    REQUIRE(world.fire_input(bottle, "RemoveHealth", "200", kNoEntity, kNoEntity));
    CHECK(world.entity(bottle)->removed());
    CHECK(world.entity_count() == before);
    // Break on a crate: its gibs at once.
    EntityId crate = kNoEntity;
    for (const EntityId id : t.props) {
        if (world.entity(id)->value("model").ends_with("break_crate.mdl")) {
            crate = id;
        }
    }
    REQUIRE(crate != kNoEntity);
    REQUIRE(world.fire_input(crate, "Break", "", kNoEntity, kNoEntity));
    CHECK(world.entity(crate)->removed());
    CHECK(world.entity_count() == before + 11);
    // Saved and loaded: the gibs again, as debris, fading as they were.
    formats::KvNode saved;
    world.advance(9.0); // Some faded out already (fadetime 6 to 8 and one to two seconds).
    world.save_state(saved);
    std::size_t gone = 0;
    for (EntityId id = static_cast<EntityId>(before); id < world.entity_count(); ++id) {
        gone += world.entity(id)->removed();
    }
    CHECK(gone > 0);
    CHECK(gone < 11);
    Tutorial again(*dir);
    again.world->load_state(saved);
    std::size_t gone_again = 0;
    for (EntityId id = static_cast<EntityId>(before); id < again.world->entity_count(); ++id) {
        const Entity& e = *again.world->entity(id);
        gone_again += e.removed();
        if (!e.removed()) {
            CHECK(again.world->physics().debris(id));
        }
    }
    CHECK(gone_again == gone);
    again.world->advance(10.0);
    for (EntityId id = static_cast<EntityId>(before); id < again.world->entity_count(); ++id) {
        CHECK(again.world->entity(id)->removed());
    }
}

TEST_CASE("Physics integration: hw_ash_sewer_1's wall blown in by its env_physexplosions") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/hw_ash_sewer_1.bsp"));
    World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    world.advance(1.0);
    PhysicsProps& physics = world.physics();
    const std::vector<EntityId> parts = world.find_by_name("broken_wall_parts");
    REQUIRE(parts.size() == 22);
    std::vector<formats::Vec3> placed;
    for (const EntityId id : parts) {
        REQUIRE(physics.has(id));
        CHECK(physics.body(id)->asleep); // Spawnflag 1, and hidden.
        placed.push_back(world.entity(id)->position());
    }
    // The relay the player's look sets off: the parts shown, the blasts
    // (radius 200, magnitude 100; then radius 512, magnitude 300) push them
    // out of the wall; half a second on they are debris.
    REQUIRE(world.fire_input(world.find_by_name("broken_wall_relay").front(), "Trigger", "", kNoEntity, kNoEntity));
    world.advance(0.3);
    std::size_t moving = 0;
    for (const EntityId id : parts) {
        moving += !physics.body(id)->asleep;
    }
    // (A part whose line from the blast meets another part first is not
    // pushed, as in the original: it hangs where it was, asleep.)
    MESSAGE(moving << " of the parts moving");
    CHECK(moving + 4 >= parts.size());
    world.advance(0.4);
    float farthest = 0;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        farthest = std::max(farthest, distance(world.entity(parts[i])->position(), placed[i]));
        CHECK(physics.debris(parts[i]));
    }
    MESSAGE("the farthest part flew " << farthest << " units in 0.7 s");
    CHECK(farthest > 20.0f);
}

TEST_CASE("Physics integration: la_bradbury_2's func_physboxes, its exploding door, and doors phys_convert drops") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/la_bradbury_2.bsp"));
    World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    PhysicsProps& physics = world.physics();
    // Every func_physbox a body, its mass the map's own (the compiler's,
    // from the brushes' volume and material).
    const std::vector<EntityId> boxes = world.find_by_class("func_physbox");
    REQUIRE(boxes.size() == 30);
    for (const EntityId id : boxes) {
        CHECK(physics.has(id));
    }
    const std::vector<EntityId> door = world.find_by_name("ExplodeDoor_2_Debries");
    REQUIRE(door.size() == 10);
    for (const EntityId id : door) {
        REQUIRE(physics.has(id));
        CHECK(physics.body(id)->asleep); // Spawnflag 1.
        CHECK(physics.debris(id));       // Spawnflag 16.
        CHECK(physics.body(id)->mass >= 1.0f);
    }
    world.advance(1.0);
    // The relay the script triggers: the whole door's brush killed, its
    // pieces shown and blown out (radius 128, magnitude 100).
    std::vector<formats::Vec3> placed;
    for (const EntityId id : door) {
        placed.push_back(physics.body(id)->x);
    }
    REQUIRE(world.fire_input(world.find_by_name("ExplodeDoor_2_Relay").front(), "Trigger", "", kNoEntity, kNoEntity));
    world.advance(0.6);
    std::size_t moved = 0;
    for (std::size_t i = 0; i < door.size(); ++i) {
        moved += distance(physics.body(door[i])->x, placed[i]) > 4.0f;
    }
    MESSAGE(moved << " of the door's 10 pieces moved");
    CHECK(moved >= 5);

    // phys_convert: a door made a physics object, debris, falling where it
    // stood; its own inputs gone (Open does nothing), it keeps its name.
    const EntityId convert = world.find_by_name("f1_convert_1").front();
    const EntityId f1 = world.find_by_name("f1_door_1").front();
    REQUIRE_FALSE(physics.has(f1));
    REQUIRE(world.fire_input(convert, "ConvertTarget", "", kNoEntity, kNoEntity));
    REQUIRE(physics.has(f1));
    CHECK(world.converted(f1));
    CHECK(physics.debris(f1)); // makedebris 1.
    CHECK_FALSE(physics.body(f1)->asleep);
    const formats::Vec3 stood = physics.body(f1)->x;
    world.advance(1.0);
    CHECK(distance(physics.body(f1)->x, stood) < 8.0f); // Standing in its frame, it settles there.
    world.fire_input(f1, "Open", "", kNoEntity, kNoEntity);
    CHECK(world.entity(f1)->next_think() == std::nullopt);
    // A blast from one side (10 points: an impulse of 1,000) knocks it over.
    const auto side = clear_side(world, f1, 40.0f);
    REQUIRE(side);
    CHECK(world.damage(f1, {10.0f, damage_bits::Blast, *side, kNoEntity}));
    CHECK_FALSE(physics.body(f1)->asleep);
    world.advance(2.0);
    CHECK(world.entity(f1)->motion().has_value());
    MESSAGE("the door moved " << distance(physics.body(f1)->x, stood) << " units");

    // Saved and loaded: converted again, where it lay.
    world.advance(5.0);
    formats::KvNode saved;
    world.save_state(saved);
    const formats::Vec3 lay = physics.body(f1)->x;
    World again(bsp);
    again.load_prop_collision(fs);
    again.set_files(&fs);
    again.start(false);
    again.load_state(saved);
    REQUIRE(again.physics().has(f1));
    CHECK(again.converted(f1));
    CHECK(distance(again.physics().body(f1)->x, lay) < 1.0f);
}

TEST_CASE("Physics integration: sm_warehouse_1's gas can blows up, hurting the player and the props near it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    Player& player = world.spawn_player();
    world.advance(2.0);
    PhysicsProps& physics = world.physics();
    // gas_can_1 (health 1) names explosiones_dmg: spawnflags 47, a light,
    // damage 20 within 200 units, particles, a shake and its sound.
    const EntityId can = world.find_by_name("gas_can_1").front();
    REQUIRE(physics.has(can));
    const formats::Vec3 at = physics.body(can)->x;
    // The player a step from it, in the open (a clear line from the can).
    bool placed = false;
    for (int k = 0; k < 16 && !placed; ++k) {
        const float a = static_cast<float>(k) * 0.392699f;
        const formats::Vec3 to{at[0] + 60.0f * std::cos(a), at[1] + 60.0f * std::sin(a), at[2] - 10.0f};
        if (player.teleport(world, to)) {
            const formats::Vec3 eye = player.eye();
            placed = world.trace(at, {eye[0], eye[1], eye[2] - 30.0f}, {0, 0, 0}, {0, 0, 0}, contents::Solid, can).fraction >= 1.0f;
        }
    }
    REQUIRE(placed);
    world.advance(0.5);
    world.take_shakes();
    world.take_explosion_effects();
    const int hurt_before = player.character()->current("Health");
    const std::size_t sounds_before = world.sounds().size();
    // A shot breaks it; a moment later it explodes.
    REQUIRE(world.damage(can, {2.0f, damage_bits::Bullet, {at[0], at[1], at[2] + 50.0f}, player.id()}));
    world.advance(0.05);
    CHECK(world.entity(can)->removed());
    const auto effects = world.take_explosion_effects();
    REQUIRE(effects.size() == 1);
    CHECK(effects.front().light);
    CHECK(effects.front().radius == doctest::Approx(500.0f));
    CHECK(effects.front().particle == "particles/Explosion2_emitter.txt");
    CHECK(world.take_shakes().size() == 1);
    CHECK(world.sounds().size() > sounds_before);
    // 60 units off: 20 less a third (20 / 200 a unit) as lethal dice, soaked.
    MESSAGE("the player took " << player.character()->current("Health") - hurt_before << " damage");
    CHECK(player.character()->current("Health") >= hurt_before);
}

TEST_CASE("Physics integration: a junked car that causes impact damage crushes a crate") {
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
    world.advance(3.0);
    PhysicsProps& physics = world.physics();
    EntityId car = kNoEntity, crate = kNoEntity;
    for (const EntityId id : world.find_by_class("prop_physics")) {
        const Entity& e = *world.entity(id);
        if (car == kNoEntity && e.value("model").ends_with("JunkedCar01.mdl") && (e.spawnflags() & 2)) {
            car = id;
        }
        if (crate == kNoEntity && e.value("model").ends_with("break_crate.mdl") && e.number("health") > 0 &&
            !e.hidden()) {
            crate = id;
        }
    }
    REQUIRE(car != kNoEntity);
    REQUIRE(crate != kNoEntity);
    CHECK(world.entity(car)->causes_impact_damage());
    CHECK(world.entity(crate)->receives_impact_damage());
    // The car (spawnflag 11: asleep, causing impact damage, its motion off
    // until the map's script lets it fall) dropped onto the crate from 150
    // units up.
    world.fire_input(car, "EnableMotion", "", kNoEntity, kNoEntity);
    const formats::Vec3 c = physics.body(crate)->x;
    world.entity(car)->place(world, {c[0], c[1], c[2] + 150.0f}, 0.0f);
    physics.sync(world, car);
    physics.set_velocity(car, {0, 0, -400.0f}, {0, 0, 0});
    for (int i = 0; i < 90; ++i) {
        world.advance(1.0 / 60.0); // A frame at a time, as the game runs it.
    }
    CHECK(world.entity(crate)->removed()); // Crushed: broken into its gibs.

    // SetCausesImpactDamage 0 makes the car harmless.
    world.fire_input(car, "SetCausesImpactDamage", "0", kNoEntity, kNoEntity);
    CHECK_FALSE(world.entity(car)->causes_impact_damage());
}

TEST_CASE("Physics integration: sm_warehouse_1's falling shelf, which causes impact damage, breaks a crate "
          "prop_dynamic, a static object, weighed by its .phy's mass") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_warehouse_1.bsp"));
    World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    world.advance(1.0);
    PhysicsProps& physics = world.physics();
    // phys_shelve: a func_physbox of 350 kg (override_mass), spawnflag 9
    // (asleep, causing impact damage).
    const std::vector<EntityId> shelves = world.find_by_name("phys_shelve");
    REQUIRE(shelves.size() == 1);
    const EntityId shelf = shelves.front();
    REQUIRE(physics.has(shelf));
    CHECK(world.entity(shelf)->causes_impact_damage());
    CHECK(physics.body(shelf)->mass == doctest::Approx(350.0f));
    // Two crates (break_crate.mdl, solid 6, health 7, no physdamagescale: 0.1).
    std::vector<EntityId> crates;
    for (const EntityId id : world.find_by_class("prop_dynamic")) {
        const Entity& e = *world.entity(id);
        if (crates.size() < 2 && e.value("model").ends_with("break_crate.mdl") && e.number("health") == 7 &&
            !e.hidden() && world.prop_box(id)) {
            crates.push_back(id);
        }
    }
    REQUIRE(crates.size() == 2);
    // The shelf set over a crate's top, `drop` units up, falling at `speed`.
    const auto drop_on = [&](EntityId crate, float drop, float speed) {
        const auto box = world.prop_box(crate);
        REQUIRE(box);
        const formats::Vec3 top{(box->first[0] + box->second[0]) * 0.5f, (box->first[1] + box->second[1]) * 0.5f,
                                box->second[2]};
        const formats::Vec3 at = world.entity(shelf)->position(), mc = physics.body(shelf)->x;
        const formats::Vec3 offset{at[0] - mc[0], at[1] - mc[1], at[2] - mc[2]};
        float lo = 1e30f;
        for (std::size_t i = 0; i < physics.body(shelf)->points.size(); ++i) {
            lo = std::min(lo, PhysicsProps::corner(*physics.body(shelf), i)[2]);
        }
        const float half = mc[2] - lo;
        world.entity(shelf)->place(world, {top[0] + offset[0], top[1] + offset[1], top[2] + drop + half + offset[2]},
                                   world.entity(shelf)->yaw());
        physics.sync(world, shelf);
        physics.set_velocity(shelf, {0, 0, -speed}, {0, 0, 0});
        for (int i = 0; i < 90 && !world.entity(crate)->removed(); ++i) {
            world.advance(1.0 / 60.0);
        }
    };
    for (const EntityId crate : crates) {
        CHECK(world.entity(crate)->receives_impact_damage());
        CHECK_FALSE(physics.has(crate)); // A static object, not a body.
    }
    // Set down gently (0.2 units, slower than 24 units/s): too slight, none.
    drop_on(crates[1], 0.2f, 0.0f);
    CHECK_FALSE(world.entity(crates[1])->removed());
    // Dropped from 150 units at 400 units/s: broken into its gibs.
    drop_on(crates[0], 150.0f, 400.0f);
    CHECK(world.entity(crates[0])->removed());
}

TEST_CASE("Physics integration: sp_tutorial_1's point_explosion sets off its params_explosion") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Tutorial t(*dir);
    World& world = *t.world;
    const auto boom = world.find_by_name("explosion2");
    REQUIRE(boom.size() == 1);
    world.take_explosion_effects();
    world.take_shakes();
    REQUIRE(world.fire_input(boom.front(), "Explode", "", kNoEntity, kNoEntity));
    const auto params = world.find_by_name(world.entity(boom.front())->value("explosion_params"));
    REQUIRE(params.size() == 1);
    const int flags = world.entity(params.front())->spawnflags();
    CHECK(world.take_explosion_effects().size() == ((flags & 5) ? 1u : 0u));
    CHECK(world.take_shakes().size() == ((flags & 8) ? 1u : 0u));
    CHECK_FALSE(world.entity(boom.front())->removed()); // Spawnflag 0: it may go off again.
    CHECK_FALSE(world.explode("no_such_params", {0, 0, 0}, kNoEntity));
}

TEST_CASE("Physics integration: constraints hold hooks, pans and shutters, and break") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto start = [&](const char* map, formats::BspFile& bsp) {
        bsp = formats::parse_bsp(*fs.read(map));
        auto world = std::make_unique<World>(bsp);
        world->load_prop_collision(fs);
        world->set_files(&fs);
        world->start();
        return world;
    };
    {
        // la_plaguebearer_sewer_1's hooks hang 220 units under their ball
        // sockets: struck, they swing about the point and stay that far from it.
        formats::BspFile bsp;
        auto world = start("maps/la_plaguebearer_sewer_1.bsp", bsp);
        PhysicsProps& physics = world->physics();
        const EntityId hook = world->find_by_name("hook1").front();
        const formats::Vec3 pivot{-160, 2687, 93};
        const float reach = distance(physics.body(hook)->x, pivot);
        world->advance(3.0);
        CHECK(distance(physics.body(hook)->x, pivot) == doctest::Approx(reach).epsilon(0.02));
        const PhysicsProps::Body& b = *physics.body(hook);
        physics.push(hook, b.x, {b.mass * 200.0f, 0, 0});
        world->advance(0.5);
        CHECK(distance(b.x, pivot) == doctest::Approx(reach).epsilon(0.02));
        CHECK(std::abs(b.x[0] - (-160.5f)) > 10.0f); // Swung out.
        world->advance(10.0);
        CHECK(b.asleep); // Its swing died away.
    }
    {
        // la_empire_1's pans hang on the kitchen's rail (a prop_dynamic: as the
        // world) by ball sockets of 50 lb: a hard blow tears one off, firing
        // OnBreak; Break tears another.
        formats::BspFile bsp;
        auto world = start("maps/la_empire_1.bsp", bsp);
        PhysicsProps& physics = world->physics();
        world->advance(2.0);
        EntityId socket = kNoEntity, socket2 = kNoEntity;
        for (const EntityId id : world->find_by_class("phys_ballsocket")) {
            const std::string_view on = world->entity(id)->value("attach2");
            socket = on == "Pan3" ? id : socket;
            socket2 = on == "Pan4" ? id : socket2;
        }
        REQUIRE(socket != kNoEntity);
        REQUIRE(socket2 != kNoEntity);
        CHECK(physics.has_constraint(socket));
        const EntityId pan = world->find_by_name("Pan3").front();
        const PhysicsProps::Body& b = *physics.body(pan);
        const formats::Vec3 hung = b.x;
        world->advance(2.0);
        CHECK(distance(b.x, hung) < 2.0f); // Held where it hangs.
        physics.push(pan, b.x, {0, b.mass * 3000.0f, 0});
        world->advance(0.1);
        CHECK_FALSE(physics.has_constraint(socket));
        world->advance(2.0);
        CHECK(hung[2] - b.x[2] > 20.0f); // Fallen.
        REQUIRE(world->fire_input(socket2, "Break", "", kNoEntity, kNoEntity));
        CHECK_FALSE(physics.has_constraint(socket2));
    }
    {
        // sp_soc_1's shutters on their hinges (axis straight up through the
        // hinge's point): the wind bangs them (shuttertimer fires the
        // env_physimpacts every 1 to 3 s), and pushed, a shutter turns about
        // its hinge; the point stays.
        formats::BspFile bsp;
        auto world = start("maps/sp_soc_1.bsp", bsp);
        PhysicsProps& physics = world->physics();
        const EntityId shutter = world->find_by_name("shutter4").front();
        REQUIRE(physics.has(shutter));
        const PhysicsProps::Body& b = *physics.body(shutter);
        const formats::Vec3 closed = b.x;
        bool banged = false;
        for (int i = 0; i < 40 && !banged; ++i) {
            world->advance(0.1);
            banged = distance(b.x, closed) > 2.0f;
        }
        CHECK(banged);
        REQUIRE(world->fire_input(world->find_by_name("shuttertimer").front(), "Disable", "", kNoEntity, kNoEntity));
        world->advance(3.0);
        const formats::Vec3 axis_point{-225, 316.139f, 128};
        const float r = std::hypot(b.x[0] - axis_point[0], b.x[1] - axis_point[1]);
        const float z = b.x[2];
        const float yaw = std::atan2(b.x[1] - axis_point[1], b.x[0] - axis_point[0]);
        const formats::Vec3 side{-(b.x[1] - axis_point[1]) / r, (b.x[0] - axis_point[0]) / r, 0};
        physics.push(shutter, b.x, {side[0] * b.mass * 150.0f, side[1] * b.mass * 150.0f, 0});
        world->advance(0.5);
        const float turned = std::atan2(b.x[1] - axis_point[1], b.x[0] - axis_point[0]) - yaw;
        MESSAGE("the shutter turned " << turned * 57.3f << " degrees");
        CHECK(std::abs(turned) > 0.1f);
        CHECK(std::hypot(b.x[0] - axis_point[0], b.x[1] - axis_point[1]) == doctest::Approx(r).epsilon(0.05));
        CHECK(b.x[2] == doctest::Approx(z).epsilon(0.02));
    }
}

TEST_CASE("Physics integration: props against characters: stopped by them, crushing them, shoved by NPCs") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    {
        // sm_junkyard_1: a junked car (it causes impact damage) dropped on
        // the player lands on them rather than through them, and hurts them:
        // the player's table's damage, as a part of their most health.
        const auto bsp = formats::parse_bsp(*fs.read("maps/sm_junkyard_1.bsp"));
        World world(bsp);
        world.set_rules(&rules);
        world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
        world.load_prop_collision(fs);
        world.set_files(&fs);
        world.start();
        Player& player = world.spawn_player();
        world.advance(2.0);
        PhysicsProps& physics = world.physics();
        EntityId car = kNoEntity;
        for (const EntityId id : world.find_by_class("prop_physics")) {
            if (world.entity(id)->value("model").ends_with("JunkedCar01.mdl")) {
                car = id;
                break;
            }
        }
        REQUIRE(car != kNoEntity);
        world.fire_input(car, "EnableMotion", "", kNoEntity, kNoEntity);
        // The player somewhere with open sky over them (room for the car to fall).
        const formats::Vec3 start = player.feet();
        bool open = false;
        for (int r = 0; r < 40 && !open; ++r) {
            for (int k = 0; k < 8 && !open; ++k) {
                const float a = static_cast<float>(k) * 0.785398f, d = 64.0f * static_cast<float>(r);
                const formats::Vec3 to{start[0] + d * std::cos(a), start[1] + d * std::sin(a), start[2]};
                const formats::Vec3 up{to[0], to[1], to[2] + 100.0f}, high{to[0], to[1], to[2] + 400.0f};
                open = world.trace(up, high, {-130, -130, -40}, {130, 130, 40}, contents::Solid).fraction >= 1.0f &&
                       player.teleport(world, to) && std::abs(player.feet()[2] - to[2]) < 40.0f;
            }
        }
        REQUIRE(open);
        world.advance(0.2);
        const formats::Vec3 feet = player.feet();
        world.entity(car)->place(world, {feet[0], feet[1], feet[2] + 200.0f}, 0.0f);
        physics.sync(world, car);
        physics.set_velocity(car, {0, 0, -300.0f}, {0, 0, 0});
        const int before = player.character()->current("Health");
        const PhysicsProps::Body& b = *physics.body(car);
        float low = 1e9f; // The car's lowest when it struck.
        for (int i = 0; i < 60 && low > 1e8f; ++i) {
            world.advance(1.0 / 60.0);
            if (player.character()->current("Health") > before) {
                for (std::size_t k = 0; k < b.points.size(); ++k) {
                    low = std::min(low, PhysicsProps::corner(b, k)[2]);
                }
            }
        }
        MESSAGE("the car took " << player.character()->current("Health") - before << " of the player's "
                                << player.character()->current("Max_Health") << " health");
        CHECK(player.character()->current("Health") > before);
        CHECK(low > feet[2] + 40.0f); // It came down on them, not through them.
    }
    {
        // sp_tutorial_1: Jack walking into a trash bin shoves it along.
        Tutorial t(*dir);
        World& world = *t.world;
        world.set_rules(&rules);
        world.advance(3.0);
        PhysicsProps& physics = world.physics();
        const EntityId bin = t.barrel("trashgarage.mdl");
        REQUIRE(bin != kNoEntity);
        EntityId jack = kNoEntity;
        for (EntityId id = 0; id < world.entity_count(); ++id) {
            if (npc_solid_class(world.entity(id)->classname()) && !world.entity(id)->hidden()) {
                jack = id;
                break;
            }
        }
        REQUIRE(jack != kNoEntity);
        const formats::Vec3 at = physics.body(bin)->x;
        const float floor_z = lowest(*physics.body(bin));
        // He walks at 100 units a second straight through where it stands.
        formats::Vec3 from{at[0] - 60.0f, at[1], floor_z + 1.0f};
        world.entity(jack)->place(world, from, 0.0f);
        world.advance(1.0 / 60.0);
        for (int i = 0; i < 60; ++i) {
            from[0] += 100.0f / 60.0f;
            world.entity(jack)->place(world, from, 0.0f);
            world.advance(1.0 / 60.0);
        }
        const float moved = physics.body(bin)->x[0] - at[0];
        MESSAGE("the bin was shoved " << moved << " units");
        CHECK(moved > 20.0f);
    }
}

TEST_CASE("Physics integration: what lies on someone or something falls once that is gone") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const Rules rules = Rules::load(vfs::GameFileSystem(*dir));
    Tutorial t(*dir);
    World& world = *t.world;
    world.set_rules(&rules);
    world.advance(3.0);
    PhysicsProps& physics = world.physics();
    EntityId jack = kNoEntity;
    for (EntityId id = 0; id < world.entity_count() && jack == kNoEntity; ++id) {
        if (npc_solid_class(world.entity(id)->classname()) && !world.entity(id)->hidden()) {
            jack = id;
        }
    }
    REQUIRE(jack != kNoEntity);
    const formats::Vec3 stand = world.entity(jack)->position();
    const auto torso = [&](float up) {
        char origin[96];
        std::snprintf(origin, sizeof origin, "%g %g %g", stand[0], stand[1], stand[2] + up);
        const EntityId id = world.create({{"classname", "prop_physics"},
                                          {"model", "models/gibs/hgibstorso.mdl"},
                                          {"origin", origin},
                                          {"angles", "90 0 0"},
                                          {"health", "100"},
                                          {"spawnflags", "2"}});
        world.spawn(id);
        REQUIRE(physics.has(id));
        return id;
    };
    // A dead creature's ribs come down on the head of one standing by, and
    // lie there; the one walks off, and they fall.
    const EntityId ribs = torso(90.0f);
    world.advance(3.0);
    REQUIRE(physics.body(ribs)->asleep);
    REQUIRE(lowest(*physics.body(ribs)) > stand[2] + 50.0f);
    formats::KvNode state;
    physics.save_state(state); // (Kept for below: as saved while they lay there.)
    world.entity(jack)->place(world, {stand[0] + 200.0f, stand[1], stand[2]}, 0.0f);
    world.advance(4.0);
    CHECK(lowest(*physics.body(ribs)) < stand[2] + 8.0f);
    CHECK(physics.body(ribs)->asleep);
    CHECK(physics.body(ribs)->rests.empty()); // On the map itself.
    // The same on a prop, asleep there itself, when that is taken away.
    const EntityId bin = t.barrel("trashgarage.mdl");
    REQUIRE(bin != kNoEntity);
    const formats::Vec3 top = physics.body(bin)->x;
    float high = -1e9f;
    for (std::size_t i = 0; i < physics.body(bin)->points.size(); ++i) {
        high = std::max(high, PhysicsProps::corner(*physics.body(bin), i)[2]);
    }
    const float floor = lowest(*physics.body(bin));
    world.entity(ribs)->place(world, {top[0], top[1], high + 16.0f}, 0.0f);
    physics.sync(world, ribs);
    physics.set_velocity(ribs, {0, 0, 0}, {0, 0, 0});
    world.advance(3.0);
    if (lowest(*physics.body(ribs)) > floor + 8.0f) { // (Not slid off it.)
        CHECK(physics.body(ribs)->asleep);
        world.remove(bin);
        world.advance(2.0);
        CHECK(lowest(*physics.body(ribs)) < floor + 8.0f);
    } else {
        MESSAGE("the ribs slid off the bin");
    }
}

TEST_CASE("Physics integration: the pieces of a camera broken overhead do not hold the player") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/la_museum_1.bsp"));
    int held = 0, inside = 0, spots = 0;
    for (const float off : {-24.0f, -16.0f, -8.0f, 0.0f, 8.0f, 16.0f, 24.0f}) {
        World world(bsp);
        world.set_rules(&rules);
        world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
        world.load_prop_collision(fs);
        world.set_files(&fs);
        world.start();
        Player& player = world.spawn_player();
        world.advance(0.5);
        const EntityId camera = world.find_by_name("sec_cam_1").at(0);
        const formats::Vec3 at = world.entity(camera)->origin();
        const formats::Vec3 under{at[0] + off, at[1], at[2] - 20.0f};
        const Trace floor = world.trace(under, {under[0], under[1], under[2] - 400.0f}, {0, 0, 0}, {0, 0, 0},
                                        contents::Solid, player.id(), camera);
        if (!player.teleport(world, {under[0], under[1], floor.end[2] + 0.1f}) ||
            std::hypot(player.feet()[0] - under[0], player.feet()[1] - under[1]) > 1.0f) {
            continue; // In the wall it hangs on.
        }
        ++spots;
        world.fire_input(camera, "Break", "", kNoEntity, kNoEntity);
        UserCommand still;
        for (int i = 0; i < 240; ++i) {
            world.advance(1.0 / 60.0);
            inside += world.props_overlapping(player.feet(), player.mins(), player.maxs()).empty() ? 0 : 1;
            player.move(world, still, 1.0f / 60.0f);
        }
        const formats::Vec3 stood = player.feet();
        float gone = 0;
        // Round about, back and forth over the pieces on the floor.
        for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f}) {
            UserCommand walk;
            walk.forward = 1.0f;
            walk.yaw = yaw;
            for (int i = 0; i < 20; ++i) {
                world.advance(1.0 / 60.0);
                player.move(world, walk, 1.0f / 60.0f);
                gone = std::max(gone, std::hypot(player.feet()[0] - stood[0], player.feet()[1] - stood[1]));
            }
        }
        held += gone < 20.0f ? 1 : 0;
    }
    MESSAGE(spots << " spots; ticks with a piece inside the player: " << inside);
    CHECK(spots >= 3);
    CHECK(inside > 0);
    CHECK(held == 0);
}

TEST_CASE("Physics hand integration: letting go of something heavy swung fast is a throw (the momentum throw)") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    Player& player = world.spawn_player();
    PhysicsProps& physics = world.physics();
    world.advance(3.0);
    // Something of 10 lb or more (the throw table's first level) Strength 1 lifts (18 kg).
    EntityId prop = kNoEntity;
    for (const EntityId id : world.find_by_class("prop_physics")) {
        const PhysicsProps::Body* b = physics.body(id);
        if (b && !b->frozen && b->mass * 2.2f >= 10.0f && b->mass <= 18.0f && !world.entity(id)->hidden()) {
            prop = id;
            break;
        }
    }
    REQUIRE(prop != kNoEntity);
    const auto take = [&] {
        const formats::Vec3 c = physics.body(prop)->x;
        for (int k = 0; k < 16; ++k) {
            const float a = static_cast<float>(k) * 0.392699f;
            const formats::Vec3 to{c[0] + 40.0f * std::cos(a), c[1] + 40.0f * std::sin(a), c[2] - 30.0f};
            if (!player.teleport(world, to)) {
                continue;
            }
            const formats::Vec3 eye = player.eye();
            UserCommand look;
            look.yaw = std::atan2(c[1] - eye[1], c[0] - eye[0]) * 57.29578f;
            look.pitch = -std::atan2(c[2] - eye[2], std::hypot(c[0] - eye[0], c[1] - eye[1])) * 57.29578f;
            player.move(world, look, 1.0f / 60.0f);
            if (physics.grab(world, prop, c)) {
                return true;
            }
        }
        return false;
    };
    REQUIRE(take());
    REQUIRE(physics.carried()->throw_level > 0);
    // Let go as it hangs: nothing.
    physics.drop(world);
    CHECK(world.acts().criminal == 0);
    world.advance(2.0);
    // Swung (moving at 500 units/s, over 18 times 20) and let go: a crime.
    REQUIRE(take());
    physics.set_velocity(prop, {500.0f, 0, 0}, {0, 0, 0});
    physics.drop(world);
    CHECK(world.acts().criminal >= 1);
}

TEST_CASE("Physics hand integration: the tutorial's can, thrown level, flies to where it draws the thug") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    Player& player = world.spawn_player();
    PhysicsProps& physics = world.physics();
    world.advance(1.0);
    UserCommand look;
    EntityId can = kNoEntity;
    for (const EntityId id : world.find_by_name("can")) {
        const formats::Vec3 at = physics.body(id)->x;
        for (int k = 0; k < 64 && can == kNoEntity; ++k) {
            const float a = static_cast<float>(k % 16) * 0.392699f, r = 20.0f + 8.0f * static_cast<float>(k / 16);
            if (!player.teleport(world, {at[0] + r * std::cos(a), at[1] + r * std::sin(a), at[2] + 1.0f})) {
                continue;
            }
            const formats::Vec3 eye = player.eye();
            look.yaw = std::atan2(at[1] - eye[1], at[0] - eye[0]) * 57.29578f;
            look.pitch = -std::atan2(at[2] - eye[2], std::hypot(at[0] - eye[0], at[1] - eye[1])) * 57.29578f;
            player.move(world, look, 1.0f / 60.0f);
            if (physics.grab(world, id, at)) {
                can = id;
            } else {
                MESSAGE(physics.why_not_grab(world, id, player.eye()) << " at " << at[2] << " eye " << player.eye()[2]);
            }
        }
    }
    REQUIRE(can != kNoEntity);
    // The thug's room is past the trigger trig_physics_distract, y -35 to -20.
    look.yaw = -90;
    look.pitch = 0;
    const auto run = [&](float seconds) {
        float least = physics.body(can)->x[1];
        for (float t = 0; t < seconds; t += 1.0f / 60.0f) {
            player.move(world, look, 1.0f / 60.0f);
            world.advance(1.0 / 60.0);
            least = std::min(least, physics.body(can)->x[1]);
        }
        return least;
    };
    run(0.5f);
    REQUIRE(physics.carried());
    const float from = physics.body(can)->x[1];
    physics.throw_carried(world);
    CHECK(world.acts().criminal == 0); // A can is too light to be one.
    const float reached = run(2.0f);
    MESSAGE("the can, thrown from y " << from << ", got to " << reached);
    CHECK(reached < std::min(from - 200.0f, -35.0f));
}

TEST_CASE("Physics hand integration: something of 10 lb thrown is a crime") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    // The room full of barrels before the cans: 7 kg each.
    const auto bsp = formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    Player& player = world.spawn_player();
    PhysicsProps& physics = world.physics();
    world.advance(3.0);
    bool took = false;
    for (const EntityId id : world.find_by_class("prop_physics")) {
        const PhysicsProps::Body* b = physics.body(id);
        if (!b || b->mass != 7.0f || took) {
            continue;
        }
        for (int k = 0; k < 16 && !took; ++k) {
            const float a = static_cast<float>(k) * 0.392699f;
            if (!player.teleport(world, {b->x[0] + 40.0f * std::cos(a), b->x[1] + 40.0f * std::sin(a), b->x[2] - 14.0f})) {
                continue;
            }
            const formats::Vec3 eye = player.eye();
            UserCommand look;
            look.yaw = std::atan2(b->x[1] - eye[1], b->x[0] - eye[0]) * 57.29578f;
            look.pitch = -std::atan2(b->x[2] - eye[2], std::hypot(b->x[0] - eye[0], b->x[1] - eye[1])) * 57.29578f;
            player.move(world, look, 1.0f / 60.0f);
            took = physics.grab(world, id, b->x);
        }
    }
    REQUIRE(took);
    CHECK(world.acts().criminal == 0);
    physics.throw_carried(world); // At 17,640 x 0.01 / 7: 25, over 20.
    CHECK(world.acts().criminal == 1);
}

TEST_CASE("Physics integration: a prop that lands hard plays its material's impact sound") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Tutorial t(*dir);
    World& world = *t.world;
    PhysicsProps& physics = world.physics();
    world.advance(3.0);
    const EntityId barrel = t.barrel("barrela.mdl");
    REQUIRE(barrel != kNoEntity);
    // Its material's "impact" names a game sound ("Metal.Impact"): its waves.
    const formats::SurfaceProperty& material = world.surface_properties().find(physics.body(barrel)->surface);
    REQUIRE_FALSE(material.all("impact").empty());
    const GameSound* game = world.game_sound(material.all("impact").front());
    REQUIRE(game);
    REQUIRE_FALSE(game->waves.empty());
    const std::vector<std::string>& impacts = game->waves;
    // At rest, nothing from it.
    const auto from_barrel = [&] {
        return std::count_if(world.sounds().begin(), world.sounds().end(),
                             [&](const auto& s) { return s.second.source == barrel; });
    };
    world.advance(1.0);
    CHECK(from_barrel() == 0);
    // Thrown up, it lands: one of its material's impact files, from it.
    const PhysicsProps::Body& b = *physics.body(barrel);
    physics.push(barrel, b.x, {0, 0, b.mass * 400.0f});
    bool heard = false;
    for (int i = 0; i < 120 && !heard; ++i) {
        world.advance(1.0 / 60.0);
        for (const auto& [id, sound] : world.sounds()) {
            heard = heard || (sound.source == barrel &&
                              std::find(impacts.begin(), impacts.end(), sound.path) != impacts.end());
        }
    }
    CHECK(heard);
}

TEST_CASE("Physics integration: sm_junkyard_1's first car, knocked onto the crates, and crates harmless to walk into") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_junkyard_1.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.set_files(&fs);
    world.load_prop_collision(fs);
    world.start();
    Player& player = world.spawn_player();
    PhysicsProps& physics = world.physics();
    world.advance(2.0);
    const std::vector<EntityId> crates = world.find_by_name("crate");
    REQUIRE(crates.size() == 11);
    // The crates cause impact damage (spawnflag 2), but walking into one
    // and pushing it along hurts nobody: no blow begins, and what the player
    // pushes does not hurt them.
    const EntityId crate = crates.front();
    CHECK(world.entity(crate)->causes_impact_damage());
    const formats::Vec3 c = physics.body(crate)->x;
    bool placed = false;
    UserCommand walk;
    for (int k = 0; k < 16 && !placed; ++k) {
        const float a = static_cast<float>(k) * 0.392699f;
        const formats::Vec3 to{c[0] + 70.0f * std::cos(a), c[1] + 70.0f * std::sin(a), c[2] - 20.0f};
        if (player.teleport(world, to) && std::abs(player.feet()[2] - to[2]) < 30.0f) {
            walk.yaw = std::atan2(c[1] - to[1], c[0] - to[0]) * 57.29578f;
            placed = true;
        }
    }
    REQUIRE(placed);
    const int before = player.character()->current("Health");
    walk.forward = 1;
    for (int i = 0; i < 180; ++i) {
        player.move(world, walk, 1.0f / 60.0f);
        world.advance(1.0 / 60.0);
    }
    CHECK(player.character()->current("Health") == before);
    walk.forward = 0;

    // The first killer's scripted sequence knocks the first car (asleep,
    // its spawnflag 8 freezing nothing) at the crates: env_physimpact, 300
    // units a second whatever its mass. It flies into car_hit_crates (a
    // trigger physics objects touch, filtered to it), which blows the crates
    // apart.
    const EntityId car = world.find_by_name("first_car").front();
    REQUIRE(physics.has(car));
    CHECK_FALSE(physics.body(car)->frozen);
    std::vector<formats::Vec3> lay;
    for (const EntityId id : crates) { // (One pushed into another may have broken: health 1.)
        lay.push_back(physics.has(id) ? formats::Vec3{physics.body(id)->x[0], physics.body(id)->x[1], physics.body(id)->x[2]}
                                      : formats::Vec3{});
    }
    const formats::Vec3 car_at = physics.body(car)->x;
    bool exploded = false;
    world.set_trace([&](const TraceEntry& e) {
        exploded = exploded || (e.input == "Explode" && e.target == "crate_explosion");
    });
    REQUIRE(world.fire_input(world.find_by_name("first_car_impact").front(), "Impact", "", kNoEntity, kNoEntity));
    CHECK(length_of(physics.body(car)->v) > 250.0f);
    // (How long the slowest frame takes: OpenBL's measure of the cost, not
    // checked.)
    double slowest = 0;
    for (int i = 0; i < 180; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        world.advance(1.0 / 60.0);
        slowest = std::max(slowest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    MESSAGE("the slowest frame took " << slowest << " ms");
    MESSAGE("the car moved " << distance(physics.body(car)->x, car_at) << " units");
    CHECK(distance(physics.body(car)->x, car_at) > 50.0f);
    CHECK(exploded);
    std::size_t blown = 0;
    for (std::size_t i = 0; i < crates.size(); ++i) {
        blown += physics.has(crates[i]) ? distance(physics.body(crates[i])->x, lay[i]) > 10.0f
                                        : world.entity(crates[i])->removed();
    }
    MESSAGE(blown << " of the 11 crates moved");
    CHECK(blown >= 3);
}

TEST_CASE("Gib shooters integration: point gibs fall, rest and fade; physics gibs fly; a repeatable shooter stays") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto count = [](const sim::World& world, std::string_view cls) {
        int n = 0;
        for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
            const sim::Entity* e = world.entity(id);
            n += e && !e->removed() && e->classname() == cls ? 1 : 0;
        }
        return n;
    };
    {
        // The observatory's stairs: ten point gibs (simulation 0; their
        // model has no collision model), at once (delay 0), living 4 s.
        game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
        session.start("sp_observatory_2");
        sim::World& world = session.world();
        const sim::EntityId shooter = world.find_by_name("stairgibs").front();
        const int before = count(world, "gib");
        world.fire_input(shooter, "Shoot", {}, sim::kNoEntity, sim::kNoEntity);
        session.advance(0.5);
        CHECK(count(world, "gib") - before == 10);
        CHECK(world.entity(shooter)->removed()); // Not repeatable: gone once done.
        // They fly from the shooter, under gravity.
        sim::EntityId gib = sim::kNoEntity;
        for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
            if (world.entity(id) && world.entity(id)->classname() == "gib") {
                gib = id;
            }
        }
        REQUIRE(gib != sim::kNoEntity);
        CHECK(world.render_transform(gib));
        CHECK(world.entity(gib)->alpha(world.time()) == 1.0f);
        session.advance(4.5);
        CHECK(world.entity(gib)->alpha(world.time()) < 1.0f); // Its life over: fading.
        session.advance(1.5);
        CHECK(count(world, "gib") == before);
    }
    {
        // The skylight's glass (simulation 1): physics debris, fading after its life.
        game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
        session.start("hw_chinese_1");
        sim::World& world = session.world();
        const int before = count(world, "prop_physics");
        world.queue_input("glassgibs", "Shoot", "", 0, sim::kNoEntity, sim::kNoEntity);
        session.advance(0.6);
        const int flying = count(world, "prop_physics") - before;
        CHECK(flying == 20);
        session.advance(12.5);
        CHECK(count(world, "prop_physics") == before);
    }
    {
        // The warehouse's body parts: one each, repeatable (spawnflag 1).
        game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
        session.start("sm_warehouse_1");
        sim::World& world = session.world();
        const sim::EntityId head = world.find_by_name("FlingBodyParts_1_Head").front();
        const int before = count(world, "prop_physics");
        world.fire_input(head, "Shoot", {}, sim::kNoEntity, sim::kNoEntity);
        session.advance(0.2);
        CHECK(count(world, "prop_physics") - before == 1);
        CHECK_FALSE(world.entity(head)->removed());
        world.fire_input(head, "Shoot", {}, sim::kNoEntity, sim::kNoEntity);
        session.advance(0.2);
        CHECK(count(world, "prop_physics") - before == 2);
    }
}

TEST_CASE("Haunted props integration: the Ocean House's ghost shakes, flings at the player, and the microwave crashes the pantry door") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sm_oceanhouse_2");
    World& w = session.world();
    Player& player = *w.player();
    PhysicsProps& physics = w.physics();

    // goldplat1 (target_player 1, damage 5, min_shake 2 to max_shake 5):
    // held still, then thrown at the player, who is hurt.
    const EntityId plate = w.find("goldplat1").front();
    REQUIRE(physics.has(plate));
    REQUIRE(physics.body(plate)->frozen);
    const formats::Vec3 at = physics.body(plate)->x;
    player.teleport(w, {-960.0f, 811.0f, -150.0f}); // By the diary, as the player is.
    w.advance(0.5);
    const int before = hit_points(*player.character());
    w.fire_input(plate, "ShakeAndFling", "", kNoEntity, kNoEntity);
    w.advance(0.2);
    REQUIRE(w.entity(plate)->animation());
    CHECK(physics.body(plate)->frozen); // Shaking: still held.
    w.advance(1.6);
    CHECK(physics.body(plate)->frozen); // Not before min_shake.
    double flung = -1;
    for (double t = 0; t < 3.0 && flung < 0; t += 0.05) {
        w.advance(0.05);
        if (!physics.body(plate)->frozen) {
            flung = t;
        }
    }
    REQUIRE(flung >= 0);
    w.advance(1.0);
    MESSAGE("health " << before << " -> " << hit_points(*player.character()));
    CHECK(hit_points(*player.character()) < before);

    // The microwave (FlingNow, velocity 2000) flies at the pantry door,
    // which phys_convert has made a body; its trigger (filtered to the
    // microwave) sets off the impact that throws the door open.
    const EntityId microwave = w.find("microwave").front();
    const EntityId door = w.find("kitchentopantry").front();
    REQUIRE(physics.has(microwave));
    const formats::Vec3 start = physics.body(microwave)->x;
    // (As trigger_microve_event does when the player looks: the brush
    // shielding the microwave goes as it is flung.)
    w.fire_input(w.find("microshield").front(), "Kill", "", kNoEntity, kNoEntity);
    w.advance(0.05);
    w.fire_input(microwave, "FlingNow", "", kNoEntity, kNoEntity);
    w.fire_input(w.find("convert_microwave_doorcrash").front(), "ConvertTarget", "", kNoEntity, kNoEntity);
    w.advance(0.1);
    REQUIRE(physics.has(door));
    const formats::Vec3 door_at = physics.body(door)->x;
    w.advance(1.5);
    const formats::Vec3 end = physics.body(microwave)->x;
    MESSAGE("microwave " << start[0] << " " << start[1] << " -> " << end[0] << " " << end[1]);
    CHECK(end[0] < start[0] - 100.0f); // Towards the door (fling_dest -1061 985).
    const formats::Vec3 door_now = physics.body(door)->x;
    const float moved = std::hypot(door_now[0] - door_at[0], door_now[1] - door_at[1]);
    MESSAGE("door moved " << moved);
    CHECK(moved > 10.0f);

    // haunted_vase_1_1 (health 1, Ceramic/Break.wav): its shake particle
    // follows it until the shake ends, then lingers 5 s; flung, it breaks
    // on what it first strikes and is gone.
    const EntityId vase = w.find("haunted_vase_1_1").front();
    REQUIRE(physics.has(vase));
    w.take_attached_particles();
    w.fire_input(vase, "ShakeAndFling", "", kNoEntity, kNoEntity);
    w.advance(0.1);
    const auto attached = w.take_attached_particles();
    REQUIRE(attached.size() == 1);
    CHECK(attached[0].entity == vase);
    CHECK(!attached[0].detach);
    CHECK(attached[0].particle == "particles/Ethereal_Shake_Emitter.txt");
    w.fire_input(vase, "FlingNow", "", kNoEntity, kNoEntity);
    w.advance(0.1);
    const auto detached = w.take_attached_particles();
    REQUIRE(detached.size() == 1);
    CHECK(detached[0].detach);
    CHECK(detached[0].key == attached[0].key);
    CHECK(detached[0].linger == doctest::Approx(5.0f));
    bool broke = false;
    for (double t = 0; t < 4.0 && !broke; t += 0.05) {
        w.advance(0.05);
        broke = !w.entity(vase) || w.entity(vase)->removed();
    }
    CHECK(broke);
}

TEST_CASE("Haunted props integration: the Break input breaks one with health, and leaves one without") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sm_oceanhouse_2");
    World& w = session.world();
    w.advance(0.1);
    // CBreakableProp's input (vampire.dll 0x1018f720) calls the class's own
    // Break (0x10214010): haunted_vase_1_1 has health 1, goldplat1 none.
    const EntityId vase = w.find("haunted_vase_1_1").front();
    const EntityId plate = w.find("goldplat1").front();
    REQUIRE(w.fire_input(vase, "Break", "", kNoEntity, kNoEntity));
    REQUIRE(w.fire_input(plate, "Break", "", kNoEntity, kNoEntity));
    w.advance(0.1);
    CHECK(w.entity(vase)->removed());
    CHECK_FALSE(w.entity(plate)->removed());
}

TEST_CASE("Haunted props integration: the boiler room's breaker pops the rivets and lets the steam out") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sm_oceanhouse_2");
    World& w = session.world();
    Player& player = *w.player();
    // The breaker (BreakerBox, a prop_switch) shows the Boiler_Events_Trigger
    // brushes; walking into the third pops RivetC (Boiler_Event_C), whose
    // OnFling turns its steam on (Boiler_Steam1) and shows its hurt.
    const EntityId breaker = w.find("BreakerBox").front();
    player.teleport(w, {-1300.0f, 2498.0f, -340.0f});
    w.advance(0.2);
    REQUIRE(w.entity(breaker)->use(w, player.id()));
    w.advance(0.2);
    const EntityId steam = w.find("Boiler_Steam1").front();
    CHECK_FALSE(dynamic_cast<EnvParticle&>(*w.entity(steam)).on());
    const auto shown = w.find("Boiler_Events_Trigger");
    REQUIRE(shown.size() == 6);
    for (const EntityId t : shown) {
        CHECK_FALSE(w.entity(t)->hidden());
    }
    player.teleport(w, {-1312.0f, 2192.0f, -340.0f});
    bool on = false;
    for (int i = 0; i < 80 && !on; ++i) {
        w.update_touches(); // As the game does after the player moves.
        w.advance(0.05);
        on = dynamic_cast<EnvParticle&>(*w.entity(steam)).on();
    }
    CHECK(on);
    CHECK_FALSE(w.entity(w.find("Boiler_Steam1_Trigger").front())->hidden());

    // The breaker also enables trigger_steamevent, but nothing shows it
    // (StartHidden; the Unofficial Patch's breaker does:
    // docs/CONTENT_ISSUES.md), so in the shipped map it never fires.
    // logic_steamy, as it would: the env_steam steamgout on, shortened to
    // 80 and then 40 units, slowed, and puffed once more before it ends.
    const auto& gout = dynamic_cast<const EnvSteam&>(*w.entity(w.find("steamgout").front()));
    CHECK(w.entity(w.find("trigger_steamevent").front())->hidden());
    CHECK_FALSE(gout.on());
    w.fire_input(w.find("logic_steamy").front(), "Trigger", "", player.id(), kNoEntity);
    w.advance(0.5);
    CHECK(gout.on());
    CHECK(gout.value("JetLength") == "120");
    w.advance(4.0);
    CHECK(gout.value("JetLength") == "80");
    w.advance(2.0);
    CHECK(gout.value("JetLength") == "40");
    CHECK(gout.value("Speed") == "100");
    w.advance(4.0);
    CHECK_FALSE(gout.on());
}

TEST_CASE("Haunted props integration: the Blackout Room goes dark, then flickers up on the writing") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {});
    session.start("sm_oceanhouse_2");
    World& w = session.world();
    Player& player = *w.player();
    // The room's lights (style 53) start at pattern "a"; the map's
    // logic_auto fades them up to "m".
    w.advance(1.0);
    CHECK(w.light_style_on(53));
    CHECK(w.light_pattern(53) == "m");
    const EntityId writing = w.find("Get_Out").front();
    CHECK(w.entity(writing)->hidden());
    // In through the door: dark at once; the writing shows at 2 s and the
    // lights fade up into a flicker from 2.5 s.
    player.teleport(w, {1051.0f, 474.0f, 260.0f});
    w.update_touches();
    w.advance(0.05);
    CHECK(w.light_pattern(53) == "a");
    w.advance(2.1);
    CHECK_FALSE(w.entity(writing)->hidden());
    w.advance(1.5);
    CHECK(w.light_pattern(53) == "mmnmmommommnonmmonqnmmo");
    for (const auto& [input, count] : w.stats().unhandled_inputs) {
        CHECK_MESSAGE(input.find("Pattern") == std::string::npos, input);
    }
}

// la_hospital_1's barricades: stacked shelf boards (shelfsupport.mdl,
// health 1), most of them prop_dynamics, which break as the physics props
// do (CDynamicProp over CBreakableProp; docs/scripting/props.md#breaking).
TEST_CASE("Physics integration: env_physexplosion reaches what has a physics object, by its body target: "
          "sm_oceanhouse_2's elevator top breaks, sp_observatory_2's skylight glass shatters") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto load = [&](const char* map, formats::BspFile& bsp) {
        bsp = formats::parse_bsp(*fs.read(map));
        auto w = std::make_unique<World>(bsp);
        w->load_prop_collision(fs);
        w->set_files(&fs);
        w->start();
        w->advance(1.0);
        return w;
    };
    const auto named = [](World& w, std::string_view name, std::string_view cls) {
        for (const EntityId id : w.find_by_name(name)) {
            if (w.entity(id)->classname() == cls) {
                return id;
            }
        }
        return kNoEntity;
    };
    const auto middle = [](const World::PhysBlastTarget& t) {
        return formats::Vec3{(t.lo[0] + t.hi[0]) * 0.5f, (t.lo[1] + t.hi[1]) * 0.5f, (t.lo[2] + t.hi[2]) * 0.5f};
    };

    // The falling elevator's top (a prop_dynamic of health 5, parented to
    // elev_falling): its origin is 110 units from lowhole_explosion_5
    // (magnitude 50, no radius), but its middle, the body target, some 158
    // while the cage still hangs at the top (it falls later, by
    // ElevFall_Relay): reached, it takes 50 - 0.4 x 158, nothing, and stands.
    formats::BspFile ocean_bsp;
    std::unique_ptr<World> ocean = load("maps/sm_oceanhouse_2.bsp", ocean_bsp);
    EntityId top = kNoEntity;
    for (const EntityId id : ocean->find_by_class("prop_dynamic")) {
        if (ocean->entity(id)->value("model").ends_with("elevator_top.mdl")) {
            top = id;
        }
    }
    REQUIRE(top != kNoEntity);
    const EntityId hole = named(*ocean, "lowhole_explosion_5", "env_physexplosion");
    REQUIRE(hole != kNoEntity);
    const auto t = ocean->phys_blast_target(top);
    REQUIRE(t);
    CHECK_FALSE(t->npc);
    CHECK(distance(t->target, middle(*t)) < 0.001f); // CBaseEntity::BodyTarget: its middle.
    const float d = distance(t->target, ocean->entity(hole)->position());
    MESSAGE("the elevator top's middle is " << d << " units from the blast");
    CHECK(d > 125.0f);
    REQUIRE(ocean->fire_input(hole, "Explode", "", kNoEntity, kNoEntity));
    ocean->advance(0.1);
    CHECK_FALSE(ocean->entity(top)->removed());
    // What has no physics object is not reached (the explosion itself).
    CHECK_FALSE(ocean->phys_blast_target(hole));
    // A blast of the same magnitude 20 units from its middle (42 points)
    // breaks it, where OpenBL's reached only physics bodies before.
    const formats::Vec3 near{t->target[0], t->target[1], t->target[2] - 20.0f};
    const EntityId close = ocean->create({{"classname", "env_physexplosion"},
                                          {"magnitude", "50"},
                                          {"origin", std::to_string(near[0]) + " " + std::to_string(near[1]) + " " +
                                                         std::to_string(near[2])}});
    ocean->spawn(close);
    REQUIRE(ocean->fire_input(close, "Explode", "", kNoEntity, kNoEntity));
    ocean->advance(0.1);
    CHECK(ocean->entity(top)->removed());

    // The werewolf's leap through the first skylight: its relay hides the
    // skylight, breaks its frame and sets off skylight_1_boom (magnitude
    // 200, radius 100) just under the glass, an unnamed func_breakable_surf
    // of health 5 that nothing else breaks.
    formats::BspFile obs_bsp;
    std::unique_ptr<World> obs = load("maps/sp_observatory_2.bsp", obs_bsp);
    EntityId glass = kNoEntity;
    for (const EntityId id : obs->find_by_class("func_breakable_surf")) {
        if (obs->entity(id)->value("model") == "*137") {
            glass = id;
        }
    }
    REQUIRE(glass != kNoEntity);
    REQUIRE(glass_panes(*obs, glass));
    CHECK_FALSE(glass_panes(*obs, glass)->broken);
    REQUIRE(obs->phys_blast_target(glass));
    const EntityId relay = obs->find_by_name("skylight_1_relay").front();
    REQUIRE(obs->fire_input(relay, "Trigger", "", kNoEntity, kNoEntity));
    obs->advance(0.2);
    REQUIRE(glass_panes(*obs, glass));
    CHECK(glass_panes(*obs, glass)->broken);
    // The stairs' func_breakable (health 1) is within the blasts' gathering
    // sphere but its middle is past their radius: shardboom_1 leaves it.
    const EntityId stairs = obs->find_by_name("breakable_stairs_brush_2").front();
    const auto st = obs->phys_blast_target(stairs);
    REQUIRE(st);
    const EntityId shard = named(*obs, "shardboom_1", "env_physexplosion");
    REQUIRE(shard != kNoEntity);
    CHECK(distance(st->target, obs->entity(shard)->position()) > 256.0f);
    REQUIRE(obs->fire_input(shard, "Explode", "", kNoEntity, kNoEntity));
    obs->advance(0.2);
    CHECK_FALSE(obs->entity(stairs)->removed());
}

TEST_CASE("Physics integration: la_hospital_1's boarded doorways, prop_dynamics with health, break into their gibs") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/la_hospital_1.bsp"));
    const auto load = [&] {
        auto w = std::make_unique<World>(bsp);
        w->load_prop_collision(fs);
        w->set_files(&fs);
        w->start();
        return w;
    };
    std::unique_ptr<World> world = load();
    world->advance(1.0);
    // An unnamed board of the upstairs barricade, and a health-less bed.
    EntityId board = kNoEntity, bed = kNoEntity;
    for (const EntityId id : world->find_by_class("prop_dynamic")) {
        const Entity& e = *world->entity(id);
        if (e.value("model").ends_with("shelfsupport.mdl") && e.targetname().empty() && e.number("health") == 1 &&
            distance(e.origin(), {344.0f, -1400.0f, 49.0f}) < 1.0f) {
            board = id;
        }
        if (e.value("model").ends_with("bed2.mdl") && e.number("health") == 0) {
            bed = id;
        }
    }
    REQUIRE(board != kNoEntity);
    REQUIRE(bed != kNoEntity);
    CHECK(world->entity(board)->breakable());
    CHECK_FALSE(world->entity(bed)->breakable());
    // It stands in the way: a line across its middle meets it.
    const auto box = world->prop_box(board);
    REQUIRE(box);
    const formats::Vec3 mid{(box->first[0] + box->second[0]) * 0.5f, (box->first[1] + box->second[1]) * 0.5f,
                            (box->first[2] + box->second[2]) * 0.5f};
    const auto across = [&](World& w) {
        return w.trace({mid[0] - 40.0f, mid[1], mid[2]}, {mid[0] + 40.0f, mid[1], mid[2]}, {0, 0, 0}, {0, 0, 0},
                       contents::Solid, kNoEntity);
    };
    REQUIRE(across(*world).entity == static_cast<std::int32_t>(board));
    // The bed takes no damage (only its events).
    CHECK_FALSE(world->damage(bed, {1.0f, damage_bits::Club, mid, kNoEntity}));
    CHECK_FALSE(world->entity(bed)->removed());
    // Given more health, a blow of 2 leaves it standing with 3, and so it
    // is saved and loaded.
    REQUIRE(world->fire_input(board, "SetHealth", "5", kNoEntity, kNoEntity));
    REQUIRE(world->damage(board, {2.0f, damage_bits::Club, mid, kNoEntity}));
    world->advance(0.1);
    CHECK_FALSE(world->entity(board)->removed());
    formats::KvNode saved;
    world->save_state(saved);
    world = load();
    world->load_state(saved);
    // A blow of 3 breaks it, a moment later: gone, its gibs in its place
    // (prop_physics of shelfsupportp1, p2 and gibs a to d), the way open.
    const std::size_t before = world->entity_count();
    REQUIRE(world->damage(board, {3.0f, damage_bits::Club, mid, kNoEntity}));
    CHECK_FALSE(world->entity(board)->breakable());
    world->advance(0.1);
    CHECK(world->entity(board)->removed());
    std::size_t gibs = 0;
    for (EntityId id = static_cast<EntityId>(before); id < world->entity_count(); ++id) {
        const Entity& e = *world->entity(id);
        if (e.classname() == "prop_physics" && e.value("model").find("fishmarket/shelfsupport") != std::string::npos) {
            ++gibs;
            CHECK(distance(e.origin(), mid) < 64.0f);
        }
    }
    CHECK(gibs >= 2);
    MESSAGE(gibs << " gibs");
    CHECK(across(*world).entity != static_cast<std::int32_t>(board));
    // The button's Break takes the two named "boards" away whatever their health.
    const auto boards = world->find_by_name("boards");
    REQUIRE(boards.size() == 2);
    REQUIRE(world->fire_input(boards.front(), "Break", "", kNoEntity, kNoEntity));
    REQUIRE(world->fire_input(boards.back(), "Break", "", kNoEntity, kNoEntity));
    for (const EntityId id : boards) {
        CHECK(world->entity(id)->removed());
    }
}

TEST_CASE("Physics integration: the Society's cave cages swing under their thrusters, a push of two seconds each "
          "time the map's timer says Activate") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/sp_soc_3.bsp"));
    World world(bsp);
    world.load_prop_collision(fs);
    world.set_files(&fs);
    world.start();
    PhysicsProps& physics = world.physics();
    const EntityId cage = world.find_by_name("cage1").front();
    REQUIRE(physics.body(cage));
    const PhysicsProps::Body& b = *physics.body(cage);
    // The thrusters start on (spawnflag 1) for their two seconds: the cage
    // is pushed along the thruster's yaw of 232 degrees (down both axes),
    // by 3 units a second each second (spawnflag 16: whatever it weighs).
    const formats::Vec3 hung = b.x;
    world.advance(1.0);
    const float along = b.v[0] * std::cos(232.0f * 0.017453292f) + b.v[1] * std::sin(232.0f * 0.017453292f);
    CHECK(along > 0.5f);
    CHECK(along < 6.0f);
    // It hangs from its ball socket 312 units over it: it swings out, no
    // further off the socket. The map's timer says Activate every 4 seconds,
    // near the time of the cage's swing: the pushes add up to a sway of some
    // units each way that goes on as long as the timer does.
    const formats::Vec3 socket{476, -764, 332};
    const float reach = distance(hung, socket);
    float low = 0, high = 0;
    for (int i = 0; i < 240; ++i) {
        world.advance(0.25);
        if (i >= 160) {
            const float off = (b.x[0] - hung[0]) * std::cos(232.0f * 0.017453292f) + (b.x[1] - hung[1]) * std::sin(232.0f * 0.017453292f);
            low = std::min(low, off);
            high = std::max(high, off);
            CHECK_FALSE(b.asleep);
        }
    }
    CHECK(distance(b.x, socket) == doctest::Approx(reach).epsilon(0.02));
    MESSAGE("the cage sways from " << low << " to " << high << " units along its thruster");
    CHECK(high - low > 3.0f);
    CHECK(high - low < 40.0f);
    // Deactivate stops a push under way; Activate while one is on changes nothing.
    const auto thrusters = world.find_by_name("cageimpact_1");
    REQUIRE(thrusters.size() == 2);
    world.fire_input(thrusters[0], "Activate", "", kNoEntity, kNoEntity);
    world.advance(0.1);
    REQUIRE(world.entity(thrusters[0])->next_think());
    world.fire_input(thrusters[0], "Activate", "", kNoEntity, kNoEntity);
    world.fire_input(thrusters[0], "Deactivate", "", kNoEntity, kNoEntity);
    world.advance(0.1);
    CHECK_FALSE(world.entity(thrusters[0])->next_think());
    // A save in the middle of a push goes on pushing, and stops at the same time.
    world.fire_input(thrusters[0], "Activate", "", kNoEntity, kNoEntity);
    world.advance(0.5);
    formats::KvNode saved;
    saved.is_block = true;
    world.save_state(saved);
    World again(bsp);
    again.load_prop_collision(fs);
    again.set_files(&fs);
    again.start();
    again.load_state(saved);
    REQUIRE(again.entity(thrusters[0])->next_think());
    again.advance(2.0);
    world.advance(2.0);
    CHECK_FALSE(again.entity(thrusters[0])->next_think());
    CHECK_FALSE(world.entity(thrusters[0])->next_think());
}

TEST_CASE("Physics integration: ch_temple_2's vases open its plates, its bar comes off the doors, its traps strike") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const auto bsp = formats::parse_bsp(*fs.read("maps/ch_temple_2.bsp"));
    World world(bsp);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.set_files(&fs);
    world.load_prop_collision(fs);
    world.start();
    Player& player = world.spawn_player();
    PhysicsProps& physics = world.physics();
    int opened = 0, closed = 0, unlocked = 0;
    world.set_trace([&](const TraceEntry& e) {
        opened += e.target == "temple2_pressureplate_1" && e.input == "Open";
        closed += e.target == "temple2_pressureplate_1" && e.input == "Close";
        unlocked += e.target == "fr_door01" && e.input == "Unlock";
    });
    const auto step = [&](const UserCommand& cmd, int ticks) {
        for (int i = 0; i < ticks; ++i) {
            player.move(world, cmd, 1.0f / 60.0f);
            world.advance(1.0 / 60.0);
        }
    };
    const auto walk = [&](const formats::Vec3& from, float yaw, int ticks) {
        REQUIRE(player.teleport(world, from));
        UserCommand cmd;
        cmd.yaw = yaw;
        cmd.forward = 1;
        step(cmd, ticks);
    };
    const UserCommand still;
    step(still, 60);

    // CPushable's own mass and damping, on every one of them.
    const std::vector<EntityId> pushables = world.find_by_class("func_pushable");
    REQUIRE(pushables.size() == 7);
    const EntityId vase = world.find_by_name("Pushable_3").front(), bar = world.find_by_name("Barracade_Bar").front();
    REQUIRE(physics.has(vase));
    REQUIRE(physics.has(bar));
    CHECK(physics.body(vase)->mass == doctest::Approx(60.0f));
    CHECK(physics.body(vase)->damping == doctest::Approx(10.0f));
    CHECK(physics.body(vase)->rot_damping == doctest::Approx(10.0f));
    CHECK(physics.body(bar)->mass == doctest::Approx(100.0f));

    // Pushed west, then south onto the plate: the vase on it goes along, the
    // two never strike each other, and its weight (60 kg over 25) opens it.
    for (int i = 0; i < 20 && physics.body(vase)->x[0] > 180.0f; ++i) {
        walk({physics.body(vase)->x[0] + 42.0f, -2320, -130}, 180.0f, 6);
    }
    CHECK(physics.body(vase)->x[0] == doctest::Approx(176.0f).epsilon(0.04));
    step(still, 30);
    CHECK(opened == 0);
    const float started = physics.body(vase)->x[1];
    walk({physics.body(vase)->x[0], -2275, -130}, -90.0f, 30);
    const float early = physics.body(vase)->x[1];
    {
        // As fast at 300 frames a second as at 60.
        UserCommand cmd;
        cmd.yaw = -90.0f;
        cmd.forward = 1;
        step(cmd, 30);
        const float at_60 = early - physics.body(vase)->x[1], half = physics.body(vase)->x[1];
        for (int i = 0; i < 150; ++i) {
            player.move(world, cmd, 1.0f / 300.0f);
            world.advance(1.0 / 300.0);
        }
        CHECK(started - early > 10.0f);
        CHECK(at_60 > 30.0f);
        CHECK(half - physics.body(vase)->x[1] == doctest::Approx(at_60).epsilon(0.1));
        for (int i = 0; i < 90 && physics.body(vase)->x[1] > -2456.0f; ++i) {
            step(cmd, 1);
        }
    }
    step(still, 120);
    CHECK(physics.body(vase)->x[1] == doctest::Approx(-2464.0f).epsilon(0.008));
    CHECK(physics.body(vase)->x[2] == doctest::Approx(-124.0f).epsilon(0.03));
    CHECK(opened >= 1);
    CHECK(closed == 0);

    // The player on the plate counts as well; off it, it closes again.
    const auto filter = world.find_by_name("mass_filter");
    REQUIRE(filter.size() == 1);
    CHECK(passes_filter(world, "mass_filter", player.id()));
    CHECK(passes_filter(world, "mass_filter", vase));
    CHECK_FALSE(passes_filter(world, "mass_filter", filter.front())); // (No physics object.)

    // The bar across the doors: damped so that nothing moves it, not even its
    // own weight, until the hand takes it (113 kg at Strength 3).
    const formats::Vec3 hung = physics.body(bar)->x;
    physics.push(bar, hung, {0, 100.0f * 200.0f, 0});
    step(still, 60);
    CHECK(distance(physics.body(bar)->x, hung) < 0.1f);
    REQUIRE(player.teleport(world, {0, 60, -130}));
    CHECK(unlocked == 0);
    CHECK_FALSE(physics.grab(world, bar, hung));
    player.character()->set("Strength", 3);
    REQUIRE(physics.grab(world, bar, hung));
    UserCommand back;
    back.yaw = -90.0f;
    back.forward = -1;
    step(back, 40);
    physics.drop(world);
    step(still, 60);
    CHECK(distance(physics.body(bar)->x, hung) > 40.0f);
    CHECK(physics.body(bar)->x[2] < hung[2] - 20.0f);
    CHECK(unlocked >= 1);

    // The first trap: stepped on (no press of a key), 0.3 s later its panels
    // break and the spikes shoot out through them in the same frame.
    const EntityId button = world.find_by_name("Button_Trap_1").front();
    CHECK_FALSE(world.entity(button)->can_use());
    const EntityId spikes = world.find_by_name("spikesA1").front();
    const float before = physics.body(spikes)->x[0];
    CHECK(player.character()->current("Health") == 0);
    walk({0, -560, 9}, 90.0f, 25);
    CHECK(physics.body(spikes)->x[0] == doctest::Approx(before).epsilon(0.01));
    float out = before;
    for (int i = 0; i < 30; ++i) {
        step(still, 1);
        out = std::max(out, physics.has(spikes) ? physics.body(spikes)->x[0] : out);
    }
    CHECK(out > before + 40.0f);
    CHECK(player.character()->current("Health") > 0); // (Damage taken.)
}

namespace {

// Whether any of an item's hull, looked at all over its faces, lies deeper
// than `slack` in something that stands still.
bool sunk(const World& world, const vfs::GameFileSystem& fs, EntityId id, float slack) {
    constexpr std::int32_t kStops = contents::Solid | contents::Window | contents::Grate | contents::Moveable;
    const PhysicsProps::Body* b = world.physics().body(id);
    std::string path(world.entity(id)->value("model"));
    path.replace(path.size() - 4, 4, ".phy");
    const formats::PhyFile phy = formats::parse_phy(*fs.read(path));
    const auto inside = [&](const formats::Vec3& p) {
        return world.trace(p, p, {0, 0, 0}, {0, 0, 0}, kStops, id).start_solid;
    };
    for (const auto& solid : phy.solids) {
        for (const auto& piece : solid.pieces) {
            for (const auto& t : piece.triangles) {
                const auto &u = piece.vertices[t[0]], &v = piece.vertices[t[1]], &w = piece.vertices[t[2]];
                for (int i = 0; i <= 12; ++i) {
                    for (int j = 0; i + j <= 12; ++j) {
                        formats::Vec3 p{};
                        for (std::size_t k = 0; k < 3; ++k) {
                            p[k] = u[k] + (v[k] - u[k]) * static_cast<float>(i) / 12.0f +
                                   (w[k] - u[k]) * static_cast<float>(j) / 12.0f - b->com[k];
                        }
                        p = PhysicsProps::point(*b, p);
                        bool deep = inside(p);
                        for (int k = 0; k < 6 && deep; ++k) {
                            formats::Vec3 q = p;
                            q[static_cast<std::size_t>(k / 2)] += k % 2 != 0 ? slack : -slack;
                            deep = inside(q);
                        }
                        if (deep) {
                            return true;
                        }
                    }
                }
            }
        }
    }
    return false;
}

} // namespace

// The owner's report: dropped items ended up inside stairs and under glass
// floors. Until 2027-01-01 an item was laid flat where a small box came down,
// through windows, its ends in whatever was there.
TEST_CASE("Physics integration: a dropped item is thrown, tumbles and comes to rest on stairs and on glass, inside nothing") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const char* const kinds[] = {"item_w_katana", "item_w_remington_m_700", "item_w_fireaxe", "item_w_ithaca_m_37",
                                 "item_w_thirtyeight", "item_w_tire_iron", "item_w_baseball_bat", "item_w_knife"};
    const auto drop_all = [&](const char* map, const std::vector<formats::Vec3>& spots, float lowest_z) {
        auto session = std::make_unique<game::Session>(fs, game::SessionOptions{});
        session->start(map);
        World& world = session->world();
        Player& player = world.spawn_player();
        std::vector<EntityId> dropped;
        std::vector<formats::Vec3> from;
        for (std::size_t i = 0; i < std::size(kinds) * 2; ++i) {
            player.teleport(world, spots[i % spots.size()]);

            const EntityId id = world.drop_item(kinds[i % std::size(kinds)], player.id(), 3);
            REQUIRE(id != kNoEntity);
            REQUIRE(world.physics().has(id));
            CHECK(world.physics().debris(id)); // Nobody is held up by it.
            CHECK(world.entity(id)->value("rounds") == "3");
            CHECK_FALSE(world.physics().body(id)->asleep);
            const auto& v = world.physics().body(id)->v;
            CHECK(length_of(v) >= 63.9f); // 0x10252910: RandomFloat(64, 128).
            CHECK(length_of(v) <= 128.1f);
            dropped.push_back(id);
            from.push_back(player.feet());
        }
        world.physics().advance(world, 8.0);
        for (std::size_t i = 0; i < dropped.size(); ++i) {
            const Entity& e = *world.entity(dropped[i]);
            INFO(map << ": " << e.classname() << " from " << from[i][0] << " " << from[i][1] << " " << from[i][2] << " to "
                     << e.position()[0] << " " << e.position()[1] << " " << e.position()[2]);
            CHECK(world.physics().body(dropped[i])->asleep);
            CHECK(e.position()[2] > lowest_z);
            CHECK(distance(e.position(), from[i]) > 1.0f);
            CHECK_FALSE(sunk(world, fs, dropped[i], 0.75f));
            // Picked up, not lifted: its picture and name by the crosshair,
            // not the hand (the owner's report).
            CHECK_FALSE(world.grab_prop(dropped[i]));
            const auto icon = world.use_icon(dropped[i]);
            REQUIRE(icon);
            const formats::ItemDef& def = world.rules()->item_defs.at(std::string(e.classname()));
            CHECK(icon->material == def.sprite);
            CHECK(icon->label == def.print_name);
            CHECK(icon->highlight == "highlights/weapon");
        }
        // Kept by a save where they lie, asleep.
        const formats::Vec3 lay = world.entity(dropped[0])->position();
        formats::KvNode state;
        world.save_state(state);
        session.reset(); // (One Python host at a time.)
        game::Session again(fs, {});
        again.start(map);
        again.world().load_state(state);
        const Entity* e = again.world().entity(dropped[0]);
        REQUIRE(e);
        CHECK(e->classname() == kinds[0]);
        CHECK(distance(e->position(), lay) < 0.01f);
        REQUIRE(again.world().physics().has(dropped[0]));
        CHECK(again.world().physics().body(dropped[0])->asleep);
        // Picked up, its body goes.
        Player& p = *again.world().player();
        p.character()->items.erase(kinds[0]);
        CHECK(again.world().entity(dropped[0])->use(again.world(), p.id()));
        CHECK_FALSE(again.world().physics().has(dropped[0]));
    };
    // ch_temple_1: the short flight (steps 8 to 9 units high, z -243 to -157)
    // and the floor at its foot, where blades slide to (friction 0.1).
    drop_all("ch_temple_1", {{0, 4850, -200}, {40, 4890, -180}, {-50, 4920, -160}}, -262.0f);
    // ch_dragon_1: panes of glass one unit thick, z 303 to 304, flush in the upper floor.
    drop_all("ch_dragon_1", {{-150, 282, 305}, {-160, 270, 305}, {-145, 165, 305}, {-155, 30, 305}}, 300.0f);
}

// The owner's report: the Sheriff's blade, which the Unofficial Patch shows
// when he falls, hung 100 units over the roof.
TEST_CASE("Physics integration: a map's item shown high in the air falls; one that lies there from the start stays") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/la_ventruetower_3.bsp"));
    for (const auto& e : formats::parse_bsp_entity_pairs(R"(
{ "classname" "item_w_katana" "targetname" "blade" "StartHidden" "1" "origin" "-20 900 300" }
{ "classname" "item_w_katana" "targetname" "other" "origin" "60 900 300" }
)")) {
        bsp.entity_pairs.push_back(e);
    }
    World world(bsp);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    world.spawn_player();
    world.advance(0.5);
    const auto z = [&](const char* name) { return world.abs_origin(world.find_by_name(name).front())[2]; };
    CHECK(z("blade") == doctest::Approx(300));
    world.queue_input("blade", "ScriptUnhide", "", 0, kNoEntity, kNoEntity);
    for (int i = 0; i < 10; ++i) {
        world.advance(1.0 / 60.0);
    }
    // Saved as it falls, and loaded: it falls on.
    formats::KvNode saved;
    world.save_state(saved);
    World again(bsp);
    again.set_files(&fs);
    again.set_rules(&rules);
    again.start();
    again.spawn_player();
    again.load_state(saved);
    for (int i = 0; i < 180; ++i) {
        again.advance(1.0 / 60.0);
    }
    const float landed = again.abs_origin(again.find_by_name("blade").front())[2];
    CHECK(landed < 225.0f);
    CHECK(landed > 200.0f);
    for (int i = 0; i < 180; ++i) {
        world.advance(1.0 / 60.0);
    }
    CHECK(z("blade") < 225.0f); // The roof is at 208.
    CHECK(z("blade") > 200.0f);
    CHECK(z("other") == doctest::Approx(300));
    Entity* blade = world.entity(world.find_by_name("blade").front());
    Character& c = *world.player()->character();
    c.items.erase("item_w_katana");
    CHECK(blade->use(world, world.player()->id()));
    CHECK(c.items["item_w_katana"] == 1);

    // Ming Xiao's key turns on a stand shown by the same output: it stays.
    const formats::BspFile temple = formats::parse_bsp(*fs.read("maps/ch_temple_4.bsp"));
    World hall(temple);
    hall.set_files(&fs);
    hall.set_rules(&rules);
    hall.start();
    hall.spawn_player();
    hall.advance(0.1);
    hall.queue_input("logic_key_spawn", "Trigger", "", 0, kNoEntity, kNoEntity);
    for (int i = 0; i < 60; ++i) {
        hall.advance(1.0 / 60.0);
    }
    const EntityId key = hall.find_by_name("key").front();
    CHECK_FALSE(hall.entity(key)->hidden());
    CHECK(hall.abs_origin(key)[2] == doctest::Approx(-400));
}
