#include "character_rules.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/script/python_host.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <iostream>
#include <map>
#include <set>

using namespace openbl;
using script::PythonHost;

namespace {

// A game file system of a few files, for the host to import from.
struct Files {
    std::map<std::string, std::string, std::less<>> files;
    script::FileReader reader() {
        return [this](std::string_view path) -> std::optional<std::string> {
            const auto it = files.find(path);
            return it == files.end() ? std::nullopt : std::optional<std::string>(it->second);
        };
    }
};

formats::BspFile map_from(std::string_view entities) {
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(entities);
    return bsp;
}

} // namespace

TEST_CASE("Python host: sys.moddir is the folder played, before the scripts load") {
    Files files;
    files.files["python/vamputil.py"] = "import sys\nfrom sys import moddir\nwhere = moddir + '/cfg'\n";
    PythonHost host(files.reader(), [](std::string_view) {}, "Some_Mod");
    CHECK(host.eval("where") == "Some_Mod/cfg");
}

TEST_CASE("Python host: the interpreter is Python 2.1") {
    Files files;
    std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
    REQUIRE(host.exec("import sys"));
    CHECK(host.eval("sys.version[:5]") == "2.1.3");
    CHECK(host.eval("sys.moddir") == "Vampire");
    // Integer division, and ints of 32 bits as in the 32-bit original.
    CHECK(host.eval("7/2") == "3");
    CHECK(host.eval("-7/2") == "-4");
#ifdef _WIN32
    CHECK(host.eval("sys.maxint") == "2147483647");
#endif
    // Print statements reach the output.
    CHECK(host.exec("print 'hello', 1"));
    CHECK(out == "hello 1\n");

    // Built-in modules the scripts use.
    CHECK(host.eval("__import__('math').floor(2.5)") == "2.0");
    CHECK(host.eval("__import__('strop').upper('abc')") == "ABC");
    CHECK(host.eval("__import__('time').time() > 0") == "1");

    // Errors are reported, not fatal: a traceback, exit.
    out.clear();
    CHECK_FALSE(host.exec("undefined_name"));
    CHECK(out.find("NameError") != std::string::npos);
    CHECK_FALSE(host.exec("raise SystemExit"));
    CHECK(host.stats().errors == 2);
    // The built-ins do not open files either.
    CHECK(host.exec("try: open('openbl_test_file.txt', 'w')\nexcept IOError: refused = 1\n"));
    CHECK(host.eval("refused") == "1");
    CHECK_FALSE(host.exec("execfile('openbl_test_file.txt')"));
    CHECK_FALSE(std::filesystem::exists("openbl_test_file.txt"));
    // Nothing reaches the disk or the operating system: nt is there for the
    // Unofficial Patch's scripts to import, and refuses.
    CHECK_FALSE(host.exec("import os"));
    CHECK(host.exec("import nt"));
    CHECK_FALSE(host.exec("nt.listdir('.')"));
}

TEST_CASE("Python host: runaway recursion raises instead of overflowing the stack") {
    Files files;
    std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
    // Plain calls, methods, __getattr__, calls from C, and __repr__ (the
    // deepest C frames per level), each twice: the stack must survive both.
    const char* runaways[] = {
        "def f(n): return f(n + 1)\nf(0)",
        "class A:\n    def f(self, n): return self.f(n + 1)\nA().f(0)",
        "class B:\n    def __getattr__(self, name): return getattr(self, name + 'x')\nB().y",
        "def g(n): return apply(g, (n + 1,))\ng(0)",
        "class C:\n    def __repr__(self): return repr(C())\nrepr(C())",
    };
    for (const char* code : runaways) {
        for (int round = 0; round < 2; ++round) {
            out.clear();
            CHECK_FALSE(host.exec(code));
            INFO(out.substr(out.size() > 300 ? out.size() - 300 : 0));
            CHECK((out.find("RuntimeError: maximum recursion depth") != std::string::npos ||
                   out.find("MemoryError: ") != std::string::npos));
        }
    }
    CHECK(host.eval("1 + 1") == "2");
}

TEST_CASE("Python host: one at a time, and a fresh one after") {
    Files files;
    {
        std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
        CHECK_THROWS_AS(PythonHost(files.reader()), std::logic_error);
        CHECK(host.exec("x = 1"));
    }
    std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
    CHECK_FALSE(host.eval("x"));
    CHECK(host.eval("1 + 1") == "2");
}

