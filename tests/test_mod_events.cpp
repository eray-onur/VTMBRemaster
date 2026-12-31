// The scripts of mods made for OpenBL, their events and what the save keeps
// for them (docs/MODS.md#events).

#include "openbl/formats/state_tree.hpp"
#include "openbl/game/mod_events.hpp"
#include "openbl/game/session.hpp"
#include "openbl/script/python_host.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <random>

using namespace openbl;
using namespace openbl::test;
using script::PythonHost;
using ModCall = PythonHost::ModCall;

namespace {

void write(const std::filesystem::path& file, const std::string& text) { write_raw(file, bytes(text)); }

script::FileReader reader(std::map<std::string, std::string, std::less<>> files = {}) {
    return [files = std::move(files)](std::string_view path) -> std::optional<std::string> {
        const auto it = files.find(path);
        return it == files.end() ? std::nullopt : std::optional<std::string>(it->second);
    };
}

// One that writes down everything it is told, entities by their names.
const char* const kTeller = R"PY(
data["log"] = []
data["loads"] = 0

def name(e):
    if e is None:
        return "-"
    if e == FindPlayer():
        return "me"
    return e.GetName()

def say(*words):
    data["log"].append(" ".join(map(str, words)))

def on_new_game(): say("new")
def on_character(): say("character")
def on_loaded(version):
    data["loads"] = data["loads"] + 1
    say("loaded", version)
def on_map(map, first): say("map", map, first, map_name() == map)
def on_map_left(map): say("left", map, map_name())
def on_settings(): say("settings", settings["n"])
def on_npc_made(npc): say("made", name(npc))
def on_hurt(victim, attacker, amount, kind): say("hurt", name(victim), name(attacker), int(amount), kind)
def on_npc_died(npc, killer, kind): say("died", name(npc), name(killer), kind)
def on_player_died(killer, kind): say("dead", name(killer), kind)
def on_fight_began(): say("fight")
def on_fight_ended(): say("peace")
def on_bite(victim): say("bite", name(victim))
def on_fed(victim, blood): say("fed", name(victim), blood)
def on_discipline(what, level, target): say("discipline", what, level, name(target))
def on_frenzy(begins): say("frenzy", begins)
def on_item_gained(item, count): say("gained", item, count)
def on_item_lost(item, count): say("lost", item, count)
def on_quest(quest, state): say("quest", quest, state)
def on_humanity(now, change): say("humanity", now, change)
def on_masquerade(now, change): say("masquerade", now, change)
def on_experience(now): say("experience", now)
def on_used(entity): say("used", name(entity))
def on_talk(npc): say("talk", name(npc))
def on_talk_ended(npc): say("talked", name(npc))

def later(what, items): say("later", what, items)
)PY";

struct Install {
    TempDir tmp;
    std::filesystem::path mod = tmp.path() / "teller";
    std::string out;
    explicit Install(const std::string& script, const std::string& version = "1.0") { put(script, version); }
    void put(const std::string& script, const std::string& version) {
        write(mod / "openbl_mod.txt", "Mod { id teller format 1.9 " + (version.empty() ? "" : "version " + version) + " }");
        write(mod / "openbl/settings.txt", "Settings { n { type number min 0 max 9 default 3 } }");
        write(mod / "openbl/main.py", script);
    }
    game::SessionOptions options() {
        return {"Tremere", false, [this](std::string_view t) { out += t; }, {}};
    }
};

// What the teller has written since last asked.
std::vector<std::string> told(game::Session& s, const std::string& id = "teller") {
    std::vector<std::string> lines;
    const std::string module = "__import__('sys').modules['mod:" + id + "'].";
    const int count = std::stoi(s.scripts().eval("len(" + module + "data['log'])").value_or("0"));
    for (int i = 0; i < count; ++i) {
        lines.push_back(s.scripts().eval(module + "data['log'][" + std::to_string(i) + "]").value_or("?"));
    }
    s.scripts().exec("import sys; del sys.modules['mod:" + id + "'].data['log'][:]");
    return lines;
}

bool has(const std::vector<std::string>& lines, const std::string& line) {
    return std::find(lines.begin(), lines.end(), line) != lines.end();
}

std::string all(const std::vector<std::string>& lines) {
    std::string out;
    for (const auto& l : lines) {
        out += l + "; ";
    }
    return out;
}

} // namespace

