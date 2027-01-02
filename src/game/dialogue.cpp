#include "openbl/game/dialogue.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/vdata.hpp"
#include "openbl/sim/player.hpp"

#include <cctype>
#include <cstdlib>
#include <initializer_list>
#include <utility>
#include <regex>
#include <vector>

namespace openbl::game {

namespace {

using formats::iequals;

std::string lower_trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

bool contains(const std::string& lowered, std::initializer_list<const char*> any) {
    for (const char* a : any) {
        if (lowered.find(a) != std::string::npos) {
            return true;
        }
    }
    return false;
}

// A starting condition's row: its text holds "starting condition" (or with
// '-' or '_'), without case (0x100df240).
bool is_starting_condition(const formats::DlgLine& line) {
    return contains(lower_trim(line.male_text), {"starting condition", "starting-condition", "starting_condition"});
}

// "(Auto-End)" and "(Auto-Link)": texts holding "auto-end" or "auto-link"
// (or with '_' or ' '), without case (process_pc_line, 0x100e8520).
// Beckett's "(Auo-Link)" is neither: it is offered as it is written.
enum class Auto { No, End, Link };
Auto auto_kind(const formats::DlgLine& line) {
    const std::string t = lower_trim(line.male_text);
    if (contains(t, {"auto-end", "auto_end", "auto end"})) {
        return Auto::End;
    }
    if (contains(t, {"auto-link", "auto_link", "auto link"})) {
        return Auto::Link;
    }
    return Auto::No;
}

// What process_npc_line (0x100e8060) makes of an NPC line's dots, each in
// turn until none is left: ". . ." as "...", the Windows ellipsis as "... ".
std::string npc_dots(std::string text) {
    static const std::pair<std::string, std::string> kPairs[] = {
        {" . . . ", " ... "}, {". . . ", "... "}, {" . . .", " ..."}, {". . .", "..."},
        {"\x85 ", "... "},   {"\x85", "... "},
    };
    for (const auto& [from, to] : kPairs) {
        for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from)) {
            text.replace(at, from.size(), to);
        }
    }
    return text;
}

// A field as the original's reader leaves it (read_str_data, 0x100e6ed0):
// "[...]" dropped (acting directions; in every field, links too), tabs
// dropped, the ends trimmed, the Windows-1252 curly double quotes and
// closing single quote made straight.
std::string read_field(std::string_view raw) {
    std::string out;
    int depth = 0;
    for (const char c : raw) {
        if (c == '[') {
            ++depth;
        } else if (c == ']' && depth > 0) {
            --depth;
        } else if (depth == 0 && c != '\t') {
            const auto u = static_cast<unsigned char>(c);
            out += u == 0x93 || u == 0x94 ? '"' : u == 0x92 ? '\'' : c;
        }
    }
    const std::size_t first = out.find_first_not_of(" \r\n\v\f");
    if (first == std::string::npos) {
        return {};
    }
    return out.substr(first, out.find_last_not_of(" \r\n\v\f") - first + 1);
}

// Acting directions ("[Tortured]") are for the actors, not the screen.
std::string without_directions(const std::string& text) {
    std::string out;
    int depth = 0;
    for (const char c : text) {
        if (c == '[') {
            ++depth;
        } else if (c == ']' && depth > 0) {
            --depth;
        } else if (depth == 0) {
            out += c;
        }
    }
    const auto first = out.find_first_not_of(" \t");
    const auto last = out.find_last_not_of(" \t");
    return first == std::string::npos ? std::string() : out.substr(first, last - first + 1);
}

} // namespace

