#include "openbl/formats/ain.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/bsp_lumps.hpp"
#include "openbl/formats/entity_patch.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/static_props.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/nav_build.hpp"
#include "openbl/game/session.hpp"
#include "openbl/modding/map_edit.hpp"
#include "openbl/modding/mod_check.hpp"
#include "openbl/modding/project.hpp"
#include "openbl/vfs/mods.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstring>

using namespace openbl;
using namespace openbl::test;

namespace {

bool has(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

std::string value(const formats::BspEntityPairs& pairs, std::string_view key) {
    for (const auto& [k, v] : pairs) {
        if (formats::iequals(k, key)) {
            return v;
        }
    }
    return {};
}

formats::BspStaticProp prop_at(float x, float y, float z, std::uint16_t model) {
    formats::BspStaticProp p;
    p.origin = {x, y, z};
    p.angles = {0, 90, 0};
    p.model = model;
    p.solid = 6;
    p.lighting_origin = {x, y, z + 8.5f};
    return p;
}

// A map of little but its static props: a crate, a lamp that fades and is lit from elsewhere, another crate.
std::vector<std::byte> small_map() {
    formats::BspLumps lumps;
    lumps.map_revision = 7;
    lumps.lumps[formats::bsp_lump::Planes].bytes.assign(20, std::byte{3});
    lumps.lumps[formats::bsp_lump::Lighting].bytes.assign(13, std::byte{4}); // Not a multiple of 4: the next is moved up.
    const std::string entities = "{\n\"classname\" \"worldspawn\"\n}\n";
    const auto* e = reinterpret_cast<const std::byte*>(entities.data());
    lumps.lumps[formats::bsp_lump::Entities].bytes.assign(e, e + entities.size() + 1);
    formats::BspStaticPropLump props;
    props.models = {"models/scenery/Crate.mdl", "models/scenery/lamp.mdl"};
    props.leaves = {4, 5, 9, 4};
    props.props = {prop_at(10, 20, 30, 0), prop_at(-64.25f, 0.1f, 128, 1), prop_at(300, 300, 0, 0)};
    props.props[0].first_leaf = 0;
    props.props[0].leaf_count = 2;
    props.props[1].first_leaf = 2;
    props.props[1].leaf_count = 1;
    props.props[1].flags = 0x1 | 0x2 | 0x10;
    props.props[1].fade_min = 400;
    props.props[1].fade_max = 900;
    props.props[1].skin = 2;
    props.props[2].first_leaf = 3;
    props.props[2].leaf_count = 1;
    props.props[2].solid = 0;
    lumps.game.push_back({0x74657374, 0, 2, std::vector<std::byte>(9, std::byte{1})}); // Another part, left alone.
    lumps.game.push_back({formats::kStaticPropPart, 0, 4, formats::write_static_prop_lump(props)});
    return formats::write_bsp_lumps(lumps);
}

} // namespace

TEST_CASE("Map building: a map taken apart into its lumps and written again is the same file") {
    const std::vector<std::byte> map = small_map();
    CHECK(map.size() % 4 == 0);
    const formats::BspLumps lumps = formats::read_bsp_lumps(map);
    CHECK(lumps.map_revision == 7);
    CHECK(lumps.lumps[formats::bsp_lump::Planes].bytes.size() == 20);
    CHECK(lumps.lumps[formats::bsp_lump::Lighting].bytes.size() == 13);
    CHECK(lumps.lumps[formats::bsp_lump::GameLump].bytes.empty()); // In its parts.
    REQUIRE(lumps.game.size() == 2);
    CHECK(lumps.game[0].bytes.size() == 9);
    CHECK(lumps.game_part(formats::kStaticPropPart) == &lumps.game[1]);
    CHECK(formats::write_bsp_lumps(lumps) == map);
    // The game reads it.
    const formats::BspFile bsp = formats::parse_bsp(map);
    CHECK(bsp.static_props.size() == 3);
    CHECK(bsp.static_prop_models[0] == "models/scenery/crate.mdl");
    CHECK(bsp.entities.size() == 1);
    CHECK(bsp.changed_boxes.empty());

    // A lump grown: those behind it move, and the game lump's parts with it.
    formats::BspLumps grown = lumps;
    grown.lumps[formats::bsp_lump::Planes].bytes.resize(40, std::byte{3});
    const std::vector<std::byte> bigger = formats::write_bsp_lumps(grown);
    CHECK(bigger.size() == map.size() + 20);
    const formats::BspLumps again = formats::read_bsp_lumps(bigger);
    CHECK(again.lumps[formats::bsp_lump::Lighting].bytes == lumps.lumps[formats::bsp_lump::Lighting].bytes);
    CHECK(again.game[1].bytes == lumps.game[1].bytes);
    CHECK(formats::parse_bsp(bigger).static_props.size() == 3);

    CHECK_THROWS_AS(formats::read_bsp_lumps(std::vector<std::byte>(100)), formats::FormatError);
}

TEST_CASE("Map building: a map's static props as a list; changed, removed and added, and written into the map") {
    const std::vector<std::byte> map = small_map();
    const std::string text = formats::bsp_static_prop_text(map);
    const auto list = formats::parse_bsp_entity_pairs(text);
    REQUIRE(list.size() == 3);
    CHECK(value(list[0], "classname") == "prop_static");
    CHECK(value(list[0], "model") == "models/scenery/Crate.mdl");
    CHECK(value(list[0], "origin") == "10 20 30");
    CHECK(value(list[0], "angles") == "0 90 0");
    CHECK(value(list[0], "solid") == "6");
    CHECK(value(list[0], "disableshadows") == "0");
    CHECK(value(list[0], "lightingorigin").empty()); // It is lit from its own middle.
    CHECK(value(list[1], "origin") == "-64.25 0.1 128");
    CHECK(value(list[1], "skin") == "2");
    CHECK(value(list[1], "disableshadows") == "1");
    CHECK(value(list[1], "fademindist") == "400");
    CHECK(value(list[1], "fademaxdist") == "900");
    CHECK(value(list[1], "lightingorigin") == "-64.25 0.1 136.5");
    CHECK(value(list[2], "solid") == "0");
    CHECK(formats::static_prop_problems(text).empty());

    // Nothing changed: the same file, and no prop made anew.
    const formats::StaticPropsWritten same = formats::with_bsp_static_props(map, text);
    CHECK(same.bsp == map);
    CHECK(same.changed + same.added + same.removed == 0);

    // A mod's patch, as a map's entities are patched: the first moved, the second gone, a new one.
    formats::PatchedEntities patched(text, true);
    patched.apply("{\n\"#\" \"0\"\n\"?model\" \"models/scenery/Crate.mdl\"\n\"origin\" \"12 20 30\"\n}\n"
                  "{\n\"#\" \"1\"\n\"-\" \"\"\n}\n"
                  "{\n\"+\" \"barrel\"\n\"classname\" \"prop_static\"\n\"model\" \"models/scenery/barrel.mdl\"\n\"origin\" \"0 0 64\"\n\"solid\" \"2\"\n}\n",
                  0, "my.mod");
    CHECK(patched.problems().empty());
    const auto box = [](std::string_view) { return std::optional(std::array{formats::Vec3{-8, -4, 0}, formats::Vec3{8, 4, 32}}); };
    const formats::StaticPropsWritten made = formats::with_bsp_static_props(map, patched.text(), box);
    CHECK(made.changed == 1);
    CHECK(made.removed == 1);
    CHECK(made.added == 1);
    const formats::BspFile bsp = formats::parse_bsp(made.bsp);
    REQUIRE(bsp.static_props.size() == 3);
    CHECK(bsp.static_props[0].origin == formats::Vec3{12, 20, 30});
    CHECK(bsp.static_props[1].origin == formats::Vec3{300, 300, 0}); // The third: as it was.
    CHECK(bsp.static_props[2].origin == formats::Vec3{0, 0, 64});
    CHECK(bsp.static_props[2].solid == 2);
    CHECK(bsp.static_prop_models[bsp.static_props[2].model] == "models/scenery/barrel.mdl");
    CHECK(bsp.static_prop_models.size() == 3); // The lamp's name stays, so the others keep their numbers.
    // Where the map's solid shape changed: the crate's old place and its new one (turned a quarter), the lamp's
    // and the barrel's.
    REQUIRE(bsp.changed_boxes.size() == 4);
    CHECK(bsp.changed_boxes[0][0][0] == doctest::Approx(10 - 4));
    CHECK(bsp.changed_boxes[0][1][1] == doctest::Approx(20 + 8));
    CHECK(bsp.changed_boxes[1][0][0] == doctest::Approx(12 - 4));
    CHECK(bsp.changed_boxes[3][1][2] == doctest::Approx(64 + 32));
    // The rest of the file is as it was.
    const formats::BspLumps before = formats::read_bsp_lumps(map), after = formats::read_bsp_lumps(made.bsp);
    CHECK(after.lumps[formats::bsp_lump::Planes].bytes == before.lumps[formats::bsp_lump::Planes].bytes);
    CHECK(after.lumps[formats::bsp_lump::Entities].bytes == before.lumps[formats::bsp_lump::Entities].bytes);
    CHECK(after.game_part(0x74657374)->bytes == before.game_part(0x74657374)->bytes);
    const formats::BspStaticPropLump lump = formats::parse_static_prop_lump(after.game_part(formats::kStaticPropPart)->bytes);
    CHECK(lump.props[1].leaf_count == 1); // The one left alone keeps its leaves,
    CHECK(lump.leaves[lump.props[1].first_leaf] == 4);
    CHECK(lump.props[0].leaf_count == 0); // and those made anew have none in a map without a tree.

    // The list of the map made: the places stay, the new one has its name.
    const std::string now = formats::bsp_static_prop_text(made.bsp);
    const auto list_now = formats::parse_bsp_entity_pairs(now);
    REQUIRE(list_now.size() == 4);
    CHECK(value(list_now[0], "origin") == "12 20 30");
    CHECK(list_now[1].empty());
    CHECK(list_now[2] == list[2]);
    CHECK(value(list_now[3], "openbl_id") == "my.mod/barrel");
    // So another mod's patch, made for the list as the first leaves it, fits it: by place and by name.
    formats::PatchedEntities second(now, true);
    second.apply("{\n\"#\" \"2\"\n\"skin\" \"1\"\n}\n{\n\"#\" \"my.mod/barrel\"\n\"solid\" \"6\"\n}\n", 1, "other");
    CHECK(second.problems().empty());
    const formats::StaticPropsWritten twice = formats::with_bsp_static_props(made.bsp, second.text(), box);
    CHECK(twice.changed == 2);
    const formats::BspFile bsp2 = formats::parse_bsp(twice.bsp);
    REQUIRE(bsp2.static_props.size() == 3);
    CHECK(bsp2.static_props[1].skin == 1);
    CHECK(bsp2.static_props[2].solid == 6);
    CHECK(bsp2.changed_boxes.size() == 6); // The barrel, solid another way now, behind those of before.
    // And written with nothing changed, it is the same file again.
    CHECK(formats::with_bsp_static_props(twice.bsp, formats::bsp_static_prop_text(twice.bsp)).bsp == twice.bsp);

    // What is no static prop is said, and left as it was or out.
    const std::string bad = "{\n\"classname\" \"prop_static\"\n\"model\" \"models/scenery/Crate.mdl\"\n\"origin\" \"10 twenty 30\"\n}\n"
                            "{\n}\n{\n}\n"
                            "{\n\"classname\" \"prop_static\"\n\"origin\" \"1 2 3\"\n\"openbl_id\" \"my.mod/none\"\n}\n"
                            "{\n\"classname\" \"prop_dynamic\"\n\"model\" \"models/a.mdl\"\n\"origin\" \"1 2 3\"\n}\n"
                            "{\n\"model\" \"models/a.mdl\"\n\"origin\" \"1 2 3\"\n\"targetname\" \"x\"\n}\n";
    const auto problems = formats::static_prop_problems(bad);
    REQUIRE(problems.size() == 4);
    CHECK(has(problems[0], "static prop 0: its origin \"10 twenty 30\" is not three numbers"));
    CHECK(has(problems[1], "static prop my.mod/none: it has no model"));
    CHECK(has(problems[2], "static prop 4: it is a prop_dynamic"));
    CHECK(has(problems[3], "no key \"targetname\""));
    const formats::StaticPropsWritten kept = formats::with_bsp_static_props(map, bad);
    CHECK(kept.changed == 0);
    CHECK(kept.added == 0);
    CHECK(kept.removed == 2);
    const formats::BspFile bsp3 = formats::parse_bsp(kept.bsp);
    REQUIRE(bsp3.static_props.size() == 1);
    CHECK(bsp3.static_props[0].origin == formats::Vec3{10, 20, 30});

    // The list's first is a prop like the others, where an entity list's is the map itself: it can go. What
    // cannot be done is said of static props.
    formats::PatchedEntities first(text, true);
    first.apply("{\n\"#\" \"0\"\n\"-\" \"\"\n}\n{\n\"#\" \"7\"\n\"skin\" \"1\"\n}\n", 0, "my.mod");
    REQUIRE(first.problems().size() == 1);
    CHECK(has(first.problems()[0].message, "the map has no static prop #7"));
    const formats::StaticPropsWritten less = formats::with_bsp_static_props(map, first.text());
    CHECK(less.removed == 1);
    CHECK(formats::parse_bsp(less.bsp).static_props.size() == 2);
}

TEST_CASE("Map building integration: every map of the game written again is the same file, its static props too") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    std::size_t maps = 0, props = 0;
    for (const std::string& path : fs.list_files()) {
        if (!path.starts_with("maps/") || !path.ends_with(".bsp") || path.find('/', 5) != std::string::npos) {
            continue;
        }
        const auto data = fs.read(path);
        REQUIRE(data);
        CAPTURE(path);
        const formats::BspLumps lumps = formats::read_bsp_lumps(*data);
        CHECK(formats::write_bsp_lumps(lumps) == *data);
        const formats::BspLumps::GamePart* part = lumps.game_part(formats::kStaticPropPart);
        REQUIRE(part);
        const formats::BspStaticPropLump lump = formats::parse_static_prop_lump(part->bytes);
        CHECK(formats::write_static_prop_lump(lump) == part->bytes);
        // Each prop made a list's block and read back is the prop it was: none counts as changed.
        const std::string text = formats::bsp_static_prop_text(*data);
        CHECK(formats::static_prop_problems(text).empty());
        const formats::StaticPropsWritten same = formats::with_bsp_static_props(*data, text);
        CHECK(same.changed + same.added + same.removed == 0);
        CHECK(same.bsp == *data);
        // One moved: the others stay byte for byte, and the map reads as before but for it.
        if (!lump.props.empty()) {
            formats::PatchedEntities patched(text, true);
            const formats::Vec3 to{lump.props[0].origin[0] + 16, lump.props[0].origin[1], lump.props[0].origin[2]};
            patched.apply("{\n\"#\" \"0\"\n\"origin\" \"" + formats::number_text(to[0]) + " " + formats::number_text(to[1]) + " " +
                              formats::number_text(to[2]) + "\"\n}\n",
                          0, "m");
            const formats::StaticPropsWritten moved = formats::with_bsp_static_props(*data, patched.text());
            CHECK(moved.changed == 1);
            const formats::BspLumps after = formats::read_bsp_lumps(moved.bsp);
            for (std::size_t i = 0; i < formats::bsp_lump::Count; ++i) {
                CHECK(after.lumps[i].bytes == lumps.lumps[i].bytes);
            }
            const formats::BspStaticPropLump now = formats::parse_static_prop_lump(after.game_part(formats::kStaticPropPart)->bytes);
            REQUIRE(now.props.size() == lump.props.size());
            CHECK(now.props[0].origin == to);
            CHECK(now.props[0].leaf_count > 0);
            bool rest = now.models == lump.models;
            for (std::size_t k = 1; k < lump.props.size() && rest; ++k) {
                const auto& a = lump.props[k];
                const auto& b = now.props[k];
                rest = a.origin == b.origin && a.angles == b.angles && a.model == b.model && a.leaf_count == b.leaf_count && a.flags == b.flags &&
                       std::equal(lump.leaves.begin() + a.first_leaf, lump.leaves.begin() + a.first_leaf + a.leaf_count,
                                  now.leaves.begin() + b.first_leaf);
            }
            CHECK(rest);
        }
        ++maps;
        props += lump.props.size();
    }
    MESSAGE(maps << " maps, " << props << " static props");
    CHECK(maps >= 100);
}

