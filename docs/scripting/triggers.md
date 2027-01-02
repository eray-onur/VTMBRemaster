# Triggers, filters and map logic

The entities the maps' own logic runs on, beyond relays, timers and touch triggers (those are in the [roadmap](../ROADMAP.md)'s entity I/O lines). The figures below count the Steam release's 101 maps. Code: `src/sim/filters.cpp`, `src/sim/logic.cpp`, `src/sim/triggers.cpp`; tests: `tests/test_sim.cpp`, `tests/test_script.cpp`.

## Outputs

An entity's output with several connections sends them **the last the map lists first**, where their delays are the same. The original puts each at the head of its list as it reads the map (`AddEventAction`, `vampire.dll` `0x100cd6d0`), goes through that list as the output fires (`FireOutput`, `0x100cd300`), and its queue keeps inputs of one time in the order they came (`0x100ce210`). Some maps lean on it: `la_ventruetower_3`'s `logic_makehole` lists the explosion before the relay that shows the broken wall's pieces, so they are shown and then blown out. OpenBL sent them in the map's order until 2027-01-01, and there the wall broke and stayed standing. Code: `Entity::fire_output`. Test: "Outputs: of one time, the last the map lists is sent first" in `tests/test_session.cpp`.

Not copied: a game loaded in the original has each list the other way round (the restore, `0x100cd870`, puts them at the head again), so there the order changes with each save and load.

## Filters

A filter says whether an activator passes. Six classes appear in the shipped maps:

