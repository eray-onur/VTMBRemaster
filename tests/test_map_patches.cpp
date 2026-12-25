#include "openbl/formats/entity_patch.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/vpk.hpp"
#include "openbl/game/session.hpp"
#include "openbl/modding/mod_patches.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstring>

using namespace openbl;
using namespace openbl::test;

namespace {

const std::string kMap = "{\n\"classname\" \"worldspawn\"\n\"skyname\" \"la\"\n}\n"
                         "{\n\"classname\" \"prop_dynamic\"\n\"targetname\" \"door\"\n\"origin\" \"1 2 3\"\n\"skin\" \"0\"\n}\n"
                         "{\n\"origin\" \"5 5 5\"\n\"classname\" \"logic_relay\"\n\"targetname\" \"relay\"\n"
                         "\"OnTrigger\" \"door,Open,,0,-1,,\"\n\"OnTrigger\" \"x,RunScript,print(\\\"hi\\\"),1,-1,,\"\n}\n"
                         "{\n\"classname\" \"light\"\n\"origin\" \"9 9 9\"\n}\n"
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

// A map file of nothing but its header and these entities.
std::vector<std::byte> map_file(const std::string& entities) {
    std::vector<std::byte> out(8 + 64 * 16 + 4);
    std::memcpy(out.data(), "VBSP\x11\0\0\0", 8);
    return formats::with_bsp_entity_text(std::move(out), entities);
}

std::string text_of(const std::vector<std::byte>& bytes) { return {reinterpret_cast<const char*>(bytes.data()), bytes.size()}; }

} // namespace

TEST_CASE("Map patches: entities changed, removed and added") {
    formats::PatchedEntities map(kMap);
    map.apply("// A patch, laid out as the map's entities are.\n"
              "{\n\"#\" \"1\"\n\"?classname\" \"prop_dynamic\"\n\"skin\" \"2\"\n\"solid\" \"6\"\n}\n"
              "{\n\"#\" \"2\"\n\"-OnTrigger\" \"door,Open,,0,-1,,\"\n\"+OnTrigger\" \"door,Close,,0,-1,,\"\n}\n"
              "{\n\"#\" \"3\"\n\"?classname\" \"light\"\n\"-\" \"\"\n}\n"
              "{\n\"+\" \"guard\"\n\"classname\" \"npc_VHuman\"\n\"OnDeath\" \"a,b,,0,-1,,\"\n\"OnDeath\" \"c,d,say(\\\"x\\\"),0,-1,,\"\n}\n",
              0, "my.mod");
    CHECK(map.problems().empty());
    const std::string text = map.text();
    const auto now = formats::parse_bsp_entity_pairs(text);
    REQUIRE(now.size() == 6);
    CHECK(value(now[1], "skin") == "2");
    CHECK(value(now[1], "solid") == "6");
    CHECK(value(now[1], "origin") == "1 2 3");
    CHECK(now[2] == formats::BspEntityPairs{{"origin", "5 5 5"}, {"classname", "logic_relay"}, {"targetname", "relay"},
                                            {"OnTrigger", "x,RunScript,print(\"hi\"),1,-1,,"}, {"OnTrigger", "door,Close,,0,-1,,"}});
    CHECK(now[3].empty()); // Its place is kept.
    CHECK(value(now[4], "classname") == "light");
    CHECK(value(now[5], "openbl_id") == "my.mod/guard");
    CHECK(now[5][2].second == "c,d,say(\"x\"),0,-1,,");
    // What was not changed stays byte for byte.
    CHECK(text.starts_with(kMap.substr(0, kMap.find("{\n\"classname\" \"prop_dynamic\""))));
    CHECK(has(text, "{\n\"classname\" \"light\"\n\"origin\" \"9 9 9\"\n}\n"));

    // A second mod: the first one's new entity by its name, a key both set,
    // one already gone.
    map.apply("{\n\"#\" \"my.mod/guard\"\n\"health\" \"50\"\n}\n"
              "{\n\"#\" \"1\"\n\"skin\" \"3\"\n}\n"
              "{\n\"#\" \"3\"\n\"spawnflags\" \"1\"\n}\n",
              1, "other");
    const auto then = formats::parse_bsp_entity_pairs(map.text());
    CHECK(value(then[5], "health") == "50");
    CHECK(value(then[1], "skin") == "3");
    REQUIRE(map.overrides().size() == 1);
    CHECK(map.overrides()[0].owner == 1);
    CHECK(map.overrides()[0].loser == 0);
    CHECK(has(map.overrides()[0].entry, "door: skin"));
    REQUIRE(map.problems().size() == 1);
    CHECK(map.problems()[0].line == 9);
    CHECK(has(map.problems()[0].message, "removed"));
}

