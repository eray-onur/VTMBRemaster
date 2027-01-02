# The Sheriff

The last fight of `la_ventruetower_3`: the Sheriff in LaCroix's office (`npc_VSheriffMan`, targetname `sheriff`, `vampire.dll`'s `CNPC_VSheriffMan` on `CNPC_VVampireBoss`), and on the roof the bat he becomes (`npc_VManBat`, `ManBat`, `CNPC_VManBat` on `CNPC_VVampire`). What follows is read from `vampire.dll`; where OpenBL differs is said so.

## The map

| Entity | What it does |
|---|---|
| `sheriff` (`npc_VSheriffMan`) | `stattemplate` `SheriffMan`, `Sheriff_Battle.mdl`, `additionalequipment` `item_w_sheriff_sword`, `soundgroup` `Sheriff_Manbat`, `is_bossmonster` 1, neutral to the player until `StartAttacking`. `OnFinishTransformation` → `logic_sheriff_to_manbat` |
| `trackc1` (`camera_track`) | The opening shot: `OnAnimationCompleted` → `sheriff`, `StartAttacking` |
| 15 `info_node_bach_teleport_1` (hint 17000), 19 `info_node_chang_ledge` (18003), 1 `info_node_chang_column` (18001) | Where he teleports to, the ledges he leaps between floors from, and the room's centre |
| `camping1` to `camping10`, `LL_left`, `LL_right`, `UL_left`, `UL_right` (`trigger_multiple`) | Send `sheriff` `CampEnter`, `CampExit` and `StairsEnter`, which `CNPC_VSheriffMan` does not take: nothing happens |
| `logic_zap_player` (`logic_relay`) | Triggered by the Sheriff's code at his "death": a white fade, the player and the Sheriff teleported (`teleport_player`, `teleport_sheriff`), the player's disciplines ended and taken (`RemoveDisciplinesNow`), a controller NPC for the player, the camera's `logic_shot3` after 0.3 s, and `sheriff`, `StartTransformation` after 0.2 s |
| `logic_sheriff_to_manbat` (`logic_relay`) | From `OnFinishTransformation`: `Manbat Wallbreak` sounds, `sheriff` is killed (removed), `ManBat` is unhidden, `logic_scene` runs and `logic_makehole` 3.3 s later |
| `logic_scene` (`logic_relay`), `logic_choreo` (`logic_choreographed_scene`) | The flight to the roof: `Manbat_Trans.vcd` on `ManBat` and `!playercontroller`, both moved by `models/cinematic/LA/VentrueTower/Manbat_Trans.mdl` (the woman's by `Manbat_Trans_Female.mdl`). The bat takes the player up, out through the wall (`logic_makehole` breaks it 3.3 s in) and over the roof. `position_end` 3 leaves both where the animation ends ([choreographed_scenes.md](choreographed_scenes.md)): the bat in the sky, the player 312 units over the helipad, onto which they fall. `OnCompletion` takes the controller away and gives the view back |
| `ManBat` (`npc_VManBat`) | `stattemplate` `ManBat`, `manbat.mdl`, hidden at the start, squad `ManBat Squad`, `is_bossmonster` 1. `OnDeath` → `logic_zap_to_chambers` |
| 13 `info_node_manbat_fly_to_point` | `ManBat 1` to `5` (where he flies), `ManBat Divepoint 1` to `3` with a `Bottom` each (where he dives off the roof), two `ManBat Landpoint` |
| `Spotlight 1`, `Spotlight 2` (`prop_switch`) with `Spotlightbeam 1`, `spotlightbeam 2` (`trigger_multiple`) | A switch enables its beam's trigger and its sound; a beam touched sends `ManBat`, `ManBatStun` |
| 3 `npc_maker` | Cops (`OnSpawnNPC`: `SetRelationship` `ManBat D_HT 10`, `ManBat_Minion D_HT 5`) and `ManBat_Minion`s |

## The Sheriff in the office

**Before the fight** he has no enemy. `StartAttacking` (`0x103b1470`) gives him the player as an enemy (relationship hate, priority 10), sets his fight on (`+0x66e6`) and notes the time as that of his last teleport (`+0x5d9c`). Until then his schedules are his base class's.

**His sword.** `item_w_sheriff_sword` (lethality 16, aggravated) is of a class of its own, `CWeaponMelee_Sheriff_Sword`. Its activity table (`0x10670110`, 111 rows) turns each activity into one named for it: `ACT_MELEE_ATTACK` into `ACT_MELEE_ATTACK_SHERIFFSWORD`, `ACT_AIM` into `ACT_READY_SHERIFFSWORD`, and so the blocks, the dodges, the knockbacks and the finishing moves. His model has them in `sheriffsword.mdl` (46 sequences: four combos of three strokes, the far, running and jumping attacks, the heavy one). It has no `ACT_RUN_SHERIFFSWORD`, `ACT_LEAP_SHERIFFSWORD` or `ACT_LAND_SHERIFFSWORD`, so his run, leap and landing are the plain ones. The item's file gives `anim_prefix` `sheriff_sword`, which names none of them. OpenBL takes a melee weapon's activities from that prefix, which holds for every other one but the zombie fists, so until 2026-12-26 it found him no attack: he stood unarmed and never struck. `NpcCombat` now names this class's activities by its table (`melee_class`).

**He cannot die.** His `OnTakeDamage_Alive` (`0x103b0ea0`) works the blow's damage out, and when his health would not outlast it he takes no more damage at all (`m_takedamage` 0), sets `COND_VSHERIFFMAN_DEAD` and his dead flag (`+0x66e5`), and that blow and every later one is taken as 0. A blow while he is hidden in a teleport (`+0x66e4`) is 0 too. His next `SelectSchedule` sees the flag and runs `KillSheriff` (`0x103b10f0`): the map's `logic_zap_player` is triggered and the sword in his hand is put away and removed. The relay then has him change shape (above).

**Teleports.** `SCHED_VSHERIFFMAN_TELEPORT` stops him, picks a node, hides him, moves him and shows him again, all in one think: he is gone from one place and at the other at once.

- *The node* (`SelectTeleportNode`, `0x103b0630`): among the hints of type 17000, 18002 and 18003, the one with the lowest 0.6 × min(d, 1000) / 1000 + 0.4 × a, where d is its distance from the player with the height counted a hundredfold (so a node on the player's floor) and a, 0 to 1, how far the node lies from straight behind the player (the angle between the player's facing and the line from the node to the player, over 180°). Left out: a node under 100 from the player by that measure, and one that is not clear (`PositionClearForTeleport`, `0x103b0c70`): within 100 of the Sheriff, of where he last teleported to, or of the player. So he comes out close behind the player. With no node the schedule fails and he goes on as he was.
- *Hidden* (`TASK_VSHERIFFMAN_HIDESHERIFF`): his hidden flag is set (he takes no damage), his sword and he are not drawn, and `sheriff_teleport_emitter` bursts where he stood.
- *Moved* (the boss's `TASK_VVAMPIREBOSS_TELEPORT_IN`, `0x103c5ac0`): to the node, facing as it does.
- *Shown* (`TASK_VSHERIFFMAN_SHOWSHERIFF`): drawn again with his sword, `sheriff_teleport_emitter` again, the time noted and his health marked for the next teleport.

The DLL also holds a swarm of bats that would fly from the one place to the other for a second and a half (`SpawnTeleportBats`, `0x103b03b0`, an entity `sheriff_teleport_bats` of `BatSwarm.mdl`; `SetTeleportVelocity`, `0x103b1860`; `TASK_VSHERIFFMAN_WAIT_FOR_TELEPORT`). Nothing calls them and the schedule has no such task: left over, and not built.

**When he teleports.** His `SelectSchedule` (`0x103ae8c0`), once the fight is on, asks in this order:

1. The cvar `sheriff_force_teleport` above 0: it is set back to 0 and he teleports (a debug aid).
2. The player on the lower floor and he on the upper: `SCHED_VSHERIFFMAN_EXTREME_JUMP_DOWN`. The player on the upper and he on the lower: `SCHED_VSHERIFFMAN_EXTREME_JUMP_UP` (below).
3. He has lost 5% of his full health since he was last shown (`0x103c6a20`: the damage taken since the mark over his full health; the mark is made at his spawn and at each showing) and that was more than 3 s ago: a teleport.
4. Otherwise his base class's choice, in which he also teleports wherever another NPC would give the player up as out of reach (`COND_ENEMY_UNREACHABLE`, in the melee choice `0x103af960` and the ranged one `0x103afdb0`).

**The two floors.** The room's heights are read once (`CacheFloorHeights`, `0x103b1510`): the height of the centre node (`info_node_chang_column`) is the lower floor's, that of a ledge node the upper's. Somebody is on the upper floor when nearer the ledges' height than the centre's (`CategorizeHeights`, `0x103b1680`).

**The leaps.** A leap down goes to the ledge node nearest himself (`SelectLedgeNode`), then from there to the centre node; a leap up goes to the centre node first and from there to the ledge node nearest the player. He runs to the first, faces the second, and jumps (`SetupJump`, `0x103b1300`): an arc from where he stands to the node whose top is 400 over the higher of the two ends. Where he lands `sheriff_landblast_emitter` bursts and the player within 300 units is hurt (`CausePlayerAOEDamage`, `0x103c7230`: the template's `SpecialMoveADamage`, 25 dice, and its knockback). The landing's sequence (`Jump_Land_Attack`) has hit records of its own, a segment of 60 units along his sword over its first half, so the sword strikes whom it meets as he comes down: any sequence with hit records does (`MeleeSwingUpdate`, `0x10346cd0`, steps whatever sequence the character plays). A leap that fails at any step (no node, no path) becomes a teleport.

**His change.** `StartTransformation` (`0x103b15e0`) starts `SCHED_VSHERIFFMAN_TRANSFORM_TO_BEAST`: his activity set to `ACT_SHERIFF_TAUNT` (it plays through what follows) and at once the bosses' change ([disciplines.md](disciplines.md#the-bosses-change)): a double of `manbat.mdl` (an `npc_VSheriffMan`, as his `NPCInit` names it) where he stands, he fading out and it in for two seconds, then he takes the model, stands idle, and 0.1 s on `TASK_VSHERIFFMAN_FINISH_TRANSFORM` fires `OnFinishTransformation`. The map's relay then removes him and shows the real bat.

**What OpenBL does.** `game::Sheriff` ([sheriff.hpp](../../src/game/include/openbl/game/sheriff.hpp)) is the man: his choice at the end of each of the melee's schedules, and at once where the player goes to the other floor or out of his reach; the teleport, the two leaps with the landing's blast and stroke, the blow that would kill him and the relay. Between them he fights with his sword as any NPC does. His state is saved with him (`sim::SheriffState`). Tests: `tests/test_bach.cpp` ("Sheriff"). *OpenBL's:* a leap's arc falls at 800 units/s², as the Chang brothers' does; a run to where he leaps from that has not got there in 12 s becomes a teleport; his landing's stroke lands once; `OnFinishTransformation` fires as the change ends, not 0.1 s later; beaten, his sword is taken out of his kit, so a loaded game does not give it back; from `StartAttacking` on no noise turns him (OpenBL's hearing would turn him to his own landing before the melee had him; the original's enemy holds him). Not built: the cvar `sheriff_force_teleport`.

### The Unofficial Patch's bats

With its "plus" content on (`G.Patch_Plus`), the patch adds bats to this fight, all by its map and scripts (`vamputil.py`).

- **The swarm under the dome:** as the ballroom's door opens he plays `Summon` and 14 `prop_dynamic`s, `Swarm_1` to `Swarm_14`, are shown. Their origins are written with commas, of which OpenBL read only the first number until 2027-01-01 ([formats/maps.md](../formats/maps.md)).
- **The bats after some hits on him** (`HitCounter`, the sixth to eighth): an `npc_VHuman` named `Bats` is made where the player stands, given the player for a parent and the model `bats_group_01.mdl`; it flies in (`fly_in`), circles the player (`loop_around`), after 6 s takes 2 to 4 blood, and flies off (`fly_out`). Until 2027-01-01 they hung in the air in one pose where they were made: nothing rode the player ([engine_census.md](engine_census.md#setparent-and-clearparent)), and a character whose model has no idle sequence, as this one's, played nothing it was asked to (`CharacterRenderer::add_character`).
- **His blade** (`blade_plus`), shown over the roof, falls to it ([physics.md](physics.md#items)).

Checked off the screen on 2027-01-01: each of the three, the bats with the player moved while they circled.

## The bat on the roof

`npc_VManBat` flies: `SetFlyMode` (`0x1038c170`) gives him `MOVETYPE_FLY` and `NAV_FLY`. He does not fight as other NPCs do; his `SelectSchedule` (`0x1038e340`) is all of his choice:

1. Not flying: `SCHED_MANBAT_FLY_START` (his minions told to stand back, the next fly node found, `Take_Off` towards it at 200, the minions sent in again, the flight to the node).
2. Flying, an attack not over (his state not 0): `SCHED_MANBAT_FLY_CONTINUE`, the next fly node.
3. `COND_HEAVY_DAMAGE`: `SCHED_MANBAT_FLYBY_ATTACK_CLEANUP` (he rises 10 units, the minions go in).
4. The cvar `manbat_screech_always`: the screech.
5. Otherwise a number from 1 to 10: 1 the missile, 2 the screech, 3 the cop toss, 4 to 6 the swoop, 7 to 10 the next fly node.

**Nodes.** All are `info_node_manbat_fly_to_point` (hint 20000) found by name within 5000 units (`0x1038e480`): `ManBat <n>` for the flight, n going up from 1 and starting again at 1 when there is no next; `ManBat Divepoint <n>` and `ManBat Divepoint <n> Bottom`, n drawn from 1 to 3; `ManBat Landpoint`; `ManBat Script Node <n>` for `ManBatFlyBegin`.

**Flight** (`0x1038b370`, each think): towards the node at 700 units/s when it lies more than 30 units below him, else 500, his velocity changed by no more than the cvar `manbat_delta` (600) a second on each axis, his fall by three times that. A hull trace a tenth of a second ahead that hits something sends him straight up instead. He is there when the distance left is under a fifth of his speed. Flying, he plays `Fly_Flap` for 2.3 s and `Fly_Glide` for 4 in turn, `Bank_Left` or `Bank_Right` when the way turns more than 30°, and `Fly_Flap` when he climbs at 30 or more (`0x1038e720`). Where he has not moved for half a second he bursts `sheriff_teleport_emitter` and is put at a dive point drawn from the three.

**The swoop** (`SCHED_MANBAT_SWOOP_ATTACK`): minions back, then he flies at the top of the player's head (their origin, their height and 1 over it), one of `fly_by_1.wav` to `fly_by_3.wav` sounding once within 400 units, and on for a second (his state 9) before the minions go in. Nothing in his code strikes: the flight's own sequences carry the hit, `Fly_Flap` and `Fly_Glide` having hit records over their whole length (a segment of 200 units, knockbacks `ACT_KNOCKBACK_FLYING_INTO_*`), so his body strikes what it flies through, with his weapon's dice (`item_w_manbat_claw`, given at his `Precache`: lethality 26, aggravated), and throws it.

**The screech** (`SCHED_MANBAT_SCREECH_ATTACK`): minions back, he flies to 150 over the player, plays `ACT_MANBAT_SCREECH` (`screech.wav` at its start) and `Screech` (`0x1038e9c0`) runs: `Manbat_screechcone_emitter` on his `Bip01 Jaw`, and on the player a shake (amplitude 2.5, frequency 0.2, 3 s, wherever they are), a knockback away from him (`0x10344f80` with kind 2: the flying one, thrown at the least speed), their moves slowed (`BeginSlowEntity`, 500 of `Encumbrance`), their hearing dulled (room effect 16) and `Manbat_player_emitter` and `Manbat_blast_player` on their `Bip01 Spine` (the second names an emitter the game does not ship: nothing shows) and `HUD_Manbat_emitter` at the middle of the screen (attach type 14), all for 15 to 25 s (`0x1038f020` ends them, at his death too). Then the minions go in, he flies to the next node and goes on to `SCHED_MANBAT_FLYBY_ATTACK`: he flies to the player's head, is put 10 units to his side of it, and strikes (`TASK_MELEE_ATTACK1`, `Melee_Attack`, a segment of 25 units).

**The missile** (`SCHED_MANBAT_MISSILE_ATTACK`): he flies to a dive point, dives to its `Bottom` under the roof's edge, is put at another's `Bottom`, takes up something (`GrabMissile`, `0x1038f2c0`: a `prop_physics` of `ThrowTaxi.mdl`, `supportb.mdl`, a security guard's corpse or a prostitute, one in four each, hung from his `Bip01 R Foot`), waits up to 5 s, rises to that dive point, and throws (`ACT_THROW`; at its end `0x1038f790` gives the thing a ballistic velocity at the player's origin and 48 over). Each thing has its row in a table (`0x10640ce0`): its model, the bone it is taken by (`Bone01`, `Bone01`, `Bip01 R Foot`, `Bip01 R Neck`), a number (50, 35, 20, 20, given to the prop's slot `0x2fc`; what it is was not traced) and the `params_explosion` it bursts with: the taxi's is the map's `Cab_Explosion` (5 dice within 500 units, a light, a shake, `Explosion2_emitter`, `Manbat_Cab.wav`), and the taxi alone gets the prop's flag `0x10`; the others name none. What the thing does to the player is the physics' doing. A missile not thrown in 20 s goes.

**The cop toss** (`SCHED_MANBAT_COP_TOSS`): the nearest entity named `Cop` flown at as the player is; reached, he plays `Melee_Attack`, and at its end the cop is removed and a thing of the cop's model hangs from his foot instead, which he carries to a dive point and throws as a missile.

**Minions.** `ScareMinions` (`0x1038fc80`) makes every living `ManBat_Minion` fear his enemy and oblivious; `RouseMinions` (`0x1038fd40`) wakes them, has them hate it again and puts each straight into its fight (`0x102ae840`: the combat state, and its schedule chosen anew, whatever it was at). So they keep clear while he attacks and come back after (`NpcReactions::scare`, `NpcReactions::rouse`). Their weapon is their template's: `ManBatMinion`'s starting kit (`items.txt`'s `StartingEquip`) is `item_w_claws`, and their maker names none. Until 2027-01-02 OpenBL gave an NPC only the weapon its map names, so they stood where they were made, and once scared off went on cowering (the owner's report); an `npc_VHumanCombatant` of which the map says nothing takes the first weapon of its template's kit now (`Npc::spawn`). No other in the game's maps is such a one; `sm_hub_1`'s Chunk and `sm_medical_1`'s `clinic_guard` have `additionalequipment` 0 and a kit with an anaconda in vanilla's tables, and whether the original arms them was not checked.

**The spotlights.** A beam touched sends `ManBatStun` (`0x1038fa50`): `SCHED_MANBAT_FLY_STUN`. He drops what he carries, falls to `ManBat Landpoint` in an arc (`fall.wav`), writhes there for 10 s (`ACT_MANBAT_WRITHE`), then gets up (`ACT_GETUP_BACK`, `0x1054`), at whose end (`0x1038d865`) the nearest entity named `Spotlight *` takes its skin 2 at once (`SetSkinFadeTime` 0, `FadeToSkin` 2) and is locked (`CPropSwitch`'s `Lock`), and the nearest `Spotlightbeam <n>` of its number is removed, so each light serves once. Then he takes off again. He does not collide with the beams (`lbeam*`).

**His death.** Only the player's blow takes him under 25 health (`0x1038e880`). Killed (`0x1038e8c0`), the screech's effects end, what he carries drops, the minions go in and he falls. The map's `OnDeath` does the rest.

**His sequences** are named here as the schedules mean them; in `manbat.mdl` each has his name before it (`manbat_GetUp`, `manbat_Fly_Flap`). Until 2027-01-02 OpenBL asked for them without it and found none: he kept the pose he had, writhing in the air after his first stun, and as his blows are his sequences' hit records, neither his body nor his claw ever struck (the owner's report).

**`ManBatFlyBegin`** (`0x1038fa90`) with a count: `SCHED_MANBAT_FLY_SCRIPT`, a flight along `ManBat Script Node 1` to the count. The map does not send it.

**What OpenBL does.** `game::ManBat` ([sheriff.hpp](../../src/game/include/openbl/game/sheriff.hpp)) is the bat: every schedule above, his flight's step, his sequences' hit records stepped against the player (`game::MeleeFighter`), the thing at his foot's bone as it is drawn, and the program's part of the screech (the shake, the throw, the emitters; `Player::set_deafened` for the room effect). His state is saved with him (`sim::ManBatState`). Tests: `tests/test_bach.cpp` ("Sheriff"). *OpenBL's:*

- His body and his claw strike the player once a pass, and are stepped only within 400 units of them; they strike nobody else (the cops are his to throw).
- What he throws hurts the player it strikes (`game::ThrownObject`: 24 bashing dice, as Zygaena's fish), and the taxi bursts where its flight ends, by its `explosion_params`.
- A blow of 20 points or more is the heavy damage that breaks a swoop or a claw off, as for other NPCs.
- The stun's fall is a parabola from where he is to the landing point.
- A new map or a loaded game starts with the screech's effects over.
- A thing whose model has no physics shape is not taken up (the attack goes on to the next node); a cop taken is still gone.
- While the change's scene plays he is the scene's (`logic_choreo`), as any actor with its AI off; his first schedule begins where it leaves him.
- His flight passes through what he carries, and a move that ends against something stops half a unit off it. Ended on the face of a brush entity, the next move began inside it and he hung there until the half second's rule put him at a dive point: the fence at the roof's north edge, on his way up from a landing point.
- The HUD's boss bar shows him while his schedules run. The bystanders' reactions leave him alone: no noise turns him, and a cop's shot does not make him flee.

Not built: `SCHED_MANBAT_FLY_END` (nothing chooses it), the debug cvars `manbat_screech_always` and `sheriff_force_teleport`, his not colliding with the beams (`lbeam*`: a flier here collides with the map alone).

**Checked in scripted game runs** (2026-12-26, after the fight's own): his death, whose `OnDeath` runs `logic_zap_to_chambers` (the fade, `RemoveDisciplinesNow` on the player, and `ending_a_or_b` showing the `trigger_changelevel` the player stands in), loads the ending's map (`sp_endsequences_a` for a story state that is not the other ending's); a save made 24 s in, the bat in flight, loads with him flying and attacking on (`sim::ManBatState`); the change's scene for a woman (`Manbat_Trans_Female.mdl`) plays and leaves her on the roof as it leaves a man. Not tried: play in real time.

**Checked off the screen on 2027-01-02**, under the Unofficial Patch: the whole fight with both spotlights switched on one after the other. Each brings him down, he writhes, gets up, breaks it and flies off with his wings; his body, his claw and what he throws strike; the minions run up, claw, run off as he attacks and come back. In tests the lights in either order, two fights each.
