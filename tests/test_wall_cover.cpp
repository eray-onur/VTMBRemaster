#include "openbl/game/wall_cover.hpp"

#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

using namespace openbl;
using formats::Vec3;
using game::WallCover;

namespace {

struct Box {
    Vec3 lo{}, hi{};
};

// A floor at 0 and boxes on it.
game::CoverTrace among(const std::vector<Box>& boxes) {
    return [&boxes](const Vec3& from, const Vec3& to, const Vec3& mins, const Vec3& maxs, bool) {
        game::CoverHit out;
        std::vector<Box> all = boxes;
        all.push_back({{-4096, -4096, -64}, {4096, 4096, 0}});
        for (const Box& b : all) {
            float enter = -1.0f, leave = 1.0f;
            Vec3 normal{};
            bool misses = false;
            for (std::size_t k = 0; k < 3; ++k) {
                const float lo = b.lo[k] - maxs[k], hi = b.hi[k] - mins[k], d = to[k] - from[k];
                if (std::abs(d) < 1e-6f) {
                    misses = misses || from[k] <= lo || from[k] >= hi;
                    continue;
                }
                const float a = (lo - from[k]) / d, c = (hi - from[k]) / d;
                if (std::min(a, c) > enter) {
                    enter = std::min(a, c);
                    normal = {};
                    normal[k] = d > 0 ? -1.0f : 1.0f;
                }
                leave = std::min(leave, std::max(a, c));
            }
            if (misses || enter >= leave || leave <= 0.0f) {
                continue;
            }
            if (enter < 0.0f) {
                out.start_solid = true;
                out.fraction = 0.0f;
            } else if (enter < out.fraction) {
                out.fraction = enter;
                out.normal = normal;
            }
        }
        return out;
    };
}

// Moves the feet as the player's move would, for `seconds`.
bool run(WallCover& cover, WallCover::Controls& c, const game::CoverTrace& trace, float seconds) {
    c.seconds = 1.0f / 60.0f;
    for (float t = 0; t < seconds; t += c.seconds) {
        if (!cover.update(c, trace)) {
            return false;
        }
        c.feet[0] += cover.drive()[0] * c.seconds;
        c.feet[1] += cover.drive()[1] * c.seconds;
    }
    return true;
}

} // namespace

