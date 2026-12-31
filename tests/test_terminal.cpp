#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/terminal.hpp"
#include "openbl/game/session.hpp"
#include "openbl/game/terminal.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <span>
#include <ranges>
#include <string>
#include <vector>

using namespace openbl;

namespace {

// strings.txt's Hacking_Strings, as shipped.
std::vector<std::string> hacking_strings() {
    return {"Press CTRL-C to use the Hacking feat",
            "Changed to menu",
            "Available Menus",
            "Available Commands",
            "no commands",
            "Invalid command",
            "Type 'list' to get the available commands",
            "Type 'help' for assistance",
            "Type 'list' to get the available menus and commands.",
            "Menu names are listed in brackets. Type the name of a menu to switch to that menu.",
            "Command names are listed after menu names. Type the name of a command to run that command.",
            "Different menus have different available commands.",
            "Password:",
            "A password is required to enter subdirectory",
            "Password Required",
            "PASSWORD FAILED",
            "Password Succeeded",
            "home",
            "[Press 'ENTER' to continue]",
            "Password accepted: <%s>. Entering menu ",
            "Help Information",
            "Press 'ENTER' to go back",
            "From:",
            "Subject:",
            "[n]ext",
            "[p]rev",
            "[d]elete",
            "[m]enu",
            "[q]uit",
            "Email for ",
            "email",
            "You have %d email messages, %d unread",
            "Type 'quit' to exit",
            "quit",
            "help",
            "list",
            "email",
            "Difficulty: ",
            "Skill too low to make hack attempt at difficulty: ",
            "Password accepted: <%s>. Entering email.",
            "Making hack attempt at skill: ",
            "Current Menu",
            "Type Menu or Command",
            "Home Menu",
            "Menu",
            "%d total emails, choose %d...%d",
            "%s or %s for more emails",
            "%s to exit:   "};
}

bool shows(const game::Terminal& t, std::string_view text) {
    const auto lines = t.screen();
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(text) != std::string::npos; });
}

void line(game::Terminal& t, std::string_view text) {
    t.type(text);
    t.enter();
}

constexpr const char* kTerminal = R"(TerminalDefinition
{
	"brackets"		"{}"
	"email_username"	"suckhead"
	"email_password"	"sunrise"
	LogonScreen
	{
		"line0"		"LaCroix Foundation"
		"line1"		"Secure Intranet"
	}
	Email
	{
		"subject"	"A reminder"
		"sender"	"LaCroix"
		"body"		"Mercurio will contact you when you arrive in Santa Monica."
		"runscript"	"G.Read_Email = 1"
	}
	Email
	{
		"subject"	"Later"
		"sender"	"a friend"
		"body"		"Not yet."
		"dependency"	"G.Story_State >= 99"
	}
	Email
	{
		"subject"	"Spam"
		"sender"	"Hung Low"
		"body"		"Buy now."
		"autodelete"	"1"
	}
	SubDir
	{
		"name"		"Reports"
		"password"	"griff"
		"difficulty"	"4"
		"description"	"Cainite Observation"
		Function
		{
			"name"		"open"
			"description"	"Open the door"
			"runtext"	"The door is open."
			"trigger"	"2"
		}
	}
})";

} // namespace

TEST_CASE("Terminals: a terminal file's logon, emails, menus and commands") {
    const auto def = formats::parse_terminal(formats::parse_keyvalues(kTerminal));
    CHECK(def.email_username == "suckhead");
    CHECK(def.email_password == "sunrise");
    CHECK(def.logon == std::vector<std::string>{"LaCroix Foundation", "Secure Intranet"});
    REQUIRE(def.emails.size() == 3);
    CHECK(def.emails[0].runscript == "G.Read_Email = 1");
    CHECK(def.emails[2].autodelete);
    REQUIRE(def.menus.size() == 1);
    CHECK(def.menus[0].difficulty == 4);
    REQUIRE(def.menus[0].functions.size() == 1);
    CHECK(def.menus[0].functions[0].trigger == 2);
}

