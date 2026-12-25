#include "openbl/modding/map_edit.hpp"

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/keyvalues.hpp"

#include <algorithm>

namespace openbl::modding {

namespace {

using formats::BspEntityPairs;

std::string_view value_of(const BspEntityPairs& pairs, std::string_view key) {
    std::string_view found;
    for (const auto& [k, v] : pairs) {
        if (formats::iequals(k, key)) {
            found = v;
        }
    }
    return found;
}

bool same(const BspEntityPairs& a, const BspEntityPairs& b) {
    // As a patch sees them: the block of one from the other is empty.
    return a == b || formats::entity_patch_block("0", a, &b).empty();
}

} // namespace

MapEdit::MapEdit(std::string_view below, std::string_view patch, std::string mod, bool whole, bool static_props)
    : mod_(std::move(mod)), whole_(whole) {
    below = below.substr(0, below.find('\0'));
    below_ = formats::parse_bsp_entity_pairs(below);
    own_ = below_.size();
    for (std::size_t i = 0; i < below_.size(); ++i) {
        if (!value_of(below_[i], formats::kEntityIdKey).empty()) {
            own_ = i;
            break;
        }
    }
    formats::PatchedEntities made{std::string(below), static_props};
    if (!whole_ && !patch.empty()) {
        made.apply(patch, 0, mod_);
        for (const auto& p : made.problems()) {
            problems_.push_back((p.line ? "line " + std::to_string(p.line) + ": " : std::string()) + p.message);
        }
    }
    const std::string prefix = mod_ + "/";
    std::vector<BspEntityPairs> list = problems_.empty() && patch.empty() ? below_ : formats::parse_bsp_entity_pairs(made.text());
    now_.reserve(list.size());
    for (std::size_t i = 0; i < list.size(); ++i) {
        Entity e;
        e.pairs = std::move(list[i]);
        if (i >= below_.size()) {
            const std::string id(value_of(e.pairs, formats::kEntityIdKey));
            e.name = id.starts_with(prefix) ? id.substr(prefix.size()) : id;
            std::erase_if(e.pairs, [](const auto& p) { return formats::iequals(p.first, formats::kEntityIdKey); });
        }
        now_.push_back(std::move(e));
    }
}

MapEdit::State MapEdit::state(std::size_t i) const {
    const Entity& e = now_[i];
    if (i >= below_.size()) {
        return e.pairs.empty() ? State::None : State::New;
    }
    if (below_[i].empty()) {
        return State::None;
    }
    if (e.pairs.empty()) {
        return State::Removed;
    }
    return whole_ || same(below_[i], e.pairs) ? State::Same : State::Changed;
}

std::string_view MapEdit::value(std::size_t i, std::string_view key) const { return value_of(now_[i].pairs, key); }

void MapEdit::step(std::size_t i, Entity after, bool same_step) {
    if (after.pairs == now_[i].pairs && after.name == now_[i].name) {
        return;
    }
    if (same_step && at_ > 0 && at_ == steps_.size() && at_ != saved_ && steps_.back().size() == 1 && steps_.back()[0].index == i) {
        steps_.back()[0].after = after;
    } else {
        steps_.resize(at_);
        if (saved_ > at_) {
            saved_ = static_cast<std::size_t>(-1); // What was saved cannot be come back to.
        }
        steps_.push_back({Change{i, now_[i], after}});
        at_ = steps_.size();
    }
    now_[i] = std::move(after);
}

void MapEdit::set(std::size_t i, BspEntityPairs pairs, bool same_step) {
    if (i >= below_.size()) { // A new one's name is kept beside it.
        std::erase_if(pairs, [](const auto& p) { return formats::iequals(p.first, formats::kEntityIdKey); });
    }
    step(i, {std::move(pairs), now_[i].name}, same_step);
}

void MapEdit::set_value(std::size_t i, std::string_view key, std::string_view value, bool same_step) {
    BspEntityPairs pairs = now_[i].pairs;
    const auto it = std::find_if(pairs.begin(), pairs.end(), [&](const auto& p) { return formats::iequals(p.first, key); });
    if (it == pairs.end()) {
        pairs.emplace_back(std::string(key), std::string(value));
    } else {
        it->second = std::string(value);
    }
    set(i, std::move(pairs), same_step);
}

void MapEdit::remove(std::size_t i) { step(i, {{}, now_[i].name}, false); }

void MapEdit::restore(std::size_t i) {
    if (i < below_.size()) {
        step(i, {below_[i], {}}, false);
    }
}

std::string MapEdit::free_name(std::string_view wanted, bool numbered) const {
    std::string stem;
    for (const char c : wanted) {
        stem += formats::entity_name_fits(std::string_view(&c, 1)) ? c : '_';
    }
    stem = stem.empty() ? "entity" : stem.substr(0, 48);
    const auto taken = [&](const std::string& name) {
        return std::any_of(now_.begin(), now_.end(), [&](const Entity& e) { return formats::iequals(e.name, name); });
    };
    if (!numbered && wanted == stem && !taken(stem)) {
        return stem;
    }
    for (std::size_t n = 1;; ++n) {
        if (std::string name = stem + "_" + std::to_string(n); !taken(name)) {
            return name;
        }
    }
}

std::size_t MapEdit::add(BspEntityPairs pairs, std::string_view name) {
    std::erase_if(pairs, [](const auto& p) { return formats::iequals(p.first, formats::kEntityIdKey); });
    Entity e{std::move(pairs), {}};
    // One taken back or removed keeps its name: a save made with it must not take another for it.
    e.name = name.empty() || !formats::entity_name_fits(name) ? free_name(value_of(e.pairs, "classname"), true) : free_name(name, false);
    steps_.resize(at_);
    if (saved_ > at_) {
        saved_ = static_cast<std::size_t>(-1);
    }
    // A place of its own from now on: taken back, the place stays, empty.
    now_.push_back({{}, e.name});
    steps_.push_back({Change{now_.size() - 1, now_.back(), e}});
    at_ = steps_.size();
    now_.back() = std::move(e);
    return now_.size() - 1;
}

bool MapEdit::rename(std::size_t i, std::string_view name) {
    if (i < below_.size() || !formats::entity_name_fits(name)) {
        return false;
    }
    for (std::size_t j = 0; j < now_.size(); ++j) {
        if (j != i && formats::iequals(now_[j].name, name)) {
            return false;
        }
    }
    step(i, {now_[i].pairs, std::string(name)}, false);
    return true;
}

std::optional<std::size_t> MapEdit::undo() {
    if (at_ == 0) {
        return std::nullopt;
    }
    --at_;
    for (auto c = steps_[at_].rbegin(); c != steps_[at_].rend(); ++c) {
        now_[c->index] = c->before;
    }
    return steps_[at_].front().index;
}

std::optional<std::size_t> MapEdit::redo() {
    if (at_ == steps_.size()) {
        return std::nullopt;
    }
    for (const Change& c : steps_[at_]) {
        now_[c.index] = c.after;
    }
    return steps_[at_++].front().index;
}

std::string MapEdit::patch() const {
    std::string out;
    for (std::size_t i = 0; i < below_.size(); ++i) {
        const std::string place = i < own_ ? std::to_string(i) : std::string(value_of(below_[i], formats::kEntityIdKey));
        out += formats::entity_patch_block(place, below_[i], now_[i].pairs.empty() ? nullptr : &now_[i].pairs);
    }
    for (std::size_t i = below_.size(); i < now_.size(); ++i) {
        if (!now_[i].pairs.empty()) {
            out += formats::new_entity_block(now_[i].name, now_[i].pairs);
        }
    }
    return out;
}

std::string MapEdit::text() const {
    std::vector<BspEntityPairs> list;
    list.reserve(now_.size());
    for (const Entity& e : now_) {
        list.push_back(e.pairs);
    }
    return formats::entity_list_text(list);
}

std::string MapEdit::places_text() const {
    std::string out;
    for (std::size_t i = 0; i < now_.size(); ++i) {
        BspEntityPairs pairs = now_[i].pairs;
        if (pairs.empty()) {
            out += "{\n}\n";
            continue;
        }
        if (i >= below_.size() && !now_[i].name.empty()) {
            pairs.emplace_back(std::string(formats::kEntityIdKey), mod_ + "/" + now_[i].name);
        }
        out += formats::entity_list_text({pairs});
    }
    return out;
}

std::size_t MapEdit::changes() const {
    std::size_t n = 0;
    for (std::size_t i = 0; i < now_.size(); ++i) {
        const State s = state(i);
        n += s == State::Changed || s == State::Removed || s == State::New;
    }
    return n;
}

} // namespace openbl::modding
