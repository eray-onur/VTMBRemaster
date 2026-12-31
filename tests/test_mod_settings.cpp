// The mods' settings and their rules for groups of NPCs (docs/MODS.md#settings,
// #group-rules).

#include "openbl/game/session.hpp"
#include "openbl/sim/group_rules.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "openbl/vfs/mod_settings.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <set>

using namespace openbl;
using namespace openbl::test;

namespace {

void write(const std::filesystem::path& file, const std::string& text) { write_raw(file, bytes(text)); }

bool says(const std::vector<vfs::ModFileProblem>& problems, std::string_view part) {
    return std::any_of(problems.begin(), problems.end(),
                       [&](const vfs::ModFileProblem& p) { return p.message.find(part) != std::string::npos; });
}

// An install with nothing in it and one mod.
struct Install {
    TempDir tmp;
    std::filesystem::path root = tmp.path() / "game", mod = tmp.path() / "mod";
    Install() {
        std::filesystem::create_directories(root / "Vampire");
        formats::write_vpk(root / "Vampire" / "pack000.vpk", {});
        write(mod / "openbl_mod.txt", "Mod { id \"A.Mod\" name \"A Mod\" format 1.7 }");
        write(mod / "openbl/settings.txt",
              "Settings {\n"
              "Harder { name \"Harder fights\" help Help type switch default 1 }\n"
              "count { type number min 0 max 10 step 2.5 default 5 }\n"
              "look { type choice options { red Red blue \"\" } default blue }\n"
              "plain { type switch }\n"
              "}");
    }
    vfs::GameFileSystem files() const { return vfs::GameFileSystem(root, {mod.string()}); }
};

const std::filesystem::path kHunters = std::filesystem::path(OPENBL_EXAMPLES_DIR) / "hunters_of_faith";

std::vector<sim::EntityId> of(sim::World& world, std::string_view stats) {
    std::vector<sim::EntityId> out;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (e && !e->removed() && formats::iequals(e->value("stattemplate"), stats) && world.character(id)) {
            out.push_back(id);
        }
    }
    return out;
}

} // namespace

TEST_CASE("Mod settings: what a mod says there is, its values and the set's file") {
    Install in;
    std::vector<vfs::ModFileProblem> problems;
    vfs::ModSettings s(in.files(), &problems);
    CHECK(problems.empty());
    REQUIRE(s.groups().size() == 1);
    CHECK(s.groups()[0].mod == "a.mod");
    CHECK(s.groups()[0].name == "A Mod");
    CHECK(s.groups()[0].settings.size() == 4);
    // As they come, whatever the letters' case.
    CHECK(s.value("a.mod", "harder") == "1");
    CHECK(s.value("A.Mod", "HARDER") == "1");
    CHECK(s.value("a.mod", "count") == "5");
    CHECK(s.value("a.mod", "look") == "blue");
    CHECK(s.value("a.mod", "plain") == "0");
    CHECK_FALSE(s.value("a.mod", "none").has_value());
    CHECK_FALSE(s.value("other", "harder").has_value());
    CHECK(s.number("a.mod", "count") == 5.0);
    // How they are shown and changed.
    const vfs::ModSetting &harder = *s.find("a.mod", "harder"), &count = *s.find("a.mod", "count"), &look = *s.find("a.mod", "look");
    CHECK(harder.shown("1") == "On");
    CHECK(harder.next("1", 1) == "0");
    CHECK(count.next("5", 1) == "7.5");
    CHECK(count.next("10", 1) == "10");
    CHECK(count.next("0", -1) == "0");
    CHECK(count.valid("6") == "5");
    CHECK(count.valid("99") == "10");
    CHECK(count.valid("word") == "5");
    CHECK(look.shown("red") == "Red");
    CHECK(look.shown("blue") == "blue");
    CHECK(look.next("blue", 1) == "red");
    CHECK(look.next("red", -1) == "blue");
    CHECK(look.valid("green") == "blue");

    const auto file = in.tmp.path() / "set" / "mod_settings.txt";
    s.set("a.mod", "count", "7.5");
    s.set("a.mod", "harder", "0");
    s.set("a.mod", "harder", "1"); // Back: the mod's own again.
    CHECK(s.write(file));
    vfs::ModSettings again(in.files());
    again.read(file);
    CHECK(again.value("a.mod", "count") == "7.5");
    // The mod's next version: what was not set follows it, what was set stays.
    write(in.mod / "openbl/settings.txt", "Settings { harder { type switch default 0 } count { type number min 0 max 7 default 1 } }");
    vfs::ModSettings later(in.files());
    later.read(file);
    CHECK(later.value("a.mod", "harder") == "0");
    CHECK(later.value("a.mod", "count") == "7");
    later.set_standard();
    CHECK(later.value("a.mod", "count") == "1");
    // Without the mod its values wait in the file.
    vfs::ModSettings without{vfs::GameFileSystem(in.root)};
    without.read(file);
    CHECK(without.groups().empty());
    CHECK(without.write(file));
    again.read(file);
    CHECK(again.value("a.mod", "count") == "7.5");
}