TEST_CASE("Terminals: the client's screen: margins, word wrap, the last row") {
    game::TerminalDisplay d(36, 24);
    d.margins(1, 1);
    d.clear();
    // A word that would pass the right margin starts the next row: 34
    // characters to a row of 36 with a column kept free each side.
    d.print("You have 5 email messages, 5 unread\n");
    d.print("nation is now on a limited edition DVD.");
    auto rows = d.lines();
    CHECK(rows[0] == " You have 5 email messages, 5");
    CHECK(rows[1] == " unread");
    CHECK(rows[2] == " nation is now on a limited edition");
    CHECK(rows[3] == " DVD.");
    // The cursor counts from the left margin.
    d.cursor(0, 22);
    CHECK(d.cursor_x() == 1);
    // A newline onto the last row moves everything up a row instead: the
    // row over the cursor is then empty.
    d.print("[n]ext, [p]rev, [d]elete, [m]enu, [q]uit: ");
    rows = d.lines();
    CHECK(rows[0] == " unread");
    CHECK(rows[21] == " [n]ext, [p]rev, [d]elete, [m]enu,");
    CHECK(rows[22].empty());
    CHECK(rows[23] == " [q]uit:");
    CHECK(d.cursor_y() == 23);
    CHECK(d.cursor_x() == 9);
    CHECK_FALSE(d.cursor_shown());
    d.input();
    CHECK(d.cursor_shown());
    // Inverse video: the character's high bit clear.
    d.cursor(0, 5);
    d.inverse();
    d.print("[1]");
    d.normal();
    d.print("x");
    CHECK(d.inverted(1, 5));
    CHECK_FALSE(d.inverted(4, 5));
    CHECK(d.cell(1, 5) == '[');
    CHECK(d.cell(4, 5) == ('x' | 0x80));
    CHECK(d.cell(20, 5) == game::TerminalDisplay::kBlank);
    // Margins that leave no room are pulled in.
    game::TerminalDisplay narrow(20, 6);
    narrow.margins(12, 12);
    narrow.clear();
    CHECK(narrow.cursor_x() == 8);
}

