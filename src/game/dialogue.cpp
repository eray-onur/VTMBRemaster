#include "openbl/game/dialogue.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/player.hpp"

#include <cctype>
#include <cstdlib>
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

bool is_starting_condition(const formats::DlgLine& line) {
    return lower_trim(line.male_text) == "(starting condition)";
}

// "(Auto-End)" and "(Auto-Link)", as the shipped files spell them.
enum class Auto { No, End, Link };
Auto auto_kind(const formats::DlgLine& line) {
    const std::string t = lower_trim(line.male_text);
    if (t == "(auto-end)" || t == "(auto_end)" || t == "(auto end)") {
        return Auto::End;
    }
    if (t == "(auto-link)" || t == "(auto_link)" || t == "(auto link)" || t == "(auo-link)") {
        return Auto::Link;
    }
    return Auto::No;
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

ReplyKind kind_of_trait(std::string_view trait) {
    if (iequals(trait, "persuasion")) {
        return ReplyKind::Persuasion;
    }
    if (iequals(trait, "seduction")) {
        return ReplyKind::Seduction;
    }
    if (iequals(trait, "intimidate") || iequals(trait, "intimidation")) {
        return ReplyKind::Intimidate;
    }
    if (iequals(trait, "dominate")) {
        return ReplyKind::Dominate;
    }
    if (iequals(trait, "dementation")) {
        return ReplyKind::Dementation;
    }
    return ReplyKind::Normal;
}

} // namespace

Dialogue::Dialogue(formats::DlgFile file, sim::World& world, script::PythonHost& scripts, sim::EntityId npc,
                   std::string voices)
    : file_(std::move(file)), world_(world), scripts_(scripts), npc_(npc), voices_(std::move(voices)) {
    sim::Entity* e = world_.entity(npc_);
    if (!e) {
        active_ = false;
        return;
    }
    if (sim::Player* p = world_.player()) {
        p->set_talking(true);
    }
    // This conversation counts: the starting conditions test times_talked == 1
    // on a first meeting.
    e->set_value("times_talked", std::to_string(std::atoi(std::string(e->value("times_talked")).c_str()) + 1));
    scripts_.set_entity("npc", npc_);
    scripts_.set_entity("pc", world_.player() ? world_.player()->id() : sim::kNoEntity);
    for (std::size_t i = 0; i < file_.lines.size(); ++i) {
        if (!file_.lines[i].male_text.empty()) {
            lines_.push_back(i);
        }
    }
    std::stable_sort(lines_.begin(), lines_.end(), [&](std::size_t a, std::size_t b) {
        return file_.lines[a].number().value_or(0) < file_.lines[b].number().value_or(0);
    });
    for (const formats::DlgLine& line : file_.lines) {
        if (is_starting_condition(line) && holds(line.condition, nullptr)) {
            if (const auto next = line.next_number()) {
                say(*next);
                return;
            }
        }
    }
    // No starting condition holds, or the file has none (18 of the 138, the
    // Chang brothers' among them): it opens on line 1 (CDialog::GetStartingLine,
    // 0x100e0b00).
    if (find_npc_line(1)) {
        say(1);
        return;
    }
    end();
}

Dialogue::~Dialogue() {
    if (active_) {
        if (sim::Player* p = world_.player()) {
            p->set_talking(false);
        }
    }
}

std::optional<std::size_t> Dialogue::find_npc_line(int line) const {
    // Among the lines there are: a row marked as an NPC's but with no text
    // (113 of the files have such rows) is none.
    for (const std::size_t i : lines_) {
        if (file_.lines[i].is_npc() && file_.lines[i].number() == line) {
            return i;
        }
    }
    return std::nullopt;
}

std::string Dialogue::text_of(const formats::DlgLine& line) const {
    const sim::Player* player = world_.player();
    const sim::Character* c = player ? player->character() : nullptr;
    if (c && c->current("Clan") == *sim::clan_number("Malkavian") && !line.malkavian_text.empty()) {
        return line.malkavian_text;
    }
    if (c && !c->male() && !line.female_text.empty()) {
        return line.female_text;
    }
    return line.male_text;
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

void Dialogue::run(const std::string& statements) {
    // CallEventScript (0x100e4f30): the cell cut at the first ';' left in it,
    // or failing one its first '&', each piece run on its own as a single
    // statement, a piece that raises not stopping the rest ("G.Therese_Quest
    // = 2 & pc.SetQuest(\"Hotel\", 2)"; but "a & b; c" runs "a & b" whole).
    const std::string text = script_text(statements);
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
            scripts_.exec_single(piece.substr(piece.find_first_not_of(" ")));
        }
    }
}

