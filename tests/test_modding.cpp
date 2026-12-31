#include "openbl/formats/dlg.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/kv_patch.hpp"
#include "openbl/game/dialogue.hpp"
#include "openbl/modding/dialogue.hpp"
#include "openbl/modding/mod_check.hpp"
#include "openbl/modding/mod_patches.hpp"
#include "openbl/modding/project.hpp"
#include "openbl/modding/templates.hpp"
#include "openbl/sim/character.hpp"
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
    for (const char* name : {"example_clan", "example_discipline", "hunters_of_faith", "spoils_of_the_hunt"}) {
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
    write(mod / "patches/maps/sm_pawnshop_1.ent",
          "{\n\"#\" \"99999\"\n\"skin\" \"1\"\n}\n{\n\"#\" \"0\"\n\"skyname\" \"faulty_sky\"\n}\n"
          "{\n\"+\" \"thing\"\n\"classname\" \"prop_dynamic\"\n\"model\" \"models/faulty/none.mdl\"\n\"origin\" \"0 0 0\"\n"
          "\"OnUser1\" \"nobody_here,Kill,,0,-1\"\n\"OnUser2\" \"!player,Kill,,0,-1\"\n\"parentname\" \"nothing_here\"\n}\n");
    write(mod / "openbl/settings.txt", "Settings { a { type slider } }");
    write(mod / "openbl/rules.txt",
          "Rules { one { who { template SOC_elite map nowhere_1 } set { Strenght 1 } weapon item_w_none }\n"
          "two { who { template Nobody_Of_That_Name } set { Strength 1 } } three { set { Strength 1 } } }");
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
    expect(Error, "patches/maps/sm_pawnshop_1.ent", "99999");
    expect(Error, "patches/maps/sm_pawnshop_1.ent", "faulty_skyrt.vmt");
    expect(Error, "patches/maps/sm_pawnshop_1.ent", "no model models/faulty/none.mdl");
    expect(Warning, "patches/maps/sm_pawnshop_1.ent", "\"nobody_here\", which names nothing");
    expect(Warning, "patches/maps/sm_pawnshop_1.ent", "\"nothing_here\" names nothing");
    CHECK(std::none_of(found.begin(), found.end(), [](const Finding& f) { return has(f.message, "!player"); }));
    expect(Error, "openbl/settings.txt", "\"slider\"", 1);
    expect(Error, "openbl/rules.txt", "one: there is no stat \"Strenght\"", 1);
    expect(Error, "openbl/rules.txt", "one: there is no weapon \"item_w_none\"");
    expect(Warning, "openbl/rules.txt", "one: there is no map \"nowhere_1\"");
    expect(Warning, "openbl/rules.txt", "two: it fits nobody", 2);
    expect(Error, "openbl/rules.txt", "three: it does not say who", 2);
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

TEST_CASE("A mod's models, pictures, effects and sounds are found, and the files its tables name") {
    using modding::ModProject;
    using Kind = ModProject::Kind;
    CHECK(ModProject::kind_of("models/a/b.mdl") == Kind::Model);
    CHECK(ModProject::kind_of("materials/a.vmt") == Kind::Material);
    CHECK(ModProject::kind_of("materials/a.tth") == Kind::Texture);
    CHECK_FALSE(ModProject::kind_of("materials/a.ttz")); // Half of the one above.
    CHECK(ModProject::kind_of("particles/a.txt") == Kind::Particle);
    CHECK(ModProject::kind_of("particles/a.tga") == Kind::Texture);
    CHECK(ModProject::kind_of("sound/a.mp3") == Kind::Sound);
    CHECK(ModProject::edited(Kind::Script));
    CHECK_FALSE(ModProject::edited(Kind::Model));
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    using State = ModProject::State;
    TempDir tmp;
    const auto folder = modding::create_mod(tmp.path(), {"look", "Look", "", "", {}});
    ModProject p(*dir, tmp.path(), "look");
    // As the game's tables write them.
    CHECK(p.named_file("models/weapons/katana/info/i_katana.mdl") == "models/weapons/katana/info/i_katana.mdl");
    CHECK(p.named_file("Weapons\\Melee\\Katana\\Swish_1.wav") == "sound/weapons/melee/katana/swish_1.wav");
    CHECK(p.named_file("hud/Disciplines/Animalism_Sel") == "materials/hud/disciplines/animalism_sel.vmt");
    CHECK(p.named_file("D_Presence_Daze_Emitter") == "particles/d_presence_daze_emitter.txt");
    CHECK(p.named_file("Katana").empty());
    CHECK(p.named_file("").empty());
    CHECK(p.named_file("wood/malk\x94 \x93").empty()); // No UTF-8.
    // Put in the mod's folder by another program: there once it is read again.
    const auto state_of = [&](const std::string& path) {
        const auto files = p.files();
        const auto it = std::find_if(files.begin(), files.end(), [&](const auto& f) { return f.path == path; });
        return it == files.end() ? std::optional<State>() : std::optional(it->state);
    };
    CHECK(state_of("models/weapons/katana/info/i_katana.mdl") == State::Game);
    CHECK_FALSE(state_of("particles/mine.txt"));
    write(folder / "particles/mine.txt", "Particle { size 1 }");
    write(folder / "particles/d_presence_daze_emitter.txt", "Particle { size 1 }");
    CHECK_FALSE(p.with().exists("particles/mine.txt"));
    p.read_again();
    CHECK(p.with().exists("particles/mine.txt"));
    CHECK(state_of("particles/mine.txt") == State::New);
    CHECK(state_of("particles/d_presence_daze_emitter.txt") == State::Whole);
    std::filesystem::remove(folder / "particles/mine.txt");
    CHECK_FALSE(state_of("particles/mine.txt"));
}

TEST_CASE("New things for a mod from templates: each is there, and the checker finds nothing wrong") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    namespace m = modding;
    TempDir tmp;
    const auto mods = tmp.path() / "mods";
    m::create_mod(mods, {"my.mod", "My mod", "", "", {}});
    m::ModProject p(*dir, mods, "my.mod");
    CHECK(m::suggested_id(p, "Swift death") == "My_Mod_Swift_Death");
    const auto c = m::template_choices(p);
    CHECK(c.clans.size() == 7);
    CHECK(c.powers.size() == 20);
    CHECK(c.questions.size() == 6);

    m::NewDiscipline self;
    self.id = "My_Ward";
    self.name = "Ward";
    self.help = "Hard to hurt, \"they say\".";
    self.changes = {{"Automatic_Soak_Successes", 1}, {"Wits", -1}};
    self.clans = {"Player_Brujah"};
    self.blood = 2;
    CHECK(m::add_discipline(p, self).files.front() == "vdata/system/stats.txt");
    CHECK_THROWS(m::add_discipline(p, self)); // Taken.
    m::NewDiscipline aimed;
    aimed.id = "My_Hex";
    aimed.name = "Hex";
    aimed.aimed = true;
    aimed.powers = {"Dominate_Trance", "Thaumaturgy_Purge"};
    m::add_discipline(p, aimed);

    m::NewClan clan;
    clan.id = "My_Kin";
    clan.name = "Kin";
    clan.description = "Nobody knows them.";
    clan.like = "Player_Tremere";
    clan.disciplines = {"My_Ward", "Celerity", "My_Hex"};
    clan.changes = {{"Sneaking", 1}, {"Frenzy_Check_Mod", -1}};
    clan.attributes = "Mental_Physical_Social";
    clan.questions = {"Stealth", "Ranged", "Unarmed"};
    m::add_clan(p, clan);
    m::NewHistory history;
    history.id = "My_Past";
    history.name = "Past";
    history.clans = {"Player_My_Kin", "Player_Ventrue"};
    history.female = false;
    history.changes = {{"Strength", 1}};
    m::add_history(p, history);
    m::add_feat(p, {"My_Feat", "Feat", "", {"Strength", "Wits"}, "Mental"});
    CHECK(m::add_item(p, {"My_Blade", "Blade", "Sharp.", "item_w_katana", 300, "Trip"}).name == "item_w_my_blade");
    CHECK(m::add_item(p, {"My_Note", "Note", "Read me.", "item_g_bach_journal", 0, ""}).name == "item_g_my_note");
    CHECK_THROWS(m::add_item(p, {"My_Note", "Note", "", "item_g_bach_journal", 0, ""}));
    m::add_quest(p, {"My_Quest", "A quest", "downtown", {{"Begin.", "incomplete", 0, 0}, {"Done.", "success", 2, 50}}});
    CHECK_THROWS(m::add_quest(p, {"bad id", "A quest", "downtown", {{"Begin."}}}));
    CHECK_THROWS(m::add_quest(p, {"Nowhere", "A quest", "main", {{"Begin."}}})); // No page of the log.

    // Of the tables of the game, only patches.
    for (const auto& f : p.files()) {
        CHECK_MESSAGE(f.state != m::ModProject::State::Whole, f.path);
    }
    for (const Finding& f : modding::check_mod(*dir, mods, "my.mod")) {
        CHECK_MESSAGE(false, f.path << ": " << f.message);
    }
    const vfs::GameFileSystem files(*dir, {(mods / "my.mod").string()});
    CHECK(files.read("cfg/autoexec.cfg"));
    const sim::Rules rules = sim::Rules::load(files);
    REQUIRE(rules.stat("My_Ward"));
    CHECK(rules.stat("My_Ward")->help_text == "Hard to hurt, \"they say\".");
    REQUIRE(rules.discipline_power("My_Hex", 2));
    CHECK(rules.discipline_power("My_Hex", 2)->internal_name == "My_Hex_2");
    CHECK(rules.weapon_kind("item_w_my_blade") == "item_w_katana");
    REQUIRE(rules.quest("My_Quest"));
    CHECK(rules.quest("My_Quest")->region == "downtown");
    CHECK(rules.quest("My_Quest")->states.size() == 2);

    sim::Character kin = sim::Character::from_template(rules, "Player_My_Kin", 1);
    CHECK(kin.current("My_Ward") == 1);
    CHECK(kin.current("Thaumaturgy") < 1);
    REQUIRE(rules.histories.back().internal_name == "My_Past");
    const int past = static_cast<int>(rules.histories.size()) - 1;
    CHECK(kin.history_allowed(past));
    CHECK_FALSE(sim::Character::from_template(rules, "Player_My_Kin", 0).history_allowed(past));
    CHECK_FALSE(sim::Character::from_template(rules, "Player_Brujah", 1).history_allowed(past));
    const int strength = kin.trait("Strength").value_or(0);
    kin.set_history(past);
    CHECK(kin.trait("Strength").value_or(0) == strength + 1);
}