TEST_CASE("Terminals: the home menu, email behind its password, reading, and quitting") {
    std::vector<std::string> ran;
    game::TerminalHooks hooks;
    hooks.test = [](std::string_view e) { return e.find("99") == std::string_view::npos; };
    hooks.run = [&](std::string_view s) { ran.emplace_back(s); };
    game::Terminal t(formats::parse_terminal(formats::parse_keyvalues(kTerminal)), hacking_strings(), "Bailey", 36, 24, 0,
                     hooks);
    // Home, row for row as footage of the original has it: the logon in
    // its box (an empty row over and under, the lines from one column),
    // the email count (the one not yet holding left out) wrapped at the
    // margin, the menus and commands, the prompt.
    auto screen = t.screen();
    REQUIRE(screen.size() == 24);
    CHECK(screen[0] == " +" + std::string(32, '-') + "+");
    CHECK(screen[1] == " |" + std::string(32, ' ') + "|");
    CHECK(screen[2] == " |       LaCroix Foundation       |");
    CHECK(screen[3] == " |       Secure Intranet          |");
    CHECK(screen[4] == screen[1]);
    CHECK(screen[5] == screen[0]);
    CHECK(screen[6] == " You have 2 email messages, 2");
    CHECK(screen[7] == " unread");
    CHECK(screen[8].empty());
    CHECK(screen[9] == " Home Menu");
    CHECK(screen[10].empty());
    CHECK(screen[11] == " Available Menus:");
    CHECK(screen[12] == "    email");
    CHECK(screen[13] == "    Reports");
    CHECK(screen[14].empty());
    CHECK(screen[15] == " Available Commands:");
    CHECK(screen[16] == "    help");
    CHECK(screen[17] == "    quit");
    CHECK(screen[22] == " Type Menu or Command");
    CHECK(screen[23] == " {Bailey@home}");
    t.type("e");
    CHECK(t.screen()[23] == " {Bailey@home} e");
    CHECK(t.display().cursor_shown());
    CHECK(t.display().cursor_x() == 16);
    t.backspace();

    // Email asks its password: wrong, then right (any case).
    line(t, "email");
    CHECK(t.asks_password());
    CHECK(t.screen()[2] == " |       Password Required        |");
    CHECK(t.screen()[23] == " Password:");
    t.type("moon");
    CHECK(t.screen()[23] == " Password:moon");
    line(t, "set");
    CHECK(t.asks_password());
    CHECK(t.screen()[2] == " |        PASSWORD FAILED         |");
    CHECK(shows(t, " Press 'ENTER' to go back"));
    line(t, "Sunrise");
    CHECK_FALSE(t.asks_password());
    CHECK(t.screen()[2] == " |       Password Succeeded       |");
    CHECK(t.screen()[5] == " Password accepted: <sunrise>.");
    CHECK(t.screen()[6] == " Entering email.");
    CHECK(t.screen()[23] == " [Press 'ENTER' to continue]");
    t.enter();
    // The list: the unread ones' numbers in inverse video.
    CHECK(t.screen()[2] == " |      Email for  suckhead       |");
    CHECK(t.screen()[5] == " [1]A reminder");
    CHECK(t.screen()[6] == " [2]Spam");
    CHECK(t.display().inverted(1, 5));
    CHECK_FALSE(t.display().inverted(4, 5));
    CHECK(t.screen()[21] == " 2 total emails, choose 1...2");
    CHECK(t.screen()[22] == " [n]ext or [p]rev for more emails");
    CHECK(t.screen()[23] == " [q]uit to exit:");

    // Reading runs its script, once. The foot's last word does not fit its
    // row: it goes to the last, and everything up a row.
    line(t, "1");
    screen = t.screen();
    CHECK(screen[0].empty());
    CHECK(screen[1] == " (Subject:) A reminder");
    CHECK(screen[2] == " (From:) LaCroix");
    CHECK(screen[3].empty());
    CHECK(screen[4].empty());
    CHECK(screen[5] == " Mercurio will contact you when you");
    CHECK(screen[6] == " arrive in Santa Monica.");
    CHECK(screen[21] == " [n]ext, [p]rev, [d]elete, [m]enu,");
    CHECK(screen[22].empty());
    CHECK(screen[23] == " [q]uit:");
    CHECK(ran == std::vector<std::string>{"G.Read_Email = 1"});
    // An email takes each key as it is pressed, without Enter.
    t.type("m");
    CHECK(t.screen()[2] == " |      Email for  suckhead       |");
    CHECK_FALSE(t.display().inverted(1, 5)); // Read now.
    CHECK(t.display().inverted(1, 6));
    line(t, "1");
    t.type("N"); // Either case.
    CHECK(shows(t, " (Subject:) Spam"));
    t.type("n"); // The last: it stays.
    CHECK(shows(t, " (Subject:) Spam"));
    t.type("p");
    CHECK(shows(t, " (Subject:) A reminder"));
    t.type("x"); // Any other key: the list.
    CHECK(shows(t, " 2 total emails, choose 1...2"));
    line(t, "2");
    t.enter(); // Enter too.
    // The spam's "autodelete" is read by nothing: it stays once read.
    CHECK(shows(t, " 2 total emails, choose 1...2"));
    CHECK_FALSE(t.display().inverted(1, 6));
    line(t, "quit"); // The list goes by a line's first letter.
    CHECK(shows(t, " You have 2 email messages, 0"));
    CHECK(ran.size() == 1);

    // No such command: said so until Enter.
    line(t, "frobnicate");
    CHECK(t.screen()[2] == " |  Invalid command: frobnicate   |");
    CHECK(t.screen()[6] == " Type 'list' to get the available");
    CHECK(t.screen()[7] == " commands");
    CHECK(t.screen()[8] == " Type 'help' for assistance");
    CHECK(t.screen()[23] == " [Press 'ENTER' to continue]");
    t.enter();
    CHECK(shows(t, " Home Menu"));
    line(t, "help");
    screen = t.screen();
    CHECK(screen[2] == " |        Help Information        |");
    CHECK(screen[4] == screen[0]);
    CHECK(screen[5].empty());
    CHECK(screen[6] == " Type 'list' to get the available");
    CHECK(screen[7] == " menus and commands.");
    CHECK(screen[8].empty());
    CHECK(screen[9] == " Menu names are listed in brackets.");
    CHECK(screen[22] == " Type Menu or Command");
    CHECK_FALSE(t.closed());
    line(t, "quit");
    CHECK(t.closed());
}