bool Dialogue::holds(const std::string& condition, ReplyKind* kind) {
    // CDialogDependency::Parse (0x100e8fc0): split once, at the first '|'
    // (either side), else at the first '&' (both sides), else one test. The
    // sides are not split again, and nothing else is: a ';' stays in the
    // text (and fails as Python).
    const std::string text = script_text(condition);
    if (const std::size_t bar = text.find('|'); bar != std::string::npos) {
        const bool left = depends(text.substr(0, bar), kind);
        const bool right = depends(text.substr(bar + 1), kind);
        return left || right;
    }
    if (const std::size_t amp = text.find('&'); amp != std::string::npos) {
        const bool left = depends(text.substr(0, amp), kind);
        const bool right = depends(text.substr(amp + 1), kind);
        return left && right;
    }
    return depends(text, kind);
}

bool Dialogue::depends(const std::string& side, ReplyKind* kind) {
    // ParseDep (0x100e9290): the side, spaces skipped, is a stat test when
    // its name is a stat or feat, else Python (true or false; false if it
    // raises). The stat parser (0x102047d0) works on a lower-cased copy:
    // "f_" or "m_" anywhere in it makes the test that gender's and skips the
    // copy's first two characters; its first '-' becomes a space and makes
    // the test "at most"; then the first word is the name and the second,
    // through atoi, the value. Anything after them is ignored ("Seduction 4
    // and not IsMale(pc)" tests Seduction alone), and a value that is no
    // number is 0.
    const std::size_t first = side.find_first_not_of(" \n\r\v\f");
    if (first == std::string::npos) {
        return true;
    }
    const std::string text = side.substr(first);
    std::string copy = text;
    for (char& ch : copy) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    int gender = -1; // 0 female, 1 male.
    std::size_t from = 0;
    if (copy.find("f_") != std::string::npos) {
        gender = 0;
        from = 2;
    } else if (copy.find("m_") != std::string::npos) {
        gender = 1;
        from = 2;
    }
    copy = from < copy.size() ? copy.substr(from) : std::string();
    bool at_most = false;
    if (const std::size_t dash = copy.find('-'); dash != std::string::npos) {
        copy[dash] = ' ';
        at_most = true;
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
    const sim::Player* player = world_.player();
    const sim::Character* c = player ? player->character() : nullptr;
    const std::optional<int> value = !words.empty() && c ? c->trait(words[0]) : std::nullopt;
    if (!value) {
        const std::size_t last = text.find_last_not_of(" ");
        return scripts_.test(text.substr(0, last + 1)).value_or(false);
    }
    if (gender >= 0 && c->male() != (gender == 1)) {
        return false;
    }
    const int n = words.size() > 1 ? std::atoi(words[1].c_str()) : 0;
    if (at_most ? *value > n : *value < n) {
        return false;
    }
    if (kind && kind_of_trait(words[0]) != ReplyKind::Normal) {
        *kind = kind_of_trait(words[0]);
    }
    return true;
}

void Dialogue::say(int line) {
    replies_.clear();
    pending_.reset();
    const auto at = find_npc_line(line);
    if (!at) {
        end();
        return;
    }
    npc_line_ = line;
    ++said_;
    const formats::DlgLine& npc = file_.lines[*at];
    // The condition column of an NPC line holds statements (dispositions,
    // camera shots); then its action.
    run(npc.condition);
    run(npc.action);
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
    npc_text_ = without_directions(text_of(npc));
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
        ReplyKind kind = ReplyKind::Normal;
        if (!holds(r.condition, &kind)) {
            continue;
        }
        if (auto_kind(r) != Auto::No) {
            if (!pending_) {
                pending_ = i;
            }
        } else {
            replies_.push_back({without_directions(text_of(r)), kind, i});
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
    const sim::Player* player = world_.player();
    const sim::Character* c = player ? player->character() : nullptr;
    std::string columns;
    if (c && c->current("Clan") == *sim::clan_number("Malkavian")) {
        columns += 'm';
    }
    if (c && !c->male()) {
        columns += 'f';
    }
    columns += "en";
    for (const char col : columns) {
        out.push_back(voices_ + "/line" + std::to_string(npc_line_) + "_col_" + col + ".mp3");
    }
    return out;
}

void Dialogue::follow(const formats::DlgLine& reply) {
    run(reply.action);
    if (!active_) {
        return;
    }
    if (reply.next == "0") {
        end();
    } else if (const auto n = reply.next_number()) {
        say(*n);
    } else if (const auto value = scripts_.eval(script_text(reply.next))) {
        // A script picks the line (RandomLine([571, 561])).
        say(std::atoi(value->c_str()));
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
    follow(file_.lines[picked.record]);
}

bool Dialogue::auto_ends() const {
    return waits() && pending_ && auto_kind(file_.lines[*pending_]) == Auto::End;
}

void Dialogue::continue_() {
    if (!active_ || !replies_.empty()) {
        return;
    }
    if (pending_) {
        follow(file_.lines[*pending_]);
    } else {
        end();
    }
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

} // namespace openbl::game
