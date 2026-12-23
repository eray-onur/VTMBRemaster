// OpenBL's realistic glass, breaking (docs/RENDERING.md#breaking-glass).

#include "openbl/formats/bsp.hpp"
#include "openbl/game/glass_fracture.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

using namespace openbl;

namespace {

// The museum's lab window's size: 16 panes by 6, facing along x.
sim::GlassPanes window() {
    sim::GlassPanes p;
    p.broken = true;
    p.wide = 16;
    p.high = 6;
    p.right = {0, 1, 0};
    p.up = {0, 0, 1};
    p.normal = {1, 0, 0};
    p.panel_width = 12.0f;
    p.panel_height = 12.5f;
    p.corner = {-400, -600, 40};
    for (int w = 0; w < p.wide; ++w) {
        for (int h = 0; h < p.high; ++h) {
            p.solid[static_cast<std::size_t>(w * 16 + h)] = true;
        }
    }
    return p;
}

sim::World::Shatter blow(const sim::GlassPanes& p) {
    sim::World::Shatter s;
    s.origin = p.corner;
    s.force = {500, 0, 0};
    s.force_origin = {p.corner[0], p.corner[1] + 60, p.corner[2] + 40};
    s.width = 192;
    s.height = 75;
    return s;
}

} // namespace

TEST_CASE("Glass fracture: the pieces fill the glass, convex, each side shared, the same every time") {
    for (const game::GlassPoint hit : {game::GlassPoint{60, 40}, game::GlassPoint{0, 0}, game::GlassPoint{192, 30}}) {
        const auto pieces = game::fracture_glass(192, 75, hit, 7);
        REQUIRE(pieces.size() > 60);
        CHECK(pieces.size() < 1500);
        float total = 0, near_area = 0, far_area = 0;
        int near = 0, far = 0;
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            const game::GlassPolygon& p = pieces[i];
            REQUIRE(p.corners.size() >= 3);
            REQUIRE(p.corners.size() == p.sides.size());
            const float area = p.area();
            CHECK(area > 0);
            total += area;
            const game::GlassPoint c = p.centre();
            const float d = std::hypot(c[0] - hit[0], c[1] - hit[1]);
            (d < 14 ? near_area : far_area) += area;
            ++(d < 14 ? near : far);
            for (std::size_t k = 0; k < p.corners.size(); ++k) {
                const auto& a = p.corners[k];
                const auto& b = p.corners[(k + 1) % p.corners.size()];
                const auto& e = p.corners[(k + 2) % p.corners.size()];
                CHECK((b[0] - a[0]) * (e[1] - b[1]) - (b[1] - a[1]) * (e[0] - b[0]) > -1e-2f);
                if (p.sides[k] >= 0 && std::hypot(b[0] - a[0], b[1] - a[1]) > 0.05f) {
                    const auto& other = pieces[static_cast<std::size_t>(p.sides[k])].sides;
                    CHECK(std::find(other.begin(), other.end(), static_cast<int>(i)) != other.end());
                }
            }
        }
        CHECK(total == doctest::Approx(192.0f * 75.0f).epsilon(0.001));
        CHECK(near_area / static_cast<float>(near) < far_area / static_cast<float>(far)); // Smaller round the hit.
        const auto again = game::fracture_glass(192, 75, hit, 7);
        REQUIRE(again.size() == pieces.size());
        CHECK(again.back().corners == pieces.back().corners);
    }
    CHECK(game::fracture_glass(0, 10, {0, 0}, 1).empty());
}

