#include "openbl/game/wizard.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>

namespace openbl::game {

namespace {

using formats::iequals;
using formats::KvNode;

std::string lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string text(const KvNode& n, std::string_view key) {
    const KvNode* c = n.find(key);
    return c && !c->is_block ? c->value : std::string();
}

bool flag(const KvNode& n, std::string_view key) {
    return std::atoi(text(n, key).c_str()) != 0;
}

// A pop-up or action with its group's Defaults filled in where it has no
// value of its own: leaves by key, blocks (Region, Action, ...) by their
// position among blocks of the same key, merged the same way.
KvNode merged(const KvNode& own, const KvNode& defaults) {
    KvNode out = own;
    std::map<std::string, int> seen;
    for (const KvNode& d : defaults.children) {
        const int nth = seen[lower(d.key)]++;
        KvNode* match = nullptr;
        int k = 0;
        for (KvNode& c : out.children) {
            if (iequals(c.key, d.key) && k++ == nth) {
                match = &c;
                break;
            }
        }
        if (!match) {
            out.children.push_back(d);
        } else if (match->is_block && d.is_block) {
            *match = merged(*match, d);
        }
    }
    return out;
}

Wizard::Rect rect_of(const KvNode* n) {
    Wizard::Rect r;
    if (n) {
        r.x = static_cast<float>(std::atof(text(*n, "X").c_str()));
        r.y = static_cast<float>(std::atof(text(*n, "Y").c_str()));
        r.w = static_cast<float>(std::atof(text(*n, "Width").c_str()));
        r.h = static_cast<float>(std::atof(text(*n, "Height").c_str()));
    }
    return r;
}

const KvNode* find_block(const KvNode& n, std::string_view key) {
    for (const KvNode& c : n.children) {
        if (c.is_block && iequals(c.key, key)) {
            return &c;
        }
        if (c.is_block) {
            if (const KvNode* inner = find_block(c, key)) {
                return inner;
            }
        }
    }
    return nullptr;
}

} // namespace

Wizard::Wizard(const formats::KvDocument& doc, std::uint32_t seed) : rng_(seed) {
    const KvNode* root = nullptr;
    for (const KvNode& r : doc.roots) {
        if (iequals(r.key, "CharCreateWizard")) {
            root = &r;
        }
    }
    if (!root) {
        return;
    }
    // Traits, how they combine, and how the combinations order.
    if (const KvNode* traits = root->find("Traits")) {
        for (const KvNode& t : traits->children) {
            if (t.is_block && iequals(t.key, "Trait")) {
                traits_.push_back({text(t, "InternalName"), 0});
            }
        }
        if (const KvNode* combos = find_block(*traits, "TraitCombinations")) {
            for (const KvNode& c : combos->children) {
                if (c.is_block && iequals(c.key, "TraitCombination")) {
                    Combination combo{text(c, "InternalName"), {}};
                    for (const KvNode& t : c.children) {
                        if (!t.is_block && iequals(t.key, "Trait")) {
                            combo.traits.push_back(trait_index(t.value));
                        }
                    }
                    combinations_.push_back(std::move(combo));
                }
            }
        }
    }
    std::vector<std::string> ranks;
    std::vector<std::string> groups;
    if (const KvNode* strings = root->find("Strings")) {
        for (const char* key : {"TraitOrderingStrs", "PopUpGroups"}) {
            if (const KvNode* list = strings->find(key)) {
                for (const KvNode& n : list->children) {
                    (key[0] == 'T' ? ranks : groups).push_back(n.value);
                }
            }
        }
    }
    auto combination_index = [&](std::string_view name) {
        for (std::size_t i = 0; i < combinations_.size(); ++i) {
            if (iequals(combinations_[i].name, name)) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };
    auto rank_index = [&](std::string_view name) {
        for (std::size_t i = 0; i < ranks.size(); ++i) {
            if (iequals(ranks[i], name)) {
                return static_cast<int>(i);
            }
        }
        return 0;
    };
    auto prereqs = [&](const KvNode& n) {
        std::vector<Prereq> out;
        for (const KvNode& p : n.children) {
            if (p.is_block && iequals(p.key, "Trait_Prereq")) {
                Prereq q{trait_index(text(p, "Trait")), {}, {}};
                if (p.find("MinVal")) {
                    q.min = std::atoi(text(p, "MinVal").c_str());
                }
                if (p.find("MaxVal")) {
                    q.max = std::atoi(text(p, "MaxVal").c_str());
                }
                out.push_back(q);
            }
        }
        return out;
    };
    if (const KvNode* list = root->find("Traits") ? find_block(*root->find("Traits"), "TraitOrderings") : nullptr) {
        for (const KvNode& o : list->children) {
            if (!o.is_block || !iequals(o.key, "TraitOrdering")) {
                continue;
            }
            Ordering ord;
            ord.combination = combination_index(text(o, "TraitCombination"));
            ord.index = rank_index(text(o, "Index"));
            ord.trait = trait_index(text(o, "Trait"));
            ord.prereqs = prereqs(o);
            for (const KvNode& s : o.children) {
                if (s.is_block && iequals(s.key, "Ordering")) {
                    ord.slots.emplace_back(combination_index(text(s, "TraitCombination")), rank_index(text(s, "Index")));
                }
            }
            orderings_.push_back(std::move(ord));
        }
    }
    // Clans, by the traits they favour, and what each match scores.
    if (const KvNode* tables = root->find("Clan_Tables")) {
        for (const KvNode& c : tables->children) {
            if (c.is_block && iequals(c.key, "ClanNode")) {
                ClanNode node{text(c, "CharTemplate"), {}, 0};
                for (const KvNode& f : c.children) {
                    for (int r = 0; r < 3; ++r) {
                        if (!f.is_block && iequals(f.key, ranks.size() > static_cast<std::size_t>(r) ? ranks[static_cast<std::size_t>(r)] : "")) {
                            node.ranks[static_cast<std::size_t>(r)].push_back(trait_index(f.value));
                        }
                    }
                }
                clans_.push_back(std::move(node));
            }
        }
        if (const KvNode* scores = tables->find("ConnectionScores")) {
            std::size_t s = 0;
            for (const KvNode& sel : scores->children) {
                if (sel.is_block && s < 3) {
                    for (std::size_t r = 0; r < 3 && r < ranks.size(); ++r) {
                        connection_[s][r] = std::atoi(text(sel, ranks[r]).c_str());
                    }
                    ++s;
                }
            }
        }
    }
    // The pop-ups, a section per group.
    for (const std::string& g : groups) {
        const KvNode* group = root->find(g);
        if (!group) {
            continue;
        }
        Section section{text(*group, "InternalName"), {}, 99999, 0};
        if (const KvNode* ns = group->find("NextSection")) {
            section.next = text(*ns, "Next");
            if (ns->find("MaxCount")) {
                section.max_count = std::atoi(text(*ns, "MaxCount").c_str());
            }
        }
        const KvNode empty;
        const KvNode* defaults = group->find("Defaults");
        for (const KvNode& node : group->children) {
            if (!node.is_block || !iequals(node.key, "Popup")) {
                continue;
            }
            const KvNode n = merged(node, defaults ? *defaults : empty);
            Popup p;
            p.text = text(n, "Text");
            p.name = text(n, "InternalName");
            p.char_template = text(n, "CharTemplate");
            p.background = text(n, "Bkg_Image");
            p.region = rect_of(n.find("Region"));
            p.text_region = rect_of(n.find("TextRegion"));
            p.prereqs = prereqs(n);
            p.order_prereqs = flag(n, "Order_Prereqs");
            p.clan_prereqs = flag(n, "Clan_Prereqs");
            p.section = sections_.size();
            for (const KvNode& a : n.children) {
                if (!a.is_block || !iequals(a.key, "Action")) {
                    continue;
                }
                Action act;
                act.text = text(a, "Text");
                while (!act.text.empty() && std::string_view("\n\r\t ").find(act.text.back()) != std::string_view::npos) {
                    act.text.pop_back(); // Prelude I's "Okay"; Prelude II's ends in a line break and tabs.
                }
                act.next = text(a, "Next");
                act.trait = a.find("Trait") ? trait_index(text(a, "Trait")) : -1;
                act.char_template = text(a, "CharTemplate");
                act.male = flag(a, "SetGenderMale");
                act.female = flag(a, "SetGenderFemale");
                act.process_traits = flag(a, "ProcessTraitChoices");
                act.end = flag(a, "EndCharGenWiz");
                act.check_box = flag(a, "IsCheckBox");
                act.reset_stats = flag(a, "PerformResetStats");
                act.cancel = flag(a, "PerformCancel");
                act.multi_line = flag(a, "MultiLineText");
                act.separator = flag(a, "ShowSeparator");
                act.border = flag(a, "UsesBorder");
                act.centred = flag(a, "CenterText");
                if (a.find("KeyLookup")) {
                    act.key = std::atoi(text(a, "KeyLookup").c_str());
                }
                act.font = text(a, "Font");
                act.prereqs = prereqs(a);
                act.region = rect_of(a.find("Region"));
                p.actions.push_back(std::move(act));
            }
            popups_.push_back(std::move(p));
        }
        sections_.push_back(std::move(section));
    }
}

int Wizard::trait_index(std::string_view name) const {
    for (std::size_t i = 0; i < traits_.size(); ++i) {
        if (iequals(traits_[i].name, name)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int Wizard::trait_count(std::string_view trait) const {
    const int i = trait_index(trait);
    return i < 0 ? 0 : traits_[static_cast<std::size_t>(i)].count;
}

bool Wizard::holds(const std::vector<Prereq>& prereqs) const {
    for (const Prereq& p : prereqs) {
        const int count = p.trait < 0 ? 0 : traits_[static_cast<std::size_t>(p.trait)].count;
        if ((p.min && count < *p.min) || (p.max && count > *p.max)) {
            return false;
        }
    }
    return true;
}

std::vector<int> Wizard::sorted(const std::vector<int>& traits) const {
    // qsort with a comparator that never says "equal" ((a < b) ? 1 : -1 on
    // the counts); for 8 elements or fewer MSVC's qsort is its "shortsort":
    // the largest (here the least counted, the first of equals) to the end,
    // again and again. Ties come out as the original orders them.
    std::vector<int> v = traits;
    auto count = [&](int t) { return t < 0 ? 0 : traits_[static_cast<std::size_t>(t)].count; };
    auto comp = [&](int a, int b) { return count(a) < count(b) ? 1 : -1; };
    for (std::size_t hi = v.size(); hi-- > 1;) {
        std::size_t max = 0;
        for (std::size_t p = 1; p <= hi; ++p) {
            if (comp(v[p], v[max]) > 0) {
                max = p;
            }
        }
        std::swap(v[max], v[hi]);
    }
    return v;
}

void Wizard::order_traits() {
    // The first ordering whose combination puts its trait at its index (and
    // whose prerequisites hold) gives four slots: a combination's trait at
    // an index each.
    slots_ = {-1, -1, -1, -1};
    valid_slots_ = 0;
    for (const Ordering& o : orderings_) {
        if (o.combination < 0) {
            continue;
        }
        const auto s = sorted(combinations_[static_cast<std::size_t>(o.combination)].traits);
        if (static_cast<std::size_t>(o.index) >= s.size() || s[static_cast<std::size_t>(o.index)] != o.trait ||
            !holds(o.prereqs)) {
            continue;
        }
        for (std::size_t k = 0; k < 4 && k < o.slots.size(); ++k) {
            const auto [c, index] = o.slots[k];
            if (c < 0) {
                continue;
            }
            const auto cs = sorted(combinations_[static_cast<std::size_t>(c)].traits);
            slots_[k] = static_cast<std::size_t>(index) < cs.size() ? cs[static_cast<std::size_t>(index)] : -1;
            valid_slots_ += slots_[k] != -1;
        }
        return;
    }
}

int Wizard::rank_in_combination(int trait) const {
    for (const Combination& c : combinations_) {
        if (std::find(c.traits.begin(), c.traits.end(), trait) != c.traits.end()) {
            const auto s = sorted(c.traits);
            return static_cast<int>(std::find(s.begin(), s.end(), trait) - s.begin());
        }
    }
    return -1;
}

bool Wizard::can_display(const Popup& p, bool unseen_only) const {
    if (!p.char_template.empty() && !iequals(p.char_template, clan_)) {
        return false;
    }
    if (unseen_only && p.shown > 0) {
        return false;
    }
    if (!holds(p.prereqs)) {
        return false;
    }
    if (p.order_prereqs) {
        // Each answer's trait among the first two of its combination, and chosen.
        for (const Action& a : p.actions) {
            if (a.trait >= 0 && (rank_in_combination(a.trait) > 1 || traits_[static_cast<std::size_t>(a.trait)].count == 0)) {
                return false;
            }
        }
    }
    if (p.clan_prereqs) {
        // It offers both clans the traits picked.
        for (const int c : {picked_.first, picked_.second}) {
            if (c < 0) {
                continue;
            }
            const std::string& t = clans_[static_cast<std::size_t>(c)].char_template;
            if (std::none_of(p.actions.begin(), p.actions.end(), [&](const Action& a) { return iequals(a.char_template, t); })) {
                return false;
            }
        }
    }
    return true;
}

std::optional<std::size_t> Wizard::lookup(const std::string& name, bool unseen_only) {
    std::vector<std::size_t> candidates;
    for (std::size_t i = 0; i < popups_.size(); ++i) {
        if (iequals(popups_[i].name, name) && can_display(popups_[i], unseen_only)) {
            candidates.push_back(i);
        }
    }
    if (candidates.empty()) {
        return std::nullopt;
    }
    if (candidates.size() == 1) {
        return candidates.front();
    }
    return candidates[std::uniform_int_distribution<std::size_t>(0, candidates.size() - 1)(rng_)];
}

std::optional<std::size_t> Wizard::find(std::string name) {
    // One not shown yet, else any; if none of that name can show, its
    // section's next.
    for (int guard = 0; guard < 16 && !name.empty(); ++guard) {
        if (auto i = lookup(name, true)) {
            return i;
        }
        if (auto i = lookup(name, false)) {
            return i;
        }
        const auto p = std::find_if(popups_.begin(), popups_.end(), [&](const Popup& q) { return iequals(q.name, name); });
        if (p == popups_.end()) {
            return std::nullopt;
        }
        const Section& s = sections_[p->section];
        if (s.next.empty() || iequals(s.next, name)) {
            return std::nullopt;
        }
        name = s.next;
    }
    return std::nullopt;
}

bool Wizard::section_done(const Section& s, const std::string* next) {
    if (s.count >= s.max_count) {
        return true;
    }
    if (next && !next->empty()) {
        // Nothing of that name left to show.
        return std::none_of(popups_.begin(), popups_.end(),
                            [&](const Popup& p) { return iequals(p.name, *next) && can_display(p, true); });
    }
    return false;
}

void Wizard::process_trait_choices(std::string& next) {
    order_traits();
    if (valid_slots_ < 3) {
        return;
    }
    const Section* section = section_ ? &sections_[*section_] : nullptr;
    const bool force = section && !section_done(*section, nullptr) && next.empty();
    // Each clan scores, for each of its traits that is among the first
    // three ordered (and chosen), ConnectionScores at that position and the
    // clan's rank for it.
    for (ClanNode& c : clans_) {
        c.score = 0;
        for (std::size_t r = 0; r < 3; ++r) {
            for (const int t : c.ranks[r]) {
                const auto at = std::find(slots_.begin(), slots_.begin() + 3, t);
                if (t >= 0 && at != slots_.begin() + 3 && traits_[static_cast<std::size_t>(t)].count > 0) {
                    c.score += connection_[static_cast<std::size_t>(at - slots_.begin())][r];
                }
            }
        }
    }
    // The best two (the first of equals), or only the best by more than 5.
    int best = -1, second = -1, best_score = 0, second_score = 0;
    for (std::size_t i = 0; i < clans_.size(); ++i) {
        const int score = clans_[i].score;
        if (score > best_score) {
            if (best_score > second_score) {
                second_score = best_score;
                second = best;
            }
            best_score = score;
            best = static_cast<int>(i);
        } else if (score > second_score) {
            second_score = score;
            second = static_cast<int>(i);
        }
    }
    if (best_score - second_score > 5) {
        second = -1;
    }
    picked_ = {best, second};
    if (!force) {
        if (section && section_done(*section, &next)) {
            next = section->next;
        }
        return;
    }
    // Straight to the clan question.
    const auto clan_popup =
        std::find_if(popups_.begin(), popups_.end(), [](const Popup& p) { return p.clan_prereqs; });
    if (clan_popup != popups_.end()) {
        next = clan_popup->name;
    }
}

void Wizard::start(const std::string& name) {
    if (const auto i = find(name)) {
        current_ = *i;
        ++popups_[*i].shown;
        section_ = popups_[*i].section;
        // Its image, or the one before it still up (client.dll 0x10175104
        // sets the panel's only where the pop-up has one).
        if (!popups_[*i].background.empty()) {
            background_ = popups_[*i].background;
        }
        ++sections_[*section_].count;
    } else {
        current_.reset();
    }
}

std::vector<std::size_t> Wizard::shown_actions() const {
    std::vector<std::size_t> out;
    if (const Popup* p = current()) {
        for (std::size_t i = 0; i < p->actions.size(); ++i) {
            if (!p->actions[i].text.empty() && holds(p->actions[i].prereqs)) {
                out.push_back(i);
            }
        }
    }
    return out;
}

std::optional<std::size_t> Wizard::action_at(float x, float y) const {
    const std::vector<std::size_t> shown = shown_actions();
    for (auto it = shown.rbegin(); it != shown.rend(); ++it) {
        const Rect& r = current()->actions[*it].region;
        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) {
            return *it;
        }
    }
    return std::nullopt;
}

void Wizard::choose(std::size_t action, const std::vector<std::size_t>& ticked) {
    if (!current_ || action >= popups_[*current_].actions.size()) {
        return;
    }
    const Popup popup = popups_[*current_];
    std::string next = popup.actions[action].next;
    auto run = [&](const Action& a) {
        if (a.male) {
            gender_ = 1;
        }
        if (a.female) {
            gender_ = 0;
        }
        if (a.trait >= 0) {
            ++traits_[static_cast<std::size_t>(a.trait)].count;
        }
        if (!a.char_template.empty()) {
            clan_ = a.char_template;
        } else if (a.process_traits) {
            process_trait_choices(next);
        }
        if (a.check_box) {
            hide_help_ = true; // The only one: "Do not show help text."
        }
        reset_ = reset_ || a.reset_stats;
        cancel_ = cancel_ || a.cancel;
        if (a.end) {
            next.clear();
        }
    };
    run(popup.actions[action]);
    for (const std::size_t i : ticked) {
        if (i != action && i < popup.actions.size() && popup.actions[i].check_box) {
            run(popup.actions[i]);
        }
    }
    start(next);
}

std::pair<std::string, std::string> Wizard::picked_clans() const {
    auto name = [&](int i) { return i < 0 ? std::string() : clans_[static_cast<std::size_t>(i)].char_template; };
    return {name(picked_.first), name(picked_.second)};
}

} // namespace openbl::game
