#include "openbl/game/terminal.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/player.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace openbl::game {
namespace {

// Hacking_Strings' numbers.
enum : int {
    kPressCtrlC = 0,
    kChangedToMenu = 1,
    kAvailableMenus = 2,
    kAvailableCommands = 3,
    kNoCommands = 4,
    kInvalidCommand = 5,
    kTypeList = 6,
    kTypeHelp = 7,
    kHelpFirst = 8,
    kHelpLast = 11,
    kPassword = 12,
    kPasswordIsRequired = 13,
    kPasswordRequired = 14,
    kPasswordFailed = 15,
    kPasswordSucceeded = 16,
    kHome = 17,
    kPressEnter = 18,
    kAcceptedMenu = 19,
    kHelpInformation = 20,
    kEnterToGoBack = 21,
    kFrom = 22,
    kSubject = 23,
    kNext = 24,
    kPrev = 25,
    kDelete = 26,
    kMenuKey = 27,
    kQuitKey = 28,
    kEmailFor = 29,
    kEmailMenu = 30,
    kYouHave = 31,
    kQuit = 33,
    kHelp = 34,
    kList = 35,
    kEmail = 36,
    kSkillTooLow = 38,
    kAcceptedEmail = 39,
    kMakingAttempt = 40,
    kCurrentMenu = 41,
    kTypeMenuOrCommand = 42,
    kHomeMenu = 43,
    kMenu = 44,
    kTotalEmails = 45,
    kForMore = 46,
    kToExit = 47,
};

std::string format(std::string pattern, const std::vector<std::string>& args) {
    // %d and %s in order.
    std::string out;
    std::size_t next = 0;
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == '%' && i + 1 < pattern.size() && (pattern[i + 1] == 'd' || pattern[i + 1] == 's')) {
            out += next < args.size() ? args[next++] : std::string();
            ++i;
        } else {
            out += pattern[i];
        }
    }
    return out;
}

constexpr std::size_t kEmailsPerPage = 10;
constexpr const char* kBreak = "break"; // What CTRL-C sends.
constexpr double kFlicker = 0.05;       // Seconds between a hack's changes of its letters.

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.pop_back();
    }
    std::size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    return s.substr(start);
}

} // namespace

Terminal::Terminal(formats::TerminalDefinition definition, std::vector<std::string> strings, std::string user,
                   int columns, int rows, int difficulty, TerminalHooks hooks)
    : def_(std::move(definition)), strings_(std::move(strings)), user_(std::move(user)),
      // The client's screen holds 36 by 24 (three computers ask for more:
      // OpenBL gives them what fits).
      columns_(std::clamp(columns, 16, TerminalDisplay::kMaxColumns)),
      rows_(std::clamp(rows, 8, TerminalDisplay::kMaxRows)), difficulty_(difficulty), hooks_(std::move(hooks)) {
    unlocked_.assign(def_.menus.size(), false);
    for (std::size_t i = 0; i < def_.menus.size(); ++i) {
        unlocked_[i] = def_.menus[i].password.empty();
    }
    email_unlocked_ = def_.email_password.empty();
    read_.assign(def_.emails.size(), false);
    deleted_.assign(def_.emails.size(), false);
}

Terminal::Terminal(std::string title, std::string passcode, std::vector<std::string> strings, int columns, int rows,
                   int difficulty, TerminalHooks hooks)
    : strings_(std::move(strings)), columns_(std::clamp(columns, 8, TerminalDisplay::kMaxColumns)),
      rows_(std::clamp(rows, 3, TerminalDisplay::kMaxRows)), difficulty_(difficulty),
      hooks_(std::move(hooks)) {
    keypad_ = true;
    mode_ = Mode::Password;
    title_ = std::move(title);
    passcode_ = std::move(passcode);
}

void Terminal::keypad_code(const std::string& code) {
    if (formats::iequals(code, str(kQuit)) || formats::iequals(code, "exit")) {
        closed_ = true;
    } else if (solved_) {
        // Done with: no more codes.
    } else if (!passcode_.empty() && formats::iequals(code, passcode_)) {
        solved_ = true;
        failed_ = false;
        if (hooks_.correct) {
            hooks_.correct();
        }
    } else {
        failed_ = true;
        if (hooks_.incorrect) {
            hooks_.incorrect();
        }
    }
}

