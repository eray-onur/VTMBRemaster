#include "openbl/game/mod_interface.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <set>

namespace openbl::game {

namespace {

using Box = ModInterface::Box;
using Element = ModInterface::Element;
using Length = ModInterface::Length;
using Place = ModInterface::Place;
using Beside = ModInterface::Beside;

constexpr int kDeepest = 8; // Boxes in boxes.

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::optional<float> number_in(std::string_view text) {
    const std::string s(text);
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    return !s.empty() && *end == '\0' && std::isfinite(v) ? std::optional(static_cast<float>(v)) : std::nullopt;
}

std::vector<std::string> words(std::string_view text) {
    std::vector<std::string> out;
    std::string word;
    for (const char c : text) {
        if (std::isspace(static_cast<unsigned char>(c)) || c == ',') {
            if (!word.empty()) {
                out.push_back(std::exchange(word, {}));
            }
        } else {
            word += c;
        }
    }
    if (!word.empty()) {
        out.push_back(word);
    }
    return out;
}

struct Reader {
    std::vector<vfs::ModFileProblem>* problems = nullptr;
    std::size_t mod = 0;

    void wrong(std::size_t line, std::string message) const {
        if (problems) {
            problems->push_back({mod, std::string(kModInterface), line, std::move(message)});
        }
    }
    float number(const formats::KvNode& n, float least, float most, float otherwise) const {
        const auto v = number_in(n.value);
        if (!v || *v < least || *v > most) {
            char range[96];
            std::snprintf(range, sizeof(range), "from %g to %g", static_cast<double>(least), static_cast<double>(most));
            wrong(n.line, "\"" + n.key + "\" is \"" + n.value + "\", not a number " + range);
            return v ? std::clamp(*v, least, most) : otherwise;
        }
        return *v;
    }
    Length length(const formats::KvNode& n, bool can_fill) const {
        const std::string v = lower(n.value);
        if (v == "auto") {
            return {};
        }
        if (v == "fill" && can_fill) {
            return {Length::Kind::Fill, 0};
        }
        if (v.ends_with('%')) {
            if (const auto p = number_in(std::string_view(v).substr(0, v.size() - 1)); p && *p > 0 && *p <= 100) {
                return {Length::Kind::Percent, *p / 100.0f};
            }
        } else if (const auto u = number_in(v); u && *u >= 0 && *u <= 10000) {
            return {Length::Kind::Units, *u};
        }
        wrong(n.line, "\"" + n.key + "\" is \"" + n.value + "\", not a length: 120, 25%, " + (can_fill ? "fill or auto" : "or auto"));
        return {};
    }
    bool yes(const formats::KvNode& n) const { return number_in(n.value).value_or(0) != 0; }

    // A key every box has, or one of its kind's. False: it has no such key.
    bool key(Box& b, const formats::KvNode& n, const std::string& k) const {
        using Kind = Box::Kind;
        const bool holds = b.kind == Kind::Column || b.kind == Kind::Row || b.kind == Kind::Grid;
        const bool fills = b.kind == Kind::Bar || b.kind == Kind::Dial;
        if (k == "width") {
            b.width = length(n, true);
        } else if (k == "height") {
            b.height = length(n, false);
        } else if (k == "min_width") {
            b.min_width = number(n, 0, 10000, 0);
        } else if (k == "max_width") {
            b.max_width = number(n, 1, 10000, 0);
        } else if (k == "max_height" && b.kind == Kind::Picture) {
            b.max_height = number(n, 1, 10000, 0);
        } else if (k == "if") {
            b.condition = n.value;
        } else if (k == "wider_than") {
            b.wider = number(n, 0.1f, 20, 0);
        } else if (k == "narrower_than") {
            b.narrower = number(n, 0.1f, 20, 0);
        } else if (k == "colour" || k == "color") {
            b.colour = n.value;
        } else if (holds && k == "padding") {
            const auto w = words(n.value);
            float v[4] = {};
            bool good = w.size() == 1 || w.size() == 2 || w.size() == 4;
            for (std::size_t i = 0; good && i < w.size(); ++i) {
                const auto p = number_in(w[i]);
                good = p && *p >= 0 && *p <= 1000;
                v[i] = p.value_or(0);
            }
            if (!good) {
                wrong(n.line, "\"padding\" is \"" + n.value + "\": it takes one number, two (across, down) or four (left, top, right, bottom)");
            } else {
                for (std::size_t i = 0; i < 4; ++i) {
                    b.padding[i] = v[w.size() == 4 ? i : w.size() == 2 ? i % 2 : 0];
                }
            }
        } else if (holds && k == "gap") {
            b.gap = number(n, 0, 1000, 4);
        } else if ((holds || b.kind == Kind::Text) && k == "align") {
            const std::string v = lower(n.value);
            if (v == "left" || v == "top") {
                b.align = -1;
            } else if (v == "middle" || v == "centre" || v == "center") {
                b.align = 0;
            } else if (v == "right" || v == "bottom") {
                b.align = 1;
            } else {
                wrong(n.line, "\"align\" is \"" + n.value + "\", not left, middle or right (in a Row top, middle or bottom)");
            }
        } else if (holds && k == "background") {
            b.background = n.value;
        } else if (holds && k == "border") {
            b.border = n.value;
        } else if (holds && k == "frame") {
            b.frame = n.value;
        } else if (holds && k == "slice") {
            b.slice = number(n, 1, 4096, 0);
        } else if (holds && k == "items") {
            b.items = lower(n.value);
        } else if (holds && k == "most") {
            b.most = static_cast<int>(number(n, 1, 100, 100));
        } else if (b.kind == Kind::Row && k == "wrap") {
            b.wrap = yes(n);
        } else if (b.kind == Kind::Grid && k == "columns") {
            b.columns = static_cast<int>(number(n, 1, 100, 1));
        } else if (b.kind == Kind::Grid && k == "cell") {
            b.cell = number(n, 1, 10000, 64);
        } else if (b.kind == Kind::Text && k == "text") {
            b.text = n.value;
            for (std::size_t at = 0; (at = b.text.find("\\n", at)) != std::string::npos;) {
                b.text.replace(at, 2, "\n");
            }
        } else if (b.kind == Kind::Text && k == "font") {
            b.font = n.value;
        } else if (b.kind == Kind::Text && k == "size") {
            b.size = number(n, 4, 400, 14);
        } else if (b.kind == Kind::Text && k == "lines") {
            b.lines = static_cast<int>(number(n, 1, 1000, 0));
        } else if (b.kind == Kind::Text && k == "shadow") {
            b.shadow = yes(n);
        } else if ((b.kind == Kind::Picture || fills) && k == "picture") {
            b.picture = n.value;
        } else if (fills && k == "value") {
            b.value = n.value;
        } else if (fills && k == "of") {
            b.of = n.value;
        } else if (fills && k == "smooth") {
            b.smooth = yes(n);
        } else if (b.kind == Kind::Bar && k == "empty") {
            b.empty = n.value;
        } else if (b.kind == Kind::Bar && k == "background") {
            b.background = n.value;
        } else if (b.kind == Kind::Bar && k == "border") {
            b.border = n.value;
        } else if (b.kind == Kind::Bar && k == "direction") {
            const std::string v = lower(n.value);
            static constexpr std::string_view kWays[] = {"right", "left", "up", "down"};
            const auto way = std::find(std::begin(kWays), std::end(kWays), v);
            if (way == std::end(kWays)) {
                wrong(n.line, "\"direction\" is \"" + n.value + "\", not right, left, up or down");
            } else {
                b.direction = static_cast<int>(way - std::begin(kWays));
            }
        } else if (b.kind == Kind::Dial && k == "needle") {
            b.needle = n.value;
        } else if (b.kind == Kind::Dial && k == "turn_from") {
            b.turn_from = number(n, -3600, 3600, -120);
        } else if (b.kind == Kind::Dial && k == "turn_to") {
            b.turn_to = number(n, -3600, 3600, 120);
        } else {
            return false;
        }
        return true;
    }

