#pragma once

// A small set of character rules for tests: a few stats of each kind, one
// clan template, a starting kit, a quest and an experience award.

#include "openbl/sim/character.hpp"

namespace openbl::test {

inline formats::StatDef stat_def(std::string internal_name, int default_value, int min, int max,
                                 std::string name_mapping = {}) {
    formats::StatDef s;
    s.internal_name = std::move(internal_name);
    s.default_value = default_value;
    s.min = min;
    s.max = max;
    s.name_mapping = std::move(name_mapping);
    return s;
}

inline sim::Rules character_rules() {
    sim::Rules r;
    formats::StatCategory attributes;
    attributes.key = "Attributes";
    attributes.stats = {stat_def("Attrib_Order", 0, 0, 6, "AttributeOrder"),
                        stat_def("Strength", 1, 0, 5),
                        stat_def("Clan", 0, 0, 0),
                        stat_def("Gender", 1, 0, 1, "Gender"),
                        stat_def("BloodPool", 10, 0, 15), // As stats.txt has them.
                        stat_def("BloodPool_Max", 10, 0, 15),
                        stat_def("Health", 0, 0, 0),
                        stat_def("Humanity", 7, 0, 10),
                        stat_def("Masquerade", 0, 0, 5),
                        stat_def("Starting_Equipment", 0, 0, 0),
                        stat_def("Experience", 0, 0, 0)};
    formats::StatCategory abilities;
    abilities.key = "Abilities";
    abilities.stats = {stat_def("Stealth", 0, 0, 5), stat_def("Computer", 0, 0, 5)};
    formats::StatCategory disciplines;
    disciplines.key = "Disciplines";
    disciplines.stats = {stat_def("Auspex", 0, 0, 5), stat_def("Obfuscate", 0, 0, 5)};
    r.stats = {attributes, abilities, disciplines};

    formats::CharTemplate t;
    t.template_name = "Player_Malkavian";
    t.general = {{"Clan", "Malkavian"}};
    t.attributes = {{"Attrib_Order", "Mental_Social_Physical"},
                    {"Strength", "2"},
                    {"BloodPool", "8"},
                    {"Starting_Equipment", "Player_Kindred"},
                    {"CharGen_AutoLevel_Template", "Malkavian_CharGen"}};
    t.disciplines = {{"Auspex", "1"}};
    r.templates = {t};
    r.name_tables["AttributeOrder"] = {"Physical_Social_Mental", "Physical_Mental_Social", "Social_Physical_Mental",
                                       "Social_Mental_Physical", "Mental_Social_Physical", "Mental_Physical_Social"};
    r.name_tables["Gender"] = {"Female", "Male"};

    formats::StartingEquipment none, kindred;
    none.internal_name = "Default";
    kindred.internal_name = "Player_Kindred";
    kindred.money = 5;
    kindred.items = {"item_w_fists", "item_g_wallet"};
    r.items.starting_equipment = {none, kindred};
    r.item_names = {"item_w_fists", "item_g_wallet", "item_k_key", "item_w_thirtyeight"};

    formats::Quest quest;
    quest.title = "Knox";
    quest.states = {{1, "Asked.", "incomplete", "Carson01", 0, ""},
                    {2, "Done.", "success", "4001", 100, "G.KnoxDone = 1"}};
    r.quests = {quest};
    // In hundredths, as the table writes them: 3 and 2 points, and 1 over each.
    r.experience.rows = {{"Carson01", "Found Carson", 301}, {"Museum04", "Museum", 201}};
    return r;
}

} // namespace openbl::test