Dialogue::Dialogue(formats::DlgFile file, sim::World& world, script::PythonHost& scripts, sim::EntityId npc,
                   std::string voices)
    : file_(std::move(file)), world_(world), scripts_(scripts), npc_(npc), voices_(std::move(voices)) {
    static std::uint64_t conversations = 0;
    serial_ = ++conversations;
    sim::Entity* e = world_.entity(npc_);
    if (!e) {
        active_ = false;
        return;
    }
    if (sim::Player* p = world_.player()) {
        p->set_talking(true);
        p->forget_held_whisper();
    }
    // This conversation counts: the starting conditions test times_talked == 1
    // on a first meeting.
    e->set_value("times_talked", std::to_string(std::atoi(std::string(e->value("times_talked")).c_str()) + 1));
    scripts_.set_entity("npc", npc_);
    scripts_.set_entity("pc", world_.player() ? world_.player()->id() : sim::kNoEntity);
    // A line is a row whose first text, read as the original reads it, has
    // two characters or more (read_line_data, 0x100e61fd): a row that is
    // only a direction ("[click]") is none.
    for (std::size_t i = 0; i < file_.lines.size(); ++i) {
        if (read_field(file_.lines[i].male_text).size() >= 2 && std::atoi(file_.lines[i].index.c_str()) >= 0) {
            lines_.push_back(i);
        }
    }
    std::stable_sort(lines_.begin(), lines_.end(), [&](std::size_t a, std::size_t b) {
        return std::atoi(file_.lines[a].index.c_str()) < std::atoi(file_.lines[b].index.c_str());
    });
    if (lines_.empty()) {
        end();
        return;
    }
    // GetStartingLine (0x100e0b10): the first starting condition, in the
    // table's order, that holds and names a line there is (one that names
    // none is passed over: "invalid starting conditions"); else the NPC's
    // usescript, a Python expression that gives the line (the blood dolls'
    // doll1dlg()); else line 1. A line not there opens on the table's first
    // (Acquire, 0x100e07c4).
    int start = 0;
    bool found = false;
    for (const std::size_t i : lines_) {
        const formats::DlgLine& line = file_.lines[i];
        if (is_starting_condition(line) && holds(line.condition, nullptr)) {
            const int next = std::atoi(read_field(line.next).c_str());
            if (find_line(next)) {
                start = next;
                found = true;
                break;
            }
        }
    }
    if (!found) {
        start = 1;
        if (const std::string use(e->value("usescript")); !use.empty()) {
            start = std::atoi(scripts_.eval(script_text(use)).value_or("0").c_str());
        }
    }
    if (!find_line(start)) {
        start = std::atoi(file_.lines[lines_.front()].index.c_str());
    }
    say(start);
}

Dialogue::~Dialogue() {
    if (active_) {
        if (sim::Player* p = world_.player()) {
            p->set_talking(false);
        }
    }
}

std::string Dialogue::field(std::string_view raw) { return read_field(raw); }

Dialogue::Row Dialogue::row_of(const formats::DlgLine& line) {
    if (read_field(line.male_text).size() < 2 || std::atoi(line.index.c_str()) < 0) {
        return Row::None;
    }
    if (is_starting_condition(line)) {
        return Row::Start;
    }
    if (line.is_npc()) {
        return Row::Npc;
    }
    const Auto a = auto_kind(line);
    return a == Auto::End ? Row::AutoEnd : a == Auto::Link ? Row::AutoLink : Row::Reply;
}

std::optional<std::size_t> Dialogue::find_line(int line) const {
    for (const std::size_t i : lines_) {
        if (std::atoi(file_.lines[i].index.c_str()) == line) {
            return i;
        }
    }
    return std::nullopt;
}

std::optional<std::size_t> Dialogue::find_said_line(int line) const {
    // Among the lines there are: a row marked as an NPC's but with no text
    // (113 of the files have such rows) is none.
    for (const std::size_t i : lines_) {
        if (file_.lines[i].is_npc() && std::atoi(file_.lines[i].index.c_str()) == line) {
            return i;
        }
    }
    // A reply's row can be led to as well: Pick (0x100e4bd0) takes the link
    // as the line whatever it leads to, and get (0x100e5690) finds it by its
    // number alone. The mods' "<More...>" replies lead to themselves, for the
    // replies after them; none in the game does.
    return find_line(line);
}

