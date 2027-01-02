# NPC voices

What NPCs say on their own: idle lines, floats near the player, and the barks of their fights and frights. Pain, death and feeding lines are elsewhere ([damage.md](damage.md), [feeding.md](feeding.md)); lines from dialogue files are the conversation's. Read from `vampire.dll`; addresses are its.

## How a line plays

Every voice slot (`CAI_BaseNPCTroika`'s vtable from `0x7a0`) looks its name up in the Character scheme (`vdata/system/sndscheme_char.txt`) and plays it with `CVSoundScheme::Play` (`0x101f5950`):

- **The channel:** the voice channel (`CHAN_VOICE`), so a new line cuts the one the NPC was saying. Volume 1, pitch 100, 66 dB (attenuation 1.25). A float is 80 dB from an NPC with a dialogue; the werewolf's pain and exertion are heard everywhere.
- **The folder:** the table by the NPC's kind (`female`, `male`, `monster`, `animal`), then its map key `soundgroup`, else its stat template's `SoundGroup`; the nearest folder up that has the file.
- **The file:** `<name>.wav`, or `<name>_<n>.wav` with n from 1 to the sound's `MaxRange` (3 unless the scheme says otherwise; Float's is 12).

## Idle lines

Each think (`CAI_BaseNPC::GatherConditions`, `0x1026ec30`), an NPC in the Idle or Alert state (`m_NPCState`, `+0x5cc0`, 1 or 3: `0x1027a424`; the game's own names for the states, `0x1027e660`, make 2 Combat and 3 Alert, and its state choice returns 2 for an attack, `0x102ad478`; so the gate is HL2's, and a fighting NPC says no idle lines), not gagged (spawnflag 2), with no script holding it (`+0xfe8`), not busy with a power (`IsBusyWithDiscipline`, `0x1033e2b0`: the `D_IS_BUSY` flag, which the powers' holds set), may say something (`ShouldPlayIdleSound`, `0x1027a420`):

- **A float first** (`ShouldFloat`, `0x10294070`, and `0x1027a530`): in the Idle state alone (`0x102940db`, `0x102940ee`; OpenBL let an alert NPC float too until 2027-01-02), the player within 50 units (`Float_Sound_Info`) and not in a conversation, the NPC's `floatfreq` neither 0 nor 8, 5 s since its last float, and one chance in `floatfreq` + 1. That think it says nothing else. About 90 map NPCs set a `floatfreq`; no map or script fires the input `PlayFloat`.
- **Else one time in a thousand** (one think in 21 while it comforts someone: `SCHED_TROIKA_COMFORT`, schedule `0x12f`), the line by what it is (`CAI_BaseNPC_IdleSound`, `0x1026ed47`): `Idle_Agitated` when its state's mask (`+0x5b64`, set per state at `0x1026e3e0`: Idle `0x31`, Combat `0x8f`, Alert `0x39`, Hunting and Criminal Suspicion `0x7f`) has `0x2`; else `Upset` when calmed (`D_CALM`, `0x80010000`: bit `0x10000` of the flags' second word, `+0x14bc`); else `Comfort` while comforting; else `Idle_Calm`.
- **The calm** is `Hit_Human_Mesmerized`'s `AI_NPCFlag` (Presence's mesmerize), set on the victim when the hit lands (`0x101de6e1`). While the hit lasts its schedule holds the victim busy, so it says nothing; the hit's end means to clear the flag, but clears it from the wrong word (below, slip 8), so the victim stays calmed and says `Upset` from then on.
- **The think** (`CalcNextNormalThink`, `0x10290b60`) comes every 0.1 s while the NPC is in the player's sight; else, by its distance from them, every 0.1 to 3 s from 2,048 units on (up to 0.3 s more at 3), three times that (6 at most) in their PVS but out of sight, ten times (16 at most) out of it. So an idle NPC in sight says a line about every 100 s.

## Barks