    static std::optional<Box::Kind> kind_named(const std::string& k) {
        using Kind = Box::Kind;
        static constexpr std::pair<std::string_view, Kind> kKinds[] = {
            {"column", Kind::Column},   {"row", Kind::Row}, {"grid", Kind::Grid}, {"text", Kind::Text},
            {"picture", Kind::Picture}, {"bar", Kind::Bar}, {"dial", Kind::Dial}, {"space", Kind::Space}};
        for (const auto& [name, kind] : kKinds) {
            if (k == name) {
                return kind;
            }
        }
        return std::nullopt;
    }

    // The boxes and keys in a block. `also`: a key that is the element's own.
    using Also = std::function<bool(const formats::KvNode&, const std::string&)>;
    void read(Box& b, const formats::KvNode& block, int deep, const Also& also) const {
        const bool holds = b.kind == Box::Kind::Column || b.kind == Box::Kind::Row || b.kind == Box::Kind::Grid;
        for (const formats::KvNode& n : block.children) {
            const std::string k = lower(n.key);
            if (also && also(n, k)) {
                continue;
            }
            if (n.is_block) {
                const auto kind = kind_named(k);
                if (!kind) {
                    wrong(n.line, "there is no box \"" + n.key + "\": Column, Row, Grid, Text, Picture, Bar, Dial and Space");
                } else if (!holds) {
                    wrong(n.line, "a " + block.key + " holds no other boxes");
                } else if (deep >= kDeepest) {
                    wrong(n.line, "more than " + std::to_string(kDeepest) + " boxes in one another");
                } else {
                    Box child;
                    child.kind = *kind;
                    child.line = n.line;
                    child.align = child.kind == Box::Kind::Row ? 0 : -1;
                    read(child, n, deep + 1, {});
                    b.children.push_back(std::move(child));
                }
            } else if (!key(b, n, k)) {
                wrong(n.line, "\"" + block.key + "\" has no key \"" + n.key + "\"");
            }
        }
    }
};

bool read_place(Element& e, std::string_view text) {
    const auto w = words(lower(text));
    static constexpr std::pair<std::string_view, Beside> kBeside[] = {
        {"below", Beside::Below}, {"above", Beside::Above}, {"left", Beside::Left}, {"right", Beside::Right}};
    const bool of = w.size() == 3 && w[1] == "of" && (w[0] == "left" || w[0] == "right");
    if (of || (w.size() == 2 && (w[0] == "below" || w[0] == "above"))) {
        for (const auto& [name, beside] : kBeside) {
            if (w[0] == name) {
                e.beside = beside;
            }
        }
        e.neighbour = w.back();
        return true;
    }
    int across = 0, down = 0;
    bool any = false;
    for (const std::string& s : w) {
        if (s == "left" || s == "right") {
            across = s == "left" ? -1 : 1;
        } else if (s == "top" || s == "bottom") {
            down = s == "top" ? -1 : 1;
        } else if (s != "middle" && s != "centre" && s != "center") {
            return false;
        }
        any = true;
    }
    static constexpr Place kPlaces[3][3] = {{Place::TopLeft, Place::Top, Place::TopRight},
                                            {Place::Left, Place::Middle, Place::Right},
                                            {Place::BottomLeft, Place::Bottom, Place::BottomRight}};
    e.place = kPlaces[down + 1][across + 1];
    return any && w.size() <= 2;
}

} // namespace

ModInterface::ModInterface(const vfs::GameFileSystem& files, std::vector<vfs::ModFileProblem>* problems) {
    for (std::size_t mod = 0; mod < files.mods().size(); ++mod) {
        const auto data = files.read_own(mod, kModInterface);
        if (!data) {
            continue;
        }
        const Reader r{problems, mod};
        const auto doc =
            formats::parse_keyvalues(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()));
        for (const auto& d : doc.diagnostics) {
            r.wrong(d.line, d.message);
        }
        const auto root = std::find_if(doc.roots.begin(), doc.roots.end(), [](const formats::KvNode& n) {
            return n.is_block && formats::iequals(n.key, "Interface");
        });
        if (root == doc.roots.end()) {
            r.wrong(0, "no \"Interface\" block");
            continue;
        }
        const std::size_t first = elements_.size();
        std::vector<std::size_t> lines;
        for (const formats::KvNode& n : root->children) {
            Element e;
            e.id = lower(n.key);
            e.mod = mod;
            e.mod_id = files.mods()[mod].id;
            if (!n.is_block) {
                r.wrong(n.line, "\"" + n.key + "\" is no element: it needs a block");
                continue;
            }
            if (std::any_of(elements_.begin() + static_cast<std::ptrdiff_t>(first), elements_.end(),
                            [&](const Element& o) { return o.id == e.id; })) {
                r.wrong(n.line, "two elements called " + n.key);
                continue;
            }
            // Its layout first: which other keys it has depends on it.
            if (const formats::KvNode* lay = n.find("layout")) {
                const auto kind = Reader::kind_named(lower(lay->value));
                if (kind && (*kind == Box::Kind::Column || *kind == Box::Kind::Row || *kind == Box::Kind::Grid)) {
                    e.box.kind = *kind;
                } else {
                    r.wrong(lay->line, "\"layout\" is \"" + lay->value + "\", not column, row or grid");
                }
            }
            e.box.align = e.box.kind == Box::Kind::Row ? 0 : -1;
            e.box.line = n.line;
            r.read(e.box, n, 1, [&](const formats::KvNode& k, const std::string& name) {
                if (name == "layout") {
                    return true;
                }
                if (name == "place") {
                    if (!read_place(e, k.value)) {
                        r.wrong(k.line, "\"place\" is \"" + k.value +
                                            "\", not \"top right\", \"bottom\", \"middle\" ... or \"below another_element\", \"right of another_element\"");
                    }
                } else if (name == "margin") {
                    e.margin = r.number(k, 0, 1000, 16);
                } else if (name == "order") {
                    e.order = static_cast<int>(r.number(k, -1000, 1000, 0));
                } else if (name == "show") {
                    e.at_once = r.yes(k);
                } else if (name == "fade") {
                    e.fade = r.number(k, 0, 60, 0.25f);
                } else if (name == "stays") {
                    e.stays = r.number(k, 0, 3600, 0);
                } else if (name == "scale") {
                    e.scale = k.value;
                } else if (name == "values" && k.is_block) {
                    for (const formats::KvNode& v : k.children) {
                        // A block is a list: each of its blocks an entry, or each of its values.
                        script::PythonHost::ShownValue& to = e.values[lower(v.key)];
                        to.text = v.value;
                        to.list = v.is_block;
                        for (const formats::KvNode& row : v.children) {
                            std::map<std::string, std::string> entry;
                            if (!row.is_block) {
                                entry["item"] = row.value;
                            }
                            for (const formats::KvNode& f : row.children) {
                                entry[lower(f.key)] = f.value;
                            }
                            to.rows.push_back(std::move(entry));
                        }
                    }
                } else {
                    return false;
                }
                return true;
            });
            lines.push_back(n.line);
            elements_.push_back(std::move(e));
        }
        // Whom they are beside: one of the mod's, and never in a ring.
        for (std::size_t i = first; i < elements_.size(); ++i) {
            Element& e = elements_[i];
            const auto find = [&](const std::string& id) {
                return std::find_if(elements_.begin() + static_cast<std::ptrdiff_t>(first), elements_.end(),
                                    [&](const Element& o) { return o.id == id; });
            };
            if (e.beside == Beside::None) {
                continue;
            }
            std::set<std::string> seen{e.id};
            auto at = find(e.neighbour);
            bool good = at != elements_.end();
            while (good && at->beside != Beside::None) {
                good = seen.insert(at->id).second;
                at = find(at->neighbour);
                good = good && at != elements_.end();
            }
            if (!good || seen.contains(at->id)) {
                r.wrong(lines[i - first], e.id + ": \"place\": there is no element " + e.neighbour + " it could be beside");
                e.beside = Beside::None;
            } else {
                e.place = at->place; // Where it is while the other is not shown.
            }
        }
    }
    reset();
}