std::string Dialogue::text_of(const formats::DlgLine& line) const {
    const sim::Player* player = world_.player();
    const sim::Character* c = player ? player->character() : nullptr;
    // As the original shows it (process_npc_line, process_pc_line): the
    // clan's text if it has one, else a female player's if it has one,
    // else the male text; each read as the file reader leaves it.
    if (c && c->current("Clan") == *sim::clan_number("Malkavian") && !read_field(line.malkavian_text).empty()) {
        return read_field(line.malkavian_text);
    }
    if (c && !c->male() && !read_field(line.female_text).empty()) {
        return read_field(line.female_text);
    }
    return read_field(line.male_text);
}

std::string Dialogue::script_text(std::string text) {
    // The original reads its dialogue files with Windows-1252 curly double
    // quotes and the closing single one made straight and tabs dropped
    // (CDialog's field reader, 0x100e7108), so scripts written
    // CalcFeat(\x93Persuasion\x94) run. (0x91, the opening single quote, is
    // left as it is; the shipped files have it only in spoken text.)
    for (char& ch : text) {
        const auto u = static_cast<unsigned char>(ch);
        if (u == 0x93 || u == 0x94) {
            ch = '"';
        } else if (u == 0x92) {
            ch = '\'';
        } else if (ch == '\t') {
            ch = ' ';
        }
    }
    return text;
}

std::vector<std::string> Dialogue::statements(const std::string& cell) {
    // CallEventScript (0x100e4f30): the cell cut at the first ';' left in it,
    // or failing one its first '&', each piece run on its own as a single
    // statement, a piece that raises not stopping the rest ("G.Therese_Quest
    // = 2 & pc.SetQuest(\"Hotel\", 2)"; but "a & b; c" runs "a & b" whole).
    const std::string text = script_text(cell);
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t end = text.find(';', start);
        if (end == std::string::npos) {
            end = text.find('&', start);
        }
        if (end == std::string::npos) {
            end = text.size();
        }
        const std::string piece = text.substr(start, end - start);
        start = end + 1;
        if (piece.find_first_not_of(" ") != std::string::npos) {
            out.push_back(piece.substr(piece.find_first_not_of(" ")));
        }
    }
    return out;
}

void Dialogue::run(const std::string& cell) {
    for (const std::string& piece : statements(cell)) {
        scripts_.exec_single(piece);
    }
}

std::vector<std::string> Dialogue::split_condition(const std::string& text, int& type) {
    // Split once (Parse): at the first '|', else the first '&'.
    if (const std::size_t bar = text.find('|'); bar != std::string::npos) {
        type = 3;
        return {text.substr(0, bar), text.substr(bar + 1)};
    }
    if (const std::size_t amp = text.find('&'); amp != std::string::npos) {
        type = 2;
        return {text.substr(0, amp), text.substr(amp + 1)};
    }
    type = 1;
    return {text};
}

std::vector<std::string> Dialogue::python_sides(const sim::Rules& rules, const std::string& condition) {
    std::vector<std::string> out;
    int type = 0;
    bool stat = false;
    for (const std::string& side : split_condition(script_text(condition), type)) {
        const std::size_t first = side.find_first_not_of(" \t\n\r\v\f");
        if (first == std::string::npos) {
            continue;
        }
        if (!stat && parse_stat(rules, side.substr(first))) {
            stat = true;
            continue;
        }
        out.push_back(side.substr(first, side.find_last_not_of(" \t\n\r\v\f") + 1 - first));
    }
    return out;
}

