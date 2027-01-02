#include "character_rules.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/dlg.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/game/dialogue.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_walk.hpp"
#include "openbl/game/session.hpp"
#include "openbl/script/python_host.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

using namespace openbl;

namespace {

// A dialogue record line: index, text, next, condition, action, Malkavian text.
std::string row(std::string_view index, std::string_view text, std::string_view next, std::string_view condition = {},
                std::string_view action = {}, std::string_view malk = {}) {
    std::string r;
    for (const std::string_view f : {index, text, text, next, condition, action}) {
        r += "{\t" + std::string(f) + "\t}";
    }
    for (int i = 0; i < 6; ++i) {
        r += "{\t}";
    }
    return r + "{\t" + std::string(malk) + "\t}\r\n";
}

std::vector<std::string> texts(const game::Dialogue& d) {
    std::vector<std::string> out;
    for (const auto& r : d.replies()) {
        out.push_back(r.text);
    }
    return out;
}

} // namespace

TEST_CASE("Dialogue: starting conditions, reply blocks, traits, links, auto-end") {
    const std::string dlg =
        row("1", "[surly]What'll it be?", "#", "", "G.Opened = 1") +
        row("2", "Plain reply.", "11") +
        row("3", "Only for Gangrel.", "11", "IsClan(pc, 'Gangrel')") +
        row("4", "Persuade.", "21", "Persuasion 2") +
        row("5", "Humble.", "11", "Humanity -5") +
        row("6", "Kind.", "11", "Humanity 7", "", "Malkavian words.") +
        row("7", "", "") + // An empty row is no line: the replies go on past it.
        row("8", "After the gap.", "0") +
        row("9", "", "", "", "", "Only a Malkavian's words.") + // Nor is one with no text in its first column.
        row("11", "Second line.", "#", "pc.SetCamera('Chunk2')") +
        row("12", "On to 21.", "21") +
        row("13", "Female only.", "0", "F_Seduction 0") +
        row("21", "Third line.", "#", "G.Said = G.Said + 1") +
        row("22", "(Auto-End)", "0", "", "G.Ended = 1") +
        row("31", "Once more.", "#") +
        row("32", "(Auto-Link)", "11") +
        row("41", "(Starting Condition)", "31", "npc.times_talked > 1") +
        row("42", "(Starting Condition)", "1", "npc.times_talked == 1");
    std::map<std::string, std::string, std::less<>> files{
        {"python/vamputil.py",
         "import __main__\n"
         "def IsClan(char, name):\n    return char.clan == 4 and name == 'Malkavian'\n"
         "def RandomLine(lines):\n    return lines[0]\n"}};
    script::PythonHost host([&](std::string_view p) -> std::optional<std::string> {
        const auto it = files.find(p);
        return it == files.end() ? std::nullopt : std::optional(it->second);
    }, [](std::string_view) {});
    const sim::Rules rules = test::character_rules();
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(
        R"({ "classname" "worldspawn" } { "classname" "npc_VPedestrian" "targetname" "doris" "dialogname" "x.dlg" })");
    sim::World world(bsp, &host);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Malkavian", 1));
    host.bind(&world);
    world.start();
    world.spawn_player();
    CHECK(world.entity(1)->talks());
    CHECK(world.entity(1)->can_use());

    game::Dialogue d(formats::parse_dlg(dlg), world, host, 1);
    REQUIRE(d.active());
    CHECK(d.npc_line() == 1);
    CHECK(d.npc_text() == "What'll it be?"); // Acting direction left out.
    // The line's action waits until the NPC has said it.
    CHECK(host.eval("G.Opened") == "0");
    d.npc_done_talking();
    CHECK(host.eval("G.Opened") == "1");
    d.npc_done_talking(); // Once.
    CHECK(host.eval("G.Opened") == "1");
    // Malkavian text where the record has one; the trait and Python conditions
    // filter; the reply after the empty row is offered, the rows with no
    // text of their own are not.
    CHECK(texts(d) == std::vector<std::string>{"Plain reply.", "Malkavian words.", "After the gap."});
    CHECK(d.replies()[0].kind == game::ReplyKind::Normal);

    CHECK_FALSE(world.take_camera_request());
    CHECK(d.picks() == 0);
    d.choose(0);
    CHECK(d.npc_line() == 11);
    CHECK(world.take_camera_request() == "Chunk2");
    CHECK(d.last_pick() == "Plain reply.");
    // The dialogue box's history takes the reply as given (AddHistory kind 3).
    CHECK(d.picks() == 1);
    CHECK(d.history_pick() == "Plain reply.");
    CHECK(texts(d) == std::vector<std::string>{"On to 21."}); // Not female.
    d.choose(0);
    CHECK(d.npc_line() == 21);
    CHECK(host.eval("G.Said") == "1");
    CHECK(d.waits()); // Its only reply is (Auto-End).
    CHECK(d.auto_ends()); // So the conversation is over as the line is given.
    d.continue_();
    CHECK_FALSE(d.active());
    CHECK(host.eval("G.Ended") == "1");
    CHECK(d.picks() == 3);
    CHECK(d.history_pick() == "...."); // An auto reply, as the client shows it.

    // Talking again: the second starting condition no longer holds.
    game::Dialogue again(formats::parse_dlg(dlg), world, host, 1);
    CHECK(again.serial() != d.serial()); // A new conversation: the history starts over.
    CHECK(again.picks() == 0);
    CHECK(again.npc_line() == 31);
    CHECK(again.waits());
    CHECK_FALSE(again.auto_ends()); // An (Auto-Link) leads on instead.
    again.continue_(); // (Auto-Link) to line 11.
    CHECK(again.npc_line() == 11);
    CHECK(world.entity(1)->value("times_talked") == "2");
}

// CDialog's line table and its replies (vampire.dll 0x100e5f38, 0x100e82d0).
TEST_CASE("Dialogue: replies run to the next NPC line, by their numbers, four at most") {
    const std::string dlg =
        row("1", "Well?", "#") +
        row("5", "Fifth.", "0") + // Out of its place in the file: by its number, the fourth line after 1.
        row("2", "Second.", "0") +
        row("3", "Third.", "0", "0") + // Its condition fails: passed over, and not counted.
        row("4", "Fourth.", "0") +
        row("6", "", "") +
        row("7", "Seventh.", "0") +
        row("8", "Eighth.", "0") + // The fifth that holds: one too many.
        row("11", "Next.", "#") +
        row("12", "Beyond.", "0");
    script::PythonHost host([](std::string_view) -> std::optional<std::string> { return std::nullopt; },
                            [](std::string_view) {});
    const sim::Rules rules = test::character_rules();
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(
        R"({ "classname" "worldspawn" } { "classname" "npc_VPedestrian" "targetname" "doris" "dialogname" "x.dlg" })");
    sim::World world(bsp, &host);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Malkavian", 1));
    host.bind(&world);
    world.start();
    world.spawn_player();
    game::Dialogue d(formats::parse_dlg(dlg), world, host, 1);
    REQUIRE(d.active());
    CHECK(texts(d) == std::vector<std::string>{"Second.", "Fourth.", "Fifth.", "Seventh."});
}

