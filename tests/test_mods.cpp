#include "openbl/formats/error.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/game/saves.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "openbl/vfs/mod_changes.hpp"
#include "openbl/vfs/mod_list.hpp"
#include "openbl/vfs/mod_package.hpp"
#include "openbl/vfs/mods.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>

using namespace openbl;
using namespace openbl::test;

namespace {

// An install with nothing in it, and a user folder's mods.
struct Install {
    TempDir tmp;
    std::filesystem::path root = tmp.path() / "game", user = tmp.path() / "user" / "mods";
    Install() {
        std::filesystem::create_directories(root / "Vampire");
        std::filesystem::create_directories(user);
        formats::write_vpk(root / "Vampire" / "pack000.vpk", {});
    }
    // A mod of OpenBL's with this in its manifest's block.
    void add(const std::string& folder, const std::string& manifest) {
        write_raw(user / folder / vfs::kModManifest, bytes("\"Mod\"\n{\n" + manifest + "\n}\n"));
    }
    std::string order(const std::vector<std::string>& wanted) {
        std::string out;
        for (const auto& mod : vfs::resolve_mods(root, user, wanted).mods) {
            out += (out.empty() ? "" : " ") + mod.id;
        }
        return out;
    }
    std::string error(const std::vector<std::string>& wanted) {
        try {
            vfs::resolve_mods(root, user, wanted);
        } catch (const formats::FormatError& e) {
            return e.what();
        }
        return "";
    }
};

bool has(const std::string& text, std::string_view part) {
    return text.find(part) != std::string::npos;
}

} // namespace

TEST_CASE("Mods: found beside the game and in the user folder") {
    Install in;
    write_raw(in.root / "Old_Patch" / "python" / "vamputil.py", bytes("x"));
    write_raw(in.root / "Old_Patch" / "dlls" / "vampire.dll", bytes("x"));
    write_raw(in.root / "Docs" / "Help" / "Readme", bytes("x"));
    in.add("clan-folder", "\"id\" \"Example.Clan\" \"name\" \"A Clan\" \"version\" \"1.2\" // Its comment.\n"
                          "\"needs\" { \"old_patch\" \"\" } \"after\" \"b\" \"after\" \"c\" \"conflicts\" \"d\"");
    in.add("bad", "\"name\" \"No id\"");

    const auto mods = vfs::find_mods(in.root, in.user);
    REQUIRE(mods.size() == 3);
    CHECK(mods[0].id == "bad");
    CHECK(has(mods[0].problem, "id"));
    CHECK(mods[1].id == "example.clan");
    CHECK(mods[1].name == "A Clan");
    CHECK(mods[1].version == "1.2");
    CHECK(mods[1].problem.empty());
    REQUIRE(mods[1].needs.size() == 1);
    CHECK(mods[1].needs[0].id == "old_patch");
    CHECK(mods[1].after == std::vector<std::string>{"b", "c"});
    CHECK(mods[1].conflicts == std::vector<std::string>{"d"});
    // One without a manifest goes by its folder.
    CHECK(mods[2].id == "old_patch");
    CHECK(mods[2].name == "Old_Patch");
    CHECK_FALSE(mods[2].manifest);
    CHECK(mods[2].native_code.size() == 1);
    CHECK(has(in.error({"bad"}), "no \"id\""));
}