TEST_CASE("Mod scripts: each in a module of its own, with its settings and what it keeps") {
    std::string out;
    PythonHost host(reader({{"python/vamputil.py", "Shared = 7\ndef Double(x):\n    return 2 * x\n"}}),
                    [&](std::string_view t) { out += t; });
    CHECK(host.exec("count = 100"));
    const char* script = "count = settings.get('start', 1)\ndata['list'] = [1, 2]\ndata['n'] = Double(Shared)\n"
                         "def on_new_game():\n    global count\n    count = count + 1\n    G.Seen = count\n"
                         "def on_hurt(victim, attacker, *rest): pass\ndef on_talk(npc, more=1): pass\nhelper = 3\n";
    REQUIRE(host.load_mod("a", script, "a/openbl/main.py", {{"start", "5"}}));
    REQUIRE(host.load_mod("with.dots", script, "with.dots/openbl/main.py"));
    REQUIRE(host.load_mod("b", script, "b/openbl/main.py"));
    CHECK(host.call_mod("a", "on_new_game", {}) == ModCall::Fine);
    CHECK(host.eval("G.Seen") == "6");
    CHECK(host.call_mod("b", "on_new_game", {}) == ModCall::Fine);
    CHECK(host.eval("G.Seen") == "2");
    CHECK(host.eval("count") == "100"); // The game's own is not touched.
    const auto events = host.mod_functions("a"); // (Double is vamputil's.)
    REQUIRE(events.size() == 3);
    CHECK(events[0].name == "on_hurt");
    CHECK(events[0].least == 2);
    CHECK(events[0].most == 255);
    CHECK(events[1].name == "on_new_game");
    CHECK(events[2].name == "on_talk");
    CHECK(events[2].least == 1);
    CHECK(events[2].most == 2);

    // Only what can be written down is kept; the rest is told, once.
    REQUIRE(host.load_mod("a", "data['x'] = {'k': (1, 2.5, None)}\ndata['f'] = len\ndata[3] = 'it\\'s \"so\"\\n'\n", "a"));
    CHECK(host.mod_data("a").size() == 2);
    const auto kept = host.mod_data("a");
    CHECK(out.find("data['f'] cannot be saved") != std::string::npos);
    CHECK(out.find("cannot be saved", out.find("cannot be saved") + 1) == std::string::npos);
    // Back over what the script begins with: a new version's new entries are there.
    REQUIRE(host.load_mod("a", "data['x'] = 0\ndata['new'] = 1\ndef on_talk(n):\n    G.Is = data['x']['k'][1], data[3], data['new']\n", "a"));
    CHECK(host.mod_functions("a").size() == 1); // Nothing of the script of before.
    host.set_mod_data("a", kept);
    CHECK(host.call_mod("a", "on_talk", {std::monostate{}}) == ModCall::Fine);
    CHECK(host.eval("G.Is == (2.5, 'it\\'s \"so\"\\n', 1)") == "1");

    // Mistakes name the mod and the line.
    out.clear();
    CHECK_FALSE(host.load_mod("c", "x = 1\ny = nothing\n", "c/openbl/main.py"));
    CHECK(out.find("the mod c") != std::string::npos);
    CHECK(out.find("line 2") != std::string::npos);
    CHECK(out.find("c/openbl/main.py") != std::string::npos);
}

TEST_CASE("Mod scripts: one that never ends is stopped, and the game's own scripts it runs are not") {
    std::string out;
    PythonHost host(reader(), [&](std::string_view t) { out += t; });
    CHECK(host.exec("import time\ndef Slow():\n    end = time.time() + 0.4\n    while time.time() < end: pass\n    G.Slow = 1\n    return 1\n"));
    REQUIRE(host.load_mod("a",
                          "def forever():\n    while 1: pass\n"
                          "def stubborn():\n    while 1:\n        try:\n            while 1: pass\n        except: pass\n"
                          "def deep():\n    try: deep()\n    finally: deep()\n"
                          "def nested():\n    FindEntityByName('slow').Test()\n    G.Nested = 1\n"
                          "def nested_then_forever():\n    FindEntityByName('slow').Test()\n    while 1: pass\n"
                          "def fine():\n    n = 0\n    for i in range(1000): n = n + i\n    G.Fine = n\n",
                          "a"));
    const auto seconds = [&](const char* function, ModCall expected) {
        const auto from = std::chrono::steady_clock::now();
        CHECK(host.call_mod("a", function, {}, 0.1) == expected);
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
    };
    CHECK(seconds("forever", ModCall::TooLong) < 2.0);
    CHECK(out.find("ran for more than 0.1 seconds") != std::string::npos);
    CHECK(seconds("stubborn", ModCall::TooLong) < 2.0);
    CHECK(seconds("deep", ModCall::TooLong) < 10.0);
    CHECK(seconds("fine", ModCall::Fine) < 0.1);
    CHECK(host.eval("G.Fine") == "499500");
    // The game's own code has no limit, called by itself or from a mod's.
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(
        "{ \"classname\" \"worldspawn\" }\n{ \"classname\" \"logic_pythoncheck\" \"targetname\" \"slow\" \"python_script\" \"Slow()\" }");
    sim::World world(bsp, &host);
    host.bind(&world);
    world.start();
    CHECK(host.exec("Slow()"));
    CHECK(seconds("nested", ModCall::Fine) >= 0.4);
    CHECK(host.eval("G.Nested") == "1");
    CHECK(seconds("nested_then_forever", ModCall::TooLong) < 2.5);
    CHECK_FALSE(host.load_mod("b", "while 1: pass\n", "b"));
    host.bind(nullptr);
}