TEST_CASE("A dialogue as a tree: whose the replies are, and changes that keep it so") {
    using namespace modding;
    // 13 is no line, so 14 is still a reply of 11's; 31's have no room.
    auto lines = formats::parse_dlg("{1}{Hello.}{Hello.}{#}{}{}\r\n{2}{Hi.}{Hi.}{11}{}{}\r\n"
                                    "{11}{Well?}{Well?}{#}{}{}\r\n{12}{Yes.}{Yes.}{31}{}{}\r\n{13}{[click]}{}{1}{}{}\r\n"
                                    "{14}{(Auto-End)}{(Auto-End)}{31}{}{}\r\n{31}{So.}{So.}{#}{}{}\r\n{32}{Bye.}{Bye.}{0}{}{}\r\n"
                                    "{33}{Go on.}{Go on.}{1}{}{}\r\n{34}{(Starting Condition)}{}{11}{G.x == 1}{}\r\n"
                                    "{35}{(Starting Condition)}{}{1}{}{}\r\n")
                     .lines;
    const auto texts = [&](const std::vector<std::size_t>& of) {
        std::string out;
        for (const std::size_t i : of) {
            out += lines[i].index + " " + lines[i].male_text + ";";
        }
        return out;
    };
    DialogueTree t = tree_of(lines);
    REQUIRE(t.npc.size() == 3);
    CHECK(texts(t.find(11)->replies) == "12 Yes.;14 (Auto-End);");
    CHECK(texts(t.find(11)->from) == "34 (Starting Condition);2 Hi.;");
    CHECK(texts(t.find(31)->from) == "12 Yes.;"); // An (Auto-End)'s link is not followed.
    CHECK(texts(t.starts) == "34 (Starting Condition);35 (Starting Condition);");
    CHECK_THROWS(add_reply(lines, 31));

    // Behind the last; where there is no number behind, the rest close up.
    CHECK(lines[add_reply(lines, 11)].index == "15");
    lines[lines.size() - 1].index = "30";
    const std::size_t r = add_reply(lines, 11);
    lines[r].male_text = "Last.";
    t = tree_of(lines);
    CHECK(texts(t.find(11)->replies) == "12 Yes.;13 (Auto-End);14 New reply.;15 Last.;");
    // Up and down among its own.
    CHECK(lines[move_line(lines, r, true)].male_text == "Last.");
    t = tree_of(lines);
    CHECK(texts(t.find(11)->replies) == "12 Yes.;13 (Auto-End);14 Last.;15 New reply.;");
    CHECK(move_line(lines, t.find(11)->replies.front(), true) == t.find(11)->replies.front());
    CHECK(texts({move_line(lines, t.starts[1], true)}) == "34 (Starting Condition);");
    CHECK(lines[tree_of(lines).starts[0]].next == "1");

    // Another line of the NPC's, and another start, cut nobody's replies.
    const std::string start = lines[add_start(lines)].index;
    CHECK(start == "36");
    CHECK(lines[add_npc_line(lines)].index == "41");
    CHECK(lines[add_reply(lines, 41)].index == "42");
    CHECK(lines[add_start(lines)].index == "37");
    // A line goes with its replies, which are not left to the one before.
    remove_line(lines, tree_of(lines).find(11)->line);
    t = tree_of(lines);
    CHECK_FALSE(t.find(11));
    CHECK(texts(t.find(1)->replies) == "2 Hi.;");
    // Written and read, it is the same.
    const auto again = formats::parse_dlg(formats::write_dlg(lines));
    REQUIRE(again.lines.size() == lines.size());
    CHECK(formats::diff_dlg(formats::write_dlg(lines), formats::write_dlg(again.lines)).patch.empty());
    DialogueLines none;
    CHECK(none[add_npc_line(none)].index == "1");
}