TEST_CASE("Map patches: an entity known by what it has, where the list is another's") {
    // Another copy of the map: one more entity before the door.
    const std::string other = kMap.substr(0, kMap.find("{\n\"classname\" \"prop_dynamic\"")) + "{\n\"classname\" \"info_null\"\n}\n" +
                              kMap.substr(kMap.find("{\n\"classname\" \"prop_dynamic\""));
    formats::PatchedEntities map(other);
    map.apply("{\n\"#\" \"1\"\n\"?classname\" \"prop_dynamic\"\n\"?targetname\" \"door\"\n\"skin\" \"2\"\n}\n" // Found a place on.
              "{\n\"#\" \"3\"\n\"?classname\" \"light\"\n\"?origin\" \"9 9 9\"\n\"-\" \"\"\n}\n"                // Two such: which?
              "{\n\"#\" \"1\"\n\"?classname\" \"func_door\"\n\"-\" \"\"\n}\n"                                    // None.
              "{\n\"#\" \"40\"\n\"-\" \"\"\n}\n{\n\"#\" \"0\"\n\"-\" \"\"\n}\n{\n\"skin\" \"1\"\n}\n"
              "{\n\"+\" \"no class\"\n\"origin\" \"0 0 0\"\n}\n{\n\"+\" \"a\"\n\"origin\" \"0 0 0\"\n}\n",
              0, "m");
    const auto now = formats::parse_bsp_entity_pairs(map.text());
    REQUIRE(now.size() == 6);
    CHECK(value(now[2], "skin") == "2");
    CHECK_FALSE(now[4].empty());
    REQUIRE(map.problems().size() == 7);
    CHECK(has(map.problems()[0].message, "2 entities of the map have classname light, origin 9 9 9"));
    CHECK(has(map.problems()[1].message, "no entity with classname func_door"));
    CHECK(has(map.problems()[2].message, "no entity #40"));
    CHECK(has(map.problems()[3].message, "the map itself"));
    CHECK(has(map.problems()[4].message, "which entity"));
    CHECK(has(map.problems()[5].message, "name"));
    CHECK(has(map.problems()[6].message, "no classname"));

    formats::PatchedEntities broken(kMap);
    broken.apply("{\n\"#\" \"1\"\n\"skin\" \"2\n", 0, "m");
    REQUIRE(broken.problems().size() == 1);
    CHECK(broken.text() == kMap);
}

TEST_CASE("Map patches: the patch that makes one list of entities from another") {
    CHECK(formats::diff_entities(kMap, kMap).patch.empty());
    // The door moved and reskinned, the relay's outputs in another order with
    // one more, a light gone, two entities new, and the list in another order.
    const std::string to = "{\n\"classname\" \"worldspawn\"\n\"skyname\" \"moon\"\n}\n"
                           "{\n\"classname\" \"info_target\"\n\"targetname\" \"new one\"\n}\n"
                           "{\n\"classname\" \"light\"\n\"origin\" \"9 9 9\"\n}\n"
                           "{\n\"origin\" \"5 5 5\"\n\"classname\" \"logic_relay\"\n\"targetname\" \"relay\"\n"
                           "\"OnTrigger\" \"x,RunScript,print(\\\"hi\\\"),1,-1,,\"\n\"OnTrigger\" \"door,Open,,0,-1,,\"\n\"OnTrigger\" \"y,Kill,,0,-1,,\"\n}\n"
                           "{\n\"classname\" \"prop_dynamic\"\n\"targetname\" \"door\"\n\"origin\" \"1 2 30\"\n\"skin\" \"4\"\n\"OnOpen\" \"a,b,,0,-1,,\"\n}\n"
                           "{\n\"classname\" \"light\"\n\"origin\" \"1 1 1\"\n\"_light\" \"255 255 255 200\"\n}\n";
    const formats::EntityDiff d = formats::diff_entities(kMap, to);
    CHECK(d.problem == "");
    CHECK(d.changed == 3);
    CHECK(d.removed == 1);
    CHECK(d.added == 2);
    CHECK(has(d.patch, "\"skyname\" \"moon\""));
    CHECK(has(d.patch, "\"?targetname\" \"door\""));
    CHECK(has(d.patch, "\"-OnTrigger\" \"\""));
    formats::PatchedEntities map(kMap);
    map.apply(d.patch, 0, "m");
    CHECK(map.problems().empty());
    const auto now = formats::parse_bsp_entity_pairs(map.text());
    REQUIRE(now.size() == 7);
    CHECK(value(now[0], "skyname") == "moon");
    CHECK(value(now[1], "origin") == "1 2 30");
    CHECK(now[2][3].second == "x,RunScript,print(\"hi\"),1,-1,,");
    CHECK(now[2][5].second == "y,Kill,,0,-1,,");
    CHECK((now[3].empty() != now[4].empty())); // One light of the two.

    // A pair without a key (a key blanked out by hand, as shipped maps have
    // them) is not the patch's matter: given its key back, the output is
    // added, and the entity is not taken for one to remove.
    const std::string blank = "{\n\"classname\" \"worldspawn\"\n}\n"
                              "{\n\"classname\" \"logic_relay\"\n\"targetname\" \"r\"\n\"\" \"a,Kill,,0,-1,,\"\n\"OnTrigger\" \"b,Kill,,0,-1,,\"\n}\n";
    const std::string mended = "{\n\"classname\" \"worldspawn\"\n}\n"
                               "{\n\"classname\" \"logic_relay\"\n\"targetname\" \"r\"\n\"OnTrigger\" \"a,Kill,,0,-1,,\"\n\"OnTrigger\" \"b,Kill,,0,-1,,\"\n}\n";
    CHECK(formats::diff_entities(blank, blank).patch.empty());
    for (const auto& [from, to] : {std::pair(blank, mended), std::pair(mended, blank)}) {
        const formats::EntityDiff e = formats::diff_entities(from, to);
        CHECK(e.problem == "");
        CHECK(e.changed == 1);
        CHECK(e.removed == 0);
        CHECK(!has(e.patch, "\"-\" \"\""));
        formats::PatchedEntities made(from);
        made.apply(e.patch, 0, "m");
        CHECK(made.problems().empty());
        const auto list = formats::parse_bsp_entity_pairs(made.text());
        REQUIRE(list.size() == 2);
        CHECK(std::count_if(list[1].begin(), list[1].end(), [](const auto& kv) { return kv.first == "OnTrigger"; }) == (to == mended ? 2 : 1));
    }
}