- **Surprised:** an idle NPC with a new enemy, one time in five (`SelectIdealState`, `0x102ad928`).
- **Target_Acquired:** 0.2 s after it faces its new enemy (`SCHED_TROIKA_START_COMBAT`), cutting the surprise short.
- **Target_Lost:** its enemy forgotten (`ChooseEnemy`'s `COND_LOST_ENEMY`), one time in four.
- **Target_GiveUp:** *OpenBL's.* The other three times, as the hunt is given up; the original has 73 recordings of it, and a slot (`0x10294dc0`) that nothing calls. Of a group that gives up together one says it: five seconds between two.
- **Target_Reacquired:** an enemy that had eluded it seen again (`UpdateEnemyMemory`); not while a power holds it.
- **Target_Suspect** and **Suspect_Giveup:** when it investigates and gives up ([reactions.md](reactions.md)).
- **Flee:** once a flight begun at a crime or a supernatural act (the `INITIAL_FLEE` flag).
- **Fear_Start:** in a fight, fearing its enemy and struck by it; and catching fire ([damage.md](damage.md#catching-fire)).
- **Scream_Death:** one think in a hundred while frenzied by Dementation (`D_INSANE`, which Berserk's schedule sets: Berserk, Bedlam), whatever the NPC does (`0x102931c9`).

## Activities

Every NPC's activity change (its `SetActivity`, `0x10272564`, when the new activity differs from the old) goes to the Character scheme's activity hook (`0x101f6010`): the sounds the old activity names are stopped on the voice channel, those the new one names are played there (volume 1, attenuation 1.25). A byte at `+0x5cd8` mutes it around a few of the troika's own activity swaps. The scheme maps its `Activity` keys when it loads (`0x101f4d1b`).

| Sound | Activities |
|---|---|
| `Fear_Loop` | `ACT_COWER`, `_COWER2`, `_COWER3` (fleeing NPCs cowering) |
| `PanicRun_Loop` | `ACT_PANIC_RUN` and its trip and looks |
| `Laugh_Insane_Start`, `_Loop`, `_End` | `ACT_LAUGH_INTO`, `_IDLE`, `_GETOUT` (Hysteria) |
| `Vomit_Start`, `_Loop`, `_End` | `ACT_VOMIT_INTO`, `_IDLE`, `_GETOUT` (Purge) |
| `Disorientated` | `ACT_DISORIENTED` (a power's end) |
| `Scream_Loop`, `Scream_Death` | `ACT_CAULDRON_PAIN`; `ACT_CAULDRON_DEATH`, `ACT_MADNESS_DEATH` (Blood Boil) |
| `Crying_*`, `Snore_*`, `Comatose_*`, `EyeBleed_*`, `Madness_*` | the sobbing, sleep, nightmare, bleeding eyes and madness schedules' activities |
| `Comfort` | `ACT_COMFORT_INTO`, `2`, `3` (comforting a friend) |
| `Lost`, `Animal_Kened`, `Warning_Loop` | `ACT_LOST`, `ACT_SIT`, `ACT_SNARL` |
| `Fed_Upon_*`, `Feed_On_*`, `Feed_On_Animal_*` | the feeding's activities, which a grapple sets past this hook: the first two are the feed's own to play, the third never plays ([feeding.md](feeding.md#sounds)) |

A file that marks a loop (the `_Loop` sounds) plays until the activity changes.

OpenBL: `game::NpcActions::take_activity_changes` tells each NPC's change of the activity its sequence was found by; `game::NpcVoices` stops the sound the old one started (if it is still the NPC's voice) and plays the new one's (`NpcVoices::activity_sounds`), every NPC's. The feeding's are left to the feed, which plays them itself ([feeding.md](feeding.md)). The console says `voice: NAME: Fear_Loop`.

The zombies' idle and float are their own ([zombies.md](zombies.md)); the bosses say none.

## OpenBL

`sim::play_character_sound` (variants to `MaxRange`, on the voice channel through `World::say`, 66 dB; `World::character_sounds` reads the scheme); `game::NpcVoices` runs the idle lines, floats and barks at the original's rates, the barks from `game::NpcCombat::take_cues` and `game::NpcReactions::take_cues`, the activities' sounds ([above](#activities)), Scream_Death for the victims of a Berserk hit (the program's `Senses::insane`), and Upset for the calmed (`game::DisciplineVictims::calm`: once hit with `D_CALM`, for good). The console says `voice: NAME: idle_calm` and the like. Tests: `tests/test_npc_voices.cpp`.

*OpenBL's:*
- the Idle state is an NPC that is idle, at an interesting place, patrolling or following, the Alert state one looking into something (fighting and suspicion pass too: [slip 2](#the-originals-slips)); the gate's script and other tests are OpenBL's owners (talking, held, scripted);
- "in sight" is in the player's PVS with a clear line from their eyes to its head;
- the activity sounds are never muted (the `+0x5cd8` byte is not copied); an activity that lasts less than a frame says nothing.

Comforting someone ([squads.md](squads.md#comfort)), an NPC says its idle lines one think in 21, and they are `Comfort` (`game::NpcComfort`; the voices' `Senses::comforting`).

## The original's slips

1. **`floatfreq` 8 turns floats off** (`cmp eax, 8` at `0x1027a547`), yet 49 of the hubs' NPC makers and the pier's cops set 8; and a frequency of X gives one chance in X + 1, not the "1 time in X" `rules_tables.txt` says. Kept.
2. **Idle_Agitated cannot play:** the idle gate allows only the Idle and Alert states, and neither one's mask has the bit (`0x2`) that picks it; the states whose masks have it (Combat, Hunting, Criminal Suspicion) are refused. Only the zombies, whose gate has no state test, say it, though 83 recordings ship (pedestrians, thugs, cops, guards, the Sabbat, the Tong, and the Gargoyle, the Hengeyokai and Ming Xiao, who are only ever met fighting). Fixed: OpenBL's gate also takes the fighting (`NpcOwner::Fighting`) and the suspicious (`NpcReactions`' Suspicion; `NpcVoices::Senses::suspicious`), who say `Idle_Agitated` at the same one in a thousand a think (about once in 100 s in the player's sight). An NPC looking into something (the Alert state: `NpcReactions`' Investigating and Alert, `Senses::alert`) says calm lines, as in the original. Until 2026-12-20 OpenBL had the two states' numbers swapped: fighters said calm lines and the alert agitated ones.
3. **One stray numbered file silences a whole table's plain ones:** the number of variants is counted over all the folders of a table, so a `_2` anywhere makes every pick numbered: no male NPC's `fear_start.wav`, `laugh_insane_*.wav` or `scream_start.wav` ever plays, and `Surprised` is silent for every man but the Asian and Mercurio. And the count is one past the last number, so a pick can fall on a file that does not exist. OpenBL plays the folder's own: not copied.
4. **MaxRange 3** keeps most folders' fourth to fifteenth lines silent. Kept (it is the scheme's).
5. **Dead slots:** `Target_Acquired`'s slot, `Exert_Light`, `Riled` and `Target_GiveUp` have no caller. `Target_Acquired`'s files play all the same, by schedules ([above](#barks)); the others' never do (OpenBL plays the last's, [above](#barks)); one slot looks up the name `???` and plays nothing; another is a copy of `Target_Reacquired` that nothing calls; `Alarmed_Loop`, `Animal_Kened` and `Warning_Loop` are never called.
6. **The female player's override folders** (`Female_PC_Override`) are supported, but none ship.
7. **`Scream_Start` and `Scream_End` name the activity `Activity`**, which does not exist, so they never play. Kept (data).
8. **A hit's NPC flag is never taken off when it is in the second word:** the hit's end (`0x101def45`) inverts the flag before testing its sign, so a second-word flag (top bit set, as `D_CALM`'s `0x80010000`) is cleared from the first word instead: `FORCE_RELAXED_ANIMS` (`0x10000`) and the top bit go, `D_CALM` stays. So Presence's mesmerize leaves its victim calmed for good, saying `Upset` instead of `Idle_Calm`; it is the only way `Upset` ever plays. Kept (OpenBL keeps the calm).
9. **Misnamed files never load:** `suprised_*`, `target_aqquired`, `target_give_up`, `maddness_*`, names with spaces. One map sets `soundgroup "Unqiue/nurse"`, and nine entities name `Young_Thug/Tong`, a folder that does not exist.