TEST_CASE("Map building integration: a mod's static props saved, read by the game, walked round and checked") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    using modding::MapEdit;
    using modding::ModProject;
    TempDir tmp;
    const auto mods = tmp.path() / "mods";
    const auto folder = modding::create_mod(mods, {"my.mod", "Mine", "Me", "", {}});
    const std::string map = "maps/sm_pawnshop_1.bsp";
    std::size_t count = 0;
    {
        ModProject p(*dir, mods, "my.mod");
        const auto below = p.map_below(map);
        REQUIRE(below);
        MapEdit props(formats::bsp_static_prop_text(below->bytes), p.props_patch(map), p.info().id, false, true);
        count = props.size();
        REQUIRE(count > 50);
        CHECK(formats::iequals(props.value(9, "model"), "models/scenery/furniture/chair/office_chair.mdl"));
        CHECK(p.save_map(map, {}, {}, props.patch(), props.places_text()).state == ModProject::State::Game); // Nothing changed.
        CHECK_FALSE(std::filesystem::exists(folder / "patches"));
        // The chair gone, the desk lifted, and a pillar between the shop's first and third nodes.
        props.remove(9);
        props.set_value(8, "origin", "1239.9 -186.1 500");
        props.add({{"classname", "prop_static"}, {"model", "models/scenery/structural/medical/pillar.mdl"}, {"origin", "-1804 -2672 144"},
                   {"angles", "0 0 0"}, {"solid", "6"}},
                  "pillar");
        CHECK(props.changes() == 3);
        CHECK(p.save_map(map, {}, {}, props.patch(), props.places_text()).state == ModProject::State::Patched);
        CHECK(std::filesystem::exists(folder / "patches/maps/sm_pawnshop_1.props"));
        CHECK_FALSE(std::filesystem::exists(folder / "patches/maps/sm_pawnshop_1.ent"));
        CHECK(p.state(map) == ModProject::State::Patched);
        CHECK(p.props_patch(map) == props.patch());
        const auto files = p.files();
        CHECK(std::any_of(files.begin(), files.end(), [&](const auto& f) { return f.path == map && f.state == ModProject::State::Patched; }));
    }
    CHECK(vfs::compare_versions(vfs::read_mod(folder).format, "1.4") >= 0);

    // The game reads the map with them in it.
    const vfs::GameFileSystem fs(*dir, {folder.string()});
    vfs::GameFileSystem::MapPatchNotes notes;
    const auto built = fs.read_map(map, notes);
    REQUIRE(built);
    CHECK(notes.problems.empty());
    const formats::BspFile bsp = formats::parse_bsp(*built);
    REQUIRE(bsp.static_props.size() == count); // One gone, one new.
    CHECK(bsp.static_props[8].origin[2] == doctest::Approx(500.0f));
    CHECK(bsp.static_props.back().origin == formats::Vec3{-1804, -2672, 144});
    CHECK(bsp.static_props.back().leaf_count > 0);
    CHECK(bsp.static_prop_models[bsp.static_props.back().model] == "models/scenery/structural/medical/pillar.mdl");
    CHECK(bsp.changed_boxes.size() == 3); // The desk's old place and its new one, and the pillar's; the chair was not solid.
    const auto list = formats::parse_bsp_entity_pairs(formats::bsp_static_prop_text(*built));
    REQUIRE(list.size() == count + 1);
    CHECK(list[9].empty());
    CHECK(value(list.back(), "openbl_id") == "my.mod/pillar");

    // And plays it: the link the pillar stands in is walked no more, the others stay.
    const auto linked = [](const formats::AinGraph& g, std::int32_t a, std::int32_t b) {
        return std::any_of(g.links.begin(), g.links.end(),
                           [&](const formats::AinLink& l) { return (l.source == a && l.dest == b) || (l.source == b && l.dest == a); });
    };
    const auto graph_of = [](const vfs::GameFileSystem& in) {
        const auto data = in.read("maps/graphs/sm_pawnshop_1.ain");
        REQUIRE(data);
        return formats::parse_ain({reinterpret_cast<const char*>(data->data()), data->size()});
    };
    const formats::AinGraph shipped = graph_of(fs);
    CHECK(linked(shipped, 0, 2));
    std::string out;
    game::Session session(fs, {"Brujah", true, [&](std::string_view text) { out += text; }, {}});
    session.start("sm_pawnshop_1");
    CHECK(has(out, "node graph made again"));
    CHECK(has(out, "1 no longer walked"));
    const formats::AinGraph now = graph_of(fs);
    CHECK(now.nodes.size() == shipped.nodes.size());
    CHECK_FALSE(linked(now, 0, 2));
    CHECK(now.links.size() + 1 == shipped.links.size());
    CHECK(session.bsp().static_props.size() == count);

    // Opened again it is as it was left; with all taken back nothing of the mod's is left.
    {
        ModProject p(*dir, mods, "my.mod");
        const auto below = p.map_below(map);
        REQUIRE(below);
        MapEdit props(formats::bsp_static_prop_text(below->bytes), p.props_patch(map), p.info().id, false, true);
        CHECK(props.problems().empty());
        REQUIRE(props.size() == count + 1);
        CHECK(props.state(9) == MapEdit::State::Removed);
        CHECK(props.state(8) == MapEdit::State::Changed);
        CHECK(props.state(count) == MapEdit::State::New);
        CHECK(props.at(count).name == "pillar");
        CHECK(props.changes() == 3);
        const std::string patch = props.patch();
        CHECK(patch == p.props_patch(map));
        props.restore(9);
        props.restore(8);
        props.remove(count);
        CHECK(props.patch().empty());
        CHECK(p.save_map(map, {}, {}, props.patch(), props.places_text()).state == ModProject::State::Game);
        CHECK_FALSE(std::filesystem::exists(folder / "patches"));
    }

    // What a patch cannot do is found by the mod's check.
    write_raw(folder / "patches" / "maps" / "sm_pawnshop_1.props",
              bytes("{\n\"#\" \"99999\"\n\"skin\" \"1\"\n}\n"
                    "{\n\"#\" \"8\"\n\"origin\" \"1 2\"\n}\n"
                    "{\n\"+\" \"bad\"\n\"classname\" \"prop_static\"\n\"model\" \"models/faulty/none.mdl\"\n\"origin\" \"0 0 0\"\n}\n"));
    const auto found = modding::check_mod(*dir, {}, folder.string());
    const auto expect = [&](std::string_view message) {
        CHECK_MESSAGE(std::any_of(found.begin(), found.end(), [&](const modding::Finding& f) {
            return f.kind == modding::Finding::Kind::Error && has(f.path, "patches/maps/sm_pawnshop_1.props") && has(f.message, message);
        }), std::string(message));
    };
    expect("99999");
    expect("static prop 8: its origin \"1 2\" is not three numbers");
    expect("there is no model models/faulty/none.mdl");
}
