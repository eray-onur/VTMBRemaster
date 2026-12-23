#include "openbl/formats/kv_patch.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <charconv>
#include <optional>
#include <utility>

namespace openbl::formats {

namespace {

struct Selector {
    std::vector<std::string> path; // Empty: the value itself.
    std::string value;
};

struct Key {
    char op = 0; // '+', '-', '=' or 0.
    std::string name;
    std::vector<Selector> selectors;
    std::size_t nth = 0; // From 1; 0 if not given.
    bool all = false;

    bool plain() const { return op == 0 && !selects(); }
    bool selects() const { return !selectors.empty() || nth != 0 || all; }
};

// Nullopt if the selectors are malformed.
std::optional<Key> parse_key(std::string_view text) {
    Key key;
    if (!text.empty() && (text[0] == '+' || text[0] == '-' || text[0] == '=')) {
        key.op = text[0];
        text.remove_prefix(1);
    }
    const std::size_t open = text.find('[');
    key.name = std::string(text.substr(0, open));
    text = open == std::string_view::npos ? std::string_view() : text.substr(open);
    if (key.name.empty()) {
        return std::nullopt;
    }
    while (!text.empty()) {
        if (text[0] != '[') {
            return std::nullopt;
        }
        // To the bracket the next selector or the end follows, so values may
        // have brackets.
        std::size_t close = text.find(']');
        while (close != std::string_view::npos && close + 1 < text.size() && text[close + 1] != '[') {
            close = text.find(']', close + 1);
        }
        if (close == std::string_view::npos) {
            return std::nullopt;
        }
        const std::string_view body = text.substr(1, close - 1);
        text.remove_prefix(close + 1);
        if (body == "*") {
            key.all = true;
        } else if (body.starts_with('#')) {
            const auto [end, ec] = std::from_chars(body.data() + 1, body.data() + body.size(), key.nth);
            if (ec != std::errc() || end != body.data() + body.size() || key.nth == 0) {
                return std::nullopt;
            }
        } else {
            const std::size_t equals = body.find('=');
            if (equals == std::string_view::npos) {
                return std::nullopt;
            }
            Selector s;
            s.value = std::string(body.substr(equals + 1));
            std::string_view path = body.substr(0, equals);
            while (!path.empty()) {
                const std::size_t slash = path.find('/');
                s.path.emplace_back(path.substr(0, slash));
                path = slash == std::string_view::npos ? std::string_view() : path.substr(slash + 1);
            }
            key.selectors.push_back(std::move(s));
        }
    }
    return key.nth != 0 && key.all ? std::nullopt : std::optional(key);
}

bool matches(const KvNode& node, const Selector& s) {
    const KvNode* at = &node;
    for (const std::string& step : s.path) {
        at = at->find(step);
        if (!at) {
            return false;
        }
    }
    return !at->is_block && iequals(at->value, s.value);
}

std::string quoted(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"') {
            out += '\\';
        }
        out += c;
    }
    return out + '"';
}

struct Edit {
    std::size_t begin = 0, end = 0;
    std::string text;
    std::size_t line = 0; // Of the patch.
    std::string entry;
};

// Turns a patch into edits of a text.
class Planner {
public:
    explicit Planner(std::string_view text) : text_(text), newline_(text.find("\r\n") != std::string_view::npos ? "\r\n" : "\n") {}

    std::vector<Edit> edits;
    std::vector<std::pair<std::size_t, std::string>> problems; // Patch line, message.