TEST_CASE("Mod settings: mistakes are told and left out; a legacy mod's folder is none") {
    Install in;
    write(in.mod / "openbl/settings.txt",
          "Settings { a { type slider } b { type number min 5 max 1 } c { type choice } d 1 e { type switch } E { type switch }\n"
          "f { type number min 0 max 3 default 9 } }");
    write(in.mod / "openbl/rules.txt",
          "Rules { r1 { set { Strength 1 } } r2 { who { template x } } r3 { who { template x } set { Strength $none } }\n"
          "r4 { who { height 5 } set { Strength 1 } } r5 { who { template x } if none set { Strength 1 } }\n"
          "r6 { who { template x } set { Strength $f } } r7 { who { template x } sets { Strength 1 } } }");
    std::vector<vfs::ModFileProblem> problems;
    const vfs::ModSettings s(in.files(), &problems);
    CHECK(s.groups().at(0).settings.size() == 2); // e and f.
    CHECK(s.value("a.mod", "f") == "3");
    for (const char* part : {"\"slider\"", "b: a number needs", "c: a choice needs", "\"d\" is no setting", "two settings called E",
                             "\"default\" is \"9\""}) {
        CHECK_MESSAGE(says(problems, part), part);
    }
    CHECK(problems.size() == 6);
    problems.clear();
    const sim::GroupRules rules(in.files(), &problems);
    REQUIRE(rules.rules().size() == 1);
    CHECK(rules.rules()[0].name == "r6");
    for (const char* part : {"r1: it does not say who", "r2: it gives nothing", "r3: \"$none\"", "r4: \"height\"", "r5: the mod has no",
                             "r7: \"sets\" is not known"}) {
        CHECK_MESSAGE(says(problems, part), part);
    }
    // The folder is no part of the game's files, and no older mod's.
    CHECK_FALSE(in.files().exists("openbl/settings.txt"));
    write(in.mod / "openbl_mod.txt", "Mod { id a.mod made_for original format 1.7 }");
    CHECK(vfs::ModSettings(in.files()).groups().empty());
}

TEST_CASE("Group rules integration: who they are about, and what they change") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    TempDir tmp;
    const auto mod = tmp.path() / "mod";
    write(mod / "openbl_mod.txt", "Mod { id a.mod format 1.7 }");
    write(mod / "openbl/settings.txt", "Settings { on { type switch } much { type number min 0 max 5 default 3 } }");
    write(mod / "openbl/rules.txt",
          "Rules {\n"
          "leopold { who { template SOC_* } add { Strength 1 } at_most { Dexterity 1 } }\n"
          "vampires { who { kindred 1 } at_least { Celerity $much } }\n"
          "bosses { who { boss 1 } set { Wits 5 } }\n"
          "rated { who { kindred 0 has { Shield_of_Faith 4 } } set { Holy_Light 2 } }\n"
          "sometimes { who { template SOC_average } if on add { Security 2 } }\n"
          "here { who { template SOC_average map sp_soc_3 } chance 40 weapon item_w_deserteagle }\n"
          "}");
    const vfs::GameFileSystem files(*dir, {mod.string()});
    const sim::Rules game = sim::Rules::load(files);
    std::vector<vfs::ModFileProblem> problems;
    sim::GroupRules rules(files, &problems);
    CHECK(problems.empty());
    REQUIRE(rules.rules().size() == 6);
    const auto given = [&](const char* who) {
        const auto plain = sim::Character::from_template(game, who, 1);
        return std::pair(plain, rules.stats(game, {who, "npc_VHuman", "", "sm_hub_1", 3}, plain));
    };
    {
        const auto [plain, now] = given("SOC_average");
        CHECK(now.at("Strength") == std::min(plain.current("Strength") + 1, 5));
        CHECK_FALSE(now.contains("Celerity"));
        CHECK_FALSE(now.contains("Security"));
        CHECK_FALSE(now.contains("Holy_Light"));
    }
    CHECK(given("SOC_elite").second.at("Holy_Light") == 2);
    CHECK_FALSE(given("HunterSafeArea").second.contains("Strength"));
    // Bosses only where they are meant.
    {
        const auto now = given("BishopVick").second;
        CHECK_FALSE(now.contains("Celerity")); // He has 3 as it is.
        const auto about = [&](std::size_t rule) {
            const auto names = rules.about(rules.rules()[rule], game);
            return std::set<std::string>(names.begin(), names.end());
        };
        CHECK(about(0).contains("SOC_average"));
        CHECK_FALSE(about(0).contains("BishopVick"));
        CHECK_FALSE(about(1).contains("AndreiBlood"));
        CHECK(about(2).contains("Bach"));
        CHECK(about(2).contains("AndreiBlood"));
        CHECK_FALSE(about(3).contains("Bach"));
        CHECK(about(4) == std::set<std::string>{"SOC_average"}); // Whatever is set.
        CHECK_FALSE(about(2).empty());
        for (const auto& name : about(2)) {
            CHECK_FALSE(about(1).contains(name));
        }
    }
    auto settings = rules.settings();
    settings.set("a.mod", "on", "1");
    rules.set_settings(settings);
    {
        const auto [plain, now] = given("SOC_average");
        CHECK(now.at("Security") == std::max(plain.current("Security"), 0) + 2);
    }
    // Of a hundred some forty, the same ones each time.
    const auto plain = sim::Character::from_template(game, "SOC_average", 1);
    int armed = 0;
    for (int i = 0; i < 1000; ++i) {
        const sim::GroupRules::Npc npc{"SOC_average", "npc_VHuman", "", "sp_soc_3", i};
        const auto w = rules.weapons(game, npc, plain).first;
        CHECK(w == rules.weapons(game, npc, plain).first);
        armed += w == "item_w_deserteagle" ? 1 : 0;
    }
    CHECK(armed > 340);
    CHECK(armed < 460);
    CHECK(rules.weapons(game, {"SOC_average", "npc_VHuman", "", "sp_soc_1", 7}, plain).first.empty());
}