TEST_CASE("Mods: the load order") {
    Install in;
    in.add("a", "\"id\" \"a\"");
    in.add("b", "\"id\" \"b\" \"version\" \"1.9\"");
    in.add("c", "\"id\" \"c\" \"needs\" { \"b\" \"1.5\" }");
    in.add("d", "\"id\" \"d\" \"after\" \"a\"");
    in.add("e", "\"id\" \"e\" \"needs\" { \"b\" \"1.10\" }");
    in.add("f", "\"id\" \"f\" \"needs\" { \"nowhere\" \"\" }");
    in.add("g", "\"id\" \"g\" \"conflicts\" \"a\"");
    in.add("h", "\"id\" \"h\" \"after\" \"i\"");
    in.add("i", "\"id\" \"i\" \"needs\" { \"h\" \"\" }");
    in.add("j", "\"id\" \"j\" \"needs\" { \"a\" \"2\" }");
    in.add("Folder Name", "\"id\" \"other\"");
    in.add("twin1", "\"id\" \"twin\"");
    in.add("twin2", "\"id\" \"twin\"");

    CHECK(in.order({}) == "");
    CHECK(in.order({"Vampire"}) == "");
    CHECK(in.order({"b", "a"}) == "b a"); // As asked.
    CHECK(in.order({"A", "a"}) == "a");
    CHECK(in.order({"folder name"}) == "other");
    CHECK(in.order({(in.user / "a").string()}) == "a");
    // What a mod needs is added, before it.
    CHECK(in.order({"a", "c"}) == "a b c");
    CHECK(in.order({"c", "b"}) == "b c");
    CHECK(vfs::resolve_mods(in.root, in.user, {"c"}).notes.size() == 1);
    // "after" orders the mods played, and adds none.
    CHECK(in.order({"d", "b", "a"}) == "a d b");
    CHECK(in.order({"d"}) == "d");
    // A version that is not told is let through, with a note.
    CHECK(in.order({"j"}) == "a j");
    CHECK(vfs::resolve_mods(in.root, in.user, {"j"}).notes.size() == 2);

    CHECK(has(in.error({"e"}), "1.10 or later, not 1.9"));
    CHECK(has(in.error({"f"}), "nowhere, which is not installed"));
    CHECK(has(in.error({"a", "g"}), "cannot be played with"));
    CHECK(in.error({"g"}).empty());
    CHECK(has(in.error({"i"}), "circle"));
    CHECK(has(in.error({"twin"}), "two mods are called twin"));
    CHECK(in.order({(in.user / "twin2").string()}) == "twin");
    CHECK(has(in.error({"zz"}), "found: a, b"));

    CHECK(vfs::compare_versions("1.10", "1.9") > 0);
    CHECK(vfs::compare_versions("1", "1.0.0") == 0);
    CHECK(vfs::compare_versions("0.9", "1") < 0);
}

TEST_CASE("Mods: the files in conflict") {
    Install in;
    write_raw(in.root / "Vampire" / "vdata" / "x.txt", bytes("game"));
    for (const char* id : {"a", "b", "c"}) {
        in.add(id, "\"id\" \"" + std::string(id) + "\"");
        write_raw(in.user / id / "vdata" / "x.txt", bytes(id));
        write_raw(in.user / id / "vdata" / "same.txt", bytes("same"));
        write_raw(in.user / id / "readme.txt", bytes(id));
    }
    write_raw(in.user / "a" / "vdata" / "only.txt", bytes("a"));
    // One mod's own loose file over its packed one is none.
    formats::write_vpk(in.user / "c" / "pack000.vpk",
                       std::vector<formats::VpkWriteEntry>{{"vdata/x.txt", bytes("packed")}});
    std::vector<std::string> folders;
    for (const char* id : {"a", "b", "c"}) {
        folders.push_back((in.user / id).string());
    }
    const vfs::GameFileSystem gfs(in.root, folders);
    CHECK_FALSE(gfs.exists(vfs::kModManifest));
    CHECK(*gfs.read("vdata/x.txt") == bytes("c"));
    const auto conflicts = gfs.conflicts();
    REQUIRE(conflicts.size() == 1);
    CHECK(conflicts[0].path == "vdata/x.txt");
    CHECK(gfs.mods()[conflicts[0].winner].id == "c");
    CHECK(conflicts[0].losers == std::vector<std::size_t>{0, 1});
}

