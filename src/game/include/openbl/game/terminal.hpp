#pragma once

// A computer terminal at work (docs/scripting/computers.md): the original's
// CBaseTerminal, which the client feeds keystroke by keystroke ("hackcmd
// <char>", "hackcmd break" for CTRL-C) and shows as rows of text. The home
// menu with the logon lines and the menus and commands to type; email,
// behind its password; menus, behind theirs; and hacking a password with the
// Hacking feat. Each screen is written as vampire.dll's CPropHacking writes
// it to the client's terminal (game::TerminalDisplay: the commands, the
// margins, the word wrap), its words strings.txt's Hacking_Strings.

#include "openbl/formats/terminal.hpp"
#include "openbl/game/terminal_display.hpp"
#include "openbl/sim/terminal_state.hpp"
#include "openbl/sim/world.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

// What a terminal asks of the game.
struct TerminalHooks {
    std::function<bool(std::string_view)> test;  // A dependency holds (Python); none: it does.
    std::function<void(std::string_view)> run;   // A runscript (Python).
    std::function<void(int)> trigger;            // The terminal's OnTrigger<n>.
    std::function<int()> hacking;                // The player's Hacking feat.
    std::function<double(int)> hack_seconds;     // How long a hack at that skill takes.
    std::function<void(bool)> attempted;         // A hack tried, and whether the feat was enough.
    std::function<void()> correct, incorrect;   // A keypad's code given: right, wrong.
};

// A terminal's sounds (vampire.dll 0x10217690: one file each under
// sound/usable/computers/<the entity's soundgroup>/): "access" as the player
// sits down to it (the game's to play); "typing", seven seconds of keys
// clattering, while the Hacking feat works at a password (0x10217b30), cut
// short as it is done (Quiet: 0x10217d60); "error" at a password asked or
// failed and at a command it does not know; "accept" at a password taken and
// a menu entered. The player's own keys make no sound at a computer.
enum class TerminalSound { Typing, Error, Accept, Quiet };

// The computer `id`'s memory of its terminal, as the player sits down
// (CPropHacking 0x1021a5b0): its own, its email's flags the player's for
// its name where it has "global_email" (LoadGlobalEmailState, 0x1021a2f0;
// none kept yet: its own).
sim::TerminalState kept_terminal_state(const sim::World& world, sim::EntityId id);
// And given back as they leave (0x1021a6c0; SaveGlobalEmailState, 0x1021a3d0).
void keep_terminal_state(sim::World& world, sim::EntityId id, sim::TerminalState state);

class Terminal {
public:
    // `strings`: Hacking_Strings, by number; `user`: the prompt's name
    // ("Bailey@home"); `difficulty`: the entity's, for hacks with none of
    // their own.
    Terminal(formats::TerminalDefinition definition, std::vector<std::string> strings, std::string user,
             int columns, int rows, int difficulty, TerminalHooks hooks);
    // A keypad (prop_keypad, the original's CPropKeypad on CBaseTerminal):
    // its title (prop_keypad.txt's TitleText) at the top and "Password:" at
    // the foot; Enter gives the code typed. Right, it fires `correct` and
    // shows "Password Succeeded" (the keypad is done with); wrong,
    // `incorrect` and "PASSWORD FAILED". "quit" or "exit" leaves it.
    // It cannot be hacked: CTRL-C is a wrong code to it (0x1021deb0).
    Terminal(std::string title, std::string passcode, std::vector<std::string> strings, int columns, int rows,
             int difficulty, TerminalHooks hooks);
    // A keypad whose code was given (or hacked).
    bool solved() const { return solved_; }
    // What the computer keeps between uses (sim::TerminalState): the
    // passwords given, each email read or deleted. restore() takes it back
    // as the player sits down: those menus and the email no longer ask, an
    // email read is not unread (nor runs its runscript again), one deleted
    // is gone. A keypad keeps whether its code was given.
    sim::TerminalState state() const;
    void restore(const sim::TerminalState& state);

