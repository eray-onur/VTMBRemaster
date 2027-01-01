#include "openbl/game/travel_maps.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <utility>

namespace openbl::game {

namespace {

using Map = TravelMaps::Map;
using Place = TravelMaps::Place;
using Picture = TravelMaps::Picture;
using When = TravelMaps::When;

constexpr float kWide = 1024, kHigh = 768; // The screen's units.

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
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

// "maps/NY_Harlem_1.bsp": "ny_harlem_1".
std::string level_name(std::string_view text) {
    std::string s = lower(text);
    std::replace(s.begin(), s.end(), '\\', '/');
    if (s.starts_with("maps/")) {
        s.erase(0, 5);
    }
    if (s.ends_with(".bsp")) {
        s.resize(s.size() - 4);
    }
    return s;
}

// What one mod's file says, each key put into a map or a place. False: there
// is no such key.
struct Reader {
    std::vector<vfs::ModFileProblem>* problems = nullptr;
    std::size_t mod = 0;
    std::string mod_id;

    void wrong(std::size_t line, std::string message) const {
        if (problems) {
            problems->push_back({mod, std::string(kModTravel), line, std::move(message)});
        }
    }
    bool good_id(const formats::KvNode& n) const {
        const bool good = !n.key.empty() && std::all_of(n.key.begin(), n.key.end(), [](char c) {
            return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-';
        });
        if (!good) {
            wrong(n.line, "\"" + n.key + "\" is no name for one: letters, digits, _ and -");
        }
        return good;
    }
    // "new_york": this mod's; "main" and "other.mod/new_york" as they are.
    std::string map_id(std::string_view text) const {
        const std::string s = lower(text);
        return s == "main" || s.find('/') != s.npos ? s : mod_id + "/" + s;
    }
    Picture picture(const formats::KvNode& n) const {
        std::string name = lower(n.value);
        std::replace(name.begin(), name.end(), '\\', '/');
        if (name.empty()) {
            return {};
        }
        if (name.ends_with(".png")) {
            return {mod, name};
        }
        if (name.starts_with("materials/")) {
            name.erase(0, 10);
        }
        return {std::nullopt, name};
    }
    std::optional<InterfaceRect> rect(const formats::KvNode& n) const {
        const auto w = words(n.value);
        float v[4] = {};
        bool good = w.size() == 2 || w.size() == 4;
        for (std::size_t i = 0; good && i < w.size(); ++i) {
            char* end = nullptr;
            v[i] = std::strtof(w[i].c_str(), &end);
            good = *end == '\0' && std::isfinite(v[i]) && std::fabs(v[i]) <= 4096 && (i < 2 || v[i] >= 1);
        }
        if (!good) {
            wrong(n.line, "\"" + n.key + "\" is \"" + n.value + "\", not \"across down width height\" on the map's 1024 by 768 (\"across down\" for a name)");
            return std::nullopt;
        }
        return InterfaceRect{v[0], v[1], v[2], v[3]};
    }
    // `added`: a mod's change to another's: its `closed` goes with those there are.
    bool when(When& w, const formats::KvNode& n, const std::string& k, bool added) const {
        if (k == "open") {
            w.open = words(n.value);
        } else if (k == "closed") {
            const auto more = words(n.value);
            if (!added) {
                w.closed.clear();
            }
            w.closed.insert(w.closed.end(), more.begin(), more.end());
        } else {
            return false;
        }
        return true;
    }
    bool key(Map& m, const formats::KvNode& n, const std::string& k, bool added) const {
        if (k == "name") {
            m.name = n.value;
        } else if (k == "background") {
            m.background = picture(n);
        } else if (k == "sewer_background") {
            m.sewer_background = picture(n);
        } else if (k == "levels") {
            for (const std::string& l : words(n.value)) {
                m.levels.push_back(level_name(l));
            }
        } else {
            return when(m.when, n, k, added);
        }
        return true;
    }
    bool key(Place& p, const formats::KvNode& n, const std::string& k, bool added) const {
        if (k == "name") {
            p.name = n.value;
        } else if (k == "on") {
            p.map = map_id(n.value);
        } else if (k == "level") {
            p.level = level_name(n.value);
            p.own_way = true;
        } else if (k == "arrive") {
            p.arrive = n.value;
            p.own_way = true;
        } else if (k == "by") {
            p.cab = p.sewers = false;
            for (const std::string& way : words(lower(n.value))) {
                (way == "sewers" ? p.sewers : p.cab) = true;
                if (way != "cab" && way != "sewers") {
                    wrong(n.line, "\"by\" is \"" + n.value + "\": cab, sewers or both, \"cab sewers\"");
                }
            }
        } else if (k == "hide") {
            p.hidden = std::atoi(n.value.c_str()) != 0;
        } else if (k == "place") {
            if (const auto r = rect(n)) {
                p.at = *r;
                p.sewer_at.reset();
            }
        } else if (k == "sewer_place") {
            if (const auto r = rect(n)) {
                p.sewer_at = *r;
            }
        } else if (k == "picture") {
            // Another picture: what went with the last is of no use.
            p.picture = picture(n);
            p.lit = p.sewer_picture = p.sewer_lit = {};
            p.part_w = p.part_h = p.sewer_part_w = p.picture.mod ? 1.0f : 0.0f;
        } else if (k == "lit") {
            p.lit = picture(n);
        } else if (k == "sewer_picture") {
            p.sewer_picture = picture(n);
            p.sewer_lit = {};
            p.sewer_part_w = 0;
        } else if (k == "sewer_lit") {
            p.sewer_lit = picture(n);
        } else {
            return when(p.when, n, k, added);
        }
        return true;
    }
};

// The keys that others reset, so that their order in the file says nothing:
// `place` before `sewer_place`, `picture` before the rest.
int rank(const std::string& key) {
    return key == "place" || key == "picture" ? 0 : key == "sewer_picture" ? 1 : 2;
}

InterfaceDraw picture_draw(const Picture& p, const InterfaceRect& at, const InterfaceRect& part, float light = 1) {
    InterfaceDraw d;
    d.kind = InterfaceDraw::Kind::Picture;
    d.at = at;
    d.part = part;
    d.colour = {light, light, light, 1};
    d.mod = p.mod;
    d.name = p.name;
    return d;
}

InterfaceDraw fill(const InterfaceRect& at, const InterfaceColour& colour) {
    InterfaceDraw d;
    d.at = at;
    d.colour = colour;
    return d;
}

InterfaceDraw text_draw(const InterfaceAssets::Font& font, std::string_view text, float x, float y, const InterfaceColour& colour) {
    InterfaceDraw d;
    d.kind = InterfaceDraw::Kind::Text;
    d.at = {x, y, 0, 0};
    d.colour = colour;
    d.name = font.file;
    d.text = text;
    d.scale = font.scale;
    return d;
}

bool in(const InterfaceRect& r, const std::pair<float, float>& p) {
    return p.first >= r.x && p.first <= r.x + r.w && p.second >= r.y && p.second <= r.y + r.h;
}

// A name written on the map.
constexpr float kName = 20, kNamePadX = 10, kNamePadY = 4;
constexpr InterfaceColour kPaper{0.05f, 0.04f, 0.04f, 0.78f}, kInk{0.85f, 0.82f, 0.74f, 1}, kLitInk{1, 0.86f, 0.5f, 1},
    kLitEdge{0.72f, 0.12f, 0.1f, 1};
// A picture that has no lit one.
constexpr float kUnlit = 0.72f;

} // namespace

void TravelMaps::add_game() {
    Map main;
    main.id = "main";
    main.name = "Los Angeles";
    main.background.name = "interface/WorldMap/MapBack";
    maps_.push_back(std::move(main));
    const auto cab = travel_destinations(false), sewers = travel_destinations(true);
    for (std::size_t i = 0; i < cab.size(); ++i) {
        const TravelDestination &d = cab[i], &s = sewers[i];
        Place p;
        p.id = "game/" + std::string(d.id);
        p.level = d.map;
        p.when.open = {std::string(d.open_flag)};
        p.sewers = true;
        const auto named = [](std::string_view folder, std::string_view name, const char* end) {
            return Picture{std::nullopt, "interface/" + std::string(folder) + "/" + std::string(name) + end};
        };
        p.picture = named("WorldMap", d.world_picture, "");
        p.lit = named("WorldMap", d.world_picture, "HL");
        p.sewer_picture = named("SewerMap", d.sewer_picture, "");
        p.sewer_lit = named("SewerMap", d.sewer_picture, "HL");
        const auto at = [](const TravelDestination& t) {
            return InterfaceRect{static_cast<float>(t.x), static_cast<float>(t.y), static_cast<float>(t.w), static_cast<float>(t.h)};
        };
        p.at = at(d);
        p.sewer_at = at(s);
        p.part_w = static_cast<float>(d.w) / static_cast<float>(d.texture_w);
        p.part_h = static_cast<float>(d.h) / static_cast<float>(d.texture_h);
        p.sewer_part_w = static_cast<float>(s.w) / static_cast<float>(s.texture_w); // (As high as the cab's.)
        places_.push_back(std::move(p));
    }
}

TravelMaps::TravelMaps() { add_game(); }

TravelMaps::TravelMaps(const vfs::GameFileSystem& files, std::vector<vfs::ModFileProblem>* problems) {
    add_game();
    // The maps and places each mod adds; its changes to others' after all are
    // there, so that the order of the mods does not matter to them.
    struct Change {
        Reader reader;
        formats::KvNode block;
        bool map = false;
    };
    std::vector<Change> changes;
    std::vector<std::pair<std::string, Reader>> replacing; // Maps in the first one's place.
    std::vector<std::pair<std::size_t, std::string>> set;  // For the clashes: who set which key.
    const auto read = [&](const Reader& r, auto& into, const formats::KvNode& block, bool added) {
        std::vector<const formats::KvNode*> keys;
        for (const formats::KvNode& n : block.children) {
            keys.push_back(&n);
        }
        std::stable_sort(keys.begin(), keys.end(), [](const auto* a, const auto* b) { return rank(lower(a->key)) < rank(lower(b->key)); });
        for (const formats::KvNode* n : keys) {
            const std::string k = lower(n->key);
            if (std::is_same_v<std::decay_t<decltype(into)>, Map> && k == "replaces" && !added) {
                if (lower(n->value) != "main") {
                    r.wrong(n->line, "\"replaces\" is \"" + n->value + "\": only \"main\", the first map, can be replaced");
                } else {
                    replacing.emplace_back(into.id, r);
                }
                continue;
            }
            if (n->is_block || !r.key(into, *n, k, added)) {
                r.wrong(n->line, "there is no key \"" + n->key + "\" for a " +
                                     (std::is_same_v<std::decay_t<decltype(into)>, Map> ? "map" : "place"));
                continue;
            }
            if (added && k != "closed" && k != "levels") {
                const std::string what = into.id + ", " + k;
                for (const auto& [who, other] : set) {
                    if (who != r.mod && other == what) {
                        clashes_.push_back({what, r.mod, who});
                    }
                }
                set.emplace_back(r.mod, what);
            }
        }
    };
    for (std::size_t mod = 0; mod < files.mods().size(); ++mod) {
        const auto data = files.read_own(mod, kModTravel);
        if (!data) {
            continue;
        }
        changed_ = true;
        const Reader r{problems, mod, files.mods()[mod].id};
        const auto doc =
            formats::parse_keyvalues(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()));
        for (const auto& d : doc.diagnostics) {
            r.wrong(d.line, d.message);
        }
        const auto root = std::find_if(doc.roots.begin(), doc.roots.end(), [](const formats::KvNode& n) {
            return n.is_block && formats::iequals(n.key, "Travel");
        });
        if (root == doc.roots.end()) {
            r.wrong(0, "no \"Travel\" block");
            continue;
        }
        for (const formats::KvNode& part : root->children) {
            const bool maps = lower(part.key) == "maps";
            if (!part.is_block || (!maps && lower(part.key) != "places")) {
                r.wrong(part.line, "\"" + part.key + "\" is none of its blocks: Maps and Places");
                continue;
            }
            for (const formats::KvNode& n : part.children) {
                const std::string id = lower(n.key);
                if (!n.is_block) {
                    r.wrong(n.line, "\"" + n.key + "\" needs a block");
                } else if (id.find('/') != id.npos || (maps && id == "main")) {
                    changes.push_back({r, n, maps});
                } else if (r.good_id(n)) {
                    const std::string full = r.mod_id + "/" + id;
                    const auto there = [&](const auto& all) {
                        return std::any_of(all.begin(), all.end(), [&](const auto& o) { return o.id == full; });
                    };
                    if (maps ? there(maps_) : there(places_)) {
                        r.wrong(n.line, "there are two " + std::string(maps ? "maps" : "places") + " \"" + n.key + "\"");
                    } else if (maps) {
                        Map m;
                        m.id = full;
                        m.mod = mod;
                        m.line = n.line;
                        read(r, m, n, false);
                        if (m.name.empty()) {
                            r.wrong(n.line, n.key + ": it needs a \"name\"");
                            m.name = n.key;
                        }
                        maps_.push_back(std::move(m));
                    } else {
                        Place p;
                        p.id = full;
                        p.mod = mod;
                        p.line = n.line;
                        read(r, p, n, false);
                        const bool placed = std::any_of(n.children.begin(), n.children.end(),
                                                        [](const auto& k) { return formats::iequals(k.key, "place"); });
                        if (p.level.empty() || !placed) {
                            r.wrong(n.line, n.key + ": it needs a \"" + (placed ? "level" : "place") + "\"");
                            continue;
                        }
                        if (p.name.empty() && p.picture.name.empty()) {
                            r.wrong(n.line, n.key + ": it needs a \"name\" or a \"picture\"");
                            p.name = n.key;
                        }
                        if (!p.picture.name.empty() && p.at.w <= 0) {
                            r.wrong(n.line, n.key + ": with a picture, \"place\" needs its width and height too");
                            p.picture = p.lit = {};
                            p.name = p.name.empty() ? n.key : p.name;
                        }
                        places_.push_back(std::move(p));
                    }
                }
            }
        }
    }
    const auto played = [&](const std::string& id) { // Whose it is: a mod that is played, or the game.
        const std::string whose = id.substr(0, id.find('/'));
        return whose == "game" || whose == "main" ||
               std::any_of(files.mods().begin(), files.mods().end(), [&](const auto& m) { return m.id == whose; });
    };
    for (const Change& c : changes) {
        const std::string id = lower(c.block.key);
        const auto change = [&](auto& all) {
            const auto it = std::find_if(all.begin(), all.end(), [&](const auto& o) { return o.id == id; });
            if (it != all.end()) {
                read(c.reader, *it, c.block, true);
            } else if (played(id)) { // (Else it is for a mod that is not here.)
                std::string game;
                if (id.starts_with("game/")) {
                    for (const auto& d : travel_destinations(false)) {
                        game += (game.empty() ? " among the game's: " : ", ") + std::string(d.id);
                    }
                }
                c.reader.wrong(c.block.line, "there is no " + std::string(c.map ? "map" : "place") + " \"" + c.block.key + "\"" + game);
            }
        };
        c.map ? change(maps_) : change(places_);
    }
    // The first map: the last mod's that wants that.
    for (std::size_t i = 0; i + 1 < replacing.size(); ++i) {
        clashes_.push_back({"the first map", replacing.back().second.mod, replacing[i].second.mod});
    }
    if (!replacing.empty()) {
        const auto first = std::find_if(maps_.begin(), maps_.end(), [&](const Map& m) { return m.id == replacing.back().first; });
        std::iter_swap(maps_.begin(), first);
        maps_.erase(first); // (Now Los Angeles.)
    }
    std::erase_if(places_, [&](const Place& p) {
        if (std::any_of(maps_.begin(), maps_.end(), [&](const Map& m) { return m.id == p.map; })) {
            return false;
        }
        if (p.map != "main" && p.mod && played(p.map)) {
            Reader{problems, *p.mod, {}}.wrong(p.line, p.id.substr(p.id.find('/') + 1) + ": there is no map \"" + p.map + "\"");
        }
        return true;
    });
}