std::string Dialogue::condition_trap(const sim::Rules& rules, const std::string& condition) {
    int type = 0;
    bool stat = false;
    std::vector<std::string> python;
    for (const std::string& raw : split_condition(script_text(condition), type)) {
        const std::string side = lower_trim(raw);
        if (side.empty()) {
            continue;
        }
        const auto test = stat ? std::nullopt : parse_stat(rules, side);
        if (!test) {
            python.push_back(side);
            continue;
        }
        stat = true;
        // The name, a value with at most a '-' before it, and nothing else.
        const std::size_t name = side.find_first_of(" -");
        const std::size_t value = name == std::string::npos ? name : side.find_first_not_of(" -", name);
        if (value == std::string::npos || !std::isdigit(static_cast<unsigned char>(side[value]))) {
            return "it only tests that " + test->name + " is " + (test->at_most ? "below " : "at least ") + std::to_string(test->value) +
                   ": write \"" + test->name + " 3\" for at least 3, \"" + test->name + " -3\" for below 3";
        }
        const std::size_t end = side.find_first_not_of("0123456789", value);
        if (end != std::string::npos) {
            return "what is behind \"" + side.substr(0, end) + "\" is left out: join a test of a stat and one in Python by & or |";
        }
    }
    if (python.size() == 2 && type == 2) {
        return "it never holds: & joins a test of a stat and one in Python, so write \"and\" between two in Python";
    }
    if (python.size() == 2) {
        return "what is before the first | is left out: write \"or\" between two tests in Python";
    }
    return {};
}

Dialogue::Dependency Dialogue::parse(const std::string& condition) const {
    Dependency d;
    const std::string text = script_text(condition);
    if (text.find_first_not_of(" \t\n\r\v\f") == std::string::npos) {
        return d; // No condition: it holds.
    }
    const std::vector<std::string> sides = split_condition(text, d.type);
    const sim::Rules* rules = world_.rules();
    // Each side (ParseDep): a stat test while the stat slot is free and the
    // side names a stat or feat; else the Python text, which a later side
    // overwrites. An empty side is nothing.
    for (const std::string& side : sides) {
        const std::size_t first = side.find_first_not_of(" \t\n\r\v\f");
        if (first == std::string::npos) {
            continue;
        }
        if (!d.stat && rules) {
            if (auto stat = parse_stat(*rules, side.substr(first))) {
                d.stat = std::move(stat);
                if (d.precedence == 0) {
                    d.precedence = 1;
                }
                continue;
            }
        }
        const std::string py = side.substr(first);
        const std::size_t last = py.find_last_not_of(" \t\n\r\v\f");
        d.python = py.substr(0, last + 1);
        if (d.precedence == 0) {
            d.precedence = 2;
        }
    }
    return d;
}

std::optional<Dialogue::Dependency::Stat> Dialogue::parse_stat(const sim::Rules& rules, const std::string& text) {
    // The stat parser (0x102047d0) works on a lower-cased copy: "f_" or "m_"
    // anywhere in it makes the test that gender's and skips the copy's first
    // two characters; its first '-' becomes a space and makes the test "at
    // most"; then the first word is the name and the second, through atoi,
    // the value. Anything after them is ignored ("Seduction 4 and not
    // IsMale(pc)" tests Seduction alone), and a value that is no number is 0.
    std::string copy = text;
    for (char& ch : copy) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    Dependency::Stat stat;
    std::size_t from = 0;
    if (copy.find("f_") != std::string::npos) {
        stat.gender = 0;
        from = 2;
    } else if (copy.find("m_") != std::string::npos) {
        stat.gender = 1;
        from = 2;
    }
    copy = from < copy.size() ? copy.substr(from) : std::string();
    if (const std::size_t dash = copy.find('-'); dash != std::string::npos) {
        copy[dash] = ' ';
        stat.at_most = true;
    }
    // strtok(" "): the first two words.
    std::vector<std::string> words;
    for (std::size_t at = 0; words.size() < 2 && at < copy.size();) {
        const std::size_t start = copy.find_first_not_of(' ', at);
        if (start == std::string::npos) {
            break;
        }
        const std::size_t end = copy.find(' ', start);
        words.push_back(copy.substr(start, end == std::string::npos ? std::string::npos : end - start));
        at = end == std::string::npos ? copy.size() : end;
    }
    if (words.empty()) {
        return std::nullopt;
    }
    bool feat = false;
    for (const formats::FeatDef& f : rules.feats) {
        feat = feat || iequals(f.internal_name, words[0]);
    }
    const formats::StatDef* def = rules.stat(words[0]);
    if (!feat && !def) {
        return std::nullopt;
    }
    stat.name = words[0];
    stat.value = words.size() > 1 ? std::atoi(words[1].c_str()) : 0;
    if (feat) {
        stat.kind = Dependency::Stat::Kind::Feat;
    } else {
        for (const formats::StatCategory& category : rules.stats) {
            if (!iequals(category.key, "Disciplines")) {
                continue;
            }
            for (const formats::StatDef& d : category.stats) {
                if (iequals(d.internal_name, words[0])) {
                    stat.kind = Dependency::Stat::Kind::Discipline;
                }
            }
        }
    }
    return stat;
}

