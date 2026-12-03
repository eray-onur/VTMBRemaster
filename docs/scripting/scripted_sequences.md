# Scripted sequences

A `scripted_sequence` is a mark in the map that takes hold of an NPC: it has the NPC come to the mark, wait in a pre-idle, play an action and idle after. Chained, they are the maps' routes and scenes: Romero leaving his couch for the cemetery gate, Doris running to her corner to cower, the sitters at the bars. 606 of them and 14 `aiscripted_sequence`s stand in 61 of the Steam maps.

Read from `vampire.dll`: the class is Half-Life's `CCineMonster` kept as `CCineNPC` (vtable `0x104771e4`), with a queue and a few flags of Troika's. Spawn `0x101a6f10`, `BeginSequence` `0x101a7390`, the search `0x101a7600`, `PossessEntity` `0x101a7880`, `DelayStart` `0x101a8cf0`, `SequenceDone` `0x101a8460`, `PostIdleDone` `0x101a8640`, `CanPlaySequence` `0x10278090`, the NPC's script tasks `0x102868f2`–`0x102894e2`.

Code: `sim::ScriptedSequence` decides who is taken, when, and in what order; `game::ScriptedSequences` walks and plays the NPC and reports back; `game::npc_walk_to` is the walk it shares with the patrols.

## Keys

| Key | Meaning |
|---|---|
| `m_iszEntity` | The NPC: a targetname, else a classname; `!activator` |
| `m_flRadius` | Only NPCs within this of the mark (0: anywhere) |
| `m_fMoveTo` | 0 stay; 1 walk to the mark; 2 run; 3 the custom move; 4 put on the mark at once; 5 turn as the mark faces |
| `m_iszIdle` | The pre-idle, shown until the action starts |
| `m_iszPlay` | The action: a sequence label or an activity |
| `m_iszPostIdle` | Shown after the action |
| `m_iszCustomMove` | The gait of `m_fMoveTo` 3 |
| `m_iszNextScript` | The script that takes the NPC when this one ends |

`m_flRepeat` and `m_iszLinkedSequence` do nothing in the shipped maps.

| Spawnflag | Meaning |
|---|---|
| 4 | Repeatable. Without it the script is removed 0.1 s after it ends |
| 16 | Starts when the map does |
| 32 | Cannot be interrupted |
| 64 | Takes an NPC whatever it is doing |
| 256 | The post-idle loops |
| 512 | Priority: cannot be put out of an NPC's queue |

Inputs: `BeginSequence`, `MoveToPosition` (no map uses it), `CancelSequence`. Outputs: `OnBeginSequence` as the action starts, `OnEndSequence` as it ends; the NPC is their activator.

## Taking an NPC

- **When.** `BeginSequence` sets the action's time to 0.05 s on and looks for the NPC. An unnamed script, or one with spawnflag 16, looks a second after the map starts; a named one then holds its NPC in the pre-idle until `BeginSequence` comes.
- **Who.** The first NPC `m_iszEntity` names, within the radius, that can play: not dead, and not busy (fighting, fleeing, talking, held) unless spawnflag 64 overrides. An `aiscripted_sequence` always overrides.
- **Nobody.** It looks again every second. Each failed look also makes every script of the same name let its NPC go, as the original's `CineThink` does.
- **An NPC already in a script** is not taken: the new script waits its turn as that script's next. It puts out one that waited before it, unless that one has priority or is the map's own `m_iszNextScript`; then the new script is refused. An `aiscripted_sequence` does not wait.
- **Begun again in its own post-idle**, a script waits its own turn, and starts over if it is repeatable.

## The phases