void TravelScreen::open(bool sewer, const std::function<bool(std::string_view)>& set, std::string level) {
    const auto holds = [&](const When& w) {
        return std::all_of(w.open.begin(), w.open.end(), set) && std::none_of(w.closed.begin(), w.closed.end(), set);
    };
    open_ = true;
    sewer_ = sewer;
    level_ = lower(level);
    shown_maps_.clear();
    offered_.assign(maps_.places().size(), false);
    std::optional<std::size_t> has_it;
    spots_.clear();
    back_.reset();
    on_.reset();
    for (std::size_t m = 0; m < maps_.maps().size(); ++m) {
        const Map& map = maps_.maps()[m];
        bool any = m == 0, here = std::find(map.levels.begin(), map.levels.end(), level_) != map.levels.end();
        for (std::size_t i = 0; i < offered_.size(); ++i) {
            const Place& p = maps_.places()[i];
            if (p.map == map.id) {
                offered_[i] = !p.hidden && (sewer ? p.sewers : p.cab) && holds(p.when);
                any = any || offered_[i];
                here = here || p.level == level_;
            }
        }
        if (any && holds(map.when)) {
            if (here && !has_it) {
                has_it = shown_maps_.size();
            }
            shown_maps_.push_back(m);
        }
    }
    if (shown_maps_.empty()) {
        shown_maps_.push_back(0);
    }
    page_ = has_it.value_or(0);
}