bool Dialogue::test_simple(const Dependency& d) const {
    // TestSimple (0x100e9760): no stat test is false; the gender, then
    // "at least" value >= N, or "at most" 0 <= value < N (0x100e9877).
    if (!d.stat) {
        return false;
    }
    const sim::Player* player = world_.player();
    const sim::Character* c = player ? player->character() : nullptr;
    if (!c) {
        return false;
    }
    if (d.stat->gender >= 0 && c->male() != (d.stat->gender == 1)) {
        return false;
    }
    const int value = c->trait(d.stat->name).value_or(0);
    return d.stat->at_most ? value >= 0 && value < d.stat->value : value >= d.stat->value;
}

bool Dialogue::test(const Dependency& d) {
    // Test (0x100e94e0): one side as it came; '&' both, '|' either, the one
    // that came first tested first.
    const auto python = [&] { return !d.python.empty() && scripts_.test(d.python).value_or(false); };
    switch (d.type) {
    case 0:
        return true;
    case 1:
        return d.precedence == 1 ? test_simple(d) : d.precedence == 2 ? python() : false;
    case 2:
        return d.precedence == 2 ? python() && test_simple(d) : test_simple(d) && python();
    case 3:
        return d.precedence == 2 ? python() || test_simple(d) : test_simple(d) || python();
    }
    return false;
}

bool Dialogue::holds(const std::string& condition, DialogueReply* reply) {
    const Dependency d = parse(condition);
    if (reply && d.stat) {
        // The reply's font (process_pc_line's flags: 1 a discipline test, 2
        // a feat test, each only "at least"), whichever side holds; and a
        // discipline test's blood (ToStr, pc_charge_dependency).
        using Kind = Dependency::Stat::Kind;
        if (!d.stat->at_most && d.stat->kind == Kind::Discipline) {
            reply->kind = iequals(d.stat->name, "dominate") ? ReplyKind::Dominate : ReplyKind::Dementation;
        } else if (!d.stat->at_most && d.stat->kind == Kind::Feat) {
            reply->kind = iequals(d.stat->name, "persuasion")   ? ReplyKind::Persuasion
                          : iequals(d.stat->name, "seduction")  ? ReplyKind::Seduction
                          : iequals(d.stat->name, "intimidate") ? ReplyKind::Intimidate
                                                                : ReplyKind::Normal;
        }
        if (d.stat->kind == Kind::Discipline && d.stat->value > 0) {
            reply->discipline = d.stat->name;
            reply->blood = d.stat->value;
        }
    }
    return test(d);
}