TEST_CASE("Terminals: hacking a menu's password with the Hacking feat; a command's trigger") {
    int skill = 3;
    std::vector<int> triggers;
    game::TerminalHooks hooks;
    hooks.hacking = [&]() { return skill; };
    hooks.hack_seconds = [](int s) { return (5.0 - 0.25 * s); };
    hooks.trigger = [&](int n) { triggers.push_back(n); };
    std::vector<bool> attempts; // Each hack attempt, for the computer's outputs: whether the skill is enough.
    hooks.attempted = [&](bool enough) { attempts.push_back(enough); };
    game::Terminal t(formats::parse_terminal(formats::parse_keyvalues(kTerminal)), hacking_strings(), "Bailey", 36, 24, 0,
                     hooks);
    line(t, "reports");
    REQUIRE(t.asks_password());
    // A menu's password screen says which menu it is for.
    CHECK(t.screen()[6] == " A password is required to enter");
    CHECK(t.screen()[7] == " subdirectory {Reports}");
    CHECK(t.note() == "Press CTRL-C to use the Hacking feat");
    // Hacking 3 against its difficulty 4: the attempt is made all the same,
    // (5 - 3 / 4) = 4.25 seconds of it, and types letters that are not the
    // password; then the home menu, and only now what it needs.
    t.ctrl_c();
    CHECK(t.hacking());
    CHECK(t.note() == "Making hack attempt at skill: 3");
    CHECK(attempts == std::vector<bool>{false});
    t.advance(4.2);
    CHECK(t.hacking());
    CHECK_FALSE(shows(t, "griff"));
    // Meanwhile it takes no key, Escape neither.
    line(t, "griff");
    t.ctrl_c();
    t.escape();
    CHECK(t.hacking());
    CHECK_FALSE(t.closed());
    CHECK(attempts.size() == 1);
    t.advance(0.1);
    CHECK_FALSE(t.hacking());
    CHECK_FALSE(t.asks_password());
    CHECK(shows(t, " Home Menu"));
    CHECK(t.note() == "Skill too low to make hack attempt at difficulty: 4");
    line(t, "reports"); // The next line given closes the note.
    REQUIRE(t.asks_password());
    CHECK(t.note() == "Press CTRL-C to use the Hacking feat");
    // Hacking 4: the attempt takes (5 - 4 / 4) = 4 seconds, then it is in.
    // "break" typed is what CTRL-C sends.
    skill = 4;
    line(t, "break");
    CHECK(t.hacking());
    CHECK(t.note() == "Making hack attempt at skill: 4");
    CHECK(attempts == std::vector<bool>{false, true});
    // The password fills in from the left as the time goes: at half of it
    // two letters of five.
    t.advance(2.0);
    CHECK(t.screen()[23].starts_with(" Password:gr"));
    CHECK_FALSE(shows(t, "griff"));
    t.advance(1.9);
    CHECK(t.screen()[23].starts_with(" Password:grif"));
    CHECK(t.asks_password());
    t.advance(0.2);
    CHECK_FALSE(t.asks_password());
    CHECK(t.note().empty());
    CHECK(t.screen()[2] == " |       Password Succeeded       |");
    CHECK(t.screen()[6] == " Password accepted: <griff>.");
    CHECK(t.screen()[7] == " Entering menu  {Reports}");
    t.enter();
    // The menu: its description boxed, its name, where else to go, and its
    // commands.
    auto screen = t.screen();
    CHECK(screen[2] == " |      Cainite Observation       |");
    CHECK(screen[5] == " You have 3 email messages, 3");
    CHECK(screen[8] == " Reports Menu");
    CHECK(screen[10] == " Available Menus:");
    CHECK(screen[11] == "    email");
    CHECK(screen[12] == "    home");
    CHECK(screen[14] == " Available Commands:");
    CHECK(screen[15] == "    open");
    CHECK(screen[16].empty());
    CHECK(screen[23] == " {Bailey@Reports}");
    // A command: its trigger, its text under the menu's head, Enter back.
    line(t, "open");
    CHECK(triggers == std::vector<int>{2});
    CHECK(t.screen()[2] == " |      Cainite Observation       |");
    CHECK(t.screen()[6] == " The door is open.");
    CHECK(t.screen()[23] == " [Press 'ENTER' to continue]");
    t.enter();
    CHECK(shows(t, " Reports Menu"));
    line(t, "home");
    CHECK(shows(t, " Home Menu"));
    // Unlocked, it asks no more.
    line(t, "Reports");
    CHECK_FALSE(t.asks_password());
    CHECK(shows(t, " Reports Menu"));
}

