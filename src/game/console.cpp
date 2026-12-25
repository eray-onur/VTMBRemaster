#include "openbl/game/console.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace openbl::game {

namespace {

// The lines kept (OpenBL's: the original's RichText keeps its own count of
// characters, not measured).
constexpr std::size_t kMaxLines = 4096;
// The history's length (0x10013180 drops the oldest past 100).
constexpr std::size_t kMaxHistory = 100;
// Aliases and exec'd files running each other (OpenBL's guard).
constexpr int kMaxDepth = 32;

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

bool starts_with_nocase(std::string_view s, std::string_view prefix) {
    return s.size() >= prefix.size() &&
           std::equal(prefix.begin(), prefix.end(), s.begin(), [](char a, char b) {
               return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
           });
}

bool contains_nocase(std::string_view s, std::string_view part) {
    return lower(s).find(lower(part)) != std::string::npos;
}

std::string_view trim_left(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    return s;
}

std::string join(const Console::Args& args, std::size_t from) {
    std::string out;
    for (std::size_t i = from; i < args.size(); ++i) {
        if (i > from) {
            out += ' ';
        }
        out += args[i];
    }
    return out;
}

// A cvar's number as the console writes it back: whole numbers without a
// fraction, others with as many digits as they need.
std::string number(double v) {
    char buf[64];
    if (std::abs(v - std::round(v)) < 1e-6 && std::abs(v) < 1e15) {
        std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(std::llround(v)));
    } else {
        std::snprintf(buf, sizeof(buf), "%g", v);
    }
    return buf;
}

} // namespace

Console::Console() { add_builtins(); }

Console::~Console() = default;

void Console::add_command(std::string name, std::string help, Handler run) {
    Entry e;
    e.name = std::move(name);
    e.help = std::move(help);
    e.run = std::move(run);
    std::string key = lower(e.name);
    entries_[std::move(key)] = std::move(e);
}

void Console::add_cvar(std::string name, std::string value, std::string help,
                       std::function<void(const std::string&)> changed) {
    Entry e;
    e.name = std::move(name);
    e.help = std::move(help);
    e.is_cvar = true;
    e.value = std::move(value);
    e.set = std::move(changed);
    std::string key = lower(e.name);
    entries_[std::move(key)] = std::move(e);
}

void Console::add_cvar(std::string name, std::string help, std::function<std::string()> get,
                       std::function<void(const std::string&)> set) {
    Entry e;
    e.name = std::move(name);
    e.help = std::move(help);
    e.is_cvar = true;
    e.get = std::move(get);
    e.set = std::move(set);
    std::string key = lower(e.name);
    entries_[std::move(key)] = std::move(e);
}

Console::Entry* Console::find(std::string_view name) {
    const auto it = entries_.find(lower(name));
    return it == entries_.end() ? nullptr : &it->second;
}

const Console::Entry* Console::find(std::string_view name) const {
    const auto it = entries_.find(lower(name));
    return it == entries_.end() ? nullptr : &it->second;
}

bool Console::has(std::string_view name) const { return find(name) != nullptr; }

bool Console::is_cvar(std::string_view name) const {
    const Entry* e = find(name);
    return e && e->is_cvar;
}

bool Console::aliased(std::string_view name) const {
    return aliases_.contains(lower(name));
}

bool Console::takes(std::string_view name) const {
    return has(name) || aliased(name) || name.find('(') != std::string_view::npos;
}

void Console::each_cvar(const std::function<void(const std::string&, const std::string&)>& see) const {
    for (const auto& [_, e] : entries_) {
        if (e.is_cvar) {
            see(e.name, e.get ? e.get() : e.value);
        }
    }
}

std::optional<std::string> Console::cvar(std::string_view name) const {
    const Entry* e = find(name);
    if (!e || !e->is_cvar) {
        return std::nullopt;
    }
    return e->get ? e->get() : e->value;
}