void Dialogue::say(int line) {
    replies_.clear();
    pending_.reset();
    const auto at = find_said_line(line);
    if (!at) {
        end();
        return;
    }
    npc_line_ = line;
    ++said_;
    const formats::DlgLine& npc = file_.lines[*at];
    // The condition column of an NPC line holds statements (dispositions,
    // camera shots), run as it is given; its action waits until the NPC has
    // said it (process_npc_line, 0x100e8100: CallEventScript on the
    // condition, the action copied to CDialog+0x30ea, replacing one still
    // waiting). So the replies are chosen before it runs.
    run(npc.condition);
    if (!npc.action.empty()) {
        pending_action_ = npc.action;
    }
    // A whisper its statements (or the reply before) held comes with it:
    // half a second before its voice ends, a tenth of a second on if it has
    // none (CDialog::message_send, 0x100e58e0, then the NPC's line).
    if (sim::Player* p = world_.player(); p && !p->held_whisper().empty()) {
        std::optional<double> seconds;
        for (const std::string& path : voice_files()) {
            if (const auto file = world_.sound_file(std::string_view(path).substr(6))) {
                seconds = file->seconds;
                break;
            }
        }
        p->play_held_whisper(world_, seconds);
    }
    npc_text_ = npc_dots(without_directions(text_of(npc)));
    // Its replies (0x100e82d0): the lines after it, by number, as far as the
    // next NPC line or a starting condition; those whose conditions fail are
    // passed over, and the fourth that holds is the last (the packet sent
    // to the client has room for four). Rows without a text are not among
    // the lines, so a gap in the numbers ends nothing: Doris's "Goodbye."
    // (6, after the empty 5) is offered with her 2 to 4.
    int held = 0;
    for (auto it = std::find(lines_.begin(), lines_.end(), *at); it != lines_.end() && ++it != lines_.end();) {
        const std::size_t i = *it;
        const formats::DlgLine& r = file_.lines[i];
        if (r.is_npc() || is_starting_condition(r)) {
            break;
        }
        DialogueReply reply;
        reply.record = i;
        if (!holds(r.condition, &reply)) {
            continue;
        }
        if (auto_kind(r) != Auto::No) {
            if (!pending_) {
                pending_ = i;
            }
        } else {
            // A discipline reply's blood drops first, then two spaces (ToStr,
        // 0x100ea5e0; the dialogue font's glyph 0x7f is a drop).
        reply.text = (reply.blood > 0 ? std::string(static_cast<std::size_t>(reply.blood), '\x7f') + "  " : "") +
                     without_directions(text_of(r));
        replies_.push_back(std::move(reply));
        }
        if (++held == 4) {
            break;
        }
    }
    if (!replies_.empty()) {
        pending_.reset();
    }
}

std::vector<std::string> Dialogue::voice_files() const {
    std::vector<std::string> out;
    if (voices_.empty() || !active_) {
        return out;
    }
    // The one recording the line's texts point to (the letter, 0x100e15c0,
    // called with 0 from generate_speech_filename, 0x100e175b): 'n' when the
    // player is Malkavian and the line has a Malkavian text (the column
    // letters "0XYKLMN"), else 'f' for a woman when the line has a female
    // text of its own, else 'e'. There is no other to fall back on: a line
    // whose file is missing is silent (20 Malkavian and 6 female texts;
    // the Prince's 8 _col_m takes are never played).
    const auto at = find_said_line(npc_line_);
    if (!at) {
        return out;
    }
    const formats::DlgLine& line = file_.lines[*at];
    const sim::Player* player = world_.player();
    const sim::Character* c = player ? player->character() : nullptr;
    char col = 'e';
    if (c && c->current("Clan") == *sim::clan_number("Malkavian") && !read_field(line.malkavian_text).empty()) {
        col = 'n';
    } else if (c && !c->male() && !read_field(line.female_text).empty() &&
               read_field(line.female_text) != read_field(line.male_text)) {
        col = 'f';
    }
    out.push_back(voices_ + "/line" + std::to_string(npc_line_) + "_col_" + col + ".mp3");
    return out;
}