TEST_CASE("Terminals: the Hacking a password needs, and the ways back from one") {
    int skill = 0;
    game::TerminalHooks hooks;
    hooks.hacking = [&]() { return skill; };
    hooks.hack_seconds = [](int) { return 1.0; };
    formats::TerminalDefinition def = formats::parse_terminal(formats::parse_keyvalues(kTerminal));
    const auto check_needs = [&](std::string_view what, int own, int needed) {
        for (skill = 0; skill <= needed; ++skill) {
            game::Terminal t(def, hacking_strings(), "Bailey", 36, 24, own, hooks);
            line(t, what);
            REQUIRE(t.asks_password());
            t.ctrl_c();
            t.advance(1.1);
            CHECK(shows(t, "Password Succeeded") == (skill >= needed));
            CHECK(t.note() == (skill >= needed ? std::string()
                                               : "Skill too low to make hack attempt at difficulty: " +
                                                     std::to_string(needed)));
        }
    };
    // The email's is the computer's own, whatever the top of its file says
    // (the Fu lab's 7, where the computer has 1); a menu's its own if it is
    // above 0, else the computer's.
    def.difficulty = 7;
    check_needs("email", 1, 1);
    check_needs("email", 5, 5);
    check_needs("reports", 1, 4);
    def.menus[0].difficulty = 0;
    check_needs("reports", 3, 3);

    // Nothing given, "quit" or Escape at a password: home, not away.
    game::Terminal t(def, hacking_strings(), "Bailey", 36, 24, 0, hooks);
    for (int way = 0; way < 3; ++way) {
        line(t, "email");
        REQUIRE(t.asks_password());
        way == 0 ? t.enter() : way == 1 ? line(t, "quit") : t.escape();
        CHECK(shows(t, " Home Menu"));
        CHECK(t.note().empty());
        CHECK_FALSE(t.closed());
    }
    // CTRL-C where none is asked: a command there is not.
    t.ctrl_c();
    CHECK_FALSE(t.hacking());
    CHECK(shows(t, "Invalid command"));
    t.enter();
    t.escape();
    CHECK(t.closed());
}

TEST_CASE("Terminals: the sounds of typing, of passwords and of menus") {
    using Sound = game::TerminalSound;
    game::Terminal t(formats::parse_terminal(formats::parse_keyvalues(kTerminal)), hacking_strings(), "Bailey", 36, 24, 0,
                     {});
    CHECK(t.take_sounds().empty());
    t.type("em"); // The player's keys make no sound.
    CHECK(t.take_sounds().empty());
    line(t, "ail"); // The password screen comes with the error sound.
    CHECK(t.take_sounds() == std::vector<Sound>{Sound::Error});
    line(t, "sunset"); // A wrong password.
    CHECK(t.take_sounds() == std::vector<Sound>{Sound::Error});
    line(t, "sunrise");
    CHECK(t.take_sounds().back() == Sound::Accept);
    t.enter(); // On to the email.
    CHECK(t.take_sounds() == std::vector<Sound>{Sound::Accept});
    line(t, "q");
    t.take_sounds();
    line(t, "x"); // No such command.
    CHECK(t.take_sounds() == std::vector<Sound>{Sound::Error});
    t.enter();
    t.take_sounds();

    // The typing is the Hacking feat's: it starts with the attempt, which
    // types as many letters as the password has, and stops as the attempt
    // is done.
    game::TerminalHooks hooks;
    hooks.hacking = []() { return 9; };
    hooks.hack_seconds = [](int) { return 2.0; };
    game::Terminal h(formats::parse_terminal(formats::parse_keyvalues(kTerminal)), hacking_strings(), "Bailey", 36, 24, 0,
                     hooks);
    line(h, "reports");
    h.take_sounds();
    h.ctrl_c();
    CHECK(h.take_sounds() == std::vector<Sound>{Sound::Typing});
    const std::string typed = h.screen()[23];
    REQUIRE(typed.size() == std::string(" Password:").size() + 5); // "griff".
    CHECK(typed.starts_with(" Password:"));
    for (const char c : typed.substr(10)) {
        CHECK(std::isalpha(static_cast<unsigned char>(c)));
    }
    h.advance(1.0);
    CHECK(h.take_sounds().empty());
    CHECK(h.screen()[23].size() == typed.size());
    // Its letters change 20 times a second, however often it is asked.
    int changes = 0;
    for (std::string before = h.screen()[23]; const int frame : std::views::iota(0, 200)) {
        h.advance(0.0025); // Half a second at 400 frames a second.
        CHECK(h.hacking());
        const std::string now = h.screen()[23];
        changes += now != before;
        before = now;
        (void)frame;
    }
    CHECK(changes >= 8);
    CHECK(changes <= 10);
    h.advance(1.5);
    CHECK(h.take_sounds() == std::vector<Sound>{Sound::Quiet, Sound::Accept});
}