TEST_CASE("Mod scripts: calls for later") {
    std::string out;
    PythonHost host(reader(), [&](std::string_view t) { out += t; });
    REQUIRE(host.load_mod("a",
                          "def reward(n, what='x'): G.Got = (n, what)\n"
                          "def good(): after(2.5, reward, 3, [1, 'two'])\n"
                          "def entity(): after(1, reward, FindPlayer)\n"
                          "def other():\n    def inner(): pass\n    after(1, inner)\n"
                          "def text(): after(1, 'reward')\n",
                          "a"));
    CHECK(host.call_mod("a", "good", {}) == ModCall::Fine);
    const auto timers = host.take_mod_timers();
    REQUIRE(timers.size() == 1);
    CHECK(timers[0].mod == "a");
    CHECK(timers[0].seconds == 2.5);
    CHECK(timers[0].function == "reward");
    CHECK(host.call_mod_timer(timers[0]) == ModCall::Fine);
    CHECK(host.eval("G.Got == (3, [1, 'two'])") == "1");
    for (const char* wrong : {"entity", "other", "text"}) {
        CHECK_MESSAGE(host.call_mod("a", wrong, {}) == ModCall::Raised, wrong);
    }
    CHECK(host.take_mod_timers().empty());
}

TEST_CASE("Mod events: how a blow came") {
    CHECK(game::damage_word(sim::damage_bits::Bullet) == "bullet");
    CHECK(game::damage_word(sim::damage_bits::Slash) == "blade");
    CHECK(game::damage_word(sim::damage_bits::Burn) == "fire");
    CHECK(game::damage_word(sim::damage_bits::Faith) == "faith");
    CHECK(game::damage_word(sim::damage_bits::Club | sim::damage_bits::NeverGib) == "blunt");
    CHECK(game::damage_word(0) == "other");
    CHECK(game::mod_event("on_hurt")->count == 4);
    CHECK(game::mod_event("on_nothing") == nullptr);
}

