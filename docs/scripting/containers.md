# Containers

Chests, lockers, safes and pedestals: `item_container` (1 in the maps), `item_container_animated` (70) and `item_container_one_item_filtered` (4, the temple's idol pedestals). Code: `Container` in `src/sim/usables.cpp`, the loot screen in `ui::Inventory` (`open_loot`); tests: `tests/test_sim.cpp` ("Containers integration ..."). The original's is `vampire.dll`'s `CItemContainer` (`0x10207f80` on: its fields) and its kinds; the loot screen is the barter screen, driven by the same server command (`0x100da230`: `Buy`, `Sell`, `Take`, `Give` and an item's index).

**What it holds:** `equip0` to `equip11`, items' classnames (47 containers hold something; mostly shotguns, .38s and crossbows). Scripts add with `SpawnItemInContainer` (an item's classname) and empty with `DeleteItems`. `AddEntityToContainer` moves in the items the parameter names (`InputAddEntityToContainer`, `vampire.dll` `0x10208e50`: each named item not already held goes in through the container's add-item slot). Two maps use it: the haven's desk drawer gets its $100 envelope (`starting_money`) from a `logic_auto` as `sm_pawnshop_1` loads, and the Hollywood change machine gets its money. Money moved in keeps its amount, and taking it gives the cash as picking it up would.

**Its lock:** an `item_container_lock` parented to it ([locks.md](locks.md); `m_hLockEnt`, 21 in the maps). While the lock holds, using the container uses the lock (picking it, or its key); the maps often kill the lock on its `OnSkillSuccess`.

**Opening it:** its `soundgroup`'s `open` (`usable/openable/<group>/open.wav`: `metal_file_cabinet`, `wooden_chest`, `metal_chest`), `OnUseBegin`, and the loot screen: the inventory with the container's items in the right-hand column under `hud/barter_loot/bart_icon_loot`, and the first button `Take` for its items or `Give` for the player's (`strings.txt`'s `UIBarterActionStrs`; items that cannot be dropped cannot be given). Taking fires `OnItemRemove`, giving `OnItemInsert` (the pedestals run `RemoveIdol` and `InsertIdol`); a one-item container takes one only. Closing the screen: its `close` sound and `OnUseEnd`. Its use icon is the map's (`use_icon` 6, Lootable). What it holds is kept in OpenBL's saves.

**Money:** `item_m_money_clip` and `item_m_money_envelope` lying about are cash: picking one up adds its `starting_money` (`m_iCashAmount`) to the player's money, with `Money_Gained`, rather than an item.

**Solid:** every container blocks the way by its model's `.phy` (`CItemContainer::Spawn`, `0x10209350`, sets `SOLID_VPHYSICS` whatever the map's `solid` key says; 12 say 2), as the static props do (`World::load_prop_collision`): the player stands on a crate, shots stop at it.

