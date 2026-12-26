#include "openbl/formats/bsp.hpp"
#include "openbl/sim/env_particle.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

using namespace openbl;

namespace {

// The player's Inspection feat set to `level` (feats.txt: a feat is the sum
// of its bases).
void set_inspection(const sim::Rules& rules, sim::Character& c, int level) {
    const auto feat = std::find_if(rules.feats.begin(), rules.feats.end(),
                                   [](const formats::FeatDef& f) { return f.internal_name == "Inspection"; });
    REQUIRE(feat != rules.feats.end());
    REQUIRE_FALSE(feat->bases.empty());
    // The others at their least, the first making up the rest (what effects
    // in force add counted: the feat's own mods).
    for (std::size_t i = 1; i < feat->bases.size(); ++i) {
        c.set(feat->bases[i], 0);
    }
    // Measured with the first at 1: an attribute at nothing counts as 1
    // (Feats::FeatValue), so 0 would tell nothing.
    c.set(feat->bases[0], 1);
    const int rest = c.trait("Inspection").value_or(0) - c.current(feat->bases[0]);
    c.set(feat->bases[0], level - rest);
    REQUIRE(c.trait("Inspection").value_or(-1) == level);
}

const sim::InspectionGlint* glint_of(const std::vector<sim::InspectionGlint>& glints, sim::EntityId source) {
    const auto it = std::find_if(glints.begin(), glints.end(), [&](const auto& g) { return g.source == source; });
    return it == glints.end() ? nullptr : &*it;
}

sim::EntityId one(const sim::World& world, std::string_view name) {
    const auto found = world.find_by_name(name);
    REQUIRE(found.size() == 1);
    return found.front();
}

} // namespace

TEST_CASE("Inspection glints: nodes by the player's Inspection and distance, items, hiding and parents") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    for (const char* clan : {"Player_Brujah", "Player_Malkavian"}) {
        CAPTURE(clan);
        const auto bsp = formats::parse_bsp(*fs.read("maps/sm_pawnshop_1.bsp"));
        sim::World world(bsp);
        world.set_rules(&rules);
        world.set_files(&fs);
        world.set_player_character(sim::Character::from_template(rules, clan, 1));
        world.start();
        world.spawn_player();
        world.advance(0.1);
        sim::Player* player = world.player();
        REQUIRE(player);
        sim::Character* c = player->character();
        REQUIRE(c);

        const sim::EntityId pills_node = one(world, "pill_sparklies");
        const sim::EntityId watch_node = one(world, "watch_inspection");
        const sim::EntityId key_node = one(world, "murietta_key_sparklies");
        const sim::EntityId pills = one(world, "pills");
        const sim::EntityId watch = one(world, "watch");
        const auto* node = dynamic_cast<const sim::InspectionNode*>(world.entity(watch_node));
        REQUIRE(node);
        CHECK_FALSE(node->brush());
        CHECK(node->rating() == 3);
        CHECK(node->parent() == watch);

        // Near the watch and the pills (100 or so units off), Inspection 2:
        // the pills' node (0) and the items' own, not the watch's node (3).
        const auto watch_box = world.entity_box(watch);
        REQUIRE(watch_box);
        const formats::Vec3 mid{(watch_box->first[0] + watch_box->second[0]) * 0.5f,
                                (watch_box->first[1] + watch_box->second[1]) * 0.5f,
                                (watch_box->first[2] + watch_box->second[2]) * 0.5f};
        player->teleport(world, {mid[0] + 60.0f, mid[1] + 60.0f, mid[2] - 64.0f});
        // A Malkavian's is never under 3: Perception counts as 1 at the
        // least (Feats::FeatValue) and the clan adds 2, so she sees the
        // watch's node from the start.
        const bool malkavian = std::string_view(clan) == "Player_Malkavian";
        set_inspection(rules, *c, malkavian ? 3 : 2);
        auto glints = sim::inspection_glints(world);
        REQUIRE(glint_of(glints, pills_node));
        CHECK(glint_of(glints, pills_node)->on == pills);
        CHECK(glint_of(glints, pills));
        REQUIRE(glint_of(glints, watch));
        CHECK((glint_of(glints, watch_node) != nullptr) == malkavian);
        // The key's node starts hidden.
        CHECK_FALSE(glint_of(glints, key_node));
        for (const auto& g : glints) {
            CHECK(g.insight == malkavian);
            CHECK_FALSE(g.brush);
        }
        // Its stars' rate by the distance from the eye to the middle of the box.
        {
            const formats::Vec3 eye = player->eye();
            const float d = std::sqrt((mid[0] - eye[0]) * (mid[0] - eye[0]) + (mid[1] - eye[1]) * (mid[1] - eye[1]) +
                                      (mid[2] - eye[2]) * (mid[2] - eye[2]));
            REQUIRE(d < 600.0f);
            CHECK(glint_of(glints, watch)->rate == doctest::Approx(std::max(1.0f - d / 600.0f, 0.05f)));
        }

        // Inspection 3: the watch's node too; ScriptUnhide shows the key's.
        set_inspection(rules, *c, 3);
        world.fire_input(key_node, "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity);
        world.advance(0.1);
        glints = sim::inspection_glints(world);
        CHECK(glint_of(glints, watch_node));
        const auto key_box = world.entity_box(world.entity(key_node)->parent());
        REQUIRE(key_box);
        {
            const formats::Vec3 eye = player->eye();
            float d2 = 0;
            for (int k = 0; k < 3; ++k) {
                const float m = (key_box->first[k] + key_box->second[k]) * 0.5f - eye[k];
                d2 += m * m;
            }
            CHECK((glint_of(glints, key_node) != nullptr) == (std::sqrt(d2) < 600.0f));
        }

        // 700 units off: none of them.
        player->teleport(world, {mid[0] + 700.0f, mid[1], mid[2] - 64.0f});
        glints = sim::inspection_glints(world);
        CHECK_FALSE(glint_of(glints, watch_node));
        CHECK_FALSE(glint_of(glints, watch));

        // The pills taken away: their node goes with them.
        world.remove(pills);
        world.advance(0.3);
        CHECK(world.entity(pills_node)->removed());
    }
}