std::string Terminal::str(int n) const {
    return n >= 0 && n < static_cast<int>(strings_.size()) ? strings_[static_cast<std::size_t>(n)] : std::string();
}

std::string Terminal::bracketed(std::string_view name) const {
    return std::string(1, def_.brackets[0]) + std::string(name) + std::string(1, def_.brackets[1]);
}

// A screen's head (0x1021b140): margins of a column each side, the screen
// cleared, and a box of dashes about the title, or about the logon lines,
// with an empty row over and under them.
void Terminal::header(TerminalDisplay& d, std::string_view title) const {
    header(d, std::vector<std::string>{std::string(title)});
}

void Terminal::header(TerminalDisplay& d, const std::vector<std::string>& lines) const {
    d.margins(1, 1);
    d.clear();
    std::size_t longest = 0;
    for (const std::string& l : lines) {
        longest = std::max(longest, l.size());
    }
    // The text starts as many columns in as centre the longest line.
    const int room = columns_ - static_cast<int>(longest) - 2;
    const std::size_t pad = lines.size() == 1 ? static_cast<std::size_t>(std::max(room / 2, 0))
                                              : static_cast<std::size_t>(room > 2 ? room / 2 : 1);
    const std::size_t width = static_cast<std::size_t>(std::max(columns_ - 2, 2));
    const auto border = [&]() {
        std::string row(width, '-');
        row.front() = row.back() = '+';
        d.print(row);
        d.print("\n");
    };
    const auto boxed = [&](std::string_view text) {
        // 0x1021b330: the text over the row at its place, 40 characters of
        // it at most, the bar at the right going under a long one.
        std::string row(width, ' ');
        row.front() = row.back() = '|';
        const std::size_t n = std::min(text.size(), pad < 40 ? 40 - pad : 0);
        if (pad + n > row.size()) {
            row.resize(pad + n, ' ');
        }
        row.replace(pad, n, text.substr(0, n));
        d.print(row);
        d.print("\n");
    };
    border();
    boxed("");
    for (const std::string& l : lines) {
        boxed(l);
    }
    boxed("");
    border();
}

// The foot of a screen that takes a menu or a command (0x1021b410): the
// player's name (seven letters of it) at the menu, between the terminal's
// brackets.
void Terminal::prompt(TerminalDisplay& d) const {
    d.cursor(0, rows_ - 2);
    d.print(str(kTypeMenuOrCommand));
    d.cursor(0, rows_ - 1);
    const std::string where = mode_ == Mode::Menu && menu_ >= 0 ? def_.menus[static_cast<std::size_t>(menu_)].name
                                                                : str(kHome);
    d.print(bracketed(user_.substr(0, 7) + "@" + where) + " ");
    d.print(input_);
    d.input();
}

std::vector<std::size_t> Terminal::emails() const {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < def_.emails.size(); ++i) {
        const formats::TerminalEmail& e = def_.emails[i];
        if (!deleted_[i] && (e.dependency.empty() || !hooks_.test || hooks_.test(e.dependency))) {
            out.push_back(i);
        }
    }
    return out;
}

bool Terminal::function_shown(const formats::TerminalFunction& f) const {
    return f.dependency.empty() || !hooks_.test || hooks_.test(f.dependency);
}

TerminalDisplay Terminal::screen_saver(std::string_view text, int columns, int rows, float u, float v, bool inverse) {
    TerminalDisplay d(columns, rows);
    d.margins(0, 0);
    d.clear();
    // A column from 1 to what leaves the text room, a row from 1 down.
    const int widest = std::max(d.columns() - static_cast<int>(text.size()), 0);
    const auto pick = [](float t, int lo, int hi) {
        return hi <= lo ? lo : std::clamp(lo + static_cast<int>(t * static_cast<float>(hi - lo + 1)), lo, hi);
    };
    d.cursor(pick(u, 1, widest), pick(v, 1, d.rows() - 1));
    if (inverse) {
        d.inverse();
    }
    d.print(text);
    d.normal();
    return d;
}

