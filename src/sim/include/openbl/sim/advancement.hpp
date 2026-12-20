#pragma once

// Spending experience on the character screen
// (docs/scripting/characters.md#experience): what raising a stat costs, as
// client.dll's CVStatCost_t works it out from stats.txt, and the raises made
// while the screen is open, which Accept keeps and Cancel undoes.

#include "openbl/sim/character.hpp"

#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace openbl::sim {

// The experience raising a stat by one costs, from its base rating: the
// stat's own Costs, else its category's. Attributes pay "Raise"
// ("Current_Rating * 4": four times the rating); abilities and disciplines
// pay "New" from 0 ("3", "10") and "Raise" above it. nullopt if it cannot be
// bought: not an attribute, ability or discipline, at its maximum, or a cost
// of 10000 (Clan, Gender, ...).
std::optional<int> experience_cost(const Character& character, std::string_view stat);

// AutoLevel (docs/scripting/characters.md#autolevel): the AutoLevel_Template
// stat holds a leveling template's index in Rules::leveling (-1: off), as
// vampire.dll's vautolvl sets it. The sheet's "Turn AutoLevel On" picks the
// clan's Default_AutoLevel_Template ("Brujah_Default").
std::optional<int> default_autolevel_template(const Character& character);
// Spends experience as a leveling template lists it: each Level, in order,
// buys its stat up to its value (a stat at its maximum counts as done),
// waiting at the first it cannot pay for. Returns the dots bought.
int spend_experience(Character& character, const formats::LevelingTemplate& levels);
// Spends it with the character's AutoLevel_Template, if any: vampire.dll does
// when vautolvl sets it and each time the player spawns (every map entered).
int auto_level(Character& character);

// The raises bought since the screen opened, made on the character itself
// (so experience awarded meanwhile is kept). Only stats the sheet shows can
// be raised: the attributes, abilities and the disciplines the character has.
class Advancement {
public:
    explicit Advancement(Character& character)
        : autolevel(character.current("AutoLevel_Template") >= 0), character_(&character) {}

    // The sheet's AutoLevel switch ("Turn AutoLevel On"/"Off").
    bool autolevel;
    // Flipping it (client.dll 0x10181bf0, in the game): at once, the
    // character levels once by the clan's Default_AutoLevel_Template
    // (turning it on) and its AutoLevel_Template is left -1 either way
    // ("vautolvl <template> -1", "vautolvl -1"), whatever Cancel does
    // after; Accept then sets the template the switch says.
    void set_autolevel(bool on);

    Character& character() { return *character_; }
    const Character& character() const { return *character_; }

    // Buys a dot with experience; false if it cannot be bought or paid for.
    bool raise(std::string_view stat);
    // Gives back a dot bought since this began, and what it cost.
    bool lower(std::string_view stat);
    // How many dots of a stat have been bought.
    int raised(std::string_view stat) const;
    // Undoes every raise (Cancel).
    void cancel();
    // Keeps the raises (Accept); if the switch differs from AutoLevel_Template,
    // sets it to the clan's default template or -1, and levels with it at
    // once (client.dll's "vautolvl %d", 0x10174217).
    void accept();

private:
    Character* character_;
    std::map<std::string, int, ILess> raised_;
};

// The research books (item_p_research_*: an item with upgrade_ability;
// docs/scripting/characters.md#research-books). The inventory offers Read
// (client.dll 0x1016f642) when the reader's Research (feat 4: Academics +
// Intelligence) is at least the book's knowledge_min and the skill's rating
// fits its grade: low below 2, mid 2 or 3, high 4; else Can't Read. Read
// (powerupability, vampire.dll 0x100dad50): the skill one higher
// (AbilityBonus, 0x103387a0: base and current, up to its most), the book
// used up, "Skill_Increased" on the infobar (its 25th message).
bool can_read_book(const Character& character, const formats::ItemDef& book);
// Reads it: true if it could; the skill raised is in `raised`.
bool read_book(Character& character, std::string_view item, std::string* raised = nullptr);

} // namespace openbl::sim
