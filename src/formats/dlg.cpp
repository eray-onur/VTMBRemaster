#include "openbl/formats/dlg.hpp"

#include <map>
#include <algorithm>
#include <charconv>

namespace openbl::formats {
namespace {

constexpr std::size_t kColumns = 13;

bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && is_space(s.front())) {
        s.remove_prefix(1);
    }
    while (!s.empty() && is_space(s.back())) {
        s.remove_suffix(1);
    }
    return s;
}

// Some files were exported through a spreadsheet, which wrapped fields
// containing quotes or line breaks in quotes and doubled the inner quotes.
// Only undo that when the field shows those signs, so that ordinary text
// that happens to start and end with a quote is left alone.
std::string clean_field(std::string_view raw) {
    std::string_view s = trim(raw);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        const std::string_view inner = s.substr(1, s.size() - 2);
        const bool spreadsheet = inner.find("\"\"") != std::string_view::npos ||
                                 inner.find('\n') != std::string_view::npos;
        if (spreadsheet) {
            std::string out;
            for (std::size_t i = 0; i < inner.size(); ++i) {
                out += inner[i];
                if (inner[i] == '"' && i + 1 < inner.size() && inner[i + 1] == '"') {
                    ++i;
                }
            }
            return std::string(trim(out));
        }
    }
    return std::string(s);
}

std::optional<int> to_int(std::string_view s) {
    int v = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc() || end != s.data() + s.size() || s.empty()) {
        return std::nullopt;
    }
    return v;
}

} // namespace

bool DlgLine::is_placeholder() const {
    return male_text.empty() && female_text.empty() && next.empty() && condition.empty() && action.empty() &&
           malkavian_text.empty();
}

std::optional<int> DlgLine::number() const {
    return to_int(index);
}

std::optional<int> DlgLine::next_number() const {
    return to_int(next);
}

namespace {

// `raw`, if given, gets each record's fields as they stand in the text.
DlgFile parse(std::string_view text, std::vector<std::vector<std::string_view>>* raw_records) {
    DlgFile file;
    std::size_t pos = 0;
    std::size_t line = 1;
    auto advance_to = [&](std::size_t to) {
        for (; pos < to; ++pos) {
            line += text[pos] == '\n';
        }
    };

    while (pos < text.size()) {
        // Skip to the next record.
        const std::size_t open = text.find('{', pos);
        const std::string_view gap = text.substr(pos, open == std::string_view::npos ? text.npos : open - pos);
        if (const std::string_view stray = trim(gap); !stray.empty()) {
            advance_to(static_cast<std::size_t>(stray.data() - text.data()));
            file.diagnostics.push_back({line, "text outside a record ignored"});
        }
        if (open == std::string_view::npos) {
            break;
        }
        advance_to(open);

        // A record is a run of {fields} separated only by spaces and tabs.
        const std::size_t record_line = line;
        std::vector<std::string> fields;
        std::vector<std::string_view> raw_fields;
        bool unterminated = false;
        while (pos < text.size() && text[pos] == '{') {
            const std::size_t close = text.find_first_of("{}", pos + 1);
            if (close == std::string_view::npos) {
                unterminated = true;
                advance_to(text.size());
                break;
            }
            const std::string_view raw = text.substr(pos + 1, close - pos - 1);
            fields.push_back(clean_field(raw));
            raw_fields.push_back(raw);
            if (text[close] == '{') {
                // Missing '}' (two shipped files): the next '{' closes the field.
                // If the field ran past a line break, the record ended there too.
                file.diagnostics.push_back({line, "missing '}'"});
                advance_to(close);
                if (raw.find('\n') != std::string_view::npos) {
                    break;
                }
                continue;
            }
            advance_to(close + 1);
            std::size_t next = pos;
            while (next < text.size() && (text[next] == ' ' || text[next] == '\t')) {
                ++next;
            }
            if (next < text.size() && text[next] == '{') {
                advance_to(next);
            }
        }
        if (unterminated) {
            file.diagnostics.push_back({record_line, "unterminated field; rest of file ignored"});
            if (fields.empty()) {
                break;
            }
        }
        // 12 fields: the Malkavian column was left off.
        if (fields.size() != kColumns && fields.size() != kColumns - 1) {
            file.diagnostics.push_back(
                {record_line, "record has " + std::to_string(fields.size()) + " fields, expected 13"});
        }
        fields.resize(std::max(fields.size(), kColumns));

        DlgLine l;
        l.source_line = record_line;
        l.index = std::move(fields[0]);
        l.male_text = std::move(fields[1]);
        l.female_text = std::move(fields[2]);
        l.next = std::move(fields[3]);
        l.condition = std::move(fields[4]);
        l.action = std::move(fields[5]);
        for (std::size_t i = 0; i < l.unused.size(); ++i) {
            l.unused[i] = std::move(fields[6 + i]);
        }
        l.malkavian_text = std::move(fields[12]);
        if (l.index != std::to_string(file.lines.size() + 1)) {
            file.diagnostics.push_back({record_line, "index '" + l.index + "' does not match the record's position " +
                                                         std::to_string(file.lines.size() + 1)});
        }
        file.lines.push_back(std::move(l));
        if (raw_records) {
            raw_records->push_back(std::move(raw_fields));
        }
    }
    return file;
}

constexpr const char* kColumnNames[] = {"number", "text", "female text", "link", "condition", "action"};

} // namespace

