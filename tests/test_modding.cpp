#include "openbl/formats/dlg.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/kv_patch.hpp"
#include "openbl/modding/mod_check.hpp"
#include "openbl/modding/mod_patches.hpp"
#include "openbl/modding/project.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <fstream>

using namespace openbl;
using namespace openbl::test;
using modding::Finding;

namespace {

bool has(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }

void write(const std::filesystem::path& file, const std::string& text) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

const std::string kDlg = "{\t1\t}{\tHello.\t}{\tHello.\t}{\t#\t}{\t\t}{\t\t}{}{}{}{}{}{}{}\r\n"
                         "{\t2\t}{\tBye.\t}{\tBye.\t}{\t0\t}{\tHumanity 5\t}{\t\t}{}{}{}{}{}{}{\tAdieu.\t}\r\n"
                         "{\t3\t}{\t\t}{\t\t}{\t\t}{\t\t}{\t\t}{}{}{}{}{}{}{}\r\n";

} // namespace

TEST_CASE("Dialogue patches worked out from a changed dialogue") {
    CHECK(formats::diff_dlg(kDlg, kDlg).patch == "");
    std::string to = kDlg;
    to.replace(to.find("Humanity 5"), 10, "Humanity 7");
    CHECK(formats::diff_dlg(kDlg, to).patch == "{\t2\t}{\t\t}{\t\t}{\t\t}{\tHumanity 7\t}\r\n");
    to = kDlg;
    to.replace(to.find("Humanity 5"), 10, "");
    CHECK(formats::diff_dlg(kDlg, to).patch == "{\t2\t}{\t\t}{\t\t}{\t\t}{\t-\t}\r\n");
    // One taken away, one in an empty row, one at the end.
    to = kDlg.substr(0, kDlg.find("{\t2")) + "{\t3\t}{\tYes?\t}{\tYes?\t}{\t1\t}{\t\t}{\t\t}{}{}{}{}{}{}{}\r\n" +
         "{\t9\t}{\tNo.\t}{\tNo.\t}{\t0\t}{\t\t}{\t\t}{}{}{}{}{}{}{}\r\n";
    const formats::DlgDiff d = formats::diff_dlg(kDlg, to);
    CHECK(d.problem == "");
    CHECK(d.patch == "{\t2\t}{\t-\t}\r\n{\t3\t}{\tYes?\t}{\tYes?\t}{\t1\t}\r\n{\t9\t}{\tNo.\t}{\tNo.\t}{\t0\t}\r\n");
}

TEST_CASE("Checking a mod: the examples have no mistakes") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    for (const char* name : {"example_clan", "example_discipline"}) {
        CAPTURE(name);
        for (const Finding& f : modding::check_mod(*dir, {}, (std::filesystem::path(OPENBL_EXAMPLES_DIR) / name).string())) {
            CHECK_MESSAGE(false, f.path << ": " << f.message);
        }
    }
}