// Pick takes the link as the line whatever it leads to (vampire.dll
// 0x100e4bd0), and get finds it by its number alone (0x100e5690).
TEST_CASE("Dialogue: a reply can lead to a reply, its own too, for the replies after it") {
    const std::string dlg =
        row("1", "Which song?", "#") +
        row("2", "First.", "0") +
        row("3", "<More...>", "3", "asked()", "G.Picked = 1") + // Run as a statement when it is said.
        row("4", "Second.", "0") +
        row("5", "Third.", "77") + // To no line at all: the end.
        row("11", "Next.", "#") +
        row("12", "Beyond.", "0");
    script::PythonHost host([](std::string_view) -> std::optional<std::string> { return std::nullopt; },
                            [](std::string_view) {});
    const sim::Rules rules = test::character_rules();
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(
        R"({ "classname" "worldspawn" } { "classname" "npc_VPedestrian" "targetname" "dj" "dialogname" "x.dlg" })");
    sim::World world(bsp, &host);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Malkavian", 1));
    host.bind(&world);
    world.start();
    world.spawn_player();
    REQUIRE(host.exec("G.Asked = 0\ndef asked():\n    G.Asked = G.Asked + 1\n    return 1\n"));
    game::Dialogue d(formats::parse_dlg(dlg), world, host, 1);
    REQUIRE(d.active());
    REQUIRE(texts(d) == std::vector<std::string>{"First.", "<More...>", "Second.", "Third."});
    CHECK(host.eval("G.Asked") == "1");
    d.choose(1);
    REQUIRE(d.active());
    CHECK(d.npc_line() == 3);
    CHECK(d.npc_text() == "<More...>");
    CHECK(host.eval("G.Picked") == "1");
    CHECK(host.eval("G.Asked") == "2");
    CHECK(texts(d) == std::vector<std::string>{"Second.", "Third."}); // Up to the next NPC line.
    d.choose(1);
    CHECK_FALSE(d.active());
}

// CDialogDependency (vampire.dll 0x100e8fc0, 0x100e9290, 0x100e94e0,
// 0x100e9760), process_pc_line and ToStr (0x100e8520, 0x100ea5e0), the
// links as numbers (read_line_data) and the NPC line's dots (0x100e8060).
TEST_CASE("Dialogue: conditions, discipline replies, links and dots as the original reads them") {
    const std::string dlg =
        row("1", "Well?", "#") +
        row("2", "At seven.", "11", "Humanity 7") +    // At least 7: offered at 7.
        row("3", "Below seven.", "0", "Humanity -7") + // "-N" is below N: not at 7.
        row("4", "Below eight.", "0", "Humanity -8") +
        row("5", "Both Python.", "0", "1 == 1 & 2 == 2") + // Two Python sides: the second overwrites, no stat: false.
        row("11", "Next.", "#") +
        row("12", "Right side.", "21", "1 == 0 | 2 == 2") + // '|' with two Python sides: the right one alone.
        row("13", "Left side.", "0", "1 == 1 | 2 == 0") +
        row("14", "Feat at most.", "0", "Persuasion -5") + // Plain: only "at least" gets the feat's font.
        row("15", "Feat at least.", "0", "Persuasion 0") +
        row("21", "Third.", "#") +
        row("22", "Mind.", "31", "Auspex 1") +            // A discipline reply.
        row("23", "Random.", "RandomLine([31])") +        // A script link reads as 0: it ends.
        row("31", ". . . and so . . . on", "#") +
        row("32", "(Auo-Link)", "0");                     // No auto-link: offered as written.
    script::PythonHost host([](std::string_view) -> std::optional<std::string> { return std::nullopt; },
                            [](std::string_view) {});
    sim::Rules rules = test::character_rules();
    formats::FeatDef persuasion;
    persuasion.internal_name = "Persuasion";
    rules.feats = {persuasion};
    for (formats::StatCategory& category : rules.stats) {
        for (formats::StatDef& s : category.stats) {
            if (s.internal_name == "Auspex") {
                s.fields.emplace_back("Snd_ActivateUI", "Disciplines/Auspex/Activate.wav");
            }
        }
    }
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(
        R"({ "classname" "worldspawn" } { "classname" "npc_VPedestrian" "targetname" "doris" "dialogname" "x.dlg" })");
    sim::World world(bsp, &host);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Malkavian", 1));
    host.bind(&world);
    world.start();
    world.spawn_player();
    sim::Character& pc = *world.player()->character();
    REQUIRE(pc.current("Humanity") == 7);
    REQUIRE(pc.current("Auspex") == 1);
    REQUIRE(pc.current("BloodPool") == 8);

    game::Dialogue d(formats::parse_dlg(dlg), world, host, 1);
    REQUIRE(d.active());
    CHECK(texts(d) == std::vector<std::string>{"At seven.", "Below eight."});
    d.choose(0);
    REQUIRE(d.npc_line() == 11);
    CHECK(texts(d) == std::vector<std::string>{"Right side.", "Feat at most.", "Feat at least."});
    CHECK(d.replies()[1].kind == game::ReplyKind::Normal);
    CHECK(d.replies()[2].kind == game::ReplyKind::Persuasion);
    d.choose(0);
    REQUIRE(d.npc_line() == 21);
    // A blood drop (the font's glyph 0x7f) and two spaces before the text.
    REQUIRE(d.replies().size() == 2);
    CHECK(d.replies()[0].text == std::string("\x7f  Mind."));
    CHECK(d.replies()[0].blood == 1);
    // Picked: a blood point, and the discipline's sound from the NPC.
    const std::size_t sounds = world.sounds().size();
    d.choose(0);
    CHECK(pc.current("BloodPool") == 7);
    CHECK(world.sounds().size() == sounds + 1);
    REQUIRE(d.npc_line() == 31);
    CHECK(d.npc_text() == "... and so ... on");
    CHECK(texts(d) == std::vector<std::string>{"(Auo-Link)"});

    // The script link: the conversation ends.
    game::Dialogue again(formats::parse_dlg(dlg), world, host, 1);
    again.choose(0);
    again.choose(0);
    REQUIRE(again.npc_line() == 21);
    again.choose(1);
    CHECK_FALSE(again.active());
}

// The voice letter (vampire.dll 0x100e15c0): the Malkavian column's 'n',
// else the plain 'e'; nothing to fall back on.
TEST_CASE("Dialogue: a Malkavian hears _col_n where the line has a Malkavian text") {
    const std::string dlg = row("1", "Hello.", "#", "", "", "Hello, moon child.") + row("2", "Next.", "11") +
                            row("11", "Plain.", "#") + row("12", "Bye.", "0");
    script::PythonHost host([](std::string_view) -> std::optional<std::string> { return std::nullopt; },
                            [](std::string_view) {});
    const sim::Rules rules = test::character_rules();
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(
        R"({ "classname" "worldspawn" } { "classname" "npc_VPedestrian" "targetname" "doris" "dialogname" "x.dlg" })");
    sim::World world(bsp, &host);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Malkavian", 1));
    host.bind(&world);
    world.start();
    world.spawn_player();
    game::Dialogue d(formats::parse_dlg(dlg), world, host, 1, "sound/character/dlg/x");
    CHECK(d.npc_text() == "Hello, moon child.");
    CHECK(d.voice_files() == std::vector<std::string>{"sound/character/dlg/x/line1_col_n.mp3"});
    d.choose(0);
    CHECK(d.voice_files() == std::vector<std::string>{"sound/character/dlg/x/line11_col_e.mp3"});
}