TEST_CASE("Mod events integration: what happens in a game is told, once, and in order") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Install in(kTeller);
    const vfs::GameFileSystem files(*dir, {in.mod.string()});
    game::Session s(files, in.options());
    s.start("sm_diner_1");
    CHECK(all(told(s)) == "new; character; map sm_diner_1 1 1; ");
    s.advance(0.1);
    s.advance(0.1);
    (void)told(s);
    s.advance(0.1);
    CHECK(all(told(s)) == ""); // Nothing happened.

    sim::World& w = s.world();
    sim::Player& me = *w.player();
    const sim::EntityId doris = w.find("Doris").front();
    REQUIRE(s.start_dialogue(doris));
    s.advance(0.1);
    CHECK(all(told(s)) == "talk Doris; ");

    // The sheet, by the game's own scripts.
    CHECK(s.scripts().exec("pc = FindPlayer()\npc.HumanityAdd(-1)\npc.GiveItem('item_g_lockpick')\npc.GiveItem('item_w_knife')\n"
                           "pc.AwardExperience('Mercurio01')"));
    s.advance(0.1);
    auto lines = told(s);
    CHECK_MESSAGE(has(lines, "humanity " + std::to_string(me.character()->current("Humanity")) + " -1"), all(lines));
    CHECK_MESSAGE(has(lines, "gained item_g_lockpick 1"), all(lines));
    CHECK_MESSAGE(has(lines, "gained item_w_knife 1"), all(lines));
    CHECK(s.scripts().exec("pc.RemoveItem('item_w_knife')\npc.SetQuest('Mercurio', 1)"));
    me.character()->add("Experience", 4);
    s.advance(0.1);
    lines = told(s);
    CHECK_MESSAGE(has(lines, "lost item_w_knife 1"), all(lines));
    CHECK_MESSAGE(has(lines, "quest Mercurio 1"), all(lines));
    CHECK_MESSAGE(has(lines, "experience " + std::to_string(me.character()->current("Experience"))), all(lines));

    // Settings changed: its dictionary at once, the event with the next step.
    auto settings = s.mod_settings();
    s.set_mod_settings(settings); // The same: nothing to tell.
    settings.set("teller", "n", "7");
    s.set_mod_settings(settings);
    s.advance(0.1);
    CHECK(all(told(s)) == "settings 7; ");

    // A blow, a death, a fight and its end.
    const sim::EntityId victim = w.create({{"classname", "npc_VHuman"}, {"targetname", "Extra"}, {"stattemplate", "NPCGeneric"},
                                           {"model", "models/character/npc/common/bum/bum.mdl"}, {"origin", "0 0 100"}});
    w.spawn(victim);
    s.advance(0.05);
    lines = told(s);
    CHECK_MESSAGE(has(lines, "made Extra"), all(lines));
    REQUIRE(w.character(victim));
    w.hurt_npc(victim, 5, sim::damage_bits::Bullet, me.id());
    s.advance(0.05);
    lines = told(s);
    CHECK_MESSAGE(has(lines, "hurt Extra me 5 bullet"), all(lines));
    w.note_combat();
    w.hurt_npc(victim, 10000, sim::damage_bits::Slash, me.id());
    s.advance(0.05);
    lines = told(s);
    CHECK_MESSAGE(has(lines, "died Extra me blade"), all(lines));
    CHECK_MESSAGE(has(lines, "fight"), all(lines));
    s.advance(4.0);
    lines = told(s);
    CHECK_MESSAGE(!has(lines, "peace"), all(lines));
    s.advance(2.0);
    lines = told(s);
    CHECK_MESSAGE(has(lines, "peace"), all(lines));

    // Powers: one of the caster's own, one aimed.
    REQUIRE(me.character()->current("Auspex") >= 1);
    me.character()->set("BloodPool", 15);
    CHECK(sim::activate_discipline(*me.character(), "Auspex", 1) == sim::Activation::Activated);
    s.advance(0.05);
    lines = told(s);
    CHECK_MESSAGE(has(lines, "discipline Auspex 1 -"), all(lines));

    me.character()->set("Thaumaturgy", 1);
    std::mt19937 rng(1);
    const formats::DisciplineTarget* power = w.rules()->discipline_power("Thaumaturgy", 1);
    REQUIRE(power);
    CHECK(w.discipline_hits().use(w, me, *power, doris, rng) == sim::UseOutcome::Used);
    s.advance(0.05);
    lines = told(s);
    CHECK_MESSAGE(has(lines, "discipline Thaumaturgy 1 Doris"), all(lines));

    REQUIRE(w.frenzy().trigger(w));
    s.advance(0.05);
    lines = told(s);
    CHECK_MESSAGE(has(lines, "frenzy 1"), all(lines));
    s.advance(60);
    s.advance(0.05);
    lines = told(s);
    CHECK_MESSAGE(has(lines, "frenzy 0"), all(lines));

    // The player's end.
    me.hurt(w, 100000, sim::damage_bits::Burn, doris);
    s.advance(0.05);
    lines = told(s);
    CHECK_MESSAGE(has(lines, "dead Doris fire"), all(lines));
    s.advance(0.05);
    CHECK(all(told(s)) == "");
    CHECK_MESSAGE(in.out.find("Python error") == std::string::npos, in.out);
}

TEST_CASE("Mod events integration: what the player uses") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Install in(kTeller);
    const vfs::GameFileSystem files(*dir, {in.mod.string()});
    game::Session s(files, in.options());
    s.start("sm_diner_1");
    s.advance(0.1);
    (void)told(s);
    sim::World& w = s.world();
    sim::Player& me = *w.player();
    // Used: whatever there is to use, from beside it.
    sim::EntityId used = sim::kNoEntity;
    for (sim::EntityId id = 1; id < w.entity_count() && used == sim::kNoEntity; ++id) {
        const sim::Entity* e = w.entity(id);
        if (!e || e->removed() || !e->classname().starts_with("prop_")) {
            continue;
        }
        for (const float d : {30.0f, -30.0f}) {
            for (const int axis : {0, 1}) {
                formats::Vec3 eye = e->position(), to{};
                eye[static_cast<std::size_t>(axis)] += d;
                to[static_cast<std::size_t>(axis)] = d > 0 ? -1.0f : 1.0f;
                if (used == sim::kNoEntity) {
                    used = w.use(me.id(), eye, to);
                }
            }
        }
    }
    REQUIRE(used != sim::kNoEntity);
    const std::string name(w.entity(used)->targetname()); // (The way out, it may be.)
    s.advance(0.05);
    const auto lines = told(s);
    CHECK_MESSAGE(has(lines, "used " + name), all(lines));
}