DlgFile parse_dlg(std::string_view text) {
    return parse(text, nullptr);
}

std::string write_dlg(const std::vector<DlgLine>& lines) {
    std::string out;
    for (const DlgLine& l : lines) {
        for (const std::string* f : {&l.index, &l.male_text, &l.female_text, &l.next, &l.condition, &l.action, &l.unused[0], &l.unused[1],
                                     &l.unused[2], &l.unused[3], &l.unused[4], &l.unused[5], &l.malkavian_text}) {
            out += "{\t" + *f + "\t}";
        }
        out += "\r\n";
    }
    return out;
}

void DlgPatchedText::apply(std::string_view patch, std::size_t owner) {
    std::vector<std::vector<std::string_view>> changes, records;
    const DlgFile wanted = parse(patch, &changes);
    const DlgFile now = parse(text_, &records);
    for (const TextDiagnostic& d : wanted.diagnostics) {
        // Neither the records' order nor fields left off matter in a patch.
        if (d.message.starts_with("missing") || d.message.starts_with("text outside") ||
            d.message.starts_with("unterminated")) {
            problems_.push_back({owner, d.line, d.message});
        }
    }
    struct Edit {
        std::size_t begin = 0, end = 0;
        std::string text;
    };
    std::vector<Edit> edits;
    std::string added;
    std::vector<std::string> seen;
    for (std::size_t i = 0; i < wanted.lines.size(); ++i) {
        const std::string& index = wanted.lines[i].index;
        const std::size_t line = wanted.lines[i].source_line;
        const auto fail = [&](const std::string& why) { problems_.push_back({owner, line, "line " + index + ": " + why}); };
        if (!wanted.lines[i].number()) {
            problems_.push_back({owner, line, "a record without a number"});
            continue;
        }
        if (changes[i].size() > kColumns) {
            fail("more than 13 fields");
            continue;
        }
        if (std::ranges::find(seen, index) != seen.end()) {
            fail("this patch has it twice");
            continue;
        }
        seen.push_back(index);
        const auto at = std::ranges::find(now.lines, index, &DlgLine::index);
        const bool found = at != now.lines.end();
        std::vector<std::string_view> fresh;
        if (found) {
            fresh = records[static_cast<std::size_t>(at - now.lines.begin())];
        }
        for (std::size_t f = 1; found && f < changes[i].size(); ++f) {
            const std::string_view value = trim(changes[i][f]);
            if (value.empty()) {
                continue;
            }
            if (f >= fresh.size()) {
                fail("the dialogue's record has no field " + std::to_string(f + 1));
                continue;
            }
            const auto begin = static_cast<std::size_t>(fresh[f].data() - text_.data());
            const std::string put = value == "-" ? "" : std::string(value);
            edits.push_back({begin, begin + fresh[f].size(), "\t" + put + "\t"});
            const auto before = std::ranges::find_if(
                written_, [&](const Written& w) { return w.index == index && w.field == f; });
            if (before == written_.end()) {
                written_.push_back({index, f, owner, put});
                continue;
            }
            if (before->owner != owner && before->value != put) {
                overrides_.push_back({owner, before->owner,
                                      "line " + index + ", " +
                                          (f < std::size(kColumnNames) ? kColumnNames[f] : "field " + std::to_string(f + 1))});
            }
            before->owner = owner;
            before->value = put;
        }
        if (!found) {
            for (std::size_t f = 0; f < kColumns; ++f) {
                const std::string_view value = f < changes[i].size() ? trim(changes[i][f]) : std::string_view();
                added += "{\t" + std::string(value == "-" ? std::string_view() : value) + "\t}";
                if (f > 0 && !value.empty()) {
                    written_.push_back({index, f, owner, std::string(value == "-" ? std::string_view() : value)});
                }
            }
            added += "\r\n";
        }
    }
    std::ranges::sort(edits, std::ranges::greater(), &Edit::begin);
    for (const Edit& e : edits) {
        text_.replace(e.begin, e.end - e.begin, e.text);
    }
    if (!added.empty()) {
        if (!text_.empty() && text_.back() != '\n') {
            text_ += "\r\n";
        }
        text_ += added;
    }
}

