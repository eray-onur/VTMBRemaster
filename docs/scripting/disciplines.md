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

**Health counts damage.** The original's player saves its hit points as `m_iHealth` (100 in a tutorial save) and leaves the `Health` stat out (0, its default): so `Health < Max_Health` holds unless the player is dead, and Blood Healing's own `Health > 0` asks for damage. Read as all-must-hold, every power's conditions make sense; read as hit points, no power could be used at full health. `vampire.dll`'s healing confirms it: it lowers Health ([damage.md](damage.md)). Obfuscate's `ObfuscateCanInc == 1` is the engine's, not a stat: whether no NPC sees the player ([perception.md](perception.md#obfuscate)).

## Effects

`traiteffects000.txt`'s **Discipline** groups say what a power does to traits while it is in force, each a `Trait` and a `Modifier`: `+N`/`-N`, `Min N` (at least), `Max N` (at most), `Value N`, `*N`, `/N`. Auspex 1–5 raise Wits and Perception (1 to 2 points over the levels); Blood Buff sets Strength, Dexterity and Stamina to at least 5; Celerity sets `Fx_Motion_Trail` 1–5; Obfuscate `Fx_Translucency` 10–90; Protean gives claws (`item_w_claws` +1, `item_w_fists` -1). OpenBL keeps the groups in force on the character (`Character::add_effect`): stats' current values are recomputed from their base through every modifier in force (the character sheet shows the difference in blue bubbles), feats get their modifiers on top of their sums, items named are given and taken, and other traits (`Fx_*`, `default_fov` in `UNUSED_` entries) are kept as numbers for the effects that will read them. Histories' and items' groups use the same mechanism but are not applied yet.

## Using one

`sim::activate_discipline` does what the original's `vdiscipline` command does: a power aimed at others waits for targeting; otherwise the level must be within the rating and every `IncPredependency` hold; at a level it is not at, it starts: the old level's effects come off, the `Inc` actions run (the blood), the new level's effects go on and `Initial_N` seconds start; at the level it is already at, a renewable one is renewed: the `Inc` actions again and `Add_N` more seconds. When its time runs out (`run_disciplines`, as the game's time passes) or `vdiscipline_endall` ends them all, it goes back to 0 and its effects come off.

**Blood Healing** (`BloodHealFunc`) heals 10 health per activation, from `rules.txt`'s `BloodToHealthRatio` ("1 blood point == 10 Health"), through the same `HealthHeal` as feeding ([damage.md](damage.md#healing)); that `BloodHealFunc` itself does so is not confirmed against the original. Players have no Blood Healing in the shipped templates (it is commented out); every clan has Blood Buff (`Corpus_Vampirus` 1).

**The selected discipline** (`Character::selected_discipline`, the original's `m_iLastDiscipline`) is what `vdiscipline_last` (the right mouse button) uses; until one is chosen it is the first the character has in `stats.txt`'s order, Fortitude aside. In the viewer, while walking, as in the original: the **mouse wheel** selects the next (down) or previous (up) discipline, the **right button** uses it, **F8** ends them all, and the left button is left for attacking; `--discipline NAME[,LEVEL]` activates one at the start. The HUD lists the active ones at the top left, "CELERITY (1)  BLOOD BUFF (1)" (not measured), and draws each one's time bar beside the blood ring ([UI.md](../UI.md#the-hud)).

Active disciplines, their seconds left and the selection are kept in OpenBL's saves.

Fortitude's soak works: its `Automatic_Soak_Successes` take whole hits off dice damage, aggravated too ([damage.md](damage.md#dice-damage)).

## Particles

An active stat's actions can carry `Particle` blocks, each a `Definition` (a `particles/*.txt` effect), a `Bone` and an `AttachType`; they show while the action's `Value` holds at the level in use (`sim::discipline_particles`). `vampire.dll`'s attach types are one table (`0x10483bf0`), the numbers `env_particle`'s `attach_type` uses: `Origin`/`FollowOrigin` 0, `Tree`/`BoneTree` 1, `Bone`/`BoneSinglePoint` 2, `BoneTreeWithColors` 3, `Hitbox`/`HitboxVolumes`/`BoneHitbox` 4, …, `PlayerSky` 11 (rain), …, `ScreenCenter` 14, `BrushEmitter` 15, `ScreenRandom` 16, `ModelAttachmentNoFollow` 17 (`ScreenBorder` is in the same table). OpenBL places `Bone` and `Hitbox` effects at the bone, and `Tree` effects' first children along the bone and every bone under it (each bone from its parent, picked by length: the whole body's glow from the pelvis). They follow the player's body, which keeps moving unseen in first person while it glows.

**In the view** (`ScreenCenter` 14, `ScreenBorder` 5: Fortitude's `D_FortitudeView_Emitter`, a faint cyan haze of rings; Protean's `D_ProteanView_Emitter`, red veins round the edges). `client.dll`'s particle placement (`0x100af150`, a switch on the attach type) runs these in the view model's space (`CViewSetup`'s `zNearViewmodel`, 1, set in `CViewRender::SetUpView`; the view model's fov, 54 across at 4:3): `ScreenCenter`'s children start two near distances ahead (`0x100b28d0`), `ScreenBorder`'s 1.5 ahead at a random point of the screen's edge (`0x100b25e0`, which shares the perimeter between width and height; OpenBL spreads them evenly round the view model's frame). OpenBL draws that space in the main view as it draws the view model (scaled across by tan(fov / 2) / tan(27°)), four times farther out so the near plane (2) does not cut it, at the same size on screen.