    // `patch`'s entries, for the entries `there` of a block that ends (its
    // brace, or the text's end) at `end`.
    void plan(const std::vector<KvNode>& patch, const std::vector<KvNode>& there, std::size_t end, int depth,
              const std::string& path) {
        for (const KvNode& p : patch) {
            const std::string entry = path + p.key;
            const auto fail = [&](const std::string& why) { problems.emplace_back(p.line, entry + ": " + why); };
            const std::optional<Key> key = parse_key(p.key);
            if (!key) {
                fail("not a key a patch can have");
                continue;
            }
            if (key->op == '+') {
                if (key->selects()) {
                    fail("what is added cannot be selected");
                } else {
                    insert(p, key->name, end, depth, entry);
                }
                continue;
            }
            if (key->op == '=' && !p.is_block) {
                fail("only a block's contents can be put in place of others");
                continue;
            }
            std::vector<const KvNode*> found;
            bool other_kind = false;
            for (const KvNode& n : there) {
                if (!iequals(n.key, key->name) ||
                    !std::all_of(key->selectors.begin(), key->selectors.end(),
                                 [&](const Selector& s) { return matches(n, s); })) {
                    continue;
                }
                if (key->op != '-' && n.is_block != p.is_block) {
                    other_kind = true;
                    continue;
                }
                found.push_back(&n);
            }
            if (key->nth != 0) {
                found = key->nth <= found.size() ? std::vector<const KvNode*>{found[key->nth - 1]}
                                                 : std::vector<const KvNode*>{};
            }
            if (found.empty()) {
                if (other_kind) {
                    fail(p.is_block ? "is a value there, not a block" : "is a block there, not a value");
                } else if (key->plain()) {
                    insert(p, key->name, end, depth, entry);
                } else {
                    fail("not found");
                }
                continue;
            }
            if (found.size() > 1 && !key->all) {
                fail("there are " + std::to_string(found.size()) + " of these; say which, or [*] for all");
                continue;
            }
            for (const KvNode* n : found) {
                if (key->op == '-') {
                    remove(*n, p.line, entry);
                } else if (key->op == '=') {
                    std::string body = newline_;
                    if (!render_all(p.children, depth + 1, body, entry)) {
                        break;
                    }
                    edits.push_back({n->body_begin, n->body_end, body + tabs(depth), p.line, entry});
                } else if (p.is_block) {
                    plan(p.children, n->children, n->body_end, depth + 1, entry + "/");
                } else {
                    // A key the file gives no value has its span at its end.
                    const bool none = n->body_begin == n->body_end;
                    edits.push_back({n->body_begin, n->body_end, (none ? " " : "") + quoted(p.value), p.line, entry});
                }
            }
        }
    }

private:
    static std::string tabs(int depth) { return std::string(static_cast<std::size_t>(depth), '\t'); }

    // Where the line `at` is on starts, if only spaces are before `at`.
    std::size_t line_start(std::size_t at) const {
        std::size_t i = at;
        while (i > 0 && (text_[i - 1] == ' ' || text_[i - 1] == '\t')) {
            --i;
        }
        return i == 0 || text_[i - 1] == '\n' ? i : at;
    }

    void remove(const KvNode& n, std::size_t line, const std::string& entry) {
        // With its line if it has it to itself.
        const std::size_t begin = line_start(n.begin);
        std::size_t end = n.end;
        if (begin == 0 || text_[begin - 1] == '\n') {
            std::size_t i = end;
            while (i < text_.size() && (text_[i] == ' ' || text_[i] == '\t' || text_[i] == '\r')) {
                ++i;
            }
            end = i < text_.size() && text_[i] == '\n' ? i + 1 : end;
        }
        edits.push_back({begin, end, "", line, entry});
    }

    void insert(const KvNode& p, const std::string& name, std::size_t end, int depth, const std::string& entry) {
        const std::size_t at = line_start(end);
        std::string out;
        if (at != 0 && text_[at - 1] != '\n') {
            out = newline_;
        }
        if (render(p, name, depth, out, entry)) {
            edits.push_back({at, at, out, p.line, entry});
        }
    }

    // New text for an entry of the patch, whose own entries must be plain.
    bool render(const KvNode& p, const std::string& name, int depth, std::string& out, const std::string& entry) {
        out += tabs(depth) + quoted(name);
        if (!p.is_block) {
            out += "\t" + quoted(p.value) + newline_;
            return true;
        }
        out += newline_ + tabs(depth) + "{" + newline_;
        if (!render_all(p.children, depth + 1, out, entry)) {
            return false;
        }
        out += tabs(depth) + "}" + newline_;
        return true;
    }