TerminalDisplay Terminal::display() const {
    TerminalDisplay d(columns_, rows_);
    const auto press_enter = [&]() {
        d.cursor(0, rows_ - 1);
        d.print(str(kPressEnter));
    };
    if (keypad_) {
        // 0x1021df90: the title at the top, the foot as the code stands.
        d.margins(0, 0);
        d.clear();
        d.print(title_);
        if (solved_) {
            d.cursor(0, rows_ - 1);
            d.print(str(kPasswordSucceeded));
            return d;
        }
        if (failed_) {
            d.cursor(0, rows_ - 2);
            d.print(str(kPasswordFailed));
        }
        d.cursor(0, rows_ - 1);
        d.print(str(kPassword) + (hacking() ? hack_text_ : input_));
        d.input();
        return d;
    }
    switch (mode_) {
    case Mode::Home:
    case Mode::Menu: {
        // 0x1021aca0: the logon lines boxed (in a menu, its description),
        // the email there is, where this is, the menus to go to and the
        // commands to give.
        const bool home = mode_ == Mode::Home || menu_ < 0;
        if (home) {
            header(d, def_.logon);
        } else {
            header(d, def_.menus[static_cast<std::size_t>(menu_)].description);
        }
        if (!def_.emails.empty()) {
            const auto shown = emails();
            const auto unread = std::count_if(shown.begin(), shown.end(), [&](std::size_t i) { return !read_[i]; });
            d.print(format(str(kYouHave), {std::to_string(shown.size()), std::to_string(unread)}));
            d.print("\n\n");
        }
        if (home) {
            d.print(str(kHomeMenu) + "\n\n");
        } else {
            std::string name = def_.menus[static_cast<std::size_t>(menu_)].name.substr(0, 15);
            if (!name.empty()) {
                name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
            }
            d.print(name + " " + str(kMenu) + "\n\n");
        }
        d.print(str(kAvailableMenus) + ":\n");
        if (!def_.emails.empty()) {
            d.print("   " + str(kEmailMenu) + "\n");
        }
        if (!home) {
            d.print("   " + str(kHome) + "\n");
        }
        for (std::size_t i = 0; i < def_.menus.size(); ++i) {
            if (home || static_cast<int>(i) != menu_) {
                d.print("   " + def_.menus[i].name + "\n");
            }
        }
        d.print("\n" + str(kAvailableCommands) + ":\n");
        if (home) {
            d.print("   " + str(kHelp) + "\n");
            d.print("   " + str(kQuit) + "\n");
        } else {
            int listed = 0;
            for (const formats::TerminalFunction& f : def_.menus[static_cast<std::size_t>(menu_)].functions) {
                if (listed < 20 && function_shown(f)) {
                    d.print("   " + f.name + "\n");
                    ++listed;
                }
            }
        }
        prompt(d);
        break;
    }
    case Mode::Help:
        // 0x1021b030.
        header(d, str(kHelpInformation));
        for (int i = kHelpFirst; i <= kHelpLast; ++i) {
            if (!str(i).empty()) {
                d.print("\n" + str(i) + "\n");
            }
        }
        prompt(d);
        break;
    case Mode::Password:
        // 0x1021b5e0: for a menu, which one it is for.
        header(d, str(password_failed_ ? kPasswordFailed : kPasswordRequired));
        if (menu_ >= 0) {
            d.print("\n" + str(kPasswordIsRequired) + " " +
                    bracketed(def_.menus[static_cast<std::size_t>(menu_)].name) + "\n\n");
        }
        if (password_failed_) {
            d.print(str(kEnterToGoBack));
        }
        d.cursor(0, rows_ - 1);
        d.print(str(kPassword) + (hacking() ? hack_text_ : input_));
        d.input();
        break;
    case Mode::EmailList: {
        // 0x1021c040: ten to a page, the unread ones' numbers in inverse.
        header(d, str(kEmailFor) + " " + def_.email_username);
        const auto shown = emails();
        const std::size_t first = page_ * kEmailsPerPage;
        const std::size_t last = std::min(shown.size(), first + kEmailsPerPage);
        for (std::size_t k = first; k < last; ++k) {
            if (!read_[shown[k]]) {
                d.inverse();
            }
            d.print("[" + std::to_string(k + 1) + "]");
            d.normal();
            d.print(def_.emails[shown[k]].subject + "\n");
        }
        d.cursor(0, rows_ - 3);
        d.print(format(str(kTotalEmails), {std::to_string(shown.size()), std::to_string(first + 1),
                                           std::to_string(std::max(last, first))}));
        d.cursor(0, rows_ - 2);
        d.print(format(str(kForMore), {str(kNext), str(kPrev)}));
        d.cursor(0, rows_ - 1);
        d.print(format(str(kToExit), {str(kQuitKey)}) + input_);
        d.input();
        break;
    }
    case Mode::Email: {
        // 0x1021c260. (Its foot is a word too long for its row, so the
        // last word goes to the last row and the screen up a row.)
        const formats::TerminalEmail& e = def_.emails[email_];
        d.margins(1, 1);
        d.clear();
        d.print("\n\n(" + str(kSubject) + ") " + e.subject + "\n");
        d.print("(" + str(kFrom) + ") " + e.sender + "\n\n\n");
        d.print(e.body);
        d.cursor(0, rows_ - 2);
        d.print(str(kNext) + ", " + str(kPrev) + ", " + str(kDelete) + ", " + str(kMenuKey) + ", " + str(kQuitKey) +
                ": " + input_);
        d.input();
        break;
    }
    case Mode::Text:
        // 0x1021c6d0: a command's answer under its menu's head.
        header(d, text_title_);
        d.print("\n");
        d.print(text_);
        press_enter();
        break;
    case Mode::Invalid:
        // 0x1021c3c0.
        header(d, text_.empty() ? str(kInvalidCommand) : str(kInvalidCommand) + ": " + text_);
        d.print("\n" + str(kTypeList) + "\n");
        d.print(str(kTypeHelp) + "\n");
        press_enter();
        break;
    case Mode::Granted:
        // 0x1021c890.
        header(d, str(kPasswordSucceeded));
        if (menu_ >= 0) {
            d.print("\n" + format(str(kAcceptedMenu), {text_}) + " " +
                    bracketed(def_.menus[static_cast<std::size_t>(menu_)].name));
        } else {
            d.print(format(str(kAcceptedEmail), {text_}));
        }
        press_enter();
        break;
    }
    return d;
}