TEST_CASE("Mod events integration: a bite, what was had of it, and one drained") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Install in(kTeller);
    const vfs::GameFileSystem files(*dir, {in.mod.string()});
    game::Session s(files, in.options());
    s.start("sp_tutorial_1");
    sim::World& w = s.world();
    sim::Player& me = *w.player();
    if (w.find("blueblood").empty()) {
        w.fire_input(w.find("blueblood_maker").front(), "Spawn", "", sim::kNoEntity, sim::kNoEntity);
        s.advance(0.1);
    }
    const sim::EntityId victim = w.find("blueblood").front();
    me.character()->set("BloodPool", 1);
    (void)told(s);
    me.begin_feeding(w, victim, 0, false);
    s.advance(0.05);
    CHECK_FALSE(has(told(s), "bite blueblood")); // Held, not bitten.
    me.bite(w);
    s.advance(0.05);
    CHECK(has(told(s), "bite blueblood"));
    for (int i = 0; i < 1200 && w.character(victim)->current("BloodPool") > 0; ++i) {
        s.advance(0.05);
    }
    me.stop_feeding(w);
    s.advance(0.05);
    const auto lines = told(s);
    const auto fed = std::find_if(lines.begin(), lines.end(), [](const std::string& l) { return l.starts_with("fed blueblood "); });
    REQUIRE_MESSAGE(fed != lines.end(), all(lines));
    CHECK(std::stoi(fed->substr(14)) > 0);
    REQUIRE(sim::dead(*w.character(victim)));
    CHECK_MESSAGE(has(lines, "died blueblood me feeding"), all(lines));
}

TEST_CASE("Mod events integration: maps, saves, the mod's next version, and without it") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Install in(kTeller);
    const vfs::GameFileSystem plain(*dir);
    auto files = std::make_unique<vfs::GameFileSystem>(*dir, std::vector<std::string>{in.mod.string()});
    auto s = std::make_unique<game::Session>(*files, in.options());
    s->start("sm_diner_1");
    s->advance(0.1);
    (void)told(*s);
    REQUIRE(s->start_dialogue(s->world().find("Doris").front()));
    s->world().request_level_change("sm_pawnshop_1", "");
    s->advance(0.1);
    REQUIRE(s->map() == "sm_pawnshop_1");
    CHECK(all(told(*s)) == "talk Doris; talked Doris; left sm_diner_1 sm_diner_1; map sm_pawnshop_1 1 1; ");
    s->world().request_level_change("sm_diner_1", "");
    s->advance(0.1);
    {
        const auto lines = told(*s); // (A quest too: the haven gives Mercurio's.)
        CHECK_MESSAGE(all(lines).ends_with("left sm_pawnshop_1 sm_pawnshop_1; map sm_diner_1 0 1; "), all(lines));
    }

    // A call that waits, over a save.
    CHECK(s->scripts().exec("import sys\nm = sys.modules['mod:teller']\nm.after(1.0, m.later, 'x', [1, 2])\nm.data['kept'] = 41"));
    s->advance(0.1);
    const std::string save = s->save_game({0, 0});
    CHECK(save.find("mod_data") != std::string::npos);
    s->advance(0.5);
    CHECK(all(told(*s)) == "");
    s->advance(0.5);
    CHECK(all(told(*s)) == "later x [1, 2]; ");

    const auto load = [&](const vfs::GameFileSystem& from, const std::string& text) {
        s.reset();
        s = std::make_unique<game::Session>(from, in.options());
        s->load_game(text);
    };
    const auto data = [&](const std::string& key) {
        return s->scripts().eval("__import__('sys').modules['mod:teller'].data['" + key + "']").value_or("none");
    };
    load(*files, save);
    CHECK(all(told(*s)) == "loaded 1.0; ");
    CHECK(data("kept") == "41");
    CHECK(data("loads") == "1");
    s->advance(0.5);
    CHECK(all(told(*s)) == "");
    s->advance(0.5);
    CHECK(all(told(*s)) == "later x [1, 2]; ");

    // Without the mod it is kept as it was, and there again with it.
    load(plain, save);
    s->advance(2.0);
    const std::string without = s->save_game({0, 0});
    in.put(std::string(kTeller) + "\ndata['new'] = 5\n", "2.0");
    files = std::make_unique<vfs::GameFileSystem>(*dir, std::vector<std::string>{in.mod.string()});
    load(*files, without);
    CHECK(all(told(*s)) == "loaded 1.0; ");
    CHECK(data("kept") == "41");
    CHECK(data("new") == "5");
    s->advance(1.1);
    CHECK(all(told(*s)) == "later x [1, 2]; ");

    // So too while its script does not work.
    in.put("def on_loaded(version:\n", "2.1");
    load(*files, save);
    CHECK(in.out.find("SyntaxError") != std::string::npos);
    const std::string broken = s->save_game({0, 0});
    in.put(kTeller, "2.2");
    load(*files, broken);
    CHECK(data("kept") == "41");

    // A game never played with it: nothing of the kind in its save, and it is new to it.
    s.reset();
    s = std::make_unique<game::Session>(plain, in.options());
    s->start("sm_diner_1");
    const std::string bare = s->save_game({0, 0});
    CHECK(bare.find("mod_data") == std::string::npos);
    load(*files, bare);
    CHECK(all(told(*s)) == "loaded ; ");
}