TEST_CASE("Python host: modules from the game's files, level scripts, G") {
    Files files;
    files.files["python/vamputil.py"] = "import __main__\n"
                                        "Find = __main__.FindEntityByName\n"
                                        "def Twice(x):\n"
                                        "    return x * 2\n";
    files.files["python/lib/helper.py"] = "VALUE = 5\n";
    // Shipped with Windows line ends.
    files.files["python/mylevel/mylevel.py"] = "from __main__ import *\r\n"
                                               "import helper\r\n"
                                               "started = G.Counter\r\n"
                                               "def Bump():\r\n"
                                               "    G.Counter = G.Counter + helper.VALUE\r\n";
    std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
    // vamputil is imported into __main__ at start, as the original does.
    CHECK(host.eval("Twice(4)") == "8");
    CHECK(host.eval("Find('nobody')") == "None");

    REQUIRE(host.load_level("mylevel"));
    CHECK(host.eval("started") == "0");
    CHECK(host.exec("Bump()"));
    CHECK(host.eval("G.Counter") == "5");
    CHECK(host.eval("G.NeverSet") == "0");
    CHECK(host.exec("G.morgue['Bob'] = 1"));
    CHECK(host.eval("G.morgue.has_key('Bob')") == "1");
    CHECK_FALSE(host.exec("G.morgue = {}"));
    // As a mapping (temple.py, tutorial.py): G["name"] is G.name; keys, len.
    CHECK(host.exec("G['Idol_final'] = 1"));
    CHECK(host.eval("G.Idol_final") == "1");
    CHECK(host.eval("G['Counter']") == "5");
    CHECK(host.eval("G['NeverSet']") == "0");
    CHECK(host.eval("G[3]") == "0");
    CHECK(host.eval("len(G)") == "2");
    CHECK(host.exec("ks = G.keys()\nks.sort()"));
    CHECK(host.eval("ks") == "['Counter', 'Idol_final']");
    CHECK(host.exec("saved = {}\nfor k in G.keys():\n    saved[k] = G[k]\n"));
    CHECK(host.eval("saved['Counter']") == "5");
    CHECK_FALSE(host.exec("G.keys = 1"));
    CHECK(host.eval("G.InitMode") == "0");
    CHECK(host.exec("G.InitMode = 2"));
    CHECK(host.eval("G.InitMode") == "2");
    CHECK(host.eval("len(G)") == "2"); // Not a variable.
    // ClearAll forgets the variables, not the morgue.
    CHECK(host.exec("G.ClearAll()"));
    CHECK(host.eval("len(G)") == "0");
    CHECK(host.eval("G.morgue.has_key('Bob')") == "1");
    CHECK(host.exec("G.Counter = 5"));
    CHECK(host.stats().imports == 3);

    // Modules stay loaded, with their state, from map to map.
    CHECK(host.exec("import helper\nhelper.VALUE = 7"));
    host.bind(nullptr);
    CHECK(host.load_level("mylevel"));
    CHECK(host.eval("helper.VALUE") == "7");
    CHECK(host.stats().imports == 3);

    // Compiled modules (.pyc) load too.
    const auto pyc = host.eval("__import__('imp').get_magic() + '\\0\\0\\0\\0' + "
                               "__import__('marshal').dumps(compile('X = 42\\n', 'compiled.py', 'exec'))");
    REQUIRE(pyc);
    files.files["python/compiled.pyc"] = *pyc;
    CHECK(host.exec("import compiled"));
    CHECK(host.eval("compiled.X") == "42");

    CHECK_FALSE(host.exec("import missing"));
    CHECK(out.find("No module named missing") != std::string::npos);
    CHECK_FALSE(host.load_level("bad name"));
}

// The Unofficial Patch's vamputil.py imports nt and its zvtool package,
// whose modules import each other by their bare names.
TEST_CASE("Python host: packages, their modules' imports of each other, and nt") {
    Files files;
    files.files["python/vamputil.py"] = "import nt\n"
                                        "import fileutil\n"
                                        "from tools.tool import *\n";
    files.files["python/fileutil.py"] = "import nt\n"
                                        "def getcwd():\n"
                                        "    try: return nt.getcwd()\n"
                                        "    except nt.error: return 'refused'\n";
    files.files["python/tools/__init__.py"] = "# a package\n";
    files.files["python/tools/tool.py"] = "from tool_util import *\n"
                                          "import tool_globals\n"
                                          "def Total():\n"
                                          "    return BASE + tool_globals.N\n";
    files.files["python/tools/tool_util.py"] = "BASE = 10\n";
    files.files["python/tools/tool_globals.py"] = "N = 5\n";
    std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
    CHECK(out.find("Python error") == std::string::npos);
    CHECK(host.eval("Total()") == "15");
    CHECK(host.exec("import tools.tool\nimport sys"));
    CHECK(host.eval("tools.tool.tool_globals.N") == "5");
    CHECK(host.eval("sys.modules.has_key('tools.tool_util')") == "1");
    CHECK(host.eval("tools.__path__") == "['python/tools']");
    CHECK(host.eval("sys.modules.has_key('tool_util')") == "0");
    CHECK(host.exec("from tools import tool_util"));
    CHECK(host.eval("tool_util.BASE") == "10");
    CHECK(host.stats().imports == 6);

    CHECK(host.eval("fileutil.getcwd()") == "refused");
    CHECK(host.eval("nt.W_OK") == "2");
    CHECK(host.eval("nt.error is __import__('exceptions').OSError") == "1");
    CHECK_FALSE(host.exec("nt.listdir('.')"));
    CHECK(out.find("no access to the file system") != std::string::npos);
}

