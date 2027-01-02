# Containers

Chests, lockers, safes and pedestals: `item_container` (1 in the maps), `item_container_animated` (70) and `item_container_one_item_filtered` (4, the temple's idol pedestals). Code: `Container` in `src/sim/usables.cpp`, the loot screen in `ui::Inventory` (`open_loot`); tests: `tests/test_sim.cpp` ("Containers integration ..."). The original's is `vampire.dll`'s `CItemContainer` (`0x10207f80` on: its fields) and its kinds; the loot screen is the barter screen, driven by the same server command (`0x100da230`: `Buy`, `Sell`, `Take`, `Give` and an item's index).

**What it holds:** `equip0` to `equip11`, items' classnames (49 containers hold something; mostly shotguns, .38s and crossbows). Scripts add with `SpawnItemInContainer` (an item's classname) and empty with `DeleteItems`. `AddEntityToContainer` moves in the items the parameter names (`InputAddEntityToContainer`, `vampire.dll` `0x10208e50`: each named item not already held goes in through the container's add-item slot). Two maps use it: the haven's desk drawer gets its $100 envelope (`starting_money`) from a `logic_auto` as `sm_pawnshop_1` loads, and the Hollywood change machine gets its money. Money moved in keeps its amount, and taking it gives the cash as picking it up would.

**Its lock:** an `item_container_lock` parented to it ([locks.md](locks.md); `m_hLockEnt`, 21 in the maps). While the lock holds, using the container uses the lock (picking it, or its key); the maps often kill the lock on its `OnSkillSuccess`. **The lock is never drawn**: its spawn (`CItemContainerLock`, `0x102264f0`) sets `EF_NODRAW` (`m_fEffects |= 0x40`), and its `ScriptUnhide` (`CBaseEntity`'s, `0x100a8990`) only undoes a `ScriptHide`, putting back the effects saved then, `EF_NODRAW` with them. All 21 name `padlock1.mdl`, which the original keeps only for its `camera_position` and `camera_target` attachments, where picking places the camera and the player; no map sends one `Unhide`. So the Sin Bin's change machine, the tutorial's safe and the temple's lockers show no padlock. OpenBL drew it until 2026-12-15 (`Entity::drawn`).

**Opening it:** its `soundgroup`'s `open` (`usable/openable/<group>/open.wav`: `metal_file_cabinet`, `wooden_chest`, `metal_chest`), `OnUseBegin`, and the loot screen: the inventory with the container's items in the right-hand column under `hud/barter_loot/bart_icon_loot`, and the first button `Take` for its items or `Give` for the player's (`strings.txt`'s `UIBarterActionStrs`; items that cannot be dropped cannot be given). Taking fires `OnItemRemove`, giving `OnItemInsert` (the pedestals run `RemoveIdol` and `InsertIdol`); a one-item container takes one only. Closing the screen: its `close` sound and `OnUseEnd`. Its use icon is the map's (`use_icon` 6, Lootable). What it holds is kept in OpenBL's saves.

**Scripts ask it as they ask a character:** `CItemContainer` is a `CBaseCombatCharacter`, so `HasItem(item)` and `RemoveItem(item)` ([characters.md](characters.md)) work on one, without firing its outputs. The temple's pedestals live by it: `InsertIdol` (`temple.py`) asks its pedestal which idol it holds, sets it on top and marks it as placed if it is the pedestal's own; a wrong one can be placed too, and taken back. With all four in their places, the middle of the room leads on to Ming Xiao. Until 2027-01-01 OpenBL's containers had neither, so no idol ever counted. Test: `tests/test_script.cpp`.

**Money:** `item_m_money_clip` and `item_m_money_envelope` lying about are cash: picking one up adds its `starting_money` (`m_iCashAmount`) to the player's money, with `Money_Gained`, rather than an item.

**Solid:** every container blocks the way by its model's `.phy` (`CItemContainer::Spawn`, `0x10209350`, sets `SOLID_VPHYSICS` whatever the map's `solid` key says; of the 13 with one, 7 say 0, 5 say 6 and 1 says 2), as the static props do (`World::load_prop_collision`): the player stands on a crate, shots stop at it.