TEST_CASE("Dialogue integration: every dialogue of the game changed, saved as a patch and read again") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    using namespace modding;
    using State = ModProject::State;
    TempDir tmp;
    create_mod(tmp.path(), {"talk", "Talk", "", "", {}});
    ModProject p(*dir, tmp.path(), "talk");
    int files = 0;
    for (const auto& f : p.files()) {
        if (f.kind != ModProject::Kind::Dialogue) {
            continue;
        }
        ++files;
        INFO(f.path);
        auto lines = formats::parse_dlg(*p.text(f.path)).lines;
        CHECK(p.save_dialogue(f.path, lines).state == State::Game); // As it was: nothing written.
        const std::size_t fresh = add_npc_line(lines);
        const int number = number_of(lines[fresh]);
        lines[add_reply(lines, number)].male_text = "Changed.";
        const auto saved = p.save_dialogue(f.path, lines);
        CHECK_MESSAGE(saved.state == State::Patched, saved.note);
        const auto now = formats::parse_dlg(*p.text(f.path)).lines;
        const auto t = tree_of(now);
        REQUIRE(t.find(number));
        REQUIRE(t.find(number)->replies.size() == 1);
        CHECK(now[t.find(number)->replies[0]].male_text == "Changed.");
        CHECK(t.npc.size() == tree_of(lines).npc.size());
    }
    CHECK(files > 100);
    const std::string doris = "dlg/santa monica/doris.dlg";
    CHECK(p.exists(voice_path(doris, 11, 'e')));
    p.revert(doris);
    CHECK(p.state(doris) == State::Game);
    // One of the mod's own.
    DialogueLines mine;
    add_npc_line(mine);
    CHECK(p.save_dialogue("dlg/mine.dlg", mine).state == State::New);
    mine[0].male_text = "Changed.";
    CHECK(p.save_dialogue("dlg/mine.dlg", mine).state == State::New);
    CHECK(formats::parse_dlg(*p.text("dlg/mine.dlg")).lines.at(0).male_text == "Changed.");
}

