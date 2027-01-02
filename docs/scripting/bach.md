# Bach

Bach is the Society of Leopold hunter fought in `sp_soc_4`. The map's `npc_VBach` (targetname `Bach`, `stattemplate` `Bach`, `additionalequipment` `item_w_rem_m_700_bach`, `alternateequipment` `item_w_katana`) is `vampire.dll`'s `CNPC_VBach` (factory name at `0x1036347b`).

In OpenBL his fight is in two parts:

- `sim::BachState` (`src/sim/bach.cpp`) holds what the original keeps on him (its datadesc, `0x1062d274`), his inputs and his damage filter. `sim::Npc` holds and saves it.
- `game::Bach` (`src/game/bach.cpp`) runs the fight on it: his conditions, schedules and tasks.

With the katana he fights as any NPC does (`game::NpcCombat`'s melee), which asks him first at the end of each of its schedules. Otherwise he is busy with his own moves and combat leaves him alone.

**Not playtested.**

## His stats and gear

`npctemplate001` "Bach":

- Max_Health 440, Armor_Rating 5.
- Damage filters: Bashing 0.80, Lethal 0.60, Aggravated 1.00.
- No knockbacks, not Kindred.
- Strength 3, Dexterity 4, Stamina 1, Perception 5, Wits 3.
- Brawl 2, Dodge 1, Firearms 1, Melee 1.
- Numina: Shield of Faith 5, Holy Light 5.

`item_w_rem_m_700_bach` is his rifle: rem700 animations, a magazine of 6, `1 Lethal Ranged_Combat DMG_BULLET`, BaseLethality 25. His model has the whole `rem700_*` and `katana_*` sets and `holy_light_*`, but no walking back with the rifle (`ACT_WALKB_REM700`). His rifle's wield model (`w_m_rifle_rem700_bach.mdl`) has no attachments, unlike the plain rem700's (`muzzleflash`, `1`), so its shots' muzzle flash has nowhere to be put. That is the content's; the program logs it.

His precache (`0x103637b0`) loads `item_w_grenade_frag`, `item_w_katana`, `item_w_rem_m_700_bach`, and `Character/Boss/Bach/bach_grenade.wav`, `bach_shield.wav`, `bach_camp_warn.wav`, `bach_holy_light.wav` and `snipe_warn6.wav`. He says each of these lines on his voice channel (channel 2, volume 1, attenuation 0.8).

## The map's side

- **The start.** A `logic_auto` fires `trigger_start_cine` at 1 s. That trigger sends `Bach,SignalVulnerable,0`, starts the cameras, sends `CreateControllerNPC`, and sends the player's `RemoveDisciplinesNow`. The map's `ClearActiveDisciplines` does the same as `RemoveDisciplinesNow` (`InputClearActiveDisciplines`, `0x1033d8a0`, calls the same `0x10147a60`).
- **The talk.** He talks to the player through the cutscene. His `OnDialogEnd` sends `SetRelationship player D_HT 10` and `TweakParam VISION 3600`; his vision is 0 until then.
- **The grenade zones.** `trigger_multiple`s `grenade_trigger_5` to `_10` send `Bach,GrenadeEnter,N` as the player enters and `GrenadeExit,N` as they leave.
- **His death.** His `OnDeath` unlocks `bachdoor`. The death cutscene is a hidden `Bach_2`'s (`bach_2_sequence`, `bachs_dramatic_death`), then the cave-in and the 60 s `get_out` timer.

**The Unofficial Patch has two of him.** `Bach` has the conversation; a second after it `bachSwap()` hides him (`ScriptHide`) and shows `Bach_plus` in his place, both with `is_bossmonster` 1. OpenBL's own code for him follows the one who is not hidden (`Bach::find`), and a boss a script has hidden loses his health bar (`BossBars::update`). Until 2027-01-02 both had one (the owner's report).

## His inputs

- **SignalVulnerable** (`0x103661d0`): he can fight from now on (`m_bCanFightYet`, `+0x66a8`). Before that:
  - his `OnTakeDamage` (`0x10363c70`) refuses every blow;
  - his `RunAI` (`0x10363b60`) drops his enemy every think;
  - his `OnStateChange` keeps him out of combat.
- **GrenadeEnter** (`0x10366120`): the zone the player is in (`+0x667c`).
  - A parameter that is not a whole number sets zone 0.
  - Zone 8 counts only off his perch, and zone 10 only on it.
- **GrenadeExit** (`0x10366190`): back to zone 0, if it was that zone.

## His shield

Shots cannot hurt him while his shield is up. `OnTakeDamage` zeroes the float damage of a bullet or buckshot (`0x4000002`) while the shield is up. A shot's damage is that float alone, so a shot does nothing. A shot taken while the shield is down makes the shield due (next shield time 0). Any other damage makes the holy light due instead.