// The patch's vamputil.py runs console commands and reads and sets console
// variables through the engine's ccmd and cvar.
TEST_CASE("Python host: the console's ccmd and cvar") {
    Files files;
    std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
    CHECK(host.exec("c = __main__.ccmd\nc.Lost = ''\nccmd.vstats = 'get divine_vision 1'\nccmd.detaildist = 1200"));
    CHECK(host.take_console_commands() == std::vector<std::string>{"Lost", "vstats get divine_vision 1", "detaildist 1200"});
    CHECK(host.take_console_commands().empty());
    // Read, a name runs too, with no arguments (sp_genesisdevice_1's
    // trigger: ccmd.createplayer); OpenBL gives None back.
    CHECK(host.exec("ccmd.createplayer"));
    CHECK(host.eval("ccmd.questlog is None") == "1");
    CHECK(host.take_console_commands() == std::vector<std::string>{"createplayer", "questlog"});

    host.set_cvar("name", "Smiling Jack");
    CHECK(host.eval("__main__.cvar.name") == "Smiling Jack");
    CHECK(host.exec("cvar.sv_runscale = 1.5"));
    CHECK(host.cvar("sv_runscale") == "1.5");
    CHECK(host.take_console_commands() == std::vector<std::string>{"sv_runscale \"1.5\""}); // And the console's.
    // Numbers are numbers (Prelude II's "cvar.developer == 1").
    host.set_cvar("developer", "1");
    CHECK(host.eval("cvar.Developer == 1, cvar.sv_runscale + 1, repr(cvar.name)") == "(1, 2.5, \"'Smiling Jack'\")");
    host.set_cvar("name", "3rd");
    CHECK(host.eval("repr(cvar.name)") == "'3rd'");
    CHECK_FALSE(host.exec("cvar.sv_nosuch"));
    CHECK(out.find("AttributeError") != std::string::npos);
    CHECK_FALSE(host.cvar("sv_nosuch"));
}

TEST_CASE("Python host: scripts find entities, call their inputs and read their fields") {
    Files files;
    files.files["python/vamputil.py"] = "import __main__\nFind = __main__.FindEntityByName\n";
    files.files["python/testmap/testmap.py"] = "from __main__ import *\n"
                                               "def Relayed():\n"
                                               "    G.Relayed = G.Relayed + 1\n"
                                               "def ShowCrate():\n"
                                               "    crate = Find('crate')\n"
                                               "    crate.ScriptUnhide()\n"
                                               "    crate.skin = 2\n";
    std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" "levelscript" "testmap" }
{ "classname" "logic_relay" "targetname" "relay" "OnTrigger" ",,,0,-1,Relayed()," }
{ "classname" "prop_dynamic" "targetname" "crate" "StartHidden" "1" "model" "models/box.mdl" "skin" "0"
  "health" "25" "origin" "1 2 3" "angles" "0 90 0" }
{ "classname" "info_target" "targetname" "spot" }
{ "classname" "info_target" "targetname" "spot" }
{ "classname" "trigger_changelevel" "targetname" "trig" "map" "other_map" "landmark" "door" "spawnflags" "2"
  "StartHidden" "1" }
{ "classname" "info_landmark" "targetname" "land" "origin" "0 0 0" }
)");
    sim::World world(bsp, &host);
    host.bind(&world);
    REQUIRE(host.load_level(world.entity(0)->value("levelscript")));
    world.start();

    const sim::Entity& crate = *world.entity(2);
    CHECK(host.exec("ShowCrate()"));
    CHECK_FALSE(crate.hidden());
    CHECK(crate.skin() == 2);
    CHECK(host.eval("Find('crate').skin") == "2");
    CHECK(host.eval("Find('crate').health") == "25");
    CHECK(host.eval("Find('crate').classname") == "prop_dynamic");
    CHECK(host.eval("Find('crate').GetModelName()") == "models/box.mdl");
    CHECK(host.eval("Find('crate').GetOrigin()") == "(1.0, 2.0, 3.0)");
    CHECK(host.eval("Find('crate').GetAngles()") == "(0.0, 90.0, 0.0)");
    CHECK(host.eval("Find('CRATE') is Find('crate')") == "1");
    CHECK_FALSE(host.eval("Find('crate').nothing"));
    CHECK(host.exec("Find('crate').health = 10"));
    CHECK(crate.value("health") == "10");

    CHECK(host.eval("len(FindEntitiesByName('spot'))") == "2");
    CHECK(host.eval("len(FindEntitiesByClass('info_target'))") == "2");
    out.clear();
    CHECK(host.eval("FindEntityByName('spot') is not None") == "1");
    CHECK(out == "multiple entities named 'spot'\n");

    // Inputs run at once; the outputs they fire, and their statements, in order.
    CHECK(host.exec("Find('relay').Trigger()"));
    CHECK(host.eval("G.Relayed") == "0");
    world.advance(0.0);
    CHECK(host.eval("G.Relayed") == "1");
    CHECK(host.exec("Find('crate').Explode('now')"));
    CHECK(host.stats().unhandled_inputs.at("prop_dynamic.Explode") == 1);

    // What scripts put on the Character class, every entity answers to (the
    // Unofficial Patch's vamputil adds Character.Near).
    CHECK(host.exec("from __main__ import Character\n"
                    "def _Near(self, loc, r=200):\n"
                    "    o = self.GetOrigin()\n"
                    "    return r * r > (o[0] - loc[0]) ** 2 + (o[1] - loc[1]) ** 2 + (o[2] - loc[2]) ** 2\n"
                    "Character.Near = _Near\n"
                    "Character.kind = 'kindred'"));
    CHECK(host.eval("Find('crate').Near((1, 2, 100))") == "1");
    CHECK(host.eval("Find('crate').Near((1, 2, 300))") == "0");
    CHECK(host.eval("Find('crate').kind") == "kindred");

    CHECK(host.exec("ScheduleTask(1.5, 'G.Later = 1')"));
    world.advance(1.0);
    CHECK(host.eval("G.Later") == "0");
    world.advance(1.0);
    CHECK(host.eval("G.Later") == "1");

    // A killed entity (inputs match without case): no longer found, and
    // objects kept for it say so.
    CHECK(host.exec("kept = Find('relay')\nkept.kill()"));
    CHECK(host.eval("Find('relay')") == "None");
    out.clear();
    CHECK_FALSE(host.eval("kept.GetName()"));
    CHECK(out.find("game entity has been deleted") != std::string::npos);

    CHECK(host.exec("e = CreateEntityNoSpawn('info_target', (4, 5, 6), (0, 90, 0))\n"
                    "CallEntitySpawn(e)\n"
                    "e.SetName('made')"));
    CHECK(host.eval("Find('made').GetOrigin()") == "(4.0, 5.0, 6.0)");

    // ChangeMap: the named trigger_changelevel, after the delay, to its map,
    // arriving at the landmark the script names. Hidden, it still goes (the
    // player calls its ChangeLevelNow; sp_theatre's tutorial_change is), where
    // the input refuses.
    CHECK(host.exec("Find('trig').ChangeLevel('land')"));
    world.advance(0.0);
    CHECK_FALSE(world.take_level_change());
    // Without the trigger or the landmark in the map the original says so
    // and does nothing (0x1023c889): the screen does not fade, the map stays.
    out.clear();
    CHECK(host.exec("ChangeMap(0.5, 'land', 'no_such')"));
    CHECK(out.find("could not find teleport point: no_such!") != std::string::npos);
    CHECK(host.exec("ChangeMap(0.5, 'nowhere', 'trig')"));
    CHECK(out.find("could not find teleport point: nowhere!") != std::string::npos);
    world.advance(1.0);
    CHECK_FALSE(world.take_level_change());
    CHECK(world.screen_fade() == 0.0f);
    CHECK(host.exec("ChangeMap(2.5, 'land', 'trig')"));
    world.advance(2.0);
    CHECK_FALSE(world.take_level_change());
    world.advance(1.0);
    const auto change = world.take_level_change();
    REQUIRE(change);
    CHECK(change->map == "other_map");
    CHECK(change->landmark == "land");

    CHECK(host.eval("FindPlayer()") == "None");
    world.spawn_player();
    CHECK(host.eval("FindPlayer() is FindPlayer()") == "1");

    // Entities kept from another world are gone with it.
    CHECK(host.exec("old = Find('crate')"));
    host.bind(nullptr);
    CHECK_FALSE(host.eval("old.GetName()"));
    CHECK(host.eval("Find('crate')") == "None");
}

