#include "character_rules.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/game/console.hpp"
#include "openbl/game/player_commands.hpp"
#include "openbl/game/view_model_cycle.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <doctest/doctest.h>

using namespace openbl;
using namespace openbl::test;

namespace {

formats::BspFile map_from(std::string_view entities) {
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(entities);
    return bsp;
}

sim::Rules rules_of_two_clans() {
    sim::Rules r = character_rules();
    r.stats[2].stats = {stat_def("Auspex", 0, -1, 5), stat_def("Obfuscate", 0, -1, 5), stat_def("Celerity", 0, -1, 5)};
    r.stats[0].stats.push_back(stat_def("FaithPoints", 0, 0, 15));
    for (formats::CharTemplate& known : r.templates) {
        known.general.push_back({"Kindred", "1"}); // (A template that does not name it is no vampire's.)
    }
    formats::CharTemplate t;
    t.template_name = "Player_Brujah";
    t.general = {{"Clan", "Brujah"}, {"Kindred", "1"}};
    t.attributes = {{"Strength", "3"}, {"BloodPool", "8"}, {"Starting_Equipment", "Player_Kindred"}};
    t.disciplines = {{"Celerity", "1"}, {"Auspex", "0"}};
    r.templates.push_back(t);
    formats::HistoryDef strong, brujah;
    strong.internal_name = "Strong", strong.name = "Strong man", strong.description = "Lifts.";
    strong.effect = "History (Strong)", strong.critter_scope = "ALL()", strong.genders_disallowed = "Female";
    brujah.internal_name = "Rebel", brujah.effect = "History (Rebel)", brujah.critter_scope = "Kindred (Gangrel, Brujah)";
    r.histories = {strong, brujah};
    formats::TraitEffectGroup plus, minus;
    plus.internal_name = "History (Strong)", plus.effects = {{"Strength", "+1"}};
    minus.internal_name = "History (Rebel)", minus.effects = {{"Computer", "+2"}};
    r.trait_effects = {plus, minus};
    return r;
}

struct Game {
    sim::Rules rules = rules_of_two_clans();
    formats::BspFile bsp = map_from("{\n\"classname\" \"worldspawn\"\n}\n"
                                    "{\n\"classname\" \"info_target\"\n\"targetname\" \"a\"\n}\n"
                                    "{\n\"classname\" \"info_target\"\n\"targetname\" \"b\"\n}\n");
    sim::World world{bsp};
    sim::Player* player = nullptr;
    Game() {
        world.set_rules(&rules);
        player = &world.spawn_player();
        player->set_character(sim::Character::from_template(rules, "Player_Malkavian", 1));
    }
    sim::Character& c() { return *player->character(); }
    std::string run(const std::string& line) {
        return game::run_player_command(world, *player, game::Console::tokenize(line));
    }
};

} // namespace

TEST_CASE("Player commands: blood, faith and vstats") {
    Game g;
    g.run("blood 3");
    CHECK(g.c().current("BloodPool") == 3);
    g.run("faith 5"); // A vampire's is its blood.
    CHECK(g.c().current("BloodPool") == 5);
    g.run("blood");
    CHECK(g.c().current("BloodPool") == 12);
    g.run("blood 99");
    CHECK(g.c().current("BloodPool") == 15);
    g.c().kindred = false;
    g.run("blood 4");
    CHECK(g.c().current("FaithPoints") == 4);
    CHECK(g.c().current("BloodPool") == 15);

    // The mods' "vstats get X 2": a discipline not had, its first dot.
    REQUIRE(g.c().stat("Obfuscate")->base == -1);
    CHECK(g.run("vstats get obfuscate 2") == "Obfuscate: 1\n");
    CHECK(g.c().current("Obfuscate") == 1);
    CHECK(g.run("vstats Get strength 20") == "Strength: 5\n");
    CHECK(g.run("vstats get nothing").starts_with("Unknown trait"));
    CHECK(g.run("vstats sell strength") == "Strength: 4\n");
    CHECK(g.run("vstats").find("Strength: 4\n") != std::string::npos);
}