TEST_CASE("Cover: the end of a wall is found, and what makes no cover is not") {
    // A wall across the way, from y -200 to 0, its near face at x 100.
    std::vector<Box> boxes{{{100, -200, 0}, {116, 0, 128}}};
    const auto trace = among(boxes);
    const auto spot = game::find_wall_cover({60, -40, 0}, 0.0f, trace);
    REQUIRE(spot);
    CHECK(spot->left); // It ends to the left of one who faces it.
    CHECK(spot->yaw == doctest::Approx(0.0f));
    CHECK(spot->feet[0] == doctest::Approx(83.0f));
    CHECK(std::abs(spot->feet[1] + WallCover::kInside) < 0.5f);
    CHECK(std::abs(spot->feet[2]) < 0.5f);
    CHECK(game::wall_cover_holds(*spot, trace));
    CHECK(game::cover_outward(*spot, 30.0f) == doctest::Approx(30.0f));
    // Only the side asked for: its other end is out of reach.
    CHECK_FALSE(game::find_wall_cover({60, -40, 0}, 0.0f, trace, false));
    // Out in the open beside its end: back behind it.
    CHECK(game::find_wall_cover({60, 20, 0}, 0.0f, trace));
    // Too far off, or looking away from it.
    CHECK_FALSE(game::find_wall_cover({-20, -40, 0}, 0.0f, trace));
    CHECK_FALSE(game::find_wall_cover({60, -40, 0}, 180.0f, trace));

    SUBCASE("a low wall hides nobody who stands") {
        boxes[0].hi[2] = 48;
        CHECK_FALSE(game::find_wall_cover({60, -40, 0}, 0.0f, trace));
    }
    SUBCASE("a wall that meets another has no end") {
        boxes.push_back({{0, 0, 0}, {116, 16, 128}});
        CHECK_FALSE(game::find_wall_cover({60, -40, 0}, 0.0f, trace));
    }
    SUBCASE("no room to lean out") {
        boxes.push_back({{40, 20, 0}, {200, 36, 128}});
        CHECK_FALSE(game::find_wall_cover({60, -40, 0}, 0.0f, trace));
    }
    SUBCASE("a post too narrow to stand behind") {
        boxes[0].lo[1] = -20;
        CHECK_FALSE(game::find_wall_cover({60, -10, 0}, 0.0f, trace));
    }
    SUBCASE("a step in its face, as a pillar's slab has") {
        boxes.push_back({{80, -200, 0}, {100, -24, 128}});
        const auto stepped = game::find_wall_cover({40, -40, 0}, 0.0f, trace);
        REQUIRE(stepped);
        CHECK(stepped->left);
        CHECK(std::abs(stepped->feet[1] + WallCover::kInside) < 0.5f); // By the wall's own end.
        CHECK(stepped->feet[0] <= 64.0f);                              // Clear of the slab.
        CHECK(game::wall_cover_holds(*stepped, trace));
    }
    SUBCASE("something in the way") {
        boxes.push_back({{70, -60, 0}, {76, -20, 36}}); // (A crate: no cover itself.)
        CHECK_FALSE(game::find_wall_cover({40, -50, 0}, 0.0f, trace));
    }
    SUBCASE("the wall gone, the cover holds no more") {
        boxes.clear();
        CHECK_FALSE(game::wall_cover_holds(*spot, trace));
    }
}

TEST_CASE("Cover: out for the shot, back in after it, and left") {
    std::vector<Box> boxes{{{100, -200, 0}, {116, 0, 128}}};
    const auto trace = among(boxes);
    WallCover cover;
    WallCover::Controls c;
    c.feet = {60, -40, 0};
    c.forward = 1; // Still running as it is taken.
    REQUIRE(cover.take(c.feet, c.yaw, trace));
    CHECK(cover.step() == WallCover::Step::Going);
    REQUIRE(run(cover, c, trace, 1.0f));
    CHECK(cover.step() == WallCover::Step::Hidden);
    CHECK(std::hypot(c.feet[0] - cover.spot().feet[0], c.feet[1] - cover.spot().feet[1]) < 0.5f);
    CHECK(cover.body_yaw() == doctest::Approx(0.0f));
    CHECK(cover.lean()[1] == 0.0f);
    c.forward = 0;
    // A shot asked for: out within a quarter of a second, the feet a step
    // out too (the gun is in the right hand, and the wall ends to the left).
    c.out = true;
    REQUIRE(run(cover, c, trace, 0.1f));
    CHECK_FALSE(cover.may_fire());
    REQUIRE(run(cover, c, trace, 0.2f));
    CHECK(cover.may_fire());
    CHECK(cover.lean()[1] == doctest::Approx(WallCover::kLeanSide));
    CHECK(cover.lean()[2] == doctest::Approx(-WallCover::kLeanDown));
    CHECK(std::abs(c.feet[1] - (WallCover::kStepLeft - WallCover::kInside)) < 0.5f);
    CHECK(cover.stepped()[1] == doctest::Approx(WallCover::kStepLeft));
    // A moment longer, then back in.
    c.out = false;
    REQUIRE(run(cover, c, trace, 0.3f));
    CHECK(cover.may_fire());
    REQUIRE(run(cover, c, trace, 0.8f));
    CHECK(cover.step() == WallCover::Step::Hidden);
    CHECK(cover.lean()[1] == 0.0f);
    CHECK(std::abs(c.feet[1] + WallCover::kInside) < 0.5f);
    // Looking about while hidden is free; a shot behind leaves the cover.
    c.yaw = 180;
    REQUIRE(run(cover, c, trace, 0.2f));
    c.out = true;
    CHECK_FALSE(run(cover, c, trace, 0.1f));
    CHECK_FALSE(cover.active());
    CHECK(cover.lean() == Vec3{});

    // The keys: into the wall nothing, away from it out.
    c.yaw = 0;
    c.out = false;
    REQUIRE(cover.take(c.feet, c.yaw, trace));
    REQUIRE(run(cover, c, trace, 0.2f));
    c.forward = 1;
    CHECK(run(cover, c, trace, 0.2f));
    c.forward = -1;
    CHECK_FALSE(run(cover, c, trace, 0.1f));
}