std::vector<std::string> ModInterface::names(std::string_view mod) const {
    std::vector<std::string> out;
    for (const Element& e : elements_) {
        if (e.mod_id == mod) {
            out.push_back(e.id);
        }
    }
    return out;
}

void ModInterface::reset() {
    changed_ = true;
    states_.assign(elements_.size(), {});
    for (std::size_t i = 0; i < elements_.size(); ++i) {
        states_[i].on = elements_[i].at_once;
        states_[i].values = elements_[i].values;
    }
}

void ModInterface::set_settings(const vfs::ModSettings& settings) {
    changed_ = true;
    settings_.clear();
    for (const auto& group : settings.groups()) {
        for (const auto& s : group.settings) {
            settings_[group.mod][s.key] = settings.value(group.mod, s.key).value_or(s.standard);
        }
    }
}

void ModInterface::show(std::string_view mod, std::string_view element, const Values& values) {
    changed_ = true;
    for (std::size_t i = 0; i < elements_.size(); ++i) {
        if (elements_[i].mod_id == mod && formats::iequals(elements_[i].id, element)) {
            states_[i].on = true;
            states_[i].since.reset();
            for (const auto& [key, value] : values) {
                states_[i].values[key] = value;
            }
        }
    }
}

void ModInterface::hide(std::string_view mod, std::string_view element) {
    changed_ = true;
    for (std::size_t i = 0; i < elements_.size(); ++i) {
        if (elements_[i].mod_id == mod && formats::iequals(elements_[i].id, element)) {
            states_[i].on = false;
        }
    }
}

namespace {

// Moves `v` towards `goal`; `per_second` 0: at once.
float toward(float v, float goal, float seconds, float dt) {
    if (seconds <= 0) {
        return goal;
    }
    return v < goal ? std::min(v + dt / seconds, goal) : std::max(v - dt / seconds, goal);
}

float ease(float v, float goal, float dt) {
    v += (goal - v) * (1.0f - std::exp(-10.0f * dt));
    return std::abs(goal - v) < 0.002f * std::max(1.0f, std::abs(goal)) ? goal : v;
}

// What a layout is worked out with.
struct Scope {
    const ModInterface::Values* values = nullptr;
    const std::map<std::string, std::string>* row = nullptr; // An entry of a list.
    const std::map<std::string, std::string>* settings = nullptr;

