# Cut content

Things the shipped game's data and code hold but never show. They are recorded here so that nobody takes them for missing features: **none of this is to be built** for parity with the original. What decides it is the code: a file, a model or a class may exist, but if nothing reaches it, it is cut.

## The Chang brothers' ghost (`sp_giovanni_5`)

**What it would have been.** Breaking one of the chamber's wall reliefs with an energy ball let out a spirit that flew at the player and burst. The item file says so itself: "Chang Ghost Projectile that is spawned when a coffin is broken open". It never happens: the reliefs break, and nothing comes out of them.

**"Coffin" is the developers' name for the reliefs.** The ten carved reliefs round the chamber's wall are `prop_dynamic`s named `ChangCoffin01` (`models/scenery/misc/relief/reliefstatue.mdl`, skins 0 to 9). The only coffin in the level is the sarcophagus. A model `models/scenery/misc/changcoffin/coffin.mdl` ships too, and no map uses it.

**What is there:**

| | |
|---|---|
| `vdata/items/item_w_chang_ghost.txt` | "Chang Ghost": a copy of the fragmentation grenade's file (its magazine still reads "Fragmentation Grenade", its sounds are the grenade's) with the name changed and `models/scenery/misc/gio_spirit/gio_spirit.mdl` for every model. Damage `12 Aggravated Throwing DMG_BLAST` |
| `models/scenery/misc/changghost/changghost.mdl` | a model of its own, named by nothing |
| `particles/chang_ghost_bone_tree_emitter.txt` | a particle effect for hands (`Bip01 L Hand`, `Bip01 R Hand`), of the energy ball's charge particle |
| `CWeaponThrown_Chang_Ghost` (`vampire.dll`) | the item's class, with a think and a touch of its own |
| `0x103f03e0` | the function that would launch one from a relief |

**How it would have flown** (read from the class; `TrackingThink`, `0x103f0d10`, every 0.1 s):

- Launched 20 units above the relief's origin, facing the opposite way to the relief (`0x103f03e0`), with the energy ball's target, the player, as its own.
- It steers at a point 40 units above the player's origin, harder as it goes: up to 2,000 units/s² over its first 2 s, its speed held to 500 units a second.
- Within 100 units of the player it bursts (`0x103f1270`); so it does on touching something (`DetonateTouch`, `0x103f10c0`).

**Why it never appears.** Nothing calls `0x103f03e0`: no direct call, no call through its jump thunk (`0x10005f79`), no table holding its address. The energy ball's touch (`0x103f00c0`) finds the relief and swaps its model, and stops there. The item is still precached with the brothers (`0x1036ae60`), which is all that is left of the link.

**What does happen** is the relief breaking, which is in the shipped game: [scripting/chang_brothers.md](scripting/chang_brothers.md).

## Emails that delete themselves once read (`autodelete`)

**What it would have been.** An email with `"autodelete" "1"` would have gone from the list once the player had read it. The spam on the havens' computers was meant to go away like this. It never does: a spam you have read stays in the list until you delete it with `[d]elete`.

**What is there:**

| | |
|---|---|
| `vdata/HackTerminals/haven_pc.txt` | The havens' computers (`sm_pawnshop_1`, `la_hub_1`, `la_chantry_1`, `la_skyline_1`). Two spams carry `"autodelete" "1"`: "DANG! It's big you know!!!111" from Hung Low, and "DON'T TOUCH THE BUTTER!" (`dependency` `G.Story_State >= 15`). |
| `hack_example.txt`, `hack_charlimits.txt` | The designers' reference files. `hack_charlimits.txt` gives the field's size: "1 ( must be 0 or 1 )". No map uses either file. |

**Why it never happens.** Nothing reads the key:
- The string "autodelete" is in neither `vampire.dll` nor `client.dll`.
- `CPropHacking`'s loader reads only `subject`, `sender`, `body`, `runscript` and `dependency` from an `Email` block.
- Showing an email (`0x1021bc90`) marks it read (`0x1021a530`) and runs its `runscript` the first time. It deletes nothing.
- The list (`0x1021bd80`) leaves out only deleted emails (`0x1021a4f0`) and those whose `dependency` fails.
- The only thing that deletes an email (`0x1021a560`) is the email screen's `d` key (`0x1021bbf0`).