TEST_CASE("Terminals: the screen saver, and the picture of a screen") {
    // The idle screen: the text somewhere on an empty screen, a row and a
    // column from the corner at least.
    const auto saver = game::Terminal::screen_saver("Brothers Downtown Garage", 36, 24, 0.0f, 0.99f, true);
    CHECK(saver.lines()[23] == " Brothers Downtown Garage");
    CHECK(saver.inverted(1, 23));
    const auto low = game::Terminal::screen_saver("Brothers Downtown Garage", 36, 24, 0.99f, 0.0f, false);
    CHECK(low.lines()[1] == std::string(12, ' ') + "Brothers Downtown Garage");

    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping the font");
        return;
    }
    // The font is the game's own, in its client.dll.
    vfs::GameFileSystem fs(*dir);
    const auto dll = fs.read("cl_dlls/client.dll");
    REQUIRE(dll);
    const auto font = game::TerminalFont::find(
        std::span(reinterpret_cast<const std::uint8_t*>(dll->data()), dll->size()));
    REQUIRE(font);
    CHECK(font->glyph('A' | 0x80) == 38);
    CHECK(font->glyph(game::TerminalDisplay::kBlank) == 5);
    CHECK(font->glyphs[38 * 8 + 4] == 0x7C); // The bar of the A.
    CHECK(font->glyphs[0x44 * 8 + 7] == 0xFE); // The cursor: '_'.
    CHECK(font->schemes[3].dot == 0x20A730);
    CHECK(font->schemes[3].halo == 0x003F00);
    CHECK(font->schemes[3].glow == 0x001800);
    CHECK(font->schemes[0].dot_odd == 0xE080E0);

    // An 'A' at the top left of a 36 by 24 screen in green: the text starts
    // 4 texels in and 64 down; a dot is two texels wide with a halo each
    // side, the row under it a quarter as bright, and each row of text
    // glows a little.
    game::TerminalDisplay d(36, 24);
    d.margins(0, 0);
    d.clear();
    d.print("A");
    d.input();
    const auto pixels = game::paint_terminal(d, *font, 3, true);
    REQUIRE(pixels.size() == 512u * 512u * 4u);
    const auto rgb = [&](int x, int y) {
        const std::size_t i = (static_cast<std::size_t>(y) * 512 + static_cast<std::size_t>(x)) * 4;
        return std::array<int, 3>{pixels[i], pixels[i + 1], pixels[i + 2]};
    };
    // Its top row is one dot, the fourth of seven: texels 10 and 11.
    CHECK(rgb(10, 64) == std::array<int, 3>{0x20, 0xA7 + 0x18, 0x30});
    CHECK(rgb(11, 64) == std::array<int, 3>{0x20, 0xA7 + 0x18, 0x30});
    CHECK(rgb(9, 64) == std::array<int, 3>{0, 0x3F + 0x18, 0});
    CHECK(rgb(12, 64) == std::array<int, 3>{0, 0x3F + 0x18, 0});
    CHECK(rgb(6, 64) == std::array<int, 3>{0, 0x18, 0});
    // Between that row and the next (dots three and five): a quarter of each.
    CHECK(rgb(10, 65) == std::array<int, 3>{0x08, 0x29 + 0x0F, 0x0C});
    CHECK(rgb(300, 65) == std::array<int, 3>{0, 0, 0});
    CHECK(rgb(300, 64) == std::array<int, 3>{0, 0x18, 0});
    // Nothing outside the text's block.
    CHECK(rgb(10, 40) == std::array<int, 3>{0, 0, 0});
    CHECK(rgb(2, 100) == std::array<int, 3>{0, 0, 0});
    // The cursor after it: an underline on the cell's last row of dots.
    CHECK(rgb(4 + 14 + 2, 64 + 14)[1] > 0xA0);
    const auto dark = game::paint_terminal(d, *font, 3, false);
    CHECK(dark[(static_cast<std::size_t>(64 + 14) * 512 + 20) * 4 + 1] < 0x40);
}