TEST_CASE("Mods: sets") {
    Install in;
    in.add("a", "\"id\" \"a\"");
    in.add("b", "\"id\" \"b\"");
    write_raw(in.tmp.path() / "far off" / "vdata" / "x.txt", bytes("x"));
    const std::string far_off = (in.tmp.path() / "far off").string();

    const auto mods = vfs::resolve_mods(in.root, in.user, {"b", far_off, "a"}).mods;
    CHECK(vfs::unnamed_set(mods) == "+b+far off+a");
    const auto dir = in.tmp.path() / "modsets" / "Mine";
    REQUIRE(vfs::write_mod_set(dir, mods));
    // Those installed by id, the other by its path.
    const auto back = vfs::read_mod_set(dir);
    REQUIRE(back.size() == 3);
    CHECK(back[0] == "b");
    CHECK(in.order(back) == "b far off a");
    CHECK_THROWS_WITH_AS(vfs::read_mod_set(in.tmp.path() / "modsets" / "None"),
                         doctest::Contains("found: Mine"), formats::FormatError);

    CHECK(vfs::valid_set_name("My set-1.0"));
    for (const char* bad : {"", "+a", "..", "a/b", "a\\b", " a", "a ", "a:b"}) {
        CHECK_FALSE(vfs::valid_set_name(bad));
    }
    // Long names are cut, and stay apart.
    std::vector<vfs::ModInfo> many(30);
    for (std::size_t i = 0; i < many.size(); ++i) {
        many[i].id = "some_long_id_" + std::to_string(i);
    }
    const std::string one = vfs::unnamed_set(many);
    many.back().id = "another";
    CHECK(one.size() < 100);
    CHECK(one != vfs::unnamed_set(many));
}

TEST_CASE("Mods: saves say their mods, and which a set's list shows") {
    std::vector<vfs::ModInfo> now(2);
    now[0].id = "a";
    now[0].version = "2";
    now[1].id = "b";
    const auto changes = [&](std::string_view mods) {
        std::string out;
        const auto save = formats::read_state_tree("\"OpenBLSave\"\n{\n" + std::string(mods) + "\n}\n");
        REQUIRE(save);
        for (const std::string& line : game::saved_mod_changes(*save, now)) {
            out += (out.empty() ? "" : "; ") + line;
        }
        return out;
    };
    CHECK(changes("") == "");
    CHECK(changes("\"mods\" { \"a\" \"2\" \"b\" \"\" }") == "");
    CHECK(changes("\"mods\" { \"b\" \"\" \"a\" \"1\" }") == "a 2 in place of 1; in another load order");
    CHECK(changes("\"mods\" { \"c\" \"3\" \"b\" \"\" }") == "without c 3; with a 2 added");
    CHECK(changes("\"mods\" { }") == "with a 2 added; with b added");

    TempDir tmp;
    const auto save = [&](const char* file, const char* mods) {
        write_raw(tmp.path() / file, bytes("\"OpenBLSave\"\n{\n\"version\" \"1\"\n\"title\" \"" +
                                           std::string(file) + "\"\n" + mods + "\n}\n"));
    };
    save("shared/old.oblsave", "");
    save("shared/new.oblsave", "\"mods\" { }");
    save("set/own.oblsave", "\"mods\" { \"a\" \"2\" }");
    const auto shared = tmp.path() / "shared", set = tmp.path() / "set";
    CHECK(game::list_saves({shared}, shared, {}).size() == 2);
    const auto list = game::list_saves({set}, shared, {});
    REQUIRE(list.size() == 2); // Its own, and the one from before the sets.
    CHECK(list[0].name != "shared/new.oblsave");
    CHECK(list[1].name != "shared/new.oblsave");
}

TEST_CASE("Mods: the menu's list") {
    Install in;
    in.add("a", "\"id\" \"a\" \"name\" \"A\"");
    in.add("b", "\"id\" \"b\" \"name\" \"B\" \"needs\" { \"c\" \"\" }");
    in.add("c", "\"id\" \"c\" \"name\" \"C\"");
    in.add("d", "\"id\" \"d\" \"name\" \"D\" \"conflicts\" \"a\"");
    in.add("bad", "\"name\" \"No id\"");
    using Strings = std::vector<std::string>;

    const auto playing = vfs::resolve_mods(in.root, in.user, {"c", "a"}).mods;
    vfs::ModList list(in.root, in.user, playing);
    REQUIRE(list.entries().size() == 5);
    // Those played first, in their order; the rest by name.
    CHECK(list.entries()[0].mod.id == "c");
    CHECK(list.entries()[1].mod.id == "a");
    CHECK(list.entries()[2].mod.id == "b");
    CHECK(list.wanted() == Strings{"c", "a"});

    // The order is the player's.
    CHECK(list.move(1, -1) == 0);
    CHECK(list.move(0, -1) == 0);
    CHECK(list.wanted() == Strings{"a", "c"});
    // What another needs is added, and said.
    list.toggle(1);
    list.toggle(2);
    CHECK(list.wanted() == Strings{"a", "b"});
    REQUIRE(list.order().mods.size() == 3);
    CHECK(list.order().mods[1].id == "c");
    CHECK(list.order().notes.size() == 1);
    // Mods that cannot be played together: why not, until one is unticked.
    std::size_t d = 0, bad = 0;
    for (std::size_t i = 0; i < 5; ++i) {
        if (list.entries()[i].mod.id == "d") {
            d = i;
        }
        if (!list.entries()[i].mod.problem.empty()) {
            bad = i;
        }
    }
    REQUIRE(d != 0);
    REQUIRE(bad != 0);
    list.toggle(d);
    CHECK(has(list.problem(), "cannot be played with"));
    list.toggle(0);
    CHECK(list.problem().empty());
    list.toggle(bad);
    CHECK_FALSE(list.entries()[bad].on);
}