    const script::PythonHost::ShownValue* value(const std::string& key) const {
        const auto it = values->find(key);
        return it == values->end() ? nullptr : &it->second;
    }
    std::string text(std::string_view name) const {
        const std::string key = lower(name);
        if (key.starts_with('$')) {
            if (settings) {
                if (const auto it = settings->find(key.substr(1)); it != settings->end()) {
                    return it->second;
                }
            }
            return {};
        }
        if (row) {
            if (const auto it = row->find(key); it != row->end()) {
                return it->second;
            }
        }
        const auto* v = value(key);
        return !v ? std::string() : v->list ? std::to_string(v->rows.size()) : v->text;
    }
    std::string filled(std::string_view text) const {
        std::string out;
        for (std::size_t at = 0; at < text.size();) {
            const std::size_t open = text.find('{', at), close = open == text.npos ? open : text.find('}', open);
            if (close == text.npos) {
                out += text.substr(at);
                break;
            }
            out += text.substr(at, open - at);
            out += this->text(text.substr(open + 1, close - open - 1));
            at = close + 1;
        }
        return out;
    }
    float number(std::string_view text, float otherwise) const { return number_in(filled(text)).value_or(otherwise); }
    // "kills", "!kills", "kills >= 3".
    bool holds(std::string_view condition) const {
        auto w = words(condition);
        if (w.empty()) {
            return true;
        }
        const bool no = w[0].starts_with('!');
        const std::string is = this->text(std::string_view(w[0]).substr(no ? 1 : 0));
        const auto a = number_in(is);
        if (w.size() < 3) {
            return (!is.empty() && a.value_or(1) != 0) != no;
        }
        const std::string wanted = filled(w[2]);
        const auto b = number_in(wanted);
        const float order = a && b ? *a - *b : static_cast<float>(lower(is).compare(lower(wanted)));
        const std::string& op = w[1];
        const bool so = op == "=" || op == "==" ? order == 0 : op == "!=" ? order != 0 : op == "<" ? order < 0
                        : op == ">" ? order > 0 : op == "<=" ? order <= 0 : op == ">=" ? order >= 0 : false;
        return so != no;
    }
    std::optional<InterfaceColour> colour(std::string_view text) const {
        const auto w = words(filled(text));
        if (w.size() != 3 && w.size() != 4) {
            return std::nullopt;
        }
        float v[4] = {0, 0, 0, 255};
        for (std::size_t i = 0; i < w.size(); ++i) {
            v[i] = std::clamp(number_in(w[i]).value_or(255), 0.0f, 255.0f);
        }
        return InterfaceColour{v[0] / 255, v[1] / 255, v[2] / 255, v[3] / 255};
    }
};

// A box with its size, then its place.
struct Laid {
    const Box* box = nullptr;
    Scope scope;
    std::uint64_t path = 0;
    float x = 0, y = 0, w = 0, h = 0;
    std::vector<Laid> in;
    std::vector<std::string> lines; // A Text's.
    const InterfaceAssets::Font* font = nullptr;
};

class Layout {
public:
    Layout(InterfaceAssets& assets, std::size_t mod, float unit, float aspect, std::vector<std::string>& complaints)
        : assets_(assets), mod_(mod), unit_(unit), aspect_(aspect), complaints_(complaints) {}

    // Sized for at most `room` across; `whole`: exactly that, if it can stretch.
    std::optional<Laid> measure(const Box& b, const Scope& scope, std::uint64_t path, float room, bool whole) {
        if (!there(b, scope)) {
            return std::nullopt;
        }
        room = std::max(room, 1.0f);
        Laid out;
        out.box = &b;
        out.scope = scope;
        out.path = path;
        bool set = whole;
        float across = room;
        if (!whole && b.width.kind == Length::Kind::Units) {
            across = b.width.value * unit_;
            set = true;
        } else if (!whole && b.width.kind == Length::Kind::Percent) {
            across = b.width.value * room;
            set = true;
        }
        across = limited(b, across);
        if (across > room + 0.5f) {
            if (b.width.kind == Length::Kind::Units) {
                complain("a " + kind_name(b) + " (line " + std::to_string(b.line) + ") has no room for its width");
            }
            across = room;
        }
        switch (b.kind) {
        case Box::Kind::Column:
        case Box::Kind::Row:
        case Box::Kind::Grid:
            hold(b, scope, path, across, set, out);
            break;
        case Box::Kind::Text:
            write(b, scope, across, set, out);
            break;
        case Box::Kind::Picture:
        case Box::Kind::Dial:
            show(b, scope, across, set, out);
            break;
        case Box::Kind::Bar:
            out.w = set ? across : std::min(limited(b, 120 * unit_), room);
            out.h = 10 * unit_;
            break;
        case Box::Kind::Space:
            out.w = set ? across : 0;
            break;
        }
        if (b.kind != Box::Kind::Picture && b.kind != Box::Kind::Dial) {
            if (b.height.kind == Length::Kind::Units) {
                out.h = std::max(b.height.value * unit_, held(b) || b.kind == Box::Kind::Text ? out.h : 0.0f);
            } else if (b.height.kind == Length::Kind::Percent) {
                out.h = std::max(b.height.value * 768.0f * unit_, held(b) || b.kind == Box::Kind::Text ? out.h : 0.0f);
            }
        }
        return out;
    }

    void place(Laid& l, float x, float y) const {
        l.x = x;
        l.y = y;
        for (Laid& in : l.in) { // Placed about their box's corner until now.
            place(in, x + in.x, y + in.y);
        }
    }

private:
    bool there(const Box& b, const Scope& scope) const {
        return !(b.wider > 0 && aspect_ <= b.wider) && !(b.narrower > 0 && aspect_ >= b.narrower) && scope.holds(b.condition);
    }
    static bool held(const Box& b) { return b.kind == Box::Kind::Column || b.kind == Box::Kind::Row || b.kind == Box::Kind::Grid; }
    static std::string kind_name(const Box& b) {
        static constexpr std::string_view kNames[] = {"Column", "Row", "Grid", "Text", "Picture", "Bar", "Dial", "Space"};
        return std::string(kNames[static_cast<std::size_t>(b.kind)]);
    }
    float limited(const Box& b, float w) const {
        if (b.max_width > 0) {
            w = std::min(w, b.max_width * unit_);
        }
        return std::max(w, b.min_width * unit_);
    }
    void complain(std::string text) {
        if (std::find(complaints_.begin(), complaints_.end(), text) == complaints_.end()) {
            complaints_.push_back(std::move(text));
        }
    }
    // One whose width is a part of what its box has, which has to be known first.
    static bool stretches(const Box& b) {
        return b.width.kind == Length::Kind::Fill || b.width.kind == Length::Kind::Percent ||
               (b.kind == Box::Kind::Bar && b.width.kind == Length::Kind::Auto);
    }

    void write(const Box& b, const Scope& scope, float across, bool set, Laid& out) {
        out.font = assets_.font(b.font, b.size * unit_);
        if (!out.font) {
            out.font = assets_.font("text", b.size * unit_);
        }
        if (!out.font) {
            return;
        }
        const auto& font = *out.font;
        const std::string text = scope.filled(b.text);
        std::string line;
        const auto end_line = [&] { out.lines.push_back(std::exchange(line, {})); };
        for (std::size_t at = 0; at <= text.size();) {
            const std::size_t stop = std::min(text.find('\n', at), text.size());
            for (const std::size_t from = at; at < stop || (at == stop && from == stop);) {
                const std::size_t end = std::min(text.find(' ', at), stop);
                std::string word = text.substr(at, end - at);
                if (!line.empty() && font.width(line + " " + word) > across + 0.5f) {
                    end_line();
                }
                // A word longer than a line is broken where it has to be.
                if (word.size() > 1 && font.width(word) > across + 0.5f) {
                    complain("\"" + word + "\" (line " + std::to_string(b.line) + ") is wider than its room and is broken in two");
                }
                while (word.size() > 1 && font.width(word) > across + 0.5f) {
                    std::size_t fits = word.size() - 1;
                    while (fits > 1 && font.width(std::string_view(word).substr(0, fits)) > across + 0.5f) {
                        --fits;
                    }
                    out.lines.push_back(word.substr(0, fits));
                    word.erase(0, fits);
                }
                line += (line.empty() ? "" : " ") + word;
                at = end + 1;
                if (end == stop) {
                    break;
                }
            }
            end_line();
            at = stop + 1;
        }
        if (b.lines > 0 && out.lines.size() > static_cast<std::size_t>(b.lines)) {
            out.lines.resize(static_cast<std::size_t>(b.lines));
            std::string& last = out.lines.back();
            while (!last.empty() && font.width(last + "...") > across + 0.5f) {
                last.pop_back();
            }
            last += "...";
        }
        float widest = 0;
        for (const std::string& l : out.lines) {
            widest = std::max(widest, font.width(l));
        }
        out.w = set ? across : std::min(std::max(std::ceil(widest), b.min_width * unit_), across);
        out.h = std::ceil(font.line) * static_cast<float>(out.lines.size());
    }

