# Visual enhancement plan (2026-12-26; first round approved: phases A and B)

Goal: a finer picture that is still the original's: night-time Los Angeles, deep blacks, pools of sodium and neon light, grime, candle-lit gothic rooms. Every item must read as "the same game, finer". Nothing here relights the game, changes its fog, exposure or palette, or replaces its art.

Sources: nine fact-finding reports (pipeline, world-lighting, characters, atmosphere-fx, history-conventions, content, visual-audit, remaster-practice, techniques) and 30 fresh captures, kept in a session scratchpad (the project's memory note `visual-enhancement-plan` has the path). Item entries name the report they come from. A tenth report, on the original's look from footage, was not finished: every "original look" number below is OpenBL with its options off, not the 2004 program.

Reviewed once, by one reviewer, against the owner's recorded decisions and for completeness; its changes are in. Not reviewed: each item's claims about the code and its cost (two reviewers were cut off). Each item's facts are checked in the code as it is built.

## What the fact-finding found

1. The world holds up. Lightmaps with the bicubic filter, MSAA, AO and lamp shadows read as the original, finer. Away from light sources the enhanced frame is within one 8-bit level of the original-look frame (hw_hub_1 sky 20.2 against 20.8).
2. The enhancements already on, added together, pull the look away near lights and glossy surfaces. Seen in fresh captures with every option on: the Asp Hole marquee's lettering washes out and its red neon turns pink (neon region saturation 68% to 39%); 256-pixel cubemaps turn vinyl booths into mirrors; the wet road loses its warm lamp pool (luma 23.0 to 16.6); dust motes read as sparks; eye catchlights glow in dark alleys; polished floors show a dot pattern and false bright reflections under furniture. About twenty of the 24 options have never had the user's verdict, and nobody has looked at their sum.
3. The dark end of the signal path is unfinished. No output step dithers, in a game where 41% of luxels are below 0.002 linear: night skies, fog and glow skirts step in bands, and raising Brightness widens the steps. The bloom and light-shaft chains are 8-bit under a float scene. The MSAA resolve averages before the tone map (computed, not yet seen in a capture).
4. Models do not sit in the baked world. Props and characters are lit per vertex from one sample point with one line of sight per light, relit in steps, take no lamp shadows, and characters cast no shadow on themselves. Web research names this as the one gap players accept a remaster filling.
5. Faces in conversation, the game's signature, show a faceted hair shell with broken blending, teeth as bright as the face, no authored eye glint, opaque lenses.
6. Some things the original draws are missing: 82 `func_dustmotes` volumes in 10 maps (drawn since 2026-12-27; by the original's code only 20 of them make motes), light style layers 5 to 8 (253 faces in 8 maps), the eye glint and the `$vampire` eye materials.
7. Nobody knows what anything costs on the GPU. No GPU pass timing exists; the only measurement at the user's settings (2560x1600, 8x MSAA, everything on) is 9.3 to 10 ms in one fight, already past the 8.3 ms step of a 240 Hz display. Frames are CPU-bound, so shader work in existing passes is nearly free and new draws, views and traces are not.
8. The Visual options page is full, and by code reading its third-column boxes may toggle the second column's options.

## Rules every item follows

- An option per family of items, on OpenBL's own options tab; none for parity items (Phase D) or for repairs inside an existing option (Phase B). The original's picture with OpenBL's options off; labelled OpenBL's in the docs; off in capture runs unless flagged.
- Taste-sensitive items ship off by default until the owner has seen their on/off pair (decided 2026-12-26): C2's float glow chain, F2 to F5, F7, G3, G4, G6, G7, G8, H2.
- Add to the bake, never recompute it. Baked light, fog strength, exposure and palette stay where the original put them.
- New light terms scale with light already at the pixel and add nothing in darkness.
- Glow only from a drawn source; nothing leaks through walls; nothing flickers, pops or twinkles under a walking, turning camera; anything picked by distance fades in and out.
- Judged at the owner's settings: 2560x1600, 8x MSAA, FOV 89.4, every other option on.
- Each item reports its measured cost at those settings (GPU and CPU recording), and no hub may cross 8.3 ms a frame because of it; load-time work is reported in seconds and runs on the workers.
- Each item lands with an on/off pair from the fixed views and their region numbers (A3) before the next starts.
- Where the original has a behaviour, read it in the original first and build parity before enhancement.
- The project's working rules hold: a report when each item lands, targeted tests only, the docs section and roadmap line with each item, quiet capture runs, only one's own hunks staged.

Guardrails for an on/off pair (from the audit's captures at 1600x900 and 4x, to be re-taken at the owner's settings in A3): dark regions stay within one level of the off frame; each view's median luma within one level of its off frame; the hw_hub_1 marquee's contrast and the neon region's saturation at the off frame's values (std. dev. near 90, saturation above 60%).

## Phase A: groundwork

- **A1. GPU pass timers.** Timestamp queries in the RHI round each pass, printed with the existing profile beside the pass's CPU recording time. The cost table comes from one all-on run per view (the three hubs and the oil-rig save) at the owner's settings; on/off pairs only where a pass cannot be told apart. Size S. Source: pipeline, history.
- **A2. OpenBL's options on their own tab.** A new tab in the options window holding every visual option OpenBL added, apart from the original's pages, with an "Original look" switch at its top that turns all of them off and back on (decided 2026-12-26). Checkbox click areas narrowed to the box and its text: by the code a third-column box toggles the second column's option, to be confirmed on screen. One capture flag for the as-played look (today it takes twenty). Size M. Source: history, remaster-practice.
- **A3. Test views with numbers.** At most eight views at the owner's settings on Steam data without mods, with named regions; a script that prints the region numbers of an on/off pair and marks drift past the guardrails; the 40-frame walk-and-turn difference as the stability check for anything that picks, fades or glints. Size S. Source: visual-audit.

## Phase B: repair the enhancements already on

- **B0. The owner's verdict first.** Eight grouped sheets (glow, reflections, rain and wet ground, characters, air, world, water, glass), as played against original look, at the owner's settings; with them the audit's complaints as a numbered list to answer by number: (1) lit signs washed out and red neon turned pink, (2) vinyl and other soft materials turned into mirrors, (3) the wet road's lamp pool lost and drops landing as rings, (4) dust motes that read as sparks, (5) eyes that glow in dark places, (6) rays in clean indoor air. Items below marked "on the owner's word" wait for the answers. Size S (needs A2's capture flag and A3). *Done 2026-12-26: the sheets are in `tools/views/views_out/b0/`; complaint 5 (the eyes) shows with Original Look too, so no option causes it; the owner's verdicts (2026-12-26): 2, 3, 4 and 6 are faults to repair; 1 was repaired as B1.*
- **B1. Signs stay readable, neon stays red.** First two captures (light shafts off, bloom off) to see which effect washes the marquee; only that effect changes, and the bloom's accepted formula is left alone unless the captures blame it. Tests: hw_hub_1's marquee and neon; la_chantry_1 and ch_glaze_1 for rays in indoor air; ch_hub_1's lanterns keep their rays. Size S. Source: visual-audit, atmosphere-fx. *Done 2026-12-26: the rays washed the marquee, not the bloom; a lamp whose fixture is a lit face casts none ([RENDERING.md](RENDERING.md#light-shafts)). Rays in indoor air were left as they were (complaint 6) until the owner's verdict; since 2026-12-27 only lamps under the sky send rays.*
- **B2a. Floor reflections' defects.** The dot pattern on polished tiles and the false bright reflections under furniture (confirmed by switching the option). Test: sm_diner_1. Size S. Source: visual-audit. *Done 2026-12-26 ([RENDERING.md](RENDERING.md#floor-reflections)).*
- **B2b. Cubemap sharpness by the material's gloss.** Vinyl keeps a soft sheen, chrome stays crisp. On the owner's word: it pulls back Sharp reflections, which they picked. Size S. Source: visual-audit. *Done 2026-12-26: by the reflection's strength at the pixel, its mask times its tint, since a material's surface kind proved unreliable ([RENDERING.md](RENDERING.md#cubemaps-drawn-from-the-map)).*
- **B2c. Reflections that respect the dark.** Inside Sharp reflections: the cubemap's strength scaled by the light at the pixel against the light where the cubemap was taken, never brighter, with a capped reduction, so polished floors in dark rooms stop glowing with a bright room's picture. The original lets its reflections shine in the dark, so the pair is shown first. Size S. Source: world-lighting, techniques. *Not built (2026-12-26): a build without the world's cubemap term changed nothing in the start views of la_museum_1, la_bradbury_2 and la_hub_1 and took a soft marble sheen of 4 to 6 levels from sp_giovanni_2a (`tools/views/views_out/b0/9_reflections_in_the_dark.png`: without, with), which reads as meant. No picture shows a floor glowing wrongly; to be built only for a place the owner names.*
- **B3a. Rain streaks that do not break into dots.** At least two pixels wide, alpha scaled to match. Size S. Source: visual-audit. *Done 2026-12-26: the stipple at the owner's resolution was the far sheets' layer number cut short, and the thin drops' dots their half-pixel width ([RENDERING.md](RENDERING.md#enhanced-rain)).*
- **B3b. Bands at the screen's edges in warped water.** Under Enhanced Water only, after reading what the original does at the edge. Size S. Source: visual-audit. *Done 2026-12-26: the original streaks there too (read in its shaders and its targets), so the plain look keeps them and Enhanced Water folds the picture back ([RENDERING.md](RENDERING.md#enhanced-water)).*
- **B3c. Wet darkening and drop rings.** On the owner's word, after the pier road pair and a moving capture: both are designed values of options they picked. Size S to M. Source: visual-audit. *Done 2026-12-27: the wet street darkens by 12% (22%) and a puddle by 25% (40%), a street's reflection hides half of the ground under it, and a drop lands as a glint with the trace of a ring ([RENDERING.md](RENDERING.md#wet-reflections), [#enhanced-rain](RENDERING.md#enhanced-rain)).*
- **B4. Dust and eye catchlights.** Re-checked at the owner's resolution first (the motes have a floor in screen pixels). The dust after D1 has read the original's dust; the eyes inside D3, with the original's glint known. On the owner's word. Size S. Source: visual-audit. *The dust done 2026-12-27, the original's read ahead of D1 (which drew its volumes later that day): a mote lives, fades, drifts and is as large and as pale as the original's, in OpenBL's places ([RENDERING.md](RENDERING.md#dust-in-the-light)). The eyes are left: they show with Original Look too.*
- **B5. Ambient occlusion on shade only.** The AO factor fades on pixels that are brightly lit or self-lit, so lamp pools, neon and lit windows keep their brightness; corners in the dark keep their grounding. Not a swap to GTAO. Size S. Source: world-lighting, techniques. *Done 2026-12-26 ([RENDERING.md](RENDERING.md#ambient-occlusion)).*

## Phase C: the dark end of the signal

- **C1. One output step with dither.** The three present shaders folded into one; Brightness applied to the float value before quantising; noise of at most one 8-bit level, zero at pure black, never on the HUD, off in capture runs. Size S to M. Source: pipeline, techniques, world-lighting, atmosphere-fx (all four found it independently). *Done 2026-12-27 as the Remaster page's Smooth Gradients, on by default ([RENDERING.md](RENDERING.md#smooth-gradients)): the view, the glow, the curve and the noise in one shader; the options' Gamma taken from a float copy of the view where no HUD lies over it. It works on the float view, so it does nothing with Tone Mapping off; a 16-bit view for that case is not built.*
- **C2. Float bloom and shaft chains; the two float-path clamps removed.** Retuned until each hub's capture matches the old one everywhere under encoded 1, so only clipped cores change. Size S plus tuning. Source: pipeline.
- **C3. Tone-aware final MSAA resolve.** Confirm the stair-steps on bright edges in a capture first; then sampled multisample colour in the RHI for the last resolve only. Size M. Source: pipeline, techniques.
- **C4. Display handling.** A 10-bit SDR swapchain where the display offers it, and compensation for Windows HDR desktops, which decode the game's 2.2-encoded shadows about 2.9 times too bright at encoded 0.05. Full HDR10 output is a later option and needs an HDR display to check on. Size M (HDR10: L). Source: techniques, pipeline. *Checked first, 2026-12-27, and not built. The reading holds where Windows' HDR is on: the desktop's compositor decodes what an SDR window shows by sRGB's two-part curve, which gives 0.00394 of white for an encoded 0.05 where a display of gamma 2.2 gives 0.00137, 2.9 times less (the curve's arithmetic; the compositor's use of it is from other people's reports, not seen or measured here). But the owner's machine does not run so: asked on 2026-12-27, Windows gives its one display as SDR at 8 bits a colour with HDR not supported (`DisplayConfigGetDeviceInfo`'s advanced colour queries: active colour mode SDR, the SDR white level at its default), and the panel's EDID says 8 bits, gamma 2.2 and no HDR block. On it the game's shades go through the panel's own 2.2, there is nothing to take back, and a 10-bit window has no 10 bits to reach. What the panel does differently from an sRGB screen is its colours: its primaries are DCI-P3's (red 0.680 0.320, green 0.260 0.695) and Windows' colour management for apps is off, so every sRGB colour is drawn stretched to that gamut, in OpenBL as in the original on the same screen. Waits for the owner's word: whether another display is meant, and whether a compensation that only acts while Windows reports HDR is still wanted unseen.*
- **C5. Render-target housekeeping, then a render scale option.** Colour-only targets and a single-sampled window pass save about 40% of target memory; then supersampling above 100% for the shading and texture shimmer MSAA does not touch, with no temporal pass. Size M. Source: pipeline, techniques.
- **C6. Thin things hold together.** Ropes and wires at least one pixel wide with alpha scaled by true width; alpha coverage kept as fences, grates and foliage recede. Size S. Source: techniques.

## Phase D: what the original draws and OpenBL does not

- **D1. `func_dustmotes`.** Read `C_Func_Dust` in client.dll, then draw the 82 volumes (Lotus club, warehouse, museum, sewers, Ocean House); keep OpenBL's own dust from doubling up inside them. Size S to M. Source: atmosphere-fx. *Done 2026-12-27 ([RENDERING.md](RENDERING.md#dust-in-the-light)). Read first: the original keeps a mote only at a place that tests as solid, and 62 of the 82 volumes are built of `tools/dust`, which compiled to window brushes, so by its code only 20 make motes (the Last Round's 14, the Chinese Theatre's 4, one each in the warrens and the warehouse). Those 20 are drawn in every look; the other 62 make theirs with Dust in the Light on (OpenBL's). A lamp at a volume has the volume's dust and none of its own. No option of its own. Read, not seen in the original running.*
- **D2. Light style layers 5 to 8.** Confirm what the original does with more than four styles, then draw them (253 faces, 8 maps); leave undrawn faces out of the lightmap atlas (18% of it). Size S. Source: world-lighting.
- **D3. Eyes and mouths as the original draws them.** The eye glint, the `$vampire` eye materials, the Teeth shader: read each in the original, build parity. Size M. Source: characters, history.
- **D4. Small parity items.** Smiling Jack's and five other alpha-tested heads brought into the skin path; the lead that generated prop normals may be inverted, checked; the water surface from below (about 0.6 of the original's brightness, unexplained); whether the original's fog is radial or by view depth, read before anything changes. Size S each. Source: characters, history, remaster-practice.

## Phase E: models sit in the baked world

- **E1. Per-pixel light on every model material.** The same ambient cube and two lights, evaluated per pixel as normal-mapped materials already are; includes the first-person hands. Average brightness held to the measured parity ratios. Size S. Source: characters, techniques. *Done 2026-12-27 under the Remaster page's Model Lighting, on by default ([RENDERING.md](RENDERING.md#model-lighting)), with the lights' range cuts eased. The formula and its scale are the same; a prop with few vertices near a lamp is brighter where the lamp is (the diner's table tops, mean 108.8 to 134.2), which is for the owner's eye. The comparison with the original near strong lights (D4) is still open.*
- **E2. Eased lighting state.** The cube kept in world space and rotated instead of regathered; old to new light blended over about 0.15 s; no more steps as an NPC passes a lamp. Size S. Source: world-lighting, characters. *Done 2026-12-27 under Model Lighting, for characters (the first-person hands with them): the cube is gathered along the world's axes and the shader turns the normal, which is exact where turning the cube's six colours is not; the cubes are blended and the local lights cross-faded, 95% of the way in 0.15 s; a light style's change is taken at once. The original does not ease (no such variable in engine.dll). Props are not eased.*
- **E3. Ambient cubes on a grid, baked at load.** The existing 162-ray gather run on the workers at points over walkable ground, cubes blended by line of sight at run time; smoother, and fewer gathers per frame. Size M. Source: world-lighting, techniques.
- **E4. Lamp shadows, second round.** Cut-out casters (fences, grates, railings, fire escapes), characters and doors as casters, a second map for bulbs, and props and characters receiving the lamps' shadows. Keeps the half-second fades. Size L, in slices. Source: world-lighting, visual-audit, characters.
- **E5. Body-shaped ambient shadow.** 8 to 12 capsules per character from the posed hitboxes in place of the contact disc: seated and lying bodies and characters against walls are grounded in rooms with no strong lamp. No darker than today's disc. Size M. Source: characters, techniques.
- **E6. Character LOD cross-fade.** The props' sample-mask method on characters (the user plays at Geometric Detail 1 and sees the switches). Size S to M. Source: history, characters. *Done 2026-12-27, with no option (as the props' blend has none): a body turns into its next LOD over the last stretch before each switch point, in every pass that draws it, by pipelines of its own so that a body outside a band costs what it did. On a flight toward the diner's two patrons each of four switches was one frame's change and is spread over 11 to 22 frames at 240 a second; no shimmer in a still view, no cost measurable ([RENDERING.md](RENDERING.md#levels-of-detail)). Kept on the chosen LOD: a fading body, its shadow's depth, the shadows cast on it.*
- **E7. Characters shade themselves.** Each character's own depth maps sampled on its body, soft, taking out at most part of that light; bodies first, faces under F2. Size M. Source: characters, history.
- **E8. Shadowed, per-pixel dynamic lights.** A muzzle flash lights smoothly instead of in 16-unit patches, throws shadows of people and furniture, and stops at walls. Size M (needs E4's caster work). Source: world-lighting.
- **E9. Static props: occlusion and light visibility baked per vertex at load.** Darkened undersides and contact lines, long props falling into shade behind walls. Needs a disk cache. Size L. Source: characters.

## Phase F: faces and wardrobe

- **F1. Alpha-blended hair in two parts.** An opaque core through the opaque path (so shadows, rain, occlusion apply) and a blended fringe; correct layering for the 54 translucent hair materials. Size M. Source: characters.
- **F2. The conversation face.** A soft self-shadow from a head-sized depth map (under the chin, beside the nose, hair on the brow), lid shadow and limbal ring on the eyes, glass lenses that read as glass. Conversation subject only. Size M. Source: characters, visual-audit.
- **F3. Lamp highlights where the artists marked gloss.** A restrained lobe from the local lights on materials with authored masks (latex and leather outfits, jewellery, gun metal, chrome), capped as a share of the diffuse light at the pixel. Off by default until seen. Size S to M. Source: characters, content.
- **F4. Cloth by class for named outfits.** Velvet, leather, latex from a small table of material names; hero outfits only at first. Off by default until seen. Size M. Source: characters.
- **F5. Hair strand highlight.** A thin, dim band under a lamp, at or below the accepted wet-hair glint. Off by default until seen. Size S to M. Source: characters.
- **F6. First-person hands and weapons.** Per-pixel light (E1), the lighting lead after a turn settled, the shipped hand normal maps bound after a UV check. Size S. Source: characters, content.
- **F7. Kindred skin a shade colder.** One scalar on the red scatter for Kindred. Size S. Source: characters.

## Phase G: light sources and air

- **G1. Glows that neither clip nor pop.** A short soft fade where a glow quad meets geometry, and a fade over a few frames when its centre is covered (the original's own behaviour read first). Size S. Source: atmosphere-fx.
- **G2. Frame-blended flame sprites.** Candle and gas flames blend between their 7 fps frames; judged on ch_temple_1's 90 candles. Size S. Source: atmosphere-fx.
- **G3. Fire and candle light that moves.** The 10 Hz flicker styles interpolated; a gentle flicker at the nearest few of the 490 fire sources that sit in steady light, a few percent, no rise in mean brightness. Off by default until seen. Size M. Source: atmosphere-fx.
- **G4. Authored self-lit masks drive the glow.** Bloom fed by the artists' self-illumination masks (925 materials) instead of by brightness alone, so neon tubes and bulbs halo and a white wall does not. Size S. Source: content (ties to B1).
- **G5. The sky.** A cubic magnification filter on the sky faces (256 pixels in Hollywood and Chinatown), with C1's dither; the lightning flash shaped by the sky's own brightness; cloud scroll and star twinkle verified. No new sky art. Size S to M. Source: atmosphere-fx, visual-audit.
- **G6. Parallax-corrected cubemaps.** A box per cubemap from six traces at load and a blend between neighbours; tight rooms first. Size M to L. Source: atmosphere-fx, techniques.
- **G7. Lamp streaks on wet and glossy ground.** A highlight from the four picked lamps where the artists' gloss mask is set, bounded by the baked light. Off by default until seen. Size M. Source: world-lighting, content.
- **G8. Two experiments, one street each, kept only on the user's verdict.** Neon tint on characters passing a sign (characters only, short reach); smoke and steam taking the light near their emitter, by whitelist so discipline and blood effects keep their glow. Source: atmosphere-fx (the techniques report argues against both: authored brightness).

## Phase H: close-up surfaces and a home for better art

- **H1. Clean cut-out edges up close.** Posters and decals magnified with a smoother alpha evaluation before alpha to coverage. Size S. Source: visual-audit.
- **H2. Self-detail for magnified walls (prototype).** The material's own fine variation re-applied at higher tiling within a few metres, mean-preserving, no new art; excluded on signs, decals and self-lit materials. Off by default until seen. Size S to M. Source: world-lighting.
- **H3. A path for texture packs.** BC7, a material patch type for mods that reaches the pakfiles' copies, decal sizing by the original texture's size. The engine provides the path; higher-resolution art (player heads at 512x256, 256-pixel skies, candles, particle sprites) stays in opt-in packs. Size M. Source: content.
- **H4. Troika's switched-off normal maps, one by one.** An allowlist for the 46 shipped but commented-out normal maps (first-person hands, tree bark, sewer pipes, Tiffany lamps), each checked in game. Size S for models. Source: content.

## Left out, with reasons

- TAA, DLAA, FSR or XeSS anti-aliasing: needs velocity, jitter and history the renderer lacks, replaces the 8x MSAA in use, ghosts worst on dark scenes; DLSS and XeSS do not fit the GPLv3 licence.
- Any global relight: path tracing, a full lightmap re-bake, screen-space global illumination. The baked light is the art direction; every relight of a game of this era split its players.
- Lit, froxel or height fog and volumetric cones: turned down before; fog is content.
- Film effects: grain, vignette, chromatic aberration, halation, motion blur, sharpening. The original has none; sharpening lifts DXT blocks.
- A colour grade. Only a neutral table hook, and only if a mod asks for one.
- Tessellation, parallax from guessed heights, machine-upscaled textures in the engine, replaced character models.
- Steam from grates and heat haze on every fire: new content the original did not have; a content patch if ever asked for, not engine work.
- Dialogue depth of field and a dialogue rim light: offered before and not picked (depth of field), and the quickest way to a different game (rim). Listed for completeness, not planned.
- Specular from the lightmaps' bump directions (the data's directions are unreliable) and GTAO as a swap for the present AO (little gain without a normal buffer).

## Changes the review asks for in later phases (to apply when each is picked)

- C2: keep the removal of the two float-path clamps; the float glow chain becomes an experiment after B1, with hw_hub_1's mean gain no higher than the accepted 6 levels (the techniques report argues the 8-bit chain's clamp is what keeps the glow restrained).
- C5: the HUD keeps its anti-aliasing (compass, curved bars) as an acceptance test; the render scale is for other hardware unless A1 shows headroom at the owner's settings.
- D3: with Skin and Eyes on, the original's glint replaces OpenBL's sharp highlight and the catchlight is scaled to it; the read of how the original draws lens materials goes here.
- D4: add the pure-black rocks at the Ocean House (there with every option off: trace to content or engine) and the unticked comparison of model lighting near strong lights (barrel fire, lamp posts), which E1 rests on. The six alpha-tested heads move to Phase F.
- New in D: a glow's brightness by the visible fraction of the original's occlusion proxy (already read and recorded in RENDERING.md), in place of one trace; G1 keeps only the soft fade where a glow meets geometry.
- E1, E2: first check the shader-data cap (a busy view may already drop lights silently). They are small and low risk and belong in the round after A and B. *Checked 2026-12-27: no prop lost its lights in any map tried, but sm_hub_1 as played filled 99.4% of the room (1,100 props); the room is doubled.*
- E4: its first slices finish an item the owner already picked ("props, railings, characters onto walls and floors"): cut-out casters and characters first, each slice with a measured cost.
- E8: per-pixel evaluation and stopping at walls first; shadows only for light_dynamic and long flashes, as a later pick.
- E9: measured seconds per hub first; ask before adding a disk cache.
- F1: first a capture each of Jeanette, Damsel and the Gangrel dreads to confirm the blending fault, which is so far read from code.
- F6: reduced to settling the hands' lighting after a turn; the hand normal maps are H4's.
- G3: split into interpolated flicker styles (strobes left stepped) and added fire flicker as an experiment with half-second fades.
- G4: lettering and sign boards keep scale 1; it passes the marquee and neon guardrails or is not kept.
- G6: after B2 and the owner's verdict on Sharp reflections.
- G7: only lamps with a drawn fixture give a streak; after B3.
- H3: belongs to the modding track; H4: the bump-map parity check first.
- Not planned, with the reason now said: a thin G-buffer (nothing here needs it yet), a per-luxel direction atlas and sharper baked shadows (large, and adds light where its estimate is off), the validation layer (to be installed before new RHI features if the owner agrees).

## Decisions taken (2026-12-26)

- Taste-sensitive items ship off by default until the owner has seen their pair.
- An "Original look" switch toggles every option OpenBL built; OpenBL's options are split from the original's on a new tab.
- The owner's display is HDR, and the Windows desktop runs in HDR (said 2026-12-26; it bears on C4). Windows and the panel's EDID said otherwise on 2026-12-27 (see C4): to be asked.
- A frame at the owner's settings with everything on need not stay under 8.3 ms in every hub, but the closer to it the better (said 2026-12-26): no hard gate, and an item's cost in milliseconds is weighed with what it adds. Measured then: 8.0 to 12.8 ms of GPU time over the test views.
- Start with phases A and B.

## Order of the first round

1. A2: the new tab, the Original look switch, the click areas, the as-played capture flag.
2. A3, then B0: the sheets and the numbered list for the owner's answers.
3. A1 alongside.
4. B2a, B3a, B5, then B1 after its two separating captures.
5. B2b, B2c, B3b, B3c, B4 as the owner's answers allow.

Suggested next round: C1 (dither; done 2026-12-27), then E1 and E2 (done 2026-12-27). After them, on the owner's word: D1 (done 2026-12-27), E6 (done 2026-12-27), C4 (checked 2026-12-27: not built, waits for the owner).

## Still open

- C4: which display the owner meant by HDR, since Windows gives this machine's as SDR (2026-12-27).
- Otherwise nothing: the owner's answers to B0's list are in (2, 3, 4 and 6 are faults).