void TravelScreen::turn(int by) {
    const int n = static_cast<int>(shown_maps_.size());
    if (!open_ || n < 2 || by % n == 0) { // (Asked each frame: mostly by nothing.)
        return;
    }
    page_ = static_cast<std::size_t>(((static_cast<int>(page_) + by) % n + n) % n);
    spots_.clear(); // (Until it is laid out.)
}

std::vector<const TravelMaps::Place*> TravelScreen::offered() const {
    std::vector<const Place*> out;
    for (std::size_t i = 0; open_ && i < offered_.size(); ++i) {
        if (offered_[i] && maps_.places()[i].map == map().id) {
            out.push_back(&maps_.places()[i]);
        }
    }
    return out;
}

InterfaceRect TravelScreen::place_of(const Place& place, bool sewer, InterfaceAssets& assets) {
    InterfaceRect r = sewer && place.sewer_at ? *place.sewer_at : place.at;
    if (r.w <= 0) { // A name alone.
        const InterfaceAssets::Font* font = assets.font("text", kName);
        r.w = (font ? font->width(place.name) : kName) + 2 * kNamePadX;
        r.h = (font ? font->line : kName) + 2 * kNamePadY;
    }
    return r;
}

void TravelScreen::lay_out(InterfaceAssets& assets, float width, float height) {
    const float k = height / kHigh, x0 = std::floor((width - kWide * k) / 2);
    spots_.clear();
    for (std::size_t i = 0; i < offered_.size(); ++i) {
        const Place& p = maps_.places()[i];
        if (offered_[i] && p.map == map().id) {
            const InterfaceRect r = place_of(p, sewer_, assets);
            spots_.push_back({{x0 + r.x * k, r.y * k, r.w * k, r.h * k}, i});
        }
    }
}

