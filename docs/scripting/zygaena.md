# Zygaena

The fight in the fish market (`ch_fishmarket_1`, `npc_VHengeyokai`), as `vampire.dll`'s `CNPC_VHengeyokai` has it. Code: `openbl/game/hengeyokai.hpp` (`game::Hengeyokai`), the change and the freezing in `src/sim/npc.cpp` and `src/sim/world.cpp`. Tests: `tests/test_hengeyokai.cpp`. Not playtested.

## His change

His conversation's end fires `Relay_Combat_Start`: he hates the player and Yukie (`D_HT 6`), two seconds on she hates him (`D_HT 5`), the coolant triggers are enabled, and he gets `StartTransformation` (`0x10383180`, `SCHED_VHENGEYOKAI_TRANSFORM_TO_SHARK_MAN`). Untargetable, he takes his monster's hull, `HENGEYOKAI_HULL` (hull 18, 60 × 60 × 100, `0x102d5be0`), and fades over two seconds into a double of `monster/Hengeyokai/hengeyokai.mdl` ([disciplines.md](disciplines.md#the-bosses-change)). Then he is the monster, healed whole.

His template's kit is `item_w_hengeyokai_fist` alone. *OpenBL's:* its NPCs fight with their `additionalequipment`, so it is put there.

## His choice

`SelectSchedule` (`0x1037fca0`), in combat:

1. **On his way to a fish**, cut short: at an enemy he can strike or that is too close, he [goes for them](#his-blows). Else he looks for a fish again, or stands a quarter of a second.
2. **With a fish in his hand:**
   - 5 to 8 s after he took it, with a way to the enemy, he throws it whatever the line.
   - Enemy out of sight, or no throw line: he runs to where he last knew them, 3 s at most, carrying it. Getting no line, he throws it all the same.
   - Enemy too close: he drops it.
   - Once per fish, 5 times in 100, he only feints. The throw follows.
   - Else he throws, first turning to within 20° (a second at most).
3. **With none:** he looks for one, else fights as any NPC does ([melee.md](melee.md#npcs-in-a-melee)).

**Looking for a fish** (`0x10382d40`, `0x10381cd0`): always for an enemy he has no way to; else 80 times in 100, or 40 having just found one. It is the nearest entity named `fish` within 1024 units, lying still, and no farther off than the enemy (unless he has no way to them). One he could not get to is left alone for 20 s.

## The fish

He runs to within 80 units, turns to it and picks it up (`ACT_PICKUP_LIGHT`; event 2040 puts it in his hand, a `phys_animlink` at `Bip01 R Hand`). He passes through it from then until 0.75 s after he lets go. The throw (`ACT_PICKUP_LIGHTTHROW`, event 3005, `0x10382400`) sends it flat, with no upward part, at the speed that brings it down on the enemy's origin raised 48 units. In the original it only shoves whom it strikes: a prop hurts by its impact only with spawnflag 2 ([physics.md](physics.md#impact-damage)), which the market's fish (spawnflags 8) do not have. OpenBL's [hurts](#openbls). The throw line (`0x10382020`) runs to the enemy's eyes from 80 units to the right of his.

## His blows

After a fish (`0x10382f60`): farther than 400 units he runs at the enemy 70 times in 100, farther than 200, 40; else he walks. He strikes from where one of his two attacks is made: `Claw_Attack01` (50 to 128 units) or `Hengeyokai_ChargeAttack` (314 to 432). Between the two he runs up ([melee.md](melee.md), the attack condition).

Half the blows that would knock him back do not (`0x10380320`), and one he stands does not stop what he is doing (until 2026-12-28 OpenBL's cut his swing off). He cannot be set on fire (`0x1037e7f0`). He pushes props in his way aside, as the first Tzimisce creation does ([tzimisce.md](tzimisce.md)), but steps over those he clears.

His steps (events 2050 and 2051) shake the screen (amplitude 2, frequency 0.2, 0.2 s, within 1024 units) and play `stomp_1` to `_4.wav`, only once he has changed; until then they are nothing, not even an ordinary step (`HandleAnimEvent`, `0x1037fb60`). Until 2026-12-28 OpenBL gave him ordinary steps throughout and never shook the ground: the events did not reach his fight. Code: `sim::play_npc_footstep`.

## Frozen

Any damage from a `point_explosion` (`0x103801d0`) freezes him. The market's eight coolant tanks each set one off when they break. For ten seconds (`SCHED_VHENGEYOKAI_STUNNED`, `0x103830e0`) he wears his frozen skin (1) and stands; nothing interrupts it, and he drops his fish. At its end (`0x10383130`) his own skin is back and `Hengeyokai_freeze_emitter` falls off him.

## Yukie

NPCs hate one another where `SetRelationship` names another NPC ([reactions.md](reactions.md#relationships)): she fights beside the player, and he fights whichever of the two is nearer.

**She shoots the tanks.** Each coolant tank has a hint before it for her alone (`info_node_shoot_at`, `Coolant_Target1` to `8`), shown while an NPC stands in the tank's trigger. With her crossbow out (she starts with the katana and changes as any NPC with two weapons, [melee.md](melee.md#the-second-weapon)) and a shown hint within its reach and in her sight, she turns from him and shoots the tank: one bolt breaks it (20 points against its health of 10), and its cold freezes him if he is still by it ([melee.md](melee.md#shooting-at-a-hint)). Until 2026-12-25 OpenBL's Yukie never did.

## A mod's

An NPC of the class whose model has the monster's pickup (`ACT_PICKUP_LIGHT`) from the start is the monster at once: Bloodlines Prelude I's beast on the oil rig ([MODS.md](../MODS.md#bloodlines-prelude-i)). Never having changed, it keeps the human hull, and its steps neither shake the ground nor sound, as in the original. It fights once it sees the player, as any hater does, where Zygaena, fresh from his change, is on the player at once: the beast of the vision under Prelude II's church waits below, and knows nothing of the player upstairs.

## OpenBL's

Two changes make him more of a fight than the original's (since 2026-12-24):

- **What he throws hurts.** The object strikes the player, or the enemy he threw it at, once a throw, within 3 s and while it goes at least 200 units a second: 24 dice of bashing damage (soaked as any), and the player is knocked back by the side it comes from. An object the mod flags to hurt by impact (Prelude I's body parts) does this instead of its impact damage while thrown (`PhysicsProps::Body::thrown`), so none strikes twice. Code: `game::ThrownObject` (Ming Xiao's too), `Hengeyokai::fly`.
- **He keeps at the enemy.** He does not step back (`ACT_STEPBACK`, 2.7 s of his time after most blows), his claw strikes an enemy nearer than its 50 units too (two bodies touching are 46 apart), and he closes in on a player knocked down, who is open to attack again 1 s after they are up. Code: `npc_brawl.cpp`. Against a player standing still in the test he landed a blow every 5 s before; his attacks themselves are no faster. Test: "his blows and throws come often enough".

The rest:

- "Too close" is nearer than his shortest attack is made from (50 units).
- His chases (`CHASE_ENEMY_*`) and idling are `game::NpcCombat`'s.
- A fish in his hand is held by its middle, not turned with the hand. A game loaded with one in his hand finds it falling.
- Not built: the fish made of ragdolls (`Bone01`, `Bone04`), which no shipped map has.
