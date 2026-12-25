#include "openbl/formats/kv_patch.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <charconv>
#include <map>
#include <optional>
#include <set>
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
    bool first = false; // "+Key[#0]": before the first.

    bool plain() const { return op == 0 && !selects(); }
    bool selects() const { return !selectors.empty() || nth != 0 || all || first; }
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
            if (ec != std::errc() || end != body.data() + body.size()) {
                return std::nullopt;
            }
            if (key.nth == 0) {
                if (key.op != '+') {
                    return std::nullopt;
                }
                key.first = true;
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
    return (key.nth != 0 && key.all) || (key.first && (key.nth != 0 || key.all || !key.selectors.empty()))
               ? std::nullopt
               : std::optional(key);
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
                if (!key->selects()) {
                    insert(p, key->name, end, depth, entry);
                    continue;
                }
                std::vector<const KvNode*> beside;
                for (const KvNode& n : there) {
                    if (iequals(n.key, key->name) && std::all_of(key->selectors.begin(), key->selectors.end(),
                                                                 [&](const Selector& s) { return matches(n, s); })) {
                        beside.push_back(&n);
                    }
                }
                if (key->nth != 0) {
                    beside = key->nth <= beside.size() ? std::vector<const KvNode*>{beside[key->nth - 1]}
                                                       : std::vector<const KvNode*>{};
                }
                if (key->all) {
                    fail("goes behind one, not all of them");
                } else if (beside.empty()) {
                    fail("not found");
                } else if (key->first) {
                    insert(p, key->name, beside.front()->begin, depth, entry);
                } else if (beside.size() > 1) {
                    fail("there are " + std::to_string(beside.size()) + " of these; say which it goes behind");
                } else {
                    insert_behind(p, key->name, *beside.front(), depth, entry);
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

    // On the lines after the one `n` ends on, or between it and what else
    // that line has.
    void insert_behind(const KvNode& p, const std::string& name, const KvNode& n, int depth, const std::string& entry) {
        std::size_t at = n.end;
        while (at < text_.size() && (text_[at] == ' ' || text_[at] == '\t' || text_[at] == '\r')) {
            ++at;
        }
        if (text_.substr(at, 2) == "//") {
            at = std::min(text_.find('\n', at), text_.size());
        }
        const bool line = at < text_.size() && text_[at] == '\n';
        std::string out;
        if (line) {
            ++at;
        } else {
            at = at == text_.size() ? at : n.end;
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

namespace {

constexpr KvOptions kTable{.escaped_quotes = true};

bool same(const std::vector<KvNode>& a, const std::vector<KvNode>& b, std::string* where = nullptr);

bool same(const KvNode& a, const KvNode& b) {
    return a.is_block == b.is_block && iequals(a.key, b.key) &&
           (a.is_block ? same(a.children, b.children) : a.value == b.value);
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    }
    return out;
}

// The entries of each key, in their order; the keys as they first appear.
struct Groups {
    std::vector<std::string> keys;
    std::map<std::string, std::vector<const KvNode*>> of;

    explicit Groups(const std::vector<KvNode>& entries) {
        for (const KvNode& n : entries) {
            auto& group = of[lower(n.key)];
            if (group.empty()) {
                keys.push_back(lower(n.key));
            }
            group.push_back(&n);
        }
    }
};

bool same(const std::vector<KvNode>& a, const std::vector<KvNode>& b, std::string* where) {
    const Groups ga(a), gb(b);
    const auto differs = [&](const std::string& at) {
        if (where) {
            *where = at + (where->empty() ? "" : "/" + *where);
        }
        return false;
    };
    for (const std::string& key : gb.keys) {
        if (!ga.of.contains(key)) {
            return differs(gb.of.at(key).front()->key);
        }
    }
    for (const std::string& key : ga.keys) {
        const auto& in_a = ga.of.at(key);
        const auto in_b = gb.of.find(key);
        if (in_b == gb.of.end() || in_a.size() != in_b->second.size()) {
            return differs(in_a.front()->key);
        }
        for (std::size_t i = 0; i < in_a.size(); ++i) {
            const KvNode &x = *in_a[i], &y = *in_b->second[i];
            if (x.is_block != y.is_block || (x.is_block ? !same(x.children, y.children, where) : x.value != y.value)) {
                return differs(x.key + (in_a.size() > 1 ? "[#" + std::to_string(i + 1) + "]" : ""));
            }
        }
    }
    return true;
}

// Works out a patch between two tables' entries.
class Differ {
public:
    std::string problem;

    std::string entries(const std::vector<KvNode>& from, const std::vector<KvNode>& to, int depth) {
        const Groups before(from), after(to);
        std::string out;
        for (const std::string& key : before.keys) {
            const auto now = after.of.find(key);
            out += group(before.of.at(key), now == after.of.end() ? Group{} : now->second, depth);
        }
        for (const std::string& key : after.keys) {
            if (!before.of.contains(key)) {
                const Group& fresh = after.of.at(key);
                for (const KvNode* n : fresh) {
                    add(*n, fresh.size() == 1 ? "" : "+", "", depth, out);
                }
            }
        }
        return out;
    }

    using Group = std::vector<const KvNode*>;

    // Which of `from` each of `to` is, null for a new one.
    static std::vector<const KvNode*> pair_up(const Group& from, const Group& to) {
        if (from.size() == 1 && to.size() == 1 && from[0]->is_block == to[0]->is_block) {
            return {from[0]}; // The only one of its key, however much is changed in it.
        }
        // What is the same at both ends stays; the rest is paired so that
        // as much as possible stays, in its order.
        std::size_t head = 0, tail = 0;
        while (head < from.size() && head < to.size() && same(*from[head], *to[head])) {
            ++head;
        }
        while (tail + head < from.size() && tail + head < to.size() &&
               same(*from[from.size() - 1 - tail], *to[to.size() - 1 - tail])) {
            ++tail;
        }
        const std::size_t n = from.size() - head - tail, m = to.size() - head - tail;
        const std::string identity = identity_of(from);
        std::vector<int> best((n + 1) * (m + 1), 0), alike(n * m, 0);
        const auto cell = [m](std::size_t i, std::size_t j) { return i * (m + 1) + j; };
        for (std::size_t i = n; i-- > 0;) {
            for (std::size_t j = m; j-- > 0;) {
                const int with = likeness(*from[head + i], *to[head + j], identity);
                alike[i * m + j] = with;
                best[cell(i, j)] = std::max({best[cell(i + 1, j)], best[cell(i, j + 1)],
                                             with > 0 ? with + best[cell(i + 1, j + 1)] : 0});
            }
        }
        std::vector<const KvNode*> was(to.size(), nullptr);
        for (std::size_t i = 0; i < head; ++i) {
            was[i] = from[i];
        }
        for (std::size_t i = 1; i <= tail; ++i) {
            was[to.size() - i] = from[from.size() - i];
        }
        for (std::size_t i = 0, j = 0; i < n && j < m;) {
            const int with = alike[i * m + j];
            if (with > 0 && best[cell(i, j)] == with + best[cell(i + 1, j + 1)]) {
                was[head + j] = from[head + i];
                ++i, ++j;
            } else if (best[cell(i, j)] == best[cell(i + 1, j)]) {
                ++i;
            } else {
                ++j;
            }
        }
        return was;
    }

private:

    static std::string tabs(int depth) { return std::string(static_cast<std::size_t>(depth), '\t'); }

    void write(const std::string& key, const KvNode& n, int depth, std::string& out) {
        out += tabs(depth) + quoted(key);
        if (!n.is_block) {
            out += "\t" + quoted(n.value) + "\n";
            return;
        }
        out += "\n" + tabs(depth) + "{\n";
        for (const KvNode& c : n.children) {
            add(c, "", "", depth + 1, out);
        }
        out += tabs(depth) + "}\n";
    }

    void add(const KvNode& n, const std::string& op, const std::string& select, int depth, std::string& out) {
        const auto key = parse_key(n.key);
        if (!key || !key->plain()) {
            problem = "a patch cannot add a key of this name: " + n.key;
        }
        write(op + n.key + select, n, depth, out);
    }

    // Paths to values that may tell a block from its like, the best first.
    static void paths_of(const KvNode& n, std::vector<std::string>& out) {
        for (const KvNode& c : n.children) {
            if (!c.is_block) {
                out.push_back(c.key);
            }
        }
        for (const KvNode& c : n.children) {
            for (const KvNode& cc : c.children) {
                if (!cc.is_block) {
                    out.push_back(c.key + "/" + cc.key);
                }
            }
        }
        const auto rank = [](const std::string& path) {
            static constexpr std::string_view kNames[] = {"InternalName", "TemplateName", "Title", "ID", "Name"};
            const std::string_view last = std::string_view(path).substr(path.find('/') + 1);
            std::size_t i = 0;
            while (i < std::size(kNames) && !iequals(last, kNames[i])) {
                ++i;
            }
            return i;
        };
        std::stable_sort(out.begin(), out.end(), [&](const std::string& a, const std::string& b) { return rank(a) < rank(b); });
        std::erase_if(out, [](const std::string& p) { return p.find_first_of("=[]") != std::string::npos; });
    }

    static const KvNode* at_path(const KvNode& n, const std::string& path) {
        const std::size_t slash = path.find('/');
        const KvNode* c = n.find(std::string_view(path).substr(0, slash));
        if (c && slash != std::string::npos) {
            c = c->find(std::string_view(path).substr(slash + 1));
        }
        return c && !c->is_block ? c : nullptr;
    }

    // How a patch says which of `all` `n` is. `kind`: whether only entries of
    // its kind (block or value) count, as where one is changed.
    static std::string selector(const KvNode& n, const Group& all, bool kind) {
        Group like;
        for (const KvNode* o : all) {
            if (!kind || o->is_block == n.is_block) {
                like.push_back(o);
            }
        }
        if (like.size() == 1) {
            return "";
        }
        // Where it is among those a selector leaves; nullopt if the selector
        // does not read back as meant.
        const auto among = [&](const std::string& select) -> std::optional<std::pair<std::size_t, std::size_t>> {
            const auto key = parse_key("k" + select);
            if (!key || key->selectors.size() != 1 || !matches(n, key->selectors[0])) {
                return std::nullopt;
            }
            std::size_t count = 0, place = 0;
            for (const KvNode* o : like) {
                count += matches(*o, key->selectors[0]) ? 1 : 0;
                place = o == &n ? count : place;
            }
            return std::pair(place, count);
        };
        const auto fits = [](std::string_view v) {
            return !v.empty() && v.size() <= 60 && v.find_first_of("\r\n\\") == std::string_view::npos;
        };
        if (!n.is_block) {
            const std::string select = "[=" + n.value + "]";
            if (const auto at = fits(n.value) ? among(select) : std::nullopt) {
                return at->second == 1 ? select : select + "[#" + std::to_string(at->first) + "]";
            }
        } else {
            std::vector<std::string> paths;
            paths_of(n, paths);
            for (const std::string& path : paths) {
                const std::string& value = at_path(n, path) ? at_path(n, path)->value : std::string();
                const std::string select = "[" + path + "=" + value + "]";
                if (const auto at = fits(value) ? among(select) : std::nullopt; at && at->second == 1) {
                    return select;
                }
            }
        }
        const auto at = std::find(like.begin(), like.end(), &n) - like.begin();
        return "[#" + std::to_string(at + 1) + "]";
    }

    // How alike two entries of one key are: 0 not at all, 1000 the same.
    static int likeness(const KvNode& a, const KvNode& b, const std::string& identity) {
        if (a.is_block != b.is_block) {
            return 0;
        }
        if (same(a, b)) {
            return 1000;
        }
        if (!a.is_block) {
            return 100; // Another value of its own.
        }
        if (!identity.empty()) {
            const KvNode *x = at_path(a, identity), *y = at_path(b, identity);
            if (x && y && iequals(x->value, y->value)) {
                return 900;
            }
        }
        std::size_t shared = 0;
        std::vector<bool> used(b.children.size(), false);
        for (const KvNode& c : a.children) {
            for (std::size_t i = 0; i < b.children.size(); ++i) {
                if (!used[i] && same(c, b.children[i])) {
                    used[i] = true;
                    ++shared;
                    break;
                }
            }
        }
        const std::size_t most = std::max(a.children.size(), b.children.size());
        return most == 0 ? 0 : 2 * shared >= most ? static_cast<int>(100 + 700 * shared / most) : 0;
    }

    // Which value tells the blocks of a group apart: the first path that has
    // a different one in each.
    static std::string identity_of(const Group& group) {
        const auto block = std::find_if(group.begin(), group.end(), [](const KvNode* n) { return n->is_block; });
        if (block == group.end()) {
            return "";
        }
        std::vector<std::string> paths;
        paths_of(**block, paths);
        for (const std::string& path : paths) {
            std::set<std::string> values;
            if (std::all_of(group.begin(), group.end(), [&](const KvNode* n) {
                    const KvNode* v = at_path(*n, path);
                    return v && values.insert(lower(v->value)).second;
                })) {
                return path;
            }
        }
        return "";
    }

    std::string group(const Group& from, const Group& to, int depth) {
        const std::vector<const KvNode*> was = pair_up(from, to);
        std::map<const KvNode*, const KvNode*> stays;
        for (std::size_t j = 0; j < to.size(); ++j) {
            if (was[j]) {
                stays.emplace(was[j], to[j]);
            }
        }

        std::string out;
        for (std::size_t i = 0; i < from.size(); ++i) {
            const KvNode& a = *from[i];
            const auto stay = stays.find(&a);
            const KvNode* b = stay == stays.end() ? nullptr : stay->second;
            if (!b) {
                out += tabs(depth) + quoted("-" + a.key + selector(a, from, false)) + "\t\"\"\n";
            } else if (!same(a, *b)) {
                const std::string key = a.key + selector(a, from, true);
                if (const auto read = parse_key(key); !read || read->op != 0) {
                    problem = "a patch cannot name this key: " + a.key;
                }
                if (a.is_block) {
                    out += tabs(depth) + quoted(key) + "\n" + tabs(depth) + "{\n" +
                           entries(a.children, b->children, depth + 1) + tabs(depth) + "}\n";
                } else {
                    write(key, *b, depth, out);
                }
            }
        }
        // What is new goes behind the one before it that was there, or at the
        // end if none there comes after.
        std::size_t last = 0; // Past the last of `to` that was there.
        for (std::size_t j = 0; j < to.size(); ++j) {
            last = was[j] ? j + 1 : last;
        }
        const KvNode* behind = nullptr;
        for (std::size_t j = 0; j < to.size(); ++j) {
            if (was[j]) {
                behind = was[j];
                continue;
            }
            std::string select;
            if (j < last) {
                select = !behind ? "[#0]" : from.size() == 1 ? "[#1]" : selector(*behind, from, false);
            }
            add(*to[j], "+", select, depth, out);
        }
        return out;
    }
};

std::string_view without_mark(std::string_view text) {
    return text.starts_with("\xef\xbb\xbf") ? text.substr(3) : text;
}

} // namespace

namespace {

void compare_entries(const std::vector<KvNode>& was, const std::vector<KvNode>& now, KvCompared& out) {
    const Groups before(was), after(now);
    std::map<const KvNode*, const KvNode*> of;
    std::set<const KvNode*> stays;
    for (const std::string& key : after.keys) {
        const Differ::Group& to = after.of.at(key);
        const auto from = before.of.find(key);
        if (from == before.of.end()) {
            continue;
        }
        const auto pairs = Differ::pair_up(from->second, to);
        for (std::size_t i = 0; i < to.size(); ++i) {
            if (pairs[i]) {
                of.emplace(to[i], pairs[i]);
                stays.insert(pairs[i]);
            }
        }
    }
    for (const KvNode& n : now) {
        KvCompared c;
        c.now = &n;
        const auto from = of.find(&n);
        c.was = from == of.end() ? nullptr : from->second;
        static const std::vector<KvNode> kNone;
        if (n.is_block) {
            compare_entries(c.was ? c.was->children : kNone, n.children, c);
        }
        c.changed = c.changed || !c.was || (!n.is_block && n.value != c.was->value);
        out.changed = out.changed || c.changed;
        out.children.push_back(std::move(c));
    }
    for (const KvNode& n : was) {
        if (!stays.contains(&n)) {
            out.gone.push_back(&n);
            out.changed = true;
        }
    }
}

void write_entries(const std::vector<KvNode>& entries, std::string_view newline, std::size_t depth, std::string& out) {
    const std::string tabs(depth, '\t');
    for (const KvNode& n : entries) {
        out += tabs + quoted(n.key);
        if (n.is_block) {
            out += std::string(newline) + tabs + "{" + std::string(newline);
            write_entries(n.children, newline, depth + 1, out);
            out += tabs + "}" + std::string(newline);
        } else {
            out += "\t" + quoted(n.value) + std::string(newline);
        }
    }
}

} // namespace

KvCompared compare_keyvalues(const std::vector<KvNode>& was, const std::vector<KvNode>& now) {
    KvCompared out;
    compare_entries(was, now, out);
    return out;
}

std::string write_keyvalues(const std::vector<KvNode>& entries, std::string_view newline) {
    std::string out;
    write_entries(entries, newline, 0, out);
    return out;
}

std::optional<std::string> keyvalues_difference(std::string_view a, std::string_view b) {
    std::string where;
    return same(parse_keyvalues(without_mark(a), kTable).roots, parse_keyvalues(without_mark(b), kTable).roots, &where)
               ? std::nullopt
               : std::optional(where);
}

KvDiff diff_keyvalues(std::string_view from, std::string_view to) {
    Differ differ;
    const KvDocument before = parse_keyvalues(from, kTable), after = parse_keyvalues(without_mark(to), kTable);
    KvDiff out;
    out.patch = differ.entries(before.roots, after.roots, 0);
    out.problem = differ.problem;
    if (out.problem.empty() && !out.patch.empty()) {
        KvPatchedText made{std::string(from)};
        made.apply(out.patch, 0);
        if (!made.problems().empty()) {
            out.problem = made.problems().front().message;
        } else if (const auto where = keyvalues_difference(made.text(), to)) {
            out.problem = "a patch does not give the same at " + *where;
        }
    }
    return out;
}

} // namespace openbl::formats