TEST_CASE("Mods: legacy ones and those made for OpenBL") {
    Install in;
    const auto legacy = [&](const std::string& folder, const std::string& file, const std::string& text = "x") {
        write_raw(in.root / folder / file, bytes(text));
    };
    legacy("Old", "vdata/system/a.txt");
    legacy("Old", "maps/m.bsp");
    legacy("CQM", "python/cqm_brujah.py");
    legacy("CQM", "cqm-readme.txt", "\t\tVTMB - Clan Quest Mod 4.1\r\n");
    legacy("tfn", "vdata/x.txt"); // The name alone: not The Final Nights.
    in.add("wrapped", "\"id\" \"wrapped\" \"name\" \"Wrapped\" \"version\" \"2.0\" \"made_for\" \"Original\"");
    in.add("own", "\"id\" \"own\" \"name\" \"Own\"");
    in.add("said", "\"id\" \"said\" \"name\" \"Said\" \"made_for\" \"openbl\"");
    in.add("odd", "\"id\" \"odd\" \"made_for\" \"windows\"");
    write_raw(in.user / "own" / "patches" / "vdata" / "system" / "a.txt", bytes("\"X\" { }"));
    write_raw(in.user / "own" / "patches" / "vdata" / "system" / "b.txt", bytes("\"X\" { }"));
    write_raw(in.user / "own" / "patches" / "maps" / "m.ent", bytes(""));

    for (const vfs::ModInfo& m : vfs::find_mods(in.root, in.user)) {
        CAPTURE(m.id);
        CHECK(m.legacy() == (m.id == "old" || m.id == "cqm" || m.id == "tfn" || m.id == "wrapped"));
        if (m.id == "cqm") {
            CHECK(m.name == "Clan Quest Mod");
            CHECK(m.author == "Burgermeister01");
            // To be shown only: a mod that needs it is told as before.
            CHECK(m.version.empty());
            CHECK(m.shown_version() == "4.1");
        }
        if (m.id == "tfn") {
            CHECK(m.name == "tfn");
            CHECK(m.shown_version().empty());
        }
        CHECK(has(m.problem, "made_for") == (m.id == "odd"));
    }

    // The folder played is the last legacy mod's, with a manifest or without.
    const auto played = [&](const std::vector<std::string>& wanted) {
        std::vector<std::string> folders;
        for (const auto& m : vfs::resolve_mods(in.root, in.user, wanted).mods) {
            folders.push_back(m.dir.string());
        }
        const std::string mounted = vfs::GameFileSystem(in.root, folders).played_folder();
        std::string known = vfs::played_folder_of(wanted, vfs::find_mods(in.root, in.user));
        CHECK(known.size() == mounted.size());
        return mounted;
    };
    CHECK(played({"old", "own"}) == "Old");
    CHECK(played({"old", "wrapped", "own"}) == "wrapped");
    CHECK(played({"said", "own"}) == "own");

    // Two of the three files it patches are brought whole by one after it.
    CHECK(vfs::resolve_mods(in.root, in.user, {"old", "own"}).notes.empty());
    const auto wrong = vfs::resolve_mods(in.root, in.user, {"own", "old"});
    CHECK(wrong.mods.front().id == "own"); // As asked: a set keeps its order.
    REQUIRE(wrong.notes.size() == 1);
    CHECK(has(wrong.notes[0], "Own loses its changes to 2 of 3 files: Old"));

    // The menu keeps them apart, the legacy ones first, and says so if they
    // were played otherwise.
    vfs::ModList list(in.root, in.user, wrong.mods);
    using Strings = std::vector<std::string>;
    CHECK(list.wanted() == Strings{"old", "own"});
    REQUIRE(list.order().notes.size() == 1);
    CHECK(has(list.order().notes[0], "+own+old"));
    CHECK(std::is_partitioned(list.entries().begin(), list.entries().end(), [](const auto& e) { return e.mod.legacy(); }));
    CHECK(list.entries()[0].mod.id == "old");
    CHECK(list.entries()[4].mod.id == "own");
    CHECK_FALSE(list.can_move(0, -1));
    CHECK(list.can_move(3, -1));
    CHECK_FALSE(list.can_move(3, 1)); // The next is OpenBL's.
    CHECK_FALSE(list.can_move(4, -1));
    CHECK(list.move(4, -1) == 4);
    CHECK(list.move(0, 1) == 1);
    CHECK(list.order().notes.empty());
    // One just installed goes to the end of its kind.
    vfs::ModInfo fresh;
    fresh.id = fresh.name = "fresh";
    CHECK(list.put(fresh) == 4);
    fresh.id = "newest";
    fresh.kind = vfs::ModKind::OpenBL;
    CHECK(list.put(fresh) == list.entries().size() - 1);
}

