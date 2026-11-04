#pragma once

// A computer terminal at work (docs/scripting/computers.md): the original's
// CBaseTerminal, which the client feeds keystroke by keystroke ("hackcmd
// <char>", "hackcmd break" for CTRL-C) and shows as rows of text. The home
// menu with the logon lines and the menus and commands to type; email,
// behind its password; menus, behind theirs; and hacking a password with the
// Hacking feat. The screens follow footage of the original
// (docs/gameplay_footages/computer_and_other_items.mp4), their words
// strings.txt's Hacking_Strings.

#include "openbl/formats/terminal.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::game {

// What a terminal asks of the game.
struct TerminalHooks {
    std::function<bool(std::string_view)> test;  // A dependency holds (Python); none: it does.
    std::function<void(std::string_view)> run;   // A runscript (Python).
    std::function<void(int)> trigger;            // The terminal's OnTrigger<n>.
    std::function<int()> hacking;                // The player's Hacking feat.
    std::function<double(int)> hack_seconds;     // How long a hack at that skill takes.
    std::function<void()> correct, incorrect;   // A keypad's code given: right, wrong.
};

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
    // CTRL-C hacks it as a computer's password.
    Terminal(std::string title, std::string passcode, std::vector<std::string> strings, int columns, int rows,
             int difficulty, TerminalHooks hooks);
    // A keypad whose code was given (or hacked).
    bool solved() const { return solved_; }

    int columns() const { return columns_; }
    int rows() const { return rows_; }
    // The screen now: `rows` lines of at most `columns` characters.
    std::vector<std::string> screen() const;
    // Whether the HUD shows "Press CTRL-C to use the Hacking feat" (a password asked).
    bool asks_password() const { return mode_ == Mode::Password && !solved_; }
    // A hack under way.
    bool hacking() const { return hack_until_ >= 0; }
    // Done with (the player quit): the game closes it.
    bool closed() const { return closed_; }

    // Keys: printable characters, Enter, Backspace, CTRL-C (hacking a
    // password), Escape (quit).
    void type(std::string_view text);
    void enter();
    void backspace();
    void ctrl_c();
    void escape();
    // Time passing (a hack's).
    void advance(double seconds);

private:
    enum class Mode { Home, Menu, Help, Password, EmailList, Email, Text };
    std::string str(int n) const;
    std::vector<std::string> wrap(std::string_view text) const;
    std::vector<std::string> box(std::string_view title) const;
    std::vector<std::string> box(const std::vector<std::string>& lines) const;
    std::string prompt() const;
    std::vector<std::size_t> emails() const; // Shown: holding, not deleted.
    bool function_shown(const formats::TerminalFunction& f) const;
    void command(const std::string& line);
    void open_menu(int menu); // -1: email.
    void granted(const std::string& password);
    void read_email(std::size_t index);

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
    std::vector<std::string> message_; // Lines shown above the prompt (a command's answer).
    std::vector<std::string> text_;    // Mode::Text's body.
    Mode after_text_ = Mode::Home;
    double hack_until_ = -1, clock_ = 0;
    bool closed_ = false;
    // Keypads.
    bool keypad_ = false, solved_ = false, failed_ = false;
    std::string title_, passcode_;
    void keypad_code(const std::string& code);
};

} // namespace openbl::game
