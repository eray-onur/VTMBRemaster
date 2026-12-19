#pragma once

// Bartering's rules: what a vendor sells, and at what price (docs/UI.md#barter).

#include "openbl/sim/character.hpp"

#include <functional>
#include <string>
#include <vector>

namespace openbl::game {

// What a vendor sells at a story stage and vendor state (npc.StartBarter's
// arguments): its items from those stages on (vendors.txt), each once. An
// AmmoOnly one only if the player carries that class already (`carried`;
// none given: never), to sell its ammunition
// (CBaseCombatCharacter::SyncVendorInventory, vampire.dll 0x10323cc0).
std::vector<std::string> stock(const formats::Vendor& vendor, int stage, int vendor_state,
                               const std::function<bool(const std::string&)>& carried = {});

// Whether buying `item` from a vendor buys its ammunition: the character
// carries one already and it is not carried as a count (the Buy command,
// vampire.dll 0x100da355: a magazine of rounds, `ItemDef::magazine`, at
// GiveAmmo, in place of a second one). A gun only: anything else they
// carry gives nothing (GiveAmmo turns down a weapon without ammunition).
bool buys_ammo(const sim::Character& character, const std::string& item);

// Prices with the character's Haggle: the item's worth, or its magazine's
// ammo_worth (`ammo`: buys_ammo; 0x102573a0), times rules_tables.txt's
// Barter_Buy_Adjustment or Barter_Sell_Adjustment at Haggle - 1 (1.8 and
// 0.5 at the lowest Haggle, 1 at 10).
int buy_price(const sim::Character& character, const formats::ItemDef& item, bool ammo = false);
int sell_price(const sim::Character& character, const formats::ItemDef& item);

} // namespace openbl::game
