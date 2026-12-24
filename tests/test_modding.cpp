#include "openbl/formats/dlg.hpp"
#include "openbl/modding/mod_check.hpp"
#include "openbl/modding/mod_patches.hpp"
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
