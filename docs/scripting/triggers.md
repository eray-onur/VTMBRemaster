# Triggers, filters and map logic

The entities the maps' own logic runs on, beyond relays, timers and touch triggers (those are in the [roadmap](../ROADMAP.md)'s entity I/O lines). The figures below count the Steam release's 101 maps. Code: `src/sim/filters.cpp`, `src/sim/logic.cpp`, `src/sim/triggers.cpp`; tests: `tests/test_sim.cpp`, `tests/test_script.cpp`.

## Filters

A filter says whether an activator passes. Six classes appear in the shipped maps:

| Class | Count | Passes when the activator's |
|---|---|---|
| `filter_activator_name` | 34 in 21 maps | name matches `filtername` (without case, a trailing `*` matching any ending: `prostitut*`) |
| `filter_activator_inventory` | 12 in 3 maps | inventory holds `item_name` (Bloodlines': the theatre's wireless cameras, the temple's idols) |
| `filter_activator_class` | 6 in 6 maps | class matches `filterclass` (`player`, `npc_vzombie`) |
| `filter_multi` | 3 in 3 maps | `Filter01`…`Filter05` all pass (`filtertype` 0) or any does (1) |
| `filter_activator_feat` | 1 | feat is at least `feat_level` (Bloodlines': `la_malkavian_2`'s bookshelf, Inspection 5) |
| `filter_activator_mass` | 1 | mass is above `filtermass` (`ch_temple_2`'s weight plate, 25) |

Each takes `reverse_outcome`, which turns its answer round, and the input `TestActivator`, which fires `OnPass` or `OnFail` with the activator (the theatre asks every 1.5 s, showing or hiding an inspection point). A name that finds no filter lets the activator through, as in Source. OpenBL's physics objects have no mass yet, so the mass filter passes nothing; the player is not weighed.

**Who asks.** A trigger with `filtername` fires only for an activator that passes: 71 triggers in 22 maps name one. Until now OpenBL treated any of them as never firing. Most (55) accept only NPCs (`spawnflags` 2) and name an NPC (Ash, Venus, Kiki, the prostitutes); they wait for NPCs touching triggers. The player-touched ones are the idol and camera triggers (`filter_multi` over inventory filters) and a few name and mass filters. A `func_button` with `use_filter_name` (5 in 3 maps) refuses an activator that does not pass as if it were locked: `OnUseLocked`, its locked sound and the locked use icon. So the theatre's camera mounts take a camera only from a player carrying one.

## Map logic

**`logic_case`** (15 maps): `InValue` fires `OnCaseNN` for the first `CaseNN` equal to the parameter (without case), else `OnDefault`. `PickRandom` (704 calls in 6 maps: creaking floors, random news, the Giovanni party's patrons) fires one of the sixteen `OnCaseNN` outputs that have a connection, at random (`CLogicCase`, `0x10134420`); with none it warns, as `vampire.dll` does.

**`logic_pythoncheck`** (Bloodlines', 51 in 19 maps): `Test` evaluates its `python_script` in the scripts' `__main__` and fires `OnTrue` or `OnFalse`. The scripts test story state: `G.Kiki_Rescued == 1`, `IsDead("Chunk")`, `G.Story_State == 110 and FindPlayer().HasItem("item_k_sarcophagus_key")`; their quotes are escaped as `\"` in the entity lump, which the parser keeps. A script that raises fires neither output; its traceback goes to the script output. Code: `World::check_script`, `ScriptHost::check`.

**`logic_npc_condition`** (Bloodlines', 3 in `hw_tawni_1` and `la_ventruetower_1b`): `Test` asks whether `target_npc` has `condition` now, as its senses have it ([perception.md](perception.md)): `COND_SEE_PLAYER` (it sees the player) or `COND_HEAR_PLAYER` (it heard them within half a second). It fires `OnTrue` or `OnFalse`. Other conditions are reported as `vampire.dll` reports them (`%s has invalid condition %s!`). The half second is OpenBL's.

## Not yet

What the census of the Steam maps still finds unhandled, by maps affected: `events_player.CreateControllerNPC` (7; with it the 52 `scripted_sequence`s for the player's puppet, [scripted_sequences.md](scripted_sequences.md)), cinematic camera tracks (6), `logic_choreographed_scene` (5), the newscaster's `SetFakeSilence` (5), `env_physimpact` (1,899 calls in 3 maps), NPCs touching triggers, `trigger_look`. Switches, buttons, animated props, `point_teleport` and `env_shake` are in [props.md](props.md).