TEST_CASE("Glass fracture: the pieces go with their panes, and leave splinters in the frame") {
    sim::GlassPanes whole = window();
    const game::BrokenWindow broken(whole, {60, 40}, 3);
    CHECK(broken.framed(whole).size() == broken.pieces().size());
    CHECK(broken.gone(nullptr, whole).empty());
    sim::GlassPanes some = whole;
    some.solid[5 * 16 + 3] = false; // The pane struck, in the middle.
    const auto first = broken.gone(&whole, some);
    REQUIRE_FALSE(first.empty());
    for (const std::size_t i : first) {
        const auto c = broken.pieces()[i].centre();
        CHECK(static_cast<int>(c[0] / 12.0f) == 5);
        CHECK(static_cast<int>(c[1] / 12.5f) == 3);
    }
    const auto framed = broken.framed(some);
    CHECK(framed.size() == broken.pieces().size() - first.size()); // No splinters: it did not meet the frame.
    CHECK(std::any_of(framed.begin(), framed.end(), [](const game::FramedGlass& f) {
        return std::find(f.sides.begin(), f.sides.end(), game::FramedGlass::kOpen) != f.sides.end();
    }));
    CHECK(broken.gone(&some, some).empty());
    // All gone: only splinters, small ones, along the frame.
    sim::GlassPanes none = some;
    none.solid.reset();
    CHECK(broken.gone(&some, none).size() + first.size() == broken.pieces().size());
    const auto splinters = broken.framed(none);
    CHECK(splinters.size() > 5);
    for (const game::FramedGlass& f : splinters) {
        for (const auto& c : f.corners) {
            const float x = c[1] + 600, y = c[2] - 40;
            CHECK(std::min({x, y, 192 - x, 75 - y}) < 3.1f);
        }
    }
}

TEST_CASE("Glass fracture: a piece splits into smaller ones that fill it") {
    std::mt19937 rng(5);
    for (const game::GlassPolygon& piece : game::fracture_glass(192, 75, {60, 40}, 7)) {
        const auto parts = game::split_glass(piece, 5, rng);
        CHECK(parts.size() >= 2);
        CHECK(parts.size() <= 5);
        float area = 0;
        for (const game::GlassPolygon& p : parts) {
            CHECK(p.area() > 0);
            area += p.area();
        }
        CHECK(area == doctest::Approx(piece.area()).epsilon(0.02));
    }
}

TEST_CASE("Glass debris: a piece that starts inside something goes on through it") {
    const sim::GlassPanes whole = window();
    sim::GlassPanes none = whole;
    none.solid.reset();
    const game::BrokenWindow broken(whole, {60, 40}, 3);
    game::GlassDebris debris;
    debris.throw_out(broken, broken.gone(&whole, none), none, blow(whole));
    const auto lowest = [&] {
        float low = 1e9f;
        for (const auto& d : debris.drawn()) {
            for (const auto& p : d.poses) {
                low = std::min(low, p.rows[11]);
            }
        }
        return low;
    };
    const float before = lowest();
    for (int i = 0; i < 20; ++i) {
        debris.step(0.05f, [](const formats::Vec3&, const formats::Vec3&) { return game::GlassDebris::Hit{0.0f, {}, true}; });
    }
    CHECK(lowest() < before - 200.0f);
}

TEST_CASE("Glass brush integration: a cabinet's pane is found, and tells what struck it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto data = fs.read("maps/hw_609_1.bsp");
    REQUIRE(data);
    const formats::BspFile bsp = formats::parse_bsp(*data);
    const auto glass = [&](std::int32_t texinfo) {
        const auto& t = bsp.texinfos[static_cast<std::size_t>(texinfo)];
        return bsp.texdatas[static_cast<std::size_t>(t.texdata)].material.find("glass/glass01") != std::string::npos;
    };
    // *6: a leaf of a cabinet's front, 1 by 18 by 57.
    const auto pane = game::glass_brush(bsp, 6, {0, 0, 0}, glass);
    REQUIRE(pane);
    CHECK(std::abs(pane->normal[0]) == doctest::Approx(1.0f));
    CHECK(pane->panel_width > 16.0f);
    CHECK(pane->panel_width < 20.0f);
    CHECK(pane->panel_height > 55.0f);
    CHECK(pane->panel_height < 59.0f);
    CHECK(pane->corner[2] == doctest::Approx(96.0f).epsilon(0.02));
    CHECK_FALSE(game::glass_brush(bsp, 6, {0, 0, 0}, [](std::int32_t) { return false; }));
    CHECK_FALSE(game::glass_brush(bsp, bsp.models.size(), {0, 0, 0}, glass));

    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("hw_609_1");
    sim::World& world = session.world();
    session.advance(0.2);
    sim::EntityId cabinet = sim::kNoEntity, other = sim::kNoEntity;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (e && e->value("classname") == "func_breakable") {
            if (e->value("model") == "*6") {
                cabinet = id;
            } else if (e->value("model") == "*7") {
                other = id;
            }
        }
    }
    REQUIRE(cabinet != sim::kNoEntity);
    REQUIRE(other != sim::kNoEntity);
    world.take_break_models();
    // Shot along -x: where, and which way.
    sim::Entity::Damage shot{10.0f, sim::damage_bits::Bullet, {0, -189, 130}, sim::kNoEntity};
    shot.line = {formats::Vec3{0, -189, 130}, formats::Vec3{-72, -189, 130}};
    CHECK(world.damage(cabinet, shot));
    auto thrown = world.take_break_models();
    REQUIRE(thrown.size() == 1);
    CHECK(thrown[0].source == cabinet);
    REQUIRE(thrown[0].struck);
    CHECK((*thrown[0].struck)[0] == doctest::Approx(-72.0f));
    CHECK(thrown[0].force[0] == doctest::Approx(-500.0f));
    // Broken by the map: nothing struck it.
    world.fire_input(other, "Break", "", sim::kNoEntity, sim::kNoEntity);
    thrown = world.take_break_models();
    REQUIRE(thrown.size() == 1);
    CHECK(thrown[0].source == other);
    CHECK_FALSE(thrown[0].struck);
}