His `GatherAttackConditions` (`0x10363db0`) acts on being hurt (`COND_LIGHT_DAMAGE` or `_HEAVY_DAMAGE`), with the player in sight:

- If the player is near enough and the holy light is due, it sets the holy light's condition. The reach goes by his teleport state: 768, 768, 384, 384.
- Otherwise, if the shield is due, he raises it: Shield of Faith 5, for 6 s, the next no sooner than 20 s on, with `bach_shield.wav`. OpenBL sets it with `sim::set_scripted_discipline`, which brings its soak with it.

`RunAI` lowers it once its time is over.

## His conditions

Each think (0.1 s), with the player in sight (`COND_SEE_ENEMY`):

- the hurt conditions above;
- past the half second after a weapon switch, `MELEE_RANGE` (0x7a) within 72 units, else `RANGED_RANGE` (0x79).

His rifle may fire at a player in front of him (dot 0.5 or more) or within 120 units. It has no greatest range.

## His choice

His `SelectSchedule` takes the troika's first, then his own (`0x10364080`, `0x103642f0`):

- **The holy light** comes first, when its condition is set. The next is due no sooner than 15 s on.
- **With the katana:**
  - `RANGED_RANGE` switches to the rifle;
  - otherwise the melee's own choice runs (`game::NpcCombat`).
- **With the rifle:**
  - `MELEE_RANGE` switches to the katana;
  - otherwise a reload when one is due (combat's reload);
  - otherwise `SCHED_VBACH_RANGE_ATTACK1`. His `TranslateSchedule` (`0x10363a30`) turns the troika's chase and attacks into it wherever he is not at a movement spot.
- **With nothing in hand:** whichever weapon the range calls for.

*OpenBL's:* at a movement spot, the original lets the troika's own choices through: its cover, and its moves for a player out of sight (with `m_bFireOccluded`). OpenBL takes `RANGE_ATTACK1` there too.

### The switches

`TASK_VBACH_RANGED_SWITCH` and `_MELEE_SWITCH` swap his weapons (`Weapon_Switch`). The next switch is due no sooner than 0.5 s on, and a 1 s wait follows. OpenBL swaps his `additionalequipment` and `alternateequipment`. The program puts the new weapon in his hand.

With the katana, his choice is made at the end of one of the melee's schedules, in the middle of the pass over all the fighters. His fighter is made anew for the new weapon after that pass (`NpcCombat::rearm`). Until 2027-01-02 it was replaced at once, and the pass went on from a fighter that was gone: the game crashed as he went back to his rifle (the owner's crash, read from its dump; test in `tests/test_bach.cpp`).

## His shot

`SCHED_VBACH_RANGE_ATTACK1` runs four tasks in order: face the player, wait for the attack time, fire, then wait up to 1 s more. Its interrupts are `ENEMY_DEAD`, `MELEE_RANGE` and the holy light's condition.

Its wait (`TASK_WAIT_ATTACK_TIME`, its start at `0x103645a0`, its run at `0x103652b0`) is his warning:

- The shot's warning comes 0.2 s on, plus 0.08 s for each dot of the player's `Defensive_Maneuvers`.
- From a new place, the warning comes after his skip time instead: by state 1.3, 1.0, 1.2, 1.2 s.
- Either way, it then comes 0.1 s later for each dot of the better of the player's `Close_Combat_Melee` and `Close_Combat_Brawl`.
- At the warning he says `snipe_warn6.wav`, and the shot comes 1.5 s after.
- A camper changes the wait, both at its start and on each think while it runs:
  - hidden, no shot and no warning come at all;
  - seen again, the shot comes 0.15 s on, with no warning, and the camper is forgotten.

The shot is fired only if armed (`+0x66a4`): the wait arms it as it ends, and the shot disarms it. OpenBL fires it through `game::NpcCombat::fire`, as any gunman's shot: its dice, tracer, sound and one round off the magazine.

## Where he stands

He has no `MOVE_GROUND` at his spawn (`CapabilitiesRemove(1)`) and loses it again at each teleport, so he stands where he is. `sim::BachState::can_move` keeps it. *OpenBL's:* without it, combat's melee has him strike when he can and otherwise stand facing the player, and a reload is done where he stands (`NpcCombat::set_rooted`). The original's moving schedules simply fail there.

## The holy light and the teleport

`SCHED_VBACH_HOLY_LIGHT`:

1. **Wield** (`TASK_VBACH_HOLY_LIGHT_WIELD`): he takes up `item_d_holy_light` (`ACT_IDLE_HOLY_LIGHT`) and says `bach_holy_light.wav`. He is off his perch for good (`m_bBachInStartingPosition`). He is in his fight all the while. Until 2027-01-02 OpenBL took him out of it with the light in his hand, which is no weapon the fight code knows, and a blow then frightened him: he cowered (the owner's report, with Celerity 5, whose slowed time leaves room for a blow in that second). He, and any NPC with `is_bossmonster` that hates whoever struck it, no longer runs from a blow (the second *OpenBL's*).
2. A 0.6 s wait.
3. **Fire** (`TASK_VBACH_HOLY_LIGHT_FIRE`): his Active Holy Light (stat 0xf) goes to 1 for the weapon's `PrimaryAttack` (`0x103f2ae0`). That attack raises `m_flHolyLightEndTime` (`+0x13d4`) of every Kindred in his PVS to now + pow(level, 1.43): 1 s at level 1. It does no damage, and nothing on the server blocks the player meanwhile. The weapon is then put away and the last one comes back. OpenBL plays `ACT_CAST_HOLY_LIGHT` and tests the PVS from his eyes to the player's.
4. **The teleport** (`SCHED_VBACH_TELEPORT`):
   - He finds the node of hinttype 17000 + his state, nearest within 5000 (`info_node_bach_teleport_1` to `_4`).
   - He is moved there at once, his facing kept, with no effect, and loses `MOVE_GROUND`. His state moves on (0 to 3, round).
   - He raises a shield for 3 s, and the next shield is put off 6 s more.
5. **Where next** (`TASK_VBACH_FIND_RUN_TARGET`, `0x10364e43`), by his new state:

   | State | He gets MOVE_GROUND | Runs to | Movement spot |
   |---|---|---|---|
   | 1 | yes | `info_node_bach_run_1` (17004) | yes |
   | 0 | yes | `info_node_bach_run_2` (17005) | no |
   | 3 | yes | stays | yes |
   | 2 | no | stays | no |

   - With no run, his first shot from there comes after his skip time.
   - After a run (`TASK_VBACH_ARRIVED_RUN_TARGET`), he loses `MOVE_GROUND` again unless the node is a movement spot. He takes the rifle, and his first shot comes after his skip time.

### On the player's screen

The holy light on the player's screen is client.dll's (`0x1019231d` to `0x1019247e`; CViewEffects). It is blinded while the end time is in the future:

- **As it begins:**
  - a white fade in over 0.5 s and one out to its end; the two cross at a third of a second, so the screen is never under two-thirds white and is wholly white at the end;
  - the view turns at once to a fixed direction, yaw 260.06° and pitch 5.8° up (`PullTowardsHolyLight(1.0)`, applied in `ApplyShake`). The turn is an offset to the view only: the mouse still turns it, and the player's aim does not follow it.
- **As it ends:** a white fade in over 0.75 s, and the offset goes.

OpenBL puts the fades on the world's screen (`sim::World::screen_fade`) and the offset on the program's camera (`holy_pitch`, `holy_yaw`).

While blinded the original draws none of the map. `CViewRender::RenderView` (`0x1019dbd0`) asks `CViewEffects::IsHolyLightActive` (`0x1019dde2`) and skips the 3D skybox, the visibility, the scene (world, entities, water) and the view model (`0x1019df31`). In their place `CViewEffects::RenderHolyLightBox` (`0x10197800`) draws:

- **The `holylight` sky box**: the engine's `DrawNamedSkyBox("holylight", 1, 1, 1)` loads `materials/skybox/holylight` rt, bk, lf, ft, up and dn (UnlitGeneric, `$nofog`) for the draw and puts the map's back. It is aligned to the world axes round the eye, untinted, and does not turn with the view's offset: the turned view looks at another part of it.
- **The cone of rays** (`CGodLight`, a `CLightRays`, vtable `0x10227c00`; one static instance, `0x10618800`, kept from blind to blind and map to map). Its 60 rays are made once (ctor `0x10049fc0`: `CLightRays(60, -20, 20, 0.1, 0.2, 0.9, 1.0)`): each an angle round the cone (0 to 360°), a speed (−20 to 20° a second), an inner end (0.1 to 0.2 of the cone's length) and an outer one (0.9 to 1.0). Each drawn frame (`0x100492b0`) the angles move on by the frame time, the rays are sorted by angle, and those past 0 or 360 wrap to the other end. Every third place in that order is lit, (100, 100, 80); the others add nothing. The places keep their numbers as rays pass one another, so the twenty lit spokes slide round; a ray that wraps takes its number with it (`0x1004a020`). The cone (`DrawGodLight` `0x1004a0a0`, `CLightRays::Draw` `0x10049500`) has its apex at eye − (17, 97, −10), 99 units off where the view is turned to, its axis (25.5, 145.5, −15), fixed in the world, and a half-angle of 20°; the eye is on the axis two thirds of the way along. Each ray is clear at its inner end, its colour halfway, clear at its outer end, and each pair of neighbours makes four triangles, so the cone is one ragged band. It is drawn with `engine/vertexcoloradditive` (added, no depth test). Seen from the eye, the spokes start dark a few degrees from the middle of the screen and are brightest at and past its edges.

The white fades are drawn over both. OpenBL draws the same (`game::GodLightRays`, `render::GodLightRenderer`; the program's `draw_view`). *OpenBL's:* the rays' random draw is its own (the original's comes from vstdlib's unseeded stream).

## Campers

His `GatherConditions` ends with a check for a player hiding from him (`0x10365a90`, each think). He looks with ten lines (the sight mask, `0x2804091`). *OpenBL's:* its ten points are along the player's height.

- **Seen** after being hidden: if he holds a camper, `SCHED_VBACH_RANGE_ATTACK1` begins at once, and the camper is shot 0.15 s on.
- **Hidden, the first think:**
  - His last hiding place is compared with this one. If |dx| × |dy| is under 20000, the hiding place counts as reused, and a second reuse running makes the player a camper. Otherwise the count starts again.
  - The place is kept.
- **Hidden over 4 s:**
  - If the player has moved under 200 units along either axis, they are a camper.
  - The place and time are kept again.
- **Zones 7 and 10:** the player is a camper on every think while hidden there, and a new one each time. So his line is said again on each think. The engine lets the same sound go on while it plays, so the line plays over and over while the player stays.
- **The throw.** With a camper:
  - on his perch, he throws a grenade at the zone's spawn point;
  - off it, with his state 0, zone 8 would throw from `grenade_spawn_8`, which `sp_soc_4` lacks;
  - anywhere else, there is no grenade.
- **His line.** A new camper hears `bach_grenade.wav` where a grenade could come, and `bach_camp_warn.wav` where none could.

## His grenades

He does not throw his grenades from the hand. He makes one at a spawn point (`0x10365860`, called with the point's name and a speed):

1. No more than one every 5 s (`+0x6680`).
2. The point is found by name. If the map has no such point, nothing happens.
3. An `item_w_grenade_frag` is created at the point's origin and angles and armed. Armed, it cannot be picked up. It takes damage, with 1 health.
4. It is launched along the point's facing at the given speed, with no spin. The camper is forgotten.
5. It goes off 3 s on (`DetonateThink`).

The points are `info_node_shoot_at`s `grenade_spawn_1` to `_10` (no `_8`; 1 to 4 are not used here):

| Zone | Point | Speed |
|---|---|---|
| 5 | `grenade_spawn_5` | 300 |
| 6 | `grenade_spawn_6` | 80 |
| 7 | `grenade_spawn_7` | -26 |
| 9 | `grenade_spawn_9` | 85 |
| 10 | `grenade_spawn_10` | -26 |
| 8 | `grenade_spawn_8` | 15: the map has no such point |

**The blast.** Its `Detonate` (`0x103ef260`):

- puts `grenade_frag_emitter` where it is;
- gives a light (255 180 100, its `m_flDmgRadius` of 512, `grenade_lighttime` 3 s, `grenade_lightdecay` 2000);
- plays its botch sound;
- calls the game rules' `RadiusDamage` (`sim::World::radius_damage`) over twice that radius, 1024 units, with its activation's damage. That is `1 Lethal Throwing DMG_BLAST`: 1 die, the floor of the falloff. Bach is not spared;
- shakes the screen (25, 150, 1 s, over 1024).

**Over the cliff.** The points for zones 5, 6 and 9 stand 20 units over the top of the cliff, some 60 units short of its edge along the throw, which is meant to take the grenade over it. *OpenBL's:* a grenade made with ground within 64 units under its point is also tossed up at 300 units a second, so it clears the edge in the air. How far the original's physics roll it was not read. Until 2027-01-02 OpenBL's friction stopped it on the top, where its blast reached nobody below.

**What it does.** One die is mostly soaked, so a grenade seldom hurts. It throws the player all the same ([damage.md](damage.md#thrown-by-a-blast)), away from where it went off. In a trial of 20 places in each zone, it caught the player at about 17 in zone 5, 15 in 6, 11 in 7, 15 in 9 and none in 10. In zone 10 it is thrown from `grenade_spawn_10` as the map has it and stops on the stairs, out of sight of the zone.

**Shot first.** A grenade shot before it goes off is removed without a blast (`CBaseEntity`'s `OnTakeDamage` and `Event_Killed`). OpenBL makes it a `prop_physics` of the item's world model (`g_pineapple.mdl`) with 1 health. Its physics are OpenBL's (`sim::PhysicsProps`, from the model's `.phy`). It keeps its fuse in its own keyvalue, so a loaded game's grenade still goes off.

*Inferred:* the blast is credited to Bach. The original credits whoever its damage record names, which is most likely the world.