TEST_CASE("Cover: a pillar's other end by the keys") {
    std::vector<Box> boxes{{{100, -50, 0}, {150, 0, 128}}};
    const auto trace = among(boxes);
    WallCover cover;
    WallCover::Controls c;
    c.feet = {70, -20, 0};
    REQUIRE(cover.take(c.feet, c.yaw, trace));
    CHECK(cover.left());
    REQUIRE(run(cover, c, trace, 0.5f));
    c.side = 1; // To the right.
    REQUIRE(run(cover, c, trace, 0.02f));
    CHECK_FALSE(cover.left());
    c.side = 0;
    REQUIRE(run(cover, c, trace, 0.5f));
    CHECK(cover.step() == WallCover::Step::Hidden);
    CHECK(c.feet[1] == doctest::Approx(-50.0f + WallCover::kInside).epsilon(0.03));
}

TEST_CASE("Cover: every playable body has the moves, for every gun") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    for (const bool female : {false, true}) {
        const std::string sex = female ? "female" : "male";
        const auto have = game::model_activities(fs, "models/character/pc/" + sex + "/brujah/armor0/brujah_" + sex + "_armor_0.mdl");
        for (const char* gun : {"item_w_thirtyeight", "item_w_glock_17c", "item_w_colt_anaconda", "item_w_deserteagle",
                                "item_w_mac_10", "item_w_uzi", "item_w_ithaca_m_37", "item_w_supershotgun", "item_w_steyr_aug",
                                "item_w_remington_m_700", "item_w_crossbow", "item_w_throwing_star"}) {
            for (const bool left : {false, true}) {
                CAPTURE(sex);
                CAPTURE(gun);
                CAPTURE(left);
                const auto moves = game::cover_moves(gun, left, female, have);
                CHECK(moves);
                CHECK(have.contains(moves.hidden));
                CHECK((moves.aim.find("LEFT") != std::string::npos) == left);
            }
        }
        CHECK_FALSE(game::cover_moves("item_w_katana", false, female, have));
        // The gun's own where it has them.
        CHECK(game::cover_moves("item_w_thirtyeight", false, female, have).aim == "ACT_LEAN_RIGHT_IDLE_SMITH");
        CHECK(game::cover_moves("item_w_thirtyeight", true, female, have).aim ==
              (female ? "ACT_LEAN_LEFT_IDLE_STEYR" : "ACT_LEAN_LEFT_IDLE_SMITH"));
    }
}

TEST_CASE("Cover: leaning out, the eyes and what is shot at are out with the player") {
    sim::Player player(1, {100, 200, 0});
    player.set_lean({0, 22, -10});
    CHECK(player.eye()[1] == doctest::Approx(222.0f));
    CHECK(player.eye()[2] == doctest::Approx(54.0f));
    CHECK(player.feet()[1] == doctest::Approx(200.0f));
    CHECK(game::Foe::of(player).lean[1] == doctest::Approx(22.0f));
    player.set_stand_yaw(90.0f);
    CHECK(player.body_yaw() == doctest::Approx(90.0f));
    player.set_stand_yaw(std::nullopt);
    CHECK(player.body_yaw() == doctest::Approx(player.facing()));
}