void Terminal::type(std::string_view text) {
    if (hacking()) {
        return;
    }
    for (const char ch : text) {
        if (mode_ == Mode::Email && !keypad_) {
            // An email's screen asks the client for keys, not a line
            // (m_HackFlags 4, 0x10219240): each is sent as it is pressed
            // (client.dll 0x100c7166, "hackcmd %c"), and acted on at once.
            email_key(ch);
        } else if (ch >= 32 && ch < 127 && static_cast<int>(input_.size()) < columns_ - 4) {
            input_ += ch;
        }
    }
}

void Terminal::backspace() {
    if (hacking()) {
        return;
    }
    if (mode_ == Mode::Email && !keypad_) {
        email_key('\b'); // Sent as a key too: back to the list.
    } else if (!input_.empty()) {
        input_.pop_back();
    }
}

void Terminal::escape() {
    if (hacking()) {
        return; // "hackcmd quit", which AcceptCmd ignores meanwhile (0x1021a8d2).
    }
    if (mode_ == Mode::Password && !keypad_) {
        go_home(); // "quit" where a password is asked (0x10217f50, 0x1021c6a0).
        return;
    }
    closed_ = true;
}

void Terminal::ctrl_c() {
    if (hacking() || solved_) {
        return;
    }
    switch (mode_) {
    case Mode::Email:
        if (!keypad_) {
            email_key('\x03'); // CTRL is a key there like any other: back to the list.
        }
        return;
    case Mode::Text:
    case Mode::Invalid:
    case Mode::Granted:
        return; // The client sends only Enter and Escape there.
    default:
        // "hackcmd break" (client.dll 0x100c7159): the line "break", at
        // once. Only a computer's password makes an attempt of it
        // (0x1021a93b); elsewhere it is a line like any other, so a keypad
        // takes it for a wrong code (0x1021deb0).
        input_ = kBreak;
        enter();
        return;
    }
}

const std::string& Terminal::asked_password() const {
    return menu_ >= 0 ? def_.menus[static_cast<std::size_t>(menu_)].password : def_.email_password;
}