TEST_CASE("Mods: two legacy ones that are each most of a game") {
    Install in;
    for (int i = 0; i < 60; ++i) {
        const std::string file = "vdata/t" + std::to_string(i) + ".txt";
        write_raw(in.root / "Big" / file, bytes("one"));
        write_raw(in.root / "Large" / file, bytes("another"));
        write_raw(in.root / "Copy" / file, bytes("one"));
    }
    const auto notes = [&](const std::vector<std::string>& wanted) { return vfs::resolve_mods(in.root, in.user, wanted).notes; };
    REQUIRE(notes({"big", "large"}).size() == 1);
    CHECK(has(notes({"big", "large"})[0], "60 tables"));
    CHECK(has(notes({"big", "large"})[0], "Large, the lower one, wins"));
    CHECK(notes({"big", "copy"}).empty());
    CHECK(notes({"big"}).empty());
}

TEST_CASE("Mods: the game's folder the user chose") {
    TempDir tmp;
    const auto user = tmp.path() / "user";
    const auto game = tmp.path() / std::filesystem::path(u8"Oyunlar \u0131\u015f\u0131k") / "VtMB";
    CHECK_FALSE(vfs::read_game_dir(user));
    CHECK_FALSE(vfs::install_root(game));
    std::filesystem::create_directories(game / "Vampire");
    std::ofstream(game / "Vampire" / "pack000.vpk") << "x";
    CHECK(vfs::install_root(game) == game);
    CHECK(vfs::install_root(game / "Vampire") == game);
    CHECK(vfs::install_root(game / "Vampire" / "") == game);
    vfs::write_game_dir(user, game);
    CHECK(vfs::read_game_dir(user) == game);
    // Uninstalled or moved since: as if none was chosen.
    std::filesystem::remove(game / "Vampire" / "pack000.vpk");
    CHECK_FALSE(vfs::read_game_dir(user));
}

TEST_CASE("Mods: what changed in them while the game runs") {
    Install in;
    in.add("m", "\"id\" \"m\"");
    const auto dir = in.user / "m";
    write_raw(dir / "dlg" / "a.dlg", bytes("one"));
    write_raw(dir / "vdata" / "gone.txt", bytes("x"));
    const auto mods = vfs::resolve_mods(in.root, in.user, {"m"}).mods;
    const auto before = vfs::folder_files(mods);
    CHECK(before.size() == 3); // The manifest too.
    CHECK(vfs::changed_files(mods, before, before).empty());
    write_raw(dir / "dlg" / "a.dlg", bytes("another"));
    write_raw(dir / "patches" / "vdata" / "System" / "stats.txt", bytes("x"));
    std::filesystem::remove(dir / "vdata" / "gone.txt");
    CHECK(vfs::changed_files(mods, before, vfs::folder_files(mods)) ==
          std::vector<std::string>{"dlg/a.dlg", "vdata/gone.txt", "vdata/system/stats.txt"});

    // Taken into the files a game has mounted.
    vfs::GameFileSystem files(in.root, {dir.string()});
    CHECK_FALSE(files.exists("dlg/new.dlg"));
    files.set_fresh("dlg/New.dlg", bytes("fresh"));
    CHECK(files.exists("DLG\\new.dlg"));
    CHECK(files.read("dlg/new.dlg") == bytes("fresh"));
    files.set_fresh("dlg/a.dlg", bytes("fresh"));
    CHECK(files.read("dlg/a.dlg") == bytes("fresh"));
}

