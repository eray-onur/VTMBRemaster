// func_breakable_surf, breakable glass (docs/scripting/props.md#func_breakable_surf).

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/game/broken_glass.hpp"
#include "openbl/sim/breakable_surf.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <memory>

using namespace openbl;
using namespace openbl::sim;

namespace {

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

EntityId glass_of(const World& world, std::string_view model) {
    for (const EntityId id : world.find_by_class("func_breakable_surf")) {
        if (world.entity(id)->value("model") == model) {
            return id;
        }
    }
    return kNoEntity;
}

// The sound playing from a file whose path ends in `file` (any case), if one is.
const Sound* sound_playing(const World& world, std::string_view file) {
    for (const auto& [id, s] : world.sounds()) {
        if (s.path.size() >= file.size() && formats::iequals(std::string_view(s.path).substr(s.path.size() - file.size()), file)) {
            return &s;
        }
    }
    return nullptr;
}

int panes_left(const GlassPanes& p) {
    int left = 0;
    for (int w = 0; w < p.wide; ++w) {
        for (int h = 0; h < p.high; ++h) {
            left += p.solid[static_cast<std::size_t>(w * 16 + h)] ? 1 : 0;
        }
    }
    return left;
}

} // namespace

TEST_CASE("Glass integration: la_museum_1's case before Pisha's fetish cracks, is walked through and shatters") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/la_museum_1.bsp"));
    const auto load = [&] {
        auto w = std::make_unique<World>(bsp);
        w->load_prop_collision(fs);
        w->set_files(&fs);
        w->start();
        return w;
    };
    std::unique_ptr<World> world = load();
    Player* player = &world->spawn_player();
    world->advance(1.0);
    // The case's front, between the hall and item_g_pisha_fetish
    // (-617, -642, -241): x -414 to -408, y -672 to -480, z -258 to -182,
    // health 10.
    const EntityId glass = glass_of(*world, "*68");
    REQUIRE(glass != kNoEntity);
    CHECK(world->entity(glass)->breakable());
    const auto box = world->prop_box(glass);
    REQUIRE(box);
    CHECK(box->first[0] == doctest::Approx(-414.0f));
    CHECK(box->second[1] == doctest::Approx(-480.0f));
    const formats::Vec3 centre{(box->first[0] + box->second[0]) * 0.5f, (box->first[1] + box->second[1]) * 0.5f,
                               (box->first[2] + box->second[2]) * 0.5f};
    const formats::Vec3 outside{-380.0f, -576.0f, -220.0f};
    const auto across = [&](World& w) {
        return w.trace(outside, {-440.0f, -576.0f, -220.0f}, {0, 0, 0}, {0, 0, 0}, contents::PlayerSolid, kNoEntity);
    };
    REQUIRE(across(*world).entity == static_cast<std::int32_t>(glass));
    REQUIRE(glass_panes(*world, glass));
    CHECK_FALSE(glass_panes(*world, glass)->broken);

    // Fists (no bits): four blows of 2 leave it whole, with 2.
    Entity::Damage fist{2.0f, 0, outside, player->id()};
    fist.line = std::array<formats::Vec3, 2>{outside, centre};
    for (int i = 0; i < 4; ++i) {
        REQUIRE(world->damage(glass, fist));
    }
    CHECK_FALSE(glass_panes(*world, glass)->broken);
    // Plain damage does nothing (its OnTakeDamage takes blasts alone).
    CHECK_FALSE(world->damage(glass, {50.0f, damage_bits::Burn, outside, kNoEntity}));
    CHECK_FALSE(glass_panes(*world, glass)->broken);
    world->take_shatters();
    // The fifth cracks it: 16 panes across (192 / 12), 6 up (76 / 12),
    // all still there, from the corner at the hall's lower left; but no
    // longer solid. A fist shatters none.
    CHECK_FALSE(sound_playing(*world, "glass breaks.wav"));
    REQUIRE(world->damage(glass, fist));
    // Its OnBreak plays the map's sound_glass_03, "glass breaks.wav" (the
    // original's glass plays none of its own).
    world->advance(0.0);
    CHECK(sound_playing(*world, "glass breaks.wav"));
    GlassPanes p = *glass_panes(*world, glass);
    CHECK(p.broken);
    CHECK(p.wide == 16);
    CHECK(p.high == 6);
    CHECK(panes_left(p) == 96);
    CHECK(distance(p.corner, {-408.0f, -480.0f, -258.0f}) < 0.01f);
    CHECK(distance(p.right, {0.0f, -1.0f, 0.0f}) < 0.001f);
    CHECK(distance(p.up, {0.0f, 0.0f, 1.0f}) < 0.001f);
    CHECK(distance(p.normal, {-1.0f, 0.0f, 0.0f}) < 0.001f);
    CHECK(p.panel_width == doctest::Approx(12.0f));
    CHECK(p.panel_height == doctest::Approx(76.0f / 6.0f));
    CHECK(world->take_shatters().empty());
    CHECK(across(*world).entity != static_cast<std::int32_t>(glass));
    // Drawn as one quad of the solid texture up each column.
    const auto pieces = game::broken_glass_pieces(p, glass);
    REQUIRE(pieces.size() == 16);
    for (const game::GlassPiece& piece : pieces) {
        CHECK(piece.texture == game::GlassPiece::kSolidTexture);
        CHECK(distance(piece.corners[0], piece.corners[1]) == doctest::Approx(76.0f));
        CHECK(distance(piece.corners[1], piece.corners[2]) == doctest::Approx(12.0f));
    }
    CHECK(distance(pieces[0].corners[0], {-408.0f, -480.0f, -258.0f}) < 0.01f);

    // Kept in a save.
    formats::KvNode saved;
    world->save_state(saved);
    world = load();
    world->load_state(saved);
    p = *glass_panes(*world, glass);
    CHECK(p.broken);
    CHECK(p.wide == 16);
    CHECK(panes_left(p) == 96);
    CHECK(across(*world).entity != static_cast<std::int32_t>(glass));

    // Walked into, the panes behind the player shatter: their box from
    // y -592 to -560 (panes 6 to 9 across), z -300 to -228 (0 to 2 up).
    player = world->player();
    REQUIRE(player);
    player->follow(*world, {-410.0f, -576.0f, -300.0f}, 180.0f);
    world->advance(0.05);
    p = *glass_panes(*world, glass);
    for (int w = 6; w <= 9; ++w) {
        for (int h = 0; h <= 2; ++h) {
            CHECK_FALSE(p.pane(w, h));
        }
    }
    CHECK(p.pane(0, 0));
    CHECK(p.pane(15, 5));
    CHECK(p.pane(8, 5));
    const auto sprays = world->take_shatters();
    CHECK(sprays.size() >= 12);
    for (const World::Shatter& s : sprays) {
        CHECK(s.width == doctest::Approx(12.0f));
        CHECK(s.shard_size == doctest::Approx(4.0f));
    }
    // Out again: what little holds some of those left may let them fall
    // (BreakThink, frame after frame, while any does); then nothing more.
    player->follow(*world, {-300.0f, -576.0f, -300.0f}, 180.0f);
    world->advance(1.0);
    const int left = panes_left(*glass_panes(*world, glass));
    MESSAGE(left << " panes left");
    CHECK(left > 48);
    world->advance(1.0);
    CHECK(panes_left(*glass_panes(*world, glass)) == left);
    world->take_shatters();

    // A club's blow (its line from the hall to the middle) shatters the
    // panes about its middle and those beside it within a fifth of a pane.
    Entity::Damage club{3.0f, damage_bits::Club, outside, player->id()};
    club.line = std::array<formats::Vec3, 2>{outside, centre};
    REQUIRE(world->damage(glass, club));
    p = *glass_panes(*world, glass);
    // (The middle is 3 panes up, as floats make it a hair under or over:
    // 8 across, 2 or 3 up, the other beside it.)
    CHECK_FALSE(p.pane(8, 3));
    CHECK_FALSE(p.pane(8, 2));
    CHECK(p.pane(10, 3));
    const auto blow = world->take_shatters();
    REQUIRE_FALSE(blow.empty());
    // Flung along the blow at 500.
    CHECK(blow.front().force[0] < -400.0f);

    // A blast takes the rest.
    REQUIRE(world->damage(glass, {50.0f, damage_bits::Blast, {-300.0f, -576.0f, -220.0f}, kNoEntity}));
    p = *glass_panes(*world, glass);
    CHECK(panes_left(p) == 0);
    CHECK_FALSE(world->take_shatters().empty());
    CHECK_FALSE(world->entity(glass)->breakable());
}