    bool render_all(const std::vector<KvNode>& children, int depth, std::string& out, const std::string& entry) {
        for (const KvNode& c : children) {
            const auto key = parse_key(c.key);
            if (!key || !key->plain()) {
                problems.emplace_back(c.line, entry + "/" + c.key + ": a new block's entries are plain keys");
                return false;
            }
            if (!render(c, c.key, depth, out, entry + "/" + c.key)) {
                return false;
            }
        }
        return true;
    }

    std::string_view text_;
    std::string newline_;
};

} // namespace

void KvPatchedText::apply(std::string_view patch, std::size_t owner) {
    const KvOptions options{.escaped_quotes = true}; // As most of the tables' readers.
    if (patch.starts_with("\xef\xbb\xbf")) {
        patch.remove_prefix(3);
    }
    const KvDocument wanted = parse_keyvalues(patch, options);
    if (!wanted.diagnostics.empty()) {
        problems_.push_back({owner, wanted.diagnostics.front().line, wanted.diagnostics.front().message});
        return;
    }
    KvDocument now = parse_keyvalues(text_, options);
    // Blocks the file ends without closing (tawni_terminal.txt, two of them)
    // are closed, so that what is added to an outer one does not fall into
    // the inner.
    std::string closing;
    for (const std::vector<KvNode>* in = &now.roots;
         !in->empty() && in->back().is_block && in->back().body_end == in->back().end; in = &in->back().children) {
        closing += "\n}";
    }
    if (!closing.empty()) {
        text_ += closing + "\n";
        now = parse_keyvalues(text_, options);
    }
    Planner planner(text_);
    planner.plan(wanted.roots, now.roots, text_.size(), 0, "");
    for (auto& [line, message] : planner.problems) {
        problems_.push_back({owner, line, std::move(message)});
    }

    std::stable_sort(planner.edits.begin(), planner.edits.end(), [](const Edit& a, const Edit& b) {
        return a.begin != b.begin ? a.begin < b.begin : (a.begin == a.end) > (b.begin == b.end);
    });
    std::string out;
    std::vector<Mark> marks, written;
    std::vector<bool> gone(marks_.size(), false);
    std::size_t at = 0;
    // Where a place of the old text no edit covers is in the new one.
    std::vector<std::pair<std::size_t, std::ptrdiff_t>> shifts; // From this old place on.
    for (const Edit& e : planner.edits) {
        if (e.begin < at) {
            problems_.push_back({owner, e.line, e.entry + ": inside or the same as another entry this patch changes"});
            continue;
        }
        for (std::size_t i = 0; i < marks_.size(); ++i) {
            const Mark& m = marks_[i];
            if (m.begin >= e.end || m.end <= e.begin) {
                continue;
            }
            gone[i] = gone[i] || (m.begin >= e.begin && m.end <= e.end);
            const bool same = text_.compare(e.begin, e.end - e.begin, e.text) == 0;
            if (m.owner != owner && !same) {
                const bool told = std::any_of(overrides_.begin(), overrides_.end(), [&](const Override& o) {
                    return o.owner == owner && o.loser == m.owner && o.entry == e.entry;
                });
                if (!told) {
                    overrides_.push_back({owner, m.owner, e.entry});
                }
            }
        }
        out.append(text_, at, e.begin - at);
        if (!e.text.empty()) {
            written.push_back({out.size(), out.size() + e.text.size(), owner});
        }
        out += e.text;
        at = e.end;
        shifts.emplace_back(e.end, static_cast<std::ptrdiff_t>(out.size()) - static_cast<std::ptrdiff_t>(at));
    }
    out.append(text_, at);
    // `end` a mark's end: what is put right behind the mark does not move it.
    const auto moved = [&](std::size_t place, bool end) {
        std::ptrdiff_t by = 0;
        for (const auto& [from, shift] : shifts) {
            if (end ? from < place : from <= place) {
                by = shift;
            }
        }
        return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(place) + by);
    };
    for (std::size_t i = 0; i < marks_.size(); ++i) {
        if (!gone[i]) {
            marks.push_back({moved(marks_[i].begin, false), moved(marks_[i].end, true), marks_[i].owner});
        }
    }
    marks.insert(marks.end(), written.begin(), written.end());
    marks_ = std::move(marks);
    text_ = std::move(out);
}

} // namespace openbl::formats