TEST_CASE("Mods: the editor asks the running game, and the game answers") {
    TempDir tmp;
    vfs::ChangeLine editor(tmp.path() / "user" / "changes.txt");
    const vfs::ChangeLine game(tmp.path() / "user" / "changes.txt");
    CHECK(game.asked().empty());
    editor.ask();
    const std::string first = game.asked();
    CHECK_FALSE(first.empty());
    CHECK_FALSE(editor.answer());
    game.reply(first, false, "It waits.");
    REQUIRE(editor.answer());
    CHECK_FALSE(editor.answer()->done);
    CHECK(editor.answer()->text == "It waits.");
    game.reply(first, true, "It is done.");
    CHECK(editor.answer()->done);
    CHECK(editor.answer()->text == "It is done.");
    editor.ask();
    CHECK(game.asked() != first);
    CHECK_FALSE(editor.answer()); // The answer there is to the last question.
}

TEST_CASE("Mods: the set the menu started last") {
    TempDir tmp;
    const auto user = tmp.path() / "user";
    CHECK_FALSE(vfs::take_last_set(user));
    vfs::write_last_set(user, "+a+b");
    CHECK(vfs::take_last_set(user) == std::string("+a+b"));
    CHECK_FALSE(vfs::take_last_set(user)); // Taken: a start that fails is not tried again.
    vfs::write_last_set(user, "../elsewhere");
    CHECK_FALSE(vfs::take_last_set(user));
    vfs::write_last_set(user, "Clans");
    vfs::write_last_set(user, "");
    CHECK_FALSE(vfs::take_last_set(user));
}

TEST_CASE("Mods: the format they are made for") {
    Install in;
    in.add("silent", "\"id\" \"silent\"");
    in.add("first", "\"id\" \"first\" \"format\" \"1.0\"");
    in.add("now", "\"id\" \"now\" \"format\" \"" + std::string(vfs::kModFormat) + "\"");
    in.add("later", "\"format\" \"999.0\" \"id\" \"later\"");
    in.add("later-no-id", "\"format\" \"999.0\" \"name\" \"x\"");
    in.add("words", "\"id\" \"words\" \"format\" \"newest\"");
    in.add("dots", "\"id\" \"dots\" \"format\" \"1..1\"");
    CHECK(in.order({"silent", "first", "now"}) == "silent first now");
    CHECK(has(in.error({"later"}), "999.0"));
    CHECK(has(in.error({"later"}), "newer OpenBL"));
    CHECK(has(in.error({"words"}), "not a version"));
    CHECK(has(in.error({"dots"}), "not a version"));
    for (const auto& mod : vfs::find_mods(in.root, in.user)) {
        if (mod.id == "silent" || mod.id == "first") {
            CHECK(mod.format == "1.0");
            CHECK(mod.problem.empty());
        }
        if (mod.id == "later-no-id") { // What is wrong first of all, not the id.
            CHECK(has(mod.problem, "newer OpenBL"));
        }
    }
}

