#include "openbl/sim/advancement.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/creation.hpp"

#include <cctype>
#include <cstdlib>
#include <vector>

namespace openbl::sim {

namespace {

// The cost of a stat that cannot be bought (CVStatSubCost_t returns 10000;
// the stat's kind not being buyable, 30000).
constexpr int kUnbuyable = 10000;

// One cost formula at a rating, as CVStatSubCost_t::Parse and GetCostToBuy
// read it: "Current_Rating * N" (N times the rating), "Table: a, b, ..."
// (the rating's entry), or a number. nullopt if empty.
std::optional<int> sub_cost(const std::string& formula, int rating) {
    if (formula.empty()) {
        return std::nullopt;
    }
    if (const auto at = formula.find("Current_Rating"); at != std::string::npos) {
        // The factor: the first number after it.
        std::size_t i = at + 14;
        while (i < formula.size() && !std::isdigit(static_cast<unsigned char>(formula[i]))) {
            ++i;
        }
        return std::atoi(formula.c_str() + i) * rating;
    }
    if (formula.starts_with("Table:")) {
        std::vector<int> table;
        for (std::size_t i = 6; i <= formula.size();) {
            const std::size_t comma = std::min(formula.find(',', i), formula.size());
            table.push_back(std::atoi(formula.c_str() + i));
            i = comma + 1;
        }
        if (rating < 0 || static_cast<std::size_t>(rating) >= table.size()) {
            return kUnbuyable;
        }
        return table[static_cast<std::size_t>(rating)];
    }
    return std::atoi(formula.c_str());
}

} // namespace

std::optional<int> experience_cost(const Character& character, std::string_view stat) {
    const Rules& rules = character.rules();
    const auto value = character.stat(stat);
    for (const auto& category : rules.stats) {
        for (const auto& def : category.stats) {
            if (!formats::iequals(def.internal_name, stat)) {
                continue;
            }
            // The kinds that can be bought: CVStat's attributes, abilities and
            // disciplines (others cost 30000).
            const bool attribute = formats::iequals(category.key, "Attributes");
            if (!attribute && !formats::iequals(category.key, "Abilities") &&
                !formats::iequals(category.key, "Disciplines")) {
                return std::nullopt;
            }
            // From the base rating, up to the stat's maximum. (A discipline at
            // -1 is one the character does not have.)
            const int rating = value ? value->base : def.default_value;
            if (rating < 0 || rating >= def.max) {
                return std::nullopt;
            }
            // The stat's own costs, else the category's; New and Raise each
            // stand in for the other when missing (CVStatCost_t::Load).
            std::string new_cost = def.raise_cost.empty() ? category.new_cost : def.raise_cost;
            std::string raise_cost = def.raise_cost.empty() ? category.raise_cost : def.raise_cost;
            if (new_cost.empty()) {
                new_cost = raise_cost;
            }
            if (raise_cost.empty()) {
                raise_cost = new_cost;
            }
            // Attributes always pay Raise; the others New from nothing.
            const auto cost = sub_cost(!attribute && rating <= 0 ? new_cost : raise_cost, rating);
            if (!cost || *cost >= kUnbuyable) {
                return std::nullopt;
            }
            return *cost;
        }
    }
    return std::nullopt;
}

std::optional<int> default_autolevel_template(const Character& character) {
    const Rules& rules = character.rules();
    const std::string clan(clan_name(character.current("Clan")));
    const std::string name = template_field(rules, "Player_" + clan, "Default_AutoLevel_Template");
    for (std::size_t i = 0; i < rules.leveling.size(); ++i) {
        if (!name.empty() && formats::iequals(rules.leveling[i].internal_name, name)) {
            return static_cast<int>(i);
        }
    }
    return std::nullopt;
}

int spend_experience(Character& character, const formats::LevelingTemplate& levels) {
    int bought = 0;
    for (const auto& step : levels.steps) {
        if (!dependency_holds(character, step.dependency)) {
            continue;
        }
        for (const auto& [stat, value] : step.level) {
            const int target = std::atoi(value.c_str());
            while (character.stat(stat) && character.stat(stat)->base < target) {
                const auto cost = experience_cost(character, stat);
                const formats::StatDef* def = character.rules().stat(stat);
                if (!cost && def && character.stat(stat)->base >= def->max) {
                    break; // As high as it goes.
                }
                if (!cost || character.current("Experience") < *cost) {
                    return bought; // It waits for experience it does not have.
                }
                character.add("Experience", -*cost);
                character.add(stat, 1);
                ++bought;
            }
        }
    }
    return bought;
}

int auto_level(Character& character) {
    const int index = character.current("AutoLevel_Template");
    const auto& templates = character.rules().leveling;
    if (index < 0 || static_cast<std::size_t>(index) >= templates.size()) {
        return 0;
    }
    return spend_experience(character, templates[static_cast<std::size_t>(index)]);
}

bool Advancement::raise(std::string_view stat) {
    if (!pool_of(*character_, stat)) {
        return false; // Not on the sheet.
    }
    const auto cost = experience_cost(*character_, stat);
    if (!cost || character_->current("Experience") < *cost) {
        return false;
    }
    character_->add("Experience", -*cost);
    character_->add(stat, 1);
    ++raised_[std::string(stat)];
    return true;
}

bool Advancement::lower(std::string_view stat) {
    const auto it = raised_.find(stat);
    if (it == raised_.end() || it->second <= 0) {
        return false;
    }
    character_->add(stat, -1);
    // What the dot cost, from the rating below it.
    character_->add("Experience", experience_cost(*character_, stat).value_or(0));
    if (--it->second == 0) {
        raised_.erase(it);
    }
    return true;
}

int Advancement::raised(std::string_view stat) const {
    const auto it = raised_.find(stat);
    return it == raised_.end() ? 0 : it->second;
}

void Advancement::cancel() {
    while (!raised_.empty()) {
        const std::string stat = raised_.begin()->first;
        lower(stat);
    }
}

void Advancement::set_autolevel(bool on) {
    autolevel = on;
    const int target = on ? default_autolevel_template(*character_).value_or(-1) : -1;
    if (character_->current("AutoLevel_Template") == target) {
        return;
    }
    // "vautolvl <target> -1": set to each in turn, levelling each time.
    character_->set("AutoLevel_Template", target);
    auto_level(*character_);
    character_->set("AutoLevel_Template", -1);
}

void Advancement::accept() {
    raised_.clear();
    if (autolevel == (character_->current("AutoLevel_Template") >= 0)) {
        return;
    }
    const auto index = autolevel ? default_autolevel_template(*character_) : std::nullopt;
    character_->set("AutoLevel_Template", index.value_or(-1));
    auto_level(*character_);
}

namespace {

// The stat a book raises, by its upgrade_ability (the stat's name, any case).
const formats::StatDef* book_stat(const Character& c, const formats::ItemDef& book) {
    return book.upgrade_ability.empty() ? nullptr : c.rules().stat(book.upgrade_ability);
}

} // namespace

bool can_read_book(const Character& c, const formats::ItemDef& book) {
    const formats::StatDef* stat = book_stat(c, book);
    if (!stat || c.trait("Research").value_or(0) < book.knowledge_min) {
        return false;
    }
    const int rating = c.current(stat->internal_name);
    if (formats::iequals(book.grade, "low")) {
        return rating < 2;
    }
    if (formats::iequals(book.grade, "mid")) {
        return rating == 2 || rating == 3;
    }
    if (formats::iequals(book.grade, "high")) {
        return rating == 4;
    }
    return false;
}

bool read_book(Character& c, std::string_view item, std::string* raised) {
    const auto def = c.rules().item_defs.find(item);
    const auto had = c.items.find(std::string(item));
    if (def == c.rules().item_defs.end() || had == c.items.end() || had->second <= 0 || !can_read_book(c, def->second)) {
        return false;
    }
    const formats::StatDef* stat = book_stat(c, def->second);
    c.add(stat->internal_name, 1);
    if (raised) {
        *raised = stat->internal_name;
    }
    if (--had->second <= 0) {
        c.items.erase(had);
    }
    return true;
}

} // namespace openbl::sim
