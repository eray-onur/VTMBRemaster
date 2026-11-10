# Containers

Chests, lockers, safes and pedestals: `item_container` (1 in the maps), `item_container_animated` (70) and `item_container_one_item_filtered` (4, the temple's idol pedestals). Code: `Container` in `src/sim/usables.cpp`, the loot screen in `ui::Inventory` (`open_loot`); tests: `tests/test_sim.cpp` ("Containers integration ..."). The original's is `vampire.dll`'s `CItemContainer` (`0x10207f80` on: its fields) and its kinds; the loot screen is the barter screen, driven by the same server command (`0x100da230`: `Buy`, `Sell`, `Take`, `Give` and an item's index).

**What it holds:** `equip0` to `equip11`, items' classnames (47 containers hold something; mostly shotguns, .38s and crossbows). Scripts add with `SpawnItemInContainer` (an item's classname) and empty with `DeleteItems`.

**Its lock:** an `item_container_lock` parented to it ([locks.md](locks.md); `m_hLockEnt`, 21 in the maps). While the lock holds, using the container uses the lock (picking it, or its key); the maps often kill the lock on its `OnSkillSuccess`.

**Opening it:** its `soundgroup`'s `open` (`usable/openable/<group>/open.wav`: `metal_file_cabinet`, `wooden_chest`, `metal_chest`), `OnUseBegin`, and the loot screen: the inventory with the container's items in the right-hand column under `hud/barter_loot/bart_icon_loot`, and the first button `Take` for its items or `Give` for the player's (`strings.txt`'s `UIBarterActionStrs`; items that cannot be dropped cannot be given). Taking fires `OnItemRemove`, giving `OnItemInsert` (the pedestals run `RemoveIdol` and `InsertIdol`); a one-item container takes one only. Closing the screen: its `close` sound and `OnUseEnd`. Its use icon is the map's (`use_icon` 6, Lootable). What it holds is kept in OpenBL's saves.

**Money:** `item_m_money_clip` and `item_m_money_envelope` lying about are cash: picking one up adds its `starting_money` (`m_iCashAmount`) to the player's money, with `Money_Gained`, rather than an item.

Not yet: the animated kind's `open` and `close` sequences (the lid does not move), breaking containers (`health`, `dmgmodel`, `OnBreak`: swapped for their damaged model, the lock gone), `lootable_type` (3 or 4, not read), the one-item kind's filter, and looting bodies.

## Bodies

A dead NPC is a container too (`sim::Npc`, `src/sim/npc.cpp`; test: "Bodies integration" in `tests/test_sim.cpp`). The original's `CBaseCombatCharacter` carries `lootable_type` (`m_LootableType`, networked: 2 for NPCs, 3 for containers, 5 for the one-item pedestals), which the client's loot screen reads for its picture (`VBarterUI`, `0x1016ec90`); looting is the barter screen begun with the loot flag (`CBasePlayer` `0x1017c600`: `showloot` to the client instead of `showbarter`). What a body holds in the original is its remaining inventory: the weapons it did not drop and whatever scripts gave it; the tutorial sign `tutorial_popup_containers1.txt` shows the Lootable icon for containers and bodies alike.

OpenBL: when an NPC dies (`World::hurt_npc`) its body keeps its `additionalequipment` unless `World::drop_weapon` laid it on the floor (`cantdropweapons` keeps it: 515 NPCs, mostly knife and katana fighters, crossbow and torch bearers), its `alternateequipment` (a second weapon, 141 NPCs: batons, knives, tire irons) and the items its character holds; the hidden fists, claws and `item_w_unarmed` are no items. While it holds something the body can be used within 32 units of where it lies (the viewer moves the entity with its ragdoll), shows `Lootable`, and opens the loot screen with `Take`; nothing can be given to a body. Taking fires `OnItemRemove`, using `OnUseBegin`. A body is no longer someone to talk to. Saves keep the body and its loot ([openbl_saves.md](../formats/openbl_saves.md)). Not yet: the guns' ammo (the original's ammo items), the original's `m_bIsLoot` items placed in bodies by maps, carrying bodies (`CarryBody`).

