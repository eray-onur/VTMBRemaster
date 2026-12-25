#include "openbl/formats/bsp.hpp"
#include "openbl/formats/entity_patch.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/modding/map_edit.hpp"
#include "openbl/modding/project.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstring>
#include <fstream>

using namespace openbl;
using namespace openbl::test;
using modding::MapEdit;
using State = modding::MapEdit::State;

namespace {

const std::string kMap = "{\n\"classname\" \"worldspawn\"\n\"skyname\" \"la\"\n}\n"
                         "{\n\"classname\" \"prop_dynamic\"\n\"targetname\" \"door\"\n\"origin\" \"1 2 3\"\n\"skin\" \"0\"\n}\n"
                         "{\n\"origin\" \"5 5 5\"\n\"classname\" \"logic_relay\"\n\"targetname\" \"relay\"\n"
                         "\"OnTrigger\" \"door,Open,,0,-1,,\"\n\"OnTrigger\" \"x,Kill,,1,-1,,\"\n}\n"
                         "{\n\"classname\" \"light\"\n\"origin\" \"9 9 9\"\n}\n";

bool has(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

std::string value(const formats::BspEntityPairs& pairs, std::string_view key) {
    for (const auto& [k, v] : pairs) {
        if (formats::iequals(k, key)) {
            return v;
        }
    }
    return {};
}

// What the game makes of the map with the patch.
std::vector<formats::BspEntityPairs> played(const std::string& below, const std::string& patch, const std::string& mod) {
    formats::PatchedEntities made(below);
    made.apply(patch, 0, mod);
    CHECK(made.problems().empty());
    return formats::parse_bsp_entity_pairs(made.text());
}

} // namespace

TEST_CASE("Map editing: entities changed, removed and added, saved as a patch that keeps their names") {
    MapEdit edit(kMap, "", "my.mod");
    REQUIRE(edit.size() == 4);
    CHECK_FALSE(edit.changed());
    CHECK(edit.patch().empty());
    CHECK(edit.state(1) == State::Same);

    edit.set_value(0, "skyname", "moon");
    edit.set_value(1, "origin", "1 2 30");
    edit.set_value(1, "origin", "1 2 40", true); // Dragged on: the same step.
    edit.remove(3);
    const std::size_t lamp = edit.add({{"classname", "prop_dynamic"}, {"model", "models/lamp.mdl"}, {"origin", "7 7 7"}});
    const std::size_t node = edit.add({{"classname", "info_node"}, {"origin", "8 8 8"}}, "by_the_door");
    CHECK(lamp == 4);
    CHECK(edit.at(lamp).name == "prop_dynamic_1");
    CHECK(edit.at(node).name == "by_the_door");
    CHECK(edit.state(0) == State::Changed);
    CHECK(edit.state(1) == State::Changed);
    CHECK(edit.state(2) == State::Same);
    CHECK(edit.state(3) == State::Removed);
    CHECK(edit.state(lamp) == State::New);
    CHECK(edit.changes() == 5);
    CHECK(edit.changed());

    const std::string patch = edit.patch();
    CHECK(has(patch, "\"#\" \"1\"\n\"?classname\" \"prop_dynamic\"\n\"?targetname\" \"door\"\n\"?origin\" \"1 2 3\"\n\"origin\" \"1 2 40\"\n"));
    CHECK(has(patch, "\"#\" \"3\"\n\"?classname\" \"light\"\n\"?origin\" \"9 9 9\"\n\"-\" \"\"\n"));
    CHECK(has(patch, "\"+\" \"prop_dynamic_1\"\n\"classname\" \"prop_dynamic\"\n"));
    CHECK(has(patch, "\"+\" \"by_the_door\"\n"));
    const auto list = played(kMap, patch, "my.mod");
    REQUIRE(list.size() == 6);
    CHECK(value(list[0], "skyname") == "moon");
    CHECK(value(list[1], "origin") == "1 2 40");
    CHECK(list[3].empty());
    CHECK(value(list[4], "openbl_id") == "my.mod/prop_dynamic_1");
    CHECK(value(list[5], "openbl_id") == "my.mod/by_the_door");

    // Taken back step by step, and done again.
    CHECK(edit.undo() == node);
    CHECK(edit.state(node) == State::None);
    CHECK(edit.undo() == lamp);
    CHECK(edit.undo() == 3);
    CHECK(edit.state(3) == State::Same);
    CHECK(edit.undo() == 1); // Both moves of the door.
    CHECK(edit.value(1, "origin") == "1 2 3");
    CHECK(edit.undo() == 0);
    CHECK_FALSE(edit.can_undo());
    CHECK_FALSE(edit.changed());
    CHECK(edit.patch().empty());
    while (edit.redo()) {
    }
    CHECK(edit.patch() == patch);
    edit.saved();
    CHECK_FALSE(edit.changed());

    // Opened again with its patch it is as it was left, and what is added
    // then does not rename what was added before.
    MapEdit again(kMap, patch, "my.mod");
    CHECK(again.problems().empty());
    REQUIRE(again.size() == 6);
    CHECK(again.patch() == patch);
    CHECK(again.state(3) == State::Removed);
    CHECK(again.at(4).name == "prop_dynamic_1");
    CHECK(value(again.at(4).pairs, "openbl_id") == "");
    again.remove(4);
    const std::size_t second = again.add({{"classname", "prop_dynamic"}, {"origin", "0 0 0"}});
    CHECK(again.at(second).name == "prop_dynamic_2");
    CHECK_FALSE(has(again.patch(), "prop_dynamic_1"));
    CHECK(has(again.patch(), "\"+\" \"by_the_door\"\n"));
    again.restore(3);
    CHECK(again.state(3) == State::Same);
    CHECK_FALSE(has(again.patch(), "\"-\" \"\""));
    CHECK(again.rename(second, "lamp-2"));
    CHECK_FALSE(again.rename(second, "by_the_door"));
    CHECK_FALSE(again.rename(second, "two words"));
    CHECK_FALSE(again.rename(1, "door"));
    CHECK(has(again.patch(), "\"+\" \"lamp-2\"\n"));

    // A patch of which a part fits nothing says so.
    MapEdit odd(kMap, "{\n\"#\" \"2\"\n\"?classname\" \"func_door\"\n\"origin\" \"0 0 0\"\n}\n" + patch, "my.mod");
    CHECK(odd.problems().size() == 1);
    CHECK(odd.patch() == patch);
}

TEST_CASE("Map editing: an entity a mod below added is known by that mod's name for it; a whole map is saved as it is") {
    formats::PatchedEntities below(kMap);
    below.apply("{\n\"+\" \"crate\"\n\"classname\" \"prop_physics\"\n\"origin\" \"0 0 0\"\n}\n", 0, "other.mod");
    MapEdit edit(below.text(), "", "my.mod");
    REQUIRE(edit.size() == 5);
    edit.set_value(4, "origin", "0 0 64");
    const std::size_t mine = edit.add({{"classname", "light"}, {"origin", "1 1 1"}});
    const std::string patch = edit.patch();
    CHECK(has(patch, "{\n\"#\" \"other.mod/crate\"\n\"origin\" \"0 0 64\"\n}\n"));
    below.apply(patch, 1, "my.mod");
    CHECK(below.problems().empty());
    const auto list = formats::parse_bsp_entity_pairs(below.text());
    REQUIRE(list.size() == 6);
    CHECK(value(list[4], "origin") == "0 0 64");
    CHECK(value(list[4], "openbl_id") == "other.mod/crate");
    CHECK(value(list[5], "openbl_id") == "my.mod/" + edit.at(mine).name);

    MapEdit whole(kMap, "", "my.mod", true);
    whole.set_value(1, "skin", "2");
    whole.remove(3);
    whole.add({{"classname", "light"}, {"origin", "4 4 4"}});
    CHECK(whole.state(1) == State::Same); // Nothing to compare it with.
    const auto all = formats::parse_bsp_entity_pairs(whole.text());
    REQUIRE(all.size() == 4);
    CHECK(value(all[1], "skin") == "2");
    CHECK(value(all[3], "origin") == "4 4 4");
    CHECK(value(all[3], "openbl_id") == "");
}

TEST_CASE("Map editing integration: a map's changes saved by a mod, found again and played") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    using modding::ModProject;
    TempDir tmp;
    const auto mods = tmp.path() / "mods";
    const auto folder = modding::create_mod(mods, {"my.mod", "Mine", "Me", "", {}});
    const std::string map = "maps/sm_pawnshop_1.bsp";
    CHECK(ModProject::kind_of(map) == ModProject::Kind::Map);
    CHECK(ModProject::edited(ModProject::Kind::Map));
    CHECK_FALSE(ModProject::kind_of("maps/graphs/sm_pawnshop_1.ain"));
    std::string patch;
    std::size_t count = 0;
    {
        ModProject p(*dir, mods, "my.mod");
        CHECK(p.state(map) == ModProject::State::Game);
        const auto below = p.map_below(map);
        REQUIRE(below);
        CHECK_FALSE(below->whole);
        MapEdit edit(formats::bsp_entity_text(below->bytes), p.patch(map), p.info().id);
        count = edit.size();
        REQUIRE(count > 10);
        CHECK(p.save_map(map, edit.patch(), edit.text()).state == ModProject::State::Game); // Nothing changed: nothing written.
        CHECK_FALSE(std::filesystem::exists(folder / "patches"));
        edit.set_value(0, "skyname", "chinatown");
        edit.add({{"classname", "info_node"}, {"origin", "-1804 -2672 153"}, {"nodeid", "40"}}, "extra");
        patch = edit.patch();
        CHECK(p.save_map(map, patch, edit.text()).state == ModProject::State::Patched);
        CHECK(std::filesystem::exists(folder / "patches/maps/sm_pawnshop_1.ent"));
        CHECK(p.state(map) == ModProject::State::Patched);
        CHECK(p.patch(map) == patch);
        const auto files = p.files();
        const auto found = std::find_if(files.begin(), files.end(), [&](const auto& f) { return f.path == map; });
        REQUIRE(found != files.end());
        CHECK(found->kind == ModProject::Kind::Map);
        CHECK(found->state == ModProject::State::Patched);
    }
    // The manifest asks for the format that has map patches, and the game reads the map so.
    CHECK(vfs::compare_versions(vfs::read_mod(folder).format, "1.3") >= 0);
    const vfs::GameFileSystem game(*dir, {folder.string()});
    vfs::GameFileSystem::MapPatchNotes notes;
    const auto bytes = game.read_map(map, notes);
    REQUIRE(bytes);
    CHECK(notes.problems.empty());
    const auto list = formats::parse_bsp_entity_pairs(formats::bsp_entity_text(*bytes));
    REQUIRE(list.size() == count + 1);
    CHECK(value(list[0], "skyname") == "chinatown");
    CHECK(value(list.back(), "openbl_id") == "my.mod/extra");

