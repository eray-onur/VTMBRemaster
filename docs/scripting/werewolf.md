# The werewolf (`sp_observatory_2`)

At Griffith Park the player meets Nines at the observatory. A werewolf kills him and hunts the player, who survives until the cable car comes back, or crushes the werewolf between the telescope's doors.

This page is being written as the fight is built. Done so far:
- the map's own classes: [the cable car](#the-cable-car), [the countdown](../UI.md#the-countdown) and the telescope doors' inputs;
- the werewolf's hints and zones;
- the werewolf's hunt, claws and death;
- its hint moves and the trap;
- its teleports and retreat;
- `func_breakable` ([props.md](props.md#func_breakable)).

Not built: its step back when too close, its stuck handling, and `death_attack`'s own blows.

## The fight, start to end

1. **Arrival.** The player rides in on the cable car and is held still until it docks. On the way from the station a trigger walks the player to Nines, and the conversation starts.
2. **The conversation.** Lines 612 and 614 set the park on fire (`startFire()`). On one branch the car leaves during the conversation (lines 662 and 663, `startCar()`); otherwise it leaves as the conversation ends.
3. **The cutscene.** As it ends (`nines_gets_attacked`), the cameras show a werewolf killing Nines. That werewolf and the howling one after it are stand-ins (two `npc_VHumanCombatant`s), killed by the map. At the third camera the 240-second countdown is restarted and shown, and the car is told to come back 210 seconds later. As the cutscene ends (`cutscene_end`), the real werewolf (`npc_VWerewolf`, `werewolf`, hidden until now) is unhidden where the howl was staged.
4. **The hunt.** The werewolf breaks through doors, walls, skylights and stairs to reach the player. Every break is the map's, started by the werewolf's own animations.
5. **The end:**
   - **The countdown runs out.** The car docks about 20 s after the clock shows 00:00. Boarding it runs `playerEscape()` (quest `Alliance` state 4, "Escaped from Griffith Park"), and the car takes the player back to `sp_observatory_1`.
   - **The crush.** The doors' generator is switched on, and the player stands on the telescope platform and opens the doors with the lever. The werewolf comes to reach through them. If the lever closes the doors while it reaches, they crush it. The car is called at once, the countdown stops and hides, and the crush pays `Alliance04` ("Killed the Werewolf"). The player still leaves by the car.

The countdown has no fail state: the player can only lose by dying.

## The werewolf

`CNPC_VWerewolf` (`npc_VWerewolf`, built on `CNPC_VBaseBoss` and the troika NPC). Code: `game::Werewolf` (`src/game/werewolf.cpp`); test: `tests/test_observatory.cpp`.

- **Its template is always `Werewolf`** (its `Spawn`, `0x103caa30`; the map names none). That gives 80 health, Stamina 5, Dodge 5, and full resistance to Dominate, Dementation and Thaumaturgy. It cannot be fed on (`NoBiting`), and it is a boss.
- **Its hull** is `WEREWOLF_HULL`, 80 by 80 by 110 (hull 12). It finds its way by the node graph's links for that hull (`UsedHullBits` 4097 in `sp_observatory_2.ain`).
- **It is hidden** (`StartHidden`) until the cutscene's end unhides it. From then on the player is always its enemy (`TASK_VWEREWOLF_ESTABLISH_ENEMY`). It "sees" them through walls: its `FVisible` is always true.
- **It runs** (`ACT_RUN`, 679 units a second) at the player.
- **Its claws:** `item_w_werewolf_attacks`, one aggravated die at a lethality of 28. The swings are the model's seven `ACT_MELEE_ATTACK_WEREWOLF` sequences, from a close claw to a long leap made from 637 to 768 units off. It picks one as the troika melee does: those made from this distance whose swing passes through the player, by their weights. Their hit records knock the player back. It makes no melee across the telescope platform's step (more than 40 units up or down while either of them is on the platform; `0x103d02b0`).
- **It never dodges, blocks or flinches** (its dodge, block and reaction hooks do nothing).
- **Animation events** (`HandleAnimEvent`, `0x103d88e0`):
  - 1003 fires its current hint's `OnAnimEventN`, the map's door and stair breaks;
  - 2100 shakes the screen from its `Bip01` (amplitude 16, frequency 2, for 2 s, within 1500 units);
  - 2101 plays a sound by what it is doing: its exertion or pain voice for its claws, `smash_door` for its smashes, `death_finale` for its death, and so on;
  - its footstep events are silent (`werewolf_footstep_sounds` is 0).
- **Its door-state input:** `ToggleDoorState` (0 closed, 1 closing, 2 open, 3 opening), which the telescope door `rotdoor1` sends as it moves.

### It can be killed

The original's werewolf cannot be hurt, by two hard-coded layers in its own code:

1. **`NPCInit` sets `m_takedamage` to 1, `DAMAGE_EVENTS_ONLY`** (`0x103cafb5`). `CBaseCombatCharacter::OnTakeDamage_Alive` then skips all damage (`0x1033065a`): every source is refused, bullets, blows, explosions, fire and disciplines alike. Its pain sounds still play.
2. **Its `TraceAttack` sets every blow's and shot's damage multiplier to 0** (`0x103ccc63`).

Its only death is [the trap](#the-trap): closing the telescope doors on it while it reaches through them.

**OpenBL leaves both layers out:** blows, shots and every other damage count against its 80 health.
- **Its death:** whether it dies by damage or by the crush, it plays the crush's finale, `death_finale` (6.4 s), and lies in the `play_dead` pose for good, its body left where it fell.
- **The outputs:** `OnBeginCrushAnimation` fires as the finale begins and `OnFinishCrushAnimation` as it ends. So by either death the map calls the cable car, stops and hides the countdown, and pays `Alliance04` ("Killed the Werewolf").
- **Why the finale:** the original has no health death to copy. Its model has no other death and no `.phy` to ragdoll, and the map listens only to those two outputs.

*Not built yet:* its step back when the player is too close (`SCHED_TROIKA_MELEE_STEPBACK`) and `CheckStuck`.

### Out of sight: teleports and retreat

"Seen" for the werewolf means the player could see it (`EnemyCouldSeeHull`, from its `Bip01`). *OpenBL's* test for that: in front of the player's view, within 60° of it, in clear sight.
- **It teleports out** (`TeleportOut`, `0x103d4a60`) when it has been unseen for 4 seconds (`werewolf_teleport_out_time`) and is more than about 180 units off (`COND_VWEREWOLF_CAN_TELEPORT`). Out, it is hidden and not solid (`CBaseEntity::Hide`, `0x1009d2a0`: `EF_NODRAW`, not `ScriptHide`, so the map's inputs still reach it; until 2026-12-18 OpenBL's never vanished), its hints and zone word are cleared, and it fires `OnTeleportOut`. Fallen through the map into the `underground` zone, it teleports out at once.
- **It retreats** when it has been unseen for 3 seconds (`werewolf_pursuit_unseen_time`) and is over 800 units off (`werewolf_pursuit_distance`), unless the player is on the platform (`ShouldPursueEnemy`, `0x103cf5f0`). Retreating, or unable to reach the player with no hint to use, it runs off to a random node of its graph up to 5000 units away (`SCHED_VWEREWOLF_RUN_TO_TELEPORT`), until it may teleport out. *OpenBL's:* at the end of a run it picks another node; the original then looks for a roof exit out of sight, else gives up and hunts again.
- **A roof exit** (`roof_egress_hint_*`, `ACT_ROOF_EGRESS`) is used only to teleport, with its endpoint out of the player's sight. After its jump the werewolf teleports out.
- **It teleports in** 2 seconds later (`werewolf_teleport_in_time`; `SCHED_VWEREWOLF_DO_TELEPORT`), at the first hint its search finds (`FindTeleportHint`, `0x103d3c20`, each think). It is put at the hint, shown and solid, counts as just seen, fires `OnTeleportIn`, and plays the hint's move (a smash into a house, a drop through a skylight), going on through the chain. The hint is then locked for 5 seconds.
  - **The anti-cheese** (`IsImperativeTeleportHint`, `0x103d3360`): for a player hiding where it cannot path, the level hard-codes where it comes in.
    - player in the bathroom: the cheater hint outside it, or the shard drop `shard_hint_3`;
    - player in the station: the cheater hint outside it;
    - player on the platform, doors closed or closing: the skylight drop `skylight_2_teleports`, or the smash `fulldoor_a_3_breakthrough_f`;
    - player on the platform, doors open or opening: the cheater hint `cheater_outside_hint_1`, or a jump to the platform the player cannot see.

    At a cheater hint it plays no move, but sniffs or searches.
  - **Otherwise** a usable hint: enabled; not a jump, stairs or roof hint (15011 to 15016); on the player's side, inside or outside the observatory (the hint's group, which the `player_inside_trigger` and `player_outside_trigger` zones set over the hints within them, `0x103daa30`); its end there; not used lately. They are ranked by `GetHintTeleportPriority` (the side smashes 3, the front smashes 2, the roof drops 1, the rest 0) and nearness to the player. *OpenBL's*, as the original's ranking was read only in part: the highest priority, then the nearest, out of the player's sight, with a way on from its end to the player. After 25 s out (`werewolf_force_teleport_in_time`) the way is not asked.

*Not built:* the check that it was not seen in the last second before teleporting out (moot here: it needs four unseen seconds), and the search's give-up after 10 tries.

### Its hints

`info_node_werewolf_hint`s are the werewolf's ways round what its hull cannot pass (132 in the map).
- **What a hint is:** each has a type (15000 to 18), a `target_name` (the hint it opens, or the `point_target` it leads to) and a `UserData`. `EnableHint` and `DisableHint` switch it. A hidden hint is disabled and hears neither ([melee.md](melee.md#taking-cover), hidden hints): the map starts 32 of its door, wall and archway hints hidden, those from the side (`door_b_1_squeeze_left`, `fulldoor_a_1_breakthrough_l`, ...) and six doors' `breakthrough`, and shows none, so the werewolf never uses them; until 2026-12-25 OpenBL's used the 16 of them that are not also `StartHintDisabled`.
- **What the game makes of it:** the original turns each into an `ai_hint` carrying the node's keys (`CNodeEnt::Spawn`, `0x102d78d0`). OpenBL keeps the map's class.
- **Firing the map's breaks:** animation event 1003 in what the werewolf plays at a hint fires the hint's `OnAnimEventN` (`0x102d09b0`). The map wires `OnAnimEvent1` to break doors, walls, skylights and stairs.

**When it uses one.** While the player cannot be reached (no way to them by its graph: `ENEMY_UNREACHABLE`), it looks for a move hint (`FindMoveHint`, `0x103d2a10`). An imperative hint is taken at once (`IsImperativeMoveHint`, `0x103d2070`, the level's hard-coded routes):
1. **It is on the telescope platform and the player is not:** out through the doors to a player outside if they are open enough (`obs_door_squeeze_hint`), else down off the platform (`platform_jumpdown_hint`).
2. **The player is in the bathroom:** through its wall or door (`wall_b_1_*`, `door_b_5_*`).
3. **The player is in the station:** through its door (`tramdoor_*`).
4. **The player is on the platform and it is not:**
   - up onto it (`platform_jump_up_hint`) if it can get there;
   - with the doors open enough, to `death_hint`, or a jump to the platform (`jump_to_platform_hint_1`, `_2`);
   - with the doors shut, round by the archways (`archway_a_5_squeeze_front`, `archway_b_6_squeeze_front`).

"Open enough" (`0x103d1e50`) means open, or moving with the two panels' centres more than 135 units apart. The panels are found by the names `rotdoor1` and `rotdoor2`, hard-coded.

**Otherwise** it takes a usable hint (`IsValidMoveHint`, `0x103d8060`): enabled, not used in the last 3 seconds (15 for a leap), its end there.
- **Never used as move hints:** breaking the stairs, the cheater hints and the window leap (which `FValidateHintType` refuses).
- **Only on conditions:** the death hint only with the doors fully open; the roof exits only to teleport.
- **Which one:** *OpenBL's* ranking, since the original's was not decoded: the nearest by the way there plus the way from its far end to the player, among those whose far end is nearer the player.

**What it does there:**
- **A special move** (smash, squeeze, fence leap, the platform's jumps; `SCHED_VWEREWOLF_RUN_TO_SPECIAL_MOVEMENT`, `DO_SPECIAL_MOVEMENT`):
  - It runs to the hint and stops within its tolerance (the two hulls' half-diagonals and 5: 84 units). It is snapped to the hint's place and yaw (`PositionAtHint`) and plays the type's activity, carried by its root motion, on its small hull (40 by 40 by 60).
  - The squeezes are quick 40 times in 100 (`werewolf_fastbreak_chance`), else slow.
  - Then it goes on through the hint its `target_name` names: a smash opens a squeeze, which leads to its endpoint.
  - When the chain ends, the hint is locked for 3 seconds and its zone word cleared.
  - *OpenBL's:* where a move climbs or drops (the platform's jumps), it is put at the hint's endpoint, where the original snaps to its animation's end point.
- **A jump** (`JUMP_TO_ENDPOINT`, `DO_JUMP_HINT`): it runs to the hint and leaps to its endpoint (`ACT_LEAP`, then `ACT_LAND`). The apex is the climb plus 100 going up, or a quarter of the way across going down, plus the hint's `UserData` (300 for the fence jumps, 200 for the rock leaps). Then the hint is locked for 15 seconds.
- **Breaking the stairs** (`SCHED_VWEREWOLF_PLAYER_ON_BREAKABLE`): with the player on breakable stairs (their zone, type 2), and not itself on the platform, it runs to the zone's stairs hint and plays `ACT_DESTROY_STAIRS`. Its event breaks them.
- **Unreachable with no hint** (`SCHED_VWEREWOLF_UNREACHABLE`): as the player first becomes unreachable, it stops, faces them and roars (`ACT_ROAR_LONG`). It sniffs or searches instead in a zone too low to stand tall (type 1).

Code: `game::Werewolf`, `sim::WerewolfHint`, `sim::WerewolfZone`; tests: `tests/test_observatory.cpp`.

### Its zones

`trigger_werewolf_zone` (`CTriggerWWZone`) tells the werewolf where it and the player are. It works in its `Touch`, which runs every tick for whatever touches it, past the trigger's filters. So it sees the werewolf, although its spawnflags allow only the player. `zone_type` picks the bit:

| zone_type | Who | Means | In the map |
|---|---|---|---|
| 0 | player / werewolf | inside or outside the observatory, by the zone's name | `player_inside_trigger`, `player_outside_trigger` |
| 1 | werewolf | too low to stand tall (it sniffs instead of roaring) | two |
| 2 | player | on breakable stairs; the zone names the stairs' hint | `breakable_stairs_trigger_1`-`3` |
| 3 | player / werewolf | on the telescope platform | one |
| 6 | werewolf | fallen through the map (it teleports out) | `underground` |
| 7 | player | in the bathroom | `player_in_bathroom_trigger` |
| 8 | player | in the station | `player_inside_station_trigger` |

Leaving a zone clears its bit. The exception is the werewolf leaving a type 3 or 6 zone, which sets it again (a slip, kept: the platform bit then sticks until the werewolf clears its word, at the end of a special move or jump). The zone's own trigger outputs (`OnStartTouch`, `OnEndTouch`) fire for the player only: the stairs' zones use them to make the stairs damageable.

### The stairs

Three flights (`breakable_stairs_brush_1` to `_3`, `func_breakable`s, the third with spawnflag 256 and 10 health) can come down under the player. With the player on a flight (its zone, `breakable_stairs_trigger_N`, type 2) the werewolf runs to the flight's hint and plays `ACT_DESTROY_STAIRS`, whose event breaks it ([its hints](#its-hints)). Each break shows the flight's broken pieces, shakes, plays its sound and kills its hint and zone. The map also lets the werewolf's blows break a flight: its zone makes it damageable as the player steps on (`SetDamageable 1`) and not as the player steps off (`SetDamageable 0`), and its damage filter passes only the werewolf.

The shipped map gets four things wrong, which OpenBL corrects as it loads it (`game::apply_map_fixes`; [ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)):

- the filter (`filter_werewolf_class`) names `npc_VWerwolf`, so no blow broke a flight: now `npc_VWerewolf`;
- the first zone sent `SetDamageable 0` as the player stepped on, right after its `1`: now as the player steps off;
- the third hint aimed at the first flight's end point: now its own (`breakable_stairs_endpoint_3`);
- the third flight's break left its zone, which went on telling the werewolf the player stood on breakable stairs: its `OnBreak` now kills it, as the others' do.

`SetDamageable` sets `m_takedamage`, which nothing in the original reads. *OpenBL's:* a flight made undamageable takes a blow without losing health, as Source means it, so with the filter mended the werewolf's blows break a flight only while the player is on it.

### The trap

The telescope doors (`rotdoor1`, `rotdoor2`, two `func_movelinear`s) slide apart 40 units each at 10 a second.
- **The lever:** `telescope_doors_switch` moves them (`ToggleMovement`). It starts locked; the generator's switch in another room unlocks it.
- **What the werewolf knows of them:** `rotdoor1` tells it the doors' state (`ToggleDoorState`) as it moves.

With the player on the platform and the doors open enough, the werewolf goes to `death_hint`, just outside the doors (`SCHED_VWEREWOLF_DO_DEATH_HINT`).
1. It is snapped to the hint and winds up (`death_into`).
2. It reaches in at the player (`death_attack`).
3. It draws back (`death_outof`), and picks again.

If the doors are closing (state 1) while it reaches in (`ACT_DEATH_ATTACK`; `UpdateConditionDeathTriggered`, `0x103cc890`), they crush it:
- it fires `OnConditionDeathTriggered`;
- it dies, firing `OnDeath` at once as the original does;
- it plays [its death](#it-can-be-killed).

The map then slows and stops the doors, calls the cable car, hides the countdown and pays the award.

**OpenBL's corrections to the map** (`game::apply_map_fixes`, as it loads):
- **Both doors stop after the crush.** The original sends `rotdoor1 StopMoving` twice and `rotdoor2` never, so one panel stopped and the other closed fully. The second now goes to `rotdoor2`.
- **Each skylight breaks on its own.** Both skylights' broken models are named `skylight_damaged`, so breaking either showed both. They become `skylight_1_damaged` and `skylight_2_damaged`, and each relay shows its own.
- **The car can no longer be pulled back with the player in it.** The cutscene queues the car's return (`tram_to_station`) 210 s ahead for the countdown's end, and nothing cancels it. On the crush route the car is called at once; if the player boards and rides out before the queued call fires, it reverses the car back to the station. There the blocking brush (`dont_leave`) is up and the spent boarding trigger cannot send it again, a soft-lock (read from the data, not reproduced in the original). The crush now also switches `tram_to_station` off a second after calling the car, so the queued call does nothing. The countdown route never crushes the werewolf, so it is untouched.

*OpenBL's:* `OnConditionDeathTriggered` fires once. The original fires it on every evaluation while the condition holds (a slip; no map listens). *Not built:* `death_attack`'s own hit records, which in the original can strike the player through the doors.

## The cable car

- **`func_keyframed_mover`** (`CFuncKeyframedMover`) moves a brush along a line of **`mover_keyframe`s** at a constant speed, starting at its `start_key`. Each keyframe's `NextKey` names the next one.
  - **Inputs:** `MoveForwards` heads for each keyframe's `NextKey` in turn. `MoveBackwards` heads for the keyframe whose `NextKey` names the one it left. Asking for the way it already goes does nothing. `StopMoving` stops it. `SetSpeed` changes the speed, even mid-leg. `SnapToKeyframe` puts it at a keyframe at once.
  - **Outputs:** at each keyframe it fires `OnReachedKeyframe` and the keyframe's `OnReached`. With no keyframe beyond, it fires `OnReachedEnd` (going forwards) or `OnReachedBeginning` (going backwards), and stops.
  - **Riders:** its children (`parentname`) ride with it. In the observatory those are the car's models, its doors, the boarding trigger and the level change.
  - **Elsewhere:** the sewer train, the Giovanni truck and the taxi ride's scenery use the same class.
  - Code: `FuncKeyframedMover` in `src/sim/movers.cpp`.
- **The line:** `tram_kf_0`, off the map below, through `tram_kf_4` (where the car starts) to `tram_kf_14` (the station). `tram_kf_14`'s `NextKey` names `tram_kf_15`, which does not exist, and that ends the line. The first trip runs at 150 units a second, every later one at 90: the way back takes about 50 s.
- **`prop_clockhand`** (`CPropClockHand`) turns a model like a clock's hand by a `hud_timer` (`timer_entity`).
  - It turns about its angle `rotational_axis` (0 pitch, 1 yaw, 2 roll, the default). The angle is the time gone on the timer, in `units` (0 seconds, 1 minutes, 2 hours), times 360 over `units_per_rot` (60).
  - With no timer it goes by the time since it spawned. Its `timer_elapsed` key is read by nothing.
  - The station's two clocks turn once over the 240 seconds.
- **The doors' lever** is a `prop_switch` whose use sends `ToggleMovement` to the two telescope doors (`func_movelinear`s: [locks.md](locks.md) covers the class). `ToggleMovement` (`0x10116ff0`) works like this: at the end, back to the start; at the start, or on the way back, out to the end; on the way out, nothing. `StopMoving` stops a door where it is.
- **`prop_largehull_ignore`**: a model prop the werewolf walks through (31 here: the stairs' broken pieces, the signs).

Code: `PropClockHand`, `PropLargeHullIgnore` in `src/sim/movers.cpp`; test: `tests/test_observatory.cpp`.