**Its lid:** the animated kind plays its model's `open` sequence as its loot screen opens and `close` as it closes (`CItemContainerAnimated`'s, `0x10209df0` and `0x10209e10`), each held at its end (`Entity::animation`). The labels are matched without case (the trunks' `Open`, `Close`); a model without one plays its first sequence instead (`0x10209e30` prints `%s no sequence named:%s`): the steel desk drawers name theirs `closed`, so they snap shut. Opening a locked container goes to its lock and moves nothing.

## Breaking them

A container spawned with `health` above 0 takes damage (`m_takedamage`, and the breakables' flag `0x20000000`, `0x10209605`): only two in the maps, the Sin Bin's change machine (50, `changemachine_damaged.mdl`) and the haven's mailbox (5, no damaged model). Each blow or shot takes its points (a `CVDmg_t`'s, as physics props take them: [physics.md](physics.md#damage)) off its health whole (`OnTakeDamage`, `0x10209c50`), and at none left it breaks (`0x10209b20`): its `dmgmodel` becomes its model (one without keeps its own; the original warns `Broken container %s has an invalid break model!`), its lock is removed whether it held or not (`m_hLockEnt`), `OnBreak` fires (no map connects one), and it takes no more damage. It is still a container: open to anyone now, its lock gone (picking the change machine's hopper is Lockpicking 6). What reaches it: the player's melee swings (`MeleeSwingStep` gathers characters and breakables with the mask `0x22102080`; the viewer tests the box about its shape, `World::prop_box`, against each strike's box: [melee.md](melee.md#what-a-swing-strikes)), shots that meet its shape, and explosions that may hurt breakables (`damage_breakables`). Code: `Container::take_damage` in `src/sim/usables.cpp`; test: "Containers integration: solid; the change machine breaks open; ..." in `tests/test_sim.cpp`. Saves keep its health and that it broke. *OpenBL's:* its collision stays the whole model's (the original remakes its physics from the damaged model).

## Guns and their rounds

A gun carries the rounds in it from wherever it is (vampire.dll; code: `Character::take_gun`, `World::take_loot`, `World::lay_item`; test: "Guns integration" in `tests/test_sim.cpp`):

- **Spawned** (lying in a map, or in a container's `equip`), it is full: `CBaseCombatWeapon::Spawn` (`0x10250ce0`) fills its magazine to the `Magazine` block's `Size`.
- **Dropped by an NPC** that dies, it holds `RandomInt(1, Dropped_Ammo)` rounds (`CBaseCombatCharacter::Weapon_Drop`, `0x1032ce40`, for `FL_NPC`): the .38 1 to 3, the Ithaca 1 to 6, the Glock 1 to 18. OpenBL keeps them on the item lying there (its `rounds` key).
- **Given to an NPC**, it is loaded with `Default_Size`, at least 1 (`Inventory_Insert`, `0x10334e70`, for NPCs only): a body's gun it kept (`cantdropweapons`) holds that (*OpenBL's:* what the NPC fired since is not counted).

The player takes a gun by picking it up or with the loot screen's `Take` (both are the same pickup, `0x10173f90`). One they do not have joins their inventory with its rounds in its magazine (`Character::magazines`). One they have already gives its rounds to their ammunition for it instead (`Weapon_EquipAmmoOnly`, `0x1032d6e0`, through `GiveAmmo`, `0x10334180`), up to the most they may carry: `cfg/skill1.cfg`'s cvar for its `Ammo_Type` (the game runs `exec skill%d.cfg` at skill 1; vampire.dll's ammunition table, `0x10355810`, names each type's cvar: `sk_max_thirtyeight_round` 128, `sk_max_glock_17c_round` 360, `sk_max_remington_round` 20, ...; `Rules::ammo_caps`). The gun goes once all its rounds were taken; on the floor, what did not fit stays in it where it lies. `GiveAmmo` asks for `weapons/misc/ammo_pickup.wav`, a file the shipped game lacks (a mod's would play). Weapons carried as a count (`is_stackable`: blood packs) stack instead, and the throwing star's `ThrowingStar` is in no table (none of it can be carried; `sk_max_throwing_star` names nothing). *OpenBL's:* from a loot screen, what did not fit stays in the gun laid at the player's feet (the original takes it out of the container before its pickup turns it down; where it ends up was not traced); and the ammunition is counted by the gun's class (`Character::ammo`), not by its `Ammo_Type` as the original counts it, so two guns of one ammunition (the crossbows, the Remingtons) count apart.

Not yet: `lootable_type` (3 or 4, not read).

## Bodies

A dead NPC is a container too (`sim::Npc`, `src/sim/npc.cpp`; test: "Bodies integration" in `tests/test_sim.cpp`). The original's `CBaseCombatCharacter` carries `lootable_type` (`m_LootableType`, networked: 2 for NPCs, 3 for containers, 5 for the one-item pedestals), which the client's loot screen reads for its picture (`VBarterUI`, `0x1016ec90`); looting is the barter screen begun with the loot flag (`CBasePlayer` `0x1017c600`: `showloot` to the client instead of `showbarter`). What a body holds in the original is its remaining inventory: the weapons it did not drop and whatever scripts gave it; the tutorial sign `tutorial_popup_containers1.txt` shows the Lootable icon for containers and bodies alike.

OpenBL: when an NPC dies (`World::hurt_npc`) its body keeps its `additionalequipment` unless `World::drop_weapon` laid it on the floor (`cantdropweapons` keeps it: 515 NPCs, mostly knife and katana fighters, crossbow and torch bearers), its `alternateequipment` (a second weapon, 141 NPCs: batons, knives, tire irons) and the items its character holds; the hidden fists, claws and `item_w_unarmed` are no items. While it holds something the body can be used within 32 units of a point 12 above where it lies (the viewer moves the entity with its ragdoll; until 2026-12-06 that point was moved with the entity twice, so the body of an NPC that had walked or turned could not be looted), shows `Lootable`, and opens the loot screen with `Take`; nothing can be given to a body. Taking fires `OnItemRemove`, using `OnUseBegin`. A body is no longer someone to talk to. Saves keep the body and its loot ([openbl_saves.md](../formats/openbl_saves.md)). A gun taken from a body comes with its rounds ([guns and their rounds](#guns-and-their-rounds)). Not yet: the original's `m_bIsLoot` items placed in bodies by maps. Carrying bodies was cut: the `CarryBody` use icon is the first in `client.dll`'s table ([UI.md](../UI.md#use-icons)), but no map entity names it and vampire.dll never asks for it.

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

What the screens show is in [UI.md](../UI.md#inventory). Code: `Character::can_carry_one_more`, `ui::Inventory::their_column`. Test: `tests/test_stacking.cpp`.