namespace {

// A line's fields past its number, as a patch's columns.
std::array<std::string_view, kColumns - 1> cells(const DlgLine& l) {
    return {trim(l.male_text), trim(l.female_text), trim(l.next),      trim(l.condition), trim(l.action),    trim(l.unused[0]),
            trim(l.unused[1]), trim(l.unused[2]),   trim(l.unused[3]), trim(l.unused[4]), trim(l.unused[5]), trim(l.malkavian_text)};
}

std::map<std::string, const DlgLine*> lines_of(const DlgFile& file, std::string* twice) {
    std::map<std::string, const DlgLine*> out;
    for (const DlgLine& l : file.lines) {
        if (!trim(l.male_text).empty() && !out.emplace(l.index, &l).second && twice->empty()) {
            *twice = l.index;
        }
    }
    return out;
}

} // namespace

DlgDiff diff_dlg(std::string_view from, std::string_view to) {
    DlgDiff out;
    const DlgFile a = parse_dlg(from), b = parse_dlg(to);
    std::string twice;
    const auto before = lines_of(a, &twice), after = lines_of(b, &twice);
    if (!twice.empty()) {
        out.problem = "there are two lines " + twice;
        return out;
    }
    // One without a text is a row all the same, which a patch changes.
    std::map<std::string, const DlgLine*> rows;
    for (const DlgLine& l : a.lines) {
        rows.emplace(l.index, &l);
    }
    const auto row = [&](const std::string& index, const DlgLine* was, const DlgLine* now) {
        const auto old = was ? cells(*was) : std::array<std::string_view, kColumns - 1>{};
        const auto fresh = now ? cells(*now) : std::array<std::string_view, kColumns - 1>{};
        out.patch += "{\t" + index + "\t}";
        std::size_t last = 0;
        for (std::size_t f = 0; f < old.size(); ++f) {
            last = old[f] != fresh[f] ? f + 1 : last;
        }
        for (std::size_t f = 0; f < last; ++f) {
            const std::string_view put = old[f] == fresh[f] ? "" : fresh[f].empty() ? "-" : fresh[f];
            out.patch += "{\t" + std::string(put) + "\t}";
        }
        out.patch += "\r\n";
    };
    for (const DlgLine& l : a.lines) {
        const auto was = before.find(l.index);
        if (was == before.end() || was->second != &l) {
            continue;
        }
        const auto now = after.find(l.index);
        if (now == after.end()) {
            // Gone: without a text it is no line.
            out.patch += "{\t" + l.index + "\t}{\t-\t}\r\n";
        } else if (cells(l) != cells(*now->second)) {
            row(l.index, &l, now->second);
        }
    }
    for (const DlgLine& l : b.lines) {
        const auto now = after.find(l.index);
        if (now != after.end() && now->second == &l && !before.contains(l.index)) {
            const auto there = rows.find(l.index);
            row(l.index, there == rows.end() ? nullptr : there->second, &l);
        }
    }
    if (out.patch.empty()) {
        return out;
    }
    DlgPatchedText made{std::string(from)};
    made.apply(out.patch, 0);
    if (!made.problems().empty()) {
        out.problem = made.problems().front().message;
        return out;
    }
    const DlgFile c = parse_dlg(made.text());
    const auto result = lines_of(c, &twice);
    for (const auto& [index, line] : after) {
        const auto at = result.find(index);
        if (at == result.end() || cells(*at->second) != cells(*line)) {
            out.problem = "a patch does not give the same line " + index;
            return out;
        }
    }
    if (result.size() != after.size()) {
        out.problem = "a patch does not give the same lines";
    }
    return out;
}

} // namespace openbl::formats