    int columns() const { return columns_; }
    int rows() const { return rows_; }
    // The screen now, as the client's terminal holds it.
    TerminalDisplay display() const;
    // Its rows as text: `rows` lines of at most `columns` characters.
    std::vector<std::string> screen() const { return display().lines(); }
    // Its idle screen (0x1021a740): the terminal's "screen saver" text
    // somewhere on an empty screen, `u` and `v` (0 to 1) saying where, in
    // inverse video or not.
    static TerminalDisplay screen_saver(std::string_view text, int columns, int rows, float u, float v, bool inverse);
    bool asks_password() const { return mode_ == Mode::Password && !solved_; }
    // What the HUD's info window says meanwhile (the InfoCtrl message's cases
    // 3, 5 and 6; 2 closes it): "Press CTRL-C to use the Hacking feat" while
    // a computer asks a password, the attempt's skill while it lasts, and
    // after one that failed the difficulty, until the next line given.
    const std::string& note() const { return note_; }
    // A hack under way.
    bool hacking() const { return hack_until_ >= 0; }
    // Done with (the player quit): the game closes it.
    bool closed() const { return closed_; }

    // Keys: printable characters, Enter, Backspace, CTRL-C (hacking a
    // computer's password), Escape (quit; from a password asked, home). None
    // does anything while a hack is under way. A line is given with Enter, but an email
    // takes each key as it is pressed (below, email_key).
    void type(std::string_view text);
    void enter();
    void backspace();
    void ctrl_c();
    void escape();
    // Time passing (a hack's).
    void advance(double seconds);
    // The sounds since last asked, in order.
    std::vector<TerminalSound> take_sounds() { return std::exchange(sounds_, {}); }

private:
    // Text: a command's answer; Invalid: no such command; Granted: a
    // password taken. Each waits for Enter.
    enum class Mode { Home, Menu, Help, Password, EmailList, Email, Text, Invalid, Granted };
    std::string str(int n) const;
    void header(TerminalDisplay& d, std::string_view title) const;
    void header(TerminalDisplay& d, const std::vector<std::string>& lines) const;
    void prompt(TerminalDisplay& d) const;
    std::string bracketed(std::string_view name) const;
    std::vector<std::size_t> emails() const; // Shown: holding, not deleted.
    bool function_shown(const formats::TerminalFunction& f) const;
    void command(const std::string& line);
    void open_menu(int menu); // -1: email.
    void granted(const std::string& password);
    void go_home();
    // The password asked now, and the Hacking needed for it.
    const std::string& asked_password() const;
    int hack_difficulty() const;
    void begin_hack();
    void type_hack();
    char random_letter();
    void read_email(std::size_t index);
    // A key on an email's screen: [n]ext, [p]rev, [d]elete, [m]enu, [q]uit;
    // any other goes back to the list.
    void email_key(char key);

    formats::TerminalDefinition def_;
    std::vector<std::string> strings_;
    std::string user_;
    int columns_, rows_, difficulty_;
    TerminalHooks hooks_;
    Mode mode_ = Mode::Home;
    int menu_ = -1;          // The menu in (Mode::Menu), or the one a password guards (-1: email).
    std::vector<bool> unlocked_; // Menus whose password was given.
    bool email_unlocked_ = false;
    std::vector<bool> read_, deleted_;
    std::size_t email_ = 0, page_ = 0;
    std::string input_;
    std::string note_;
    std::string text_;     // Mode::Text's words, Mode::Invalid's command, Mode::Granted's password.
    std::string text_title_;
    Mode after_text_ = Mode::Home;
    bool password_failed_ = false;
    std::vector<TerminalSound> sounds_;
    // A hack: what it will have typed (the password, or letters at random
    // if the skill is not enough) and what stands on the screen meanwhile.
    std::string hack_line_, hack_text_;
    bool hack_enough_ = false;
    std::uint32_t hack_roll_ = 0;
    double hack_until_ = -1, hack_seconds_ = 0, hack_typed_ = 0, clock_ = 0;
    bool closed_ = false;
    // Keypads.
    bool keypad_ = false, solved_ = false, failed_ = false;
    std::string title_, passcode_;
    void keypad_code(const std::string& code);
};

} // namespace openbl::game