TEST_CASE("Dialogue: the Santa Monica diner as the original shows it to a Gangrel") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sm_diner_1");
    session.advance(0.1);
    sim::World& world = session.world();

    // Doris: her opening, a Gangrel's reply and the goodbye (her line 6,
    // after the empty row 5: footage of the original shows it as reply 2),
    // and the next line.
    REQUIRE(session.start_dialogue(world.find_by_name("Doris").front()));
    game::Dialogue* d = session.dialogue();
    CHECK(d->npc_text() == "What'll it be?");
    CHECK(texts(*d) == std::vector<std::string>{"Your walls are crawling with rats. Did you know that?",
                                                "My guess, you don't serve my kind here. Goodbye."});
    // Her voice: the first of the line's files the game has (a male player: column e).
    const auto voices = d->voice_files();
    REQUIRE_FALSE(voices.empty());
    CHECK(voices.front() == "sound/character/dlg/santa monica/doris/line1_col_e.mp3");
    CHECK(fs.exists(voices.front()));
    d->choose(0);
    CHECK(d->last_pick_number() == 1);
    CHECK(d->npc_text() == "You the health inspector?");
    CHECK(texts(*d) == std::vector<std::string>{"Yes, I am.", "Naw. Just having a little fun. Alright, I'm done here."});
    d->end();
    CHECK_FALSE(session.dialogue());

    // The killer: replies picked by the stats of a new character. He turns
    // from his map facing (66) to the player at 450 degrees a second, the
    // first tenth of a second at once.
    const sim::EntityId killer = world.find_by_name("Killer").front();
    CHECK(world.entity(killer)->yaw() == doctest::Approx(66.0f));
    REQUIRE(session.start_dialogue(killer));
    {
        const auto from = world.entity(killer)->origin();
        const auto to = world.player()->feet();
        const float want = std::atan2(to[1] - from[1], to[0] - from[0]) * 57.29578f;
        auto off = [&] {
            const float d = std::fmod(want - world.entity(killer)->yaw() + 540.0f, 360.0f) - 180.0f;
            return std::abs(d);
        };
        const float start = std::abs(std::fmod(want - 66.0f + 540.0f, 360.0f) - 180.0f);
        REQUIRE(start > 45.0f);
        CHECK(off() == doctest::Approx(start - 45.0f).epsilon(0.001));
        session.advance(0.05);
        CHECK(off() == doctest::Approx(std::max(start - 67.5f, 0.0f)).epsilon(0.001));
        session.advance(1.0);
        CHECK(off() < 0.01f);
        CHECK(world.entity(killer)->origin() == from); // Turned where he stands.
    }
    d = session.dialogue();
    CHECK(d->npc_text() == "Something I can help you with?");
    CHECK(texts(*d) == std::vector<std::string>{"Uh. . . Chilly out there tonight.", "So, how you doing?",
                                                "Umm. . . Do you like Santa Monica?", "No. Nothing."});
    d->choose(0);
    CHECK(d->npc_text() == "I guess.");
    CHECK(texts(*d) == std::vector<std::string>{"You seem preoccupied; you OK?", "How are you doing?",
                                                "Are you waiting for someone? You're not eating.",
                                                "I'll leave you alone."});
    d->choose(0);
    CHECK(d->npc_text() == "I don't see how that's any business of yours.");
    CHECK(d->last_pick() == "You seem preoccupied; you OK?");
    CHECK(fs.exists(d->voice_files().front()));
}

TEST_CASE("Dialogue: a female player hears Doris's other recording") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session her(fs, {"Gangrel", true, [](std::string_view) {}, {}});
    her.start("sm_diner_1");
    her.advance(0.1);
    REQUIRE(her.start_dialogue(her.world().find_by_name("Doris").front()));
    CHECK(her.dialogue()->npc_text() == "What'll it be, honey?");
    CHECK(her.dialogue()->voice_files().front() == "sound/character/dlg/santa monica/doris/line1_col_f.mp3");
    CHECK(fs.exists(her.dialogue()->voice_files().front()));
}

// The original's script cells: conditions split at '|' then '&', statements
// at ';' and '&', curly quotes made straight; OneOfSet shows one of a set.
// vampire.dll's rules (CallEventScript 0x100e4f30, CDialogDependency::Parse
// 0x100e8fc0, ParseDep 0x100e9290): an action cut at its first ';', else
// its first '&', each piece one statement; a condition split once, at '|'
// else '&', a side a stat test by its first word (the rest ignored) or
// Python; a ';' in a condition fails.
TEST_CASE("Dialogue: compound conditions, joined statements, curly quotes, OneOfSet") {
    // The line, and its replies in three lots (a line offers four at most).
    // The statements in the NPC line's condition column, run as it is given.
    const std::string line =
        row("1", "Line.", "#", "G.A = 1; G.B = 2 & G.C = 3; G.Q = \x93yes\x94 & pc.BumpStat(\x93" "Computer\x94, 9)");
    const std::string start = row("41", "(Starting Condition)", "1", "1");
    const std::string dlg = line +
        row("2", "Both.", "0", "Humanity 1 & G.A == 1") +
        row("3", "Either.", "0", "G.A == 5 | G.A == 1") +
        row("4", "Neither.", "0", "G.A == 5 | G.B == 5 & G.A == 1") +
        row("5", "Curly.", "0", "G.Q == \x93yes\x94") + start;
    const std::string second = line +
        row("6", "One.", "0", "OneOfSet(1, 3)") +
        row("7", "Two.", "0", "OneOfSet(2, 3)") +
        row("8", "Three.", "0", "OneOfSet(3, 3)") +
        row("9", "Feat.", "0", "pc.CalcFeat(\"Strength\") >= 0") +
        row("10", "Bad feat.", "0", "pc.CalcFeat(\"Nonsense\") >= 0") + start;
    const std::string third = line +
        row("12", "Tail ignored.", "0", "Humanity 1 and G.A == 9") +
        row("13", "Semicolon.", "0", "G.A == 1; G.Q == 'yes'") +
        row("14", "At most.", "0", "Humanity -1") +
        row("15", "No number.", "0", "Humanity >= 99") + start;
    std::map<std::string, std::string, std::less<>> files{{"python/vamputil.py", "import __main__\n"}};
    script::PythonHost host([&](std::string_view p) -> std::optional<std::string> {
        const auto it = files.find(p);
        return it == files.end() ? std::nullopt : std::optional(it->second);
    }, [](std::string_view) {});
    const sim::Rules rules = test::character_rules();
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(
        R"({ "classname" "worldspawn" } { "classname" "npc_VPedestrian" "targetname" "doris" "dialogname" "x.dlg" })");
    sim::World world(bsp, &host);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Malkavian", 1));
    host.bind(&world);
    world.start();
    world.spawn_player();
    game::Dialogue d(formats::parse_dlg(dlg), world, host, 1);
    REQUIRE(d.active());
    CHECK(host.eval("G.A") == "1");
    CHECK(host.eval("G.B") == "0"); // "G.B = 2 & G.C = 3" ran whole: a syntax error.
    CHECK(host.eval("G.C") == "0");
    CHECK(host.eval("G.Q") == "yes");
    CHECK(world.player()->character()->current("Computer") == 5); // Raised a point a step, up to 5.
    CHECK(texts(d) == std::vector<std::string>{"Both.", "Either.", "Curly."});
    d.end();
    {
        game::Dialogue next(formats::parse_dlg(second), world, host, 1);
        REQUIRE(next.active());
        const auto shown = texts(next);
        REQUIRE(shown.size() == 2);
        CHECK((shown[0] == "One." || shown[0] == "Two." || shown[0] == "Three.")); // One of the set.
        CHECK(shown[1] == "Feat.");
    }
    {
        game::Dialogue last(formats::parse_dlg(third), world, host, 1);
        REQUIRE(last.active());
        // "No number.": atoi(">=") is 0, at least 0.
        CHECK(texts(last) == std::vector<std::string>{"Tail ignored.", "No number."});
    }
}