Footage of the pawnshop haven's computer confirms it: "DANG! It's big you know!!!111" is listed again after it was read.

**In OpenBL.** OpenBL acted on the key until 2026-12-14, so these spams vanished once read; `51d3910` removed that. `formats::TerminalEmail` still parses the field, so it can be seen. Computers: [scripting/computers.md](scripting/computers.md).

## The stake

**What it would have been.** A stake as a melee weapon, to be driven through vampires' hearts, and a launcher that shoots them.

**What is there:**

| | |
|---|---|
| `models/character/shared/<sex>/stake.mdl` | A whole weapon's moves, men's and women's: standing, walking, running, five attacks and their second blows, a heavy one, blocks, dodges, and a stealth kill with its victim's part (`ACT_SNEAKATTACK_*_STAKE`). |
| `models/weapons/stake`, `models/items/stake` | The stake on the ground and in the inventory's window; no model of it in the hand. |
| `materials/hud/inventory_images/weapons_melee/stake`, `weapons_ranged/stake_launcher`, `hud/stakelauncher` | Their pictures. |
| `particles/stealth_stake_emitter.txt`, `w_stakelauncher_*.txt` | The stealth kill's blood and the launcher's shot. |
| `sndscheme_char.txt` | `Stealth_Killed_Stake`, with no sound in it. |
| `strings_internal.txt`, `vendors.txt` | Both weapons' names, the launcher's commented out of six vendors' stock. |
| Six items' `can_stakedmg "1"` | The crossbows and four blades. |

**Why it never appears.** Neither weapon has a file in `vdata/items`; the `item_g_stake` that has one is a thing to carry. Nothing in `vampire.dll` was found to ask `can_stakedmg`. The two debug functions a frozen vampire may have been meant for, `TorporBegin` (`0x103394a0`) and `TorporEnd` (`0x10339560`), only write to the log.

**In OpenBL** neither weapon is built. The six marked weapons can stake, by rules of OpenBL's own: [scripting/melee.md](scripting/melee.md#staking).

## Throwing stars

**What it would have been.** A thrown weapon in the ranged menu: stars thrown one at a time, ten to a hand, sticking where they hit. The item file says how unfinished it was: "When you wish upon a throwing star, you wish you had infomodel, wieldmodels and a projectile model so you could finish implemented the damn thing."

**What is there:**

| | |
|---|---|
| `vdata/items/item_w_throwing_star.txt` | A full item: `weapon_thrown`, `camera_class` `thrown`, `fires_projectile` and `projectile_sticks` 1 at 550 units a second, a magazine of 10 (`ThrowingStar`), `2 Lethal Ranged_Combat`, the Anaconda's inventory pictures. Its models are `models/weapons/throwing_star/...` without `.mdl`. |
| `models/weapons/projectile/star_proj.mdl` | The one star model shipped, a flat disc about 10 units across; its texture `oldchrome` is missing. |
| `materials/models/weapons/throwing_star/throwingstar.vmt` | The star's material, used by no model. |
| The character models | The full `ACT_*_THROWING_STAR` set, the player's and the NPCs'. |
| `cfg/skill1.cfg` | `sk_plr_dmg_throwing_star` 2, `sk_npc_dmg_throwing_star` 1, `sk_max_throwing_star` 10. |

**Why it never appears.** No map, vendor, container or script gives one. `vampire.dll` registers no `ThrowingStar` ammunition (the string is not in it) and only defines the three cvars, reading none of them. Its view model, wield models and sounds were not shipped.

**OpenBL builds it anyway**, at the project's request: an exception to this page's rule. A player given one can ready it from F2 and throw it as a projectile gun. Thrown stars stick and can be picked up again. `star_proj.mdl` stands in for its missing models. All of it is OpenBL's: [scripting/melee.md](scripting/melee.md#throwing-stars).
