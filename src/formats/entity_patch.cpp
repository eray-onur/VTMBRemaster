#include "openbl/formats/entity_patch.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <unordered_map>

namespace openbl::formats {

namespace {

constexpr std::size_t kLumpHeader = 8; // The entity lump's entry: the first of 64, behind "VBSP" and the version.

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    }
    return out;
}

std::string_view value_of(const BspEntityPairs& pairs, std::string_view key) {
    for (const auto& [k, v] : pairs) {
        if (iequals(k, key)) {
            return v;
        }
    }
    return {};
}

void write_quoted(std::string& out, std::string_view s) {
    out += '"';
    for (const char c : s) {
        if (c == '"') {
            out += '\\';
        }
        out += c;
    }
    out += '"';
}

std::string block_text(const BspEntityPairs& pairs) {
    std::string out = "{\n";
    for (const auto& [key, value] : pairs) {
        write_quoted(out, key);
        out += ' ';
        write_quoted(out, value);
        out += '\n';
    }
    return out + "}";
}

// What an entity is called in a note.
std::string label(std::size_t index, const BspEntityPairs& pairs) {
    std::string out = "#" + std::to_string(index);
    for (const char* key : {"classname", "targetname"}) {
        if (const auto v = value_of(pairs, key); !v.empty()) {
            out += " " + std::string(v);
        }
    }
    return out;
}

bool fits(const BspEntityPairs& pairs, const BspEntityPairs& wanted) {
    return std::all_of(wanted.begin(), wanted.end(), [&](const auto& w) {
        return std::any_of(pairs.begin(), pairs.end(), [&](const auto& p) { return iequals(p.first, w.first) && p.second == w.second; });
    });
}

