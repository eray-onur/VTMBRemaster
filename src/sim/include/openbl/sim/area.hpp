#pragma once

// The kind of place the player is in (docs/scripting/areas.md): worldspawn's
// safearea (CWorld's m_nAreaType, vampire.dll +0x49c), which the SetSafeArea
// input changes. What it means to the Masquerade and the law is
// openbl/sim/reactions.hpp's and openbl/sim/cops.hpp's; here is what it bars
// the player from.

#include <string_view>

namespace openbl::sim {

class World;

enum class AreaType { Combat = 0, Safe = 1, Elysium = 2 };

AreaType area_type(const World& world);
inline bool in_elysium(const World& world) { return area_type(world) == AreaType::Elysium; }

// The player has come to another kind of area, by a level change or as
// SetSafeArea changed this one's (0x10170750): in Elysium the weapon in hand
// is put away and every discipline in force ends; in a safe area Celerity and
// Protean end (stats.txt's 3 and 11).
void area_changed(World& world);
// As the player arrives on a map, the line that the cops are still looking for
// them (0x1017faa0). *OpenBL's, agreed:* it shows. The original sends it, or
// "You have entered a safe area." and the like, but on arrival no such line
// reaches the screen (docs/scripting/areas.md); those are left out.
void announce_cops(World& world);

// Elysium's rules for the player's hands (0x101681a0, as far as the area
// goes): no weapon is taken in hand (Weapon_CanSwitchTo, 0x1032db60), the
// feed key does nothing (0x10172914) and nobody is killed by stealth
// (0x10167320). Not for the Beast: whoever frenzies is never held back
// (0x10175180).
bool hands_barred(const World& world);
// Whether a weapon, its item_type `type`, is kept out of the player's hands
// here. The hidden ones (the empty hands, the claws) never are (0x102585c0).
bool weapon_barred(const World& world, std::string_view type);
// Whether using `discipline` is refused here (0x10182550): every one in
// Elysium, the blood powers too, but for Corpus Vampirus (the blood buff)
// while a lock is being picked.
bool discipline_barred(const World& world, std::string_view discipline);

// A feed in a safe area or in Elysium that nobody has noticed: the original
// turns all NPCs' AI off from the bite until the victim is let go, if none
// saw the player in the three seconds before (FeedBegin, 0x1033a24e;
// FeedInterrupt, 0x1033ae05). Whether it is so as the teeth go in.
bool feeds_unnoticed(const World& world);

} // namespace openbl::sim