TEST_CASE("Terminals integration: every shipped terminal file reads") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    vfs::GameFileSystem fs(*dir);
    int files = 0, emails = 0, menus = 0, functions = 0;
    for (const std::string& path : fs.list_files()) {
        if (!path.starts_with("vdata/hackterminals/") || path.ends_with("prop_keypad.txt")) {
            continue;
        }
        const auto data = fs.read(path);
        REQUIRE(data);
        const auto def = formats::parse_terminal(formats::parse_keyvalues(
            std::string_view(reinterpret_cast<const char*>(data->data()), data->size()), {.escaped_quotes = true}));
        ++files;
        emails += static_cast<int>(def.emails.size());
        menus += static_cast<int>(def.menus.size());
        for (const auto& m : def.menus) {
            functions += static_cast<int>(m.functions.size());
        }
    }
    MESSAGE(files << " terminals, " << emails << " emails, " << menus << " menus, " << functions << " commands");
    CHECK(files == 51);
    CHECK(emails == 102);
    CHECK(menus >= 70);
}

TEST_CASE("Terminals: a keypad's title, a wrong code, the right one, quitting") {
    int right = 0, wrong = 0;
    game::TerminalHooks hooks;
    hooks.correct = [&]() { ++right; };
    hooks.incorrect = [&]() { ++wrong; };
    hooks.hacking = []() { return 6; };
    hooks.hack_seconds = [](int) { return 1.0; };
    game::Terminal pad("Glaze", "725", hacking_strings(), 20, 6, 10, hooks);
    auto screen = pad.screen();
    REQUIRE(screen.size() == 6);
    CHECK(screen[0] == "Glaze");
    CHECK(screen[5] == "Password:");
    CHECK(pad.asks_password());
    line(pad, "123");
    CHECK(wrong == 1);
    CHECK(pad.screen()[4] == "PASSWORD FAILED");
    pad.type("72");
    CHECK(pad.screen()[5] == "Password:72");
    pad.type("5");
    pad.enter();
    CHECK(right == 1);
    CHECK(pad.solved());
    CHECK(pad.screen()[5] == "Password Succeeded");
    CHECK_FALSE(pad.asks_password());
    line(pad, "725"); // Done with: nothing more.
    CHECK(right == 1);
    CHECK_FALSE(pad.closed());
    pad.advance(0.02); // And the player is let go at once.
    CHECK(pad.closed());

    // No hacking it, whatever the skill: CTRL-C is a wrong code. Quitting by typing.
    game::Terminal hard("Skyline", "9648", hacking_strings(), 20, 6, 5, hooks);
    CHECK(hard.note().empty());
    hard.ctrl_c();
    CHECK_FALSE(hard.hacking());
    CHECK(wrong == 2);
    CHECK(hard.screen()[4] == "PASSWORD FAILED");
    CHECK(hard.note().empty());
    line(hard, "exit");
    CHECK(hard.closed());
    CHECK(right == 1);

    // Its screen kept: a keypad solved shows so again (on its screen in
    // the world, and when a save is loaded).
    CHECK(pad.state().solved);
    CHECK_FALSE(hard.state().solved);
    game::Terminal again("Glaze", "", hacking_strings(), 20, 6, 0, {});
    again.restore(pad.state());
    CHECK(again.solved());
    CHECK(again.screen()[5] == "Password Succeeded");
}