TEST_CASE("Conditions that are not read as they stand are told") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const auto rules = sim::Rules::load(vfs::GameFileSystem(*dir));
    const auto trap = [&](const char* c) { return game::Dialogue::condition_trap(rules, c); };
    for (const char* fine : {"", "Humanity 5", "Humanity -5", "F_Seduction 4", "G.x == 1", "Persuasion 5 & G.x == 1", "G.x == 1 | Haggle 3",
                             "G.x == 1 and G.y == 2", "Seduction 7 & not pc.IsMale()"}) {
        CHECK_MESSAGE(trap(fine).empty(), fine << ": " << trap(fine));
    }
    CHECK(has(trap("Seduction 4 and not IsMale(pc)"), "behind \"seduction 4\" is left out"));
    CHECK(has(trap("Haggle 3; pc.CurrentMoney() >= 100"), "left out"));
    CHECK(has(trap("Humanity >= 5"), "at least 0"));
    CHECK(has(trap("G.x == 1 & G.y == 2"), "never holds"));
    CHECK(has(trap("G.x == 1 | G.y == 2"), "before the first |"));
}

TEST_CASE("Sharing a mod: its details, and no copies of what is below it") {
    TempDir tmp;
    const auto root = tmp.path() / "game", mods = tmp.path() / "mods";
    write(root / "Vampire" / "vdata" / "a.txt", "the game's");
    write(root / "Vampire" / "vdata" / "b.txt", "the game's");
    formats::write_vpk(root / "Vampire" / "pack000.vpk", {});
    const auto dir = modding::create_mod(mods, {"me.mod", "Mine", "", "", {}});
    modding::ModProject project(root, mods, "me.mod");
    project.set_details({"Mine \"too\"", "1.10", "Someone", "What it does"});
    const auto info = vfs::read_mod(dir);
    CHECK(info.problem == "");
    CHECK(info.name == "Mine 'too'");
    CHECK(info.version == "1.10");
    CHECK(info.author == "Someone");
    CHECK(info.description == "What it does");
    CHECK(project.details().version == "1.10");
    CHECK_THROWS(project.set_details({"x", "one", "", ""}));
    CHECK(vfs::read_mod(dir).name == "Mine 'too'");

    write(dir / "vdata" / "a.txt", "the game's");
    write(dir / "vdata" / "B.txt", "the mod's.");
    const auto shared = modding::pack_to_share(root, mods, "me.mod", tmp.path() / "out");
    CHECK(shared.packed.file.filename() == "me.mod-1.10.zip");
    CHECK(shared.copies == std::vector<std::string>{"vdata/a.txt"});
    CHECK(shared.packed.files == 2);
}