// The diner's talkers: the phone silenced on load (WillTalk 0), Doris's
// OnDialogEnd story function, a conversation an NPC starts.
TEST_CASE("Dialogue integration: WillTalk, OnDialogBegin and End, StartPlayerDialog on sm_diner_1") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sm_diner_1");
    session.advance(0.1);
    sim::World& world = session.world();
    const sim::EntityId phone = world.find_by_name("SMphone").front();
    CHECK_FALSE(world.entity(phone)->talks()); // OnMapLoad: WillTalk 0.
    CHECK_FALSE(session.start_dialogue(phone));
    world.queue_input("SMphone", "WillTalk", "1", 0.0, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.1);
    CHECK(world.entity(phone)->talks());

    // Doris starts talking (StartPlayerDialog): the conversation begins at
    // the next advance; when it ends, her OnDialogEnd runs the level script's
    // dorisDialog().
    session.scripts().exec(std::string("def dorisDialog():") + '\n' + "    G.Doris_Ended = G.Doris_Ended + 1" + '\n');
    session.scripts().exec("G.Doris_Ended = 0");
    const sim::EntityId doris = world.find_by_name("Doris").front();
    world.queue_input("Doris", "StartPlayerDialog", "128", 0.0, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.1);
    REQUIRE(session.dialogue());
    CHECK(session.dialogue()->npc() == doris);
    CHECK(session.dialogue()->npc_text() == "What'll it be?");
    session.dialogue()->end();
    CHECK_FALSE(session.dialogue());
    session.advance(0.1);
    CHECK(session.scripts().eval("G.Doris_Ended") == "1");
    // Silenced, the Killer starts none.
    world.queue_input("Killer", "WillTalk", "0", 0.0, sim::kNoEntity, sim::kNoEntity);
    world.queue_input("Killer", "StartPlayerDialogRemote", "", 0.05, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.1);
    session.advance(0.1);
    CHECK_FALSE(session.dialogue());
}

// Prelude II's goth girl: her script, which cannot be interrupted, asks her
// to talk as its action ends (OnEndSequence, StartPlayerDialogRemote), its
// post-idle still to play.
TEST_CASE("Dialogue integration: asked to talk by the map as an uninterruptible script's action ends, an NPC turns to "
          "the player; talked to by use it stays as the script has it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    for (const bool asked : {true, false}) {
        CAPTURE(asked);
        game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
        session.start("sm_diner_1");
        session.advance(0.1);
        sim::World& world = session.world();
        const sim::EntityId id = world.find_by_name("Killer").front();
        auto* killer = dynamic_cast<sim::Npc*>(world.entity(id));
        REQUIRE(killer);
        const sim::EntityId script = world.create({{"classname", "scripted_sequence"},
                                                   {"targetname", "rise"},
                                                   {"m_iszEntity", "Killer"},
                                                   {"m_iszPlay", "wave"},
                                                   {"m_iszPostIdle", "rest"},
                                                   {"spawnflags", "96"}});
        world.queue_input("rise", "BeginSequence", "", 0.0, sim::kNoEntity, sim::kNoEntity);
        session.advance(0.1);
        REQUIRE(killer->script() == script);
        killer->set_script(script, sim::ScriptState::PostIdle); // (As the program's update reports it.)
        const float before = killer->yaw();
        if (asked) {
            world.queue_input("Killer", "StartPlayerDialogRemote", "", 0.0, sim::kNoEntity, sim::kNoEntity);
        } else {
            REQUIRE(session.start_dialogue(id));
        }
        for (int i = 0; i < 20; ++i) {
            session.advance(0.05);
        }
        REQUIRE(session.dialogue());
        CHECK(session.dialogue()->npc() == id);
        if (asked) {
            CHECK(killer->script() == sim::kNoEntity);
            const auto from = killer->position();
            const auto to = world.player()->feet();
            const float want = std::atan2(to[1] - from[1], to[0] - from[0]) * 57.29578f;
            CHECK(std::abs(std::remainder(want - before, 360.0f)) > 45.0f);
            CHECK(std::abs(std::remainder(want - killer->yaw(), 360.0f)) < 0.01f);
        } else {
            CHECK(killer->script() == script);
            CHECK(killer->yaw() == before);
        }
    }
}