void Dialogue::follow(const formats::DlgLine& reply) {
    run(reply.action);
    if (!active_) {
        return;
    }
    // A link is a number, read with atoi as the file is loaded
    // (read_line_data, 0x100e6344): 0 ends, and so does a script there
    // (jack.dlg's RandomLine([...]) reads as 0).
    if (const int next = std::atoi(reply.next.c_str()); next != 0) {
        say(next);
    } else {
        end();
    }
}

void Dialogue::choose(std::size_t i) {
    if (!active_ || i >= replies_.size()) {
        return;
    }
    const DialogueReply picked = replies_[i];
    last_pick_ = picked.text;
    last_pick_number_ = i + 1;
    history_pick_ = picked.text;
    ++picks_;
    // A discipline reply costs its blood and plays the discipline's
    // activation sound from the NPC (pc_charge_dependency, 0x100e8b90;
    // AddFakedDisciplineEffect, 0x1033e0a0: volume 1, attenuation 0.8).
    if (picked.blood > 0) {
        if (sim::Player* p = world_.player(); p && p->character()) {
            p->character()->add("BloodPool", -picked.blood);
            if (const formats::StatDef* def = p->character()->rules().stat(picked.discipline)) {
                if (const std::string_view sound = formats::vdata_field(def->fields, "Snd_ActivateUI"); !sound.empty()) {
                    world_.play_sound(npc_, std::string(sound), 1.0f, 75);
                }
            }
        }
    }
    follow(file_.lines[picked.record]);
}

bool Dialogue::auto_ends() const {
    return waits() && pending_ && auto_kind(file_.lines[*pending_]) == Auto::End;
}

void Dialogue::continue_() {
    if (!active_ || !replies_.empty()) {
        return;
    }
    history_pick_ = "....";
    ++picks_;
    if (pending_ && auto_kind(file_.lines[*pending_]) == Auto::End) {
        // An (Auto-End) releases the conversation (Release, 0x100e5240): the
        // reply's action, then the NPC line's (said or not), then the end;
        // its link is never followed.
        run(file_.lines[*pending_].action);
        npc_done_talking();
        end();
    } else if (pending_) {
        follow(file_.lines[*pending_]);
    } else {
        end();
    }
}

void Dialogue::npc_done_talking() {
    if (!active_) {
        return;
    }
    const std::string action = std::exchange(pending_action_, {});
    run(action);
}

void Dialogue::end() {
    active_ = false;
    replies_.clear();
    pending_.reset();
    // (A whisper still held stays held for the next NPC line given, as the
    // original's dialogue keeps it.)
    if (sim::Player* p = world_.player()) {
        p->set_talking(false);
    }
}

const formats::VcdActor* line_speaker(const formats::VcdScene& scene, std::string_view voice) {
    // A sound as the scene names it: under sound/, its extension aside.
    const auto line = [](std::string_view path) {
        std::string s = formats::normalize_game_path(path);
        if (s.starts_with("sound/")) {
            s.erase(0, 6);
        }
        if (const std::size_t dot = s.rfind('.'); dot != std::string::npos && s.find('/', dot) == std::string::npos) {
            s.resize(dot);
        }
        return s;
    };
    const std::string wanted = line(voice);
    for (const formats::VcdActor& actor : scene.actors) {
        for (const formats::VcdChannel& channel : actor.channels) {
            for (const formats::VcdEvent& event : channel.events) {
                if (event.type == "speak" && line(event.param) == wanted) {
                    return &actor;
                }
            }
        }
    }
    return nullptr;
}

sim::EntityId line_speaker_entity(const sim::World& world, std::string_view actor, sim::EntityId talker) {
    if (actor.empty() || iequals(actor, "!dialogpartner") || iequals(actor, "!target1")) {
        return talker;
    }
    if (iequals(actor, "Player") || iequals(actor, "!player")) {
        const sim::Player* p = world.player();
        return p ? p->id() : talker;
    }
    const std::vector<sim::EntityId> found = world.find_by_name(actor);
    return found.empty() ? talker : found.front();
}

} // namespace openbl::game