TEST_CASE("Glass integration: a shot cracks la_museum_1's case where it strikes; unsupported panes fall") {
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
    world.advance(1.0);
    const EntityId glass = glass_of(world, "*68");
    REQUIRE(glass != kNoEntity);
    // From the hall to y -500, z -200: 1.67 panes across, 4.58 up.
    const formats::Vec3 eye{-300.0f, -500.0f, -200.0f}, hit{-408.0f, -500.0f, -200.0f};
    Entity::Damage shot{12.0f, damage_bits::Bullet, eye, kNoEntity};
    shot.line = std::array<formats::Vec3, 2>{eye, hit};
    REQUIRE(world.damage(glass, shot));
    GlassPanes p = *glass_panes(world, glass);
    REQUIRE(p.broken);
    CHECK_FALSE(p.pane(1, 4));
    CHECK(p.pane(0, 4));
    CHECK(p.pane(2, 4));
    CHECK(p.pane(1, 3));
    CHECK(p.pane(10, 1));
    const auto sprays = world.take_shatters();
    REQUIRE_FALSE(sprays.empty());
    CHECK(distance(sprays.front().origin, {-408.0f, -492.0f, -258.0f + 4.0f * 76.0f / 6.0f}) < 0.01f);
    CHECK(sprays.front().force[0] == doctest::Approx(-500.0f));

    // Shot all around one pane (7, 2), it is held by little: by the next
    // frames it has fallen out whole (a window_pane) or shattered.
    for (int w = 6; w <= 8; ++w) {
        for (int h = 0; h <= 3; ++h) {
            if (w == 7 && h == 2) {
                continue;
            }
            const formats::Vec3 at{-408.0f, -480.0f - (static_cast<float>(w) + 0.5f) * 12.0f,
                                   -258.0f + (static_cast<float>(h) + 0.5f) * 76.0f / 6.0f};
            Entity::Damage s{12.0f, damage_bits::Bullet, eye, kNoEntity};
            s.line = std::array<formats::Vec3, 2>{formats::Vec3{-300.0f, at[1], at[2]}, at};
            world.damage(glass, s);
        }
    }
    world.advance(0.1);
    CHECK_FALSE(glass_panes(world, glass)->pane(7, 2));
}