    // Opened again it is as it was left; with all taken back nothing of the mod's is left.
    ModProject p(*dir, mods, "my.mod");
    MapEdit edit(formats::bsp_entity_text(p.map_below(map)->bytes), p.patch(map), p.info().id);
    CHECK(edit.patch() == patch);
    CHECK(edit.at(count).name == "extra");
    edit.restore(0);
    edit.remove(count);
    CHECK(edit.patch().empty());
    CHECK(p.save_map(map, edit.patch(), edit.text()).state == ModProject::State::Game);
    CHECK_FALSE(std::filesystem::exists(folder / "patches"));

    // A map of the mod's own takes its entities in the file, which does not grow as it is saved again.
    {
        std::vector<std::byte> own = p.map_below(map)->bytes;
        const auto file = folder / "maps/mine.bsp";
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(own.data()), static_cast<std::streamsize>(own.size()));
    }
    const std::string mine = "maps/mine.bsp";
    CHECK(p.state(mine) == ModProject::State::New);
    const auto own = p.map_below(mine);
    REQUIRE(own);
    CHECK(own->whole);
    MapEdit whole(formats::bsp_entity_text(own->bytes), "", p.info().id, true);
    whole.set_value(0, "skyname", "moon");
    CHECK(p.save_map(mine, whole.patch(), whole.text()).state == ModProject::State::New);
    const auto first = std::filesystem::file_size(folder / "maps/mine.bsp");
    CHECK(p.save_map(mine, whole.patch(), whole.text()).state == ModProject::State::New);
    CHECK(std::filesystem::file_size(folder / "maps/mine.bsp") == first);
    const auto saved = p.map_below(mine);
    REQUIRE(saved);
    const auto mine_list = formats::parse_bsp_entity_pairs(formats::bsp_entity_text(saved->bytes));
    CHECK(mine_list.size() == count);
    CHECK(value(mine_list[0], "skyname") == "moon");
    CHECK_NOTHROW(formats::parse_bsp(saved->bytes));
}