TEST_CASE("Dialogue integration: an NPC starting a conversation walks up to the player first") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.set_walk_ups(true);
    session.start("sm_diner_1");
    session.advance(0.1);
    sim::World& world = session.world();
    const sim::EntityId doris = world.find_by_name("Doris").front();
    sim::Entity& e = *world.entity(doris);
    sim::Player& player = *world.player();
    // (The cook shares the space behind the counter with her, in the way:
    // put him out of it, by the patrons.)
    const sim::EntityId cook = world.find_by_name("cook").front();
    world.entity(cook)->place(world, {350.0f, 150.0f, 9.0f}, 0.0f);
    // The player across the diner from her.
    const formats::Vec3 at = e.position();
    const auto graph = game::NavGraph::load(fs, "sm_diner_1");
    REQUIRE(graph);
    float far = 0;
    std::vector<formats::Vec3> spots; // Where the player can stand, with a way to her.
    for (const float yaw : {0.0f, 90.0f, 180.0f, 270.0f, 45.0f, 135.0f, 225.0f, 315.0f}) {
        for (float r = 450.0f; r >= 250.0f; r -= 50.0f) {
            const float a = yaw / 57.29578f;
            const formats::Vec3 to{at[0] + r * std::cos(a), at[1] + r * std::sin(a), at[2]};
            if (graph->path(world, doris, at, to).size() > 0 && player.teleport(world, to)) {
                spots.push_back(player.feet());
                far = far == 0 ? r : far;
            }
        }
    }
    REQUIRE(far > 0);
    REQUIRE(player.teleport(world, spots.front()));
    const formats::Vec3 stood = player.feet();
    // StartPlayerDialog with no distance: she walks up, and talks once there.
    world.queue_input("Doris", "StartPlayerDialog", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.1);
    CHECK_FALSE(session.dialogue());
    REQUIRE(session.approach());
    CHECK(session.approach()->npc == doris);
    // Her path's tolerance: half a human hull (13) and DIST:DIALOG (160).
    const float reach = session.approach_reach();
    CHECK(reach == doctest::Approx(173.0f));
    // Her goal is where the player stood as she set off. OpenBL's: the
    // player goes elsewhere, farther from it than her reach, and she goes
    // after them (the original's goes on to the spot, GOALTYPE_LOCATION).
    const formats::Vec3 goal = session.approach()->goal;
    CHECK(std::hypot(goal[0] - stood[0], goal[1] - stood[1]) < 0.01f);
    const auto apart = [](const formats::Vec3& p, const formats::Vec3& q) { return std::hypot(p[0] - q[0], p[1] - q[1]); };
    const formats::Vec3* away = nullptr;
    for (const formats::Vec3& s : spots) {
        if (apart(s, goal) > 2.0f * reach + 50.0f && apart(s, at) > reach + 50.0f && (!away || apart(s, goal) > apart(*away, goal))) {
            away = &s;
        }
    }
    REQUIRE(away);
    REQUIRE(player.teleport(world, *away));
    game::NpcActions actions(fs);
    game::NpcWalk walk;
    // As the program drives it: no way there, or there, and the conversation
    // begins (not seconds later, by the stall: the walk stops within half a
    // unit past the reach).
    float t = 0.0f, arrived = -1.0f;
    for (int i = 0; i < 60 * 20 && !session.dialogue(); ++i) {
        t += 1.0f / 60.0f;
        if (session.approach()) {
            const auto there = game::npc_walk_to(world, actions, &*graph, e, walk, session.approach()->goal,
                                                 "ACT_RUN_RELAXED", session.approach_reach(), t, 1.0f / 60.0f);
            if (!there || *there) {
                if (there && arrived < 0) {
                    arrived = t;
                }
                session.end_approach();
            }
        }
        actions.update(world, t);
        session.advance(1.0 / 60.0);
    }
    REQUIRE(session.dialogue());
    CHECK((arrived < 0 || std::abs(arrived - t) < 1e-4f)); // No later than it got there.
    CHECK(session.dialogue()->npc() == doris);
    const formats::Vec3 now = e.position();
    MESSAGE("set off " << far << " units away, talked from " << apart(now, goal) << " of the goal after " << t
                       << " s, the player " << apart(now, player.feet()) << " away");
    CHECK(apart(now, player.feet()) <= reach + 1.0f); // Where the player is now.
    CHECK(t > 0.5f);
    CHECK_FALSE(session.approach());
    session.dialogue()->end();
    // The Remote one talks from where it stands.
    world.queue_input("Doris", "StartPlayerDialogRemote", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    player.teleport(world, {at[0] + 600.0f, at[1], at[2]});
    session.advance(0.1);
    REQUIRE(session.dialogue());
    session.dialogue()->end();
    // One that gets no nearer talks from where it stands, kApproachStall
    // seconds on (OpenBL's).
    formats::Vec3 apart_from = spots.front();
    for (const formats::Vec3& s : spots) {
        if (apart(s, now) > apart(apart_from, now)) {
            apart_from = s;
        }
    }
    REQUIRE(apart(apart_from, now) > reach + 50.0f);
    REQUIRE(player.teleport(world, apart_from));
    world.queue_input("Doris", "StartPlayerDialog", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.1);
    REQUIRE(session.approach());
    double waited = 0;
    while (!session.dialogue() && waited < 10.0) {
        session.advance(0.1);
        waited += 0.1;
    }
    CHECK(session.dialogue());
    CHECK(waited == doctest::Approx(game::Session::kApproachStall).epsilon(0.1));
    session.dialogue()->end();
    // With no way to a player out of sight (far under the diner, as Prelude
    // II's nurse is asked with them 2,048 units below her) nothing
    // begins: she asks again, for where the player is then, and with them
    // back on her floor she sets off as if just asked.
    player.teleport(world, {at[0], at[1], at[2] - 2048.0f});
    world.queue_input("Doris", "StartPlayerDialog", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.1);
    for (int i = 0; i < 5; ++i) {
        REQUIRE(session.approach());
        session.approach_blocked();
        session.advance(0.1);
        CHECK_FALSE(session.dialogue());
    }
    REQUIRE(player.teleport(world, *away));
    REQUIRE(session.approach());
    session.approach_blocked(); // (Seen from where she stands, she talks at once: OpenBL's.)
    CHECK((session.dialogue() || apart(session.approach()->goal, player.feet()) < 0.01f));
    if (session.dialogue()) {
        session.dialogue()->end();
    }
    // Never back: she talks all the same, kApproachStall on (OpenBL's).
    player.teleport(world, {at[0], at[1], at[2] - 2048.0f});
    session.advance(0.1);
    world.queue_input("Doris", "StartPlayerDialog", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.1);
    waited = 0;
    while (!session.dialogue() && waited < 10.0) {
        session.approach_blocked();
        session.advance(0.1);
        waited += 0.1;
    }
    CHECK(session.dialogue());
    CHECK(waited == doctest::Approx(game::Session::kApproachStall).epsilon(0.1));
}

// The Grout mansion's gate: MingStartDialog (OnMapLoad) puts the player by
// the gate and, 2 s in, sends Ming Xiao, as Nines, StartPlayerDialog 9999
// from the top of the path, some 380 units up it. He walks down to them
// before he talks.
TEST_CASE("Dialogue integration: Nines walks down the Grout mansion's path to the player before he talks") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.set_walk_ups(true);
    session.start("la_malkavian_1");
    sim::World& world = session.world();
    const sim::EntityId nines = world.find_by_name("MingXiao2").front();
    for (int i = 0; i < 25 && !session.approach() && !session.dialogue(); ++i) {
        session.advance(0.1);
    }
    REQUIRE_FALSE(session.dialogue());
    REQUIRE(session.approach());
    CHECK(session.approach()->npc == nines);
    const auto graph = game::NavGraph::load(fs, "la_malkavian_1");
    REQUIRE(graph);
    sim::Entity& e = *world.entity(nines);
    const formats::Vec3 goal = session.approach()->goal;
    const float reach = session.approach_reach();
    // The player stands inside the monster clip across the gate: the graph
    // finds them all the same (NavGraph::clear).
    CHECK(graph->path(world, nines, e.position(), goal).size() > 0);
    game::NpcActions actions(fs);
    game::NpcWalk walk;
    float t = 0.0f;
    bool lost = false;
    for (int i = 0; i < 60 * 30 && !session.dialogue(); ++i) {
        t += 1.0f / 60.0f;
        if (session.approach()) {
            const auto there = game::npc_walk_to(world, actions, &*graph, e, walk, session.approach()->goal,
                                                 "ACT_RUN_RELAXED", session.approach_reach(), t, 1.0f / 60.0f);
            if (!there || *there) {
                lost = !there;
                session.end_approach();
            }
        }
        actions.update(world, t);
        session.advance(1.0 / 60.0);
    }
    REQUIRE(session.dialogue());
    CHECK_FALSE(lost); // Arrived, not given up on.
    const formats::Vec3 now = e.position();
    CHECK(std::hypot(now[0] - goal[0], now[1] - goal[1]) <= reach + 1.0f); // Down the path, by the player.
    CHECK(t > 1.0f);
}