    void show(const Box& b, const Scope& scope, float across, bool set, Laid& out) {
        const auto* p = assets_.picture(mod_, scope.filled(b.picture));
        const float shape = p ? p->height / p->width : 1.0f;
        float h = b.height.kind == Length::Kind::Units     ? b.height.value * unit_
                  : b.height.kind == Length::Kind::Percent ? b.height.value * 768.0f * unit_
                                                           : 0.0f;
        float w = set ? across : h > 0 ? h / shape : p ? p->width * unit_ : 32 * unit_;
        // Narrower than asked for, it keeps its shape; with both sides given it has them.
        if (!set && w > across) {
            h *= across / w;
            w = across;
        }
        h = h > 0 ? h : w * shape;
        if (b.max_height > 0 && h > b.max_height * unit_) {
            w *= b.max_height * unit_ / h;
            h = b.max_height * unit_;
        }
        out.w = w;
        out.h = h;
    }

    struct Item {
        const Box* box;
        Scope scope;
        std::uint64_t path;
    };

    void hold(const Box& b, const Scope& scope, std::uint64_t path, float across, bool set, Laid& out) {
        const float left = b.padding[0] * unit_, top = b.padding[1] * unit_;
        const float sides = left + b.padding[2] * unit_, ends = top + b.padding[3] * unit_, gap = b.gap * unit_;
        std::vector<Item> items;
        const auto add = [&](const Scope& s, std::uint64_t at) {
            for (std::size_t i = 0; i < b.children.size(); ++i) {
                items.push_back({&b.children[i], s, (at * 1099511628211ull) ^ (i + 1)});
            }
        };
        if (b.items.empty()) {
            add(scope, path);
        } else if (const auto* list = scope.value(b.items)) {
            for (std::size_t i = 0; i < list->rows.size() && i < static_cast<std::size_t>(b.most); ++i) {
                Scope s = scope;
                s.row = &list->rows[i];
                add(s, path * 1099511628211ull + 7919 * (i + 1));
            }
        }
        const float inner = std::max(across - sides, 1.0f);
        const float least = std::max(b.min_width * unit_ - sides, 0.0f);
        std::vector<std::optional<Laid>> laid(items.size());
        float w = 0, h = 0;
        if (b.kind == Box::Kind::Column) {
            // What has a width of its own first; the rest is as wide as that.
            float widest = 0;
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (!stretches(*items[i].box)) {
                    laid[i] = measure(*items[i].box, items[i].scope, items[i].path, inner, false);
                    widest = std::max(widest, laid[i] ? laid[i]->w : 0.0f);
                }
            }
            w = set ? inner : std::min(std::max(widest > 0 ? widest : 120 * unit_, least), inner);
            for (std::size_t i = 0; i < items.size(); ++i) {
                const Box& box = *items[i].box;
                if (stretches(box)) {
                    laid[i] = measure(box, items[i].scope, items[i].path, w, box.width.kind != Length::Kind::Percent);
                }
                if (!laid[i]) {
                    continue;
                }
                h += h > 0 ? gap : 0;
                laid[i]->x = b.align < 0 ? 0 : (w - laid[i]->w) * (b.align == 0 ? 0.5f : 1.0f);
                laid[i]->y = h;
                h += laid[i]->h;
            }
        } else if (b.kind == Box::Kind::Row) {
            struct Line {
                std::vector<std::size_t> in;
                float w = 0;
                int fills = 0;
            };
            std::vector<Line> lines(1);
            for (std::size_t i = 0; i < items.size(); ++i) {
                const Box& box = *items[i].box;
                const bool fills = stretches(box) && box.width.kind != Length::Kind::Percent;
                Line* line = &lines.back();
                const float used = line->in.empty() ? 0 : line->w + gap;
                if (!fills) {
                    laid[i] = measure(box, items[i].scope, items[i].path, b.wrap ? inner : inner - used, false);
                } else if (there(box, items[i].scope)) {
                    // The least it takes: what it gets is known once its line is.
                    const float least_of_kind = box.kind == Box::Kind::Space ? 0.0f : box.kind == Box::Kind::Text ? 5 * box.size : 40.0f;
                    laid[i].emplace();
                    laid[i]->w = std::min(std::max(box.min_width, least_of_kind) * unit_, inner);
                }
                if (!laid[i]) {
                    continue;
                }
                if (b.wrap && !line->in.empty() && used + laid[i]->w > inner + 0.5f) {
                    lines.emplace_back();
                    line = &lines.back();
                    line->w = laid[i]->w;
                } else {
                    line->w = used + laid[i]->w;
                }
                line->in.push_back(i);
                line->fills += fills;
            }
            float widest = 0;
            for (const Line& line : lines) {
                widest = std::max(widest, line.w);
            }
            w = set ? inner : std::min(std::max(widest, least), inner);
            for (const Line& line : lines) {
                float x = 0, tall = 0;
                const float more = line.fills > 0 ? std::max(w - line.w, 0.0f) / static_cast<float>(line.fills) : 0.0f;
                for (const std::size_t i : line.in) {
                    const Box& box = *items[i].box;
                    if (stretches(box) && box.width.kind != Length::Kind::Percent) {
                        laid[i] = measure(box, items[i].scope, items[i].path, laid[i]->w + more, true);
                    }
                    laid[i]->x = x;
                    x += laid[i]->w + gap;
                    tall = std::max(tall, laid[i]->h);
                }
                if (line.in.empty()) {
                    continue;
                }
                h += h > 0 ? gap : 0;
                for (const std::size_t i : line.in) {
                    laid[i]->y = h + (b.align < 0 ? 0 : (tall - laid[i]->h) * (b.align == 0 ? 0.5f : 1.0f));
                }
                h += tall;
            }
        } else {
            const auto count = static_cast<float>(std::max<std::size_t>(items.size(), 1));
            float cell = std::min(b.cell * unit_, inner), columns = 0;
            if (b.columns > 0) {
                columns = static_cast<float>(b.columns);
                const float most = std::max((inner - (columns - 1) * gap) / columns, 1.0f);
                cell = most;
                if (!set) {
                    float widest = 0;
                    for (const Item& i : items) {
                        const auto l = stretches(*i.box) ? std::nullopt : measure(*i.box, i.scope, i.path, most, false);
                        widest = std::max(widest, l ? l->w : 0.0f);
                    }
                    cell = std::min(std::max(widest, 1.0f), most);
                }
            } else {
                columns = std::max(std::floor((inner + gap + 0.5f) / (cell + gap)), 1.0f);
                columns = set ? columns : std::min(columns, count);
                if (set) {
                    cell = (inner - (columns - 1) * gap) / columns;
                }
            }
            w = set ? inner : std::min(std::max(columns * cell + (columns - 1) * gap, least), inner);
            float at = 0, tall = 0;
            for (std::size_t i = 0; i < items.size(); ++i) {
                const Box& box = *items[i].box;
                laid[i] = measure(box, items[i].scope, items[i].path, cell,
                                  stretches(box) && box.width.kind != Length::Kind::Percent);
                if (!laid[i]) {
                    continue;
                }
                if (at == columns) {
                    h += tall + gap;
                    at = tall = 0;
                }
                laid[i]->x = at * (cell + gap) + (b.align < 0 ? 0 : (cell - laid[i]->w) * (b.align == 0 ? 0.5f : 1.0f));
                laid[i]->y = h;
                tall = std::max(tall, laid[i]->h);
                ++at;
            }
            h += tall;
        }
        for (auto& l : laid) {
            if (l) {
                l->x += left;
                l->y += top;
                out.in.push_back(std::move(*l));
            }
        }
        out.w = w + sides;
        out.h = h + ends;
    }

