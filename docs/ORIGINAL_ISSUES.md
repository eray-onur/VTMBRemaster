# The original's slips and dead code

The developers' apparent mistakes and the code that never runs, found while rebuilding the game from `vampire.dll`, `client.dll`, `engine.dll` and the data. Each entry links to the page that explains it. This page is the list to come back to.

Whole features the game holds but never shows (cut content) are in [CUT_CONTENT.md](CUT_CONTENT.md); this page is for smaller slips and unreachable code. Where OpenBL plays differently from the original on purpose is in [GAMEPLAY_DIFFERENCES.md](GAMEPLAY_DIFFERENCES.md).

**Status:**
- **Fixed in the map:** OpenBL corrects the map's entities as it loads (`game::apply_map_fixes`, `src/game/map_fixes.cpp`).
- **Fixed:** OpenBL does what was clearly meant.
- **Kept:** OpenBL does as the original does, for now.
- **Not built:** OpenBL has not built the feature it belongs to yet.
- **Dead:** nothing in the shipped game reaches it, so there is nothing to do unless content is added.

*Inferred* marks a reading of intent rather than of code.

## Developer slips in code

| Where | Slip | Status |
|---|---|---|
| Obfuscate's look | The alpha a character is drawn at eases 170 a second over `max(frametime, 0.1)` (`client.dll` `0x10099880`), which reads as a cap written the wrong way round: at any frame rate over 10 it moves 17 a frame, so the change is quicker the higher the frame rate (a tenth of a second at 60) ([disciplines.md](scripting/disciplines.md#obfuscate)) | Fixed (1020 a second) |
| Night vision as Obfuscate's cover comes and goes | Under cover the client sets the night vision to (the player's own + 20) × the hidden fraction once that is over 0.01 (`client.dll` `0x1019dd26`), where the cover's 20 alone was meant to grow with it. With Auspex or Protean at work the world so goes from their brightness to none and up again each time the cover breaks or comes back ([RENDERING.md](RENDERING.md#night-vision)) | Fixed (the cover's share is added to theirs) |
| Daylight under Obfuscate's cover | `cl_obfuscate_daylight` (−100) makes the renderer's daylight negative under cover, which the lightmap build takes as none (`engine.dll` `0x20070039`). But each surface keeps the level it was built at as a byte and compares it with the whole number (`0x20070b76`), which a negative never equals: under cover every lightmap in view is built again every frame | Dead (the setting); OpenBL builds none again |
| Dance floors | `CTriggerElectricBugaloo`'s EndTouch (`0x102313f0`) fires `OnStartTouch` (+0x568) where `CBaseTrigger::EndTouch` fires `OnEndTouch` (+0x580): leaving a dance floor reads as entering it. No map listens to either ([triggers.md](scripting/triggers.md#dance-floors)) | Fixed (`OnEndTouch`) |
| Zombie's hold | The progress bar's per-frame update shows the bar again after "Escaped!", until the release ends ([zombies.md](scripting/zombies.md#original-bugs-openbl-leaves-out) 1) | Fixed |
| Zombie crawling out | A zombie struck as it crawls out lies down without dying, so `OnDeath` never fires and the Giovanni mansion's counters hang (2) | Fixed |
| Zombie maker | A `Flag_ViewCone` maker's first child may appear in plain view: the cone factor is 0 until its first spawn (3) | Fixed |
| Zombie AI type | `ZombieAIType` 4 (`AttackRandom`) written as a key is never rolled (4) | Fixed |
| Zombie lunge | The lunge's timeout reads the lunge's distances as seconds (98 to 160 s) instead of `LungeTimeMin`/`Max` (5) | Fixed (3.6 s) |
| Zombie damage | A zombie whose damage is refused (invincible, or its own team) "dies" anyway (6) | Fixed (not copied) |
| Zombie head shot | The headshot flag is never cleared, so later untraced damage shows the head's blood (7) | Fixed (not copied) |
| Zombie maker | A maker's zombie is given a second pair of fists (8) | Fixed (not copied) |
| Melee blood | `DMG_FIST` is no flag `StrToDMGFlags` knows, so the zombie fists (and one other weapon) leave no wall blood ([damage.md](scripting/damage.md#original-oddities) 1) | Not built (wall blood) |
| Melee blood | `TraceBleed` counts the `Dmg`'s dice where HL2 used the damage dealt, so it nearly always puts one decal (2, *inferred*) | Not built (wall blood) |
| Melee impact | A blow's impact kind is loaded from the attacker's field at +0xa8 and overwritten with 1 at once (3) | Harmless |
| Player's swim | `SetAnimation` (`0x10164d36`, `0x10164d68`) plays `ACT_SWIM` only while the player moves more than 20 units a second along the map's x (`fabs` of the velocity's first component): swimming north or south treads water ([CAMERA.md](CAMERA.md#the-players-body), *inferred*: the vertical speed was likely meant) | Fixed (left out) |
| Splashes | The high splash of falling into water starts at the water's height plus the feet's (`client.dll` `0x1009969f` adds the origin's z to a height that has it already), so on most floors it is out of sight; its blue drops all fly to the map's east ([scripting/movement.md](scripting/movement.md#splashes)) | Fixed (a ring of the small splashes, at the surface) |
| Melee impact | The client plays the flesh effect a second time when its own re-trace *misses* (4) | Not copied (one effect) |
| Impacts | Shots into the world count as soaked: default's `bullet_soak_impact1.wav`, never the surfaces' own `bullet_norm_impact` (5, *code only*) | Not copied (the surface's own) |
| Impacts | A blow on a prop gets a trace whose point, normal and surface are never filled (6) | Not copied (a real line) |
| Impacts | A shotgun volley strikes each thing once, on the last pellet's trace (7) | Not copied (each pellet its impact; the damage once, by the share) |
| Shots | The hit groups' `sk_npc_*` and `sk_player_*` scales (the head's 2) scale the damage info's plain float, which `RangedDamage` then overwrites with its own (`0x10268706`): a headshot does a body shot's damage ([scripting/melee.md](scripting/melee.md#a-shots-damage)) | OpenBL's headshots count, by rules of its own ([scripting/melee.md](scripting/melee.md#headshots)) |
| Ming Xiao's fight | Her charge's blows (`charge_attack`'s hit records) land with the weapon she holds then, her spit (`item_w_mingxiao_spit`): only a tentacle's blow makes her melee weapon active ([scripting/ming_xiao.md](scripting/ming_xiao.md#her-fight)). *Inferred:* the charge was meant to strike with her tentacles' weapon | Kept |
| Ming Xiao's fight | `COND_VMING_XIAO_MELEE_HELPLESS` is set when none of her tentacles can strike, and nothing clears it, so from the first time on her `SelectSchedule` treats her as helpless whenever the charge is not due ([scripting/ming_xiao.md](scripting/ming_xiao.md#her-fight)) | Kept |
| The Gargoyle's death | Whoever is blown apart throws a man's skull (`CorpseGib`, `0x10327a90`; `HasHumanGibs` says yes for every class), the Gargoyle of stone too ([scripting/gargoyle.md](scripting/gargoyle.md#his-death)) | Fixed (no skull) |
| The Gargoyle's death | As he bursts (`TASK_DIE_GIB`, `0x103790d0`) his push goes to his own body, which is hidden and frozen in the same moment, not to his pieces. *Inferred:* they were meant to fly the way he fell | Kept (the pieces fall as they break) |
| The Gargoyle and shotguns | He is meant to stand every shotgun blast. The flag for it is set as the damage is taken (`0x10378c10`), after the knockback was asked, so it goes by the damage before: the first blast may knock him back, and the first blow after a blast cannot ([scripting/gargoyle.md](scripting/gargoyle.md#his-fight)) | Fixed (the blast's own) |
| Zygaena's throws | The same holds for the fish Zygaena throws in `ch_fishmarket_1` (spawnflags 8): they shove and do no damage ([scripting/zygaena.md](scripting/zygaena.md)). Bloodlines Prelude I's script flags its beast's by hand | OpenBL's hurt |
| Ming Xiao's throws | A thrown prop strikes for impact damage only with spawnflag 2 (`CPhysicsProp`, `vt+0x124`, `0x10191770`). The eight `Pedestal1` props she throws have no spawnflags, so her throws bump the player and do no damage ([scripting/ming_xiao.md](scripting/ming_xiao.md#her-throws)) | OpenBL's hurt |
| Ming Xiao's throws | A throw's way held within 20° of her yaw (`0x103990c0`) makes its two ground parts a unit's and keeps the height part before making it all a unit. A target well above or below her makes the throw steep, nearly straight up or down | Kept |
| Ming Xiao's throws | A pickup that fails while she walks to the prop or grabs it (`TaskFail`, `0x10394090`) forgets the prop but never stops her passing through it (`StartIgnoringCollision`'s stop `FLT_MAX`) | Kept |
| Ming Xiao's spit | Her aim is the player's body target (half to all of their eye height, at random) 20 units up (`0x10395d00`). On a high roll it passes over a standing player's 72-unit box ([scripting/ming_xiao.md](scripting/ming_xiao.md#her-spit)) | Kept |
| Ming Xiao's fight | `HIT_IN_TENTACLE` sets `hit_yaw` from the world yaw of the lost tentacle's bone to her origin (`0x1039332c`), not against her facing, so she reels the wrong way for most facings ([scripting/ming_xiao.md](scripting/ming_xiao.md#her-fight)) | Kept |
| Ming Xiao's fight | Her "blocked by a friend" (`+0x6750`) is set and cleared only by `CoordinateTroops`' look at a live proxy (`0x103999f0`; her `Spawn` clears it once). If the proxy dies while it blocks her way to the player, nothing clears it until her next proxy rises, and until then none of her tentacles can strike and she cannot spit ([scripting/ming_xiao.md](scripting/ming_xiao.md#the-proxies)) | Kept |
| Shots | `CVDmg_t::SetSrc` (`0x101fa960`) takes the new source's feat off the dice, then puts the same back: meant to swap the old source's for the new one's, it changes nothing | Harmless |
| Shots | An activation's `Accuracy`, `WeaponRanges` and `GrossPointBlank` are parsed and never read ([scripting/melee.md](scripting/melee.md#a-shots-damage)) | Dead; OpenBL's guns weaken with distance by a table of its own ([scripting/melee.md](scripting/melee.md#range)) |
| Impacts | A client ragdoll on the shot's line skips the struck surface's effect and sound (8) | Not copied |
| Impacts | `particleimpacttable.txt`: supershotgun on concrete is an explosion; crossbow and wolf_head on flesh swapped-looking (9) | Kept (data) |
| Followers | `SCHED_TROIKA_FOLLOWER_BACKAWAY_NODE` is never chosen; its task is dead ([followers.md](scripting/followers.md#the-originals-slips) 1) | Dead (not built) |
| Followers | `SetFollowerBoss` keeps a name that names no one, and never clears the flags it sets (2) | Kept (the name) |
| Followers | `HasWeaponEquipped`'s help and error strings are copied from other methods (3) | Not copied |
| Followers | `!friend` and `!nearestfriend` name the player, `!target1` the NPC itself (4) | Kept |
| Followers | Vanilla `vamputil.py`'s `fleeingHos` uses `G` undefined: a NameError, the prostitute neither let go nor afraid (5) | Kept (vanilla script) |
| Followers | `hw_hub_1`'s `prostitute_filter` is among the prostitutes `resetHos` and `IsFollowerOf` go through (6) | Kept (vanilla script) |
| Followers | `unfinishedHo` leaves `G.Whore_Follower` set; `endRomero` only prints (7) | Kept (vanilla script) |
| Followers | `sp_soc_4`'s and `sp_soc_3`'s graphs have gaps on the way out, and Johansen stays behind when the player runs ahead ([followers.md](scripting/followers.md#what-a-follower-does)) | Fixed: a follower goes the way its boss went (the graphs are as they were) |
| Followers | Possession's boss is never cleared (only the constructor and `ResolveFollowerBoss` write it); the victim's death at the hit's end makes it moot ([followers.md](scripting/followers.md#possession)) | Kept (moot) |
| Voices | `floatfreq` 8 turns floats off, yet 49 hub makers and the pier cops set it; X gives 1 in X + 1 ([voices.md](scripting/voices.md#the-originals-slips) 1) | Kept |
| Voices | Idle_Agitated cannot play for any NPC but the zombies: the idle gate takes Idle and Combat, whose masks lack its bit, and refuses Alert, whose has it (2) | Fixed: the gate takes Alert too, as HL2's does |
| Voices | One stray numbered file silences a whole table's plain voice files; a pick can fall past the last file (3) | Not copied |
| Voices | Dead voice slots and methods (5); female-player override folders none ship (6); misnamed files and sound groups (7) | Kept (data) |
| Feeding bar | A victim with 15 blood or more never shows it (`SetFeed` hides at 15, `cmp edi, 0xf` at `0x10050463`, whatever the victim's full blood `+0x14cc` it has just read; [UI.md](UI.md#the-feeding-bar)) | Fixed (shown for any blood, at most full) |
| Purge | The strata 2 and 4 hits likely end before the event 4020 deals their damage (*inferred*); the 35% entry names `Hit_Supernatural`, which Purge lacks ([disciplines.md](scripting/disciplines.md#callbacks)) | Kept |
| Decals | A breakable's unbreakable glass names `decals/bproof1`, which does not ship: no mark ([damage.md](scripting/damage.md#impact-effects)) | Kept (data) |
| Voices | `Scream_Start` and `Scream_End` name the activity `Activity`, which does not exist: never played ([voices.md](scripting/voices.md#the-originals-slips) 7) | Kept (data) |
| Disciplines | A hit's NPC flag in the flags' second word is cleared from the first at the hit's end (`0x101def45`): Presence's mesmerize leaves `D_CALM` for good, its victim saying Upset from then on ([voices.md](scripting/voices.md#the-originals-slips) 8) | Kept |
| Shells | The first-person guard lets the shell code run only on the first pass after a sequence starts, with the carried-over cycle at 0.9 or more: almost nothing thrown (`0x100ab53d`; [models.md](formats/models.md#shells-and-clips)) | Not copied (every event throws) |
| Shells | 6001 names the first attachment, the muzzle, so the Glock, the Desert Eagle, the rifles and the Ithaca throw their shells out of the barrel's mouth, straight ahead ([models.md](formats/models.md#shells-and-clips)) | Fixed (from the breech, where the model has one) |
| Anaconda's reload | Its events hide and show body group 3, the speedloader's by intent (*inferred*); the view model has one body part, so nothing happens (`client.dll` `0x100965d0`) | Kept (dead) |
| Shells | The 12 shell and clip events on the characters' `move_and_ranged.mdl` are handled by no class | Kept (dead) |
| Shells | The Mac-10's and the Uzi's reloads throw each other's clip; the Glock's names a type `EjectBrass` refuses; two view models have no attachments | Kept (data) |
| Tracers | The near miss's whiz is silent: its game sound is only in the unloaded `sounds.txt`, its files not shipped ([damage.md](scripting/damage.md#tracers)) | Kept (silent) |
| Rats | The threat-rescan timer is never set, so the rat looks every think ([animals.md](scripting/animals.md#original-oddities) 1) | Kept |
| Rats | The evade point's jitter leans toward the threat (2, *inferred*) | Kept |
| Rats | `fright_duration` is saved as a time, so a load re-bases it (3) | Kept |
| Animals | `CNPC_VAnimal::SelectIdealState`'s no-enemy combat case tests a condition that cannot hold, and warns even when it handles the case (4) | Kept (no effect) |
| Werewolf | Made unkillable by two hard-coded layers: `m_takedamage` set to events only (`0x103cafb5`) and every blow's damage multiplier zeroed (`0x103ccc63`) ([werewolf.md](scripting/werewolf.md#it-can-be-killed)) | Removed: it dies by damage, with the crush's finale and outputs |
| Werewolf | `OnTakeDamage` builds a copy of the damage with the multiplier at 0, then passes the original | Dead (nothing to do) |
| Werewolf | `UpdateConditionDeathTriggered` tests the condition it has just cleared, so `OnConditionDeathTriggered` repeats while it holds (no map uses it) | Fixed: fired once |
| Werewolf | `SelectIdealState` gathers conditions a second time each think | Kept (no effect) |
| Werewolf | The telescope's doors are grate contents, which its test for being seen looks through (mask `0x4081`): on the ledge outside the shut doors it counts as seen, and does not teleport away ([werewolf.md](scripting/werewolf.md#out-of-sight-teleports-and-retreat)) | Kept |
| Werewolf | `SCHED_VWEREWOLF_DO_OBS_DOOR_HINT` opens with the death hint's wind-up (`death_into`), looks copied (*inferred*) | Kept |
| Werewolf | The move-hint test takes the death hint only with the doors fully open, the others "open enough"; harmless, the imperative test runs first | Kept (no effect) |
| Dialogue | `IsDead("Werewolf")` in Nines' and Damsel's dialogue can hardly be true: the crush removes it without the death (`Event_Killed`, `0x102bf3e4`) that calls `MarkAsDead` with an NPC's name (until 2027-01-02 this page said that `vampire.dll` never does), and the list would hold it by its name as the map writes it | Kept (content: the Unofficial Patch's `nines.dlg` adds `or G.Werewolf_Dead == 1`, which its map sets) |
| Werewolf zones | Leaving a platform or underground zone sets the werewolf's bit instead of clearing it; the platform one sticks until it clears its word | Kept |
| Observatory map | The stairs' damage filter names `npc_VWerwolf` (misspelt), so no damage breaks them: only the werewolf's stairs hint does | Fixed: `npc_VWerewolf` (`game::apply_map_fixes`); with OpenBL honouring `SetDamageable`, the werewolf's blows break them only while the player is on them ([werewolf.md](scripting/werewolf.md#the-stairs)) |
| Observatory map | `breakable_stairs_trigger_1` sends `SetDamageable 0` on entry, the others on leaving | Fixed: on leaving (`game::apply_map_fixes`) |
| Observatory map | `breakable_stairs_hint_3` targets `breakable_stairs_endpoint_1`, not `_3` | Fixed: `_3` (`game::apply_map_fixes`) |
| Observatory map | Stairs 3 breaking does not kill its zone, which goes on reporting | Fixed: its `OnBreak` kills `breakable_stairs_trigger_3`, as the other stairs' do (`game::apply_map_fixes`) |
| `func_breakable` | `SetDamageable` sets `m_takedamage` 1 or 2, which nothing reads, so the observatory's zones making the stairs damageable only with the player on them change nothing | Fixed: 0 takes the blow without loss of health, as Source means it |
| Observatory map | After the crush, `rotdoor1` is sent `StopMoving` twice and `rotdoor2` never (*inferred* one was meant for it) | Fixed: the second goes to `rotdoor2` (`game::apply_map_fixes`) |
| Observatory map | Both skylights' damaged models are named `skylight_damaged`, so breaking one shows both | Fixed: `skylight_1_damaged` and `skylight_2_damaged`, each relay showing its own (`game::apply_map_fixes`) |
| Observatory map | The cable car's 210 s call is never cancelled: on the crush route it can pull the car back with the player inside (*inferred*, not reproduced) | Fixed: the crush switches `tram_to_station` off a second after calling the car (`game::apply_map_fixes`) |
| Observatory map | On the countdown route the timer is never hidden: 00:00:00 stays up until the level changes. The map's `tram_timer_complete` (pause, Hide 5 s later) is triggered only by the crush | Fixed: the timer's `OnTimerComplete` triggers it too, so it fades out 5 s after 00:00:00 (`game::apply_map_fixes`) |
| Observatory map | The combat music never ends: the werewolf's cutscene fades in `Scheme Werewolf`, whose music is the combat track with or without a fight, and nothing fades `Scheme Outdoors` back in | Fixed: the werewolf's `OnFinishCrushAnimation` fades `Scheme Outdoors` in over 4 s once it is dead (`game::apply_map_fixes`) |
| Theatre map (the Embrace) | The stake disappears as it strikes the player. The stake in the Tremere's hand (`pc_pre`) and the one in the player's chest (`pc_post`) are one animation, the hand's ending at the frame the chest's begins (`Cin_Stake.mdl`, frame 1657). The trigger starts the hand's at 1.1 s; `stake_player`, also tested at 1.1 s, starts the chest's 1.1 s after that. So for 1.1 s there is no stake, and the chest's appears only as the screen fades. The Unofficial Patch keeps it | Fixed in the map: `stake_player`'s outputs start the chest's stake at once, with the hand's (`game::apply_map_fixes`) |
| The endings' map, `sp_endsequences_b` (Ming Xiao's) | The shot over the player's shoulder can begin while Ming Xiao is still away. Her animation keeps her under the floor during the shot before, from 97.67 to 100.03 s in. At the [cameras' speed](scripting/camera_tracks.md#along-the-chain) the cut falls at 100.0 s, a frame or two too early. The Unofficial Patch shortens the shot before from 6 s to 5, so it falls at 99 s and she is missing for a second | Fixed: the way takes 6.1 s in both, so she is there from the shot's first frame (`game::apply_map_fixes`) |

| func_breakable | The shards' base velocity is never set (Troika cut `m_Explosion` but kept the variable) | Fixed: none, the client's scatter alone ([props.md](scripting/props.md#its-pieces)) |
| func_breakable | Its break sounds (`debris/bust*.wav`) and the computer's sparks are not in the game: breaking is silent unless the map adds a sound | Kept (nothing to play) |
| func_breakable | The computer gibs' path lacks `gibs/`; the flesh and ceiling gibs do not exist (no map uses those materials) | Kept (they throw nothing) |
| func_breakable | Spawnflag 256 and the club and poison scalings are computed and ignored whenever the hit carries dice | Kept (no effect) |
| func_breakable | Spawnflag 1 does not stop impact damage (*medium*) | Not built (impact on brushes) |
| func_breakable | Standing on one (spawnflag 4) breaks it after `PressureDelay` whatever its health: `sm_warehouse_1`'s 10000-health crush boxes break as soon as they are stood on | Kept (the map's trap: [props.md](scripting/props.md#func_breakable)) |
| func_breakable_surf | Walked into, it may shatter the column after the next beside the toucher, not the next (`SurfaceTouch`'s `maxW + 1`, `vampire.dll` `0x101104c0`) ([props.md](scripting/props.md#func_breakable_surf)) | Kept |
| func_breakable_surf | A blast flings the shards toward it: the force is along the normal turned to face the blast | Kept |
| func_breakable_surf | The shards' collision speed (`client.dll` `0x10037d60`) counts the force's y twice and its x not at all. Glass facing along x, as `la_museum_1`'s does, is probed straight down, so its shards know only the sill and fall through the floor past it | Kept |
| func_breakable_surf | A shard ending a move within 0.01 above a known plane never crosses it, and falls through. The bottom row's spray starts on the sill, finds no plane, and falls into it out of sight | Kept |
| func_breakable_surf | Each shard starts half a shard along the world's x and z, whatever the glass's axes. Lying flat, its yaw becomes half its roll (for half the yaw), and its pitch settles at 92 | Kept |
| func_breakable_surf | Loading a save throws every broken pane's shards again (`RecalcThink`, `0x1010ff40`) | Fixed: not thrown again |

| Stacks | Ten stackable items give their limit as `stacklimit` 100 (`// maximum number in the stack`), a key neither DLL reads (both read `stack_limit`, `GetInt("stack_limit", 10)` at `vampire.dll` `0x1025a395`): their limit is the default 10, as players of the original know it ([containers.md](scripting/containers.md#stacks)) | Kept (the game as shipped) |
| Stacks | A container's or vendor's item the player already carries is not shown unless it has `ammo` art, so the ten stackables without it (drugs, rings, watches, stereo) cannot be taken once one is carried, though they would merge (`0x1016dfa4`; *to confirm in the game*) | Fixed: a stackable carried is shown by its own art and can be taken |
| Stacks | Buying what is carried already charges its `ammo_worth` (123 by default); no effect with the shipped data | Kept |
| Stacks | `GiveAmmo` ignores the limit; merging adds 1, not the incoming item's count | Kept (not built) |
| Stacks | `Inventory_Insert` takes a free slot before merging, so with a full bucket a given unit is lost | Kept (slots not modelled) |
| Stacks | `vbarter sell` or `give` typed at the console moves an undroppable item and pays: only the client's "Can't Sell" stops it | Kept (no console) |
| Stacks | Vendors never lose their non-stackable goods when bought | Kept |
| Sound DSP | Preset algorithms `FEEDBACK4` and `MOD3` run their last processor and return an earlier one's result; `RVA`'s room delays space the largest dimension by the other pair's gap; `AMP` stores its `vfeed` and never uses it, and tests its clip threshold (scaled to 32767) against 4096, so only thresholds below 0.125 clip ([AUDIO.md](AUDIO.md#room-effects)) | Kept (no shipped preset the game reaches uses them) |
| Character sheet | The line between a discipline's name and its dots (`VUnderscoreLabel`, `client.dll` `0x1017d5b0`) describes its row without setting the level, so the box tells of the level of whichever dot was pointed at before, another discipline's included ([UI.md](UI.md#the-description-box)) | Fixed (the line counts as the name) |
| Sound DSP | The spatial pass pushes two equal sides apart by moving the right one, so in the open the right ear hears everything 25 ms after the left ([AUDIO.md](AUDIO.md#room-effects)) | Kept |
| Auto Renew | A discipline restarting itself (`AutoRenew`, `vampire.dll` `0x100d94a0`) passes its level to `PostRaise` as both the levels added and those there, so its new time is `Initial_N` at twice its level (Auspex 1 gets 24 s, not 20) ([disciplines.md](scripting/disciplines.md#using-one)) | Kept |
| Discipline durations | `Initial_N` and `Add_N` are read as `(int)` of the float, so Blood Healing's 0.1 s is 0 (its timer runs out at once) | Kept |
| Blood Healing (mods give it) | The healing it hurries waits for the next point's old time, up to 2 s, or 4.4 s with aggravated damage, of the 5 s it lasts; and used again while on it takes a blood point for no more time ([disciplines.md](scripting/disciplines.md#blood-healing)) | Fixed (at once; as long again) |
| A hit's jerk | The way it came is worked out only if its x or its y is above 0 (`DamageFlinch`, `0x103229d0`; *inferred:* "is not 0" was meant), so a hit going south-west, a quarter of all, jerks as one straight from behind does ([melee.md](scripting/melee.md#the-flinch)) | Fixed |
| Presence | The knockback of those it mesmerizes is a schedule that takes the place of the trance the same hit has just set (`0x101de9bd`, then `0x102a01b0`), so the trance is not seen ([disciplines.md](scripting/disciplines.md#knocked-back)) | Fixed (the trance after the step back) |
| Presence | The penalty an enemy's attack feats take is its "shaky hands" level, written only while it stands within the bearer's effect radius and cleared only when no one has Presence on (`UpdatePresenceEffect`, `vampire.dll` `0x10323092`, `0x10322c05`): one that walks out of the radius keeps the penalty until the Presence ends ([disciplines.md](scripting/disciplines.md#presence)) | Fixed (gone at its next look) |
| Presence | The view punch of a player under another's Presence looks up `Presence_Jitter_Hand` and then reads `Presence_Jitter_Speed` again (`0x1032300c` takes the table kept in `edi`), so the hand's table (10) is never used; and with several bearers a friend's benefit is that of the farthest, the band numbers' highest being kept | Kept (neither built) |
| Trait effects' items | A group going on takes an item its modifier gives as `-N` N + 1 times (`vampire.dll` `0x101f856a`: the loop counts from N + 1; a reaction's the same, `0x101f8598`), where its coming off gives N back; unseen while a character holds one of each ([disciplines.md](scripting/disciplines.md#effects)) | Fixed (N) |
| Obfuscate's stealth attack | A melee blow from Obfuscate's cover has its damage multiplied by the level's `Obf_StealthAtk_Bonus_Percent` over 100 (`MeleeHit`, `vampire.dll` `0x10257ed7`). The shipped `rules.txt` gives levels 1 and 2 a percent of 0, meaning no bonus, so a punch or swing that breaks Obfuscate 1 or 2 does no damage at all; so does one landing after Obfuscate ran out (the getter's 0 for no level, `0x101e8f20`) ([perception.md](scripting/perception.md#obfuscate)) | Fixed (a percent of 0 is no change: `sim::stealth_attack_scale`) |
| Blocking's bonus | The loading tip says that blocking gives "a bonus to Defense ... equal to your Dexterity" (`loadingtips.txt`). Nothing was found that gives one: the defence is rolled alike with the guard up or down (`0x103463b0`), and the defence feat's third part, `Defense_Mod`, is commented out in `feats.txt` and unknown to `vampire.dll` ([melee.md](scripting/melee.md#a-guard-worth-raising)) | Fixed (the guard adds it) |
| Stealth volumes | A character's stealth bonus (`m_nStealthBonus`) is saved, and a load inside a `trigger_stealth_mod` touches the volume again, adding its `stealth_modifier` once more. Each load inside sp_tutorial_1's sneaking yard adds 2 to Sneaking that stays after the player leaves. Seen 2026-12-08 in a session loaded in the yard: `debug_stealth_toggle` read 5 inside and 3 outside, where the feat is 1 and the volume is worth 2 ([perception.md](scripting/perception.md#stealth)) | Fixed (the world keeps which volumes the player is in, so a load neither adds nor drops it) |
| Andrei's change | His `TransformationStart` (`vampire.dll` `0x103ab320`, also his `Precache`) gives him `models/character/npc/unique/hollywood/andrei/andrei_no_mouth` without `.mdl`. The engine keeps a model's name exactly as given (`CModelLoader::FindModel`, `engine.dll` `0x200b87a0`) and opens the file by it (`0x200b8b5c`, through the filesystem's open at `0x2003d010`). Only `andrei_no_mouth.mdl` ships, so it says "Model %s not found!" and loads `models/error/missing.mdl` in its place, a small yellow marker. So for the two seconds of his change into the beast, his human body is drawn as that marker, fading out as the beast fades in. Read from the code; not seen in the running game ([disciplines.md](scripting/disciplines.md#the-bosses-change)) | Fixed (`andrei_no_mouth.mdl`) |
| Andrei's charge | `TASK_VSABBATLEADER_CHARGE_IDLE` ends 1 s after `m_fTaskStartTime` (`vampire.dll` `0x103a9055`), but Andrei's own tasks never set that time; only the boss's `StartTask` does, here at the schedule's first task. So the hold is timed from the schedule's start: of its second, `CHARGE_INTO` takes 0.83, and he holds the charge only about 0.17 s. *Inferred:* a second of holding was meant ([andrei.md](scripting/andrei.md#the-charge)) | Kept |
| Andrei's `CheckStuck` | Pushing him out of the player (`0x103ab580`), it tests his height against the player's with the player's own vertical extents at his origin (the registers still hold them), not his ([andrei.md](scripting/andrei.md#his-choice)) | Kept |
| `func_brush`'s `Enable` | `Enable` shows a brush that is off (`vampire.dll` `0x1013e3a0`), but off is hidden as `ScriptHide` hides, and a hidden entity takes no input except `ScriptUnhide`: a brush that starts disabled or was sent `Disable` can never be enabled. `sm_warehouse_1`'s three broken windows start disabled and are sent `Enable` by the explosion, so the blast leaves the panes whole ([triggers.md](scripting/triggers.md#map-logic)) | Kept |
| `LookAtEntityCenter` | Sets the look's mode to 1, the eyes, as `LookAtEntityEye` does (`0x10325a30`); mode 2, the entity's centre, has its code (`0x10325670`) and nothing that sets it ([ANIMATION.md](ANIMATION.md#eyes)) | Kept |

## A limit kept on record

- **A maker's keys go into a 4,096-byte buffer** with no length check ([zombies.md](scripting/zombies.md#a-limit-of-the-original-kept-on-record)). No shipped maker comes near it. OpenBL has no such buffer, but the figure is kept should a limit be wanted.

## Dead or unfinished code

| Where | What never runs | Page |
|---|---|---|
| Andrei's dive | With no dive node 40 units or more from the player, `SELECT_DIVE_OUT` completes with no node, and `DIVE_OUT_WARNING` and `DIVE_OUT` read it unchecked: a crash. `la_bradbury_3`'s six dive nodes lie hundreds of units apart, so the player is never that near them all. OpenBL brings him out where he went in | [andrei.md](scripting/andrei.md#where-openbl-differs) |
| Zombie makers | `SetZombieAIType` inputs: written, never registered | [zombies.md](scripting/zombies.md#dead-or-unfinished-in-the-original-not-worked-on) |
| Sound DSP | `dsp_speaker` (39): its pass waits on a byte that is cleared every mix and set nowhere, so it never runs, and a sound flagged as a speaker's (0x40) and not dry is mixed in no pass at all; `dsp_automatic` has a slot that is never applied; `sp_tutorial_1`'s 17 room volumes (`trigger_environmental_audio`) all start disabled and have no name, so nothing enables them and the tutorial plays without room effects | [AUDIO.md](AUDIO.md#rooms) |
| Player's jumps | The air states Hop (2), Maintain (5) and Descent (6): `SetAnimation` maps them to `ACT_HOP`, `ACT_LEAP_ASCEND` and `ACT_LEAP_DESCEND`, but the movement never sets them (its writes to `m_VAirMovement` are 0, 1, 3, 4, 7, 8, 9), so those sequences never play. OpenBL plays the leap's two when the body is flung higher than a jump goes | [CAMERA.md](CAMERA.md#the-players-body) |
| Zombies | `TASK_VZOMBIE_ATTACK_GATE`, `_ATTACK_PLAYER`: in no schedule | 〃 |
| Zombies | `COND_VZOMBIE_PLAYER_ATTACKED`, `_TOOCLOSE`: never set | 〃 |
| Zombies | `AttackNearestGate` and `AttackNextNearestGate` run the same code | 〃 |
| Zombies | The template's `DeathGibParticle`: a getter nothing calls | 〃 |
| Zombies | `SCHED_VZOMBIE_IGNORE_INVESTIGATE_UNKNOWN_ATTACK`: never chosen | 〃 |
| Blood | The HL2 blood sprite: `TE_BloodSprite` is an empty `ret`, the client's spray after it too, and `FX_Blood` has no callers | [damage.md](scripting/damage.md#what-the-original-leaves-dead) |
| Blood | `UTIL_BloodDrips`' German remap (from HL1) | 〃 |
| Animals | The startle: its flag `DO_STARTLED` is never set | [animals.md](scripting/animals.md#dead-or-unfinished-in-the-original) |
| Animals | `SCHED_VANIMAL_FLEE`, `_LOITER`, `_INTERACT`, `_WAIT_AT_CROSSWALK`: never chosen | 〃 |
| Rats | `TASK_VSCURRYING_MARK_EVADE_FAIL` marks nothing | 〃 |
| Animals | `friendship_level`, `warn_range`, `conflict_range`, "player attacked me": unused by rats (they are the dog's) | 〃 |
| Dog | `npc_VDog` is in no map; its bite needs a weapon, which the kit its template names has commented out, so it could hurt nobody. Built, and it bites | [animals.md](scripting/animals.md#the-dog) |
| Werewolf | `HINT_WEREWOLF_WINDOW_LEAP` is wired but rejected by `FValidateHintType`; rock, patio and slow-right squeeze moves unused | [werewolf.md](scripting/werewolf.md) |
| Werewolf | Zone bits 0x8 and 0x10 (zone types 4 and 5): written, read by nothing, used by no zone | 〃 |
| Werewolf | The "player is Malkavian" flag: computed, never read | 〃 |
| Werewolf | `VICTORY_DANCE`: chosen only for a hint that cannot be null | 〃 |
| Werewolf | Its roar, sniff and search at a player out of reach (`SCHED_VWEREWOLF_UNREACHABLE`): chosen only while one of its interrupts holds, so cut at the next think | 〃 |
| Werewolf zones | The zone_type 0 "location markers" (point_targets hidden and shown, read by nothing) | 〃 |
| Observatory map | `float691()` in griffith.py, never called; `debug_switch`, which skips the intro, ships in the map | 〃 |
| Feeding | `camfeed_pitch_min` and `camfeed_yaw_end`: registered, never read | [feeding.md](scripting/feeding.md) |
| Fortitude's looks | Render fx 0x19, the steady `highlights/Fortitude_character`, and 0x18, `models/character/fortitudeskin` over the body fading out over a second: the client draws both (`client.dll` `0x10092f7d`, `0x100930c3`), the server sets neither (it only clears 0x19 as `Fx_Fortitude` comes off). `models/hands/FortMHandTop` and `FortMHandBottom` are loaded beside them and no use of them was found. *OpenBL* draws the first, faintly | [disciplines.md](scripting/disciplines.md#fortitude) |
| War form | `events_player`'s `OnWolfMorphEnd` (`playerevent_end_wolf_morph`, the fourth of its outputs) is fired by nothing: every caller of the events' list (`vampire.dll` `0x10750cb4`) passes another number, and both the change into the beast and the change back fire `OnWolfMorphBegin` (`0x101f88fa`, `0x101f918e`). No map connects either ([disciplines.md](scripting/disciplines.md#the-war-form)) | Fixed (fired as a change ends) |
| War form | The double of the change (render fx 31), setting up its own bones, means to have the player set up theirs, which is where both skeletons are changed; but it asks whether its partner's render fx is 31 too, where the player's is 30 (`client.dll` `0x10091f5b`), so it never does: drawn before the player in a frame, the double stands in its own pose for that frame | Not applicable (OpenBL changes both in one place) |
| Fx traits | `Fx_Red_Filter` (a red screen fade that stays), `Fx_Supernatural_Level` and `Fx_Model_Protean4` (which does nothing): handled or named in `vampire.dll`, set by no trait effect group. `gangrel_male_beastial.mdl` ships beside the Gangrel's body | [disciplines.md](scripting/disciplines.md#the-fx-traits) |
| Physics | `prop_physics` flag 8: only Source's unused gravity gun reads what it withholds | [physics.md](scripting/physics.md) |
| NPCs | `OnIncapacitatedEnd` is fired by `TASK_MAKE_OBLIVIOUS` with 0 (`0x102a72e3`), and the 35 schedules that run the task all give it 1: an NPC tells the map when it is taken out and never that it is back. The maps connect it all the same (`sm_beachhouse_1`'s and `sm_hub_1`'s people). OpenBL fires it as the NPC comes round | [reactions.md](scripting/reactions.md#schedules-from-scripts) |
| Cops | A landmark's `OnDelaySpawnOneCopCar` and `OnDelaySpawnTwoCopCars` are in its output table and fired by nothing | [reactions.md](scripting/reactions.md#cops) |
| Locks and computers | `OnSkillBotch`: the skill roll is made without dice (`0x1020b090`), so its botch (`0x1020b1f0`) cannot come | [locks.md](scripting/locks.md#the-attempt) |

## Mistakes in the shipped data

The ones found while building OpenBL's features, below; a survey of the whole of the data (dialogue, level scripts, map I/O, `vdata`, sound schemes) is in [CONTENT_ISSUES.md](CONTENT_ISSUES.md).

| What | Page |
|---|---|
| 125 lines in 100 materials comment out with `\\` instead of `//`, shifting the keys after them | [formats/materials.md](formats/materials.md) |
| All 3,257 models compiled as static props store their tangents a quarter turn off their texture, so a `$bumpmap` on one is lit from the wrong side. *Fixed:* turned as the model is read | [RENDERING.md](RENDERING.md#normal-maps-on-models) |
| 115 of 10,913 `$basetexture` references name textures that do not exist (typos, moved files) | 〃 |
| `models/gibs/glass-gib.vmt` opens its block with `}`: the panes falling from broken glass are plain untextured `VertexLitGeneric`, not the translucent glass written | 〃 |
| The lines for a save refused in a cutscene and in a frenzy are the wrong way round: message 70, a cutscene's, is "Cannot save while frenzying", and 71, a frenzy's, "Cannot save while in cutscene"; both types are named `NoSave_Cutscene`. *Fixed:* each has its own | [formats/openbl_saves.md](formats/openbl_saves.md#when-it-cannot-be-saved) |
| A frenzy while Obfuscate is up can crash the game (the owner's report; not traced). *Not so here:* a frenzy is run at every level of it, with either ending, starting or being fed on meanwhile (`tests/test_frenzy.cpp`) | [scripting/frenzy.md](scripting/frenzy.md) |
| `hw_netcafe_1`'s third point (`a3`) for the szlachta from the rafters lies under a fallen bed he does not fit under: he stands before it for good. *Not so here:* he goes on to the next | [scripting/patrols.md](scripting/patrols.md#where-openbl-differs) |
| `hw_netcafe_1`'s szlachta in the editing room has a model with no walk (`tzim3_test.mdl`), and slides | [scripting/andrei_blood.md](scripting/andrei_blood.md#not-built) |
| 58 zombie makers name `item_w_fists_zombie`, which is no item (the zombie is armed anyway) | [zombies.md](scripting/zombies.md#original-bugs-openbl-leaves-out) 8 |
| `hw_luckystar_1`'s werewolf prop is sent `dance01`; its model has `dance` | [props.md](scripting/props.md) |
| 58 lip-sync words end before they start | [formats/lipsync.md](formats/lipsync.md) |
| The particle template's note on `timescale` ("2.0 would make them last twice as long") is the wrong way round: the engine multiplies the rate they age at. *Fixed:* as the engine has it | [PARTICLES.md](PARTICLES.md) |
| `particleimpacttable.txt`'s comments give stale material letters for six materials | [damage.md](scripting/damage.md#impact-effects) |
| 51 I/O sends in `sp_observatory_2` name hints and door parts that do not exist (the relays were written for a fuller set) | [werewolf.md](scripting/werewolf.md) |
| The experience table calls the crush "Killed the Werwewolf" | 〃 |
| Six terminals name the Hacking their email needs where the engine never looks, so five need another (the Fu lab's 1 for 7, the net cafe's 5 for 2, 3 and 4, the museum's 2 for 3). Kept | [computers.md](scripting/computers.md#hacking) |
