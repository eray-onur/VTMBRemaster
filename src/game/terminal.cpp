#include "openbl/game/terminal.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace openbl::game {
namespace {

// Hacking_Strings' numbers.
enum : int {
    kChangedToMenu = 1,
    kAvailableMenus = 2,
    kAvailableCommands = 3,
    kNoCommands = 4,
    kInvalidCommand = 5,
    kTypeHelp = 7,
    kHelpFirst = 8,
    kHelpLast = 11,
    kPassword = 12,
    kPasswordRequired = 14,
    kPasswordFailed = 15,
    kPasswordSucceeded = 16,
    kHome = 17,
    kPressEnter = 18,
    kAcceptedMenu = 19,
    kHelpInformation = 20,
    kFrom = 22,
    kSubject = 23,
    kNext = 24,
    kPrev = 25,
    kDelete = 26,
    kMenuKey = 27,
    kQuitKey = 28,
    kEmailFor = 29,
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
      columns_(std::max(columns, 16)), rows_(std::max(rows, 8)), difficulty_(difficulty), hooks_(std::move(hooks)) {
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
    : strings_(std::move(strings)), columns_(std::max(columns, 8)), rows_(std::max(rows, 3)), difficulty_(difficulty),
      hooks_(std::move(hooks)) {
    keypad_ = true;
    mode_ = Mode::Password;
    title_ = std::move(title);
    passcode_ = std::move(passcode);
}

void Terminal::keypad_code(const std::string& code) {
    message_.clear();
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

std::vector<std::string> Terminal::wrap(std::string_view text) const {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t nl = std::min(text.find('\n', start), text.size());
        std::string_view para = text.substr(start, nl - start);
        std::string line;
        std::size_t i = 0;
        while (i < para.size()) {
            std::size_t sp = para.find(' ', i);
            if (sp == std::string_view::npos) {
                sp = para.size();
            }
            std::string word(para.substr(i, sp - i));
            while (static_cast<int>(word.size()) > columns_) { // A word longer than a row.
                if (!line.empty()) {
                    out.push_back(line);
                    line.clear();
                }
                out.push_back(word.substr(0, static_cast<std::size_t>(columns_)));
                word.erase(0, static_cast<std::size_t>(columns_));
            }
            const std::size_t need = line.empty() ? word.size() : line.size() + 1 + word.size();
            if (static_cast<int>(need) > columns_) {
                out.push_back(line);
                line = word;
            } else {
                line = line.empty() ? word : line + " " + word;
            }
            i = sp + 1;
        }
        out.push_back(line);
        if (nl >= text.size()) {
            break;
        }
        start = nl + 1;
    }
    return out;
}

std::vector<std::string> Terminal::box(std::string_view title) const {
    return box(std::vector<std::string>{std::string(title)});
}

std::vector<std::string> Terminal::box(const std::vector<std::string>& lines) const {
    const std::size_t inner = static_cast<std::size_t>(columns_ - 2);
    const std::string edge = "+" + std::string(inner, '-') + "+";
    std::vector<std::string> out{edge};
    for (const std::string& l : lines) {
        std::string t = l.substr(0, inner);
        const std::size_t left = (inner - t.size()) / 2;
        out.push_back("|" + std::string(left, ' ') + t + std::string(inner - left - t.size(), ' ') + "|");
    }
    out.push_back(edge);
    return out;
}

std::string Terminal::prompt() const {
    const std::string where = mode_ == Mode::Menu && menu_ >= 0 ? def_.menus[static_cast<std::size_t>(menu_)].name
                                                                : str(kHome);
    return std::string(1, def_.brackets[0]) + user_ + "@" + where + std::string(1, def_.brackets[1]) + " " + input_;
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

std::vector<std::string> Terminal::screen() const {
    if (keypad_) {
        // The title at the top (0x1021df90), the foot as the code stands.
        std::vector<std::string> lines = wrap(title_);
        // (A hack's messages under the title: OpenBL's; the original's keypad shows none.)
        lines.insert(lines.end(), message_.begin(), message_.end());
        lines.resize(static_cast<std::size_t>(rows_));
        const std::size_t last = static_cast<std::size_t>(rows_ - 1);
        if (solved_) {
            lines[last] = str(kPasswordSucceeded);
        } else {
            if (failed_ && rows_ >= 2) {
                lines[last - 1] = str(kPasswordFailed);
            }
            lines[last] = str(kPassword) + input_;
        }
        for (std::string& line : lines) {
            if (static_cast<int>(line.size()) > columns_) {
                line.resize(static_cast<std::size_t>(columns_));
            }
        }
        return lines;
    }
    std::vector<std::string> body, foot;
    const auto add = [&](std::vector<std::string>& to, const std::vector<std::string>& lines) {
        to.insert(to.end(), lines.begin(), lines.end());
    };
    const auto home_menus = [&]() {
        std::vector<std::string> lines{str(kAvailableMenus) + ":"};
        if (!def_.emails.empty()) {
            lines.push_back("   " + str(kEmail));
        }
        for (const formats::TerminalMenu& m : def_.menus) {
            lines.push_back("   " + m.name);
        }
        return lines;
    };
    switch (mode_) {
    case Mode::Home:
    case Mode::Help: {
        if (mode_ == Mode::Help) {
            add(body, box(str(kHelpInformation)));
            for (int i = kHelpFirst; i <= kHelpLast; ++i) {
                add(body, wrap(str(i)));
                body.emplace_back();
            }
        } else {
            add(body, box(def_.logon));
            if (!def_.emails.empty()) {
                const auto shown = emails();
                const auto unread = std::count_if(shown.begin(), shown.end(), [&](std::size_t i) { return !read_[i]; });
                add(body, wrap(format(str(kYouHave), {std::to_string(shown.size()), std::to_string(unread)})));
            }
            body.push_back(str(kHomeMenu));
            body.emplace_back();
            add(body, home_menus());
            body.emplace_back();
            body.push_back(str(kAvailableCommands) + ":");
            body.push_back("   " + str(kHelp));
            body.push_back("   " + str(kQuit));
        }
        add(body, message_);
        foot = {str(kTypeMenuOrCommand), prompt()};
        break;
    }
    case Mode::Menu: {
        const formats::TerminalMenu& m = def_.menus[static_cast<std::size_t>(menu_)];
        add(body, box(m.description.empty() ? m.name : m.description));
        body.push_back(str(kCurrentMenu) + ": " + m.name);
        body.emplace_back();
        body.push_back(str(kAvailableCommands) + ":");
        bool any = false;
        for (const formats::TerminalFunction& f : m.functions) {
            if (function_shown(f)) {
                std::string line = "   " + f.name;
                if (!f.description.empty()) {
                    line += "  " + f.description;
                }
                body.push_back(line.substr(0, static_cast<std::size_t>(columns_)));
                any = true;
            }
        }
        if (!any) {
            body.push_back("   " + str(kNoCommands));
        }
        body.push_back("   " + str(kHome));
        add(body, message_);
        foot = {str(kTypeMenuOrCommand), prompt()};
        break;
    }
    case Mode::Password:
        add(body, box(str(kPasswordRequired)));
        add(body, message_);
        foot = {str(kPassword) + " " + input_};
        break;
    case Mode::EmailList: {
        add(body, box(str(kEmailFor) + " " + def_.email_username));
        const auto shown = emails();
        const std::size_t per = static_cast<std::size_t>(std::max(1, rows_ - 3 - 3));
        const std::size_t first = page_ * per;
        for (std::size_t k = first; k < std::min(shown.size(), first + per); ++k) {
            body.push_back(("[" + std::to_string(k + 1) + "]" + def_.emails[shown[k]].subject)
                               .substr(0, static_cast<std::size_t>(columns_)));
        }
        add(body, message_);
        foot = {format(str(kTotalEmails), {std::to_string(shown.size()), shown.empty() ? "0" : std::to_string(first + 1),
                                            std::to_string(std::min(shown.size(), first + per))}),
                format(str(kForMore), {str(kNext), str(kPrev)}), format(str(kToExit), {str(kQuitKey)}) + input_};
        break;
    }
    case Mode::Email: {
        const formats::TerminalEmail& e = def_.emails[email_];
        body.push_back("<" + str(kSubject) + "> " + e.subject);
        body.push_back("<" + str(kFrom) + "> " + e.sender);
        body.emplace_back();
        add(body, wrap(e.body));
        foot = {str(kNext) + ", " + str(kPrev) + ", " + str(kDelete) + ", " + str(kMenuKey) + ",",
                str(kQuitKey) + ": " + input_};
        break;
    }
    case Mode::Text:
        add(body, text_);
        foot = {str(kPressEnter)};
        break;
    }
    // The body from the top, the foot at the bottom.
    const std::size_t room = static_cast<std::size_t>(rows_) - std::min(foot.size(), static_cast<std::size_t>(rows_));
    body.resize(room);
    add(body, foot);
    for (std::string& line : body) {
        if (static_cast<int>(line.size()) > columns_) {
            line.resize(static_cast<std::size_t>(columns_));
        }
    }
    return body;
}

void Terminal::type(std::string_view text) {
    if (hacking()) {
        return;
    }
    for (const char ch : text) {
        if (ch >= 32 && ch < 127 && static_cast<int>(input_.size()) < columns_ - 4) {
            input_ += ch;
        }
    }
}

void Terminal::backspace() {
    if (!input_.empty() && !hacking()) {
        input_.pop_back();
    }
}

void Terminal::escape() {
    closed_ = true;
}

void Terminal::ctrl_c() {
    if (mode_ != Mode::Password || hacking() || solved_) {
        return;
    }
    // The hack: the guarded menu's difficulty, else the terminal's, else the
    // entity's; the Hacking feat at least that makes the attempt.
    int difficulty = difficulty_;
    if (menu_ >= 0 && def_.menus[static_cast<std::size_t>(menu_)].difficulty) {
        difficulty = *def_.menus[static_cast<std::size_t>(menu_)].difficulty;
    } else if (menu_ < 0 && def_.difficulty) {
        difficulty = *def_.difficulty;
    }
    const int skill = hooks_.hacking ? hooks_.hacking() : 0;
    if (skill < difficulty) {
        message_ = wrap(str(kSkillTooLow) + std::to_string(difficulty));
        return;
    }
    message_ = wrap(str(kMakingAttempt) + std::to_string(skill));
    hack_until_ = clock_ + (hooks_.hack_seconds ? hooks_.hack_seconds(skill) : 0.0);
}

void Terminal::advance(double seconds) {
    clock_ += std::max(seconds, 0.0);
    if (hacking() && clock_ >= hack_until_ && keypad_) {
        hack_until_ = -1;
        input_.clear();
        keypad_code(passcode_);
    } else if (hacking() && clock_ >= hack_until_) {
        hack_until_ = -1;
        granted(menu_ >= 0 ? def_.menus[static_cast<std::size_t>(menu_)].password : def_.email_password);
    }
}

void Terminal::granted(const std::string& password) {
    input_.clear();
    if (menu_ >= 0) {
        unlocked_[static_cast<std::size_t>(menu_)] = true;
        const std::string name = def_.menus[static_cast<std::size_t>(menu_)].name;
        open_menu(menu_);
        message_ = wrap(format(str(kAcceptedMenu), {password}) + name);
    } else {
        email_unlocked_ = true;
        open_menu(-1);
        message_ = wrap(format(str(kAcceptedEmail), {password}));
    }
}

void Terminal::open_menu(int menu) {
    menu_ = menu;
    message_.clear();
    input_.clear();
    const bool open = menu < 0 ? email_unlocked_ : unlocked_[static_cast<std::size_t>(menu)];
    if (!open) {
        mode_ = Mode::Password;
        return;
    }
    if (menu < 0) {
        mode_ = Mode::EmailList;
        page_ = 0;
    } else {
        mode_ = Mode::Menu;
    }
}

void Terminal::read_email(std::size_t index) {
    email_ = index;
    mode_ = Mode::Email;
    input_.clear();
    message_.clear();
    if (!read_[index]) {
        read_[index] = true;
        if (!def_.emails[index].runscript.empty() && hooks_.run) {
            hooks_.run(def_.emails[index].runscript);
        }
    }
}

void Terminal::enter() {
    if (hacking()) {
        return;
    }
    const std::string line = trim(input_);
    input_.clear();
    if (keypad_) {
        keypad_code(line);
        return;
    }
    switch (mode_) {
    case Mode::Text:
        mode_ = after_text_;
        message_.clear();
        return;
    case Mode::Password: {
        const std::string& password = menu_ >= 0 ? def_.menus[static_cast<std::size_t>(menu_)].password
                                                 : def_.email_password;
        if (formats::iequals(line, password)) {
            granted(line);
        } else {
            message_ = wrap(str(kPasswordFailed));
        }
        return;
    }
    case Mode::EmailList: {
        const auto shown = emails();
        if (formats::iequals(line, "q") || formats::iequals(line, str(kQuit))) {
            mode_ = Mode::Home;
            menu_ = -1;
            message_.clear();
        } else if (formats::iequals(line, "n")) {
            const std::size_t per = static_cast<std::size_t>(std::max(1, rows_ - 6));
            if ((page_ + 1) * per < shown.size()) {
                ++page_;
            }
        } else if (formats::iequals(line, "p")) {
            page_ = page_ > 0 ? page_ - 1 : 0;
        } else if (const int n = std::atoi(line.c_str()); n >= 1 && n <= static_cast<int>(shown.size())) {
            read_email(shown[static_cast<std::size_t>(n - 1)]);
        } else if (!line.empty()) {
            message_ = wrap(str(kInvalidCommand));
        }
        return;
    }
    case Mode::Email: {
        const auto shown = emails();
        const auto at = std::find(shown.begin(), shown.end(), email_);
        const std::size_t pos = at == shown.end() ? 0 : static_cast<std::size_t>(at - shown.begin());
        const auto leave = [&]() {
            if (def_.emails[email_].autodelete) {
                deleted_[email_] = true;
            }
        };
        if (formats::iequals(line, "n") && pos + 1 < shown.size()) {
            leave();
            read_email(shown[pos + 1]);
        } else if (formats::iequals(line, "p") && pos > 0) {
            leave();
            read_email(shown[pos - 1]);
        } else if (formats::iequals(line, "d")) {
            deleted_[email_] = true;
            mode_ = Mode::EmailList;
        } else if (formats::iequals(line, "m")) {
            leave();
            mode_ = Mode::EmailList;
        } else if (formats::iequals(line, "q")) {
            leave();
            mode_ = Mode::Home;
            menu_ = -1;
        }
        return;
    }
    default:
        command(line);
        return;
    }
}

void Terminal::command(const std::string& line) {
    message_.clear();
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
        return;
    }
    if (formats::iequals(line, str(kList))) {
        message_.push_back(str(kAvailableMenus) + ":");
        if (!def_.emails.empty()) {
            message_.push_back("   " + str(kEmail));
        }
        for (const formats::TerminalMenu& m : def_.menus) {
            message_.push_back("   " + m.name);
        }
        if (mode_ == Mode::Menu) {
            message_.push_back(str(kAvailableCommands) + ":");
            for (const formats::TerminalFunction& f : def_.menus[static_cast<std::size_t>(menu_)].functions) {
                if (function_shown(f)) {
                    message_.push_back("   " + f.name);
                }
            }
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
                text_ = box(f.description.empty() ? f.name : f.description);
                const auto body = wrap(f.runtext);
                text_.insert(text_.end(), body.begin(), body.end());
                after_text_ = Mode::Menu;
                mode_ = Mode::Text;
                return;
            }
        }
    }
    message_ = wrap(str(kInvalidCommand));
    const auto help = wrap(str(kTypeHelp));
    message_.insert(message_.end(), help.begin(), help.end());
}

} // namespace openbl::game