TEST_CASE("Map patches: a mod's patches/maps/<map>.ent, read with the map") {
    TempDir tmp;
    const auto root = tmp.path() / "game";
    std::filesystem::create_directories(root / "Vampire");
    formats::write_vpk(root / "Vampire" / "pack000.vpk", {});
    write_raw(root / "Vampire" / "maps" / "a.bsp", map_file(kMap));
    write_raw(root / "one" / "patches" / "maps" / "A.ent", bytes("{\n\"#\" \"1\"\n\"skin\" \"2\"\n}\n{\n\"+\" \"n\"\n\"classname\" \"info_null\"\n}\n"));
    write_raw(root / "two" / "patches" / "maps" / "a.ent", bytes("{\n\"#\" \"1\"\n\"skin\" \"5\"\n}\n{\n\"#\" \"9\"\n\"-\" \"\"\n}\n"));
    write_raw(root / "two" / "patches" / "maps" / "none.ent", bytes("{\n\"#\" \"1\"\n\"skin\" \"5\"\n}\n"));
    write_raw(root / "whole" / "maps" / "a.bsp", map_file(kMap));

    const vfs::GameFileSystem plain(root);
    CHECK(text_of(*plain.read("maps/a.bsp")) == text_of(map_file(kMap)));

    const vfs::GameFileSystem fs(root, {"one", "two"});
    CHECK(fs.patched_maps() == std::vector<std::string>{"maps/a.bsp", "maps/none.bsp"});
    vfs::GameFileSystem::MapPatchNotes notes;
    const auto map = fs.read_map("maps/A.bsp", notes);
    REQUIRE(map);
    const auto now = formats::parse_bsp_entity_pairs(formats::bsp_entity_text(*map));
    REQUIRE(now.size() == 6);
    CHECK(value(now[1], "skin") == "5");
    CHECK(value(now[5], "openbl_id") == "one/n");
    CHECK(text_of(*fs.read("maps/a.bsp")) == text_of(*map));
    REQUIRE(notes.problems.size() == 1);
    CHECK(notes.problems[0].mod == 1);
    CHECK(has(notes.problems[0].message, "line 5"));
    REQUIRE(notes.conflicts.size() == 1);
    CHECK(notes.conflicts[0].winner == 1);
    notes = {};
    CHECK_FALSE(fs.read_map("maps/none.bsp", notes));
    REQUIRE(notes.problems.size() == 1);
    CHECK(has(notes.problems[0].message, "no such map"));

    // A later mod's own copy of the map goes over an earlier one's patch.
    const vfs::GameFileSystem over(root, {"one", "whole"});
    notes = {};
    CHECK(text_of(*over.read_map("maps/a.bsp", notes)) == text_of(map_file(kMap)));
    REQUIRE(notes.conflicts.size() == 1);
    CHECK(notes.conflicts[0].entry.empty());

    // A whole map whose entities alone differ, as a patch.
    std::string changed = kMap;
    changed.replace(changed.find("\"skin\" \"0\""), 10, "\"skin\" \"7\"");
    write_raw(root / "whole" / "maps" / "a.bsp", map_file(changed));
    const vfs::GameFileSystem with(root, {"whole"});
    const auto patches = modding::patches_for_whole_files(plain, with);
    REQUIRE(patches.size() == 1);
    CHECK(patches[0].problem == "");
    CHECK(has(patches[0].patch, "\"skin\" \"7\""));
    CHECK(modding::patch_path(patches[0].path) == "patches/maps/a.ent");
}