TEST_CASE("Group rules integration: the mod Hunters of Faith in a game, its settings changed, saved and loaded") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem plain(*dir), modded(*dir, {kHunters.string()});
    game::SessionOptions options{"Brujah", false, [](std::string_view) {}, {}};
    const auto shields = [](game::Session& s) {
        std::vector<int> out;
        for (const auto id : of(s.world(), "SOC_average")) {
            out.push_back(s.world().character(id)->current("Shield_of_Faith"));
        }
        return out;
    };
    const auto all = [](const std::vector<int>& v, int n) {
        return !v.empty() && std::all_of(v.begin(), v.end(), [&](int x) { return x == n; });
    };
    // One at a time: there is one Python.
    auto game = std::make_unique<game::Session>(modded, options);
    game::Session& s = *game;
    s.start("sp_soc_3");
    CHECK(all(shields(s), 2));
    const auto elite = of(s.world(), "SOC_elite");
    REQUIRE_FALSE(elite.empty());
    CHECK(s.world().character(elite[0])->current("Holy_Light") == 1);
    CHECK(s.world().character(elite[0])->current("Shield_of_Faith") == 5);
    // Scripts read them.
    CHECK(s.scripts().eval("__import__('vampire').ModSetting('openbl.hunters_of_faith', 'shield') + 1") == "3");
    CHECK(s.scripts().eval("__import__('vampire').ModSetting('openbl.hunters_of_faith', 'none') is None") == "1");

    // Changed while playing: at once, but not what something else has changed.
    const auto hunters = of(s.world(), "SOC_average");
    REQUIRE(hunters.size() >= 2);
    s.world().character(hunters[0])->set("Shield_of_Faith", 1);
    auto settings = s.mod_settings();
    settings.set("openbl.hunters_of_faith", "shield", "4");
    settings.set("openbl.hunters_of_faith", "light", "0");
    s.set_mod_settings(settings);
    CHECK(s.world().character(hunters[0])->current("Shield_of_Faith") == 1);
    CHECK(s.world().character(hunters[1])->current("Shield_of_Faith") == 4);
    CHECK(s.world().character(elite[0])->current("Holy_Light") == 0);
    s.world().character(hunters[0])->set("Shield_of_Faith", 4);
    const std::string save = s.save_game({0, 0});
    const auto load = [&](const vfs::GameFileSystem& files, const std::string& text) -> game::Session& {
        game.reset();
        game = std::make_unique<game::Session>(files, options);
        game->load_game(text);
        return *game;
    };
    {
        game::Session& standard = load(modded, save); // As the mod comes.
        CHECK(all(shields(standard), 2));
        CHECK(standard.world().character(elite[0])->current("Holy_Light") == 1);
    }
    options.mod_settings = settings;
    CHECK(all(shields(load(modded, save)), 4));
    options.mod_settings.reset();
    // Without the mod nothing of it is left or saved, and with it a save from before has it.
    game::Session& without = load(plain, save);
    CHECK(all(shields(without), -1));
    const std::string bare = without.save_game({0, 0});
    CHECK(bare.find("by_rules") == std::string::npos);
    CHECK(all(shields(load(modded, bare)), 2));
}