// The motel's upper floor before the endgame: Skelter-force_dialog_trigger
// sends Damsel StartPlayerDialog, and she is hidden until the Anarchs are
// there (docs/formats/dialogue.md#talkers-inputs-and-outputs).
TEST_CASE("Dialogue integration: a hidden NPC starts no conversation (hw_luckystar_1's Damsel)") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("hw_luckystar_1");
    session.advance(0.1);
    sim::World& world = session.world();
    const sim::EntityId damsel = world.find_by_name("Damsel").front();
    REQUIRE(world.entity(damsel)->hidden()); // StartHidden; G.Story_State 0.
    CHECK(world.entity(damsel)->talks());
    REQUIRE(world.find_by_name("Skelter-force_dialog_trigger").size() == 1);
    // Into the trigger, a slice of the corridor outside Nines' room.
    REQUIRE(world.player()->teleport(world, {-596.0f, -2813.0f, 26.0f}));
    world.update_touches(); // As the game does after the player moves.
    for (int i = 0; i < 10; ++i) {
        session.advance(0.1);
    }
    CHECK(world.find_by_name("Skelter-force_dialog_trigger").empty()); // Touched: it killed itself.
    CHECK_FALSE(session.dialogue());
    CHECK_FALSE(session.approach());
    // Shown, she talks.
    world.queue_input("Damsel", "ScriptUnhide", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    world.queue_input("Damsel", "StartPlayerDialog", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.1);
    REQUIRE(session.dialogue());
    CHECK(session.dialogue()->npc() == damsel);
    session.dialogue()->end();
    session.advance(0.1);
    // Hidden in the step she asked in: none.
    world.queue_input("Damsel", "StartPlayerDialogRemote", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    world.queue_input("Damsel", "ScriptHide", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.1);
    session.advance(0.1);
    CHECK_FALSE(session.dialogue());
}

TEST_CASE("Dialogue integration: an NPC starts no conversation it would not hold now, nor one sent it while "
          "busy with a discipline") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("hw_luckystar_1");
    session.advance(0.1);
    sim::World& world = session.world();
    const sim::EntityId damsel = world.find_by_name("Damsel").front();
    world.queue_input("Damsel", "ScriptUnhide", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.1);
    // Afraid of the player as it begins (TASK_START_PLAYER_DIALOG asks
    // CanTalk, 0x102a4e98): none, and the request is gone.
    world.entity(damsel)->set_value("player_reaction", "D_FR");
    world.queue_input("Damsel", "StartPlayerDialogRemote", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.1);
    session.advance(0.1);
    CHECK_FALSE(session.dialogue());
    world.entity(damsel)->set_value("player_reaction", "D_NU");
    session.advance(0.1);
    CHECK_FALSE(session.dialogue());
    // Fighting, and still at it a think later: none.
    world.perception().set_fighting(damsel, true);
    world.queue_input("Damsel", "StartPlayerDialogRemote", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    for (int i = 0; i < 10; ++i) {
        session.advance(0.05);
    }
    CHECK_FALSE(session.dialogue());
    world.perception().set_fighting(damsel, false);
    session.advance(0.1);
    CHECK_FALSE(session.dialogue());
    // Busy with a discipline when it is sent (0x1029efc3): dropped.
    world.set_npc_busy_with_discipline([&](sim::EntityId id) { return id == damsel; });
    world.queue_input("Damsel", "StartPlayerDialogRemote", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.1);
    world.set_npc_busy_with_discipline({});
    session.advance(0.1);
    CHECK_FALSE(session.dialogue());
    // Willing: it talks, asked as its last enemy dies too (its fight is
    // over at its next think, when the conversation's schedule runs).
    world.perception().set_fighting(damsel, true);
    world.queue_input("Damsel", "StartPlayerDialogRemote", "", 0.0, sim::kNoEntity, sim::kNoEntity);
    session.advance(0.03);
    CHECK_FALSE(session.dialogue());
    world.perception().set_fighting(damsel, false);
    session.advance(0.03);
    REQUIRE(session.dialogue());
    CHECK(session.dialogue()->npc() == damsel);
}

TEST_CASE("Dialogue: the opening line: starting conditions, usescript, line 1, the first line") {
    std::map<std::string, std::string, std::less<>> files{{"python/vamputil.py", "import __main__\n"}};
    script::PythonHost host([&](std::string_view p) -> std::optional<std::string> {
        const auto it = files.find(p);
        return it == files.end() ? std::nullopt : std::optional(it->second);
    }, [](std::string_view) {});
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(
        R"({ "classname" "worldspawn" } { "classname" "npc_VChangBrosClaw" "targetname" "Chang" "dialogname" "x.dlg" })");
    sim::World world(bsp, &host);
    host.bind(&world);
    world.start();
    // The Chang brothers' file has no starting conditions at all.
    const std::string plain = row("1", "Kindred!", "#") + row("2", "What?", "11") + row("11", "Leave.", "#") +
                              row("12", "(Auto-End)", "0");
    game::Dialogue chang(formats::parse_dlg(plain), world, host, 1);
    REQUIRE(chang.active());
    CHECK(chang.npc_line() == 1);
    CHECK(chang.npc_text() == "Kindred!");
    // One whose conditions all fail opens there too.
    const std::string failing = plain + row("21", "(Starting Condition)", "11", "npc.times_talked > 5");
    game::Dialogue again(formats::parse_dlg(failing), world, host, 1);
    CHECK(again.npc_line() == 1);
    // With no line 1, the table's first line (Acquire, 0x100e07c4): Lu
    // Fang's and Trip's line 1 are only a direction, so they open on 2.
    const std::string none = row("1", "[walks off]", "#") + row("11", "Leave.", "#") + row("12", "(Auto-End)", "0") +
                             row("21", "(Starting Condition)", "11", "npc.times_talked > 5");
    game::Dialogue first(formats::parse_dlg(none), world, host, 1);
    REQUIRE(first.active());
    CHECK(first.npc_line() == 11);
    // A starting condition naming a line there is not is passed over for
    // the next ("invalid starting conditions", 0x100e0d29).
    const std::string missing = plain + row("21", "(Starting Condition)", "141", "1") +
                                row("22", "(Starting Condition)", "11", "1");
    game::Dialogue next(formats::parse_dlg(missing), world, host, 1);
    CHECK(next.npc_line() == 11);
    // None holding: the NPC's usescript gives the line (the blood dolls').
    world.entity(1)->set_value("usescript", "5 + 6");
    game::Dialogue scripted(formats::parse_dlg(failing), world, host, 1);
    CHECK(scripted.npc_line() == 11);
}

TEST_CASE("Dialogue: a silenced talker keeps its dialogue file and its count") {
    std::map<std::string, std::string, std::less<>> files{{"python/vamputil.py", "import __main__\n"}};
    script::PythonHost host([&](std::string_view p) -> std::optional<std::string> {
        const auto it = files.find(p);
        return it == files.end() ? std::nullopt : std::optional(it->second);
    }, [](std::string_view) {});
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(
        R"({ "classname" "worldspawn" } { "classname" "npc_VPedestrian" "targetname" "doris" "dialogname" "x.dlg" })");
    sim::World world(bsp, &host);
    host.bind(&world);
    world.start();
    world.queue_input("doris", "WillTalk", "", 0.0, sim::kNoEntity, sim::kNoEntity); // No number: silenced.
    world.advance(0.1);
    CHECK_FALSE(world.entity(1)->talks());
    CHECK(world.entity(1)->has_dialogue());
    host.set_entity("npc", 1);
    CHECK(host.eval("npc.times_talked") == "0");
    world.queue_input("doris", "WillTalk", "1", 0.0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    CHECK(world.entity(1)->talks());
}

TEST_CASE("Malkavian whispers: held for the NPC line, timed to its voice; at once outside a conversation; for Malkavians alone") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    // Line 21 is the Santa Monica killer's "My work is done..." (its voice
    // is there); line 9001 has none. The whispers as killer.dlg and cal.dlg
    // write them (curly quotes and all).
    // One whispered by the line's condition column (run as it is given)
    // comes with that line; one by its action (run once it has been said),
    // with the next. Every shipped Whisper is in an action column.
    const std::string dlg = row("21", "My work is done.", "#", "Whisper(\"Danger\")", "Whisper(\x93" "Crying\x94)") +
                            row("22", "Next.", "9001") + row("23", "", "") + row("9001", "No voice.", "#") +
                            row("9002", "Bye.", "0") + row("9003", "", "") +
                            row("41", "(Starting Condition)", "21", "1");
    // vamputil's Whisper, as shipped.
    std::map<std::string, std::string, std::less<>> files{
        {"python/vamputil.py",
         "import __main__\ndef Whisper(soundfile):\n    from __main__ import pc\n    pc.Whisper(soundfile)\n"}};
    script::PythonHost host([&](std::string_view p) -> std::optional<std::string> {
        const auto it = files.find(p);
        return it == files.end() ? std::nullopt : std::optional(it->second);
    }, [](std::string_view) {});
    const sim::Rules rules = sim::Rules::load(fs);
    const auto whispers =[](const sim::World& world, std::string_view folder) {
        std::vector<sim::Sound> out;
        for (const auto& [id, sound] : world.sounds()) {
            if (sound.path.starts_with(folder)) {
                out.push_back(sound);
            }
        }
        return out;
    };
    for (const std::string clan : {"Player_Malkavian", "Player_Brujah"}) {
        INFO(clan);
        const bool malkavian = clan == "Player_Malkavian";
        formats::BspFile bsp;
        bsp.entity_pairs = formats::parse_bsp_entity_pairs(
            R"({ "classname" "worldspawn" } { "classname" "npc_VPedestrian" "targetname" "killer" "dialogname" "x.dlg" })");
        sim::World world(bsp, &host);
        world.set_files(&fs);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, clan, 1));
        host.bind(&world);
        world.start();
        sim::Player& player = world.spawn_player();
        {
            game::Dialogue d(formats::parse_dlg(dlg), world, host, 1, "sound/character/dlg/santa monica/killer");
            REQUIRE(d.active());
            CHECK(player.talking());
            const double said = world.time();
            const double seconds = world.sound_file("character/dlg/santa monica/killer/line21_col_e.mp3")->seconds;
            REQUIRE(seconds > 1.0);
            // Not yet: half a second before the line's voice ends.
            world.advance(seconds - 0.5 - 0.1);
            CHECK(whispers(world, "whispers/").empty());
            world.advance(0.2);
            const auto heard = whispers(world, "whispers/danger/");
            CHECK(heard.size() == (malkavian ? 1u : 0u));
            if (malkavian && !heard.empty()) {
                CHECK(heard[0].source == player.id());
                CHECK(heard[0].soundlevel == 0);
                CHECK(heard[0].volume == 1.0f);
                CHECK(heard[0].start == doctest::Approx(said + seconds - 0.5).epsilon(0.05));
            }
            // Said: its action holds Crying for the next line, which has no
            // voice: a tenth of a second on.
            d.npc_done_talking();
            CHECK(whispers(world, "whispers/crying/").empty());
            d.choose(0);
            CHECK(d.npc_line() == 9001);
            world.advance(0.05);
            CHECK(whispers(world, "whispers/crying/").empty());
            world.advance(0.1);
            CHECK(whispers(world, "whispers/crying/").size() == (malkavian ? 1u : 0u));
            d.choose(0);
            CHECK_FALSE(d.active());
            CHECK_FALSE(player.talking());
        }
        // Outside a conversation it plays at once.
        world.queue_input("!player", "Whisper", "Threat", 0, sim::kNoEntity, sim::kNoEntity);
        world.advance(0.01);
        CHECK(whispers(world, "whispers/threat/").size() == (malkavian ? 1u : 0u));
        // A category with no files plays nothing.
        CHECK(player.whisper(world, "nonsense") == 0);
        host.bind(nullptr);
    }
}