bool Console::set_cvar(std::string_view name, std::string_view value) {
    Entry* e = find(name);
    if (!e || !e->is_cvar) {
        return false;
    }
    const std::string v(value);
    if (!e->get) {
        e->value = v;
    }
    if (e->set) {
        e->set(v);
    }
    if (heard_) {
        heard_(e->name, e->get ? e->get() : e->value);
    }
    return true;
}

void Console::set_fallback(std::function<void(std::string_view text)> fallback) { fallback_ = std::move(fallback); }

void Console::set_reader(std::function<std::optional<std::string>(std::string_view path)> reader) {
    reader_ = std::move(reader);
}

std::vector<std::string> Console::split(std::string_view text) {
    std::vector<std::string> out;
    std::string current;
    bool quoted = false;
    for (const char c : text) {
        if (c == '\n' || c == '\r') {
            quoted = false; // A quote left open ends at the line break.
            out.push_back(std::move(current));
            current.clear();
            continue;
        }
        if (c == '"') {
            quoted = !quoted;
        } else if (c == ';' && !quoted) {
            out.push_back(std::move(current));
            current.clear();
            continue;
        }
        current += c;
    }
    out.push_back(std::move(current));
    std::erase_if(out, [](const std::string& s) { return trim_left(s).empty(); });
    return out;
}

Console::Args Console::tokenize(std::string_view command) {
    Args args;
    std::size_t i = 0;
    while (i < command.size()) {
        while (i < command.size() && std::isspace(static_cast<unsigned char>(command[i]))) {
            ++i;
        }
        if (i >= command.size() || command.substr(i, 2) == "//") {
            break;
        }
        std::string token;
        if (command[i] == '"') {
            ++i;
            while (i < command.size() && command[i] != '"') {
                token += command[i++];
            }
            ++i; // The closing quote.
        } else {
            while (i < command.size() && !std::isspace(static_cast<unsigned char>(command[i])) && command[i] != '"') {
                token += command[i++];
            }
        }
        args.push_back(std::move(token));
    }
    return args;
}

void Console::execute(std::string_view text, Source source) {
    for (const std::string& command : split(text)) {
        run_command(command, source, 0);
    }
}

void Console::run_command(std::string_view command, Source source, int depth) {
    const Args args = tokenize(command);
    if (args.empty()) {
        return;
    }
    if (depth > kMaxDepth) {
        print("Alias or exec nested too deep: " + args[0] + "\n");
        return;
    }
    if (const auto alias = aliases_.find(lower(args[0])); alias != aliases_.end()) {
        const std::string body = alias->second; // The alias may redefine itself.
        for (const std::string& c : split(body)) {
            run_command(c, source, depth + 1);
        }
        return;
    }
    if (Entry* e = find(args[0])) {
        if (!e->is_cvar) {
            // The handler may add or remove commands: keep it alive meanwhile.
            const Handler run = e->run;
            if (run) {
                const Source from = std::exchange(source_, source);
                const int in = std::exchange(depth_, depth);
                run(args);
                source_ = from;
                depth_ = in;
            }
        } else if (args.size() >= 2) {
            set_cvar(args[0], args[1]);
        } else {
            print_cvar(*e);
        }
        return;
    }
    if (fallback_ && (source == Source::Typed || command.find('(') != std::string_view::npos)) {
        fallback_(trim_left(command));
    } else if (source == Source::Typed) {
        print("Unknown command \"" + args[0] + "\"\n");
    } else {
        dprint("Unknown command \"" + args[0] + "\"\n");
    }
}

void Console::submit(std::string_view text) {
    print("] " + std::string(text) + "\n");
    execute(text, Source::Typed);
    remember(text);
}

void Console::print_cvar(const Entry& e) {
    print("\"" + e.name + "\" = \"" + (e.get ? e.get() : e.value) + "\"\n");
}

bool Console::log_to(const std::filesystem::path& file) {
    std::lock_guard lock(output_mutex_);
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    log_.open(file, std::ios::binary | std::ios::app);
    if (!log_) {
        return false;
    }
    for (std::size_t i = 0; i < lines_.size(); ++i) {
        log_ << lines_[i].text;
        if (i + 1 < lines_.size() || !line_open_) {
            log_ << '\n';
        }
    }
    log_.flush();
    return true;
}