TEST_CASE("Checking a mod: each kind of mistake is found, and none of the game's own") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    TempDir tmp;
    const auto mod = tmp.path() / "faulty";
    const auto files = [&] { return vfs::GameFileSystem(*dir); }();
    write(mod / "openbl_mod.txt", "Mod { id faulty name Faulty }");
    write(mod / "patches/vdata/system/stats.txt",
          "StatData { Disciplines {\n+Stat { Name A InternalName Test_Oneself Is_Instant 1 Max 5 Gfx_Orb hud/none }\n"
          "+Stat { Name B InternalName Test_Aimed Is_Instant 0 Max 2 }\n} NoSuch[ID=1] { x 1 } }");
    write(mod / "vdata/system/disciplinetgt_test.txt",
          "DisciplineTgtList { DisciplineTgt { Name P InternalName Test_P Discipline Test_Aimed Level 1 } }");
    write(mod / "patches/vdata/system/feats.txt",
          "FeatData { Feats { +Feat { Name F InternalName Test_F Base0 Nimbleness SheetGroup Wrong } } }");
    write(mod / "patches/python/vamputil.py", "def Fine():\n    pass\n\ndef Broken(:\n    pass\n");
    write(mod / "python/faulty_new.py", "x = 1\r\ny = (\r\n");
    write(mod / "dlg/faulty.dlg", "{1}{Hello.}{Hello.}{#}{npc.SetDisposition(\"Joy\", }{}{}{}{}{}{}{}{}\r\n"
                                  "{2}{Bye.}{Bye.}{7}{Humanity 5}{}{}{}{}{}{}{}{}\r\n"
                                  "{3}{Why?}{Why?}{2}{pc.x ==}{G.Fine = 1}{}{}{}{}{}{}{}\r\n");
    write(mod / "materials/faulty/x.vmt", "UnlitGeneric { $basetexture faulty/none }");
    write(mod / "vdata/system/faulty.txt", "A { B 1");
    // Whole, with one entry changed.
    const auto feats = files.read("vdata/system/histories000.txt");
    REQUIRE(feats);
    std::string whole(reinterpret_cast<const char*>(feats->data()), feats->size());
    write(mod / "vdata/system/histories000.txt", whole + "\r\n// More.\r\n");

    const auto found = modding::check_mod(*dir, {}, mod.string());
    std::size_t errors = 0, expected = 0;
    const auto expect = [&](Finding::Kind kind, std::string_view path, std::string_view message, std::size_t line = 0) {
        expected += kind == Finding::Kind::Error ? 1 : 0;
        CHECK_MESSAGE(std::any_of(found.begin(), found.end(), [&](const Finding& f) {
            return f.kind == kind && has(f.path, path) && has(f.message, message) && (line == 0 || f.line == line);
        }), std::string(message));
    };
    using enum Finding::Kind;
    expect(Error, "patches/vdata/system/stats.txt", "not found");
    expect(Error, "stats.txt", "no Active_Test_Oneself");
    expect(Warning, "stats.txt", "materials/hud/none.vmt");
    expect(Error, "disciplinetgt", "Test_Aimed has no power for level 2");
    expect(Error, "feats.txt", "no stat Nimbleness");
    expect(Error, "feats.txt", "no group Wrong");
    expect(Error, "patches/python/vamputil.py", "SyntaxError", 4);
    expect(Error, "python/faulty_new.py", "SyntaxError");
    expect(Error, "dlg/faulty.dlg", "line 1's statements", 1);
    expect(Error, "dlg/faulty.dlg", "line 2 leads to 7", 2);
    expect(Error, "dlg/faulty.dlg", "line 3 leads to 2, which is not", 3);
    expect(Error, "dlg/faulty.dlg", "line 3's condition", 3);
    expect(Warning, "materials/faulty/x.vmt", "materials/faulty/none");
    expect(Error, "vdata/system/faulty.txt", "not closed");
    expect(Note, "histories000.txt", "it can go");
    for (const Finding& f : found) {
        errors += f.kind == Error ? 1 : 0;
    }
    CHECK(errors == expected);
    if (errors != expected) {
        for (const Finding& f : found) {
            MESSAGE(f.path << ":" << f.line << ": " << f.message);
        }
    }
    // One that cannot be loaded at all.
    write(mod / "openbl_mod.txt", "Mod { id faulty format 99.0 }");
    const auto unusable = modding::check_mod(*dir, {}, mod.string());
    REQUIRE(unusable.size() == 1);
    CHECK(has(unusable[0].message, "newer OpenBL"));
}