bool name_fits(std::string_view name) {
    return !name.empty() && name.size() <= 64 && std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

bool all_digits(std::string_view s) {
    return !s.empty() && s.size() <= 9 && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

} // namespace

PatchedEntities::PatchedEntities(std::string text, bool static_props) : text_(std::move(text)), static_props_(static_props) {
    if (const auto nul = text_.find('\0'); nul != std::string::npos) {
        text_.resize(nul);
    }
    for (BspEntityBlock& b : parse_bsp_entity_blocks(text_)) {
        Thing t;
        t.original = b.pairs;
        t.pairs = std::move(b.pairs);
        t.begin = b.begin;
        t.end = b.end;
        things_.push_back(std::move(t));
    }
}

void PatchedEntities::apply(std::string_view patch, std::size_t owner, std::string_view mod) {
    std::vector<BspEntityBlock> blocks;
    try {
        blocks = parse_bsp_entity_blocks(patch);
    } catch (const FormatError& e) {
        problems_.push_back({owner, 0, std::string("it cannot be read, and nothing of it is used: ") + e.what()});
        return;
    }
    // The entities as they are before this patch: what a block looks up.
    const std::size_t before = things_.size();
    const auto identity = [&](std::string_view name) { return std::string(mod) + "/" + std::string(name); };
    const auto added = [&](std::string_view id, std::size_t count) -> Thing* {
        for (std::size_t i = 0; i < count; ++i) {
            // One a patch added, or one the map itself has under that name: a mod's whole map, saved with its
            // new things' names.
            if (value_of(things_[i].added ? things_[i].pairs : things_[i].original, kEntityIdKey) == id) {
                return &things_[i];
            }
        }
        return nullptr;
    };
    for (const BspEntityBlock& block : blocks) {
        const auto line = static_cast<std::size_t>(std::count(patch.begin(), patch.begin() + static_cast<std::ptrdiff_t>(block.begin), '\n')) + 1;
        const auto fail = [&](std::string why) {
            if (static_props_) {
                // The same mistakes, of a list of static props.
                for (const auto& [said, meant] : std::initializer_list<std::pair<std::string_view, std::string_view>>{
                         {"entities", "static props"}, {"entity", "static prop"}}) {
                    for (std::size_t at = why.find(said); at != std::string::npos; at = why.find(said, at + meant.size())) {
                        why.replace(at, said.size(), meant);
                    }
                }
            }
            problems_.push_back({owner, line, std::move(why)});
        };
        std::string place, name;
        bool has_place = false, is_new = false, remove = false;
        BspEntityPairs wanted, rest;
        for (const auto& [key, value] : block.pairs) {
            if (key == "#") {
                place = value;
                has_place = true;
            } else if (key == "+") {
                name = value;
                is_new = true;
            } else if (key == "-") {
                remove = true;
            } else if (key.starts_with("?")) {
                wanted.emplace_back(key.substr(1), value);
            } else {
                rest.emplace_back(key, value);
            }
        }
        if (is_new) {
            const bool plain = std::none_of(rest.begin(), rest.end(), [](const auto& p) {
                return p.first.empty() || p.first[0] == '+' || p.first[0] == '-' || iequals(p.first, kEntityIdKey);
            });
            if (!name_fits(name)) {
                fail("\"+\" \"" + name + "\": a new entity's name is of letters, digits, '_' and '-'");
            } else if (has_place || remove || !wanted.empty() || !plain) {
                fail("a new entity (\"+\") has only its own keys");
            } else if (value_of(rest, "classname").empty()) {
                fail("the new entity " + name + " has no classname");
            } else if (added(identity(name), things_.size())) {
                fail("there are two new entities called " + name);
            } else {
                Thing t;
                t.pairs = std::move(rest);
                t.pairs.emplace_back(std::string(kEntityIdKey), identity(name));
                t.added = t.changed = true;
                t.set_by[""] = owner;
                things_.push_back(std::move(t));
            }
            continue;
        }

        // Which one: where it says, if that is the one it describes; else the
        // only one so described.
        Thing* thing = nullptr;
        if (has_place && !all_digits(place)) {
            thing = added(place.find('/') == std::string::npos ? identity(place) : place, before);
            if (!thing) {
                fail("there is no new entity " + place + " before this patch");
                continue;
            }
        } else {
            const auto at = has_place ? static_cast<std::size_t>(std::stoul(place)) : before;
            if (at < before && !things_[at].added && fits(things_[at].original, wanted)) {
                thing = &things_[at];
            } else if (wanted.empty()) {
                fail(has_place ? "the map has no entity #" + place : "it does not say which entity (\"#\", \"?classname\"...)");
                continue;
            } else {
                std::size_t found = 0;
                for (std::size_t i = 0; i < before; ++i) {
                    if (!things_[i].added && fits(things_[i].original, wanted)) {
                        thing = &things_[i];
                        ++found;
                    }
                }
                if (found != 1) {
                    std::string what;
                    for (const auto& [key, value] : wanted) {
                        what += (what.empty() ? "" : ", ") + key + " " + value;
                    }
                    fail(found ? std::to_string(found) + " entities of the map have " + what + ", and it is not known which is meant"
                               : "the map has no entity with " + what);
                    continue;
                }
            }
        }
        const auto index = static_cast<std::size_t>(thing - things_.data());
        const std::string who = label(index, thing->added ? thing->pairs : thing->original);
        if (thing->removed) {
            fail(who + " was removed by a mod before this one");
            continue;
        }
        const auto others = [&](const std::string& key) {
            // Whoever set it last, if another.
            const auto it = thing->set_by.find(key);
            if (it != thing->set_by.end() && it->second != owner) {
                overrides_.push_back({owner, it->second, who + (key.empty() ? "" : ": " + key)});
            }
            thing->set_by[key] = owner;
        };
        if (remove) {
            if (index == 0 && !static_props_) {
                fail("the first entity is the map itself, and stays");
                continue;
            }
            for (const auto& [key, by] : std::map(thing->set_by)) {
                if (by != owner) {
                    overrides_.push_back({owner, by, who});
                    break;
                }
            }
            thing->pairs.clear();
            thing->removed = thing->changed = true;
            thing->set_by.clear();
            thing->set_by[""] = owner;
            continue;
        }
        for (const auto& [key, value] : rest) {
            const bool more = key.starts_with("+"), less = key.starts_with("-");
            const std::string k = more || less ? key.substr(1) : key;
            if (k.empty() || iequals(k, kEntityIdKey)) {
                fail(who + ": \"" + key + "\" is no key to change");
                continue;
            }
            BspEntityPairs& pairs = thing->pairs;
            if (more) {
                pairs.emplace_back(k, value);
            } else if (less) {
                const auto gone = std::erase_if(pairs, [&](const auto& p) { return iequals(p.first, k) && (value.empty() || p.second == value); });
                if (gone == 0) {
                    fail(who + " has no " + k + (value.empty() ? "" : " \"" + value + "\"") + " to remove");
                    continue;
                }
            } else {
                const auto it = std::find_if(pairs.begin(), pairs.end(), [&](const auto& p) { return iequals(p.first, k); });
                if (it == pairs.end()) {
                    pairs.emplace_back(k, value);
                } else if (it->second == value) {
                    continue;
                } else {
                    it->second = value;
                }
                others(lower(k));
            }
            thing->changed = true;
        }
    }
}

std::string PatchedEntities::text() const {
    std::string out;
    std::size_t at = 0;
    for (const Thing& t : things_) {
        if (t.added) {
            continue;
        }
        if (t.changed) {
            out.append(text_, at, t.begin - at);
            out += block_text(t.pairs);
            at = t.end;
        }
    }
    out.append(text_, at, std::string::npos);
    if (!out.empty() && out.back() != '\n') {
        out += '\n';
    }
    for (const Thing& t : things_) {
        if (t.added) {
            out += block_text(t.pairs) + "\n";
        }
    }
    return out;
}

namespace {

// An entity's pairs by key (lower case), each key's values in their order:
// what two entities must share to be the same to the game.
using Keyed = std::map<std::string, std::vector<std::string>>;

Keyed keyed(const BspEntityPairs& pairs) {
    Keyed out;
    for (const auto& [key, value] : pairs) {
        out[lower(key)].push_back(value);
    }
    return out;
}

std::string canonical(const BspEntityPairs& pairs) {
    std::string out;
    for (const auto& [key, values] : keyed(pairs)) {
        for (const std::string& v : values) {
            out += key;
            out += '\x1f';
            out += v;
            out += '\x1e';
        }
    }
    return out;
}

void write_pair(std::string& out, std::string_view key, std::string_view value) {
    write_quoted(out, key);
    out += ' ';
    write_quoted(out, value);
    out += '\n';
}

// How alike two entities of one class are: more for the same name and place.
int likeness(const BspEntityPairs& a, const BspEntityPairs& b) {
    if (!iequals(value_of(a, "classname"), value_of(b, "classname"))) {
        return 0;
    }
    int score = 0;
    for (const auto& [key, points] : {std::pair("targetname", 4), std::pair("origin", 3), std::pair("model", 2), std::pair("hammerid", 8)}) {
        const auto x = value_of(a, key), y = value_of(b, key);
        if (!x.empty() && x == y) {
            score += points;
        }
    }
    return score;
}

} // namespace

namespace {

// Without the pairs that have no key: they do nothing in the game, and no
// patch can name them.
BspEntityPairs keyed_only(const BspEntityPairs& pairs) {
    BspEntityPairs out = pairs;
    std::erase_if(out, [](const auto& p) { return p.first.empty(); });
    return out;
}

} // namespace

std::string entity_patch_block(std::string_view place, const BspEntityPairs& before, const BspEntityPairs* after) {
    const BspEntityPairs was = keyed_only(before);
    const BspEntityPairs now = after ? keyed_only(*after) : BspEntityPairs{};
    if (was.empty() || (!now.empty() && canonical(was) == canonical(now))) {
        return {};
    }
    std::string block = "{\n";
    write_pair(block, "#", std::string(place));
    // What it has, by which it is known where the list is another's; one a
    // mod added is known by its name alone.
    if (place.find_first_not_of("0123456789") == std::string_view::npos) {
        for (const char* key : {"classname", "targetname", "origin"}) {
            if (const auto v = value_of(was, key); !v.empty()) {
                write_pair(block, std::string("?") + key, v);
            }
        }
        if (value_of(was, "origin").empty() && !value_of(was, "model").empty()) {
            write_pair(block, "?model", value_of(was, "model"));
        }
    }
    if (now.empty()) {
        write_pair(block, "-", "");
        return block + "}\n";
    }
    const Keyed old_keys = keyed(was), new_keys = keyed(now);
    // The keys as the new one writes them.
    std::map<std::string, std::string> written;
    for (const auto& [key, value] : now) {
        written.emplace(lower(key), key);
    }
    for (const auto& [key, values] : old_keys) {
        if (!new_keys.contains(key)) {
            write_pair(block, "-" + key, "");
        }
    }
    for (const auto& [key, values] : new_keys) {
        const auto old = old_keys.find(key);
        const std::string& name = written[key];
        if (old != old_keys.end() && old->second == values) {
            continue;
        }
        if (values.size() == 1 && (old == old_keys.end() || old->second.size() == 1)) {
            write_pair(block, name, values[0]);
            continue;
        }
        if (old == old_keys.end()) {
            for (const std::string& v : values) {
                write_pair(block, "+" + name, v);
            }
            continue;
        }
        // Some taken out and some added behind the rest, if that makes
        // it; else all of them anew.
        std::vector<std::string> gone, kept = old->second;
        for (const std::string& v : old->second) {
            const auto count = [&](const std::vector<std::string>& in) { return std::count(in.begin(), in.end(), v); };
            if (count(values) < count(old->second) && count(gone) == 0) {
                gone.push_back(v);
            }
        }
        for (const std::string& v : gone) {
            std::erase(kept, v);
        }
        const bool simple = std::none_of(gone.begin(), gone.end(), [&](const std::string& v) {
                                return v.empty() || std::count(values.begin(), values.end(), v) > 0;
                            }) &&
                            kept.size() <= values.size() && std::equal(kept.begin(), kept.end(), values.begin());
        if (simple) {
            for (const std::string& v : gone) {
                write_pair(block, "-" + name, v);
            }
        } else {
            write_pair(block, "-" + name, "");
        }
        for (std::size_t k = simple ? kept.size() : 0; k < values.size(); ++k) {
            write_pair(block, "+" + name, values[k]);
        }
    }
    return block + "}\n";
}

std::string entity_list_text(const std::vector<BspEntityPairs>& entities) {
    std::string out;
    for (const BspEntityPairs& e : entities) {
        if (!e.empty()) {
            out += block_text(e) + "\n";
        }
    }
    return out;
}

bool entity_name_fits(std::string_view name) { return name_fits(name); }

std::string new_entity_block(std::string_view name, const BspEntityPairs& pairs) {
    std::string block = "{\n";
    write_pair(block, "+", std::string(name));
    for (const auto& [key, value] : pairs) {
        if (!key.empty() && !iequals(key, kEntityIdKey)) {
            write_pair(block, key, value);
        }
    }
    return block + "}\n";
}

EntityDiff diff_entities(std::string_view from, std::string_view to) {
    EntityDiff out;
    std::vector<BspEntityPairs> a, b;
    try {
        a = parse_bsp_entity_pairs(from.substr(0, from.find('\0')));
        b = parse_bsp_entity_pairs(to.substr(0, to.find('\0')));
    } catch (const FormatError& e) {
        out.problem = e.what();
        return out;
    }
    // A pair without a key does nothing in the game (maps have them where a
    // key was blanked out by hand), and no patch can name it: it is neither
    // compared nor made.
    for (auto* list : {&a, &b}) {
        for (BspEntityPairs& e : *list) {
            std::erase_if(e, [](const auto& p) { return p.first.empty(); });
        }
    }
    // Those that are the same, wherever they stand.
    std::unordered_map<std::string, std::vector<std::size_t>> same;
    std::vector<std::string> texts_b(b.size());
    for (std::size_t i = b.size(); i-- > 0;) {
        if (!b[i].empty()) {
            same[texts_b[i] = canonical(b[i])].push_back(i);
        }
    }
    constexpr auto kNone = static_cast<std::size_t>(-1);
    std::vector<std::size_t> to_b(a.size(), kNone);
    std::vector<bool> used(b.size(), false);
    // The world to the world, whatever changed in it.
    if (!a.empty() && !b.empty() && iequals(value_of(a[0], "classname"), value_of(b[0], "classname"))) {
        to_b[0] = 0;
        used[0] = true;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (to_b[i] != kNone || a[i].empty()) {
            continue;
        }
        if (const auto it = same.find(canonical(a[i])); it != same.end()) {
            while (!it->second.empty() && used[it->second.back()]) {
                it->second.pop_back();
            }
            if (!it->second.empty()) {
                to_b[i] = it->second.back();
                used[to_b[i]] = true;
                it->second.pop_back();
            }
        }
    }
    // Of the rest, each with the one most like it: a changed entity.
    std::unordered_map<std::string, std::vector<std::size_t>> by_class;
    for (std::size_t j = 0; j < b.size(); ++j) {
        if (!used[j] && !b[j].empty()) {
            by_class[lower(value_of(b[j], "classname"))].push_back(j);
        }
    }
    for (int least : {7, 4, 3, 2}) {
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (to_b[i] != kNone || a[i].empty()) {
                continue;
            }
            const auto it = by_class.find(lower(value_of(a[i], "classname")));
            if (it == by_class.end()) {
                continue;
            }
            std::size_t best = kNone;
            int best_score = least - 1;
            for (const std::size_t j : it->second) {
                if (const int s = used[j] ? 0 : likeness(a[i], b[j]); s > best_score) {
                    best = j;
                    best_score = s;
                }
            }
            if (best != kNone) {
                to_b[i] = best;
                used[best] = true;
            }
        }
    }

    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].empty()) {
            continue;
        }
        const std::string block = entity_patch_block(std::to_string(i), a[i], to_b[i] == kNone ? nullptr : &b[to_b[i]]);
        if (!block.empty()) {
            ++(to_b[i] == kNone ? out.removed : out.changed);
            out.patch += block;
        }
    }
    for (std::size_t j = 0; j < b.size(); ++j) {
        if (!used[j] && !b[j].empty()) {
            out.patch += new_entity_block("a" + std::to_string(++out.added), b[j]);
        }
    }
    if (out.patch.empty()) {
        return out;
    }

    // Applied, it has to give the same entities.
    try {
        PatchedEntities made{std::string(from.substr(0, from.find('\0')))};
        made.apply(out.patch, 0, "m");
        if (!made.problems().empty()) {
            out.problem = "line " + std::to_string(made.problems().front().line) + ": " + made.problems().front().message;
        } else {
            const auto all = [](std::vector<BspEntityPairs> list) {
                std::vector<std::string> texts;
                for (BspEntityPairs& e : list) {
                    std::erase_if(e, [](const auto& p) { return p.first.empty() || iequals(p.first, kEntityIdKey); });
                    if (!e.empty()) {
                        texts.push_back(canonical(e));
                    }
                }
                std::sort(texts.begin(), texts.end());
                return texts;
            };
            if (all(parse_bsp_entity_pairs(made.text())) != all(std::move(b))) {
                out.problem = "the patch does not make the same entities";
            }
        }
    } catch (const FormatError& e) {
        out.problem = e.what();
    }
    if (!out.problem.empty()) {
        out.patch.clear();
    }
    return out;
}