void Console::print(std::string_view text, Tone tone) {
    std::lock_guard lock(output_mutex_);
    if (log_.is_open()) {
        log_ << text;
        log_.flush();
    }
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        std::string_view piece = text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
        if (!piece.empty() || end != std::string_view::npos) {
            if (!line_open_) {
                lines_.push_back({{}, tone});
                line_open_ = true;
            }
            for (const char c : piece) {
                if (c == '\t') {
                    lines_.back().text += "    ";
                } else if (c != '\r') {
                    lines_.back().text += c;
                }
            }
        }
        if (end == std::string_view::npos) {
            break;
        }
        line_open_ = false;
        start = end + 1;
    }
    if (lines_.size() > kMaxLines) {
        lines_.erase(lines_.begin(), lines_.begin() + static_cast<std::ptrdiff_t>(lines_.size() - kMaxLines));
    }
    ++revision_;
}

void Console::dprint(std::string_view text) {
    const auto developer = cvar("developer");
    if (developer && std::atof(developer->c_str()) != 0.0) {
        print(text, Tone::Developer);
    }
}

void Console::clear() {
    std::lock_guard lock(output_mutex_);
    lines_.clear();
    line_open_ = false;
    ++revision_;
}

std::vector<Console::Line> Console::lines() const {
    std::lock_guard lock(output_mutex_);
    return lines_;
}

bool Console::last_line_open() const {
    std::lock_guard lock(output_mutex_);
    return line_open_;
}

std::uint64_t Console::revision() const {
    std::lock_guard lock(output_mutex_);
    return revision_;
}

void Console::remember(std::string_view text) {
    // OpenBL's: an empty line is not kept (it would only be a blank step
    // through the history).
    if (text.empty()) {
        return;
    }
    while (history_.size() >= kMaxHistory) {
        history_.erase(history_.begin());
    }
    if (const auto it = std::find(history_.rbegin(), history_.rend(), text); it != history_.rend()) {
        history_.erase(std::next(it).base());
    }
    history_.emplace_back(text);
}

std::vector<Console::Completion> Console::completions(std::string_view partial) const {
    std::vector<Completion> out;
    if (partial.empty()) {
        for (const std::string& h : history_) {
            out.push_back({h, h});
        }
        return out;
    }
    for (const auto& [key, e] : entries_) { // By lower-case name: sorted.
        if (!starts_with_nocase(e.name, partial)) {
            continue;
        }
        out.push_back({e.is_cvar ? e.name + " \"" + (e.get ? e.get() : e.value) + "\"" : e.name, e.name});
    }
    return out;
}

