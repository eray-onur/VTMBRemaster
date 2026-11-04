#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/terminal.hpp"
#include "openbl/game/terminal.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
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

TEST_CASE("Terminals: the home menu, email behind its password, reading, and quitting") {
    std::vector<std::string> ran;
    game::TerminalHooks hooks;
    hooks.test = [](std::string_view e) { return e.find("99") == std::string_view::npos; };
    hooks.run = [&](std::string_view s) { ran.emplace_back(s); };
    game::Terminal t(formats::parse_terminal(formats::parse_keyvalues(kTerminal)), hacking_strings(), "Bailey", 36, 24, 0,
                     hooks);
    // Home: the logon in its box, the email count (the one not yet holding
    // left out), the menus and commands, the prompt.
    auto screen = t.screen();
    REQUIRE(screen.size() == 24);
    CHECK(screen[0] == "+" + std::string(34, '-') + "+");
    CHECK(shows(t, "LaCroix Foundation"));
    CHECK(shows(t, "You have 2 email messages, 2"));
    CHECK(shows(t, "Home Menu"));
    CHECK(shows(t, "   email"));
    CHECK(shows(t, "   Reports"));
    CHECK(screen[22] == "Type Menu or Command");
    t.type("e");
    CHECK(t.screen()[23] == "{Bailey@home} e");
    t.backspace();

    // Email asks its password: wrong, then right (any case).
    line(t, "email");
    CHECK(t.asks_password());
    CHECK(shows(t, "Password Required"));
    line(t, "moonset");
    CHECK(shows(t, "PASSWORD FAILED"));
    line(t, "Sunrise");
    CHECK_FALSE(t.asks_password());
    CHECK(shows(t, "Email for  suckhead"));
    CHECK(shows(t, "[1]A reminder"));
    CHECK(shows(t, "[2]Spam"));
    CHECK(shows(t, "2 total emails, choose 1...2"));

    // Reading runs its script, once.
    line(t, "1");
    CHECK(shows(t, "<Subject:> A reminder"));
    CHECK(shows(t, "<From:> LaCroix"));
    CHECK(ran == std::vector<std::string>{"G.Read_Email = 1"});
    line(t, "n");
    CHECK(shows(t, "<Subject:> Spam"));
    line(t, "m"); // The spam deletes itself once read.
    CHECK(shows(t, "1 total emails, choose 1...1"));
    line(t, "q");
    CHECK(shows(t, "You have 1 email messages, 0"));
    CHECK(ran.size() == 1);

    line(t, "frobnicate");
    CHECK(shows(t, "Invalid command"));
    line(t, "help");
    CHECK(shows(t, "Help Information"));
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
    game::Terminal t(formats::parse_terminal(formats::parse_keyvalues(kTerminal)), hacking_strings(), "Bailey", 36, 24, 0,
                     hooks);
    line(t, "reports");
    REQUIRE(t.asks_password());
    // Hacking 3 against its difficulty 4: not even an attempt.
    t.ctrl_c();
    CHECK(shows(t, "Skill too low to make hack attempt")); // Wrapped at 36 columns.
    CHECK(shows(t, "at difficulty: 4"));
    CHECK_FALSE(t.hacking());
    // Hacking 4: the attempt takes (5 - 4 / 4) = 4 seconds, then it is in.
    skill = 4;
    t.ctrl_c();
    CHECK(t.hacking());
    CHECK(shows(t, "Making hack attempt at skill: 4"));
    t.advance(3.9);
    CHECK(t.asks_password());
    t.advance(0.2);
    CHECK_FALSE(t.asks_password());
    CHECK(shows(t, "Password accepted: <griff>."));
    CHECK(shows(t, "menu Reports"));
    CHECK(shows(t, "Current Menu: Reports"));
    CHECK(t.screen()[23].starts_with("{Bailey@Reports}"));
    // A command: its trigger, its text, Enter back.
    line(t, "open");
    CHECK(triggers == std::vector<int>{2});
    CHECK(shows(t, "The door is open."));
    CHECK(shows(t, "[Press 'ENTER' to continue]"));
    t.enter();
    CHECK(shows(t, "Current Menu: Reports"));
    line(t, "home");
    CHECK(shows(t, "Home Menu"));
    // Unlocked, it asks no more.
    line(t, "Reports");
    CHECK_FALSE(t.asks_password());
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
    line(pad, "quit");
    CHECK(pad.closed());

    // Hacking: Hacking 6 against difficulty 10 is too low; quitting by typing.
    game::Terminal hard("Glaze", "725", hacking_strings(), 20, 6, 10, hooks);
    hard.ctrl_c();
    CHECK_FALSE(hard.hacking());
    line(hard, "exit");
    CHECK(hard.closed());
    game::Terminal easy("Skyline", "9648", hacking_strings(), 20, 6, 5, hooks);
    easy.ctrl_c();
    REQUIRE(easy.hacking());
    easy.advance(1.1);
    CHECK(easy.solved());
    CHECK(right == 2);
}