namespace {

// A .zip of files stored as they are, as another program could write it.
std::string plain_zip(const std::vector<std::pair<std::string, std::string>>& files, std::uint32_t wrong_crc = 0) {
    std::string out, directory;
    const auto put = [](std::string& s, std::uint32_t v, int n) {
        for (int i = 0; i < n; ++i) {
            s += static_cast<char>(v >> (8 * i) & 0xff);
        }
    };
    for (const auto& [name, text] : files) {
        std::uint32_t crc = 0xffffffff;
        for (const char c : text) {
            crc ^= static_cast<unsigned char>(c);
            for (int i = 0; i < 8; ++i) {
                crc = crc >> 1 ^ (crc & 1 ? 0xedb88320u : 0);
            }
        }
        crc = ~crc ^ wrong_crc;
        std::string f;
        put(f, 20, 2);
        put(f, 0, 2);
        put(f, 0, 2);
        put(f, 0, 4);
        put(f, crc, 4);
        put(f, static_cast<std::uint32_t>(text.size()), 4);
        put(f, static_cast<std::uint32_t>(text.size()), 4);
        put(f, static_cast<std::uint32_t>(name.size()), 2);
        put(f, 0, 2);
        put(directory, 0x02014b50, 4);
        put(directory, 20, 2);
        directory += f;
        put(directory, 0, 4);
        put(directory, 0, 2);
        put(directory, 0, 4);
        put(directory, static_cast<std::uint32_t>(out.size()), 4);
        directory += name;
        put(out, 0x04034b50, 4);
        out += f + name + text;
    }
    const auto at = static_cast<std::uint32_t>(out.size());
    out += directory;
    put(out, 0x06054b50, 4);
    put(out, 0, 4);
    put(out, static_cast<std::uint32_t>(files.size()), 2);
    put(out, static_cast<std::uint32_t>(files.size()), 2);
    put(out, static_cast<std::uint32_t>(directory.size()), 4);
    put(out, at, 4);
    put(out, 0, 2);
    return out;
}

std::string text_of(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

template <class F> std::string why_not(F&& f) {
    try {
        f();
    } catch (const formats::FormatError& e) {
        return e.what();
    }
    return "";
}

} // namespace

TEST_CASE("Mods: packed in one file and installed from it") {
    Install in;
    in.add("work", "\"id\" \"me.mod\" \"name\" \"Mine\" \"version\" \"1.1\"");
    std::string large;
    for (int i = 0; i < 300000; ++i) {
        large += static_cast<char>(i * 7919 >> 5);
    }
    write_raw(in.user / "work" / "sound" / "large.wav", bytes(large));
    write_raw(in.user / "work" / "dlg" / u8"Gr\u00fcn.dlg", bytes("a"));
    write_raw(in.user / "work" / "vdata" / "empty.txt", bytes(""));
    write_raw(in.user / "work" / "vdata" / "same.txt", bytes("s"));
    write_raw(in.user / "work" / ".git" / "config", bytes("x"));
    write_raw(in.user / "work" / "tool.EXE", bytes("x"));
    const auto zip = in.tmp.path() / "out" / "a.zip";
    const auto packed = vfs::pack_mod(in.user / "work", zip, {"vdata/same.txt"});
    CHECK(packed.files == 4);
    CHECK(packed.left_out == std::vector<std::string>{".git/", "tool.EXE"});
    CHECK(packed.packed == std::filesystem::file_size(zip));
    const std::string first = text_of(zip);
    vfs::pack_mod(in.user / "work", zip, {"vdata/same.txt"});
    CHECK(text_of(zip) == first);

    const auto package = vfs::open_mod_package(zip);
    REQUIRE(package.mods.size() == 1);
    CHECK(package.mods[0].info.name == "Mine");
    CHECK(package.mods[0].info.version == "1.1");
    CHECK(package.mods[0].bytes == packed.bytes);
    // For someone who has none, and then one who has another version.
    const auto other = in.tmp.path() / "other";
    CHECK(vfs::replaced_by(package, in.root, other).empty());
    auto done = vfs::install_mod_package(package, in.root, other);
    REQUIRE(done.mods.size() == 1);
    CHECK(done.kept.empty());
    CHECK(done.mods[0].id == "me.mod");
    CHECK(text_of(other / "mods" / "me.mod" / "sound" / "large.wav") == large);
    CHECK(text_of(other / "mods" / "me.mod" / "dlg" / u8"Gr\u00fcn.dlg") == "a");
    CHECK(std::filesystem::exists(other / "mods" / "me.mod" / "vdata" / "empty.txt"));
    write_raw(other / "mods" / "me.mod" / "mine.txt", bytes("changed"));
    REQUIRE(vfs::replaced_by(package, in.root, other).size() == 1);
    done = vfs::install_mod_package(package, in.root, other);
    REQUIRE(done.kept.size() == 1);
    CHECK(text_of(done.kept[0] / "mine.txt") == "changed");
    CHECK_FALSE(std::filesystem::exists(other / "mods" / "me.mod" / "mine.txt"));
    CHECK_FALSE(std::filesystem::exists(other / "installing"));

    // Cut short, and with a byte changed.
    write_raw(in.tmp.path() / "short.zip", bytes(first.substr(0, first.size() / 2)));
    CHECK(has(why_not([&] { vfs::open_mod_package(in.tmp.path() / "short.zip"); }), "no .zip"));
    std::string wrong = first;
    wrong[wrong.size() / 2] ^= 1;
    write_raw(in.tmp.path() / "wrong.zip", bytes(wrong));
    CHECK(has(why_not([&] { vfs::install_mod_package(vfs::open_mod_package(in.tmp.path() / "wrong.zip"), in.root, other); }), "damaged"));
    CHECK(text_of(other / "mods" / "me.mod" / "sound" / "large.wav") == large); // As it was.
    CHECK_FALSE(std::filesystem::exists(other / "installing"));
}

TEST_CASE("Mods: packages as others make them") {
    Install in;
    const auto user = in.tmp.path() / "user";
    const auto zip = in.tmp.path() / "Some Mod 2.zip";
    const auto put = [&](const std::vector<std::pair<std::string, std::string>>& files, std::uint32_t wrong = 0) {
        write_raw(zip, bytes(plain_zip(files, wrong)));
    };
    const auto folders = [&] {
        std::string out;
        for (const auto& m : vfs::open_mod_package(zip).mods) {
            out += m.info.dir.string() + ":" + std::to_string(m.files) + " ";
        }
        return out;
    };
    // The mod's folder, deeper and beside a text; its folders at the top; in Vampire; two of them.
    put({{"readme.txt", "x"}, {"Pack\\Old_Mod\\python\\vdata\\a.py", "x"}, {"Pack\\Old_Mod\\pack100.vpk", "x"}});
    CHECK(folders() == "Old_Mod:2 ");
    put({{"python/a.py", "x"}, {"readme.txt", "x"}});
    CHECK(folders() == "Some Mod 2:2 ");
    put({{"Vampire/dlg/a.dlg", "x"}});
    CHECK(folders() == "Some Mod 2:1 ");
    put({{"one/openbl_mod.txt", "\"Mod\" { \"id\" \"a.one\" }"}, {"one/patches/vdata/x.txt", "x"}, {"two/vdata/x.txt", "x"}});
    CHECK(folders() == "a.one:2 two:1 ");
    CHECK(vfs::install_mod_package(vfs::open_mod_package(zip), in.root, user).mods.size() == 2);
    CHECK(text_of(in.user / "two" / "vdata" / "x.txt") == "x");

    // Out of the folder, or names Windows gives a meaning.
    for (const char* bad : {"m/python/../../../evil.py", "m/python/C:/evil.py", "m/python//evil.py", "m/python/nul.py", "m/python/a.py. ",
                            "m/python/a.py:b"}) {
        put({{"m/vdata/x.txt", "x"}, {bad, "x"}});
        CHECK_MESSAGE(has(why_not([&] { vfs::open_mod_package(zip); }), "not allowed"), bad);
    }
    put({{"readme.txt", "x"}});
    CHECK(has(why_not([&] { vfs::open_mod_package(zip); }), "no mod"));
    put({{"m/openbl_mod.txt", "\"Mod\" { \"id\" \"m\" \"format\" \"9.0\" }"}});
    CHECK(has(why_not([&] { vfs::open_mod_package(zip); }), "newer OpenBL"));
    put({{"m/vdata/x.txt", "x"}}, 1);
    CHECK(has(why_not([&] { vfs::install_mod_package(vfs::open_mod_package(zip), in.root, user); }), "damaged"));
    CHECK_FALSE(std::filesystem::exists(in.user / "m"));
    write_raw(zip, bytes("Rar!....................................."));
    CHECK(has(why_not([&] { vfs::open_mod_package(zip); }), "another kind"));

    // One in the game's own folder is never touched.
    write_raw(in.root / "Old_Mod" / "python" / "a.py", bytes("x"));
    put({{"Old_Mod/python/a.py", "y"}});
    CHECK(has(why_not([&] { vfs::install_mod_package(vfs::open_mod_package(zip), in.root, user); }), "game's own folder"));
}