void Console::add_builtins() {
    add_command("echo", "Echo text to console.", [this](const Args& a) { print(join(a, 1) + "\n"); });
    add_command("clear", "Clear all console output.", [this](const Args&) { clear(); });
    add_cvar("developer", "0", "Show developer messages.");
    add_command("help", "Find help about a convar/concommand.", [this](const Args& a) {
        if (a.size() < 2) {
            print("Usage:  help <cvarname>\n");
            return;
        }
        const Entry* e = find(a[1]);
        if (!e) {
            print("help:  no cvar or command named " + a[1] + "\n");
            return;
        }
        if (e->is_cvar) {
            print_cvar(*e);
        } else {
            print("\"" + e->name + "\"\n");
        }
        if (!e->help.empty()) {
            print(" - " + e->help + "\n");
        }
    });
    add_command("find", "Find concommands with the specified string in their name/help text.", [this](const Args& a) {
        if (a.size() < 2) {
            print("Usage:  find <string>\n");
            return;
        }
        for (const auto& [key, e] : entries_) {
            if (!contains_nocase(e.name, a[1]) && !contains_nocase(e.help, a[1])) {
                continue;
            }
            if (e.is_cvar) {
                print_cvar(e);
            } else {
                print("\"" + e.name + "\"\n");
            }
            if (!e.help.empty()) {
                print(" - " + e.help + "\n");
            }
        }
    });
    add_command("cmdlist", "List all console commands.", [this](const Args& a) {
        const std::string prefix = a.size() >= 2 ? a[1] : "";
        int n = 0;
        for (const auto& [key, e] : entries_) {
            if (!e.is_cvar && starts_with_nocase(e.name, prefix)) {
                print(e.name + (e.help.empty() ? "" : " : " + e.help) + "\n");
                ++n;
            }
        }
        print("--------------\n" + std::to_string(n) + " commands\n");
    });
    add_command("cvarlist", "Show the list of convars/concommands.", [this](const Args& a) {
        const std::string prefix = a.size() >= 2 ? a[1] : "";
        int n = 0;
        for (const auto& [key, e] : entries_) {
            if (e.is_cvar && starts_with_nocase(e.name, prefix)) {
                print(e.name + " : " + (e.get ? e.get() : e.value) + (e.help.empty() ? "" : " : " + e.help) + "\n");
                ++n;
            }
        }
        print("--------------\n" + std::to_string(n) + " convars for [" + prefix + "]\n");
    });
    add_command("alias", "Alias a command.", [this](const Args& a) {
        if (a.size() < 2) {
            print("Current alias commands:\n");
            for (const auto& [name, body] : aliases_) {
                print(name + " : " + body + "\n");
            }
            return;
        }
        if (a.size() == 2) {
            const auto it = aliases_.find(lower(a[1]));
            print(it == aliases_.end() ? "Alias " + a[1] + " not found\n" : a[1] + " : " + it->second + "\n");
            return;
        }
        aliases_[lower(a[1])] = join(a, 2);
    });
    add_command("exec", "Execute script file.", [this](const Args& a) {
        if (a.size() < 2) {
            print("exec <filename>: execute a script file\n");
            return;
        }
        std::string name = a[1];
        if (name.find('.') == std::string::npos) {
            name += ".cfg";
        }
        const auto text = reader_ ? reader_("cfg/" + name) : std::nullopt;
        if (!text) {
            print("couldn't exec " + name + "\n");
            return;
        }
        for (const std::string& c : split(*text)) {
            run_command(c, source_, depth_ + 1);
        }
    });
    add_command("incrementvar", "Increment specified convar value.", [this](const Args& a) {
        if (a.size() < 5) {
            print("Usage:  incrementvar varName minValue maxValue delta\n");
            return;
        }
        const auto v = cvar(a[1]);
        if (!v) {
            print("Unknown cvar \"" + a[1] + "\"\n");
            return;
        }
        const double lo = std::atof(a[2].c_str()), hi = std::atof(a[3].c_str()), delta = std::atof(a[4].c_str());
        double value = std::atof(v->c_str()) + delta;
        if (value > hi) {
            value = lo;
        } else if (value < lo) {
            value = hi;
        }
        set_cvar(a[1], number(value));
    });
}

std::unique_ptr<Console::Capture> Console::capture(std::ostream& stream) {
    return std::make_unique<Capture>(*this, stream);
}

Console::Capture::Capture(Console& console, std::ostream& stream)
    : console_(console), stream_(stream), original_(stream.rdbuf()) {
    stream_.rdbuf(this);
}

Console::Capture::~Capture() { stream_.rdbuf(original_); }

Console::Capture::int_type Console::Capture::overflow(int_type ch) {
    if (traits_type::eq_int_type(ch, traits_type::eof())) {
        return traits_type::not_eof(ch);
    }
    std::lock_guard lock(mutex_);
    const char c = traits_type::to_char_type(ch);
    if (original_) {
        original_->sputc(c);
    }
    console_.print(std::string_view(&c, 1));
    return ch;
}

std::streamsize Console::Capture::xsputn(const char* s, std::streamsize n) {
    std::lock_guard lock(mutex_);
    if (original_) {
        original_->sputn(s, n);
    }
    console_.print(std::string_view(s, static_cast<std::size_t>(n)));
    return n;
}

int Console::Capture::sync() {
    std::lock_guard lock(mutex_);
    return original_ ? original_->pubsync() : 0;
}

} // namespace openbl::game
