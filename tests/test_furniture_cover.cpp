#include "openbl/game/furniture_cover.hpp"

#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/wall_cover.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/cover_hint.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/physics.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

using namespace openbl;
using formats::Vec3;
using game::WallCover;

namespace {

constexpr float kFrame = 1.0f / 60.0f;
constexpr const char* kCrate = "models/scenery/structural/warehouse/break_crate.mdl"; // 37 units each way.

// sp_tutorial_1: a thug with a .38, the player 350 to 500 units off over open
// floor, no cover hint enabled, and a crate a little way off his line to them.
struct Fight {
    vfs::GameFileSystem fs;
    sim::Rules rules;
    formats::BspFile bsp;
    std::unique_ptr<sim::World> world;
    sim::Player* player = nullptr;
    sim::EntityId thug = sim::kNoEntity, crate = sim::kNoEntity;
    Vec3 at{}, way{}; // The thug's feet; to the player.
    float yaw = 0;
    bool placed = false;

    explicit Fight(const std::filesystem::path& dir, int mass = 100, const char* model = kCrate)
        : fs(dir), rules(sim::Rules::load(fs)), bsp(formats::parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"))) {
        world = std::make_unique<sim::World>(bsp);
        world->set_rules(&rules);
        world->set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world->set_files(&fs);
        crate = world->create({{"classname", "prop_physics"}, {"model", model}, {"origin", "0 0 0"},
                               {"override_mass", std::to_string(mass)}});
        world->load_prop_collision(fs);
        world->start();
        player = &world->spawn_player();
        world->advance(0.1);
        std::vector<Vec3> from; // Where the thug may stand.
        for (sim::EntityId id = 0; id < world->entity_count(); ++id) {
            if (dynamic_cast<const sim::CoverHint*>(world->entity(id))) {
                from.push_back(world->entity(id)->position());
                world->fire_input(id, "DisableHint", {}, sim::kNoEntity, sim::kNoEntity);
            }
        }
        thug = world->find_by_name("thug_3").at(0);
        world->fire_input(thug, "ScriptUnhide", {}, sim::kNoEntity, sim::kNoEntity);
        from.insert(from.begin(), world->entity(thug)->position());
        for (std::size_t i = 0; i < from.size() && !placed; ++i) {
            placed = open_from(from[i]);
        }
        if (placed) {
            world->entity(thug)->place(*world, at, yaw);
            put(110.0f, 60.0f);
            sim::UserCommand look;
            look.yaw = yaw + 180.0f;
            player->move(*world, look, kFrame);
        }
    }
    // The thug at `start`, and the player where he sees them over open floor.
    bool open_from(const Vec3& start) {
        const sim::Trace floor = world->trace({start[0], start[1], start[2] + 20}, {start[0], start[1], start[2] - 40},
                                              {-13, -13, 0}, {13, 13, 72}, sim::contents::Solid, thug);
        if (floor.start_solid || floor.fraction >= 1.0f) {
            return false;
        }
        at = floor.end;
        for (float r = 550.0f; r >= 400.0f; r -= 50.0f) {
            for (yaw = 0.0f; yaw < 360.0f; yaw += 15.0f) {
                way = {std::cos(yaw / 57.29578f), std::sin(yaw / 57.29578f), 0};
                const Vec3 to{at[0] + r * way[0], at[1] + r * way[1], at[2]};
                if (world->trace({at[0], at[1], at[2] + 40}, {to[0], to[1], to[2] + 40}, {-16, -16, -20}, {16, 16, 30},
                                 sim::contents::Solid | sim::contents::Moveable, thug).fraction >= 1.0f &&
                    room(110.0f, 60.0f) && player->teleport(*world, to)) {
                    return true;
                }
            }
        }
        return false;
    }
    Vec3 point(float along, float aside) const {
        return {at[0] + way[0] * along - way[1] * aside, at[1] + way[1] * along + way[0] * aside, at[2]};
    }
    bool room(float along, float aside) const {
        const Vec3 p = point(along, aside);
        return world->trace({at[0], at[1], at[2] + 30}, {p[0], p[1], p[2] + 30}, {-30, -30, -20}, {30, 30, 40},
                            sim::contents::Solid | sim::contents::Moveable, thug).fraction >= 1.0f;
    }
    // The crate square to the thug's way, `along` it and `aside` to its left, set down.
    void put(float along, float aside) {
        Vec3 p = point(along, aside);
        sim::Entity* e = world->entity(crate);
        e->place(*world, {p[0], p[1], p[2] + 20.0f}, yaw);
        world->physics().sync(*world, crate);
        const Vec3 x = world->physics().body(crate)->x, o = e->position();
        e->place(*world, {p[0] + o[0] - x[0], p[1] + o[1] - x[1], o[2]}, yaw);
        world->physics().sync(*world, crate);
        world->physics().wake(crate);
        for (int i = 0; i < 90; ++i) {
            world->advance(kFrame);
        }
    }
};

} // namespace