## Auspex

"Reveals the auras of the living & undead": `vampire.dll`'s `CBaseCombatCharacter::UpdateAuspex` (`0x100532b0`) takes the highest of the character's `Active_Auspex` and `Active_Divine_Vision` (the hunters'), or `Active_Protean` above both, and puts a `CAuspexAura` on every character within the Auspex discipline's `Auspex_Radius` table at that level (`stats.txt`: 200, 324, 578, 872, 1200 units; `sim::aura_sight`). Its particle effect is `D_AuspexAura_<mood>_<kind>Emitter` (`0x1033f750`, from two tables at `0x10619f20`): kind `Kindred_` for vampires (`0x10006b04`), `Diablerist_`, or none for the living; mood one of Afraid, Angry, Calm, Confused, Frenzied, Innocent, Obfuscated, Suspicious, from the character's AI (virtual `0x59c`, not read). Divine Vision's: Kindred angry, the rest innocent. Protean's instead: `D_Protean_HeatEmitter`. OpenBL draws the aura along the character's body (attached as a `Tree` from `Bip01`; how the client attaches it is not read), its mood angry while the NPC fights the player and calm otherwise, as its NPCs have no moods yet.

While it is in force (`CBaseCombatCharacter::UpdateDisciplineVisuals`, `0x100521e0`, a switch by discipline) Auspex shows `D_AuspexCast_Emitter` at the head and `D_AuspexView_Emitter` on the screen's edges, and Potence `D_Potence_Emitter` at both hands and `D_PotenceView_Emitter` on the screen's edges: each a `CDisciplineParticle` (`disc_particle`) made when missing and kept while the character's `Active_<discipline>` is above 0 (its `Update`, `0x100511e0`). Each is given three numbers (Auspex's cast 1, 0.4, 1; its view 1, 0.3, 0.5; Potence's 0.5, 0.1, 1) that `Update` reads only once the discipline has ended, seemingly how it fades out (not read in full); OpenBL removes them at once.

Wits and Perception rise with the levels (the effects above); the `default_fov` changes are `UNUSED_`. Not yet: the client's insight highlighting (`CViewRender::DrawInsightBlur`, `DrawInsightModel`, `highlights/insight`: what Auspex shows of interesting things).

## Celerity

"The world will seem to slow while you remain unaffected." `vampire.dll` keeps on the player (`0x1488`) 1 / a table of the level (`0x1053e3a0`: 1, 0.84, 0.73, 0.62, 0.51, 0.40), set as Celerity changes (`0x100525f5`), and quickens with it the player's movement (`sv_walkscale`, `sv_runscale`, `sv_sneakscale`, `CPlayerMove::SetupMove`), attacks (`CWeaponRanged::Attack`), animations and more: the player acts 1.19 times as fast as the world at level 1, 2.5 times at level 5. The world slows by as much, so the player moves at their own pace in a world gone slow (`sim::celerity_rate`). OpenBL runs two clocks: the world's (the simulation, NPCs, every animation and effect drawn) slowed to 1 / the rate, and the player's (movement, attacks, the body's animations) as it was. The disciplines' times count in the player's time (the original rescales them as the rate changes, `0x10183120`).

`Fx_Motion_Trail` (1–5, `Discipline (CelerityN)`) turns on the client's motion blur (`CViewRender::DrawMotionBlur`): `effects/motion_blur`, a `ScreenFeedback` overlay ([RENDERING.md](../RENDERING.md#screen-feedback)), the last frame drawn over the new one zoomed in by (0.005 + 0.025 x) × `cl_overlay_celerity_expand_scale` (0.5) at each edge, at (0.5 + 0.2 x) × `cl_overlay_celerity_intensity_scale` (0.3), x being (level − 1) / 8: moving things leave trails.

**Bullets you can see.** From level 3, others' bullets stop hitting at once (`vampire.dll`'s bullet firing, `0x10268900`: when the player's `Active_Celerity` is 3 or more and the shooter is not the player): each flies as a projectile, as guns that fire them do (`fires_projectile`: the crossbows, throwing stars), from the muzzle along its aim at the gun's `projectile_velocity` (1000 units a second unless the gun says otherwise) divided by 1.1, 1.3 or 1.5 (`0x104994c8`), trailing its `projectile_particles` (`BulletTrail_Emitter`). With the world slowed as well, a bullet at level 5 crosses about 270 units a second of the player's time: the player sees it come and can step out of its way. It hits the player if it crosses their box before the world (`game::NpcCombat::bullets`), rolled then as any shot. Not yet: its model (`projectile_model`, `models/weapons/projectile/bullet01.mdl`), the player's own projectile weapons.