TEST_CASE("Mod events integration: a function that keeps failing is left alone, and the others go on") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Install in(std::string(kTeller) + "\ndef on_humanity(now, change):\n    say('tried')\n    nothing()\n"
                                      "def on_experience(now):\n    say('long')\n    while 1: pass\n"
                                      "def on_nonsense(): pass\ndef on_used(a, b): pass\n");
    const vfs::GameFileSystem files(*dir, {in.mod.string()});
    game::Session s(files, in.options());
    s.start("sm_diner_1");
    CHECK(in.out.find("there is no event on_nonsense") != std::string::npos);
    CHECK(in.out.find("on_used is told (entity), not 2 values") != std::string::npos);
    s.advance(0.1);
    (void)told(s);
    int tried = 0;
    for (int i = 0; i < 14; ++i) {
        s.world().player()->character()->set("Humanity", 3 + i % 2);
        s.world().player()->character()->set("Masquerade", 1 + i % 2);
        s.advance(0.05);
        const auto lines = told(s);
        tried += has(lines, "tried") ? 1 : 0;
        CHECK_MESSAGE(has(lines, "masquerade " + std::to_string(1 + i % 2) + (i == 0 || i % 2 == 1 ? " 1" : " -1")), all(lines));
    }
    CHECK(tried == 10);
    CHECK(in.out.find("teller's on_humanity is not called again until the next load") != std::string::npos);
    int tried_long = 0;
    for (int i = 0; i < 4; ++i) {
        s.world().player()->character()->add("Experience", 1);
        s.advance(0.05);
        tried_long += has(told(s), "long") ? 1 : 0;
    }
    CHECK(tried_long == 2);
    // The next load tries again.
    const std::string save = s.save_game({0, 0});
    s.load_game(save);
    s.world().player()->character()->set("Humanity", 9);
    s.advance(0.05);
    CHECK(has(told(s), "tried"));
}

TEST_CASE("Mod events integration: the example, Spoils of the Hunt") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem files(*dir, {(std::filesystem::path(OPENBL_EXAMPLES_DIR) / "spoils_of_the_hunt").string()});
    std::string out;
    game::SessionOptions options{"Brujah", false, [&](std::string_view t) { out += t; }, {}};
    options.mod_settings.emplace(files);
    options.mod_settings->set("openbl.spoils_of_the_hunt", "kills", "3");
    options.mod_settings->set("openbl.spoils_of_the_hunt", "blood", "2");
    game::Session s(files, options);
    s.start("sm_diner_1");
    s.advance(0.1);
    sim::World& w = s.world();
    sim::Character& me = *w.player()->character();
    me.set("BloodPool", 4);
    const auto kill = [&](sim::EntityId by) {
        const sim::EntityId id = w.create({{"classname", "npc_VHuman"}, {"stattemplate", "NPCGeneric"},
                                           {"model", "models/character/npc/common/bum/bum.mdl"}, {"origin", "0 0 100"}});
        w.spawn(id);
        w.hurt_npc(id, 10000, sim::damage_bits::Bullet, by);
        s.advance(0.1);
    };
    kill(w.player()->id());
    kill(sim::kNoEntity); // Not the player's.
    kill(w.player()->id());
    s.advance(1.5);
    CHECK(me.current("BloodPool") == 4);
    kill(w.player()->id());
    CHECK(me.current("BloodPool") == 4);
    (void)w.take_infobars();
    s.advance(1.1);
    CHECK(me.current("BloodPool") == 6);
    const auto said = w.take_infobars();
    CHECK(std::any_of(said.begin(), said.end(), [](const auto& m) { return m.text == "The hunt gives you back 2 blood"; }));
    CHECK_MESSAGE(out.find("Python error") == std::string::npos, out);
}