TEST_CASE("Furniture cover integration: what counts, and the place behind it") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Fight s(*dir);
    REQUIRE(s.placed);
    REQUIRE(game::is_furniture(*s.world, s.crate));
    const auto spot = game::behind_furniture(*s.world, s.crate, s.yaw + 20.0f, 13.0f, s.thug);
    REQUIRE(spot);
    CHECK(spot->low()); // 37 units tall: low down behind it.
    CHECK(spot->top > 34.0f);
    CHECK(spot->top < 40.0f);
    CHECK(std::abs(std::remainder(spot->yaw - s.yaw, 90.0f)) < 3.0f); // Square to its side.
    const Vec3 x = s.world->physics().body(s.crate)->x;
    CHECK((spot->feet[0] - x[0]) * s.way[0] + (spot->feet[1] - x[1]) * s.way[1] < -30.0f); // The far side of it.
    const Vec3 eye = s.player->eye();
    CHECK(game::furniture_hides(*s.world, *spot, eye, s.thug));
    // The way there: straight from behind it, round the corner from its front.
    auto way = *spot;
    CHECK(game::way_behind(*s.world, way, s.at, 13.0f));
    CHECK(way.round.empty());
    CHECK(game::way_behind(*s.world, way, s.point(150.0f, 40.0f), 13.0f));
    CHECK(way.round.size() == 2);
    CHECK(game::way_behind(*s.world, way, s.point(110.0f, 0.0f), 13.0f));
    CHECK(way.round.size() == 1); // From beside it.
    // Not from one on its other side, where the thug stands.
    CHECK_FALSE(game::furniture_hides(*s.world, *spot, {s.at[0], s.at[1], s.at[2] + 64.0f}, s.thug));
    CHECK(game::furniture_holds(*s.world, *spot));
    s.world->physics().set_velocity(s.crate, {s.way[0] * 150.0f, s.way[1] * 150.0f, 40.0f}, {});
    s.world->advance(kFrame);
    CHECK_FALSE(game::is_furniture(*s.world, s.crate)); // On the move.
    for (int i = 0; i < 60; ++i) {
        s.world->advance(kFrame);
    }
    CHECK_FALSE(game::furniture_holds(*s.world, *spot));

    Fight light(*dir, 30);
    REQUIRE(light.placed);
    CHECK_FALSE(game::is_furniture(*light.world, light.crate));
    Fight thin(*dir, 100, "models/scenery/trash/barrels/barrela.mdl"); // 26 units across.
    REQUIRE(thin.placed);
    CHECK(game::is_furniture(*thin.world, thin.crate));
    CHECK_FALSE(game::behind_furniture(*thin.world, thin.crate, thin.yaw, 13.0f, thin.thug));
}

