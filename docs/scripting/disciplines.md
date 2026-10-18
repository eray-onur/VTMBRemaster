# Disciplines

How disciplines are used, as `stats.txt` and `traiteffects000.txt` describe them and `vampire.dll` runs them. Code: `openbl/sim/disciplines.hpp`, the effects in `sim::Character` ([characters.md](characters.md)).

## The data

Each discipline is a stat in the **Disciplines** category: the character's rating (`Celerity` 1..5, -1 when the clan lacks it), its help per level, HUD art (`Gfx_Hud`), sounds (`Snd_ActivateUI`, `Snd_MaintainUI`, `Snd_DeactivateUI`) and flags: `Is_Instant` (0 for the five aimed at others: Animalism, Dementation, Dominate, Thaumaturgy and the hunters' Holy Light), `Is_Passive`, `Is_Renewable`, `Is_Aggressive`.

Using one is the matching stat in **ActiveDisciplines** (`Active_Celerity`, the original's `m_iVActiveDisciplinesBase`): 0 when off, else the level in use, up to the discipline's rating (`"Max" "Celerity"`). It carries:

| Block | |
|---|---|
| `Durations` | `Initial_N`: seconds at level N; `Add_N`: seconds more when it is renewed. Celerity 14 and 14 at every level, Auspex 20 to 36, Fortitude 25, Obfuscate 18 to 26, Blood Buff 14 |
| `IncPredependency` | what must hold to raise it; **all** of them. Every power has `BloodPool > 0` (Blood Buff `BloodPool > 2`) and `Health < Max_Health` |
| `Action` with `"Triggers" "Inc"` | done each time it is raised to a matching `Value` (`">0"`): `"Stat" "BloodPool -1"` (Blood Buff 3), an `Effect` put in force until it ends (Blood Buff's), `"Function" "BloodHealFunc"` |
| `Action` without a trigger | in force while its `Value` holds: an `Effect` (`"Value" ">1"` "Discipline (Auspex2)"), particles |

**Health counts damage.** The original's player saves its hit points as `m_iHealth` (100 in a tutorial save) and leaves the `Health` stat out (0, its default): so `Health < Max_Health` holds unless the player is dead, and Blood Healing's own `Health > 0` asks for damage. Read as all-must-hold, every power's conditions make sense; read as hit points, no power could be used at full health. `vampire.dll`'s healing confirms it: it lowers Health ([damage.md](damage.md)). Obfuscate's `ObfuscateCanInc == 1` is the engine's, not a stat (whether anyone sees the player); OpenBL takes it as true until NPCs can see.

## Effects

`traiteffects000.txt`'s **Discipline** groups say what a power does to traits while it is in force, each a `Trait` and a `Modifier`: `+N`/`-N`, `Min N` (at least), `Max N` (at most), `Value N`, `*N`, `/N`. Auspex 1–5 raise Wits and Perception (1 to 2 points over the levels); Blood Buff sets Strength, Dexterity and Stamina to at least 5; Celerity sets `Fx_Motion_Trail` 1–5; Obfuscate `Fx_Translucency` 10–90; Protean gives claws (`item_w_claws` +1, `item_w_fists` -1). OpenBL keeps the groups in force on the character (`Character::add_effect`): stats' current values are recomputed from their base through every modifier in force (the character sheet shows the difference in blue bubbles), feats get their modifiers on top of their sums, items named are given and taken, and other traits (`Fx_*`, `default_fov` in `UNUSED_` entries) are kept as numbers for the effects that will read them. Histories' and items' groups use the same mechanism but are not applied yet.

## Using one

`sim::activate_discipline` does what the original's `vdiscipline` command does: a power aimed at others waits for targeting; otherwise the level must be within the rating and every `IncPredependency` hold; at a level it is not at, it starts: the old level's effects come off, the `Inc` actions run (the blood), the new level's effects go on and `Initial_N` seconds start; at the level it is already at, a renewable one is renewed: the `Inc` actions again and `Add_N` more seconds. When its time runs out (`run_disciplines`, as the game's time passes) or `vdiscipline_endall` ends them all, it goes back to 0 and its effects come off.

**Blood Healing** (`BloodHealFunc`) heals 10 health per activation, from `rules.txt`'s `BloodToHealthRatio` ("1 blood point == 10 Health"), through the same `HealthHeal` as feeding ([damage.md](damage.md#healing)); that `BloodHealFunc` itself does so is not confirmed against the original. Players have no Blood Healing in the shipped templates (it is commented out); every clan has Blood Buff (`Corpus_Vampirus` 1).

**The selected discipline** (`Character::selected_discipline`, the original's `m_iLastDiscipline`) is what `vdiscipline_last` (the right mouse button) uses; until one is chosen it is the first the character has in `stats.txt`'s order, Fortitude aside. In the viewer, while walking, as in the original: the **mouse wheel** selects the next (down) or previous (up) discipline, the **right button** uses it, **F8** ends them all, and the left button is left for attacking; `--discipline NAME[,LEVEL]` activates one at the start. The HUD lists the active ones at the top left, "CELERITY (1)  BLOOD BUFF (1)" (not measured), and draws each one's time bar beside the blood ring ([UI.md](../UI.md#the-hud)).

Active disciplines, their seconds left and the selection are kept in OpenBL's saves.

Fortitude's soak works: its `Automatic_Soak_Successes` take whole hits off dice damage, aggravated too ([damage.md](damage.md#dice-damage)).

Not yet: what the effects do beyond the numbers (Celerity's speed and slowed world, Potence's damage, Obfuscate's invisibility, Auspex's vision, Presence's awe: they need movement, combat, NPCs and their rendering), the powers aimed at others (`disciplinetgt_*.txt`), the sounds, how the original shows the choice while the wheel turns, hotkeys (`vhotkey`, `showhotkeys`), `vdiscipline_allow_renewables` and the options' Auto Renew Disciplines, Numina.
