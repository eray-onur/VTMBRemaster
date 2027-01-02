# Combat areas, safe areas and Elysium

Every map is one of three kinds of place, shown by the icon over the health bar ([UI.md](../UI.md)). In a **combat** area the law and the Masquerade count for nothing. In a **safe** area ("Masquerade area") both do. In **Elysium** the player can neither fight nor use disciplines. Code: `openbl/sim/area.hpp`, and the program for what the player's hands do; tests: `tests/test_areas.cpp`. Read from `vampire.dll`, not seen running there, unless it says otherwise. Until 2027-01-01 OpenBL had only the icon, the Masquerade, the law, the price in Humanity and the thrown things of it: weapons and disciplines could be used anywhere.

## Which is which

`worldspawn`'s `safearea` (`CWorld`'s `m_nAreaType`, +0x49c): 0 or none is combat, 1 safe, 2 Elysium. `events_world`'s input `SetSafeArea` changes it.

- **Elysium as they start** (15 maps): `ch_fulab_1`, `ch_zhaos_1`, `hw_asphole_1`, `hw_jewelry_1`, `hw_vesuvius_1`, `hw_warrens_5`, `la_chantry_1`, `la_expipe_1`, `la_ventruetower_1`, `sm_apartment_1`, `sm_asylum_1`, `sp_endsequences_a` and `_b`, `sp_masquerade_1`, `sp_taxiride`.
- **Safe as they start** (20 maps): the hubs, the shops, the diner and the like. The other 66 are combat areas.
- **Changing partway, by the map:** `ch_dragon_1` (0, 1 and 2, by the lifts' doors), `ch_zhaos_1` (to 0, as the talk with Zhao begins), `hw_netcafe_1` and `hw_sinbin_1` (to 0), and `la_hub_1` (0 and 1, in Igor's corner).
- **By a script:** `ch_fulab_1` (to 0 once the Mandarin's trial begins, `startTest`), the temple before Ming Xiao (2 or 0, by whose side the player is on), the Sin Bin (to 1, Chastity dead).

**Three changes that do nothing in the shipped game.** `hw_luckystar_1` (to 2, with the Anarchs there), `sm_diner_1` (to 0, as its attack starts) and `sm_medical_1` (0 and 1, by the floor) send `SetSafeArea` to an `events_world` with `StartHidden` 1, and a hidden entity takes no input but `ScriptUnhide` ([maps.md](../formats/maps.md#hidden-entities)); `events_world` has no rule of its own against it (its table, `0x10496acc`, differs from `CBaseEntity`'s in its `Spawn` only, and the hiding comes after that). So these three stay safe areas, in OpenBL too. Nor do the scripts' changes at the diner and in Mercurio's flat (`mercurioDialog`, `mercurioDeath`), whose `events_world` are hidden as well. The Unofficial Patch and the Clan Quest Mod have `StartHidden` 0 on those of the Lucky Star, the diner and the clinic, and there the changes work.

The Unofficial Patch has 16 maps that are Elysium, the Clan Quest Mod 26.

## Coming to another kind

`0x10170750` runs as the player arrives on a map by a level change (`0x10170958`), and as `SetSafeArea` changes the value (`0x1023ddc9` to `0x1023decf`; setting the value it has does nothing). Code: `sim::area_changed`.

- **Elysium:** the weapon in hand is put away (`SelectItem item_w_unarmed`, `0x101816c0`), and every discipline in force ends (`0x10147a60`). It also ends what targeted powers have put on the player (`0x101e3c80`), their own Blood Shield and what others have cast on them.
- **Safe:** Celerity and Protean end (`0x10147a30` with 3 and 11, their places in `stats.txt`). The weapon stays.
- **Combat:** nothing.

**The line.** As a game starts, at each level change and as a saved game is loaded, `vampire.dll` sends a line that says where the player is (`0x1017faa0`): "You have entered a combat area.", "a safe area." or "elysium." (`infobartypes.txt`'s `Area_Type_Combat`, `_Safe`, `_Elysium`). While cops hunt the player or are on the alert for them it is "The cops are still looking for you." (`Area_Type_CopAlert`) in its place.

The three do not reach the player, nor do their sounds (`Interface/Infobar/Area_Type_Combat.wav` and the others). In recordings of the original no such line shows after the level changes and loads (into `sp_giovanni_1`, two in `trade_physics_onequest.mp4`, those of the prologue), though a line stays 12 seconds, and the sounds are not in their audio, where the quest log's are found plainly. Why is not known for certain; probably the message is sent before the client is in the game. OpenBL showed the lines, with their sounds, for some hours on 2027-01-01, and has neither since.

*OpenBL's, agreed:* the line about the cops shows, with its sound, at a level change and as a saved game is loaded. In the original it is sent at the same moment as the others, so it is taken not to show there; no recording has the case. Code: `sim::announce_cops`.

*OpenBL's:* a game saved in Elysium with a weapon in hand or a discipline on, which was possible before 2027-01-01, puts them away and ends them as it is loaded.

## What Elysium bars

- **Weapons.** None can be taken in hand (`Weapon_CanSwitchTo`, `0x1032db60`): not by the weapon menus, the wheel, a hot key, the inventory or a click with empty hands. A line, "Weapons not Allowed" (`Weapons_Not_Allowed`), says so. Only items whose type is `weapon_melee`, `weapon_firearm` or `weapon_thrown` are kept out (`0x102585c0`), the fists among them; the empty hands are not. H does nothing, and says nothing ([melee.md](melee.md#holstering)).
- **Disciplines.** Every one is refused, the blood powers too (`CanUseDiscipline`, `0x10182550`), with the line "Disciplines not Allowed" (`Disciplines_Not_Allowed`, `0x100d88ae`), and no blood is spent. The one exception is the blood buff while a lock is being picked.
- **Feeding.** The feed key does nothing (`0x10172914`). A feed that a seduction in conversation leads to goes on as ever.
- **Stealth kills.** None (`0x10167320`).
- **The frenzy.** The Beast is not tested there at all (`0x1023b570`), as with `events_world`'s `nofrenzyarea` ([frenzy.md](frenzy.md)). One who is already frenzying as the area changes is held back by none of the rules for the hands (`0x10175180`).

What else asks for the area: witnesses, the Masquerade and the law ([reactions.md](reactions.md)), the price of killing innocents ([reactions.md](reactions.md#humanity)), a monstrous face ([reactions.md](reactions.md)), and thrown things ([loose_things.md](loose_things.md)).

## A feed nobody sees begin

In a safe area or Elysium, a feed that begins with nobody looking stays unnoticed. As the teeth go in (`FeedBegin`, `0x1033a24e`), if no NPC but an animal has seen the player in the last 3 seconds, the original turns the AI of every NPC on the map off until the victim is let go (`FeedInterrupt`, `0x1033ae05`): they stand where they are and notice nothing.

*OpenBL's:* they go on with what they were doing, and only notice nothing of what the player does (`sim::feeds_unnoticed`, `Player::feeding_unnoticed`). What the player does once the victim is let go counts again, and a body left lying is found as ever.