**Its lid:** the animated kind plays its model's `open` sequence as its loot screen opens and `close` as it closes (`CItemContainerAnimated`'s, `0x10209df0` and `0x10209e10`), each held at its end (`Entity::animation`). The labels are matched without case (the trunks' `Open`, `Close`); a model without one plays its first sequence instead (`0x10209e30` prints `%s no sequence named:%s`): the steel desk drawers name theirs `closed`, so they snap shut. Opening a locked container goes to its lock and moves nothing.

## Breaking them

A container spawned with `health` above 0 takes damage (`m_takedamage`, and the breakables' flag `0x20000000`, `0x10209605`): only two in the maps, the Sin Bin's change machine (50, `changemachine_damaged.mdl`) and the haven's mailbox (5, no damaged model). Each blow or shot takes its points (a `CVDmg_t`'s, as physics props take them: [physics.md](physics.md#damage)) off its health whole (`OnTakeDamage`, `0x10209c50`), and at none left it breaks (`0x10209b20`): its `dmgmodel` becomes its model (one without keeps its own; the original warns `Broken container %s has an invalid break model!`), its lock is removed whether it held or not (`m_hLockEnt`), `OnBreak` fires (no map connects one), and it takes no more damage. It is still a container: open to anyone now, its lock gone (picking the change machine's hopper is Lockpicking 6). What reaches it: the player's melee swings (`MeleeSwingStep` gathers characters and breakables with the mask `0x22102080`; the program tests the box about its shape, `World::prop_box`, against each strike's box: [melee.md](melee.md#what-a-swing-strikes)), shots that meet its shape, and explosions that may hurt breakables (`damage_breakables`). Code: `Container::take_damage` in `src/sim/usables.cpp`; test: "Containers integration: solid; the change machine breaks open; ..." in `tests/test_sim.cpp`. Saves keep its health and that it broke. *OpenBL's:* its collision stays the whole model's (the original remakes its physics from the damaged model).

## Guns and their rounds

A gun carries the rounds in it from wherever it is (vampire.dll; code: `Character::take_gun`, `World::take_loot`, `World::drop_item`; test: "Guns integration" in `tests/test_sim.cpp`):

- **Spawned** (lying in a map, or in a container's `equip`), it is full: `CBaseCombatWeapon::Spawn` (`0x10250ce0`) fills its magazine to the `Magazine` block's `Size`.
- **Dropped by an NPC** that dies, it holds `RandomInt(1, Dropped_Ammo)` rounds (`CBaseCombatCharacter::Weapon_Drop`, `0x1032ce40`, for `FL_NPC`): the .38 1 to 3, the Ithaca 1 to 6, the Glock 1 to 18. OpenBL keeps them on the item lying there (its `rounds` key).
- **Given to an NPC**, it is loaded with `Default_Size`, at least 1 (`Inventory_Insert`, `0x10334e70`, for NPCs only): a body's gun it kept (`cantdropweapons`) holds that (*OpenBL's:* what the NPC fired since is not counted).

The player takes a gun by picking it up or with the loot screen's `Take` (both are the same pickup, `0x10173f90`). One they do not have joins their inventory with its rounds in its magazine (`Character::magazines`). One they have already gives its rounds to their ammunition for it instead (`Weapon_EquipAmmoOnly`, `0x1032d6e0`, through `GiveAmmo`, `0x10334180`), up to the most they may carry: `cfg/skill1.cfg`'s cvar for its `Ammo_Type` (the game runs `exec skill%d.cfg` at skill 1; vampire.dll's ammunition table, `0x10355810`, names each type's cvar: `sk_max_thirtyeight_round` 128, `sk_max_glock_17c_round` 360, `sk_max_remington_round` 20, ...; `Rules::ammo_caps`). The gun goes once all its rounds were taken; on the floor, what did not fit stays in it where it lies. `GiveAmmo` asks for `weapons/misc/ammo_pickup.wav`, a file the shipped game lacks (a mod's would play). Weapons carried as a count (`is_stackable`: blood packs) stack instead, and the throwing star's `ThrowingStar` is in no table (`vampire.dll` registers `sk_max_throwing_star`, at `0x10354cb8`, but no type uses it; OpenBL, building the cut star, carries its 10: [melee.md](melee.md#throwing-stars)). *OpenBL's:* from a loot screen, what did not fit stays in the gun laid at the player's feet (the original takes it out of the container before its pickup turns it down; where it ends up was not traced); and the ammunition is counted by the gun's class (`Character::ammo`), not by its `Ammo_Type` as the original counts it, so two guns of one ammunition (the crossbows, the Remingtons) count apart.

Not yet: `lootable_type` (3 or 4, not read).

## Bodies

A body holds nothing and cannot be opened. Test: "Bodies integration" in `tests/test_sim.cpp`.

- **As an NPC dies**, `CBaseCombatCharacter::Event_Killed` (`0x1032b9b0`, the call at `0x1032ba46`) drops one thing: the weapon in its hand (`m_hActiveWeapon`), through `Weapon_Drop` (`0x1032ce40`). That refuses for an NPC with `cantdropweapons` (`+0x1589`; on for 180 of the 515 entities with the key, makers included, mostly with knives, crossbows, zombies' fists and katanas) and for a weapon that is not droppable (`0x102577e0`). See [melee.md](melee.md#dropped-weapons).
- **What else it carried is gone**: its `alternateequipment` (195 entities name one, makers included, mostly batons, bare hands and knives; 141 say 0, none) and a weapon it may not drop. `Weapon_Drop_All` (`0x1032d2e0`) is called by a task alone (`0x102a5311`, `TASK_DROP_ALL_WEAPONS`), not by a death.
- **No way to open one.** The loot screen is begun by `BarterBegin` (`0x103411c0`) with its loot flag, and only `CItemContainer` calls it so (`0x10208d6e`, `0x10208fd7`, `0x1020916c`, `0x102091e5`); its other caller, the `BarterBegin` input (`0x1034132d`), and the scripts' (`0x101994b3`) begin a shop's. NPCs do have `lootable_type` 2 (`+0x158c`), but it only tells the loot screen its picture. The tutorial's sign, `tutorial_popup_containers1.txt`, speaks of containers alone.

Until 2026-12-24 OpenBL let the player loot bodies for the weapons they kept, on a reading of `lootable_type` that the code does not bear out. In saves from before, a body's `loot` is passed over.

Carrying bodies was cut: the `CarryBody` use icon is the first in `client.dll`'s table ([UI.md](../UI.md#use-icons)), but no map entity names it and vampire.dll never asks for it.

The one-item kind's filter: `item_container_one_item_filtered` does nothing but set its `lootable_type` to 5 (its class, `0x10209ef0`); there is no filter on what goes in, only the one item.

## Stacks

Some items are carried as a count: `is_stackable` 1 in the item's file, with a `stack_limit` (10 if not given). There are 13:
- blood packs and the blue blood packs, 10 each, and the elder vitae pack, 4;
- the drug bottles and box, the car stereo, the rings and the watches, 10 each. Their `stacklimit` 100 ("maximum number in the stack") is a key neither DLL reads.

- **Storage:** a stack is one item with a count (`m_iItemCount`) in the player's, a container's or a vendor's inventory.
- **The limit** (`Inventory_Can_Insert`, `0x10334c20`): one more joins a stack only while it is under its limit. At the limit it is refused, silently: there is no second stack and no message. On the floor it stays where it lies. In a container, Take is greyed and does nothing; at a vendor, Buy is the same.
- **Moving:** Take, Give, Buy, Sell, Drop and Use each move one unit; there is no quantity prompt.
- **Prices:** each unit is priced on its own.
- **Vendors:** their listed goods are never used up.
- **The loot sound:** the loot screen's Take is the floor pickup (`0x10173f90`), so the item's `pickup` sound plays (a blood pack's `bloodpack_reload.wav`). A gun you carry already only gives its rounds, with the ammunition sound.
- **A melee weapon you carry already** is refused by that pickup first, with the infobar's "You already have this weapon." (`Cant_Get_Weapon`; the player's vt+0x5f8, `0x10177210`: every `CWeaponMelee` and `Weapon_OwnsThisType`; [perception.md](perception.md) has the use search's side). *OpenBL's:* it stays in the container or on the body; where the original's goes, taken out before its pickup turns it down, was not traced. Until 2026-12-21 OpenBL took a second one. A melee weapon that a mod makes stackable is not refused: it joins its stack up to the limit, silently refused there, as the rest. None of the game's own is. The Unofficial Patch makes its katana, fire axe, knife, baton, bat, tire iron, torch and avamp blade so, and its loader's plugin (`vtmb-tweaks`, `bStackableWeapons`) lifts the refusal in the original. Until 2027-01-01 OpenBL refused them all the same (the owner's report). Code: `World::refuse_second_weapon`.

What the screens show is in [UI.md](../UI.md#inventory). Code: `Character::can_carry_one_more`, `ui::Inventory::their_column`. Test: `tests/test_stacking.cpp`.

