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

// The raises bought since the screen opened, made on the character itself
// (so experience awarded meanwhile is kept). Only stats the sheet shows can
// be raised: the attributes, abilities and the disciplines the character has.
class Advancement {
public:
    explicit Advancement(Character& character) : character_(&character) {}

    Character& character() { return *character_; }
    const Character& character() const { return *character_; }

    // Buys a dot with experience; false if it cannot be bought or paid for.
    bool raise(std::string_view stat);
    // Gives back a dot bought since this began, and what it cost.
    bool lower(std::string_view stat);
    // How many dots of a stat have been bought.
    int raised(std::string_view stat) const;
    // Undoes every raise (Cancel). Accept keeps them: the caller just ends it.
    void cancel();

private:
    Character* character_;
    std::map<std::string, int, ILess> raised_;
};

} // namespace openbl::sim