// Clan Quest Mod's OnEnterMap asks whether the player is one of the models the
// clans' table names, by its spelling, before a frame is drawn.
TEST_CASE("Mod scripts integration: the player's model is there as a map starts, as the table spells it") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Install in("data['log'] = []\ndef on_new_game(): data['log'].append(FindPlayer().model)\n"
               "def on_map(map): data['log'].append(FindPlayer().model)\n"
               "def on_character(): data['log'].append(FindPlayer().model)\n"
               "def on_loaded(): data['log'].append(FindPlayer().model)\n");
    const vfs::GameFileSystem files(*dir, {in.mod.string()});
    auto options = in.options();
    options.clan = "Gangrel";
    options.female = true;
    game::Session s(files, options);
    s.start("sm_diner_1");
    const std::string model = "models/character/pc/female/gangrel/armor0/Gangrel_female_Armor_0.mdl";
    CHECK(told(s) == std::vector<std::string>(3, model));
    s.world().request_level_change("sm_pawnshop_1", "");
    s.advance(0.1);
    REQUIRE(s.map() == "sm_pawnshop_1");
    CHECK(told(s) == std::vector<std::string>{model});
    s.load_game(s.save_game({0, 0}));
    CHECK(told(s) == std::vector<std::string>{model});
    s.give_player_character(sim::Character::from_template(s.rules(), "Player_Tremere", 1));
    s.advance(0.1);
    CHECK(told(s) == std::vector<std::string>{"models/character/pc/male/tremere/armor0/tremere_Male_Armor_0.mdl"});
}

TEST_CASE("Mod scripts: a function that answers can look, but change nothing") {
    std::string out;
    PythonHost host(reader(), [&](std::string_view t) { out += t; });
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(
        "{ \"classname\" \"worldspawn\" }\n{ \"classname\" \"prop_dynamic\" \"targetname\" \"thing\" \"health\" \"5\" }");
    sim::World world(bsp, &host);
    host.bind(&world);
    world.start();
    REQUIRE(host.load_mod("a",
                          "def number(e): return 3\ndef real(e): return 2.5\ndef text(e): return e.GetName()\ndef nothing(e): pass\n"
                          "def wrong(e): return [1]\n"
                          "def looks(e):\n    data['seen'] = e.health\n    after(1, nothing, 1)\n    notice('so')\n    return e.health\n"
                          "def renames(e): e.SetName('other')\ndef sets(e): e.health = 9\ndef kills(e): e.Kill()\n"
                          "def makes(e): CreateEntityNoSpawn('prop_dynamic', (0, 0, 0), (0, 0, 0))\n"
                          "def on_used(e): e.SetName('used')\n",
                          "a"));
    const PythonHost::ModValue thing = PythonHost::ModEntity{world.find("thing").front()};
    const auto ask = [&](const char* function) { return host.ask_mod("a", function, {thing}); };
    CHECK(std::get<long>(ask("number").value) == 3);
    CHECK(std::get<double>(ask("real").value) == 2.5);
    CHECK(std::get<std::string>(ask("text").value) == "thing");
    CHECK(std::holds_alternative<std::monostate>(ask("nothing").value));
    CHECK(std::get<long>(ask("looks").value) == 5);
    CHECK(host.take_mod_timers().size() == 1);
    CHECK(out.empty());
    CHECK(ask("wrong").call == ModCall::Raised);
    for (const char* function : {"renames", "sets", "kills", "makes"}) {
        out.clear();
        CHECK_MESSAGE(ask(function).call == ModCall::Raised, function);
        CHECK_MESSAGE(out.find("can change nothing") != std::string::npos, out);
    }
    CHECK(world.find("thing").size() == 1);
    CHECK(host.call_mod("a", "on_used", {thing}) == ModCall::Fine); // Afterwards everything goes.
    CHECK(world.find("used").size() == 1);
    host.bind(nullptr);
}