TEST_CASE("Player commands: vclan, vgender_int and vhistory") {
    Game g;
    g.c().add("Strength", 1); // Bought: 3, one over the clan's 2.
    g.c().add("Auspex", 2);
    CHECK(g.run("vhistory Rebel").starts_with("Not a history"));
    CHECK(g.run("vhistory strong").empty());
    CHECK(g.c().history() == 0);
    CHECK(g.c().field("vhistory") == 0);
    CHECK(g.c().stat("Strength")->base == 3);
    CHECK(g.c().current("Strength") == 4);
    formats::KvNode saved;
    g.c().save_state(saved);
    sim::Character loaded(g.rules);
    loaded.load_state(saved);
    CHECK(loaded.history() == 0);
    CHECK(loaded.current("Strength") == 4);

    CHECK(g.run("vclan Player_Brujah").empty());
    CHECK(g.c().current("Clan") == *sim::clan_number("Brujah"));
    CHECK(g.c().history() == -1);
    // Each stat is the template's (vampire.dll 0x10206da0 sets them): what
    // was bought is gone, and so is what a script added before.
    CHECK(g.c().stat("Strength")->base == 3); // The clan's.
    CHECK(g.c().current("Strength") == 3);
    CHECK(g.c().current("Celerity") == 1);
    CHECK(g.c().current("Auspex") == 0); // The template's own 0; the 3 it had is gone.
    CHECK(g.c().current("Obfuscate") == -1);
    g.c().add("Humanity", 2);
    CHECK(g.run("vclan Player_Brujah").empty()); // The clan it is: nothing.
    CHECK(g.c().current("Humanity") == 9);
    CHECK(g.run("vclan nobody").starts_with("Unknown clan"));
    CHECK(g.run("vclan Malkavian").empty());
    CHECK(g.c().stat("Strength")->base == 2);
    CHECK(g.c().current("Humanity") == 7);

    CHECK(g.run("vgender_int 0").empty());
    CHECK_FALSE(g.c().male());
    CHECK(g.run("vhistory 0").starts_with("Not a history")); // Not a woman's.
    CHECK(g.run("vgender_int Male").empty());
    CHECK(g.c().male());
    CHECK(g.run("vgender_int 7").starts_with("Unknown gender"));
    g.run("vhistory 0");
    g.run("vhistory -1");
    CHECK(g.c().history() == -1);
    CHECK(g.c().current("Strength") == 2); // The Malkavian's own, the history's 1 off again.
}

TEST_CASE("Player commands: the infobar, NPCs' notice, entities removed, damage") {
    Game g;
    formats::InfobarType shown;
    shown.internal_name = "Second";
    g.rules.infobar_types = {formats::InfobarType{}, shown};
    g.rules.name_tables["Infobar_Strings"] = {"zero", "one", "two"};
    g.run("infobar_message 1");
    g.run("infobar_message 1 2");
    const auto said = g.world.take_infobars();
    REQUIRE(said.size() == 2);
    CHECK(said[0].type == "Second");
    CHECK(said[0].text == "one");
    CHECK(said[1].text == "two");
    CHECK(g.run("infobar_message 9").starts_with("Usage"));

    g.run("npc_ignore_player 0"); // A toggle, whatever it is given.
    CHECK(g.player->unnoticed());
    CHECK_FALSE(g.player->notarget);
    g.run("npc_ignore_player");
    CHECK_FALSE(g.player->unnoticed());

    CHECK(g.run("remove_entities_by_class info_target") == "Removed 2 info_target's\n");
    CHECK(g.run("vdmg").empty());
    CHECK(g.run("vdmg 0").empty());
}

TEST_CASE("Player commands: vdiscipline_int's choice") {
    Game g;
    CHECK(game::select_discipline(g.c(), "auspex"));
    CHECK(g.c().selected_discipline == "Auspex");
    CHECK_FALSE(game::select_discipline(g.c(), "Celerity")); // Not had.
    CHECK(g.c().selected_discipline == "Auspex");
    CHECK(game::select_discipline(g.c(), "0"));
    CHECK_FALSE(game::select_discipline(g.c(), "nothing"));
    g.c().hotkeys[1] = {sim::Character::HotkeyType::Discipline, "Auspex", 1};
    CHECK(game::select_discipline(g.c(), "#2"));
    CHECK(g.c().selected_level == 1);
    CHECK_FALSE(game::select_discipline(g.c(), "#1"));
    CHECK_FALSE(game::select_discipline(g.c(), "#99"));
}

