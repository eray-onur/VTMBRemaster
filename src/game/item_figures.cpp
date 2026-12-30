#include "openbl/game/item_figures.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace openbl::game {

namespace {

std::string name_of(const sim::Rules& rules, std::string_view table, std::size_t index, std::string_view fallback) {
    const auto t = rules.name_tables.find(std::string(table));
    return t != rules.name_tables.end() && index < t->second.size() ? t->second[index] : std::string(fallback);
}

const formats::RuleTable* rule_table(const sim::Rules& rules, std::string_view name) {
    for (const auto& t : rules.tables) {
        if (formats::iequals(t.internal_name, name)) {
            return &t;
        }
    }
    return nullptr;
}

int field_int(const formats::VdataFields& fields, std::string_view key, int fallback) {
    const std::string_view v = formats::vdata_field(fields, key);
    return v.empty() ? fallback : std::atoi(std::string(v).c_str());
}

// A word of strings.txt's table by a mapping's index (the last past its end).
std::string mapped(const sim::Rules& rules, std::string_view mapping, std::string_view names, float value, bool whole) {
    const formats::RuleTable* table = rule_table(rules, mapping);
    const auto t = rules.name_tables.find(std::string(names));
    if (!table || t == rules.name_tables.end() || t->second.empty()) {
        return {};
    }
    const int i = figure_index(*table, value, whole);
    return t->second[std::min(static_cast<std::size_t>(i), t->second.size() - 1)];
}

} // namespace

int figure_index(const formats::RuleTable& table, float value, bool whole) {
    int i = 0;
    for (const float entry : table.values) {
        // (0x10160250 rounds each entry to a whole number, _ftol.)
        if (whole ? static_cast<int>(value) <= static_cast<int>(entry) : value <= entry) {
            break;
        }
        ++i;
    }
    return i;
}

std::vector<std::string> weapon_figures(const sim::Character& character, const std::string& name,
                                        const formats::ItemDef& item) {
    const sim::Rules& rules = character.rules();
    // Its item type's IsWeapon and IsWielded (the type table's flags 1 and
    // 4, 0x10184e29).
    bool weapon = false;
    const std::string type = item.type.substr(0, item.type.find(' '));
    for (const auto& t : rules.items.item_types) {
        if (formats::iequals(t.internal_name, type)) {
            weapon = t.is_weapon && t.is_wielded;
        }
    }
    if (!weapon || item.activations.empty()) {
        return {};
    }
    const formats::VdataFields& a = item.activations[item.primary()];
    // Its Dmg: "<dice> <kind> <feat> <names...>", or a stat first
    // ("Strength 1 Aggravated ..."), which ToShortStr names before the dice.
    std::string stat;
    int dice = 0;
    {
        const std::string dmg(formats::vdata_field(a, "Dmg"));
        const std::size_t end = dmg.find_first_of(" \t");
        const std::string first = dmg.substr(0, end);
        if (!first.empty() && !(std::isdigit(static_cast<unsigned char>(first[0])) || first[0] == '-')) {
            stat = first;
            dice = end == std::string::npos ? 0 : std::atoi(dmg.c_str() + end);
        } else {
            dice = std::atoi(dmg.c_str());
        }
    }
    const int requirement = field_int(a, "SkillRequirement", 1);
    const int lethality = field_int(a, "BaseLethality", 5);
    const auto info = [&](std::size_t i, std::string_view fallback) { return name_of(rules, "UIInfoStrs", i, fallback); };
    const auto line = [](const std::string& label, const std::string& value) { return label + " ~ " + value; };

    std::vector<std::string> out;
    const bool gun = item.has_magazine;
    if (gun) {
        out.push_back(line(info(0, "Damage"), (stat.empty() ? " " : " " + stat + " ") + std::to_string(dice)));
        if (requirement < 0) {
            return out; // (Only the damage: 0x101850ae.)
        }
    }
    // The feat the window weighs it by (the feats' list: 9 Brawl, 10 Melee,
    // 11 Ranged), whatever its Dmg names. The original asks for item_w_fists
    // by name; OpenBL's: any weapon whose Dmg names Brawl, for mods' (the
    // fists are the only one of the game's a player's window shows; Bloodlines
    // Prelude II's client.dll is changed at 0x1018539c to do the same).
    const bool fists = formats::iequals(name, "item_w_fists") ||
                       std::string_view(formats::vdata_field(a, "Dmg")).find("Close_Combat_Brawl") !=
                           std::string_view::npos;
    const std::string feat = gun ? "Ranged_Combat" : fists ? "Close_Combat_Brawl" : "Close_Combat_Melee";
    const int adjustment = character.trait(feat).value_or(0) - requirement;
    out.push_back(line(gun ? info(7, "Ranged Combat Requirement") : fists ? info(14, "Brawl Combat Requirement")
                                                                          : info(8, "Melee Combat Requirement"),
                       std::to_string(requirement)));
    out.push_back(line(info(9, "Damage Potential"), std::to_string((lethality + adjustment) * dice)));
    out.push_back(line(info(10, "Lethality"), std::to_string(lethality)));
    out.push_back(line(info(11, "Feat Adjustment"), std::to_string(adjustment)));
    out.push_back(line(info(12, "Base Damage"), std::to_string(dice)));
    if (gun) {
        const std::string_view rate = formats::vdata_field(a, "Attack_Rate");
        out.push_back(line(info(1, "Fire Rate"), mapped(rules, "Item_FireRate_Str_Mapping", "ItemFireRateStrs",
                                                        static_cast<float>(std::atof(std::string(rate).c_str())), false)));
        out.push_back(line(info(2, "Range"), mapped(rules, "Item_Range_Str_Mapping", "ItemRangeStrs",
                                                    static_cast<float>(field_int(a, "Range", 0)), true)));
        // A gun loaded a round at a time: the first word (0x101852ed).
        out.push_back(line(info(3, "Reload Speed"),
                           item.reload_single ? mapped(rules, "Item_Reload_Str_Mapping", "ItemReloadStrs", 0, true)
                                              : mapped(rules, "Item_Reload_Str_Mapping", "ItemReloadStrs",
                                                       item.reload_time, false)));
    }
    return out;
}

KeyringText keyring_text(const sim::Character& character) {
    const sim::Rules& rules = character.rules();
    KeyringText out{name_of(rules, "UIInfoStrs", 5, "Your keyring contains these keys:"),
                    name_of(rules, "UIInfoStrs", 6, "No keys"),
                    {}};
    for (const std::string& key : character.keys_on_ring()) {
        const auto def = rules.item_defs.find(key);
        out.keys.push_back(def == rules.item_defs.end() || def->second.print_name.empty() ? key : def->second.print_name);
    }
    std::sort(out.keys.begin(), out.keys.end());
    return out;
}

} // namespace openbl::game
