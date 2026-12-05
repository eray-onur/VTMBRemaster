#include "openbl/game/dialogue.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/player.hpp"

#include <cctype>
#include <cstdlib>
#include <regex>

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
    for (std::size_t i = 0; i < file_.lines.size(); ++i) {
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
    // The original reads its dialogue files with Windows-1252 curly quotes
    // made straight and tabs made spaces (CDialog's reader, 0x100e7108), so
    // scripts written CalcFeat(\x93Persuasion\x94) run.
    for (char& ch : text) {
        const auto u = static_cast<unsigned char>(ch);
        if (u == 0x93 || u == 0x94) {
            ch = '"';
        } else if (u == 0x91 || u == 0x92) {
            ch = '\'';
        } else if (ch == '\t') {
            ch = ' ';
        }
    }
    return text;
}

void Dialogue::run(const std::string& statements) {
    // CallEventScript (0x100e4f30): the cell split at ';', each piece at
    // '&', each statement run on its own ("G.Therese_Quest = 2 &
    // pc.SetQuest(\"Hotel\", 2)").
    const std::string text = script_text(statements);
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t end = text.find_first_of(";&", start);
        if (end == std::string::npos) {
            end = text.size();
        }
        const std::string piece = text.substr(start, end - start);
        start = end + 1;
        if (piece.find_first_not_of(" ") != std::string::npos) {
            scripts_.exec(piece.substr(piece.find_first_not_of(" ")));
        }
    }
}

bool Dialogue::holds(const std::string& condition, ReplyKind* kind) {
    const std::string text = script_text(condition);
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t end = text.find(';', start);
        if (end == std::string::npos) {
            end = text.size();
        }
        const std::string part = text.substr(start, end - start);
        start = end + 1;
        if (part.find_first_not_of(" ") != std::string::npos && !depends(part, kind)) {
            return false;
        }
    }
    return true;
}

bool Dialogue::depends(const std::string& part, ReplyKind* kind) {
    // CDialogDependency::Parse (0x100e9060): split at the first '|' (either
    // side), else the first '&' (both sides), else one test.
    if (const std::size_t bar = part.find('|'); bar != std::string::npos) {
        return depends(part.substr(0, bar), kind) || depends(part.substr(bar + 1), kind);
    }
    if (const std::size_t amp = part.find('&'); amp != std::string::npos) {
        return depends(part.substr(0, amp), kind) && depends(part.substr(amp + 1), kind);
    }
    static const std::regex trait(R"(^\s*([A-Za-z_]+)\s*(-)?\s*(\d+)\s*$)");
    const sim::Player* player = world_.player();
    const sim::Character* c = player ? player->character() : nullptr;
    {
        std::smatch m;
        if (part.find_first_not_of(" ") == std::string::npos) {
            return true;
        }
        if (std::regex_match(part, m, trait)) {
            // "Trait N": at least N; "Trait -N": at most N. F_ and M_ traits
            // are offered to that gender only.
            std::string name = m[1].str();
            if (name.size() > 2 && (name[0] == 'F' || name[0] == 'f' || name[0] == 'M' || name[0] == 'm') &&
                name[1] == '_') {
                const bool female = name[0] == 'F' || name[0] == 'f';
                if (!c || c->male() == female) {
                    return false;
                }
                name.erase(0, 2);
            }
            const auto value = c ? c->trait(name) : std::nullopt;
            const int n = std::atoi(m[3].str().c_str());
            if (!value || (m[2].matched ? *value > n : *value < n)) {
                return false;
            }
            if (kind && kind_of_trait(name) != ReplyKind::Normal) {
                *kind = kind_of_trait(name);
            }
            return true;
        }
        const std::size_t first = part.find_first_not_of(" ");
        return scripts_.test(part.substr(first, part.find_last_not_of(" ") - first + 1)).value_or(false);
    }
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
    for (std::size_t i = *at + 1; i < file_.lines.size(); ++i) {
        const formats::DlgLine& r = file_.lines[i];
        if (r.is_npc() || r.is_placeholder()) {
            break; // The replies end at the first empty row.
        }
        if (is_starting_condition(r)) {
            continue;
        }
        ReplyKind kind = ReplyKind::Normal;
        if (!holds(r.condition, &kind)) {
            continue;
        }
        if (auto_kind(r) != Auto::No) {
            if (!pending_) {
                pending_ = i;
            }
            continue;
        }
        replies_.push_back({without_directions(text_of(r)), kind, i});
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
