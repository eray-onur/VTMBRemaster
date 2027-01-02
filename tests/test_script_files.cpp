#include "openbl/script/python_host.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "openbl/vfs/script_files.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <fstream>
#include <iterator>
#include <memory>

using namespace openbl;
using namespace openbl::test;
using vfs::ScriptFiles;
using Error = ScriptFiles::Error;

namespace {

std::string on_disk(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// An install with one mod, played as a set.
struct Played {
    TempDir tmp;
    std::filesystem::path root = tmp.path() / "game", mod = root / "The_Mod", set = tmp.path() / "user" / "set";
    std::unique_ptr<vfs::GameFileSystem> game;
    Played() {
        std::filesystem::create_directories(root / "Vampire" / "cfg");
        std::filesystem::create_directories(root / "Bin");
        formats::write_vpk(root / "Vampire" / "pack000.vpk", {});
        write_raw(tmp.path() / "secret.txt", bytes("secret"));
        write_raw(root / "Bin" / "x.dll", bytes("dll"));
        write_raw(mod / "vdata" / "pc.txt", bytes("one\r\ntwo\r\n"));
        write_raw(mod / "cfg" / "autoexec.cfg", bytes("alias a b"));
        game = std::make_unique<vfs::GameFileSystem>(root, std::vector<std::string>{"The_Mod"});
    }
    ScriptFiles::Options options() {
        return {root, game->mods(), set / "files", {}, "The_Mod", set / "cfg" / "config.cfg"};
    }
    std::string read(std::string_view path) const {
        const auto data = game->read(path);
        return data ? std::string(reinterpret_cast<const char*>(data->data()), data->size()) : "(none)";
    }
};

} // namespace

TEST_CASE("Script files: paths stay under the made-up working folder") {
    using F = ScriptFiles;
    CHECK(F::resolve("The_Mod/cfg/Console.cfg") == "the_mod/cfg/console.cfg");
    CHECK(F::resolve("C:\\Game\\The_Mod\\cfg\\a.cfg") == "the_mod/cfg/a.cfg");
    CHECK(F::resolve("c:/game//The_Mod/./a") == "the_mod/a");
    CHECK(F::resolve("C:\\Game") == "");
    CHECK(F::resolve("The_Mod\\sound\\need - hunter.wav") == "the_mod/sound/need - hunter.wav");
    CHECK(F::resolve("The_Mod/comma.txt") == "the_mod/comma.txt");
    for (const char* bad : {"C:\\Windows\\x", "C:x", "D:\\Game\\x", "\\\\server\\share", "/etc/passwd", "\\x", "../x",
                            "The_Mod/../../x", "The_Mod/..", "The_Mod/...", "The_Mod/a:stream", "The_Mod/NUL",
                            "The_Mod/con.txt", "The_Mod/com1", "The_Mod/lpt9.cfg", "The_Mod/a ", "The_Mod/a.",
                            "The_Mod/a?", "The_Mod/a\nb", "C:\\Games\\x", "C:\\Game\\C:\\x", "\\\\?\\C:\\x"}) {
        CAPTURE(bad);
        CHECK_FALSE(F::resolve(bad).has_value());
    }
}

TEST_CASE("Script files: the install is read, and what is written is kept in the set") {
    Played p;
    ScriptFiles files(p.options(), p.game.get());
    std::string data;
    CHECK(files.read("The_Mod/vdata/pc.txt", data) == Error::None);
    CHECK(data == "one\r\ntwo\r\n");
    CHECK(files.read("Bin/x.dll", data) == Error::NotFound); // No mod's folder.
    CHECK(files.read("..\\secret.txt", data) == Error::Denied);
    CHECK(files.read("The_Mod/vdata", data) == Error::IsFolder);

    CHECK(files.write("the_mod/vdata/pc.txt", "new") == Error::None);
    CHECK(files.read("The_Mod/vdata/pc.txt", data) == Error::None);
    CHECK(data == "new");
    CHECK(on_disk(p.mod / "vdata" / "pc.txt") == "one\r\ntwo\r\n"); // The install's as it was.
    CHECK(on_disk(p.set / "files" / "the_mod" / "vdata" / "pc.txt") == "new");
    CHECK(p.read("vdata/pc.txt") == "new"); // The game sees it.
    // Who keeps what they read is told, each once.
    std::uint64_t turn = 0;
    CHECK(p.game->changed_since(turn) == std::vector<std::string>{"vdata/pc.txt"});
    CHECK(p.game->changed_since(turn).empty());
    CHECK(files.write("The_Mod/vdata/pc.txt", "newer") == Error::None);
    CHECK(files.write("The_Mod/vdata/pc.txt", "new") == Error::None);
    CHECK(p.game->changed_since(turn) == std::vector<std::string>{"vdata/pc.txt"});
    CHECK(files.write("Vampire/cfg/a.cfg", "x") == Error::None);
    CHECK_FALSE(p.game->exists("cfg/a.cfg")); // Not of the folder played.

    CHECK(files.write("x.txt", "x") == Error::Denied);
    CHECK(files.write("Bin/x.dll", "x") == Error::NotFound);
    CHECK(files.write("The_Mod/nowhere/x.txt", "x") == Error::NotFound);
    CHECK(files.make_folder("The_Mod/nowhere") == Error::None);
    CHECK(files.make_folder("The_Mod/nowhere") == Error::Exists);
    CHECK(files.write("The_Mod/nowhere/x.txt", "x") == Error::None);
    CHECK(files.list("The_Mod") == std::vector<std::string>{"cfg", "nowhere", "vdata"});
    CHECK(files.list("") == std::vector<std::string>{"The_Mod", "Vampire"});
    CHECK(files.remove_folder("The_Mod/nowhere") == Error::NotEmpty);
    CHECK(files.rename("The_Mod/nowhere/x.txt", "The_Mod/vdata/y.txt") == Error::None);
    CHECK(files.remove_folder("The_Mod/nowhere") == Error::None);
    CHECK(p.game->exists("vdata/y.txt"));
    CHECK(files.write("The_Mod/big", std::string(ScriptFiles::kMaxFile + 1, 'x')) == Error::TooLarge);

    // Kept for the next run, until it is removed; the install's own cannot be.
    p.game = std::make_unique<vfs::GameFileSystem>(p.root, std::vector<std::string>{"The_Mod"});
    CHECK(p.read("vdata/pc.txt") == "one\r\ntwo\r\n");
    ScriptFiles again(p.options(), p.game.get());
    CHECK(p.read("vdata/pc.txt") == "new");
    p.game->changed_since(turn = 0);
    CHECK(again.remove("The_Mod/vdata/pc.txt") == Error::None);
    CHECK(p.game->changed_since(turn) == std::vector<std::string>{"vdata/pc.txt"});
    CHECK(p.read("vdata/pc.txt") == "one\r\ntwo\r\n");
    CHECK(again.remove("The_Mod/vdata/pc.txt") == Error::Denied);
    CHECK(on_disk(p.mod / "vdata" / "pc.txt") == "one\r\ntwo\r\n");
}

TEST_CASE("Script files: the settings in force are the played folder's config.cfg") {
    Played p;
    ScriptFiles files(p.options(), p.game.get());
    std::string data;
    CHECK(files.read("The_Mod/cfg/config.cfg", data) == Error::NotFound);
    write_raw(p.set / "cfg" / "config.cfg", bytes("bind a b"));
    CHECK(files.read("The_Mod/cfg/config.cfg", data) == Error::None);
    CHECK(data == "bind a b");
    // Written by a script, it is that until the game writes its own again.
    std::filesystem::last_write_time(p.set / "cfg" / "config.cfg",
                                     std::filesystem::file_time_type::clock::now() - std::chrono::seconds(10));
    CHECK(files.write("The_Mod/cfg/config.cfg", "bind c d") == Error::None);
    CHECK(files.read("The_Mod/cfg/config.cfg", data) == Error::None);
    CHECK(data == "bind c d");
    CHECK(on_disk(p.set / "cfg" / "config.cfg") == "bind a b");
    CHECK_FALSE(p.game->exists("cfg/config.cfg"));
    std::filesystem::last_write_time(p.set / "cfg" / "config.cfg",
                                     std::filesystem::file_time_type::clock::now() + std::chrono::seconds(10));
    CHECK(files.read("The_Mod/cfg/config.cfg", data) == Error::None);
    CHECK(data == "bind a b");
}

TEST_CASE("Script files: another set's export is found, and not written") {
    Played p;
    const auto other = p.tmp.path() / "user" / "other" / "files";
    write_raw(other / "part_one" / "characters" / "ann.txt", bytes("ann"));
    write_raw(other / "the_mod" / "vdata" / "x.txt", bytes("theirs"));
    auto options = p.options();
    options.others = {other};
    ScriptFiles files(options, p.game.get());
    std::string data;
    CHECK(files.read("Part_One/characters/ann.txt", data) == Error::None);
    CHECK(data == "ann");
    CHECK(files.stat("Part_One/characters")->folder);
    CHECK_FALSE(files.stat("The_Mod/vdata/x.txt").has_value()); // The mod played is this set's alone.
    CHECK(files.write("Part_One/characters/ann.txt", "new") == Error::None);
    CHECK(on_disk(other / "part_one" / "characters" / "ann.txt") == "ann");
}

TEST_CASE("Script files: another set's settings stand for its folder's config.cfg") {
    Played p;
    write_raw(p.root / "Part_One" / "cfg" / "config.cfg", bytes("bind w shipped"));
    const auto theirs = p.tmp.path() / "user" / "other" / "cfg" / "config.cfg";
    auto options = p.options();
    options.mods.push_back(vfs::read_mod(p.root / "Part_One"));
    {
        // Nobody has played it: the file the mod ships.
        ScriptFiles files(options, p.game.get());
        std::string data;
        CHECK(files.read("Part_One/cfg/config.cfg", data) == Error::None);
        CHECK(data == "bind w shipped");
    }
    write_raw(theirs, bytes("bind e mine"));
    options.other_configs = {{"part_one", theirs}, {"elsewhere", p.tmp.path() / "user" / "none.cfg"}};
    ScriptFiles files(options, p.game.get());
    std::string data;
    CHECK(files.read("Part_One/cfg/config.cfg", data) == Error::None);
    CHECK(data == "bind e mine");
    CHECK(files.read("Part_One/cfg/autoexec.cfg", data) == Error::NotFound); // Its settings only.
    // Written, it is this set's copy; theirs stays.
    CHECK(files.write("Part_One/cfg/config.cfg", "new") == Error::None);
    CHECK(on_disk(theirs) == "bind e mine");

    // The folder a set plays: the last mod without a manifest.
    vfs::ModInfo legacy, addon;
    legacy.id = "part_one";
    legacy.dir = p.root / "Part_One";
    addon.id = "some.fixes";
    addon.dir = p.root / "fixes_folder";
    addon.kind = vfs::ModKind::OpenBL;
    CHECK(vfs::played_folder_of({"part_one", "some.fixes"}, {legacy, addon}) == "part_one");
    CHECK(vfs::played_folder_of({"some.fixes"}, {legacy, addon}) == "fixes_folder");
    CHECK(vfs::played_folder_of({"Unknown_Mod", "some.fixes"}, {legacy, addon}) == "unknown_mod");
    CHECK(vfs::played_folder_of({}, {legacy, addon}).empty());
}

TEST_CASE("Python host: scripts use files as the mods do") {
    Played p;
    std::string out;
    script::PythonHost host(script::read_from(*p.game), [&](std::string_view text) { out += text; }, "The_Mod",
                            std::make_unique<ScriptFiles>(p.options(), p.game.get()));
    REQUIRE(host.exec("import nt, imp"));
    CHECK(host.eval("nt.getcwd()") == "C:\\Game");
    // fileutil's and consoleutil's ways.
    CHECK(host.exec("f = open(nt.getcwd() + '\\\\The_Mod\\\\vdata\\\\pc.txt', 'r')"));
    CHECK(host.eval("f.readline()") == "one\n");
    CHECK(host.eval("f.readlines()") == "['two\\n']");
    CHECK(host.eval("repr(f.readline())") == "''");
    CHECK(host.exec("f.close()"));
    CHECK_FALSE(host.test("f.read()").has_value());
    CHECK(host.exec("f = open('The_Mod/cfg/console.cfg', 'w')\nf.write('blood 5\\n')\nprint >>f, 'a', 1\nf.close()\n"));
    CHECK(on_disk(p.set / "files" / "the_mod" / "cfg" / "console.cfg") == "blood 5\r\na 1\r\n");
    CHECK(p.read("cfg/console.cfg") == "blood 5\r\na 1\r\n");
    CHECK(host.exec("f = open('The_Mod/cfg/console.cfg', 'a')\nf.writelines(['x\\n', 'y'])\ndel f\n"));
    CHECK(host.eval("open('The_Mod/cfg/console.cfg').read()") == "blood 5\na 1\nx\ny");
    CHECK(host.exec("f = open('The_Mod/cfg/console.cfg', 'rb+')\nf.seek(6)\nf.write('9')\nf.close()\n"));
    CHECK(host.eval("open('The_Mod/cfg/console.cfg', 'rb').read(9)") == "blood 9\r\n");
    // zvtool's way with a file: read, sought, told.
    CHECK(host.exec("f = open('The_Mod/cfg/console.cfg', 'rb')\nf.seek(-1, 2)"));
    CHECK(host.eval("f.tell(), f.read(5), f.closed, f.mode") == "(17, 'y', 0, 'rb')");

    CHECK(host.eval("nt.stat('The_Mod')[0] & 0170000 == 0040000") == "1");
    CHECK(host.eval("nt.stat('The_Mod/vdata/pc.txt')[0] & 0170000 == 0100000") == "1");
    CHECK(host.eval("nt.stat('The_Mod/vdata/pc.txt')[6]") == "10");
    CHECK(host.eval("nt.access('The_Mod/vdata/pc.txt', nt.W_OK), nt.access('The_Mod/no', nt.F_OK)") == "(1, 0)");
    CHECK(host.eval("nt.listdir('The_Mod/vdata')") == "['pc.txt']");
    CHECK(host.exec("nt.mkdir('The_Mod/PlayerCharacterData')\nnt.unlink('The_Mod/cfg/console.cfg')"));
    CHECK_FALSE(p.game->exists("cfg/console.cfg"));

    // Prelude II's import of a character.
    CHECK(host.exec("f = open('The_Mod/PlayerCharacterData/Ann.txt', 'w')\nf.write('import __main__\\n"
                    "__main__.imported = 7')\nf.close()\nf = open('The_Mod/PlayerCharacterData/Ann.txt')\n"
                    "imp.load_source('Character Data', '', f)\n"));
    CHECK(host.eval("imported") == "7");
    CHECK(host.exec("execfile('The_Mod/PlayerCharacterData/Ann.txt', {})"));

    // Refused as Python refuses.
    const auto raised = [&](const std::string& statement) {
        REQUIRE(host.exec("import sys\ntry:\n    " + statement +
                          "\n    e = 'nothing'\nexcept (IOError, OSError, ImportError):\n"
                          "    e = sys.exc_info()[0].__name__ + ' ' + str(sys.exc_info()[1])\n"));
        return host.eval("e").value_or("");
    };
    CHECK(raised("open('The_Mod/none.txt')") == "IOError [Errno 2] No such file or directory: 'The_Mod/none.txt'");
    CHECK(raised("open('..\\\\..\\\\secret.txt')").starts_with("IOError [Errno 13]"));
    CHECK(raised("open('C:\\\\Windows\\\\win.ini')").starts_with("IOError [Errno 13]"));
    CHECK(raised("nt.unlink('The_Mod/vdata/pc.txt')").starts_with("OSError [Errno 13]"));
    CHECK(raised("nt.system('dir')").starts_with("OSError"));
    CHECK(raised("nt.chdir('..')").starts_with("OSError"));
    CHECK(raised("imp.find_module('x', ['C:/'])").starts_with("ImportError"));
    // The built-in modules' first functions do not come back.
    CHECK(host.exec("reload(imp)\ndel sys.modules['imp']\nimport imp\nimport __builtin__\nreload(__builtin__)"));
    CHECK(raised("imp.find_module('x', ['C:/'])").starts_with("ImportError"));
    CHECK(raised("open('C:\\\\Windows\\\\win.ini')").starts_with("IOError [Errno 13]"));
    CHECK(raised("__builtin__.open('C:\\\\Windows\\\\win.ini')").starts_with("IOError [Errno 13]"));
}

TEST_CASE("Script files: a full path names a file of the game's") {
    using vfs::ScriptFiles;
    // As Clan Quest Mod Upgraded's achievements give their page to a sign.
    CHECK(ScriptFiles::game_name("C:\\Game\\CQU\\vdata\\signs\\ach17.25.txt") == "vdata/signs/ach17.25.txt");
    CHECK(ScriptFiles::game_name("c:/game/cqu/vdata/signs/a.txt") == "vdata/signs/a.txt");
    CHECK(ScriptFiles::game_name("vdata/signs/a.txt") == "vdata/signs/a.txt");
    CHECK(ScriptFiles::game_name("C:\\Game") == "C:\\Game");
    CHECK(ScriptFiles::game_name("C:\\Games\\a.txt") == "C:\\Games\\a.txt");
}