TEST_CASE("Glass: a broken surface's pieces, solid runs and the jagged edges around a pane gone") {
    GlassPanes p;
    CHECK(game::broken_glass_pieces(p, 1).empty()); // Unbroken: the brush is drawn.
    p.broken = true;
    p.wide = 3;
    p.high = 3;
    p.corner = {0, 0, 0};
    p.right = {0, 1, 0};
    p.up = {0, 0, 1};
    p.panel_width = 10;
    p.panel_height = 20;
    for (int w = 0; w < 3; ++w) {
        for (int h = 0; h < 3; ++h) {
            p.solid[static_cast<std::size_t>(w * 16 + h)] = !(w == 1 && h == 1);
        }
    }
    const auto pieces = game::broken_glass_pieces(p, 7);
    // The middle pane gone: an edge toward each of its four sides, none
    // reaching its corners (the panes beside it are there), and the solid
    // runs: one up each side column, two in the middle one.
    int edges = 0, solids = 0;
    for (const game::GlassPiece& piece : pieces) {
        if (piece.texture == game::GlassPiece::kSolidTexture) {
            ++solids;
            continue;
        }
        ++edges;
        CHECK(piece.texture % 4 == 0); // glassbroken_0Na: neither end reaches a corner.
        CHECK(distance(piece.corners[0], {0, 10, 20}) < 1e-4f);
        CHECK(distance(piece.corners[2], {0, 20, 40}) < 1e-4f);
    }
    CHECK(edges == 4);
    CHECK(solids == 4);
    // The same panes, the same styles.
    const auto again = game::broken_glass_pieces(p, 7);
    REQUIRE(again.size() == pieces.size());
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        CHECK(again[i].texture == pieces[i].texture);
    }

    // The one left of it gone too: the middle's top and bottom edges now
    // run on to the left, under and over the panes there.
    p.solid[static_cast<std::size_t>(0 * 16 + 1)] = false;
    int full_or_cut = 0;
    for (const game::GlassPiece& piece : game::broken_glass_pieces(p, 7)) {
        if (piece.texture != game::GlassPiece::kSolidTexture && piece.texture % 4 != 0) {
            ++full_or_cut;
        }
    }
    CHECK(full_or_cut > 0);
}