    InterfaceAssets& assets_;
    std::size_t mod_;
    float unit_, aspect_;
    std::vector<std::string>& complaints_;
};

struct Painter {
    InterfaceAssets& assets;
    std::size_t mod;
    float unit, alpha, dt;
    std::map<std::uint64_t, float>& eased;
    bool& moves;
    std::vector<InterfaceDraw>& out;

    void fill(const InterfaceRect& r, InterfaceColour c) {
        c.a *= alpha;
        if (r.w > 0 && r.h > 0 && c.a > 0) {
            out.push_back({.kind = InterfaceDraw::Kind::Fill, .at = r, .colour = c});
        }
    }
    void picture(const std::string& name, const InterfaceRect& r, InterfaceColour c, const InterfaceRect& part = {0, 0, 1, 1},
                 float turned = 0) {
        const auto* p = name.empty() ? nullptr : assets.picture(mod, name);
        c.a *= alpha;
        if (p && r.w > 0 && r.h > 0 && c.a > 0) {
            out.push_back({.kind = InterfaceDraw::Kind::Picture, .at = r, .colour = c, .part = part, .turned = turned, .mod = p->mod, .name = p->name});
        }
    }
    void border(const InterfaceRect& r, const std::optional<InterfaceColour>& c) {
        if (c) {
            const float t = std::max(std::round(unit), 1.0f);
            fill({r.x, r.y, r.w, t}, *c);
            fill({r.x, r.y + r.h - t, r.w, t}, *c);
            fill({r.x, r.y + t, t, r.h - 2 * t}, *c);
            fill({r.x + r.w - t, r.y + t, t, r.h - 2 * t}, *c);
        }
    }
    // A picture as a frame: its corners as they are, its sides and its middle stretched.
    void frame(const std::string& name, const InterfaceRect& r, float slice) {
        const auto* p = assets.picture(mod, name);
        if (!p || slice <= 0) {
            picture(name, r, {});
            return;
        }
        const float side = std::min({slice * unit, r.w / 2, r.h / 2});
        const float u = std::min(slice / p->width, 0.5f), v = std::min(slice / p->height, 0.5f);
        const float xs[4] = {r.x, r.x + side, r.x + r.w - side, r.x + r.w}, ys[4] = {r.y, r.y + side, r.y + r.h - side, r.y + r.h};
        const float us[4] = {0, u, 1 - u, 1}, vs[4] = {0, v, 1 - v, 1};
        for (int j = 0; j < 3; ++j) {
            for (int i = 0; i < 3; ++i) {
                picture(name, {xs[i], ys[j], xs[i + 1] - xs[i], ys[j + 1] - ys[j]}, {}, {us[i], vs[j], us[i + 1] - us[i], vs[j + 1] - vs[j]});
            }
        }
    }
    float part_of(const Laid& l) {
        const float value = l.scope.number(l.box->value, 0), of = l.scope.number(l.box->of, 1);
        const float goal = of > 0 ? std::clamp(value / of, 0.0f, 1.0f) : 0.0f;
        const auto [it, fresh] = eased.try_emplace(l.path, goal);
        if (!fresh) {
            it->second = l.box->smooth ? ease(it->second, goal, dt) : goal;
        }
        moves = moves || it->second != goal;
        return it->second;
    }