TEST_CASE("Glass debris: the pieces fly with the blow, land, lie flat and fade") {
    const sim::GlassPanes whole = window();
    sim::GlassPanes none = whole;
    none.solid.reset();
    const game::BrokenWindow broken(whole, {60, 40}, 3);
    game::GlassDebris debris;
    const auto all = broken.gone(&whole, none);
    debris.throw_out(broken, all, none, blow(whole));
    REQUIRE(debris.size() == all.size());
    // A floor at z 0.
    const auto floor = [](const formats::Vec3& a, const formats::Vec3& b) {
        game::GlassDebris::Hit hit;
        if (a[2] >= 0 && b[2] < 0) {
            hit.fraction = a[2] / (a[2] - b[2]);
            hit.normal = {0, 0, 1};
        }
        return hit;
    };
    for (int i = 0; i < 60 * 6; ++i) {
        debris.step(1.0f / 60.0f, floor);
    }
    // Most of the large ones have broken again as they landed.
    CHECK(debris.size() > all.size() * 3 / 2);
    CHECK(debris.size() <= game::GlassDebris::kMost);
    int past = 0, there = 0;
    for (const auto& d : debris.drawn()) {
        CHECK(d.mesh->size() % (game::GlassDebris::kVertexFloats * 9) == 0);
        for (const auto& p : d.poses) {
            if (p.fade <= 0.0f) {
                continue; // Broken into others.
            }
            ++there;
            CHECK(p.rows[11] >= 0.0f);
            CHECK(p.rows[11] < 1.0f);
            CHECK(std::abs(p.rows[10]) > 0.98f); // Flat: its own z upright.
            CHECK(p.fade == 1.0f);
            past += p.rows[3] > whole.corner[0] ? 1 : 0;
        }
    }
    CHECK(there == static_cast<int>(debris.size()));
    CHECK(past > there * 6 / 10); // Most went the blow's way.
    // On a sill 8 units wide: no large piece stays with its middle at the brink.
    game::GlassDebris sill;
    sill.throw_out(broken, all, none, [&] {
        sim::World::Shatter soft = blow(whole);
        soft.force = {1, 0, 0};
        return soft;
    }());
    const auto ledge = [&](const formats::Vec3& a, const formats::Vec3& b) {
        const float top = std::abs(a[0] - whole.corner[0]) < 4.0f ? 30.0f : 0.0f;
        game::GlassDebris::Hit hit;
        if (a[2] >= top && b[2] < top) {
            hit.fraction = (a[2] - top) / (a[2] - b[2]);
            hit.normal = {0, 0, 1};
        }
        return hit;
    };
    for (int i = 0; i < 60 * 8; ++i) {
        sill.step(1.0f / 60.0f, ledge);
    }
    int stayed = 0;
    for (const auto& d : sill.drawn()) {
        for (const auto& p : d.poses) {
            stayed += p.fade > 0.0f && p.rows[11] > 1.0f ? 1 : 0;
        }
    }
    CHECK(static_cast<int>(sill.size()) - stayed > static_cast<int>(sill.size()) / 4);
    for (int i = 0; i < 60 * 75; ++i) {
        debris.step(1.0f / 60.0f, floor);
    }
    CHECK(debris.size() == 0);
}