TEST_CASE("Furniture cover integration: a gunman beside a crate goes round its corner") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Fight s(*dir);
    REQUIRE(s.placed);
    // He stands ahead of it, a little to its side.
    s.world->entity(s.thug)->place(*s.world, s.point(150.0f, 20.0f), s.yaw);
    game::NpcCombat combat(s.fs);
    combat.reset(game::NavGraph::load(s.fs, "sp_tutorial_1"));
    game::NpcActions actions(s.fs);
    combat.set_player_gun(true);
    std::mt19937 rng(5);
    combat.provoke(*s.world, s.thug);
    float in_at = -1;
    for (int i = 1; i <= 60 * 15 && in_at < 0; ++i) {
        const float t = static_cast<float>(i) / 60.0f;
        s.world->advance(kFrame);
        combat.update(*s.world, actions, *s.player, t, rng);
        combat.take_log();
        actions.update(*s.world, t);
        if (combat.in_cover(s.thug)) {
            in_at = t;
        }
    }
    MESSAGE("in cover at " << in_at << " s");
    REQUIRE(in_at > 0);
    CHECK(combat.cover_hint(s.thug) == s.crate);
    CHECK(game::furniture_hides(*s.world, *game::behind_furniture(*s.world, s.crate, s.yaw, 13.0f, s.thug), s.player->eye(), s.thug));
}

TEST_CASE("Furniture cover integration: a gunman crouches behind a crate, and leaves when it is moved") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Fight s(*dir);
    REQUIRE(s.placed);
    const Vec3 before = s.world->physics().body(s.crate)->x;
    game::NpcCombat combat(s.fs);
    combat.reset(game::NavGraph::load(s.fs, "sp_tutorial_1"));
    game::NpcActions actions(s.fs);
    combat.set_player_gun(true);
    std::mt19937 rng(5);
    REQUIRE(combat.armed(*s.world, s.thug));
    combat.provoke(*s.world, s.thug);
    std::map<std::string, int> said;
    float in_at = -1, left_at = -1, moved_at = -1;
    int hidden = 0;
    for (int i = 1; i <= 60 * 30; ++i) {
        const float t = static_cast<float>(i) / 60.0f;
        s.world->advance(kFrame);
        combat.update(*s.world, actions, *s.player, t, rng);
        for (const std::string& line : combat.take_log()) {
            for (const char* what : {"takes cover behind", "is in cover", "fires from cover", "leaves its cover"}) {
                if (line.find(what) != std::string::npos) {
                    ++said[what];
                    if (std::string_view(what) == "is in cover" && in_at < 0) {
                        in_at = t;
                        MESSAGE(t << " s: " << line);
                    }
                    if (std::string_view(what) == "leaves its cover" && left_at < 0) {
                        left_at = t;
                    }
                }
            }
        }
        actions.update(*s.world, t);
        hidden += combat.in_cover(s.thug) && !combat.out_of_cover(s.thug);
        if (moved_at < 0 && said["fires from cover"] >= 2) {
            CHECK(left_at < 0);
            CHECK(combat.cover_hint(s.thug) == s.crate);
            const Vec3 x = s.world->physics().body(s.crate)->x;
            CHECK(std::hypot(x[0] - before[0], x[1] - before[1]) < 3.0f); // He did not push it.
            s.world->physics().set_velocity(s.crate, {-s.way[1] * 200.0f, s.way[0] * 200.0f, 60.0f}, {});
            moved_at = t;
        }
        if (left_at > 0) {
            break;
        }
    }
    MESSAGE("thug from " << s.at[0] << " " << s.at[1] << " " << s.at[2] << ", yaw " << s.yaw << ", crate " << before[0] << " "
                       << before[1] << ", player " << s.player->feet()[0] << " " << s.player->feet()[1]);
    MESSAGE("in cover at " << in_at << " s, crate moved at " << moved_at << " s, left at " << left_at << " s; hidden "
                           << hidden << " frames");
    CHECK(said["takes cover behind"] >= 1);
    CHECK(in_at > 0);
    CHECK(hidden > 0);
    REQUIRE(moved_at > 0);
    CHECK(left_at >= moved_at);
    CHECK(left_at < moved_at + 1.0f);
}