TEST_CASE("Mod events integration: a script changes a blow, and refuses a use") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Install in(std::string(kTeller) + R"PY(
data["closed"] = 0
def change_damage(victim, attacker, amount, kind):
    if kind == "bullet":
        return amount / 2.0
    if kind == "fall":
        return 0
    if kind == "fire":
        return "much"
    if kind == "blunt":
        return amount * 2
def may_use(entity):
    if data["closed"] == 1:
        return "It will not move"
    if data["closed"] == 2:
        return 0
)PY");
    // Another, after it, that is told what the first left.
    const auto second = in.tmp.path() / "second";
    write(second / "openbl_mod.txt", "Mod { id second format 1.9 }");
    write(second / "openbl/main.py", "def change_damage(victim, attacker, amount):\n    return amount + 1\n");
    const vfs::GameFileSystem files(*dir, {in.mod.string(), second.string()});
    game::Session s(files, in.options());
    s.start("sm_diner_1");
    s.advance(0.1);
    (void)told(s);
    sim::World& w = s.world();
    sim::Player& me = *w.player();
    const sim::EntityId doris = w.find("Doris").front();
    using namespace sim::damage_bits;
    const auto health = [&](sim::EntityId id) { return w.character(id) ? w.character(id)->current("Health") : 0; };
    REQUIRE(w.character(doris));
    w.entity(doris)->set_value("invincible", "0");
    const auto blow = [&](int bits) {
        w.character(doris)->set("Health", 0);
        w.hurt_npc(doris, 10, bits, me.id());
        return health(doris);
    };
    CHECK(blow(Bullet) == 6);
    CHECK(blow(Slash) == 11);
    CHECK(blow(Fall) == 0); // Nothing is left, so the second is not asked.
    CHECK(blow(Club) == 21);
    s.advance(0.05);
    CHECK(has(told(s), "hurt Doris me 6 bullet"));
    // The player's, dice or not.
    me.character()->set("Health", 0);
    CHECK(me.hurt(w, 20, Fall, sim::kNoEntity) == 0);
    CHECK(me.character()->current("Health") == 0);
    const int plain = [&] {
        const int before = me.character()->current("Health");
        me.hurt(w, 20, Slash, doris);
        return me.character()->current("Health") - before;
    }();
    CHECK(plain == 21);

    // A use: nothing is told when it is refused, and the reason is shown.
    const auto use = [&] {
        for (sim::EntityId id = 1; id < w.entity_count(); ++id) {
            const sim::Entity* e = w.entity(id);
            if (!e || e->removed() || !e->classname().starts_with("prop_")) {
                continue;
            }
            for (const float d : {30.0f, -30.0f}) {
                for (const std::size_t axis : {0u, 1u}) {
                    formats::Vec3 eye = e->position(), to{};
                    eye[axis] += d;
                    to[axis] = d > 0 ? -1.0f : 1.0f;
                    if (const sim::EntityId used = w.use(me.id(), eye, to); used != sim::kNoEntity) {
                        return used;
                    }
                }
            }
        }
        return sim::kNoEntity;
    };
    const auto set_closed = [&](int n) {
        s.scripts().exec("import sys; sys.modules['mod:teller'].data['closed'] = " + std::to_string(n));
    };
    const auto refused = [&] {
        const auto lines = w.take_infobars();
        return std::any_of(lines.begin(), lines.end(), [](const auto& m) { return m.text == "It will not move"; });
    };
    set_closed(1);
    (void)w.take_infobars();
    CHECK(use() == sim::kNoEntity);
    CHECK(refused());
    CHECK_FALSE(w.may_use(doris)); // A talk is asked for so.
    CHECK(refused());
    set_closed(2);
    CHECK(use() == sim::kNoEntity);
    CHECK_FALSE(refused());
    set_closed(0);
    CHECK(w.may_use(doris));
    CHECK(use() != sim::kNoEntity);
    // A death the game has decided on is none of theirs.
    w.character(doris)->set("Health", 0);
    CHECK_FALSE(w.hurt_npc(doris, 1.0e6f, Fall, me.id()));
    CHECK(w.hurt_npc(doris, 1.0e6f, Fall, me.id(), {.certain = true}));
    CHECK_MESSAGE(in.out.find("Python error") == std::string::npos, in.out);
}