TEST_CASE("Terminals: what was read, deleted and unlocked is kept between uses") {
    std::vector<std::string> ran;
    game::TerminalHooks hooks;
    hooks.test = [](std::string_view e) { return e.find("99") == std::string_view::npos; };
    hooks.run = [&](std::string_view s) { ran.emplace_back(s); };
    const formats::TerminalDefinition def = formats::parse_terminal(formats::parse_keyvalues(kTerminal));
    sim::TerminalState kept;
    {
        game::Terminal t(def, hacking_strings(), "Bailey", 36, 24, 0, hooks);
        CHECK(t.state().email_flags == std::vector<int>{0, 0, 0});
        line(t, "email");
        line(t, "sunrise");
        t.enter();
        line(t, "1"); // Read.
        t.type("m");
        line(t, "2"); // The spam: read, and deleted.
        t.type("d");
        CHECK(shows(t, " 1 total emails, choose 1...1"));
        line(t, "q");
        line(t, "Reports");
        line(t, "griff");
        t.enter();
        line(t, "quit");
        kept = t.state();
    }
    CHECK(kept.unlocked == std::vector<bool>{true});
    CHECK(kept.email_unlocked);
    CHECK(kept.email_flags == std::vector<int>{sim::TerminalState::kRead, 0,
                                               sim::TerminalState::kRead | sim::TerminalState::kDeleted});
    CHECK(ran.size() == 1);
    // Sat down to again: no password asked, the email read is not unread,
    // the spam deleted is gone, and the reminder's script does not run again.
    game::Terminal t(def, hacking_strings(), "Bailey", 36, 24, 0, hooks);
    t.restore(kept);
    CHECK(shows(t, " You have 1 email messages, 0"));
    line(t, "email");
    CHECK_FALSE(t.asks_password());
    CHECK(t.screen()[5] == " [1]A reminder");
    CHECK_FALSE(t.display().inverted(1, 5));
    CHECK(shows(t, " 1 total emails, choose 1...1"));
    line(t, "1");
    CHECK(ran.size() == 1);
    line(t, "q");
    line(t, "Reports");
    CHECK_FALSE(t.asks_password());
    CHECK(shows(t, " Reports Menu"));
}

TEST_CASE("Terminals integration: a computer keeps its terminal's state in saves; the havens' share their email") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    std::string text;
    sim::EntityId pc = sim::kNoEntity;
    {
        game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
        session.start("sm_pawnshop_1");
        session.advance(0.1);
        sim::World& world = session.world();
        const auto found = world.find_by_name("haven_pc");
        REQUIRE(found.size() == 1);
        pc = found.front();
        CHECK(world.entity(pc)->number("global_email") == 1);
        sim::TerminalState s;
        s.unlocked = {true, false};
        s.email_unlocked = true;
        s.email_flags = {1, 3, 0};
        game::keep_terminal_state(world, pc, s);
        // The email's flags are the player's too, by the computer's name:
        // what another haven's computer of that name reads.
        const sim::Character& c = *world.player()->character();
        REQUIRE(c.global_email.contains("haven_pc"));
        CHECK(c.global_email.at("haven_pc") == std::vector<int>{1, 3, 0});
        world.entity(pc)->terminal_state()->email_flags.clear();
        CHECK(game::kept_terminal_state(world, pc).email_flags == std::vector<int>{1, 3, 0});
        world.entity(pc)->terminal_state()->email_flags = {1, 3, 0};
        text = session.save_game({0.0f, 0.0f});
    }
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.load_game(text);
    sim::World& world = session.world();
    const sim::TerminalState* kept = world.entity(pc)->terminal_state();
    REQUIRE(kept);
    CHECK(kept->unlocked == std::vector<bool>{true, false});
    CHECK(kept->email_unlocked);
    CHECK(kept->email_flags == std::vector<int>{1, 3, 0});
    CHECK(world.player()->character()->global_email.at("haven_pc") == std::vector<int>{1, 3, 0});
}