TEST_CASE("Furniture cover integration: the player finds the place behind a crate they look over") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Fight s(*dir);
    REQUIRE(s.placed);
    const Vec3 behind = s.point(50.0f, 60.0f);
    const auto spot = game::find_furniture_cover(*s.world, s.player->id(), behind, s.yaw, WallCover::kReach);
    REQUIRE(spot);
    CHECK(spot->prop == s.crate);
    CHECK(std::hypot(spot->feet[0] - behind[0], spot->feet[1] - behind[1]) < 40.0f);
    // Looking away from it, or from its other side, there is none here.
    CHECK_FALSE(game::find_furniture_cover(*s.world, s.player->id(), behind, s.yaw + 180.0f, WallCover::kReach));
    CHECK_FALSE(game::find_furniture_cover(*s.world, s.player->id(), s.point(250.0f, 60.0f), s.yaw, WallCover::kReach));
}

TEST_CASE("Furniture cover: down behind it, up for the shot, left when it goes") {
    const game::CoverTrace open = [](const Vec3&, const Vec3&, const Vec3&, const Vec3&, bool) { return game::CoverHit{}; };
    for (const bool low : {false, true}) {
        CAPTURE(low);
        game::CoverSpot spot;
        spot.feet = {30, 0, 0};
        spot.over = true;
        spot.low = low;
        WallCover cover;
        WallCover::Controls c;
        c.seconds = kFrame;
        cover.take(spot, c.feet, 0.0f);
        const auto run = [&](float seconds) {
            for (float t = 0; t < seconds; t += kFrame) {
                if (!cover.update(c, open)) {
                    return false;
                }
                c.feet[0] += cover.drive()[0] * kFrame;
                c.feet[1] += cover.drive()[1] * kFrame;
            }
            return true;
        };
        REQUIRE(run(1.0f));
        CHECK(cover.step() == WallCover::Step::Hidden);
        CHECK(cover.lean()[2] == doctest::Approx(low ? -WallCover::kDownLow : -WallCover::kDownHalf));
        c.out = true;
        c.yaw = 40.0f;
        REQUIRE(run(0.4f));
        CHECK(cover.may_fire());
        CHECK(cover.lean()[2] == doctest::Approx(-WallCover::kDownOut));
        CHECK(cover.lean()[1] == 0.0f);
        CHECK(cover.stepped() == Vec3{});
        CHECK(cover.body_yaw() == doctest::Approx(40.0f));
        c.out = false;
        REQUIRE(run(1.2f));
        CHECK(cover.lean()[2] < -20.0f);
        c.gone = true;
        CHECK_FALSE(run(0.3f));

        // Left by the keys: back or aside; and by a shot far aside.
        c = {};
        c.seconds = kFrame;
        for (const auto& [forward, side] : {std::pair{-1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f}}) {
            cover.take(spot, spot.feet, 0.0f);
            c.forward = c.side = 0;
            REQUIRE(run(0.2f));
            c.forward = forward;
            c.side = side;
            CHECK_FALSE(run(0.1f));
        }
        c.forward = c.side = 0;
        cover.take(spot, spot.feet, 0.0f);
        c.yaw = 100.0f;
        c.out = true;
        CHECK_FALSE(run(0.1f));
    }
}

TEST_CASE("Furniture cover integration: the bodies have the moves, for every gun") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    for (const std::string sex : {"female", "male"}) {
        const auto have = game::model_activities(fs, "models/character/pc/" + sex + "/brujah/armor0/brujah_" + sex + "_armor_0.mdl");
        for (const char* gun : {"item_w_thirtyeight", "item_w_glock_17c", "item_w_colt_anaconda", "item_w_deserteagle",
                                "item_w_mac_10", "item_w_uzi", "item_w_ithaca_m_37", "item_w_supershotgun", "item_w_steyr_aug",
                                "item_w_remington_m_700", "item_w_crossbow", "item_w_throwing_star"}) {
            for (const bool low : {false, true}) {
                CAPTURE(sex);
                CAPTURE(gun);
                CAPTURE(low);
                const auto moves = game::over_cover_moves(gun, low, have);
                REQUIRE(moves);
                for (const std::string& m : {moves.hidden, moves.out, moves.aim, moves.attack, moves.in}) {
                    CHECK(have.contains(m));
                }
            }
        }
        CHECK_FALSE(game::over_cover_moves("item_w_katana", false, have));
    }
}