// SetModel, SetOrigin, SetAngles (vampire.dll 0x101977a0, 0x101975e0,
// 0x101976b0): a model, if it loads, and the reported change; where it is
// and how it is turned in the world, under its parent's motion.
TEST_CASE("Python host: scripts remodel, move and turn entities") {
    Files files;
    files.files["python/vamputil.py"] = "import __main__\nFind = __main__.FindEntityByName\n";
    std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "prop_dynamic" "targetname" "bomb_prop" "model" "models/box.mdl" "origin" "1 2 3" "angles" "0 90 0" }
{ "classname" "npc_VPedestrian" "targetname" "sire" "model" "models/a.mdl" "origin" "10 0 0" "angles" "0 0 0" }
{ "classname" "env_shake" "targetname" "quake" "amplitude" "1" "frequency" "50" }
)");
    sim::World world(bsp, &host);
    host.bind(&world);
    world.start();
    const sim::Entity& bomb = *world.entity(1);

    // despawnBomb's: the prop where the bomb was, turned as it was.
    CHECK(host.exec("b = Find('bomb_prop')\nb.SetOrigin((100, 200, 300))\nb.SetAngles((0, 45, 30))"));
    CHECK(host.eval("'%.1f %.1f %.1f' % Find('bomb_prop').GetOrigin()") == "100.0 200.0 300.0");
    CHECK(host.eval("'%.1f %.1f %.1f' % Find('bomb_prop').GetAngles()") == "0.0 45.0 30.0");
    CHECK(bomb.position()[0] == doctest::Approx(100.0f));
    CHECK(bomb.position()[2] == doctest::Approx(300.0f));
    // Turning it leaves it where it is; moving it keeps its turn.
    CHECK(host.exec("b.SetAngles((10, 0, 0))\nb.SetOrigin((5, 5, 5))"));
    CHECK(host.eval("'%.1f %.1f %.1f' % Find('bomb_prop').GetOrigin()") == "5.0 5.0 5.0");
    CHECK(host.eval("'%.1f %.1f %.1f' % Find('bomb_prop').GetAngles()") == "10.0 0.0 0.0");

    // GetCenter: the middle of an NPC's hull (72 high), not its feet.
    CHECK(host.eval("'%.1f %.1f %.1f' % Find('sire').GetOrigin()") == "10.0 0.0 0.0");
    CHECK(host.eval("'%.1f %.1f %.1f' % Find('sire').GetCenter()") == "10.0 0.0 36.0");

    // An input beside a keyvalue spelled as it is but for its capital
    // (env_shake's amplitude and Amplitude; 0x10195940).
    CHECK(host.eval("Find('quake').amplitude") == "1");
    CHECK(host.exec("Find('quake').Amplitude(4)"));

    // The player's are the view's, the yaw from -180 to 180 (0x1011f427).
    sim::Player& player = world.spawn_player();
    player.follow(world, player.feet(), 90.0f);
    CHECK(host.eval("'%.1f %.1f %.1f' % FindPlayer().GetAngles()") == "0.0 90.0 0.0");
    player.follow(world, player.feet(), 270.0f);
    CHECK(host.eval("'%.1f %.1f %.1f' % FindPlayer().GetAngles()") == "0.0 -90.0 0.0");

    // SetModel: the model (no files here to look in), reported once.
    CHECK(host.exec("Find('sire').SetModel('models/b.mdl')"));
    CHECK(world.entity(2)->value("model") == "models/b.mdl");
    CHECK(host.eval("Find('sire').GetModelName()") == "models/b.mdl");
    CHECK(world.take_model_changes() == std::vector<sim::EntityId>{2});
    CHECK(world.take_model_changes().empty());

    // Bad arguments raise, as the original's "bad args to SetOrigin()".
    CHECK_FALSE(host.exec("Find('sire').SetOrigin(5)"));
    CHECK_FALSE(host.exec("Find('sire').SetModel()"));
}