TEST_CASE("Glass: shards fly from where the force came, fall, come to rest on the ground and fade") {
    // The ground at z = 0, traced as the engine does (CM_ClipBoxToBrush:
    // missed when both ends are above it, else stopped 1/32 short).
    const game::GlassShards::Trace trace = [](const formats::Vec3& a, const formats::Vec3& b) {
        game::GlassShards::Hit hit;
        if (a[2] > 0 && b[2] <= 0) {
            hit.fraction = std::max(a[2] - 1.0f / 32.0f, 0.0f) / (a[2] - b[2]);
            hit.normal = {0, 0, 1};
        }
        return hit;
    };
    game::GlassShards shards(3);
    World::Shatter s;
    s.origin = {0, 0, 100};
    s.angles = {0, 180, 0}; // Right along +y, up along +z.
    s.width = 48;
    s.height = 48;
    s.force = {-500, 0, 0};
    s.force_origin = {8, 24, 124};
    shards.add(s, trace);
    CHECK(shards.size() == 144); // 12 by 12 squares of 4.
    std::vector<game::ShardQuad> quads;
    shards.step(0.05f, {200, 0, 100}, trace, quads);
    REQUIRE(quads.size() == 144);
    for (const game::ShardQuad& q : quads) {
        CHECK(q.corner[2] >= 100.0f - 1e-3f);
        const float size = std::sqrt(q.right[0] * q.right[0] + q.right[1] * q.right[1] + q.right[2] * q.right[2]);
        CHECK(size >= 1.999f);
        CHECK(size <= 6.0f);
        CHECK(q.color[3] > 0.9f);
    }
    // Flung away from the force's origin, along -x most.
    quads.clear();
    shards.step(0.05f, {200, 0, 100}, trace, quads);
    float x = 0;
    for (const game::ShardQuad& q : quads) {
        x += q.corner[0];
    }
    CHECK(x / static_cast<float>(quads.size()) < 0.0f); // From x = 2, about 3 units on.
    // Five seconds on: those left lie on the ground, flat and still. (A
    // shard whose fall ends within 0.01 of a plane it knows is not seen to
    // cross it next and falls on through, as the original's do: a few.)
    for (int i = 0; i < 300; ++i) {
        quads.clear();
        shards.step(1.0f / 60.0f, {200, 0, 100}, trace, quads);
    }
    REQUIRE_FALSE(quads.empty());
    std::vector<game::ShardQuad> later;
    shards.step(1.0f / 60.0f, {200, 0, 100}, trace, later);
    REQUIRE(later.size() == quads.size());
    int resting = 0, lost = 0;
    for (std::size_t i = 0; i < later.size(); ++i) {
        const game::ShardQuad& q = later[i];
        if (q.corner[2] < -0.5f) {
            ++lost;
            continue;
        }
        if (q.corner[2] < 1.0f) {
            ++resting;
            CHECK(distance(q.corner, quads[i].corner) < 1e-4f);      // Still.
            CHECK(std::abs(q.right[2]) + std::abs(q.up[2]) < 0.5f); // Laid nearly flat (pitch 92).
        }
    }
    CHECK(resting > static_cast<int>(later.size()) * 3 / 4);
    CHECK(lost < static_cast<int>(later.size()) / 10);
    // Ten seconds is the longest any lives.
    for (int i = 0; i < 300; ++i) {
        quads.clear();
        shards.step(1.0f / 60.0f, {200, 0, 100}, trace, quads);
    }
    CHECK(shards.size() == 0);
}