int Terminal::hack_difficulty() const {
    // 0x1021cae0: the menu's, if it has one above 0; else the computer's
    // own key. The email's is always the computer's: a "difficulty" at the
    // top of the file (seven have one) is never read (0x1021cba0).
    if (menu_ >= 0) {
        if (const int d = def_.menus[static_cast<std::size_t>(menu_)].difficulty.value_or(0); d > 0) {
            return d;
        }
    }
    return difficulty_;
}

char Terminal::random_letter() {
    // 0x10217200: of either case, as likely.
    hack_roll_ = hack_roll_ * 1664525u + 1013904223u;
    const std::uint32_t r = hack_roll_ >> 8;
    return static_cast<char>(((r >> 8) & 1 ? 'A' : 'a') + r % 26);
}

void Terminal::begin_hack() {
    // 0x10217b30. The roll is made at once, and its outputs fired, but the
    // player learns of it only when the time is up: with enough skill the
    // password is what gets typed, without it letters at random.
    const int skill = hooks_.hacking ? hooks_.hacking() : 0;
    hack_enough_ = skill >= hack_difficulty();
    if (hooks_.attempted) {
        hooks_.attempted(hack_enough_);
    }
    hack_roll_ = static_cast<std::uint32_t>(clock_ * 1000.0) * 2654435761u + 12345u;
    hack_line_ = asked_password();
    if (!hack_enough_) {
        for (char& c : hack_line_) {
            c = random_letter();
        }
    }
    hack_seconds_ = hooks_.hack_seconds ? hooks_.hack_seconds(skill) : 0.0;
    hack_until_ = clock_ + hack_seconds_;
    note_ = str(kMakingAttempt) + std::to_string(skill);
    type_hack();
    sounds_.push_back(TerminalSound::Typing);
}

void Terminal::type_hack() {
    // 0x10217d60: as much of the line as the time gone, from the left, and
    // letters at random, new ones each time, for the rest. (OpenBL's: 20
    // times a second, not each frame: a new text is a new picture of the
    // screen to make, some 3.5 ms.)
    hack_typed_ = clock_;
    const double gone = hack_seconds_ > 0 ? 1.0 - (hack_until_ - clock_) / hack_seconds_ : 1.0;
    const auto known = static_cast<std::size_t>(std::clamp(gone, 0.0, 1.0) * static_cast<double>(hack_line_.size()));
    hack_text_ = hack_line_.substr(0, known);
    while (hack_text_.size() < hack_line_.size()) {
        hack_text_ += random_letter();
    }
}

void Terminal::advance(double seconds) {
    clock_ += std::max(seconds, 0.0);
    if (hacking() && clock_ < hack_until_) {
        if (clock_ - hack_typed_ >= kFlicker) {
            type_hack();
        }
    } else if (hacking()) {
        // Done: the typing stops, and what it typed is given as the password.
        hack_until_ = -1;
        hack_text_.clear();
        note_.clear();
        sounds_.push_back(TerminalSound::Quiet);
        if (hack_enough_) {
            granted(asked_password());
        } else {
            // 0x1021c560: not "PASSWORD FAILED", as for the player's own,
            // but home, and why in the note.
            const int difficulty = hack_difficulty();
            go_home();
            sounds_.push_back(TerminalSound::Accept); // (The menu's: 0x1021c890.)
            note_ = str(kSkillTooLow) + std::to_string(difficulty);
        }
    }
    // A solved keypad lets the player go at its next tick (CPropKeypad's
    // slot 0xa4, 0x1021de70: the call "quit" makes, 0x10167fd0).
    if (keypad_ && solved_) {
        closed_ = true;
    }
}

void Terminal::go_home() {
    mode_ = Mode::Home;
    menu_ = -1;
    password_failed_ = false;
    input_.clear();
    note_.clear();
}

void Terminal::granted(const std::string& password) {
    // The password shown, and on Enter the menu or the email it guarded.
    input_.clear();
    password_failed_ = false;
    if (menu_ >= 0) {
        unlocked_[static_cast<std::size_t>(menu_)] = true;
    } else {
        email_unlocked_ = true;
    }
    text_ = password;
    mode_ = Mode::Granted;
    sounds_.push_back(TerminalSound::Accept);
}