TEST_CASE("PlayDialogFile: the NPC says the file on its voice, from its eyes, cutting its last line short") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    // Every file the scripts name outright is there (some build the name:
    // Yukie's, Spicoli's, the Mandarin's line by number).
    for (const char* path :
         {R"(\Character\dlg\Main Characters\Heather\line901_col_e.mp3)",
          R"(\Character\dlg\Main Characters\Heather\line911_col_e.mp3)",
          R"(\Character\dlg\Main Characters\Heather\line931_col_e.mp3)",
          "Character/dlg/Chinatown/mandarin/line181_col_e.mp3", "Character/dlg/Chinatown/mandarin/line181_col_f.mp3",
          "Character/dlg/Chinatown/mandarin/line171_col_e.mp3", "Character/dlg/Chinatown/mandarin/line171_col_f.mp3",
          R"(Character\dlg\Giovanni\Victor\line191_col_e.mp3)", "Character/dlg/MAIN CHARACTERS/nines/line691_col_e.mp3",
          R"(Character\dlg\MAIN CHARACTERS\BACH\line91_col_e.mp3)",
          "Character/dlg/MAIN CHARACTERS/jack_tutorial/line251_col_e.mp3",
          "Character/dlg/Downtown LA/prince2/line1278_col_e.mp3"}) {
        INFO(std::string(path));
        CHECK(fs.read("sound/" + formats::normalize_game_path(path)));
    }
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sm_diner_1");
    session.advance(0.1);
    sim::World& world = session.world();
    const sim::EntityId doris = world.find_by_name("Doris").front();
    CHECK(world.voice(doris) == 0);
    // As the scripts write it: a backslash first, any case.
    session.scripts().exec(
        R"(__main__.FindEntityByName('Doris').PlayDialogFile('\Character\dlg\Santa Monica\Doris\line101_col_e.mp3'))");
    session.advance(0.05);
    const sim::SoundId first = world.voice(doris);
    REQUIRE(first != 0);
    const sim::Sound& s = world.sounds().at(first);
    CHECK(s.source == doris);
    CHECK(s.soundlevel == 80);
    CHECK(s.volume == 1.0f);
    CHECK(s.pitch == 1.0f);
    REQUIRE(s.end);
    CHECK(*s.end - s.start > 0.5); // The file's length.
    const formats::Vec3 at = world.sound_position(s), feet = world.entity(doris)->position();
    CHECK(at[2] == doctest::Approx(feet[2] + 64.0f));
    // The next line cuts it short; "sound/" before it is dropped.
    world.queue_input("Doris", "PlayDialogFile", "sound/character/dlg/santa monica/doris/line111_col_e.mp3", 0.0,
                      sim::kNoEntity, sim::kNoEntity);
    session.advance(0.05);
    const sim::SoundId second = world.voice(doris);
    REQUIRE(second != 0);
    CHECK(second != first);
    CHECK_FALSE(world.sound_playing(first));
    CHECK(world.sounds().at(second).path == "character/dlg/santa monica/doris/line111_col_e.mp3");
    // Over once said.
    session.advance(*world.sounds().at(second).end - world.time() + 0.1);
    CHECK(world.voice(doris) == 0);
}

