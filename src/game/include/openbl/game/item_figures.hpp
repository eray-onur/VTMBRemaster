#pragma once

// A weapon's figures in the inventory's item window (VItemInfoUI,
// client.dll 0x10184bc0; docs/UI.md#inventory): yellow lines above its
// description, "Label ~ value".

#include "openbl/sim/character.hpp"

#include <string>
#include <vector>

namespace openbl::game {

// The lines for `item` (classname `name`) as `character` sees it: none for
// what is not a weapon (its items.txt type neither IsWeapon nor IsWielded)
// or for a gun shown as its ammunition. Its first activation's Dmg,
// SkillRequirement and BaseLethality give, for a gun (a Magazine block):
//   Damage ~  N                      (CVDmg_t::ToShortStr: " %d")
//   Ranged Combat Requirement ~ R
//   Damage Potential ~ (L + A) x N   (A: the Feat Adjustment below)
//   Lethality ~ L
//   Feat Adjustment ~ A              (Ranged_Combat less R)
//   Base Damage ~ N
//   Fire Rate ~ ...   Range ~ ...   Reload Speed ~ ...
// the last three by rules_tables.txt's Item_*_Str_Mapping (strings.txt's
// ItemFireRateStrs, ItemRangeStrs, ItemReloadStrs). A melee weapon has the
// same middle lines with Melee Combat Requirement (Close_Combat_Melee), or
// Brawl Combat Requirement (Close_Combat_Brawl) for the fists, and no
// Damage, Fire Rate, Range or Reload Speed. Labels are strings.txt's
// UIInfoStrs.
std::vector<std::string> weapon_figures(const sim::Character& character, const std::string& name,
                                        const formats::ItemDef& item);

// What the window says of the keyring in place of its description
// (client.dll 0x101855ec): UIInfoStrs' "Your keyring contains these keys:"
// and the keys' names, or its "No keys". (*OpenBL's:* in the names' order;
// the original's is the one they were found in.)
struct KeyringText {
    std::string heading, none;
    std::vector<std::string> keys;
};
KeyringText keyring_text(const sim::Character& character);

// The index a value maps to in an Item_*_Str_Mapping table: how many of its
// entries come below it (client.dll 0x10160280; whole numbers first, for
// Range and a single-round reload, 0x10160250).
int figure_index(const formats::RuleTable& table, float value, bool whole = false);

} // namespace openbl::game