void Terminal::open_menu(int menu) {
    menu_ = menu;
    input_.clear();
    const bool open = menu < 0 ? email_unlocked_ : unlocked_[static_cast<std::size_t>(menu)];
    if (!open) {
        mode_ = Mode::Password;
        password_failed_ = false;
        note_ = str(kPressCtrlC);
        sounds_.push_back(TerminalSound::Error); // The password screen's (0x1021b5e0).
        return;
    }
    if (menu < 0) {
        mode_ = Mode::EmailList;
        page_ = 0;
    } else {
        mode_ = Mode::Menu;
    }
    sounds_.push_back(TerminalSound::Accept);
}

sim::TerminalState Terminal::state() const {
    sim::TerminalState s;
    if (keypad_) {
        s.solved = solved_;
        return s;
    }
    for (std::size_t i = 0; i < unlocked_.size(); ++i) {
        s.unlocked.push_back(unlocked_[i] && !def_.menus[i].password.empty());
    }
    s.email_unlocked = email_unlocked_ && !def_.email_password.empty();
    for (std::size_t i = 0; i < read_.size(); ++i) {
        s.email_flags.push_back((read_[i] ? sim::TerminalState::kRead : 0) |
                                (deleted_[i] ? sim::TerminalState::kDeleted : 0));
    }
    return s;
}

void Terminal::restore(const sim::TerminalState& s) {
    if (keypad_) {
        solved_ = solved_ || s.solved;
        return;
    }
    for (std::size_t i = 0; i < unlocked_.size() && i < s.unlocked.size(); ++i) {
        unlocked_[i] = unlocked_[i] || s.unlocked[i];
    }
    email_unlocked_ = email_unlocked_ || s.email_unlocked;
    for (std::size_t i = 0; i < read_.size() && i < s.email_flags.size(); ++i) {
        read_[i] = read_[i] || (s.email_flags[i] & sim::TerminalState::kRead) != 0;
        deleted_[i] = deleted_[i] || (s.email_flags[i] & sim::TerminalState::kDeleted) != 0;
    }
}

namespace {
// The player's character, whose shared email a "global_email" computer reads.
const sim::Character* player_character(const sim::World& world) {
    const sim::Player* p = world.player();
    return p ? p->character() : nullptr;
}
} // namespace

sim::TerminalState kept_terminal_state(const sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    sim::TerminalState s;
    if (!e) {
        return s;
    }
    if (const sim::TerminalState* kept = e->terminal_state()) {
        s = *kept;
    }
    if (e->number("global_email") != 0) {
        if (const sim::Character* c = player_character(world)) {
            if (const auto it = c->global_email.find(e->targetname()); it != c->global_email.end()) {
                s.email_flags = it->second;
            }
        }
    }
    return s;
}

void keep_terminal_state(sim::World& world, sim::EntityId id, sim::TerminalState state) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    if (e->number("global_email") != 0) {
        if (sim::Player* p = world.player(); p && p->character()) {
            p->character()->global_email[e->targetname()] = state.email_flags;
        }
    }
    if (sim::TerminalState* kept = e->terminal_state()) {
        *kept = std::move(state);
    }
}

void Terminal::read_email(std::size_t index) {
    email_ = index;
    mode_ = Mode::Email;
    input_.clear();
    if (!read_[index]) {
        read_[index] = true;
        if (!def_.emails[index].runscript.empty() && hooks_.run) {
            hooks_.run(def_.emails[index].runscript);
        }
    }
}

void Terminal::email_key(char key) {
    // 0x1021b9c0's email half: n and p move along the list (at its ends the
    // same email is shown again), d deletes it (0x1021a560) and shows the
    // list, m shows the list, q goes home (0x1021c890). A key that is none
    // of them is refused, and AcceptCmd (0x1021a91c) shows the list.
    const auto shown = emails();
    const auto at = std::find(shown.begin(), shown.end(), email_);
    const std::size_t pos = at == shown.end() ? 0 : static_cast<std::size_t>(at - shown.begin());
    switch (std::tolower(static_cast<unsigned char>(key))) {
    case 'n':
        if (pos + 1 < shown.size()) {
            read_email(shown[pos + 1]);
        }
        return;
    case 'p':
        if (pos > 0) {
            read_email(shown[pos - 1]);
        }
        return;
    case 'd':
        deleted_[email_] = true;
        mode_ = Mode::EmailList;
        return;
    case 'q':
        mode_ = Mode::Home;
        menu_ = -1;
        return;
    default: // 'm', and any other key.
        mode_ = Mode::EmailList;
        return;
    }
}