std::optional<std::size_t> TravelScreen::under_pointer() const {
    if ((back_ && in(*back_, pointer_)) || (on_ && in(*on_, pointer_))) {
        return std::nullopt;
    }
    // The last drawn first (they overlap: Downtown and the Nines' intro share a place).
    for (std::size_t i = spots_.size(); i-- > 0;) {
        if (in(spots_[i].at, pointer_) && maps_.places()[spots_[i].place].level != level_) {
            return i;
        }
    }
    return std::nullopt;
}

std::optional<TravelTransition> TravelScreen::click() {
    if (!open_) {
        return std::nullopt;
    }
    if (back_ && in(*back_, pointer_)) {
        turn(-1);
        return std::nullopt;
    }
    if (on_ && in(*on_, pointer_)) {
        turn(1);
        return std::nullopt;
    }
    const auto spot = under_pointer();
    if (!spot) {
        return std::nullopt;
    }
    const Place& p = maps_.places()[spots_[*spot].place];
    TravelTransition t{sewer_ ? "sewer_map_landmark" : "taxi_landmark", sewer_ ? "sewer_map_trigger" : "taxi_trigger", p.level};
    if (!p.arrive.empty()) {
        t.landmark = p.arrive;
    }
    t.at_landmark = p.own_way;
    t.any_way = maps_.changed();
    return t;
}