TEST_CASE("Console: a mod's aliases, calls in them, and cvars heard") {
    game::Console c;
    std::vector<std::string> python, ran;
    c.set_fallback([&](std::string_view text) { python.emplace_back(text); });
    c.add_command("blood", "", [&](const game::Console::Args& a) { ran.push_back(a.size() > 1 ? a[1] : ""); });
    c.set_reader([](std::string_view path) -> std::optional<std::string> {
        if (path == "cfg/autoexec.cfg") {
            return "alias execonsole \"exec console.cfg\"\nalias autospeed \"toggleSpeed()\"\n"
                   "alias both \"blood 4;Whisper()\"\nunbuilt \"1\"\n";
        }
        return path == "cfg/console.cfg" ? std::optional<std::string>("blood 12\nunbuilt_too") : std::nullopt;
    });
    using Source = game::Console::Source;
    c.execute("exec autoexec", Source::Script);
    CHECK(python.empty()); // A command not built is no Python of a mod's.
    CHECK(c.takes("ExeConsole"));
    CHECK(c.takes("toggleSpeed()"));
    CHECK_FALSE(c.takes("unbuilt"));
    c.execute("execonsole", Source::Script);
    CHECK(ran == std::vector<std::string>{"12"});
    c.execute("autospeed;both", Source::Script);
    CHECK(python == std::vector<std::string>{"toggleSpeed()", "Whisper()"});
    CHECK(ran.back() == "4");
    c.execute("execonsole"); // Typed: as the original's, all of it.
    CHECK(python.back() == "unbuilt_too");

    std::map<std::string, std::string> heard;
    c.on_cvar([&](const std::string& name, const std::string& value) { heard[name] = value; });
    c.add_cvar("sv_runscale", "1.0", "");
    c.execute("SV_RunScale 1.5", Source::Script);
    CHECK(heard == std::map<std::string, std::string>{{"sv_runscale", "1.5"}});
    c.each_cvar([&](const std::string& name, const std::string& value) { heard[name] = value; });
    CHECK(heard["developer"] == "0");
}

TEST_CASE("The weapon's animations in a list: the first passed over, twenty at most") {
    game::ViewModelCycle cycle;
    CHECK(cycle.list().size() == 20);
    CHECK(cycle.next() == "ACT_VM_IDLE");
    cycle.clear();
    CHECK(cycle.next().empty());
    cycle.add("ACT_VM_LOWER");
    cycle.add("ACT_VM_PRIMARYATTACK");
    cycle.add("ACT_VM_DRAW");
    CHECK(cycle.next() == "ACT_VM_PRIMARYATTACK");
    CHECK(cycle.next() == "ACT_VM_DRAW");
    CHECK(cycle.next() == "ACT_VM_LOWER");
    for (int i = 0; i < 30; ++i) {
        cycle.add("ACT_VM_IDLE");
    }
    CHECK(cycle.list().size() == 20);
    cycle.reset();
    CHECK(cycle.list().front() == "ACT_VM_DRAW");
}

TEST_CASE("The player's view models: four, made when a script asks, kept in a save") {
    const formats::BspFile bsp = map_from("{\n\"classname\" \"worldspawn\"\n}\n");
    sim::World world(bsp);
    world.start(true);
    CHECK(world.view_models().empty());
    world.make_view_models();
    world.make_view_models();
    REQUIRE(world.view_models().size() == 4);
    CHECK(world.find_by_class("viewmodel") == world.view_models());
    CHECK(world.set_model(world.view_models()[2], "models/v_hands.mdl"));
    formats::KvNode saved;
    world.save_state(saved);
    sim::World back(bsp);
    back.start(false);
    back.load_state(saved);
    REQUIRE(back.view_models().size() == 4);
    CHECK(back.entity(back.view_models()[2])->value("model") == "models/v_hands.mdl");
}
