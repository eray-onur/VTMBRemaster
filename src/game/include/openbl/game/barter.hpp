#pragma once

// Bartering's rules: what a vendor sells, and at what price (docs/UI.md#barter).

#include "openbl/sim/character.hpp"

#include <string>
#include <vector>

namespace openbl::game {

// What a vendor sells at a story stage and vendor state (npc.StartBarter's
// arguments): its items that are not ammunition only, from those stages on
// (vendors.txt), each once.
std::vector<std::string> stock(const formats::Vendor& vendor, int stage, int vendor_state);

// Prices with the character's Haggle: the item's worth times
// rules_tables.txt's Barter_Buy_Adjustment or Barter_Sell_Adjustment at
// Haggle - 1 (1.8 and 0.5 at the lowest Haggle, 1 at 10).
int buy_price(const sim::Character& character, const formats::ItemDef& item);
int sell_price(const sim::Character& character, const formats::ItemDef& item);

} // namespace openbl::game