// StartBarter(stage, restrict_flags, vendor_state) (vampire.dll 0x101993c0
// into SyncVendorInventory, 0x10323cc0): Larry's dialogue passes
// G.Larry_Special third, the vendor state that sells his MAC-10.
TEST_CASE("Python host: a hud_timer's time left is read and its length set, as the Society's escape does") {
    Files files;
    files.files["python/vamputil.py"] = "import __main__\nFind = __main__.FindEntityByName\n";
    files.files["python/testmap/testmap.py"] = "from __main__ import *\n"
                                               "def storeTimer():\n"
                                               "    timer = Find('get_out')\n"
                                               "    G.Society_Countdown = timer.remaining_time\n"
                                               "def setupEscapeTimer():\n"
                                               "    timer = Find('escape_timer')\n"
                                               "    timer.count_time = G.Society_Countdown\n"
                                               "    timer.RestartTimer()\n"
                                               "    timer.StartTimer()\n"
                                               "    timer.Show()\n";
    std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" "levelscript" "testmap" }
{ "classname" "hud_timer" "targetname" "get_out" "count_time" "60" "count_type" "-1" }
{ "classname" "hud_timer" "targetname" "escape_timer" "count_time" "30" "count_type" "-1" }
)");
    sim::World world(bsp, &host);
    host.bind(&world);
    REQUIRE(host.load_level(world.entity(0)->value("levelscript")));
    world.start();
    CHECK(host.eval("Find('get_out').remaining_time") == "0.0");
    CHECK(host.eval("Find('get_out').count_time") == "60.0");
    world.queue_input("get_out", "RestartTimer", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.queue_input("get_out", "StartTimer", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.advance(15.0);
    REQUIRE(host.exec("storeTimer()"));
    CHECK(host.eval("44.9 < G.Society_Countdown < 45.1") == "1");
    REQUIRE(host.exec("setupEscapeTimer()"));
    world.advance(5.0);
    const auto shown = [&] {
        for (const sim::HudTimerReading& r : sim::hud_timers(world)) {
            if (r.shown) {
                return r.seconds;
            }
        }
        return 0.0f;
    };
    CHECK(shown() == doctest::Approx(40.0f).epsilon(0.01));
    CHECK(out.empty());
}

TEST_CASE("Python host: StartBarter's arguments are the stage, the restrict flags and the vendor state") {
    Files files;
    files.files["python/vamputil.py"] = "import __main__\nFind = __main__.FindEntityByName\n";
    std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
    const auto bsp = map_from(R"(
{ "classname" "worldspawn" }
{ "classname" "npc_VHuman" "targetname" "Larry" "origin" "10 0 0" }
)");
    sim::World world(bsp, &host);
    host.bind(&world);
    world.start();
    CHECK(host.exec("Find('Larry').StartBarter(30, 0, 1)"));
    auto b = world.take_barter_request();
    REQUIRE(b);
    CHECK(b->stage == 30);
    CHECK(b->restrict_flags == 0);
    CHECK(b->vendor_state == 1);
    // Trip's: StartBarter(G.Story_State, G.Trip_Drugs).
    CHECK(host.exec("Find('Larry').StartBarter(5, 1)"));
    b = world.take_barter_request();
    REQUIRE(b);
    CHECK(b->restrict_flags == 1);
    CHECK(b->vendor_state == 0);
    host.bind(nullptr);
}

// logic_pythoncheck: Test evaluates its python_script (escaped quotes kept
// by the entity lump's parser) and fires OnTrue or OnFalse; one that raises
// fires neither.
TEST_CASE("Python host: logic_pythoncheck tests the scripts' state") {
    Files files;
    std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
    const auto bsp = map_from(R"MAP(
{ "classname" "worldspawn" }
{ "classname" "logic_pythoncheck" "targetname" "kiki_rescue" "python_script" "G.Kiki_Rescued == 1"
  "OnTrue" ",,,0,-1,G.Said = 'true'," "OnFalse" ",,,0,-1,G.Said = 'false'," }
{ "classname" "logic_pythoncheck" "targetname" "quoted" "python_script" "G.Name == \"Kiki\""
  "OnTrue" ",,,0,-1,G.Quoted = 1," }
{ "classname" "logic_pythoncheck" "targetname" "broken" "python_script" "NoSuchFunction()"
  "OnTrue" ",,,0,-1,G.Broken = 1," "OnFalse" ",,,0,-1,G.Broken = 2," }
)MAP");
    sim::World world(bsp, &host);
    host.bind(&world);
    world.start();
    world.queue_input("kiki_rescue", "Test", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    CHECK(host.eval("G.Said") == "false");
    CHECK(host.exec("G.Kiki_Rescued = 1\nG.Name = 'Kiki'"));
    world.queue_input("kiki_rescue", "Test", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.queue_input("quoted", "Test", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.queue_input("broken", "Test", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    CHECK(host.eval("G.Said") == "true");
    CHECK(host.eval("G.Quoted") == "1");
    CHECK(host.eval("G.Broken") == "0");
    CHECK(out.find("NameError") != std::string::npos);
    host.bind(nullptr);
}

TEST_CASE("Python host: the player's character") {
    Files files;
    files.files["python/vamputil.py"] = "import __main__\n"
                                        "def IsClan(char, ClanName):\n"
                                        "    return char.clan == 4 and ClanName == 'Malkavian'\n";
    std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
    const sim::Rules rules = test::character_rules();
    sim::World world(map_from(R"({ "classname" "worldspawn" })"), &host);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Malkavian", 0));
    host.bind(&world);
    world.start();
    world.spawn_player();
    REQUIRE(host.exec("pc = FindPlayer()"));

    // Fields by the original's keyvalue names.
    CHECK(host.eval("IsClan(pc, 'Malkavian')") == "1");
    CHECK(host.eval("pc.humanity") == "7");
    CHECK(host.eval("pc.base_auspex") == "1");
    CHECK(host.eval("pc.base_obfuscate") == "-1");
    CHECK(host.exec("pc.stealth = 3"));
    CHECK(host.eval("pc.stealth") == "3");
    CHECK(host.eval("pc.IsMale()") == "0");

    // Inventory, money, quests, masquerade.
    CHECK(host.eval("pc.HasItem('item_w_fists')") == "1");
    CHECK(host.eval("pc.HasItem('item_k_key')") == "0");
    world.take_infobars();
    CHECK(host.exec("pc.GiveItem('item_k_key')"));
    CHECK(host.eval("pc.HasItem('item_k_key')") == "1");
    // As the original's GiveNamedItem, through the world pickup: Item_Gained
    // for an item new to the player, nothing for a second.
    {
        const auto said = world.take_infobars();
        REQUIRE(said.size() == 1);
        CHECK(said[0].type == "Item_Gained");
    }
    CHECK(host.exec("pc.GiveItem('item_k_key')"));
    CHECK(world.take_infobars().empty());
    CHECK(host.exec("pc.RemoveItem('item_k_key')"));
    CHECK(host.exec("pc.RemoveItem('item_k_key')"));
    CHECK(host.eval("pc.HasItem('item_k_key')") == "0");
    // A container holds items as a character does (CItemContainer is a
    // CBaseCombatCharacter): the temple's pedestals are asked for the idol.
    world.create({{"classname", "item_container_one_item_filtered"}, {"targetname", "pedestal"}, {"equip0", "item_k_key"}});
    REQUIRE(host.exec("box = FindEntityByName('pedestal')"));
    CHECK(host.eval("box.HasItem('item_k_key')") == "1");
    CHECK(host.eval("box.HasItem('item_w_fists')") == "0");
    CHECK(host.exec("box.RemoveItem('item_w_fists')"));
    CHECK(host.eval("box.HasItem('item_k_key')") == "1");
    CHECK(host.exec("box.RemoveItem('item_k_key')"));
    CHECK(host.eval("box.HasItem('item_k_key')") == "0");
    out.clear();
    CHECK_FALSE(host.exec("pc.GiveItem('item_k_nothing')"));
    CHECK(out.find("invalid item name") != std::string::npos);
    CHECK(host.exec("pc.GiveAmmo('item_w_thirtyeight', 12)"));
    CHECK(host.eval("pc.AmmoCount('item_w_thirtyeight')") == "12");

    CHECK(host.exec("pc.MoneyAdd(250)"));
    CHECK(host.eval("pc.CurrentMoney()") == "255");
    CHECK(host.eval("pc.GetQuestState('Knox')") == "0");
    CHECK(host.exec("pc.SetQuest('Knox', 2)"));
    CHECK(host.eval("pc.GetQuestState('Knox')") == "2");
    CHECK(host.eval("pc.CurrentMoney()") == "355");
    world.advance(0);
    CHECK(host.eval("G.KnoxDone") == "1"); // The quest state's event.
    out.clear();
    CHECK(host.exec("pc.SetQuest('Nobody', 1)")); // A warning: the script goes on.
    CHECK(out.find("Could not find quest: Nobody!") != std::string::npos);
    CHECK_FALSE(host.eval("pc.GetQuestState('Nobody')"));
    CHECK(host.exec("pc.ChangeMasqueradeLevel(2)"));
    CHECK(host.eval("pc.GetMasqueradeLevel()") == "2");
    CHECK(host.eval("pc.masquerade") == "2");
    CHECK(host.stats().unhandled_inputs.empty());
}

// Prelude II's church ended its visions at the first blow: "pc.health <= 25"
// was answered with the damage taken (the owner's report, 2026-12-31).
TEST_CASE("Python host integration: a character's health is what it has left, vhealth the damage taken") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    std::string out;
    PythonHost host(script::read_from(fs), [&](std::string_view text) { out += text; });
    const sim::Rules rules = sim::Rules::load(fs);
    sim::World world(map_from(R"({ "classname" "worldspawn" }
{ "classname" "npc_VHuman" "targetname" "ash" "origin" "0 64 0" "health" "7" "stattemplate" "Player_Malkavian" })"),
                     &host);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Malkavian", 0));
    host.bind(&world);
    world.start();
    sim::Character& c = *world.spawn_player().character();
    REQUIRE(c.max_health() == 100);
    CHECK(host.eval("FindPlayer().health") == "100");
    c.set("Health", 20);
    CHECK(host.eval("FindPlayer().health") == "80");
    CHECK(host.eval("FindPlayer().vhealth") == "20");
    // An NPC's too, whatever its "health" key says.
    CHECK(host.eval("Find('ash').health") == "100");
    // IsAlive: no longer once dead, the body still there (sp_giovanni_3
    // counts its zombies so).
    CHECK(host.eval("Find('ash').IsAlive()") == "1");
    CHECK(host.eval("FindPlayer().IsAlive()") == "1");
    REQUIRE(host.exec("Find('ash').TakeDamage(1000)"));
    CHECK(host.eval("Find('ash').IsAlive()") == "0");
    CHECK(host.eval("FindPlayer().IsAlive()") == "1");
}

TEST_CASE("Python host: followers (IsFollowerOf, SetFollowerBoss) and HasWeaponEquipped") {
    Files files;
    std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
    const sim::Rules rules = test::character_rules();
    sim::World world(map_from(R"({ "classname" "worldspawn" }
{ "classname" "npc_VHuman" "targetname" "girl" "origin" "64 0 0" "stattemplate" "Player_Malkavian" }
{ "classname" "npc_VHuman" "targetname" "ash" "origin" "0 64 0" "stattemplate" "Player_Malkavian" "follower_boss" "!player" }
{ "classname" "npc_VHuman" "targetname" "pimp" "origin" "0 -64 0" "stattemplate" "Player_Malkavian" })"),
                     &host);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Malkavian", 0));
    host.bind(&world);
    world.start();
    sim::Player& player = world.spawn_player();
    REQUIRE(host.exec("pc = FindPlayer()"));
    REQUIRE(host.exec("girl = FindEntityByName('girl')"));
    REQUIRE(host.exec("ash = FindEntityByName('ash')"));
    REQUIRE(host.exec("pimp = FindEntityByName('pimp')"));
    // A follower_boss key: the player, found as the map starts.
    CHECK(host.eval("ash.IsFollowerOf(pc)") == "1");

    CHECK(host.eval("girl.IsFollowerOf(pc)") == "0");

    CHECK(host.eval("pc.IsFollowerOf(ash)") == "0"); // The player follows no one.
    // SetFollowerBoss as a script calls it, the input by name; any case of
    // !player; another NPC by name; "" and "0" disband.
    REQUIRE(host.exec("girl.SetFollowerBoss('!Player')"));
    world.advance(0);
    CHECK(host.eval("girl.IsFollowerOf(pc)") == "1");
    REQUIRE(host.exec("girl.SetFollowerBoss('pimp')"));
    world.advance(0);
    CHECK(host.eval("girl.IsFollowerOf(pimp)") == "1");
    CHECK(host.eval("girl.IsFollowerOf(pc)") == "0");

    REQUIRE(host.exec("girl.SetFollowerBoss('')"));
    world.advance(0);
    CHECK(host.eval("girl.IsFollowerOf(pimp)") == "0");
    REQUIRE(host.exec("ash.SetFollowerBoss('0')"));
    world.advance(0);
    CHECK(host.eval("ash.IsFollowerOf(pc)") == "0");
    CHECK_FALSE(host.eval("ash.IsFollowerOf(3)")); // bad args to char1.IsFollowerOf(char2)
    // The item in hand, by classname, case and all: holstered is unarmed.
    CHECK(host.eval("pc.HasWeaponEquipped('item_w_unarmed')") == "1");
    CHECK(host.eval("pc.HasWeaponEquipped('item_w_fists')") == "0");
    player.set_active_weapon("item_w_fists");
    CHECK(host.eval("pc.HasWeaponEquipped('item_w_fists')") == "1");
    CHECK(host.eval("pc.HasWeaponEquipped('ITEM_W_FISTS')") == "0");
    // Brian's test (brian.dlg, line 175): anything but the fists or unarmed.
    CHECK(host.eval("not pc.HasWeaponEquipped('item_w_fists') and not pc.HasWeaponEquipped('item_w_unarmed')") == "0");
    player.set_active_weapon("item_w_glock_17c");
    CHECK(host.eval("not pc.HasWeaponEquipped('item_w_fists') and not pc.HasWeaponEquipped('item_w_unarmed')") == "1");
}

TEST_CASE("Python host: SetGesture hands the game a sequence to play over a character") {
    Files files;
    std::string out;
    PythonHost host(files.reader(), [&](std::string_view text) { out += text; });
    const sim::Rules rules = test::character_rules();
    sim::World world(map_from(R"({ "classname" "worldspawn" }
{ "classname" "npc_VHuman" "targetname" "girl" "origin" "64 0 0" "stattemplate" "Player_Malkavian" }
{ "classname" "prop_dynamic" "targetname" "urn" "origin" "0 64 0" })"),
                     &host);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Malkavian", 0));
    host.bind(&world);
    world.start();
    world.spawn_player();
    REQUIRE(host.exec("girl = FindEntityByName('girl')"));
    REQUIRE(host.exec("girl.SetGesture('howl')"));
    auto gestures = world.take_script_gestures();
    REQUIRE(gestures.size() == 1);
    CHECK(gestures[0].entity == world.find("girl").front());
    CHECK(gestures[0].sequence == "howl");
    CHECK(world.take_script_gestures().empty());
    // Only a combat character's; and the name is asked for.
    CHECK_FALSE(host.exec("FindEntityByName('urn').SetGesture('howl')"));
    CHECK_FALSE(host.exec("girl.SetGesture()"));
    CHECK(world.take_script_gestures().empty());
    // The game's own two uses never run (tourette.dlg, lines 901 and 911):
    // SetDisposition gives None, and `and` stops there.
    REQUIRE(host.exec("girl.SetDisposition('sad', 2) and girl.SetGesture('SM_Huddle')"));
    CHECK(world.take_script_gestures().empty());
}

TEST_CASE("Python host: the game's level scripts load, and every map's statements run") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    std::string out;
    PythonHost host(script::read_from(fs), [&](std::string_view text) { out += text; });
    CHECK(host.stats().errors == 0);
    CHECK(host.eval("IsClan.__name__") == "IsClan"); // From vamputil.
    // cPickle, which saves the scripts' state, with the game's copy_reg and string.
    CHECK(host.eval("__import__('cPickle').loads(__import__('cPickle').dumps({'a': [1, 2]}))['a'][1]") == "2");

    // One session through every map, as the game keeps one interpreter; the
    // player a new Malkavian on each.
    const sim::Rules rules = sim::Rules::load(fs);
    std::set<std::string> levels;
    std::size_t maps = 0, statements = 0, load_errors = 0;
    std::map<std::string, std::size_t> unhandled;
    for (const std::string& path : fs.list_files()) {
        if (!path.starts_with("maps/") || !path.ends_with(".bsp")) {
            continue;
        }
        const auto bsp = formats::parse_bsp(*fs.read(path));
        sim::World world(bsp, &host);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, "Player_Malkavian", 1));
        host.bind(&world);
        const std::string level(world.entity(0)->value("levelscript"));
        if (!level.empty()) {
            levels.insert(level);
            const auto before = host.stats().errors;
            if (!host.load_level(level)) {
                std::cout << path << ": level script " << level << " failed\n";
            }
            load_errors += host.stats().errors - before;
        }
        world.start();
        world.spawn_player();
        const auto before = host.stats().statements;
        for (int step = 0; step < 300; ++step) {
            world.advance(0.1);
        }
        statements += host.stats().statements - before;
        host.bind(nullptr);
        ++maps;
    }
    CHECK(maps == 101);
    CHECK(levels.size() == 22);
    CHECK(load_errors == 0);
    for (const auto& [name, n] : host.stats().unhandled_inputs) {
        unhandled[name] += n;
    }
    // What the statements raised, by exception line.
    std::map<std::string, std::size_t> raised;
    for (std::size_t at = out.find("Error: "); at != std::string::npos; at = out.find("Error: ", at + 1)) {
        const std::size_t start = out.rfind('\n', at) + 1;
        ++raised[out.substr(start, out.find('\n', at) - start)];
    }
    std::vector<std::pair<std::size_t, std::string>> top;
    for (const auto& [line, n] : raised) {
        top.emplace_back(n, line);
    }
    std::sort(top.rbegin(), top.rend());
    std::cout << "python: " << levels.size() << " level scripts, " << host.stats().imports << " modules; "
              << statements << " statements in the first 30 s of " << maps << " maps, " << host.stats().errors
              << " raised. Most common:\n";
    for (std::size_t i = 0; i < std::min<std::size_t>(top.size(), 12); ++i) {
        std::cout << "  " << top[i].first << "  " << top[i].second << "\n";
    }
    std::cout << "  inputs scripts called that nothing handled:";
    for (const auto& [name, n] : unhandled) {
        std::cout << " " << name << " " << n;
    }
    std::cout << "\n";
}