void Terminal::enter() {
    if (hacking()) {
        return;
    }
    const std::string line = trim(input_);
    input_.clear();
    note_.clear(); // A line given closes the note (the InfoCtrl message 2).
    if (keypad_) {
        keypad_code(line);
        return;
    }
    switch (mode_) {
    case Mode::Text:
    case Mode::Invalid:
        mode_ = after_text_;
        if (mode_ != Mode::Menu) {
            menu_ = -1;
        }
        return;
    case Mode::Granted:
        open_menu(menu_);
        return;
    case Mode::Password: {
        if (formats::iequals(line, kBreak)) {
            begin_hack(); // CTRL-C, or the word typed (0x1021a93b).
        } else if (line.empty() || formats::iequals(line, str(kQuit))) {
            go_home(); // 0x10217f50, 0x1021c6a0.
        } else if (formats::iequals(line, asked_password())) {
            granted(asked_password());
        } else {
            password_failed_ = true;
            note_ = str(kPressCtrlC);
            sounds_.push_back(TerminalSound::Error);
        }
        return;
    }
    case Mode::EmailList: {
        // 0x1021b9c0: a number reads that email; otherwise the first
        // letter, without case: [n]ext or [p]rev page, [q]uit home.
        // Anything else shows the list again.
        const auto shown = emails();
        const char key = line.empty() ? '\0' : static_cast<char>(std::tolower(static_cast<unsigned char>(line[0])));
        if (const int n = std::atoi(line.c_str()); n >= 1 && n <= static_cast<int>(shown.size())) {
            read_email(shown[static_cast<std::size_t>(n - 1)]);
        } else if (key == 'n') {
            if ((page_ + 1) * kEmailsPerPage < shown.size()) {
                ++page_;
            }
        } else if (key == 'p') {
            page_ = page_ > 0 ? page_ - 1 : 0;
        } else if (key == 'q') {
            mode_ = Mode::Home;
            menu_ = -1;
        }
        return;
    }
    case Mode::Email:
        email_key('\r'); // Enter is a key there too: back to the list.
        return;
    default:
        command(line);
        return;
    }
}

void Terminal::command(const std::string& line) {
    if (line.empty()) {
        return;
    }
    if (formats::iequals(line, str(kQuit))) {
        closed_ = true;
        return;
    }
    if (formats::iequals(line, str(kHelp))) {
        mode_ = Mode::Help;
        return;
    }
    if (formats::iequals(line, str(kHome))) {
        mode_ = Mode::Home;
        menu_ = -1;
        sounds_.push_back(TerminalSound::Accept);
        return;
    }
    if (formats::iequals(line, str(kList))) {
        // The menus and the commands here: the screen it came from.
        if (mode_ == Mode::Help) {
            mode_ = menu_ >= 0 ? Mode::Menu : Mode::Home;
        }
        return;
    }
    if (!def_.emails.empty() && formats::iequals(line, str(kEmail))) {
        open_menu(-1);
        return;
    }
    for (std::size_t i = 0; i < def_.menus.size(); ++i) {
        if (formats::iequals(line, def_.menus[i].name)) {
            open_menu(static_cast<int>(i));
            return;
        }
    }
    // A command of the menu it is in: its text, its trigger, its script.
    if (mode_ == Mode::Menu) {
        for (const formats::TerminalFunction& f : def_.menus[static_cast<std::size_t>(menu_)].functions) {
            if (function_shown(f) && formats::iequals(line, f.name)) {
                if (f.trigger && hooks_.trigger) {
                    hooks_.trigger(*f.trigger);
                }
                if (!f.runscript.empty() && hooks_.run) {
                    hooks_.run(f.runscript);
                }
                text_title_ = def_.menus[static_cast<std::size_t>(menu_)].description;
                text_ = f.runtext;
                after_text_ = Mode::Menu;
                mode_ = Mode::Text;
                return;
            }
        }
    }
    // No such menu or command: said so, until Enter.
    after_text_ = mode_ == Mode::Menu ? Mode::Menu : Mode::Home;
    text_ = line;
    mode_ = Mode::Invalid;
    sounds_.push_back(TerminalSound::Error);
}

} // namespace openbl::game