TEST_CASE("Inspection glints: which items glint, a dropped weapon, and brushes that block nothing") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);

    // The classes under CWeaponIGeneric glint; the warrens' passkey and the
    // weapons lying about do not.
    const auto glints = [](const char* cls) {
        return sim::item_glints(sim::Entity(0, {{"classname", cls}}));
    };
    CHECK(glints("item_g_watch_normal"));
    CHECK(glints("item_k_murietta_key"));
    CHECK(glints("item_m_wallet"));
    CHECK(glints("item_p_occult_frenzy"));
    CHECK(glints("item_g_bloodpack"));
    CHECK_FALSE(glints("item_g_warrens4_passkey"));
    CHECK_FALSE(glints("item_w_knife"));
    CHECK_FALSE(glints("item_a_lt_cloth"));

    const auto bsp = formats::parse_bsp(*fs.read("maps/ch_temple_2.bsp"));
    sim::World world(bsp);
    world.set_rules(&rules);
    world.set_files(&fs);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    world.spawn_player();
    world.advance(0.1);
    sim::Player* player = world.player();
    REQUIRE(player);

    // A weapon dropped glints.
    const sim::EntityId knife = world.lay_item("item_w_knife", player->feet(), 0.0f);
    REQUIRE(knife != sim::kNoEntity);
    CHECK(sim::item_glints(*world.entity(knife)));

    // The temple's panel (ch_temple_2): a brush glint of rating 7, measured from its
    // middle, up to 800 off; it stops nothing.
    const sim::EntityId panel = one(world, "Panel_1_Inspect");
    const auto* brush = dynamic_cast<const sim::InspectionNode*>(world.entity(panel));
    REQUIRE(brush);
    CHECK(brush->brush());
    CHECK(brush->rating() == 7);
    const auto box = world.entity_box(panel);
    REQUIRE(box);
    const formats::Vec3 mid{(box->first[0] + box->second[0]) * 0.5f, (box->first[1] + box->second[1]) * 0.5f,
                            (box->first[2] + box->second[2]) * 0.5f};
    for (int k = 0; k < 3; ++k) {
        const formats::Vec3 a{mid[0] - (k == 0 ? 64.0f : 0.0f), mid[1] - (k == 1 ? 64.0f : 0.0f),
                              mid[2] - (k == 2 ? 64.0f : 0.0f)};
        const formats::Vec3 b{mid[0] + (k == 0 ? 64.0f : 0.0f), mid[1] + (k == 1 ? 64.0f : 0.0f),
                              mid[2] + (k == 2 ? 64.0f : 0.0f)};
        CHECK(world.trace(a, b, {0, 0, 0}, {0, 0, 0}).entity != static_cast<std::int32_t>(panel));
    }
    sim::Character* c = player->character();
    player->teleport(world, {mid[0] + 500.0f, mid[1], mid[2] - 64.0f});
    set_inspection(rules, *c, 6);
    CHECK_FALSE(glint_of(sim::inspection_glints(world), panel));
    set_inspection(rules, *c, 7);
    const auto on = sim::inspection_glints(world);
    REQUIRE(glint_of(on, panel));
    CHECK(glint_of(on, panel)->brush);
    CHECK(glint_of(on, panel)->on == panel);
}
