#include "openbl/sim/creation.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/advancement.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace openbl::sim {

const std::array<StatGroup, 6> kStatGroups = {{
    {Pool::Physical, "Physical", {"Strength", "Dexterity", "Stamina", nullptr}},
    {Pool::Social, "Social", {"Charisma", "Manipulation", "Appearance", nullptr}},
    {Pool::Mental, "Mental", {"Perception", "Intelligence", "Wits", nullptr}},
    {Pool::Talents, "Talents", {"Brawl", "Dodge", "Intimidation", "Subterfuge"}},
    {Pool::Skills, "Skills", {"Firearms", "Melee", "Security", "Stealth"}},
    {Pool::Knowledges, "Knowledges", {"Computer", "Finance", "Investigation", "Academics"}},
}};

bool hidden_on_sheet(const formats::StatDef& stat) {
    return std::atoi(std::string(formats::vdata_field(stat.fields, "Force_Ordering")).c_str()) != 0;
}

namespace {

constexpr const char* kPoolTables[] = {"Subpool_Physical", "Subpool_Social",     "Subpool_Mental",
                                       "Subpool_Talents",  "Subpool_Skills",     "Subpool_Knowledges",
                                       "Subpool_Disciplines"};

bool is_discipline(const Rules& rules, std::string_view stat) {
    for (const auto& category : rules.stats) {
        if (formats::iequals(category.key, "Disciplines")) {
            for (const auto& d : category.stats) {
                if (formats::iequals(d.internal_name, stat)) {
                    return !d.disabled;
                }
            }
        }
    }
    return false;
}

} // namespace

std::string template_field(const Rules& rules, const std::string& name, std::string_view key) {
    const auto t = formats::resolve_char_template(rules.templates, name);
    for (const auto* fields : {&t.general, &t.attributes}) {
        if (const std::string_view v = formats::vdata_field(*fields, key); !v.empty()) {
            return std::string(v);
        }
    }
    return {};
}

bool dependency_holds(const Character& character, std::string_view dependency) {
    if (dependency.empty()) {
        return true;
    }
    std::istringstream in{std::string(dependency)};
    std::string stat, op, value;
    in >> stat >> op >> value;
    const Rules& rules = character.rules();
    const formats::StatDef* s = rules.stat(stat);
    if (!s) {
        return false;
    }
    std::optional<int> want;
    if (!value.empty() && (std::isdigit(static_cast<unsigned char>(value[0])) || value[0] == '-')) {
        want = std::atoi(value.c_str());
    } else if (rules.stat(value)) {
        want = character.current(value); // Another stat: "Health < Max_Health".
    } else {
        want = rules.value_of_name(*s, value);
        // Clan's names come from a function (its NameFunc, ClanNameFunc),
        // not a table: "Clan != Toreador".
        if (!want && formats::iequals(s->internal_name, "Clan")) {
            want = rules.clan_number(value);
        }
    }
    if (!want) {
        return false;
    }
    const int have = character.current(stat);
    return op == "==" ? have == *want
           : op == "!=" ? have != *want
           : op == "<"  ? have < *want
           : op == "<=" ? have <= *want
           : op == ">"  ? have > *want
           : op == ">=" ? have >= *want
                        : false;
}

std::optional<Pool> pool_of(const Character& character, std::string_view stat) {
    for (const StatGroup& g : kStatGroups) {
        for (const char* s : g.stats) {
            if (s && formats::iequals(s, stat)) {
                return g.pool;
            }
        }
    }
    if (const formats::StatDef* d = character.rules().stat(stat); d && hidden_on_sheet(*d)) {
        return std::nullopt;
    }
    if (is_discipline(character.rules(), stat) && character.current(stat) >= 0) {
        return Pool::Disciplines;
    }
    return std::nullopt;
}

Creation::Creation(const Rules& rules, std::string template_name, int gender)
    : rules_(&rules), template_(std::move(template_name)),
      character_(Character::from_template(rules, template_, gender)), start_(character_) {
    reset();
}

void Creation::set_template(std::string template_name, int gender) {
    template_ = std::move(template_name);
    start_ = Character::from_template(*rules_, template_, gender);
    reset();
}