namespace {

std::uint32_t u32_at(std::span<const std::byte> data, std::size_t at) {
    std::uint32_t v = 0;
    std::memcpy(&v, data.data() + at, 4);
    return v;
}

void check_map(std::span<const std::byte> bsp) {
    if (bsp.size() < kLumpHeader + 64 * 16 + 4 || std::memcmp(bsp.data(), "VBSP", 4) != 0) {
        throw FormatError("not a map (no VBSP header)");
    }
}

} // namespace

std::string_view bsp_entity_text(std::span<const std::byte> bsp) {
    check_map(bsp);
    const std::size_t offset = u32_at(bsp, kLumpHeader), length = u32_at(bsp, kLumpHeader + 4);
    if (offset > bsp.size() || length > bsp.size() - offset) {
        throw FormatError("the map's entity text lies outside the file");
    }
    const std::string_view text(reinterpret_cast<const char*>(bsp.data()) + offset, length);
    return text.substr(0, text.find('\0'));
}

std::vector<std::byte> with_bsp_entity_text(std::vector<std::byte> bsp, std::string_view text) {
    check_map(bsp);
    // Behind all the rest, which stays where it is. One put there before is
    // cut off first, so that a map saved often does not grow.
    if (const std::size_t at = u32_at(bsp, kLumpHeader), size = u32_at(bsp, kLumpHeader + 4);
        at >= kLumpHeader + 64 * 16 && at <= bsp.size() && size <= bsp.size() - at && at + size == bsp.size()) {
        bool last = true;
        for (std::size_t lump = 1; lump < 64 && last; ++lump) {
            const std::size_t other = u32_at(bsp, kLumpHeader + lump * 16), other_size = u32_at(bsp, kLumpHeader + lump * 16 + 4);
            last = other_size == 0 || other + other_size <= at;
        }
        if (last) {
            bsp.resize(at);
        }
    }
    bsp.resize((bsp.size() + 3) / 4 * 4, std::byte{0});
    const auto offset = static_cast<std::uint32_t>(bsp.size()), length = static_cast<std::uint32_t>(text.size() + 1);
    const auto* bytes = reinterpret_cast<const std::byte*>(text.data());
    bsp.insert(bsp.end(), bytes, bytes + text.size());
    bsp.push_back(std::byte{0});
    std::memcpy(bsp.data() + kLumpHeader, &offset, 4);
    std::memcpy(bsp.data() + kLumpHeader + 4, &length, 4);
    return bsp;
}

} // namespace openbl::formats