Not yet: the player's motion trail (`m_nMotionTrail`); a moving player at level 2 or more raises "Celerity N" for those who see it (`0x1017e760`, a Masquerade violation; NPCs do not see yet).

## Obfuscate

What it does to others, who sees through it and what breaks its cover, is in [perception.md](perception.md#obfuscate). What it looks like:

- **The body seen through:** `Discipline (ObfuscateN)` sets `Fx_Translucency` 10 to 90; OpenBL draws the player's body that much see-through in third person (its alpha times 1 − Fx_Translucency / 100). How the original's renderer reads it is not looked at.
- **The overlay** (`client.dll`'s `CViewRender::DrawObfuscateOverlay`, `0x1019fea0`): `effects/Obfuscate_overlay`, a `ScreenFeedback` overlay with `$blur`, `$contrast` .9 and a `$masktexture` (a cloudy green, darker and more opaque at the edges; [RENDERING.md](../RENDERING.md#screen-feedback)), blurred by `cl_overlay_obfuscate_blur` (0.002) and drawn at `cl_overlay_obfuscate_scale` (0.6) × how hidden the player is (`0x10099ac0`): 1 − clamp((L − low) / (255 − low)), L the light where the player stands (0–255) and low 16 × (12 − the level of `Active_Obfuscate`), 176 at level 1 to 112 at level 5. So it is strongest in the dark, and higher levels hide in more light. OpenBL takes L from the light on the player's body (its lighting over every side, gamma-encoded); how the original measures it (`0x10099880`) is not read. With Celerity's motion blur at once, OpenBL draws Obfuscate's alone.

## Potence

`Discipline (Potence)` is Strength +1, in force once for each level's `Action` (levels 1 to 5: `">0"` to `">4"`), so Potence N is Strength +N while it lasts (25 seconds, a blood point). Strength is part of `Close_Combat_Brawl` and `Close_Combat_Melee`, so it raises the attack value of every blow, and with it the margin that is the blow's hits ([melee.md](melee.md#resolution)). (The file's comment says it was `Automatic_Str_Successes` before 2004; that adds only to damage whose source is Strength itself.) The original's melee hit (`0x102579f0`) also raises the multi-damage's lethality to at least the Potence level ("Potence level %d active! Remaining Lethality is auto-bumped to %f!"), but that is Source's float damage, which a blow's `CVDmg_t` takes the place of (its hits are its own margin, flag 8); OpenBL leaves it out.

What it shows:

- **The glow** while active, at every level: `D_Potence_1BP_Emitter` and `_FlashStart` along the body from `Bip01 pelvis` (`Tree`), `D_Potence_1BP_Emitter_Hand` at each hand (`Bone`).
- **A blow** with a melee weapon (`CBaseCombatCharacter::OnTakeDamage` on the victim, while the attacker's `Active_Potence` is above 0; `CreatePotenceHitEffect`, `0x1032ec90`): a living victim gets `D_Potence_Hit-1_Emitter` for a blow of 1 point or less, `-2` up to 5, `-3` past 5, a dead one `-4`, where it was struck, for 10 seconds; with `disciplines/potence/melee_hit.wav` (`melee_hit_deathblow.wav` for `-4`) at volume 1, attenuation 0.8 (75 dB); and a flash of light there (`te->DynamicLight`: 200, 200, 255, radius 500, half a second, losing 100 a second; [RENDERING.md](../RENDERING.md#dynamic-lights)).
- **A killing blow** (`Event_TookLife` on the killer, `0x1017fb30`): `D_Potence_DeathBlow_Emitter` at the victim's `Bip01 Spine2` and `D_Potence_DeathBlow2_Emitter` at its feet, and a screen shake from `rules.txt`'s `Discipline_Info/Potence_ScreenShake` (amplitude 10, frequency 200, 0.5 s, radius 750; `vampire.dll`'s defaults 25, 150, 1, 750), started at the player (`game::ScreenShake`, Source's client shake: a new random offset up to the amplitude and roll up to a quarter of it every 1 / frequency seconds, scaled by the time left squared and a sine quickening as it ends).


Not yet: what the effects do beyond the numbers (NPCs' moods for Auspex, Presence's awe: they need movement, combat, NPCs and their rendering), the powers aimed at others (`disciplinetgt_*.txt`), the sounds, how the original shows the choice while the wheel turns, hotkeys (`vhotkey`, `showhotkeys`), `vdiscipline_allow_renewables` and the options' Auto Renew Disciplines, Numina.