TEST_CASE("Map patches: saves know their entities though a mod changes the map since") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    TempDir tmp;
    const auto mod = tmp.path() / "m";
    write_raw(mod / "openbl_mod.txt", bytes("\"Mod\"\n{\n\"id\" \"m\"\n}\n"));
    const auto patch = [&](const std::string& text) { write_raw(mod / "patches" / "maps" / "ch_cloud_1.ent", bytes(text)); };
    const auto add = [](const std::string& name) {
        return "{\n\"+\" \"" + name + "\"\n\"classname\" \"info_target\"\n\"targetname\" \"mod_" + name + "\"\n\"origin\" \"0 0 0\"\n}\n";
    };
    const auto one = [](sim::World& world, const std::string& name) {
        const auto found = world.find_by_name(name);
        return found.size() == 1 ? found.front() : sim::kNoEntity;
    };
    const game::SessionOptions options{"Brujah", true, [](std::string_view) {}, {}};

    // Without the mod: something made while playing, and the save.
    std::string plain;
    sim::EntityId made = sim::kNoEntity, player = sim::kNoEntity;
    std::size_t count = 0;
    {
        const vfs::GameFileSystem fs(*dir);
        game::Session session(fs, options);
        session.start("ch_cloud_1");
        count = session.bsp().entities.size();
        made = session.world().create({{"classname", "info_target"}, {"targetname", "made_here"}});
        session.world().spawn(made);
        player = session.world().player()->id();
        CHECK(static_cast<std::size_t>(player) >= count);
        plain = session.save_game({0.0f, 0.0f}, "plain");
    }

    // With the mod, which adds two entities: the save's own keep their
    // places, and the mod's come behind them.
    patch(add("first") + add("second") + "{\n\"#\" \"1\"\n\"-\" \"\"\n}\n");
    std::string modded;
    sim::EntityId first = sim::kNoEntity, second = sim::kNoEntity;
    {
        const vfs::GameFileSystem fs(*dir, {mod.string()});
        {
            game::Session fresh(fs, options);
            fresh.start("ch_cloud_1");
            CHECK(fresh.bsp().entities.size() == count + 2);
            CHECK(fresh.bsp().base_entities == count);
            CHECK(one(fresh.world(), "mod_first") == static_cast<sim::EntityId>(count));
            CHECK(fresh.world().entity(1)->classname().empty());
        }
        game::Session session(fs, options);
        session.load_game(plain);
        CHECK(session.world().player()->id() == player);
        CHECK(one(session.world(), "made_here") == made);
        first = one(session.world(), "mod_first");
        second = one(session.world(), "mod_second");
        CHECK(static_cast<std::size_t>(first) > static_cast<std::size_t>(std::max(made, player)));
        CHECK(second == first + 1);
        CHECK_FALSE(session.world().entity(first)->created()); // The map's, to all that draws them.
        modded = session.save_game({0.0f, 0.0f}, "modded");
    }

    // The mod changed: its first entity gone, a third new.
    patch(add("third") + add("second"));
    {
        const vfs::GameFileSystem fs(*dir, {mod.string()});
        std::string again;
        std::size_t entities = 0;
        {
            game::Session session(fs, options);
            session.load_game(modded);
            CHECK(session.world().player()->id() == player);
            CHECK(one(session.world(), "made_here") == made);
            CHECK(one(session.world(), "mod_second") == second);
            CHECK(one(session.world(), "mod_first") == sim::kNoEntity);
            CHECK(session.world().entity(first)->classname().empty());
            CHECK(one(session.world(), "mod_third") == second + 1);
            CHECK_FALSE(session.world().entity(1)->classname().empty()); // No longer removed.
            again = session.save_game({0.0f, 0.0f}, "again");
            entities = session.world().entity_count();
        }
        // And saved and loaded again as it is.
        game::Session next(fs, options);
        next.load_game(again);
        CHECK(one(next.world(), "mod_third") == second + 1);
        CHECK(one(next.world(), "made_here") == made);
        CHECK(next.world().entity_count() == entities);
    }

    // Without the mod again: its entities leave empty places.
    {
        const vfs::GameFileSystem fs(*dir);
        game::Session session(fs, options);
        session.load_game(modded);
        CHECK(session.world().player()->id() == player);
        CHECK(one(session.world(), "made_here") == made);
        CHECK(one(session.world(), "mod_second") == sim::kNoEntity);
    }
}
