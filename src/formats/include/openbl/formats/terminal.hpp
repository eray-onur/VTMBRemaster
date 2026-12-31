#pragma once

// Computer terminals (vdata/HackTerminals/*.txt, a prop_hacking's
// "hack_file"): what they show and run. See docs/scripting/computers.md.

#include "openbl/formats/keyvalues.hpp"

#include <optional>
#include <string>
#include <vector>

namespace openbl::formats {

// A command in a menu: typed by its name, it prints its runtext, fires the
// terminal's OnTrigger<trigger> and runs its runscript (Python).
struct TerminalFunction {
    std::string name, description, runtext, runscript, dependency;
    std::optional<int> trigger;
};

// A menu (SubDir): typed by its name; a password (and a hacking difficulty)
// may guard it.
struct TerminalMenu {
    std::string name, password, description;
    std::optional<int> difficulty;
    std::vector<TerminalFunction> functions;
};

// An email, listed while its dependency (a Python expression) holds;
// reading it runs its runscript. autodelete is in the files (haven_pc.txt's
// two spams, the examples) but vampire.dll's loader never reads it: such an
// email stays once read, as in the original.
struct TerminalEmail {
    std::string subject, sender, body, dependency, runscript;
    bool autodelete = false;
};

struct TerminalDefinition {
    std::string screen_saver;
    std::string brackets = "{}"; // Around the prompt.
    std::string email_username, email_password;
    std::optional<int> difficulty; // Meant for the email's password; the game never reads it.
    std::vector<std::string> logon; // LogonScreen's lines.
    std::vector<TerminalEmail> emails;
    std::vector<TerminalMenu> menus;
};
// The file's TerminalDefinition (empty if it has none).
TerminalDefinition parse_terminal(const KvDocument& doc);

// keypad.txt (vdata/HackTerminals/prop_keypad.txt): a keypad's title by its
// "text_id".
std::optional<std::string> keypad_title(const KvDocument& doc, std::string_view text_id);

} // namespace openbl::formats
