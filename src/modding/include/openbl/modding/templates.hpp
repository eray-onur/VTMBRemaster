#pragma once

// New things for a mod, whole and ready to play: what each needs in every
// table it touches (docs/MOD_EDITOR.md#new-things). They start from one of the
// game's or the mod's own, and are then changed in the tables like the rest.
//
// All text here is UTF-8. An id is of letters, digits and '_', and no other
// thing's of its kind.

#include "openbl/modding/project.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace openbl::modding {

struct Choice {
    std::string id;   // As the tables name it.
    std::string name; // As shown.
    int worth = 0;    // An item's.
};

// What there is to choose from, with the mod as it stands.
struct TemplateChoices {
    std::vector<Choice> clans;       // Those characters can be of, by TemplateName.
    std::vector<Choice> disciplines; // Those a clan can have.
    std::vector<Choice> looks;       // Of them, used on oneself and with a picture for the HUD's orb.
    std::vector<Choice> powers;      // Aimed at others, by InternalName.
    std::vector<Choice> traits;      // What an effect can change.
    std::vector<Choice> stats;       // What a feat is worked out from.
    std::vector<Choice> items;
    std::vector<Choice> vendors;
    std::vector<Choice> questions; // What character creation asks about: Unarmed, Stealth, Social...
};
TemplateChoices template_choices(const ModProject& project);

struct TraitChange {
    std::string trait;
    int by = 1;
};

struct NewDiscipline {
    std::string id, name, help;
    bool aimed = false;
    // On oneself: how it looks and sounds, and what each level adds.
    std::string like = "Fortitude";
    int levels = 3; // 1 to 5.
    std::vector<TraitChange> changes;
    int seconds = 20, blood = 1;
    // At others: the power each level starts from.
    std::vector<std::string> powers;
    std::vector<std::string> clans; // Who starts with its first dot.
};

struct NewClan {
    std::string id, name, description;
    std::string like; // The clan whose bodies, starting equipment and so on it takes.
    std::vector<std::string> disciplines;
    std::vector<TraitChange> changes; // Its bonus and penalty.
    // The order of its Attributes (Physical, Social, Mental) and Abilities
    // (Talents, Skills, Knowledges), as the tables write it:
    // Physical_Mental_Social. Empty: the other clan's.
    std::string attributes, abilities;
    std::vector<std::string> questions; // The traits that lead to it, the first the most. Empty: none do.
};

struct NewHistory {
    std::string id, name, description;
    std::vector<std::string> clans; // Whose it is, by TemplateName; empty: everybody's.
    bool male = true, female = true;
    std::vector<TraitChange> changes;
    bool offer = true; // Also has character creation offer histories, which the game does not by itself.
};

struct NewFeat {
    std::string id, name, help;
    std::vector<std::string> stats;
    std::string group; // The sheet's: Combat, Covert, Mental or Soak; empty: not on it.
};

struct NewItem {
    std::string id, name, description;
    std::string like; // The item it starts from, by class: item_w_katana.
    int worth = 0;
    std::string vendor; // Who sells it from the start; empty: nobody.
};

struct NewQuest {
    struct State {
        std::string description;
        std::string type = "incomplete"; // Or success, failure.
        int experience = 0, money = 0;
    };
    std::string id, name;
    std::string region = "main"; // Or santamonica, downtown, hollywood, chinatown.
    std::vector<State> states;
};

struct Made {
    std::string name;               // Its name in the tables and scripts.
    std::vector<std::string> files; // Those changed; the one to look at first.
};
// Each adds one to the mod. Throw std::runtime_error, with nothing written, if
// an id cannot be one or is taken or something needed is missing.
Made add_discipline(ModProject& project, const NewDiscipline& what);
Made add_clan(ModProject& project, const NewClan& what);
Made add_history(ModProject& project, const NewHistory& what);
Made add_feat(ModProject& project, const NewFeat& what);
Made add_item(ModProject& project, const NewItem& what);
Made add_quest(ModProject& project, const NewQuest& what);

// An id for a thing of this name, with the mod's so that no other mod has it.
std::string suggested_id(const ModProject& project, std::string_view name);

} // namespace openbl::modding