TEST_CASE("Line speakers: the actor whose speak event names the line, found by name as the scene finds it") {
    // Johnny's line 151 (ch_glaze_1): the Mandarin says it, Johnny ellipses.mp3.
    const formats::VcdScene scene = formats::parse_vcd(R"(
actor "Mandarin"
{
  channel "Speech"
  {
    event speak "NPC Line"
    {
      time 0.000000 3.240635
      param "character/dlg/chinatown/johnny/line151_col_e.wav"
    }
  }
}
actor "Johnny"
{
  channel "Speech"
  {
    event speak "NPC Line"
    {
      time 0.000000 1.000000
      param "character/dlg/ellipses.mp3"
    }
  }
}
)");
    // The scene names the .wav; the game plays the .mp3, any case.
    const formats::VcdActor* said = game::line_speaker(scene, "sound/character/dlg/Chinatown/Johnny/line151_col_e.mp3");
    REQUIRE(said);
    CHECK(said->name == "Mandarin");
    CHECK_FALSE(game::line_speaker(scene, "sound/character/dlg/chinatown/johnny/line161_col_e.mp3"));

    std::map<std::string, std::string, std::less<>> files{{"python/vamputil.py", "import __main__\n"}};
    script::PythonHost host([&](std::string_view p) -> std::optional<std::string> {
        const auto it = files.find(p);
        return it == files.end() ? std::nullopt : std::optional(it->second);
    }, [](std::string_view) {});
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"({ "classname" "worldspawn" }
        { "classname" "npc_VHumanCombatant" "targetname" "Johnny" "dialogname" "dlg/Chinatown/Johnny.dlg" }
        { "classname" "npc_VHumanCombatant" "targetname" "Mandarin" }
        { "classname" "npc_VNewscaster" "targetname" "newscaster" }
        { "classname" "npc_VPedestrian" "targetname" "prostitute_1" "dialogname" "dlg/Generic/Prostitute.dlg" })");
    sim::World world(bsp, &host);
    host.bind(&world);
    world.start();
    const sim::EntityId johnny = world.find_by_name("Johnny").front();
    const sim::EntityId mandarin = world.find_by_name("Mandarin").front();
    const sim::EntityId newscaster = world.find_by_name("newscaster").front();
    const sim::EntityId prostitute = world.find_by_name("prostitute_1").front();
    CHECK(game::line_speaker_entity(world, "Mandarin", johnny) == mandarin);
    CHECK(game::line_speaker_entity(world, "Johnny", johnny) == johnny);
    // FindEntityByName: case aside, a trailing '*' any ending.
    CHECK(game::line_speaker_entity(world, "Newscaster", johnny) == newscaster);
    CHECK(game::line_speaker_entity(world, "mand*", johnny) == mandarin);
    // The talker's own names, and none.
    CHECK(game::line_speaker_entity(world, "!dialogpartner", mandarin) == mandarin);
    CHECK(game::line_speaker_entity(world, "!target1", mandarin) == mandarin);
    CHECK(game::line_speaker_entity(world, "", johnny) == johnny);
    // A name no entity has (the prostitutes' scenes): the talker, OpenBL's.
    CHECK(game::line_speaker_entity(world, "Prostitute", prostitute) == prostitute);
}

TEST_CASE("Line speakers integration: the Mandarin says Johnny's lines to him, Doris her own") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto speaker = [&](const std::string& voice) -> std::string {
        const std::string stem = voice.substr(0, voice.rfind('.'));
        const auto data = fs.read(stem + ".vcd");
        REQUIRE(data);
        const formats::VcdScene scene =
            formats::parse_vcd({reinterpret_cast<const char*>(data->data()), data->size()});
        const formats::VcdActor* a = game::line_speaker(scene, voice);
        return a ? a->name : std::string();
    };
    for (const int line : {151, 161, 171, 181}) {
        INFO(line);
        CHECK(speaker("sound/character/dlg/chinatown/johnny/line" + std::to_string(line) + "_col_e.mp3") ==
              "Mandarin");
    }
    CHECK(speaker("sound/character/dlg/chinatown/johnny/line11_col_e.mp3") == "Johnny");
    CHECK(speaker("sound/character/dlg/santa monica/doris/line11_col_e.mp3") == "Doris");
}

// The Glaze's end (ch_glaze_1): Johnny's OnDeath runs SetJohnnyQuest(),
// which ends Dragon's Tail where Zhao's 21 began it, and has the Mandarin
// start talking 1.2 s later (StartPlayerDialogRemote). His first talk
// opens on 51; "Who are you?" leads to 61, whose action, run once he has
// said it, begins Come into My Parlor.
TEST_CASE("Glaze integration: Johnny's death ends Dragon's Tail, the Mandarin's talk after it begins his quest") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("ch_glaze_1");
    session.advance(0.1);
    sim::World& world = session.world();
    sim::Player& player = *world.player();
    REQUIRE(player.set_quest(world, "Johnny", 1)); // Zhao's 21.
    world.take_infobars();
    const sim::EntityId johnny = world.find_by_name("Johnny").front();
    const sim::EntityId mandarin = world.find_by_name("Mandarin").front();

    REQUIRE(world.kill_npc(johnny, player.id()));
    for (int i = 0; i < 60 && !session.dialogue(); ++i) {
        session.advance(0.05);
    }
    CHECK(player.quest_state("Johnny") == 3);
    std::vector<std::string> told;
    for (const auto& m : world.take_infobars()) {
        told.push_back(m.text);
    }
    MESSAGE("told: " << told.size());
    CHECK(std::find(told.begin(), told.end(), "Quest Log Updated") != told.end());
    CHECK(std::find(told.begin(), told.end(), "Quest Complete") != told.end());

    REQUIRE(session.dialogue());
    game::Dialogue& talk = *session.dialogue();
    CHECK(talk.npc() == mandarin);
    CHECK(talk.npc_line() == 51);
    REQUIRE(talk.replies().size() == 2);
    CHECK(talk.replies()[0].text == "Who are you?");
    talk.choose(0);
    CHECK(talk.npc_line() == 61);
    CHECK(player.quest_state("Mandarin") == 0); // Not until he has said it.
    // 61's only reply is (Auto-End): the conversation closes as it is given
    // (the program continues it at once), running 61's action as it goes.
    REQUIRE(talk.auto_ends());
    talk.continue_();
    CHECK(player.quest_state("Mandarin") == 1);
    CHECK(session.scripts().eval("G.Mandarin_Fu") == "1");
    told.clear();
    for (const auto& m : world.take_infobars()) {
        told.push_back(m.text);
    }
    CHECK(std::find(told.begin(), told.end(), "Quest Log Updated") != told.end());
}

TEST_CASE("A taxi's driver is found from beside the car, a solid one too") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    for (const bool solid : {false, true}) {
        CAPTURE(solid);
        auto bsp = formats::parse_bsp(*fs.read("maps/sm_hub_2.bsp"));
        // The Unofficial Patch's taxis are solid, where the game's are not.
        auto pairs = bsp.entity_pairs;
        for (auto& e : pairs) {
            const bool taxi = std::any_of(e.begin(), e.end(), [](const auto& kv) { return kv.second == "taxi"; });
            for (auto& [key, value] : e) {
                if (solid && taxi && key == "solid") {
                    value = "6";
                }
            }
        }
        bsp.set_entities(std::move(pairs));
        sim::World w(bsp);
        w.set_files(&fs);
        w.load_prop_collision(fs);
        w.start();
        const sim::Player& p = w.spawn_player();
        w.advance(0.1);
        const sim::Entity& driver = *w.entity(w.find_by_name("Caine").front());
        const formats::Vec3 at = driver.position();
        const float yaw = driver.yaw() * 3.14159265f / 180.0f;
        // From `side` units to the driver's left, looking at the chest.
        const auto found = [&](float side) {
            const formats::Vec3 eye{at[0] - std::sin(yaw) * side, at[1] + std::cos(yaw) * side, at[2] + 64.0f};
            const formats::Vec3 d{at[0] - eye[0], at[1] - eye[1], at[2] + 46.0f - eye[2]};
            const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            return w.use_target(p.id(), eye, {d[0] / l, d[1] / l, d[2] / l}) == driver.id();
        };
        CHECK(found(46.0f));
        CHECK(found(60.0f));
        if (solid) {
            CHECK_FALSE(found(-80.0f)); // Not through the whole car.
        }
    }
}