| Class | Count | Passes when the activator's |
|---|---|---|
| `filter_activator_name` | 34 in 21 maps | name matches `filtername` (without case, a trailing `*` matching any ending: `prostitut*`) |
| `filter_activator_inventory` | 12 in 3 maps | inventory holds `item_name` (Bloodlines': the theatre's wireless cameras, the temple's idols) |
| `filter_activator_class` | 6 in 6 maps | class matches `filterclass` (`player`, `npc_vzombie`) |
| `filter_multi` | 3 in 3 maps | `Filter01`…`Filter05` all pass (`filtertype` 0) or any does (1) |
| `filter_activator_feat` | 1 | feat is at least `feat_level` (Bloodlines': `la_malkavian_2`'s bookshelf, Inspection 5) |
| `filter_activator_mass` | 1 | physics object's mass is above `filtermass` (`ch_temple_2`'s weight plates, 25; [below](#the-weight-plates)) |

Each takes `reverse_outcome`, which turns its answer round, and the input `TestActivator`, which fires `OnPass` or `OnFail` with the activator (the theatre asks every 1.5 s, showing or hiding an inspection point). A name that finds no filter lets the activator through, as in Source.

<a id="the-weight-plates"></a>**`filter_activator_mass`** (`CFilterMass`, `vampire.dll` `0x10107f80`) asks the activator's physics object (`+0x36c`) for its mass: above `filtermass` it passes, and one with no physics object does not. A character's is its physics shadow, so the player standing on a plate counts too; its mass, 85 kg, is Source's, not read here. Until 2027-01-01 nothing passed, so `ch_temple_2`'s two plates never moved and the way down under the Buddha stayed shut.

**Who asks.** A trigger with `filtername` fires only for an activator that passes: 71 triggers in 22 maps name one. Until now OpenBL treated any of them as never firing. Most (55) accept only NPCs (`spawnflags` 2) and name an NPC (Ash, Venus, Kiki, the prostitutes); they wait for NPCs touching triggers. The player-touched ones are the idol and camera triggers (`filter_multi` over inventory filters) and a few name and mass filters. A `func_button` with `use_filter_name` (5 in 3 maps) refuses an activator that does not pass as if it were locked: `OnUseLocked`, its locked sound and the locked use icon. So the theatre's camera mounts take a camera only from a player carrying one.

**Moving brushes** (`spawnflags` 4). A trigger with this flag is touched by solid brush entities that move (`PassesTriggerFilters`, `vampire.dll` `0x101c5460`; the test of the toucher at `0x101c53d0`: `SOLID_BSP` and `MOVETYPE_PUSH`), and its `filtername` is asked of them as of anyone. OpenBL took the flag for nothing until 2027-01-01, so the gate of the observatory's station never opened for the arriving car ([werewolf.md](werewolf.md#the-cable-car)), and the spinning blades of `ch_temple_3` did not stop at their rest. Each step a brush moves, its box, turned with it, is tested against those triggers' volumes (`World::touch_mover`); who is inside is kept in saves (`mover_touched`). Tests: `tests/test_observatory.cpp`.

## Buttons to step on (`func_button`, spawnflag 256)

`CBaseButton`'s Spawn (`0x100c8d60`) gives a button with spawnflag 256 a touch (`ButtonTouch`, `0x100c9430`), and makes it usable only with 1024 (`ObjectCaps`, `0x100c9670`). Ten in the maps have 256, all traps: six in `ch_temple_2` (the spikes, the bamboo), four in `ch_temple_3` (the blades).

- Touched by the player (run into or stood on) while it is out, it is pressed: `OnPressed`, `OnIn`, and `OnOut` after `wait`. While it is in nothing more happens; out again, it can be pressed again.
- Locked, a touch does nothing at all, not even `OnUseLocked`. The lever in `ch_temple_3` locks the blades' four that way.
- NPCs press none: that takes spawnflag 4096, which no map sets.
- 21 more have neither flag (the `Door_Block` brushes before doors that are blown open): no use of them, and no icon.

Until 2027-01-01 OpenBL had no touch, so no trap in the temple went off by itself, and the 30 of these without 1024 took a press of the use key. Code: `FuncButton::player_touch` (`src/sim/usables.cpp`). Test: "a button to step on" in `tests/test_sim.cpp`.

## NPCs

NPCs touch the triggers whose spawnflag 2 lets them, as Source's `PassesTriggerFilters` has it: 200 or so in 40 maps. They end scripted routes, count arrivals, start the hubs' prostitutes and the downtown plague victims, hurt or teleport whoever walks in.

- A trigger with a `filtername` asks its filter about the NPC, as it does about the player. Most name an NPC (`prostitut*`, `Ash`, `Kiki`).
- The NPC is the outputs' activator.
- `trigger_once`, `trigger_multiple` (its `OnTrigger` again every `wait` seconds while the NPC stays), `trigger_hurt` (`OnHurt`) and `trigger_teleport` ([below](#a-teleports-crossfade)) work for NPCs.
- A dead, hidden or removed NPC is not there: its touch ends. Shown again, it touches what it stands in.
- A trigger that is enabled is touched by whoever stands in it already. So the Santa Monica prophet sets off his own `prophet_trigger` as the map starts.
- On `trigger_changelevel` spawnflag 2 means something else (not touched at all), so NPCs never change the level.

<a id="a-teleports-crossfade"></a>**`trigger_teleport`** (`CTriggerTeleport`, touch `0x101c92c0`) puts whoever touches it at its `target`.
- Without a `landmark` they stand at the target's origin and face as it faces, the player's view up and down too. Their speed is kept.
- With one they keep their place from it: as far from the target as they were from the landmark. Their facing and their speed are turned by the angle from the landmark to the target. *OpenBL's:* the player's view keeps its pitch, where the original gives it the body's angles.
- **`crossfade`** (seconds) shows the player the place left behind over the new one, going evenly to nothing. The server sends the two points, the angle between them, the time and the length (`0x101c958a`: the landmark's place, or the player's own without one, and the target's). While it runs `client.dll` draws the map a second time, from where the view would stand in the old place (`CViewRender::SetupCrossfadeView`, `0x10192550`), and lays it over the frame (`DrawCrossfadeOverlay`, `0x1019f940`). So it moves with the player, and with a conversation's camera.
- Shipped: `sm_oceanhouse_2`'s burnt room and sun room (6 and 2 s), `hw_warrens_2`'s shaft (2 and 0.5 s). Prelude II's hospital goes between its two times by it (1.5 s).
- Code: `World::start_crossfade`; drawn by the program ([RENDERING.md](../RENDERING.md#a-teleports-crossfade)). Test: `tests/test_map_classes.cpp`. Until 2026-12-31 OpenBL cut to the target's origin, whatever the landmark, and stopped the player there. A crossfade under way is not kept in saves.

**How.** NPCs only move when the game places them (`Entity::place`), which notes them; as the clock advances, the noted NPCs are checked against the NPC triggers (23 at most in a map), and those already inside are checked again. Code: `World::touch_npcs`.

**Pipes** (`trigger_small_hull`, `CSmallHullTrigger`: 46 in 5 maps, `hw_609_1`, `hw_jewelry_1`, `hw_netcafe_1`, `hw_warrens_1` and `_2`). Its touches (`vampire.dll` `0x101cbda0`, `0x101cbde0`) tell every NPC that it came in or went out, whatever the spawnflags, which only say whose touch fires the outputs. Only the Tzimisce runners make anything of it: they shrink to crawl through the pipes ([andrei_blood.md](andrei_blood.md#the-pipes)). NPCs touch triggers by their own hull. Code: `TriggerSmallHull` in `src/sim/triggers.cpp`; test: `tests/test_runners.cpp`.

Physics objects touch the triggers with spawnflag 8 ([physics.md](physics.md)); pushes are [below](#pushes-trigger_push). `trigger_discipline_context` does nothing, there as in the original ([below](#discipline-contexts-trigger_discipline_context)).

## Pushes (`trigger_push`)

`CTriggerPush` (`vampire.dll`: `Touch` `0x101c8c40`, `Spawn` `0x101c8aa0`), 22 in 8 maps. They include the Warrens' drain (`Drain_SuckDown` and `Drain_PushBack`, which scripts show and hide) and its sewer flow (`Flow_Push`, its speed stepped by relays), and Ocean House's ten (the falling stairs, the rafters, the ethereal hole). Others stand in doorways to keep the player out (`sm_medical_1`'s `player_stay_out`, the Fu lab's `push_player_back`), or over the junkyard to keep them off the piles' tops (`push_down`). What touches it is pushed at `speed` along its `angles` each step it is inside, the first with `OnStartTouch` as at any trigger. With angles of 0 0 0 it pushes along +X (yaw 360).

- **The player:** the push becomes its base velocity (`m_vecBaseVelocity`, flag `FL_BASEVELOCITY`), added to what other pushes gave it that step. Pushed upward while standing, it leaves the ground a unit up. Its next move carries it along, as Source's movement takes a base velocity (`0x101204f6`, `0x10123eab`): the flat part is added to its velocity for the move and taken back out after, the upward part added to its velocity times the step. A ladder takes none; then it is gone until the next push. In water (`FL_INWATER` or `FL_SWIM`) the push sets its velocity instead, while the speed is 0.1 or more, so where pushes overlap there the last to touch wins. That is the one listed first in the map: `engine.dll` puts a thing newly placed at the head of its cell's list (`0x2000ef70`) and touches what it finds from there (`0x20112230`), so the player touches triggers from the map's last to its first (`World::touch_volumes`). Until 2026-12-30 OpenBL went the other way, and in Prelude II's sewer the drain's sideways pushes cancelled its pull down (the owner's report), and a helper that pushes down stopped the current in the pipe. *OpenBL's* (2027-01-02, the owner's report): in water two pushes at once act together (`Player::push_in_water`). `hw_warrens_1`'s drain has one that pulls down and others that push to its middle; by the last alone, a player who came in from the side was held on the shaft's rim.
- **A physics object** (spawnflag 8: `hw_warrens_2`'s barrels in the flow): a force at its mass centre of the push × 100 × the step (`ApplyForceCenter`, an impulse; as much as the push's speed each second to a 100 kg body).
- **Spawnflag 128** pushes once: the push is added to the velocity and the trigger is removed. No shipped trigger has it.

`SetSpeed` sets the speed. `SetTargetSpeed` eases it there at `accel` units a second each second (`CTriggerPushAccelThink`, `0x101c8b60`: a step each 0.1 s, the time since the last taken between 0.001 and 0.2 s), and `SetAcceleration` sets `accel`. Every shipped push has `accel` 20, but none is sent `SetTargetSpeed`: the flow's relays use `SetSpeed`. The original's think compares the speed with its own next think time, so it never stops (changing nothing once there); OpenBL's stops at the target. *OpenBL's:* NPCs are not pushed. One shipped push lets them in (`Flow_Push`, spawnflags 3). Until 2026-12-21 OpenBL had no `trigger_push`. Code: `TriggerPush` in `src/sim/triggers.cpp`, `Player::add_base_velocity`; test: "Pushes: sm_junkyard_1's trigger_push drives a falling player down; disabled it does not; SetTargetSpeed eases its speed" in `tests/test_sim.cpp`.

## Rooms (`trigger_environmental_audio`)

`CTriggerEnvAudio` (`vampire.dll`: `Touch` `0x101cbbc0`, `EndTouch` `0x101cbc10`), 252 in 20 maps: the sewers, the Warrens, the Malkavian mansion, the museum, the Society of Leopold, the Giovanni mansion and the tutorial's warehouse. Each frame the player touches one, its `room_type` (a preset of `scripts/dsp_presets.txt`) becomes the player's room type. Leaving it sets the room type back to none if it is still that one's. The player sends the room to the client each update, and it becomes the engine's `dsp_room`: the room's reverb over every sound but the dry ones, more of it the farther the sound ([AUDIO.md](../AUDIO.md#rooms)). A room type no touch renews lapses after five frames. With none, the room is the last faded-in `ambient_soundscheme`'s `RoomDSP` (no shipped scheme a map uses has one), else 0. Only the player has a room type. `sp_tutorial_1`'s 17 all start disabled and have no name, so nothing enables them: the tutorial plays dry, in the original too. Until 2026-12-21 OpenBL ignored the class. Code: `TriggerEnvAudio` in `src/sim/triggers.cpp`, `Player::room_dsp`; test: "Rooms: la_museum_1's trigger_environmental_audio gives the player its room..." in `tests/test_sim.cpp`.

## Discipline contexts (`trigger_discipline_context`)

`CTriggerDisciplineContext`, 8 in 2 maps: one in `sm_beachhouse_1`, seven in `sm_warehouse_1` (`CatwalkJumps`, `JumpsUpper`). All have `Discipline_Context` 4. Touched (`0x10210dc0`, unless disabled) it sets bit `1 << Discipline_Context` of the toucher's `m_iDisciplineContextTgtFlags` (`+0xeac`); leaving (`0x10210e50`) clears it. NPCs' spawnflags can set the same bits (`CBaseCombatCharacter::ApplyDisciplineSpawnFlags`: spawnflags 0x20, 0x40, 0x1000, 0x2000, 0x4000 and 0x8000 give bits 0 to 5). Nothing in `vampire.dll` reads the field, and it is sent to no client. So the trigger does nothing in the game: a cut feature, perhaps for a jumping discipline on the warehouse's catwalks. OpenBL keeps it a plain entity.

## Carrying something (`trigger_inventory_check`)

Bloodlines' `CTriggerInventory`. Its StartTouch (`vampire.dll` `0x10216d60`) fires `OnStartTouch` for whoever passes its filters. Then, if what touched it has an inventory holding its `itemname` (looked for by name, then among the weapons), it fires `OnPlayerHasItem`, the toucher its activator. That second check is not behind the filters. The tutorial's `trig_popup_tireiron_check` asks for `item_w_tire_iron`: the overlapping `trig_popup_tireiron`, enabled once the thug is dead, keeps enabling it, and the player carrying the tire iron gets `popup_35`. OpenBL had no such class until 2026-12-07, so the popup never came. Code: `TriggerInventoryCheck` in `src/sim/triggers.cpp`; test in `tests/test_feeding.cpp`.

## Hiding (`trigger_stealth_mod`)

Bloodlines' `CStealthModifier`, 80 in 20 maps (21 in `la_ventruetower_1b`, 3 in `sp_tutorial_1`), worth 1 to 10. Its StartTouch (`vampire.dll` `0x101cba00`) passes the touch to the base trigger, then adds its `stealth_modifier` to the toucher's stealth bonus. Its EndTouch (`0x101cba40`) takes it off. The Sneaking feat adds the bonus, so inside the volume the stealth tables read a higher column. The tutorial's sneaking yard, the whole of it from the alley to the back door, is worth 2. The original adds the bonus for any character, past the filters; OpenBL gives it to whoever the spawnflags let touch (the tutorial's: the player). How it bears on being seen is in [perception.md](perception.md#stealth). OpenBL had no such class until 2026-12-08, so the yard read Sneaking 1 where the original reads 3. Code: `TriggerStealthMod` in `src/sim/triggers.cpp`; test in `tests/test_perception.cpp`.

## Bomb sites

A `trigger_bomb_site` (Bloodlines' `CTriggerBombSite`, `vampire.dll` vtable `0x104883bc`) is where the player plants astrolite. There are two. `sm_warehouse_1`'s `OnBombPlaced` closes the way in, shows and starts `explosion_timer` (180 seconds, then `explosion_event`), and enables `beckett_trigger`. `la_ventruetower_2`'s (`bomb_site`) rides `cargo_elevator`, starts disabled, is enabled once the player in the lift has astrolite (`bomb_check`), and its `OnBombPlaced` runs `despawnBomb()`. It works as follows:

- **Standing in it.** Touching it makes it the player's bomb site (the player's +0x1cb8; StartTouch `0x102110e0`, which fires `OnStartTouch` only past the filters but sets the site anyway). Leaving clears it (`0x10211160`).
- **Use.** Use with nothing else to use takes the site (`CBasePlayer::PlayerUse`, `0x10167850`: the entity in use, then what is looked at, then the bomb site). It can be used (`0x10211280`) while it is enabled, it is the player's site, and nobody else is planting at it. The original does not check for astrolite here.
- **Planting.** The site becomes the player's use entity (+0x1040, `0x10167d70`), and its StartUse (`0x102113c0`) holds the player:
  - The player can't move (+0x1d60 bit 1, as a sign holds it), and the body [keeps facing as it did](#the-view-about-a-held-player).
  - The attack does nothing (+0x19f7).
  - The body plays the site's activity, `ACT_PLACE_BOMB` (`0x102111f0`; `SetAnimation`'s state 0xa, `0x10164e69`), the PC models' `place_bomb`, looping.
- **Progress.** Each frame (`0x10211480`) the percent is (now − start) × 100 / 6, held to 0..100. The HUD's bar shows it under "Arming Explosive" (flags 0x21; [UI.md](../UI.md#the-progress-bar)).
  - It counts only while the player is within 80 units of the volume, as |dx| + |dy| to its nearest point (`0x10167e00`). The player is held inside it, so OpenBL leaves that test out.
  - Use again stops planting (StopUse `0x10211410`): the bar goes (0x22) and starting again begins the six seconds anew.
- **Done** (`0x102116c0`), at 100%:
  - The site disables itself (`CBaseTrigger::Disable`, `0x101c4dd0`) and stops being the player's site.
  - One `item_g_astrolite` leaves the inventory (`0x1021fee0`), if there is one.
  - An `item_g_astrolite` is made 20 units ahead of the player's origin along its level view (`EyeDirection2D`), turned to face the player (its yaw plus 180). `CItemGAstrolite` (`0x103f6800`) marks it planted and not solid, so it can't be taken back.
  - Then `OnBombPlaced` fires, the player its activator. The bar fades with "Explosive Armed" (0x62) as the use ends.
- The player's `m_bitsCharState` gets 0x200 while planting (`0x10181934`). No reader of it was found.
- The use icon: when the player's use finder finds nothing, the target info (`0x10174580`) takes the site the player stands in, and the site's icon (`0x10211210`) is 17, `Use_Bomb`, for that player and 0 for anyone else. No glow. So the icon shows anywhere in the site, wherever the player looks, unless something else usable is aimed at.

*OpenBL's:*
- The view goes to third person while planting, so the animation shows, as it does for vomiting. The original's site asks for no camera.
- The count runs each fiftieth of a second, not each frame.
- Planting is using something to Obfuscate's cover, for as long as it lasts ([perception.md](perception.md#obfuscate)).

Code: `TriggerBombSite` in `src/sim/triggers.cpp`, `World::bomb_site`, `World::planting`, `World::use_icon`; the program holds the player and plays the activity. Test: "Warehouse integration: use in the bomb site plants the astrolite over six seconds, then OnBombPlaced" in `tests/test_signs.cpp`. Until 2026-12-12 OpenBL had no such class, so nothing could be planted.

## Dance floors

A `trigger_electric_bugaloo` (Bloodlines' `CTriggerElectricBugaloo`, `vampire.dll` vtable `0x1048e714`, datadesc `0x105b5960`) is a dance floor. There are three, each named `player_dance_trigger`: the Asylum's (`sm_asylum_1`), the Asp Hole's (`hw_asphole_1`) and Confession's (`la_confession_1`). Each one's `OnUseBegin` enables `dance_spot_player` and disables `dance_spot`, and its `OnUseEnd` does the reverse. Both are `intersting_place`s of type `Dance` ([interesting_places.md](interesting_places.md)), so while the player dances, the NPCs dance at the spots around the player. It works as the bomb site does:

- **Standing on it.** Touching it makes it the player's dance floor (the player's +0x1cbc; StartTouch `0x10231370` fires `OnStartTouch` past the filters but sets the floor anyway). Leaving clears it if it is still that floor (EndTouch `0x102313f0`).
- **Use.** Use with nothing else to use takes the bomb site if the player stands in one, else the dance floor (`CBasePlayer::PlayerUse`, `0x10167a26`). The target info does the same for the icon (`0x10174899`). It can be used (CanUse `0x10231520`) while it is enabled, it is the player's floor, and nobody else is dancing on it.
- **Dancing.** BeginUse (`0x10231640`) fires `OnUseBegin`, holds the player (`0x1015ef40`, +0x1d60 bit 1) and keeps the time the dance began (`m_flDanceTime`). The body plays the floor's activity, `ACT_DANCE` (`0x10231480`, read by `SetAnimation`'s state 0xa). The PC models have three: `dance01` (111 frames), `dance02` (112) and `dance03` (54), at 30 fps, all looping; one is picked by weight as the dance begins. The attack does nothing, as while planting.
- **The view.** The mouse turns it about the dancer, who [keeps facing as they did](#the-view-about-a-held-player).
- **The others.** Those dancing at a `dance_spot` are done there at once as it is disabled, and go straight to the ring of nine about the floor's middle, its places the best rated in the club (5; the others 3 or 4). Those talking or standing about come as their time there is up, after up to one minute in the Asylum and five in the Asp Hole. In OpenBL, after 50 s of a club's ordinary life, five to seven danced round the player 10 to 30 s after the dance began, in each of the three. Until 2027-01-01 they came and mostly stood idle ([interesting_places.md](interesting_places.md#the-types)).
- **Stopping.** Use again stops the dance (the base's slot 44 returns 1). So does CanUse failing, which the player's use asks each frame (`0x101678e5`): the floor left, or disabled (`CBaseTrigger::Disable` makes it not solid, as Source's does, so its touch ends and the floor is no longer the player's). EndUse (`0x10231690`) lets the player go, then fires `OnUseEnd`.
- **The reward.** Each frame the dancer touches the floor (Touch `0x102316d0`, after the base's), `0x10231790` checks whether 300 seconds (`0x1048e708`) have passed since the dance began. If so it gives a point of Humanity (`HumanityAdd`, doubled with `Fx_Humanity_Mods_Doubled`) and sets `m_bGaveReward`. That flag is never cleared, and saves keep it (`m_bGaveReward`, `FTYPEDESC_SAVE` in the datadesc), so each floor gives the point once in a game: three in all. Stopping starts the five minutes over. Checked in the program 2027-01-01 at the Asylum (7 to 8 after five minutes, nothing after five more, nor after a save and load) and at Confession.
- The player's `m_bitsCharState` gets 0x200 while dancing as while planting (`0x101819ac`). No reader of it was found.
- **The use icon.** On the floor, with nothing else usable aimed at and no bomb site, the target info takes the floor. Its icon (`0x102314a0`) is 62, `dance_male`, or 63, `dance_female`, by the player's gender (`IsMale`, `0x10336920`). No glow. The target info asks no CanUse: the icon shows whenever the player is on the floor.
- **Original bug.** EndTouch fires `OnStartTouch` again (its +0x568, where `CBaseTrigger::EndTouch` fires +0x580, `OnEndTouch`). No map listens to either.

*OpenBL's:*
- The view goes to third person while dancing, so the dance shows, as while planting. No view change was found for it in the original.
- Leaving the floor fires `OnEndTouch`.
- CanUse is asked each fiftieth of a second, not each frame.
- Dancing is using something to Obfuscate's cover ([perception.md](perception.md#obfuscate)).

Code: `TriggerElectricBugaloo` in `src/sim/triggers.cpp`, `World::dance_floor`, `World::dancing`, `World::use`, `World::use_icon`; `game::weighted_sequence` picks the dance. The program holds the player and plays it. Test: "Asylum integration: use on the dance floor dances; five minutes of it give a point of Humanity, once" in `tests/test_signs.cpp`, and "the Asylum's dancers come to the ring about the player who dances" in `tests/test_places.cpp`. Until 2026-12-21 OpenBL had no such class, so no one could dance. Until 2027-01-01 a game saved on the floor, or in the bomb site, loaded with E doing nothing there until the player had stepped off and back on.

### The view about a held player

Bit 1 of the player's +0x1d60 (`m_iVFlags`, set by `0x10181580`) has the move take the player's own angles instead of the view's (`CPlayerMove::SetupMove`, `vampire.dll` `0x101865ea`). So the body goes on facing as it did, while the client turns the view by the mouse as ever: in third person the camera goes round the player. Dancing sets it (`0x10231659`), and so do planting (`0x102113e7`) and the signs. Read in `vampire.dll` and `client.dll`, not seen running.

Until 2027-01-01 OpenBL's body turned with the view, so a dancer was only ever seen from behind. *OpenBL's:* let go, the body comes round to the view's facing at 720 degrees a second, where the original's faces so at once.

Code: `held_yaw_` in `src/app/main.cpp`, by `sim::Player::set_stand_yaw`.

## Looking (`trigger_look`)

47 in the maps (Source's `CTriggerLook`). `OnTrigger` fires once the player, inside the volume, has looked at its `target` for `LookTime` seconds on end. Looking means the view is within `FieldOfView` of the line from the eyes to the target, as the cosine of the angle between them (0.9 is about 26 degrees). Looking away starts the count again. Spawnflag 128 fires once and removes it. The Ocean House's dryer, its axe-throwing ghost and its sconces are these.

The Bloodlines handler was not read; this is Source's.

## Checking who is inside (`trigger_checkvolume`)

1 in the maps (`CTriggerCheckVolume`): `sm_warehouse_1`'s `explosion_playervolume`, which the blast's relay checks. Its `OnEntityInVolume` whites the screen and starts the blast's HUD emitter for a player still inside. `CheckNow` (vtable `0x3ec`, `0x101cb7d0`) fires `OnEntityInVolume` once for each entity in its box that passes its trigger filters, with that entity as the activator. A disabled one fires nothing. The box is the brush's world bounds (`UTIL_EntitiesInBox` on its collision box), and each entity counts by its own box: the player with spawnflag 1, NPCs with spawnflag 2. Otherwise it is an ordinary trigger. Code: `TriggerCheckVolume` in `src/sim/triggers.cpp`. Test: "trigger_checkvolume: …" in `tests/test_map_classes.cpp`.

## Autosaves (`trigger_autosave`)

2 in the maps (`CTriggerSave`): `sm_pawnshop_1`'s and `sp_tutorial_1`'s `trig_autosave`. The player touching one removes it and saves the game: its Touch (`0x101c9810`) asks only that the toucher is the player, whatever the spawnflags (neither map sets any), then sends the engine's `autosave` command. It fires no outputs. In OpenBL the world asks for the save (`World::request_autosave`), and the program writes it as one of OpenBL's own saves, `autosave.oblsave`, beside the quick save, titled "Autosave" ([when, and how many are kept](../formats/openbl_saves.md#autosaves)); while the game [cannot be saved](../formats/openbl_saves.md#when-it-cannot-be-saved) it waits until it can. Only played runs write it; test runs (screenshots, captures) leave the folder alone. Code: `TriggerAutosave` in `src/sim/triggers.cpp`. Test: "trigger_autosave: …" in `tests/test_map_classes.cpp`.

## Impacts (`trigger_impact`)

1 in the maps (`CTriggerImpact`, vtable `0x1048178c`): `la_malkavian_4`'s `teleport_explosion_impact`, the blast at the burning room's teleport, which sends the player standing in it a kick of the view. It is disabled from its Spawn (`0x101cb210`) on, whatever `StartDisabled` says. `Impact` (`0x101cb250`; the parameter is not used) fires `ImpactForce` with its angles' forward times `Magnitude`, and enables it for 0.1 s. Its StartTouch (vtable `0x2b8`, `0x101cb340`) takes the place of the trigger's, so there are no filters and no `OnStartTouch`. For each thing it then touches:

- **A physics object** gets a force at its mass centre (`ApplyForceCenter`, an impulse) of its angles' forward times the magnitude, with each axis of the forward moved by a random amount within `noise`.
- **The player**, if the magnitude is not 0, gets a view punch of (forward.y, 0, forward.x) × −`viewkick` × magnitude × 0.1, as pitch, yaw and roll. The one map's (angles `0 270 0`, magnitude 500, viewkick 0.05) is 2.5° down.

`SetMagnitude` sets the magnitude. In OpenBL the world queues the kick (`World::request_view_kick`) and the program adds it to the player's view punch, which springs back as a gun's kick does. *OpenBL's:* whatever is inside when `Impact` comes is hit at once, not what comes in over the next 0.1 s. The punch's roll is dropped, because OpenBL's view punch has none (the one map's is 0). Code: `TriggerImpact` in `src/sim/triggers.cpp`. Test: "trigger_impact: …" in `tests/test_map_classes.cpp`.

## Info window (`game_text`)

3 in the maps (`CGameText`): `sm_warehouse_1`'s `explosion_event_text` ("This lever will set off the explosion event"), shown by a `trigger_multiple`'s `OnStartTouch` beside the lever, and two in `sm_pawnshop_1` that nothing sends to. Bloodlines' inputs put its `message` in the player's info window (`client.dll`'s `CHudInfo`) rather than Source's HUD text:
- `DisplayWindow` (`0x1020e4f0`) sends the activator, if it is the player, the `InfoCtrl` message (1, then the text). With a `holdtime` above 0 it queues `CloseWindow` on itself that many seconds later.
- `CloseWindow` (`0x1020e3c0`) sends it 0, and the window fades away.
- Its `x`, `y`, colours, fades and channel belong to Source's HUD text, which these inputs do not use; `Display` does ([below](#text-on-the-screen)).

The window (`ui::InfoWindow`) is laid out as the message's case 1 lays it out (`0x10055d5a`, `0x10055c10`) and painted as its paint does (`0x10055a50`):
- **Size and place:** 0.793 of the screen wide, and as tall as the text (wrapped at the width less 70) plus 70, centred on the screen, in screen pixels.
- **Box:** black. Its alpha rises to 210 at 280 a second when opened, and falls back to 0 when closed, when the text is cleared.
- **Text:** the scheme's `Trebuchet` by the screen's width (`Trebuchet_1280` …), (200, 200, 200) at the box's alpha plus 32. It sits 35 down, and (width − its width − 70) / 2 in, at least 35.

*OpenBL's:* text wider than the box is drawn wrapped, line under line, as the box's height already allows; the original draws one line. The same window shows the computers' [notes on hacking](computers.md#hacking) (the message's cases 3 to 6, `Hacking_Strings`): (255, 255, 255) over a black copy two pixels right and down, no box, at the foot of the screen (its `+0x178`: `0x10055cf5`, `0x10055af9`, `0x10055b74`). Case 4, "Difficulty: N", nothing sends. Code: `GameText` in `src/sim/logic.cpp`, `World::info_window`, `ui::InfoWindow`. Test: "game_text: …" in `tests/test_map_classes.cpp`.

## Text on the screen

A `game_text`'s `Display` (`0x1020e3a0`, `0x1020e6b0`) is Source's HUD text: the message itself on the screen, for everyone with spawnflag 1, else for the activator if it is the player. No shipped map sends it; mods do (Bloodlines Prelude II's "A few nights later..." and its discipline selection). As `client.dll` draws it (`CHudMessage`, `0x1010eb20`): "Trebuchet MS" 24, one message a channel (a new one replaces the old), each line at the fractions `x` and `y` of the screen (-1 centred), kept on the screen. It fades in over `fadein`, stays `holdtime` and fades over `fadeout`; effect 2 writes a letter every `fadein`, each turning from `color2` to `color` over `fxtime`. It shows during camera shots too. *OpenBL's:* the fades are the text's opacity (the original darkens its colour), and effect 1 does not flicker. Code: `World::show_text`, `ui::HudText`. Test: "game_text: Display ..." in `tests/test_observatory.cpp`.

## The player's buttons (`game_ui`)

1 in the maps (`CGameUI`): `la_hub_1`'s `pc_control`. The player walking into `trig_nines_cutscene` sends it `Activate`. That `trigger_once` is enabled on arrival in Downtown only at story state 5, by `downtown.py`'s `SetNinesCutscene`. Its `PlayerOn` opens the `popup` sign, the placeholder for the cut cinematic of Nines saving the player from the Sabbat (`vdata/Signs/temp_la.txt`). `PressedAttack` closes the sign and deactivates it half a second later. Bloodlines' `game_ui` passes on the player's buttons as outputs, and that is all it does:
- **`Activate`** (`0x10118cc0`), sent by the player, unless another player holds it, makes that player its player, fires `PlayerOn`, and starts its think.
- **`Deactivate`** (`0x10118b40`), sent by its player, fires `PlayerOff` and `XAxis`, `YAxis`, `AttackAxis` and `Attack2Axis` at 0, then stops it.
- **The think** (`0x10118db0`) runs each step while it has a player:
  - With a `FieldOfView` above −1, it deactivates when the player looks away. That is when the cosine between the view and the line from the eyes to it falls under that value. `pc_control`'s is −1, so this never happens there.
  - Any newly pressed button fires `PressedAny`. Use with spawnflag 128, or jump with 256, deactivates it.
  - Newly pressed buttons fire `PressedMoveLeft`, `PressedMoveRight`, `PressedForward`, `PressedBack`, `PressedAttack`, `PressedAttack2` and `PressedFeed`.
  - Every step it fires `XAxis` (right 1, left −1), `YAxis` (forward 1, back −1), `AttackAxis` and `Attack2Axis` (1 while held), each with its value.

Source's freeze (spawnflag 32) and weapon hiding (64) are gone: no code reads them, so `pc_control`'s 96 does nothing. Its outputs are not named On..., and the entity reads their connections itself (`Entity::read_outputs`). The program passes the buttons to the world each frame as Source's bits (`World::set_player_buttons`). Attack2 is `+wpn_secondaryatk` and feed is `+feed` (bit `0x400000`, the one `PressedFeed` reads). Code: `GameUi` in `src/sim/logic.cpp`. Test: "game_ui: …" in `tests/test_map_classes.cpp`.

## Light patterns

`SetPattern` on a `light` or `light_spot` (28 connections in 7 maps: the Ocean House's flames, the Fu Syndicate's lab) gives its switchable style a pattern: a letter of brightness every tenth of a second, `a` dark, `m` as lit, `z` just over twice as bright, round and round. A light's `pattern` key sets it from the start. Off is off whatever the pattern. Code: `World::light_pattern`, `light_style_value`.

`SetPattern` also turns the light on (it clears spawnflag 1, `0x10130780`). `FadeToPattern` (`0x10130800`) fades instead: from the first letter of the light's pattern to the first letter of the new one, one letter every `fade_time` seconds (`CLightFadeThink`, `0x101308d0`), then plays the new pattern. It turns the light on at once. The Ocean House's Blackout Room (style 53, pattern `a`) is faded up to `m` when the map loads. Walking in sets it to `a`, and 2.5 s later it fades up into a flicker, just after the writing on the wall (`Get_Out`) shows. A light with no pattern fades from `m` if on, `a` if off (*OpenBL's*; the original starts from no letter). Without a `fade_time` the original steps every frame; OpenBL steps at least every 0.015 s. Code: `SwitchableLight` in `logic.cpp`.

## Map logic

**`logic_case`** (15 maps): `InValue` fires `OnCaseNN` for the first `CaseNN` equal to the parameter (without case), else `OnDefault`. `PickRandom` (51 connections in 16 maps: creaking floors, random news, the Giovanni party's patrons) fires one of the sixteen `OnCaseNN` outputs that have a connection, at random (`CLogicCase`, `0x10134420`); with none it warns, as `vampire.dll` does.

**`logic_case_toggle`** (`CLogicCaseToggle`; the tutorial's lift, warehouse, Jack's float and the disciplines' lessons: 8 in `sp_tutorial_1`, 2 more in `la_bradbury_2`, 1 in `la_hub_1`) is a `logic_case` that keeps a current case (`m_iCurrentCase`, from `InitialCase`, an index: the maps' 1 is `Case02`). `InValue` (`0x10134780`) makes the matching case current and fires it, else makes none current (−1) and fires `OnDefault` with the parameter. `InValueDelta` (`0x101348a0`) steps the current case on by an integer (a 0 warns, `WARNING: logic_case_toggle (%s) called Input ValueDelta with 0 delta.`), round the sixteen and counting only the cases set (`0x101346e0`), then fires it, or `OnDefault` when none is current. `PickRandom` is `logic_case`'s. With no case set the original's step goes round for ever; OpenBL's stops. (OpenBL had no `logic_case_toggle` before: they did nothing.)

**`logic_timer`** (`CTimerEntity`, Spawn `0x10131600`): `OnTimer` every `RefireTime` seconds (0.01 at least) while enabled, or after a random time between `LowerRandomBound` and `UpperRandomBound` with `UseRandomTime`; with spawnflag 1, `OnTimerHigh` and `OnTimerLow` in turn. It runs from the map's start unless `StartDisabled`. Its inputs are `Enable`, `Disable`, `Toggle`, `RefireTime` and `FireTimer`. `Enable` starts the wait again, on a running timer too (`0x10131750`). `FireTimer` is the think's own function (`0x101317d0`): on a disabled timer it does nothing; on a running one it fires and the wait starts again. Until 2026-12-25 OpenBL's `FireTimer` fired a disabled timer too and left the wait as it was, and `Enable` left a running timer's wait alone. A function that fires `OnTimer` once for spawnflag 2 (`0x10131680`) was not read further. `ResetTimer`, `LowerRandomBound` and `UpperRandomBound` as inputs are OpenBL's (later Source's). Test: "Entity I/O: FireTimer fires a running timer only, and its wait starts again".

**`math_counter`** (29 in 13 maps: the deaths that end a fight, the switches thrown): a number, `startvalue`, kept within `min` and `max` unless both are 0. `Add`, `Subtract`, `Multiply`, `Divide` and `SetValue` change it, and `OutValue` fires with each new value. `OnHitMax` fires when it comes to the maximum and `OnHitMin` to the minimum, once until the value has been between the two again (`0x10133950`). The Chang brothers' two deaths fire `OnHitMax` once.

**`logic_pythoncheck`** (Bloodlines', 51 in 19 maps): `Test` evaluates its `python_script` in the scripts' `__main__` and fires `OnTrue` or `OnFalse`. The scripts test story state: `G.Kiki_Rescued == 1`, `IsDead("Chunk")`, `G.Story_State == 110 and FindPlayer().HasItem("item_k_sarcophagus_key")`; their quotes are escaped as `\"` in the entity lump, which the parser keeps. A script that raises fires neither output; its traceback goes to the script output. Code: `World::check_script`, `ScriptHost::check`.

**`logic_npc_condition`** (Bloodlines', 3 in `hw_tawni_1` and `la_ventruetower_1b`): `Test` asks whether `target_npc` has `condition` now, as its senses have it ([perception.md](perception.md)): `COND_SEE_PLAYER` (it sees the player) or `COND_HEAR_PLAYER` (it heard them within half a second). It fires `OnTrue` or `OnFalse`. Other conditions are reported as `vampire.dll` reports them (`%s has invalid condition %s!`). The half second is OpenBL's. **`logic_squad_condition`** asks the same of a squad's listed members ([squads.md](squads.md#entities-and-script)).

**`logic_visibility_test`** (`CLogicVisible`, 2 in `ch_glaze_1` and `sm_medical_1`): `CheckVisibility` (`0x1020fe70`) asks whether any of `source_ent` sees any of `target_ent` (`!player` is the player). It fires `OnCanSeeTarget` at the first pair that does, else `OnNotSeeTarget`. That second output is missing from the class's datadesc table and is added to it by hand (`0x1020f90d`); no map uses it. The names are looked up once, at the first check (`0x1020fad0`). If either names nobody then, the entity removes itself. A pair sees (`0x10210250`, `0x102102e0`) when:
- the source stands within `radius` of the target, counted along the axes (|dx| + |dy| + |dz|, origin to origin);
- a sight trace (mask `0x2804091`, past the source) from the source's eyes meets nothing, or meets the target, on its way to the target's centre, or failing that to the lower or the upper corner of its box.

When every source and target is a character (the player always counts), the source must also have the target in its view cone (`FInViewCone`, the player's narrowed by stealth), and Obfuscate must not hide the target from it (`0x10146b20`). So `sm_medical_1`'s clinic guard warns the player only when facing them. `ch_glaze_1`'s bodyguard looks at a `point_target` on Ricky's stool, so its back may be turned. *OpenBL's:* the original first asks that the source stand in the target's PVS (`0x101d20a0`), and here the clear sight line within the radius stands in for that. A player as the source (no map has one) has no view cone to ask.

**Who may touch a trigger** is changed as the game runs by six inputs every trigger takes (`CBaseTrigger`, `0x101c57e0` to `0x101c58d0`): `EnableFlagClient`, `DisableFlagClient` and `ToggleFlagClient` set, clear and turn over its spawnflag 1 (players), `EnableFlagNPC`, `DisableFlagNPC` and `ToggleFlagNPC` its spawnflag 2 (NPCs). Whoever stands inside as their kind is switched on touches it then; whoever stands inside as it is switched off is let go (`World::trigger_flags_changed`). The Society's cave uses them (`sp_soc_2`: each light beam's terminal offers to turn the beam on its own men, `EnableFlagNPC` and `DisableFlagClient`, after which the player crosses it and a guard walking through sets off the alarm). Until 2026-12-25 OpenBL took none of the six, so a beam turned on the guards still caught the player. Tests: "Triggers: the flag inputs change who touches" (`tests/test_sim.cpp`), "Triggers integration: the Society's light beam" (`tests/test_props.cpp`).

**`func_brush`** (`CFuncBrush`, `0x1013dea0`, `0x1013e3a0` to `0x1013e450`): `StartDisabled` hides it as the map starts, and `Disable` hides it later, both through the worker `ScriptHide` uses: not drawn, not solid. `Toggle` hides one that shows. `Enable` shows one that is off, but a hidden entity takes no input except `ScriptUnhide`, so `Enable` never brings one back ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)); the maps that mean to show a brush again send `ScriptUnhide`. Until 2026-12-25 OpenBL drew a brush that starts disabled and took none of the three inputs. Test: "Brushes: a func_brush that starts disabled is hidden" (`tests/test_sim.cpp`).

**`events_player`** takes `EnableOutputs` and `DisableOutputs` (`0x10227210`, `0x10227230`): while off it fires none of its outputs (`sm_oceanhouse_2`'s lift listens for the player's death only once its vent door is broken). Every part of OpenBL that fires them asks `World::player_events`, which gives none while they are off.

What the census of the engine's own inputs, outputs and commands found (2026-12-25) is in [engine_census.md](engine_census.md).

## Not yet

What the census of the Steam maps (2026-12-21: each map run a second in `openbl-cli sim`) still finds with no behaviour in any of OpenBL's code is listed, with what the maps and `vampire.dll` show of each, in [unbuilt_classes.md](unbuilt_classes.md). (`logic_choreographed_scene` and `env_physimpact`, listed here before, are built: [choreographed_scenes.md](choreographed_scenes.md), [physics.md](physics.md#env_physimpact).) Switches, buttons, animated props, `point_teleport` and `env_shake` are in [props.md](props.md); the player's controller NPC in [scripted_sequences.md](scripted_sequences.md#the-players-puppet); the cutscene camera in [camera_tracks.md](camera_tracks.md).
