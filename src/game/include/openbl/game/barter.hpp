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

// Whether `item` is in the vendor's vendors.txt list, at any stage (by its
// name alone: vampire.dll 0x10324190). What is listed never runs out.
bool listed(const formats::Vendor& vendor, std::string_view item);

// What the player sold the vendor (sim::Npc::sold_goods), one entry a
// unit. sell_to: whether the vendor takes one more `item` (its
// Inventory_Can_Insert, 0x100da736: a stackable one only while its stack
// is under its stack_limit; nothing is sold otherwise). bought_from: a unit
// of `item` bought from the vendor's goods; one sold to it goes only if it
// is not listed and stacks (0x100da3d1: the vendor's stack loses one; a
// gun or another single item sold to it stays, and is sold again and
// again, as is all that is listed).
// Whether the vendor buys `item` at all (CanSell, client.dll 0x1007d790):
// it is droppable, and its restrict_flags are none or share a bit with the
// vendor's (StartBarter's second argument).
bool buys(const formats::ItemDef& item, int vendor_restrict_flags);
bool sell_to(const sim::Rules& rules, const std::vector<std::string>& sold, std::string_view item);
void bought_from(const formats::Vendor& vendor, const sim::Rules& rules, std::vector<std::string>& sold,
                 std::string_view item);

// Whether buying `item` from a vendor buys its ammunition: the character
// carries one already and it is not carried as a count (the Buy command,
// vampire.dll 0x100da355: a magazine of rounds, `ItemDef::magazine`, at
// GiveAmmo, in place of a second one). A gun only: anything else they
// carry gives nothing (GiveAmmo turns down a weapon without ammunition).
bool buys_ammo(const sim::Character& character, const std::string& item);

// Prices with the character's Haggle, whole dollars, cut short. Buying
// (0x102573a0): the item's worth, or its magazine's ammo_worth (`ammo`:
// buys_ammo), times rules_tables.txt's Barter_Buy_Adjustment at Haggle - 1
// (1.8 at the lowest Haggle, 1 at 10). Selling (0x10257280): its player_sell
// times Barter_Sell_Adjustment (0.5 to 1).
int buy_price(const sim::Character& character, const formats::ItemDef& item, bool ammo = false);
int sell_price(const sim::Character& character, const formats::ItemDef& item);

} // namespace openbl::game