TEST_CASE("A table beside the one it was made from") {
    const auto was = formats::parse_keyvalues("A { ID 1 x 1 } A { ID 2 x 1 y 2 } b 3");
    const auto now = formats::parse_keyvalues("A { ID 1 x 1 } A { ID 9 x 1 } A { ID 2 x 5 } b 3 c 4");
    const formats::KvCompared c = formats::compare_keyvalues(was.roots, now.roots);
    REQUIRE(c.children.size() == 5);
    CHECK(c.changed);
    CHECK_FALSE(c.children[0].changed);
    CHECK(c.children[1].was == nullptr);
    CHECK(c.children[2].was == &was.roots[1]);
    CHECK(c.children[2].children[1].was->value == "1");
    REQUIRE(c.children[2].gone.size() == 1);
    CHECK(c.children[2].gone[0]->key == "y");
    CHECK_FALSE(c.children[3].changed);
    CHECK(c.children[4].was == nullptr);
    CHECK_FALSE(formats::keyvalues_difference(formats::write_keyvalues(now.roots), "A { ID 1 x 1 } A { ID 9 x 1 } A { ID 2 x 5 } b 3 c 4"));
}

TEST_CASE("Making a mod: tables and scripts saved as patches, and taken back") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    using modding::ModProject;
    using State = ModProject::State;
    TempDir tmp;
    const auto mods = tmp.path() / "mods";
    CHECK_THROWS(modding::create_mod(mods, {"No Spaces", "", "", "", {}}));
    CHECK_THROWS(modding::create_mod(mods, {"..", "", "", "", {}}));
    const auto folder = modding::create_mod(mods, {"my.mod", "My \"Mod\"", "Me", "", {}});
    CHECK_THROWS(modding::create_mod(mods, {"my.mod", "", "", "", {}}));

    const std::string stats = "vdata/system/stats.txt";
    {
        ModProject p(*dir, mods, "my.mod");
        CHECK(p.info().name == "My 'Mod'");
        CHECK(p.editable());
        CHECK(p.state(stats) == State::Game);
        const auto files = p.files();
        CHECK(std::any_of(files.begin(), files.end(), [&](const auto& f) { return f.path == stats; }));
        auto doc = formats::parse_keyvalues(*p.text(stats), {.escaped_quotes = true});
        CHECK(p.save_table(stats, doc.roots).state == State::Game); // As it was: nothing written.
        CHECK_FALSE(std::filesystem::exists(folder / "patches"));
        doc.roots[0].children.push_back({"Test", "1"});
        CHECK(p.save_table(stats, doc.roots).state == State::Patched);
        CHECK(p.patch(stats) == "\"StatData\"\n{\n\t\"Test\"\t\"1\"\n}\n");
        CHECK(p.save_table("vdata/system/clandoc_mine.txt", formats::parse_keyvalues("A { b 1 }").roots).state == State::New);
        CHECK(p.save_script("python/vamputil.py", "x = 1\n").state == State::Patched);
        CHECK(p.save_script("python/mine.py", "x = 1\n").state == State::New);
    }
    // Opened again, it is as it was left; the game loads it so.
    ModProject p(*dir, mods, folder.string());
    CHECK(p.state(stats) == State::Patched);
    const vfs::GameFileSystem played(*dir, {folder.string()});
    CHECK(played.patch_problems().empty());
    const auto data = played.read(stats);
    REQUIRE(data);
    CHECK(std::string(reinterpret_cast<const char*>(data->data()), data->size()) == *p.text(stats));
    // One of the mod's own keeps its comments as it is changed.
    write(folder / "vdata/system/clandoc_mine.txt", "// Mine\r\nA\r\n{\r\n\tb 1 // One\r\n}\r\n");
    CHECK(p.save_table("vdata/system/clandoc_mine.txt", formats::parse_keyvalues("A { b 2 }").roots).state == State::New);
    CHECK(*p.text("vdata/system/clandoc_mine.txt") == "// Mine\r\nA\r\n{\r\n\tb \"2\" // One\r\n}\r\n");
    p.revert(stats);
    p.revert("python/vamputil.py");
    CHECK(p.state(stats) == State::Game);
    CHECK_FALSE(std::filesystem::exists(folder / "patches"));
    // A mod in the game's folder is never written to.
    CHECK(std::filesystem::exists(folder / "openbl_mod.txt"));
}