    void paint(const Laid& l) {
        const Box& b = *l.box;
        const float x0 = std::round(l.x), y0 = std::round(l.y);
        const InterfaceRect r{x0, y0, std::round(l.x + l.w) - x0, std::round(l.y + l.h) - y0};
        const InterfaceColour tint = b.colour.empty() ? InterfaceColour{} : l.scope.colour(b.colour).value_or(InterfaceColour{});
        if (!b.background.empty()) {
            if (const auto c = l.scope.colour(b.background)) {
                fill(r, *c);
            }
        }
        if (!b.frame.empty()) {
            frame(l.scope.filled(b.frame), r, b.slice);
        }
        switch (b.kind) {
        case Box::Kind::Text: {
            float y = r.y;
            for (const std::string& line : l.lines) {
                const float room = l.w - l.font->width(line);
                const float x = std::round(l.x + (b.align < 0 ? 0 : room * (b.align == 0 ? 0.5f : 1.0f)));
                InterfaceDraw d{.kind = InterfaceDraw::Kind::Text, .at = {x, std::round(y + l.font->ascent), 0, 0}, .name = l.font->file, .text = line, .scale = l.font->scale};
                if (b.shadow) {
                    const float off = std::max(std::round(unit), 1.0f);
                    InterfaceDraw s = d;
                    s.at.x += off;
                    s.at.y += off;
                    s.colour = {0, 0, 0, 0.8f * tint.a * alpha};
                    out.push_back(std::move(s));
                }
                d.colour = tint;
                d.colour.a *= alpha;
                out.push_back(std::move(d));
                y += std::ceil(l.font->line);
            }
            break;
        }
        case Box::Kind::Picture:
            picture(l.scope.filled(b.picture), r, tint);
            break;
        case Box::Kind::Bar: {
            const float part = part_of(l);
            picture(l.scope.filled(b.empty), r, {});
            InterfaceRect at = r, uv{0, 0, 1, 1};
            if (b.direction < 2) {
                at.w = std::round(r.w * part);
                uv.w = r.w > 0 ? at.w / r.w : 0;
                at.x = b.direction == 1 ? r.x + r.w - at.w : r.x;
                uv.x = b.direction == 1 ? 1 - uv.w : 0;
            } else {
                at.h = std::round(r.h * part);
                uv.h = r.h > 0 ? at.h / r.h : 0;
                at.y = b.direction == 2 ? r.y + r.h - at.h : r.y;
                uv.y = b.direction == 2 ? 1 - uv.h : 0;
            }
            if (b.picture.empty()) {
                fill(at, tint);
            } else {
                picture(l.scope.filled(b.picture), at, tint, uv);
            }
            break;
        }
        case Box::Kind::Dial:
            picture(l.scope.filled(b.picture), r, tint);
            picture(l.scope.filled(b.needle), r, tint, {0, 0, 1, 1}, b.turn_from + (b.turn_to - b.turn_from) * part_of(l));
            break;
        default:
            break;
        }
        if (!b.border.empty()) {
            border(r, l.scope.colour(b.border));
        }
        for (const Laid& in : l.in) {
            paint(in);
        }
    }
};

bool meet(const InterfaceRect& a, const InterfaceRect& b, float apart) {
    return a.w > 0 && a.h > 0 && b.w > 0 && b.h > 0 && a.x < b.x + b.w + apart && b.x < a.x + a.w + apart &&
           a.y < b.y + b.h + apart && b.y < a.y + a.h + apart;
}

} // namespace