void Creation::set_history(int index) {
    start_.set_history(start_.history_allowed(index) ? index : -1);
    reset();
}

void Creation::set_autolevel(bool on) {
    autolevel_ = on;
    autolevel_template_ = on ? default_autolevel_template(character_).value_or(-1) : -1;
}

void Creation::accept_autolevel(Character& made) const {
    if (made.current("AutoLevel_Template") == autolevel_template_) {
        return;
    }
    made.set("AutoLevel_Template", autolevel_template_);
    sim::auto_level(made);
}

int Creation::points_left() const {
    int left = 0;
    for (const int p : points_) {
        left += p;
    }
    return left;
}

void Creation::spend_rest() {
    for (int& p : points_) {
        spent_ += p;
        p = 0;
    }
    wizard_spent_ = true;
}

void Creation::reset() {
    character_ = start_;
    spent_ = 0;
    wizard_spent_ = false;
    const int clan = character_.current("Clan");
    for (std::size_t p = 0; p < kPoolCount; ++p) {
        points_[p] = static_cast<int>(rules_->table(kPoolTables[p], clan, 0.0f));
    }
    // The orders' first, second and third groups (client.dll: Kindred take
    // the Subpool_*_Primary_Secondary_Tertiary tables, others the _Kine ones).
    const bool kindred = template_field(*rules_, template_, "Kindred") != "0";
    auto add = [&](const char* order_stat, const char* lookups, const char* pools, std::size_t first_group) {
        const formats::StatDef* s = rules_->stat(order_stat);
        if (!s) {
            return;
        }
        const auto look = s->tables.find(lookups);
        const auto pool = s->tables.find(std::string(pools) + (kindred ? "" : "_Kine"));
        if (look == s->tables.end() || pool == s->tables.end() || look->second.empty()) {
            return;
        }
        const int order = character_.current(order_stat);
        for (std::size_t rank = 0; rank < 3 && rank < pool->second.size(); ++rank) {
            const std::size_t at = std::min(static_cast<std::size_t>(std::max(order, 0)) * 3 + rank, look->second.size() - 1);
            const auto group = static_cast<std::size_t>(std::clamp(look->second[at], 0, 2));
            points_[first_group + group] += pool->second[rank];
        }
    };
    add("Attrib_Order", "Attribute_Order_Lookups", "Subpool_Attribute_Primary_Secondary_Tertiary", 0);
    add("Ability_Order", "Ability_Order_Lookups", "Subpool_Ability_Primary_Secondary_Tertiary", 3);
}

bool Creation::raise(std::string_view stat) {
    const auto pool = pool_of(character_, stat);
    const formats::StatDef* def = rules_->stat(stat);
    if (!pool || !def || points_[static_cast<std::size_t>(*pool)] <= 0) {
        return false;
    }
    const int now = character_.current(stat);
    if (now >= std::min(def->max, 5)) {
        return false; // The sheet's five dots.
    }
    character_.set(stat, now + 1);
    --points_[static_cast<std::size_t>(*pool)];
    ++spent_;
    return true;
}

bool Creation::lower(std::string_view stat) {
    const auto pool = pool_of(character_, stat);
    const int now = character_.current(stat);
    if (!pool || now <= start_.current(stat)) {
        return false;
    }
    character_.set(stat, now - 1);
    ++points_[static_cast<std::size_t>(*pool)];
    --spent_;
    return true;
}

const formats::LevelingTemplate* Creation::chargen_template() const {
    const std::string name = template_field(*rules_, template_, "CharGen_AutoLevel_Template");
    for (const auto& t : rules_->leveling) {
        if (!name.empty() && formats::iequals(t.internal_name, name)) {
            return &t;
        }
    }
    return nullptr;
}

void Creation::auto_level(const formats::LevelingTemplate& levels) {
    for (const auto& step : levels.steps) {
        if (!dependency_holds(character_, step.dependency)) {
            continue;
        }
        for (const auto& [stat, value] : step.level) {
            const int target = std::atoi(value.c_str());
            while (character_.current(stat) < target) {
                if (!raise(stat)) {
                    return; // It waits for points it does not have.
                }
            }
        }
    }
}

} // namespace openbl::sim