1. **To the mark** (`m_fMoveTo` 1, 2, 3): the NPC walks (`ACT_WALK`), runs (`ACT_RUN`) or moves with the custom gait to within 2 units of the mark, is planted on it, and turns to the mark's facing. Mode 4 puts it there at once; mode 5 only turns it.
2. **The pre-idle**, until the script's time has come. With none, the NPC idles (or keeps the custom gait it arrived in).
3. **The action**, once, with its root motion. `OnBeginSequence` fires at its start, `OnEndSequence` at its end. An empty action ends at once: that is how the walking legs of a route work.
4. **The post-idle**, once; looping with spawnflag 256, until another script wants the NPC. A script with something waiting skips it. So do the map's chains: their next script is known from the start.
5. **The end.** The NPC is let go, or taken by the next script. A script may be its own next only if it is repeatable (Doris's cower: a loop that never ends).

**Scripts of one name start together.** Each NPC on its way to a mark is counted over all scripts of that name; when the last has arrived, all their actions start 0.05 s later. A named script that started on spawn and was never begun still plays on arrival, for the same reason.

## The player's puppet

52 scripts in 23 maps name `!playercontroller`: the NPC a scene puts in the player's place, so that scripts can walk and pose the player. `events_player`'s `CreateControllerNPC` makes it (72 connections in 40 maps) and `RemoveControllerNPC` takes it away.

Read from `vampire.dll`: `CBasePlayer::GetControllerNPC` `0x10161a70`, `RemoveControllerNPC` `0x101618e0`, the NPC's Spawn `0x103a4510`, the player following it `0x1016c5be`, the commands dropped `0x10351090`, the name's lookup `0x100f7460`.

- **The NPC** is an `npc_VPlayerController` named `playercontroller`, made where the player stands, facing as the player faces, with the player's model. It is never drawn.
- **While there is one** the player's commands are dropped whole (keys, buttons, mouse), and every frame the player is put where the NPC is, facing as it faces, playing what it plays. What is seen is the player's own body. A player caught running stands still at once.
- **`!playercontroller`** names that NPC and nothing else. With no controller it names nobody, never the player: a script for it finds no one and looks again each second, a `point_teleport` of it does nothing.
- **A script takes it as any NPC.** The Chang brothers' `player_perch` (move-to 4, no action) puts it on the balcony's mark, and the player with it.
- **Removed,** the player stays where the NPC stood and has the controls back. The view's direction is not changed.
- **`RemoveDisciplinesNow`** takes a controller away too; `RemoveDisciplines` only ends the disciplines.

`ImmobilizePlayer` and `MobilizePlayer` (13 connections each) stop and free the player's legs without a controller; the view still turns.

Where OpenBL differs:

- The player is lifted clear of the floor when the controller is removed. `sp_giovanni_5`'s mark is a hair inside it.
- Whether the original forces a third-person view while a controller has the player was not determined; OpenBL keeps the view as it is and draws the body whenever the view is away from the eyes.

Not built: the controller's `LookAtEntityEye`, `LookAtEntityCenter` and `LookAtEntityDefault` inputs (18 connections), `TeleportToEntity`, and the Protean wolf, which is a controller NPC of another class.

## Interruptions

- `CancelSequence` makes every script of that name let its NPC go, with no `OnEndSequence`. `Kill` lets the script's own NPC go first.
- An NPC that dies is let go.
- A script that can be interrupted lets its NPC go when the NPC starts to fight, flees, cowers, is held, or is talked to. Zygaena's stool script is begun again by her `OnDialogEnd` for this reason.
- A script with spawnflag 32 keeps its NPC: it does not hear noises, react to the player's acts or fight. Talked to, it talks as the script has it and does not turn (the Prince at his desk).

## The walk

`game::npc_walk_to`, used by scripts and patrols alike:

- Straight where the way is clear, else by the map's node graph, at the gait's ground speed.
- A door in the way is opened, and waited for.
- Something in the way for half a second (a door's open leaf, a chair): the NPC goes by a point to its side, the nearest that is clear from where it stands and clear to where it heads. This stands in for Source's local navigation.
- An NPC that finds itself inside something that moved against it steps out of it (`game::npc_step`).

## Where OpenBL differs

- **A mark no way leads to.** After three tries the NPC is put on the mark, so that what waits for the script goes on. The original keeps trying.
- **A sequence the model lacks** plays nothing: the phase ends at once. The original plays the model's first sequence. 27 scripts in the shipped maps name such sequences.
- **A looping pre-idle that is also the action** loops. The original holds its first frame.
- **Planted on the mark, the NPC keeps the height it stands at.**
- **It turns at 360 degrees a second**, as OpenBL's other walkers.
- **A script that waited its turn is forgotten once it has had it.** Whether the original keeps it as the script's next for later runs is not read.
- **`BeginSequence` for a script holding its NPC** just sets the action's time. The original's code path there is not fully read.
- **After a load** a script starts its current phase again: the state is saved, not the animation's place.

## Not built

- **`OnScriptEvent01`–`08`**, fired by animation events (6 scripts).
- **Where the action leaves the NPC** when its animation moves the skeleton without root motion (spawnflags 128 and 8192).
- **Spawnflag 4096** (the NPC walks through others) and 8 (leave the corpse).
- **`aiscripted_schedule`** (23 in 8 maps), **`logic_choreographed_scene`** (100 in 29 maps), which many scenes combine with their scripts. The cutscene camera is in [camera_tracks.md](camera_tracks.md).
- **What begins some scripts:** the NPC outputs `OnHearCombat` (Doris's cower) and `OnFoundPlayer`.