ModInterface::Frame ModInterface::lay_out(InterfaceAssets& assets, float width, float height, std::vector<State>& states,
                                          float dt, std::span<const InterfaceRect> taken, bool& moves) const {
    Frame out;
    const float unit = height / 768.0f;
    // The health and blood bars, with what hangs on them: down both sides
    // from under the corners, always.
    constexpr float kSide = 88, kSideTop = 146, kApart = 6;
    constexpr float kEmblem = 118, kEmblemTop = 520; // Wider at their foot.
    const auto side_from = [&](float bottom) { return (bottom > kEmblemTop * unit ? kEmblem : kSide) * unit; };
    struct Sized {
        std::size_t element = 0;
        Laid laid;
        float x = 0, y = 0;
        bool placed = false;
    };
    std::vector<Sized> sized;
    for (std::size_t i = 0; i < elements_.size(); ++i) {
        const Element& e = elements_[i];
        if (states[i].alpha <= 0) {
            continue;
        }
        const auto own = settings_.find(e.mod_id);
        const Scope scope{&states[i].values, nullptr, own == settings_.end() ? nullptr : &own->second};
        const float scale = e.scale.empty() ? 1.0f : std::clamp(scope.number(e.scale, 1), 0.25f, 4.0f);
        std::vector<std::string> complaints;
        Layout layout(assets, e.mod, unit * scale, width / height, complaints);
        const float room = std::max(width - 2 * (kEmblem + e.margin) * unit, 0.25f * width);
        // A part of the width is one of the whole screen's.
        const bool part = e.box.width.kind == Length::Kind::Percent;
        const float across = part ? std::clamp(e.box.width.value * width, std::min(e.box.min_width * unit * scale, room), room) : room;
        if (auto laid = layout.measure(e.box, scope, i + 1, across, part || e.box.width.kind == Length::Kind::Fill)) {
            if (laid->h > height - 2 * e.margin * unit) {
                complaints.push_back("it is taller than the screen");
            }
            sized.push_back({i, std::move(*laid)});
        }
        for (std::string& c : complaints) {
            out.complaints.push_back({i, std::move(c)});
        }
    }
    std::stable_sort(sized.begin(), sized.end(),
                     [&](const Sized& a, const Sized& b) { return elements_[a.element].order < elements_[b.element].order; });

    std::vector<InterfaceRect> there; // The elements placed.
    // Past whatever is in the way, `way` 1 down or -1 up; where it was, if the screen ends first.
    const auto clear = [&](InterfaceRect r, float way, std::span<const InterfaceRect> of_game) {
        const float from = r.y;
        for (int tries = 0; tries < 64; ++tries) {
            const InterfaceRect* met = nullptr;
            for (const auto list : {std::span<const InterfaceRect>(there), of_game}) {
                for (const InterfaceRect& o : list) {
                    met = !met && meet(r, o, kApart * unit * 0.5f) ? &o : met;
                }
            }
            if (!met) {
                return std::pair(r.y, true);
            }
            r.y = way > 0 ? met->y + met->h + kApart * unit : met->y - r.h - kApart * unit;
            if (r.y < 0 || r.y + r.h > height) {
                break;
            }
        }
        return std::pair(from, false);
    };
    const auto put = [&](Sized& s, float x, float y, float way) {
        x = std::clamp(x, 0.0f, std::max(width - s.laid.w, 0.0f));
        const InterfaceRect r{x, y, s.laid.w, s.laid.h};
        const auto [free, good] = clear(r, way, {});
        const float now = clear({x, free, r.w, r.h}, way, taken).first;
        if (!good) {
            out.complaints.push_back({s.element, "there is no room for it beside the other elements"});
        }
        // It gives way to the game's HUD gently.
        State& state = states[s.element];
        const float shift = now - free;
        const float eased = state.shift ? ease(*state.shift / unit, shift / unit, dt) : shift / unit;
        moves = moves || eased != shift / unit;
        state.shift = eased * unit;
        s.x = x;
        s.y = free;
        s.placed = true;
        there.push_back({x, free, r.w, r.h});
        out.placed.push_back({s.element, {x, free + *state.shift, r.w, r.h}});
    };
    // One and those beside it, before the next of its place.
    const auto with_neighbours = [&](auto&& self, Sized& s) -> void {
        for (Sized& o : sized) {
            const Element& e = elements_[o.element];
            const Element& to = elements_[s.element];
            if (o.placed || e.beside == Beside::None || e.mod != to.mod || e.neighbour != to.id) {
                continue;
            }
            const float gap = kApart * unit, w = o.laid.w, h = o.laid.h;
            const bool right = to.place == Place::TopRight || to.place == Place::Right || to.place == Place::BottomRight;
            const bool left = to.place == Place::TopLeft || to.place == Place::Left || to.place == Place::BottomLeft;
            const float line_up = left ? s.x : right ? s.x + s.laid.w - w : s.x + (s.laid.w - w) / 2;
            Beside beside = e.beside;
            const float after = s.x + s.laid.w + gap, before = s.x - gap - w;
            // On the other side where the screen ends, below if on neither.
            if (beside == Beside::Right && after + w > width) {
                beside = before >= 0 ? Beside::Left : Beside::Below;
            } else if (beside == Beside::Left && before < 0) {
                beside = after + w <= width ? Beside::Right : Beside::Below;
            }
            if (beside == Beside::Right || beside == Beside::Left) {
                put(o, beside == Beside::Right ? after : before, s.y, 1);
            } else if (beside == Beside::Below) {
                put(o, line_up, s.y + s.laid.h + gap, 1);
            } else {
                put(o, line_up, s.y - gap - h, -1);
            }
            self(self, o);
        }
    };
    for (int p = 0; p <= static_cast<int>(Place::Middle); ++p) {
        const auto place = static_cast<Place>(p);
        std::vector<Sized*> stack;
        float tall = 0;
        for (Sized& s : sized) {
            const Element& e = elements_[s.element];
            const bool waits = e.beside != Beside::None && std::any_of(sized.begin(), sized.end(), [&](const Sized& o) {
                                   return elements_[o.element].mod == e.mod && elements_[o.element].id == e.neighbour;
                               });
            if (e.place == place && !waits) {
                tall += (stack.empty() ? 0 : kApart * unit) + s.laid.h;
                stack.push_back(&s);
            }
        }
        const bool left = place == Place::TopLeft || place == Place::Left || place == Place::BottomLeft;
        const bool right = place == Place::TopRight || place == Place::Right || place == Place::BottomRight;
        const bool top = place == Place::TopLeft || place == Place::Top || place == Place::TopRight;
        const bool bottom = place == Place::BottomLeft || place == Place::Bottom || place == Place::BottomRight;
        // In an upper corner it may be over the bars, if all of it is.
        const auto high = [&](const Sized* s) { return elements_[s->element].margin * unit + tall <= kSideTop * unit; };
        const bool over = top && std::all_of(stack.begin(), stack.end(), high);
        float along = 0;
        for (Sized* s : stack) {
            const float margin = elements_[s->element].margin * unit, w = s->laid.w, h = s->laid.h;
            const float in = margin + (over ? 0 : bottom ? kEmblem * unit : kSide * unit);
            const float x = left ? in : right ? width - in - w : (width - w) / 2;
            const float y = top      ? std::max(margin, along)
                            : bottom ? std::min(height - margin - h, along > 0 ? along - h : height)
                                     : along > 0 ? along : std::max((height - tall) / 2, 0.0f);
            put(*s, x, y, bottom ? -1.0f : 1.0f);
            along = bottom ? s->y - kApart * unit : s->y + h + kApart * unit;
            with_neighbours(with_neighbours, *s);
        }
    }
    // Clear of the bars at the sides, whatever pushed it there.
    for (Placed& p : out.placed) {
        const float bottom = p.at.y + p.at.h, side = side_from(bottom);
        if (bottom > kSideTop * unit && p.at.x < side) {
            p.at.x = std::min(side + kApart * unit, std::max(width - p.at.w, 0.0f));
        } else if (bottom > kSideTop * unit && p.at.x + p.at.w > width - side) {
            p.at.x = std::max(width - side - kApart * unit - p.at.w, 0.0f);
        }
    }
    for (const Placed& p : out.placed) {
        const auto s = std::find_if(sized.begin(), sized.end(), [&](const Sized& o) { return o.element == p.element; });
        const Element& e = elements_[p.element];
        const Scope& scope = s->laid.scope;
        const float scale = e.scale.empty() ? 1.0f : std::clamp(scope.number(e.scale, 1), 0.25f, 4.0f);
        std::vector<std::string> none;
        Layout(assets, e.mod, unit * scale, width / height, none).place(s->laid, p.at.x, p.at.y);
        Painter{assets, e.mod, unit * scale, states[p.element].alpha, dt, states[p.element].eased, moves, out.draws}.paint(s->laid);
    }
    return out;
}

const ModInterface::Frame& ModInterface::frame(InterfaceAssets& assets, float width, float height, double now,
                                               std::span<const InterfaceRect> taken) {
    const float dt = clock_ < 0 ? 0.0f : static_cast<float>(std::clamp(now - clock_, 0.0, 0.25));
    clock_ = now;
    if (width != width_ || height != height_) {
        for (State& s : states_) {
            s.shift.reset(); // On a new screen it is where it belongs at once.
        }
        width_ = width;
        height_ = height;
        changed_ = true;
    }
    if (!std::equal(taken.begin(), taken.end(), last_taken_.begin(), last_taken_.end(), [](const auto& a, const auto& b) {
            return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
        })) {
        last_taken_.assign(taken.begin(), taken.end());
        changed_ = true;
    }
    bool any = false;
    for (std::size_t i = 0; i < elements_.size(); ++i) {
        State& s = states_[i];
        if (s.on && !s.since) {
            s.since = now;
        }
        if (s.on && elements_[i].stays > 0 && now - *s.since > elements_[i].stays) {
            s.on = false;
        }
        const float alpha = toward(s.alpha, s.on ? 1.0f : 0.0f, elements_[i].fade, dt);
        changed_ = changed_ || alpha != s.alpha;
        s.alpha = alpha;
        if (s.alpha <= 0) {
            s.eased.clear();
            s.shift.reset();
        }
        any = any || s.alpha > 0;
    }
    if (changed_) {
        changed_ = false;
        last_ = any && width >= 1 && height >= 1 ? lay_out(assets, width, height, states_, dt, taken, changed_) : Frame{};
    }
    return last_;
}

ModInterface::Frame ModInterface::try_out(InterfaceAssets& assets, float width, float height,
                                          std::span<const std::size_t> elements) const {
    std::vector<State> states(elements_.size());
    for (const std::size_t i : elements) {
        states[i].alpha = 1;
        states[i].values = elements_[i].values;
    }
    bool moves = false;
    return lay_out(assets, width, height, states, 0, {}, moves);
}

} // namespace openbl::game