std::vector<InterfaceDraw> TravelScreen::frame(InterfaceAssets& assets, float width, float height) {
    std::vector<InterfaceDraw> out;
    if (!open_) {
        return out;
    }
    lay_out(assets, width, height);
    const float k = height / kHigh;
    out.push_back(fill({0, 0, width, height}, {0, 0, 0, 1}));
    // A material is the top 1024x768 of its 1024x1024 texture, as MapBack; a
    // PNG is as high as the screen, and may be wider than 4:3.
    const Map& m = map();
    const Picture& back = sewer_ && !m.sewer_background.name.empty() ? m.sewer_background : m.background;
    float wide = kWide * k;
    if (const auto* p = back.mod ? assets.picture(*back.mod, back.name) : nullptr) {
        wide = height * p->width / p->height;
    }
    if (!back.name.empty()) {
        out.push_back(picture_draw(back, {std::floor((width - wide) / 2), 0, wide, height}, {0, 0, 1, back.mod ? 1.0f : 0.75f}));
    }

    // The maps there are, by name.
    back_.reset();
    on_.reset();
    std::vector<InterfaceDraw> head;
    if (shown_maps_.size() > 1) {
        const float tall = 30 * k, arrow = 44 * k, top = 10 * k, pad = 8 * k;
        if (const InterfaceAssets::Font* font = assets.font("title", tall)) {
            float longest = 0; // So that the arrows stay where they are.
            for (const std::size_t i : shown_maps_) {
                longest = std::max(longest, font->width(maps_.maps()[i].name));
            }
            const float high = font->line + pad, across = std::min(longest + 2 * (arrow + pad), width);
            const InterfaceRect bar{(width - across) / 2, top, across, high};
            back_ = InterfaceRect{bar.x, top, arrow, high};
            on_ = InterfaceRect{bar.x + across - arrow, top, arrow, high};
            const float line = top + pad / 2 + font->ascent;
            const auto middle = [&](std::string_view text, const InterfaceRect& at, const InterfaceColour& colour) {
                head.push_back(text_draw(*font, text, at.x + (at.w - font->width(text)) / 2, line, colour));
            };
            head.push_back(fill(bar, kPaper));
            middle(m.name, bar, kInk);
            middle("<", *back_, in(*back_, pointer_) ? kLitInk : kInk);
            middle(">", *on_, in(*on_, pointer_) ? kLitInk : kInk);
        }
    }

    const auto lit = under_pointer();
    for (std::size_t i = 0; i < spots_.size(); ++i) {
        const Place& p = maps_.places()[spots_[i].place];
        const InterfaceRect& at = spots_[i].at;
        const bool own_sewers = sewer_ && !p.sewer_picture.name.empty();
        const Picture& plain = own_sewers ? p.sewer_picture : p.picture;
        const Picture& bright = own_sewers ? p.sewer_lit : p.lit;
        const bool on = lit == i, has_lit = !bright.name.empty();
        const Picture& shown = on && has_lit ? bright : plain;
        InterfaceRect part{0, 0, sewer_ ? p.sewer_part_w : p.part_w, p.part_h};
        bool there = !shown.name.empty();
        if (shown.mod) {
            part = {0, 0, 1, 1};
            there = assets.picture(*shown.mod, shown.name) != nullptr;
        } else if (there && part.w <= 0) {
            const auto* texture = assets.picture(0, shown.name);
            there = texture != nullptr;
            if (texture) { // As the game's: a pixel to a unit, from the top left.
                part = {0, 0, std::min(1.0f, at.w / k / texture->width), std::min(1.0f, at.h / k / texture->height)};
            }
        }
        if (there) {
            out.push_back(picture_draw(shown, at, part, on || has_lit ? 1.0f : kUnlit));
        } else if (!p.name.empty()) {
            if (on) {
                const float edge = std::max(1.0f, std::round(2 * k));
                out.push_back(fill({at.x - edge, at.y - edge, at.w + 2 * edge, at.h + 2 * edge}, kLitEdge));
            }
            out.push_back(fill(at, {kPaper.r, kPaper.g, kPaper.b, on ? 1 : kPaper.a}));
            if (const InterfaceAssets::Font* font = assets.font("text", kName * k)) {
                out.push_back(text_draw(*font, p.name, at.x + (at.w - font->width(p.name)) / 2,
                                        at.y + (at.h - font->line) / 2 + font->ascent, on ? kLitInk : kInk));
            }
        }
    }
    out.insert(out.end(), std::make_move_iterator(head.begin()), std::make_move_iterator(head.end()));
    return out;
}

} // namespace openbl::game
